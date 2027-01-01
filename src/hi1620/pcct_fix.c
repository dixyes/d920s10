#include "hi1620/pcct_fix.h"
#include "uefi/uefi_acpi.h"

#include <string.h>

static uint16_t read_le16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0]) | ((uint16_t)p[1] << 8));
}

static void write_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
}

static uint32_t read_le32(const uint8_t *p) {
    return ((uint32_t)p[0]) |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void write_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
    p[2] = (uint8_t)((v >> 16) & 0xFFU);
    p[3] = (uint8_t)((v >> 24) & 0xFFU);
}

static uint64_t read_le64(const uint8_t *p) {
    uint64_t v = 0;
    for (size_t i = 0; i < 8U; i++) {
        v |= ((uint64_t)p[i]) << (i * 8U);
    }
    return v;
}

static bool subspace_range_valid(uint64_t base, uint64_t len) {
    if (base == 0ULL || len == 0ULL) {
        return false;
    }
    if ((base & (uint64_t)EFI_PAGE_MASK) != 0ULL ||
        (len & (uint64_t)EFI_PAGE_MASK) != 0ULL) {
        return false;
    }
    if (len > HI1620_PCCT_MAX_SUBSPACE_LEN) {
        return false;
    }
    if (base > UINT64_MAX - len) {
        return false;
    }
    return true;
}

static bool mem_type_retypeable_allocated(uint32_t mem_type) {
    return mem_type == (uint32_t)EfiLoaderData ||
           mem_type == (uint32_t)EfiLoaderCode ||
           mem_type == (uint32_t)EfiBootServicesData ||
           mem_type == (uint32_t)EfiBootServicesCode ||
           mem_type == (uint32_t)EfiACPIReclaimMemory;
}

static bool psd_coord_type_valid(uint8_t coord) {
    return coord == 0xFCU || coord == 0xFDU || coord == 0xFEU;
}

/*
 * Unconditionally enforce Normal Non-Cacheable (EFI_MEMORY_WC | EFI_MEMORY_RUNTIME)
 * at TPL_CALLBACK via DXE GCD services:
 *   1. Widen Capabilities to (existing Capabilities | Attributes | cur_attr | UC | WC | RUNTIME)
 *      so EDK2's (NewCapabilities & Entry->Attributes) == Entry->Attributes check
 *      always succeeds even if WB/WT/XP bits are currently active in Attributes.
 *   2. Call SetMemorySpaceAttributes(WC | RUNTIME) unconditionally to flush D-cache
 *      and flip the live ARM64 hardware PTE to AttrIndx=3 (MAIR 0x44, Normal NC),
 *      clearing any WB/WT/UC bits from Attributes.
 *   3. Narrow Capabilities back to HI1620_PCCT_RT_WC_CAPS (UC | WC | RUNTIME) when
 *      step 1 widened beyond it, stripping WB/WT from Capabilities as well.
 */
static efi_status_t ensure_rt_wc_attrs(
    uint64_t base,
    uint64_t len,
    uint64_t cur_attr,
    const hi1620_pcct_mem_ops_t *ops
) {
    if (ops->gcd_set_attrs == NULL) {
        return EFI_UNSUPPORTED;
    }

    bool tpl_raised = false;
    efi_tpl_t old_tpl = TPL_APPLICATION;
    if (ops->raise_tpl != NULL && ops->restore_tpl != NULL) {
        old_tpl = ops->raise_tpl(ops->ctx, TPL_CALLBACK);
        tpl_raised = true;
    }

    uint64_t widen_caps = cur_attr | HI1620_PCCT_RT_WC_CAPS;
    if (ops->gcd_get_desc != NULL) {
        EFI_GCD_MEMORY_SPACE_DESCRIPTOR desc;
        memset(&desc, 0, sizeof(desc));
        if (!EFI_ERROR(ops->gcd_get_desc(ops->ctx, base, &desc))) {
            widen_caps |= desc.Capabilities | desc.Attributes;
        }
    }

    efi_status_t st = EFI_SUCCESS;
    if (ops->gcd_set_caps != NULL) {
        st = ops->gcd_set_caps(ops->ctx, base, len, widen_caps);
        if (EFI_ERROR(st)) {
            if (tpl_raised) {
                ops->restore_tpl(ops->ctx, old_tpl);
            }
            return st;
        }
    }

    st = ops->gcd_set_attrs(ops->ctx, base, len, HI1620_PCCT_RT_WC_ATTRS);
    if (!EFI_ERROR(st) &&
        ops->gcd_set_caps != NULL &&
        widen_caps != HI1620_PCCT_RT_WC_CAPS) {
        (void)ops->gcd_set_caps(ops->ctx, base, len, HI1620_PCCT_RT_WC_CAPS);
    }

    if (tpl_raised) {
        ops->restore_tpl(ops->ctx, old_tpl);
    }
    return st;
}

