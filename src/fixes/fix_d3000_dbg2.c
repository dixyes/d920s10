#include "core/fix.h"
#include "core/context.h"
#include "common/log.h"
#include "uefi/uefi_acpi.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define D3000_PL011_UAR0_BASE  0x28008000ULL
#define D3000_DBG2_OLD_PATH    "\\_SB_.COM0"
#define D3000_DBG2_NEW_PATH    "\\_SB_.UAR0"
#define D3000_DBG2_PATH_LEN    sizeof(D3000_DBG2_OLD_PATH)
#define D3000_DBG2_MAX_SCAN    65536U

_Static_assert(sizeof(D3000_DBG2_OLD_PATH) == sizeof(D3000_DBG2_NEW_PATH),
               "DBG2 old and new namespace paths must have identical length");

static uint8_t acpi_calc_checksum(const uint8_t *buf, size_t len) {
    uint8_t sum = 0;
    for (size_t i = 0; i < len; i++) {
        sum = (uint8_t)(sum + buf[i]);
    }
    return (uint8_t)(0U - sum);
}

/*
 * Inspect a DBG2 table for D3000 PL011 UAR0 entries whose NamespaceString is
 * "\\_SB_.COM0". If dst_buf is non-NULL (must be at least tbl_len bytes and
 * initialized with a copy of tbl), patch every matching entry in dst_buf to
 * "\\_SB_.UAR0". Returns the number of matching entries found.
 */
static size_t dbg2_scan_or_patch(const uint8_t *tbl, size_t tbl_len, uint8_t *dst_buf) {
    if (tbl == NULL || tbl_len < sizeof(EFI_ACPI_DEBUG_PORT_2_DESCRIPTION_TABLE)) {
        return 0;
    }

    EFI_ACPI_DEBUG_PORT_2_DESCRIPTION_TABLE desc;
    memcpy(&desc, tbl, sizeof(desc));

    if (desc.Header.Signature != EFI_ACPI_SIG_DBG2 ||
        desc.Header.Length < sizeof(desc) ||
        desc.Header.Length > tbl_len) {
        return 0;
    }

    size_t eff_len = (size_t)desc.Header.Length;
    size_t off = (size_t)desc.OffsetDbgDeviceInfo;
    if (off < sizeof(desc) || off > eff_len) {
        return 0;
    }
    size_t matches = 0;

    for (uint32_t i = 0; i < desc.NumberDbgDeviceInfo; i++) {
        if (off > eff_len || eff_len - off < sizeof(EFI_ACPI_DBG2_DEBUG_DEVICE_INFORMATION_STRUCT)) {
            break;
        }

        EFI_ACPI_DBG2_DEBUG_DEVICE_INFORMATION_STRUCT ddi;
        memcpy(&ddi, tbl + off, sizeof(ddi));

        if (ddi.Length < sizeof(ddi) || (size_t)ddi.Length > eff_len - off) {
            break;
        }

        if (ddi.PortType == EFI_ACPI_DBG2_PORT_TYPE_SERIAL &&
            ddi.PortSubtype == EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_ARM_PL011_UART &&
            ddi.NumberofGenericAddressRegisters >= 1U &&
            ddi.BaseAddressRegisterOffset >= sizeof(ddi) &&
            (size_t)ddi.BaseAddressRegisterOffset + sizeof(EFI_ACPI_GAS) <= (size_t)ddi.Length &&
            ddi.NameSpaceStringOffset >= sizeof(ddi) &&
            (size_t)ddi.NameSpaceStringLength >= D3000_DBG2_PATH_LEN &&
            (size_t)ddi.NameSpaceStringOffset + (size_t)ddi.NameSpaceStringLength <= (size_t)ddi.Length) {
            EFI_ACPI_GAS gas;
            memcpy(&gas, tbl + off + ddi.BaseAddressRegisterOffset, sizeof(gas));

            size_t ns_pos = off + (size_t)ddi.NameSpaceStringOffset;
            if (gas.AddressSpaceId == EFI_ACPI_GAS_SYSTEM_MEMORY &&
                gas.Address == D3000_PL011_UAR0_BASE &&
                memcmp(tbl + ns_pos, D3000_DBG2_OLD_PATH, D3000_DBG2_PATH_LEN) == 0) {
                if (dst_buf != NULL) {
                    memcpy(dst_buf + ns_pos, D3000_DBG2_NEW_PATH, D3000_DBG2_PATH_LEN);
                }
                matches++;
            }
        }

        off += (size_t)ddi.Length;
    }

    return matches;
}

