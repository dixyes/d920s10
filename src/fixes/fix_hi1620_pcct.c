#include "core/fix.h"
#include "core/context.h"
#include "common/log.h"
#include "hi1620/pcct_fix.h"
#include "uefi/uefi_acpi.h"
#include "uefi/uefi_dxe.h"
#include "uefi/uefi_helpers.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define HI1620_PCCT_MAX_SCAN  65536U
#define HI1620_PCCT_MAX_SSDTS 32U

#ifdef UNIT_TEST
static uint64_t g_test_phys_base = 0ULL;
static uint8_t *g_test_phys_buf  = NULL;
static size_t   g_test_phys_len  = 0U;

void fix_hi1620_pcct_set_test_phys_mem(uint64_t phys_base, uint8_t *host_buf, size_t len) {
    g_test_phys_base = phys_base;
    g_test_phys_buf = host_buf;
    g_test_phys_len = len;
}
#endif

static void pcct_mmio_barrier(void) {
#if defined(__aarch64__) || defined(_M_ARM64)
    __asm__ __volatile__("dsb sy" ::: "memory");
#else
    __asm__ __volatile__("" ::: "memory");
#endif
}

/*
 * Explicit volatile aligned copy helpers for EFI_MEMORY_UC (Device-nGnRnE)
 * regions. Avoids compiler-vectorized memcpy (e.g. 128-bit NEON ldp/stp q0,q1)
 * which can trigger synchronous Alignment Faults on Device memory when pool
 * buffers are only 8-byte aligned.
 */
static void pcct_copy_from_uc(void *dst, const volatile void *src, size_t len) {
    uintptr_t s_addr = (uintptr_t)src;
    uintptr_t d_addr = (uintptr_t)dst;

    if (((s_addr | d_addr | len) & 7U) == 0U) {
        const volatile uint64_t *s64 = (const volatile uint64_t *)src;
        uint64_t *d64 = (uint64_t *)dst;
        size_t n = len / sizeof(uint64_t);
        for (size_t i = 0; i < n; i++) {
            d64[i] = s64[i];
        }
    } else if (((s_addr | d_addr | len) & 3U) == 0U) {
        const volatile uint32_t *s32 = (const volatile uint32_t *)src;
        uint32_t *d32 = (uint32_t *)dst;
        size_t n = len / sizeof(uint32_t);
        for (size_t i = 0; i < n; i++) {
            d32[i] = s32[i];
        }
    } else {
        const volatile uint8_t *s8 = (const volatile uint8_t *)src;
        uint8_t *d8 = (uint8_t *)dst;
        for (size_t i = 0; i < len; i++) {
            d8[i] = s8[i];
        }
    }
    pcct_mmio_barrier();
}

static void pcct_copy_to_uc(volatile void *dst, const void *src, size_t len) {
    uintptr_t d_addr = (uintptr_t)dst;
    uintptr_t s_addr = (uintptr_t)src;

    if (((d_addr | s_addr | len) & 7U) == 0U) {
        volatile uint64_t *d64 = (volatile uint64_t *)dst;
        const uint64_t *s64 = (const uint64_t *)src;
        size_t n = len / sizeof(uint64_t);
        for (size_t i = 0; i < n; i++) {
            d64[i] = s64[i];
        }
    } else if (((d_addr | s_addr | len) & 3U) == 0U) {
        volatile uint32_t *d32 = (volatile uint32_t *)dst;
        const uint32_t *s32 = (const uint32_t *)src;
        size_t n = len / sizeof(uint32_t);
        for (size_t i = 0; i < n; i++) {
            d32[i] = s32[i];
        }
    } else {
        volatile uint8_t *d8 = (volatile uint8_t *)dst;
        const uint8_t *s8 = (const uint8_t *)src;
        for (size_t i = 0; i < len; i++) {
            d8[i] = s8[i];
        }
    }
    pcct_mmio_barrier();
}

static void *uefi_pcct_alloc_buf(void *ctx, size_t size) {
    (void)ctx;
    if (BS == NULL || BS->AllocatePool == NULL || size == 0U) {
        return NULL;
    }
    void *buf = NULL;
    efi_status_t st = BS->AllocatePool(EfiBootServicesData, (uintn_t)size, &buf);
    if (EFI_ERROR(st)) {
        return NULL;
    }
    return buf;
}

