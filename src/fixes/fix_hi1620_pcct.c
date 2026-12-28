#include "core/fix.h"
#include "core/context.h"
#include "common/log.h"
#include "uefi/uefi_acpi.h"
#include "uefi/uefi_helpers.h"

#include <stddef.h>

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

    if (ctx->acpi_table == NULL || ctx->acpi_table->UninstallAcpiTable == NULL ||
        ctx->acpi_sdt == NULL || ctx->acpi_sdt->GetAcpiTable == NULL) {
        if (reason != NULL) {
            *reason = "ACPI protocols unavailable";
        }
        return FIX_PROBE_SKIP;
    }

    return FIX_PROBE_APPLY;
}

static fix_status_t fix_hi1620_pcct_apply(boot_context_t *ctx) {
    if (ctx == NULL) {
        log_error("fix_hi1620_pcct: invalid boot context\n");
        return FIX_STATUS_FAILED;
    }

    size_t uninstalled = 0;
    if (uefi_acpi_uninstall_by_sig(ctx->acpi_sdt, ctx->acpi_table, EFI_ACPI_SIG_PCCT,
                                   "fix_hi1620_pcct", &uninstalled) != 0) {
        return FIX_STATUS_FAILED;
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
