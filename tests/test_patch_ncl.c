#define _POSIX_C_SOURCE 200809L

#include "test_framework.h"

#include "common/log.h"
#include "hi1620/patch_ncl.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define TEST_IMG_SIZE (5u * 1024u * 1024u) /* covers 0x000000..0x4fffff (> 0x4c0000) */

static const uint8_t k_sfp_0_10[88] = {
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

static const uint8_t k_sfp_25g_unpatched[56] = {
    0x02u, 0x05u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
};

static const uint8_t k_sfp_25g_patched[56] = {
    0x02u, 0x05u, 0x01u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x03u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x03u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
};

static const uint8_t k_sfp_25g_patched_legacy_an[56] = {
    0x01u, 0x05u, 0x01u, 0x00u, 0xFCu, 0x01u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x03u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x03u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
};

static const uint8_t k_imp_s10_cge_stub[PATCH_NCL_IMP_CGE_STUB_SIZE] = {
    0x00u, 0x20u, 0x70u, 0x47u, 0xFCu, 0xE7u, 0x00u, 0xBFu, 0x00u, 0x20u, 0x70u, 0x47u,
};

static const uint8_t k_imp_l11_cge_real[PATCH_NCL_IMP_CGE_STUB_SIZE] = {
    0x06u, 0x22u, 0x04u, 0x2Fu, 0x03u, 0xEAu, 0x08u, 0x08u, 0x03u, 0x92u, 0xCCu, 0xD8u,
};

static const uint8_t k_sfp_18_22[40] = {
    0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x03u, 0x03u, 0x00u, 0x03u, 0x00u, 0x00u, 0x00u,
};

static const uint8_t k_sfp_fb_unpatched[8] = {
    0x02u, 0x03u, 0x03u, 0x00u, 0x0Fu, 0x00u, 0x00u, 0x00u,
};

static const uint8_t k_sfp_s10_10g_unpatched[32] = {
    0x02u, 0x04u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x04u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x04u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x04u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
};

static const uint8_t k_sfp_s10_fb_unpatched[8] = {
    0x02u, 0x03u, 0x03u, 0x00u, 0x03u, 0x00u, 0x00u, 0x00u,
};

static const uint8_t k_sfp_fb_patched[8] = {
    0x02u, 0x05u, 0x01u, 0x00u, 0xFFu, 0x01u, 0x00u, 0x00u,
};

static void put_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint16_t get_le16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0]) | ((uint16_t)p[1] << 8));
}

static uint32_t get_le32(const uint8_t *p) {
    return ((uint32_t)p[0])
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static void put_le64(uint8_t *p, uint64_t v) {
    put_le32(p, (uint32_t)(v & 0xFFFFFFFFu));
    put_le32(p + 4u, (uint32_t)(v >> 32));
}

static uint32_t encode_bl(size_t from_off, size_t to_off) {
    int64_t delta = ((int64_t)to_off - (int64_t)from_off) / 4;
    return 0x94000000u | ((uint32_t)delta & 0x03FFFFFFu);
}

static uint32_t encode_mov_x0_xn(uint8_t reg) {
    return 0xAA0003E0u | (((uint32_t)reg & 0x1Fu) << 16);
}

static uint32_t encode_mov_w1_imm16(uint16_t imm) {
    return 0x52800001u | ((uint32_t)imm << 5);
}

static uint32_t encode_movk_w1_lsl16(uint16_t imm) {
    return 0x72A00001u | ((uint32_t)imm << 5);
}

static void emit_pll_block10(
    uint8_t *img,
    size_t off,
    uint16_t imm_lo,
    uint16_t hi1,
    uint16_t hi2,
    uint8_t reg,
    size_t write_fn_off,
    size_t delay_fn_off,
    bool order_b
) {
    put_le32(img + off + 0u, encode_mov_w1_imm16(imm_lo));
    if (!order_b) {
        put_le32(img + off + 4u, encode_movk_w1_lsl16(hi1));
        put_le32(img + off + 8u, encode_mov_x0_xn(reg));
    } else {
        put_le32(img + off + 4u, encode_mov_x0_xn(reg));
        put_le32(img + off + 8u, encode_movk_w1_lsl16(hi1));
    }
    put_le32(img + off + 12u, encode_bl(off + 12u, write_fn_off));
    put_le32(img + off + 16u, 0xD2800020u); /* mov x0, #1 */
    put_le32(img + off + 20u, encode_bl(off + 20u, delay_fn_off));
    put_le32(img + off + 24u, encode_mov_w1_imm16(imm_lo));
    if (!order_b) {
        put_le32(img + off + 28u, encode_movk_w1_lsl16(hi2));
        put_le32(img + off + 32u, encode_mov_x0_xn(reg));
    } else {
        put_le32(img + off + 28u, encode_mov_x0_xn(reg));
        put_le32(img + off + 32u, encode_movk_w1_lsl16(hi2));
    }
    put_le32(img + off + 36u, encode_bl(off + 36u, write_fn_off));
}

/* Emit PLL0 + debug gap + NIC_PLL1 + IO_PLL sequence; returns flash offset of NIC_PLL1 block. */
static size_t emit_nimbus_pll_seq(
    uint8_t *img,
    size_t base_off,
    uint16_t pll1_hi1,
    uint16_t pll1_hi2,
    bool order_b
) {
    size_t write_fn = base_off - 0x400u;
    size_t delay_fn = base_off - 0x200u;
    /* Preceding NIC_PLL0 on x19 (always 1000 MHz, must never be modified!) */
    emit_pll_block10(img, base_off, 0x0501u, 0x0628u, 0x0428u, 19u, write_fn, delay_fn, order_b);
    /* Gap of 40 bytes (like debug print on L11/S10) */
    for (size_t g = 40u; g < 80u; g += 4u) {
        put_le32(img + base_off + g, 0xD503201Fu); /* nop */
    }
    size_t pll1_off = base_off + 80u;
    /* NIC_PLL1 on x24 */
    emit_pll_block10(img, pll1_off, 0x0501u, pll1_hi1, pll1_hi2, 24u, write_fn, delay_fn, order_b);
    /* Immediately following IO_PLL (0x06280601 -> 0x04280601) on x23 */
    emit_pll_block10(img, pll1_off + 40u, 0x0601u, 0x0628u, 0x0428u, 23u, write_fn, delay_fn, order_b);
    return pll1_off;
}

static void finalize_ffs_header_checksum(uint8_t *ffs, size_t hdr_size) {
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

static void init_fv_header(uint8_t *img, size_t fv_off, size_t fv_len, bool corrupt_fv_csum) {
    memset(img + fv_off, 0xFF, fv_len);
    uint8_t *fv = img + fv_off;
    memset(fv, 0x00, 0x48u);
    put_le64(fv + 0x20u, (uint64_t)fv_len);
    memcpy(fv + 0x28u, "_FVH", 4u);
    put_le32(fv + 0x2Cu, 0x000CFEFFu); /* erase polarity = 1 (0xFF) */
    put_le16(fv + 0x30u, 0x0048u);     /* hdr_len = 0x48 */
    put_le32(fv + 0x38u, (uint32_t)(fv_len / 0x10000u));
    put_le32(fv + 0x3Cu, 0x00010000u);

    uint32_t sum = 0u;
    for (size_t i = 0; i < 0x48u; i += 2u) {
        sum += get_le16(fv + i);
    }
    uint16_t csum = (uint16_t)((0x10000u - (sum & 0xFFFFu)) & 0xFFFFu);
    if (corrupt_fv_csum) {
        csum ^= 0x00FFu;
    }
    put_le16(fv + 0x32u, csum);
}

/* Build a valid UEFI _FVH volume with FFS[0]=PAD, FFS[1]=SEC(TE/compressed) containing Nimbus PLLs. */
static size_t build_synthetic_fv00(
    uint8_t *img,
    size_t fv_off,
    size_t fv_len,
    uint16_t pll1_hi1,
    uint16_t pll1_hi2,
    bool order_b,
    bool ffs_checksum_flag,
    bool compressed_sec,
    bool corrupt_fv_csum
) {
    init_fv_header(img, fv_off, fv_len, corrupt_fv_csum);
    uint8_t *fv = img + fv_off;

    /* FFS[0]: PAD file at +0x48, size 0xFA0 -> ends at +0xFE8 */
    uint8_t *ffs0 = fv + 0x48u;
    memset(ffs0, 0xFF, 24u);
    ffs0[17] = 0xAAu;
    ffs0[18] = 0xF0u; /* FFS_TYPE_FFS_PAD */
    ffs0[19] = 0x00u;
    ffs0[20] = 0xA0u;
    ffs0[21] = 0x0Fu;
    ffs0[22] = 0x00u;
    ffs0[23] = 0xF8u;
    finalize_ffs_header_checksum(ffs0, 24u);

    /* FFS[1]: SEC file at +0xFE8, size 0x10000 */
    size_t ffs1_off = fv_off + 0x0FE8u;
    size_t ffs1_size = 0x10000u;
    uint8_t *ffs1 = img + ffs1_off;
    memset(ffs1, 0x00, ffs1_size);
    ffs1[17] = 0xAAu;
    ffs1[18] = 0x03u; /* EFI_FV_FILETYPE_SECURITY_CORE */
    ffs1[19] = ffs_checksum_flag ? 0x68u : 0x28u; /* bit 0x40 = FFS_ATTRIB_CHECKSUM */
    ffs1[20] = (uint8_t)(ffs1_size & 0xFFu);
    ffs1[21] = (uint8_t)((ffs1_size >> 8) & 0xFFu);
    ffs1[22] = (uint8_t)((ffs1_size >> 16) & 0xFFu);
    ffs1[23] = 0xF8u;
    finalize_ffs_header_checksum(ffs1, 24u);

    /* Section 0 inside FFS[1] at ffs1_off + 24 (= fv_off + 0x1000): TE (0x12) or Compressed (0x01) */
    size_t sec_off = ffs1_off + 24u;
    size_t sec_size = ffs1_size - 24u;
    img[sec_off + 0u] = (uint8_t)(sec_size & 0xFFu);
    img[sec_off + 1u] = (uint8_t)((sec_size >> 8) & 0xFFu);
    img[sec_off + 2u] = (uint8_t)((sec_size >> 16) & 0xFFu);
    img[sec_off + 3u] = compressed_sec ? 0x01u : 0x12u;

    return emit_nimbus_pll_seq(img, fv_off + 0x3000u, pll1_hi1, pll1_hi2, order_b);
}

static void populate_d920l11_slot(uint8_t *slot, bool patched, bool def_25g) {
    memset(slot, 0x00, PATCH_NCL_DATA_SIZE);
    memset(slot + PATCH_NCL_DATA_SIZE, 0xFF, PATCH_NCL_SLOT_SIZE - PATCH_NCL_DATA_SIZE);

    put_le32(slot + PATCH_NCL_HDR_MAGIC_OFF, PATCH_NCL_HDR_MAGIC_VAL);

    /* Port 0 (Fiber) */
    slot[PATCH_NCL_PORT0_TC_COUNT_OFF] = 0x04u;
    put_le16(slot + PATCH_NCL_PORT0_TQP_DESC_OFF, PATCH_NCL_TQP_DESC_EXPECTED);
    slot[PATCH_NCL_PORT0_PHY_ADDR_OFF] = PATCH_NCL_PHY_NONE;
    slot[PATCH_NCL_PORT0_MEDIA_TYPE_OFF] = PATCH_NCL_MEDIA_FIBER;
    put_le16(slot + PATCH_NCL_PORT0_RX_BUF_LEN_OFF, PATCH_NCL_RX_BUF_LEN_EXPECTED);
    memset(slot + 0x00d8u, 0x11, 6u);
    slot[PATCH_NCL_PORT0_DEF_SPEED_OFF] = def_25g ? PATCH_NCL_SPEED_DEFAULT_25G : PATCH_NCL_SPEED_DEFAULT_10G;
    slot[0x00dfu] = 0x08u;
    put_le32(slot + 0x00e0u, 0x000000FFu);
    put_le16(slot + PATCH_NCL_PORT0_SPEED_ABIL_OFF,
             patched ? PATCH_NCL_SPEED_ABIL_1G_10G_25G : PATCH_NCL_SPEED_ABIL_1G_10G);

    /* SerDes EQ mode selector for Lane 0 + populated grp 4 25G RX CTLE word */
    put_le32(slot + PATCH_NCL_SERDES_EQ_MODE0_OFF,
             patched ? PATCH_NCL_SERDES_EQ_MODE_PER_PORT : PATCH_NCL_SERDES_EQ_MODE_CABLE);
    put_le32(slot + PATCH_NCL_SERDES_EQ_GRP4_25G_W2, 0x006E01FEu);

    /* MAC 0 SFP table */
    put_le32(slot + PATCH_NCL_SFP_TABLE_BASE, 0x00000011u);
    memcpy(slot + PATCH_NCL_SFP_MAC0_ENTRIES_OFF, k_sfp_0_10, sizeof(k_sfp_0_10));
    memcpy(slot + PATCH_NCL_SFP_MAC0_25G_OFF,
           patched ? k_sfp_25g_patched : k_sfp_25g_unpatched,
           sizeof(k_sfp_25g_unpatched));
    memcpy(slot + PATCH_NCL_SFP_MAC0_18_22_OFF, k_sfp_18_22, sizeof(k_sfp_18_22));
    memcpy(slot + PATCH_NCL_SFP_MAC0_FALLBACK_OFF,
           patched ? k_sfp_fb_patched : k_sfp_fb_unpatched,
           sizeof(k_sfp_fb_unpatched));
}

static void populate_d920s10_slot(uint8_t *slot, bool patched, uint8_t def_speed) {
    memset(slot, 0x00, PATCH_NCL_DATA_SIZE);
    memset(slot + PATCH_NCL_DATA_SIZE, 0xFF, PATCH_NCL_SLOT_SIZE - PATCH_NCL_DATA_SIZE);

    put_le32(slot + PATCH_NCL_HDR_MAGIC_OFF, PATCH_NCL_HDR_MAGIC_VAL);

    /* Port 0: Copper (MAC 0, untouched) */
    slot[PATCH_NCL_PORT0_TC_COUNT_OFF] = 0x01u;
    put_le16(slot + PATCH_NCL_PORT0_TQP_DESC_OFF, PATCH_NCL_TQP_DESC_EXPECTED);
    slot[PATCH_NCL_PORT0_PHY_ADDR_OFF] = 0x03u;
    slot[PATCH_NCL_PORT0_MEDIA_TYPE_OFF] = PATCH_NCL_MEDIA_COPPER;
    put_le16(slot + PATCH_NCL_PORT0_RX_BUF_LEN_OFF, PATCH_NCL_RX_BUF_LEN_EXPECTED);
    memset(slot + 0x00d8u, 0x11, 6u);
    slot[PATCH_NCL_PORT0_DEF_SPEED_OFF] = PATCH_NCL_SPEED_DEFAULT_1G;
    slot[0x00dfu] = 0x04u;
    put_le32(slot + 0x00e0u, 0x000000FFu);
    put_le16(slot + PATCH_NCL_PORT0_SPEED_ABIL_OFF, 0x00C1u);

    /* Port 1: Fiber (MAC 2, target) */
    slot[PATCH_NCL_PORT1_TC_COUNT_OFF] = 0x01u;
    put_le16(slot + PATCH_NCL_PORT1_TQP_DESC_OFF, PATCH_NCL_TQP_DESC_EXPECTED);
    slot[PATCH_NCL_PORT1_PHY_ADDR_OFF] = PATCH_NCL_PHY_NONE;
    slot[PATCH_NCL_PORT1_MEDIA_TYPE_OFF] = PATCH_NCL_MEDIA_FIBER;
    put_le16(slot + PATCH_NCL_PORT1_RX_BUF_LEN_OFF, PATCH_NCL_RX_BUF_LEN_EXPECTED);
    memset(slot + 0x00f8u, 0x22, 6u);
    slot[PATCH_NCL_PORT1_DEF_SPEED_OFF] = def_speed;
    slot[0x00ffu] = 0x04u;
    put_le32(slot + 0x0100u, 0x0000FF00u);
    put_le16(slot + PATCH_NCL_PORT1_SPEED_ABIL_OFF,
             patched ? PATCH_NCL_SPEED_ABIL_1G_10G_25G : PATCH_NCL_SPEED_ABIL_1G_BIT);

    /* SerDes EQ mode selectors + populated grp 4 / grp 6 25G RX CTLE words */
    put_le32(slot + PATCH_NCL_SERDES_EQ_MODE0_OFF, PATCH_NCL_SERDES_EQ_MODE_PER_PORT);
    put_le32(slot + PATCH_NCL_SERDES_EQ_MODE2_OFF, PATCH_NCL_SERDES_EQ_MODE_PER_PORT);
    put_le32(slot + PATCH_NCL_SERDES_EQ_GRP4_25G_W2, 0x006E01FEu);
    put_le32(slot + PATCH_NCL_SERDES_EQ_GRP6_25G_W2, 0x006E01FEu);

    /* MAC 0 SFP table (inactive header=0, structural anchors present on stock S10) */
    put_le32(slot + PATCH_NCL_SFP_TABLE_BASE, 0x00000000u);
    memcpy(slot + PATCH_NCL_SFP_MAC0_ENTRIES_OFF, k_sfp_0_10, sizeof(k_sfp_0_10));
    memcpy(slot + PATCH_NCL_SFP_MAC0_18_22_OFF, k_sfp_18_22, sizeof(k_sfp_18_22));
    memcpy(slot + PATCH_NCL_SFP_MAC0_FALLBACK_OFF, k_sfp_s10_fb_unpatched, sizeof(k_sfp_s10_fb_unpatched));

    /* MAC 2 SFP table (active header=0x11) */
    put_le32(slot + PATCH_NCL_SFP_MAC2_TABLE_OFF, PATCH_NCL_SFP_HDR_ACTIVE);
    memcpy(slot + PATCH_NCL_SFP_MAC2_ENTRIES_OFF, k_sfp_0_10, sizeof(k_sfp_0_10));
    memcpy(slot + PATCH_NCL_SFP_MAC2_25G_OFF,
           patched ? k_sfp_25g_patched : k_sfp_25g_unpatched,
           sizeof(k_sfp_25g_unpatched));
    memcpy(slot + PATCH_NCL_SFP_MAC2_10G_OFF,
           patched ? k_sfp_18_22 : k_sfp_s10_10g_unpatched,
           PATCH_NCL_SFP_MAC2_10G_LEN);
    memcpy(slot + PATCH_NCL_SFP_MAC2_22_OFF, k_sfp_18_22 + 32u, PATCH_NCL_SFP_ENTRY_SIZE);
    memcpy(slot + PATCH_NCL_SFP_MAC2_FALLBACK_OFF,
           patched ? k_sfp_fb_patched : k_sfp_s10_fb_unpatched,
           sizeof(k_sfp_s10_fb_unpatched));
}

static uint8_t *alloc_d920l11_image(size_t populated_slots) {
    uint8_t *img = (uint8_t *)malloc(TEST_IMG_SIZE);
    ASSERT_NOT_NULL(img);
    memset(img, 0xFF, TEST_IMG_SIZE);
    for (size_t i = 0; i < populated_slots && i < PATCH_NCL_SLOT_COUNT; i++) {
        populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE,
                              false, false);
    }
    return img;
}

static size_t count_diff_bytes(const uint8_t *a, const uint8_t *b, size_t n) {
    size_t diff = 0;
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            diff++;
        }
    }
    return diff;
}