static void uefi_pcct_free_buf(void *ctx, void *buf) {
    (void)ctx;
    if (BS != NULL && BS->FreePool != NULL && buf != NULL) {
        BS->FreePool(buf);
    }
}

static void uefi_pcct_read_phys(void *ctx, uint64_t phys_addr, void *dst, size_t len) {
    (void)ctx;
#ifdef UNIT_TEST
    if (g_test_phys_buf != NULL &&
        phys_addr >= g_test_phys_base &&
        len <= g_test_phys_len &&
        phys_addr - g_test_phys_base <= g_test_phys_len - len) {
        pcct_copy_from_uc(
            dst,
            (const volatile void *)(g_test_phys_buf + (size_t)(phys_addr - g_test_phys_base)),
            len
        );
    } else {
        memset(dst, 0, len);
    }
#else
    pcct_copy_from_uc(dst, (const volatile void *)(uintptr_t)phys_addr, len);
#endif
}

static void uefi_pcct_write_phys(void *ctx, uint64_t phys_addr, const void *src, size_t len) {
    (void)ctx;
#ifdef UNIT_TEST
    if (g_test_phys_buf != NULL &&
        phys_addr >= g_test_phys_base &&
        len <= g_test_phys_len &&
        phys_addr - g_test_phys_base <= g_test_phys_len - len) {
        pcct_copy_to_uc(
            (volatile void *)(g_test_phys_buf + (size_t)(phys_addr - g_test_phys_base)),
            src,
            len
        );
    }
#else
    pcct_copy_to_uc((volatile void *)(uintptr_t)phys_addr, src, len);
#endif
}

static efi_status_t uefi_pcct_free_pages(void *ctx, uint64_t base, uint64_t num_pages) {
    (void)ctx;
    if (BS == NULL || BS->FreePages == NULL) {
        return EFI_UNSUPPORTED;
    }
    return BS->FreePages((efi_physical_address_t)base, (uintn_t)num_pages);
}

static efi_status_t uefi_pcct_alloc_pages(
    void *ctx,
    efi_allocate_type_t alloc_type,
    efi_memory_type_t mem_type,
    uint64_t num_pages,
    uint64_t *inout_addr
) {
    (void)ctx;
    if (BS == NULL || BS->AllocatePages == NULL || inout_addr == NULL) {
        return EFI_UNSUPPORTED;
    }
    efi_physical_address_t addr = (efi_physical_address_t)(*inout_addr);
    efi_status_t st = BS->AllocatePages(alloc_type, mem_type, (uintn_t)num_pages, &addr);
    *inout_addr = (uint64_t)addr;
    return st;
}

static hi1620_pcct_status_t uefi_pcct_query_mem_type(
    void *ctx,
    uint64_t base,
    uint64_t len,
    uint32_t *out_mem_type,
    uint64_t *out_attr
) {
    (void)ctx;
    efi_memory_descriptor_t *map = NULL;
    uintn_t map_size = 0;
    uintn_t desc_size = 0;
    if (uefi_memmap_fetch(&map, &map_size, &desc_size) != 0) {
        return HI1620_PCCT_ERR_MEMMAP_NOT_FOUND;
    }
    hi1620_pcct_status_t st = hi1620_pcct_memmap_check_range(
        map, map_size, desc_size, base, len, out_mem_type, out_attr
    );
    BS->FreePool(map);
    return st;
}

static efi_tpl_t uefi_pcct_raise_tpl(void *ctx, efi_tpl_t new_tpl) {
    (void)ctx;
    if (BS == NULL || BS->RaiseTPL == NULL) {
        return TPL_APPLICATION;
    }
    return BS->RaiseTPL(new_tpl);
}

static void uefi_pcct_restore_tpl(void *ctx, efi_tpl_t old_tpl) {
    (void)ctx;
    if (BS != NULL && BS->RestoreTPL != NULL) {
        BS->RestoreTPL(old_tpl);
    }
}

static efi_status_t uefi_pcct_gcd_get_desc(
    void *ctx,
    uint64_t base,
    EFI_GCD_MEMORY_SPACE_DESCRIPTOR *out_desc
) {
    EFI_DXE_SERVICES *ds = (EFI_DXE_SERVICES *)ctx;
    if (ds == NULL ||
        ds->Hdr.HeaderSize < offsetof(EFI_DXE_SERVICES, GetMemorySpaceDescriptor) + sizeof(void *) ||
        ds->GetMemorySpaceDescriptor == NULL) {
        return EFI_UNSUPPORTED;
    }
    return ds->GetMemorySpaceDescriptor((efi_physical_address_t)base, out_desc);
}