uint8_t hi1620_pcct_checksum_sum(const uint8_t *buf, size_t len) {
    if (buf == NULL) {
        return 0U;
    }
    uint8_t sum = 0U;
    for (size_t i = 0; i < len; i++) {
        sum = (uint8_t)(sum + buf[i]);
    }
    return sum;
}

const char *hi1620_pcct_status_str(hi1620_pcct_status_t status) {
    switch (status) {
    case HI1620_PCCT_OK:                       return "ok";
    case HI1620_PCCT_ERR_INVALID_ARG:          return "invalid argument";
    case HI1620_PCCT_ERR_BAD_SIGNATURE:        return "bad ACPI signature";
    case HI1620_PCCT_ERR_BAD_LENGTH:           return "invalid ACPI table length";
    case HI1620_PCCT_ERR_MALFORMED_SUBTABLE:   return "malformed ACPI subtable";
    case HI1620_PCCT_ERR_NO_TYPE2_SUBSPACE:    return "no Type 2 PCCT subspace found";
    case HI1620_PCCT_ERR_TOO_MANY_SUBSPACES:   return "too many Type 2 PCCT subspaces";
    case HI1620_PCCT_ERR_BAD_SUBSPACE_RANGE:   return "invalid PCCT subspace base/length";
    case HI1620_PCCT_ERR_NO_MEMORY:            return "temporary buffer allocation failed";
    case HI1620_PCCT_ERR_MEMMAP_NOT_FOUND:     return "subspace range not covered in UEFI memory map";
    case HI1620_PCCT_ERR_MEMMAP_MIXED_TYPE:    return "subspace range spans mixed or overlapping UEFI memory types/attributes";
    case HI1620_PCCT_ERR_UNSUPPORTED_MEM_TYPE: return "unsupported UEFI memory type for re-typing";
    case HI1620_PCCT_ERR_FREE_PAGES:           return "FreePages failed";
    case HI1620_PCCT_ERR_ALLOC_PAGES:          return "AllocatePages(EfiRuntimeServicesData) failed";
    case HI1620_PCCT_ERR_SET_ATTRS:            return "SetMemorySpaceAttributes(WC|RUNTIME) failed";
    default:                                   return "unknown error";
    }
}

hi1620_pcct_status_t hi1620_pcct_parse(
    const uint8_t *table,
    size_t table_len,
    hi1620_pcct_patch_report_t *out_report
) {
    hi1620_pcct_patch_report_t report;
    memset(&report, 0, sizeof(report));

    if (out_report != NULL) {
        *out_report = report;
    }

    if (table == NULL) {
        return HI1620_PCCT_ERR_INVALID_ARG;
    }
    if (table_len < HI1620_PCCT_HEADER_SIZE) {
        return HI1620_PCCT_ERR_BAD_LENGTH;
    }

    EFI_ACPI_SDT_HEADER hdr;
    memcpy(&hdr, table, sizeof(hdr));

    if (hdr.Signature != EFI_ACPI_SIG_PCCT) {
        return HI1620_PCCT_ERR_BAD_SIGNATURE;
    }
    if (hdr.Length < HI1620_PCCT_HEADER_SIZE ||
        hdr.Length > HI1620_PCCT_MAX_TABLE_LEN ||
        (size_t)hdr.Length > table_len) {
        return HI1620_PCCT_ERR_BAD_LENGTH;
    }

    size_t eff_len = (size_t)hdr.Length;
    size_t off = HI1620_PCCT_HEADER_SIZE;
    uint32_t subtable_idx = 0U;

    while (off < eff_len) {
        size_t rem = eff_len - off;
        if (rem < 2U) {
            return HI1620_PCCT_ERR_MALFORMED_SUBTABLE;
        }

        uint8_t sub_type = table[off];
        uint8_t sub_len = table[off + 1U];
        if (sub_len < 2U || (size_t)sub_len > rem) {
            return HI1620_PCCT_ERR_MALFORMED_SUBTABLE;
        }

        if (sub_type == HI1620_PCCT_SUBSPACE_TYPE2) {
            if (sub_len < HI1620_PCCT_TYPE2_MIN_LEN) {
                return HI1620_PCCT_ERR_MALFORMED_SUBTABLE;
            }

            uint64_t base = read_le64(table + off + HI1620_PCCT_TYPE2_BASE_OFF);
            uint64_t len = read_le64(table + off + HI1620_PCCT_TYPE2_LEN_OFF);
            if (!subspace_range_valid(base, len)) {
                return HI1620_PCCT_ERR_BAD_SUBSPACE_RANGE;
            }

            if (report.type2_count >= HI1620_PCCT_MAX_SUBSPACES) {
                return HI1620_PCCT_ERR_TOO_MANY_SUBSPACES;
            }

            hi1620_pcct_subspace_t *sub = &report.subspaces[report.type2_count++];
            sub->base_address = base;
            sub->address_length = len;
            sub->subtable_offset = off;
            sub->subtable_length = sub_len;
            sub->subtable_index = subtable_idx;
        }

        off += (size_t)sub_len;
        subtable_idx++;
    }

    if (report.type2_count == 0U) {
        return HI1620_PCCT_ERR_NO_TYPE2_SUBSPACE;
    }

    report.base_address = report.subspaces[0].base_address;
    report.address_length = report.subspaces[0].address_length;

    if (out_report != NULL) {
        *out_report = report;
    }
    return HI1620_PCCT_OK;
}