static void test_d920l11_four_slots_no_pll1_and_verify(void) {
    uint8_t *img = alloc_d920l11_image(4u);
    uint8_t *orig = (uint8_t *)malloc(TEST_IMG_SIZE);
    uint8_t *snap = (uint8_t *)malloc(TEST_IMG_SIZE);
    ASSERT_NOT_NULL(orig);
    ASSERT_NOT_NULL(snap);
    memcpy(orig, img, TEST_IMG_SIZE);

    patch_ncl_options_t ncl_only = { .no_pll1 = true };
    patch_ncl_report_t rep;

    /* 1. Verify before patch (--no-pll1) returns 1 (unpatched). */
    ASSERT_EQ(patch_ncl_verify_image_opts(img, TEST_IMG_SIZE, &ncl_only, &rep), 1);
    ASSERT_UINT_EQ(rep.slots_found, 4u);
    ASSERT_UINT_EQ(rep.slots_already_patched, 0u);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        ASSERT_UINT_EQ(rep.slots[i].slot_offset,
                       PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE);
        ASSERT_EQ(rep.slots[i].state, PATCH_NCL_SLOT_UNPATCHED);
        ASSERT_EQ(rep.slots[i].profile, PATCH_NCL_PROFILE_D920L11_PORT0_MAC0);
        ASSERT_UINT_EQ(rep.slots[i].target_port, 0u);
        ASSERT_UINT_EQ(rep.slots[i].target_mac, 0u);
        ASSERT_UINT_EQ(rep.slots[i].speed_ability, PATCH_NCL_SPEED_ABIL_1G_10G);
        ASSERT_UINT_EQ(rep.slots[i].default_speed, PATCH_NCL_SPEED_DEFAULT_10G);
        ASSERT_FALSE(rep.slots[i].already_patched);
    }

    /* 2. Dry-run succeeds and leaves image byte-for-byte identical. */
    patch_ncl_options_t dry_opts = { .dry_run = true, .no_pll1 = true };
    ASSERT_EQ(patch_ncl_scan_and_patch(img, TEST_IMG_SIZE, &dry_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_found, 4u);
    ASSERT_UINT_EQ(rep.slots_patched, 0u);
    ASSERT_MEM_EQ(img, orig, TEST_IMG_SIZE);

    /* 3. Real patch (--no-pll1: keep default_speed = 0x01) patches all 4 slots. */
    ASSERT_EQ(patch_ncl_scan_and_patch(img, TEST_IMG_SIZE, &ncl_only, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_found, 4u);
    ASSERT_UINT_EQ(rep.slots_patched, 4u);
    ASSERT_UINT_EQ(rep.slots_already_patched, 0u);

    /* Exactly 14 bytes per slot * 4 slots = 56 bytes must have changed. */
    ASSERT_UINT_EQ(count_diff_bytes(orig, img, TEST_IMG_SIZE), 56u);

    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        const uint8_t *slot = img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE;
        ASSERT_UINT_EQ(get_le16(slot + PATCH_NCL_PORT0_SPEED_ABIL_OFF),
                       PATCH_NCL_SPEED_ABIL_1G_10G_25G);
        ASSERT_UINT_EQ(slot[PATCH_NCL_PORT0_DEF_SPEED_OFF], PATCH_NCL_SPEED_DEFAULT_10G);
        ASSERT_UINT_EQ(slot[PATCH_NCL_SERDES_EQ_MODE0_OFF], PATCH_NCL_SERDES_EQ_MODE_PER_PORT);
        ASSERT_MEM_EQ(slot + PATCH_NCL_SFP_MAC0_25G_OFF,
                      k_sfp_25g_patched, sizeof(k_sfp_25g_patched));
        ASSERT_MEM_EQ(slot + PATCH_NCL_SFP_MAC0_FALLBACK_OFF,
                      k_sfp_fb_patched, sizeof(k_sfp_fb_patched));
    }

    /* 4. Verify after patch returns 0. */
    ASSERT_EQ(patch_ncl_verify_image_opts(img, TEST_IMG_SIZE, &ncl_only, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_found, 4u);
    ASSERT_UINT_EQ(rep.slots_already_patched, 4u);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        ASSERT_EQ(rep.slots[i].state, PATCH_NCL_SLOT_PATCHED);
        ASSERT_TRUE(rep.slots[i].already_patched);
    }

    /* 5. Re-patching returns non-zero without mutating a single byte. */
    memcpy(snap, img, TEST_IMG_SIZE);
    ASSERT_NE(patch_ncl_scan_and_patch(img, TEST_IMG_SIZE, &ncl_only, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_found, 4u);
    ASSERT_UINT_EQ(rep.slots_already_patched, 4u);
    ASSERT_UINT_EQ(rep.slots_patched, 0u);
    ASSERT_MEM_EQ(img, snap, TEST_IMG_SIZE);

    free(snap);
    free(orig);
    free(img);
}

static void test_d920l11_default_speed_25g_option(void) {
    uint8_t *img = alloc_d920l11_image(4u);
    uint8_t *orig = (uint8_t *)malloc(TEST_IMG_SIZE);
    ASSERT_NOT_NULL(orig);
    memcpy(orig, img, TEST_IMG_SIZE);

    patch_ncl_options_t opts = { .dry_run = false, .set_default_speed_25g = true, .no_pll1 = true };
    patch_ncl_options_t ncl_only = { .no_pll1 = true };
    patch_ncl_report_t rep;

    ASSERT_EQ(patch_ncl_scan_and_patch(img, TEST_IMG_SIZE, &opts, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_found, 4u);
    ASSERT_UINT_EQ(rep.slots_patched, 4u);

    /* Exactly 15 bytes per slot * 4 slots = 60 bytes changed (includes default_speed). */
    ASSERT_UINT_EQ(count_diff_bytes(orig, img, TEST_IMG_SIZE), 60u);

    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        const uint8_t *slot = img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE;
        ASSERT_UINT_EQ(slot[PATCH_NCL_PORT0_DEF_SPEED_OFF], PATCH_NCL_SPEED_DEFAULT_25G);
        ASSERT_UINT_EQ(rep.slots[i].default_speed, PATCH_NCL_SPEED_DEFAULT_25G);
    }

    ASSERT_EQ(patch_ncl_verify_image_opts(img, TEST_IMG_SIZE, &ncl_only, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, TEST_IMG_SIZE, &opts, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_already_patched, 4u);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        ASSERT_UINT_EQ(rep.slots[i].default_speed, PATCH_NCL_SPEED_DEFAULT_25G);
    }

    free(orig);
    free(img);
}

static void test_partial_inter_slot_and_intra_slot_rejection(void) {
    uint8_t *img = alloc_d920l11_image(4u);
    uint8_t *snap = (uint8_t *)malloc(TEST_IMG_SIZE);
    ASSERT_NOT_NULL(snap);
    patch_ncl_options_t ncl_only = { .no_pll1 = true };
    patch_ncl_report_t rep;

    /* 1. Inter-slot partial patch: slots 0..1 patched, slots 2..3 unpatched. */
    populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET + 0u * PATCH_NCL_SLOT_SIZE, true, false);
    populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET + 1u * PATCH_NCL_SLOT_SIZE, true, false);

    ASSERT_EQ(patch_ncl_verify_image_opts(img, TEST_IMG_SIZE, &ncl_only, &rep), 1);
    ASSERT_UINT_EQ(rep.slots_found, 4u);
    ASSERT_UINT_EQ(rep.slots_already_patched, 2u);
    ASSERT_TRUE(rep.slots[0].already_patched);
    ASSERT_TRUE(rep.slots[1].already_patched);
    ASSERT_FALSE(rep.slots[2].already_patched);
    ASSERT_FALSE(rep.slots[3].already_patched);

    memcpy(snap, img, TEST_IMG_SIZE);
    ASSERT_NE(patch_ncl_scan_and_patch(img, TEST_IMG_SIZE, &ncl_only, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_patched, 0u);
    ASSERT_MEM_EQ(img, snap, TEST_IMG_SIZE);

    /* 2. Intra-slot partial patch: slot 3 has speed_ability=0x0007 but SFP[11..17] still 0. */
    for (size_t i = 0; i < 4u; i++) {
        populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE, false, false);
    }
    put_le16(img + PATCH_NCL_REGION_OFFSET + 3u * PATCH_NCL_SLOT_SIZE + PATCH_NCL_PORT0_SPEED_ABIL_OFF,
             PATCH_NCL_SPEED_ABIL_1G_10G_25G);

    memcpy(snap, img, TEST_IMG_SIZE);
    ASSERT_NE(patch_ncl_scan_and_patch(img, TEST_IMG_SIZE, &ncl_only, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_patched, 0u);
    ASSERT_EQ(rep.slots[3].state, PATCH_NCL_SLOT_INVALID);
    ASSERT_MEM_EQ(img, snap, TEST_IMG_SIZE);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, TEST_IMG_SIZE, &ncl_only, &rep), -1);

    /* 3. Intra-slot partial patch: slot 2 has SFP[11..17] patched but [23] unpatched. */
    for (size_t i = 0; i < 4u; i++) {
        populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE, false, false);
    }
    uint8_t *s2 = img + PATCH_NCL_REGION_OFFSET + 2u * PATCH_NCL_SLOT_SIZE;
    put_le16(s2 + PATCH_NCL_PORT0_SPEED_ABIL_OFF, PATCH_NCL_SPEED_ABIL_1G_10G_25G);
    memcpy(s2 + PATCH_NCL_SFP_MAC0_25G_OFF, k_sfp_25g_patched, sizeof(k_sfp_25g_patched));

    memcpy(snap, img, TEST_IMG_SIZE);
    ASSERT_NE(patch_ncl_scan_and_patch(img, TEST_IMG_SIZE, &ncl_only, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_patched, 0u);
    ASSERT_EQ(rep.slots[2].state, PATCH_NCL_SLOT_INVALID);
    ASSERT_MEM_EQ(img, snap, TEST_IMG_SIZE);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, TEST_IMG_SIZE, &ncl_only, &rep), -1);

    free(snap);
    free(img);
}

