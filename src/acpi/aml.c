/*
 * Minimal, hardened AML serialization library for dynamic SSDT generation.
 * Pure C11 with zero UEFI header dependencies.
 */

#include "acpi/aml.h"

#include <stdlib.h>
#include <string.h>

static int aml_pkg_length_bytes(size_t payload_size, size_t *out_pkg_bytes) {
    if (payload_size <= 62u) {
        *out_pkg_bytes = 1u;
        return AML_OK;
    }
    if (payload_size <= 4093u) {
        *out_pkg_bytes = 2u;
        return AML_OK;
    }
    if (payload_size <= 1048572u) {
        *out_pkg_bytes = 3u;
        return AML_OK;
    }
    if (payload_size <= AML_MAX_PKGLEN_PAYLOAD) {
        *out_pkg_bytes = 4u;
        return AML_OK;
    }
    return AML_ERR_OVERFLOW;
}

static int aml_children_size(const aml_node_t *node, size_t *out_size) {
    if (node->children_num > 0u && node->children == NULL) {
        return AML_ERR_INVALID_ARG;
    }

    size_t total = 0u;
    for (uint16_t i = 0u; i < node->children_num; i++) {
        size_t child_size = 0u;
        int rc = aml_node_size(node->children[i], &child_size);
        if (rc != AML_OK) {
            return rc;
        }
        if (child_size > SIZE_MAX - total) {
            return AML_ERR_OVERFLOW;
        }
        total += child_size;
    }

    *out_size = total;
    return AML_OK;
}

aml_node_t *aml_alloc_node(uint16_t opcode, uint16_t count_or_size) {
    size_t extra = 0u;
    if (opcode == AML_OPCODE__DATA) {
        extra = (size_t)count_or_size;
    } else {
        extra = sizeof(aml_node_t *) * (size_t)count_or_size;
    }

    if (extra > SIZE_MAX - sizeof(aml_node_t)) {
        return NULL;
    }

    aml_node_t *node = malloc(sizeof(aml_node_t) + extra);
    if (node == NULL) {
        return NULL;
    }

    node->opcode = opcode;
    if (extra > 0u) {
        memset(node + 1, 0, extra);
    }

    if (opcode == AML_OPCODE__DATA) {
        node->data_size = count_or_size;
        node->data = (count_or_size > 0u) ? (uint8_t *)(node + 1) : NULL;
    } else {
        node->children_num = count_or_size;
        node->children = (count_or_size > 0u) ? (aml_node_t **)(node + 1) : NULL;
    }

    return node;
}

aml_node_t *aml_data_node(const void *data, uint16_t size) {
    if (size > 0u && data == NULL) {
        return NULL;
    }

    aml_node_t *node = aml_alloc_node(AML_OPCODE__DATA, size);
    if (node == NULL) {
        return NULL;
    }

    if (size > 0u) {
        memcpy(node->data, data, size);
    }
    return node;
}

void aml_free_node(aml_node_t *node, bool recursive) {
    if (node == NULL) {
        return;
    }

    if (recursive && node->opcode != AML_OPCODE__DATA && node->children != NULL) {
        for (uint16_t i = 0u; i < node->children_num; i++) {
            aml_free_node(node->children[i], true);
        }
    }

    free(node);
}

int aml_node_size(const aml_node_t *node, size_t *out_size) {
    if (out_size == NULL) {
        return AML_ERR_INVALID_ARG;
    }

    if (node == NULL) {
        *out_size = 0u;
        return AML_OK;
    }

    size_t payload = 0u;
    size_t pkg_bytes = 0u;
    int rc = AML_OK;

    switch (node->opcode) {
        case AML_OPCODE__DATA:
            if (node->data_size > 0u && node->data == NULL) {
                return AML_ERR_INVALID_ARG;
            }
            *out_size = node->data_size;
            return AML_OK;

        case AML_OPCODE__ROOT:
            return aml_children_size(node, out_size);

        case AML_OPCODE_ScopeOp:
        case AML_OPCODE_BufferOp:
        case AML_OPCODE_IfOp:
            rc = aml_children_size(node, &payload);
            if (rc != AML_OK) {
                return rc;
            }
            rc = aml_pkg_length_bytes(payload, &pkg_bytes);
            if (rc != AML_OK) {
                return rc;
            }
            if (payload > SIZE_MAX - 1u - pkg_bytes) {
                return AML_ERR_OVERFLOW;
            }
            *out_size = 1u + pkg_bytes + payload;
            return AML_OK;

        case AML_OPCODE_DeviceOp:
            rc = aml_children_size(node, &payload);
            if (rc != AML_OK) {
                return rc;
            }
            rc = aml_pkg_length_bytes(payload, &pkg_bytes);
            if (rc != AML_OK) {
                return rc;
            }
            if (payload > SIZE_MAX - 2u - pkg_bytes) {
                return AML_ERR_OVERFLOW;
            }
            *out_size = 2u + pkg_bytes + payload;
            return AML_OK;

        case AML_OPCODE_ExternalOp:
            rc = aml_children_size(node, &payload);
            if (rc != AML_OK) {
                return rc;
            }
            if (payload > SIZE_MAX - 1u) {
                return AML_ERR_OVERFLOW;
            }
            *out_size = 1u + payload;
            return AML_OK;

        case AML_OPCODE_ZeroOp:
        case AML_OPCODE_OneOp:
            if (node->children_num != 0u) {
                return AML_ERR_INVALID_ARG;
            }
            *out_size = 1u;
            return AML_OK;

        default:
            return AML_ERR_NOT_IMPLEMENTED;
    }
}

