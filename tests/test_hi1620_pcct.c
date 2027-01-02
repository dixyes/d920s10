#include "test_framework.h"
#include "mock_uefi.h"

#include "acpi/aml.h"
#include "acpi/dixy_hid.h"
#include "acpi/ssdt_builder.h"
#include "common/log.h"
#include "core/context.h"
#include "core/fix.h"
#include "hi1620/pcct_fix.h"
#include "uefi/uefi_acpi.h"
#include "uefi/uefi_helpers.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Real D920S10 PCCT AML dump (138 bytes = 0x8A) */
static const uint8_t k_s10_pcct_aml[138] = {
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

/* Real D920L11 PCCT AML dump (138 bytes = 0x8A) */
static const uint8_t k_l11_pcct_aml[138] = {
    0x50, 0x43, 0x43, 0x54, 0x8A, 0x00, 0x00, 0x00, 0x01, 0x3D, 0x48, 0x49, 0x53, 0x49, 0x20, 0x20,
    0x48, 0x49, 0x50, 0x30, 0x38, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0x00, 0x48, 0x49, 0x53, 0x49,
    0x24, 0x11, 0x15, 0x20, 0x00, 0x00, 0x00, 0x00, 0xCB, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x02, 0x5A, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x44, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x20, 0x00, 0x01, 0x08, 0x00, 0x01, 0x02,
    0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x90, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x20,
    0x00, 0x01, 0x08, 0x00, 0x01, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static void put_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
}

static uint16_t get_le16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0]) | ((uint16_t)p[1] << 8));
}

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
    p[2] = (uint8_t)((v >> 16) & 0xFFU);
    p[3] = (uint8_t)((v >> 24) & 0xFFU);
}