static void test_corrupt_slot_and_gap_rejection_atomic(void) {
    uint8_t *img = alloc_d920l11_image(4u);
    uint8_t *snap = (uint8_t *)malloc(TEST_IMG_SIZE);
    ASSERT_NOT_NULL(snap);
    patch_ncl_options_t ncl_only = { .no_pll1 = true };
    patch_ncl_report_t rep;

    /* 1. Corrupt byte in 0xFF padding of slot 3 -> slots 0..2 must remain untouched. */
    img[PATCH_NCL_REGION_OFFSET + 3u * PATCH_NCL_SLOT_SIZE + PATCH_NCL_DATA_SIZE + 0x100u] = 0x00u;
    memcpy(snap, img, TEST_IMG_SIZE);
    ASSERT_NE(patch_ncl_scan_and_patch(img, TEST_IMG_SIZE, &ncl_only, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_patched, 0u);
    ASSERT_EQ(rep.slots[3].state, PATCH_NCL_SLOT_INVALID);
    ASSERT_MEM_EQ(img, snap, TEST_IMG_SIZE);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, TEST_IMG_SIZE, &ncl_only, &rep), -1);

    /* 2. Corrupt SFP anchor entry [0] in slot 2 -> atomic rejection. */
    img[PATCH_NCL_REGION_OFFSET + 3u * PATCH_NCL_SLOT_SIZE + PATCH_NCL_DATA_SIZE + 0x100u] = 0xFFu;
    img[PATCH_NCL_REGION_OFFSET + 2u * PATCH_NCL_SLOT_SIZE + PATCH_NCL_SFP_MAC0_ENTRIES_OFF] ^= 0xFFu;
    memcpy(snap, img, TEST_IMG_SIZE);
    ASSERT_NE(patch_ncl_scan_and_patch(img, TEST_IMG_SIZE, &ncl_only, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_patched, 0u);
    ASSERT_EQ(rep.slots[2].state, PATCH_NCL_SLOT_INVALID);
    ASSERT_MEM_EQ(img, snap, TEST_IMG_SIZE);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, TEST_IMG_SIZE, &ncl_only, &rep), -1);

    /* 3. Non-contiguous gap: slot 1 erased (all 0xFF) while slots 0, 2, 3 populated. */
    populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET + 2u * PATCH_NCL_SLOT_SIZE, false, false);
    memset(img + PATCH_NCL_REGION_OFFSET + 1u * PATCH_NCL_SLOT_SIZE, 0xFF, PATCH_NCL_SLOT_SIZE);
    memcpy(snap, img, TEST_IMG_SIZE);
    ASSERT_NE(patch_ncl_scan_and_patch(img, TEST_IMG_SIZE, &ncl_only, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_patched, 0u);
    ASSERT_MEM_EQ(img, snap, TEST_IMG_SIZE);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, TEST_IMG_SIZE, &ncl_only, &rep), -1);

    free(snap);
    free(img);
}

static void test_non_fiber_already_25g_and_non_hi1620_rejection(void) {
    uint8_t *img = alloc_d920l11_image(4u);
    uint8_t *snap = (uint8_t *)malloc(TEST_IMG_SIZE);
    ASSERT_NOT_NULL(snap);
    patch_ncl_options_t ncl_only = { .no_pll1 = true };
    patch_ncl_report_t rep;

    /* 1. Copper-only board (W510 style: Port 0 Copper, Port 1 empty/non-Fiber). */
    for (size_t i = 0; i < 4u; i++) {
        uint8_t *slot = img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE;
        slot[PATCH_NCL_PORT0_PHY_ADDR_OFF] = 0x01u;
        slot[PATCH_NCL_PORT0_MEDIA_TYPE_OFF] = PATCH_NCL_MEDIA_COPPER;
        slot[PATCH_NCL_PORT0_DEF_SPEED_OFF] = PATCH_NCL_SPEED_DEFAULT_1G;
        put_le16(slot + PATCH_NCL_PORT0_SPEED_ABIL_OFF, 0x00C1u);
    }
    memcpy(snap, img, TEST_IMG_SIZE);
    ASSERT_NE(patch_ncl_scan_and_patch(img, TEST_IMG_SIZE, &ncl_only, &rep), 0);
    ASSERT_EQ(rep.slots[0].state, PATCH_NCL_SLOT_UNSUPPORTED);
    ASSERT_UINT_EQ(rep.slots[0].media_type, PATCH_NCL_MEDIA_COPPER);
    ASSERT_MEM_EQ(img, snap, TEST_IMG_SIZE);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, TEST_IMG_SIZE, &ncl_only, &rep), -1);

    /* 2. Native already-25G+ Fiber board (speed_ability=0x000f, non-D920L11 fallback entry). */
    for (size_t i = 0; i < 4u; i++) {
        uint8_t *slot = img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE;
        populate_d920l11_slot(slot, true, true);
        put_le16(slot + PATCH_NCL_PORT0_SPEED_ABIL_OFF, 0x000Fu); /* 1G|10G|25G|40G */
    }
    memcpy(snap, img, TEST_IMG_SIZE);
    ASSERT_NE(patch_ncl_scan_and_patch(img, TEST_IMG_SIZE, &ncl_only, &rep), 0);
    ASSERT_EQ(rep.slots[0].state, PATCH_NCL_SLOT_UNSUPPORTED);
    ASSERT_MEM_EQ(img, snap, TEST_IMG_SIZE);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, TEST_IMG_SIZE, &ncl_only, &rep), -1);

    /* 3. Non-Hi1620 image (pseudo-random bytes across 0x480000..0x4bffff). */
    for (size_t i = 0; i < PATCH_NCL_REGION_SIZE; i++) {
        img[PATCH_NCL_REGION_OFFSET + i] = (uint8_t)((i * 73u + 19u) & 0xFFu);
    }
    memcpy(snap, img, TEST_IMG_SIZE);
    ASSERT_NE(patch_ncl_scan_and_patch(img, TEST_IMG_SIZE, &ncl_only, &rep), 0);
    ASSERT_EQ(rep.slots[0].state, PATCH_NCL_SLOT_INVALID);
    ASSERT_MEM_EQ(img, snap, TEST_IMG_SIZE);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, TEST_IMG_SIZE, &ncl_only, &rep), -1);

    /* 4. Completely erased 0xFF NCL region. */
    memset(img + PATCH_NCL_REGION_OFFSET, 0xFF, PATCH_NCL_REGION_SIZE);
    memcpy(snap, img, TEST_IMG_SIZE);
    ASSERT_NE(patch_ncl_scan_and_patch(img, TEST_IMG_SIZE, &ncl_only, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_found, 0u);
    ASSERT_MEM_EQ(img, snap, TEST_IMG_SIZE);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, TEST_IMG_SIZE, &ncl_only, &rep), -1);

    free(snap);
    free(img);
}

