#define _POSIX_C_SOURCE 200809L

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "acpi/aml.h"
#include "acpi/dixy_hid.h"
#include "acpi/dsdt_missing_hid.h"
#include "acpi/ssdt_builder.h"
#include "acpi/uacpi_glue.h"
#include "common/log.h"
#include "core/context.h"
#include "core/fix.h"
#include "hi1620/hob_ddrc.h"
#include "hi1620/pcct_fix.h"
#include "uefi/uefi_acpi.h"
#include "uefi/uefi_hob.h"
#include "mock_uefi.h"
#include "test_framework.h"

#pragma push_macro("_MSC_VER")
#undef _MSC_VER
#ifndef UACPI_OVERRIDE_TYPES
#define UACPI_OVERRIDE_TYPES
#endif
#include <uacpi/acpi.h>
#include <uacpi/namespace.h>
#include <uacpi/opregion.h>
#include <uacpi/resources.h>
#include <uacpi/tables.h>
#include <uacpi/uacpi.h>
#include <uacpi/utilities.h>
#pragma pop_macro("_MSC_VER")

/* --- Byte buffer builder for synthetic ACPI tables / AML --- */

typedef struct {
    uint8_t *data;
    size_t   len;
    size_t   cap;
} byte_buf_t;

static void bb_init(byte_buf_t *b) {
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static void bb_free(byte_buf_t *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static void bb_reserve(byte_buf_t *b, size_t extra) {
    size_t needed = b->len + extra;
    if (needed <= b->cap) {
        return;
    }
    size_t new_cap = (b->cap == 0) ? 128u : b->cap;
    while (new_cap < needed) {
        new_cap *= 2u;
    }
    uint8_t *grown = (uint8_t *)realloc(b->data, new_cap);
    ASSERT_NOT_NULL(grown);
    b->data = grown;
    b->cap = new_cap;
}

static void bb_push(byte_buf_t *b, uint8_t v) {
    bb_reserve(b, 1u);
    b->data[b->len++] = v;
}

static void bb_push_bytes(byte_buf_t *b, const void *src, size_t n) {
    if (n == 0) {
        return;
    }
    bb_reserve(b, n);
    memcpy(b->data + b->len, src, n);
    b->len += n;
}

static void bb_push_le16(byte_buf_t *b, uint16_t v) {
    uint8_t tmp[2] = {
        (uint8_t)(v & 0xFFu),
        (uint8_t)((v >> 8) & 0xFFu),
    };
    bb_push_bytes(b, tmp, sizeof(tmp));
}

static void bb_push_le64(byte_buf_t *b, uint64_t v) {
    uint8_t tmp[8];
    for (size_t i = 0; i < 8u; i++) {
        tmp[i] = (uint8_t)((v >> (i * 8u)) & 0xFFu);
    }
    bb_push_bytes(b, tmp, sizeof(tmp));
}

static void bb_push_pkglength(byte_buf_t *b, size_t payload_len) {
    if (payload_len <= 62u) {
        bb_push(b, (uint8_t)(payload_len + 1u));
    } else if (payload_len <= 4093u) {
        size_t total = payload_len + 2u;
        bb_push(b, (uint8_t)(0x40u | (total & 0x0Fu)));
        bb_push(b, (uint8_t)((total >> 4) & 0xFFu));
    } else {
        size_t total = payload_len + 3u;
        bb_push(b, (uint8_t)(0x80u | (total & 0x0Fu)));
        bb_push(b, (uint8_t)((total >> 4) & 0xFFu));
        bb_push(b, (uint8_t)((total >> 12) & 0xFFu));
    }
}

/* --- AML fragment helpers --- */

static void aml_emit_name_hid(byte_buf_t *b, const char *hid) {
    bb_push(b, 0x08u); /* NameOp */
    bb_push_bytes(b, "_HID", 4u);
    bb_push(b, 0x0Du); /* StringPrefix */
    bb_push_bytes(b, hid, strlen(hid) + 1u);
}

static void aml_emit_name_cid_pkg(byte_buf_t *b, const char *const *cids, size_t count) {
    byte_buf_t pkg;
    bb_init(&pkg);

    bb_push(&pkg, (uint8_t)count); /* NumElements */
    for (size_t i = 0u; i < count; i++) {
        bb_push(&pkg, 0x0Du); /* StringPrefix */
        bb_push_bytes(&pkg, cids[i], strlen(cids[i]) + 1u);
    }

    bb_push(b, 0x08u); /* NameOp */
    bb_push_bytes(b, "_CID", 4u);
    bb_push(b, 0x12u); /* PackageOp */
    bb_push_pkglength(b, pkg.len);
    bb_push_bytes(b, pkg.data, pkg.len);
    bb_free(&pkg);
}

static void aml_emit_name_cid_str(byte_buf_t *b, const char *cid) {
    bb_push(b, 0x08u); /* NameOp */
    bb_push_bytes(b, "_CID", 4u);
    bb_push(b, 0x0Du); /* StringPrefix */
    bb_push_bytes(b, cid, strlen(cid) + 1u);
}

static void aml_emit_name_cid_dword(byte_buf_t *b, uint32_t eisa_id) {
    uint8_t le[4] = {
        (uint8_t)(eisa_id & 0xFFu),
        (uint8_t)((eisa_id >> 8) & 0xFFu),
        (uint8_t)((eisa_id >> 16) & 0xFFu),
        (uint8_t)((eisa_id >> 24) & 0xFFu),
    };
    bb_push(b, 0x08u); /* NameOp */
    bb_push_bytes(b, "_CID", 4u);
    bb_push(b, 0x0Cu); /* DWordPrefix */
    bb_push_bytes(b, le, sizeof(le));
}

static void aml_emit_failing_method(byte_buf_t *b, const char name4[4]) {
    /*
     * Method (<name4>, 0, NotSerialized) {
     *     Return (Buffer (1) { 0x00 })
     * }
     * Returning a Buffer from _HID or _ADR causes uACPI type validation to fail
     * (leaving HAS_HID/HAS_ADR clear in node_info) while the child node exists.
     */
    static const uint8_t body[] = {
        0x00u,                   /* MethodFlags: 0 args, NotSerialized */
        0xA4u,                   /* ReturnOp */
        0x11u, 0x04u,            /* BufferOp, PkgLength = 4 */
        0x0Au, 0x01u,            /* BytePrefix 1 */
        0x00u,                   /* 1 data byte */
    };
    bb_push(b, 0x14u); /* MethodOp */
    bb_push_pkglength(b, 4u + sizeof(body));
    bb_push_bytes(b, name4, 4u);
    bb_push_bytes(b, body, sizeof(body));
}

static void aml_emit_alias(byte_buf_t *b, const char src4[4], const char alias4[4]) {
    bb_push(b, 0x06u); /* AliasOp */
    bb_push_bytes(b, src4, 4u);
    bb_push_bytes(b, alias4, 4u);
}

static void aml_emit_name_sta_byte(byte_buf_t *b, uint8_t sta_val) {
    bb_push(b, 0x08u); /* NameOp */
    bb_push_bytes(b, "_STA", 4u);
    if (sta_val == 0u) {
        bb_push(b, 0x00u); /* ZeroOp */
    } else {
        bb_push(b, 0x0Au); /* BytePrefix */
        bb_push(b, sta_val);
    }
}

static void aml_emit_name_crs_qword_mem(byte_buf_t *b, uint64_t base, uint64_t len) {
    byte_buf_t res;
    bb_init(&res);

    /* QWord Address Space Descriptor (ACPI 6.5 §6.4.3.5.1) */
    bb_push(&res, 0x8Au);       /* Large item: QWord Address Space */
    bb_push_le16(&res, 43u);    /* Descriptor body length */
    bb_push(&res, 0x00u);       /* Resource Type: Memory Range */
    bb_push(&res, 0x0Du);       /* General Flags: Consumer, PosDecode, MinFixed, MaxFixed */
    bb_push(&res, 0x01u);       /* Type Specific Flags: ReadWrite, NonCacheable */
    bb_push_le64(&res, 0ULL);   /* Granularity */
    bb_push_le64(&res, base);   /* AddressRangeMinimum */
    bb_push_le64(&res, base + len - 1ULL); /* AddressRangeMaximum */
    bb_push_le64(&res, 0ULL);   /* AddressTranslationOffset */
    bb_push_le64(&res, len);    /* AddressLength */
    /* End Tag */
    bb_push(&res, 0x79u);
    bb_push(&res, 0x00u);

    /* Buffer (res.len) { ... } */
    byte_buf_t buf_body;
    bb_init(&buf_body);
    bb_push(&buf_body, 0x0Au); /* BytePrefix */
    bb_push(&buf_body, (uint8_t)res.len);
    bb_push_bytes(&buf_body, res.data, res.len);

    bb_push(b, 0x08u); /* NameOp */
    bb_push_bytes(b, "_CRS", 4u);
    bb_push(b, 0x11u); /* BufferOp */
    bb_push_pkglength(b, buf_body.len);
    bb_push_bytes(b, buf_body.data, buf_body.len);

    bb_free(&buf_body);
    bb_free(&res);
}

static void aml_emit_device(byte_buf_t *b, const char name4[4], const byte_buf_t *body) {
    size_t payload = 4u + (body != NULL ? body->len : 0u);
    bb_push(b, 0x5Bu); /* ExtOpPrefix */
    bb_push(b, 0x82u); /* DeviceOp */
    bb_push_pkglength(b, payload);
    bb_push_bytes(b, name4, 4u);
    if (body != NULL && body->len > 0u) {
        bb_push_bytes(b, body->data, body->len);
    }
}

/* --- Synthetic ACPI table bundle (RSDP + XSDT + FADT + DSDT) --- */

static uint8_t acpi_sum(const uint8_t *buf, size_t len) {
    uint8_t s = 0u;
    for (size_t i = 0; i < len; i++) {
        s = (uint8_t)(s + buf[i]);
    }
    return s;
}

static void finalize_sdt_header(
    struct acpi_sdt_hdr *hdr,
    const char sig[4],
    uint32_t length,
    uint8_t revision
) {
    memset(hdr, 0, sizeof(*hdr));
    memcpy(hdr->signature, sig, 4u);
    hdr->length = length;
    hdr->revision = revision;
    hdr->checksum = 0u;
    memcpy(hdr->oemid, "TEST  ", 6u);
    memcpy(hdr->oem_table_id, "DSDTUNIT", 8u);
    hdr->oem_revision = 1u;
    hdr->creator_id = 0x54534554u; /* "TEST" */
    hdr->creator_revision = 1u;
    hdr->checksum = (uint8_t)(0u - acpi_sum((const uint8_t *)hdr, length));
}

typedef struct {
    struct acpi_rsdp  rsdp;
    struct {
        struct acpi_sdt_hdr hdr;
        uint64_t            entries[1];
    } __attribute__((packed)) xsdt;
    struct acpi_fadt  fadt;
    uint8_t          *dsdt;
    size_t            dsdt_len;
} synthetic_acpi_t;

static void synthetic_acpi_init_raw_dsdt(
    synthetic_acpi_t *sa,
    const uint8_t *dsdt_table,
    size_t dsdt_len
) {
    memset(sa, 0, sizeof(*sa));

    sa->dsdt_len = dsdt_len;
    sa->dsdt = (uint8_t *)malloc(dsdt_len);
    ASSERT_NOT_NULL(sa->dsdt);
    memcpy(sa->dsdt, dsdt_table, dsdt_len);

    /* Minimal HW-reduced FADT pointing to DSDT via x_dsdt */
    sa->fadt.flags = ACPI_HW_REDUCED_ACPI;
    sa->fadt.x_dsdt = (uint64_t)(uintptr_t)sa->dsdt;
    finalize_sdt_header(&sa->fadt.hdr, "FACP", (uint32_t)sizeof(sa->fadt), 6u);

    /* XSDT pointing to FADT */
    sa->xsdt.entries[0] = (uint64_t)(uintptr_t)&sa->fadt;
    finalize_sdt_header(&sa->xsdt.hdr, "XSDT", (uint32_t)sizeof(sa->xsdt), 1u);

    /* RSDP 2.0 pointing to XSDT */
    memcpy(sa->rsdp.signature, "RSD PTR ", 8u);
    memcpy(sa->rsdp.oemid, "TEST  ", 6u);
    sa->rsdp.revision = 2u;
    sa->rsdp.length = (uint32_t)sizeof(sa->rsdp);
    sa->rsdp.xsdt_addr = (uint64_t)(uintptr_t)&sa->xsdt;
    sa->rsdp.checksum = (uint8_t)(0u - acpi_sum((const uint8_t *)&sa->rsdp, 20u));
    sa->rsdp.extended_checksum =
        (uint8_t)(0u - acpi_sum((const uint8_t *)&sa->rsdp, sizeof(sa->rsdp)));
}

static void synthetic_acpi_init(synthetic_acpi_t *sa, const byte_buf_t *sb_children) {
    /* Wrap sb_children inside Scope (\_SB_) { ... } */
    byte_buf_t dsdt_aml;
    bb_init(&dsdt_aml);
    if (sb_children != NULL && sb_children->len > 0u) {
        size_t scope_payload = 5u + sb_children->len; /* "\_SB_" + children */
        bb_push(&dsdt_aml, 0x10u); /* ScopeOp */
        bb_push_pkglength(&dsdt_aml, scope_payload);
        bb_push_bytes(&dsdt_aml, "\\_SB_", 5u);
        bb_push_bytes(&dsdt_aml, sb_children->data, sb_children->len);
    }

    size_t dsdt_len = sizeof(struct acpi_sdt_hdr) + dsdt_aml.len;
    uint8_t *dsdt = (uint8_t *)calloc(1u, dsdt_len);
    ASSERT_NOT_NULL(dsdt);
    if (dsdt_aml.len > 0u) {
        memcpy(dsdt + sizeof(struct acpi_sdt_hdr), dsdt_aml.data, dsdt_aml.len);
    }
    finalize_sdt_header((struct acpi_sdt_hdr *)dsdt, "DSDT", (uint32_t)dsdt_len, 2u);
    bb_free(&dsdt_aml);

    synthetic_acpi_init_raw_dsdt(sa, dsdt, dsdt_len);
    free(dsdt);
}

static void synthetic_acpi_free(synthetic_acpi_t *sa) {
    free(sa->dsdt);
    sa->dsdt = NULL;
    sa->dsdt_len = 0;
}

/* --- Synthetic Hi1620 MemoryMap HOB --- */

typedef struct {
    EFI_HOB_GUID_TYPE      guid_hob;
    GBL_INTERFACE          gbl;
    EFI_HOB_GENERIC_HEADER end_hob;
} __attribute__((packed)) synthetic_hi1620_hob_t;

static void init_hi1620_hob_s0_ch0_online(synthetic_hi1620_hob_t *hob) {
    static const efi_guid_t k_mem_map_guid = EFI_MEMORY_MAP_GUID;
    memset(hob, 0, sizeof(*hob));

    hob->guid_hob.Header.HobType = EFI_HOB_TYPE_GUID_EXTENSION;
    hob->guid_hob.Header.HobLength =
        (uint16_t)(sizeof(EFI_HOB_GUID_TYPE) + sizeof(GBL_INTERFACE));
    hob->guid_hob.Name = k_mem_map_guid;

    /* Socket 0, Channel 0, DIMM 0 enabled -> online base 0x94D20000 */
    hob->gbl.Channel[0][0].Enabled = 1u;
    hob->gbl.Channel[0][0].Dimm[0].Enabled = 1u;
    hob->gbl.Channel[0][0].CurrentDimmNum = 1u;

    hob->end_hob.HobType = EFI_HOB_TYPE_END_OF_HOB_LIST;
    hob->end_hob.HobLength = (uint16_t)sizeof(EFI_HOB_GENERIC_HEADER);
}

/* --- Byte substring helper --- */

static bool mem_contains(const uint8_t *hay, size_t hay_len, const void *needle, size_t needle_len) {
    if (needle_len == 0u || hay_len < needle_len) {
        return false;
    }
    for (size_t i = 0; i <= hay_len - needle_len; i++) {
        if (memcmp(hay + i, needle, needle_len) == 0) {
            return true;
        }
    }
    return false;
}

/* --- Helper to build the standard synthetic DSDT --- */

static void build_standard_test_dsdt(byte_buf_t *sb_children) {
    byte_buf_t dev;
    byte_buf_t bus;

    /* 1) \_SB.I2C0.COM1 with _CID = Package{"SC16IS750"}, missing _HID/_ADR -> DIXY0101 */
    bb_init(&dev);
    const char *cid_sc16[] = { "SC16IS750" };
    aml_emit_name_cid_pkg(&dev, cid_sc16, 1u);
    bb_init(&bus);
    aml_emit_name_hid(&bus, "HISI02A1");
    aml_emit_device(&bus, "COM1", &dev);
    aml_emit_device(sb_children, "I2C0", &bus);
    bb_free(&dev);
    bb_free(&bus);

    /* 2) \_SB.SPI0.COM2 with _CID = "SC16IS750" (string form), missing _HID/_ADR -> DIXY0101 */
    bb_init(&dev);
    aml_emit_name_cid_str(&dev, "SC16IS750");
    bb_init(&bus);
    aml_emit_name_hid(&bus, "HISI0173");
    aml_emit_device(&bus, "COM2", &dev);
    aml_emit_device(sb_children, "SPI0", &bus);
    bb_free(&dev);
    bb_free(&bus);

    /* 3) \_SB.I2C4.RTC0 with _CID = Package{"RX8900"}, missing _HID/_ADR -> DIXY0102 */
    bb_init(&dev);
    const char *cid_rx8900[] = { "RX8900" };
    aml_emit_name_cid_pkg(&dev, cid_rx8900, 1u);
    bb_init(&bus);
    aml_emit_name_hid(&bus, "HISI02A1");
    aml_emit_device(&bus, "RTC0", &dev);
    aml_emit_device(sb_children, "I2C4", &bus);
    bb_free(&dev);
    bb_free(&bus);

    /* 4) Device (\_SB.DDR0) - HISI0233 @ 0x94D20000 (online in HOB) -> NOT disabled */
    bb_init(&dev);
    aml_emit_name_hid(&dev, "HISI0233");
    aml_emit_name_crs_qword_mem(&dev, 0x94D20000ULL, 0x10000ULL);
    aml_emit_device(sb_children, "DDR0", &dev);
    bb_free(&dev);

    /* 5) Device (\_SB.DDR1) - HISI0233 @ 0x94D30000 (offline, no _STA) -> Name(_STA, Zero) */
    bb_init(&dev);
    aml_emit_name_hid(&dev, "HISI0233");
    aml_emit_name_crs_qword_mem(&dev, 0x94D30000ULL, 0x10000ULL);
    aml_emit_device(sb_children, "DDR1", &dev);
    bb_free(&dev);

    /* 6) Device (\_SB.DDR2) - HISI0233 @ 0x94D40000 (offline, ALREADY has _STA=0x0F) -> SKIP */
    bb_init(&dev);
    aml_emit_name_hid(&dev, "HISI0233");
    aml_emit_name_sta_byte(&dev, 0x0Fu);
    aml_emit_name_crs_qword_mem(&dev, 0x94D40000ULL, 0x10000ULL);
    aml_emit_device(sb_children, "DDR2", &dev);
    bb_free(&dev);
}

static void setup_boot_ctx_with_mock_acpi(
    boot_context_t *ctx,
    uint64_t midr,
    const void *hob_list
) {
    static efi_guid_t acpi_table_guid = EFI_ACPI_TABLE_PROTOCOL_GUID;
    memset(ctx, 0, sizeof(*ctx));
    ssdt_builder_init(&ctx->ssdt);
    ctx->midr_el1 = midr;
    ctx->hob_list = hob_list;

    void *proto = NULL;
    ASSERT_EQ(BS->LocateProtocol(&acpi_table_guid, NULL, &proto), EFI_SUCCESS);
    ASSERT_NOT_NULL(proto);
    ctx->acpi_table = (EFI_ACPI_TABLE_PROTOCOL *)proto;
}

typedef struct {
    size_t count;
    uacpi_resource_address64 addr64;
    bool got_addr64;
} crs_verify_ctx_t;

static uacpi_iteration_decision verify_crs_cb(void *user, uacpi_resource *res) {
    crs_verify_ctx_t *v = (crs_verify_ctx_t *)user;
    if (res->type == UACPI_RESOURCE_TYPE_ADDRESS64) {
        v->addr64 = res->address64;
        v->got_addr64 = true;
        v->count++;
    } else if (res->type != UACPI_RESOURCE_TYPE_END_TAG) {
        v->count++;
    }
    return UACPI_ITERATION_DECISION_CONTINUE;
}

static void verify_uacpi_device_hid(const char *path, const char *expected_hid) {
    uacpi_namespace_node *node = NULL;
    ASSERT_EQ(uacpi_namespace_node_find(uacpi_namespace_root(), path, &node), UACPI_STATUS_OK);
    ASSERT_NOT_NULL(node);

    uacpi_id_string *hid = NULL;
    ASSERT_EQ(uacpi_eval_hid(node, &hid), UACPI_STATUS_OK);
    ASSERT_NOT_NULL(hid);
    ASSERT_STR_EQ(hid->value, expected_hid);
    uacpi_free_id_string(hid);
}

static void verify_uacpi_nsbc_device(void) {
    uacpi_namespace_node *nsbc = NULL;
    ASSERT_EQ(
        uacpi_namespace_node_find(uacpi_namespace_root(), "\\_SB_.NSBC", &nsbc),
        UACPI_STATUS_OK
    );
    ASSERT_NOT_NULL(nsbc);

    /* _HID == "DIXY9201" */
    uacpi_id_string *hid = NULL;
    ASSERT_EQ(uacpi_eval_hid(nsbc, &hid), UACPI_STATUS_OK);
    ASSERT_NOT_NULL(hid);
    ASSERT_STR_EQ(hid->value, DIXY_HID_HI1620_NIC_SUBCTRL);
    uacpi_free_id_string(hid);

    /* _UID == 0 -> uACPI renders integer _UID as "0" */
    uacpi_id_string *uid = NULL;
    ASSERT_EQ(uacpi_eval_uid(nsbc, &uid), UACPI_STATUS_OK);
    ASSERT_NOT_NULL(uid);
    ASSERT_STR_EQ(uid->value, "0");
    uacpi_free_id_string(uid);

    /* _STA == 0x0F */
    uacpi_u32 sta = 0u;
    ASSERT_EQ(uacpi_eval_sta(nsbc, &sta), UACPI_STATUS_OK);
    ASSERT_UINT_EQ(sta, 0x0Fu);

    /* _CRS == QWordMemory(0x1_4807_0000 .. 0x1_4807_FFFF, len 0x10000) */
    crs_verify_ctx_t crs;
    memset(&crs, 0, sizeof(crs));
    ASSERT_EQ(
        uacpi_for_each_device_resource(nsbc, "_CRS", verify_crs_cb, &crs),
        UACPI_STATUS_OK
    );
    ASSERT_TRUE(crs.got_addr64);
    ASSERT_UINT_EQ(crs.count, 1u);
    ASSERT_UINT_EQ(crs.addr64.common.type, UACPI_RANGE_MEMORY);
    ASSERT_UINT_EQ(crs.addr64.common.direction, UACPI_CONSUMER);
    ASSERT_UINT_EQ(crs.addr64.common.decode_type, UACPI_POSITIVE_DECODE);
    ASSERT_UINT_EQ(crs.addr64.common.fixed_min_address, UACPI_ADDRESS_FIXED);
    ASSERT_UINT_EQ(crs.addr64.common.fixed_max_address, UACPI_ADDRESS_FIXED);
    ASSERT_UINT_EQ(crs.addr64.common.attribute.memory.write_status, UACPI_WRITABLE);
    ASSERT_UINT_EQ(crs.addr64.common.attribute.memory.caching, UACPI_NON_CACHEABLE);
    ASSERT_UINT_EQ(crs.addr64.common.attribute.memory.range_type, UACPI_RANGE_TYPE_MEMORY);
    ASSERT_UINT_EQ(crs.addr64.common.attribute.memory.translation, UACPI_IO_MEM_STATIC);
    ASSERT_UINT_EQ(crs.addr64.granularity, 0ULL);
    ASSERT_UINT_EQ(crs.addr64.minimum, 0x0000000148070000ULL);
    ASSERT_UINT_EQ(crs.addr64.maximum, 0x000000014807FFFFULL);
    ASSERT_UINT_EQ(crs.addr64.translation_offset, 0ULL);
    ASSERT_UINT_EQ(crs.addr64.address_length, 0x0000000000010000ULL);
}

static void verify_uacpi_cpll_device(void) {
    uacpi_namespace_node *cpll = NULL;
    ASSERT_EQ(
        uacpi_namespace_node_find(uacpi_namespace_root(), "\\_SB_.CPLL", &cpll),
        UACPI_STATUS_OK
    );
    ASSERT_NOT_NULL(cpll);

    /* _HID == "DIXY9202" */
    uacpi_id_string *hid = NULL;
    ASSERT_EQ(uacpi_eval_hid(cpll, &hid), UACPI_STATUS_OK);
    ASSERT_NOT_NULL(hid);
    ASSERT_STR_EQ(hid->value, DIXY_HID_HI1620_CPU_PLL);
    uacpi_free_id_string(hid);

    /* _UID == 0 -> uACPI renders integer _UID as "0" */
    uacpi_id_string *uid = NULL;
    ASSERT_EQ(uacpi_eval_uid(cpll, &uid), UACPI_STATUS_OK);
    ASSERT_NOT_NULL(uid);
    ASSERT_STR_EQ(uid->value, "0");
    uacpi_free_id_string(uid);

    /* _STA == 0x0F */
    uacpi_u32 sta = 0u;
    ASSERT_EQ(uacpi_eval_sta(cpll, &sta), UACPI_STATUS_OK);
    ASSERT_UINT_EQ(sta, 0x0Fu);

    /* _CRS == QWordMemory(0x0000_0000_9034_0000 .. 0x0000_0000_9034_5FFF, len 0x6000) */
    crs_verify_ctx_t crs;
    memset(&crs, 0, sizeof(crs));
    ASSERT_EQ(
        uacpi_for_each_device_resource(cpll, "_CRS", verify_crs_cb, &crs),
        UACPI_STATUS_OK
    );
    ASSERT_TRUE(crs.got_addr64);
    ASSERT_UINT_EQ(crs.count, 1u);
    ASSERT_UINT_EQ(crs.addr64.common.type, UACPI_RANGE_MEMORY);
    ASSERT_UINT_EQ(crs.addr64.common.direction, UACPI_CONSUMER);
    ASSERT_UINT_EQ(crs.addr64.common.decode_type, UACPI_POSITIVE_DECODE);
    ASSERT_UINT_EQ(crs.addr64.common.fixed_min_address, UACPI_ADDRESS_FIXED);
    ASSERT_UINT_EQ(crs.addr64.common.fixed_max_address, UACPI_ADDRESS_FIXED);
    ASSERT_UINT_EQ(crs.addr64.common.attribute.memory.write_status, UACPI_WRITABLE);
    ASSERT_UINT_EQ(crs.addr64.common.attribute.memory.caching, UACPI_NON_CACHEABLE);
    ASSERT_UINT_EQ(crs.addr64.common.attribute.memory.range_type, UACPI_RANGE_TYPE_MEMORY);
    ASSERT_UINT_EQ(crs.addr64.common.attribute.memory.translation, UACPI_IO_MEM_STATIC);
    ASSERT_UINT_EQ(crs.addr64.granularity, 0ULL);
    ASSERT_UINT_EQ(crs.addr64.minimum, 0x0000000090340000ULL);
    ASSERT_UINT_EQ(crs.addr64.maximum, 0x0000000090345FFFULL);
    ASSERT_UINT_EQ(crs.addr64.translation_offset, 0ULL);
    ASSERT_UINT_EQ(crs.addr64.address_length, 0x0000000000006000ULL);
}

/* --- Test cases --- */

static void test_ssdt_builder_explicit_hid_and_mmio_validation(void) {
    ssdt_builder_t b;
    ssdt_builder_init(&b);

    const char seg[2][4] = { { '_', 'S', 'B', '_' }, { 'R', 'T', 'C', '0' } };
    uint8_t *path = NULL;
    size_t path_len = 0u;
    ASSERT_EQ(aml_encode_devpath(seg, 2u, &path, &path_len), AML_OK);

    /* NULL / empty HID must be rejected */
    ASSERT_EQ(ssdt_builder_add_hid(&b, path, path_len, NULL), AML_ERR_INVALID_ARG);
    ASSERT_EQ(ssdt_builder_add_hid(&b, path, path_len, ""), AML_ERR_INVALID_ARG);
    ASSERT_UINT_EQ(ssdt_builder_count(&b), 0u);

    /* Explicit test-only HID succeeds; duplicate on same path is rejected */
    ASSERT_EQ(ssdt_builder_add_hid(&b, path, path_len, "DIXYF001"), AML_OK);
    ASSERT_UINT_EQ(ssdt_builder_count(&b), 1u);
    ASSERT_EQ(ssdt_builder_add_hid(&b, path, path_len, "DIXYF001"), AML_ERR_ALREADY_EXISTS);
    ASSERT_EQ(ssdt_builder_add_hid(&b, path, path_len, "DIXYF099"), AML_ERR_ALREADY_EXISTS);
    ASSERT_UINT_EQ(ssdt_builder_count(&b), 1u);

    /* Different kind (disable_sta) on same path succeeds; duplicate disable_sta rejected */
    ASSERT_EQ(ssdt_builder_add_disable_sta(&b, path, path_len), AML_OK);
    ASSERT_UINT_EQ(ssdt_builder_count(&b), 2u);
    ASSERT_EQ(ssdt_builder_add_disable_sta(&b, path, path_len), AML_ERR_ALREADY_EXISTS);
    ASSERT_UINT_EQ(ssdt_builder_count(&b), 2u);
    free(path);

    /* MMIO device argument validation */
    ASSERT_EQ(
        ssdt_builder_add_mmio_device(&b, NULL, "DIXYF002", 0u, 0x0Fu, 0x1000ULL, 0x1000ULL),
        AML_ERR_INVALID_ARG
    );
    ASSERT_EQ(
        ssdt_builder_add_mmio_device(&b, "1BAD", "DIXYF002", 0u, 0x0Fu, 0x1000ULL, 0x1000ULL),
        AML_ERR_INVALID_ARG
    );
    ASSERT_EQ(
        ssdt_builder_add_mmio_device(&b, "nsbc", "DIXYF002", 0u, 0x0Fu, 0x1000ULL, 0x1000ULL),
        AML_ERR_INVALID_ARG
    );
    ASSERT_EQ(
        ssdt_builder_add_mmio_device(&b, "NSBC", NULL, 0u, 0x0Fu, 0x1000ULL, 0x1000ULL),
        AML_ERR_INVALID_ARG
    );
    ASSERT_EQ(
        ssdt_builder_add_mmio_device(&b, "NSBC", "", 0u, 0x0Fu, 0x1000ULL, 0x1000ULL),
        AML_ERR_INVALID_ARG
    );
    ASSERT_EQ(
        ssdt_builder_add_mmio_device(&b, "NSBC", "DIXYF002", 0u, 0x0Fu, 0x1000ULL, 0ULL),
        AML_ERR_INVALID_ARG
    );
    ASSERT_EQ(
        ssdt_builder_add_mmio_device(
            &b, "NSBC", "DIXYF002", 0u, 0x0Fu, UINT64_MAX - 0x10ULL, 0x100ULL
        ),
        AML_ERR_OVERFLOW
    );

    /* Duplicate MMIO device name rejected; distinct name succeeds */
    ASSERT_EQ(
        ssdt_builder_add_mmio_device(&b, "NSBC", "DIXYF002", 0u, 0x0Fu, 0x1000ULL, 0x1000ULL),
        AML_OK
    );
    ASSERT_EQ(
        ssdt_builder_add_mmio_device(&b, "NSBC", "DIXYF003", 1u, 0x0Fu, 0x2000ULL, 0x1000ULL),
        AML_ERR_ALREADY_EXISTS
    );
    ASSERT_EQ(
        ssdt_builder_add_mmio_device(&b, "NSB2", "DIXYF003", 1u, 0x0Fu, 0x2000ULL, 0x1000ULL),
        AML_OK
    );
    ASSERT_UINT_EQ(ssdt_builder_count(&b), 4u);

    ssdt_builder_free(&b);
}

static void test_ssdt_no_predefined_external_and_uint32_encodings(void) {
    /* 1) MMIO-only SSDT (scope \_SB_) must NOT emit External(\_SB_) or If(Zero). */
    ssdt_builder_t b;
    ssdt_builder_init(&b);

    ASSERT_EQ(
        ssdt_builder_add_mmio_device(&b, "DEV1", "DIXYF011", 1u, 0x0Fu, 0x10000ULL, 0x1000ULL),
        AML_OK
    );
    ASSERT_EQ(
        ssdt_builder_add_mmio_device(&b, "DEV2", "DIXYF012", 0x1234u, 0u, 0x20000ULL, 0x1000ULL),
        AML_OK
    );
    ASSERT_EQ(
        ssdt_builder_add_mmio_device(&b, "DEV3", "DIXYF013", 0x12345678u, 0x0Fu, 0x30000ULL, 0x1000ULL),
        AML_OK
    );

    uint8_t *ssdt = NULL;
    size_t ssdt_len = 0u;
    ASSERT_EQ(ssdt_builder_build(&b, &ssdt, &ssdt_len), AML_OK);
    ASSERT_NOT_NULL(ssdt);
    ASSERT_TRUE(ssdt_len > 36u);
    ASSERT_UINT_EQ(acpi_sum(ssdt, ssdt_len), 0u);

    /* First byte of AML body must be ScopeOp (0x10), NOT IfOp (0xA0). */
    ASSERT_UINT_EQ(ssdt[36], AML_OPCODE_ScopeOp);
    /* No ExternalOp (\_SB_, DeviceObj) sequence anywhere in table. */
    static const uint8_t ext_sb[8] = { 0x15u, '\\', '_', 'S', 'B', '_', 0x06u, 0x00u };
    ASSERT_FALSE(mem_contains(ssdt + 36, ssdt_len - 36u, ext_sb, sizeof(ext_sb)));

    /* Verify exact AML integer encodings for _UID = 1, WordPrefix (0x1234), DWordPrefix (0x12345678) */
    static const uint8_t uid_one[]   = { 0x08u, '_', 'U', 'I', 'D', 0x01u };
    static const uint8_t uid_word[]  = { 0x08u, '_', 'U', 'I', 'D', 0x0Bu, 0x34u, 0x12u };
    static const uint8_t uid_dword[] = { 0x08u, '_', 'U', 'I', 'D', 0x0Cu, 0x78u, 0x56u, 0x34u, 0x12u };
    static const uint8_t sta_zero[]  = { 0x08u, '_', 'S', 'T', 'A', 0x00u };
    ASSERT_TRUE(mem_contains(ssdt + 36, ssdt_len - 36u, uid_one, sizeof(uid_one)));
    ASSERT_TRUE(mem_contains(ssdt + 36, ssdt_len - 36u, uid_word, sizeof(uid_word)));
    ASSERT_TRUE(mem_contains(ssdt + 36, ssdt_len - 36u, uid_dword, sizeof(uid_dword)));
    ASSERT_TRUE(mem_contains(ssdt + 36, ssdt_len - 36u, sta_zero, sizeof(sta_zero)));

    /* Reload SSDT into real uACPI and verify decoded _UID and _STA values */
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);
    synthetic_acpi_t sa;
    synthetic_acpi_init(&sa, NULL);
    static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
    mock_add_config_table(&acpi2_guid, &sa.rsdp);

    ASSERT_EQ(uacpi_glue_init(), 0);
    uacpi_table loaded_tbl;
    memset(&loaded_tbl, 0, sizeof(loaded_tbl));
    ASSERT_EQ(uacpi_table_install(ssdt, &loaded_tbl), UACPI_STATUS_OK);
    ASSERT_EQ(uacpi_table_load(loaded_tbl.index), UACPI_STATUS_OK);

    const char *paths[3] = { "\\_SB_.DEV1", "\\_SB_.DEV2", "\\_SB_.DEV3" };
    const char *expected_uids[3] = { "1", "4660", "305419896" };
    const uacpi_u32 expected_stas[3] = { 0x0Fu, 0x00u, 0x0Fu };
    for (size_t i = 0u; i < 3u; i++) {
        uacpi_namespace_node *n = NULL;
        ASSERT_EQ(uacpi_namespace_node_find(uacpi_namespace_root(), paths[i], &n), UACPI_STATUS_OK);
        ASSERT_NOT_NULL(n);

        uacpi_id_string *uid = NULL;
        ASSERT_EQ(uacpi_eval_uid(n, &uid), UACPI_STATUS_OK);
        ASSERT_NOT_NULL(uid);
        ASSERT_STR_EQ(uid->value, expected_uids[i]);
        uacpi_free_id_string(uid);

        uacpi_u32 sta = 0xFFu;
        ASSERT_EQ(uacpi_eval_sta(n, &sta), UACPI_STATUS_OK);
        ASSERT_UINT_EQ(sta, expected_stas[i]);
    }

    uacpi_glue_shutdown();
    free(ssdt);
    ssdt_builder_free(&b);
    synthetic_acpi_free(&sa);
    mock_uefi_reset();

    /* 2) Predefined root scopes (\_GPE, \_PR_, \_SI_, \_TZ_) must also never get ExternalOp. */
    ssdt_builder_init(&b);
    const char predef[4][4] = {
        { '_', 'G', 'P', 'E' },
        { '_', 'P', 'R', '_' },
        { '_', 'S', 'I', '_' },
        { '_', 'T', 'Z', '_' },
    };
    for (size_t i = 0u; i < 4u; i++) {
        uint8_t *p = NULL;
        size_t plen = 0u;
        ASSERT_EQ(aml_encode_devpath(&predef[i], 1u, &p, &plen), AML_OK);
        ASSERT_EQ(ssdt_builder_add_disable_sta(&b, p, plen), AML_OK);
        free(p);
    }
    ssdt = NULL;
    ssdt_len = 0u;
    ASSERT_EQ(ssdt_builder_build(&b, &ssdt, &ssdt_len), AML_OK);
    ASSERT_UINT_EQ(ssdt[36], AML_OPCODE_ScopeOp);
    free(ssdt);
    ssdt_builder_free(&b);
}

static void test_dsdt_ssdt_end_to_end_and_uacpi_reload(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    byte_buf_t sb_children;
    bb_init(&sb_children);
    build_standard_test_dsdt(&sb_children);

    synthetic_acpi_t sa;
    synthetic_acpi_init(&sa, &sb_children);
    bb_free(&sb_children);

    static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
    mock_add_config_table(&acpi2_guid, &sa.rsdp);

    synthetic_hi1620_hob_t hob;
    init_hi1620_hob_s0_ch0_online(&hob);

    boot_context_t ctx;
    setup_boot_ctx_with_mock_acpi(&ctx, HI1620_MIDR_VALUE, &hob);

    const char *reason = NULL;
    ASSERT_EQ(g_fix_dsdt_missing_hid.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_dsdt_missing_hid.apply(&ctx), FIX_STATUS_OK);
    ASSERT_TRUE(ctx.uacpi_active);
    ASSERT_TRUE(uacpi_glue_is_ready());
    /* COM1 -> DIXY0101, COM2 -> DIXY0101, RTC0 -> DIXY0102 */
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 3u);

    ASSERT_EQ(g_fix_hi1620_ddrc.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_hi1620_ddrc.apply(&ctx), FIX_STATUS_OK);
    /* + DDR1 (_STA = 0) */
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 4u);

    ASSERT_EQ(g_fix_hi1620_nic_subctrl.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_hi1620_nic_subctrl.apply(&ctx), FIX_STATUS_OK);
    /* + NSBC (DIXY9201) */
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 5u);

    ASSERT_EQ(g_fix_ssdt_commit.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_ssdt_commit.apply(&ctx), FIX_STATUS_OK);

    /* Verify teardown and zero pool leaks */
    ASSERT_FALSE(ctx.uacpi_active);
    ASSERT_FALSE(uacpi_glue_is_ready());
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);

    /* Verify exactly 1 SSDT installed with valid header and checksum */
    ASSERT_UINT_EQ(mock_acpi_table_count(), 1u);
    size_t ssdt_len = 0;
    const uint8_t *ssdt = (const uint8_t *)mock_acpi_get_table(0, &ssdt_len);
    ASSERT_NOT_NULL(ssdt);
    ASSERT_TRUE(ssdt_len > 36u);
    ASSERT_MEM_EQ(ssdt, "SSDT", 4u);
    ASSERT_UINT_EQ(acpi_sum(ssdt, ssdt_len), 0u);

    /* Verify expected patches present and online / conflicting DDRCs absent */
    ASSERT_TRUE(mem_contains(ssdt, ssdt_len, "COM1", 4u));
    ASSERT_TRUE(mem_contains(ssdt, ssdt_len, "COM2", 4u));
    ASSERT_TRUE(mem_contains(ssdt, ssdt_len, "RTC0", 4u));
    ASSERT_TRUE(mem_contains(ssdt, ssdt_len, DIXY_HID_SC16IS750, 8u));
    ASSERT_TRUE(mem_contains(ssdt, ssdt_len, DIXY_HID_RX8900, 8u));
    ASSERT_TRUE(mem_contains(ssdt, ssdt_len, "NSBC", 4u));
    ASSERT_TRUE(mem_contains(ssdt, ssdt_len, DIXY_HID_HI1620_NIC_SUBCTRL, 8u));
    ASSERT_TRUE(mem_contains(ssdt, ssdt_len, "DDR1", 4u));
    static const uint8_t name_sta_zero[6] = { 0x08u, '_', 'S', 'T', 'A', 0x00u };
    ASSERT_TRUE(mem_contains(ssdt, ssdt_len, name_sta_zero, sizeof(name_sta_zero)));
    ASSERT_FALSE(mem_contains(ssdt, ssdt_len, "DDR0", 4u));
    ASSERT_FALSE(mem_contains(ssdt, ssdt_len, "DDR2", 4u));

    /*
     * Reload DSDT + built SSDT into real uACPI and verify every injected
     * _HID, _UID, _STA, and _CRS resource descriptor.
     */
    uint8_t *ssdt_copy = (uint8_t *)malloc(ssdt_len);
    ASSERT_NOT_NULL(ssdt_copy);
    memcpy(ssdt_copy, ssdt, ssdt_len);

    ASSERT_EQ(uacpi_glue_init(), 0);
    ctx.uacpi_active = true;

    uacpi_table loaded_tbl;
    memset(&loaded_tbl, 0, sizeof(loaded_tbl));
    ASSERT_EQ(uacpi_table_install(ssdt_copy, &loaded_tbl), UACPI_STATUS_OK);
    ASSERT_EQ(uacpi_table_load(loaded_tbl.index), UACPI_STATUS_OK);

    verify_uacpi_device_hid("\\_SB_.I2C0.COM1", DIXY_HID_SC16IS750);
    verify_uacpi_device_hid("\\_SB_.SPI0.COM2", DIXY_HID_SC16IS750);
    verify_uacpi_device_hid("\\_SB_.I2C4.RTC0", DIXY_HID_RX8900);
    verify_uacpi_nsbc_device();

    uacpi_namespace_node *ddr1 = NULL;
    ASSERT_EQ(
        uacpi_namespace_node_find(uacpi_namespace_root(), "\\_SB_.DDR1", &ddr1),
        UACPI_STATUS_OK
    );
    uacpi_u32 ddr1_sta = 0xFFu;
    ASSERT_EQ(uacpi_eval_sta(ddr1, &ddr1_sta), UACPI_STATUS_OK);
    ASSERT_UINT_EQ(ddr1_sta, 0u);

    /* Idempotency check: re-running hi1620-nic-subctrl after SSDT load must skip */
    ssdt_builder_init(&ctx.ssdt);
    ASSERT_EQ(g_fix_hi1620_nic_subctrl.apply(&ctx), FIX_STATUS_SKIPPED);
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0u);

    uacpi_glue_shutdown();
    ctx.uacpi_active = false;
    free(ssdt_copy);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);

    ssdt_builder_free(&ctx.ssdt);
    synthetic_acpi_free(&sa);
    mock_uefi_reset();
}

