#ifndef ACPIFIX_ACPI_AML_H
#define ACPIFIX_ACPI_AML_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Special pseudo-opcodes for raw byte payloads and top-level lists */
#define AML_OPCODE__DATA      0xff00u
#define AML_OPCODE__ROOT      0xff01u

/* Standard ACPI AML opcodes supported by this minimal serializer */
#define AML_OPCODE_ZeroOp     0x00u
#define AML_OPCODE_OneOp      0x01u
#define AML_OPCODE_ScopeOp    0x10u
#define AML_OPCODE_BufferOp   0x11u
#define AML_OPCODE_ExternalOp 0x15u
#define AML_OPCODE_IfOp       0xa0u
#define AML_OPCODE_DeviceOp   0x5b82u

/*
 * Maximum payload size for an ACPI PkgLength container (ScopeOp, IfOp, BufferOp, DeviceOp):
 * 28-bit maximum PkgLength value (0x0FFFFFFF) minus the 4-byte PkgLength field.
 */
#define AML_MAX_PKGLEN_PAYLOAD (0x0FFFFFFFu - 4u)

enum {
    AML_OK                   =  0,
    AML_ERR_NOT_IMPLEMENTED  = -1,
    AML_ERR_BUFFER_TOO_SMALL = -2,
    AML_ERR_INVALID_ARG      = -3,
    AML_ERR_OVERFLOW         = -4,
    AML_ERR_NOMEM            = -5,
    AML_ERR_ALREADY_EXISTS   = -6,
};

typedef struct aml_node {
    uint16_t opcode;
    union {
        struct {
            uint16_t children_num;
            struct aml_node **children;
        };
        struct {
            uint16_t data_size;
            uint8_t *data;
        };
    };
} aml_node_t;

/*
 * Allocate an AML node.
 * For AML_OPCODE__DATA, count_or_size is the byte length of the data payload.
 * For all other opcodes, count_or_size is the number of child slots.
 * Returns NULL on allocation failure.
 */
aml_node_t *aml_alloc_node(uint16_t opcode, uint16_t count_or_size);

/*
 * Allocate an AML_OPCODE__DATA node initialized with a copy of data[0..size-1].
 * Returns NULL if (size > 0 && data == NULL) or on allocation failure.
 */
aml_node_t *aml_data_node(const void *data, uint16_t size);

/*
 * Free an AML node. If recursive is true and the node is not AML_OPCODE__DATA,
 * all non-NULL child nodes are also freed recursively.
 */
void aml_free_node(aml_node_t *node, bool recursive);

/*
 * Compute the serialized byte size of node and store it in *out_size.
 * A NULL node has serialized size 0.
 * Returns AML_OK on success or a negative AML_ERR_* code on failure.
 */
int aml_node_size(const aml_node_t *node, size_t *out_size);

/*
 * Serialize node into buf (of capacity buf_cap bytes).
 * If out_written is non-NULL, *out_written receives the number of bytes written
 * (or 0 on error).
 * Returns AML_OK on success or a negative AML_ERR_* code on failure.
 */
int aml_node_serialize(
    uint8_t *buf,
    size_t buf_cap,
    const aml_node_t *node,
    size_t *out_written
);

/*
 * Encode a root-relative ACPI NameString from 4-byte NameSeg segments.
 * - depth == 1:          "\\" + seg[0]                        (5 bytes)
 * - depth == 2:          "\\." + seg[0] + seg[1]              (10 bytes)
 * - 3 <= depth <= 255:   "\\/" + (uint8_t)depth + seg[0..n-1] (3 + 4*depth bytes)
 * Caller owns *out_buf and must release it with free().
 * Returns AML_OK on success or a negative AML_ERR_* code on failure.
 */
int aml_encode_devpath(
    const char (*segments)[4],
    size_t depth,
    uint8_t **out_buf,
    size_t *out_len
);

#endif /* ACPIFIX_ACPI_AML_H */