static void test_boundary_sizes_and_region_api(void) {
    patch_ncl_options_t ncl_only = { .no_pll1 = true };
    patch_ncl_report_t rep;

    /* NULL and undersized buffers. */
    ASSERT_NE(patch_ncl_scan_and_patch(NULL, TEST_IMG_SIZE, NULL, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image(NULL, TEST_IMG_SIZE, &rep), -1);

    uint8_t tiny[64];
    memset(tiny, 0xFF, sizeof(tiny));
    ASSERT_NE(patch_ncl_scan_and_patch(tiny, sizeof(tiny), &ncl_only, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(tiny, sizeof(tiny), &ncl_only, &rep), -1);
    ASSERT_NE(patch_ncl_scan_and_patch(tiny, PATCH_NCL_MIN_IMAGE_SIZE - 1u, &ncl_only, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(tiny, PATCH_NCL_MIN_IMAGE_SIZE - 1u, &ncl_only, &rep), -1);

    /* Exact minimum full image size (0x4c0000) in --no-pll1 mode. */
    uint8_t *exact_img = (uint8_t *)malloc(PATCH_NCL_MIN_IMAGE_SIZE);
    ASSERT_NOT_NULL(exact_img);
    memset(exact_img, 0xFF, PATCH_NCL_MIN_IMAGE_SIZE);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        populate_d920l11_slot(exact_img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE,
                              false, false);
    }
    ASSERT_EQ(patch_ncl_verify_image_opts(exact_img, PATCH_NCL_MIN_IMAGE_SIZE, &ncl_only, &rep), 1);
    ASSERT_EQ(patch_ncl_scan_and_patch(exact_img, PATCH_NCL_MIN_IMAGE_SIZE, &ncl_only, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_patched, 4u);
    ASSERT_EQ(patch_ncl_verify_image_opts(exact_img, PATCH_NCL_MIN_IMAGE_SIZE, &ncl_only, &rep), 0);
    free(exact_img);

    /* Direct 256 KiB region API (used for NCL-only 256 KiB slices). */
    uint8_t *region = (uint8_t *)malloc(PATCH_NCL_REGION_SIZE);
    ASSERT_NOT_NULL(region);
    memset(region, 0xFF, PATCH_NCL_REGION_SIZE);
    populate_d920l11_slot(region, false, false); /* 1 populated slot + 3 trailing empty */

    ASSERT_NE(patch_ncl_patch_region(region, PATCH_NCL_REGION_SIZE - 1u,
                                     PATCH_NCL_REGION_OFFSET, NULL, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_region(region, PATCH_NCL_REGION_SIZE - 1u,
                                      PATCH_NCL_REGION_OFFSET, &rep), -1);

    ASSERT_EQ(patch_ncl_verify_region(region, PATCH_NCL_REGION_SIZE,
                                      PATCH_NCL_REGION_OFFSET, &rep), 1);
    ASSERT_UINT_EQ(rep.slots_found, 1u);
    ASSERT_EQ(patch_ncl_patch_region(region, PATCH_NCL_REGION_SIZE,
                                     PATCH_NCL_REGION_OFFSET, NULL, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_found, 1u);
    ASSERT_UINT_EQ(rep.slots_patched, 1u);
    ASSERT_EQ(patch_ncl_verify_region(region, PATCH_NCL_REGION_SIZE,
                                      PATCH_NCL_REGION_OFFSET, &rep), 0);
    free(region);
}

static void test_fv00_pll1_only_patch_verify_and_idempotency(void) {
    const size_t img_size = 10u * 1024u * 1024u; /* 0x000000..0x9fffff */
    uint8_t *img = (uint8_t *)malloc(img_size);
    uint8_t *orig = (uint8_t *)malloc(img_size);
    uint8_t *snap = (uint8_t *)malloc(img_size);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(orig);
    ASSERT_NOT_NULL(snap);
    memset(img, 0xFF, img_size);

    /* Populate unpatched D920L11 NCL (must stay untouched under --pll1-only). */
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE, false, false);
    }
    /* Plant a decoy Nimbus PLL sequence inside BL1 [0..0x400000] (must never be touched). */
    emit_nimbus_pll_seq(img, 0x10000u, 0x0628u, 0x0428u, false);
    /* Build valid unpatched FV00 at 0x800000. */
    size_t pll1_off = build_synthetic_fv00(img, 0x800000u, 0x60000u,
                                           0x0628u, 0x0428u, false, false, false, false);
    memcpy(orig, img, img_size);

    patch_ncl_options_t pll1_opts = {
        .dry_run = false,
        .set_default_speed_25g = false,
        .patch_nic_pll1_2g = false,
        .pll1_only = true,
    };
    patch_ncl_report_t rep;

    /* 1. Mutual exclusion: --pll1-only + --default-speed-25g rejected. */
    patch_ncl_options_t bad_opts = pll1_opts;
    bad_opts.set_default_speed_25g = true;
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &bad_opts, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &bad_opts, &rep), -1);
    ASSERT_MEM_EQ(img, orig, img_size);

    /* 2. Verify before patch returns 1 (unpatched). */
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), 1);
    ASSERT_TRUE(rep.ncl_skipped);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 1u);
    ASSERT_UINT_EQ(rep.pll1_sites_already_patched, 0u);
    ASSERT_UINT_EQ(rep.pll1_sites[0].fv_offset, 0x800000u);
    ASSERT_UINT_EQ(rep.pll1_sites[0].site_offset, pll1_off);
    ASSERT_UINT_EQ(rep.pll1_sites[0].movk_pd_offset, pll1_off + 4u);
    ASSERT_UINT_EQ(rep.pll1_sites[0].movk_pu_offset, pll1_off + 28u);
    ASSERT_UINT_EQ(rep.pll1_sites[0].base_reg, 24u);
    ASSERT_EQ(rep.pll1_sites[0].state, PATCH_NCL_PLL1_UNPATCHED);

    /* 3. Dry-run succeeds without modifying any byte. */
    patch_ncl_options_t dry_opts = pll1_opts;
    dry_opts.dry_run = true;
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, &dry_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 1u);
    ASSERT_UINT_EQ(rep.pll1_sites_patched, 0u);
    ASSERT_MEM_EQ(img, orig, img_size);

    /* 4. Real --pll1-only patch modifies strictly the 2 NIC_PLL1 movk instructions. */
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_TRUE(rep.ncl_skipped);
    ASSERT_UINT_EQ(rep.slots_patched, 0u);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 1u);
    ASSERT_UINT_EQ(rep.pll1_sites_patched, 1u);

    /* 2 movk instructions patched (0x72a0c501->0x72a0c481, 0x72a08501->0x72a08481 = 4 changed bytes). */
    ASSERT_UINT_EQ(get_le32(img + pll1_off + 4u), PATCH_NCL_INSN_MOVK_PD_2G);
    ASSERT_UINT_EQ(get_le32(img + pll1_off + 28u), PATCH_NCL_INSN_MOVK_PU_2G);
    ASSERT_UINT_EQ(count_diff_bytes(orig, img, img_size), 4u);
    /* BL1, NCL, NIC_PLL0, and IO_PLL must be byte-for-byte untouched. */
    ASSERT_MEM_EQ(img, orig, 0x800000u);
    ASSERT_MEM_EQ(img + pll1_off - 80u, orig + pll1_off - 80u, 80u); /* NIC_PLL0 + gap */
    ASSERT_MEM_EQ(img + pll1_off + 40u, orig + pll1_off + 40u, 40u); /* IO_PLL */

    /* 5. Verify after patch returns 0; --no-pll1 verify still returns 1 (NCL untouched), default verify returns 1. */
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_already_patched, 1u);
    patch_ncl_options_t ncl_only = { .no_pll1 = true };
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only, &rep), 1);
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 1);

    /* 6. Idempotent re-patch returns non-zero without mutating a single byte. */
    memcpy(snap, img, img_size);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 1u);
    ASSERT_UINT_EQ(rep.pll1_sites_already_patched, 1u);
    ASSERT_UINT_EQ(rep.pll1_sites_patched, 0u);
    ASSERT_MEM_EQ(img, snap, img_size);

    free(snap);
    free(orig);
    free(img);
}

static void test_fv00_default_and_nic_pll1_2g_with_and_without_l11_ncl(void) {
    const size_t img_size = 10u * 1024u * 1024u;
    uint8_t *img = (uint8_t *)malloc(img_size);
    uint8_t *orig = (uint8_t *)malloc(img_size);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(orig);

    patch_ncl_options_t combo_opts = {
        .dry_run = false,
        .set_default_speed_25g = false,
        .no_pll1 = false,
        .patch_nic_pll1_2g = true,
        .pll1_only = false,
    };
    patch_ncl_options_t ncl_only = { .no_pll1 = true };
    patch_ncl_report_t rep;

    /* Case A: D920L11 Fiber NCL + unpatched FV00 with NULL opts (DEFAULT) -> patches both NCL and FV00. */
    memset(img, 0xFF, img_size);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE, false, false);
    }
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);
    memcpy(orig, img, img_size);

    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 1);
    ASSERT_FALSE(rep.ncl_skipped);
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, NULL, &rep), 0);
    ASSERT_FALSE(rep.ncl_skipped);
    ASSERT_UINT_EQ(rep.slots_patched, 4u);
    ASSERT_UINT_EQ(rep.pll1_sites_patched, 1u);
    ASSERT_UINT_EQ(count_diff_bytes(orig, img, img_size), 56u + 4u);
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &combo_opts, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only, &rep), 0);

    /* Case B: D920L11 NCL already patched + unpatched FV00 -> leaves NCL, patches FV00. */
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);
    memcpy(orig, img, img_size);
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 1);
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, &combo_opts, &rep), 0);
    ASSERT_FALSE(rep.ncl_skipped);
    ASSERT_UINT_EQ(rep.slots_already_patched, 4u);
    ASSERT_UINT_EQ(rep.slots_patched, 0u);
    ASSERT_UINT_EQ(rep.pll1_sites_patched, 1u);
    ASSERT_UINT_EQ(count_diff_bytes(orig, img, img_size), 4u);
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 0);

    /* Case C: Copper-only (W510) NCL + unpatched FV00 -> --no-pll1 fails; default skips NCL and patches FV00. */
    memset(img, 0xFF, img_size);
    uint8_t *s0 = img + PATCH_NCL_REGION_OFFSET;
    populate_d920l11_slot(s0, false, false);
    s0[PATCH_NCL_PORT0_PHY_ADDR_OFF] = 0x03u;
    s0[PATCH_NCL_PORT0_MEDIA_TYPE_OFF] = PATCH_NCL_MEDIA_COPPER;
    s0[PATCH_NCL_PORT0_DEF_SPEED_OFF] = PATCH_NCL_SPEED_DEFAULT_1G;
    put_le16(s0 + PATCH_NCL_PORT0_SPEED_ABIL_OFF, 0x00C1u);
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);
    memcpy(orig, img, img_size);

    /* --no-pll1 (NCL-only) must still fail on Copper-only board. */
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &ncl_only, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only, &rep), -1);

    /* Default (NULL opts) skips Copper-only NCL and patches FV00 cleanly. */
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 1);
    ASSERT_TRUE(rep.ncl_skipped);
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, NULL, &rep), 0);
    ASSERT_TRUE(rep.ncl_skipped);
    ASSERT_UINT_EQ(rep.slots_patched, 0u);
    ASSERT_UINT_EQ(rep.pll1_sites_patched, 1u);
    ASSERT_UINT_EQ(count_diff_bytes(orig, img, img_size), 4u);
    ASSERT_MEM_EQ(img + PATCH_NCL_REGION_OFFSET, orig + PATCH_NCL_REGION_OFFSET, PATCH_NCL_REGION_SIZE);
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 0);

    free(orig);
    free(img);
}

static void test_fv00_dual_fv_w510_order_b_and_mixed(void) {
    const size_t img_size = 14u * 1024u * 1024u; /* covers 0x800000 and 0xC00000 */
    uint8_t *img = (uint8_t *)malloc(img_size);
    uint8_t *orig = (uint8_t *)malloc(img_size);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(orig);
    memset(img, 0xFF, img_size);

    /* Build dual FV00 (W510-like at 0x800000 and 0xC00000) using Order B scheduling. */
    size_t site1 = build_synthetic_fv00(img, 0x800000u, 0xA0000u,
                                        0x0628u, 0x0428u, true, false, false, false);
    size_t site2 = build_synthetic_fv00(img, 0xC00000u, 0xA0000u,
                                        0x0628u, 0x0428u, true, false, false, false);
    memcpy(orig, img, img_size);

    patch_ncl_options_t pll1_opts = { .pll1_only = true };
    patch_ncl_report_t rep;

    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), 1);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 2u);
    ASSERT_UINT_EQ(rep.pll1_sites_already_patched, 0u);
    ASSERT_UINT_EQ(rep.pll1_sites[0].fv_offset, 0x800000u);
    ASSERT_UINT_EQ(rep.pll1_sites[0].movk_pd_offset, site1 + 8u);  /* Order B: movk at +8/+32 */
    ASSERT_UINT_EQ(rep.pll1_sites[0].movk_pu_offset, site1 + 32u);
    ASSERT_UINT_EQ(rep.pll1_sites[1].fv_offset, 0xC00000u);
    ASSERT_UINT_EQ(rep.pll1_sites[1].movk_pd_offset, site2 + 8u);
    ASSERT_UINT_EQ(rep.pll1_sites[1].movk_pu_offset, site2 + 32u);

    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 2u);
    ASSERT_UINT_EQ(rep.pll1_sites_patched, 2u);
    ASSERT_UINT_EQ(count_diff_bytes(orig, img, img_size), 8u); /* 4 bytes per FV * 2 FVs */
    ASSERT_UINT_EQ(get_le32(img + site1 + 8u), PATCH_NCL_INSN_MOVK_PD_2G);
    ASSERT_UINT_EQ(get_le32(img + site1 + 32u), PATCH_NCL_INSN_MOVK_PU_2G);
    ASSERT_UINT_EQ(get_le32(img + site2 + 8u), PATCH_NCL_INSN_MOVK_PD_2G);
    ASSERT_UINT_EQ(get_le32(img + site2 + 32u), PATCH_NCL_INSN_MOVK_PU_2G);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), 0);

    /* Mixed state (like S1 already 2 GHz + S0 at 1 GHz): patches only the unpatched site. */
    build_synthetic_fv00(img, 0xC00000u, 0xA0000u, 0x0628u, 0x0428u, true, false, false, false);
    memcpy(orig, img, img_size);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), 1);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 2u);
    ASSERT_UINT_EQ(rep.pll1_sites_already_patched, 1u);
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_patched, 1u);
    ASSERT_UINT_EQ(count_diff_bytes(orig, img, img_size), 4u);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), 0);

    free(orig);
    free(img);
}

static void test_fv00_corrupt_checksum_compressed_and_atomic_rejection(void) {
    const size_t img_size = 10u * 1024u * 1024u;
    uint8_t *img = (uint8_t *)malloc(img_size);
    uint8_t *snap = (uint8_t *)malloc(img_size);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(snap);

    patch_ncl_options_t combo_opts = { .patch_nic_pll1_2g = true };
    patch_ncl_options_t pll1_opts = { .pll1_only = true };
    patch_ncl_report_t rep;

    /* 1. Half-patched NIC_PLL1 (0x0624 + 0x0428) -> atomic rejection (even valid NCL untouched!). */
    memset(img, 0xFF, img_size);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE, false, false);
    }
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0624u, 0x0428u, false, false, false, false);
    memcpy(snap, img, img_size);

    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &combo_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_invalid, 1u);
    ASSERT_UINT_EQ(rep.slots_patched, 0u);
    ASSERT_MEM_EQ(img, snap, img_size);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &combo_opts, &rep), -1);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), -1);

    /* 2. FFS_ATTRIB_CHECKSUM set -> rejected atomically. */
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, true, false, false);
    memcpy(snap, img, img_size);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_invalid, 1u);
    ASSERT_MEM_EQ(img, snap, img_size);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), -1);

    /* 3. Compressed section (EFI_SECTION_COMPRESSION = 0x01) -> ignored, 0 sites found. */
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, true, false);
    memcpy(snap, img, img_size);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 0u);
    ASSERT_MEM_EQ(img, snap, img_size);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), -1);

    /* 4. Corrupt FV header checksum -> ignored, 0 sites found. */
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, true);
    memcpy(snap, img, img_size);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 0u);
    ASSERT_MEM_EQ(img, snap, img_size);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), -1);

    /* 5. No FV00 at all (only BL1 decoy sequence) -> 0 sites found, BL1 untouched. */
    memset(img, 0xFF, img_size);
    emit_nimbus_pll_seq(img, 0x10000u, 0x0628u, 0x0428u, false);
    memcpy(snap, img, img_size);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 0u);
    ASSERT_MEM_EQ(img, snap, img_size);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), -1);

    free(snap);
    free(img);
}