static size_t g_test_matcher_seen_count = 0u;

static missing_hid_action_t counting_passthrough_matcher(
    const missing_hid_device_t *dev,
    const char **out_hid
) {
    (void)dev;
    (void)out_hid;
    g_test_matcher_seen_count++;
    return MISSING_HID_CONTINUE;
}

static void test_dsdt_missing_hid_unmatched_exhaustive(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    byte_buf_t sb_children;
    bb_init(&sb_children);

    /* 1) Matched before unmatched: RTC0 -> DIXY0102 */
    byte_buf_t dev;
    bb_init(&dev);
    aml_emit_name_cid_str(&dev, "RX8900");
    aml_emit_device(&sb_children, "RTC0", &dev);
    bb_free(&dev);

    /* 2) Unmatched with multiple _CIDs */
    bb_init(&dev);
    const char *unk_cids[] = { "FOO0001", "BAR0002" };
    aml_emit_name_cid_pkg(&dev, unk_cids, 2u);
    aml_emit_device(&sb_children, "UNK1", &dev);
    bb_free(&dev);

    /* 3) Unmatched with no _CID at all */
    aml_emit_device(&sb_children, "UNK2", NULL);

    /* 4) Matched AFTER unmatched devices: COM1 -> DIXY0101 (proves walk continued) */
    bb_init(&dev);
    aml_emit_name_cid_str(&dev, "SC16IS750");
    aml_emit_device(&sb_children, "COM1", &dev);
    bb_free(&dev);

    synthetic_acpi_t sa;
    synthetic_acpi_init(&sa, &sb_children);
    bb_free(&sb_children);

    static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
    mock_add_config_table(&acpi2_guid, &sa.rsdp);

    boot_context_t ctx;
    setup_boot_ctx_with_mock_acpi(&ctx, HI1620_MIDR_VALUE, NULL);

    /* Run with counting passthrough + known_cid_matcher to verify all 4 visited */
    g_test_matcher_seen_count = 0u;
    const missing_hid_matcher_fn matchers[] = {
        counting_passthrough_matcher,
        dsdt_missing_hid_known_cid_matcher,
    };
    ASSERT_EQ(
        dsdt_missing_hid_run_with_matchers(&ctx, matchers, 2u),
        FIX_STATUS_FAILED
    );
    ASSERT_UINT_EQ(g_test_matcher_seen_count, 4u);
    /* Both matched entries (RTC0 and COM1) remain queued despite unmatched failures */
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 2u);

    /* Also verify default module apply() fails on the same DSDT */
    ssdt_builder_free(&ctx.ssdt);
    ssdt_builder_init(&ctx.ssdt);
    ASSERT_EQ(g_fix_dsdt_missing_hid.apply(&ctx), FIX_STATUS_FAILED);
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 2u);

    uacpi_glue_shutdown();
    ctx.uacpi_active = false;
    ssdt_builder_free(&ctx.ssdt);
    synthetic_acpi_free(&sa);
    mock_uefi_reset();
}

