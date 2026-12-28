#include "core/fix.h"
#include "core/context.h"
#include "acpi/aml.h"
#include "acpi/ssdt_builder.h"
#include "acpi/uacpi_glue.h"
#include "hi1620/hob_ddrc.h"
#include "common/log.h"

#include <stdlib.h>
#include <string.h>

#pragma push_macro("_MSC_VER")
#undef _MSC_VER
#ifndef UACPI_OVERRIDE_TYPES
#define UACPI_OVERRIDE_TYPES
#endif
#include <uacpi/uacpi.h>
#include <uacpi/namespace.h>
#include <uacpi/resources.h>
#include <uacpi/utilities.h>
#pragma pop_macro("_MSC_VER")

typedef struct {
    uintptr_t addr;
    bool      found;
} ddrc_crs_result_t;

typedef struct {
    boot_context_t *ctx;
    uintptr_t       online_bases[MAX_SOCKET * MAX_CHANNEL];
    bool            failed;
} hi1620_ddrc_walker_ctx_t;

static fix_probe_t hi1620_ddrc_probe(boot_context_t *ctx, const char **reason) {
    if (ctx == NULL || (ctx->midr_el1 & HI1620_MIDR_MASK) != HI1620_MIDR_VALUE) {
        if (reason != NULL) {
            *reason = "not Hi1620";
        }
        return FIX_PROBE_SKIP;
    }

    if (ctx->acpi_table == NULL) {
        if (reason != NULL) {
            *reason = "ACPI Table Protocol unavailable";
        }
        return FIX_PROBE_SKIP;
    }

    return FIX_PROBE_APPLY;
}

static uacpi_iteration_decision ddrc_crs_callback(
    void *user, uacpi_resource *res
) {
    ddrc_crs_result_t *crs = (ddrc_crs_result_t *)user;

    if (res->type == UACPI_RESOURCE_TYPE_ADDRESS64) {
        crs->addr = (uintptr_t)res->address64.minimum;
        crs->found = true;
        return UACPI_ITERATION_DECISION_BREAK;
    }

    return UACPI_ITERATION_DECISION_CONTINUE;
}

