#include "core/fix.h"
#include "core/context.h"
#include "common/log.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t width;
    uint32_t height;
} gop_resolution_t;

static const gop_resolution_t k_preferred_resolutions[] = {
    { 3840U, 2160U },
    { 2560U, 1600U },
    { 2560U, 1440U },
    { 2240U, 1400U },
    { 1920U, 1080U },
    { 1280U,  720U },
};

static bool gop_is_preferred_resolution(uint32_t w, uint32_t h) {
    for (size_t i = 0; i < sizeof(k_preferred_resolutions) / sizeof(k_preferred_resolutions[0]); i++) {
        if (k_preferred_resolutions[i].width == w && k_preferred_resolutions[i].height == h) {
            return true;
        }
    }
    return false;
}

static fix_probe_t fix_gop_probe(boot_context_t *ctx, const char **reason) {
    if (ctx == NULL) {
        if (reason != NULL) {
            *reason = "invalid boot context";
        }
        return FIX_PROBE_ERROR;
    }

    if (ctx->opts.gop_mode == GOP_MODE_OFF) {
        if (reason != NULL) {
            *reason = "disabled by --gop-mode=off";
        }
        return FIX_PROBE_SKIP;
    }

    if (ctx->gop == NULL || ctx->gop->Mode == NULL) {
        if (reason != NULL) {
            *reason = "EFI_GRAPHICS_OUTPUT_PROTOCOL unavailable";
        }
        return FIX_PROBE_SKIP;
    }

    return FIX_PROBE_APPLY;
}

static fix_status_t fix_gop_apply(boot_context_t *ctx) {
    if (ctx == NULL) {
        return FIX_STATUS_FAILED;
    }
    if (ctx->opts.gop_mode == GOP_MODE_OFF) {
        return FIX_STATUS_SKIPPED;
    }

    efi_gop_t *gop = ctx->gop;
    if (gop == NULL || gop->Mode == NULL ||
        gop->QueryMode == NULL || gop->SetMode == NULL) {
        log_error("fix_gop: EFI_GRAPHICS_OUTPUT_PROTOCOL unavailable\n");
        return FIX_STATUS_FAILED;
    }
    if (BS == NULL || BS->FreePool == NULL) {
        log_error("fix_gop: BootServices unavailable\n");
        return FIX_STATUS_FAILED;
    }

    uint32_t max_modes = gop->Mode->MaxMode;
    if (max_modes == 0U) {
        log_error("fix_gop: GOP reports 0 available modes\n");
        return FIX_STATUS_FAILED;
    }

    bool found_final = false;
    uint32_t final_mode = 0U;
    uint32_t final_w = 0U;
    uint32_t final_h = 0U;

    if (ctx->opts.gop_mode == GOP_MODE_EXPLICIT) {
        for (uint32_t i = max_modes; i > 0U; i--) {
            uint32_t try_mode = i - 1U;
            efi_gop_mode_info_t *info = NULL;
            uintn_t isiz = sizeof(efi_gop_mode_info_t);
            efi_status_t ret = gop->QueryMode(gop, try_mode, &isiz, &info);
            if (!EFI_ERROR(ret) && info != NULL && info->PixelFormat <= PixelBitMask) {
                if (info->HorizontalResolution == ctx->opts.gop_width &&
                    info->VerticalResolution == ctx->opts.gop_height) {
                    found_final = true;
                    final_mode = try_mode;
                    final_w = info->HorizontalResolution;
                    final_h = info->VerticalResolution;
                }
            }
            if (info != NULL) {
                BS->FreePool(info);
            }
            if (found_final) {
                break;
            }
        }

        if (!found_final) {
            log_error("fix_gop: requested mode %ux%u not found\n",
                      (unsigned)ctx->opts.gop_width,
                      (unsigned)ctx->opts.gop_height);
            return FIX_STATUS_FAILED;
        }
    } else {
        bool have_preferred = false;
        uint32_t preferred_mode = 0U;
        uint32_t preferred_w = 0U;
        uint32_t preferred_h = 0U;
        uint64_t max_preferred_pixels = 0ULL;

        bool have_max = false;
        uint32_t max_mode = 0U;
        uint32_t max_w = 0U;
        uint32_t max_h = 0U;
        uint64_t max_pixels = 0ULL;

        for (uint32_t i = max_modes; i > 0U; i--) {
            uint32_t try_mode = i - 1U;
            efi_gop_mode_info_t *info = NULL;
            uintn_t isiz = sizeof(efi_gop_mode_info_t);
            efi_status_t ret = gop->QueryMode(gop, try_mode, &isiz, &info);
            if (!EFI_ERROR(ret) && info != NULL && info->PixelFormat <= PixelBitMask) {
                uint32_t w = info->HorizontalResolution;
                uint32_t h = info->VerticalResolution;
                uint64_t pixels = (uint64_t)w * (uint64_t)h;

                if (gop_is_preferred_resolution(w, h) &&
                    (!have_preferred || pixels > max_preferred_pixels)) {
                    have_preferred = true;
                    max_preferred_pixels = pixels;
                    preferred_mode = try_mode;
                    preferred_w = w;
                    preferred_h = h;
                }

                if (!have_max || pixels > max_pixels) {
                    have_max = true;
                    max_pixels = pixels;
                    max_mode = try_mode;
                    max_w = w;
                    max_h = h;
                }
            }
            if (info != NULL) {
                BS->FreePool(info);
            }
        }

        if (have_preferred) {
            found_final = true;
            final_mode = preferred_mode;
            final_w = preferred_w;
            final_h = preferred_h;
        } else if (have_max) {
            found_final = true;
            final_mode = max_mode;
            final_w = max_w;
            final_h = max_h;
        }

        if (!found_final) {
            log_error("fix_gop: no valid video mode found\n");
            return FIX_STATUS_FAILED;
        }
    }

    log_info("fix_gop: setting mode %u (%ux%u)\n",
             (unsigned)final_mode, (unsigned)final_w, (unsigned)final_h);
    efi_status_t ret = gop->SetMode(gop, final_mode);
    if (EFI_ERROR(ret)) {
        log_error("fix_gop: SetMode(%u) failed: 0x%016llx\n",
                  (unsigned)final_mode, (unsigned long long)ret);
        return FIX_STATUS_FAILED;
    }

    return FIX_STATUS_OK;
}

const fix_module_t g_fix_gop = {
    .name            = "gop",
    .description     = "Select preferred UEFI GOP display resolution",
    .phase           = PHASE_EARLY_DISPLAY,
    .priority        = 10,
    .default_enabled = true,
    .probe           = fix_gop_probe,
    .apply           = fix_gop_apply,
};
