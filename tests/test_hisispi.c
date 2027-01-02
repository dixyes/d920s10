#include "test_framework.h"
#include "mock_uefi.h"
#include "hi1620/hob_ddrc.h"
#include "hi1620/patch_el3.h"
#include "hi1620/patch_ncl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern int hisispi_run(int argc, char **argv);

#define TEST_FLASH_SIZE (256u * 1024u)
#define TEST_BLOCK_SIZE (64u * 1024u)
#define TEST_SAFETY_FLAG "--i-am-really-sure-this-can-brick-my-board"

static void write_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void write_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void write_le64(uint8_t *p, uint64_t v) {
    for (size_t i = 0; i < 8; i++) {
        p[i] = (uint8_t)((v >> (i * 8u)) & 0xFFu);
    }
}

static uint32_t encode_bl_insn(size_t from_off, size_t to_off) {
    int64_t delta = ((int64_t)to_off - (int64_t)from_off) / 4;
    return 0x94000000u | ((uint32_t)delta & 0x03FFFFFFu);
}

static void finalize_ffs_hdr_checksum(uint8_t *ffs, size_t hdr_size) {
    ffs[16] = 0u;
    uint8_t sum = 0u;
    for (size_t i = 0u; i < hdr_size; i++) {
        if (i == 17u || i == 23u) {
            continue;
        }
        sum = (uint8_t)(sum + ffs[i]);
    }
    ffs[16] = (uint8_t)(0u - sum);
}

static void emit_fv00_pll1_fixture(uint8_t *flash, size_t fv_off, size_t fv_len) {
    memset(flash + fv_off, 0xFF, fv_len);
    uint8_t *fv = flash + fv_off;
    memset(fv, 0x00, 0x48u);
    write_le64(fv + 0x20u, (uint64_t)fv_len);
    memcpy(fv + 0x28u, "_FVH", 4u);
    write_le32(fv + 0x2Cu, 0x000CFEFFu);
    write_le16(fv + 0x30u, 0x0048u);
    write_le32(fv + 0x38u, (uint32_t)(fv_len / 0x10000u));
    write_le32(fv + 0x3Cu, 0x00010000u);

    uint32_t sum = 0u;
    for (size_t i = 0; i < 0x48u; i += 2u) {
        sum += (uint32_t)fv[i] | ((uint32_t)fv[i + 1u] << 8);
    }
    write_le16(fv + 0x32u, (uint16_t)((0x10000u - (sum & 0xFFFFu)) & 0xFFFFu));

    /* FFS[0]: PAD (+0x48..+0xFE8) */
    uint8_t *ffs0 = fv + 0x48u;
    memset(ffs0, 0xFF, 24u);
    ffs0[17] = 0xAAu;
    ffs0[18] = 0xF0u;
    ffs0[19] = 0x00u;
    ffs0[20] = 0xA0u;
    ffs0[21] = 0x0Fu;
    ffs0[22] = 0x00u;
    ffs0[23] = 0xF8u;
    finalize_ffs_hdr_checksum(ffs0, 24u);

    /* FFS[1]: SEC (+0xFE8, size 0x10000, FFS_ATTRIB_CHECKSUM=0) */
    size_t ffs1_off = fv_off + 0x0FE8u;
    size_t ffs1_size = 0x10000u;
    uint8_t *ffs1 = flash + ffs1_off;
    memset(ffs1, 0x00, ffs1_size);
    ffs1[17] = 0xAAu;
    ffs1[18] = 0x03u;
    ffs1[19] = 0x28u;
    ffs1[20] = (uint8_t)(ffs1_size & 0xFFu);
    ffs1[21] = (uint8_t)((ffs1_size >> 8) & 0xFFu);
    ffs1[22] = (uint8_t)((ffs1_size >> 16) & 0xFFu);
    ffs1[23] = 0xF8u;
    finalize_ffs_hdr_checksum(ffs1, 24u);

    /* Section 0: EFI_SECTION_TE (0x12) */
    size_t sec_off = ffs1_off + 24u;
    size_t sec_size = ffs1_size - 24u;
    flash[sec_off + 0u] = (uint8_t)(sec_size & 0xFFu);
    flash[sec_off + 1u] = (uint8_t)((sec_size >> 8) & 0xFFu);
    flash[sec_off + 2u] = (uint8_t)((sec_size >> 16) & 0xFFu);
    flash[sec_off + 3u] = 0x12u;

    size_t base = fv_off + 0x3000u;
    size_t wfn = base - 0x400u;
    size_t dfn = base - 0x200u;

    /* PLL0 (x19): 0x06280501 -> 0x04280501 */
    write_le32(flash + base + 0u,  0x5280A021u);
    write_le32(flash + base + 4u,  PATCH_NCL_INSN_MOVK_PD_1G);
    write_le32(flash + base + 8u,  0xAA1303E0u);
    write_le32(flash + base + 12u, encode_bl_insn(base + 12u, wfn));
    write_le32(flash + base + 16u, 0xD2800020u);
    write_le32(flash + base + 20u, encode_bl_insn(base + 20u, dfn));
    write_le32(flash + base + 24u, 0x5280A021u);
    write_le32(flash + base + 28u, PATCH_NCL_INSN_MOVK_PU_1G);
    write_le32(flash + base + 32u, 0xAA1303E0u);
    write_le32(flash + base + 36u, encode_bl_insn(base + 36u, wfn));

    /* PLL1 (x24): 0x06280501 -> 0x04280501 (target!) */
    size_t p1 = base + 80u;
    write_le32(flash + p1 + 0u,  0x5280A021u);
    write_le32(flash + p1 + 4u,  PATCH_NCL_INSN_MOVK_PD_1G);
    write_le32(flash + p1 + 8u,  0xAA1803E0u);
    write_le32(flash + p1 + 12u, encode_bl_insn(p1 + 12u, wfn));
    write_le32(flash + p1 + 16u, 0xD2800020u);
    write_le32(flash + p1 + 20u, encode_bl_insn(p1 + 20u, dfn));
    write_le32(flash + p1 + 24u, 0x5280A021u);
    write_le32(flash + p1 + 28u, PATCH_NCL_INSN_MOVK_PU_1G);
    write_le32(flash + p1 + 32u, 0xAA1803E0u);
    write_le32(flash + p1 + 36u, encode_bl_insn(p1 + 36u, wfn));

    /* IO PLL (x23): 0x06280601 -> 0x04280601 */
    size_t io = p1 + 40u;
    write_le32(flash + io + 0u,  0x5280C021u);
    write_le32(flash + io + 4u,  PATCH_NCL_INSN_MOVK_PD_1G);
    write_le32(flash + io + 8u,  0xAA1703E0u);
    write_le32(flash + io + 12u, encode_bl_insn(io + 12u, wfn));
    write_le32(flash + io + 16u, 0xD2800020u);
    write_le32(flash + io + 20u, encode_bl_insn(io + 20u, dfn));
    write_le32(flash + io + 24u, 0x5280C021u);
    write_le32(flash + io + 28u, PATCH_NCL_INSN_MOVK_PU_1G);
    write_le32(flash + io + 32u, 0xAA1703E0u);
    write_le32(flash + io + 36u, encode_bl_insn(io + 36u, wfn));
}

static void write_test_file(const char *path, const uint8_t *data, size_t len) {
    FILE *fp = fopen(path, "wb");
    ASSERT_NOT_NULL(fp);
    if (len > 0) {
        ASSERT_EQ(fwrite(data, 1, len, fp), (int64_t)len);
    }
    ASSERT_EQ(fclose(fp), 0);
}

static void read_test_file(const char *path, uint8_t *out, size_t expected_len) {
    FILE *fp = fopen(path, "rb");
    ASSERT_NOT_NULL(fp);
    ASSERT_EQ(fseek(fp, 0, SEEK_END), 0);
    long sz = ftell(fp);
    ASSERT_EQ(sz, (long)expected_len);
    ASSERT_EQ(fseek(fp, 0, SEEK_SET), 0);
    if (expected_len > 0) {
        ASSERT_EQ(fread(out, 1, expected_len, fp), (int64_t)expected_len);
    }
    ASSERT_EQ(fclose(fp), 0);
}