static bool patch_gas_access_width(uint8_t *table, size_t gas_off) {
    EFI_ACPI_GAS gas;
    memcpy(&gas, table + gas_off, sizeof(gas));

    if (gas.AddressSpaceId == EFI_ACPI_GAS_SYSTEM_MEMORY &&
        gas.RegisterBitWidth == 32U &&
        gas.RegisterBitOffset == 0U &&
        gas.AccessSize == EFI_ACPI_GAS_ACCESS_BYTE &&
        (gas.Address & 3ULL) == 0ULL) {
        gas.AccessSize = EFI_ACPI_GAS_ACCESS_DWORD;
        memcpy(table + gas_off, &gas, sizeof(gas));
        return true;
    }

    return false;
}

hi1620_pcct_status_t hi1620_pcct_patch_in_place(
    uint8_t *table,
    size_t table_len,
    hi1620_pcct_patch_report_t *out_report
) {
    hi1620_pcct_patch_report_t report;
    hi1620_pcct_status_t st = hi1620_pcct_parse(table, table_len, &report);
    if (st != HI1620_PCCT_OK) {
        if (out_report != NULL) {
            *out_report = report;
        }
        return st;
    }

    EFI_ACPI_SDT_HEADER hdr;
    memcpy(&hdr, table, sizeof(hdr));
    size_t eff_len = (size_t)hdr.Length;

    /* 1. Zero header Reserved field (0x28..0x2F) if non-zero. */
    bool reserved_nonzero = false;
    for (size_t i = 0; i < HI1620_PCCT_RESERVED_SIZE; i++) {
        if (table[HI1620_PCCT_RESERVED_OFFSET + i] != 0U) {
            reserved_nonzero = true;
            break;
        }
    }
    if (reserved_nonzero) {
        memset(table + HI1620_PCCT_RESERVED_OFFSET, 0, HI1620_PCCT_RESERVED_SIZE);
        report.reserved_cleared = true;
        report.modified = true;
    }

    /* 2. Patch Type 2 Doorbell/ACK GAS AccessSize and CommandLatency. */
    for (size_t i = 0; i < report.type2_count; i++) {
        size_t sub_off = report.subspaces[i].subtable_offset;
        if (patch_gas_access_width(table, sub_off + HI1620_PCCT_TYPE2_DOORBELL_OFF)) {
            report.gas_access_width_fixes++;
            report.modified = true;
        }
        if (patch_gas_access_width(table, sub_off + HI1620_PCCT_TYPE2_ACK_OFF)) {
            report.gas_access_width_fixes++;
            report.modified = true;
        }

        uint32_t cmd_latency = read_le32(table + sub_off + HI1620_PCCT_TYPE2_CMD_LATENCY_OFF);
        if (cmd_latency < HI1620_PCCT_MIN_CMD_LATENCY_US) {
            write_le32(
                table + sub_off + HI1620_PCCT_TYPE2_CMD_LATENCY_OFF,
                HI1620_PCCT_MIN_CMD_LATENCY_US
            );
            report.cmd_latency_fixes++;
            report.modified = true;
        }
    }

    /* 3. Recompute ACPI header checksum cleanly if sum != 0. */
    if (hi1620_pcct_checksum_sum(table, eff_len) != 0U) {
        table[9] = 0U;
        table[9] = (uint8_t)(0U - hi1620_pcct_checksum_sum(table, eff_len));
        report.checksum_updated = true;
        report.modified = true;
    }

    if (out_report != NULL) {
        *out_report = report;
    }
    return HI1620_PCCT_OK;
}

