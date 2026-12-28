#define _POSIX_C_SOURCE 200809L

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "acpi/aml.h"
#include "acpi/ssdt_builder.h"
#include "acpi/uacpi_glue.h"
#include "common/log.h"
#include "core/context.h"
#include "core/fix.h"
#include "hi1620/hob_ddrc.h"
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

    /* QWord Address Space Descriptor (ACPI 6.4 §6.4.3.5.1) */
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

static void synthetic_acpi_init(synthetic_acpi_t *sa, const byte_buf_t *sb_children) {
    memset(sa, 0, sizeof(*sa));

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

    sa->dsdt_len = sizeof(struct acpi_sdt_hdr) + dsdt_aml.len;
    sa->dsdt = (uint8_t *)calloc(1u, sa->dsdt_len);
    ASSERT_NOT_NULL(sa->dsdt);
    if (dsdt_aml.len > 0u) {
        memcpy(sa->dsdt + sizeof(struct acpi_sdt_hdr), dsdt_aml.data, dsdt_aml.len);
    }
    finalize_sdt_header((struct acpi_sdt_hdr *)sa->dsdt, "DSDT", (uint32_t)sa->dsdt_len, 2u);
    bb_free(&dsdt_aml);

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

/* --- Helper to build the standard 4-device synthetic DSDT --- */

static void build_standard_test_dsdt(byte_buf_t *sb_children) {
    byte_buf_t dev;

    /* 1) Device (\_SB.RTC0) {} - missing both _HID and _ADR -> gets DIXY0001 */
    aml_emit_device(sb_children, "RTC0", NULL);

    /* 2) Device (\_SB.DDR0) - HISI0233 @ 0x94D20000 (online in HOB) -> NOT disabled */
    bb_init(&dev);
    aml_emit_name_hid(&dev, "HISI0233");
    aml_emit_name_crs_qword_mem(&dev, 0x94D20000ULL, 0x10000ULL);
    aml_emit_device(sb_children, "DDR0", &dev);
    bb_free(&dev);

    /* 3) Device (\_SB.DDR1) - HISI0233 @ 0x94D30000 (offline, no _STA) -> Name(_STA, Zero) */
    bb_init(&dev);
    aml_emit_name_hid(&dev, "HISI0233");
    aml_emit_name_crs_qword_mem(&dev, 0x94D30000ULL, 0x10000ULL);
    aml_emit_device(sb_children, "DDR1", &dev);
    bb_free(&dev);

    /* 4) Device (\_SB.DDR2) - HISI0233 @ 0x94D40000 (offline, ALREADY has _STA=0x0F) -> SKIP */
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

/* --- Test cases --- */

static void test_dsdt_ssdt_end_to_end(void) {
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
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 1u);

    ASSERT_EQ(g_fix_hi1620_ddrc.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_hi1620_ddrc.apply(&ctx), FIX_STATUS_OK);
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 2u);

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
    ASSERT_TRUE(mem_contains(ssdt, ssdt_len, "RTC0", 4u));
    ASSERT_TRUE(mem_contains(ssdt, ssdt_len, "DIXY0001", 8u));
    ASSERT_TRUE(mem_contains(ssdt, ssdt_len, "DDR1", 4u));
    static const uint8_t name_sta_zero[6] = { 0x08u, '_', 'S', 'T', 'A', 0x00u };
    ASSERT_TRUE(mem_contains(ssdt, ssdt_len, name_sta_zero, sizeof(name_sta_zero)));
    ASSERT_FALSE(mem_contains(ssdt, ssdt_len, "DDR0", 4u));
    ASSERT_FALSE(mem_contains(ssdt, ssdt_len, "DDR2", 4u));

    ssdt_builder_free(&ctx.ssdt);
    synthetic_acpi_free(&sa);
    mock_uefi_reset();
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

    ASSERT_NOT_NULL(strstr(dsl_text, "DIXY0001"));
    ASSERT_NOT_NULL(strstr(dsl_text, "RTC0"));
    ASSERT_NOT_NULL(strstr(dsl_text, "DDR1"));
    ASSERT_NOT_NULL(strstr(dsl_text, "Name (_STA, Zero)"));
    ASSERT_NULL(strstr(dsl_text, "DDR0"));
    ASSERT_NULL(strstr(dsl_text, "DDR2"));

    free(dsl_text);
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
    ASSERT_EQ(ssdt_builder_add_hid(&ctx.ssdt, path, path_len, NULL), AML_OK);
    free(path);

    ASSERT_EQ(g_fix_ssdt_commit.apply(&ctx), FIX_STATUS_FAILED);
    ASSERT_FALSE(ctx.uacpi_active);
    ASSERT_FALSE(uacpi_glue_is_ready());
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);

    ssdt_builder_free(&ctx.ssdt);
    synthetic_acpi_free(&sa);
    mock_uefi_reset();
}

int main(int argc, char **argv) {
    static const test_case_t cases[] = {
        TEST_CASE(test_dsdt_ssdt_end_to_end),
        TEST_CASE(test_dsdt_ssdt_iasl_decompile),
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
