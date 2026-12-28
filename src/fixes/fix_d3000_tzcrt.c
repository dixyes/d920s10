#include "core/fix.h"
#include "core/context.h"
#include "common/log.h"
#include "uefi/uefi_env.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define D3000_FEATURE_CONFIG_VAR_GUID \
    { 0x067130aaU, 0x3678U, 0x11eeU, { 0x8a, 0x78, 0xab, 0x80, 0x10, 0xdb, 0x2b, 0x5f } }

#define D3000_FEATURE_CONFIG_VAR_SIZE 0x4dU
#define D3000_FEATURE_CONFIG_ZCRT_OFF 0x27U

static bool zcrt_is_valid(uint8_t val) {
    return val >= (uint8_t)D3000_CRT_MIN_TEMP && val <= (uint8_t)D3000_CRT_MAX_TEMP;
}

static bool resolve_target_crt_temp(const boot_context_t *ctx, uint8_t *out_target) {
    if (ctx == NULL || out_target == NULL) {
        return false;
    }
    if (ctx->opts.d3000_crt_explicit) {
        if (!zcrt_is_valid(ctx->opts.d3000_crt_temp)) {
            return false;
        }
        *out_target = ctx->opts.d3000_crt_temp;
        return true;
    }
    *out_target = zcrt_is_valid(ctx->opts.d3000_crt_temp)
        ? ctx->opts.d3000_crt_temp
        : (uint8_t)D3000_CRT_DEFAULT_TEMP;
    return true;
}

static bool read_feature_config_var(
    uint8_t buf[D3000_FEATURE_CONFIG_VAR_SIZE],
    uint32_t *out_attr,
    uintn_t *out_size,
    efi_status_t *out_status
) {
    wchar_t var_name[] = L"FeatureConfigVar";
    efi_guid_t var_guid = D3000_FEATURE_CONFIG_VAR_GUID;
    uint32_t attr = 0;
    uintn_t size = D3000_FEATURE_CONFIG_VAR_SIZE;

    efi_status_t st = RT->GetVariable(var_name, &var_guid, &attr, &size, buf);
    if (out_attr != NULL) {
        *out_attr = attr;
    }
    if (out_size != NULL) {
        *out_size = size;
    }
    if (out_status != NULL) {
        *out_status = st;
    }
    return !EFI_ERROR(st) && size == D3000_FEATURE_CONFIG_VAR_SIZE;
}

static fix_probe_t fix_d3000_tzcrt_probe(boot_context_t *ctx, const char **reason) {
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

    if (RT == NULL || RT->GetVariable == NULL || RT->SetVariable == NULL) {
        if (reason != NULL) {
            *reason = "UEFI Runtime Services unavailable";
        }
        return FIX_PROBE_SKIP;
    }

    uint8_t buf[D3000_FEATURE_CONFIG_VAR_SIZE];
    uint32_t attr = 0;
    uintn_t size = 0;
    efi_status_t st = EFI_SUCCESS;
    if (!read_feature_config_var(buf, &attr, &size, &st)) {
        if (st == EFI_NOT_FOUND) {
            if (reason != NULL) {
                *reason = "FeatureConfigVar not present";
            }
            return FIX_PROBE_SKIP;
        }
        if (st == EFI_BUFFER_TOO_SMALL || (!EFI_ERROR(st) && size != D3000_FEATURE_CONFIG_VAR_SIZE)) {
            log_verbose("fix_d3000_tzcrt: FeatureConfigVar size=%llu (expected %u)\n",
                        (unsigned long long)size, (unsigned)D3000_FEATURE_CONFIG_VAR_SIZE);
            if (reason != NULL) {
                *reason = "FeatureConfigVar unexpected size";
            }
            return FIX_PROBE_SKIP;
        }
        log_warn("fix_d3000_tzcrt: GetVariable(FeatureConfigVar) failed: 0x%016llx\n",
                 (unsigned long long)st);
        if (reason != NULL) {
            *reason = "failed to read FeatureConfigVar";
        }
        return FIX_PROBE_SKIP;
    }

    uint8_t target = 0;
    if (!resolve_target_crt_temp(ctx, &target)) {
        if (reason != NULL) {
            *reason = "invalid requested TZ00 ZCRT temperature";
        }
        return FIX_PROBE_ERROR;
    }

    if ((attr & EFI_VARIABLE_BOOTSERVICE_ACCESS) == 0U) {
        log_warn("fix_d3000_tzcrt: FeatureConfigVar attr=0x%x lacks BOOTSERVICE_ACCESS\n",
                 (unsigned)attr);
        if (reason != NULL) {
            *reason = "FeatureConfigVar missing boot-service access attribute";
        }
        return FIX_PROBE_SKIP;
    }

    uint8_t cur = buf[D3000_FEATURE_CONFIG_ZCRT_OFF];
    log_verbose("fix_d3000_tzcrt: FeatureConfigVar[0x27]=%u C (attr=0x%x, target=%u C, explicit=%d)\n",
                (unsigned)cur, (unsigned)attr, (unsigned)target,
                ctx->opts.d3000_crt_explicit ? 1 : 0);

    if (!ctx->opts.d3000_crt_explicit) {
        if (zcrt_is_valid(cur)) {
            if (reason != NULL) {
                *reason = "TZ00 ZCRT already valid";
            }
            return FIX_PROBE_SKIP;
        }
    } else {
        if (cur == target) {
            if (reason != NULL) {
                *reason = "TZ00 ZCRT already matches target";
            }
            return FIX_PROBE_SKIP;
        }
    }

    return FIX_PROBE_APPLY;
}