static uacpi_iteration_decision hi1620_ddrc_walker(
    void *user, uacpi_namespace_node *node, uacpi_u32 node_depth
) {
    (void)node_depth;

    hi1620_ddrc_walker_ctx_t *wctx = (hi1620_ddrc_walker_ctx_t *)user;
    uacpi_iteration_decision ret = UACPI_ITERATION_DECISION_CONTINUE;
    uacpi_namespace_node_info *info = NULL;

    uacpi_status status = uacpi_get_namespace_node_info(node, &info);
    if (status != UACPI_STATUS_OK || info == NULL) {
        goto out;
    }

    uacpi_size depth = uacpi_namespace_node_depth(node);
    if (depth < 1 || depth > 255) {
        goto out;
    }

    if ((info->flags & UACPI_NS_NODE_INFO_HAS_HID) == 0 ||
        info->hid.value == NULL ||
        strcmp(info->hid.value, "HISI0233") != 0) {
        goto out;
    }

    uacpi_u32 sta = 0;
    if (uacpi_eval_sta(node, &sta) == UACPI_STATUS_OK && sta == 0) {
        /* Already disabled */
        goto out;
    }

    ddrc_crs_result_t crs = { 0, false };
    status = uacpi_for_each_device_resource(node, "_CRS", ddrc_crs_callback, &crs);
    if (status != UACPI_STATUS_OK || !crs.found) {
        goto out;
    }

    for (size_t i = 0; i < MAX_SOCKET * MAX_CHANNEL; i++) {
        if (wctx->online_bases[i] != 0 && wctx->online_bases[i] == crs.addr) {
            /* Channel is online */
            goto out;
        }
    }

    /*
     * Avoid emitting a duplicate Name(_STA, Zero) in the SSDT when the DSDT
     * already defines _STA on this node (which would trigger AE_ALREADY_EXISTS).
     */
    uacpi_namespace_node *existing_sta = NULL;
    if (uacpi_namespace_node_find(node, "_STA", &existing_sta) == UACPI_STATUS_OK &&
        existing_sta != NULL) {
        const char *fullname = uacpi_namespace_node_generate_absolute_path(node);
        log_warn(
            "hi1620-ddrc: %s already defines _STA=0x%x, skipping SSDT override\n",
            fullname != NULL ? fullname : "<unknown>",
            (unsigned int)sta
        );
        if (fullname != NULL) {
            uacpi_free_absolute_path(fullname);
        }
        goto out;
    }

    char segments[255][4];
    uacpi_namespace_node *cur = node;
    for (uacpi_size i = depth; i > 0; ) {
        i--;
        if (cur == NULL) {
            goto out;
        }
        uacpi_object_name obj_name = uacpi_namespace_node_name(cur);
        memcpy(segments[i], obj_name.text, 4);
        cur = uacpi_namespace_node_parent(cur);
    }

    uint8_t *path = NULL;
    size_t path_len = 0;
    int rc = aml_encode_devpath(
        (const char (*)[4])segments,
        (size_t)depth,
        &path,
        &path_len
    );
    if (rc != AML_OK || path == NULL) {
        log_error("hi1620-ddrc: failed to encode device path (err=%d)\n", rc);
        wctx->failed = true;
        ret = UACPI_ITERATION_DECISION_BREAK;
        goto out;
    }

    rc = ssdt_builder_add_disable_sta(&wctx->ctx->ssdt, path, path_len);
    free(path);
    if (rc != AML_OK) {
        log_error("hi1620-ddrc: failed to queue _STA disable patch (err=%d)\n", rc);
        wctx->failed = true;
        ret = UACPI_ITERATION_DECISION_BREAK;
        goto out;
    }

    const char *fullname = uacpi_namespace_node_generate_absolute_path(node);
    log_info(
        "hi1620-ddrc: offline DDRC %s at 0x%016llx\n",
        fullname != NULL ? fullname : "<unknown>",
        (unsigned long long)crs.addr
    );
    if (fullname != NULL) {
        uacpi_free_absolute_path(fullname);
    }

out:
    if (info != NULL) {
        uacpi_free_namespace_node_info(info);
    }
    return ret;
}

static fix_status_t hi1620_ddrc_apply(boot_context_t *ctx) {
    if (ctx == NULL || ctx->acpi_table == NULL) {
        return FIX_STATUS_FAILED;
    }

    hi1620_ddrc_walker_ctx_t wctx;
    memset(&wctx, 0, sizeof(wctx));
    wctx.ctx = ctx;

    if (hob_get_online_ddrcs(ctx->hob_list, wctx.online_bases, MAX_SOCKET * MAX_CHANNEL) != 0) {
        log_warn("hi1620-ddrc: failed to read online DDRCs from HOB, assuming all offline\n");
        memset(wctx.online_bases, 0, sizeof(wctx.online_bases));
    }

    if (!ctx->uacpi_active) {
        if (uacpi_glue_init() != 0) {
            return FIX_STATUS_FAILED;
        }
        ctx->uacpi_active = true;
    }

    uacpi_status walk_st = uacpi_namespace_for_each_child(
        uacpi_namespace_root(),
        hi1620_ddrc_walker,
        NULL,
        UACPI_OBJECT_DEVICE_BIT,
        UACPI_MAX_DEPTH_ANY,
        &wctx
    );
    if (wctx.failed || uacpi_unlikely_error(walk_st)) {
        log_error(
            "hi1620-ddrc: namespace walk failed: %s\n",
            uacpi_status_to_string(walk_st)
        );
        return FIX_STATUS_FAILED;
    }

    return FIX_STATUS_OK;
}

const fix_module_t g_fix_hi1620_ddrc = {
    .name            = "hi1620-ddrc",
    .description     = "Disable offline Hi1620 HISI0233 DDRC devices via SSDT",
    .phase           = PHASE_DSDT_COLLECT,
    .priority        = 20,
    .default_enabled = true,
    .probe           = hi1620_ddrc_probe,
    .apply           = hi1620_ddrc_apply,
};
