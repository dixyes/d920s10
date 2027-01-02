#ifndef ACPIFIX_HI1620_PATCH_NCL_H
#define ACPIFIX_HI1620_PATCH_NCL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PATCH_NCL_REGION_OFFSET   0x480000u
#define PATCH_NCL_SLOT_SIZE       0x10000u
#define PATCH_NCL_DATA_SIZE       0x4000u
#define PATCH_NCL_SLOT_COUNT      4u
#define PATCH_NCL_REGION_SIZE     (PATCH_NCL_SLOT_SIZE * PATCH_NCL_SLOT_COUNT)
#define PATCH_NCL_MIN_IMAGE_SIZE  (PATCH_NCL_REGION_OFFSET + PATCH_NCL_REGION_SIZE)

/* NCL header field at slot + 0x0000 (0x00000018 across Hi1620 boards). */
#define PATCH_NCL_HDR_MAGIC_OFF   0x0000u
#define PATCH_NCL_HDR_MAGIC_VAL   0x00000018u

/* Port 0 config struct offsets (relative to slot start; D920L11 target Fiber port). */
#define PATCH_NCL_PORT0_OFFSET         0x00d0u
#define PATCH_NCL_PORT0_TC_COUNT_OFF   0x00d1u
#define PATCH_NCL_PORT0_TQP_DESC_OFF   0x00d2u
#define PATCH_NCL_PORT0_PHY_ADDR_OFF   0x00d4u
#define PATCH_NCL_PORT0_MEDIA_TYPE_OFF 0x00d5u
#define PATCH_NCL_PORT0_RX_BUF_LEN_OFF 0x00d6u
#define PATCH_NCL_PORT0_DEF_SPEED_OFF  0x00deu
#define PATCH_NCL_PORT0_SPEED_ABIL_OFF 0x00e4u

/* Port 1 config struct offsets (relative to slot start; D920S10/TK630/Hi1620s_PC target Fiber port). */
#define PATCH_NCL_PORT1_OFFSET         0x00f0u
#define PATCH_NCL_PORT1_TC_COUNT_OFF   0x00f1u
#define PATCH_NCL_PORT1_TQP_DESC_OFF   0x00f2u
#define PATCH_NCL_PORT1_PHY_ADDR_OFF   0x00f4u
#define PATCH_NCL_PORT1_MEDIA_TYPE_OFF 0x00f5u
#define PATCH_NCL_PORT1_RX_BUF_LEN_OFF 0x00f6u
#define PATCH_NCL_PORT1_DEF_SPEED_OFF  0x00feu
#define PATCH_NCL_PORT1_SPEED_ABIL_OFF 0x0104u

#define PATCH_NCL_TQP_DESC_EXPECTED    0x0400u /* 1024 */
#define PATCH_NCL_RX_BUF_LEN_EXPECTED  0x0800u /* 2048 */

#define PATCH_NCL_MEDIA_FIBER          0x01u
#define PATCH_NCL_MEDIA_COPPER         0x02u
#define PATCH_NCL_MEDIA_BACKPLANE      0x03u
#define PATCH_NCL_PHY_NONE             0xFFu

#define PATCH_NCL_SPEED_DEFAULT_1G     0x00u
#define PATCH_NCL_SPEED_DEFAULT_10G    0x01u
#define PATCH_NCL_SPEED_DEFAULT_25G    0x02u

#define PATCH_NCL_SPEED_ABIL_1G_BIT    0x0001u
#define PATCH_NCL_SPEED_ABIL_10G_BIT   0x0002u
#define PATCH_NCL_SPEED_ABIL_25G_BIT   0x0004u
#define PATCH_NCL_SPEED_ABIL_1G_10G    0x0003u
#define PATCH_NCL_SPEED_ABIL_1G_10G_25G 0x0007u

/*
 * Per-lane SerDes EQ mode selector at slot + 0x0ba0 (9 x u32) and 36-byte EQ groups
 * starting at slot + 0x0bc4 (3 x 12B per group for 1G/10G/25G: TX FFE, CTLE gain/boost,
 * CTLE zero/squelch). Stock D920L11 sets Lane 0 to mode=2 (cable-length groups 0..3/12
 * whose RX CTLE zero/squelch word is 0), while group 4 (+0x0c54, mode=1) already holds
 * D920L11's TX FFE plus valid 1G/10G/25G RX CTLE zero/squelch (0x006e01fe at 25G).
 * Stock D920S10/TK630/Hi1620s_PC sets Lane 2 (+0x0ba8) to mode=1 (PER_PORT) with
 * group 6 (+0x0c9c, 25G RX CTLE word at +0x0cbc = 0x006e01fe).
 */