static void build_synthetic_fip(uint8_t *flash, size_t flash_size, size_t fip_off) {
    static const uint8_t bl31_uuid[16] = {
        0x47, 0xD4, 0x08, 0x6D, 0x4C, 0xFE, 0x98, 0x46,
        0x9B, 0x95, 0x29, 0x50, 0xCB, 0xBD, 0x5A, 0x00,
    };
    static const uint8_t stub_cave_str[] = "Unhandled Interrupt Exception in EL3.\n";
    static const uint8_t init_seq_bytes[] = {
        0xFF, 0x44, 0x03, 0xD5,
        0x00, 0x00, 0x80, 0xD2,
        0x40, 0x11, 0x1E, 0xD5,
    };

    const size_t bl31_rel_off = 0x100u;
    const size_t bl31_size = 0x2000u;
    ASSERT_TRUE(fip_off + bl31_rel_off + bl31_size <= flash_size);

    uint8_t *fip = flash + fip_off;
    memset(fip, 0, bl31_rel_off + bl31_size);

    /* FIP ToC header */
    write_le64(fip + 0u, 0x12345678AA640001ULL);
    write_le64(fip + 8u, 0ULL);

    /* Entry 0: BL31 */
    uint8_t *e0 = fip + 16u;
    memcpy(e0, bl31_uuid, sizeof(bl31_uuid));
    write_le64(e0 + 16u, (uint64_t)bl31_rel_off);
    write_le64(e0 + 24u, (uint64_t)bl31_size);
    write_le64(e0 + 32u, 0ULL);

    /* Entry 1: Zero-UUID terminator (already zeroed) */

    /* Place stub cave in sector 4 (fip_off + 0x200) and init_seq in sector 5 (fip_off + 0x1300) */
    uint8_t *bl31 = fip + bl31_rel_off;
    memcpy(bl31 + 0x100u, stub_cave_str, sizeof(stub_cave_str) - 1u);
    memcpy(bl31 + 0x1200u, init_seq_bytes, sizeof(init_seq_bytes));
}