static missing_hid_action_t ignore_skip_matcher(
    const missing_hid_device_t *dev,
    const char **out_hid
) {
    (void)out_hid;
    if (dev->full_path != NULL && strstr(dev->full_path, "IGN0") != NULL) {
        return MISSING_HID_IGNORE_SKIP;
    }
    return MISSING_HID_CONTINUE;
}

static missing_hid_action_t delete_and_assign_matcher(
    const missing_hid_device_t *dev,
    const char **out_hid
) {
    if (dev->full_path != NULL && strstr(dev->full_path, "DEL0") != NULL) {
        return MISSING_HID_DELETE;
    }
    if (dev->full_path != NULL && strstr(dev->full_path, "TST1") != NULL) {
        *out_hid = "DIXYF001";
        return MISSING_HID_ASSIGN_HID;
    }
    return MISSING_HID_CONTINUE;
}

static void test_dsdt_missing_hid_ignore_skip_and_delete(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    /* Case A: IGNORE_SKIP succeeds without queuing any entry */
    {
        byte_buf_t sb_children;
        bb_init(&sb_children);
        aml_emit_device(&sb_children, "IGN0", NULL);

        synthetic_acpi_t sa;
        synthetic_acpi_init(&sa, &sb_children);
        bb_free(&sb_children);

        static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
        mock_add_config_table(&acpi2_guid, &sa.rsdp);

        boot_context_t ctx;
        setup_boot_ctx_with_mock_acpi(&ctx, HI1620_MIDR_VALUE, NULL);

        const missing_hid_matcher_fn matchers[] = { ignore_skip_matcher };
        ASSERT_EQ(
            dsdt_missing_hid_run_with_matchers(&ctx, matchers, 1u),
            FIX_STATUS_OK
        );
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0u);

        uacpi_glue_shutdown();
        ctx.uacpi_active = false;
        ssdt_builder_free(&ctx.ssdt);
        synthetic_acpi_free(&sa);
        mock_uefi_reset();
    }

    /* Case B: DELETE returns FIX_STATUS_FAILED (unsupported) and continues walking */
    {
        byte_buf_t sb_children;
        bb_init(&sb_children);
        aml_emit_device(&sb_children, "DEL0", NULL);
        aml_emit_device(&sb_children, "TST1", NULL);

        synthetic_acpi_t sa;
        synthetic_acpi_init(&sa, &sb_children);
        bb_free(&sb_children);

        static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
        mock_add_config_table(&acpi2_guid, &sa.rsdp);

        boot_context_t ctx;
        setup_boot_ctx_with_mock_acpi(&ctx, HI1620_MIDR_VALUE, NULL);

        const missing_hid_matcher_fn matchers[] = { delete_and_assign_matcher };
        ASSERT_EQ(
            dsdt_missing_hid_run_with_matchers(&ctx, matchers, 1u),
            FIX_STATUS_FAILED
        );
        /* TST1 after DEL0 was still matched and queued with DIXYF001 */
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 1u);

        uacpi_glue_shutdown();
        ctx.uacpi_active = false;
        ssdt_builder_free(&ctx.ssdt);
        synthetic_acpi_free(&sa);
        mock_uefi_reset();
    }
}

