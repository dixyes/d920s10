#include "core/fix.h"
#include "core/context.h"
#include "acpi/aml.h"
#include "acpi/dixy_hid.h"
#include "acpi/ssdt_builder.h"
#include "acpi/uacpi_glue.h"
#include "common/log.h"

#include <stdio.h>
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

#define HI1620_NIC_SUBCTRL_DEV_NAME "NSBC"
#define HI1620_NIC_SUBCTRL_BASE     0x0000000148070000ULL
#define HI1620_NIC_SUBCTRL_LEN      0x0000000000010000ULL
#define HI1620_NIC_SUBCTRL_UID      0u
#define HI1620_NIC_SUBCTRL_STA      0x0Fu

typedef struct {
    bool found;
    char found_path[128];
} nic_subctrl_hid_search_t;

static fix_probe_t hi1620_nic_subctrl_probe(boot_context_t *ctx, const char **reason) {
    if (!boot_context_is_hi1620(ctx)) {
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

static uacpi_iteration_decision nic_subctrl_hid_walker(
    void *user, uacpi_namespace_node *node, uacpi_u32 node_depth
) {
    (void)node_depth;

    nic_subctrl_hid_search_t *search = (nic_subctrl_hid_search_t *)user;
    uacpi_id_string *hid = NULL;

    uacpi_status st = uacpi_eval_hid(node, &hid);
    if (st == UACPI_STATUS_OK && hid != NULL && hid->value != NULL) {
        if (strcmp(hid->value, DIXY_HID_HI1620_NIC_SUBCTRL) == 0) {
            search->found = true;
            const char *path = uacpi_namespace_node_generate_absolute_path(node);
            if (path != NULL) {
                snprintf(search->found_path, sizeof(search->found_path), "%s", path);
                uacpi_free_absolute_path(path);
            } else {
                snprintf(search->found_path, sizeof(search->found_path), "<unknown>");
            }
            uacpi_free_id_string(hid);
            return UACPI_ITERATION_DECISION_BREAK;
        }
    }

    if (hid != NULL) {
        uacpi_free_id_string(hid);
    }
    return UACPI_ITERATION_DECISION_CONTINUE;
}

static fix_status_t hi1620_nic_subctrl_apply(boot_context_t *ctx) {
    if (ctx == NULL || ctx->acpi_table == NULL) {
        return FIX_STATUS_FAILED;
    }

    if (!ctx->uacpi_active) {
        if (uacpi_glue_init() != 0) {
            return FIX_STATUS_FAILED;
        }
        ctx->uacpi_active = true;
    }

    /* Idempotency check 1: \_SB.NSBC already exists in the namespace */
    uacpi_namespace_node *sb = uacpi_namespace_get_predefined(UACPI_PREDEFINED_NAMESPACE_SB);
    uacpi_namespace_node *existing_nsbc = NULL;
    if (sb != NULL &&
        uacpi_namespace_node_find(sb, HI1620_NIC_SUBCTRL_DEV_NAME, &existing_nsbc) == UACPI_STATUS_OK &&
        existing_nsbc != NULL) {
        log_info(
            "hi1620-nic-subctrl: \\_SB.%s already present in namespace, skipping\n",
            HI1620_NIC_SUBCTRL_DEV_NAME
        );
        return FIX_STATUS_SKIPPED;
    }

    /* Idempotency check 2: any device already exposes _HID == DIXY9201 */
    nic_subctrl_hid_search_t search;
    memset(&search, 0, sizeof(search));

    uacpi_status walk_st = uacpi_namespace_for_each_child(
        uacpi_namespace_root(),
        nic_subctrl_hid_walker,
        NULL,
        UACPI_OBJECT_DEVICE_BIT,
        UACPI_MAX_DEPTH_ANY,
        &search
    );
    if (uacpi_unlikely_error(walk_st)) {
        log_error(
            "hi1620-nic-subctrl: namespace walk failed: %s\n",
            uacpi_status_to_string(walk_st)
        );
        return FIX_STATUS_FAILED;
    }

    if (search.found) {
        log_info(
            "hi1620-nic-subctrl: _HID \"%s\" already present on %s, skipping\n",
            DIXY_HID_HI1620_NIC_SUBCTRL,
            search.found_path
        );
        return FIX_STATUS_SKIPPED;
    }

    int rc = ssdt_builder_add_mmio_device(
        &ctx->ssdt,
        HI1620_NIC_SUBCTRL_DEV_NAME,
        DIXY_HID_HI1620_NIC_SUBCTRL,
        HI1620_NIC_SUBCTRL_UID,
        HI1620_NIC_SUBCTRL_STA,
        HI1620_NIC_SUBCTRL_BASE,
        HI1620_NIC_SUBCTRL_LEN
    );
    if (rc != AML_OK) {
        log_error(
            "hi1620-nic-subctrl: failed to queue \\_SB.%s (err=%d)\n",
            HI1620_NIC_SUBCTRL_DEV_NAME,
            rc
        );
        return FIX_STATUS_FAILED;
    }

    log_info(
        "hi1620-nic-subctrl: queued \\_SB.%s (_HID=%s, MMIO=0x%016llx+0x%llx)\n",
        HI1620_NIC_SUBCTRL_DEV_NAME,
        DIXY_HID_HI1620_NIC_SUBCTRL,
        (unsigned long long)HI1620_NIC_SUBCTRL_BASE,
        (unsigned long long)HI1620_NIC_SUBCTRL_LEN
    );
    return FIX_STATUS_OK;
}

const fix_module_t g_fix_hi1620_nic_subctrl = {
    .name            = "hi1620-nic-subctrl",
    .description     = "Expose Hi1620 NIC_SUBCTRL MMIO (\\_SB.NSBC, DIXY9201) via SSDT",
    .phase           = PHASE_DSDT_COLLECT,
    .priority        = 30,
    .default_enabled = true,
    .probe           = hi1620_nic_subctrl_probe,
    .apply           = hi1620_nic_subctrl_apply,
};