hi1620_pcct_status_t hi1620_pcct_patch_shmem(
    uint8_t *shmem,
    size_t shmem_len,
    uint32_t subspace_id,
    hi1620_pcct_shmem_report_t *out_report
) {
    hi1620_pcct_shmem_report_t report;
    memset(&report, 0, sizeof(report));

    if (out_report != NULL) {
        *out_report = report;
    }

    if (shmem == NULL || shmem_len < HI1620_PCCT_SHMEM_MIN_LEN) {
        return HI1620_PCCT_ERR_INVALID_ARG;
    }

    uint32_t expected_sig = HI1620_PCCT_SHMEM_SIG_BASE | (subspace_id & 0xFFU);
    if (read_le32(shmem) != expected_sig) {
        return HI1620_PCCT_OK;
    }

    report.signature_matched = true;

    /* 1. Ensure Status bit 0 (CommandComplete) is set so AcpiPccQueryInterface succeeds. */
    uint16_t status = read_le16(shmem + HI1620_PCCT_SHMEM_STATUS_OFF);
    if ((status & HI1620_PCCT_SHMEM_STATUS_COMPLETE) == 0U) {
        write_le16(
            shmem + HI1620_PCCT_SHMEM_STATUS_OFF,
            (uint16_t)(status | HI1620_PCCT_SHMEM_STATUS_COMPLETE)
        );
        report.status_complete_set = true;
        report.modified = true;
    }

    /* 2. Clamp LowestNonlinearPerf >= LowestPerf and fix GuaranteedPerf == 0 or < LowestPerf. */
    for (size_t i = 0; i < HI1620_PCCT_SHMEM_CPPC_MAX_SLOTS; i++) {
        size_t off = HI1620_PCCT_SHMEM_CPPC_BASE_OFF + i * HI1620_PCCT_SHMEM_CPPC_STRIDE;
        if (off + 0x10U > shmem_len) {
            break;
        }

        uint32_t highest = read_le32(shmem + off + 0x00U);
        uint32_t nominal = read_le32(shmem + off + 0x04U);
        uint32_t lowest_nl = read_le32(shmem + off + 0x08U);
        uint32_t lowest = read_le32(shmem + off + 0x0CU);

        if (highest > 0U && nominal > 0U && highest >= nominal &&
            lowest > 0U && lowest <= nominal) {
            if (lowest_nl < lowest) {
                write_le32(shmem + off + 0x08U, lowest);
                report.lowest_nonlinear_fixes++;
                report.modified = true;
            }
            if (off + 0x14U <= shmem_len) {
                uint32_t guaranteed = read_le32(shmem + off + 0x10U);
                if (guaranteed == 0U || guaranteed < lowest) {
                    write_le32(shmem + off + 0x10U, nominal);
                    report.guaranteed_perf_fixes++;
                    report.modified = true;
                }
            }
        }
    }

    if (out_report != NULL) {
        *out_report = report;
    }
    return HI1620_PCCT_OK;
}

hi1620_pcct_status_t hi1620_madt_count_enabled_cpus(
    const uint8_t *madt,
    size_t madt_len,
    uint32_t *out_count
) {
    if (out_count != NULL) {
        *out_count = 0U;
    }
    if (madt == NULL || out_count == NULL) {
        return HI1620_PCCT_ERR_INVALID_ARG;
    }
    if (madt_len < HI1620_MADT_HEADER_SIZE) {
        return HI1620_PCCT_ERR_BAD_LENGTH;
    }

    EFI_ACPI_SDT_HEADER hdr;
    memcpy(&hdr, madt, sizeof(hdr));
    if (hdr.Signature != EFI_ACPI_SIG_APIC) {
        return HI1620_PCCT_ERR_BAD_SIGNATURE;
    }
    if (hdr.Length < HI1620_MADT_HEADER_SIZE || (size_t)hdr.Length > madt_len) {
        return HI1620_PCCT_ERR_BAD_LENGTH;
    }

    size_t eff_len = (size_t)hdr.Length;
    size_t off = HI1620_MADT_HEADER_SIZE;
    uint32_t count = 0U;

    while (off < eff_len) {
        size_t rem = eff_len - off;
        if (rem < 2U) {
            return HI1620_PCCT_ERR_MALFORMED_SUBTABLE;
        }
        uint8_t sub_type = madt[off];
        uint8_t sub_len = madt[off + 1U];
        if (sub_len < 2U || (size_t)sub_len > rem) {
            return HI1620_PCCT_ERR_MALFORMED_SUBTABLE;
        }

        if (sub_type == HI1620_MADT_TYPE_GICC) {
            if (sub_len < HI1620_MADT_GICC_MIN_LEN) {
                return HI1620_PCCT_ERR_MALFORMED_SUBTABLE;
            }
            uint32_t flags = read_le32(madt + off + HI1620_MADT_GICC_FLAGS_OFF);
            if ((flags & 1U) != 0U) {
                count++;
            }
        }

        off += (size_t)sub_len;
    }

    *out_count = count;
    return HI1620_PCCT_OK;
}

