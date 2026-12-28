#include "core/fix.h"
#include "core/context.h"
#include "acpi/aml.h"
#include "acpi/ssdt_builder.h"
#include "acpi/uacpi_glue.h"
#include "common/log.h"

#include <stdlib.h>

static fix_probe_t ssdt_commit_probe(boot_context_t *ctx, const char **reason) {
    if (ctx == NULL) {
        if (reason != NULL) {
            *reason = "no DSDT/SSDT patches queued";
        }
        return FIX_PROBE_SKIP;
    }

    if (ssdt_builder_count(&ctx->ssdt) > 0 || ctx->uacpi_active) {
        return FIX_PROBE_APPLY;
    }

    if (reason != NULL) {
        *reason = "no DSDT/SSDT patches queued";
    }
    return FIX_PROBE_SKIP;
}

static fix_status_t ssdt_commit_apply(boot_context_t *ctx) {
    if (ctx == NULL) {
        return FIX_STATUS_FAILED;
    }

    fix_status_t result = FIX_STATUS_SKIPPED;
    size_t count = ssdt_builder_count(&ctx->ssdt);

    if (count > 0) {
        if (ctx->acpi_table == NULL || ctx->acpi_table->InstallAcpiTable == NULL) {
            log_error("ssdt-commit: ACPI Table Protocol unavailable\n");
            result = FIX_STATUS_FAILED;
            goto cleanup;
        }

        uint8_t *ssdt_buf = NULL;
        size_t ssdt_size = 0;
        int rc = ssdt_builder_build(&ctx->ssdt, &ssdt_buf, &ssdt_size);
        if (rc != AML_OK || ssdt_buf == NULL || ssdt_size == 0) {
            log_error("ssdt-commit: failed to build SSDT (err=%d)\n", rc);
            free(ssdt_buf);
            result = FIX_STATUS_FAILED;
            goto cleanup;
        }

        uintn_t table_key = 0;
        efi_status_t status = ctx->acpi_table->InstallAcpiTable(
            ctx->acpi_table,
            ssdt_buf,
            (uintn_t)ssdt_size,
            &table_key
        );
        free(ssdt_buf);

        if (EFI_ERROR(status)) {
            log_error(
                "ssdt-commit: InstallAcpiTable failed: 0x%016llx\n",
                (unsigned long long)status
            );
            result = FIX_STATUS_FAILED;
            goto cleanup;
        }

        log_ok(
            "ssdt-commit: installed SSDT (%zu patch%s, %zu bytes, key=%llu)\n",
            count,
            count == 1 ? "" : "es",
            ssdt_size,
            (unsigned long long)table_key
        );
        result = FIX_STATUS_OK;
    } else {
        log_info("ssdt-commit: no DSDT/SSDT patches to install\n");
        result = FIX_STATUS_SKIPPED;
    }

cleanup:
    ssdt_builder_free(&ctx->ssdt);
    if (ctx->uacpi_active) {
        uacpi_glue_shutdown();
        ctx->uacpi_active = false;
    }
    return result;
}

const fix_module_t g_fix_ssdt_commit = {
    .name            = "ssdt-commit",
    .description     = "Build and install combined SSDT and release uACPI runtime",
    .phase           = PHASE_DSDT_COMMIT,
    .priority        = 10,
    .default_enabled = true,
    .probe           = ssdt_commit_probe,
    .apply           = ssdt_commit_apply,
};
