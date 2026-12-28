#ifndef ACPIFIX_ACPI_SSDT_BUILDER_H
#define ACPIFIX_ACPI_SSDT_BUILDER_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    SSDT_ENTRY_HID = 0,
    SSDT_ENTRY_DISABLE_STA = 1,
} ssdt_entry_kind_t;

typedef struct {
    ssdt_entry_kind_t kind;
    uint8_t *aml_path;
    size_t aml_path_len;
    char *hid; /* Owned NUL-terminated string for SSDT_ENTRY_HID; NULL otherwise */
} ssdt_entry_t;

typedef struct ssdt_builder {
    ssdt_entry_t *entries;
    size_t count;
    size_t capacity;
    uint32_t next_auto_hid;
} ssdt_builder_t;

/* Initialize an ssdt_builder_t instance. */
void ssdt_builder_init(ssdt_builder_t *b);

/* Release all memory owned by b and reset it to empty. */
void ssdt_builder_free(ssdt_builder_t *b);

/*
 * Queue a Scope(aml_path) { Name(_HID, hid) } entry.
 * If hid is NULL, an auto-assigned ID of the form "DIXY0001", "DIXY0002", ...
 * is generated.
 * Returns AML_OK on success or a negative AML_ERR_* code on failure.
 */
int ssdt_builder_add_hid(
    ssdt_builder_t *b,
    const uint8_t *aml_path,
    size_t aml_path_len,
    const char *hid
);

/*
 * Queue a Scope(aml_path) { Name(_STA, Zero) } entry.
 * Returns AML_OK on success or a negative AML_ERR_* code on failure.
 */
int ssdt_builder_add_disable_sta(
    ssdt_builder_t *b,
    const uint8_t *aml_path,
    size_t aml_path_len
);

/* Return the number of queued patch entries. */
size_t ssdt_builder_count(const ssdt_builder_t *b);

/*
 * Build a complete ACPI SSDT (including 36-byte SDT header with valid ACPI
 * checksum, deduplicated If (Zero) { External(...) } declarations, and all
 * queued Scope(...) entries).
 * Caller owns *out_table and must release it with free().
 * Returns AML_OK on success or a negative AML_ERR_* code on failure.
 */
int ssdt_builder_build(
    const ssdt_builder_t *b,
    uint8_t **out_table,
    size_t *out_size
);

#endif /* ACPIFIX_ACPI_SSDT_BUILDER_H */
