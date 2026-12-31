#ifndef ACPIFIX_ACPI_DSDT_MISSING_HID_H
#define ACPIFIX_ACPI_DSDT_MISSING_HID_H

#include "core/fix.h"

#include <stddef.h>

#pragma push_macro("_MSC_VER")
#undef _MSC_VER
#ifndef UACPI_OVERRIDE_TYPES
#define UACPI_OVERRIDE_TYPES
#endif
#include <uacpi/namespace.h>
#include <uacpi/utilities.h>
#pragma pop_macro("_MSC_VER")

typedef enum {
    MISSING_HID_CONTINUE = 0, /* Not matched; try next callback */
    MISSING_HID_ASSIGN_HID,   /* Queue Scope(path) { Name(_HID, *out_hid) } */
    MISSING_HID_IGNORE_SKIP,  /* Explicitly leave node untouched (no error) */
    MISSING_HID_DELETE,       /* Reserved for future DSDT deletion/disable; currently returns UNSUPPORTED error */
} missing_hid_action_t;

typedef struct {
    uacpi_namespace_node            *node;
    const uacpi_namespace_node_info *info;
    const char                      *full_path;
} missing_hid_device_t;

typedef missing_hid_action_t (*missing_hid_matcher_fn)(
    const missing_hid_device_t *dev,
    const char **out_hid
);

/* Built-in matcher: maps known _CID values to registered DIXY _HIDs. */
missing_hid_action_t dsdt_missing_hid_known_cid_matcher(
    const missing_hid_device_t *dev,
    const char **out_hid
);

/*
 * Walk the active uACPI namespace and process every Device node lacking both
 * _HID and _ADR through the provided matcher array.
 */
fix_status_t dsdt_missing_hid_run_with_matchers(
    boot_context_t *ctx,
    const missing_hid_matcher_fn *matchers,
    size_t matcher_count
);

#endif /* ACPIFIX_ACPI_DSDT_MISSING_HID_H */
