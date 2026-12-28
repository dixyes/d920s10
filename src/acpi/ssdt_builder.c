/*
 * Shared SSDT patch collector and ACPI SSDT serializer.
 * Pure C11 with zero UEFI header dependencies.
 */

#include "acpi/ssdt_builder.h"
#include "acpi/aml.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ACPI_SDT_HEADER_SIZE 36u
#define SSDT_INITIAL_CAP      8u

static void write_le32(uint8_t *dst, uint32_t val) {
    dst[0] = (uint8_t)(val & 0xFFu);
    dst[1] = (uint8_t)((val >> 8) & 0xFFu);
    dst[2] = (uint8_t)((val >> 16) & 0xFFu);
    dst[3] = (uint8_t)((val >> 24) & 0xFFu);
}

static int ssdt_builder_reserve(ssdt_builder_t *b, size_t needed) {
    if (needed <= b->capacity) {
        return AML_OK;
    }

    size_t new_cap = (b->capacity == 0u) ? SSDT_INITIAL_CAP : b->capacity;
    while (new_cap < needed) {
        if (new_cap > SIZE_MAX / 2u) {
            return AML_ERR_OVERFLOW;
        }
        new_cap *= 2u;
    }

    if (new_cap > SIZE_MAX / sizeof(ssdt_entry_t)) {
        return AML_ERR_OVERFLOW;
    }

    ssdt_entry_t *grown = realloc(b->entries, new_cap * sizeof(ssdt_entry_t));
    if (grown == NULL) {
        return AML_ERR_NOMEM;
    }

    b->entries = grown;
    b->capacity = new_cap;
    return AML_OK;
}

void ssdt_builder_init(ssdt_builder_t *b) {
    if (b == NULL) {
        return;
    }
    b->entries = NULL;
    b->count = 0u;
    b->capacity = 0u;
    b->next_auto_hid = 1u;
}

void ssdt_builder_free(ssdt_builder_t *b) {
    if (b == NULL) {
        return;
    }
    for (size_t i = 0u; i < b->count; i++) {
        free(b->entries[i].aml_path);
        free(b->entries[i].hid);
    }
    free(b->entries);
    b->entries = NULL;
    b->count = 0u;
    b->capacity = 0u;
    b->next_auto_hid = 1u;
}

int ssdt_builder_add_hid(
    ssdt_builder_t *b,
    const uint8_t *aml_path,
    size_t aml_path_len,
    const char *hid
) {
    if (b == NULL || aml_path == NULL || aml_path_len == 0u) {
        return AML_ERR_INVALID_ARG;
    }
    if (aml_path_len > UINT16_MAX) {
        return AML_ERR_OVERFLOW;
    }

    char auto_hid[16];
    const char *effective_hid = hid;
    bool used_auto = false;

    if (effective_hid == NULL) {
        if (b->next_auto_hid == 0u || b->next_auto_hid > 0xFFFFu) {
            return AML_ERR_OVERFLOW;
        }
        int n = snprintf(
            auto_hid,
            sizeof(auto_hid),
            "DIXY%04X",
            (unsigned)b->next_auto_hid
        );
        if (n < 0 || (size_t)n >= sizeof(auto_hid)) {
            return AML_ERR_OVERFLOW;
        }
        effective_hid = auto_hid;
        used_auto = true;
    }

    size_t hid_len = strlen(effective_hid);
    /* NameOp (1) + "_HID" (4) + StringPrefix (1) + hid + NUL (1) must fit uint16_t */
    if (hid_len == 0u) {
        return AML_ERR_INVALID_ARG;
    }
    if (hid_len > (size_t)UINT16_MAX - 7u) {
        return AML_ERR_OVERFLOW;
    }

    if (b->count == SIZE_MAX) {
        return AML_ERR_OVERFLOW;
    }
    int rc = ssdt_builder_reserve(b, b->count + 1u);
    if (rc != AML_OK) {
        return rc;
    }

    uint8_t *path_copy = malloc(aml_path_len);
    if (path_copy == NULL) {
        return AML_ERR_NOMEM;
    }
    memcpy(path_copy, aml_path, aml_path_len);

    char *hid_copy = malloc(hid_len + 1u);
    if (hid_copy == NULL) {
        free(path_copy);
        return AML_ERR_NOMEM;
    }
    memcpy(hid_copy, effective_hid, hid_len + 1u);

    ssdt_entry_t *slot = &b->entries[b->count++];
    slot->kind = SSDT_ENTRY_HID;
    slot->aml_path = path_copy;
    slot->aml_path_len = aml_path_len;
    slot->hid = hid_copy;

    if (used_auto) {
        b->next_auto_hid++;
    }
    return AML_OK;
}