static bool find_target_dbg2(
    EFI_ACPI_SDT_PROTOCOL *acpi_sdt,
    EFI_ACPI_SDT_HEADER **out_hdr,
    uintn_t *out_key
) {
    if (acpi_sdt == NULL || acpi_sdt->GetAcpiTable == NULL) {
        return false;
    }

    for (uintn_t idx = 0; idx < D3000_DBG2_MAX_SCAN; idx++) {
        EFI_ACPI_SDT_HEADER *table = NULL;
        EFI_ACPI_TABLE_VERSION version = 0;
        uintn_t key = 0;

        efi_status_t ret = acpi_sdt->GetAcpiTable(idx, &table, &version, &key);
        if (EFI_ERROR(ret)) {
            break;
        }
        if (table == NULL || table->Signature != EFI_ACPI_SIG_DBG2) {
            continue;
        }
        if (table->Length < sizeof(EFI_ACPI_DEBUG_PORT_2_DESCRIPTION_TABLE)) {
            continue;
        }

        if (dbg2_scan_or_patch((const uint8_t *)table, (size_t)table->Length, NULL) > 0) {
            if (out_hdr != NULL) {
                *out_hdr = table;
            }
            if (out_key != NULL) {
                *out_key = key;
            }
            return true;
        }
    }

    return false;
}

static fix_probe_t fix_d3000_dbg2_probe(boot_context_t *ctx, const char **reason) {
    if (ctx == NULL) {
        if (reason != NULL) {
            *reason = "invalid boot context";
        }
        return FIX_PROBE_ERROR;
    }

    if (!boot_context_is_d3000(ctx)) {
        if (reason != NULL) {
            *reason = "not Phytium D3000";
        }
        return FIX_PROBE_SKIP;
    }

    if (!ctx->has_dbg2) {
        if (reason != NULL) {
            *reason = "DBG2 not present";
        }
        return FIX_PROBE_SKIP;
    }

    if (ctx->acpi_table == NULL ||
        ctx->acpi_table->UninstallAcpiTable == NULL ||
        ctx->acpi_table->InstallAcpiTable == NULL ||
        ctx->acpi_sdt == NULL ||
        ctx->acpi_sdt->GetAcpiTable == NULL ||
        BS == NULL || BS->AllocatePool == NULL || BS->FreePool == NULL) {
        if (reason != NULL) {
            *reason = "ACPI protocols unavailable";
        }
        return FIX_PROBE_SKIP;
    }

    if (!find_target_dbg2(ctx->acpi_sdt, NULL, NULL)) {
        if (reason != NULL) {
            *reason = "DBG2 does not need UAR0 namepath fix";
        }
        return FIX_PROBE_SKIP;
    }

    return FIX_PROBE_APPLY;
}