static uint32_t get_le32(const uint8_t *p) {
    return ((uint32_t)p[0]) |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void put_le64(uint8_t *p, uint64_t v) {
    put_le32(p, (uint32_t)(v & 0xFFFFFFFFU));
    put_le32(p + 4, (uint32_t)(v >> 32));
}

static uint64_t get_le64(const uint8_t *p) {
    uint64_t v = 0;
    for (size_t i = 0; i < 8U; i++) {
        v |= ((uint64_t)p[i]) << (i * 8U);
    }
    return v;
}

static void init_protocols(boot_context_t *ctx) {
    efi_guid_t acpi_tbl_guid = EFI_ACPI_TABLE_PROTOCOL_GUID;
    efi_guid_t acpi_sdt_guid = EFI_ACPI_SDT_PROTOCOL_GUID;
    void *iface = NULL;
    if (!EFI_ERROR(BS->LocateProtocol(&acpi_tbl_guid, NULL, &iface))) {
        ctx->acpi_table = (EFI_ACPI_TABLE_PROTOCOL *)iface;
    }
    iface = NULL;
    if (!EFI_ERROR(BS->LocateProtocol(&acpi_sdt_guid, NULL, &iface))) {
        ctx->acpi_sdt = (EFI_ACPI_SDT_PROTOCOL *)iface;
    }
}

/* --- 1. Pure-C PCCT Parse & Patch Tests --- */

static void verify_real_hi1620_pcct_patch(
    const uint8_t *orig,
    size_t len,
    uint8_t expected_patched_checksum
) {
    ASSERT_UINT_EQ(len, 138U);
    ASSERT_UINT_EQ(hi1620_pcct_checksum_sum(orig, len), 0U);

    uint8_t buf[138];
    memcpy(buf, orig, len);

    hi1620_pcct_patch_report_t parse_rep;
    ASSERT_EQ(hi1620_pcct_parse(buf, len, &parse_rep), HI1620_PCCT_OK);
    ASSERT_UINT_EQ(parse_rep.type2_count, 1U);
    ASSERT_UINT_EQ(parse_rep.base_address, 0x44000000ULL);
    ASSERT_UINT_EQ(parse_rep.address_length, 0x10000ULL);
    ASSERT_UINT_EQ(parse_rep.subspaces[0].subtable_offset, 0x30U);
    ASSERT_UINT_EQ(parse_rep.subspaces[0].subtable_length, 0x5AU);
    ASSERT_UINT_EQ(parse_rep.subspaces[0].subtable_index, 0U);
    ASSERT_MEM_EQ(buf, orig, len);

    hi1620_pcct_patch_report_t rep;
    ASSERT_EQ(hi1620_pcct_patch_in_place(buf, len, &rep), HI1620_PCCT_OK);
    ASSERT_TRUE(rep.modified);
    ASSERT_TRUE(rep.reserved_cleared);
    ASSERT_UINT_EQ(rep.gas_access_width_fixes, 2U);
    ASSERT_UINT_EQ(rep.cmd_latency_fixes, 1U);
    ASSERT_TRUE(rep.checksum_updated);
    ASSERT_UINT_EQ(rep.base_address, 0x44000000ULL);
    ASSERT_UINT_EQ(rep.address_length, 0x10000ULL);

    ASSERT_UINT_EQ(get_le64(buf + 0x28U), 0ULL);

    EFI_ACPI_GAS doorbell;
    memcpy(&doorbell, buf + 0x48U, sizeof(doorbell));
    ASSERT_UINT_EQ(doorbell.AddressSpaceId, EFI_ACPI_GAS_SYSTEM_MEMORY);
    ASSERT_UINT_EQ(doorbell.RegisterBitWidth, 32U);
    ASSERT_UINT_EQ(doorbell.RegisterBitOffset, 0U);
    ASSERT_UINT_EQ(doorbell.AccessSize, EFI_ACPI_GAS_ACCESS_DWORD);
    ASSERT_UINT_EQ(doorbell.Address, 0x0000000202010008ULL);

    EFI_ACPI_GAS ack;
    memcpy(&ack, buf + 0x6EU, sizeof(ack));
    ASSERT_UINT_EQ(ack.AddressSpaceId, EFI_ACPI_GAS_SYSTEM_MEMORY);
    ASSERT_UINT_EQ(ack.RegisterBitWidth, 32U);
    ASSERT_UINT_EQ(ack.RegisterBitOffset, 0U);
    ASSERT_UINT_EQ(ack.AccessSize, EFI_ACPI_GAS_ACCESS_DWORD);
    ASSERT_UINT_EQ(ack.Address, 0x0000000202010008ULL);

    ASSERT_UINT_EQ(get_le32(buf + 0x64U), HI1620_PCCT_MIN_CMD_LATENCY_US);
    ASSERT_UINT_EQ(buf[9], expected_patched_checksum);
    ASSERT_UINT_EQ(hi1620_pcct_checksum_sum(buf, len), 0U);

    uint8_t after_first[138];
    memcpy(after_first, buf, len);
    hi1620_pcct_patch_report_t rep2;
    ASSERT_EQ(hi1620_pcct_patch_in_place(buf, len, &rep2), HI1620_PCCT_OK);
    ASSERT_FALSE(rep2.modified);
    ASSERT_FALSE(rep2.reserved_cleared);
    ASSERT_UINT_EQ(rep2.gas_access_width_fixes, 0U);
    ASSERT_UINT_EQ(rep2.cmd_latency_fixes, 0U);
    ASSERT_FALSE(rep2.checksum_updated);
    ASSERT_MEM_EQ(buf, after_first, len);
}

static void test_pcct_s10_and_l11_embedded_fixtures(void) {
    verify_real_hi1620_pcct_patch(k_s10_pcct_aml, sizeof(k_s10_pcct_aml), 0xFAU);
    verify_real_hi1620_pcct_patch(k_l11_pcct_aml, sizeof(k_l11_pcct_aml), 0xFAU);
}

static void test_pcct_synthetic_variants(void) {
    /* Variant A: clean Reserved + clean AccessWidth + latency >= 5000, only bad checksum. */
    {
        uint8_t buf[138];
        memcpy(buf, k_s10_pcct_aml, sizeof(buf));
        ASSERT_EQ(hi1620_pcct_patch_in_place(buf, sizeof(buf), NULL), HI1620_PCCT_OK);
        put_le32(buf + 0x64U, 10000U);
        buf[9] ^= 0x55U;

        hi1620_pcct_patch_report_t rep;
        ASSERT_EQ(hi1620_pcct_patch_in_place(buf, sizeof(buf), &rep), HI1620_PCCT_OK);
        ASSERT_TRUE(rep.modified);
        ASSERT_FALSE(rep.reserved_cleared);
        ASSERT_UINT_EQ(rep.gas_access_width_fixes, 0U);
        ASSERT_UINT_EQ(rep.cmd_latency_fixes, 0U);
        ASSERT_TRUE(rep.checksum_updated);
        ASSERT_UINT_EQ(get_le32(buf + 0x64U), 10000U);
        ASSERT_UINT_EQ(hi1620_pcct_checksum_sum(buf, sizeof(buf)), 0U);
    }

    /* Variant B: GAS with SystemIO, 8-bit width, non-zero BitOffset, or unaligned Address is untouched. */
    {
        uint8_t buf[138];
        memcpy(buf, k_s10_pcct_aml, sizeof(buf));
        memset(buf + 0x28U, 0, 8U);
        put_le32(buf + 0x64U, HI1620_PCCT_MIN_CMD_LATENCY_US);
        buf[0x48U] = EFI_ACPI_GAS_SYSTEM_IO;
        buf[0x6FU] = 8U;
        buf[9] = 0U;
        buf[9] = (uint8_t)(0U - hi1620_pcct_checksum_sum(buf, sizeof(buf)));

        hi1620_pcct_patch_report_t rep;
        ASSERT_EQ(hi1620_pcct_patch_in_place(buf, sizeof(buf), &rep), HI1620_PCCT_OK);
        ASSERT_FALSE(rep.modified);
        ASSERT_UINT_EQ(rep.gas_access_width_fixes, 0U);
        ASSERT_UINT_EQ(buf[0x4BU], EFI_ACPI_GAS_ACCESS_BYTE);
        ASSERT_UINT_EQ(buf[0x71U], EFI_ACPI_GAS_ACCESS_BYTE);

        memcpy(buf, k_s10_pcct_aml, sizeof(buf));
        memset(buf + 0x28U, 0, 8U);
        put_le32(buf + 0x64U, HI1620_PCCT_MIN_CMD_LATENCY_US);
        buf[0x4AU] = 8U;
        put_le64(buf + 0x72U, 0x0000000202010009ULL);
        buf[9] = 0U;
        buf[9] = (uint8_t)(0U - hi1620_pcct_checksum_sum(buf, sizeof(buf)));

        ASSERT_EQ(hi1620_pcct_patch_in_place(buf, sizeof(buf), &rep), HI1620_PCCT_OK);
        ASSERT_FALSE(rep.modified);
        ASSERT_UINT_EQ(rep.gas_access_width_fixes, 0U);
        ASSERT_UINT_EQ(buf[0x4BU], EFI_ACPI_GAS_ACCESS_BYTE);
        ASSERT_UINT_EQ(buf[0x71U], EFI_ACPI_GAS_ACCESS_BYTE);
    }

    /* Variant C: Type 0 subtable + two Type 2 subspaces (verifies true subtable_index). */
    {
        uint8_t buf[0x30U + 0x3EU + 0x5AU + 0x5AU];
        memset(buf, 0, sizeof(buf));
        memcpy(buf, k_s10_pcct_aml, 0x30U);
        put_le32(buf + 4U, (uint32_t)sizeof(buf));

        buf[0x30U] = 0U;
        buf[0x31U] = 0x3EU;

        size_t off1 = 0x30U + 0x3EU;
        memcpy(buf + off1, k_s10_pcct_aml + 0x30U, 0x5AU);

        size_t off2 = off1 + 0x5AU;
        memcpy(buf + off2, k_s10_pcct_aml + 0x30U, 0x5AU);
        put_le64(buf + off2 + 0x08U, 0x44010000ULL);
        put_le64(buf + off2 + 0x10U, 0x00020000ULL);
        put_le32(buf + off2 + HI1620_PCCT_TYPE2_CMD_LATENCY_OFF, 8000U);

        buf[9] = 0U;
        buf[9] = (uint8_t)(0U - hi1620_pcct_checksum_sum(buf, sizeof(buf)));

        hi1620_pcct_patch_report_t rep;
        ASSERT_EQ(hi1620_pcct_patch_in_place(buf, sizeof(buf), &rep), HI1620_PCCT_OK);
        ASSERT_TRUE(rep.modified);
        ASSERT_TRUE(rep.reserved_cleared);
        ASSERT_UINT_EQ(rep.type2_count, 2U);
        ASSERT_UINT_EQ(rep.gas_access_width_fixes, 4U);
        ASSERT_UINT_EQ(rep.cmd_latency_fixes, 1U);
        ASSERT_UINT_EQ(get_le32(buf + off1 + HI1620_PCCT_TYPE2_CMD_LATENCY_OFF), 5000U);
        ASSERT_UINT_EQ(get_le32(buf + off2 + HI1620_PCCT_TYPE2_CMD_LATENCY_OFF), 8000U);
        ASSERT_UINT_EQ(rep.subspaces[0].base_address, 0x44000000ULL);
        ASSERT_UINT_EQ(rep.subspaces[0].address_length, 0x10000ULL);
        ASSERT_UINT_EQ(rep.subspaces[0].subtable_index, 1U);
        ASSERT_UINT_EQ(rep.subspaces[1].base_address, 0x44010000ULL);
        ASSERT_UINT_EQ(rep.subspaces[1].address_length, 0x20000ULL);
        ASSERT_UINT_EQ(rep.subspaces[1].subtable_index, 2U);
        ASSERT_UINT_EQ(hi1620_pcct_checksum_sum(buf, sizeof(buf)), 0U);
    }
}

static void assert_patch_rejected_unmodified(
    const uint8_t *input,
    size_t len,
    hi1620_pcct_status_t expected_status
) {
    uint8_t *copy = (uint8_t *)malloc(len);
    ASSERT_NOT_NULL(copy);
    memcpy(copy, input, len);

    hi1620_pcct_patch_report_t rep;
    ASSERT_EQ(hi1620_pcct_patch_in_place(copy, len, &rep), expected_status);
    ASSERT_MEM_EQ(copy, input, len);
    free(copy);
}

static void test_pcct_rejects_malformed_tables(void) {
    ASSERT_EQ(hi1620_pcct_parse(NULL, 138U, NULL), HI1620_PCCT_ERR_INVALID_ARG);
    ASSERT_EQ(hi1620_pcct_patch_in_place(NULL, 138U, NULL), HI1620_PCCT_ERR_INVALID_ARG);

    assert_patch_rejected_unmodified(k_s10_pcct_aml, 36U, HI1620_PCCT_ERR_BAD_LENGTH);

    {
        uint8_t bad[138];
        memcpy(bad, k_s10_pcct_aml, sizeof(bad));
        bad[0] = 'F';
        assert_patch_rejected_unmodified(bad, sizeof(bad), HI1620_PCCT_ERR_BAD_SIGNATURE);
    }

    {
        uint8_t bad[138];
        memcpy(bad, k_s10_pcct_aml, sizeof(bad));
        put_le32(bad + 4U, 0x20U);
        assert_patch_rejected_unmodified(bad, sizeof(bad), HI1620_PCCT_ERR_BAD_LENGTH);

        put_le32(bad + 4U, 200U);
        assert_patch_rejected_unmodified(bad, sizeof(bad), HI1620_PCCT_ERR_BAD_LENGTH);

        uint8_t *huge = (uint8_t *)calloc(1U, HI1620_PCCT_MAX_TABLE_LEN + 16U);
        ASSERT_NOT_NULL(huge);
        memcpy(huge, k_s10_pcct_aml, sizeof(k_s10_pcct_aml));
        put_le32(huge + 4U, HI1620_PCCT_MAX_TABLE_LEN + 16U);
        assert_patch_rejected_unmodified(
            huge, HI1620_PCCT_MAX_TABLE_LEN + 16U, HI1620_PCCT_ERR_BAD_LENGTH
        );
        free(huge);
    }

    {
        uint8_t bad[0x30U];
        memcpy(bad, k_s10_pcct_aml, sizeof(bad));
        put_le32(bad + 4U, sizeof(bad));
        assert_patch_rejected_unmodified(bad, sizeof(bad), HI1620_PCCT_ERR_NO_TYPE2_SUBSPACE);
    }

    {
        const size_t n_sub = HI1620_PCCT_MAX_SUBSPACES + 1U;
        const size_t total = HI1620_PCCT_HEADER_SIZE + n_sub * HI1620_PCCT_TYPE2_MIN_LEN;
        uint8_t *many = (uint8_t *)calloc(1U, total);
        ASSERT_NOT_NULL(many);
        memcpy(many, k_s10_pcct_aml, HI1620_PCCT_HEADER_SIZE);
        put_le32(many + 4U, (uint32_t)total);
        for (size_t i = 0; i < n_sub; i++) {
            size_t off = HI1620_PCCT_HEADER_SIZE + i * HI1620_PCCT_TYPE2_MIN_LEN;
            memcpy(many + off, k_s10_pcct_aml + HI1620_PCCT_HEADER_SIZE, HI1620_PCCT_TYPE2_MIN_LEN);
            put_le64(many + off + HI1620_PCCT_TYPE2_BASE_OFF, 0x44000000ULL + i * 0x10000ULL);
        }
        assert_patch_rejected_unmodified(many, total, HI1620_PCCT_ERR_TOO_MANY_SUBSPACES);
        free(many);
    }

    {
        uint8_t bad[0x31U];
        memcpy(bad, k_s10_pcct_aml, 0x30U);
        bad[0x30U] = 0x02U;
        put_le32(bad + 4U, sizeof(bad));
        assert_patch_rejected_unmodified(bad, sizeof(bad), HI1620_PCCT_ERR_MALFORMED_SUBTABLE);
    }

    {
        uint8_t bad[138];
        memcpy(bad, k_s10_pcct_aml, sizeof(bad));
        bad[0x31U] = 0U;
        assert_patch_rejected_unmodified(bad, sizeof(bad), HI1620_PCCT_ERR_MALFORMED_SUBTABLE);

        bad[0x31U] = 0x60U;
        assert_patch_rejected_unmodified(bad, sizeof(bad), HI1620_PCCT_ERR_MALFORMED_SUBTABLE);
    }

    {
        uint8_t bad[0x30U + 0x50U];
        memcpy(bad, k_s10_pcct_aml, sizeof(bad));
        put_le32(bad + 4U, sizeof(bad));
        bad[0x31U] = 0x50U;
        assert_patch_rejected_unmodified(bad, sizeof(bad), HI1620_PCCT_ERR_MALFORMED_SUBTABLE);
    }

    {
        uint8_t bad[138];

        memcpy(bad, k_s10_pcct_aml, sizeof(bad));
        put_le64(bad + 0x38U, 0ULL);
        assert_patch_rejected_unmodified(bad, sizeof(bad), HI1620_PCCT_ERR_BAD_SUBSPACE_RANGE);

        memcpy(bad, k_s10_pcct_aml, sizeof(bad));
        put_le64(bad + 0x38U, 0x44000080ULL);
        assert_patch_rejected_unmodified(bad, sizeof(bad), HI1620_PCCT_ERR_BAD_SUBSPACE_RANGE);

        memcpy(bad, k_s10_pcct_aml, sizeof(bad));
        put_le64(bad + 0x40U, 0ULL);
        assert_patch_rejected_unmodified(bad, sizeof(bad), HI1620_PCCT_ERR_BAD_SUBSPACE_RANGE);

        memcpy(bad, k_s10_pcct_aml, sizeof(bad));
        put_le64(bad + 0x40U, 0x10080ULL);
        assert_patch_rejected_unmodified(bad, sizeof(bad), HI1620_PCCT_ERR_BAD_SUBSPACE_RANGE);

        memcpy(bad, k_s10_pcct_aml, sizeof(bad));
        put_le64(bad + 0x40U, 32ULL * 1024ULL * 1024ULL);
        assert_patch_rejected_unmodified(bad, sizeof(bad), HI1620_PCCT_ERR_BAD_SUBSPACE_RANGE);

        memcpy(bad, k_s10_pcct_aml, sizeof(bad));
        put_le64(bad + 0x38U, 0xFFFFFFFFFFFF8000ULL);
        put_le64(bad + 0x40U, 0x10000ULL);
        assert_patch_rejected_unmodified(bad, sizeof(bad), HI1620_PCCT_ERR_BAD_SUBSPACE_RANGE);
    }
}

/* --- 2. Pure-C PCC Shmem Patch Tests --- */

static void fill_real_hi1620_pcc_shmem(uint8_t *buf, size_t len, uint32_t subspace_id) {
    memset(buf, 0, len);
    put_le32(buf + 0x00U, HI1620_PCCT_SHMEM_SIG_BASE | (subspace_id & 0xFFU));
    put_le16(buf + 0x04U, 0x0000U);
    put_le16(buf + 0x06U, 0x0000U);

    for (size_t i = 0; i < HI1620_PCCT_SHMEM_CPPC_MAX_SLOTS; i++) {
        size_t off = HI1620_PCCT_SHMEM_CPPC_BASE_OFF + i * HI1620_PCCT_SHMEM_CPPC_STRIDE;
        if (off + HI1620_PCCT_SHMEM_CPPC_STRIDE > len) {
            break;
        }
        put_le32(buf + off + 0x00U, 2600000U);
        put_le32(buf + off + 0x04U, 2600000U);
        put_le32(buf + off + 0x08U, 100000U);
        put_le32(buf + off + 0x0CU, 200000U);
        put_le32(buf + off + 0x10U, 0U); /* Real CppcInitDxe leaves GuaranteedPerf == 0 */
        put_le32(buf + off + 0x14U, (uint32_t)(0x1000U + i));
    }
}

static void test_pcct_patch_shmem_s10_and_edge_cases(void) {
    ASSERT_EQ(hi1620_pcct_patch_shmem(NULL, 0x10000U, 0U, NULL), HI1620_PCCT_ERR_INVALID_ARG);
    {
        uint8_t tiny[0x10U];
        memset(tiny, 0, sizeof(tiny));
        ASSERT_EQ(hi1620_pcct_patch_shmem(tiny, sizeof(tiny), 0U, NULL),
                  HI1620_PCCT_ERR_INVALID_ARG);
    }

    {
        uint8_t *shmem = (uint8_t *)malloc(0x10000U);
        ASSERT_NOT_NULL(shmem);
        fill_real_hi1620_pcc_shmem(shmem, 0x10000U, 0U);

        hi1620_pcct_shmem_report_t rep;
        ASSERT_EQ(hi1620_pcct_patch_shmem(shmem, 0x10000U, 0U, &rep), HI1620_PCCT_OK);
        ASSERT_TRUE(rep.signature_matched);
        ASSERT_TRUE(rep.status_complete_set);
        ASSERT_UINT_EQ(rep.lowest_nonlinear_fixes, 128U);
        ASSERT_UINT_EQ(rep.guaranteed_perf_fixes, 128U);
        ASSERT_TRUE(rep.modified);

        ASSERT_UINT_EQ(get_le32(shmem + 0x00U), 0x50434300U);
        ASSERT_UINT_EQ(get_le16(shmem + 0x06U), 0x0001U);
        for (size_t i = 0; i < 128U; i++) {
            size_t off = 0x08U + i * 0x64U;
            ASSERT_UINT_EQ(get_le32(shmem + off + 0x00U), 2600000U);
            ASSERT_UINT_EQ(get_le32(shmem + off + 0x04U), 2600000U);
            ASSERT_UINT_EQ(get_le32(shmem + off + 0x08U), 200000U);
            ASSERT_UINT_EQ(get_le32(shmem + off + 0x0CU), 200000U);
            ASSERT_UINT_EQ(get_le32(shmem + off + 0x10U), 2600000U);
            ASSERT_UINT_EQ(get_le32(shmem + off + 0x14U), (uint32_t)(0x1000U + i));
        }

        uint8_t *snapshot = (uint8_t *)malloc(0x10000U);
        ASSERT_NOT_NULL(snapshot);
        memcpy(snapshot, shmem, 0x10000U);

        hi1620_pcct_shmem_report_t rep2;
        ASSERT_EQ(hi1620_pcct_patch_shmem(shmem, 0x10000U, 0U, &rep2), HI1620_PCCT_OK);
        ASSERT_TRUE(rep2.signature_matched);
        ASSERT_FALSE(rep2.status_complete_set);
        ASSERT_UINT_EQ(rep2.lowest_nonlinear_fixes, 0U);
        ASSERT_UINT_EQ(rep2.guaranteed_perf_fixes, 0U);
        ASSERT_FALSE(rep2.modified);
        ASSERT_MEM_EQ(shmem, snapshot, 0x10000U);

        free(snapshot);
        free(shmem);
    }

    {
        uint8_t buf[0x200U];
        fill_real_hi1620_pcc_shmem(buf, sizeof(buf), 1U);
        uint8_t before[0x200U];
        memcpy(before, buf, sizeof(buf));

        hi1620_pcct_shmem_report_t rep;
        ASSERT_EQ(hi1620_pcct_patch_shmem(buf, sizeof(buf), 0U, &rep), HI1620_PCCT_OK);
        ASSERT_FALSE(rep.signature_matched);
        ASSERT_FALSE(rep.modified);
        ASSERT_MEM_EQ(buf, before, sizeof(buf));

        ASSERT_EQ(hi1620_pcct_patch_shmem(buf, sizeof(buf), 1U, &rep), HI1620_PCCT_OK);
        ASSERT_TRUE(rep.signature_matched);
        ASSERT_TRUE(rep.status_complete_set);
        ASSERT_TRUE(rep.lowest_nonlinear_fixes > 0U);
        ASSERT_TRUE(rep.guaranteed_perf_fixes > 0U);
    }

    {
        uint8_t buf[0x08U + 4U * 0x64U];
        memset(buf, 0, sizeof(buf));
        put_le32(buf + 0x00U, 0x50434300U);
        put_le16(buf + 0x06U, 0x0003U);

        /* Slot 0: already valid LowestNL (400k >= 200k) and Guaranteed (2000k >= 200k) -> untouched. */
        size_t s0 = 0x08U + 0U * 0x64U;
        put_le32(buf + s0 + 0x00U, 2600000U);
        put_le32(buf + s0 + 0x04U, 2600000U);
        put_le32(buf + s0 + 0x08U, 400000U);
        put_le32(buf + s0 + 0x0CU, 200000U);
        put_le32(buf + s0 + 0x10U, 2000000U);

        /* Slot 2 & 3: invalid bounds -> untouched even when Guaranteed == 0. */
        size_t s2 = 0x08U + 2U * 0x64U;
        put_le32(buf + s2 + 0x00U, 1000000U);
        put_le32(buf + s2 + 0x04U, 2600000U);
        put_le32(buf + s2 + 0x08U, 100000U);
        put_le32(buf + s2 + 0x0CU, 200000U);

        size_t s3 = 0x08U + 3U * 0x64U;
        put_le32(buf + s3 + 0x00U, 2600000U);
        put_le32(buf + s3 + 0x04U, 200000U);
        put_le32(buf + s3 + 0x08U, 100000U);
        put_le32(buf + s3 + 0x0CU, 300000U);

        uint8_t before[sizeof(buf)];
        memcpy(before, buf, sizeof(buf));

        hi1620_pcct_shmem_report_t rep;
        ASSERT_EQ(hi1620_pcct_patch_shmem(buf, sizeof(buf), 0U, &rep), HI1620_PCCT_OK);
        ASSERT_TRUE(rep.signature_matched);
        ASSERT_FALSE(rep.status_complete_set);
        ASSERT_UINT_EQ(rep.lowest_nonlinear_fixes, 0U);
        ASSERT_UINT_EQ(rep.guaranteed_perf_fixes, 0U);
        ASSERT_FALSE(rep.modified);
        ASSERT_MEM_EQ(buf, before, sizeof(buf));

        /* Slot 1: non-zero Guaranteed < Lowest (150k < 200k) -> patched to Nominal (2600k), Slot 0 untouched. */
        size_t s1 = 0x08U + 1U * 0x64U;
        put_le32(buf + s1 + 0x00U, 2600000U);
        put_le32(buf + s1 + 0x04U, 2400000U);
        put_le32(buf + s1 + 0x08U, 200000U);
        put_le32(buf + s1 + 0x0CU, 200000U);
        put_le32(buf + s1 + 0x10U, 150000U);

        ASSERT_EQ(hi1620_pcct_patch_shmem(buf, sizeof(buf), 0U, &rep), HI1620_PCCT_OK);
        ASSERT_TRUE(rep.signature_matched);
        ASSERT_FALSE(rep.status_complete_set);
        ASSERT_UINT_EQ(rep.lowest_nonlinear_fixes, 0U);
        ASSERT_UINT_EQ(rep.guaranteed_perf_fixes, 1U);
        ASSERT_TRUE(rep.modified);
        ASSERT_UINT_EQ(get_le32(buf + s0 + 0x10U), 2000000U);
        ASSERT_UINT_EQ(get_le32(buf + s1 + 0x10U), 2400000U);

        /* Second call is idempotent. */
        ASSERT_EQ(hi1620_pcct_patch_shmem(buf, sizeof(buf), 0U, &rep), HI1620_PCCT_OK);
        ASSERT_FALSE(rep.modified);
        ASSERT_UINT_EQ(rep.guaranteed_perf_fixes, 0U);
    }

    /* Mid-slot boundary: shmem_len == 0x18 (header + +0x00..+0x0F fits, +0x10..+0x14 does not). */
    {
        uint8_t tiny_slot[0x18U];
        memset(tiny_slot, 0, sizeof(tiny_slot));
        put_le32(tiny_slot + 0x00U, 0x50434300U);
        put_le16(tiny_slot + 0x06U, 0x0000U);
        put_le32(tiny_slot + 0x08U + 0x00U, 2600000U);
        put_le32(tiny_slot + 0x08U + 0x04U, 2600000U);
        put_le32(tiny_slot + 0x08U + 0x08U, 100000U);
        put_le32(tiny_slot + 0x08U + 0x0CU, 200000U);

        hi1620_pcct_shmem_report_t rep;
        ASSERT_EQ(hi1620_pcct_patch_shmem(tiny_slot, sizeof(tiny_slot), 0U, &rep), HI1620_PCCT_OK);
        ASSERT_TRUE(rep.signature_matched);
        ASSERT_TRUE(rep.status_complete_set);
        ASSERT_UINT_EQ(rep.lowest_nonlinear_fixes, 1U);
        ASSERT_UINT_EQ(rep.guaranteed_perf_fixes, 0U);
        ASSERT_TRUE(rep.modified);
        ASSERT_UINT_EQ(get_le16(tiny_slot + 0x06U), 0x0001U);
        ASSERT_UINT_EQ(get_le32(tiny_slot + 0x08U + 0x08U), 200000U);
    }
}

/* --- 3. Pure-C MADT & SSDT _PSD Tests --- */

static size_t build_synthetic_madt(
    uint8_t *buf,
    size_t cap,
    size_t enabled_giccs,
    size_t disabled_giccs
) {
    const size_t gicc_len = 80U;
    const size_t gicd_len = 24U;
    const size_t total = HI1620_MADT_HEADER_SIZE + gicd_len +
                         (enabled_giccs + disabled_giccs) * gicc_len;
    ASSERT_TRUE(total <= cap);
    memset(buf, 0, total);

    EFI_ACPI_SDT_HEADER hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.Signature = EFI_ACPI_SIG_APIC;
    hdr.Length = (uint32_t)total;
    hdr.Revision = 4U;
    memcpy(buf, &hdr, sizeof(hdr));

    size_t off = HI1620_MADT_HEADER_SIZE;
    buf[off] = 0x0CU;
    buf[off + 1U] = (uint8_t)gicd_len;
    off += gicd_len;

    for (size_t i = 0; i < enabled_giccs; i++) {
        buf[off] = HI1620_MADT_TYPE_GICC;
        buf[off + 1U] = (uint8_t)gicc_len;
        put_le32(buf + off + HI1620_MADT_GICC_FLAGS_OFF, 0x00000001U);
        off += gicc_len;
    }
    for (size_t i = 0; i < disabled_giccs; i++) {
        buf[off] = HI1620_MADT_TYPE_GICC;
        buf[off + 1U] = (uint8_t)gicc_len;
        put_le32(buf + off + HI1620_MADT_GICC_FLAGS_OFF, 0x00000000U);
        off += gicc_len;
    }

    buf[9] = (uint8_t)(0U - hi1620_pcct_checksum_sum(buf, total));
    return total;
}

static void test_madt_count_enabled_cpus(void) {
    uint8_t madt[2048];
    uint32_t count = 99U;

    ASSERT_EQ(hi1620_madt_count_enabled_cpus(NULL, 100U, &count), HI1620_PCCT_ERR_INVALID_ARG);
    ASSERT_EQ(hi1620_madt_count_enabled_cpus(madt, 100U, NULL), HI1620_PCCT_ERR_INVALID_ARG);
    ASSERT_EQ(hi1620_madt_count_enabled_cpus(madt, 40U, &count), HI1620_PCCT_ERR_BAD_LENGTH);

    size_t len = build_synthetic_madt(madt, sizeof(madt), 8U, 4U);
    ASSERT_EQ(hi1620_madt_count_enabled_cpus(madt, len, &count), HI1620_PCCT_OK);
    ASSERT_UINT_EQ(count, 8U);

    madt[0] = 'X';
    ASSERT_EQ(hi1620_madt_count_enabled_cpus(madt, len, &count), HI1620_PCCT_ERR_BAD_SIGNATURE);
    ASSERT_UINT_EQ(count, 0U);
    madt[0] = 'A';

    put_le32(madt + 4U, (uint32_t)(len + 8U));
    ASSERT_EQ(hi1620_madt_count_enabled_cpus(madt, len, &count), HI1620_PCCT_ERR_BAD_LENGTH);
    put_le32(madt + 4U, (uint32_t)len);

    madt[HI1620_MADT_HEADER_SIZE + 1U] = 0U;
    ASSERT_EQ(hi1620_madt_count_enabled_cpus(madt, len, &count),
              HI1620_PCCT_ERR_MALFORMED_SUBTABLE);

    size_t short_len = HI1620_MADT_HEADER_SIZE + 12U;
    memset(madt, 0, short_len);
    put_le32(madt + 0U, EFI_ACPI_SIG_APIC);
    put_le32(madt + 4U, (uint32_t)short_len);
    madt[HI1620_MADT_HEADER_SIZE] = HI1620_MADT_TYPE_GICC;
    madt[HI1620_MADT_HEADER_SIZE + 1U] = 12U;
    ASSERT_EQ(hi1620_madt_count_enabled_cpus(madt, short_len, &count),
              HI1620_PCCT_ERR_MALFORMED_SUBTABLE);

    size_t trail_len = HI1620_MADT_HEADER_SIZE + 1U;
    put_le32(madt + 4U, (uint32_t)trail_len);
    ASSERT_EQ(hi1620_madt_count_enabled_cpus(madt, trail_len, &count),
              HI1620_PCCT_ERR_MALFORMED_SUBTABLE);
}

static size_t append_psd_1b(uint8_t *dst, uint8_t dom_op, uint8_t coord, uint8_t num_procs) {
    static const uint8_t pfx[14] = {
        0x08U, 0x5FU, 0x50U, 0x53U, 0x44U,
        0x12U, 0x0DU, 0x01U,
        0x12U, 0x0AU, 0x05U,
        0x0AU, 0x05U, 0x00U,
    };
    memcpy(dst, pfx, sizeof(pfx));
    dst[14] = dom_op;
    dst[15] = 0x0AU;
    dst[16] = coord;
    dst[17] = 0x0AU;
    dst[18] = num_procs;
    return 19U;
}

static size_t append_psd_2b(uint8_t *dst, uint8_t dom_val, uint8_t coord, uint8_t num_procs) {
    static const uint8_t pfx[15] = {
        0x08U, 0x5FU, 0x50U, 0x53U, 0x44U,
        0x12U, 0x0EU, 0x01U,
        0x12U, 0x0BU, 0x05U,
        0x0AU, 0x05U, 0x00U,
        0x0AU,
    };
    memcpy(dst, pfx, sizeof(pfx));
    dst[15] = dom_val;
    dst[16] = 0x0AU;
    dst[17] = coord;
    dst[18] = 0x0AU;
    dst[19] = num_procs;
    return 20U;
}

static void finalize_ssdt_hdr(uint8_t *ssdt, size_t total_len) {
    EFI_ACPI_SDT_HEADER hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.Signature = EFI_ACPI_SIG_SSDT;
    hdr.Length = (uint32_t)total_len;
    hdr.Revision = 2U;
    memcpy(ssdt, &hdr, sizeof(hdr));
    ssdt[9] = 0U;
    ssdt[9] = (uint8_t)(0U - hi1620_pcct_checksum_sum(ssdt, total_len));
}

static void test_ssdt_patch_psd_num_procs(void) {
    {
        uint8_t dummy[64];
        memset(dummy, 0, sizeof(dummy));
        size_t cnt = 99U;
        ASSERT_EQ(hi1620_ssdt_patch_psd_num_procs(NULL, 64U, 8U, &cnt),
                  HI1620_PCCT_ERR_INVALID_ARG);
        ASSERT_EQ(hi1620_ssdt_patch_psd_num_procs(dummy, 64U, 0U, &cnt),
                  HI1620_PCCT_ERR_INVALID_ARG);
        ASSERT_EQ(hi1620_ssdt_patch_psd_num_procs(dummy, 64U, 256U, &cnt),
                  HI1620_PCCT_ERR_INVALID_ARG);
        ASSERT_EQ(hi1620_ssdt_patch_psd_num_procs(dummy, 20U, 8U, &cnt),
                  HI1620_PCCT_ERR_BAD_LENGTH);
        put_le32(dummy + 0U, EFI_ACPI_SIG_DSDT);
        put_le32(dummy + 4U, 64U);
        ASSERT_EQ(hi1620_ssdt_patch_psd_num_procs(dummy, 64U, 8U, &cnt),
                  HI1620_PCCT_ERR_BAD_SIGNATURE);
    }

    {
        uint8_t ssdt[512];
        memset(ssdt, 0xA3, sizeof(ssdt));
        size_t pos = sizeof(EFI_ACPI_SDT_HEADER);

        size_t off_d0 = pos; pos += append_psd_1b(ssdt + pos, 0x00U, 0xFDU, 0x18U);
        size_t off_d1 = pos; pos += append_psd_1b(ssdt + pos, 0x01U, 0xFCU, 0x18U);
        size_t off_d2 = pos; pos += append_psd_2b(ssdt + pos, 0x02U, 0xFEU, 0x18U);
        size_t off_d3 = pos; pos += append_psd_2b(ssdt + pos, 0x03U, 0xFDU, 0x18U);
        size_t off_d4 = pos; pos += append_psd_2b(ssdt + pos, 0x04U, 0xFDU, 0x18U);
        size_t off_d5 = pos; pos += append_psd_2b(ssdt + pos, 0x05U, 0xFDU, 0x18U);

        size_t fp1 = pos;
        pos += append_psd_1b(ssdt + pos, 0x00U, 0xFDU, 0x18U);
        ssdt[fp1 + 6U] = 0x0FU;

        size_t fp2 = pos;
        pos += append_psd_2b(ssdt + pos, 0x02U, 0xFDU, 0x18U);
        ssdt[fp2 + 9U] = 0x0CU;

        size_t fp3 = pos;
        pos += append_psd_1b(ssdt + pos, 0x00U, 0xFBU, 0x18U);

        size_t fp4 = pos;
        pos += append_psd_1b(ssdt + pos, 0x02U, 0xFDU, 0x18U);

        finalize_ssdt_hdr(ssdt, pos);
        ASSERT_UINT_EQ(hi1620_pcct_checksum_sum(ssdt, pos), 0U);

        uint8_t server_copy[512];
        memcpy(server_copy, ssdt, pos);
        size_t srv_cnt = 99U;
        ASSERT_EQ(hi1620_ssdt_patch_psd_num_procs(server_copy, pos, 24U, &srv_cnt), HI1620_PCCT_OK);
        ASSERT_UINT_EQ(srv_cnt, 0U);
        ASSERT_MEM_EQ(server_copy, ssdt, pos);
        ASSERT_EQ(hi1620_ssdt_patch_psd_num_procs(server_copy, pos, 48U, &srv_cnt), HI1620_PCCT_OK);
        ASSERT_UINT_EQ(srv_cnt, 0U);
        ASSERT_MEM_EQ(server_copy, ssdt, pos);

        size_t patched = 0U;
        ASSERT_EQ(hi1620_ssdt_patch_psd_num_procs(ssdt, pos, 8U, &patched), HI1620_PCCT_OK);
        ASSERT_UINT_EQ(patched, 6U);
        ASSERT_UINT_EQ(hi1620_pcct_checksum_sum(ssdt, pos), 0U);

        ASSERT_UINT_EQ(ssdt[off_d0 + 18U], 8U);
        ASSERT_UINT_EQ(ssdt[off_d1 + 18U], 8U);
        ASSERT_UINT_EQ(ssdt[off_d2 + 19U], 8U);
        ASSERT_UINT_EQ(ssdt[off_d3 + 19U], 8U);
        ASSERT_UINT_EQ(ssdt[off_d4 + 19U], 8U);
        ASSERT_UINT_EQ(ssdt[off_d5 + 19U], 8U);

        ASSERT_UINT_EQ(ssdt[fp1 + 18U], 0x18U);
        ASSERT_UINT_EQ(ssdt[fp2 + 19U], 0x18U);
        ASSERT_UINT_EQ(ssdt[fp3 + 18U], 0x18U);
        ASSERT_UINT_EQ(ssdt[fp4 + 18U], 0x18U);

        uint8_t after_first[512];
        memcpy(after_first, ssdt, pos);
        ASSERT_EQ(hi1620_ssdt_patch_psd_num_procs(ssdt, pos, 8U, &patched), HI1620_PCCT_OK);
        ASSERT_UINT_EQ(patched, 0U);
        ASSERT_MEM_EQ(ssdt, after_first, pos);
    }
}

/* --- 4. Pure-C Memory Re-Type State Machine Tests --- */

typedef enum {
    EV_QUERY = 1,
    EV_ALLOC_BUF,
    EV_READ_PHYS,
    EV_RAISE_TPL,
    EV_FREE_PAGES,
    EV_ALLOC_PAGES,
    EV_WRITE_PHYS,
    EV_RESTORE_TPL,
    EV_FREE_BUF,
    EV_GCD_GET_DESC,
    EV_GCD_SET_CAPS,
    EV_GCD_SET_ATTRS,
} sim_event_t;

typedef struct {
    uint64_t phys_base;
    size_t   phys_len;
    uint8_t *phys_buf;

    hi1620_pcct_status_t query_status;
    uint32_t             mem_type;
    uint64_t             mem_attr;

    bool         fail_alloc_buf;
    bool         fail_free_pages;
    efi_status_t free_pages_err;
    bool         fail_alloc_rtdata;
    bool         fail_alloc_rollback;
    bool         wrong_alloc_addr;
    uint64_t     wrong_addr_value;
    bool         poison_on_free;

    bool         enable_gcd_get_desc;
    bool         enable_gcd_set_caps;
    bool         enable_gcd_set_attrs;
    bool         enforce_gcd_caps;
    uint64_t     gcd_caps;
    uint64_t     gcd_attrs;
    bool         fail_gcd_set_caps;
    bool         fail_gcd_set_attrs;
    bool         gcd_called_at_callback;
    size_t       gcd_get_desc_calls;
    size_t       gcd_set_caps_calls;
    size_t       gcd_set_attr_calls;
    uint64_t     last_gcd_caps;
    uint64_t     last_gcd_attrs;

    efi_tpl_t    cur_tpl;
    bool         free_called_at_notify;
    bool         alloc_called_at_notify;

    size_t       alloc_buf_calls;
    size_t       live_bufs;
    size_t       free_calls;
    size_t       wrong_addr_freed_calls;
    size_t       alloc_calls;
    efi_memory_type_t last_alloc_type;

    sim_event_t  events[64];
    size_t       event_count;
} sim_mem_t;

static void sim_push_event(sim_mem_t *s, sim_event_t ev) {
    if (s->event_count < 64U) {
        s->events[s->event_count++] = ev;
    }
}

static void *sim_alloc_buf(void *ctx, size_t size) {
    sim_mem_t *s = (sim_mem_t *)ctx;
    sim_push_event(s, EV_ALLOC_BUF);
    s->alloc_buf_calls++;
    if (s->fail_alloc_buf) {
        return NULL;
    }
    void *p = malloc(size);
    if (p != NULL) {
        s->live_bufs++;
    }
    return p;
}

static void sim_free_buf(void *ctx, void *buf) {
    sim_mem_t *s = (sim_mem_t *)ctx;
    sim_push_event(s, EV_FREE_BUF);
    ASSERT_TRUE(s->live_bufs > 0U);
    s->live_bufs--;
    free(buf);
}

static void sim_read_phys(void *ctx, uint64_t phys_addr, void *dst, size_t len) {
    sim_mem_t *s = (sim_mem_t *)ctx;
    sim_push_event(s, EV_READ_PHYS);
    ASSERT_UINT_EQ(phys_addr, s->phys_base);
    ASSERT_UINT_EQ(len, s->phys_len);
    memcpy(dst, s->phys_buf, len);
}

static void sim_write_phys(void *ctx, uint64_t phys_addr, const void *src, size_t len) {
    sim_mem_t *s = (sim_mem_t *)ctx;
    sim_push_event(s, EV_WRITE_PHYS);
    ASSERT_UINT_EQ(phys_addr, s->phys_base);
    ASSERT_UINT_EQ(len, s->phys_len);
    memcpy(s->phys_buf, src, len);
}

static efi_status_t sim_free_pages(void *ctx, uint64_t base, uint64_t num_pages) {
    sim_mem_t *s = (sim_mem_t *)ctx;
    sim_push_event(s, EV_FREE_PAGES);
    s->free_calls++;
    s->free_called_at_notify = (s->cur_tpl == TPL_NOTIFY);
    ASSERT_UINT_EQ(num_pages, s->phys_len >> EFI_PAGE_SHIFT);

    if (s->wrong_alloc_addr && base == s->wrong_addr_value) {
        s->wrong_addr_freed_calls++;
        return EFI_SUCCESS;
    }

    ASSERT_UINT_EQ(base, s->phys_base);
    if (s->fail_free_pages) {
        return s->free_pages_err != EFI_SUCCESS ? s->free_pages_err : EFI_NOT_FOUND;
    }
    s->mem_type = (uint32_t)EfiConventionalMemory;
    if (s->poison_on_free) {
        memset(s->phys_buf, 0xDD, s->phys_len);
    }
    return EFI_SUCCESS;
}

static efi_status_t sim_alloc_pages(
    void *ctx,
    efi_allocate_type_t alloc_type,
    efi_memory_type_t mem_type,
    uint64_t num_pages,
    uint64_t *inout_addr
) {
    sim_mem_t *s = (sim_mem_t *)ctx;
    sim_push_event(s, EV_ALLOC_PAGES);
    s->alloc_calls++;
    s->last_alloc_type = mem_type;
    s->alloc_called_at_notify = (s->cur_tpl == TPL_NOTIFY);

    ASSERT_EQ(alloc_type, AllocateAddress);
    ASSERT_UINT_EQ(num_pages, s->phys_len >> EFI_PAGE_SHIFT);
    ASSERT_UINT_EQ(*inout_addr, s->phys_base);

    if (mem_type == EfiRuntimeServicesData && s->wrong_alloc_addr) {
        *inout_addr = s->wrong_addr_value;
        return EFI_SUCCESS;
    }
    if (mem_type == EfiRuntimeServicesData && s->fail_alloc_rtdata) {
        return EFI_OUT_OF_RESOURCES;
    }
    if (mem_type != EfiRuntimeServicesData && s->fail_alloc_rollback) {
        return EFI_OUT_OF_RESOURCES;
    }

    s->mem_type = (uint32_t)mem_type;
    return EFI_SUCCESS;
}

static hi1620_pcct_status_t sim_query_mem_type(
    void *ctx,
    uint64_t base,
    uint64_t len,
    uint32_t *out_mem_type,
    uint64_t *out_attr
) {
    sim_mem_t *s = (sim_mem_t *)ctx;
    sim_push_event(s, EV_QUERY);
    ASSERT_UINT_EQ(base, s->phys_base);
    ASSERT_UINT_EQ(len, s->phys_len);
    if (s->query_status != HI1620_PCCT_OK) {
        return s->query_status;
    }
    if (out_mem_type != NULL) {
        *out_mem_type = s->mem_type;
    }
    if (out_attr != NULL) {
        *out_attr = s->mem_attr;
    }
    return HI1620_PCCT_OK;
}

static efi_tpl_t sim_raise_tpl(void *ctx, efi_tpl_t new_tpl) {
    sim_mem_t *s = (sim_mem_t *)ctx;
    sim_push_event(s, EV_RAISE_TPL);
    efi_tpl_t prev = s->cur_tpl;
    s->cur_tpl = new_tpl;
    return prev;
}

static void sim_restore_tpl(void *ctx, efi_tpl_t old_tpl) {
    sim_mem_t *s = (sim_mem_t *)ctx;
    sim_push_event(s, EV_RESTORE_TPL);
    s->cur_tpl = old_tpl;
}

static efi_status_t sim_gcd_get_desc(
    void *ctx,
    uint64_t base,
    EFI_GCD_MEMORY_SPACE_DESCRIPTOR *out_desc
) {
    sim_mem_t *s = (sim_mem_t *)ctx;
    sim_push_event(s, EV_GCD_GET_DESC);
    s->gcd_get_desc_calls++;
    s->gcd_called_at_callback = (s->cur_tpl == TPL_CALLBACK);
    ASSERT_UINT_EQ(base, s->phys_base);
    ASSERT_NOT_NULL(out_desc);
    memset(out_desc, 0, sizeof(*out_desc));
    out_desc->BaseAddress = s->phys_base;
    out_desc->Length = s->phys_len;
    out_desc->Capabilities = s->gcd_caps;
    out_desc->Attributes = s->gcd_attrs;
    out_desc->GcdMemoryType = EfiGcdMemoryTypeSystemMemory;
    return EFI_SUCCESS;
}

static efi_status_t sim_gcd_set_caps(void *ctx, uint64_t base, uint64_t len, uint64_t caps) {
    sim_mem_t *s = (sim_mem_t *)ctx;
    sim_push_event(s, EV_GCD_SET_CAPS);
    s->gcd_set_caps_calls++;
    s->last_gcd_caps = caps;
    s->gcd_called_at_callback = (s->cur_tpl == TPL_CALLBACK);
    ASSERT_UINT_EQ(base, s->phys_base);
    ASSERT_UINT_EQ(len, s->phys_len);
    if (s->fail_gcd_set_caps) {
        return EFI_UNSUPPORTED;
    }
    /* Match real EDK2 DxeCore: new Capabilities must remain a superset of active Attributes. */
    if (s->enforce_gcd_caps && (caps & s->gcd_attrs) != s->gcd_attrs) {
        return EFI_UNSUPPORTED;
    }
    s->gcd_caps = caps;
    return EFI_SUCCESS;
}

static efi_status_t sim_gcd_set_attrs(void *ctx, uint64_t base, uint64_t len, uint64_t attrs) {
    sim_mem_t *s = (sim_mem_t *)ctx;
    sim_push_event(s, EV_GCD_SET_ATTRS);
    s->gcd_set_attr_calls++;
    s->last_gcd_attrs = attrs;
    s->gcd_called_at_callback = (s->cur_tpl == TPL_CALLBACK);
    ASSERT_UINT_EQ(base, s->phys_base);
    ASSERT_UINT_EQ(len, s->phys_len);
    if (s->fail_gcd_set_attrs) {
        return EFI_UNSUPPORTED;
    }
    if (s->enforce_gcd_caps && (s->gcd_caps & attrs) != attrs) {
        return EFI_UNSUPPORTED;
    }
    s->gcd_attrs = attrs;
    s->mem_attr = attrs;
    return EFI_SUCCESS;
}

static void fill_opaque_payload(uint8_t *buf, size_t len) {
    memset(buf, 0, len);
    buf[0] = 'P';
    buf[1] = 'C';
    buf[2] = 'C';
    buf[3] = '\0';
    for (size_t i = 4U; i < len; i++) {
        buf[i] = (uint8_t)((i * 73U + (i >> 8) * 19U + 5U) & 0xFFU);
    }
}

static hi1620_pcct_mem_ops_t make_sim_ops(sim_mem_t *s) {
    hi1620_pcct_mem_ops_t ops;
    memset(&ops, 0, sizeof(ops));
    ops.ctx = s;
    ops.alloc_buf = sim_alloc_buf;
    ops.free_buf = sim_free_buf;
    ops.read_phys = sim_read_phys;
    ops.write_phys = sim_write_phys;
    ops.free_pages = sim_free_pages;
    ops.alloc_pages = sim_alloc_pages;
    ops.query_mem_type = sim_query_mem_type;
    ops.raise_tpl = sim_raise_tpl;
    ops.restore_tpl = sim_restore_tpl;
    if (s->enable_gcd_get_desc) {
        ops.gcd_get_desc = sim_gcd_get_desc;
    }
    if (s->enable_gcd_set_caps) {
        ops.gcd_set_caps = sim_gcd_set_caps;
    }
    if (s->enable_gcd_set_attrs) {
        ops.gcd_set_attrs = sim_gcd_set_attrs;
    }
    return ops;
}

static void test_retype_memory_loader_to_rtdata_and_attr_upgrade(void) {
    const size_t len = 0x10000U;
    uint8_t *phys = (uint8_t *)malloc(len);
    uint8_t *expected = (uint8_t *)malloc(len);
    ASSERT_NOT_NULL(phys);
    ASSERT_NOT_NULL(expected);
    fill_real_hi1620_pcc_shmem(phys, len, 0U);
    memcpy(expected, phys, len);

    /*
     * Case 1: Exact real D920S10 state (EfiLoaderData, Capabilities = UC|RUNTIME
     * without WC, GCD Attributes = 0, live ARM64 PTE still Normal WB).
     * Must UNCONDITIONALLY call gcd_get_desc -> gcd_set_caps(UC|WC|RUNTIME) ->
     * gcd_set_attrs(WC|RUNTIME) at TPL_CALLBACK BEFORE write_phys()!
     */
    {
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiLoaderData;
        sim.mem_attr = (uint64_t)EFI_MEMORY_UC | (uint64_t)EFI_MEMORY_RUNTIME;
        sim.gcd_caps = (uint64_t)EFI_MEMORY_UC | (uint64_t)EFI_MEMORY_RUNTIME;
        sim.gcd_attrs = 0ULL;
        sim.enforce_gcd_caps = true;
        sim.poison_on_free = true;
        sim.enable_gcd_get_desc = true;
        sim.enable_gcd_set_caps = true;
        sim.enable_gcd_set_attrs = true;
        sim.cur_tpl = TPL_APPLICATION;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        hi1620_pcct_retype_report_t rep;

        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, &rep), HI1620_PCCT_OK);
        ASSERT_TRUE(rep.retyped);
        ASSERT_TRUE(rep.attrs_applied);
        ASSERT_FALSE(rep.already_safe);
        ASSERT_UINT_EQ(rep.target_mem_type, (uint32_t)EfiRuntimeServicesData);
        ASSERT_TRUE(rep.original_mem_type_known);
        ASSERT_UINT_EQ(rep.original_mem_type, (uint32_t)EfiLoaderData);
        ASSERT_UINT_EQ(rep.original_mem_attr, (uint64_t)EFI_MEMORY_UC | (uint64_t)EFI_MEMORY_RUNTIME);
        ASSERT_UINT_EQ(rep.num_pages, 16ULL);
        ASSERT_UINT_EQ(rep.efi_status, EFI_SUCCESS);
        ASSERT_FALSE(rep.rollback_attempted);

        ASSERT_UINT_EQ(sim.mem_type, (uint32_t)EfiRuntimeServicesData);
        ASSERT_UINT_EQ(sim.gcd_caps, HI1620_PCCT_RT_WC_CAPS);
        ASSERT_UINT_EQ(sim.last_gcd_caps, HI1620_PCCT_RT_WC_CAPS);
        ASSERT_UINT_EQ(sim.gcd_attrs, HI1620_PCCT_RT_WC_ATTRS);
        ASSERT_UINT_EQ(sim.mem_attr, HI1620_PCCT_RT_WC_ATTRS);
        ASSERT_UINT_EQ(sim.last_gcd_attrs, HI1620_PCCT_RT_WC_ATTRS);
        ASSERT_TRUE(sim.free_called_at_notify);
        ASSERT_TRUE(sim.alloc_called_at_notify);
        ASSERT_UINT_EQ(sim.gcd_get_desc_calls, 1U);
        ASSERT_UINT_EQ(sim.gcd_set_caps_calls, 1U);
        ASSERT_UINT_EQ(sim.gcd_set_attr_calls, 1U);
        ASSERT_TRUE(sim.gcd_called_at_callback);
        ASSERT_UINT_EQ(sim.cur_tpl, TPL_APPLICATION);
        ASSERT_UINT_EQ(sim.live_bufs, 0U);

        /* Exact ordering: FreePages/AllocPages(NOTIFY) -> gcd_get_desc -> gcd_set_caps -> gcd_set_attrs(CALLBACK) -> write_phys! */
        ASSERT_UINT_EQ(sim.event_count, 14U);
        ASSERT_EQ(sim.events[0], EV_QUERY);
        ASSERT_EQ(sim.events[1], EV_ALLOC_BUF);
        ASSERT_EQ(sim.events[2], EV_READ_PHYS);
        ASSERT_EQ(sim.events[3], EV_RAISE_TPL);     /* TPL_NOTIFY */
        ASSERT_EQ(sim.events[4], EV_FREE_PAGES);
        ASSERT_EQ(sim.events[5], EV_ALLOC_PAGES);
        ASSERT_EQ(sim.events[6], EV_RESTORE_TPL);
        ASSERT_EQ(sim.events[7], EV_RAISE_TPL);     /* TPL_CALLBACK */
        ASSERT_EQ(sim.events[8], EV_GCD_GET_DESC);
        ASSERT_EQ(sim.events[9], EV_GCD_SET_CAPS);
        ASSERT_EQ(sim.events[10], EV_GCD_SET_ATTRS);
        ASSERT_EQ(sim.events[11], EV_RESTORE_TPL);
        ASSERT_EQ(sim.events[12], EV_WRITE_PHYS);   /* uncached Normal NC write straight to DRAM! */
        ASSERT_EQ(sim.events[13], EV_FREE_BUF);

        ASSERT_MEM_EQ(phys, expected, len);
    }

    /*
     * Case 2: Omitting WC from Capabilities WITHOUT gcd_set_caps -> gcd_set_attrs(WC|RUNTIME)
     * fails with EFI_UNSUPPORTED, returns HI1620_PCCT_ERR_SET_ATTRS (not swallowed!), AND
     * backup payload is STILL restored before returning error.
     */
    {
        memcpy(phys, expected, len);
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiLoaderData;
        sim.mem_attr = (uint64_t)EFI_MEMORY_UC | (uint64_t)EFI_MEMORY_RUNTIME;
        sim.gcd_caps = (uint64_t)EFI_MEMORY_UC | (uint64_t)EFI_MEMORY_RUNTIME;
        sim.gcd_attrs = 0ULL;
        sim.enforce_gcd_caps = true;
        sim.poison_on_free = true;
        sim.enable_gcd_set_caps = false;
        sim.enable_gcd_set_attrs = true;
        sim.cur_tpl = TPL_APPLICATION;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        hi1620_pcct_retype_report_t rep;

        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, &rep),
                  HI1620_PCCT_ERR_SET_ATTRS);
        ASSERT_FALSE(rep.retyped);
        ASSERT_FALSE(rep.attrs_applied);
        ASSERT_UINT_EQ(rep.efi_status, EFI_UNSUPPORTED);
        ASSERT_UINT_EQ(sim.gcd_set_caps_calls, 0U);
        ASSERT_UINT_EQ(sim.gcd_set_attr_calls, 1U);
        ASSERT_UINT_EQ(sim.live_bufs, 0U);
        ASSERT_MEM_EQ(phys, expected, len);
    }

    /*
     * Case 3: EfiLoaderData with active GCD Attributes = EFI_MEMORY_WB and
     * Capabilities = EFI_MEMORY_WB | EFI_MEMORY_RUNTIME (lacking WC).
     * Must widen Capabilities to preserve WB -> SetAttributes(WC|RUNTIME) ->
     * narrow Capabilities back to UC|WC|RUNTIME (stripping WB)!
     */
    {
        memcpy(phys, expected, len);
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiLoaderData;
        sim.mem_attr = EFI_MEMORY_WB;
        sim.gcd_caps = (uint64_t)EFI_MEMORY_WB | (uint64_t)EFI_MEMORY_RUNTIME;
        sim.gcd_attrs = EFI_MEMORY_WB;
        sim.enforce_gcd_caps = true;
        sim.poison_on_free = true;
        sim.enable_gcd_get_desc = true;
        sim.enable_gcd_set_caps = true;
        sim.enable_gcd_set_attrs = true;
        sim.cur_tpl = TPL_APPLICATION;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        hi1620_pcct_retype_report_t rep;

        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, &rep), HI1620_PCCT_OK);
        ASSERT_TRUE(rep.retyped);
        ASSERT_TRUE(rep.attrs_applied);
        ASSERT_UINT_EQ(rep.target_mem_type, (uint32_t)EfiRuntimeServicesData);
        ASSERT_UINT_EQ(sim.mem_type, (uint32_t)EfiRuntimeServicesData);
        ASSERT_UINT_EQ(sim.gcd_caps, HI1620_PCCT_RT_WC_CAPS);
        ASSERT_UINT_EQ(sim.gcd_attrs, HI1620_PCCT_RT_WC_ATTRS);
        ASSERT_UINT_EQ(sim.mem_attr, HI1620_PCCT_RT_WC_ATTRS);
        ASSERT_UINT_EQ(sim.gcd_get_desc_calls, 1U);
        ASSERT_UINT_EQ(sim.gcd_set_caps_calls, 2U); /* widen + narrow */
        ASSERT_UINT_EQ(sim.gcd_set_attr_calls, 1U);
        ASSERT_TRUE(sim.gcd_called_at_callback);
        ASSERT_UINT_EQ(sim.cur_tpl, TPL_APPLICATION);
        ASSERT_UINT_EQ(sim.live_bufs, 0U);
        ASSERT_MEM_EQ(phys, expected, len);
    }

    free(expected);
    free(phys);
}