static void test_fv00_single_fv_mixed_anchors_and_overflow(void) {
    const size_t img_size = 10u * 1024u * 1024u;
    uint8_t *img = (uint8_t *)malloc(img_size);
    uint8_t *orig = (uint8_t *)malloc(img_size);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(orig);

    patch_ncl_options_t pll1_opts = { .pll1_only = true };
    patch_ncl_report_t rep;

    /* 1. D920S10-like single FV with 2 sites: site 1 already 2000 MHz + site 2 at 1000 MHz. */
    memset(img, 0xFF, img_size);
    size_t s1 = build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0624u, 0x0424u, false, false, false, false);
    size_t s2 = emit_nimbus_pll_seq(img, 0x806000u, 0x0628u, 0x0428u, false);
    memcpy(orig, img, img_size);

    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), 1);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 2u);
    ASSERT_UINT_EQ(rep.pll1_sites_already_patched, 1u);
    ASSERT_UINT_EQ(rep.pll1_sites[0].site_offset, s1);
    ASSERT_EQ(rep.pll1_sites[0].state, PATCH_NCL_PLL1_PATCHED);
    ASSERT_UINT_EQ(rep.pll1_sites[1].site_offset, s2);
    ASSERT_EQ(rep.pll1_sites[1].state, PATCH_NCL_PLL1_UNPATCHED);

    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_patched, 1u);
    ASSERT_UINT_EQ(count_diff_bytes(orig, img, img_size), 4u);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), 0);

    /* 2. Missing NIC_PLL0 anchor (wipe preceding PLL0 block with NOPs) -> 0 sites found. */
    memset(img, 0xFF, img_size);
    size_t p1 = build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);
    for (size_t off = p1 - 80u; off < p1; off += 4u) {
        put_le32(img + off, 0xD503201Fu);
    }
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 0u);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), -1);

    /* 3. Mismatched IO_PLL anchor (corrupt IO_PLL imm_lo) -> 0 sites found. */
    memset(img, 0xFF, img_size);
    p1 = build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);
    put_le32(img + p1 + 40u, encode_mov_w1_imm16(0x0701u)); /* not 0x0601 */
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 0u);

    /* 4. > PATCH_NCL_MAX_PLL1_SITES (9 sites) -> overflow rejected atomically. */
    memset(img, 0xFF, img_size);
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);
    for (size_t k = 1u; k <= PATCH_NCL_MAX_PLL1_SITES; k++) {
        emit_nimbus_pll_seq(img, 0x803000u + k * 0x400u, 0x0628u, 0x0428u, false);
    }
    memcpy(orig, img, img_size);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_MEM_EQ(img, orig, img_size);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), -1);

    free(orig);
    free(img);
}

static void test_fv00_ffs_variants_and_integrity_checks(void) {
    const size_t img_size = 10u * 1024u * 1024u;
    uint8_t *img = (uint8_t *)malloc(img_size);
    uint8_t *orig = (uint8_t *)malloc(img_size);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(orig);

    patch_ncl_options_t pll1_opts = { .pll1_only = true };
    patch_ncl_report_t rep;

    /* 1. FFS with EFI_FILE_DELETED (0xE8 ^ 0xFF = 0x17) is skipped; valid FFS after it IS found. */
    memset(img, 0xFF, img_size);
    init_fv_header(img, 0x800000u, 0x60000u, false);
    /* FFS[0] deleted at +0x48, size 0x4000 */
    uint8_t *f0 = img + 0x800048u;
    memset(f0, 0x00, 0x4000u);
    f0[17] = 0xAAu;
    f0[18] = 0x01u; /* FFS_TYPE_RAW */
    f0[19] = 0x00u;
    f0[20] = 0x00u;
    f0[21] = 0x40u;
    f0[22] = 0x00u;
    f0[23] = 0xE8u; /* DELETED set */
    finalize_ffs_header_checksum(f0, 24u);
    emit_nimbus_pll_seq(img, 0x801000u, 0x0628u, 0x0428u, false);

    /* FFS[1] valid RAW file at +0x4048, size 0x4000 */
    uint8_t *f1 = img + 0x804048u;
    memset(f1, 0x00, 0x4000u);
    f1[17] = 0xAAu;
    f1[18] = 0x01u; /* FFS_TYPE_RAW */
    f1[19] = 0x00u;
    f1[20] = 0x00u;
    f1[21] = 0x40u;
    f1[22] = 0x00u;
    f1[23] = 0xF8u; /* DATA_VALID set, DELETED clear */
    finalize_ffs_header_checksum(f1, 24u);
    size_t valid_raw_site = emit_nimbus_pll_seq(img, 0x805000u, 0x0628u, 0x0428u, false);

    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), 1);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 1u);
    ASSERT_UINT_EQ(rep.pll1_sites[0].site_offset, valid_raw_site);
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_patched, 1u);
    /* Deleted FFS[0] site must remain untouched */
    ASSERT_UINT_EQ(get_le32(img + 0x801000u + 80u + 4u), PATCH_NCL_INSN_MOVK_PD_1G);

    /* 2. Bad FFS header checksum -> rejected (0 sites found). */
    memset(img, 0xFF, img_size);
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);
    img[0x800FE8u + 16u] ^= 0x01u; /* corrupt FFS[1] header checksum */
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 0u);

    /* 3. FFS_ATTRIB_CHECKSUM == 0 with ffs[17] != 0xAA -> skipped (0 sites found). */
    memset(img, 0xFF, img_size);
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);
    img[0x800FE8u + 17u] = 0x55u; /* invalid fixed checksum */
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 0u);

    /* 4. FFS_ATTRIB_LARGE_FILE (32-byte header) + EFI_COMMON_SECTION_HEADER2 (8-byte header). */
    memset(img, 0xFF, img_size);
    init_fv_header(img, 0x800000u, 0x60000u, false);
    uint8_t *fl = img + 0x800048u;
    size_t fl_size = 0x10000u;
    memset(fl, 0x00, fl_size);
    fl[17] = 0xAAu;
    fl[18] = 0x03u; /* SEC */
    fl[19] = 0x01u; /* FFS_ATTRIB_LARGE_FILE */
    fl[23] = 0xF8u;
    put_le64(fl + 24u, (uint64_t)fl_size);
    finalize_ffs_header_checksum(fl, 32u);

    /* Section header2: 0xFFFFFF + 4-byte size */
    uint8_t *sh2 = fl + 32u;
    size_t s2_size = fl_size - 32u;
    sh2[0] = 0xFFu;
    sh2[1] = 0xFFu;
    sh2[2] = 0xFFu;
    sh2[3] = 0x10u; /* EFI_SECTION_PE32 */
    put_le32(sh2 + 4u, (uint32_t)s2_size);
    size_t large_site = emit_nimbus_pll_seq(img, 0x802000u, 0x0628u, 0x0428u, false);

    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), 1);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 1u);
    ASSERT_UINT_EQ(rep.pll1_sites[0].site_offset, large_site);
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &pll1_opts, &rep), 0);

    /* 5. Truncated FFS length (> fv_end - cur) and truncated section length (> fend - scur). */
    memset(img, 0xFF, img_size);
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);
    /* Make FFS[1] claim size 0x70000 > remaining FV */
    img[0x800FE8u + 20u] = 0x00u;
    img[0x800FE8u + 21u] = 0x00u;
    img[0x800FE8u + 22u] = 0x07u;
    finalize_ffs_header_checksum(img + 0x800FE8u, 24u);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 0u);

    /* Make Section 0 claim size > FFS[1] body */
    memset(img, 0xFF, img_size);
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);
    img[0x801000u + 0u] = 0x00u;
    img[0x801000u + 1u] = 0x00u;
    img[0x801000u + 2u] = 0x02u; /* 0x20000 > 0x10000 */
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &pll1_opts, &rep), 0);
    ASSERT_UINT_EQ(rep.pll1_sites_found, 0u);

    free(orig);
    free(img);
}

static void test_corrupt_l11_slot_invalid_wraparound_and_verify_25g(void) {
    const size_t img_size = 10u * 1024u * 1024u;
    uint8_t *img = (uint8_t *)malloc(img_size);
    uint8_t *snap = (uint8_t *)malloc(img_size);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(snap);

    patch_ncl_options_t combo_opts = { .patch_nic_pll1_2g = true };
    patch_ncl_report_t rep;

    /* 1. Patched L11 slot with corrupted default_speed=0x99 -> INVALID; --nic-pll1-2g aborts! */
    memset(img, 0xFF, img_size);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE, true, false);
    }
    img[PATCH_NCL_REGION_OFFSET + PATCH_NCL_PORT0_DEF_SPEED_OFF] = 0x99u;
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);
    memcpy(snap, img, img_size);

    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &combo_opts, &rep), 0);
    ASSERT_EQ(rep.slots[0].state, PATCH_NCL_SLOT_INVALID);
    ASSERT_FALSE(rep.ncl_skipped);
    ASSERT_MEM_EQ(img, snap, img_size);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &combo_opts, &rep), -1);

    /* 2. Patched L11 slot with eq_grp4_w2 == 0 -> INVALID; --nic-pll1-2g aborts! */
    populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET, true, false);
    put_le32(img + PATCH_NCL_REGION_OFFSET + PATCH_NCL_SERDES_EQ_GRP4_25G_W2, 0u);
    memcpy(snap, img, img_size);

    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &combo_opts, &rep), 0);
    ASSERT_EQ(rep.slots[0].state, PATCH_NCL_SLOT_INVALID);
    ASSERT_FALSE(rep.ncl_skipped);
    ASSERT_MEM_EQ(img, snap, img_size);

    /* 3. Slice size_t wraparound check. */
    ASSERT_NE(patch_ncl_scan_and_patch_slice(img, 0x100000u, SIZE_MAX - 0x1000u, &combo_opts, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_slice(img, 0x100000u, SIZE_MAX - 0x1000u, &combo_opts, &rep), -1);

    /* 4. --verify with set_default_speed_25g enforces default_speed == 0x02. */
    memset(img, 0xFF, img_size);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE, true, false);
    }
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0624u, 0x0424u, false, false, false, false);

    patch_ncl_options_t v_def10 = { .no_pll1 = true, .set_default_speed_25g = false };
    patch_ncl_options_t v_def25 = { .no_pll1 = true, .set_default_speed_25g = true };
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &v_def10, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &v_def25, &rep), 1);

    patch_ncl_options_t v_combo25 = { .set_default_speed_25g = true };
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &v_combo25, &rep), 1);

    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE, true, true);
    }
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &v_def25, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &v_combo25, &rep), 0);

    free(snap);
    free(img);
}

