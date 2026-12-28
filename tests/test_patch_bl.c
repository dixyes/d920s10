#include "test_framework.h"

#include "common/log.h"
#include "hi1620/patch_el3.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define TEST_FIP_MAGIC       0x12345678AA640001ULL
#define TEST_FIP_HEADER_SIZE 16u
#define TEST_FIP_ENTRY_SIZE  40u
#define TEST_BIOS_SIZE       (16u * 1024u * 1024u)

static const uint8_t k_bl31_uuid[16] = {
    0x47, 0xD4, 0x08, 0x6D, 0x4C, 0xFE, 0x98, 0x46,
    0x9B, 0x95, 0x29, 0x50, 0xCB, 0xBD, 0x5A, 0x00,
};

static const uint8_t k_dummy_uuid[16] = {
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
    0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10,
};

static const uint8_t k_stub_cave_str[] = "Unhandled Interrupt Exception in EL3.\n";

static const uint8_t k_init_seq_bytes[] = {
    0xFF, 0x44, 0x03, 0xD5, /* msr DAIFClr, #4 */
    0x00, 0x00, 0x80, 0xD2, /* mov x0, #0 */
    0x40, 0x11, 0x1E, 0xD5, /* msr CPTR_EL3, x0 */
};

static const uint8_t k_expected_stub_text[] = {
    0x00, 0x00, 0x90, 0xD2, /* mov x0, #0x8000 */
    0x00, 0x3C, 0x50, 0xD3, /* lsl x0, x0, #48 */
    0x00, 0xA5, 0x1E, 0xD5, /* msr S3_6_C10_C5_0, x0 */
    0xDF, 0x3F, 0x03, 0xD5, /* isb */
    0x00, 0x00, 0x80, 0xD2, /* mov x0, #0 */
    0xC0, 0x03, 0x5F, 0xD6, /* ret */
};

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void put_le64(uint8_t *p, uint64_t v) {
    put_le32(p, (uint32_t)(v & 0xFFFFFFFFu));
    put_le32(p + 4, (uint32_t)(v >> 32));
}