static efi_status_t uefi_pcct_gcd_set_caps(
    void *ctx,
    uint64_t base,
    uint64_t len,
    uint64_t caps
) {
    EFI_DXE_SERVICES *ds = (EFI_DXE_SERVICES *)ctx;
    if (ds == NULL ||
        ds->Hdr.HeaderSize < offsetof(EFI_DXE_SERVICES, SetMemorySpaceCapabilities) + sizeof(void *) ||
        ds->SetMemorySpaceCapabilities == NULL) {
        return EFI_UNSUPPORTED;
    }
    return ds->SetMemorySpaceCapabilities((efi_physical_address_t)base, len, caps);
}

static efi_status_t uefi_pcct_gcd_set_attrs(
    void *ctx,
    uint64_t base,
    uint64_t len,
    uint64_t attrs
) {
    EFI_DXE_SERVICES *ds = (EFI_DXE_SERVICES *)ctx;
    if (ds == NULL ||
        ds->Hdr.HeaderSize < offsetof(EFI_DXE_SERVICES, SetMemorySpaceAttributes) + sizeof(void *) ||
        ds->SetMemorySpaceAttributes == NULL) {
        return EFI_UNSUPPORTED;
    }
    return ds->SetMemorySpaceAttributes((efi_physical_address_t)base, len, attrs);
}

static const char *pcct_target_type_name(uint32_t mem_type) {
    if (mem_type == (uint32_t)EfiRuntimeServicesData) {
        return "EfiRuntimeServicesData";
    }
    if (mem_type == (uint32_t)EfiMemoryMappedIO) {
        return "EfiMemoryMappedIO";
    }
    if (mem_type == (uint32_t)EfiReservedMemoryType) {
        return "EfiReservedMemoryType";
    }
    if (mem_type == (uint32_t)EfiACPIMemoryNVS) {
        return "EfiACPIMemoryNVS";
    }
    return "other";
}

static void patch_subspace_shmem_in_place(uint32_t subspace_id, uint64_t base, uint64_t len) {
    uint8_t *buf = (uint8_t *)uefi_pcct_alloc_buf(NULL, (size_t)len);
    if (buf == NULL) {
        log_warn("fix_hi1620_pcct: failed to allocate %llu-byte shmem buffer for subspace %u\n",
                 (unsigned long long)len, (unsigned)subspace_id);
        return;
    }

    uefi_pcct_read_phys(NULL, base, buf, (size_t)len);

    hi1620_pcct_shmem_report_t rep;
    hi1620_pcct_status_t st = hi1620_pcct_patch_shmem(buf, (size_t)len, subspace_id, &rep);
    if (st != HI1620_PCCT_OK) {
        log_warn("fix_hi1620_pcct: subspace %u shmem patch error: %s\n",
                 (unsigned)subspace_id, hi1620_pcct_status_str(st));
    } else if (rep.modified) {
        uefi_pcct_write_phys(NULL, base, buf, (size_t)len);
        log_info("fix_hi1620_pcct: patched subspace %u shmem [0x%016llx, +0x%llx) "
                 "(status_complete=%d, lowest_nl_fixes=%zu, guaranteed_fixes=%zu)\n",
                 (unsigned)subspace_id,
                 (unsigned long long)base,
                 (unsigned long long)len,
                 rep.status_complete_set ? 1 : 0,
                 rep.lowest_nonlinear_fixes,
                 rep.guaranteed_perf_fixes);
    } else if (!rep.signature_matched) {
        log_verbose("fix_hi1620_pcct: subspace %u shmem signature not 0x%08x; left untouched\n",
                    (unsigned)subspace_id,
                    (unsigned)(HI1620_PCCT_SHMEM_SIG_BASE | (subspace_id & 0xFFU)));
    }

    uefi_pcct_free_buf(NULL, buf);
}

static bool find_acpi_table_by_key(
    EFI_ACPI_SDT_PROTOCOL *acpi_sdt,
    uintn_t target_key,
    EFI_ACPI_SDT_HEADER **out_hdr
) {
    for (uintn_t idx = 0; idx < HI1620_PCCT_MAX_SCAN; idx++) {
        EFI_ACPI_SDT_HEADER *table = NULL;
        EFI_ACPI_TABLE_VERSION version = 0;
        uintn_t key = 0;
        efi_status_t st = acpi_sdt->GetAcpiTable(idx, &table, &version, &key);
        if (st == EFI_NOT_FOUND || EFI_ERROR(st)) {
            break;
        }
        if (table != NULL && key == target_key) {
            if (out_hdr != NULL) {
                *out_hdr = table;
            }
            return true;
        }
    }
    return false;
}