static int aml_write_pkg_length(
    uint8_t *buf,
    size_t buf_cap,
    size_t *pos,
    size_t payload_size
) {
    size_t pkg_bytes = 0u;
    int rc = aml_pkg_length_bytes(payload_size, &pkg_bytes);
    if (rc != AML_OK) {
        return rc;
    }

    if (pkg_bytes > buf_cap - *pos) {
        return AML_ERR_BUFFER_TOO_SMALL;
    }

    uint32_t pkg_len = (uint32_t)(payload_size + pkg_bytes);
    switch (pkg_bytes) {
        case 1u:
            buf[(*pos)++] = (uint8_t)(pkg_len & 0x3Fu);
            break;
        case 2u:
            buf[(*pos)++] = (uint8_t)(0x40u | (pkg_len & 0x0Fu));
            buf[(*pos)++] = (uint8_t)((pkg_len >> 4) & 0xFFu);
            break;
        case 3u:
            buf[(*pos)++] = (uint8_t)(0x80u | (pkg_len & 0x0Fu));
            buf[(*pos)++] = (uint8_t)((pkg_len >> 4) & 0xFFu);
            buf[(*pos)++] = (uint8_t)((pkg_len >> 12) & 0xFFu);
            break;
        case 4u:
            buf[(*pos)++] = (uint8_t)(0xC0u | (pkg_len & 0x0Fu));
            buf[(*pos)++] = (uint8_t)((pkg_len >> 4) & 0xFFu);
            buf[(*pos)++] = (uint8_t)((pkg_len >> 12) & 0xFFu);
            buf[(*pos)++] = (uint8_t)((pkg_len >> 20) & 0xFFu);
            break;
        default:
            return AML_ERR_OVERFLOW;
    }

    return AML_OK;
}