static void test_d920s10_mac2_ncl_and_default_pll1(void) {
    const size_t img_size = 10u * 1024u * 1024u;
    uint8_t *img = (uint8_t *)malloc(img_size);
    uint8_t *orig = (uint8_t *)malloc(img_size);
    uint8_t *snap = (uint8_t *)malloc(img_size);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(orig);
    ASSERT_NOT_NULL(snap);

    patch_ncl_options_t ncl_only = { .no_pll1 = true };
    patch_ncl_options_t ncl_only_25g = { .no_pll1 = true, .set_default_speed_25g = true };
    patch_ncl_report_t rep;

    /* 1. Single populated D920S10 slot (slots 1..3 empty) + FV00: --no-pll1 mode. */
    memset(img, 0xFF, img_size);
    populate_d920s10_slot(img + PATCH_NCL_REGION_OFFSET, false, PATCH_NCL_SPEED_DEFAULT_1G);
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);
    memcpy(orig, img, img_size);

    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only, &rep), 1);
    ASSERT_UINT_EQ(rep.slots_found, 1u);
    ASSERT_EQ(rep.slots[0].state, PATCH_NCL_SLOT_UNPATCHED);
    ASSERT_EQ(rep.slots[0].profile, PATCH_NCL_PROFILE_D920S10_PORT1_MAC2);
    ASSERT_UINT_EQ(rep.slots[0].target_port, 1u);
    ASSERT_UINT_EQ(rep.slots[0].target_mac, 2u);
    ASSERT_UINT_EQ(rep.slots[0].media_type, PATCH_NCL_MEDIA_FIBER);
    ASSERT_UINT_EQ(rep.slots[0].phy_addr, PATCH_NCL_PHY_NONE);
    ASSERT_UINT_EQ(rep.slots[0].speed_ability, PATCH_NCL_SPEED_ABIL_1G_BIT);
    ASSERT_UINT_EQ(rep.slots[0].default_speed, PATCH_NCL_SPEED_DEFAULT_1G);

    /* Dry-run leaves image untouched. */
    patch_ncl_options_t dry_ncl = { .dry_run = true, .no_pll1 = true };
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, &dry_ncl, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_patched, 0u);
    ASSERT_MEM_EQ(img, orig, img_size);

    /* Patch NCL-only: strictly 17 bytes changed (Port 0 & FV00 untouched!). */
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, &ncl_only, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_found, 1u);
    ASSERT_UINT_EQ(rep.slots_patched, 1u);
    ASSERT_UINT_EQ(count_diff_bytes(orig, img, img_size), 17u);

    const uint8_t *slot = img + PATCH_NCL_REGION_OFFSET;
    const uint8_t *orig_slot = orig + PATCH_NCL_REGION_OFFSET;
    /* Port 0 must be completely untouched. */
    ASSERT_MEM_EQ(slot + PATCH_NCL_PORT0_OFFSET, orig_slot + PATCH_NCL_PORT0_OFFSET, 32u);
    /* Port 1 & MAC 2 SFP updated. */
    ASSERT_UINT_EQ(get_le16(slot + PATCH_NCL_PORT1_SPEED_ABIL_OFF), PATCH_NCL_SPEED_ABIL_1G_10G_25G);
    ASSERT_UINT_EQ(slot[PATCH_NCL_PORT1_DEF_SPEED_OFF], PATCH_NCL_SPEED_DEFAULT_1G);
    ASSERT_UINT_EQ(get_le32(slot + PATCH_NCL_SERDES_EQ_MODE2_OFF), PATCH_NCL_SERDES_EQ_MODE_PER_PORT);
    ASSERT_MEM_EQ(slot + PATCH_NCL_SFP_MAC2_25G_OFF, k_sfp_25g_patched, sizeof(k_sfp_25g_patched));
    ASSERT_MEM_EQ(slot + PATCH_NCL_SFP_MAC2_10G_OFF, k_sfp_18_22, PATCH_NCL_SFP_MAC2_10G_LEN);
    ASSERT_MEM_EQ(slot + PATCH_NCL_SFP_MAC2_FALLBACK_OFF, k_sfp_fb_patched, sizeof(k_sfp_fb_patched));
    /* FV00 untouched in --no-pll1 mode. */
    ASSERT_MEM_EQ(img + 0x800000u, orig + 0x800000u, 0x60000u);

    /* Verify NCL-only returns 0 (accepts default_speed 0x00, 0x01, 0x02), while --default-speed-25g returns 1. */
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only_25g, &rep), 1);
    img[PATCH_NCL_REGION_OFFSET + PATCH_NCL_PORT1_DEF_SPEED_OFF] = PATCH_NCL_SPEED_DEFAULT_10G;
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only_25g, &rep), 1);
    img[PATCH_NCL_REGION_OFFSET + PATCH_NCL_PORT1_DEF_SPEED_OFF] = PATCH_NCL_SPEED_DEFAULT_25G;
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only_25g, &rep), 0);

    /* Re-patch returns non-zero without mutating bytes. */
    memcpy(snap, img, img_size);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &ncl_only, &rep), 0);
    ASSERT_MEM_EQ(img, snap, img_size);

    /* 2. Default mode (opts == NULL: NCL + FV00 PLL1) on stock S10 -> 17 + 4 = 21 bytes! */
    memcpy(img, orig, img_size);
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 1);
    ASSERT_FALSE(rep.ncl_skipped);
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, NULL, &rep), 0);
    ASSERT_FALSE(rep.ncl_skipped);
    ASSERT_UINT_EQ(rep.slots_patched, 1u);
    ASSERT_UINT_EQ(rep.pll1_sites_patched, 1u);
    ASSERT_UINT_EQ(count_diff_bytes(orig, img, img_size), 21u);
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 0);

    /* 3. --default-speed-25g + --no-pll1 -> 18 bytes changed (sets default_speed=0x02). */
    memcpy(img, orig, img_size);
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, &ncl_only_25g, &rep), 0);
    ASSERT_UINT_EQ(count_diff_bytes(orig, img, img_size), 18u);
    ASSERT_UINT_EQ(img[PATCH_NCL_REGION_OFFSET + PATCH_NCL_PORT1_DEF_SPEED_OFF],
                   PATCH_NCL_SPEED_DEFAULT_25G);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only_25g, &rep), 0);

    /* 4. S10 with eq_mode[2] == CABLE (0x02): accepted & patched to PER_PORT (0x01) (+1 byte = 18). */
    memcpy(img, orig, img_size);
    put_le32(img + PATCH_NCL_REGION_OFFSET + PATCH_NCL_SERDES_EQ_MODE2_OFF,
             PATCH_NCL_SERDES_EQ_MODE_CABLE);
    memcpy(snap, img, img_size);
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, &ncl_only, &rep), 0);
    ASSERT_UINT_EQ(count_diff_bytes(snap, img, img_size), 18u);
    ASSERT_UINT_EQ(get_le32(img + PATCH_NCL_REGION_OFFSET + PATCH_NCL_SERDES_EQ_MODE2_OFF),
                   PATCH_NCL_SERDES_EQ_MODE_PER_PORT);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only, &rep), 0);

    free(snap);
    free(orig);
    free(img);
}

static void test_d920s10_corrupt_partial_unsupported_and_option_conflicts(void) {
    const size_t img_size = 10u * 1024u * 1024u;
    uint8_t *img = (uint8_t *)malloc(img_size);
    uint8_t *snap = (uint8_t *)malloc(img_size);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(snap);

    patch_ncl_options_t ncl_only = { .no_pll1 = true };
    patch_ncl_report_t rep;

    /* 1. Mutual exclusion matrix (all contradictory combinations rejected). */
    memset(img, 0xFF, img_size);
    populate_d920s10_slot(img + PATCH_NCL_REGION_OFFSET, false, PATCH_NCL_SPEED_DEFAULT_1G);
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);
    memcpy(snap, img, img_size);

    patch_ncl_options_t bad1 = { .no_pll1 = true, .pll1_only = true };
    patch_ncl_options_t bad2 = { .no_pll1 = true, .patch_nic_pll1_2g = true };
    patch_ncl_options_t bad3 = { .pll1_only = true, .patch_nic_pll1_2g = true };
    patch_ncl_options_t bad4 = { .pll1_only = true, .set_default_speed_25g = true };
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &bad1, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &bad1, &rep), -1);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &bad2, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &bad2, &rep), -1);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &bad3, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &bad3, &rep), -1);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &bad4, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &bad4, &rep), -1);
    ASSERT_MEM_EQ(img, snap, img_size);

    /* 2. Partial S10: speed_ability=0x0007 but MAC2 [18..21] still unpatched -> INVALID, default mode aborts! */
    put_le16(img + PATCH_NCL_REGION_OFFSET + PATCH_NCL_PORT1_SPEED_ABIL_OFF, PATCH_NCL_SPEED_ABIL_1G_10G_25G);
    memcpy(img + PATCH_NCL_REGION_OFFSET + PATCH_NCL_SFP_MAC2_25G_OFF, k_sfp_25g_patched, sizeof(k_sfp_25g_patched));
    memcpy(img + PATCH_NCL_REGION_OFFSET + PATCH_NCL_SFP_MAC2_FALLBACK_OFF, k_sfp_fb_patched, sizeof(k_sfp_fb_patched));
    memcpy(snap, img, img_size);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, NULL, &rep), 0);
    ASSERT_EQ(rep.slots[0].state, PATCH_NCL_SLOT_INVALID);
    ASSERT_FALSE(rep.ncl_skipped);
    ASSERT_MEM_EQ(img, snap, img_size);
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), -1);

    /* 3. Corrupt S10: eq_grp6_25g_w2 == 0 -> INVALID, default mode aborts! */
    populate_d920s10_slot(img + PATCH_NCL_REGION_OFFSET, false, PATCH_NCL_SPEED_DEFAULT_1G);
    put_le32(img + PATCH_NCL_REGION_OFFSET + PATCH_NCL_SERDES_EQ_GRP6_25G_W2, 0u);
    memcpy(snap, img, img_size);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, NULL, &rep), 0);
    ASSERT_EQ(rep.slots[0].state, PATCH_NCL_SLOT_INVALID);
    ASSERT_MEM_EQ(img, snap, img_size);

    /* 4. Corrupt S10: bad MAC2 anchor [22] -> INVALID. */
    populate_d920s10_slot(img + PATCH_NCL_REGION_OFFSET, false, PATCH_NCL_SPEED_DEFAULT_1G);
    img[PATCH_NCL_REGION_OFFSET + PATCH_NCL_SFP_MAC2_22_OFF] ^= 0xFFu;
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &ncl_only, &rep), 0);
    ASSERT_EQ(rep.slots[0].state, PATCH_NCL_SLOT_INVALID);

    /* 5. Corrupt S10: garbage MAC2 SFP header (0xDEADBEEF) -> INVALID. */
    populate_d920s10_slot(img + PATCH_NCL_REGION_OFFSET, false, PATCH_NCL_SPEED_DEFAULT_1G);
    put_le32(img + PATCH_NCL_REGION_OFFSET + PATCH_NCL_SFP_MAC2_TABLE_OFF, 0xDEADBEEFu);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &ncl_only, &rep), 0);
    ASSERT_EQ(rep.slots[0].state, PATCH_NCL_SLOT_INVALID);

    /* 6. Port 1 Fiber but inactive MAC2 SFP table (hdr=0) -> UNSUPPORTED (default skips NCL, patches FV00). */
    populate_d920s10_slot(img + PATCH_NCL_REGION_OFFSET, false, PATCH_NCL_SPEED_DEFAULT_1G);
    put_le32(img + PATCH_NCL_REGION_OFFSET + PATCH_NCL_SFP_MAC2_TABLE_OFF, 0u);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &ncl_only, &rep), 0);
    ASSERT_EQ(rep.slots[0].state, PATCH_NCL_SLOT_UNSUPPORTED);
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 1);
    ASSERT_TRUE(rep.ncl_skipped);

    /* 7. Mixed profiles across slots (slot 0 = L11, slot 1 = S10) -> rejected atomically! */
    memset(img + PATCH_NCL_REGION_OFFSET, 0xFF, PATCH_NCL_REGION_SIZE);
    populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET, false, false);
    populate_d920s10_slot(img + PATCH_NCL_REGION_OFFSET + PATCH_NCL_SLOT_SIZE, false, PATCH_NCL_SPEED_DEFAULT_1G);
    memcpy(snap, img, img_size);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, &ncl_only, &rep), 0);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, NULL, &rep), 0);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only, &rep), -1);
    ASSERT_MEM_EQ(img, snap, img_size);

    free(snap);
    free(img);
}

static uint8_t *load_real_bios_file(const char *path, size_t *out_size) {
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        return NULL;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    long sz = ftell(fp);
    if (sz <= 0 || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return NULL;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) {
        fclose(fp);
        return NULL;
    }
    if (fread(buf, 1u, (size_t)sz, fp) != (size_t)sz) {
        free(buf);
        fclose(fp);
        return NULL;
    }
    fclose(fp);
    *out_size = (size_t)sz;
    return buf;
}

