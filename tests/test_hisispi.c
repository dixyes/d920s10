#include "test_framework.h"
#include "mock_uefi.h"
#include "hi1620/hob_ddrc.h"
#include "hi1620/patch_el3.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int hisispi_run(int argc, char **argv);

#define TEST_FLASH_SIZE (256u * 1024u)
#define TEST_BLOCK_SIZE (64u * 1024u)
#define TEST_SAFETY_FLAG "--i-am-really-sure-this-can-brick-my-board"

static void write_le64(uint8_t *p, uint64_t v) {
    for (size_t i = 0; i < 8; i++) {
        p[i] = (uint8_t)((v >> (i * 8u)) & 0xFFu);
    }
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

int main(int argc, char **argv) {
    static const test_case_t cases[] = {
        TEST_CASE(test_hisispi_no_args_and_help),
        TEST_CASE(test_hisispi_midr_gate),
        TEST_CASE(test_hisispi_read_and_verify),
        TEST_CASE(test_hisispi_write_safety_guardrails),
        TEST_CASE(test_hisispi_write_success_backup_and_verify_fail),
        TEST_CASE(test_hisispi_patch_el3_dry_run_and_apply),
    };
    return test_run_suite("test_hisispi", cases, sizeof(cases) / sizeof(cases[0]), argc, argv);
}