static int patch_ssdt_psd_tables(boot_context_t *ctx) {
    const EFI_ACPI_SDT_HEADER *madt_hdr = NULL;
    uintn_t ssdt_keys[HI1620_PCCT_MAX_SSDTS];
    size_t ssdt_count = 0U;

    for (uintn_t idx = 0; idx < HI1620_PCCT_MAX_SCAN; idx++) {
        EFI_ACPI_SDT_HEADER *table = NULL;
        EFI_ACPI_TABLE_VERSION version = 0;
        uintn_t key = 0;
        efi_status_t st = ctx->acpi_sdt->GetAcpiTable(idx, &table, &version, &key);
        if (st == EFI_NOT_FOUND) {
            break;
        }
        if (EFI_ERROR(st)) {
            log_warn("fix_hi1620_pcct: GetAcpiTable(%llu) failed during MADT/SSDT scan: 0x%016llx\n",
                     (unsigned long long)idx, (unsigned long long)st);
            return 0;
        }
        if (table == NULL) {
            continue;
        }
        if (table->Signature == EFI_ACPI_SIG_APIC && madt_hdr == NULL) {
            madt_hdr = table;
        } else if (table->Signature == EFI_ACPI_SIG_SSDT &&
                   ssdt_count < HI1620_PCCT_MAX_SSDTS) {
            ssdt_keys[ssdt_count++] = key;
        }
    }

    if (madt_hdr == NULL || ssdt_count == 0U) {
        log_verbose("fix_hi1620_pcct: MADT or SSDT absent; skipping _PSD NumProcessors patch\n");
        return 0;
    }
    if (madt_hdr->Length < HI1620_MADT_HEADER_SIZE ||
        madt_hdr->Length > HI1620_PCCT_MAX_TABLE_LEN) {
        log_warn("fix_hi1620_pcct: MADT length %u out of range; skipping _PSD patch\n",
                 (unsigned)madt_hdr->Length);
        return 0;
    }

    uint32_t active_cpus = 0U;
    hi1620_pcct_status_t mst = hi1620_madt_count_enabled_cpus(
        (const uint8_t *)madt_hdr, (size_t)madt_hdr->Length, &active_cpus
    );
    if (mst != HI1620_PCCT_OK || active_cpus == 0U || active_cpus > 255U) {
        log_warn("fix_hi1620_pcct: MADT CPU count unusable (status=%s, cpus=%u); skipping _PSD patch\n",
                 hi1620_pcct_status_str(mst), (unsigned)active_cpus);
        return 0;
    }

    size_t total_psd_patched = 0U;
    size_t total_ssdts_replaced = 0U;

    for (size_t i = 0; i < ssdt_count; i++) {
        EFI_ACPI_SDT_HEADER *ssdt_hdr = NULL;
        if (!find_acpi_table_by_key(ctx->acpi_sdt, ssdt_keys[i], &ssdt_hdr) ||
            ssdt_hdr == NULL || ssdt_hdr->Signature != EFI_ACPI_SIG_SSDT) {
            continue;
        }
        if (ssdt_hdr->Length < sizeof(EFI_ACPI_SDT_HEADER) ||
            ssdt_hdr->Length > HI1620_PCCT_MAX_SSDT_LEN) {
            log_verbose("fix_hi1620_pcct: skipping SSDT key=0x%llx with length %u\n",
                        (unsigned long long)ssdt_keys[i], (unsigned)ssdt_hdr->Length);
            continue;
        }

        size_t ssdt_len = (size_t)ssdt_hdr->Length;
        uint8_t *patched = (uint8_t *)uefi_pcct_alloc_buf(NULL, ssdt_len);
        if (patched == NULL) {
            log_warn("fix_hi1620_pcct: AllocatePool(%zu) failed for SSDT _PSD patch\n", ssdt_len);
            continue;
        }
        memcpy(patched, ssdt_hdr, ssdt_len);

        size_t patched_cnt = 0U;
        hi1620_pcct_status_t sst = hi1620_ssdt_patch_psd_num_procs(
            patched, ssdt_len, active_cpus, &patched_cnt
        );
        if (sst != HI1620_PCCT_OK || patched_cnt == 0U) {
            uefi_pcct_free_buf(NULL, patched);
            continue;
        }

        uint8_t *orig_backup = (uint8_t *)uefi_pcct_alloc_buf(NULL, ssdt_len);
        if (orig_backup == NULL) {
            log_warn("fix_hi1620_pcct: AllocatePool(%zu) failed for SSDT backup\n", ssdt_len);
            uefi_pcct_free_buf(NULL, patched);
            continue;
        }
        memcpy(orig_backup, ssdt_hdr, ssdt_len);

        efi_status_t ret = ctx->acpi_table->UninstallAcpiTable(ctx->acpi_table, ssdt_keys[i]);
        if (EFI_ERROR(ret)) {
            log_warn("fix_hi1620_pcct: UninstallAcpiTable(SSDT key=0x%016llx) failed: 0x%016llx\n",
                     (unsigned long long)ssdt_keys[i], (unsigned long long)ret);
            uefi_pcct_free_buf(NULL, orig_backup);
            uefi_pcct_free_buf(NULL, patched);
            continue;
        }

        uintn_t new_key = 0;
        ret = ctx->acpi_table->InstallAcpiTable(
            ctx->acpi_table, patched, (uintn_t)ssdt_len, &new_key
        );
        if (EFI_ERROR(ret)) {
            log_error("fix_hi1620_pcct: InstallAcpiTable(patched SSDT) failed: 0x%016llx\n",
                      (unsigned long long)ret);
            uintn_t rb_key = 0;
            efi_status_t rb_ret = ctx->acpi_table->InstallAcpiTable(
                ctx->acpi_table, orig_backup, (uintn_t)ssdt_len, &rb_key
            );
            if (EFI_ERROR(rb_ret)) {
                log_error("fix_hi1620_pcct: rollback InstallAcpiTable(orig SSDT) failed: 0x%016llx\n",
                          (unsigned long long)rb_ret);
            }
            uefi_pcct_free_buf(NULL, orig_backup);
            uefi_pcct_free_buf(NULL, patched);
            return -1;
        }

        uefi_pcct_free_buf(NULL, orig_backup);
        uefi_pcct_free_buf(NULL, patched);
        total_psd_patched += patched_cnt;
        total_ssdts_replaced++;
    }

    if (total_psd_patched > 0U) {
        log_info("fix_hi1620_pcct: patched %zu SSDT _PSD NumProcessors -> %u across %zu SSDT(s)\n",
                 total_psd_patched, (unsigned)active_cpus, total_ssdts_replaced);
    }
    return 0;
}