static void test_retype_memory_safe_types_rtdata_and_conventional(void) {
    const size_t len = 0x10000U;
    uint8_t *phys = (uint8_t *)malloc(len);
    uint8_t *expected = (uint8_t *)malloc(len);
    ASSERT_NOT_NULL(phys);
    ASSERT_NOT_NULL(expected);
    fill_opaque_payload(phys, len);
    memcpy(expected, phys, len);

    /* Case 1: Already EfiRuntimeServicesData with WC|RUNTIME -> already_safe AND unconditionally refreshes PTE! */
    {
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiRuntimeServicesData;
        sim.mem_attr = HI1620_PCCT_RT_WC_ATTRS;
        sim.enable_gcd_set_caps = true;
        sim.enable_gcd_set_attrs = true;
        sim.cur_tpl = TPL_APPLICATION;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        hi1620_pcct_retype_report_t rep;
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, &rep), HI1620_PCCT_OK);
        ASSERT_TRUE(rep.already_safe);
        ASSERT_TRUE(rep.attrs_applied);
        ASSERT_FALSE(rep.retyped);
        ASSERT_UINT_EQ(rep.target_mem_type, (uint32_t)EfiRuntimeServicesData);
        ASSERT_UINT_EQ(sim.alloc_buf_calls, 0U);
        ASSERT_UINT_EQ(sim.free_calls, 0U);
        ASSERT_UINT_EQ(sim.alloc_calls, 0U);
        ASSERT_UINT_EQ(sim.gcd_set_caps_calls, 1U);
        ASSERT_UINT_EQ(sim.gcd_set_attr_calls, 1U);
        ASSERT_TRUE(sim.gcd_called_at_callback);
        ASSERT_UINT_EQ(sim.cur_tpl, TPL_APPLICATION);
    }

    /* Case 2: EfiRuntimeServicesData missing WC|RUNTIME -> upgrades via gcd_set_caps + gcd_set_attrs without FreePages. */
    {
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiRuntimeServicesData;
        sim.mem_attr = EFI_MEMORY_WB | EFI_MEMORY_RUNTIME;
        sim.gcd_caps = EFI_MEMORY_WB | EFI_MEMORY_RUNTIME;
        sim.gcd_attrs = EFI_MEMORY_WB | EFI_MEMORY_RUNTIME;
        sim.enforce_gcd_caps = true;
        sim.enable_gcd_get_desc = true;
        sim.enable_gcd_set_caps = true;
        sim.enable_gcd_set_attrs = true;
        sim.cur_tpl = TPL_APPLICATION;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        hi1620_pcct_retype_report_t rep;
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, &rep), HI1620_PCCT_OK);
        ASSERT_TRUE(rep.retyped);
        ASSERT_TRUE(rep.attrs_applied);
        ASSERT_FALSE(rep.already_safe);
        ASSERT_UINT_EQ(sim.free_calls, 0U);
        ASSERT_UINT_EQ(sim.alloc_calls, 0U);
        ASSERT_UINT_EQ(sim.gcd_set_caps_calls, 2U); /* widen WB + narrow to UC|WC|RUNTIME */
        ASSERT_UINT_EQ(sim.gcd_set_attr_calls, 1U);
        ASSERT_TRUE(sim.gcd_called_at_callback);
        ASSERT_UINT_EQ(sim.gcd_caps, HI1620_PCCT_RT_WC_CAPS);
        ASSERT_UINT_EQ(sim.mem_attr, HI1620_PCCT_RT_WC_ATTRS);
        ASSERT_UINT_EQ(sim.cur_tpl, TPL_APPLICATION);
    }

    /* Case 3: EfiRuntimeServicesData / EfiMemoryMappedIO missing clean WC|RUNTIME -> refused (never freed!). */
    {
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiRuntimeServicesData;
        sim.mem_attr = EFI_MEMORY_WB;
        sim.enable_gcd_set_attrs = false;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, NULL),
                  HI1620_PCCT_ERR_UNSUPPORTED_MEM_TYPE);
        ASSERT_UINT_EQ(sim.free_calls, 0U);
        ASSERT_UINT_EQ(sim.alloc_calls, 0U);

        /* Conflicting WB bit alongside WC|RUNTIME without gcd_set_attrs -> also refused. */
        sim.mem_attr = HI1620_PCCT_RT_WC_ATTRS | EFI_MEMORY_WB;
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, NULL),
                  HI1620_PCCT_ERR_UNSUPPORTED_MEM_TYPE);

        /* EfiMemoryMappedIO with UC|RUNTIME (Device-nGnRnE, no WC) without gcd_set_attrs -> refused. */
        sim.mem_type = (uint32_t)EfiMemoryMappedIO;
        sim.mem_attr = (uint64_t)EFI_MEMORY_UC | (uint64_t)EFI_MEMORY_RUNTIME;
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, NULL),
                  HI1620_PCCT_ERR_UNSUPPORTED_MEM_TYPE);

        /* EfiMemoryMappedIO when gcd_set_attrs fails -> returns HI1620_PCCT_ERR_SET_ATTRS. */
        sim.enable_gcd_set_attrs = true;
        sim.fail_gcd_set_attrs = true;
        ops = make_sim_ops(&sim);
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, NULL),
                  HI1620_PCCT_ERR_SET_ATTRS);
    }

    /* Case 4: Already EfiMemoryMappedIO (WC|RUNTIME), EfiReservedMemoryType, EfiACPIMemoryNVS -> already_safe. */
    {
        const uint32_t safe_types[3] = {
            (uint32_t)EfiMemoryMappedIO,
            (uint32_t)EfiReservedMemoryType,
            (uint32_t)EfiACPIMemoryNVS,
        };
        for (size_t i = 0; i < 3U; i++) {
            sim_mem_t sim;
            memset(&sim, 0, sizeof(sim));
            sim.phys_base = 0x44000000ULL;
            sim.phys_len = len;
            sim.phys_buf = phys;
            sim.query_status = HI1620_PCCT_OK;
            sim.mem_type = safe_types[i];
            sim.mem_attr = HI1620_PCCT_RT_WC_ATTRS;

            hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
            hi1620_pcct_retype_report_t rep;
            ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, &rep), HI1620_PCCT_OK);
            ASSERT_TRUE(rep.already_safe);
            ASSERT_FALSE(rep.retyped);
            ASSERT_UINT_EQ(rep.target_mem_type, safe_types[i]);
            ASSERT_UINT_EQ(sim.free_calls, 0U);
            ASSERT_UINT_EQ(sim.alloc_calls, 0U);
        }

        /* EfiMemoryMappedIO with gcd_set_attrs wired -> unconditionally refreshes PTE too. */
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiMemoryMappedIO;
        sim.mem_attr = HI1620_PCCT_RT_WC_ATTRS;
        sim.enable_gcd_set_attrs = true;
        sim.cur_tpl = TPL_APPLICATION;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        hi1620_pcct_retype_report_t rep;
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, &rep), HI1620_PCCT_OK);
        ASSERT_TRUE(rep.already_safe);
        ASSERT_TRUE(rep.attrs_applied);
        ASSERT_FALSE(rep.retyped);
        ASSERT_UINT_EQ(sim.gcd_set_attr_calls, 1U);
        ASSERT_TRUE(sim.gcd_called_at_callback);
        ASSERT_UINT_EQ(sim.cur_tpl, TPL_APPLICATION);
    }

    /* Case 5: EfiConventionalMemory -> directly allocates EfiRuntimeServicesData without alloc_buf/FreePages. */
    {
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiConventionalMemory;
        sim.mem_attr = EFI_MEMORY_WB;
        sim.enable_gcd_set_attrs = true;
        sim.cur_tpl = TPL_APPLICATION;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        hi1620_pcct_retype_report_t rep;
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, &rep), HI1620_PCCT_OK);
        ASSERT_TRUE(rep.retyped);
        ASSERT_TRUE(rep.attrs_applied);
        ASSERT_UINT_EQ(rep.target_mem_type, (uint32_t)EfiRuntimeServicesData);
        ASSERT_UINT_EQ(sim.alloc_buf_calls, 0U);
        ASSERT_UINT_EQ(sim.free_calls, 0U);
        ASSERT_UINT_EQ(sim.alloc_calls, 1U);
        ASSERT_TRUE(sim.alloc_called_at_notify);
        ASSERT_UINT_EQ(sim.gcd_set_attr_calls, 1U);
        ASSERT_TRUE(sim.gcd_called_at_callback);
        ASSERT_UINT_EQ(sim.mem_type, (uint32_t)EfiRuntimeServicesData);
        ASSERT_UINT_EQ(sim.mem_attr, HI1620_PCCT_RT_WC_ATTRS);
        ASSERT_UINT_EQ(sim.cur_tpl, TPL_APPLICATION);
        ASSERT_MEM_EQ(phys, expected, len);
    }

    /* Case 6: EfiRuntimeServicesCode -> ALWAYS refused (never freed). */
    {
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiRuntimeServicesCode;
        sim.mem_attr = HI1620_PCCT_RT_WC_ATTRS;
        sim.enable_gcd_set_attrs = true;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, NULL),
                  HI1620_PCCT_ERR_UNSUPPORTED_MEM_TYPE);
        ASSERT_UINT_EQ(sim.alloc_buf_calls, 0U);
        ASSERT_UINT_EQ(sim.free_calls, 0U);
        ASSERT_UINT_EQ(sim.alloc_calls, 0U);
        ASSERT_UINT_EQ(sim.gcd_set_attr_calls, 0U);
    }

    free(expected);
    free(phys);
}