hi1620_pcct_status_t hi1620_ssdt_patch_psd_num_procs(
    uint8_t *ssdt,
    size_t ssdt_len,
    uint32_t active_cpus,
    size_t *out_patched_count
) {
    static const uint8_t k_psd_1b_prefix[14] = {
        0x08U, 0x5FU, 0x50U, 0x53U, 0x44U, /* NameOp "_PSD" */
        0x12U, 0x0DU, 0x01U,               /* Package(1) len=0x0D */
        0x12U, 0x0AU, 0x05U,               /* Package(5) len=0x0A */
        0x0AU, 0x05U,                      /* NumEntries = 5 */
        0x00U,                             /* Revision = 0 */
    };
    static const uint8_t k_psd_2b_prefix[15] = {
        0x08U, 0x5FU, 0x50U, 0x53U, 0x44U, /* NameOp "_PSD" */
        0x12U, 0x0EU, 0x01U,               /* Package(1) len=0x0E */
        0x12U, 0x0BU, 0x05U,               /* Package(5) len=0x0B */
        0x0AU, 0x05U,                      /* NumEntries = 5 */
        0x00U,                             /* Revision = 0 */
        0x0AU,                             /* BytePrefix for Domain */
    };

    if (out_patched_count != NULL) {
        *out_patched_count = 0U;
    }
    if (ssdt == NULL || active_cpus == 0U || active_cpus > 255U) {
        return HI1620_PCCT_ERR_INVALID_ARG;
    }
    if (ssdt_len < sizeof(EFI_ACPI_SDT_HEADER)) {
        return HI1620_PCCT_ERR_BAD_LENGTH;
    }

    EFI_ACPI_SDT_HEADER hdr;
    memcpy(&hdr, ssdt, sizeof(hdr));
    if (hdr.Signature != EFI_ACPI_SIG_SSDT) {
        return HI1620_PCCT_ERR_BAD_SIGNATURE;
    }
    if (hdr.Length < sizeof(EFI_ACPI_SDT_HEADER) || (size_t)hdr.Length > ssdt_len) {
        return HI1620_PCCT_ERR_BAD_LENGTH;
    }

    size_t eff_len = (size_t)hdr.Length;
    size_t patched = 0U;
    size_t pos = sizeof(EFI_ACPI_SDT_HEADER);
    uint8_t target_cpus = (uint8_t)active_cpus;

    while (pos < eff_len) {
        if (pos + 19U <= eff_len &&
            memcmp(ssdt + pos, k_psd_1b_prefix, sizeof(k_psd_1b_prefix)) == 0 &&
            (ssdt[pos + 14U] == 0x00U || ssdt[pos + 14U] == 0x01U) &&
            ssdt[pos + 15U] == 0x0AU &&
            psd_coord_type_valid(ssdt[pos + 16U]) &&
            ssdt[pos + 17U] == 0x0AU) {
            if (ssdt[pos + 18U] > target_cpus) {
                ssdt[pos + 18U] = target_cpus;
                patched++;
            }
            pos += 19U;
            continue;
        }

        if (pos + 20U <= eff_len &&
            memcmp(ssdt + pos, k_psd_2b_prefix, sizeof(k_psd_2b_prefix)) == 0 &&
            ssdt[pos + 16U] == 0x0AU &&
            psd_coord_type_valid(ssdt[pos + 17U]) &&
            ssdt[pos + 18U] == 0x0AU) {
            if (ssdt[pos + 19U] > target_cpus) {
                ssdt[pos + 19U] = target_cpus;
                patched++;
            }
            pos += 20U;
            continue;
        }

        pos++;
    }

    if (patched > 0U) {
        ssdt[9] = 0U;
        ssdt[9] = (uint8_t)(0U - hi1620_pcct_checksum_sum(ssdt, eff_len));
    }

    if (out_patched_count != NULL) {
        *out_patched_count = patched;
    }
    return HI1620_PCCT_OK;
}

