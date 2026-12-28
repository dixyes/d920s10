#include "core/fix.h"
#include "core/context.h"
#include "common/log.h"
#include "hi1620/hob_ddrc.h"
#include "uefi/uefi_acpi.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define PCCT_MAX_SCAN_ITERATIONS 65536U

static fix_probe_t fix_hi1620_pcct_probe(boot_context_t *ctx, const char **reason) {
    if (ctx == NULL) {
        if (reason != NULL) {
            *reason = "invalid boot context";
        }
        return FIX_PROBE_ERROR;
    }

    if ((ctx->midr_el1 & HI1620_MIDR_MASK) != HI1620_MIDR_VALUE) {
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

    if (ctx->acpi_table == NULL || ctx->acpi_sdt == NULL) {
        if (reason != NULL) {
            *reason = "ACPI protocols unavailable";
        }
        return FIX_PROBE_SKIP;
    }

    return FIX_PROBE_APPLY;
}

static fix_status_t fix_hi1620_pcct_apply(boot_context_t *ctx) {
    if (ctx == NULL ||
        ctx->acpi_table == NULL || ctx->acpi_table->UninstallAcpiTable == NULL ||
        ctx->acpi_sdt == NULL || ctx->acpi_sdt->GetAcpiTable == NULL) {
        log_error("fix_hi1620_pcct: ACPI protocols unavailable\n");
        return FIX_STATUS_FAILED;
    }

    uintn_t idx = 0;
    size_t uninstalled = 0;
    bool have_last_uninstalled_key = false;
    uintn_t last_uninstalled_key = 0;

    for (uintn_t iter = 0; iter < PCCT_MAX_SCAN_ITERATIONS; iter++) {
        EFI_ACPI_SDT_HEADER *table = NULL;
        EFI_ACPI_TABLE_VERSION version = 0;
        uintn_t key = 0;

        efi_status_t ret = ctx->acpi_sdt->GetAcpiTable(idx, &table, &version, &key);
        if (ret == EFI_NOT_FOUND) {
            break;
        }
        if (EFI_ERROR(ret)) {
            log_error("fix_hi1620_pcct: GetAcpiTable(%llu) failed: 0x%016llx\n",
                      (unsigned long long)idx, (unsigned long long)ret);
            return FIX_STATUS_FAILED;
        }
        if (table == NULL) {
            idx++;
            continue;
        }

        char sig[5];
        memcpy(sig, &table->Signature, 4);
        sig[4] = '\0';
        log_verbose("fix_hi1620_pcct: table[%llu] = \"%s\" (key=0x%llx)\n",
                    (unsigned long long)idx, sig, (unsigned long long)key);

        if (table->Signature == EFI_ACPI_SIG_PCCT) {
            if (have_last_uninstalled_key && key == last_uninstalled_key) {
                log_error("fix_hi1620_pcct: PCCT key 0x%016llx still present after uninstall\n",
                          (unsigned long long)key);
                return FIX_STATUS_FAILED;
            }

            log_info("fix_hi1620_pcct: uninstalling PCCT at index %llu (key=0x%llx)\n",
                     (unsigned long long)idx, (unsigned long long)key);
            ret = ctx->acpi_table->UninstallAcpiTable(ctx->acpi_table, key);
            if (EFI_ERROR(ret)) {
                log_error("fix_hi1620_pcct: UninstallAcpiTable(key=0x%016llx) failed: 0x%016llx\n",
                          (unsigned long long)key, (unsigned long long)ret);
                return FIX_STATUS_FAILED;
            }

            uninstalled++;
            have_last_uninstalled_key = true;
            last_uninstalled_key = key;
            /* Do not increment idx: subsequent tables shift down after removal. */
            continue;
        }

        idx++;
    }

    ctx->has_pcct = false;

    if (uninstalled == 0) {
        log_info("fix_hi1620_pcct: no PCCT table found\n");
        return FIX_STATUS_SKIPPED;
    }

    log_ok("fix_hi1620_pcct: uninstalled %zu PCCT table(s)\n", uninstalled);
    return FIX_STATUS_OK;
}

const fix_module_t g_fix_hi1620_pcct = {
    .name            = "hi1620-pcct",
    .description     = "Uninstall Hi1620 ACPI PCCT table",
    .phase           = PHASE_ACPI_TABLES,
    .priority        = 10,
    .default_enabled = true,
    .probe           = fix_hi1620_pcct_probe,
    .apply           = fix_hi1620_pcct_apply,
};