#define PATCH_NCL_SERDES_EQ_MODE0_OFF     0x0ba0u
#define PATCH_NCL_SERDES_EQ_MODE2_OFF     (PATCH_NCL_SERDES_EQ_MODE0_OFF + 2u * 4u) /* 0x0ba8 */
#define PATCH_NCL_SERDES_EQ_GRP4_25G_W2   0x0c74u
#define PATCH_NCL_SERDES_EQ_GRP6_25G_W2   0x0cbcu
#define PATCH_NCL_SERDES_EQ_MODE_PER_PORT 0x00000001u
#define PATCH_NCL_SERDES_EQ_MODE_CABLE    0x00000002u

/* Per-MAC SFP module-to-speed-mask table (relative to slot start). */
#define PATCH_NCL_SFP_TABLE_BASE        0x11a0u
#define PATCH_NCL_SFP_MAC_STRIDE        0x00e4u
#define PATCH_NCL_SFP_HDR_ACTIVE        0x00000011u
#define PATCH_NCL_SFP_ENTRIES_OFF       0x0004u /* 4-byte header before 24x8B entries */
#define PATCH_NCL_SFP_ENTRY_SIZE        8u
#define PATCH_NCL_SFP_ENTRY_COUNT       24u
#define PATCH_NCL_SFP_MAC0_ENTRIES_OFF  (PATCH_NCL_SFP_TABLE_BASE + PATCH_NCL_SFP_ENTRIES_OFF) /* 0x11a4 */
#define PATCH_NCL_SFP_MAC0_25G_OFF      (PATCH_NCL_SFP_MAC0_ENTRIES_OFF + 11u * PATCH_NCL_SFP_ENTRY_SIZE) /* 0x11fc */
#define PATCH_NCL_SFP_MAC0_25G_LEN      (7u * PATCH_NCL_SFP_ENTRY_SIZE) /* 56 bytes: entries [11..17] */
#define PATCH_NCL_SFP_MAC0_18_22_OFF    (PATCH_NCL_SFP_MAC0_ENTRIES_OFF + 18u * PATCH_NCL_SFP_ENTRY_SIZE) /* 0x1234 */
#define PATCH_NCL_SFP_MAC0_FALLBACK_OFF (PATCH_NCL_SFP_MAC0_ENTRIES_OFF + 23u * PATCH_NCL_SFP_ENTRY_SIZE) /* 0x125c */

#define PATCH_NCL_SFP_MAC2_TABLE_OFF    (PATCH_NCL_SFP_TABLE_BASE + 2u * PATCH_NCL_SFP_MAC_STRIDE) /* 0x1368 */
#define PATCH_NCL_SFP_MAC2_ENTRIES_OFF  (PATCH_NCL_SFP_MAC2_TABLE_OFF + PATCH_NCL_SFP_ENTRIES_OFF) /* 0x136c */
#define PATCH_NCL_SFP_MAC2_25G_OFF      (PATCH_NCL_SFP_MAC2_ENTRIES_OFF + 11u * PATCH_NCL_SFP_ENTRY_SIZE) /* 0x13c4 */
#define PATCH_NCL_SFP_MAC2_10G_OFF      (PATCH_NCL_SFP_MAC2_ENTRIES_OFF + 18u * PATCH_NCL_SFP_ENTRY_SIZE) /* 0x13fc */
#define PATCH_NCL_SFP_MAC2_10G_LEN      (4u * PATCH_NCL_SFP_ENTRY_SIZE) /* 32 bytes: entries [18..21] */
#define PATCH_NCL_SFP_MAC2_22_OFF       (PATCH_NCL_SFP_MAC2_ENTRIES_OFF + 22u * PATCH_NCL_SFP_ENTRY_SIZE) /* 0x141c */
#define PATCH_NCL_SFP_MAC2_FALLBACK_OFF (PATCH_NCL_SFP_MAC2_ENTRIES_OFF + 23u * PATCH_NCL_SFP_ENTRY_SIZE) /* 0x1424 */

/*
 * FV00 NIC_PLL1 2000 MHz patch constants.
 * Scans 64 KiB aligned _FVH volumes at flash offsets >= 0x800000 (never touching BL1 [0..0x400000]
 * or NIC_PLL0). Supports dual-FV boards with both S0 and S1 Nimbus PLL init paths (e.g. W510 = 4).
 */