static void test_retype_memory_failures_and_rollback(void) {
    const size_t len = 0x10000U;
    uint8_t *phys = (uint8_t *)malloc(len);
    uint8_t *expected = (uint8_t *)malloc(len);
    ASSERT_NOT_NULL(phys);
    ASSERT_NOT_NULL(expected);
    fill_opaque_payload(phys, len);
    memcpy(expected, phys, len);

    ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, NULL, NULL),
              HI1620_PCCT_ERR_INVALID_ARG);
    {
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);

        hi1620_pcct_mem_ops_t no_query = ops;
        no_query.query_mem_type = NULL;
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &no_query, NULL),
                  HI1620_PCCT_ERR_INVALID_ARG);

        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000001ULL, len, &ops, NULL),
                  HI1620_PCCT_ERR_BAD_SUBSPACE_RANGE);
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, 0ULL, &ops, NULL),
                  HI1620_PCCT_ERR_BAD_SUBSPACE_RANGE);
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, 32ULL * 1024ULL * 1024ULL, &ops, NULL),
                  HI1620_PCCT_ERR_BAD_SUBSPACE_RANGE);
    }

    /* Backup buffer allocation failure. */
    {
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiLoaderData;
        sim.fail_alloc_buf = true;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, NULL),
                  HI1620_PCCT_ERR_NO_MEMORY);
        ASSERT_UINT_EQ(sim.free_calls, 0U);
        ASSERT_UINT_EQ(sim.alloc_calls, 0U);
    }

    /* FreePages failure. */
    {
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiLoaderData;
        sim.fail_free_pages = true;
        sim.free_pages_err = EFI_NOT_FOUND;
        sim.cur_tpl = TPL_APPLICATION;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        hi1620_pcct_retype_report_t rep;
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, &rep),
                  HI1620_PCCT_ERR_FREE_PAGES);
        ASSERT_UINT_EQ(rep.efi_status, EFI_NOT_FOUND);
        ASSERT_FALSE(rep.rollback_attempted);
        ASSERT_UINT_EQ(sim.alloc_calls, 0U);
        ASSERT_UINT_EQ(sim.cur_tpl, TPL_APPLICATION);
        ASSERT_UINT_EQ(sim.live_bufs, 0U);
        ASSERT_MEM_EQ(phys, expected, len);
    }

    /* AllocatePages(EfiRuntimeServicesData) fails -> rollback to EfiLoaderData succeeds & restores data! */
    {
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiLoaderData;
        sim.poison_on_free = true;
        sim.fail_alloc_rtdata = true;
        sim.fail_alloc_rollback = false;
        sim.cur_tpl = TPL_APPLICATION;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        hi1620_pcct_retype_report_t rep;
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, &rep),
                  HI1620_PCCT_ERR_ALLOC_PAGES);
        ASSERT_UINT_EQ(rep.efi_status, EFI_OUT_OF_RESOURCES);
        ASSERT_TRUE(rep.rollback_attempted);
        ASSERT_TRUE(rep.rollback_succeeded);
        ASSERT_UINT_EQ(rep.rollback_efi_status, EFI_SUCCESS);
        ASSERT_UINT_EQ(sim.mem_type, (uint32_t)EfiLoaderData);
        ASSERT_UINT_EQ(sim.cur_tpl, TPL_APPLICATION);
        ASSERT_UINT_EQ(sim.live_bufs, 0U);
        ASSERT_MEM_EQ(phys, expected, len);
    }

    /* AllocatePages(EfiRuntimeServicesData) returns wrong address -> frees wrong range + rolls back! */
    {
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiLoaderData;
        sim.poison_on_free = true;
        sim.wrong_alloc_addr = true;
        sim.wrong_addr_value = 0x55000000ULL;
        sim.cur_tpl = TPL_APPLICATION;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        hi1620_pcct_retype_report_t rep;
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, &rep),
                  HI1620_PCCT_ERR_ALLOC_PAGES);
        ASSERT_UINT_EQ(rep.efi_status, EFI_LOAD_ERROR);
        ASSERT_UINT_EQ(sim.wrong_addr_freed_calls, 1U);
        ASSERT_TRUE(rep.rollback_attempted);
        ASSERT_TRUE(rep.rollback_succeeded);
        ASSERT_UINT_EQ(sim.mem_type, (uint32_t)EfiLoaderData);
        ASSERT_UINT_EQ(sim.cur_tpl, TPL_APPLICATION);
        ASSERT_UINT_EQ(sim.live_bufs, 0U);
        ASSERT_MEM_EQ(phys, expected, len);
    }

    /* EfiConventionalMemory + wrong alloc_addr -> frees wrong range, restores TPL, 0 alloc_buf. */
    {
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiConventionalMemory;
        sim.wrong_alloc_addr = true;
        sim.wrong_addr_value = 0x55000000ULL;
        sim.cur_tpl = TPL_APPLICATION;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        hi1620_pcct_retype_report_t rep;
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, &rep),
                  HI1620_PCCT_ERR_ALLOC_PAGES);
        ASSERT_UINT_EQ(rep.efi_status, EFI_LOAD_ERROR);
        ASSERT_UINT_EQ(sim.alloc_buf_calls, 0U);
        ASSERT_UINT_EQ(sim.wrong_addr_freed_calls, 1U);
        ASSERT_FALSE(rep.rollback_attempted);
        ASSERT_UINT_EQ(sim.cur_tpl, TPL_APPLICATION);
    }

    /* AllocatePages fails AND rollback also fails -> reported cleanly. */
    {
        sim_mem_t sim;
        memset(&sim, 0, sizeof(sim));
        sim.phys_base = 0x44000000ULL;
        sim.phys_len = len;
        sim.phys_buf = phys;
        sim.query_status = HI1620_PCCT_OK;
        sim.mem_type = (uint32_t)EfiLoaderData;
        sim.poison_on_free = true;
        sim.fail_alloc_rtdata = true;
        sim.fail_alloc_rollback = true;
        sim.cur_tpl = TPL_APPLICATION;

        hi1620_pcct_mem_ops_t ops = make_sim_ops(&sim);
        hi1620_pcct_retype_report_t rep;
        ASSERT_EQ(hi1620_pcct_retype_memory(0x44000000ULL, len, &ops, &rep),
                  HI1620_PCCT_ERR_ALLOC_PAGES);
        ASSERT_TRUE(rep.rollback_attempted);
        ASSERT_FALSE(rep.rollback_succeeded);
        ASSERT_UINT_EQ(rep.rollback_efi_status, EFI_OUT_OF_RESOURCES);
        ASSERT_UINT_EQ(sim.cur_tpl, TPL_APPLICATION);
        ASSERT_UINT_EQ(sim.live_bufs, 0U);
    }

    free(expected);
    free(phys);
}