static int aml_serialize_into(
    uint8_t *buf,
    size_t buf_cap,
    size_t *pos,
    const aml_node_t *node
) {
    if (node == NULL) {
        return AML_OK;
    }

    int rc = AML_OK;
    size_t payload = 0u;

    switch (node->opcode) {
        case AML_OPCODE__DATA:
            if (node->data_size > 0u) {
                if (node->data == NULL) {
                    return AML_ERR_INVALID_ARG;
                }
                if ((size_t)node->data_size > buf_cap - *pos) {
                    return AML_ERR_BUFFER_TOO_SMALL;
                }
                memcpy(buf + *pos, node->data, node->data_size);
                *pos += node->data_size;
            }
            return AML_OK;

        case AML_OPCODE__ROOT:
            if (node->children_num > 0u && node->children == NULL) {
                return AML_ERR_INVALID_ARG;
            }
            for (uint16_t i = 0u; i < node->children_num; i++) {
                rc = aml_serialize_into(buf, buf_cap, pos, node->children[i]);
                if (rc != AML_OK) {
                    return rc;
                }
            }
            return AML_OK;

        case AML_OPCODE_ScopeOp:
        case AML_OPCODE_BufferOp:
        case AML_OPCODE_IfOp:
            rc = aml_children_size(node, &payload);
            if (rc != AML_OK) {
                return rc;
            }
            if (1u > buf_cap - *pos) {
                return AML_ERR_BUFFER_TOO_SMALL;
            }
            buf[(*pos)++] = (uint8_t)(node->opcode & 0xFFu);
            rc = aml_write_pkg_length(buf, buf_cap, pos, payload);
            if (rc != AML_OK) {
                return rc;
            }
            for (uint16_t i = 0u; i < node->children_num; i++) {
                rc = aml_serialize_into(buf, buf_cap, pos, node->children[i]);
                if (rc != AML_OK) {
                    return rc;
                }
            }
            return AML_OK;

        case AML_OPCODE_DeviceOp:
            rc = aml_children_size(node, &payload);
            if (rc != AML_OK) {
                return rc;
            }
            if (2u > buf_cap - *pos) {
                return AML_ERR_BUFFER_TOO_SMALL;
            }
            buf[(*pos)++] = (uint8_t)((node->opcode >> 8) & 0xFFu);
            buf[(*pos)++] = (uint8_t)(node->opcode & 0xFFu);
            rc = aml_write_pkg_length(buf, buf_cap, pos, payload);
            if (rc != AML_OK) {
                return rc;
            }
            for (uint16_t i = 0u; i < node->children_num; i++) {
                rc = aml_serialize_into(buf, buf_cap, pos, node->children[i]);
                if (rc != AML_OK) {
                    return rc;
                }
            }
            return AML_OK;

        case AML_OPCODE_ExternalOp:
            if (node->children_num > 0u && node->children == NULL) {
                return AML_ERR_INVALID_ARG;
            }
            if (1u > buf_cap - *pos) {
                return AML_ERR_BUFFER_TOO_SMALL;
            }
            buf[(*pos)++] = (uint8_t)(node->opcode & 0xFFu);
            for (uint16_t i = 0u; i < node->children_num; i++) {
                rc = aml_serialize_into(buf, buf_cap, pos, node->children[i]);
                if (rc != AML_OK) {
                    return rc;
                }
            }
            return AML_OK;

        case AML_OPCODE_ZeroOp:
        case AML_OPCODE_OneOp:
            if (node->children_num != 0u) {
                return AML_ERR_INVALID_ARG;
            }
            if (1u > buf_cap - *pos) {
                return AML_ERR_BUFFER_TOO_SMALL;
            }
            buf[(*pos)++] = (uint8_t)(node->opcode & 0xFFu);
            return AML_OK;

        default:
            return AML_ERR_NOT_IMPLEMENTED;
    }
}

int aml_node_serialize(
    uint8_t *buf,
    size_t buf_cap,
    const aml_node_t *node,
    size_t *out_written
) {
    if (out_written != NULL) {
        *out_written = 0u;
    }
    if (buf == NULL) {
        return AML_ERR_INVALID_ARG;
    }

    size_t total_size = 0u;
    int rc = aml_node_size(node, &total_size);
    if (rc != AML_OK) {
        return rc;
    }
    if (total_size > buf_cap) {
        return AML_ERR_BUFFER_TOO_SMALL;
    }

    size_t pos = 0u;
    rc = aml_serialize_into(buf, buf_cap, &pos, node);
    if (rc != AML_OK) {
        return rc;
    }

    if (out_written != NULL) {
        *out_written = pos;
    }
    return AML_OK;
}

int aml_encode_devpath(
    const char (*segments)[4],
    size_t depth,
    uint8_t **out_buf,
    size_t *out_len
) {
    if (out_buf != NULL) {
        *out_buf = NULL;
    }
    if (out_len != NULL) {
        *out_len = 0u;
    }
    if (segments == NULL || out_buf == NULL || out_len == NULL) {
        return AML_ERR_INVALID_ARG;
    }
    if (depth == 0u || depth > 255u) {
        return AML_ERR_INVALID_ARG;
    }

    size_t len = 0u;
    if (depth == 1u) {
        len = 1u + 4u;
    } else if (depth == 2u) {
        len = 2u + 8u;
    } else {
        len = 3u + depth * 4u;
    }

    uint8_t *buf = malloc(len);
    if (buf == NULL) {
        return AML_ERR_NOMEM;
    }

    if (depth == 1u) {
        buf[0] = '\\';
        memcpy(buf + 1, segments[0], 4u);
    } else if (depth == 2u) {
        buf[0] = '\\';
        buf[1] = '.';
        memcpy(buf + 2, segments[0], 4u);
        memcpy(buf + 6, segments[1], 4u);
    } else {
        buf[0] = '\\';
        buf[1] = '/';
        buf[2] = (uint8_t)depth;
        for (size_t i = 0u; i < depth; i++) {
            memcpy(buf + 3u + i * 4u, segments[i], 4u);
        }
    }

    *out_buf = buf;
    *out_len = len;
    return AML_OK;
}