#define PATCH_NCL_FV_SCAN_MIN_OFFSET   0x800000u
#define PATCH_NCL_FV_ALIGN             0x10000u
#define PATCH_NCL_MAX_PLL1_SITES       8u

/*
 * Hi1620 IMP firmware region (320 KiB at 0x400000..0x450000) CGE-stub detection constants.
 * Stock D920S10 / TK630 / Hi1620s_PC BIOSes ship IMP 10.01.10T13 with CGE (10G/25G+) functions
 * compiled out as empty stubs at IMP + 0x0d50c; D920L11 IMP 10.02.11T51 has full CGE support.
 */
#define PATCH_NCL_IMP_REGION_OFFSET    0x400000u
#define PATCH_NCL_IMP_REGION_SIZE      0x050000u /* 320 KiB: 0x400000..0x450000 */
#define PATCH_NCL_IMP_REGION_END       (PATCH_NCL_IMP_REGION_OFFSET + PATCH_NCL_IMP_REGION_SIZE)
#define PATCH_NCL_IMP_VER_OFFSET       0x44FFE0u /* IMP + 0x4ffe0 */
#define PATCH_NCL_IMP_VER_SIZE         32u
#define PATCH_NCL_IMP_CGE_STUB_OFFSET  0x40D50Cu /* IMP + 0x0d50c */
#define PATCH_NCL_IMP_CGE_STUB_SIZE    12u
#define PATCH_NCL_IMP_STUBBED_VER      "10.01.10T13"

#define PATCH_NCL_INSN_MOVK_PD_1G      0x72A0C501u /* movk w1, #0x628, lsl #16 (PD, postdiv1=2, 1 GHz) */
#define PATCH_NCL_INSN_MOVK_PD_2G      0x72A0C481u /* movk w1, #0x624, lsl #16 (PD, postdiv1=1, 2 GHz) */
#define PATCH_NCL_INSN_MOVK_PU_1G      0x72A08501u /* movk w1, #0x428, lsl #16 (PU, postdiv1=2, 1 GHz) */
#define PATCH_NCL_INSN_MOVK_PU_2G      0x72A08481u /* movk w1, #0x424, lsl #16 (PU, postdiv1=1, 2 GHz) */

typedef enum patch_ncl_slot_state {
    PATCH_NCL_SLOT_EMPTY = 0,       /* all 0xFF (unprogrammed slot) */
    PATCH_NCL_SLOT_UNPATCHED = 1,   /* valid supported Fiber slot (D920L11 Port 0 or D920S10 Port 1), ready to patch */
    PATCH_NCL_SLOT_PATCHED = 2,     /* valid supported 25G Fiber slot, already patched */
    PATCH_NCL_SLOT_UNSUPPORTED = 3, /* valid Hi1620 NCL, but no supported Fiber port (e.g. Copper-only W510) */
    PATCH_NCL_SLOT_INVALID = 4,     /* corrupt, partially patched, or non-Hi1620 data */
} patch_ncl_slot_state_t;

typedef enum patch_ncl_profile {
    PATCH_NCL_PROFILE_NONE = 0,
    PATCH_NCL_PROFILE_D920L11_PORT0_MAC0 = 1, /* D920L11 / PT620: Port 0 (MAC 0) Fiber 10G -> 25G */
    PATCH_NCL_PROFILE_D920S10_PORT1_MAC2 = 2, /* D920S10 / TK630 / Hi1620s_PC: Port 1 (MAC 2) Fiber 1G -> 10G/25G */
} patch_ncl_profile_t;

typedef enum patch_ncl_pll1_state {
    PATCH_NCL_PLL1_UNPATCHED = 1,   /* 1000 MHz (0x06280501 -> 0x04280501), ready to patch */
    PATCH_NCL_PLL1_PATCHED = 2,     /* 2000 MHz (0x06240501 -> 0x04240501), already 2 GHz */
    PATCH_NCL_PLL1_INVALID = 3,     /* half-patched/corrupt site or checksum-protected FFS */
} patch_ncl_pll1_state_t;