/* --- 5. Memory Map Range Check & Overlap Detection Tests --- */

static void test_memmap_check_range_and_overlap_detection(void) {
    efi_memory_descriptor_t descs[4];
    memset(descs, 0, sizeof(descs));

    descs[0].Type = (uint32_t)EfiLoaderData;
    descs[0].PhysicalStart = 0x44000000ULL;
    descs[0].NumberOfPages = 16ULL;
    descs[0].Attribute = HI1620_PCCT_RT_WC_ATTRS;

    uint32_t mt = 0U;
    uint64_t attr = 0ULL;
    ASSERT_EQ(hi1620_pcct_memmap_check_range(
                  descs, sizeof(descs[0]), sizeof(descs[0]),
                  0x44000000ULL, 0x10000ULL, &mt, &attr),
              HI1620_PCCT_OK);
    ASSERT_UINT_EQ(mt, (uint32_t)EfiLoaderData);
    ASSERT_UINT_EQ(attr, HI1620_PCCT_RT_WC_ATTRS);

    /* Overlapping duplicate descriptors of DIFFERENT types (Available + MMIO) -> rejected! */
    descs[0].Type = (uint32_t)EfiMemoryMappedIO;
    descs[0].PhysicalStart = 0x44000000ULL;
    descs[0].NumberOfPages = 16ULL;
    descs[0].Attribute = HI1620_PCCT_RT_WC_ATTRS;
    descs[1].Type = (uint32_t)EfiConventionalMemory;
    descs[1].PhysicalStart = 0x44000000ULL;
    descs[1].NumberOfPages = 16ULL;
    descs[1].Attribute = HI1620_PCCT_RT_WC_ATTRS;
    ASSERT_EQ(hi1620_pcct_memmap_check_range(
                  descs, 2U * sizeof(descs[0]), sizeof(descs[0]),
                  0x44000000ULL, 0x10000ULL, &mt, &attr),
              HI1620_PCCT_ERR_MEMMAP_MIXED_TYPE);

    /* Split adjacent descriptors of identical type & attribute (unsorted order). */
    descs[0].Type = (uint32_t)EfiLoaderData;
    descs[0].PhysicalStart = 0x44008000ULL;
    descs[0].NumberOfPages = 8ULL;
    descs[0].Attribute = HI1620_PCCT_RT_WC_ATTRS;
    descs[1].Type = (uint32_t)EfiLoaderData;
    descs[1].PhysicalStart = 0x44000000ULL;
    descs[1].NumberOfPages = 8ULL;
    descs[1].Attribute = HI1620_PCCT_RT_WC_ATTRS;

    ASSERT_EQ(hi1620_pcct_memmap_check_range(
                  descs, 2U * sizeof(descs[0]), sizeof(descs[0]),
                  0x44000000ULL, 0x10000ULL, &mt, &attr),
              HI1620_PCCT_OK);
    ASSERT_UINT_EQ(mt, (uint32_t)EfiLoaderData);
    ASSERT_UINT_EQ(attr, HI1620_PCCT_RT_WC_ATTRS);

    /* Mixed attributes -> rejected. */
    descs[0].Attribute = EFI_MEMORY_WB;
    ASSERT_EQ(hi1620_pcct_memmap_check_range(
                  descs, 2U * sizeof(descs[0]), sizeof(descs[0]),
                  0x44000000ULL, 0x10000ULL, &mt, &attr),
              HI1620_PCCT_ERR_MEMMAP_MIXED_TYPE);

    /* Gap in range -> not found. */
    descs[0].Attribute = HI1620_PCCT_RT_WC_ATTRS;
    descs[0].PhysicalStart = 0x44009000ULL;
    descs[0].NumberOfPages = 7ULL;
    ASSERT_EQ(hi1620_pcct_memmap_check_range(
                  descs, 2U * sizeof(descs[0]), sizeof(descs[0]),
                  0x44000000ULL, 0x10000ULL, &mt, &attr),
              HI1620_PCCT_ERR_MEMMAP_NOT_FOUND);

    /* Verify mock_uefi FreePages rejects EfiReservedMemoryType & EfiMemoryMappedIO without splitting. */
    mock_uefi_reset();
    mock_memmap_clear();
    mock_memmap_add(EfiReservedMemoryType, 0x44000000ULL, 32ULL, EFI_MEMORY_UC);
    mock_memmap_add(EfiMemoryMappedIO, 0x50000000ULL, 32ULL, EFI_MEMORY_UC);

    ASSERT_UINT_EQ(BS->FreePages(0x44004000ULL, 8ULL), EFI_NOT_FOUND);
    ASSERT_UINT_EQ(BS->FreePages(0x50004000ULL, 8ULL), EFI_NOT_FOUND);

    efi_memory_descriptor_t *map = NULL;
    uintn_t map_size = 0;
    uintn_t desc_size = 0;
    ASSERT_EQ(uefi_memmap_fetch(&map, &map_size, &desc_size), 0);
    ASSERT_UINT_EQ(map_size / desc_size, 2U);
    BS->FreePool(map);
    /* Verify mock_uefi SetMemorySpaceCapabilities enforces (new_caps & Attributes) == Attributes. */
    mock_gcd_clear();
    mock_gcd_add(0x44000000ULL, 0x10000ULL, EfiGcdMemoryTypeSystemMemory,
                 EFI_MEMORY_UC | EFI_MEMORY_RUNTIME,
                 EFI_MEMORY_UC | EFI_MEMORY_RUNTIME, NULL);
    EFI_DXE_SERVICES *ds = mock_get_dxe_services();
    ASSERT_UINT_EQ(ds->Hdr.HeaderSize, (uint32_t)sizeof(EFI_DXE_SERVICES));
    ASSERT_UINT_EQ(ds->SetMemorySpaceCapabilities(0x44000000ULL, 0x10000ULL, HI1620_PCCT_RT_WC_ATTRS),
                   EFI_UNSUPPORTED); /* strips active UC bit -> rejected like DxeCore 0xd63c */
    ASSERT_UINT_EQ(ds->SetMemorySpaceCapabilities(0x44000000ULL, 0x10000ULL, HI1620_PCCT_RT_WC_CAPS),
                   EFI_SUCCESS);     /* preserves UC while adding WC -> accepted */
    ASSERT_UINT_EQ(ds->SetMemorySpaceAttributes(0x44000000ULL, 0x10000ULL, HI1620_PCCT_RT_WC_ATTRS),
                   EFI_SUCCESS);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
}