static void test_hi1620_nic_subctrl_idempotent_and_non_hi1620(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    /* 1) Non-Hi1620 (ARM Neoverse N1 and Phytium D3000) skips in probe() */
    boot_context_t ctx;
    setup_boot_ctx_with_mock_acpi(&ctx, 0x411fd0c0ULL /* ARM Neoverse N1 */, NULL);
    const char *reason = NULL;
    ASSERT_EQ(g_fix_hi1620_nic_subctrl.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "not Hi1620");

    ctx.midr_el1 = D3000_MIDR_VALUE;
    reason = NULL;
    ASSERT_EQ(g_fix_hi1620_nic_subctrl.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "not Hi1620");

    /* 2) Missing ACPI Table Protocol skips in probe() */
    ctx.midr_el1 = HI1620_MIDR_VALUE;
    ctx.acpi_table = NULL;
    reason = NULL;
    ASSERT_EQ(g_fix_hi1620_nic_subctrl.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "ACPI Table Protocol unavailable");
    ssdt_builder_free(&ctx.ssdt);
    mock_uefi_reset();

    /* 3) Existing device with _HID == DIXY9201 under a different name skips */
    {
        byte_buf_t sb_children;
        bb_init(&sb_children);
        byte_buf_t dev;
        bb_init(&dev);
        aml_emit_name_hid(&dev, DIXY_HID_HI1620_NIC_SUBCTRL);
        aml_emit_device(&sb_children, "SUBC", &dev);
        bb_free(&dev);

        synthetic_acpi_t sa;
        synthetic_acpi_init(&sa, &sb_children);
        bb_free(&sb_children);

        static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
        mock_add_config_table(&acpi2_guid, &sa.rsdp);

        setup_boot_ctx_with_mock_acpi(&ctx, HI1620_MIDR_VALUE, NULL);
        ASSERT_EQ(g_fix_hi1620_nic_subctrl.apply(&ctx), FIX_STATUS_SKIPPED);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0u);

        uacpi_glue_shutdown();
        ctx.uacpi_active = false;
        ssdt_builder_free(&ctx.ssdt);
        synthetic_acpi_free(&sa);
        mock_uefi_reset();
    }

    /* 4) Existing \_SB.NSBC with a different _HID also skips to avoid name clash */
    {
        byte_buf_t sb_children;
        bb_init(&sb_children);
        byte_buf_t dev;
        bb_init(&dev);
        aml_emit_name_hid(&dev, "DIXYF002");
        aml_emit_device(&sb_children, "NSBC", &dev);
        bb_free(&dev);

        synthetic_acpi_t sa;
        synthetic_acpi_init(&sa, &sb_children);
        bb_free(&sb_children);

        static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
        mock_add_config_table(&acpi2_guid, &sa.rsdp);

        setup_boot_ctx_with_mock_acpi(&ctx, HI1620_MIDR_VALUE, NULL);
        ASSERT_EQ(g_fix_hi1620_nic_subctrl.apply(&ctx), FIX_STATUS_SKIPPED);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0u);

        uacpi_glue_shutdown();
        ctx.uacpi_active = false;
        ssdt_builder_free(&ctx.ssdt);
        synthetic_acpi_free(&sa);
        mock_uefi_reset();
    }
}