hi1620_pcct_status_t hi1620_pcct_memmap_check_range(
    const efi_memory_descriptor_t *map,
    uintn_t map_size,
    uintn_t desc_size,
    uint64_t base,
    uint64_t len,
    uint32_t *out_mem_type,
    uint64_t *out_attr
) {
    if (out_mem_type != NULL) {
        *out_mem_type = 0U;
    }
    if (out_attr != NULL) {
        *out_attr = 0ULL;
    }
    if (map == NULL || desc_size < sizeof(efi_memory_descriptor_t) || map_size < desc_size) {
        return HI1620_PCCT_ERR_INVALID_ARG;
    }
    if (!subspace_range_valid(base, len)) {
        return HI1620_PCCT_ERR_BAD_SUBSPACE_RANGE;
    }

    const uint8_t *raw = (const uint8_t *)map;
    uintn_t count = map_size / desc_size;
    uint64_t end = base + len;
    bool have_first = false;
    uint32_t first_type = 0U;
    uint64_t first_attr = 0ULL;

    /* Pass 1: Verify every descriptor overlapping [base, end) agrees on Type and Attribute. */
    for (uintn_t i = 0; i < count; i++) {
        efi_memory_descriptor_t d;
        memcpy(&d, raw + i * desc_size, sizeof(d));
        if (d.NumberOfPages == 0ULL ||
            d.NumberOfPages > (UINT64_MAX >> EFI_PAGE_SHIFT)) {
            continue;
        }
        uint64_t d_start = d.PhysicalStart;
        uint64_t d_len = d.NumberOfPages << EFI_PAGE_SHIFT;
        if (d_start > UINT64_MAX - d_len) {
            continue;
        }
        uint64_t d_end = d_start + d_len;
        if (d_end > base && d_start < end) {
            if (!have_first) {
                first_type = d.Type;
                first_attr = d.Attribute;
                have_first = true;
            } else if (d.Type != first_type || d.Attribute != first_attr) {
                return HI1620_PCCT_ERR_MEMMAP_MIXED_TYPE;
            }
        }
    }

    if (!have_first) {
        return HI1620_PCCT_ERR_MEMMAP_NOT_FOUND;
    }

    /* Pass 2: Verify full contiguous coverage of [base, end) with no gaps. */
    uint64_t cur = base;
    while (cur < end) {
        bool found = false;
        for (uintn_t i = 0; i < count; i++) {
            efi_memory_descriptor_t d;
            memcpy(&d, raw + i * desc_size, sizeof(d));
            if (d.NumberOfPages == 0ULL ||
                d.NumberOfPages > (UINT64_MAX >> EFI_PAGE_SHIFT)) {
                continue;
            }
            uint64_t d_start = d.PhysicalStart;
            uint64_t d_len = d.NumberOfPages << EFI_PAGE_SHIFT;
            if (d_start > UINT64_MAX - d_len) {
                continue;
            }
            uint64_t d_end = d_start + d_len;
            if (cur >= d_start && cur < d_end) {
                cur = (d_end < end) ? d_end : end;
                found = true;
                break;
            }
        }
        if (!found) {
            return HI1620_PCCT_ERR_MEMMAP_NOT_FOUND;
        }
    }

    if (out_mem_type != NULL) {
        *out_mem_type = first_type;
    }
    if (out_attr != NULL) {
        *out_attr = first_attr;
    }
    return HI1620_PCCT_OK;
}

