#define _POSIX_C_SOURCE 200809L

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "acpi/aml.h"
#include "acpi/ssdt_builder.h"
#include "test_framework.h"

static uint32_t read_le32(const uint8_t *p) {
    return ((uint32_t)p[0]) |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint8_t acpi_checksum_sum(const uint8_t *buf, size_t len) {
    uint8_t sum = 0u;
    for (size_t i = 0u; i < len; i++) {
        sum = (uint8_t)(sum + buf[i]);
    }
    return sum;
}

static void test_encode_devpath(void) {
    uint8_t *buf = NULL;
    size_t len = 0u;

    /* depth == 1: \_SB_ -> "\\_SB_" */
    const char seg1[1][4] = { { '_', 'S', 'B', '_' } };
    ASSERT_EQ(aml_encode_devpath(seg1, 1u, &buf, &len), AML_OK);
    ASSERT_NOT_NULL(buf);
    ASSERT_UINT_EQ(len, 5u);
    ASSERT_MEM_EQ(buf, "\\_SB_", 5u);
    free(buf);
    buf = NULL;

    /* depth == 2: \_SB_.WIFI -> "\\._SB_WIFI" */
    const char seg2[2][4] = {
        { '_', 'S', 'B', '_' },
        { 'W', 'I', 'F', 'I' },
    };
    ASSERT_EQ(aml_encode_devpath(seg2, 2u, &buf, &len), AML_OK);
    ASSERT_NOT_NULL(buf);
    ASSERT_UINT_EQ(len, 10u);
    ASSERT_MEM_EQ(buf, "\\._SB_WIFI", 10u);
    free(buf);
    buf = NULL;

    /* depth == 3: \_SB_.I2C0.COM1 -> "\\/\x03_SB_I2C0COM1" */
    const char seg3[3][4] = {
        { '_', 'S', 'B', '_' },
        { 'I', '2', 'C', '0' },
        { 'C', 'O', 'M', '1' },
    };
    ASSERT_EQ(aml_encode_devpath(seg3, 3u, &buf, &len), AML_OK);
    ASSERT_NOT_NULL(buf);
    ASSERT_UINT_EQ(len, 15u);
    ASSERT_MEM_EQ(buf, "\\/\x03_SB_I2C0COM1", 15u);
    free(buf);
    buf = NULL;

    /* Invalid depths: 0 and 256 */
    ASSERT_EQ(aml_encode_devpath(seg1, 0u, &buf, &len), AML_ERR_INVALID_ARG);
    ASSERT_NULL(buf);
    ASSERT_UINT_EQ(len, 0u);

    ASSERT_EQ(aml_encode_devpath(seg1, 256u, &buf, &len), AML_ERR_INVALID_ARG);
    ASSERT_NULL(buf);
    ASSERT_UINT_EQ(len, 0u);

    /* NULL arguments */
    ASSERT_EQ(aml_encode_devpath(NULL, 1u, &buf, &len), AML_ERR_INVALID_ARG);
    ASSERT_EQ(aml_encode_devpath(seg1, 1u, NULL, &len), AML_ERR_INVALID_ARG);
    ASSERT_EQ(aml_encode_devpath(seg1, 1u, &buf, NULL), AML_ERR_INVALID_ARG);
}

static void check_scope_pkglength(
    uint16_t payload_size,
    const uint8_t *expected_pkglen,
    size_t expected_pkglen_len
) {
    uint8_t *payload = calloc(payload_size > 0u ? payload_size : 1u, 1u);
    ASSERT_NOT_NULL(payload);
    memset(payload, 0xA5, payload_size);

    aml_node_t *scope = aml_alloc_node(AML_OPCODE_ScopeOp, 1u);
    ASSERT_NOT_NULL(scope);
    scope->children[0] = aml_data_node(payload, payload_size);
    ASSERT_NOT_NULL(scope->children[0]);

    size_t expected_total = 1u + expected_pkglen_len + payload_size;
    size_t computed_size = 0u;
    ASSERT_EQ(aml_node_size(scope, &computed_size), AML_OK);
    ASSERT_UINT_EQ(computed_size, expected_total);

    uint8_t *out = malloc(expected_total);
    ASSERT_NOT_NULL(out);

    size_t written = 0u;
    ASSERT_EQ(aml_node_serialize(out, expected_total, scope, &written), AML_OK);
    ASSERT_UINT_EQ(written, expected_total);

    ASSERT_UINT_EQ(out[0], AML_OPCODE_ScopeOp);
    ASSERT_MEM_EQ(out + 1, expected_pkglen, expected_pkglen_len);
    if (payload_size > 0u) {
        ASSERT_MEM_EQ(out + 1 + expected_pkglen_len, payload, payload_size);
    }

    free(out);
    aml_free_node(scope, true);
    free(payload);
}

static void test_pkglength_boundaries(void) {
    /* 1-byte max: 62 bytes payload -> PkgLength = 63 (0x3F) */
    const uint8_t pkg_1b_max[1] = { 0x3Fu };
    check_scope_pkglength(62u, pkg_1b_max, sizeof(pkg_1b_max));

    /* 2-byte min: 63 bytes payload -> PkgLength = 65 (0x041 -> 0x41, 0x04) */
    const uint8_t pkg_2b_min[2] = { 0x41u, 0x04u };
    check_scope_pkglength(63u, pkg_2b_min, sizeof(pkg_2b_min));

    /* 2-byte max: 4093 bytes payload -> PkgLength = 4095 (0xFFF -> 0x4F, 0xFF) */
    const uint8_t pkg_2b_max[2] = { 0x4Fu, 0xFFu };
    check_scope_pkglength(4093u, pkg_2b_max, sizeof(pkg_2b_max));

    /* 3-byte min: 4094 bytes payload -> PkgLength = 4097 (0x1001 -> 0x81, 0x00, 0x01) */
    const uint8_t pkg_3b_min[3] = { 0x81u, 0x00u, 0x01u };
    check_scope_pkglength(4094u, pkg_3b_min, sizeof(pkg_3b_min));
}

static void test_aml_errors(void) {
    /* Buffer too small */
    aml_node_t *scope = aml_alloc_node(AML_OPCODE_ScopeOp, 1u);
    ASSERT_NOT_NULL(scope);
    scope->children[0] = aml_data_node("\\_SB_", 5u);
    ASSERT_NOT_NULL(scope->children[0]);

    size_t needed = 0u;
    ASSERT_EQ(aml_node_size(scope, &needed), AML_OK);
    ASSERT_UINT_EQ(needed, 7u); /* 0x10 + 0x06 + 5 bytes */

    uint8_t small_buf[6];
    size_t written = 99u;
    ASSERT_EQ(aml_node_serialize(small_buf, sizeof(small_buf), scope, &written),
              AML_ERR_BUFFER_TOO_SMALL);
    ASSERT_UINT_EQ(written, 0u);

    /* NULL buffer / NULL out_size */
    ASSERT_EQ(aml_node_serialize(NULL, 64u, scope, &written), AML_ERR_INVALID_ARG);
    ASSERT_EQ(aml_node_size(scope, NULL), AML_ERR_INVALID_ARG);
    aml_free_node(scope, true);

    /* Invalid / unimplemented opcode */
    aml_node_t *bad = aml_alloc_node(0x99u, 0u);
    ASSERT_NOT_NULL(bad);
    size_t bad_sz = 0u;
    ASSERT_EQ(aml_node_size(bad, &bad_sz), AML_ERR_NOT_IMPLEMENTED);
    uint8_t buf[16];
    ASSERT_EQ(aml_node_serialize(buf, sizeof(buf), bad, &written),
              AML_ERR_NOT_IMPLEMENTED);
    aml_free_node(bad, true);

    /* PkgLength 28-bit overflow (> 0x0FFFFFFF - 4) using shared child pointers */
    aml_node_t *chunk = aml_alloc_node(AML_OPCODE__DATA, 60000u);
    ASSERT_NOT_NULL(chunk);
    aml_node_t *huge = aml_alloc_node(AML_OPCODE_ScopeOp, 5000u);
    ASSERT_NOT_NULL(huge);
    for (uint16_t i = 0u; i < 5000u; i++) {
        huge->children[i] = chunk;
    }
    size_t huge_sz = 0u;
    ASSERT_EQ(aml_node_size(huge, &huge_sz), AML_ERR_OVERFLOW);
    ASSERT_EQ(aml_node_serialize(buf, sizeof(buf), huge, &written), AML_ERR_OVERFLOW);
    aml_free_node(huge, false);
    aml_free_node(chunk, true);
}

static void test_ssdt_builder_combined_and_dedup(void) {
    ssdt_builder_t b;
    ssdt_builder_init(&b);
    ASSERT_UINT_EQ(ssdt_builder_count(&b), 0u);

    const char seg_com1[3][4] = {
        { '_', 'S', 'B', '_' },
        { 'I', '2', 'C', '0' },
        { 'C', 'O', 'M', '1' },
    };
    const char seg_wifi[2][4] = {
        { '_', 'S', 'B', '_' },
        { 'W', 'I', 'F', 'I' },
    };

    uint8_t *p_com1 = NULL;
    size_t p_com1_len = 0u;
    uint8_t *p_wifi = NULL;
    size_t p_wifi_len = 0u;

    ASSERT_EQ(aml_encode_devpath(seg_com1, 3u, &p_com1, &p_com1_len), AML_OK);
    ASSERT_EQ(aml_encode_devpath(seg_wifi, 2u, &p_wifi, &p_wifi_len), AML_OK);

    /* Verify NULL / empty HID is rejected (auto-HID disallowed) */
    ASSERT_EQ(ssdt_builder_add_hid(&b, p_com1, p_com1_len, NULL), AML_ERR_INVALID_ARG);
    ASSERT_EQ(ssdt_builder_add_hid(&b, p_com1, p_com1_len, ""), AML_ERR_INVALID_ARG);
    ASSERT_UINT_EQ(ssdt_builder_count(&b), 0u);

    /* Add explicit test HID for COM1 -> DIXYF001 */
    ASSERT_EQ(ssdt_builder_add_hid(&b, p_com1, p_com1_len, "DIXYF001"), AML_OK);
    /* Add both explicit HID and _STA disable for WIFI -> same path, must deduplicate External */
    ASSERT_EQ(ssdt_builder_add_hid(&b, p_wifi, p_wifi_len, "DIXYF002"), AML_OK);
    ASSERT_EQ(ssdt_builder_add_disable_sta(&b, p_wifi, p_wifi_len), AML_OK);
    ASSERT_UINT_EQ(ssdt_builder_count(&b), 3u);

    uint8_t *table = NULL;
    size_t table_size = 0u;
    ASSERT_EQ(ssdt_builder_build(&b, &table, &table_size), AML_OK);
    ASSERT_NOT_NULL(table);
    ASSERT_TRUE(table_size > 36u);

    /* Verify 36-byte ACPI SDT header */
    ASSERT_MEM_EQ(table + 0, "SSDT", 4u);
    ASSERT_UINT_EQ(read_le32(table + 4), (uint32_t)table_size);
    ASSERT_UINT_EQ(table[8], 2u);
    ASSERT_MEM_EQ(table + 10, "ACPIFX", 6u);
    ASSERT_MEM_EQ(table + 16, "ACPIFIX ", 8u);
    ASSERT_MEM_EQ(table + 28, "ACFX", 4u);

    /* Checksum over whole table must sum to 0 mod 256 */
    ASSERT_UINT_EQ(acpi_checksum_sum(table, table_size), 0u);

    /*
     * Verify If (Zero) block immediately follows header and contains exactly
     * 2 ExternalOp (0x15) entries (COM1 + WIFI, deduplicated), NOT 3.
     */
    const uint8_t *body = table + 36;
    size_t body_len = table_size - 36u;
    ASSERT_TRUE(body_len > 3u);
    ASSERT_UINT_EQ(body[0], AML_OPCODE_IfOp);

    /* Decode 1-byte PkgLength of If (Zero) (here 1 + 18 + 13 + 1 = 33 < 64) */
    ASSERT_TRUE((body[1] & 0xC0u) == 0u);
    size_t if_pkg_len = body[1];
    ASSERT_TRUE(1u + if_pkg_len < body_len);
    ASSERT_UINT_EQ(body[2], AML_OPCODE_ZeroOp);

    /*
     * Expected exact If (Zero) payload:
     *   ZeroOp (1)
     *   ExternalOp (1) + p_com1 (15) + 0x06 (1) + 0x00 (1) = 18
     *   ExternalOp (1) + p_wifi (10) + 0x06 (1) + 0x00 (1) = 13
     * Total payload = 32 -> PkgLength = 33
     */
    ASSERT_UINT_EQ(if_pkg_len, 33u);
    ASSERT_UINT_EQ(body[3], AML_OPCODE_ExternalOp);
    ASSERT_MEM_EQ(body + 4, p_com1, p_com1_len);
    ASSERT_UINT_EQ(body[4 + p_com1_len], 0x06u);
    ASSERT_UINT_EQ(body[4 + p_com1_len + 1], 0x00u);

    size_t ext2_off = 4u + p_com1_len + 2u;
    ASSERT_UINT_EQ(body[ext2_off], AML_OPCODE_ExternalOp);
    ASSERT_MEM_EQ(body + ext2_off + 1, p_wifi, p_wifi_len);
    ASSERT_UINT_EQ(body[ext2_off + 1 + p_wifi_len], 0x06u);
    ASSERT_UINT_EQ(body[ext2_off + 1 + p_wifi_len + 1], 0x00u);

    /* Next byte after If (Zero) must be the first ScopeOp (0x10) */
    ASSERT_UINT_EQ(body[1u + if_pkg_len], AML_OPCODE_ScopeOp);

    free(table);
    free(p_com1);
    free(p_wifi);
    ssdt_builder_free(&b);
}

static void test_ssdt_iasl_disassemble(void) {
    if (access("/usr/bin/iasl", X_OK) != 0) {
        TEST_SKIP("iasl not available");
        return;
    }

    const char *aml_path = "/tmp/test_aml_ssdt.aml";
    const char *dsl_path = "/tmp/test_aml_ssdt.dsl";

    ssdt_builder_t b;
    ssdt_builder_init(&b);

    const char seg_com1[3][4] = {
        { '_', 'S', 'B', '_' },
        { 'I', '2', 'C', '0' },
        { 'C', 'O', 'M', '1' },
    };
    const char seg_ddrc[2][4] = {
        { '_', 'S', 'B', '_' },
        { 'D', 'D', 'R', '0' },
    };

    uint8_t *p_com1 = NULL;
    size_t p_com1_len = 0u;
    uint8_t *p_ddrc = NULL;
    size_t p_ddrc_len = 0u;

    ASSERT_EQ(aml_encode_devpath(seg_com1, 3u, &p_com1, &p_com1_len), AML_OK);
    ASSERT_EQ(aml_encode_devpath(seg_ddrc, 2u, &p_ddrc, &p_ddrc_len), AML_OK);

    ASSERT_EQ(ssdt_builder_add_hid(&b, p_com1, p_com1_len, "DIXYF001"), AML_OK);
    ASSERT_EQ(ssdt_builder_add_disable_sta(&b, p_ddrc, p_ddrc_len), AML_OK);
    ASSERT_EQ(
        ssdt_builder_add_mmio_device(
            &b, "NSBC", "DIXYF002", 0u, 0x0Fu, 0x0000000148070000ULL, 0x10000ULL
        ),
        AML_OK
    );

    uint8_t *table = NULL;
    size_t table_size = 0u;
    ASSERT_EQ(ssdt_builder_build(&b, &table, &table_size), AML_OK);

    unlink(aml_path);
    unlink(dsl_path);

    FILE *f = fopen(aml_path, "wb");
    ASSERT_NOT_NULL(f);
    ASSERT_UINT_EQ(fwrite(table, 1u, table_size, f), table_size);
    ASSERT_EQ(fclose(f), 0);

    int rc = system("iasl -p /tmp/test_aml_ssdt -d /tmp/test_aml_ssdt.aml >/dev/null 2>&1");
    ASSERT_EQ(rc, 0);

    FILE *dsl = fopen(dsl_path, "rb");
    ASSERT_NOT_NULL(dsl);
    ASSERT_EQ(fseek(dsl, 0, SEEK_END), 0);
    long dsl_len = ftell(dsl);
    ASSERT_TRUE(dsl_len > 0);
    ASSERT_EQ(fseek(dsl, 0, SEEK_SET), 0);

    char *dsl_text = malloc((size_t)dsl_len + 1u);
    ASSERT_NOT_NULL(dsl_text);
    ASSERT_UINT_EQ(fread(dsl_text, 1u, (size_t)dsl_len, dsl), (size_t)dsl_len);
    dsl_text[dsl_len] = '\0';
    fclose(dsl);

    ASSERT_NOT_NULL(strstr(dsl_text, "DIXYF001"));
    ASSERT_NOT_NULL(strstr(dsl_text, "Name (_STA, Zero)"));
    ASSERT_NOT_NULL(strstr(dsl_text, "Device (NSBC)"));
    ASSERT_NOT_NULL(strstr(dsl_text, "DIXYF002"));
    ASSERT_NOT_NULL(strstr(dsl_text, "QWordMemory"));
    ASSERT_NOT_NULL(strstr(dsl_text, "0x0000000148070000"));
    ASSERT_NOT_NULL(strstr(dsl_text, "0x000000014807FFFF"));
    ASSERT_NOT_NULL(strstr(dsl_text, "0x0000000000010000"));

    free(dsl_text);
    unlink(aml_path);
    unlink(dsl_path);
    free(table);
    free(p_com1);
    free(p_ddrc);
    ssdt_builder_free(&b);
}

int main(int argc, char **argv) {
    static const test_case_t cases[] = {
        TEST_CASE(test_encode_devpath),
        TEST_CASE(test_pkglength_boundaries),
        TEST_CASE(test_aml_errors),
        TEST_CASE(test_ssdt_builder_combined_and_dedup),
        TEST_CASE(test_ssdt_iasl_disassemble),
    };
    return test_run_suite(
        "aml",
        cases,
        sizeof(cases) / sizeof(cases[0]),
        argc,
        argv
    );
}
