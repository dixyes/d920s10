#include "core/fix.h"
#include "core/context.h"
#include "acpi/aml.h"
#include "acpi/ssdt_builder.h"
#include "acpi/uacpi_glue.h"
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
#include <uacpi/utilities.h>
#pragma pop_macro("_MSC_VER")

typedef struct {
    boot_context_t *ctx;
    bool            failed;
} missing_hid_walker_ctx_t;

static fix_probe_t dsdt_missing_hid_probe(boot_context_t *ctx, const char **reason) {
    if (ctx == NULL || ctx->acpi_table == NULL) {
        if (reason != NULL) {
            *reason = "ACPI Table Protocol unavailable";
        }
        return FIX_PROBE_SKIP;
    }

    return FIX_PROBE_APPLY;
}

static uacpi_iteration_decision missing_hid_walker(
    void *user, uacpi_namespace_node *node, uacpi_u32 node_depth
) {
    (void)node_depth;

    missing_hid_walker_ctx_t *wctx = (missing_hid_walker_ctx_t *)user;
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

    if ((info->flags & (UACPI_NS_NODE_INFO_HAS_HID | UACPI_NS_NODE_INFO_HAS_ADR)) == 0) {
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
            log_error("dsdt-missing-hid: failed to encode device path (err=%d)\n", rc);
            wctx->failed = true;
            ret = UACPI_ITERATION_DECISION_BREAK;
            goto out;
        }

        rc = ssdt_builder_add_hid(&wctx->ctx->ssdt, path, path_len, NULL);
        free(path);
        if (rc != AML_OK) {
            log_error("dsdt-missing-hid: failed to queue _HID patch (err=%d)\n", rc);
            wctx->failed = true;
            ret = UACPI_ITERATION_DECISION_BREAK;
            goto out;
        }

        const char *fullname = uacpi_namespace_node_generate_absolute_path(node);
        log_info(
            "dsdt-missing-hid: missing _HID/_ADR on %s\n",
            fullname != NULL ? fullname : "<unknown>"
        );
        if (fullname != NULL) {
            uacpi_free_absolute_path(fullname);
        }
    }

out:
    if (info != NULL) {
        uacpi_free_namespace_node_info(info);
    }
    return ret;
}

static fix_status_t dsdt_missing_hid_apply(boot_context_t *ctx) {
    if (ctx == NULL || ctx->acpi_table == NULL) {
        return FIX_STATUS_FAILED;
    }

    if (!ctx->uacpi_active) {
        if (uacpi_glue_init() != 0) {
            return FIX_STATUS_FAILED;
        }
        ctx->uacpi_active = true;
    }

    missing_hid_walker_ctx_t wctx = {
        .ctx = ctx,
        .failed = false,
    };

    uacpi_status walk_st = uacpi_namespace_for_each_child(
        uacpi_namespace_root(),
        missing_hid_walker,
        NULL,
        UACPI_OBJECT_DEVICE_BIT,
        UACPI_MAX_DEPTH_ANY,
        &wctx
    );
    if (wctx.failed || uacpi_unlikely_error(walk_st)) {
        log_error(
            "dsdt-missing-hid: namespace walk failed: %s\n",
            uacpi_status_to_string(walk_st)
        );
        return FIX_STATUS_FAILED;
    }

    return FIX_STATUS_OK;
}

const fix_module_t g_fix_dsdt_missing_hid = {
    .name            = "dsdt-missing-hid",
    .description     = "Assign synthetic _HID to ACPI devices missing _HID and _ADR",
    .phase           = PHASE_DSDT_COLLECT,
    .priority        = 10,
    .default_enabled = true,
    .probe           = dsdt_missing_hid_probe,
    .apply           = dsdt_missing_hid_apply,
};