static fix_status_t fix_d3000_dbg2_apply(boot_context_t *ctx) {
    if (ctx == NULL ||
        ctx->acpi_table == NULL ||
        ctx->acpi_table->UninstallAcpiTable == NULL ||
        ctx->acpi_table->InstallAcpiTable == NULL ||
        ctx->acpi_sdt == NULL ||
        ctx->acpi_sdt->GetAcpiTable == NULL ||
        BS == NULL || BS->AllocatePool == NULL || BS->FreePool == NULL) {
        log_error("fix_d3000_dbg2: required UEFI/ACPI protocols unavailable\n");
        return FIX_STATUS_FAILED;
    }

    EFI_ACPI_SDT_HEADER *orig_hdr = NULL;
    uintn_t old_key = 0;
    if (!find_target_dbg2(ctx->acpi_sdt, &orig_hdr, &old_key)) {
        log_info("fix_d3000_dbg2: no matching DBG2 entry found\n");
        return FIX_STATUS_SKIPPED;
    }

    size_t tbl_len = (size_t)orig_hdr->Length;
    uint8_t *patched = NULL;
    efi_status_t ret = BS->AllocatePool(EfiBootServicesData, (uintn_t)tbl_len, (void **)&patched);
    if (EFI_ERROR(ret) || patched == NULL) {
        log_error("fix_d3000_dbg2: AllocatePool(%zu) failed: 0x%016llx\n",
                  tbl_len, (unsigned long long)ret);
        return FIX_STATUS_FAILED;
    }

    uint8_t *backup = NULL;
    ret = BS->AllocatePool(EfiBootServicesData, (uintn_t)tbl_len, (void **)&backup);
    if (EFI_ERROR(ret) || backup == NULL) {
        BS->FreePool(patched);
        log_error("fix_d3000_dbg2: AllocatePool(%zu) failed: 0x%016llx\n",
                  tbl_len, (unsigned long long)ret);
        return FIX_STATUS_FAILED;
    }

    memcpy(backup, orig_hdr, tbl_len);
    memcpy(patched, orig_hdr, tbl_len);

    size_t count = dbg2_scan_or_patch(backup, tbl_len, patched);
    if (count == 0) {
        BS->FreePool(backup);
        BS->FreePool(patched);
        return FIX_STATUS_SKIPPED;
    }

    patched[9] = 0;
    patched[9] = acpi_calc_checksum(patched, tbl_len);

    ret = ctx->acpi_table->UninstallAcpiTable(ctx->acpi_table, old_key);
    if (EFI_ERROR(ret)) {
        log_error("fix_d3000_dbg2: UninstallAcpiTable(key=0x%016llx) failed: 0x%016llx\n",
                  (unsigned long long)old_key, (unsigned long long)ret);
        BS->FreePool(backup);
        BS->FreePool(patched);
        return FIX_STATUS_FAILED;
    }

    uintn_t new_key = 0;
    ret = ctx->acpi_table->InstallAcpiTable(ctx->acpi_table, patched, (uintn_t)tbl_len, &new_key);
    if (EFI_ERROR(ret)) {
        log_error("fix_d3000_dbg2: InstallAcpiTable(DBG2) failed: 0x%016llx\n",
                  (unsigned long long)ret);
        uintn_t rb_key = 0;
        efi_status_t rb_ret = ctx->acpi_table->InstallAcpiTable(
            ctx->acpi_table, backup, (uintn_t)tbl_len, &rb_key
        );
        if (EFI_ERROR(rb_ret)) {
            log_warn("fix_d3000_dbg2: rollback InstallAcpiTable failed: 0x%016llx\n",
                     (unsigned long long)rb_ret);
            ctx->has_dbg2 = false;
        }
        BS->FreePool(backup);
        BS->FreePool(patched);
        return FIX_STATUS_FAILED;
    }

    BS->FreePool(backup);
    BS->FreePool(patched);

    log_ok("fix_d3000_dbg2: patched %zu DBG2 entry/entries (%s -> %s, key=0x%llx)\n",
           count, D3000_DBG2_OLD_PATH, D3000_DBG2_NEW_PATH, (unsigned long long)new_key);
    return FIX_STATUS_OK;
}

const fix_module_t g_fix_d3000_dbg2 = {
    .name            = "d3000-dbg2",
    .description     = "Fix Phytium D3000 ACPI DBG2 PL011 UAR0 namepath",
    .phase           = PHASE_ACPI_TABLES,
    .priority        = 20,
    .default_enabled = true,
    .probe           = fix_d3000_dbg2_probe,
    .apply           = fix_d3000_dbg2_apply,
};