static void test_real_bios_regression_s10_l11_w510(void) {
    const char *s10_paths[] = {
        "/home/dixyes/92024h2/bioses/d920s10.bin",
        "/home/dixyes/92024h2/bioses/d920s10_tk630.bin",
        "/home/dixyes/92024h2/bioses/Hi1620s_PC.bin",
    };
    const char *l11_paths[] = {
        "/home/dixyes/92024h2/bioses/d920l11_d920l11_byosoft_1.0_20200813_f2a29a51.bin",
        "/home/dixyes/92024h2/bioses/d920l11_pt620_byosoft_1.0_20200722.bin",
    };
    const char *w510_paths[] = {
        "/home/dixyes/92024h2/bioses/w510_w510_byosoft_1.00.22_d264bb.bin",
        "/home/dixyes/92024h2/bioses/w510_w510_byosoft_1.20_b206e5.bin",
    };

    if (access(s10_paths[0], R_OK) != 0) {
        TEST_SKIP("Real BIOS corpus not present at /home/dixyes/92024h2/bioses/");
        return;
    }

    patch_ncl_options_t ncl_only = { .no_pll1 = true };
    patch_ncl_report_t rep;

    /* 1. D920S10 / TK630 / Hi1620s_PC: 17 bytes NCL-only, 21 bytes default (NCL + FV00 PLL1) + stubbed IMP 10.01.10T13. */
    for (size_t i = 0; i < sizeof(s10_paths) / sizeof(s10_paths[0]); i++) {
        size_t sz = 0;
        uint8_t *orig = load_real_bios_file(s10_paths[i], &sz);
        ASSERT_NOT_NULL(orig);
        uint8_t *work = (uint8_t *)malloc(sz);
        ASSERT_NOT_NULL(work);

        /* --no-pll1 */
        memcpy(work, orig, sz);
        ASSERT_EQ(patch_ncl_verify_image_opts(work, sz, &ncl_only, &rep), 1);
        ASSERT_UINT_EQ(rep.slots_found, 1u);
        ASSERT_EQ(rep.slots[0].profile, PATCH_NCL_PROFILE_D920S10_PORT1_MAC2);
        ASSERT_UINT_EQ(rep.slots[0].target_port, 1u);
        ASSERT_UINT_EQ(rep.slots[0].target_mac, 2u);
        ASSERT_TRUE(rep.imp_checked);
        ASSERT_TRUE(rep.imp_cge_stubbed);
        ASSERT_STR_EQ(rep.imp_version, "10.01.10T13");
        ASSERT_EQ(patch_ncl_scan_and_patch(work, sz, &ncl_only, &rep), 0);
        ASSERT_UINT_EQ(rep.slots_patched, 1u);
        ASSERT_TRUE(rep.imp_cge_stubbed);
        ASSERT_UINT_EQ(count_diff_bytes(orig, work, sz), 17u);
        ASSERT_EQ(patch_ncl_verify_image_opts(work, sz, &ncl_only, &rep), 0);
        ASSERT_TRUE(rep.imp_cge_stubbed);

        /* Default (NCL + FV00 PLL1) */
        memcpy(work, orig, sz);
        ASSERT_EQ(patch_ncl_verify_image(work, sz, &rep), 1);
        ASSERT_FALSE(rep.ncl_skipped);
        ASSERT_TRUE(rep.imp_cge_stubbed);
        ASSERT_EQ(patch_ncl_scan_and_patch(work, sz, NULL, &rep), 0);
        ASSERT_UINT_EQ(rep.slots_patched, 1u);
        ASSERT_UINT_EQ(rep.pll1_sites_found, 2u);
        ASSERT_UINT_EQ(rep.pll1_sites_already_patched, 1u);
        ASSERT_UINT_EQ(rep.pll1_sites_patched, 1u);
        ASSERT_TRUE(rep.imp_cge_stubbed);
        ASSERT_UINT_EQ(count_diff_bytes(orig, work, sz), 21u);
        ASSERT_MEM_EQ(work + PATCH_NCL_IMP_REGION_OFFSET,
                      orig + PATCH_NCL_IMP_REGION_OFFSET,
                      PATCH_NCL_IMP_REGION_SIZE);
        ASSERT_EQ(patch_ncl_verify_image(work, sz, &rep), 0);
        ASSERT_TRUE(rep.imp_cge_stubbed);

        free(work);
        free(orig);
    }

    /* 2. D920L11 / PT620: 56 bytes NCL-only, 60 bytes default (NCL + FV00 PLL1) + non-stubbed IMP 10.02.11T51. */
    for (size_t i = 0; i < sizeof(l11_paths) / sizeof(l11_paths[0]); i++) {
        size_t sz = 0;
        uint8_t *orig = load_real_bios_file(l11_paths[i], &sz);
        if (!orig) {
            continue;
        }
        uint8_t *work = (uint8_t *)malloc(sz);
        ASSERT_NOT_NULL(work);

        memcpy(work, orig, sz);
        ASSERT_EQ(patch_ncl_scan_and_patch(work, sz, &ncl_only, &rep), 0);
        ASSERT_UINT_EQ(rep.slots_patched, 4u);
        ASSERT_EQ(rep.slots[0].profile, PATCH_NCL_PROFILE_D920L11_PORT0_MAC0);
        ASSERT_TRUE(rep.imp_checked);
        ASSERT_FALSE(rep.imp_cge_stubbed);
        ASSERT_STR_EQ(rep.imp_version, "10.02.11T51");
        ASSERT_UINT_EQ(count_diff_bytes(orig, work, sz), 56u);
        ASSERT_EQ(patch_ncl_verify_image_opts(work, sz, &ncl_only, &rep), 0);

        memcpy(work, orig, sz);
        ASSERT_EQ(patch_ncl_scan_and_patch(work, sz, NULL, &rep), 0);
        ASSERT_UINT_EQ(rep.slots_patched, 4u);
        ASSERT_UINT_EQ(rep.pll1_sites_found, 1u);
        ASSERT_UINT_EQ(rep.pll1_sites_patched, 1u);
        ASSERT_TRUE(rep.imp_checked);
        ASSERT_FALSE(rep.imp_cge_stubbed);
        ASSERT_STR_EQ(rep.imp_version, "10.02.11T51");
        ASSERT_UINT_EQ(count_diff_bytes(orig, work, sz), 60u);
        ASSERT_EQ(patch_ncl_verify_image(work, sz, &rep), 0);

        free(work);
        free(orig);
    }

    /* 3. W510: unsupported NCL (Copper-only); default skips NCL and sees 4 already-2G FV00 sites + IMP 10.01.01T77. */
    for (size_t i = 0; i < sizeof(w510_paths) / sizeof(w510_paths[0]); i++) {
        size_t sz = 0;
        uint8_t *orig = load_real_bios_file(w510_paths[i], &sz);
        if (!orig) {
            continue;
        }
        uint8_t *work = (uint8_t *)malloc(sz);
        ASSERT_NOT_NULL(work);

        memcpy(work, orig, sz);
        ASSERT_EQ(patch_ncl_verify_image_opts(work, sz, &ncl_only, &rep), -1);
        ASSERT_EQ(rep.slots[0].state, PATCH_NCL_SLOT_UNSUPPORTED);
        ASSERT_TRUE(rep.imp_checked);
        ASSERT_FALSE(rep.imp_cge_stubbed);
        ASSERT_STR_EQ(rep.imp_version, "10.01.01T77");
        ASSERT_NE(patch_ncl_scan_and_patch(work, sz, &ncl_only, &rep), 0);
        ASSERT_UINT_EQ(count_diff_bytes(orig, work, sz), 0u);

        ASSERT_EQ(patch_ncl_verify_image(work, sz, &rep), 0);
        ASSERT_TRUE(rep.ncl_skipped);
        ASSERT_TRUE(rep.imp_checked);
        ASSERT_FALSE(rep.imp_cge_stubbed);
        ASSERT_UINT_EQ(rep.pll1_sites_found, 4u);
        ASSERT_UINT_EQ(rep.pll1_sites_already_patched, 4u);
        ASSERT_NE(patch_ncl_scan_and_patch(work, sz, NULL, &rep), 0);
        ASSERT_UINT_EQ(count_diff_bytes(orig, work, sz), 0u);

        free(work);
        free(orig);
    }
}

static void populate_imp_region(uint8_t *img, const char *version, const uint8_t stub[PATCH_NCL_IMP_CGE_STUB_SIZE]) {
    memset(img + PATCH_NCL_IMP_REGION_OFFSET, 0x00, PATCH_NCL_IMP_REGION_SIZE);
    memset(img + PATCH_NCL_IMP_VER_OFFSET, 0x00, PATCH_NCL_IMP_VER_SIZE);
    if (version != NULL) {
        size_t len = strlen(version);
        if (len >= PATCH_NCL_IMP_VER_SIZE) {
            len = PATCH_NCL_IMP_VER_SIZE - 1u;
        }
        memcpy(img + PATCH_NCL_IMP_VER_OFFSET, version, len);
    }
    if (stub != NULL) {
        memcpy(img + PATCH_NCL_IMP_CGE_STUB_OFFSET, stub, PATCH_NCL_IMP_CGE_STUB_SIZE);
    }
}

static void test_legacy_dac_an_on_upgrade_l11_and_s10(void) {
    const size_t img_size = 10u * 1024u * 1024u;
    uint8_t *img = (uint8_t *)malloc(img_size);
    uint8_t *orig = (uint8_t *)malloc(img_size);
    uint8_t *snap = (uint8_t *)malloc(img_size);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(orig);
    ASSERT_NOT_NULL(snap);

    patch_ncl_options_t ncl_only = { .no_pll1 = true };
    patch_ncl_options_t dry_def = { .dry_run = true };
    patch_ncl_report_t rep;

    /* 1. D920L11 with legacy AN-ON entry [11] across 4 slots + already-2G FV00 PLL1. */
    memset(img, 0xFF, img_size);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        uint8_t *slot = img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE;
        populate_d920l11_slot(slot, true, true); /* preserve default_speed=0x02 across upgrade */
        memcpy(slot + PATCH_NCL_SFP_MAC0_25G_OFF,
               k_sfp_25g_patched_legacy_an, sizeof(k_sfp_25g_patched_legacy_an));
    }
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0624u, 0x0424u, false, false, false, false);
    memcpy(orig, img, img_size);

    /* --verify must return 1 (unpatched) on legacy AN-ON [11], NOT -1 (corrupt) and NOT 0. */
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 1);
    ASSERT_UINT_EQ(rep.slots_found, 4u);
    ASSERT_UINT_EQ(rep.slots_already_patched, 0u);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        ASSERT_EQ(rep.slots[i].state, PATCH_NCL_SLOT_UNPATCHED);
        ASSERT_TRUE(rep.slots[i].legacy_dac_an_on);
        ASSERT_FALSE(rep.slots[i].already_patched);
    }
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only, &rep), 1);

    /* Dry-run succeeds without mutating bytes. */
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, &dry_def, &rep), 0);
    ASSERT_MEM_EQ(img, orig, img_size);

    /* Default patch smoothly upgrades strictly entry [11] (3 bytes/slot * 4 = 12 bytes) and keeps PLL1/def_speed! */
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, NULL, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_patched, 4u);
    ASSERT_UINT_EQ(rep.pll1_sites_patched, 0u);
    ASSERT_UINT_EQ(rep.pll1_sites_already_patched, 1u);
    ASSERT_UINT_EQ(count_diff_bytes(orig, img, img_size), 12u);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        const uint8_t *slot = img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE;
        ASSERT_MEM_EQ(slot + PATCH_NCL_SFP_MAC0_25G_OFF,
                      k_sfp_25g_patched, sizeof(k_sfp_25g_patched));
        ASSERT_UINT_EQ(slot[PATCH_NCL_PORT0_DEF_SPEED_OFF], PATCH_NCL_SPEED_DEFAULT_25G);
    }
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 0);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        ASSERT_EQ(rep.slots[i].state, PATCH_NCL_SLOT_PATCHED);
        ASSERT_FALSE(rep.slots[i].legacy_dac_an_on);
    }

    /* 2. D920S10 with legacy AN-ON entry [11] (MAC 2) + already-2G FV00 PLL1. */
    memset(img, 0xFF, img_size);
    uint8_t *s10 = img + PATCH_NCL_REGION_OFFSET;
    populate_d920s10_slot(s10, true, PATCH_NCL_SPEED_DEFAULT_1G);
    memcpy(s10 + PATCH_NCL_SFP_MAC2_25G_OFF,
           k_sfp_25g_patched_legacy_an, sizeof(k_sfp_25g_patched_legacy_an));
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0624u, 0x0424u, false, false, false, false);
    memcpy(orig, img, img_size);

    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 1);
    ASSERT_EQ(rep.slots[0].profile, PATCH_NCL_PROFILE_D920S10_PORT1_MAC2);
    ASSERT_EQ(rep.slots[0].state, PATCH_NCL_SLOT_UNPATCHED);
    ASSERT_TRUE(rep.slots[0].legacy_dac_an_on);
    ASSERT_EQ(patch_ncl_verify_image_opts(img, img_size, &ncl_only, &rep), 1);

    /* Upgrade mutates strictly 3 bytes (01->02, FC->EC, 01->00). */
    ASSERT_EQ(patch_ncl_scan_and_patch(img, img_size, NULL, &rep), 0);
    ASSERT_UINT_EQ(rep.slots_patched, 1u);
    ASSERT_UINT_EQ(rep.pll1_sites_patched, 0u);
    ASSERT_UINT_EQ(count_diff_bytes(orig, img, img_size), 3u);
    ASSERT_MEM_EQ(s10 + PATCH_NCL_SFP_MAC2_25G_OFF, k_sfp_25g_patched, sizeof(k_sfp_25g_patched));
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 0);
    ASSERT_FALSE(rep.slots[0].legacy_dac_an_on);

    /* 3. Corrupt/partial legacy AN-ON (e.g. legacy SFP[11..17] with unpatched fallback [23]) -> INVALID! */
    populate_d920s10_slot(s10, false, PATCH_NCL_SPEED_DEFAULT_1G);
    memcpy(s10 + PATCH_NCL_SFP_MAC2_25G_OFF,
           k_sfp_25g_patched_legacy_an, sizeof(k_sfp_25g_patched_legacy_an));
    memcpy(snap, img, img_size);
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), -1);
    ASSERT_EQ(rep.slots[0].state, PATCH_NCL_SLOT_INVALID);
    ASSERT_NE(patch_ncl_scan_and_patch(img, img_size, NULL, &rep), 0);
    ASSERT_MEM_EQ(img, snap, img_size);

    free(snap);
    free(orig);
    free(img);
}

static void capture_stdout_begin(int *saved_fd, char *tmp_path, size_t tmp_cap) {
    snprintf(tmp_path, tmp_cap, "/tmp/test_patch_ncl_cap_%ld.log", (long)getpid());
    unlink(tmp_path);
    fflush(stdout);
    *saved_fd = dup(STDOUT_FILENO);
    ASSERT_TRUE(*saved_fd >= 0);
    FILE *fp = fopen(tmp_path, "wb");
    ASSERT_NOT_NULL(fp);
    ASSERT_TRUE(dup2(fileno(fp), STDOUT_FILENO) >= 0);
    fclose(fp);
}

static void capture_stdout_end(int saved_fd, const char *tmp_path, char *out_buf, size_t out_cap) {
    fflush(stdout);
    ASSERT_TRUE(dup2(saved_fd, STDOUT_FILENO) >= 0);
    close(saved_fd);
    memset(out_buf, 0, out_cap);
    FILE *fp = fopen(tmp_path, "rb");
    ASSERT_NOT_NULL(fp);
    size_t nr = fread(out_buf, 1u, out_cap - 1u, fp);
    out_buf[nr] = '\0';
    fclose(fp);
    unlink(tmp_path);
}