static fix_status_t fix_d3000_tzcrt_apply(boot_context_t *ctx) {
    if (ctx == NULL || RT == NULL || RT->GetVariable == NULL || RT->SetVariable == NULL) {
        log_error("fix_d3000_tzcrt: UEFI Runtime Services unavailable\n");
        return FIX_STATUS_FAILED;
    }

    uint8_t buf[D3000_FEATURE_CONFIG_VAR_SIZE];
    uint32_t attr = 0;
    uintn_t size = 0;
    efi_status_t st = EFI_SUCCESS;
    if (!read_feature_config_var(buf, &attr, &size, &st)) {
        log_error("fix_d3000_tzcrt: GetVariable(FeatureConfigVar) failed: status=0x%016llx size=%llu\n",
                  (unsigned long long)st, (unsigned long long)size);
        return FIX_STATUS_FAILED;
    }

    uint8_t target = 0;
    if (!resolve_target_crt_temp(ctx, &target)) {
        log_error("fix_d3000_tzcrt: invalid requested ZCRT temperature %u C\n",
                  (unsigned)ctx->opts.d3000_crt_temp);
        return FIX_STATUS_FAILED;
    }

    if ((attr & EFI_VARIABLE_BOOTSERVICE_ACCESS) == 0U) {
        log_error("fix_d3000_tzcrt: refusing SetVariable with attr=0x%x (missing BOOTSERVICE_ACCESS)\n",
                  (unsigned)attr);
        return FIX_STATUS_FAILED;
    }

    uint8_t cur = buf[D3000_FEATURE_CONFIG_ZCRT_OFF];

    if (!ctx->opts.d3000_crt_explicit && zcrt_is_valid(cur)) {
        return FIX_STATUS_SKIPPED;
    }
    if (ctx->opts.d3000_crt_explicit && cur == target) {
        return FIX_STATUS_SKIPPED;
    }

    buf[D3000_FEATURE_CONFIG_ZCRT_OFF] = target;

    wchar_t var_name[] = L"FeatureConfigVar";
    efi_guid_t var_guid = D3000_FEATURE_CONFIG_VAR_GUID;
    st = RT->SetVariable(var_name, &var_guid, attr, D3000_FEATURE_CONFIG_VAR_SIZE, buf);
    if (EFI_ERROR(st)) {
        log_error("fix_d3000_tzcrt: SetVariable(FeatureConfigVar) failed: 0x%016llx\n",
                  (unsigned long long)st);
        return FIX_STATUS_FAILED;
    }

    log_ok("fix_d3000_tzcrt: updated FeatureConfigVar[0x27] ZCRT %u C -> %u C (attr=0x%x)\n",
           (unsigned)cur, (unsigned)target, (unsigned)attr);
    return FIX_STATUS_OK;
}

const fix_module_t g_fix_d3000_tzcrt = {
    .name            = "d3000-tzcrt",
    .description     = "Fix Phytium D3000 TZ00 critical temperature in FeatureConfigVar",
    .phase           = PHASE_ACPI_TABLES,
    .priority        = 30,
    .default_enabled = true,
    .probe           = fix_d3000_tzcrt_probe,
    .apply           = fix_d3000_tzcrt_apply,
};