static void test_dsdt_ssdt_iasl_decompile(void) {
    if (access("/usr/bin/iasl", X_OK) != 0) {
        TEST_SKIP("iasl not available");
        return;
    }

    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    byte_buf_t sb_children;
    bb_init(&sb_children);
    build_standard_test_dsdt(&sb_children);

    synthetic_acpi_t sa;
    synthetic_acpi_init(&sa, &sb_children);
    bb_free(&sb_children);

    static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
    mock_add_config_table(&acpi2_guid, &sa.rsdp);

    synthetic_hi1620_hob_t hob;
    init_hi1620_hob_s0_ch0_online(&hob);

    boot_context_t ctx;
    setup_boot_ctx_with_mock_acpi(&ctx, HI1620_MIDR_VALUE, &hob);

    ASSERT_EQ(g_fix_dsdt_missing_hid.apply(&ctx), FIX_STATUS_OK);
    ASSERT_EQ(g_fix_hi1620_ddrc.apply(&ctx), FIX_STATUS_OK);
    ASSERT_EQ(g_fix_hi1620_nic_subctrl.apply(&ctx), FIX_STATUS_OK);
    ASSERT_EQ(g_fix_ssdt_commit.apply(&ctx), FIX_STATUS_OK);
    ASSERT_FALSE(ctx.uacpi_active);
    ASSERT_FALSE(uacpi_glue_is_ready());
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);

    size_t ssdt_len = 0;
    const uint8_t *ssdt = (const uint8_t *)mock_acpi_get_table(0, &ssdt_len);
    ASSERT_NOT_NULL(ssdt);

    const char *aml_path = "/tmp/test_dsdt_ssdt_out.aml";
    const char *dsl_path = "/tmp/test_dsdt_ssdt_out.dsl";
    unlink(aml_path);
    unlink(dsl_path);

    FILE *f = fopen(aml_path, "wb");
    ASSERT_NOT_NULL(f);
    ASSERT_UINT_EQ(fwrite(ssdt, 1u, ssdt_len, f), ssdt_len);
    ASSERT_EQ(fclose(f), 0);

    int rc = system("iasl -p /tmp/test_dsdt_ssdt_out -d /tmp/test_dsdt_ssdt_out.aml >/dev/null 2>&1");
    ASSERT_EQ(rc, 0);

    FILE *dsl = fopen(dsl_path, "rb");
    ASSERT_NOT_NULL(dsl);
    ASSERT_EQ(fseek(dsl, 0, SEEK_END), 0);
    long dsl_len = ftell(dsl);
    ASSERT_TRUE(dsl_len > 0);
    ASSERT_EQ(fseek(dsl, 0, SEEK_SET), 0);

    char *dsl_text = (char *)malloc((size_t)dsl_len + 1u);
    ASSERT_NOT_NULL(dsl_text);
    ASSERT_UINT_EQ(fread(dsl_text, 1u, (size_t)dsl_len, dsl), (size_t)dsl_len);
    dsl_text[dsl_len] = '\0';
    fclose(dsl);

    unlink(aml_path);
    unlink(dsl_path);

    ASSERT_NOT_NULL(strstr(dsl_text, DIXY_HID_SC16IS750));
    ASSERT_NOT_NULL(strstr(dsl_text, DIXY_HID_RX8900));
    ASSERT_NOT_NULL(strstr(dsl_text, DIXY_HID_HI1620_NIC_SUBCTRL));
    ASSERT_NOT_NULL(strstr(dsl_text, "COM1"));
    ASSERT_NOT_NULL(strstr(dsl_text, "COM2"));
    ASSERT_NOT_NULL(strstr(dsl_text, "RTC0"));
    ASSERT_NOT_NULL(strstr(dsl_text, "Device (NSBC)"));
    ASSERT_NOT_NULL(strstr(dsl_text, "QWordMemory"));
    ASSERT_NOT_NULL(strstr(dsl_text, "ResourceConsumer"));
    ASSERT_NOT_NULL(strstr(dsl_text, "0x0000000148070000"));
    ASSERT_NOT_NULL(strstr(dsl_text, "0x000000014807FFFF"));
    ASSERT_NOT_NULL(strstr(dsl_text, "0x0000000000010000"));
    ASSERT_NOT_NULL(strstr(dsl_text, "DDR1"));
    ASSERT_NOT_NULL(strstr(dsl_text, "Name (_STA, Zero)"));
    ASSERT_NULL(strstr(dsl_text, "DDR0"));
    ASSERT_NULL(strstr(dsl_text, "DDR2"));
    ASSERT_NULL(strstr(dsl_text, "External (_SB_, DeviceObj)"));

    free(dsl_text);
    ssdt_builder_free(&ctx.ssdt);
    synthetic_acpi_free(&sa);
    mock_uefi_reset();
}

