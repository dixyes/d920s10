#include "core/fix.h"
#include "core/context.h"
#include "acpi/aml.h"
#include "acpi/dixy_hid.h"
#include "acpi/dsdt_missing_hid.h"
#include "acpi/ssdt_builder.h"
#include "acpi/uacpi_glue.h"
#include "common/log.h"

#include <stdio.h>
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
    const char *cid;
    const char *hid;
} known_cid_entry_t;

/*
 * Static _CID -> _HID mapping table per DIXY_ACPI_HID_REGISTRY.md.
 */
static const known_cid_entry_t k_known_cids[] = {
    { "SC16IS750", DIXY_HID_SC16IS750 },
    { "RX8900",    DIXY_HID_RX8900    },
};

missing_hid_action_t dsdt_missing_hid_known_cid_matcher(
    const missing_hid_device_t *dev,
    const char **out_hid
) {
    if (dev == NULL || dev->info == NULL || out_hid == NULL) {
        return MISSING_HID_CONTINUE;
    }

    if ((dev->info->flags & UACPI_NS_NODE_INFO_HAS_CID) == 0) {
        return MISSING_HID_CONTINUE;
    }

    for (uacpi_u32 i = 0u; i < dev->info->cid.num_ids; i++) {
        const char *cid = dev->info->cid.ids[i].value;
        if (cid == NULL) {
            continue;
        }
        for (size_t j = 0u; j < sizeof(k_known_cids) / sizeof(k_known_cids[0]); j++) {
            if (strcmp(cid, k_known_cids[j].cid) == 0) {
                *out_hid = k_known_cids[j].hid;
                return MISSING_HID_ASSIGN_HID;
            }
        }
    }

    return MISSING_HID_CONTINUE;
}

static const missing_hid_matcher_fn k_missing_hid_matchers[] = {
    dsdt_missing_hid_known_cid_matcher,
};

typedef struct {
    boot_context_t               *ctx;
    const missing_hid_matcher_fn *matchers;
    size_t                        matcher_count;
    bool                          failed;
} missing_hid_walker_ctx_t;

static void format_cid_list(
    const uacpi_namespace_node_info *info,
    char *buf,
    size_t buf_size
) {
    if (buf == NULL || buf_size == 0u) {
        return;
    }

    if (info == NULL ||
        (info->flags & UACPI_NS_NODE_INFO_HAS_CID) == 0 ||
        info->cid.num_ids == 0u) {
        snprintf(buf, buf_size, "<none>");
        return;
    }

    size_t pos = 0u;
    bool any = false;
    buf[0] = '\0';

    for (uacpi_u32 i = 0u; i < info->cid.num_ids; i++) {
        const char *cid = info->cid.ids[i].value;
        if (cid == NULL || cid[0] == '\0') {
            continue;
        }
        int n = snprintf(
            buf + pos,
            buf_size - pos,
            "%s%s",
            any ? ", " : "",
            cid
        );
        any = true;
        if (n < 0) {
            break;
        }
        if ((size_t)n >= buf_size - pos) {
            if (buf_size >= 4u) {
                memcpy(buf + buf_size - 4u, "...", 4u);
            }
            return;
        }
        pos += (size_t)n;
    }

    if (!any) {
        snprintf(buf, buf_size, "<none>");
    }
}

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
    uacpi_namespace_node_info *info = NULL;
    const char *fullname = NULL;

    if (uacpi_namespace_node_is_alias(node)) {
        goto out;
    }

    uacpi_status status = uacpi_get_namespace_node_info(node, &info);
    if (status != UACPI_STATUS_OK || info == NULL) {
        fullname = uacpi_namespace_node_generate_absolute_path(node);
        log_warn(
            "dsdt-missing-hid: uacpi_get_namespace_node_info failed for %s: %s\n",
            (fullname != NULL) ? fullname : "<unknown>",
            uacpi_status_to_string(status)
        );
        goto out;
    }

    uacpi_size depth = uacpi_namespace_node_depth(node);
    if (depth < 1u || depth > 255u) {
        goto out;
    }

    if ((info->flags & (UACPI_NS_NODE_INFO_HAS_HID | UACPI_NS_NODE_INFO_HAS_ADR)) != 0u) {
        goto out;
    }

    fullname = uacpi_namespace_node_generate_absolute_path(node);
    const char *display_path = (fullname != NULL) ? fullname : "<unknown>";

    uacpi_namespace_node *existing_hid = NULL;
    uacpi_namespace_node *existing_adr = NULL;
    bool has_hid_node =
        (uacpi_namespace_node_find(node, "_HID", &existing_hid) == UACPI_STATUS_OK &&
         existing_hid != NULL);
    bool has_adr_node =
        (uacpi_namespace_node_find(node, "_ADR", &existing_adr) == UACPI_STATUS_OK &&
         existing_adr != NULL);
    if (has_hid_node || has_adr_node) {
        log_warn(
            "dsdt-missing-hid: skipping %s (existing %s node present despite failed evaluation)\n",
            display_path,
            has_hid_node ? "_HID" : "_ADR"
        );
        goto out;
    }

    missing_hid_device_t dev = {
        .node      = node,
        .info      = info,
        .full_path = display_path,
    };

    missing_hid_action_t action = MISSING_HID_CONTINUE;
    const char *assigned_hid = NULL;

    for (size_t i = 0u; i < wctx->matcher_count; i++) {
        if (wctx->matchers[i] == NULL) {
            continue;
        }
        const char *candidate_hid = NULL;
        missing_hid_action_t res = wctx->matchers[i](&dev, &candidate_hid);
        if (res != MISSING_HID_CONTINUE) {
            action = res;
            assigned_hid = candidate_hid;
            break;
        }
    }

    switch (action) {
    case MISSING_HID_ASSIGN_HID: {
        if (assigned_hid == NULL || assigned_hid[0] == '\0') {
            log_error(
                "dsdt-missing-hid: matcher returned ASSIGN_HID with empty _HID for %s\n",
                display_path
            );
            wctx->failed = true;
            goto out;
        }

        char segments[255][4];
        uacpi_namespace_node *cur = node;
        for (uacpi_size i = depth; i > 0u; ) {
            i--;
            if (cur == NULL) {
                log_error(
                    "dsdt-missing-hid: truncated parent chain while encoding %s\n",
                    display_path
                );
                wctx->failed = true;
                goto out;
            }
            uacpi_object_name obj_name = uacpi_namespace_node_name(cur);
            memcpy(segments[i], obj_name.text, 4u);
            cur = uacpi_namespace_node_parent(cur);
        }

        uint8_t *path = NULL;
        size_t path_len = 0u;
        int rc = aml_encode_devpath(
            (const char (*)[4])segments,
            (size_t)depth,
            &path,
            &path_len
        );
        if (rc != AML_OK || path == NULL) {
            log_error(
                "dsdt-missing-hid: failed to encode device path for %s (err=%d)\n",
                display_path,
                rc
            );
            wctx->failed = true;
            goto out;
        }

        rc = ssdt_builder_add_hid(&wctx->ctx->ssdt, path, path_len, assigned_hid);
        free(path);
        if (rc != AML_OK) {
            log_error(
                "dsdt-missing-hid: failed to queue _HID \"%s\" for %s (err=%d)\n",
                assigned_hid,
                display_path,
                rc
            );
            wctx->failed = true;
            goto out;
        }

        log_info(
            "dsdt-missing-hid: %s -> _HID \"%s\"\n",
            display_path,
            assigned_hid
        );
        break;
    }

    case MISSING_HID_IGNORE_SKIP:
        log_info(
            "dsdt-missing-hid: ignoring %s (explicit skip)\n",
            display_path
        );
        break;

    case MISSING_HID_DELETE:
        log_error(
            "dsdt-missing-hid: UNSUPPORTED action DELETE for %s\n",
            display_path
        );
        wctx->failed = true;
        break;

    case MISSING_HID_CONTINUE: {
        char cid_buf[256];
        format_cid_list(info, cid_buf, sizeof(cid_buf));
        log_error(
            "dsdt-missing-hid: unmatched device missing _HID/_ADR: %s (_CID: %s)\n",
            display_path,
            cid_buf
        );
        wctx->failed = true;
        break;
    }

    default:
        log_error(
            "dsdt-missing-hid: unknown matcher action (%d) for %s\n",
            (int)action,
            display_path
        );
        wctx->failed = true;
        break;
    }