int ssdt_builder_add_disable_sta(
    ssdt_builder_t *b,
    const uint8_t *aml_path,
    size_t aml_path_len
) {
    if (b == NULL || aml_path == NULL || aml_path_len == 0u) {
        return AML_ERR_INVALID_ARG;
    }
    if (aml_path_len > UINT16_MAX) {
        return AML_ERR_OVERFLOW;
    }
    if (b->count == SIZE_MAX) {
        return AML_ERR_OVERFLOW;
    }

    int rc = ssdt_builder_reserve(b, b->count + 1u);
    if (rc != AML_OK) {
        return rc;
    }

    uint8_t *path_copy = malloc(aml_path_len);
    if (path_copy == NULL) {
        return AML_ERR_NOMEM;
    }
    memcpy(path_copy, aml_path, aml_path_len);

    ssdt_entry_t *slot = &b->entries[b->count++];
    slot->kind = SSDT_ENTRY_DISABLE_STA;
    slot->aml_path = path_copy;
    slot->aml_path_len = aml_path_len;
    slot->hid = NULL;
    return AML_OK;
}

size_t ssdt_builder_count(const ssdt_builder_t *b) {
    return (b != NULL) ? b->count : 0u;
}

static bool entry_path_seen_before(const ssdt_builder_t *b, size_t idx) {
    const ssdt_entry_t *cur = &b->entries[idx];
    for (size_t j = 0u; j < idx; j++) {
        const ssdt_entry_t *prev = &b->entries[j];
        if (prev->aml_path_len == cur->aml_path_len &&
            memcmp(prev->aml_path, cur->aml_path, cur->aml_path_len) == 0) {
            return true;
        }
    }
    return false;
}

static aml_node_t *build_external_node(const uint8_t *path, size_t path_len) {
    static const uint8_t obj_type_device = 0x06u; /* DeviceObj */
    static const uint8_t arg_count_zero  = 0x00u;

    aml_node_t *ext = aml_alloc_node(AML_OPCODE_ExternalOp, 3u);
    if (ext == NULL) {
        return NULL;
    }

    ext->children[0] = aml_data_node(path, (uint16_t)path_len);
    ext->children[1] = aml_data_node(&obj_type_device, 1u);
    ext->children[2] = aml_data_node(&arg_count_zero, 1u);

    if (ext->children[0] == NULL ||
        ext->children[1] == NULL ||
        ext->children[2] == NULL) {
        aml_free_node(ext, true);
        return NULL;
    }
    return ext;
}

static aml_node_t *build_scope_hid_node(const ssdt_entry_t *e) {
    size_t hid_len = strlen(e->hid);
    uint16_t payload_len = (uint16_t)(7u + hid_len);

    aml_node_t *scope = aml_alloc_node(AML_OPCODE_ScopeOp, 2u);
    if (scope == NULL) {
        return NULL;
    }

    scope->children[0] = aml_data_node(e->aml_path, (uint16_t)e->aml_path_len);
    scope->children[1] = aml_alloc_node(AML_OPCODE__DATA, payload_len);
    if (scope->children[0] == NULL || scope->children[1] == NULL) {
        aml_free_node(scope, true);
        return NULL;
    }

    /* Name (_HID, "<hid>") -> 0x08 "_HID" 0x0D <hid> 0x00 */
    uint8_t *dst = scope->children[1]->data;
    dst[0] = 0x08u; /* NameOp */
    dst[1] = '_';
    dst[2] = 'H';
    dst[3] = 'I';
    dst[4] = 'D';
    dst[5] = 0x0Du; /* StringPrefix */
    memcpy(dst + 6, e->hid, hid_len + 1u);
    return scope;
}

static aml_node_t *build_scope_sta_node(const ssdt_entry_t *e) {
    /* Name (_STA, Zero) -> 0x08 "_STA" 0x00 */
    static const uint8_t sta_zero[6] = { 0x08u, '_', 'S', 'T', 'A', 0x00u };

    aml_node_t *scope = aml_alloc_node(AML_OPCODE_ScopeOp, 2u);
    if (scope == NULL) {
        return NULL;
    }

    scope->children[0] = aml_data_node(e->aml_path, (uint16_t)e->aml_path_len);
    scope->children[1] = aml_data_node(sta_zero, (uint16_t)sizeof(sta_zero));
    if (scope->children[0] == NULL || scope->children[1] == NULL) {
        aml_free_node(scope, true);
        return NULL;
    }
    return scope;
}

static void fill_acpi_ssdt_header(uint8_t *table, size_t total_size) {
    memset(table, 0, ACPI_SDT_HEADER_SIZE);

    /* Signature: "SSDT" */
    memcpy(table + 0, "SSDT", 4u);
    /* Length: little-endian uint32 */
    write_le32(table + 4, (uint32_t)total_size);
    /* Revision: 2 (ACPI 2.0+) */
    table[8] = 2u;
    /* Checksum: computed after body is serialized */
    table[9] = 0u;
    /* OEM ID: 6 bytes */
    memcpy(table + 10, "ACPIFX", 6u);
    /* OEM Table ID: 8 bytes */
    memcpy(table + 16, "ACPIFIX ", 8u);
    /* OEM Revision */
    write_le32(table + 24, 1u);
    /* Creator ID: 4 bytes */
    memcpy(table + 28, "ACFX", 4u);
    /* Creator Revision */
    write_le32(table + 32, 1u);
}