static uacpi_status stub_sysmem_region_handler(uacpi_region_op op, uacpi_handle op_data) {
    if (op == UACPI_REGION_OP_READ) {
        uacpi_region_rw_data *rw = (uacpi_region_rw_data *)op_data;
        rw->value = 0u;
    }
    return UACPI_STATUS_OK;
}

static void init_uacpi_with_stub_sysmem(void) {
    ASSERT_EQ(uacpi_initialize(0), UACPI_STATUS_OK);
    (void)uacpi_uninstall_address_space_handler(
        uacpi_namespace_root(),
        UACPI_ADDRESS_SPACE_SYSTEM_MEMORY
    );
    ASSERT_EQ(
        uacpi_install_address_space_handler(
            uacpi_namespace_root(),
            UACPI_ADDRESS_SPACE_SYSTEM_MEMORY,
            stub_sysmem_region_handler,
            NULL
        ),
        UACPI_STATUS_OK
    );
    ASSERT_EQ(uacpi_namespace_load(), UACPI_STATUS_OK);
}

static void test_real_d920l11_dsdt(void) {
    const char *dsdt_path = "/home/dixyes/92024h2/acpi/l11before/09_DSDT.aml";
    FILE *f = fopen(dsdt_path, "rb");
    if (f == NULL) {
        TEST_SKIP("D920L11 DSDT dump not available");
        return;
    }

    ASSERT_EQ(fseek(f, 0, SEEK_END), 0);
    long flen = ftell(f);
    ASSERT_TRUE(flen > 36);
    ASSERT_EQ(fseek(f, 0, SEEK_SET), 0);

    uint8_t *dsdt_raw = (uint8_t *)malloc((size_t)flen);
    ASSERT_NOT_NULL(dsdt_raw);
    ASSERT_UINT_EQ(fread(dsdt_raw, 1u, (size_t)flen, f), (size_t)flen);
    fclose(f);

    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    synthetic_acpi_t sa;
    synthetic_acpi_init_raw_dsdt(&sa, dsdt_raw, (size_t)flen);
    free(dsdt_raw);

    static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
    mock_add_config_table(&acpi2_guid, &sa.rsdp);

    boot_context_t ctx;
    setup_boot_ctx_with_mock_acpi(&ctx, HI1620_MIDR_VALUE, NULL);

    /*
     * Real Hi1620 DSDT accesses hardware SystemMemory OperationRegions (e.g.
     * 0x94110000) during namespace load; stub SystemMemory in user-mode tests.
     */
    init_uacpi_with_stub_sysmem();
    ctx.uacpi_active = true;

    /* Real D920L11 DSDT must match COM1, RTC0, COM2 with 0 unmatched devices */
    ASSERT_EQ(g_fix_dsdt_missing_hid.apply(&ctx), FIX_STATUS_OK);
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 3u);

    ASSERT_EQ(g_fix_hi1620_nic_subctrl.apply(&ctx), FIX_STATUS_OK);
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 4u);

    ASSERT_EQ(g_fix_ssdt_commit.apply(&ctx), FIX_STATUS_OK);
    uacpi_state_reset();
    ctx.uacpi_active = false;
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
    ASSERT_UINT_EQ(mock_acpi_table_count(), 1u);

    size_t ssdt_len = 0;
    const uint8_t *ssdt = (const uint8_t *)mock_acpi_get_table(0, &ssdt_len);
    ASSERT_NOT_NULL(ssdt);
    uint8_t *ssdt_copy = (uint8_t *)malloc(ssdt_len);
    ASSERT_NOT_NULL(ssdt_copy);
    memcpy(ssdt_copy, ssdt, ssdt_len);

    /* Reload real D920L11 DSDT + generated SSDT in uACPI and verify all nodes */
    init_uacpi_with_stub_sysmem();
    uacpi_table loaded_tbl;
    memset(&loaded_tbl, 0, sizeof(loaded_tbl));
    ASSERT_EQ(uacpi_table_install(ssdt_copy, &loaded_tbl), UACPI_STATUS_OK);
    ASSERT_EQ(uacpi_table_load(loaded_tbl.index), UACPI_STATUS_OK);

    verify_uacpi_device_hid("\\_SB_.I2C0.COM1", DIXY_HID_SC16IS750);
    verify_uacpi_device_hid("\\_SB_.I2C4.RTC0", DIXY_HID_RX8900);
    verify_uacpi_device_hid("\\_SB_.SPI0.COM2", DIXY_HID_SC16IS750);
    verify_uacpi_nsbc_device();

    /* Re-running hi1620-nic-subctrl after loading SSDT must skip idempotently */
    ctx.uacpi_active = true;
    ssdt_builder_init(&ctx.ssdt);
    ASSERT_EQ(g_fix_hi1620_nic_subctrl.apply(&ctx), FIX_STATUS_SKIPPED);
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0u);

    uacpi_state_reset();
    ctx.uacpi_active = false;
    free(ssdt_copy);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);

    ssdt_builder_free(&ctx.ssdt);
    synthetic_acpi_free(&sa);
    mock_uefi_reset();
}

static missing_hid_action_t eisa_pnp0501_matcher(
    const missing_hid_device_t *dev,
    const char **out_hid
) {
    if (dev == NULL || dev->info == NULL ||
        (dev->info->flags & UACPI_NS_NODE_INFO_HAS_CID) == 0u) {
        return MISSING_HID_CONTINUE;
    }
    for (uacpi_u32 i = 0u; i < dev->info->cid.num_ids; i++) {
        if (dev->info->cid.ids[i].value != NULL &&
            strcmp(dev->info->cid.ids[i].value, "PNP0501") == 0) {
            *out_hid = "DIXYF020";
            return MISSING_HID_ASSIGN_HID;
        }
    }
    return MISSING_HID_CONTINUE;
}

static size_t g_precedence_second_calls = 0u;

static missing_hid_action_t precedence_first_matcher(
    const missing_hid_device_t *dev,
    const char **out_hid
) {
    if (dev->full_path != NULL && strstr(dev->full_path, "RTC0") != NULL) {
        *out_hid = "DIXYF030";
        return MISSING_HID_ASSIGN_HID;
    }
    return MISSING_HID_CONTINUE;
}

static missing_hid_action_t precedence_second_matcher(
    const missing_hid_device_t *dev,
    const char **out_hid
) {
    g_precedence_second_calls++;
    return dsdt_missing_hid_known_cid_matcher(dev, out_hid);
}

static missing_hid_action_t invalid_null_hid_matcher(
    const missing_hid_device_t *dev,
    const char **out_hid
) {
    if (dev->full_path != NULL && strstr(dev->full_path, "NUL0") != NULL) {
        *out_hid = NULL;
        return MISSING_HID_ASSIGN_HID;
    }
    if (dev->full_path != NULL && strstr(dev->full_path, "EMP0") != NULL) {
        *out_hid = "";
        return MISSING_HID_ASSIGN_HID;
    }
    if (dev->full_path != NULL && strstr(dev->full_path, "OK00") != NULL) {
        *out_hid = "DIXYF031";
        return MISSING_HID_ASSIGN_HID;
    }
    return MISSING_HID_CONTINUE;
}

