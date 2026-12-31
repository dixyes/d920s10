#ifndef ACPIFIX_ACPI_SSDT_BUILDER_H
#define ACPIFIX_ACPI_SSDT_BUILDER_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    SSDT_ENTRY_HID = 0,
    SSDT_ENTRY_DISABLE_STA = 1,
    SSDT_ENTRY_MMIO_DEVICE = 2,
} ssdt_entry_kind_t;

typedef struct {
    ssdt_entry_kind_t kind;
    uint8_t *aml_path;
    size_t aml_path_len;
    char *hid; /* Owned NUL-terminated string for SSDT_ENTRY_HID / SSDT_ENTRY_MMIO_DEVICE */
    char device_name[4]; /* 4-char ACPI NameSeg for SSDT_ENTRY_MMIO_DEVICE */
    uint32_t uid;        /* _UID value for SSDT_ENTRY_MMIO_DEVICE */
    uint32_t sta;        /* _STA value for SSDT_ENTRY_MMIO_DEVICE */
    uint64_t mmio_base;  /* QWordMemory Range Minimum for SSDT_ENTRY_MMIO_DEVICE */
    uint64_t mmio_len;   /* QWordMemory Address Length for SSDT_ENTRY_MMIO_DEVICE */
} ssdt_entry_t;

typedef struct ssdt_builder {
    ssdt_entry_t *entries;
    size_t count;
    size_t capacity;
} ssdt_builder_t;

/* Initialize an ssdt_builder_t instance. */
void ssdt_builder_init(ssdt_builder_t *b);

/* Release all memory owned by b and reset it to empty. */
void ssdt_builder_free(ssdt_builder_t *b);

/*
 * Queue a Scope(aml_path) { Name(_HID, hid) } entry.
 * hid must be a non-NULL, non-empty string (auto-HID assignment is disallowed;
 * see DIXY_ACPI_HID_REGISTRY.md).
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

/*
 * Queue a synthetic MMIO device under Scope(\_SB_):
 *   Scope (\_SB_) {
 *       Device (<name4>) {
 *           Name (_HID, "<hid>")
 *           Name (_UID, <uid>)
 *           Name (_STA, <sta>)
 *           Name (_CRS, ResourceTemplate () {
 *               QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed,
 *                            NonCacheable, ReadWrite, 0, base_addr,
 *                            base_addr + length - 1, 0, length,
 *                            ,, , AddressRangeMemory, TypeStatic)
 *           })
 *       }
 *   }
 * name4 must be a valid 4-character ACPI NameSeg (A-Z / '_' first, A-Z / 0-9 / '_').
 * Returns AML_OK on success or a negative AML_ERR_* code on failure.
 */
int ssdt_builder_add_mmio_device(
    ssdt_builder_t *b,
    const char name4[4],
    const char *hid,
    uint32_t uid,
    uint32_t sta,
    uint64_t base_addr,
    uint64_t length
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