static void finalize_acpi_checksum(uint8_t *table, size_t total_size) {
    table[9] = 0u;
    uint8_t sum = 0u;
    for (size_t i = 0u; i < total_size; i++) {
        sum = (uint8_t)(sum + table[i]);
    }
    table[9] = (uint8_t)(0u - sum);
}

int ssdt_builder_build(
    const ssdt_builder_t *b,
    uint8_t **out_table,
    size_t *out_size
) {
    if (out_table != NULL) {
        *out_table = NULL;
    }
    if (out_size != NULL) {
        *out_size = 0u;
    }
    if (b == NULL || out_table == NULL || out_size == NULL) {
        return AML_ERR_INVALID_ARG;
    }

    if (b->count == 0u) {
        uint8_t *table = malloc(ACPI_SDT_HEADER_SIZE);
        if (table == NULL) {
            return AML_ERR_NOMEM;
        }
        fill_acpi_ssdt_header(table, ACPI_SDT_HEADER_SIZE);
        finalize_acpi_checksum(table, ACPI_SDT_HEADER_SIZE);
        *out_table = table;
        *out_size = ACPI_SDT_HEADER_SIZE;
        return AML_OK;
    }

    /* Root holds 1 If(Zero) block + b->count Scope blocks */
    if (b->count > (size_t)UINT16_MAX - 1u) {
        return AML_ERR_OVERFLOW;
    }

    size_t unique_paths = 0u;
    for (size_t i = 0u; i < b->count; i++) {
        if (!entry_path_seen_before(b, i)) {
            unique_paths++;
        }
    }
    if (unique_paths > (size_t)UINT16_MAX - 1u) {
        return AML_ERR_OVERFLOW;
    }

    aml_node_t *root = aml_alloc_node(AML_OPCODE__ROOT, (uint16_t)(1u + b->count));
    if (root == NULL) {
        return AML_ERR_NOMEM;
    }

    /* Build If (Zero) { External(...) ... } with deduplicated paths */
    aml_node_t *if_zero = aml_alloc_node(AML_OPCODE_IfOp, (uint16_t)(1u + unique_paths));
    if (if_zero == NULL) {
        aml_free_node(root, true);
        return AML_ERR_NOMEM;
    }
    root->children[0] = if_zero;

    if_zero->children[0] = aml_alloc_node(AML_OPCODE_ZeroOp, 0u);
    if (if_zero->children[0] == NULL) {
        aml_free_node(root, true);
        return AML_ERR_NOMEM;
    }

    uint16_t ext_idx = 1u;
    for (size_t i = 0u; i < b->count; i++) {
        if (entry_path_seen_before(b, i)) {
            continue;
        }
        aml_node_t *ext = build_external_node(
            b->entries[i].aml_path,
            b->entries[i].aml_path_len
        );
        if (ext == NULL) {
            aml_free_node(root, true);
            return AML_ERR_NOMEM;
        }
        if_zero->children[ext_idx++] = ext;
    }

    /* Build Scope(...) entries */
    for (size_t i = 0u; i < b->count; i++) {
        const ssdt_entry_t *e = &b->entries[i];
        aml_node_t *scope = NULL;
        if (e->kind == SSDT_ENTRY_HID) {
            scope = build_scope_hid_node(e);
        } else if (e->kind == SSDT_ENTRY_DISABLE_STA) {
            scope = build_scope_sta_node(e);
        } else {
            aml_free_node(root, true);
            return AML_ERR_INVALID_ARG;
        }
        if (scope == NULL) {
            aml_free_node(root, true);
            return AML_ERR_NOMEM;
        }
        root->children[1u + i] = scope;
    }

    size_t aml_size = 0u;
    int rc = aml_node_size(root, &aml_size);
    if (rc != AML_OK) {
        aml_free_node(root, true);
        return rc;
    }

    if (aml_size > (size_t)UINT32_MAX - ACPI_SDT_HEADER_SIZE) {
        aml_free_node(root, true);
        return AML_ERR_OVERFLOW;
    }

    size_t total_size = ACPI_SDT_HEADER_SIZE + aml_size;
    uint8_t *table = malloc(total_size);
    if (table == NULL) {
        aml_free_node(root, true);
        return AML_ERR_NOMEM;
    }

    fill_acpi_ssdt_header(table, total_size);

    size_t written = 0u;
    rc = aml_node_serialize(table + ACPI_SDT_HEADER_SIZE, aml_size, root, &written);
    aml_free_node(root, true);
    if (rc != AML_OK || written != aml_size) {
        free(table);
        return (rc != AML_OK) ? rc : AML_ERR_INVALID_ARG;
    }

    finalize_acpi_checksum(table, total_size);

    *out_table = table;
    *out_size = total_size;
    return AML_OK;
}