static void test_dsdt_missing_hid_cid_forms_alias_failing_methods_and_precedence(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    /* Case A: EISAID integer _CID, multi-element _CID matching at index > 0,
     *         failing Method(_HID) & Method(_ADR), and Alias to Device. */
    {
        byte_buf_t sb_children;
        bb_init(&sb_children);
        byte_buf_t dev;

        /* 1) EISAID("PNP0501") = 0x0105D041 as DWord _CID */
        bb_init(&dev);
        aml_emit_name_cid_dword(&dev, 0x0105D041u);
        aml_emit_device(&sb_children, "EISA", &dev);
        bb_free(&dev);

        /* 2) Multi-element _CID Package with match at index 2 (> 0) */
        bb_init(&dev);
        const char *multi_cids[] = { "OTHER01", "OTHER02", "RX8900" };
        aml_emit_name_cid_pkg(&dev, multi_cids, 3u);
        aml_emit_device(&sb_children, "MCID", &dev);
        bb_free(&dev);

        /* 3) Alias to MCID: must be skipped by uacpi_namespace_node_is_alias() */
        aml_emit_alias(&sb_children, "MCID", "ALIA");

        /* 4) Existing failing Method(_HID) -> must be skipped (no AE_ALREADY_EXISTS) */
        bb_init(&dev);
        aml_emit_failing_method(&dev, "_HID");
        aml_emit_name_cid_str(&dev, "SC16IS750");
        aml_emit_device(&sb_children, "FHID", &dev);
        bb_free(&dev);

        /* 5) Existing failing Method(_ADR) -> must be skipped */
        bb_init(&dev);
        aml_emit_failing_method(&dev, "_ADR");
        aml_emit_device(&sb_children, "FADR", &dev);
        bb_free(&dev);

        synthetic_acpi_t sa;
        synthetic_acpi_init(&sa, &sb_children);
        bb_free(&sb_children);

        static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
        mock_add_config_table(&acpi2_guid, &sa.rsdp);

        boot_context_t ctx;
        setup_boot_ctx_with_mock_acpi(&ctx, HI1620_MIDR_VALUE, NULL);

        const missing_hid_matcher_fn matchers[] = {
            eisa_pnp0501_matcher,
            dsdt_missing_hid_known_cid_matcher,
        };
        ASSERT_EQ(dsdt_missing_hid_run_with_matchers(&ctx, matchers, 2u), FIX_STATUS_OK);
        /* Exactly 2 entries: EISA -> DIXYF020 and MCID -> DIXY0102 (ALIA, FHID, FADR skipped) */
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 2u);

        ASSERT_EQ(g_fix_ssdt_commit.apply(&ctx), FIX_STATUS_OK);
        ASSERT_UINT_EQ(mock_acpi_table_count(), 1u);

        /* Reload DSDT + generated SSDT in uACPI: must succeed with zero AE_ALREADY_EXISTS */
        size_t ssdt_len = 0u;
        const uint8_t *ssdt = (const uint8_t *)mock_acpi_get_table(0, &ssdt_len);
        ASSERT_NOT_NULL(ssdt);
        uint8_t *ssdt_copy = (uint8_t *)malloc(ssdt_len);
        ASSERT_NOT_NULL(ssdt_copy);
        memcpy(ssdt_copy, ssdt, ssdt_len);

        ASSERT_EQ(uacpi_glue_init(), 0);
        uacpi_table loaded_tbl;
        memset(&loaded_tbl, 0, sizeof(loaded_tbl));
        ASSERT_EQ(uacpi_table_install(ssdt_copy, &loaded_tbl), UACPI_STATUS_OK);
        ASSERT_EQ(uacpi_table_load(loaded_tbl.index), UACPI_STATUS_OK);

        verify_uacpi_device_hid("\\_SB_.EISA", "DIXYF020");
        verify_uacpi_device_hid("\\_SB_.MCID", DIXY_HID_RX8900);

        uacpi_glue_shutdown();
        free(ssdt_copy);
        ssdt_builder_free(&ctx.ssdt);
        synthetic_acpi_free(&sa);
        mock_uefi_reset();
    }

    /* Case B: Matcher ordering/precedence (first match wins, NULL matcher slot skipped) */
    {
        byte_buf_t sb_children;
        bb_init(&sb_children);
        byte_buf_t dev;

        bb_init(&dev);
        aml_emit_name_cid_str(&dev, "RX8900");
        aml_emit_device(&sb_children, "RTC0", &dev);
        bb_free(&dev);

        bb_init(&dev);
        aml_emit_name_cid_str(&dev, "SC16IS750");
        aml_emit_device(&sb_children, "COM1", &dev);
        bb_free(&dev);

        synthetic_acpi_t sa;
        synthetic_acpi_init(&sa, &sb_children);
        bb_free(&sb_children);

        static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
        mock_add_config_table(&acpi2_guid, &sa.rsdp);

        boot_context_t ctx;
        setup_boot_ctx_with_mock_acpi(&ctx, HI1620_MIDR_VALUE, NULL);

        g_precedence_second_calls = 0u;
        const missing_hid_matcher_fn matchers[] = {
            NULL,
            precedence_first_matcher,
            precedence_second_matcher,
        };
        ASSERT_EQ(dsdt_missing_hid_run_with_matchers(&ctx, matchers, 3u), FIX_STATUS_OK);
        /* RTC0 matched by first matcher -> second matcher only called once (for COM1) */
        ASSERT_UINT_EQ(g_precedence_second_calls, 1u);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 2u);
        ASSERT_EQ(g_fix_ssdt_commit.apply(&ctx), FIX_STATUS_OK);

        size_t ssdt_len = 0u;
        const uint8_t *ssdt = (const uint8_t *)mock_acpi_get_table(0, &ssdt_len);
        ASSERT_NOT_NULL(ssdt);
        uint8_t *ssdt_copy = (uint8_t *)malloc(ssdt_len);
        ASSERT_NOT_NULL(ssdt_copy);
        memcpy(ssdt_copy, ssdt, ssdt_len);

        ASSERT_EQ(uacpi_glue_init(), 0);
        uacpi_table loaded_tbl;
        memset(&loaded_tbl, 0, sizeof(loaded_tbl));
        ASSERT_EQ(uacpi_table_install(ssdt_copy, &loaded_tbl), UACPI_STATUS_OK);
        ASSERT_EQ(uacpi_table_load(loaded_tbl.index), UACPI_STATUS_OK);

        verify_uacpi_device_hid("\\_SB_.RTC0", "DIXYF030");
        verify_uacpi_device_hid("\\_SB_.COM1", DIXY_HID_SC16IS750);

        uacpi_glue_shutdown();
        free(ssdt_copy);
        ssdt_builder_free(&ctx.ssdt);
        synthetic_acpi_free(&sa);
        mock_uefi_reset();
    }

    /* Case C: Invalid matcher return (ASSIGN_HID with NULL or empty string) fails and continues */
    {
        byte_buf_t sb_children;
        bb_init(&sb_children);
        aml_emit_device(&sb_children, "NUL0", NULL);
        aml_emit_device(&sb_children, "EMP0", NULL);
        aml_emit_device(&sb_children, "OK00", NULL);

        synthetic_acpi_t sa;
        synthetic_acpi_init(&sa, &sb_children);
        bb_free(&sb_children);

        static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
        mock_add_config_table(&acpi2_guid, &sa.rsdp);

        boot_context_t ctx;
        setup_boot_ctx_with_mock_acpi(&ctx, HI1620_MIDR_VALUE, NULL);

        const missing_hid_matcher_fn matchers[] = { invalid_null_hid_matcher };
        ASSERT_EQ(dsdt_missing_hid_run_with_matchers(&ctx, matchers, 1u), FIX_STATUS_FAILED);
        /* OK00 after NUL0 and EMP0 was still matched and queued */
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 1u);

        uacpi_glue_shutdown();
        ctx.uacpi_active = false;
        ssdt_builder_free(&ctx.ssdt);
        synthetic_acpi_free(&sa);
        mock_uefi_reset();
    }
}

static void test_real_d920s10_dsdt(void) {
    const char *dsdt_path = "/home/dixyes/92024h2/acpi/s10before/10_DSDT.aml";
    FILE *f = fopen(dsdt_path, "rb");
    if (f == NULL) {
        TEST_SKIP("D920S10 DSDT dump not available");
        return;
    }

    ASSERT_EQ(fseek(f, 0, SEEK_END), 0);
    long flen = ftell(f);
    ASSERT_TRUE(flen > 36);
    ASSERT_EQ(fseek(f, 0, SEEK_SET), 0);

    uint8_t *dsdt_raw = (uint8_t *)malloc((size_t)flen);
    ASSERT_NOT_NULL(dsdt_raw);
    ASSERT_UINT_EQ(fread(dsdt_raw, 1u, (size_t)flen, f), (size_t)flen);
    fclose(f);

    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    synthetic_acpi_t sa;
    synthetic_acpi_init_raw_dsdt(&sa, dsdt_raw, (size_t)flen);
    free(dsdt_raw);

    static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
    mock_add_config_table(&acpi2_guid, &sa.rsdp);

    boot_context_t ctx;
    setup_boot_ctx_with_mock_acpi(&ctx, HI1620_MIDR_VALUE, NULL);

    init_uacpi_with_stub_sysmem();
    ctx.uacpi_active = true;

    /* Real D920S10 DSDT must match RTC0 -> DIXY0102 with 0 unmatched devices */
    ASSERT_EQ(g_fix_dsdt_missing_hid.apply(&ctx), FIX_STATUS_OK);
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 1u);

    ASSERT_EQ(g_fix_hi1620_nic_subctrl.apply(&ctx), FIX_STATUS_OK);
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 2u);

    ASSERT_EQ(g_fix_ssdt_commit.apply(&ctx), FIX_STATUS_OK);
    uacpi_state_reset();
    ctx.uacpi_active = false;
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
    ASSERT_UINT_EQ(mock_acpi_table_count(), 1u);

    size_t ssdt_len = 0;
    const uint8_t *ssdt = (const uint8_t *)mock_acpi_get_table(0, &ssdt_len);
    ASSERT_NOT_NULL(ssdt);
    uint8_t *ssdt_copy = (uint8_t *)malloc(ssdt_len);
    ASSERT_NOT_NULL(ssdt_copy);
    memcpy(ssdt_copy, ssdt, ssdt_len);

    /* Reload real D920S10 DSDT + generated SSDT in uACPI and verify all nodes */
    init_uacpi_with_stub_sysmem();
    uacpi_table loaded_tbl;
    memset(&loaded_tbl, 0, sizeof(loaded_tbl));
    ASSERT_EQ(uacpi_table_install(ssdt_copy, &loaded_tbl), UACPI_STATUS_OK);
    ASSERT_EQ(uacpi_table_load(loaded_tbl.index), UACPI_STATUS_OK);

    verify_uacpi_device_hid("\\_SB_.I2C4.RTC0", DIXY_HID_RX8900);
    verify_uacpi_nsbc_device();

    uacpi_state_reset();
    free(ssdt_copy);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);

    ssdt_builder_free(&ctx.ssdt);
    synthetic_acpi_free(&sa);
    mock_uefi_reset();
}

static void test_hi1620_ddrc_skips_non_hi1620(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    boot_context_t ctx;
    setup_boot_ctx_with_mock_acpi(&ctx, 0x411fd0c0ULL /* ARM Neoverse N1 */, NULL);

    const char *reason = NULL;
    ASSERT_EQ(g_fix_hi1620_ddrc.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "not Hi1620");

    /* Missing ACPI Table Protocol skips both collectors */
    ctx.midr_el1 = HI1620_MIDR_VALUE;
    ctx.acpi_table = NULL;
    reason = NULL;
    ASSERT_EQ(g_fix_hi1620_ddrc.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "ACPI Table Protocol unavailable");

    reason = NULL;
    ASSERT_EQ(g_fix_dsdt_missing_hid.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "ACPI Table Protocol unavailable");

    ssdt_builder_free(&ctx.ssdt);
    mock_uefi_reset();
}

static efi_status_t EFIAPI failing_install_acpi_table(
    EFI_ACPI_TABLE_PROTOCOL *self,
    const void *buf,
    uintn_t size,
    uintn_t *key
) {
    (void)self;
    (void)buf;
    (void)size;
    (void)key;
    return EFI_OUT_OF_RESOURCES;
}

static void test_ssdt_commit_teardown_paths(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    /* Case 1: nothing queued and uACPI inactive -> probe skips */
    boot_context_t ctx;
    setup_boot_ctx_with_mock_acpi(&ctx, HI1620_MIDR_VALUE, NULL);
    const char *reason = NULL;
    ASSERT_EQ(g_fix_ssdt_commit.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "no DSDT/SSDT patches queued");

    /* Case 2: uACPI active, DSDT has only an already-disabled DDRC -> 0 patches, clean teardown */
    byte_buf_t sb_children;
    bb_init(&sb_children);
    byte_buf_t dev;
    bb_init(&dev);
    aml_emit_name_hid(&dev, "HISI0233");
    aml_emit_name_sta_byte(&dev, 0u);
    aml_emit_name_crs_qword_mem(&dev, 0x94D50000ULL, 0x10000ULL);
    aml_emit_device(&sb_children, "DDR3", &dev);
    bb_free(&dev);

    synthetic_acpi_t sa;
    synthetic_acpi_init(&sa, &sb_children);
    bb_free(&sb_children);

    static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
    mock_add_config_table(&acpi2_guid, &sa.rsdp);

    ASSERT_EQ(g_fix_dsdt_missing_hid.apply(&ctx), FIX_STATUS_OK);
    ASSERT_EQ(g_fix_hi1620_ddrc.apply(&ctx), FIX_STATUS_OK);
    ASSERT_TRUE(ctx.uacpi_active);
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0u);

    ASSERT_EQ(g_fix_ssdt_commit.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_ssdt_commit.apply(&ctx), FIX_STATUS_SKIPPED);
    ASSERT_FALSE(ctx.uacpi_active);
    ASSERT_FALSE(uacpi_glue_is_ready());
    ASSERT_UINT_EQ(mock_acpi_table_count(), 0u);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);

    /* Case 3: InstallAcpiTable failure MUST still tear down uACPI with zero leaks */
    EFI_ACPI_TABLE_PROTOCOL failing_proto = {
        .InstallAcpiTable = failing_install_acpi_table,
        .UninstallAcpiTable = NULL,
    };
    ctx.acpi_table = &failing_proto;

    ASSERT_EQ(uacpi_glue_init(), 0);
    ctx.uacpi_active = true;
    const char seg[2][4] = { { '_', 'S', 'B', '_' }, { 'R', 'T', 'C', '0' } };
    uint8_t *path = NULL;
    size_t path_len = 0;
    ASSERT_EQ(aml_encode_devpath(seg, 2u, &path, &path_len), AML_OK);
    ASSERT_EQ(ssdt_builder_add_hid(&ctx.ssdt, path, path_len, "DIXYF001"), AML_OK);
    free(path);

    ASSERT_EQ(g_fix_ssdt_commit.apply(&ctx), FIX_STATUS_FAILED);
    ASSERT_FALSE(ctx.uacpi_active);
    ASSERT_FALSE(uacpi_glue_is_ready());
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);

    ssdt_builder_free(&ctx.ssdt);
    synthetic_acpi_free(&sa);
    mock_uefi_reset();
}