static fix_status_t fallback_uninstall_pcct(boot_context_t *ctx, const char *reason) {
    log_warn("fix_hi1620_pcct: %s; falling back to uninstalling PCCT to prevent MEMORY_MANAGEMENT BSOD\n",
             reason != NULL ? reason : "repair failed");

    size_t uninstalled = 0;
    if (uefi_acpi_uninstall_by_sig(ctx->acpi_sdt, ctx->acpi_table, EFI_ACPI_SIG_PCCT,
                                   "fix_hi1620_pcct", &uninstalled) != 0) {
        log_error("fix_hi1620_pcct: fallback uninstall of PCCT failed\n");
        return FIX_STATUS_FAILED;
    }

    ctx->has_pcct = false;
    log_warn("fix_hi1620_pcct: fallback uninstalled %zu PCCT table(s)\n", uninstalled);
    return FIX_STATUS_OK;
}

static fix_probe_t fix_hi1620_pcct_probe(boot_context_t *ctx, const char **reason) {
    if (ctx == NULL) {
        if (reason != NULL) {
            *reason = "invalid boot context";
        }
        return FIX_PROBE_ERROR;
    }

    if (!boot_context_is_hi1620(ctx)) {
        if (reason != NULL) {
            *reason = "not Hi1620";
        }
        return FIX_PROBE_SKIP;
    }

    if (!ctx->has_pcct) {
        if (reason != NULL) {
            *reason = "PCCT not present";
        }
        return FIX_PROBE_SKIP;
    }

    if (ctx->acpi_table == NULL ||
        ctx->acpi_table->UninstallAcpiTable == NULL ||
        ctx->acpi_table->InstallAcpiTable == NULL ||
        ctx->acpi_sdt == NULL ||
        ctx->acpi_sdt->GetAcpiTable == NULL) {
        if (reason != NULL) {
            *reason = "ACPI protocols unavailable";
        }
        return FIX_PROBE_SKIP;
    }

    return FIX_PROBE_APPLY;
}