out:
    if (fullname != NULL) {
        uacpi_free_absolute_path(fullname);
    }
    if (info != NULL) {
        uacpi_free_namespace_node_info(info);
    }
    return UACPI_ITERATION_DECISION_CONTINUE;
}

fix_status_t dsdt_missing_hid_run_with_matchers(
    boot_context_t *ctx,
    const missing_hid_matcher_fn *matchers,
    size_t matcher_count
) {
    if (ctx == NULL || ctx->acpi_table == NULL) {
        return FIX_STATUS_FAILED;
    }
    if (matcher_count > 0u && matchers == NULL) {
        return FIX_STATUS_FAILED;
    }

    if (!ctx->uacpi_active) {
        if (uacpi_glue_init() != 0) {
            return FIX_STATUS_FAILED;
        }
        ctx->uacpi_active = true;
    }

    missing_hid_walker_ctx_t wctx = {
        .ctx           = ctx,
        .matchers      = matchers,
        .matcher_count = matcher_count,
        .failed        = false,
    };

    uacpi_status walk_st = uacpi_namespace_for_each_child(
        uacpi_namespace_root(),
        missing_hid_walker,
        NULL,
        UACPI_OBJECT_DEVICE_BIT,
        UACPI_MAX_DEPTH_ANY,
        &wctx
    );
    if (uacpi_unlikely_error(walk_st)) {
        log_error(
            "dsdt-missing-hid: namespace walk failed: %s\n",
            uacpi_status_to_string(walk_st)
        );
        return FIX_STATUS_FAILED;
    }

    if (wctx.failed) {
        return FIX_STATUS_FAILED;
    }

    return FIX_STATUS_OK;
}

static fix_status_t dsdt_missing_hid_apply(boot_context_t *ctx) {
    return dsdt_missing_hid_run_with_matchers(
        ctx,
        k_missing_hid_matchers,
        sizeof(k_missing_hid_matchers) / sizeof(k_missing_hid_matchers[0])
    );
}

const fix_module_t g_fix_dsdt_missing_hid = {
    .name            = "dsdt-missing-hid",
    .description     = "Assign registered DIXY _HID to known ACPI devices missing _HID and _ADR",
    .phase           = PHASE_DSDT_COLLECT,
    .priority        = 10,
    .default_enabled = true,
    .probe           = dsdt_missing_hid_probe,
    .apply           = dsdt_missing_hid_apply,
};