static void test_hisispi_no_args_and_help(void) {
    mock_uefi_reset();
    mock_spi_init(TEST_FLASH_SIZE, 0xFFu);

    char *argv_none[] = { "hisispi.efi" };
    ASSERT_EQ(hisispi_run(1, argv_none), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    char *argv_h[] = { "hisispi.efi", "-h" };
    ASSERT_EQ(hisispi_run(2, argv_h), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    char *argv_help[] = { "hisispi.efi", "--help" };
    ASSERT_EQ(hisispi_run(2, argv_help), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
}

static void test_hisispi_midr_gate(void) {
    mock_uefi_reset();
    mock_spi_init(TEST_FLASH_SIZE, 0xFFu);
    mock_set_midr_el1(0x410fd083ULL); /* non-Hi1620 ARM64 CPU */

    /* Help still works on non-Hi1620 */
    char *argv_help[] = { "hisispi.efi", "--help" };
    ASSERT_EQ(hisispi_run(2, argv_help), 0);

    /* Any SPI subcommand must be refused */
    char *argv_read[] = { "hisispi.efi", "read", "-o", "/tmp/hisispi_t_nope.bin", "--length", "64K", "-q" };
    ASSERT_NE(hisispi_run(7, argv_read), 0);

    char *argv_patch[] = { "hisispi.efi", "patch-el3", "--length", "256K", "--dry-run", "-q" };
    ASSERT_NE(hisispi_run(6, argv_patch), 0);

    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
}

static void test_hisispi_read_and_verify(void) {
    const char *dump_path = "/tmp/hisispi_t_dump.bin";
    const char *slice_path = "/tmp/hisispi_t_slice.bin";
    remove(dump_path);
    remove(slice_path);

    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(TEST_FLASH_SIZE, 0x00u);

    size_t flash_sz = 0;
    uint8_t *flash = mock_spi_buf(&flash_sz);
    ASSERT_NOT_NULL(flash);
    ASSERT_UINT_EQ(flash_sz, TEST_FLASH_SIZE);

    for (size_t i = 0; i < flash_sz; i++) {
        flash[i] = (uint8_t)(((i * 37u) + ((i >> 8u) * 13u)) ^ 0x5Au);
    }

    char *argv_read[] = {
        "hisispi.efi", "read", "-o", (char *)dump_path, "--length", "256K", "-q"
    };
    ASSERT_EQ(hisispi_run(7, argv_read), 0);

    uint8_t *dump_buf = (uint8_t *)malloc(TEST_FLASH_SIZE);
    ASSERT_NOT_NULL(dump_buf);
    read_test_file(dump_path, dump_buf, TEST_FLASH_SIZE);
    ASSERT_MEM_EQ(dump_buf, flash, TEST_FLASH_SIZE);
    free(dump_buf);

    char *argv_verify[] = {
        "hisispi.efi", "verify", "-i", (char *)dump_path, "-q"
    };
    ASSERT_EQ(hisispi_run(5, argv_verify), 0);

    /* Read + verify unaligned sub-range (allowed for read/verify) */
    char *argv_read_slice[] = {
        "hisispi.efi", "read", "--offset", "0x123", "--length", "300",
        "-o", (char *)slice_path, "-q"
    };
    ASSERT_EQ(hisispi_run(9, argv_read_slice), 0);

    char *argv_verify_slice[] = {
        "hisispi.efi", "verify", "--offset", "0x123", "-i", (char *)slice_path, "-q"
    };
    ASSERT_EQ(hisispi_run(7, argv_verify_slice), 0);

    /* Flip 1 byte in flash and confirm verify catches the mismatch */
    flash[0x3456u] ^= 0x01u;
    ASSERT_NE(hisispi_run(5, argv_verify), 0);

    remove(dump_path);
    remove(slice_path);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
}

static void test_hisispi_write_safety_guardrails(void) {
    const char *in_path = "/tmp/hisispi_t_guard_in.bin";
    const char *unaligned_path = "/tmp/hisispi_t_guard_unaligned.bin";
    remove(in_path);
    remove(unaligned_path);

    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(TEST_FLASH_SIZE, 0xAAu);

    uint8_t *data = (uint8_t *)malloc(2u * TEST_BLOCK_SIZE);
    ASSERT_NOT_NULL(data);
    memset(data, 0x55, 2u * TEST_BLOCK_SIZE);
    write_test_file(in_path, data, 2u * TEST_BLOCK_SIZE);
    write_test_file(unaligned_path, data, TEST_BLOCK_SIZE + 1u);
    free(data);

    /* 1) Missing safety flag -> refused, 0 writes */
    char *argv_no_flag[] = {
        "hisispi.efi", "write", "-i", (char *)in_path, "-q"
    };
    ASSERT_NE(hisispi_run(5, argv_no_flag), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    /* 2) Non-64KiB-aligned offset (4 KiB) -> refused even with safety flag, 0 writes */
    char *argv_bad_off[] = {
        "hisispi.efi", "write", "-i", (char *)in_path,
        "--offset", "0x1000", TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_NE(hisispi_run(8, argv_bad_off), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    /* 3) Non-64KiB-aligned length -> refused even with safety flag, 0 writes */
    char *argv_bad_len[] = {
        "hisispi.efi", "write", "-i", (char *)unaligned_path,
        "--length", "65537", TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_NE(hisispi_run(8, argv_bad_len), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    /* 4) --dry-run succeeds WITHOUT safety flag and does 0 writes */
    char *argv_dry[] = {
        "hisispi.efi", "write", "-i", (char *)in_path, "--dry-run", "-q"
    };
    ASSERT_EQ(hisispi_run(6, argv_dry), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    /* 5) Interactive confirmation rejects "NO\r" -> aborts, 0 writes */
    mock_conin_push_string("NO\r");
    char *argv_write[] = {
        "hisispi.efi", "write", "-i", (char *)in_path, TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_NE(hisispi_run(6, argv_write), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    /* 6) Interactive confirmation rejects "YES\rNO\r" -> aborts, 0 writes */
    mock_conin_push_string("YES\rNO\r");
    ASSERT_NE(hisispi_run(6, argv_write), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    /* 7) Interactive confirmation aborts on Ctrl-C */
    mock_conin_push_string("\x03");
    ASSERT_NE(hisispi_run(6, argv_write), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    remove(in_path);
    remove(unaligned_path);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
}

static void test_hisispi_write_success_backup_and_verify_fail(void) {
    const char *in_path = "/tmp/hisispi_t_wr_in.bin";
    const char *bak_path = "/tmp/hisispi_t_wr_bak.bin";
    remove(in_path);
    remove(bak_path);

    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(TEST_FLASH_SIZE, 0x00u);

    size_t flash_sz = 0;
    uint8_t *flash = mock_spi_buf(&flash_sz);
    ASSERT_NOT_NULL(flash);
    for (size_t i = 0; i < flash_sz; i++) {
        flash[i] = (uint8_t)((i * 11u + 3u) & 0xFFu);
    }

    const size_t write_off = TEST_BLOCK_SIZE;
    const size_t write_len = 2u * TEST_BLOCK_SIZE;

    uint8_t *orig_region = (uint8_t *)malloc(write_len);
    uint8_t *new_data = (uint8_t *)malloc(write_len);
    uint8_t *bak_data = (uint8_t *)malloc(write_len);
    ASSERT_NOT_NULL(orig_region);
    ASSERT_NOT_NULL(new_data);
    ASSERT_NOT_NULL(bak_data);

    memcpy(orig_region, flash + write_off, write_len);

    for (size_t i = 0; i < write_len; i++) {
        new_data[i] = (uint8_t)((i * 29u + 0xA1u) & 0xFFu);
    }
    write_test_file(in_path, new_data, write_len);

    /* Successful write with backup + confirmation */
    mock_conin_push_string("YES\rFLASH\r");
    char *argv_write[] = {
        "hisispi.efi", "write",
        "-i", (char *)in_path,
        "--offset", "64K",
        "--backup", (char *)bak_path,
        TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_EQ(hisispi_run(10, argv_write), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 2u);

    /* Backup file must match original flash bytes */
    read_test_file(bak_path, bak_data, write_len);
    ASSERT_MEM_EQ(bak_data, orig_region, write_len);

    /* Flash bytes at [64K, 192K) must match input file */
    ASSERT_MEM_EQ(flash + write_off, new_data, write_len);

    /* Corrupt write enabled -> mandatory read-back verify must fail */
    mock_spi_set_corrupt_write(true);
    mock_conin_push_string("YES\rFLASH\r");
    char *argv_write_corrupt[] = {
        "hisispi.efi", "write",
        "-i", (char *)in_path,
        "--offset", "64K",
        TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_NE(hisispi_run(8, argv_write_corrupt), 0);

    free(bak_data);
    free(new_data);
    free(orig_region);
    remove(in_path);
    remove(bak_path);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
}

static void test_hisispi_patch_el3_dry_run_and_apply(void) {
    const char *bak_path = "/tmp/hisispi_t_el3_bak.bin";
    remove(bak_path);

    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(TEST_FLASH_SIZE, 0xFFu);

    size_t flash_sz = 0;
    uint8_t *flash = mock_spi_buf(&flash_sz);
    ASSERT_NOT_NULL(flash);
    ASSERT_UINT_EQ(flash_sz, TEST_FLASH_SIZE);

    build_synthetic_fip(flash, flash_sz, 0x10000u);

    uint8_t *orig_flash = (uint8_t *)malloc(TEST_FLASH_SIZE);
    ASSERT_NOT_NULL(orig_flash);
    memcpy(orig_flash, flash, TEST_FLASH_SIZE);

    /* 1) --dry-run succeeds without safety flag, 0 writes, flash untouched */
    char *argv_dry[] = {
        "hisispi.efi", "patch-el3", "--length", "256K", "--dry-run", "-q"
    };
    ASSERT_EQ(hisispi_run(6, argv_dry), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);
    ASSERT_MEM_EQ(flash, orig_flash, TEST_FLASH_SIZE);

    /* 2) Missing safety flag -> fails, 0 writes */
    char *argv_no_flag[] = {
        "hisispi.efi", "patch-el3", "--length", "256K", "-q"
    };
    ASSERT_NE(hisispi_run(5, argv_no_flag), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);
    ASSERT_MEM_EQ(flash, orig_flash, TEST_FLASH_SIZE);

    /* 3) Apply with safety flag + backup + double confirmation */
    mock_conin_push_string("YES\rFLASH\r");
    char *argv_apply[] = {
        "hisispi.efi", "patch-el3",
        "--length", "256K",
        "--backup", (char *)bak_path,
        TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_EQ(hisispi_run(8, argv_apply), 0);

    /* Only the single changed 64 KiB block (1 of 4) should have been written */
    ASSERT_UINT_EQ(mock_spi_write_count(), 1u);

    /* Backup file must match original unpatched flash */
    uint8_t *bak_buf = (uint8_t *)malloc(TEST_FLASH_SIZE);
    ASSERT_NOT_NULL(bak_buf);
    read_test_file(bak_path, bak_buf, TEST_FLASH_SIZE);
    ASSERT_MEM_EQ(bak_buf, orig_flash, TEST_FLASH_SIZE);
    free(bak_buf);

    /* Verify patched flash via patch_bl_verify_image -> 0 */
    patch_bl_report_t report;
    memset(&report, 0, sizeof(report));
    ASSERT_EQ(patch_bl_verify_image(flash, flash_sz, &report), 0);
    ASSERT_UINT_EQ(report.fips_found, 1u);
    ASSERT_UINT_EQ(report.fips_already_patched, 1u);

    free(orig_flash);
    remove(bak_path);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
}

static void build_synthetic_ncl_slot(uint8_t *slot) {
    static const uint8_t sfp_0_10[88] = {
        0x02u, 0x08u, 0x01u, 0x00u, 0xECu, 0x76u, 0x03u, 0x00u,
        0x02u, 0x08u, 0x03u, 0x00u, 0xE0u, 0x70u, 0x03u, 0x00u,
        0x02u, 0x08u, 0x01u, 0x00u, 0xE0u, 0x70u, 0x03u, 0x00u,
        0x02u, 0x08u, 0x01u, 0x00u, 0xE0u, 0x70u, 0x03u, 0x00u,
        0x02u, 0x08u, 0x03u, 0x00u, 0xECu, 0x76u, 0x03u, 0x00u,
        0x02u, 0x08u, 0x01u, 0x00u, 0xECu, 0x76u, 0x03u, 0x00u,
        0x02u, 0x08u, 0x01u, 0x00u, 0xECu, 0x76u, 0x03u, 0x00u,
        0x02u, 0x06u, 0x03u, 0x00u, 0x0Cu, 0x06u, 0x00u, 0x00u,
        0x02u, 0x06u, 0x03u, 0x00u, 0x0Cu, 0x06u, 0x00u, 0x00u,
        0x02u, 0x06u, 0x03u, 0x00u, 0x0Cu, 0x06u, 0x00u, 0x00u,
        0x02u, 0x06u, 0x03u, 0x00u, 0x0Cu, 0x06u, 0x00u, 0x00u,
    };
    static const uint8_t sfp_25g_unp[56] = {
        0x02u, 0x05u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    };
    static const uint8_t sfp_18_22[40] = {
        0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
        0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
        0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
        0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
        0x02u, 0x03u, 0x03u, 0x00u, 0x03u, 0x00u, 0x00u, 0x00u,
    };
    static const uint8_t sfp_fb_unp[8] = {
        0x02u, 0x03u, 0x03u, 0x00u, 0x0Fu, 0x00u, 0x00u, 0x00u,
    };

    memset(slot, 0x00, PATCH_NCL_DATA_SIZE);
    memset(slot + PATCH_NCL_DATA_SIZE, 0xFF, PATCH_NCL_SLOT_SIZE - PATCH_NCL_DATA_SIZE);
    slot[0] = 0x18u;
    slot[PATCH_NCL_PORT0_TC_COUNT_OFF] = 0x04u;
    slot[PATCH_NCL_PORT0_TQP_DESC_OFF + 1u] = 0x04u; /* 0x0400 */
    slot[PATCH_NCL_PORT0_PHY_ADDR_OFF] = PATCH_NCL_PHY_NONE;
    slot[PATCH_NCL_PORT0_MEDIA_TYPE_OFF] = PATCH_NCL_MEDIA_FIBER;
    slot[PATCH_NCL_PORT0_RX_BUF_LEN_OFF + 1u] = 0x08u; /* 0x0800 */
    slot[PATCH_NCL_PORT0_DEF_SPEED_OFF] = PATCH_NCL_SPEED_DEFAULT_10G;
    slot[PATCH_NCL_PORT0_SPEED_ABIL_OFF] = 0x03u;
    slot[PATCH_NCL_SERDES_EQ_MODE0_OFF] = PATCH_NCL_SERDES_EQ_MODE_CABLE;
    slot[PATCH_NCL_SERDES_EQ_GRP4_25G_W2] = 0xFEu;
    slot[PATCH_NCL_SERDES_EQ_GRP4_25G_W2 + 1u] = 0x01u;
    slot[PATCH_NCL_SERDES_EQ_GRP4_25G_W2 + 2u] = 0x6Eu;
    memcpy(slot + PATCH_NCL_SFP_MAC0_ENTRIES_OFF, sfp_0_10, sizeof(sfp_0_10));
    memcpy(slot + PATCH_NCL_SFP_MAC0_25G_OFF, sfp_25g_unp, sizeof(sfp_25g_unp));
    memcpy(slot + PATCH_NCL_SFP_MAC0_18_22_OFF, sfp_18_22, sizeof(sfp_18_22));
    memcpy(slot + PATCH_NCL_SFP_MAC0_FALLBACK_OFF, sfp_fb_unp, sizeof(sfp_fb_unp));
}

static void build_synthetic_s10_ncl_slot(uint8_t *slot) {
    static const uint8_t sfp_0_10[88] = {
        0x02u, 0x08u, 0x01u, 0x00u, 0xECu, 0x76u, 0x03u, 0x00u,
        0x02u, 0x08u, 0x03u, 0x00u, 0xE0u, 0x70u, 0x03u, 0x00u,
        0x02u, 0x08u, 0x01u, 0x00u, 0xE0u, 0x70u, 0x03u, 0x00u,
        0x02u, 0x08u, 0x01u, 0x00u, 0xE0u, 0x70u, 0x03u, 0x00u,
        0x02u, 0x08u, 0x03u, 0x00u, 0xECu, 0x76u, 0x03u, 0x00u,
        0x02u, 0x08u, 0x01u, 0x00u, 0xECu, 0x76u, 0x03u, 0x00u,
        0x02u, 0x08u, 0x01u, 0x00u, 0xECu, 0x76u, 0x03u, 0x00u,
        0x02u, 0x06u, 0x03u, 0x00u, 0x0Cu, 0x06u, 0x00u, 0x00u,
        0x02u, 0x06u, 0x03u, 0x00u, 0x0Cu, 0x06u, 0x00u, 0x00u,
        0x02u, 0x06u, 0x03u, 0x00u, 0x0Cu, 0x06u, 0x00u, 0x00u,
        0x02u, 0x06u, 0x03u, 0x00u, 0x0Cu, 0x06u, 0x00u, 0x00u,
    };
    static const uint8_t sfp_25g_unp[56] = {
        0x02u, 0x05u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    };
    static const uint8_t sfp_18_22[40] = {
        0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
        0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
        0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
        0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
        0x02u, 0x03u, 0x03u, 0x00u, 0x03u, 0x00u, 0x00u, 0x00u,
    };
    static const uint8_t sfp_10g_unp[32] = {
        0x02u, 0x04u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x04u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x04u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x04u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    };
    static const uint8_t sfp_s10_fb_unp[8] = {
        0x02u, 0x03u, 0x03u, 0x00u, 0x03u, 0x00u, 0x00u, 0x00u,
    };

    memset(slot, 0x00, PATCH_NCL_DATA_SIZE);
    memset(slot + PATCH_NCL_DATA_SIZE, 0xFF, PATCH_NCL_SLOT_SIZE - PATCH_NCL_DATA_SIZE);
    slot[0] = 0x18u;
    /* Port 0: Copper */
    slot[PATCH_NCL_PORT0_TC_COUNT_OFF] = 0x01u;
    write_le16(slot + PATCH_NCL_PORT0_TQP_DESC_OFF, PATCH_NCL_TQP_DESC_EXPECTED);
    slot[PATCH_NCL_PORT0_PHY_ADDR_OFF] = 0x03u;
    slot[PATCH_NCL_PORT0_MEDIA_TYPE_OFF] = PATCH_NCL_MEDIA_COPPER;
    write_le16(slot + PATCH_NCL_PORT0_RX_BUF_LEN_OFF, PATCH_NCL_RX_BUF_LEN_EXPECTED);
    slot[PATCH_NCL_PORT0_DEF_SPEED_OFF] = PATCH_NCL_SPEED_DEFAULT_1G;
    write_le16(slot + PATCH_NCL_PORT0_SPEED_ABIL_OFF, 0x00C1u);
    /* Port 1: Fiber (MAC 2) */
    slot[PATCH_NCL_PORT1_TC_COUNT_OFF] = 0x01u;
    write_le16(slot + PATCH_NCL_PORT1_TQP_DESC_OFF, PATCH_NCL_TQP_DESC_EXPECTED);
    slot[PATCH_NCL_PORT1_PHY_ADDR_OFF] = PATCH_NCL_PHY_NONE;
    slot[PATCH_NCL_PORT1_MEDIA_TYPE_OFF] = PATCH_NCL_MEDIA_FIBER;
    write_le16(slot + PATCH_NCL_PORT1_RX_BUF_LEN_OFF, PATCH_NCL_RX_BUF_LEN_EXPECTED);
    slot[PATCH_NCL_PORT1_DEF_SPEED_OFF] = PATCH_NCL_SPEED_DEFAULT_1G;
    write_le16(slot + PATCH_NCL_PORT1_SPEED_ABIL_OFF, PATCH_NCL_SPEED_ABIL_1G_BIT);
    /* SerDes EQ */
    write_le32(slot + PATCH_NCL_SERDES_EQ_MODE0_OFF, PATCH_NCL_SERDES_EQ_MODE_PER_PORT);
    write_le32(slot + PATCH_NCL_SERDES_EQ_MODE2_OFF, PATCH_NCL_SERDES_EQ_MODE_PER_PORT);
    write_le32(slot + PATCH_NCL_SERDES_EQ_GRP4_25G_W2, 0x006E01FEu);
    write_le32(slot + PATCH_NCL_SERDES_EQ_GRP6_25G_W2, 0x006E01FEu);
    /* MAC 0 anchors (inactive hdr=0) */
    memcpy(slot + PATCH_NCL_SFP_MAC0_ENTRIES_OFF, sfp_0_10, sizeof(sfp_0_10));
    memcpy(slot + PATCH_NCL_SFP_MAC0_18_22_OFF, sfp_18_22, sizeof(sfp_18_22));
    /* MAC 2 active table */
    write_le32(slot + PATCH_NCL_SFP_MAC2_TABLE_OFF, PATCH_NCL_SFP_HDR_ACTIVE);
    memcpy(slot + PATCH_NCL_SFP_MAC2_ENTRIES_OFF, sfp_0_10, sizeof(sfp_0_10));
    memcpy(slot + PATCH_NCL_SFP_MAC2_25G_OFF, sfp_25g_unp, sizeof(sfp_25g_unp));
    memcpy(slot + PATCH_NCL_SFP_MAC2_10G_OFF, sfp_10g_unp, sizeof(sfp_10g_unp));
    memcpy(slot + PATCH_NCL_SFP_MAC2_22_OFF, sfp_18_22 + 32u, 8u);
    memcpy(slot + PATCH_NCL_SFP_MAC2_FALLBACK_OFF, sfp_s10_fb_unp, sizeof(sfp_s10_fb_unp));
}

static void test_hisispi_patch_ncl_dry_run_and_apply(void) {
    const char *bak_path = "/tmp/hisispi_t_ncl_bak.bin";
    remove(bak_path);

    /* --no-pll1 only needs the 256 KiB NCL region [0x480000..0x4C0000), fast! */
    const size_t ncl_flash_sz = PATCH_NCL_MIN_IMAGE_SIZE;
    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(ncl_flash_sz, 0xFFu);

    size_t flash_sz = 0;
    uint8_t *flash = mock_spi_buf(&flash_sz);
    ASSERT_NOT_NULL(flash);
    ASSERT_UINT_EQ(flash_sz, ncl_flash_sz);

    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        build_synthetic_ncl_slot(flash + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE);
    }

    uint8_t *orig_ncl = (uint8_t *)malloc(PATCH_NCL_REGION_SIZE);
    ASSERT_NOT_NULL(orig_ncl);
    memcpy(orig_ncl, flash + PATCH_NCL_REGION_OFFSET, PATCH_NCL_REGION_SIZE);

    /* 1) --no-pll1 --dry-run succeeds without safety flag, 0 writes, flash untouched */
    char *argv_dry[] = { "hisispi.efi", "patch-ncl", "--no-pll1", "--dry-run", "-q" };
    ASSERT_EQ(hisispi_run(5, argv_dry), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);
    ASSERT_MEM_EQ(flash + PATCH_NCL_REGION_OFFSET, orig_ncl, PATCH_NCL_REGION_SIZE);

    /* 2) Missing safety flag -> fails, 0 writes */
    char *argv_no_flag[] = { "hisispi.efi", "patch-ncl", "--no-pll1", "-q" };
    ASSERT_NE(hisispi_run(4, argv_no_flag), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    /* 3) Apply --no-pll1 with safety flag + backup + double confirmation (256 KiB NCL region only) */
    mock_conin_push_string("YES\rFLASH\r");
    char *argv_apply[] = {
        "hisispi.efi", "patch-ncl", "--no-pll1",
        "--backup", (char *)bak_path,
        TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_EQ(hisispi_run(7, argv_apply), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 4u);

    /* Backup file must match original 256 KiB NCL region */
    uint8_t *bak_buf = (uint8_t *)malloc(PATCH_NCL_REGION_SIZE);
    ASSERT_NOT_NULL(bak_buf);
    read_test_file(bak_path, bak_buf, PATCH_NCL_REGION_SIZE);
    ASSERT_MEM_EQ(bak_buf, orig_ncl, PATCH_NCL_REGION_SIZE);
    free(bak_buf);

    /* Verify patched flash via patch_ncl_verify_image_opts(--no-pll1) -> 0 */
    patch_ncl_options_t ncl_only = { .no_pll1 = true };
    patch_ncl_report_t report;
    memset(&report, 0, sizeof(report));
    ASSERT_EQ(patch_ncl_verify_image_opts(flash, flash_sz, &ncl_only, &report), 0);
    ASSERT_UINT_EQ(report.slots_found, 4u);
    ASSERT_UINT_EQ(report.slots_already_patched, 4u);

    free(orig_ncl);
    remove(bak_path);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
}

static void test_hisispi_patch_ncl_pll1_only_and_verify(void) {
    const size_t full_flash_sz = 16u * 1024u * 1024u;
    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(full_flash_sz, 0xFFu);

    size_t flash_sz = 0;
    uint8_t *flash = mock_spi_buf(&flash_sz);
    ASSERT_NOT_NULL(flash);
    ASSERT_UINT_EQ(flash_sz, full_flash_sz);

    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        build_synthetic_ncl_slot(flash + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE);
    }
    emit_fv00_pll1_fixture(flash, 0x800000u, 0x60000u);

    uint8_t *orig_ncl = (uint8_t *)malloc(PATCH_NCL_REGION_SIZE);
    ASSERT_NOT_NULL(orig_ncl);
    memcpy(orig_ncl, flash + PATCH_NCL_REGION_OFFSET, PATCH_NCL_REGION_SIZE);

    /* 1) --verify --pll1-only returns 1 (unpatched), 0 writes */
    char *argv_v1[] = { "hisispi.efi", "patch-ncl", "--verify", "--pll1-only", "-q" };
    ASSERT_EQ(hisispi_run(5, argv_v1), 1);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    /* 2) Mutual exclusion: --pll1-only + --default-speed-25g rejected */
    char *argv_bad[] = {
        "hisispi.efi", "patch-ncl", "--pll1-only", "--default-speed-25g", "--dry-run", "-q"
    };
    ASSERT_NE(hisispi_run(6, argv_bad), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    /* 3) --pll1-only --dry-run succeeds, 0 writes */
    char *argv_dry[] = { "hisispi.efi", "patch-ncl", "--pll1-only", "--dry-run", "-q" };
    ASSERT_EQ(hisispi_run(5, argv_dry), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    /* 4) Apply --pll1-only: MUST erase/write strictly 1 single 64 KiB block (0x800000)! */
    mock_conin_push_string("YES\rFLASH\r");
    char *argv_apply[] = {
        "hisispi.efi", "patch-ncl", "--pll1-only", TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_EQ(hisispi_run(5, argv_apply), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 1u);

    /* NCL must remain completely untouched. */
    ASSERT_MEM_EQ(flash + PATCH_NCL_REGION_OFFSET, orig_ncl, PATCH_NCL_REGION_SIZE);

    /* 5) --verify --pll1-only now returns 0, while --no-pll1 and default --verify still return 1. */
    ASSERT_EQ(hisispi_run(5, argv_v1), 0);
    char *argv_vncl[] = { "hisispi.efi", "patch-ncl", "--verify", "--no-pll1", "-q" };
    ASSERT_EQ(hisispi_run(5, argv_vncl), 1);
    char *argv_vdef[] = { "hisispi.efi", "patch-ncl", "--verify", "-q" };
    ASSERT_EQ(hisispi_run(4, argv_vdef), 1);

    free(orig_ncl);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
}

static void test_hisispi_patch_ncl_default_s10_and_dual_fv(void) {
    const size_t full_flash_sz = 16u * 1024u * 1024u;
    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(full_flash_sz, 0xFFu);

    size_t flash_sz = 0;
    uint8_t *flash = mock_spi_buf(&flash_sz);
    ASSERT_NOT_NULL(flash);

    /* Case A: D920L11 4 NCL slots + single FV00 at 0x800000, DEFAULT (no --nic-pll1-2g needed!) -> 5 blocks! */
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        build_synthetic_ncl_slot(flash + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE);
    }
    emit_fv00_pll1_fixture(flash, 0x800000u, 0x60000u);

    char *argv_vdef[] = { "hisispi.efi", "patch-ncl", "--verify", "-q" };
    ASSERT_EQ(hisispi_run(4, argv_vdef), 1);

    mock_conin_push_string("YES\rFLASH\r");
    char *argv_apply_def[] = {
        "hisispi.efi", "patch-ncl", TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_EQ(hisispi_run(4, argv_apply_def), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 5u); /* 4 NCL blocks + 1 FV00 block */
    ASSERT_EQ(hisispi_run(4, argv_vdef), 0);

    /* Case B: D920S10 1 NCL slot (MAC 2) + single FV00 at 0x800000, DEFAULT -> strictly 2 blocks! */
    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(full_flash_sz, 0xFFu);
    flash = mock_spi_buf(&flash_sz);
    ASSERT_NOT_NULL(flash);

    build_synthetic_s10_ncl_slot(flash + PATCH_NCL_REGION_OFFSET);
    emit_fv00_pll1_fixture(flash, 0x800000u, 0x60000u);

    ASSERT_EQ(hisispi_run(4, argv_vdef), 1);
    mock_conin_push_string("YES\rFLASH\r");
    ASSERT_EQ(hisispi_run(4, argv_apply_def), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 2u); /* 1 S10 NCL slot + 1 FV00 block */
    ASSERT_EQ(hisispi_run(4, argv_vdef), 0);

    /* Case B2: D920S10 with --no-pll1 -> strictly 1 block written (0x480000), FV00 untouched! */
    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(full_flash_sz, 0xFFu);
    flash = mock_spi_buf(&flash_sz);
    ASSERT_NOT_NULL(flash);

    build_synthetic_s10_ncl_slot(flash + PATCH_NCL_REGION_OFFSET);
    emit_fv00_pll1_fixture(flash, 0x800000u, 0x60000u);

    char *argv_vnop[] = { "hisispi.efi", "patch-ncl", "--verify", "--no-pll1", "-q" };
    ASSERT_EQ(hisispi_run(5, argv_vnop), 1);
    mock_conin_push_string("YES\rFLASH\r");
    char *argv_apply_nop[] = {
        "hisispi.efi", "patch-ncl", "--no-pll1", TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_EQ(hisispi_run(5, argv_apply_nop), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 1u);
    ASSERT_EQ(hisispi_run(5, argv_vnop), 0);
    ASSERT_EQ(hisispi_run(4, argv_vdef), 1); /* FV00 still unpatched */

    /* Case C: Copper-only NCL + dual FV00 at 0x800000 and 0xC00000 -> strictly 2 blocks written! */
    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(full_flash_sz, 0xFFu);
    flash = mock_spi_buf(&flash_sz);
    ASSERT_NOT_NULL(flash);

    uint8_t *s0 = flash + PATCH_NCL_REGION_OFFSET;
    build_synthetic_ncl_slot(s0);
    s0[PATCH_NCL_PORT0_PHY_ADDR_OFF] = 0x01u;
    s0[PATCH_NCL_PORT0_MEDIA_TYPE_OFF] = PATCH_NCL_MEDIA_COPPER;
    s0[PATCH_NCL_PORT0_DEF_SPEED_OFF] = PATCH_NCL_SPEED_DEFAULT_1G;
    write_le16(s0 + PATCH_NCL_PORT0_SPEED_ABIL_OFF, 0x00C1u);

    emit_fv00_pll1_fixture(flash, 0x800000u, 0xA0000u);
    emit_fv00_pll1_fixture(flash, 0xC00000u, 0xA0000u);

    char *argv_v2g[] = { "hisispi.efi", "patch-ncl", "--verify", "--nic-pll1-2g", "-q" };
    char *argv_apply_2g[] = {
        "hisispi.efi", "patch-ncl", "--nic-pll1-2g", TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_EQ(hisispi_run(5, argv_v2g), 1);
    mock_conin_push_string("YES\rFLASH\r");
    ASSERT_EQ(hisispi_run(5, argv_apply_2g), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 2u); /* 0x800000 and 0xC00000 only */
    ASSERT_EQ(hisispi_run(5, argv_v2g), 0);
    ASSERT_EQ(hisispi_run(4, argv_vdef), 0);

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
}

static void test_hisispi_backup_protections_and_failures(void) {
    const char *in_path = "/tmp/hisispi_t_bakprot_in.bin";
    const char *existing_bak = "/tmp/hisispi_t_bakprot_existing.bin";
    const char *bad_bak = "/tmp/hisispi_nonexistent_dir_xyz/bak.bin";
    const char *sentinel = "DO-NOT-OVERWRITE-BACKUP-SENTINEL";
    const size_t sentinel_len = strlen(sentinel);

    remove(in_path);
    remove(existing_bak);
    write_test_file(existing_bak, (const uint8_t *)sentinel, sentinel_len);

    uint8_t *in_data = (uint8_t *)malloc(TEST_BLOCK_SIZE);
    ASSERT_NOT_NULL(in_data);
    memset(in_data, 0x42, TEST_BLOCK_SIZE);
    write_test_file(in_path, in_data, TEST_BLOCK_SIZE);
    free(in_data);

    /* 1) write --backup refuses existing file without deleting/truncating it, 0 SPI writes */
    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(TEST_FLASH_SIZE, 0xAAu);

    mock_conin_push_string("YES\rFLASH\r");
    char *argv_wr_exists[] = {
        "hisispi.efi", "write", "-i", (char *)in_path,
        "--backup", (char *)existing_bak, TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_NE(hisispi_run(8, argv_wr_exists), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    uint8_t check_buf[64];
    read_test_file(existing_bak, check_buf, sentinel_len);
    ASSERT_MEM_EQ(check_buf, sentinel, sentinel_len);

    /* 2) patch-el3 --backup refuses existing file and leaves it intact, 0 SPI writes */
    size_t flash_sz = 0;
    uint8_t *flash = mock_spi_buf(&flash_sz);
    ASSERT_NOT_NULL(flash);
    build_synthetic_fip(flash, flash_sz, 0x10000u);

    mock_conin_push_string("YES\rFLASH\r");
    char *argv_el3_exists[] = {
        "hisispi.efi", "patch-el3", "--length", "256K",
        "--backup", (char *)existing_bak, TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_NE(hisispi_run(8, argv_el3_exists), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);
    read_test_file(existing_bak, check_buf, sentinel_len);
    ASSERT_MEM_EQ(check_buf, sentinel, sentinel_len);

    /* 3) patch-ncl --backup refuses existing file AND fails on bad path, 0 SPI writes */
    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(PATCH_NCL_MIN_IMAGE_SIZE, 0xFFu);
    flash = mock_spi_buf(&flash_sz);
    ASSERT_NOT_NULL(flash);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        build_synthetic_ncl_slot(flash + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE);
    }

    mock_conin_push_string("YES\rFLASH\r");
    char *argv_ncl_exists[] = {
        "hisispi.efi", "patch-ncl", "--no-pll1",
        "--backup", (char *)existing_bak, TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_NE(hisispi_run(7, argv_ncl_exists), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);
    read_test_file(existing_bak, check_buf, sentinel_len);
    ASSERT_MEM_EQ(check_buf, sentinel, sentinel_len);

    mock_conin_push_string("YES\rFLASH\r");
    char *argv_ncl_badbak[] = {
        "hisispi.efi", "patch-ncl", "--no-pll1",
        "--backup", (char *)bad_bak, TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_NE(hisispi_run(7, argv_ncl_badbak), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    /* 4) Confirmation abort (NO) on patch-ncl -> 0 SPI writes */
    mock_conin_push_string("NO\r");
    char *argv_ncl_apply[] = {
        "hisispi.efi", "patch-ncl", "--no-pll1", TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_NE(hisispi_run(5, argv_ncl_apply), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);

    /* 5) Flash read-back verify failure on patch-ncl when SPI corrupts writes */
    mock_spi_set_corrupt_write(true);
    mock_conin_push_string("YES\rFLASH\r");
    ASSERT_NE(hisispi_run(5, argv_ncl_apply), 0);

    remove(in_path);
    remove(existing_bak);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
}

static void test_hisispi_cli_validation_verify_codes_and_offset0(void) {
    const size_t full_flash_sz = 16u * 1024u * 1024u;
    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(full_flash_sz, 0xFFu);

    /* 1) Reject -i/-o on patch-ncl and patch-el3 */
    char *argv_ncl_in[] = { "hisispi.efi", "patch-ncl", "-i", "in.bin", "--dry-run", "-q" };
    ASSERT_EQ(hisispi_run(6, argv_ncl_in), 1);
    char *argv_ncl_out[] = { "hisispi.efi", "patch-ncl", "-o", "out.bin", "--dry-run", "-q" };
    ASSERT_EQ(hisispi_run(6, argv_ncl_out), 1);
    char *argv_ncl_vin[] = { "hisispi.efi", "patch-ncl", "--verify", "-i", "in.bin", "-q" };
    ASSERT_EQ(hisispi_run(6, argv_ncl_vin), 2);
    char *argv_el3_in[] = { "hisispi.efi", "patch-el3", "-i", "in.bin", "--dry-run", "-q" };
    ASSERT_EQ(hisispi_run(6, argv_el3_in), 1);
    char *argv_el3_out[] = { "hisispi.efi", "patch-el3", "-o", "out.bin", "--dry-run", "-q" };
    ASSERT_EQ(hisispi_run(6, argv_el3_out), 1);

    /* 2) Reject --backup combined with --verify -> exit 2 */
    char *argv_v_bak[] = {
        "hisispi.efi", "patch-ncl", "--verify", "--backup", "/tmp/x.bin", "-q"
    };
    ASSERT_EQ(hisispi_run(6, argv_v_bak), 2);

    /* 2b) Reject contradictory PLL1 option combinations */
    char *argv_conf1[] = { "hisispi.efi", "patch-ncl", "--no-pll1", "--pll1-only", "--dry-run", "-q" };
    ASSERT_EQ(hisispi_run(6, argv_conf1), 1);
    char *argv_conf2[] = { "hisispi.efi", "patch-ncl", "--no-pll1", "--nic-pll1-2g", "--dry-run", "-q" };
    ASSERT_EQ(hisispi_run(6, argv_conf2), 1);
    char *argv_conf3[] = { "hisispi.efi", "patch-ncl", "--verify", "--no-pll1", "--pll1-only", "-q" };
    ASSERT_EQ(hisispi_run(6, argv_conf3), 2);
    char *argv_conf4[] = { "hisispi.efi", "patch-ncl", "--verify", "--ncl-only", "--nic-pll1-2g", "-q" };
    ASSERT_EQ(hisispi_run(6, argv_conf4), 2);
    char *argv_nopll_read[] = { "hisispi.efi", "read", "--no-pll1", "-q" };
    ASSERT_EQ(hisispi_run(4, argv_nopll_read), 1);

    /* 3) CLI parse errors with --verify anywhere in argv -> exit 2 */
    char *argv_v_unk[] = { "hisispi.efi", "patch-ncl", "--bogus-flag", "--verify", "-q" };
    ASSERT_EQ(hisispi_run(5, argv_v_unk), 2);
    char *argv_v_badoff[] = { "hisispi.efi", "patch-ncl", "--offset", "notanumber", "--verify", "-q" };
    ASSERT_EQ(hisispi_run(6, argv_v_badoff), 2);
    char *argv_v_arg[] = { "hisispi.efi", "patch-ncl", "--verify=1", "-q" };
    ASSERT_EQ(hisispi_run(4, argv_v_arg), 2);
    char *argv_v_nosub[] = { "hisispi.efi", "--verify", "-q" };
    ASSERT_EQ(hisispi_run(3, argv_v_nosub), 2);
    char *argv_v_read[] = { "hisispi.efi", "read", "--verify", "-q" };
    ASSERT_EQ(hisispi_run(4, argv_v_read), 2);

    /* 4) Non-Hi1620 MIDR with --verify -> exit 2 */
    mock_set_midr_el1(0x410fd083ULL);
    char *argv_v_midr[] = { "hisispi.efi", "patch-ncl", "--verify", "-q" };
    ASSERT_EQ(hisispi_run(4, argv_v_midr), 2);
    mock_set_midr_el1(HI1620_MIDR_VALUE);

    /* 5) patch-ncl --nic-pll1-2g --offset 0 without --length scans full [0, 16M) incl. dual FV */
    size_t flash_sz = 0;
    uint8_t *flash = mock_spi_buf(&flash_sz);
    ASSERT_NOT_NULL(flash);
    uint8_t *s0 = flash + PATCH_NCL_REGION_OFFSET;
    build_synthetic_ncl_slot(s0);
    s0[PATCH_NCL_PORT0_PHY_ADDR_OFF] = 0x01u;
    s0[PATCH_NCL_PORT0_MEDIA_TYPE_OFF] = PATCH_NCL_MEDIA_COPPER;
    s0[PATCH_NCL_PORT0_DEF_SPEED_OFF] = PATCH_NCL_SPEED_DEFAULT_1G;
    write_le16(s0 + PATCH_NCL_PORT0_SPEED_ABIL_OFF, 0x00C1u);

    emit_fv00_pll1_fixture(flash, 0x800000u, 0xA0000u);
    emit_fv00_pll1_fixture(flash, 0xC00000u, 0xA0000u);

    char *argv_v_off0[] = {
        "hisispi.efi", "patch-ncl", "--verify", "--nic-pll1-2g", "--offset", "0", "-q"
    };
    ASSERT_EQ(hisispi_run(7, argv_v_off0), 1);

    mock_conin_push_string("YES\rFLASH\r");
    char *argv_apply_off0[] = {
        "hisispi.efi", "patch-ncl", "--nic-pll1-2g", "--offset", "0", TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_EQ(hisispi_run(7, argv_apply_off0), 0);
    /* Both 0x800000 and 0xC00000 FV00 blocks must be patched! */
    ASSERT_UINT_EQ(mock_spi_write_count(), 2u);
    ASSERT_EQ(hisispi_run(7, argv_v_off0), 0);

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
}

static void test_hisispi_combined_patch_el3_and_patch_ncl_16m(void) {
    const size_t full_flash_sz = 16u * 1024u * 1024u;
    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(full_flash_sz, 0xFFu);

    size_t flash_sz = 0;
    uint8_t *flash = mock_spi_buf(&flash_sz);
    ASSERT_NOT_NULL(flash);
    ASSERT_UINT_EQ(flash_sz, full_flash_sz);

    /* Populate FIP/BL31 at 0x100000, 4 L11 NCL slots at 0x480000, dual FV00 at 0x800000 & 0xC00000 */
    build_synthetic_fip(flash, flash_sz, 0x100000u);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        build_synthetic_ncl_slot(flash + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE);
    }
    emit_fv00_pll1_fixture(flash, 0x800000u, 0xA0000u);
    emit_fv00_pll1_fixture(flash, 0xC00000u, 0xA0000u);

    /* 1) Apply patch-el3 over full 16 MiB flash -> 1 block written */
    mock_conin_push_string("YES\rFLASH\r");
    char *argv_el3[] = { "hisispi.efi", "patch-el3", TEST_SAFETY_FLAG, "-q" };
    ASSERT_EQ(hisispi_run(4, argv_el3), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 1u);

    /* 2) Apply default patch-ncl (NCL + FV00 PLL1 on by default!) -> 4 NCL + 2 FV00 = 6 blocks written (total 7) */
    mock_conin_push_string("YES\rFLASH\r");
    char *argv_ncl[] = {
        "hisispi.efi", "patch-ncl", TEST_SAFETY_FLAG, "-q"
    };
    ASSERT_EQ(hisispi_run(4, argv_ncl), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 7u);

    /* 3) Verify BOTH EL3 and NCL+PLL1 independently pass */
    patch_bl_report_t bl_rep;
    memset(&bl_rep, 0, sizeof(bl_rep));
    ASSERT_EQ(patch_bl_verify_image(flash, flash_sz, &bl_rep), 0);
    ASSERT_UINT_EQ(bl_rep.fips_found, 1u);
    ASSERT_UINT_EQ(bl_rep.fips_already_patched, 1u);

    char *argv_v[] = { "hisispi.efi", "patch-ncl", "--verify", "-q" };
    ASSERT_EQ(hisispi_run(4, argv_v), 0);

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
}

static void test_hisispi_legacy_dac_an_on_upgrade_and_imp_warning(void) {
    static const uint8_t sfp_25g_legacy_an[56] = {
        0x01u, 0x05u, 0x01u, 0x00u, 0xFCu, 0x01u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x03u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x01u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x01u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x03u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x01u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
        0x02u, 0x05u, 0x01u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
    };
    static const uint8_t sfp_25g_an_off[8] = {
        0x02u, 0x05u, 0x01u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
    };
    static const uint8_t sfp_18_22[40] = {
        0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
        0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
        0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
        0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
        0x02u, 0x03u, 0x03u, 0x00u, 0x03u, 0x00u, 0x00u, 0x00u,
    };
    static const uint8_t sfp_fb_patched[8] = {
        0x02u, 0x05u, 0x01u, 0x00u, 0xFFu, 0x01u, 0x00u, 0x00u,
    };
    static const uint8_t imp_s10_stub[PATCH_NCL_IMP_CGE_STUB_SIZE] = {
        0x00u, 0x20u, 0x70u, 0x47u, 0xFCu, 0xE7u, 0x00u, 0xBFu, 0x00u, 0x20u, 0x70u, 0x47u,
    };
    static const uint8_t imp_l11_real[PATCH_NCL_IMP_CGE_STUB_SIZE] = {
        0x06u, 0x22u, 0x04u, 0x2Fu, 0x03u, 0xEAu, 0x08u, 0x08u, 0x03u, 0x92u, 0xCCu, 0xD8u,
    };

    const size_t full_flash_sz = 16u * 1024u * 1024u;
    const char *cap_path = "/tmp/test_hisispi_imp_cap.log";
    char cap_buf[4096];

    /* Case 1: Legacy AN-ON [11] upgrade on D920S10 + stubbed IMP 10.01.10T13 warning (never mutates IMP!). */
    mock_uefi_reset();
    mock_set_midr_el1(HI1620_MIDR_VALUE);
    mock_spi_init(full_flash_sz, 0xFFu);

    size_t flash_sz = 0;
    uint8_t *flash = mock_spi_buf(&flash_sz);
    ASSERT_NOT_NULL(flash);

    /* Populate stubbed IMP 10.01.10T13 at 0x400000..0x450000 */
    memset(flash + PATCH_NCL_IMP_REGION_OFFSET, 0x00, PATCH_NCL_IMP_REGION_SIZE);
    memcpy(flash + PATCH_NCL_IMP_VER_OFFSET, "10.01.10T13", 12u);
    memcpy(flash + PATCH_NCL_IMP_CGE_STUB_OFFSET, imp_s10_stub, sizeof(imp_s10_stub));
    uint8_t *orig_imp = (uint8_t *)malloc(PATCH_NCL_IMP_REGION_SIZE);
    ASSERT_NOT_NULL(orig_imp);
    memcpy(orig_imp, flash + PATCH_NCL_IMP_REGION_OFFSET, PATCH_NCL_IMP_REGION_SIZE);

    /* Populate S10 slot with legacy AN-ON entry [11] + already-2G FV00 */
    uint8_t *s10 = flash + PATCH_NCL_REGION_OFFSET;
    build_synthetic_s10_ncl_slot(s10);
    write_le16(s10 + PATCH_NCL_PORT1_SPEED_ABIL_OFF, PATCH_NCL_SPEED_ABIL_1G_10G_25G);
    memcpy(s10 + PATCH_NCL_SFP_MAC2_25G_OFF, sfp_25g_legacy_an, sizeof(sfp_25g_legacy_an));
    memcpy(s10 + PATCH_NCL_SFP_MAC2_10G_OFF, sfp_18_22, PATCH_NCL_SFP_MAC2_10G_LEN);
    memcpy(s10 + PATCH_NCL_SFP_MAC2_FALLBACK_OFF, sfp_fb_patched, sizeof(sfp_fb_patched));
    emit_fv00_pll1_fixture(flash, 0x800000u, 0x60000u);
    write_le32(flash + 0x803000u + 80u + 4u, PATCH_NCL_INSN_MOVK_PD_2G);
    write_le32(flash + 0x803000u + 80u + 28u, PATCH_NCL_INSN_MOVK_PU_2G);

    /* 1a) --verify (non-quiet) returns 1 on legacy AN-ON and emits IMP 10.01.10T13 warning! */
    remove(cap_path);
    fflush(stdout);
    int saved_fd = dup(STDOUT_FILENO);
    ASSERT_TRUE(saved_fd >= 0);
    FILE *cfp = fopen(cap_path, "wb");
    ASSERT_NOT_NULL(cfp);
    ASSERT_TRUE(dup2(fileno(cfp), STDOUT_FILENO) >= 0);
    fclose(cfp);

    char *argv_verify[] = { "hisispi.efi", "patch-ncl", "--verify" };
    int vrc = hisispi_run(3, argv_verify);

    fflush(stdout);
    ASSERT_TRUE(dup2(saved_fd, STDOUT_FILENO) >= 0);
    close(saved_fd);
    memset(cap_buf, 0, sizeof(cap_buf));
    cfp = fopen(cap_path, "rb");
    ASSERT_NOT_NULL(cfp);
    size_t nr = fread(cap_buf, 1u, sizeof(cap_buf) - 1u, cfp);
    cap_buf[nr] = '\0';
    fclose(cfp);

    ASSERT_EQ(vrc, 1);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);
    ASSERT_TRUE(strstr(cap_buf, "WARNING") != NULL);
    ASSERT_TRUE(strstr(cap_buf, "10.01.10T13") != NULL);
    ASSERT_TRUE(strstr(cap_buf, "10.02.11T51") != NULL);
    ASSERT_TRUE(strstr(cap_buf, "0x400000") != NULL);

    /* 1b) --no-pll1 --dry-run (non-quiet) also detects IMP 10.01.10T13 via 44-byte SPI probe! */
    remove(cap_path);
    fflush(stdout);
    saved_fd = dup(STDOUT_FILENO);
    ASSERT_TRUE(saved_fd >= 0);
    cfp = fopen(cap_path, "wb");
    ASSERT_NOT_NULL(cfp);
    ASSERT_TRUE(dup2(fileno(cfp), STDOUT_FILENO) >= 0);
    fclose(cfp);

    char *argv_dry_ncl[] = { "hisispi.efi", "patch-ncl", "--no-pll1", "--dry-run" };
    int drc = hisispi_run(4, argv_dry_ncl);

    fflush(stdout);
    ASSERT_TRUE(dup2(saved_fd, STDOUT_FILENO) >= 0);
    close(saved_fd);
    memset(cap_buf, 0, sizeof(cap_buf));
    cfp = fopen(cap_path, "rb");
    ASSERT_NOT_NULL(cfp);
    nr = fread(cap_buf, 1u, sizeof(cap_buf) - 1u, cfp);
    cap_buf[nr] = '\0';
    fclose(cfp);

    ASSERT_EQ(drc, 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 0u);
    ASSERT_TRUE(strstr(cap_buf, "WARNING") != NULL);
    ASSERT_TRUE(strstr(cap_buf, "10.01.10T13") != NULL);

    /* 1c) Apply default patch-ncl: upgrades strictly 1 NCL block (FV00 & IMP untouched!) */
    mock_conin_push_string("YES\rFLASH\r");
    char *argv_apply[] = { "hisispi.efi", "patch-ncl", TEST_SAFETY_FLAG, "-q" };
    ASSERT_EQ(hisispi_run(4, argv_apply), 0);
    ASSERT_UINT_EQ(mock_spi_write_count(), 1u);
    ASSERT_MEM_EQ(s10 + PATCH_NCL_SFP_MAC2_25G_OFF, sfp_25g_an_off, sizeof(sfp_25g_an_off));
    ASSERT_MEM_EQ(flash + PATCH_NCL_IMP_REGION_OFFSET, orig_imp, PATCH_NCL_IMP_REGION_SIZE);

    /* --verify now returns 0 (IMP warning does NOT fail --verify!) */
    char *argv_verify_q[] = { "hisispi.efi", "patch-ncl", "--verify", "-q" };
    ASSERT_EQ(hisispi_run(4, argv_verify_q), 0);

    /* Case 2: Replace IMP with L11 10.02.11T51 (non-stubbed) -> NO IMP warning! */
    memset(flash + PATCH_NCL_IMP_REGION_OFFSET, 0x00, PATCH_NCL_IMP_REGION_SIZE);
    memcpy(flash + PATCH_NCL_IMP_VER_OFFSET, "10.02.11T51", 12u);
    memcpy(flash + PATCH_NCL_IMP_CGE_STUB_OFFSET, imp_l11_real, sizeof(imp_l11_real));

    remove(cap_path);
    fflush(stdout);
    saved_fd = dup(STDOUT_FILENO);
    ASSERT_TRUE(saved_fd >= 0);
    cfp = fopen(cap_path, "wb");
    ASSERT_NOT_NULL(cfp);
    ASSERT_TRUE(dup2(fileno(cfp), STDOUT_FILENO) >= 0);
    fclose(cfp);

    vrc = hisispi_run(3, argv_verify);

    fflush(stdout);
    ASSERT_TRUE(dup2(saved_fd, STDOUT_FILENO) >= 0);
    close(saved_fd);
    memset(cap_buf, 0, sizeof(cap_buf));
    cfp = fopen(cap_path, "rb");
    ASSERT_NOT_NULL(cfp);
    nr = fread(cap_buf, 1u, sizeof(cap_buf) - 1u, cfp);
    cap_buf[nr] = '\0';
    fclose(cfp);

    ASSERT_EQ(vrc, 0);
    ASSERT_TRUE(strstr(cap_buf, "WARNING") == NULL);
    ASSERT_TRUE(strstr(cap_buf, "10.01.10T13") == NULL);

    free(orig_imp);
    remove(cap_path);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0u);
}

int main(int argc, char **argv) {
    static const test_case_t cases[] = {
        TEST_CASE(test_hisispi_no_args_and_help),
        TEST_CASE(test_hisispi_midr_gate),
        TEST_CASE(test_hisispi_read_and_verify),
        TEST_CASE(test_hisispi_write_safety_guardrails),
        TEST_CASE(test_hisispi_write_success_backup_and_verify_fail),
        TEST_CASE(test_hisispi_patch_el3_dry_run_and_apply),
        TEST_CASE(test_hisispi_patch_ncl_dry_run_and_apply),
        TEST_CASE(test_hisispi_patch_ncl_pll1_only_and_verify),
        TEST_CASE(test_hisispi_patch_ncl_default_s10_and_dual_fv),
        TEST_CASE(test_hisispi_legacy_dac_an_on_upgrade_and_imp_warning),
        TEST_CASE(test_hisispi_backup_protections_and_failures),
        TEST_CASE(test_hisispi_cli_validation_verify_codes_and_offset0),
        TEST_CASE(test_hisispi_combined_patch_el3_and_patch_ncl_16m),
    };
    return test_run_suite("test_hisispi", cases, sizeof(cases) / sizeof(cases[0]), argc, argv);
}