static fix_status_t fix_hi1620_pcct_apply(boot_context_t *ctx) {
    if (ctx == NULL ||
        ctx->acpi_table == NULL ||
        ctx->acpi_table->UninstallAcpiTable == NULL ||
        ctx->acpi_table->InstallAcpiTable == NULL ||
        ctx->acpi_sdt == NULL ||
        ctx->acpi_sdt->GetAcpiTable == NULL) {
        log_error("fix_hi1620_pcct: invalid boot context or ACPI protocols unavailable\n");
        return FIX_STATUS_FAILED;
    }

    /* Locate PCCT table(s) via ACPI SDT protocol. */
    EFI_ACPI_SDT_HEADER *orig_hdr = NULL;
    uintn_t old_key = 0;
    size_t pcct_count = 0;

    for (uintn_t idx = 0; idx < HI1620_PCCT_MAX_SCAN; idx++) {
        EFI_ACPI_SDT_HEADER *table = NULL;
        EFI_ACPI_TABLE_VERSION version = 0;
        uintn_t key = 0;
        efi_status_t st = ctx->acpi_sdt->GetAcpiTable(idx, &table, &version, &key);
        if (st == EFI_NOT_FOUND) {
            break;
        }
        if (EFI_ERROR(st)) {
            log_error("fix_hi1620_pcct: GetAcpiTable(%llu) failed: 0x%016llx\n",
                      (unsigned long long)idx, (unsigned long long)st);
            return FIX_STATUS_FAILED;
        }
        if (table == NULL || table->Signature != EFI_ACPI_SIG_PCCT) {
            continue;
        }
        if (pcct_count == 0U) {
            orig_hdr = table;
            old_key = key;
        }
        pcct_count++;
    }

    if (pcct_count == 0U || orig_hdr == NULL) {
        ctx->has_pcct = false;
        log_info("fix_hi1620_pcct: no PCCT table found\n");
        return FIX_STATUS_SKIPPED;
    }

    if (pcct_count > 1U) {
        return fallback_uninstall_pcct(ctx, "multiple PCCT tables present");
    }

    if (orig_hdr->Length < sizeof(EFI_ACPI_SDT_HEADER) ||
        orig_hdr->Length > HI1620_PCCT_MAX_TABLE_LEN) {
        return fallback_uninstall_pcct(ctx, "PCCT length out of supported range");
    }

    if (BS == NULL || BS->AllocatePool == NULL || BS->FreePool == NULL ||
        BS->FreePages == NULL || BS->AllocatePages == NULL) {
        return fallback_uninstall_pcct(ctx, "required UEFI BootServices unavailable");
    }

    size_t tbl_len = (size_t)orig_hdr->Length;
    uint8_t *patched = NULL;
    efi_status_t ret = BS->AllocatePool(EfiBootServicesData, (uintn_t)tbl_len, (void **)&patched);
    if (EFI_ERROR(ret) || patched == NULL) {
        log_error("fix_hi1620_pcct: AllocatePool(%zu) failed: 0x%016llx\n",
                  tbl_len, (unsigned long long)ret);
        return fallback_uninstall_pcct(ctx, "failed to allocate PCCT patch buffer");
    }

    memcpy(patched, orig_hdr, tbl_len);

    hi1620_pcct_patch_report_t patch_report;
    hi1620_pcct_status_t pst = hi1620_pcct_patch_in_place(patched, tbl_len, &patch_report);
    if (pst != HI1620_PCCT_OK) {
        BS->FreePool(patched);
        log_warn("fix_hi1620_pcct: PCCT validation/patch failed (%s)\n",
                 hi1620_pcct_status_str(pst));
        return fallback_uninstall_pcct(ctx, hi1620_pcct_status_str(pst));
    }

    hi1620_pcct_mem_ops_t mem_ops;
    memset(&mem_ops, 0, sizeof(mem_ops));
    mem_ops.alloc_buf = uefi_pcct_alloc_buf;
    mem_ops.free_buf = uefi_pcct_free_buf;
    mem_ops.read_phys = uefi_pcct_read_phys;
    mem_ops.write_phys = uefi_pcct_write_phys;
    mem_ops.free_pages = uefi_pcct_free_pages;
    mem_ops.alloc_pages = uefi_pcct_alloc_pages;
    mem_ops.query_mem_type = uefi_pcct_query_mem_type;
    if (BS->RaiseTPL != NULL && BS->RestoreTPL != NULL) {
        mem_ops.raise_tpl = uefi_pcct_raise_tpl;
        mem_ops.restore_tpl = uefi_pcct_restore_tpl;
    }

    bool have_dxe_set_attrs = false;
    if (ctx->dxe_services != NULL &&
        ctx->dxe_services->Hdr.Signature == EFI_DXE_SERVICES_SIGNATURE) {
        if (ctx->dxe_services->Hdr.HeaderSize >=
                offsetof(EFI_DXE_SERVICES, GetMemorySpaceDescriptor) + sizeof(void *) &&
            ctx->dxe_services->GetMemorySpaceDescriptor != NULL) {
            mem_ops.ctx = ctx->dxe_services;
            mem_ops.gcd_get_desc = uefi_pcct_gcd_get_desc;
        }
        if (ctx->dxe_services->Hdr.HeaderSize >=
                offsetof(EFI_DXE_SERVICES, SetMemorySpaceAttributes) + sizeof(void *) &&
            ctx->dxe_services->SetMemorySpaceAttributes != NULL) {
            mem_ops.ctx = ctx->dxe_services;
            mem_ops.gcd_set_attrs = uefi_pcct_gcd_set_attrs;
            have_dxe_set_attrs = true;
        }
        if (ctx->dxe_services->Hdr.HeaderSize >=
                offsetof(EFI_DXE_SERVICES, SetMemorySpaceCapabilities) + sizeof(void *) &&
            ctx->dxe_services->SetMemorySpaceCapabilities != NULL) {
            mem_ops.ctx = ctx->dxe_services;
            mem_ops.gcd_set_caps = uefi_pcct_gcd_set_caps;
        }
    }

    size_t retyped_count = 0U;
    size_t attrs_applied_count = 0U;
    for (size_t i = 0; i < patch_report.type2_count; i++) {
        uint64_t base = patch_report.subspaces[i].base_address;
        uint64_t len = patch_report.subspaces[i].address_length;
        uint32_t sub_idx = patch_report.subspaces[i].subtable_index;
        hi1620_pcct_retype_report_t retype_report;

        hi1620_pcct_status_t rst = hi1620_pcct_retype_memory(base, len, &mem_ops, &retype_report);
        if (rst != HI1620_PCCT_OK) {
            log_warn("fix_hi1620_pcct: subspace %u [0x%016llx, +0x%llx) re-type failed: %s "
                     "(efi=0x%016llx, rollback_attempted=%d, rollback_ok=%d)\n",
                     (unsigned)sub_idx,
                     (unsigned long long)base,
                     (unsigned long long)len,
                     hi1620_pcct_status_str(rst),
                     (unsigned long long)retype_report.efi_status,
                     retype_report.rollback_attempted ? 1 : 0,
                     retype_report.rollback_succeeded ? 1 : 0);
            BS->FreePool(patched);
            return fallback_uninstall_pcct(ctx, "PCC subspace memory re-type failed");
        }

        if (retype_report.retyped) {
            uint32_t verified_type = 0U;
            uint64_t verified_attr = 0ULL;
            hi1620_pcct_status_t vst = uefi_pcct_query_mem_type(
                NULL, base, len, &verified_type, &verified_attr
            );
            bool attrs_clean =
                ((verified_attr & HI1620_PCCT_RT_WC_ATTRS) == HI1620_PCCT_RT_WC_ATTRS) &&
                ((verified_attr & HI1620_PCCT_CONFLICTING_CACHE_ATTRS) == 0ULL);
            bool type_ok = (verified_type == (uint32_t)EfiRuntimeServicesData ||
                            verified_type == (uint32_t)EfiMemoryMappedIO);
            bool dxe_ok = (!have_dxe_set_attrs || retype_report.attrs_applied);

            if (vst != HI1620_PCCT_OK || !type_ok || !attrs_clean || !dxe_ok) {
                log_warn("fix_hi1620_pcct: subspace %u [0x%016llx, +0x%llx) post-retype verify failed "
                         "(status=%s, type=%u, attr=0x%016llx)\n",
                         (unsigned)sub_idx,
                         (unsigned long long)base,
                         (unsigned long long)len,
                         hi1620_pcct_status_str(vst),
                         (unsigned)verified_type,
                         (unsigned long long)verified_attr);
                BS->FreePool(patched);
                return fallback_uninstall_pcct(ctx, "PCC subspace memory verification failed");
            }
            retyped_count++;
            if (retype_report.attrs_applied) {
                attrs_applied_count++;
            }
            log_info("fix_hi1620_pcct: re-typed subspace %u [0x%016llx, +0x%llx) (%llu pages) "
                     "type %u (attr=0x%016llx) -> %s (attr=0x%016llx, attrs_applied=%d)\n",
                     (unsigned)sub_idx,
                     (unsigned long long)base,
                     (unsigned long long)len,
                     (unsigned long long)retype_report.num_pages,
                     (unsigned)retype_report.original_mem_type,
                     (unsigned long long)retype_report.original_mem_attr,
                     pcct_target_type_name(verified_type),
                     (unsigned long long)verified_attr,
                     retype_report.attrs_applied ? 1 : 0);
        } else if (retype_report.already_safe) {
            if (retype_report.attrs_applied) {
                attrs_applied_count++;
            }
            log_verbose("fix_hi1620_pcct: subspace %u [0x%016llx, +0x%llx) already safe "
                        "type %u (%s, attr=0x%016llx, attrs_applied=%d)\n",
                        (unsigned)sub_idx,
                        (unsigned long long)base,
                        (unsigned long long)len,
                        (unsigned)retype_report.original_mem_type,
                        pcct_target_type_name(retype_report.original_mem_type),
                        (unsigned long long)retype_report.original_mem_attr,
                        retype_report.attrs_applied ? 1 : 0);
        }

        /* Patch PCC shared memory Status bit 0 and CPPC LowestNonlinearPerf >= LowestPerf. */
        patch_subspace_shmem_in_place(sub_idx, base, len);
    }

    uintn_t new_key = old_key;
    if (patch_report.modified) {
        ret = ctx->acpi_table->UninstallAcpiTable(ctx->acpi_table, old_key);
        if (EFI_ERROR(ret)) {
            log_error("fix_hi1620_pcct: UninstallAcpiTable(key=0x%016llx) failed: 0x%016llx\n",
                      (unsigned long long)old_key, (unsigned long long)ret);
            BS->FreePool(patched);
            return FIX_STATUS_FAILED;
        }

        new_key = 0;
        ret = ctx->acpi_table->InstallAcpiTable(
            ctx->acpi_table, patched, (uintn_t)tbl_len, &new_key
        );
        if (EFI_ERROR(ret)) {
            log_error("fix_hi1620_pcct: InstallAcpiTable(PCCT) failed: 0x%016llx "
                      "(leaving PCCT uninstalled)\n",
                      (unsigned long long)ret);
            ctx->has_pcct = false;
            BS->FreePool(patched);
            return FIX_STATUS_FAILED;
        }
    }

    BS->FreePool(patched);

    ctx->has_pcct = true;

    /* Align firmware SSDT _PSD.NumProcessors with actual MADT enabled CPU count. */
    if (patch_ssdt_psd_tables(ctx) != 0) {
        return FIX_STATUS_FAILED;
    }

    log_ok("fix_hi1620_pcct: repaired PCCT (subspace 0x%016llx +0x%llx, retyped=%zu, "
           "attrs_applied=%zu, reserved_cleared=%d, gas_fixes=%zu, latency_fixes=%zu, key=0x%llx)\n",
           (unsigned long long)patch_report.base_address,
           (unsigned long long)patch_report.address_length,
           retyped_count,
           attrs_applied_count,
           patch_report.reserved_cleared ? 1 : 0,
           patch_report.gas_access_width_fixes,
           patch_report.cmd_latency_fixes,
           (unsigned long long)new_key);
    return FIX_STATUS_OK;
}

const fix_module_t g_fix_hi1620_pcct = {
    .name            = "hi1620-pcct",
    .description     = "Repair Hi1620 ACPI PCCT/CPPC tables and re-type PCC subspace to WC RuntimeData",
    .phase           = PHASE_ACPI_TABLES,
    .priority        = 10,
    .default_enabled = true,
    .probe           = fix_hi1620_pcct_probe,
    .apply           = fix_hi1620_pcct_apply,
};