hi1620_pcct_status_t hi1620_pcct_retype_memory(
    uint64_t base,
    uint64_t len,
    const hi1620_pcct_mem_ops_t *ops,
    hi1620_pcct_retype_report_t *out_report
) {
    hi1620_pcct_retype_report_t report;
    memset(&report, 0, sizeof(report));

    if (out_report != NULL) {
        *out_report = report;
    }

    if (ops == NULL ||
        ops->alloc_buf == NULL ||
        ops->free_buf == NULL ||
        ops->read_phys == NULL ||
        ops->write_phys == NULL ||
        ops->free_pages == NULL ||
        ops->alloc_pages == NULL ||
        ops->query_mem_type == NULL) {
        return HI1620_PCCT_ERR_INVALID_ARG;
    }

    if (!subspace_range_valid(base, len)) {
        return HI1620_PCCT_ERR_BAD_SUBSPACE_RANGE;
    }

    uint64_t num_pages = len >> EFI_PAGE_SHIFT;
    report.num_pages = num_pages;

    uint32_t cur_type = 0U;
    uint64_t cur_attr = 0ULL;
    hi1620_pcct_status_t qst = ops->query_mem_type(ops->ctx, base, len, &cur_type, &cur_attr);
    if (qst != HI1620_PCCT_OK) {
        if (out_report != NULL) {
            *out_report = report;
        }
        return qst;
    }

    report.original_mem_type = cur_type;
    report.original_mem_attr = cur_attr;
    report.original_mem_type_known = true;

    /*
     * Already EfiRuntimeServicesData or EfiMemoryMappedIO: unconditionally enforce
     * live WC|RUNTIME PTE if gcd_set_attrs is available; refuse if WC|RUNTIME is
     * absent (or conflicting WT/WB bits are set) and attributes cannot be updated.
     */
    if (cur_type == (uint32_t)EfiRuntimeServicesData ||
        cur_type == (uint32_t)EfiMemoryMappedIO) {
        bool has_clean_wc_attrs =
            ((cur_attr & HI1620_PCCT_RT_WC_ATTRS) == HI1620_PCCT_RT_WC_ATTRS) &&
            ((cur_attr & HI1620_PCCT_CONFLICTING_CACHE_ATTRS) == 0ULL);

        if (ops->gcd_set_attrs != NULL) {
            efi_status_t st_attr = ensure_rt_wc_attrs(base, len, cur_attr, ops);
            report.efi_status = st_attr;
            if (EFI_ERROR(st_attr)) {
                if (out_report != NULL) {
                    *out_report = report;
                }
                return HI1620_PCCT_ERR_SET_ATTRS;
            }
            report.attrs_applied = true;
            report.target_mem_type = cur_type;
            if (has_clean_wc_attrs) {
                report.already_safe = true;
            } else {
                report.retyped = true;
            }
            if (out_report != NULL) {
                *out_report = report;
            }
            return HI1620_PCCT_OK;
        }

        if (has_clean_wc_attrs) {
            report.already_safe = true;
            report.target_mem_type = cur_type;
            report.efi_status = EFI_SUCCESS;
            if (out_report != NULL) {
                *out_report = report;
            }
            return HI1620_PCCT_OK;
        }

        /* Do not blindly free unknown runtime/MMIO regions or leave Device/WB attributes. */
        if (out_report != NULL) {
            *out_report = report;
        }
        return HI1620_PCCT_ERR_UNSUPPORTED_MEM_TYPE;
    }

    /* Already EfiReservedMemoryType or EfiACPIMemoryNVS -> leave untouched. */
    if (cur_type == (uint32_t)EfiReservedMemoryType ||
        cur_type == (uint32_t)EfiACPIMemoryNVS) {
        report.already_safe = true;
        report.target_mem_type = cur_type;
        report.efi_status = EFI_SUCCESS;
        if (out_report != NULL) {
            *out_report = report;
        }
        return HI1620_PCCT_OK;
    }

    /*
     * EfiConventionalMemory: directly allocate EfiRuntimeServicesData in-place
     * under TPL_NOTIFY WITHOUT calling alloc_buf() (prevents AllocatePool from
     * allocating inside [base, base + len)), then unconditionally apply WC|RUNTIME PTE.
     */
    if (cur_type == (uint32_t)EfiConventionalMemory) {
        bool tpl_raised = false;
        efi_tpl_t old_tpl = TPL_APPLICATION;
        if (ops->raise_tpl != NULL && ops->restore_tpl != NULL) {
            old_tpl = ops->raise_tpl(ops->ctx, TPL_NOTIFY);
            tpl_raised = true;
        }

        uint64_t alloc_addr = base;
        efi_status_t st_alloc = ops->alloc_pages(
            ops->ctx,
            AllocateAddress,
            EfiRuntimeServicesData,
            num_pages,
            &alloc_addr
        );

        if (EFI_ERROR(st_alloc) || alloc_addr != base) {
            report.efi_status = EFI_ERROR(st_alloc) ? st_alloc : EFI_LOAD_ERROR;
            if (!EFI_ERROR(st_alloc) && alloc_addr != base) {
                (void)ops->free_pages(ops->ctx, alloc_addr, num_pages);
            }
            if (tpl_raised) {
                ops->restore_tpl(ops->ctx, old_tpl);
            }
            if (out_report != NULL) {
                *out_report = report;
            }
            return HI1620_PCCT_ERR_ALLOC_PAGES;
        }

        if (tpl_raised) {
            ops->restore_tpl(ops->ctx, old_tpl);
        }

        if (ops->gcd_set_attrs != NULL) {
            efi_status_t st_attr = ensure_rt_wc_attrs(base, len, cur_attr, ops);
            report.efi_status = st_attr;
            if (EFI_ERROR(st_attr)) {
                if (out_report != NULL) {
                    *out_report = report;
                }
                return HI1620_PCCT_ERR_SET_ATTRS;
            }
            report.attrs_applied = true;
        }

        report.retyped = true;
        report.target_mem_type = (uint32_t)EfiRuntimeServicesData;
        report.efi_status = EFI_SUCCESS;
        if (out_report != NULL) {
            *out_report = report;
        }
        return HI1620_PCCT_OK;
    }

    /* Refuse EfiRuntimeServicesCode, EfiUnusableMemory, etc. */
    if (!mem_type_retypeable_allocated(cur_type)) {
        if (out_report != NULL) {
            *out_report = report;
        }
        return HI1620_PCCT_ERR_UNSUPPORTED_MEM_TYPE;
    }

    /* Step 1: Save existing PCC subspace payload BEFORE freeing pages. */
    void *backup = ops->alloc_buf(ops->ctx, (size_t)len);
    if (backup == NULL) {
        if (out_report != NULL) {
            *out_report = report;
        }
        return HI1620_PCCT_ERR_NO_MEMORY;
    }

    ops->read_phys(ops->ctx, base, backup, (size_t)len);

    /* Step 2: Atomically FreePages -> AllocatePages(EfiRuntimeServicesData) under TPL_NOTIFY. */
    bool tpl_raised = false;
    efi_tpl_t old_tpl = TPL_APPLICATION;
    if (ops->raise_tpl != NULL && ops->restore_tpl != NULL) {
        old_tpl = ops->raise_tpl(ops->ctx, TPL_NOTIFY);
        tpl_raised = true;
    }

    efi_status_t st_free = ops->free_pages(ops->ctx, base, num_pages);
    if (EFI_ERROR(st_free)) {
        report.efi_status = st_free;
        if (tpl_raised) {
            ops->restore_tpl(ops->ctx, old_tpl);
        }
        ops->free_buf(ops->ctx, backup);
        if (out_report != NULL) {
            *out_report = report;
        }
        return HI1620_PCCT_ERR_FREE_PAGES;
    }

    uint64_t alloc_addr = base;
    efi_status_t st_alloc = ops->alloc_pages(
        ops->ctx,
        AllocateAddress,
        EfiRuntimeServicesData,
        num_pages,
        &alloc_addr
    );

    if (EFI_ERROR(st_alloc) || alloc_addr != base) {
        report.efi_status = EFI_ERROR(st_alloc) ? st_alloc : EFI_LOAD_ERROR;
        if (!EFI_ERROR(st_alloc) && alloc_addr != base) {
            (void)ops->free_pages(ops->ctx, alloc_addr, num_pages);
        }

        uint64_t rb_addr = base;
        efi_status_t st_rb = ops->alloc_pages(
            ops->ctx,
            AllocateAddress,
            (efi_memory_type_t)cur_type,
            num_pages,
            &rb_addr
        );
        report.rollback_attempted = true;
        report.rollback_efi_status = st_rb;
        if (!EFI_ERROR(st_rb) && rb_addr == base) {
            ops->write_phys(ops->ctx, base, backup, (size_t)len);
            report.rollback_succeeded = true;
        } else {
            if (!EFI_ERROR(st_rb) && rb_addr != base) {
                (void)ops->free_pages(ops->ctx, rb_addr, num_pages);
            }
            report.rollback_succeeded = false;
        }

        if (tpl_raised) {
            ops->restore_tpl(ops->ctx, old_tpl);
        }
        ops->free_buf(ops->ctx, backup);
        if (out_report != NULL) {
            *out_report = report;
        }
        return HI1620_PCCT_ERR_ALLOC_PAGES;
    }

    /* Restore TPL immediately so SetMemorySpaceAttributes runs at <= TPL_CALLBACK. */
    if (tpl_raised) {
        ops->restore_tpl(ops->ctx, old_tpl);
    }

    /*
     * Step 3: Unconditionally invoke SetMemorySpaceCapabilities +
     * SetMemorySpaceAttributes(WC|RUNTIME) at TPL_CALLBACK BEFORE writing backup back,
     * so ArmCpuDxe flushes cache and flips the live ARM64 PTE to Normal Non-Cacheable
     * (MAIR 0x44) before we write directly to DRAM.
     */
    efi_status_t st_attr = EFI_SUCCESS;
    if (ops->gcd_set_attrs != NULL) {
        st_attr = ensure_rt_wc_attrs(base, len, cur_attr, ops);
        if (!EFI_ERROR(st_attr)) {
            report.attrs_applied = true;
        } else {
            report.efi_status = st_attr;
        }
    }

    /* Step 4: ALWAYS restore exact saved PCC payload straight to DRAM before reporting errors. */
    ops->write_phys(ops->ctx, base, backup, (size_t)len);

    ops->free_buf(ops->ctx, backup);

    if (ops->gcd_set_attrs != NULL && !report.attrs_applied) {
        if (out_report != NULL) {
            *out_report = report;
        }
        return HI1620_PCCT_ERR_SET_ATTRS;
    }

    report.retyped = true;
    report.target_mem_type = (uint32_t)EfiRuntimeServicesData;
    report.efi_status = EFI_SUCCESS;
    if (out_report != NULL) {
        *out_report = report;
    }
    return HI1620_PCCT_OK;
}