static const uint8_t k_test_dsdt_s10_pcct[138] = {
    0x50, 0x43, 0x43, 0x54, 0x8A, 0x00, 0x00, 0x00, 0x01, 0xA6, 0x48, 0x49, 0x53, 0x49, 0x20, 0x20,
    0x48, 0x49, 0x50, 0x30, 0x38, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0x00, 0x48, 0x49, 0x53, 0x49,
    0x24, 0x11, 0x15, 0x20, 0x00, 0x00, 0x00, 0x00, 0xCB, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x02, 0x5A, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x44, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x20, 0x00, 0x01, 0x08, 0x00, 0x01, 0x02,
    0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x20,
    0x00, 0x01, 0x08, 0x00, 0x01, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static void setup_pcct_boot_ctx(boot_context_t *ctx) {
    setup_boot_ctx_with_mock_acpi(ctx, HI1620_MIDR_VALUE, NULL);
    static efi_guid_t acpi_sdt_guid = EFI_ACPI_SDT_PROTOCOL_GUID;
    void *sdt_proto = NULL;
    ASSERT_EQ(BS->LocateProtocol(&acpi_sdt_guid, NULL, &sdt_proto), EFI_SUCCESS);
    ASSERT_NOT_NULL(sdt_proto);
    ctx->acpi_sdt = (EFI_ACPI_SDT_PROTOCOL *)sdt_proto;
    ctx->dxe_services = mock_get_dxe_services();
    ctx->has_pcct = true;
}

static void test_hi1620_pcct_cpll_ssdt_uacpi_reload_and_idempotency(void) {
    uint8_t *pcc_mem = (uint8_t *)calloc(1u, 0x10000u);
    ASSERT_NOT_NULL(pcc_mem);

    /* Case 1: Full E2E hi1620-pcct + hi1620-nic-subctrl + ssdt-commit + uACPI reload + re-run idempotency */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);

        synthetic_acpi_t sa;
        synthetic_acpi_init(&sa, NULL);
        static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
        mock_add_config_table(&acpi2_guid, &sa.rsdp);

        mock_acpi_install_existing(k_test_dsdt_s10_pcct, sizeof(k_test_dsdt_s10_pcct));
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL, EFI_MEMORY_UC | EFI_MEMORY_RUNTIME);
        mock_gcd_clear();
        mock_gcd_add(0x44000000ULL, 0x10000ULL, EfiGcdMemoryTypeSystemMemory,
                     EFI_MEMORY_UC | EFI_MEMORY_RUNTIME, 0ULL, NULL);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000u);

        boot_context_t ctx;
        setup_pcct_boot_ctx(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_TRUE(ctx.has_pcct);
        ASSERT_TRUE(ctx.uacpi_active);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 1u);

        /* Combine with hi1620-nic-subctrl in the same SSDT */
        ASSERT_EQ(g_fix_hi1620_nic_subctrl.apply(&ctx), FIX_STATUS_OK);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 2u);

        ASSERT_EQ(g_fix_ssdt_commit.apply(&ctx), FIX_STATUS_OK);
        ASSERT_FALSE(ctx.uacpi_active);
        ASSERT_FALSE(uacpi_glue_is_ready());
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);

        /* Find the installed SSDT among installed ACPI tables */
        const uint8_t *ssdt = NULL;
        size_t ssdt_len = 0u;
        for (size_t i = 0u; i < mock_acpi_table_count(); i++) {
            size_t tlen = 0u;
            const uint8_t *tbl = (const uint8_t *)mock_acpi_get_table(i, &tlen);
            if (tbl != NULL && tlen > 36u && memcmp(tbl, "SSDT", 4u) == 0) {
                ssdt = tbl;
                ssdt_len = tlen;
                break;
            }
        }
        ASSERT_NOT_NULL(ssdt);
        ASSERT_UINT_EQ(acpi_sum(ssdt, ssdt_len), 0u);

        uint8_t *ssdt_copy = (uint8_t *)malloc(ssdt_len);
        ASSERT_NOT_NULL(ssdt_copy);
        memcpy(ssdt_copy, ssdt, ssdt_len);

        /* Reload DSDT + generated SSDT into real uACPI and verify \_SB_.CPLL and \_SB_.NSBC */
        ASSERT_EQ(uacpi_glue_init(), 0);
        ctx.uacpi_active = true;
        uacpi_table loaded_tbl;
        memset(&loaded_tbl, 0, sizeof(loaded_tbl));
        ASSERT_EQ(uacpi_table_install(ssdt_copy, &loaded_tbl), UACPI_STATUS_OK);
        ASSERT_EQ(uacpi_table_load(loaded_tbl.index), UACPI_STATUS_OK);

        verify_uacpi_cpll_device();
        verify_uacpi_nsbc_device();

        /* Re-running hi1620-pcct after SSDT load must skip queuing duplicate \_SB.CPLL */
        ssdt_builder_init(&ctx.ssdt);
        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_TRUE(ctx.has_pcct);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0u);

        uacpi_glue_shutdown();
        ctx.uacpi_active = false;
        free(ssdt_copy);
        ssdt_builder_free(&ctx.ssdt);
        synthetic_acpi_free(&sa);
        fix_hi1620_pcct_set_test_phys_mem(0ULL, NULL, 0u);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
        mock_uefi_reset();
    }

    /* Case 2: Existing device with _HID == DIXY9202 under a different name skips CPLL injection */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);

        byte_buf_t sb_children;
        bb_init(&sb_children);
        byte_buf_t dev;
        bb_init(&dev);
        aml_emit_name_hid(&dev, DIXY_HID_HI1620_CPU_PLL);
        aml_emit_device(&sb_children, "PLL0", &dev);
        bb_free(&dev);

        synthetic_acpi_t sa;
        synthetic_acpi_init(&sa, &sb_children);
        bb_free(&sb_children);
        static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
        mock_add_config_table(&acpi2_guid, &sa.rsdp);

        mock_acpi_install_existing(k_test_dsdt_s10_pcct, sizeof(k_test_dsdt_s10_pcct));
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL, EFI_MEMORY_UC | EFI_MEMORY_RUNTIME);
        mock_gcd_clear();
        mock_gcd_add(0x44000000ULL, 0x10000ULL, EfiGcdMemoryTypeSystemMemory,
                     EFI_MEMORY_UC | EFI_MEMORY_RUNTIME, 0ULL, NULL);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000u);

        boot_context_t ctx;
        setup_pcct_boot_ctx(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_TRUE(ctx.has_pcct);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0u);

        uacpi_glue_shutdown();
        ctx.uacpi_active = false;
        ssdt_builder_free(&ctx.ssdt);
        synthetic_acpi_free(&sa);
        fix_hi1620_pcct_set_test_phys_mem(0ULL, NULL, 0u);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
        mock_uefi_reset();
    }

    /* Case 3: Existing \_SB.CPLL with a different _HID also skips to avoid name clash */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);

        byte_buf_t sb_children;
        bb_init(&sb_children);
        byte_buf_t dev;
        bb_init(&dev);
        aml_emit_name_hid(&dev, "DIXYF002");
        aml_emit_device(&sb_children, "CPLL", &dev);
        bb_free(&dev);

        synthetic_acpi_t sa;
        synthetic_acpi_init(&sa, &sb_children);
        bb_free(&sb_children);
        static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
        mock_add_config_table(&acpi2_guid, &sa.rsdp);

        mock_acpi_install_existing(k_test_dsdt_s10_pcct, sizeof(k_test_dsdt_s10_pcct));
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL, EFI_MEMORY_UC | EFI_MEMORY_RUNTIME);
        mock_gcd_clear();
        mock_gcd_add(0x44000000ULL, 0x10000ULL, EfiGcdMemoryTypeSystemMemory,
                     EFI_MEMORY_UC | EFI_MEMORY_RUNTIME, 0ULL, NULL);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000u);

        boot_context_t ctx;
        setup_pcct_boot_ctx(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_TRUE(ctx.has_pcct);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0u);

        uacpi_glue_shutdown();
        ctx.uacpi_active = false;
        ssdt_builder_free(&ctx.ssdt);
        synthetic_acpi_free(&sa);
        fix_hi1620_pcct_set_test_phys_mem(0ULL, NULL, 0u);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
        mock_uefi_reset();
    }

    /* Case 4: Fallback PCCT uninstall does NOT queue \_SB.CPLL or initialize uACPI */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);

        synthetic_acpi_t sa;
        synthetic_acpi_init(&sa, NULL);
        static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
        mock_add_config_table(&acpi2_guid, &sa.rsdp);

        uint8_t bad_pcct[138];
        memcpy(bad_pcct, k_test_dsdt_s10_pcct, sizeof(bad_pcct));
        bad_pcct[0x38u] = 0x80u; /* unaligned BaseAddress -> triggers fallback uninstall */
        mock_acpi_install_existing(bad_pcct, sizeof(bad_pcct));

        boot_context_t ctx;
        setup_pcct_boot_ctx(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_FALSE(ctx.has_pcct);
        ASSERT_FALSE(ctx.uacpi_active);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0u);

        ssdt_builder_free(&ctx.ssdt);
        synthetic_acpi_free(&sa);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
        mock_uefi_reset();
    }

    free(pcc_mem);
}

int main(int argc, char **argv) {
    static const test_case_t cases[] = {
        TEST_CASE(test_ssdt_builder_explicit_hid_and_mmio_validation),
        TEST_CASE(test_ssdt_no_predefined_external_and_uint32_encodings),
        TEST_CASE(test_dsdt_ssdt_end_to_end_and_uacpi_reload),
        TEST_CASE(test_dsdt_missing_hid_unmatched_exhaustive),
        TEST_CASE(test_dsdt_missing_hid_ignore_skip_and_delete),
        TEST_CASE(test_dsdt_missing_hid_cid_forms_alias_failing_methods_and_precedence),
        TEST_CASE(test_hi1620_nic_subctrl_idempotent_and_non_hi1620),
        TEST_CASE(test_hi1620_pcct_cpll_ssdt_uacpi_reload_and_idempotency),
        TEST_CASE(test_dsdt_ssdt_iasl_decompile),
        TEST_CASE(test_real_d920l11_dsdt),
        TEST_CASE(test_real_d920s10_dsdt),
        TEST_CASE(test_hi1620_ddrc_skips_non_hi1620),
        TEST_CASE(test_ssdt_commit_teardown_paths),
    };
    return test_run_suite(
        "dsdt_ssdt",
        cases,
        sizeof(cases) / sizeof(cases[0]),
        argc,
        argv
    );
}