/* --- 6. End-to-End fix_hi1620_pcct Module Tests --- */

static void test_fix_hi1620_pcct_e2e_all_4_cppc_repairs_and_idempotent(void) {
    const uint8_t *tables[2] = { k_s10_pcct_aml, k_l11_pcct_aml };

    uint8_t *pcc_mem = (uint8_t *)malloc(0x10000U);
    ASSERT_NOT_NULL(pcc_mem);

    uint8_t madt[2048];
    size_t madt_len = build_synthetic_madt(madt, sizeof(madt), 8U, 2U);

    uint8_t ssdt[256];
    memset(ssdt, 0x00, sizeof(ssdt));
    size_t pos = sizeof(EFI_ACPI_SDT_HEADER);
    size_t off_d0 = pos; pos += append_psd_1b(ssdt + pos, 0x00U, 0xFDU, 0x18U);
    size_t off_d1 = pos; pos += append_psd_1b(ssdt + pos, 0x01U, 0xFDU, 0x18U);
    size_t off_d2 = pos; pos += append_psd_2b(ssdt + pos, 0x02U, 0xFDU, 0x18U);
    size_t off_d3 = pos; pos += append_psd_2b(ssdt + pos, 0x03U, 0xFDU, 0x18U);
    finalize_ssdt_hdr(ssdt, pos);

    for (size_t t = 0; t < 2U; t++) {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);

        fill_real_hi1620_pcc_shmem(pcc_mem, 0x10000U, 0U);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000U);

        mock_acpi_install_existing(tables[t], 138U);
        mock_acpi_install_existing(madt, madt_len);
        mock_acpi_install_existing(ssdt, pos);
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL,
                        EFI_MEMORY_UC | EFI_MEMORY_RUNTIME);
        mock_gcd_clear();
        /* Match exact real Huawei CppcInitDxe state: Capabilities = UC|RUNTIME (NO WC!), Attributes = 0! */
        mock_gcd_add(0x44000000ULL, 0x10000ULL, EfiGcdMemoryTypeSystemMemory,
                     EFI_MEMORY_UC | EFI_MEMORY_RUNTIME,
                     0ULL, NULL);

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        ctx.dxe_services = mock_get_dxe_services();
        init_protocols(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.probe(&ctx, NULL), FIX_PROBE_APPLY);
        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);

        ASSERT_TRUE(ctx.has_pcct);
        ASSERT_UINT_EQ(mock_acpi_table_count(), 3U);

        bool saw_pcct = false;
        bool saw_ssdt = false;
        for (size_t i = 0; i < mock_acpi_table_count(); i++) {
            size_t tlen = 0;
            const uint8_t *tbl = (const uint8_t *)mock_acpi_get_table(i, &tlen);
            ASSERT_NOT_NULL(tbl);
            uint32_t sig = get_le32(tbl);
            if (sig == EFI_ACPI_SIG_PCCT) {
                ASSERT_UINT_EQ(tlen, 138U);
                ASSERT_UINT_EQ(tbl[9], 0xFAU);
                ASSERT_UINT_EQ(hi1620_pcct_checksum_sum(tbl, tlen), 0U);
                ASSERT_UINT_EQ(get_le64(tbl + 0x28U), 0ULL);
                ASSERT_UINT_EQ(tbl[0x4BU], EFI_ACPI_GAS_ACCESS_DWORD);
                ASSERT_UINT_EQ(tbl[0x71U], EFI_ACPI_GAS_ACCESS_DWORD);
                ASSERT_UINT_EQ(get_le32(tbl + 0x64U), HI1620_PCCT_MIN_CMD_LATENCY_US);
                saw_pcct = true;
            } else if (sig == EFI_ACPI_SIG_SSDT) {
                ASSERT_UINT_EQ(tlen, pos);
                ASSERT_UINT_EQ(hi1620_pcct_checksum_sum(tbl, tlen), 0U);
                ASSERT_UINT_EQ(tbl[off_d0 + 18U], 8U);
                ASSERT_UINT_EQ(tbl[off_d1 + 18U], 8U);
                ASSERT_UINT_EQ(tbl[off_d2 + 19U], 8U);
                ASSERT_UINT_EQ(tbl[off_d3 + 19U], 8U);
                saw_ssdt = true;
            }
        }
        ASSERT_TRUE(saw_pcct);
        ASSERT_TRUE(saw_ssdt);

        ASSERT_UINT_EQ(get_le32(pcc_mem + 0x00U), 0x50434300U);
        ASSERT_UINT_EQ(get_le16(pcc_mem + 0x06U), 0x0001U);
        for (size_t i = 0; i < 128U; i++) {
            size_t off = 0x08U + i * 0x64U;
            ASSERT_UINT_EQ(get_le32(pcc_mem + off + 0x08U), 200000U);
            ASSERT_UINT_EQ(get_le32(pcc_mem + off + 0x0CU), 200000U);
            ASSERT_UINT_EQ(get_le32(pcc_mem + off + 0x10U), 2600000U);
            ASSERT_UINT_EQ(get_le32(pcc_mem + off + 0x14U), (uint32_t)(0x1000U + i));
        }

        /* Verify single clean EfiRuntimeServicesData entry with WC | RUNTIME (Normal NC)! */
        efi_memory_descriptor_t *map = NULL;
        uintn_t map_size = 0;
        uintn_t desc_size = 0;
        ASSERT_EQ(uefi_memmap_fetch(&map, &map_size, &desc_size), 0);
        ASSERT_UINT_EQ(map_size / desc_size, 1U);
        efi_memory_descriptor_t d;
        memset(&d, 0, sizeof(d));
        ASSERT_TRUE(uefi_memmap_find_addr(map, map_size, desc_size, 0x44000000ULL, &d));
        ASSERT_UINT_EQ(d.Type, (uint32_t)EfiRuntimeServicesData);
        ASSERT_UINT_EQ(d.NumberOfPages, 16ULL);
        ASSERT_UINT_EQ(d.Attribute, HI1620_PCCT_RT_WC_ATTRS);
        BS->FreePool(map);

        /* Verify GCD Capabilities = UC|WC|RUNTIME and live Attributes = WC|RUNTIME! */
        EFI_GCD_MEMORY_SPACE_DESCRIPTOR gcd_desc;
        memset(&gcd_desc, 0, sizeof(gcd_desc));
        ASSERT_UINT_EQ(ctx.dxe_services->GetMemorySpaceDescriptor(0x44000000ULL, &gcd_desc),
                       EFI_SUCCESS);
        ASSERT_UINT_EQ(gcd_desc.Capabilities, HI1620_PCCT_RT_WC_CAPS);
        ASSERT_UINT_EQ(gcd_desc.Attributes, HI1620_PCCT_RT_WC_ATTRS);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 1U);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);

        /* Second run is idempotent (already EfiRuntimeServicesData with WC|RUNTIME, CPLL not duplicated). */
        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_TRUE(ctx.has_pcct);
        ASSERT_UINT_EQ(mock_acpi_table_count(), 3U);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 1U);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);

        uint8_t *cpll_ssdt = NULL;
        size_t cpll_ssdt_len = 0U;
        ASSERT_EQ(ssdt_builder_build(&ctx.ssdt, &cpll_ssdt, &cpll_ssdt_len), AML_OK);
        ASSERT_NOT_NULL(cpll_ssdt);
        ASSERT_TRUE(cpll_ssdt_len > 36U);
        ASSERT_UINT_EQ(hi1620_pcct_checksum_sum(cpll_ssdt, cpll_ssdt_len), 0U);
        free(cpll_ssdt);
        ssdt_builder_free(&ctx.ssdt);
    }

    /*
     * Verify E2E WB -> WC|RUNTIME upgrade when initial GCD Attributes = WB and
     * Capabilities = WB | RUNTIME (lacking WC): must widen caps -> SetAttributes -> narrow caps!
     */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);

        fill_real_hi1620_pcc_shmem(pcc_mem, 0x10000U, 0U);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000U);

        mock_acpi_install_existing(k_s10_pcct_aml, 138U);
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL, EFI_MEMORY_WB);
        mock_gcd_clear();
        mock_gcd_add(0x44000000ULL, 0x10000ULL, EfiGcdMemoryTypeSystemMemory,
                     EFI_MEMORY_WB | EFI_MEMORY_RUNTIME,
                     EFI_MEMORY_WB, NULL);

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        ctx.dxe_services = mock_get_dxe_services();
        init_protocols(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_TRUE(ctx.has_pcct);

        efi_memory_descriptor_t *map = NULL;
        uintn_t map_size = 0;
        uintn_t desc_size = 0;
        ASSERT_EQ(uefi_memmap_fetch(&map, &map_size, &desc_size), 0);
        efi_memory_descriptor_t d;
        memset(&d, 0, sizeof(d));
        ASSERT_TRUE(uefi_memmap_find_addr(map, map_size, desc_size, 0x44000000ULL, &d));
        ASSERT_UINT_EQ(d.Type, (uint32_t)EfiRuntimeServicesData);
        ASSERT_UINT_EQ(d.Attribute, HI1620_PCCT_RT_WC_ATTRS);
        BS->FreePool(map);

        EFI_GCD_MEMORY_SPACE_DESCRIPTOR gcd_desc;
        memset(&gcd_desc, 0, sizeof(gcd_desc));
        ASSERT_UINT_EQ(ctx.dxe_services->GetMemorySpaceDescriptor(0x44000000ULL, &gcd_desc),
                       EFI_SUCCESS);
        ASSERT_UINT_EQ(gcd_desc.Capabilities, HI1620_PCCT_RT_WC_CAPS); /* WB stripped */
        ASSERT_UINT_EQ(gcd_desc.Attributes, HI1620_PCCT_RT_WC_ATTRS);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 1U);
        ssdt_builder_free(&ctx.ssdt);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
    }

    /* Verify E2E multi-SSDT _PSD patching across 2 SSDTs (stable TableKey iteration after index shift). */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);

        fill_real_hi1620_pcc_shmem(pcc_mem, 0x10000U, 0U);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000U);

        uint8_t ssdt2[128];
        memset(ssdt2, 0x00, sizeof(ssdt2));
        size_t pos2 = sizeof(EFI_ACPI_SDT_HEADER);
        size_t off2_d4 = pos2; pos2 += append_psd_2b(ssdt2 + pos2, 0x04U, 0xFEU, 0x18U);
        finalize_ssdt_hdr(ssdt2, pos2);

        mock_acpi_install_existing(k_s10_pcct_aml, 138U);
        mock_acpi_install_existing(madt, madt_len);
        mock_acpi_install_existing(ssdt, pos);
        mock_acpi_install_existing(ssdt2, pos2);
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL,
                        EFI_MEMORY_UC | EFI_MEMORY_RUNTIME);
        mock_gcd_clear();
        mock_gcd_add(0x44000000ULL, 0x10000ULL, EfiGcdMemoryTypeSystemMemory,
                     EFI_MEMORY_UC | EFI_MEMORY_RUNTIME, 0ULL, NULL);

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        ctx.dxe_services = mock_get_dxe_services();
        init_protocols(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_TRUE(ctx.has_pcct);
        ASSERT_UINT_EQ(mock_acpi_table_count(), 4U);

        size_t patched_ssdts = 0U;
        for (size_t i = 0; i < mock_acpi_table_count(); i++) {
            size_t tlen = 0;
            const uint8_t *tbl = (const uint8_t *)mock_acpi_get_table(i, &tlen);
            ASSERT_NOT_NULL(tbl);
            if (get_le32(tbl) == EFI_ACPI_SIG_SSDT) {
                ASSERT_UINT_EQ(hi1620_pcct_checksum_sum(tbl, tlen), 0U);
                if (tlen == pos) {
                    ASSERT_UINT_EQ(tbl[off_d0 + 18U], 8U);
                    ASSERT_UINT_EQ(tbl[off_d3 + 19U], 8U);
                } else {
                    ASSERT_UINT_EQ(tlen, pos2);
                    ASSERT_UINT_EQ(tbl[off2_d4 + 19U], 8U);
                }
                patched_ssdts++;
            }
        }
        ASSERT_UINT_EQ(patched_ssdts, 2U);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 1U);
        ssdt_builder_free(&ctx.ssdt);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
    }

    /* Verify E2E GCD SetMemorySpaceAttributes / SetMemorySpaceCapabilities failures -> fallback uninstall. */
    for (int fail_mode = 0; fail_mode < 2; fail_mode++) {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);

        fill_real_hi1620_pcc_shmem(pcc_mem, 0x10000U, 0U);
        uint8_t *orig_copy = (uint8_t *)malloc(0x10000U);
        ASSERT_NOT_NULL(orig_copy);
        memcpy(orig_copy, pcc_mem, 0x10000U);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000U);

        mock_acpi_install_existing(k_s10_pcct_aml, 138U);
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL,
                        EFI_MEMORY_UC | EFI_MEMORY_RUNTIME);
        mock_gcd_clear();
        mock_gcd_add(0x44000000ULL, 0x10000ULL, EfiGcdMemoryTypeSystemMemory,
                     EFI_MEMORY_UC | EFI_MEMORY_RUNTIME, 0ULL, NULL);
        if (fail_mode == 0) {
            mock_gcd_set_fail_set_attr(true);
        } else {
            mock_gcd_set_fail_set_caps(true);
        }

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        ctx.dxe_services = mock_get_dxe_services();
        init_protocols(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_FALSE(ctx.has_pcct);
        ASSERT_FALSE(mock_acpi_has_signature(EFI_ACPI_SIG_PCCT));
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0U);
        ASSERT_MEM_EQ(pcc_mem, orig_copy, 0x10000U);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
        free(orig_copy);
    }

    /* Verify missing SetMemorySpaceCapabilities when GCD lacks WC fails cleanly -> fallback uninstall. */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);

        fill_real_hi1620_pcc_shmem(pcc_mem, 0x10000U, 0U);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000U);

        mock_acpi_install_existing(k_s10_pcct_aml, 138U);
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL,
                        EFI_MEMORY_UC | EFI_MEMORY_RUNTIME);
        mock_gcd_clear();
        mock_gcd_add(0x44000000ULL, 0x10000ULL, EfiGcdMemoryTypeSystemMemory,
                     EFI_MEMORY_UC | EFI_MEMORY_RUNTIME,
                     0ULL, NULL);

        EFI_DXE_SERVICES old_ds = *mock_get_dxe_services();
        old_ds.Hdr.HeaderSize = 0x50U; /* Pre-PI 1.4: no SetMemorySpaceCapabilities */
        old_ds.SetMemorySpaceCapabilities = NULL;

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        ctx.dxe_services = &old_ds;
        init_protocols(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_FALSE(ctx.has_pcct);
        ASSERT_FALSE(mock_acpi_has_signature(EFI_ACPI_SIG_PCCT));
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0U);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
    }

    fix_hi1620_pcct_set_test_phys_mem(0ULL, NULL, 0U);
    free(pcc_mem);
}