static void test_imp_cge_stub_detection_and_warning(void) {
    const size_t img_size = 10u * 1024u * 1024u;
    uint8_t *img = (uint8_t *)malloc(img_size);
    uint8_t *orig = (uint8_t *)malloc(img_size);
    ASSERT_NOT_NULL(img);
    ASSERT_NOT_NULL(orig);

    patch_ncl_options_t ncl_only = { .no_pll1 = true };
    patch_ncl_report_t rep;
    char cap_path[128];
    char cap_buf[4096];
    int saved_fd = -1;

    /* 1. Full image with S10 10.01.10T13 + CGE stub bytes -> imp_cge_stubbed=true & emits warning, does NOT fail patch/verify. */
    memset(img, 0xFF, img_size);
    populate_imp_region(img, "10.01.10T13", k_imp_s10_cge_stub);
    populate_d920s10_slot(img + PATCH_NCL_REGION_OFFSET, false, PATCH_NCL_SPEED_DEFAULT_1G);
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);
    memcpy(orig, img, img_size);

    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 1);
    ASSERT_TRUE(rep.imp_checked);
    ASSERT_TRUE(rep.imp_cge_stubbed);
    ASSERT_STR_EQ(rep.imp_version, "10.01.10T13");

    log_set_level(LOG_LEVEL_NORMAL);
    capture_stdout_begin(&saved_fd, cap_path, sizeof(cap_path));
    int rc = patch_ncl_scan_and_patch(img, img_size, NULL, &rep);
    capture_stdout_end(saved_fd, cap_path, cap_buf, sizeof(cap_buf));
    log_set_level(LOG_LEVEL_QUIET);

    ASSERT_EQ(rc, 0);
    ASSERT_TRUE(rep.imp_checked);
    ASSERT_TRUE(rep.imp_cge_stubbed);
    ASSERT_STR_EQ(rep.imp_version, "10.01.10T13");
    ASSERT_TRUE(strstr(cap_buf, "WARNING") != NULL);
    ASSERT_TRUE(strstr(cap_buf, "10.01.10T13") != NULL);
    ASSERT_TRUE(strstr(cap_buf, "10.02.11T51") != NULL);
    ASSERT_TRUE(strstr(cap_buf, "0x400000") != NULL);
    /* IMP region must remain completely untouched. */
    ASSERT_MEM_EQ(img + PATCH_NCL_IMP_REGION_OFFSET,
                  orig + PATCH_NCL_IMP_REGION_OFFSET,
                  PATCH_NCL_IMP_REGION_SIZE);
    /* --verify returns 0 (warning never turns patched verify into failure!). */
    ASSERT_EQ(patch_ncl_verify_image(img, img_size, &rep), 0);
    ASSERT_TRUE(rep.imp_cge_stubbed);

    /* Also verify --no-pll1 on full image detects stubbed IMP and emits warning. */
    memcpy(img, orig, img_size);
    log_set_level(LOG_LEVEL_NORMAL);
    capture_stdout_begin(&saved_fd, cap_path, sizeof(cap_path));
    rc = patch_ncl_scan_and_patch(img, img_size, &ncl_only, &rep);
    capture_stdout_end(saved_fd, cap_path, cap_buf, sizeof(cap_buf));
    log_set_level(LOG_LEVEL_QUIET);
    ASSERT_EQ(rc, 0);
    ASSERT_TRUE(rep.imp_checked);
    ASSERT_TRUE(rep.imp_cge_stubbed);
    ASSERT_TRUE(strstr(cap_buf, "10.01.10T13") != NULL);

    /* 2. Full image with L11 10.02.11T51 (non-stubbed) -> imp_cge_stubbed=false, NO warning! */
    memset(img, 0xFF, img_size);
    populate_imp_region(img, "10.02.11T51", k_imp_l11_cge_real);
    populate_d920s10_slot(img + PATCH_NCL_REGION_OFFSET, false, PATCH_NCL_SPEED_DEFAULT_1G);
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);

    log_set_level(LOG_LEVEL_NORMAL);
    capture_stdout_begin(&saved_fd, cap_path, sizeof(cap_path));
    rc = patch_ncl_scan_and_patch(img, img_size, NULL, &rep);
    capture_stdout_end(saved_fd, cap_path, cap_buf, sizeof(cap_buf));
    log_set_level(LOG_LEVEL_QUIET);
    ASSERT_EQ(rc, 0);
    ASSERT_TRUE(rep.imp_checked);
    ASSERT_FALSE(rep.imp_cge_stubbed);
    ASSERT_STR_EQ(rep.imp_version, "10.02.11T51");
    ASSERT_TRUE(strstr(cap_buf, "WARNING") == NULL);
    ASSERT_TRUE(strstr(cap_buf, "10.01.10T13") == NULL);

    /* 3. Partial IMP mismatch (right version + wrong stub bytes) -> imp_cge_stubbed=false. */
    populate_imp_region(img, "10.01.10T13", k_imp_l11_cge_real);
    ASSERT_FALSE(patch_ncl_check_imp_cge_stub(img, img_size, 0u, &rep));
    ASSERT_TRUE(rep.imp_checked);
    ASSERT_FALSE(rep.imp_cge_stubbed);
    ASSERT_STR_EQ(rep.imp_version, "10.01.10T13");

    /* 4. Standalone 256 KiB NCL slice (base=0x480000, no IMP region) -> imp_checked=false, NO warning! */
    uint8_t *slice = (uint8_t *)malloc(PATCH_NCL_REGION_SIZE);
    ASSERT_NOT_NULL(slice);
    memset(slice, 0xFF, PATCH_NCL_REGION_SIZE);
    populate_d920s10_slot(slice, false, PATCH_NCL_SPEED_DEFAULT_1G);

    log_set_level(LOG_LEVEL_NORMAL);
    capture_stdout_begin(&saved_fd, cap_path, sizeof(cap_path));
    rc = patch_ncl_scan_and_patch_slice(slice, PATCH_NCL_REGION_SIZE,
                                        PATCH_NCL_REGION_OFFSET, &ncl_only, &rep);
    capture_stdout_end(saved_fd, cap_path, cap_buf, sizeof(cap_buf));
    log_set_level(LOG_LEVEL_QUIET);
    ASSERT_EQ(rc, 0);
    ASSERT_FALSE(rep.imp_checked);
    ASSERT_FALSE(rep.imp_cge_stubbed);
    ASSERT_STR_EQ(rep.imp_version, "");
    ASSERT_TRUE(strstr(cap_buf, "WARNING") == NULL);
    ASSERT_EQ(patch_ncl_verify_slice(slice, PATCH_NCL_REGION_SIZE,
                                     PATCH_NCL_REGION_OFFSET, &ncl_only, &rep), 0);
    ASSERT_FALSE(rep.imp_checked);
    ASSERT_FALSE(rep.imp_cge_stubbed);

    free(slice);
    free(orig);
    free(img);
}

static int run_cmd_exit_code(const char *cmd) {
    int st = system(cmd);
    if (st < 0 || !WIFEXITED(st)) {
        return -1;
    }
    return WEXITSTATUS(st);
}

static void test_host_cli_exit_codes(void) {
    if (access("./patch_ncl", X_OK) != 0) {
        TEST_SKIP("./patch_ncl host binary not built");
        return;
    }

    const char *in_path = "/tmp/test_patch_ncl_cli_in.bin";
    const char *out_path = "/tmp/test_patch_ncl_cli_out.bin";
    unlink(in_path);
    unlink(out_path);

    const size_t img_size = 10u * 1024u * 1024u;
    uint8_t *img = (uint8_t *)malloc(img_size);
    ASSERT_NOT_NULL(img);
    memset(img, 0xFF, img_size);
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        populate_d920l11_slot(img + PATCH_NCL_REGION_OFFSET + i * PATCH_NCL_SLOT_SIZE, false, false);
    }
    build_synthetic_fv00(img, 0x800000u, 0x60000u, 0x0628u, 0x0428u, false, false, false, false);

    FILE *fp = fopen(in_path, "wb");
    ASSERT_NOT_NULL(fp);
    ASSERT_UINT_EQ(fwrite(img, 1u, img_size, fp), img_size);
    ASSERT_EQ(fclose(fp), 0);
    free(img);

    /* Unpatched -> default verify (NCL + PLL1) and --no-pll1 verify both return 1 */
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify /tmp/test_patch_ncl_cli_in.bin >/dev/null 2>&1"), 1);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify --no-pll1 /tmp/test_patch_ncl_cli_in.bin >/dev/null 2>&1"), 1);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify --ncl-only /tmp/test_patch_ncl_cli_in.bin >/dev/null 2>&1"), 1);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify --nic-pll1-2g /tmp/test_patch_ncl_cli_in.bin >/dev/null 2>&1"), 1);

    /* CLI parse / conflict errors with --verify -> exit 2 (and without --verify -> exit 1) */
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --bogus-opt --verify /tmp/test_patch_ncl_cli_in.bin >/dev/null 2>&1"), 2);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify=bad /tmp/test_patch_ncl_cli_in.bin >/dev/null 2>&1"), 2);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify --pll1-only --default-speed-25g /tmp/test_patch_ncl_cli_in.bin >/dev/null 2>&1"), 2);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify --no-pll1 --pll1-only /tmp/test_patch_ncl_cli_in.bin >/dev/null 2>&1"), 2);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify --no-pll1 --nic-pll1-2g /tmp/test_patch_ncl_cli_in.bin >/dev/null 2>&1"), 2);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --dry-run --no-pll1 --pll1-only /tmp/test_patch_ncl_cli_in.bin >/dev/null 2>&1"), 1);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --dry-run --no-pll1 --nic-pll1-2g /tmp/test_patch_ncl_cli_in.bin >/dev/null 2>&1"), 1);

    /* Default patch (NO --nic-pll1-2g flag needed!) -> patches BOTH NCL and FV00 PLL1! */
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl -y /tmp/test_patch_ncl_cli_in.bin /tmp/test_patch_ncl_cli_out.bin >/dev/null 2>&1"), 0);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify /tmp/test_patch_ncl_cli_out.bin >/dev/null 2>&1"), 0);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify --no-pll1 /tmp/test_patch_ncl_cli_out.bin >/dev/null 2>&1"), 0);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify --pll1-only /tmp/test_patch_ncl_cli_out.bin >/dev/null 2>&1"), 0);
    /* Verify with --default-speed-25g when patched with default 0x01 -> exit 1 */
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify --default-speed-25g /tmp/test_patch_ncl_cli_out.bin >/dev/null 2>&1"), 1);

    /* --no-pll1 patch leaves FV00 PLL1 unpatched */
    unlink(out_path);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl -y --no-pll1 /tmp/test_patch_ncl_cli_in.bin /tmp/test_patch_ncl_cli_out.bin >/dev/null 2>&1"), 0);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify --no-pll1 /tmp/test_patch_ncl_cli_out.bin >/dev/null 2>&1"), 0);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify --pll1-only /tmp/test_patch_ncl_cli_out.bin >/dev/null 2>&1"), 1);
    ASSERT_EQ(run_cmd_exit_code("./patch_ncl --verify /tmp/test_patch_ncl_cli_out.bin >/dev/null 2>&1"), 1);

    unlink(in_path);
    unlink(out_path);
}

int main(int argc, char **argv) {
    log_set_level(LOG_LEVEL_QUIET);

    static const test_case_t cases[] = {
        TEST_CASE(test_d920l11_four_slots_no_pll1_and_verify),
        TEST_CASE(test_d920l11_default_speed_25g_option),
        TEST_CASE(test_partial_inter_slot_and_intra_slot_rejection),
        TEST_CASE(test_corrupt_slot_and_gap_rejection_atomic),
        TEST_CASE(test_non_fiber_already_25g_and_non_hi1620_rejection),
        TEST_CASE(test_boundary_sizes_and_region_api),
        TEST_CASE(test_fv00_pll1_only_patch_verify_and_idempotency),
        TEST_CASE(test_fv00_default_and_nic_pll1_2g_with_and_without_l11_ncl),
        TEST_CASE(test_fv00_dual_fv_w510_order_b_and_mixed),
        TEST_CASE(test_fv00_corrupt_checksum_compressed_and_atomic_rejection),
        TEST_CASE(test_fv00_single_fv_mixed_anchors_and_overflow),
        TEST_CASE(test_fv00_ffs_variants_and_integrity_checks),
        TEST_CASE(test_corrupt_l11_slot_invalid_wraparound_and_verify_25g),
        TEST_CASE(test_d920s10_mac2_ncl_and_default_pll1),
        TEST_CASE(test_d920s10_corrupt_partial_unsupported_and_option_conflicts),
        TEST_CASE(test_legacy_dac_an_on_upgrade_l11_and_s10),
        TEST_CASE(test_imp_cge_stub_detection_and_warning),
        TEST_CASE(test_real_bios_regression_s10_l11_w510),
        TEST_CASE(test_host_cli_exit_codes),
    };

    return test_run_suite("patch_ncl", cases, sizeof(cases) / sizeof(cases[0]), argc, argv);
}