typedef struct patch_ncl_slot_info {
    size_t slot_offset;             /* relative to image start (0x480000 + i * 0x10000) */
    patch_ncl_slot_state_t state;
    patch_ncl_profile_t profile;    /* detected board/port profile */
    uint8_t target_port;            /* target port index (0 for D920L11, 1 for D920S10) */
    uint8_t target_mac;             /* target MAC index (0 for D920L11, 2 for D920S10) */
    uint8_t tc_count;
    uint8_t phy_addr;
    uint8_t media_type;
    uint8_t default_speed;
    uint16_t speed_ability;
    bool already_patched;
    bool legacy_dac_an_on;          /* true if slot had legacy AN-ON entry [11] (upgradeable to AN-OFF) */
} patch_ncl_slot_info_t;

typedef struct patch_ncl_pll1_site_info {
    size_t fv_offset;               /* enclosing _FVH flash offset */
    size_t ffs_offset;              /* enclosing FFS file flash offset */
    size_t site_offset;             /* NIC_PLL1 10-insn sequence flash offset */
    size_t movk_pd_offset;          /* flash offset of PD movk (#0x628/#0x624) */
    size_t movk_pu_offset;          /* flash offset of PU movk (#0x428/#0x424) */
    uint8_t base_reg;               /* ARM64 register holding NIC_PLL1 MMIO addr */
    patch_ncl_pll1_state_t state;
    bool already_patched;           /* true if already 2000 MHz at scan time */
} patch_ncl_pll1_site_info_t;

typedef struct patch_ncl_report {
    size_t slots_found;             /* populated (non-empty) NCL slots */
    size_t slots_patched;           /* slots mutated during this call */
    size_t slots_already_patched;   /* populated slots already patched for 25G */
    patch_ncl_slot_info_t slots[PATCH_NCL_SLOT_COUNT];
    bool ncl_skipped;               /* true when NCL was skipped (--pll1-only or unsupported NCL with PLL1 enabled) */

    /* FV00 NIC_PLL1 2000 MHz scan/patch report (populated whenever !no_pll1). */
    size_t pll1_sites_found;
    size_t pll1_sites_patched;
    size_t pll1_sites_already_patched;
    size_t pll1_sites_invalid;
    patch_ncl_pll1_site_info_t pll1_sites[PATCH_NCL_MAX_PLL1_SITES];

    /* IMP firmware CGE-stub inspection (0x400000..0x450000), populated when IMP offsets are covered. */
    bool imp_checked;
    bool imp_cge_stubbed;
    char imp_version[PATCH_NCL_IMP_VER_SIZE];
} patch_ncl_report_t;

typedef struct patch_ncl_options {
    bool dry_run;
    bool set_default_speed_25g;     /* also update/verify target Fiber port default_speed -> 0x02 */
    bool no_pll1;                   /* skip FV00 NIC_PLL1; operate on NCL only (--no-pll1 / --ncl-only) */
    bool patch_nic_pll1_2g;         /* explicit/backward-compatible alias for default FV00 NIC_PLL1 enabled */
    bool pll1_only;                 /* skip NCL completely; patch/verify FV00 NIC_PLL1 only */
} patch_ncl_options_t;

/*
 * Scan and patch a full Hi1620 SPI image (base flash offset 0):
 * - Default (opts == NULL, or !no_pll1 && !pll1_only): patches supported Fiber NCL
 *   (D920L11 Port 0 / MAC 0 or D920S10 Port 1 / MAC 2) if present (warns & skips NCL on
 *   unsupported boards such as W510) AND patches all unpatched FV00 NIC_PLL1 sites
 *   (1000 MHz -> 2000 MHz). Passing patch_nic_pll1_2g=true is an explicit alias for default.
 * - no_pll1 (--no-pll1 / --ncl-only): skips FV00 NIC_PLL1 and validates/patches NCL slots
 *   at 0x480000..0x4bffff only (fails on unsupported NCL).
 * - pll1_only (--pll1-only): skips NCL completely and patches FV00 NIC_PLL1 sites only.
 * - Contradictory combinations (no_pll1 + pll1_only, no_pll1 + patch_nic_pll1_2g,
 *   pll1_only + patch_nic_pll1_2g, pll1_only + set_default_speed_25g) are rejected.
 * - Validates all targets atomically before mutating any byte; returns non-zero without mutating
 *   buf on validation error or if all checked targets are already patched.
 */
int patch_ncl_scan_and_patch(
    uint8_t *buf,
    size_t img_size,
    const patch_ncl_options_t *opts,
    patch_ncl_report_t *report
);

/*
 * Same as patch_ncl_scan_and_patch, operating on a flash slice mapped at
 * [base_flash_offset, base_flash_offset + slice_size).
 */