static void test_fix_hi1620_pcct_fallback_uninstall_on_retype_failure(void) {
    uint8_t *pcc_mem = (uint8_t *)malloc(0x10000U);
    ASSERT_NOT_NULL(pcc_mem);
    fill_opaque_payload(pcc_mem, 0x10000U);

    /* Case A: AllocatePages fails -> safely falls back to uninstalling PCCT. */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000U);

        mock_acpi_install_existing(k_s10_pcct_aml, sizeof(k_s10_pcct_aml));
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL, HI1620_PCCT_RT_WC_ATTRS);
        mock_memmap_set_fail_alloc(true);

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        init_protocols(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_FALSE(ctx.has_pcct);
        ASSERT_FALSE(mock_acpi_has_signature(EFI_ACPI_SIG_PCCT));
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0U);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
    }

    /* Case B: FreePages fails -> safely falls back to uninstalling PCCT. */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000U);

        mock_acpi_install_existing(k_s10_pcct_aml, sizeof(k_s10_pcct_aml));
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL, HI1620_PCCT_RT_WC_ATTRS);
        mock_memmap_set_fail_free(true);

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        init_protocols(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_FALSE(ctx.has_pcct);
        ASSERT_FALSE(mock_acpi_has_signature(EFI_ACPI_SIG_PCCT));
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0U);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
    }

    /* Case C: Subspace missing from UEFI memory map -> safely falls back to uninstalling PCCT. */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000U);

        mock_acpi_install_existing(k_s10_pcct_aml, sizeof(k_s10_pcct_aml));
        mock_memmap_clear();
        mock_memmap_add(EfiConventionalMemory, 0x10000000ULL, 256ULL, EFI_MEMORY_WB);

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        init_protocols(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_FALSE(ctx.has_pcct);
        ASSERT_FALSE(mock_acpi_has_signature(EFI_ACPI_SIG_PCCT));
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0U);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
    }

    /* Case D: Malformed PCCT table -> safely falls back to uninstalling PCCT. */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);

        uint8_t bad_pcct[138];
        memcpy(bad_pcct, k_s10_pcct_aml, sizeof(bad_pcct));
        put_le64(bad_pcct + 0x38U, 0x44000080ULL);
        mock_acpi_install_existing(bad_pcct, sizeof(bad_pcct));

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        init_protocols(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_FALSE(ctx.has_pcct);
        ASSERT_FALSE(mock_acpi_has_signature(EFI_ACPI_SIG_PCCT));
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0U);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
    }

    /* Case E: Oversized orig_hdr->Length (> 65536) rejected BEFORE AllocatePool/memcpy. */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);

        uint8_t oversized_hdr[48];
        memcpy(oversized_hdr, k_s10_pcct_aml, sizeof(oversized_hdr));
        put_le32(oversized_hdr + 4U, HI1620_PCCT_MAX_TABLE_LEN + 4096U);
        mock_acpi_install_existing(oversized_hdr, sizeof(oversized_hdr));

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        init_protocols(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_FALSE(ctx.has_pcct);
        ASSERT_FALSE(mock_acpi_has_signature(EFI_ACPI_SIG_PCCT));
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0U);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
    }

    /* Case F: Multi-subspace PCCT where subspace 0 succeeds and subspace 1 fails -> fallback uninstall. */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000U);

        uint8_t two_sub[0x30U + 0x5AU + 0x5AU];
        memcpy(two_sub, k_s10_pcct_aml, 0x30U + 0x5AU);
        put_le32(two_sub + 4U, (uint32_t)sizeof(two_sub));
        memcpy(two_sub + 0x30U + 0x5AU, k_s10_pcct_aml + 0x30U, 0x5AU);
        put_le64(two_sub + 0x30U + 0x5AU + 0x08U, 0x45000000ULL);
        put_le64(two_sub + 0x30U + 0x5AU + 0x10U, 0x10000ULL);
        two_sub[9] = 0U;
        two_sub[9] = (uint8_t)(0U - hi1620_pcct_checksum_sum(two_sub, sizeof(two_sub)));

        mock_acpi_install_existing(two_sub, sizeof(two_sub));
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL, HI1620_PCCT_RT_WC_ATTRS);

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        init_protocols(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_FALSE(ctx.has_pcct);
        ASSERT_FALSE(mock_acpi_has_signature(EFI_ACPI_SIG_PCCT));
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0U);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
    }

    fix_hi1620_pcct_set_test_phys_mem(0ULL, NULL, 0U);
    free(pcc_mem);
}

