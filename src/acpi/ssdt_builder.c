/*
 * Shared SSDT patch collector and ACPI SSDT serializer.
 * Pure C11 with zero UEFI header dependencies.
 */

#include "acpi/ssdt_builder.h"
#include "acpi/aml.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define ACPI_SDT_HEADER_SIZE 36u
#define SSDT_INITIAL_CAP      8u

static void write_le16(uint8_t *dst, uint16_t val) {
    dst[0] = (uint8_t)(val & 0xFFu);
    dst[1] = (uint8_t)((val >> 8) & 0xFFu);
}

static void write_le32(uint8_t *dst, uint32_t val) {
    dst[0] = (uint8_t)(val & 0xFFu);
    dst[1] = (uint8_t)((val >> 8) & 0xFFu);
    dst[2] = (uint8_t)((val >> 16) & 0xFFu);
    dst[3] = (uint8_t)((val >> 24) & 0xFFu);
}

static void write_le64(uint8_t *dst, uint64_t val) {
    for (size_t i = 0u; i < 8u; i++) {
        dst[i] = (uint8_t)((val >> (i * 8u)) & 0xFFu);
    }
}

static bool is_valid_nameseg(const char name4[4]) {
    if (name4 == NULL) {
        return false;
    }
    char c0 = name4[0];
    if (!((c0 >= 'A' && c0 <= 'Z') || c0 == '_')) {
        return false;
    }
    for (size_t i = 1u; i < 4u; i++) {
        char c = name4[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
    }
    return true;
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
}

int ssdt_builder_add_hid(
    ssdt_builder_t *b,
    const uint8_t *aml_path,
    size_t aml_path_len,
    const char *hid
) {
    if (b == NULL || aml_path == NULL || aml_path_len == 0u ||
        hid == NULL || hid[0] == '\0') {
        return AML_ERR_INVALID_ARG;
    }
    if (aml_path_len > UINT16_MAX) {
        return AML_ERR_OVERFLOW;
    }

    size_t hid_len = strlen(hid);
    /* NameOp (1) + "_HID" (4) + StringPrefix (1) + hid + NUL (1) must fit uint16_t */
    if (hid_len > (size_t)UINT16_MAX - 7u) {
        return AML_ERR_OVERFLOW;
    }

    for (size_t i = 0u; i < b->count; i++) {
        const ssdt_entry_t *e = &b->entries[i];
        if (e->kind == SSDT_ENTRY_HID &&
            e->aml_path_len == aml_path_len &&
            memcmp(e->aml_path, aml_path, aml_path_len) == 0) {
            return AML_ERR_ALREADY_EXISTS;
        }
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
    memcpy(hid_copy, hid, hid_len + 1u);

    ssdt_entry_t *slot = &b->entries[b->count++];
    memset(slot, 0, sizeof(*slot));
    slot->kind = SSDT_ENTRY_HID;
    slot->aml_path = path_copy;
    slot->aml_path_len = aml_path_len;
    slot->hid = hid_copy;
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

    for (size_t i = 0u; i < b->count; i++) {
        const ssdt_entry_t *e = &b->entries[i];
        if (e->kind == SSDT_ENTRY_DISABLE_STA &&
            e->aml_path_len == aml_path_len &&
            memcmp(e->aml_path, aml_path, aml_path_len) == 0) {
            return AML_ERR_ALREADY_EXISTS;
        }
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
    memset(slot, 0, sizeof(*slot));
    slot->kind = SSDT_ENTRY_DISABLE_STA;
    slot->aml_path = path_copy;
    slot->aml_path_len = aml_path_len;
    return AML_OK;
}

int ssdt_builder_add_mmio_device(
    ssdt_builder_t *b,
    const char name4[4],
    const char *hid,
    uint32_t uid,
    uint32_t sta,
    uint64_t base_addr,
    uint64_t length
) {
    static const uint8_t sb_path[5] = { '\\', '_', 'S', 'B', '_' };

    if (b == NULL || !is_valid_nameseg(name4) ||
        hid == NULL || hid[0] == '\0' || length == 0u) {
        return AML_ERR_INVALID_ARG;
    }
    if (length - 1u > UINT64_MAX - base_addr) {
        return AML_ERR_OVERFLOW;
    }

    size_t hid_len = strlen(hid);
    if (hid_len > (size_t)UINT16_MAX - 7u) {
        return AML_ERR_OVERFLOW;
    }

    for (size_t i = 0u; i < b->count; i++) {
        const ssdt_entry_t *e = &b->entries[i];
        if (e->kind == SSDT_ENTRY_MMIO_DEVICE &&
            e->aml_path_len == sizeof(sb_path) &&
            memcmp(e->aml_path, sb_path, sizeof(sb_path)) == 0 &&
            memcmp(e->device_name, name4, 4u) == 0) {
            return AML_ERR_ALREADY_EXISTS;
        }
    }

    if (b->count == SIZE_MAX) {
        return AML_ERR_OVERFLOW;
    }

    int rc = ssdt_builder_reserve(b, b->count + 1u);
    if (rc != AML_OK) {
        return rc;
    }

    uint8_t *path_copy = malloc(sizeof(sb_path));
    if (path_copy == NULL) {
        return AML_ERR_NOMEM;
    }
    memcpy(path_copy, sb_path, sizeof(sb_path));

    char *hid_copy = malloc(hid_len + 1u);
    if (hid_copy == NULL) {
        free(path_copy);
        return AML_ERR_NOMEM;
    }
    memcpy(hid_copy, hid, hid_len + 1u);

    ssdt_entry_t *slot = &b->entries[b->count++];
    memset(slot, 0, sizeof(*slot));
    slot->kind = SSDT_ENTRY_MMIO_DEVICE;
    slot->aml_path = path_copy;
    slot->aml_path_len = sizeof(sb_path);
    slot->hid = hid_copy;
    memcpy(slot->device_name, name4, 4u);
    slot->uid = uid;
    slot->sta = sta;
    slot->mmio_base = base_addr;
    slot->mmio_len = length;
    return AML_OK;
}

size_t ssdt_builder_count(const ssdt_builder_t *b) {
    return (b != NULL) ? b->count : 0u;
}

static bool is_predefined_root_scope(const uint8_t *path, size_t len) {
    static const char k_predefined[5][4] = {
        { '_', 'S', 'B', '_' },
        { '_', 'G', 'P', 'E' },
        { '_', 'P', 'R', '_' },
        { '_', 'S', 'I', '_' },
        { '_', 'T', 'Z', '_' },
    };
    if (path == NULL || len != 5u || path[0] != '\\') {
        return false;
    }
    for (size_t i = 0u; i < 5u; i++) {
        if (memcmp(path + 1, k_predefined[i], 4u) == 0) {
            return true;
        }
    }
    return false;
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

static aml_node_t *build_name_string_node(const char name4[4], const char *str) {
    size_t str_len = strlen(str);
    uint16_t payload_len = (uint16_t)(7u + str_len);

    aml_node_t *node = aml_alloc_node(AML_OPCODE__DATA, payload_len);
    if (node == NULL) {
        return NULL;
    }

    /* Name (<name4>, "<str>") -> 0x08 <name4> 0x0D <str> 0x00 */
    uint8_t *dst = node->data;
    dst[0] = 0x08u; /* NameOp */
    memcpy(dst + 1, name4, 4u);
    dst[5] = 0x0Du; /* StringPrefix */
    memcpy(dst + 6, str, str_len + 1u);
    return node;
}

static aml_node_t *build_name_uint32_node(const char name4[4], uint32_t val) {
    uint8_t buf[10];
    size_t len = 5u;

    buf[0] = 0x08u; /* NameOp */
    memcpy(buf + 1, name4, 4u);

    if (val == 0u) {
        buf[len++] = 0x00u; /* ZeroOp */
    } else if (val == 1u) {
        buf[len++] = 0x01u; /* OneOp */
    } else if (val <= 0xFFu) {
        buf[len++] = 0x0Au; /* BytePrefix */
        buf[len++] = (uint8_t)val;
    } else if (val <= 0xFFFFu) {
        buf[len++] = 0x0Bu; /* WordPrefix */
        write_le16(buf + len, (uint16_t)val);
        len += 2u;
    } else {
        buf[len++] = 0x0Cu; /* DWordPrefix */
        write_le32(buf + len, val);
        len += 4u;
    }

    return aml_data_node(buf, (uint16_t)len);
}

static aml_node_t *build_crs_qword_mem_buffer_node(uint64_t base_addr, uint64_t length) {
    /*
     * ResourceTemplate () {
     *     QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed,
     *                  NonCacheable, ReadWrite, 0, base_addr,
     *                  base_addr + length - 1, 0, length,
     *                  ,, , AddressRangeMemory, TypeStatic)
     * }
     *
     * QWord Address Space Descriptor (ACPI 6.5 §6.4.3.5.1):
     *   [0]      0x8A       Large item: QWord Address Space Descriptor
     *   [1..2]   0x002B     Descriptor body length = 43 bytes
     *   [3]      0x00       Resource Type = Memory Range
     *   [4]      0x0D       General Flags: Consumer (bit0=1), PosDecode (bit1=0),
     *                       MinFixed (bit2=1), MaxFixed (bit3=1)
     *   [5]      0x01       Type-Specific Flags: ReadWrite (bit0=1),
     *                       NonCacheable (bits[2:1]=00),
     *                       AddressRangeMemory (bits[4:3]=00),
     *                       TypeStatic (bit5=0)
     *   [6..13]  0          Address Space Granularity
     *   [14..21] base_addr  Address Range Minimum
     *   [22..29] range_max  Address Range Maximum (base_addr + length - 1)
     *   [30..37] 0          Address Translation Offset
     *   [38..45] length     Address Length
     *   [46..47] 0x79 0x00  End Tag (no checksum)
     */
    uint8_t res[48];
    memset(res, 0, sizeof(res));
    res[0] = 0x8Au;
    write_le16(res + 1, 43u);
    res[3] = 0x00u;
    res[4] = 0x0Du;
    res[5] = 0x01u;
    write_le64(res + 6, 0ULL);
    write_le64(res + 14, base_addr);
    write_le64(res + 22, base_addr + (length - 1ULL));
    write_le64(res + 30, 0ULL);
    write_le64(res + 38, length);
    res[46] = 0x79u;
    res[47] = 0x00u;

    static const uint8_t buf_size_prefix[2] = { 0x0Au, (uint8_t)sizeof(res) };

    aml_node_t *buf_node = aml_alloc_node(AML_OPCODE_BufferOp, 2u);
    if (buf_node == NULL) {
        return NULL;
    }

    buf_node->children[0] = aml_data_node(buf_size_prefix, (uint16_t)sizeof(buf_size_prefix));
    buf_node->children[1] = aml_data_node(res, (uint16_t)sizeof(res));
    if (buf_node->children[0] == NULL || buf_node->children[1] == NULL) {
        aml_free_node(buf_node, true);
        return NULL;
    }
    return buf_node;
}

static aml_node_t *build_scope_hid_node(const ssdt_entry_t *e) {
    aml_node_t *scope = aml_alloc_node(AML_OPCODE_ScopeOp, 2u);
    if (scope == NULL) {
        return NULL;
    }

    scope->children[0] = aml_data_node(e->aml_path, (uint16_t)e->aml_path_len);
    scope->children[1] = build_name_string_node("_HID", e->hid);
    if (scope->children[0] == NULL || scope->children[1] == NULL) {
        aml_free_node(scope, true);
        return NULL;
    }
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

static aml_node_t *build_scope_mmio_device_node(const ssdt_entry_t *e) {
    static const uint8_t name_crs_prefix[5] = { 0x08u, '_', 'C', 'R', 'S' };

    aml_node_t *dev = aml_alloc_node(AML_OPCODE_DeviceOp, 6u);
    if (dev == NULL) {
        return NULL;
    }

    dev->children[0] = aml_data_node(e->device_name, 4u);
    dev->children[1] = build_name_string_node("_HID", e->hid);
    dev->children[2] = build_name_uint32_node("_UID", e->uid);
    dev->children[3] = build_name_uint32_node("_STA", e->sta);
    dev->children[4] = aml_data_node(name_crs_prefix, (uint16_t)sizeof(name_crs_prefix));
    dev->children[5] = build_crs_qword_mem_buffer_node(e->mmio_base, e->mmio_len);

    for (uint16_t i = 0u; i < 6u; i++) {
        if (dev->children[i] == NULL) {
            aml_free_node(dev, true);
            return NULL;
        }
    }

    aml_node_t *scope = aml_alloc_node(AML_OPCODE_ScopeOp, 2u);
    if (scope == NULL) {
        aml_free_node(dev, true);
        return NULL;
    }

    scope->children[0] = aml_data_node(e->aml_path, (uint16_t)e->aml_path_len);
    scope->children[1] = dev;
    if (scope->children[0] == NULL) {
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

    /* Root holds optional If(Zero) block + b->count Scope blocks */
    if (b->count > (size_t)UINT16_MAX - 1u) {
        return AML_ERR_OVERFLOW;
    }

    size_t unique_paths = 0u;
    for (size_t i = 0u; i < b->count; i++) {
        if (is_predefined_root_scope(b->entries[i].aml_path, b->entries[i].aml_path_len)) {
            continue;
        }
        if (!entry_path_seen_before(b, i)) {
            unique_paths++;
        }
    }
    if (unique_paths > (size_t)UINT16_MAX - 1u) {
        return AML_ERR_OVERFLOW;
    }

    uint16_t scope_base = (unique_paths > 0u) ? 1u : 0u;
    aml_node_t *root = aml_alloc_node(AML_OPCODE__ROOT, (uint16_t)(scope_base + b->count));
    if (root == NULL) {
        return AML_ERR_NOMEM;
    }

    if (unique_paths > 0u) {
        /* Build If (Zero) { External(...) ... } with deduplicated non-predefined paths */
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
            if (is_predefined_root_scope(b->entries[i].aml_path, b->entries[i].aml_path_len)) {
                continue;
            }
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
    }

    /* Build Scope(...) entries */
    for (size_t i = 0u; i < b->count; i++) {
        const ssdt_entry_t *e = &b->entries[i];
        aml_node_t *scope = NULL;
        if (e->kind == SSDT_ENTRY_HID) {
            scope = build_scope_hid_node(e);
        } else if (e->kind == SSDT_ENTRY_DISABLE_STA) {
            scope = build_scope_sta_node(e);
        } else if (e->kind == SSDT_ENTRY_MMIO_DEVICE) {
            scope = build_scope_mmio_device_node(e);
        } else {
            aml_free_node(root, true);
            return AML_ERR_INVALID_ARG;
        }
        if (scope == NULL) {
            aml_free_node(root, true);
            return AML_ERR_NOMEM;
        }
        root->children[scope_base + i] = scope;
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