int patch_ncl_scan_and_patch_slice(
    uint8_t *slice_buf,
    size_t slice_size,
    size_t base_flash_offset,
    const patch_ncl_options_t *opts,
    patch_ncl_report_t *report
);

/*
 * Same as patch_ncl_scan_and_patch (NCL-only), operating directly on a 256 KiB NCL region
 * buffer (region_size >= PATCH_NCL_REGION_SIZE) mapped at base_flash_offset.
 */
int patch_ncl_patch_region(
    uint8_t *region_buf,
    size_t region_size,
    size_t base_flash_offset,
    const patch_ncl_options_t *opts,
    patch_ncl_report_t *report
);

/*
 * Inspect a full Hi1620 SPI image with default options (supported Fiber NCL if present +
 * FV00 NIC_PLL1 2000 MHz). Equivalent to patch_ncl_verify_image_opts(buf, img_size, NULL, report).
 * Returns:
 *   0  if all checked targets are already patched
 *   1  if valid but at least one checked target is NOT patched yet
 *  -1  on error (invalid args, undersized image, no valid FV00 NIC_PLL1, or corrupt/partial data)
 */
int patch_ncl_verify_image(
    const uint8_t *buf,
    size_t img_size,
    patch_ncl_report_t *report
);

/*
 * Options-aware verify for a full Hi1620 SPI image:
 * - Default (opts == NULL, or !no_pll1 && !pll1_only): verify supported Fiber NCL (if present;
 *   skips unsupported NCL with ncl_skipped=true) AND verify all FV00 NIC_PLL1 sites are 2000 MHz.
 * - no_pll1: NCL-only verify (requires >= 1 supported D920L11/D920S10 Fiber NCL slot).
 * - pll1_only: skip NCL completely and verify all FV00 NIC_PLL1 sites are 2000 MHz.
 * - set_default_speed_25g (when NCL is verified): additionally require target port default_speed == 0x02.
 * Returns: 0=all checked targets patched, 1=valid but not fully patched, -1=error.
 */
int patch_ncl_verify_image_opts(
    const uint8_t *buf,
    size_t img_size,
    const patch_ncl_options_t *opts,
    patch_ncl_report_t *report
);

/*
 * Options-aware verify on a flash slice mapped at [base_flash_offset, base_flash_offset + slice_size).
 */
int patch_ncl_verify_slice(
    const uint8_t *slice_buf,
    size_t slice_size,
    size_t base_flash_offset,
    const patch_ncl_options_t *opts,
    patch_ncl_report_t *report
);

/* Same as patch_ncl_verify_image on a 256 KiB NCL region buffer. */
int patch_ncl_verify_region(
    const uint8_t *region_buf,
    size_t region_size,
    size_t base_flash_offset,
    patch_ncl_report_t *report
);

/*
 * Check raw IMP version (32 B from 0x44FFE0) and CGE stub (12 B from 0x40D50C) chunks
 * for CGE-stubbed D920S10/TK630/Hi1620s_PC IMP firmware 10.01.10T13.
 * Populates imp_version_out (if non-NULL and cap > 0) with the printable ASCII version string
 * or "". Returns true iff both version "10.01.10T13\0" and the CGE stub bytes match.
 */
bool patch_ncl_check_imp_chunks(
    const uint8_t ver_chunk[PATCH_NCL_IMP_VER_SIZE],
    const uint8_t stub_chunk[PATCH_NCL_IMP_CGE_STUB_SIZE],
    char *imp_version_out,
    size_t imp_version_cap
);

/*
 * Inspect a flash image/slice mapped at [base_flash_offset, base_flash_offset + slice_size)
 * for CGE-stubbed IMP firmware 10.01.10T13 at 0x400000..0x450000.
 * If the slice does not cover [0x400000, 0x450000), returns false and leaves imp_checked=false.
 * Otherwise sets report->imp_checked=true, report->imp_cge_stubbed, and report->imp_version.
 */
bool patch_ncl_check_imp_cge_stub(
    const uint8_t *slice_buf,
    size_t slice_size,
    size_t base_flash_offset,
    patch_ncl_report_t *report
);

/* Emit a clear, actionable warning when CGE-stubbed IMP 10.01.10T13 is detected. */
void patch_ncl_warn_imp_cge_stub(const char *imp_version);

#endif /* ACPIFIX_HI1620_PATCH_NCL_H */