static size_t g_counting_install_calls = 0U;
static EFI_ACPI_TABLE_INSTALL_ACPI_TABLE g_real_install_fn = NULL;
static bool g_fail_next_ssdt_install = false;

static efi_status_t EFIAPI counting_failing_install_acpi_table(
    EFI_ACPI_TABLE_PROTOCOL *self,
    const void *buf,
    uintn_t size,
    uintn_t *key
) {
    (void)self;
    (void)buf;
    (void)size;
    (void)key;
    g_counting_install_calls++;
    return EFI_OUT_OF_RESOURCES;
}

static efi_status_t EFIAPI fail_first_ssdt_install_then_allow_rollback(
    EFI_ACPI_TABLE_PROTOCOL *self,
    const void *buf,
    uintn_t size,
    uintn_t *key
) {
    if (buf != NULL && size >= 4U && get_le32((const uint8_t *)buf) == EFI_ACPI_SIG_SSDT &&
        g_fail_next_ssdt_install) {
        g_fail_next_ssdt_install = false;
        return EFI_OUT_OF_RESOURCES;
    }
    return g_real_install_fn(self, buf, size, key);
}

static efi_status_t EFIAPI failing_uninstall_acpi_table(
    EFI_ACPI_TABLE_PROTOCOL *self,
    uintn_t key
) {
    (void)self;
    (void)key;
    return EFI_DEVICE_ERROR;
}

static void test_fix_hi1620_pcct_split_region_and_acpi_proto_errors(void) {
    uint8_t *pcc_mem = (uint8_t *)malloc(0x10000U);
    uint8_t *expected_pcc = (uint8_t *)malloc(0x10000U);
    ASSERT_NOT_NULL(pcc_mem);
    ASSERT_NOT_NULL(expected_pcc);
    fill_opaque_payload(pcc_mem, 0x10000U);
    memcpy(expected_pcc, pcc_mem, 0x10000U);

    /* Case 1: 0x44000000 (+16 pages) embedded inside a larger EfiLoaderData block. */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000U);

        mock_acpi_install_existing(k_s10_pcct_aml, sizeof(k_s10_pcct_aml));
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x43FE0000ULL, 96ULL, HI1620_PCCT_RT_WC_ATTRS);

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        init_protocols(&ctx);

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);
        ASSERT_TRUE(ctx.has_pcct);

        efi_memory_descriptor_t *map = NULL;
        uintn_t map_size = 0;
        uintn_t desc_size = 0;
        ASSERT_EQ(uefi_memmap_fetch(&map, &map_size, &desc_size), 0);

        efi_memory_descriptor_t d;
        memset(&d, 0, sizeof(d));
        ASSERT_TRUE(uefi_memmap_find_addr(map, map_size, desc_size, 0x43FE0000ULL, &d));
        ASSERT_UINT_EQ(d.Type, (uint32_t)EfiLoaderData);
        ASSERT_TRUE(uefi_memmap_find_addr(map, map_size, desc_size, 0x44000000ULL, &d));
        ASSERT_UINT_EQ(d.Type, (uint32_t)EfiRuntimeServicesData);
        ASSERT_UINT_EQ(d.NumberOfPages, 16ULL);
        ASSERT_UINT_EQ(d.Attribute, HI1620_PCCT_RT_WC_ATTRS);
        ASSERT_TRUE(uefi_memmap_find_addr(map, map_size, desc_size, 0x44010000ULL, &d));
        ASSERT_UINT_EQ(d.Type, (uint32_t)EfiLoaderData);
        BS->FreePool(map);

        ASSERT_MEM_EQ(pcc_mem, expected_pcc, 0x10000U);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 1U);
        ssdt_builder_free(&ctx.ssdt);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
    }

    /* Case 2: UninstallAcpiTable fails during patched reinstall -> returns FAILED, no leaks. */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000U);

        mock_acpi_install_existing(k_s10_pcct_aml, sizeof(k_s10_pcct_aml));
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL, HI1620_PCCT_RT_WC_ATTRS);

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        init_protocols(&ctx);

        EFI_ACPI_TABLE_PROTOCOL bad_tbl = *ctx.acpi_table;
        bad_tbl.UninstallAcpiTable = failing_uninstall_acpi_table;
        ctx.acpi_table = &bad_tbl;

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_FAILED);
        ASSERT_TRUE(ctx.has_pcct);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0U);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
    }

    /* Case 3: InstallAcpiTable(patched PCCT) fails -> leaves PCCT uninstalled, 1 install call. */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000U);

        mock_acpi_install_existing(k_s10_pcct_aml, sizeof(k_s10_pcct_aml));
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL, HI1620_PCCT_RT_WC_ATTRS);

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        init_protocols(&ctx);

        g_counting_install_calls = 0U;
        EFI_ACPI_TABLE_PROTOCOL bad_tbl = *ctx.acpi_table;
        bad_tbl.InstallAcpiTable = counting_failing_install_acpi_table;
        ctx.acpi_table = &bad_tbl;

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_FAILED);
        ASSERT_UINT_EQ(g_counting_install_calls, 1U);
        ASSERT_FALSE(ctx.has_pcct);
        ASSERT_FALSE(mock_acpi_has_signature(EFI_ACPI_SIG_PCCT));
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0U);
        ASSERT_UINT_EQ(mock_acpi_table_count(), 0U);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
    }

    /* Case 4: InstallAcpiTable(patched SSDT) fails -> rolls back original SSDT, returns FAILED. */
    {
        mock_uefi_reset();
        log_set_level(LOG_LEVEL_QUIET);
        fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000U);

        uint8_t madt[1024];
        size_t madt_len = build_synthetic_madt(madt, sizeof(madt), 8U, 0U);

        uint8_t ssdt[128];
        memset(ssdt, 0, sizeof(ssdt));
        size_t pos = sizeof(EFI_ACPI_SDT_HEADER);
        size_t off_d0 = pos;
        pos += append_psd_1b(ssdt + pos, 0x00U, 0xFDU, 0x18U);
        finalize_ssdt_hdr(ssdt, pos);

        mock_acpi_install_existing(k_s10_pcct_aml, sizeof(k_s10_pcct_aml));
        mock_acpi_install_existing(madt, madt_len);
        mock_acpi_install_existing(ssdt, pos);
        mock_memmap_clear();
        mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL, HI1620_PCCT_RT_WC_ATTRS);

        boot_context_t ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.midr_el1 = HI1620_MIDR_VALUE;
        ctx.has_pcct = true;
        init_protocols(&ctx);

        EFI_ACPI_TABLE_PROTOCOL bad_tbl = *ctx.acpi_table;
        g_real_install_fn = ctx.acpi_table->InstallAcpiTable;
        g_fail_next_ssdt_install = true;
        bad_tbl.InstallAcpiTable = fail_first_ssdt_install_then_allow_rollback;
        ctx.acpi_table = &bad_tbl;

        ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_FAILED);
        ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0U);
        ASSERT_TRUE(mock_acpi_has_signature(EFI_ACPI_SIG_SSDT));
        bool found_orig_ssdt = false;
        for (size_t i = 0; i < mock_acpi_table_count(); i++) {
            size_t tlen = 0;
            const uint8_t *tbl = (const uint8_t *)mock_acpi_get_table(i, &tlen);
            if (tbl != NULL && tlen >= 4U && get_le32(tbl) == EFI_ACPI_SIG_SSDT) {
                ASSERT_UINT_EQ(tbl[off_d0 + 18U], 0x18U);
                found_orig_ssdt = true;
            }
        }
        ASSERT_TRUE(found_orig_ssdt);
        ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
    }

    fix_hi1620_pcct_set_test_phys_mem(0ULL, NULL, 0U);
    free(expected_pcc);
    free(pcc_mem);
}

int main(int argc, char **argv) {
    static const test_case_t cases[] = {
        TEST_CASE(test_pcct_s10_and_l11_embedded_fixtures),
        TEST_CASE(test_pcct_synthetic_variants),
        TEST_CASE(test_pcct_rejects_malformed_tables),
        TEST_CASE(test_pcct_patch_shmem_s10_and_edge_cases),
        TEST_CASE(test_madt_count_enabled_cpus),
        TEST_CASE(test_ssdt_patch_psd_num_procs),
        TEST_CASE(test_retype_memory_loader_to_rtdata_and_attr_upgrade),
        TEST_CASE(test_retype_memory_safe_types_rtdata_and_conventional),
        TEST_CASE(test_retype_memory_failures_and_rollback),
        TEST_CASE(test_memmap_check_range_and_overlap_detection),
        TEST_CASE(test_fix_hi1620_pcct_e2e_all_4_cppc_repairs_and_idempotent),
        TEST_CASE(test_fix_hi1620_pcct_fallback_uninstall_on_retype_failure),
        TEST_CASE(test_fix_hi1620_pcct_split_region_and_acpi_proto_errors),
    };
    return test_run_suite("test_hi1620_pcct", cases, sizeof(cases) / sizeof(cases[0]), argc, argv);
}