static uint32_t get_le32(const uint8_t *p) {
    return ((uint32_t)p[0])
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static void write_fip_entry(uint8_t *dst, const uint8_t uuid[16],
                            uint64_t file_offset, uint64_t file_size,
                            uint64_t flags) {
    memcpy(dst, uuid, 16);
    put_le64(dst + 16, file_offset);
    put_le64(dst + 24, file_size);
    put_le64(dst + 32, flags);
}

static void verify_bl_instr(const uint8_t *img, size_t bl_site_off,
                            size_t expected_stub_off) {
    uint32_t instr = get_le32(img + bl_site_off);
    ASSERT_UINT_EQ(instr & 0xFC000000u, 0x94000000u);

    uint32_t raw_imm26 = instr & 0x03FFFFFFu;
    int64_t imm26 = (raw_imm26 & 0x02000000u)
                  ? ((int64_t)raw_imm26 - 0x04000000LL)
                  : (int64_t)raw_imm26;
    int64_t target = (int64_t)bl_site_off + imm26 * 4LL;
    ASSERT_EQ(target, (int64_t)expected_stub_off);
}

/*
 * Build a synthetic FIP at img + fip_off with:
 *  - FIP header
 *  - Optional dummy entry before BL31 (at FIP+0x200, size 0x100)
 *  - BL31 entry at FIP + bl31_rel_off of size bl31_size
 *  - Zero-UUID terminator entry (if with_terminator)
 *  - Stub cave string at BL31 + stub_rel (if stub_rel != SIZE_MAX)
 *  - Init sequence at BL31 + init1_rel (if init1_rel != SIZE_MAX)
 *  - Optional second init sequence at BL31 + init2_rel (if init2_rel != SIZE_MAX)
 */
static void populate_fip(uint8_t *img, size_t img_size, size_t fip_off,
                         size_t bl31_rel_off, size_t bl31_size,
                         size_t stub_rel, size_t init1_rel, size_t init2_rel,
                         bool with_terminator) {
    ASSERT_TRUE(fip_off + TEST_FIP_HEADER_SIZE + 3u * TEST_FIP_ENTRY_SIZE <= img_size);
    uint8_t *fip = img + fip_off;

    put_le64(fip, TEST_FIP_MAGIC);
    put_le64(fip + 8, 0ULL);

    uint8_t *e = fip + TEST_FIP_HEADER_SIZE;
    write_fip_entry(e, k_dummy_uuid, 0x100u, 0x80u, 0u);
    e += TEST_FIP_ENTRY_SIZE;
    write_fip_entry(e, k_bl31_uuid, (uint64_t)bl31_rel_off, (uint64_t)bl31_size, 0u);
    e += TEST_FIP_ENTRY_SIZE;
    if (with_terminator) {
        uint8_t zero_uuid[16];
        memset(zero_uuid, 0, sizeof(zero_uuid));
        write_fip_entry(e, zero_uuid, 0u, 0u, 0u);
    } else {
        write_fip_entry(e, k_dummy_uuid, 0x100u, 0x80u, 0u);
    }

    if (fip_off + bl31_rel_off + bl31_size <= img_size) {
        uint8_t *bl31 = fip + bl31_rel_off;
        for (size_t off = 0; off + 4u <= bl31_size; off += 4u) {
            put_le32(bl31 + off, 0xD503201Fu); /* nop */
        }
        if (stub_rel != SIZE_MAX) {
            memcpy(bl31 + stub_rel, k_stub_cave_str, sizeof(k_stub_cave_str) - 1u);
        }
        if (init1_rel != SIZE_MAX) {
            memcpy(bl31 + init1_rel, k_init_seq_bytes, sizeof(k_init_seq_bytes));
        }
        if (init2_rel != SIZE_MAX) {
            memcpy(bl31 + init2_rel, k_init_seq_bytes, sizeof(k_init_seq_bytes));
        }
    }
}

static void test_single_fip_d920s10_ba0000(void) {
    uint8_t *img = calloc(1, TEST_BIOS_SIZE);
    uint8_t *snap = malloc(TEST_BIOS_SIZE);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(snap);

    const size_t fip_off = 0xba0000u;
    const size_t bl31_rel = 0x400u;
    const size_t bl31_size = 0x4000u;
    const size_t stub_raw_rel = 0x501u; /* unaligned -> aligns to 0x504 */
    const size_t expected_stub_rel = 0x504u;
    const size_t init_rel = 0x100u;

    populate_fip(img, TEST_BIOS_SIZE, fip_off, bl31_rel, bl31_size,
                 stub_raw_rel, init_rel, SIZE_MAX, true);

    patch_bl_report_t rep;

    /* 1. Verify before patch returns 1 (unpatched). */
    ASSERT_EQ(patch_bl_verify_image(img, TEST_BIOS_SIZE, &rep), 1);
    ASSERT_UINT_EQ(rep.fips_found, 1u);
    ASSERT_UINT_EQ(rep.fips_already_patched, 0u);
    ASSERT_UINT_EQ(rep.fips[0].fip_offset, fip_off);
    ASSERT_UINT_EQ(rep.fips[0].bl31_offset, fip_off + bl31_rel);
    ASSERT_UINT_EQ(rep.fips[0].bl31_size, bl31_size);
    ASSERT_FALSE(rep.fips[0].already_patched);

    /* 2. Dry-run succeeds and leaves image byte-for-byte identical. */
    memcpy(snap, img, TEST_BIOS_SIZE);
    ASSERT_EQ(patch_bl_scan_and_patch(img, TEST_BIOS_SIZE, true, &rep), 0);
    ASSERT_UINT_EQ(rep.fips_found, 1u);
    ASSERT_UINT_EQ(rep.fips_patched, 0u);
    ASSERT_UINT_EQ(rep.fips[0].stub_offset, fip_off + bl31_rel + expected_stub_rel);
    ASSERT_UINT_EQ(rep.fips[0].site_count, 1u);
    ASSERT_MEM_EQ(img, snap, TEST_BIOS_SIZE);

    /* 3. Real patch succeeds, encodes exact BL and aligned stub_text. */
    ASSERT_EQ(patch_bl_scan_and_patch(img, TEST_BIOS_SIZE, false, &rep), 0);
    ASSERT_UINT_EQ(rep.fips_found, 1u);
    ASSERT_UINT_EQ(rep.fips_patched, 1u);
    ASSERT_UINT_EQ(rep.fips_already_patched, 0u);
    ASSERT_UINT_EQ(rep.fips[0].stub_offset, fip_off + bl31_rel + expected_stub_rel);
    ASSERT_UINT_EQ((rep.fips[0].stub_offset - rep.fips[0].bl31_offset) % 4u, 0u);

    ASSERT_MEM_EQ(img + rep.fips[0].stub_offset, k_expected_stub_text,
                  sizeof(k_expected_stub_text));
    verify_bl_instr(img, fip_off + bl31_rel + init_rel + 4u, rep.fips[0].stub_offset);

    /* Surrounding instructions of init sequence remain intact. */
    ASSERT_MEM_EQ(img + fip_off + bl31_rel + init_rel, k_init_seq_bytes, 4u);
    ASSERT_MEM_EQ(img + fip_off + bl31_rel + init_rel + 8u, k_init_seq_bytes + 8u, 4u);

    /* 4. Verify after patch returns 0. */
    ASSERT_EQ(patch_bl_verify_image(img, TEST_BIOS_SIZE, &rep), 0);
    ASSERT_UINT_EQ(rep.fips_found, 1u);
    ASSERT_UINT_EQ(rep.fips_already_patched, 1u);
    ASSERT_TRUE(rep.fips[0].already_patched);
    ASSERT_UINT_EQ(rep.fips[0].stub_offset, fip_off + bl31_rel + expected_stub_rel);
    ASSERT_UINT_EQ(rep.fips[0].site_count, 1u);

    /* 5. Re-patching returns non-zero without mutating a single byte. */
    memcpy(snap, img, TEST_BIOS_SIZE);
    ASSERT_NE(patch_bl_scan_and_patch(img, TEST_BIOS_SIZE, false, &rep), 0);
    ASSERT_UINT_EQ(rep.fips_found, 1u);
    ASSERT_UINT_EQ(rep.fips_already_patched, 1u);
    ASSERT_UINT_EQ(rep.fips_patched, 0u);
    ASSERT_TRUE(rep.fips[0].already_patched);
    ASSERT_MEM_EQ(img, snap, TEST_BIOS_SIZE);

    free(snap);
    free(img);
}

static void test_single_fip_d920l11_unaligned_bl31_bb0000(void) {
    uint8_t *img = calloc(1, TEST_BIOS_SIZE);
    uint8_t *snap = malloc(TEST_BIOS_SIZE);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(snap);

    const size_t fip_off = 0xbb0000u;
    const size_t bl31_rel = 0x3235u; /* non-4-byte-aligned BL31 (D920L11 style) */
    const size_t bl31_size = 0x5000u;
    const size_t stub_raw_rel = 0x802u; /* aligns to 0x804 relative to BL31 */
    const size_t expected_stub_rel = 0x804u;
    const size_t init1_rel = 0x200u;  /* forward BL -> positive imm26 */
    const size_t init2_rel = 0x1200u; /* backward BL -> negative imm26 */

    populate_fip(img, TEST_BIOS_SIZE, fip_off, bl31_rel, bl31_size,
                 stub_raw_rel, init1_rel, init2_rel, true);

    patch_bl_report_t rep;

    ASSERT_EQ(patch_bl_verify_image(img, TEST_BIOS_SIZE, &rep), 1);
    ASSERT_UINT_EQ(rep.fips_found, 1u);
    ASSERT_UINT_EQ(rep.fips_already_patched, 0u);

    /* Dry-run leaves bytes untouched. */
    memcpy(snap, img, TEST_BIOS_SIZE);
    ASSERT_EQ(patch_bl_scan_and_patch(img, TEST_BIOS_SIZE, true, &rep), 0);
    ASSERT_UINT_EQ(rep.fips_found, 1u);
    ASSERT_UINT_EQ(rep.fips_patched, 0u);
    ASSERT_UINT_EQ(rep.fips[0].site_count, 2u);
    ASSERT_MEM_EQ(img, snap, TEST_BIOS_SIZE);

    /* Patch both forward and backward init sites. */
    ASSERT_EQ(patch_bl_scan_and_patch(img, TEST_BIOS_SIZE, false, &rep), 0);
    ASSERT_UINT_EQ(rep.fips_found, 1u);
    ASSERT_UINT_EQ(rep.fips_patched, 1u);
    ASSERT_UINT_EQ(rep.fips[0].fip_offset, fip_off);
    ASSERT_UINT_EQ(rep.fips[0].bl31_offset, fip_off + bl31_rel);
    ASSERT_UINT_EQ(rep.fips[0].stub_offset, fip_off + bl31_rel + expected_stub_rel);
    ASSERT_UINT_EQ(rep.fips[0].site_count, 2u);

    /* Stub must be 4-byte aligned relative to BL31 base, NOT relative to file start. */
    ASSERT_UINT_EQ((rep.fips[0].stub_offset - rep.fips[0].bl31_offset) % 4u, 0u);
    ASSERT_NE(rep.fips[0].stub_offset % 4u, 0u);

    ASSERT_MEM_EQ(img + rep.fips[0].stub_offset, k_expected_stub_text,
                  sizeof(k_expected_stub_text));
    verify_bl_instr(img, fip_off + bl31_rel + init1_rel + 4u, rep.fips[0].stub_offset);
    verify_bl_instr(img, fip_off + bl31_rel + init2_rel + 4u, rep.fips[0].stub_offset);

    /* Verify after patch returns 0 with 2 sites. */
    ASSERT_EQ(patch_bl_verify_image(img, TEST_BIOS_SIZE, &rep), 0);
    ASSERT_UINT_EQ(rep.fips_found, 1u);
    ASSERT_UINT_EQ(rep.fips_already_patched, 1u);
    ASSERT_TRUE(rep.fips[0].already_patched);
    ASSERT_UINT_EQ(rep.fips[0].site_count, 2u);

    /* Re-patch fails without mutating bytes. */
    memcpy(snap, img, TEST_BIOS_SIZE);
    ASSERT_NE(patch_bl_scan_and_patch(img, TEST_BIOS_SIZE, false, &rep), 0);
    ASSERT_MEM_EQ(img, snap, TEST_BIOS_SIZE);

    free(snap);
    free(img);
}

static void test_dual_fip_w510_ba0000_fa0000(void) {
    uint8_t *img = calloc(1, TEST_BIOS_SIZE);
    uint8_t *snap = malloc(TEST_BIOS_SIZE);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(snap);

    const size_t fip1_off = 0xba0000u;
    const size_t fip2_off = 0xfa0000u;

    populate_fip(img, TEST_BIOS_SIZE, fip1_off, 0x400u, 0x3000u,
                 0x900u, 0x120u, SIZE_MAX, true);
    populate_fip(img, TEST_BIOS_SIZE, fip2_off, 0x800u, 0x3000u,
                 0x303u, 0xa00u, SIZE_MAX, true);

    patch_bl_report_t rep;

    ASSERT_EQ(patch_bl_verify_image(img, TEST_BIOS_SIZE, &rep), 1);
    ASSERT_UINT_EQ(rep.fips_found, 2u);
    ASSERT_UINT_EQ(rep.fips_already_patched, 0u);

    /* Dry-run validates both FIPs without modifying bytes. */
    memcpy(snap, img, TEST_BIOS_SIZE);
    ASSERT_EQ(patch_bl_scan_and_patch(img, TEST_BIOS_SIZE, true, &rep), 0);
    ASSERT_UINT_EQ(rep.fips_found, 2u);
    ASSERT_UINT_EQ(rep.fips_patched, 0u);
    ASSERT_MEM_EQ(img, snap, TEST_BIOS_SIZE);

    /* Real patch patches both FIPs. */
    ASSERT_EQ(patch_bl_scan_and_patch(img, TEST_BIOS_SIZE, false, &rep), 0);
    ASSERT_UINT_EQ(rep.fips_found, 2u);
    ASSERT_UINT_EQ(rep.fips_patched, 2u);
    ASSERT_UINT_EQ(rep.fips[0].fip_offset, fip1_off);
    ASSERT_UINT_EQ(rep.fips[1].fip_offset, fip2_off);
    ASSERT_UINT_EQ(rep.fips[0].stub_offset, fip1_off + 0x400u + 0x900u);
    ASSERT_UINT_EQ(rep.fips[1].stub_offset, fip2_off + 0x800u + 0x304u);

    verify_bl_instr(img, fip1_off + 0x400u + 0x120u + 4u, rep.fips[0].stub_offset);
    verify_bl_instr(img, fip2_off + 0x800u + 0xa00u + 4u, rep.fips[1].stub_offset);
    ASSERT_MEM_EQ(img + rep.fips[0].stub_offset, k_expected_stub_text, sizeof(k_expected_stub_text));
    ASSERT_MEM_EQ(img + rep.fips[1].stub_offset, k_expected_stub_text, sizeof(k_expected_stub_text));

    ASSERT_EQ(patch_bl_verify_image(img, TEST_BIOS_SIZE, &rep), 0);
    ASSERT_UINT_EQ(rep.fips_found, 2u);
    ASSERT_UINT_EQ(rep.fips_already_patched, 2u);
    ASSERT_TRUE(rep.fips[0].already_patched);
    ASSERT_TRUE(rep.fips[1].already_patched);

    /* Re-patch fails without mutating bytes. */
    memcpy(snap, img, TEST_BIOS_SIZE);
    ASSERT_NE(patch_bl_scan_and_patch(img, TEST_BIOS_SIZE, false, &rep), 0);
    ASSERT_MEM_EQ(img, snap, TEST_BIOS_SIZE);

    free(snap);
    free(img);
}

static void test_dual_fip_atomic_failure_corrupt_second(void) {
    uint8_t *img = calloc(1, TEST_BIOS_SIZE);
    uint8_t *snap = malloc(TEST_BIOS_SIZE);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(snap);

    /* FIP #1 at 0xba0000 is completely valid and patchable. */
    populate_fip(img, TEST_BIOS_SIZE, 0xba0000u, 0x400u, 0x3000u,
                 0x900u, 0x120u, SIZE_MAX, true);

    /* FIP #2 at 0xfa0000 has BL31 extending past TEST_BIOS_SIZE (truncated). */
    populate_fip(img, TEST_BIOS_SIZE, 0xfa0000u, 0x400u, 0x100000u,
                 SIZE_MAX, SIZE_MAX, SIZE_MAX, true);

    memcpy(snap, img, TEST_BIOS_SIZE);

    patch_bl_report_t rep;
    ASSERT_NE(patch_bl_scan_and_patch(img, TEST_BIOS_SIZE, false, &rep), 0);
    ASSERT_UINT_EQ(rep.fips_patched, 0u);

    /* Critical atomicity guarantee: FIP #1 must be 100% untouched! */
    ASSERT_MEM_EQ(img, snap, TEST_BIOS_SIZE);

    /* Verify must also report error (-1) due to truncated second FIP. */
    ASSERT_EQ(patch_bl_verify_image(img, TEST_BIOS_SIZE, &rep), -1);

    free(snap);
    free(img);
}

static void test_dual_fip_atomic_failure_second_already_patched(void) {
    uint8_t *img = calloc(1, TEST_BIOS_SIZE);
    uint8_t *snap = malloc(TEST_BIOS_SIZE);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(snap);

    /* FIP #1 at 0xba0000 is unpatched; FIP #2 at 0xfa0000 gets patched via patch_el3. */
    populate_fip(img, TEST_BIOS_SIZE, 0xba0000u, 0x400u, 0x3000u,
                 0x900u, 0x120u, SIZE_MAX, true);
    populate_fip(img, TEST_BIOS_SIZE, 0xfa0000u, 0x400u, 0x3000u,
                 0x900u, 0x120u, SIZE_MAX, true);

    ASSERT_EQ(patch_el3(TEST_BIOS_SIZE - 0xfa0000u, (char *)(img + 0xfa0000u)), 0);

    patch_bl_report_t rep;
    /* Mixed state: verify returns 1 (not all patched), with 1/2 already patched. */
    ASSERT_EQ(patch_bl_verify_image(img, TEST_BIOS_SIZE, &rep), 1);
    ASSERT_UINT_EQ(rep.fips_found, 2u);
    ASSERT_UINT_EQ(rep.fips_already_patched, 1u);
    ASSERT_FALSE(rep.fips[0].already_patched);
    ASSERT_TRUE(rep.fips[1].already_patched);

    /* Attempting to scan_and_patch must fail atomically without touching FIP #1. */
    memcpy(snap, img, TEST_BIOS_SIZE);
    ASSERT_NE(patch_bl_scan_and_patch(img, TEST_BIOS_SIZE, false, &rep), 0);
    ASSERT_UINT_EQ(rep.fips_found, 2u);
    ASSERT_UINT_EQ(rep.fips_already_patched, 1u);
    ASSERT_UINT_EQ(rep.fips_patched, 0u);
    ASSERT_MEM_EQ(img, snap, TEST_BIOS_SIZE);

    free(snap);
    free(img);
}

static void test_legacy_patch_el3_direct(void) {
    const size_t fip_size = 0x4000u;
    uint8_t *fip = calloc(1, fip_size);
    uint8_t *snap = malloc(fip_size);
    ASSERT_NOT_NULL(fip);
    ASSERT_NOT_NULL(snap);

    populate_fip(fip, fip_size, 0u, 0x400u, 0x2000u, 0x600u, 0x80u, SIZE_MAX, true);

    ASSERT_EQ(patch_el3(fip_size, (char *)fip), 0);
    ASSERT_MEM_EQ(fip + 0x400u + 0x600u, k_expected_stub_text, sizeof(k_expected_stub_text));
    verify_bl_instr(fip, 0x400u + 0x80u + 4u, 0x400u + 0x600u);

    ASSERT_EQ(patch_bl_verify_image(fip, fip_size, NULL), 0);

    /* Second call fails without mutating bytes. */
    memcpy(snap, fip, fip_size);
    ASSERT_NE(patch_el3(fip_size, (char *)fip), 0);
    ASSERT_MEM_EQ(fip, snap, fip_size);

    /* Negative calls. */
    ASSERT_NE(patch_el3(0u, NULL), 0);
    ASSERT_NE(patch_el3(8u, (char *)fip), 0);
    fip[0] ^= 0xFFu; /* break magic */
    ASSERT_NE(patch_el3(fip_size, (char *)fip), 0);

    free(snap);
    free(fip);
}

static void test_negative_cases(void) {
    patch_bl_report_t rep;

    /* NULL and undersized buffers. */
    ASSERT_NE(patch_bl_scan_and_patch(NULL, 1024u, false, &rep), 0);
    ASSERT_EQ(patch_bl_verify_image(NULL, 1024u, &rep), -1);

    uint8_t tiny[15];
    memset(tiny, 0, sizeof(tiny));
    ASSERT_NE(patch_bl_scan_and_patch(tiny, sizeof(tiny), false, &rep), 0);
    ASSERT_EQ(patch_bl_verify_image(tiny, sizeof(tiny), &rep), -1);
    ASSERT_NE(patch_bl_scan_and_patch(tiny, 0u, false, NULL), 0);
    ASSERT_EQ(patch_bl_verify_image(tiny, 0u, NULL), -1);

    /* Buffer with no FIP magic. */
    const size_t buf_size = 0x8000u;
    uint8_t *buf = calloc(1, buf_size);
    uint8_t *snap = malloc(buf_size);
    ASSERT_NOT_NULL(buf);
    ASSERT_NOT_NULL(snap);

    ASSERT_NE(patch_bl_scan_and_patch(buf, buf_size, false, &rep), 0);
    ASSERT_UINT_EQ(rep.fips_found, 0u);
    ASSERT_EQ(patch_bl_verify_image(buf, buf_size, &rep), -1);

    /* Missing zero-UUID terminator in FIP ToC. */
    memset(buf, 0, buf_size);
    populate_fip(buf, buf_size, 0x100u, 0x1000u, 0x2000u, 0x400u, 0x80u, SIZE_MAX, false);
    /* Fill remaining ToC entries with non-zero dummy UUIDs so no terminator exists. */
    for (size_t i = 3; i < 64; i++) {
        write_fip_entry(buf + 0x100u + TEST_FIP_HEADER_SIZE + i * TEST_FIP_ENTRY_SIZE,
                        k_dummy_uuid, 0x100u, 0x80u, 0u);
    }
    memcpy(snap, buf, buf_size);
    ASSERT_NE(patch_bl_scan_and_patch(buf, buf_size, false, &rep), 0);
    ASSERT_MEM_EQ(buf, snap, buf_size);
    ASSERT_EQ(patch_bl_verify_image(buf, buf_size, &rep), -1);

    /* Duplicate BL31 entry. */
    memset(buf, 0, buf_size);
    populate_fip(buf, buf_size, 0x100u, 0x1000u, 0x2000u, 0x400u, 0x80u, SIZE_MAX, true);
    /* Overwrite dummy entry #0 with duplicate BL31 UUID. */
    write_fip_entry(buf + 0x100u + TEST_FIP_HEADER_SIZE,
                    k_bl31_uuid, 0x1000u, 0x2000u, 0u);
    ASSERT_NE(patch_bl_scan_and_patch(buf, buf_size, false, &rep), 0);
    ASSERT_EQ(patch_bl_verify_image(buf, buf_size, &rep), -1);

    /* BL31 with stub cave but NO init site. */
    memset(buf, 0, buf_size);
    populate_fip(buf, buf_size, 0x100u, 0x400u, 0x2000u, 0x500u, SIZE_MAX, SIZE_MAX, true);
    memcpy(snap, buf, buf_size);
    ASSERT_NE(patch_bl_scan_and_patch(buf, buf_size, false, &rep), 0);
    ASSERT_MEM_EQ(buf, snap, buf_size);
    ASSERT_EQ(patch_bl_verify_image(buf, buf_size, &rep), 1);

    /* Partial patch: stub_text + BL present, but a second unpatched init site remains. */
    memset(buf, 0, buf_size);
    populate_fip(buf, buf_size, 0x100u, 0x400u, 0x2000u, 0x500u, 0x100u, SIZE_MAX, true);
    ASSERT_EQ(patch_bl_scan_and_patch(buf, buf_size, false, &rep), 0);
    /* Inject an unpatched init_seq_bytes at another 4-byte-aligned offset. */
    memcpy(buf + 0x100u + 0x400u + 0x900u, k_init_seq_bytes, sizeof(k_init_seq_bytes));
    ASSERT_EQ(patch_bl_verify_image(buf, buf_size, &rep), 1);
    ASSERT_FALSE(rep.fips[0].already_patched);

    free(snap);
    free(buf);
}

int main(int argc, char **argv) {
    /* Suppress verbose patch_bl stdout/warn spam or leave quiet? Keep default log quiet in tests. */
    log_set_level(LOG_LEVEL_QUIET);

    static const test_case_t cases[] = {
        TEST_CASE(test_single_fip_d920s10_ba0000),
        TEST_CASE(test_single_fip_d920l11_unaligned_bl31_bb0000),
        TEST_CASE(test_dual_fip_w510_ba0000_fa0000),
        TEST_CASE(test_dual_fip_atomic_failure_corrupt_second),
        TEST_CASE(test_dual_fip_atomic_failure_second_already_patched),
        TEST_CASE(test_legacy_patch_el3_direct),
        TEST_CASE(test_negative_cases),
    };

    return test_run_suite("patch_bl", cases, sizeof(cases) / sizeof(cases[0]), argc, argv);
}
