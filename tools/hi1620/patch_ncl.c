#if !defined(IN_UEFI) && !defined(PATCH_NCL_LIB)
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common/cli.h"
#include "hi1620/patch_ncl.h"

#define yprintf(...) do { fprintf(stderr, "\033[1;33m"); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\033[0m"); } while (0)
#define gprintf(...) do { fprintf(stdout, "\033[1;32m"); fprintf(stdout, __VA_ARGS__); fprintf(stdout, "\033[0m"); } while (0)
#define iprintf(...) printf(__VA_ARGS__)
#elif defined(IN_UEFI)
#include "uefi/uefi_env.h"
#include "common/log.h"
#include "hi1620/patch_ncl.h"
#include <stdbool.h>

#define yprintf(...) log_warn(__VA_ARGS__)
#define gprintf(...) log_ok(__VA_ARGS__)
#define iprintf(...) log_info(__VA_ARGS__)
#else /* PATCH_NCL_LIB */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "common/log.h"
#include "hi1620/patch_ncl.h"

#define yprintf(...) log_warn(__VA_ARGS__)
#define gprintf(...) log_ok(__VA_ARGS__)
#define iprintf(...) log_info(__VA_ARGS__)
#endif

#if !defined(IN_UEFI) && !defined(PATCH_NCL_LIB)
#define MAX_BIOS_IMAGE_SIZE (256u * 1024u * 1024u)
#define IO_CHUNK_MAX 0x7ffff000u
#endif

/*
 * Hi1620 MAC 0 SFP-module-to-speed-mask table (24 entries x 8 bytes at slot+0x11a4):
 *   struct sfp_entry { u8 f0; u8 spd_def; u8 fec_def; u8 rsv; u32 speed_mask_le; };
 *
 * Entries [0..10] (100G/40G) and [18..22] (10G/1G) are byte-for-byte identical
 * across all verified Hi1620 BIOSes (D920L11, D920S10, Hi1620s_PC, W510) and serve
 * as strict structural anchors alongside the NCL header, Port 0 layout, and 0xFF tail.
 */
static const uint8_t k_sfp_entries_0_10[88] = {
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

/* Entries [11..17] (25G SFP28, spd_def == 0x05) on stock D920L11 MAC 0: speed_mask == 0. */
static const uint8_t k_sfp_25g_unpatched[56] = {
    0x02u, 0x05u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
};

/*
 * Entries [11..17] (25G SFP28) patched for D920L11 MAC 0 / D920S10 MAC 2:
 *   [11]     25GBASE-CR passive copper DAC: AN OFF (f0=0x02), 25G (0x05), RS-FEC default (0x01),
 *            speed_mask=0x000000EC (10G NO-FEC/BASER + 25G NO-FEC/BASER/RS-FEC — matching all
 *            unwiped stock Huawei MAC SFP tables and verified live on D920S10 + Mellanox CX4-Lx
 *            3m 25G passive DAC at 0 effective errors).
 *   [12..14] 25G optical/AOC (no CDR): AN OFF (0x02), speed_mask=0x000000E0.
 *   [15..17] 25G optical/AOC (with CDR): AN OFF (0x02), speed_mask=0x000000EC.
 */
static const uint8_t k_sfp_25g_patched[56] = {
    0x02u, 0x05u, 0x01u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x03u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x03u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
};

/*
 * Legacy patched entries [11..17] from earlier patch_ncl revisions where entry [11] enabled
 * Clause 73 AN ON (f0=0x01, mask=0x000001FC). Recognized cleanly as upgradeable to AN OFF.
 */
static const uint8_t k_sfp_25g_patched_legacy_an[56] = {
    0x01u, 0x05u, 0x01u, 0x00u, 0xFCu, 0x01u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x03u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xE0u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x03u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x05u, 0x01u, 0x00u, 0xECu, 0x00u, 0x00u, 0x00u,
};

/* CGE stub bytes at IMP + 0x0d50c (flash 0x40d50c) in stock D920S10 IMP 10.01.10T13. */
static const uint8_t k_imp_cge_stub_bytes[PATCH_NCL_IMP_CGE_STUB_SIZE] = {
    0x00u, 0x20u, 0x70u, 0x47u, 0xFCu, 0xE7u, 0x00u, 0xBFu, 0x00u, 0x20u, 0x70u, 0x47u,
};

static const uint8_t k_sfp_entries_18_22[40] = {
    0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x04u, 0x03u, 0x00u, 0x0Cu, 0x00u, 0x00u, 0x00u,
    0x02u, 0x03u, 0x03u, 0x00u, 0x03u, 0x00u, 0x00u, 0x00u,
};

/* Entry [23] (fallback/unknown SFP module): stock D920L11 MAC 0 vs D920S10 MAC 2 vs 25G + Clause 73 AN. */
static const uint8_t k_sfp_fallback_unpatched[8] = {
    0x02u, 0x03u, 0x03u, 0x00u, 0x0Fu, 0x00u, 0x00u, 0x00u,
};

/* Entries [18..21] (10G SFP+, spd_def == 0x04) on stock D920S10 MAC 2: speed_mask == 0. */
static const uint8_t k_sfp_s10_10g_unpatched[32] = {
    0x02u, 0x04u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x04u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x04u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x02u, 0x04u, 0x03u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
};

static const uint8_t k_sfp_s10_fallback_unpatched[8] = {
    0x02u, 0x03u, 0x03u, 0x00u, 0x03u, 0x00u, 0x00u, 0x00u,
};

static const uint8_t k_sfp_fallback_patched[8] = {
    0x02u, 0x05u, 0x01u, 0x00u, 0xFFu, 0x01u, 0x00u, 0x00u,
};

static uint16_t read_le16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0]) | ((uint16_t)p[1] << 8));
}

static uint32_t read_le32(const uint8_t *p) {
    return ((uint32_t)p[0])
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static uint64_t read_le64(const uint8_t *p) {
    return ((uint64_t)read_le32(p))
         | ((uint64_t)read_le32(p + 4u) << 32);
}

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

static bool is_all_byte(const uint8_t *buf, size_t len, uint8_t val) {
    for (size_t i = 0; i < len; i++) {
        if (buf[i] != val) {
            return false;
        }
    }
    return true;
}

static const char *media_type_name(uint8_t media) {
    switch (media) {
    case PATCH_NCL_MEDIA_FIBER:
        return "Fiber";
    case PATCH_NCL_MEDIA_COPPER:
        return "Copper";
    case PATCH_NCL_MEDIA_BACKPLANE:
        return "Backplane";
    default:
        return "Unknown";
    }
}

static const char *profile_name(patch_ncl_profile_t profile) {
    switch (profile) {
    case PATCH_NCL_PROFILE_D920L11_PORT0_MAC0:
        return "D920L11 (Port 0 / MAC 0)";
    case PATCH_NCL_PROFILE_D920S10_PORT1_MAC2:
        return "D920S10 (Port 1 / MAC 2)";
    default:
        return "Unknown";
    }
}

static void inspect_ncl_slot(
    const uint8_t *slot_buf,
    size_t slot_offset,
    size_t slot_index,
    patch_ncl_slot_info_t *info,
    bool verbose
) {
    memset(info, 0, sizeof(*info));
    info->slot_offset = slot_offset;

    if (is_all_byte(slot_buf, PATCH_NCL_SLOT_SIZE, 0xFFu)) {
        info->state = PATCH_NCL_SLOT_EMPTY;
        return;
    }

    /* Validate 48 KiB 0xFF tail padding [0x4000..0xffff]. */
    if (!is_all_byte(slot_buf + PATCH_NCL_DATA_SIZE,
                     PATCH_NCL_SLOT_SIZE - PATCH_NCL_DATA_SIZE, 0xFFu)) {
        info->state = PATCH_NCL_SLOT_INVALID;
        if (verbose) {
            yprintf("NCL slot #%llu at 0x%08llx: non-0xFF bytes in padding [0x4000..0xffff]\n",
                    (unsigned long long)(slot_index + 1u),
                    (unsigned long long)slot_offset);
        }
        return;
    }

    /* Validate Hi1620 NCL header magic word and Port 0 descriptor/rxbuf invariants. */
    uint32_t hdr_magic = read_le32(slot_buf + PATCH_NCL_HDR_MAGIC_OFF);
    if (hdr_magic != PATCH_NCL_HDR_MAGIC_VAL) {
        info->state = PATCH_NCL_SLOT_INVALID;
        if (verbose) {
            yprintf("NCL slot #%llu at 0x%08llx: unexpected header word 0x%08x (expected 0x%08x)\n",
                    (unsigned long long)(slot_index + 1u),
                    (unsigned long long)slot_offset,
                    hdr_magic,
                    PATCH_NCL_HDR_MAGIC_VAL);
        }
        return;
    }

    uint16_t tqp_desc = read_le16(slot_buf + PATCH_NCL_PORT0_TQP_DESC_OFF);
    uint16_t rx_buf_len = read_le16(slot_buf + PATCH_NCL_PORT0_RX_BUF_LEN_OFF);
    if (tqp_desc != PATCH_NCL_TQP_DESC_EXPECTED || rx_buf_len != PATCH_NCL_RX_BUF_LEN_EXPECTED) {
        info->state = PATCH_NCL_SLOT_INVALID;
        if (verbose) {
            yprintf("NCL slot #%llu at 0x%08llx: unexpected Port 0 layout (tqp_desc=0x%04x, rx_buf_len=0x%04x)\n",
                    (unsigned long long)(slot_index + 1u),
                    (unsigned long long)slot_offset,
                    (unsigned)tqp_desc,
                    (unsigned)rx_buf_len);
        }
        return;
    }

    /* Validate MAC 0 SFP table anchor entries [0..10] and [18..22]. */
    if (memcmp(slot_buf + PATCH_NCL_SFP_MAC0_ENTRIES_OFF,
               k_sfp_entries_0_10, sizeof(k_sfp_entries_0_10)) != 0 ||
        memcmp(slot_buf + PATCH_NCL_SFP_MAC0_18_22_OFF,
               k_sfp_entries_18_22, sizeof(k_sfp_entries_18_22)) != 0) {
        info->state = PATCH_NCL_SLOT_INVALID;
        if (verbose) {
            yprintf("NCL slot #%llu at 0x%08llx: MAC 0 SFP table anchors do not match Hi1620 NCL layout\n",
                    (unsigned long long)(slot_index + 1u),
                    (unsigned long long)slot_offset);
        }
        return;
    }

    info->tc_count = slot_buf[PATCH_NCL_PORT0_TC_COUNT_OFF];
    info->phy_addr = slot_buf[PATCH_NCL_PORT0_PHY_ADDR_OFF];
    info->media_type = slot_buf[PATCH_NCL_PORT0_MEDIA_TYPE_OFF];
    info->default_speed = slot_buf[PATCH_NCL_PORT0_DEF_SPEED_OFF];
    info->speed_ability = read_le16(slot_buf + PATCH_NCL_PORT0_SPEED_ABIL_OFF);

    /* Branch A: D920L11 / PT620 target (Port 0 direct Fiber, MAC 0). */
    if (info->media_type == PATCH_NCL_MEDIA_FIBER && info->phy_addr == PATCH_NCL_PHY_NONE) {
        if (info->tc_count == 0u || info->tc_count > 8u) {
            info->state = PATCH_NCL_SLOT_INVALID;
            if (verbose) {
                yprintf("NCL slot #%llu at 0x%08llx: invalid Port 0 tc_count=0x%02x\n",
                        (unsigned long long)(slot_index + 1u),
                        (unsigned long long)slot_offset,
                        (unsigned)info->tc_count);
            }
            return;
        }

        bool spd_unpatched = (info->speed_ability == PATCH_NCL_SPEED_ABIL_1G_10G);
        bool spd_patched = (info->speed_ability == PATCH_NCL_SPEED_ABIL_1G_10G_25G);
        uint32_t eq_mode0 = read_le32(slot_buf + PATCH_NCL_SERDES_EQ_MODE0_OFF);
        uint32_t eq_grp4_w2 = read_le32(slot_buf + PATCH_NCL_SERDES_EQ_GRP4_25G_W2);
        bool eq_unpatched = (eq_mode0 == PATCH_NCL_SERDES_EQ_MODE_CABLE) && (eq_grp4_w2 != 0u);
        bool eq_patched = (eq_mode0 == PATCH_NCL_SERDES_EQ_MODE_PER_PORT) && (eq_grp4_w2 != 0u);
        bool sfp_25g_unpatched = (memcmp(slot_buf + PATCH_NCL_SFP_MAC0_25G_OFF,
                                         k_sfp_25g_unpatched, sizeof(k_sfp_25g_unpatched)) == 0);
        bool sfp_25g_patched = (memcmp(slot_buf + PATCH_NCL_SFP_MAC0_25G_OFF,
                                       k_sfp_25g_patched, sizeof(k_sfp_25g_patched)) == 0);
        bool sfp_25g_legacy_an = (memcmp(slot_buf + PATCH_NCL_SFP_MAC0_25G_OFF,
                                         k_sfp_25g_patched_legacy_an, sizeof(k_sfp_25g_patched_legacy_an)) == 0);
        bool sfp_fb_unpatched = (memcmp(slot_buf + PATCH_NCL_SFP_MAC0_FALLBACK_OFF,
                                        k_sfp_fallback_unpatched, sizeof(k_sfp_fallback_unpatched)) == 0);
        bool sfp_fb_patched = (memcmp(slot_buf + PATCH_NCL_SFP_MAC0_FALLBACK_OFF,
                                      k_sfp_fallback_patched, sizeof(k_sfp_fallback_patched)) == 0);

        if (spd_unpatched && eq_unpatched && sfp_25g_unpatched && sfp_fb_unpatched &&
            info->default_speed == PATCH_NCL_SPEED_DEFAULT_10G) {
            info->profile = PATCH_NCL_PROFILE_D920L11_PORT0_MAC0;
            info->target_port = 0u;
            info->target_mac = 0u;
            info->state = PATCH_NCL_SLOT_UNPATCHED;
            info->already_patched = false;
            return;
        }

        if (spd_patched && eq_patched && sfp_25g_legacy_an && sfp_fb_patched &&
            (info->default_speed == PATCH_NCL_SPEED_DEFAULT_10G ||
             info->default_speed == PATCH_NCL_SPEED_DEFAULT_25G)) {
            info->profile = PATCH_NCL_PROFILE_D920L11_PORT0_MAC0;
            info->target_port = 0u;
            info->target_mac = 0u;
            info->state = PATCH_NCL_SLOT_UNPATCHED;
            info->already_patched = false;
            info->legacy_dac_an_on = true;
            return;
        }

        if (spd_patched && eq_patched && sfp_25g_patched && sfp_fb_patched &&
            (info->default_speed == PATCH_NCL_SPEED_DEFAULT_10G ||
             info->default_speed == PATCH_NCL_SPEED_DEFAULT_25G)) {
            info->profile = PATCH_NCL_PROFILE_D920L11_PORT0_MAC0;
            info->target_port = 0u;
            info->target_mac = 0u;
            info->state = PATCH_NCL_SLOT_PATCHED;
            info->already_patched = true;
            return;
        }

        /*
         * Distinguish partial/corrupt D920L11 slots from genuinely different Fiber boards
         * (e.g. native 25G/40G or 1G): any Fiber slot with D920L11 speed_ability (0x0003 or
         * 0x0007) missing full valid invariants (e.g. corrupt default_speed or eq_grp4_w2==0),
         * or partially matching D920L11 SFP signatures, is INVALID so default mode aborts
         * instead of silently skipping a corrupted L11 NCL.
         */
        bool looks_partial_or_corrupt =
            spd_unpatched ||
            spd_patched ||
            sfp_25g_legacy_an ||
            (sfp_25g_unpatched != sfp_fb_unpatched) ||
            (sfp_25g_patched != sfp_fb_patched) ||
            (sfp_25g_unpatched && sfp_fb_unpatched) ||
            (((info->speed_ability & PATCH_NCL_SPEED_ABIL_25G_BIT) == 0u) &&
             (sfp_25g_patched || sfp_fb_patched));

        if (looks_partial_or_corrupt) {
            info->profile = PATCH_NCL_PROFILE_D920L11_PORT0_MAC0;
            info->target_port = 0u;
            info->target_mac = 0u;
            info->state = PATCH_NCL_SLOT_INVALID;
            if (verbose) {
                yprintf("NCL slot #%llu at 0x%08llx: partially patched or inconsistent D920L11 state "
                        "(speed_ability=0x%04x, default_speed=0x%02x, eq_mode0=0x%08x, eq_grp4_w2=0x%08x)\n",
                        (unsigned long long)(slot_index + 1u),
                        (unsigned long long)slot_offset,
                        (unsigned)info->speed_ability,
                        (unsigned)info->default_speed,
                        eq_mode0,
                        eq_grp4_w2);
            }
            return;
        }

        info->state = PATCH_NCL_SLOT_UNSUPPORTED;
        if (verbose) {
            if ((info->speed_ability & PATCH_NCL_SPEED_ABIL_25G_BIT) != 0u) {
                yprintf("NCL slot #%llu at 0x%08llx: Port 0 already advertises 25G with non-D920L11 layout "
                        "(speed_ability=0x%04x, default_speed=0x%02x)\n",
                        (unsigned long long)(slot_index + 1u),
                        (unsigned long long)slot_offset,
                        (unsigned)info->speed_ability,
                        (unsigned)info->default_speed);
            } else {
                yprintf("NCL slot #%llu at 0x%08llx: unsupported Fiber Port 0 configuration "
                        "(speed_ability=0x%04x, default_speed=0x%02x)\n",
                        (unsigned long long)(slot_index + 1u),
                        (unsigned long long)slot_offset,
                        (unsigned)info->speed_ability,
                        (unsigned)info->default_speed);
            }
        }
        return;
    }

    /* Branch B: D920S10 / TK630 / Hi1620s_PC target (Port 0 Copper, Port 1 direct Fiber on MAC 2). */
    uint8_t p1_tc = slot_buf[PATCH_NCL_PORT1_TC_COUNT_OFF];
    uint16_t p1_tqp = read_le16(slot_buf + PATCH_NCL_PORT1_TQP_DESC_OFF);
    uint8_t p1_phy = slot_buf[PATCH_NCL_PORT1_PHY_ADDR_OFF];
    uint8_t p1_media = slot_buf[PATCH_NCL_PORT1_MEDIA_TYPE_OFF];
    uint16_t p1_rx = read_le16(slot_buf + PATCH_NCL_PORT1_RX_BUF_LEN_OFF);
    uint8_t p1_def = slot_buf[PATCH_NCL_PORT1_DEF_SPEED_OFF];
    uint16_t p1_spd = read_le16(slot_buf + PATCH_NCL_PORT1_SPEED_ABIL_OFF);

    if (info->media_type == PATCH_NCL_MEDIA_COPPER &&
        p1_media == PATCH_NCL_MEDIA_FIBER &&
        p1_phy == PATCH_NCL_PHY_NONE) {
        uint32_t mac2_hdr = read_le32(slot_buf + PATCH_NCL_SFP_MAC2_TABLE_OFF);
        bool sfp_25g_patched = (memcmp(slot_buf + PATCH_NCL_SFP_MAC2_25G_OFF,
                                       k_sfp_25g_patched, sizeof(k_sfp_25g_patched)) == 0);
        bool sfp_25g_legacy_an = (memcmp(slot_buf + PATCH_NCL_SFP_MAC2_25G_OFF,
                                         k_sfp_25g_patched_legacy_an, sizeof(k_sfp_25g_patched_legacy_an)) == 0);
        bool sfp_fb_patched = (memcmp(slot_buf + PATCH_NCL_SFP_MAC2_FALLBACK_OFF,
                                      k_sfp_fallback_patched, sizeof(k_sfp_fallback_patched)) == 0);

        if (mac2_hdr == 0u && !sfp_25g_patched && !sfp_25g_legacy_an && !sfp_fb_patched) {
            info->state = PATCH_NCL_SLOT_UNSUPPORTED;
            if (verbose) {
                yprintf("NCL slot #%llu at 0x%08llx: Port 1 is Fiber but MAC 2 SFP table is inactive (hdr=0)\n",
                        (unsigned long long)(slot_index + 1u),
                        (unsigned long long)slot_offset);
            }
            return;
        }

        if (mac2_hdr != PATCH_NCL_SFP_HDR_ACTIVE) {
            info->state = PATCH_NCL_SLOT_INVALID;
            if (verbose) {
                yprintf("NCL slot #%llu at 0x%08llx: unexpected MAC 2 SFP header 0x%08x (expected 0x%08x)\n",
                        (unsigned long long)(slot_index + 1u),
                        (unsigned long long)slot_offset,
                        mac2_hdr,
                        PATCH_NCL_SFP_HDR_ACTIVE);
            }
            return;
        }

        if (p1_tqp != PATCH_NCL_TQP_DESC_EXPECTED || p1_rx != PATCH_NCL_RX_BUF_LEN_EXPECTED) {
            info->state = PATCH_NCL_SLOT_INVALID;
            if (verbose) {
                yprintf("NCL slot #%llu at 0x%08llx: unexpected Port 1 layout (tqp_desc=0x%04x, rx_buf_len=0x%04x)\n",
                        (unsigned long long)(slot_index + 1u),
                        (unsigned long long)slot_offset,
                        (unsigned)p1_tqp,
                        (unsigned)p1_rx);
            }
            return;
        }

        if (p1_tc == 0u || p1_tc > 8u) {
            info->state = PATCH_NCL_SLOT_INVALID;
            if (verbose) {
                yprintf("NCL slot #%llu at 0x%08llx: invalid Port 1 tc_count=0x%02x\n",
                        (unsigned long long)(slot_index + 1u),
                        (unsigned long long)slot_offset,
                        (unsigned)p1_tc);
            }
            return;
        }

        if (memcmp(slot_buf + PATCH_NCL_SFP_MAC2_ENTRIES_OFF,
                   k_sfp_entries_0_10, sizeof(k_sfp_entries_0_10)) != 0 ||
            memcmp(slot_buf + PATCH_NCL_SFP_MAC2_22_OFF,
                   k_sfp_entries_18_22 + 32u, PATCH_NCL_SFP_ENTRY_SIZE) != 0) {
            info->state = PATCH_NCL_SLOT_INVALID;
            if (verbose) {
                yprintf("NCL slot #%llu at 0x%08llx: MAC 2 SFP table anchors do not match Hi1620 NCL layout\n",
                        (unsigned long long)(slot_index + 1u),
                        (unsigned long long)slot_offset);
            }
            return;
        }

        info->profile = PATCH_NCL_PROFILE_D920S10_PORT1_MAC2;
        info->target_port = 1u;
        info->target_mac = 2u;
        info->tc_count = p1_tc;
        info->phy_addr = p1_phy;
        info->media_type = p1_media;
        info->default_speed = p1_def;
        info->speed_ability = p1_spd;

        bool spd_unpatched = (p1_spd == PATCH_NCL_SPEED_ABIL_1G_BIT);
        bool spd_patched = (p1_spd == PATCH_NCL_SPEED_ABIL_1G_10G_25G);
        uint32_t eq_mode2 = read_le32(slot_buf + PATCH_NCL_SERDES_EQ_MODE2_OFF);
        uint32_t eq_grp6_w2 = read_le32(slot_buf + PATCH_NCL_SERDES_EQ_GRP6_25G_W2);
        bool eq_unpatched =
            (eq_mode2 == PATCH_NCL_SERDES_EQ_MODE_PER_PORT ||
             eq_mode2 == PATCH_NCL_SERDES_EQ_MODE_CABLE) &&
            (eq_grp6_w2 != 0u);
        bool eq_patched =
            (eq_mode2 == PATCH_NCL_SERDES_EQ_MODE_PER_PORT) &&
            (eq_grp6_w2 != 0u);

        bool sfp_25g_unpatched = (memcmp(slot_buf + PATCH_NCL_SFP_MAC2_25G_OFF,
                                         k_sfp_25g_unpatched, sizeof(k_sfp_25g_unpatched)) == 0);
        bool sfp_10g_unpatched = (memcmp(slot_buf + PATCH_NCL_SFP_MAC2_10G_OFF,
                                         k_sfp_s10_10g_unpatched, sizeof(k_sfp_s10_10g_unpatched)) == 0);
        bool sfp_10g_patched = (memcmp(slot_buf + PATCH_NCL_SFP_MAC2_10G_OFF,
                                       k_sfp_entries_18_22, PATCH_NCL_SFP_MAC2_10G_LEN) == 0);
        bool sfp_fb_unpatched = (memcmp(slot_buf + PATCH_NCL_SFP_MAC2_FALLBACK_OFF,
                                        k_sfp_s10_fallback_unpatched, sizeof(k_sfp_s10_fallback_unpatched)) == 0);

        if (spd_unpatched && eq_unpatched &&
            sfp_25g_unpatched && sfp_10g_unpatched && sfp_fb_unpatched &&
            p1_def == PATCH_NCL_SPEED_DEFAULT_1G) {
            info->state = PATCH_NCL_SLOT_UNPATCHED;
            info->already_patched = false;
            return;
        }

        if (spd_patched && eq_patched &&
            sfp_25g_legacy_an && sfp_10g_patched && sfp_fb_patched &&
            (p1_def == PATCH_NCL_SPEED_DEFAULT_1G ||
             p1_def == PATCH_NCL_SPEED_DEFAULT_10G ||
             p1_def == PATCH_NCL_SPEED_DEFAULT_25G)) {
            info->state = PATCH_NCL_SLOT_UNPATCHED;
            info->already_patched = false;
            info->legacy_dac_an_on = true;
            return;
        }

        if (spd_patched && eq_patched &&
            sfp_25g_patched && sfp_10g_patched && sfp_fb_patched &&
            (p1_def == PATCH_NCL_SPEED_DEFAULT_1G ||
             p1_def == PATCH_NCL_SPEED_DEFAULT_10G ||
             p1_def == PATCH_NCL_SPEED_DEFAULT_25G)) {
            info->state = PATCH_NCL_SLOT_PATCHED;
            info->already_patched = true;
            return;
        }

        bool any_sfp_unpatched = sfp_25g_unpatched || sfp_10g_unpatched || sfp_fb_unpatched;
        bool any_sfp_patched = sfp_25g_patched || sfp_25g_legacy_an || sfp_10g_patched || sfp_fb_patched;
        bool looks_partial_or_corrupt =
            spd_unpatched ||
            spd_patched ||
            sfp_25g_legacy_an ||
            (any_sfp_unpatched && any_sfp_patched) ||
            (sfp_25g_unpatched != sfp_10g_unpatched) ||
            (sfp_25g_unpatched != sfp_fb_unpatched) ||
            (sfp_25g_patched != sfp_10g_patched) ||
            (sfp_25g_patched != sfp_fb_patched) ||
            (sfp_25g_unpatched && sfp_10g_unpatched && sfp_fb_unpatched) ||
            (((p1_spd & PATCH_NCL_SPEED_ABIL_25G_BIT) == 0u) && any_sfp_patched);

        if (looks_partial_or_corrupt) {
            info->state = PATCH_NCL_SLOT_INVALID;
            if (verbose) {
                yprintf("NCL slot #%llu at 0x%08llx: partially patched or inconsistent D920S10 Port 1/MAC 2 state "
                        "(speed_ability=0x%04x, default_speed=0x%02x, eq_mode2=0x%08x, eq_grp6_w2=0x%08x)\n",
                        (unsigned long long)(slot_index + 1u),
                        (unsigned long long)slot_offset,
                        (unsigned)p1_spd,
                        (unsigned)p1_def,
                        eq_mode2,
                        eq_grp6_w2);
            }
            return;
        }

        info->profile = PATCH_NCL_PROFILE_NONE;
        info->state = PATCH_NCL_SLOT_UNSUPPORTED;
        if (verbose) {
            yprintf("NCL slot #%llu at 0x%08llx: unsupported Fiber Port 1 configuration "
                    "(speed_ability=0x%04x, default_speed=0x%02x)\n",
                    (unsigned long long)(slot_index + 1u),
                    (unsigned long long)slot_offset,
                    (unsigned)p1_spd,
                    (unsigned)p1_def);
        }
        return;
    }

    /* Neither D920L11 Port 0 Fiber nor D920S10 Port 1 Fiber (e.g. Copper-only W510). */
    info->state = PATCH_NCL_SLOT_UNSUPPORTED;
    if (verbose) {
        yprintf("NCL slot #%llu at 0x%08llx: no supported Fiber port found "
                "(Port 0 media=0x%02x %s phy=0x%02x spd=0x%04x; Port 1 media=0x%02x %s phy=0x%02x spd=0x%04x)\n",
                (unsigned long long)(slot_index + 1u),
                (unsigned long long)slot_offset,
                (unsigned)info->media_type,
                media_type_name(info->media_type),
                (unsigned)info->phy_addr,
                (unsigned)info->speed_ability,
                (unsigned)p1_media,
                media_type_name(p1_media),
                (unsigned)p1_phy,
                (unsigned)p1_spd);
    }
}

static void apply_ncl_slot_patch(
    uint8_t *slot_buf,
    patch_ncl_profile_t profile,
    bool set_default_speed_25g
) {
    if (profile == PATCH_NCL_PROFILE_D920S10_PORT1_MAC2) {
        write_le16(slot_buf + PATCH_NCL_PORT1_SPEED_ABIL_OFF, PATCH_NCL_SPEED_ABIL_1G_10G_25G);
        if (set_default_speed_25g) {
            slot_buf[PATCH_NCL_PORT1_DEF_SPEED_OFF] = PATCH_NCL_SPEED_DEFAULT_25G;
        }
        write_le32(slot_buf + PATCH_NCL_SERDES_EQ_MODE2_OFF, PATCH_NCL_SERDES_EQ_MODE_PER_PORT);
        memcpy(slot_buf + PATCH_NCL_SFP_MAC2_25G_OFF,
               k_sfp_25g_patched, sizeof(k_sfp_25g_patched));
        memcpy(slot_buf + PATCH_NCL_SFP_MAC2_10G_OFF,
               k_sfp_entries_18_22, PATCH_NCL_SFP_MAC2_10G_LEN);
        memcpy(slot_buf + PATCH_NCL_SFP_MAC2_FALLBACK_OFF,
               k_sfp_fallback_patched, sizeof(k_sfp_fallback_patched));
        return;
    }

    write_le16(slot_buf + PATCH_NCL_PORT0_SPEED_ABIL_OFF, PATCH_NCL_SPEED_ABIL_1G_10G_25G);
    if (set_default_speed_25g) {
        slot_buf[PATCH_NCL_PORT0_DEF_SPEED_OFF] = PATCH_NCL_SPEED_DEFAULT_25G;
    }
    write_le32(slot_buf + PATCH_NCL_SERDES_EQ_MODE0_OFF, PATCH_NCL_SERDES_EQ_MODE_PER_PORT);
    memcpy(slot_buf + PATCH_NCL_SFP_MAC0_25G_OFF,
           k_sfp_25g_patched, sizeof(k_sfp_25g_patched));
    memcpy(slot_buf + PATCH_NCL_SFP_MAC0_FALLBACK_OFF,
           k_sfp_fallback_patched, sizeof(k_sfp_fallback_patched));
}

/* ---------- FV00 NIC_PLL1 (1000 MHz -> 2000 MHz) structural scanner & patcher ---------- */

#define FV_HDR_MIN_SIZE            0x48u
#define FV_HDR_LENGTH_OFF          0x20u
#define FV_HDR_SIG_OFF             0x28u
#define FV_HDR_ATTR_OFF            0x2Cu
#define FV_HDR_HDRLEN_OFF          0x30u
#define FV_ATTR_ERASE_POLARITY     0x00000800u

#define FFS_HDR_SIZE               24u
#define FFS_HDR2_SIZE              32u
#define FFS_TYPE_RAW               0x01u
#define FFS_TYPE_FFS_PAD           0xF0u
#define FFS_ATTRIB_LARGE_FILE      0x01u
#define FFS_ATTRIB_CHECKSUM        0x40u
#define FFS_FIXED_CHECKSUM         0xAAu
#define EFI_FILE_DATA_VALID        0x04u
#define EFI_FILE_DELETED           0x10u

#define EFI_SECTION_PE32           0x10u
#define EFI_SECTION_PIC            0x11u
#define EFI_SECTION_TE             0x12u
#define EFI_SECTION_RAW            0x19u

#define ARM64_INSN_MOV_X0_1        0xD2800020u /* mov x0, #1 */
#define PLL1_IMM_LO_NIC            0x0501u     /* NIC_PLL0 / NIC_PLL1 low 16 bits */
#define PLL1_IMM_LO_IO             0x0601u     /* IO PLL low 16 bits */
#define PLL1_IMM_HI_PD_1G          0x0628u     /* PD=1, postdiv1=2 (1000 MHz) */
#define PLL1_IMM_HI_PU_1G          0x0428u     /* PD=0, postdiv1=2 (1000 MHz) */
#define PLL1_IMM_HI_PD_2G          0x0624u     /* PD=1, postdiv1=1 (2000 MHz) */
#define PLL1_IMM_HI_PU_2G          0x0424u     /* PD=0, postdiv1=1 (2000 MHz) */
#define PLL1_PLL0_LOOKBACK_BYTES   256u
#define PLL1_BLOCK10_BYTES         40u
#define PLL1_PAIR_BYTES            80u

typedef struct pll_block10_match {
    uint8_t base_reg;
    uint16_t hi1;
    uint16_t hi2;
    size_t movk1_off;
    size_t movk2_off;
    int64_t write_target;
    int64_t delay_target;
} pll_block10_match_t;

static bool is_bl_insn(uint32_t insn) {
    return (insn & 0xFC000000u) == 0x94000000u;
}

static int64_t decode_bl_target(size_t insn_off, uint32_t insn) {
    uint32_t raw = insn & 0x03FFFFFFu;
    int32_t simm26 = (raw & 0x02000000u) != 0u
                         ? (int32_t)(raw | 0xFC000000u)
                         : (int32_t)raw;
    return (int64_t)insn_off + ((int64_t)simm26 * 4);
}

static bool decode_mov_x0_xn(uint32_t insn, uint8_t *out_reg) {
    /* mov x0, xN == orr x0, xzr, xN == 0xAA0003E0 | (N << 16) */
    if ((insn & 0xFFE0FFFFu) != 0xAA0003E0u) {
        return false;
    }
    uint8_t reg = (uint8_t)((insn >> 16) & 0x1Fu);
    if (reg == 31u) {
        return false;
    }
    *out_reg = reg;
    return true;
}

static bool is_mov_w1_imm16(uint32_t insn, uint16_t imm16) {
    return insn == (0x52800001u | ((uint32_t)imm16 << 5));
}

static bool decode_movk_w1_lsl16(uint32_t insn, uint16_t *out_imm16) {
    if ((insn & 0xFFE0001Fu) != 0x72A00001u) {
        return false;
    }
    *out_imm16 = (uint16_t)((insn >> 5) & 0xFFFFu);
    return true;
}

/*
 * Match 4-instruction MmioWrite32(xN, (imm_hi << 16) | imm_lo) in either
 * compiler scheduling order observed across Hi1620 UEFI SEC builds:
 *   Order A (L11/PT620/S10/TK630/PC): mov w1, #lo; movk w1, #hi, lsl #16; mov x0, xN; bl
 *   Order B (W510):                   mov w1, #lo; mov x0, xN; movk w1, #hi, lsl #16; bl
 */
static bool match_pll_write4(
    const uint8_t *buf,
    size_t off,
    uint16_t imm_lo,
    uint8_t *out_reg,
    uint16_t *out_imm_hi,
    size_t *out_movk_off,
    int64_t *out_bl_target
) {
    uint32_t w0 = read_le32(buf + off);
    uint32_t w1 = read_le32(buf + off + 4u);
    uint32_t w2 = read_le32(buf + off + 8u);
    uint32_t w3 = read_le32(buf + off + 12u);

    if (!is_mov_w1_imm16(w0, imm_lo) || !is_bl_insn(w3)) {
        return false;
    }

    int64_t bl_tgt = decode_bl_target(off + 12u, w3);
    uint16_t imm_hi = 0u;
    uint8_t reg = 0u;

    if (decode_movk_w1_lsl16(w1, &imm_hi) && decode_mov_x0_xn(w2, &reg)) {
        *out_reg = reg;
        *out_imm_hi = imm_hi;
        *out_movk_off = off + 4u;
        *out_bl_target = bl_tgt;
        return true;
    }

    if (decode_mov_x0_xn(w1, &reg) && decode_movk_w1_lsl16(w2, &imm_hi)) {
        *out_reg = reg;
        *out_imm_hi = imm_hi;
        *out_movk_off = off + 8u;
        *out_bl_target = bl_tgt;
        return true;
    }

    return false;
}

static bool match_pll_block10(
    const uint8_t *buf,
    size_t off,
    uint16_t imm_lo,
    pll_block10_match_t *out
) {
    uint8_t reg1 = 0u, reg2 = 0u;
    uint16_t hi1 = 0u, hi2 = 0u;
    size_t movk1_off = 0u, movk2_off = 0u;
    int64_t wtgt1 = 0, wtgt2 = 0;

    if (!match_pll_write4(buf, off, imm_lo, &reg1, &hi1, &movk1_off, &wtgt1)) {
        return false;
    }

    uint32_t w4 = read_le32(buf + off + 16u);
    uint32_t w5 = read_le32(buf + off + 20u);
    if (w4 != ARM64_INSN_MOV_X0_1 || !is_bl_insn(w5)) {
        return false;
    }

    if (!match_pll_write4(buf, off + 24u, imm_lo, &reg2, &hi2, &movk2_off, &wtgt2)) {
        return false;
    }

    if (reg1 != reg2 || wtgt1 != wtgt2) {
        return false;
    }

    out->base_reg = reg1;
    out->hi1 = hi1;
    out->hi2 = hi2;
    out->movk1_off = movk1_off;
    out->movk2_off = movk2_off;
    out->write_target = wtgt1;
    out->delay_target = decode_bl_target(off + 20u, w5);
    return true;
}

/*
 * Verify a preceding NIC_PLL0 write-delay-write sequence within <= 256 bytes before pll1_off:
 *   mov x0, xM; [optional movk]; bl MmioWrite32(write_tgt)
 *   mov x0, #1; bl MicroSecondDelay(delay_tgt)
 *   ...; mov x0, xM; [optional movk]; bl MmioWrite32(write_tgt)
 * where xM is distinct from both NIC_PLL1 (reg_pll1) and IO PLL (reg_io).
 * Matches both literal 1 GHz NIC_PLL0 (S0 desktop downgrade) and dynamic NIC_PLL0 (S1 / W510).
 */
static bool has_preceding_pll0_anchor(
    const uint8_t *buf,
    size_t pll1_off,
    size_t sec_start,
    uint8_t reg_pll1,
    uint8_t reg_io,
    int64_t write_tgt,
    int64_t delay_tgt
) {
    if (pll1_off < sec_start + 24u) {
        return false;
    }
    size_t win_start = (pll1_off - sec_start > PLL1_PLL0_LOOKBACK_BYTES)
                           ? (pll1_off - PLL1_PLL0_LOOKBACK_BYTES)
                           : sec_start;
    /* Keep 4-byte alignment relative to pll1_off. */
    size_t misalign = (pll1_off - win_start) & 3u;
    win_start += misalign;

    for (size_t d = win_start + 8u; d + 16u <= pll1_off; d += 4u) {
        uint32_t wd0 = read_le32(buf + d);
        uint32_t wd1 = read_le32(buf + d + 4u);
        if (wd0 != ARM64_INSN_MOV_X0_1 || !is_bl_insn(wd1)) {
            continue;
        }
        if (decode_bl_target(d + 4u, wd1) != delay_tgt) {
            continue;
        }

        uint32_t bw1 = read_le32(buf + d - 4u);
        if (!is_bl_insn(bw1) || decode_bl_target(d - 4u, bw1) != write_tgt) {
            continue;
        }

        uint8_t reg_m = 0u;
        bool has_m = decode_mov_x0_xn(read_le32(buf + d - 8u), &reg_m);
        if (!has_m && d >= win_start + 12u) {
            has_m = decode_mov_x0_xn(read_le32(buf + d - 12u), &reg_m);
        }
        if (!has_m || reg_m == reg_pll1 || reg_m == reg_io) {
            continue;
        }

        size_t w2_limit = d + 28u;
        if (w2_limit > pll1_off) {
            w2_limit = pll1_off;
        }
        for (size_t w2 = d + 12u; w2 < w2_limit; w2 += 4u) {
            uint32_t bw2 = read_le32(buf + w2);
            if (!is_bl_insn(bw2) || decode_bl_target(w2, bw2) != write_tgt) {
                continue;
            }
            uint8_t reg_m2 = 0u;
            bool has_m2 = decode_mov_x0_xn(read_le32(buf + w2 - 4u), &reg_m2);
            if (!has_m2 && w2 >= d + 16u) {
                has_m2 = decode_mov_x0_xn(read_le32(buf + w2 - 8u), &reg_m2);
            }
            if (has_m2 && reg_m2 == reg_m) {
                return true;
            }
        }
    }

    return false;
}

static bool verify_fv_header_checksum(const uint8_t *fv_hdr, uint16_t hdr_len) {
    uint32_t sum = 0u;
    for (size_t off = 0u; off < (size_t)hdr_len; off += 2u) {
        sum += (uint32_t)read_le16(fv_hdr + off);
    }
    return (sum & 0xFFFFu) == 0u;
}

static bool verify_ffs_header_checksum(const uint8_t *ffs, size_t fhdr_size) {
    uint8_t sum = 0u;
    for (size_t i = 0u; i < fhdr_size; i++) {
        if (i == 17u || i == 23u) {
            continue;
        }
        sum = (uint8_t)(sum + ffs[i]);
    }
    return sum == 0u;
}

static bool scan_section_for_pll1(
    const uint8_t *slice_buf,
    size_t base_flash_offset,
    size_t fv_rel,
    size_t ffs_rel,
    bool ffs_has_checksum,
    size_t sec_start,
    size_t sec_end,
    patch_ncl_report_t *rep,
    bool verbose,
    bool *overflow_out
) {
    if (sec_end < sec_start || (sec_end - sec_start) < PLL1_PAIR_BYTES) {
        return true;
    }

    for (size_t off = sec_start; off + PLL1_PAIR_BYTES <= sec_end; off += 4u) {
        pll_block10_match_t p1;
        if (!match_pll_block10(slice_buf, off, PLL1_IMM_LO_NIC, &p1)) {
            continue;
        }

        bool is_unpatched = (p1.hi1 == PLL1_IMM_HI_PD_1G && p1.hi2 == PLL1_IMM_HI_PU_1G);
        bool is_patched = (p1.hi1 == PLL1_IMM_HI_PD_2G && p1.hi2 == PLL1_IMM_HI_PU_2G);
        bool is_half_patched =
            (p1.hi1 == PLL1_IMM_HI_PD_2G && p1.hi2 == PLL1_IMM_HI_PU_1G) ||
            (p1.hi1 == PLL1_IMM_HI_PD_1G && p1.hi2 == PLL1_IMM_HI_PU_2G);
        if (!is_unpatched && !is_patched && !is_half_patched) {
            continue;
        }

        pll_block10_match_t io;
        if (!match_pll_block10(slice_buf, off + PLL1_BLOCK10_BYTES, PLL1_IMM_LO_IO, &io)) {
            continue;
        }
        if (io.hi1 != PLL1_IMM_HI_PD_1G || io.hi2 != PLL1_IMM_HI_PU_1G) {
            continue;
        }
        if (io.base_reg == p1.base_reg ||
            io.write_target != p1.write_target ||
            io.delay_target != p1.delay_target) {
            continue;
        }

        if (!has_preceding_pll0_anchor(slice_buf, off, sec_start,
                                       p1.base_reg, io.base_reg,
                                       p1.write_target, p1.delay_target)) {
            continue;
        }

        if (rep->pll1_sites_found >= PATCH_NCL_MAX_PLL1_SITES) {
            *overflow_out = true;
            if (verbose) {
                yprintf("FV00 NIC_PLL1 scan exceeded maximum tracked sites (%u)\n",
                        (unsigned)PATCH_NCL_MAX_PLL1_SITES);
            }
            return false;
        }

        patch_ncl_pll1_site_info_t *site = &rep->pll1_sites[rep->pll1_sites_found++];
        memset(site, 0, sizeof(*site));
        site->fv_offset = base_flash_offset + fv_rel;
        site->ffs_offset = base_flash_offset + ffs_rel;
        site->site_offset = base_flash_offset + off;
        site->movk_pd_offset = base_flash_offset + p1.movk1_off;
        site->movk_pu_offset = base_flash_offset + p1.movk2_off;
        site->base_reg = p1.base_reg;

        if (ffs_has_checksum) {
            site->state = PATCH_NCL_PLL1_INVALID;
            rep->pll1_sites_invalid++;
            if (verbose) {
                yprintf("FV00 NIC_PLL1 site at 0x%08llx: enclosing FFS at 0x%08llx has "
                        "FFS_ATTRIB_CHECKSUM set; refusing to patch\n",
                        (unsigned long long)site->site_offset,
                        (unsigned long long)site->ffs_offset);
            }
        } else if (is_half_patched) {
            site->state = PATCH_NCL_PLL1_INVALID;
            rep->pll1_sites_invalid++;
            if (verbose) {
                yprintf("FV00 NIC_PLL1 site at 0x%08llx: partially patched or corrupt "
                        "(movk_pd=0x%04x, movk_pu=0x%04x)\n",
                        (unsigned long long)site->site_offset,
                        (unsigned)p1.hi1,
                        (unsigned)p1.hi2);
            }
        } else if (is_unpatched) {
            site->state = PATCH_NCL_PLL1_UNPATCHED;
            site->already_patched = false;
            if (verbose) {
                iprintf("Found patchable FV00 NIC_PLL1 site #%llu at 0x%08llx "
                        "(FV=0x%08llx, reg=x%u, movk=[0x%08llx, 0x%08llx], 1000 MHz -> 2000 MHz)\n",
                        (unsigned long long)rep->pll1_sites_found,
                        (unsigned long long)site->site_offset,
                        (unsigned long long)site->fv_offset,
                        (unsigned)site->base_reg,
                        (unsigned long long)site->movk_pd_offset,
                        (unsigned long long)site->movk_pu_offset);
            }
        } else {
            site->state = PATCH_NCL_PLL1_PATCHED;
            site->already_patched = true;
            rep->pll1_sites_already_patched++;
            if (verbose) {
                iprintf("Found FV00 NIC_PLL1 site #%llu at 0x%08llx "
                        "(FV=0x%08llx, reg=x%u, already 2000 MHz)\n",
                        (unsigned long long)rep->pll1_sites_found,
                        (unsigned long long)site->site_offset,
                        (unsigned long long)site->fv_offset,
                        (unsigned)site->base_reg);
            }
        }

        off += PLL1_PAIR_BYTES - 4u;
    }

    return true;
}

static bool scan_fv_pll1_sites(
    const uint8_t *slice_buf,
    size_t slice_size,
    size_t base_flash_offset,
    patch_ncl_report_t *rep,
    bool verbose
) {
    bool overflow = false;

    size_t start_flash = base_flash_offset;
    if (start_flash < PATCH_NCL_FV_SCAN_MIN_OFFSET) {
        start_flash = PATCH_NCL_FV_SCAN_MIN_OFFSET;
    }
    /* Round up to 64 KiB boundary without overflow. */
    size_t rem = start_flash % PATCH_NCL_FV_ALIGN;
    if (rem != 0u) {
        size_t add = PATCH_NCL_FV_ALIGN - rem;
        if (SIZE_MAX - start_flash < add) {
            return true;
        }
        start_flash += add;
    }

    size_t fv_flash = start_flash;
    while (fv_flash >= base_flash_offset &&
           slice_size >= FV_HDR_MIN_SIZE &&
           (fv_flash - base_flash_offset) <= slice_size - FV_HDR_MIN_SIZE) {
        size_t fv_rel = fv_flash - base_flash_offset;
        const uint8_t *fv = slice_buf + fv_rel;

        if (memcmp(fv + FV_HDR_SIG_OFF, "_FVH", 4u) != 0) {
            if (SIZE_MAX - fv_flash < PATCH_NCL_FV_ALIGN) {
                break;
            }
            fv_flash += PATCH_NCL_FV_ALIGN;
            continue;
        }

        uint64_t fv_len = read_le64(fv + FV_HDR_LENGTH_OFF);
        uint32_t fv_attr = read_le32(fv + FV_HDR_ATTR_OFF);
        uint16_t hdr_len = read_le16(fv + FV_HDR_HDRLEN_OFF);

        if (hdr_len < FV_HDR_MIN_SIZE || (hdr_len & 1u) != 0u ||
            fv_len < (uint64_t)hdr_len ||
            fv_len > (uint64_t)(slice_size - fv_rel) ||
            !verify_fv_header_checksum(fv, hdr_len)) {
            if (SIZE_MAX - fv_flash < PATCH_NCL_FV_ALIGN) {
                break;
            }
            fv_flash += PATCH_NCL_FV_ALIGN;
            continue;
        }

        uint8_t erase_byte = ((fv_attr & FV_ATTR_ERASE_POLARITY) != 0u) ? 0xFFu : 0x00u;
        size_t fv_end = fv_rel + (size_t)fv_len;
        size_t cur = fv_rel + (size_t)hdr_len;

        while (cur < fv_end) {
            size_t in_fv = cur - fv_rel;
            size_t aligned_in_fv = (in_fv + 7u) & ~(size_t)7u;
            if (aligned_in_fv < in_fv || aligned_in_fv > (size_t)fv_len) {
                break;
            }
            cur = fv_rel + aligned_in_fv;
            if (fv_end - cur < FFS_HDR_SIZE) {
                break;
            }

            const uint8_t *ffs = slice_buf + cur;
            if (is_all_byte(ffs, FFS_HDR_SIZE, erase_byte)) {
                break;
            }

            uint8_t ftype = ffs[18];
            uint8_t fattr = ffs[19];
            size_t fsize = (size_t)ffs[20] | ((size_t)ffs[21] << 8) | ((size_t)ffs[22] << 16);
            size_t fhdr_size = FFS_HDR_SIZE;

            if ((fattr & FFS_ATTRIB_LARGE_FILE) != 0u) {
                if (fv_end - cur < FFS_HDR2_SIZE) {
                    break;
                }
                uint64_t ext_size = read_le64(ffs + FFS_HDR_SIZE);
                if (ext_size < FFS_HDR2_SIZE || ext_size > (uint64_t)(fv_end - cur)) {
                    break;
                }
                fsize = (size_t)ext_size;
                fhdr_size = FFS_HDR2_SIZE;
            } else {
                if (fsize < FFS_HDR_SIZE || fsize > (fv_end - cur)) {
                    break;
                }
            }

            if (!verify_ffs_header_checksum(ffs, fhdr_size)) {
                break;
            }

            uint8_t fstate = (uint8_t)(ffs[23] ^ erase_byte);
            bool ffs_has_checksum = (fattr & FFS_ATTRIB_CHECKSUM) != 0u;
            bool ffs_valid =
                ((fstate & EFI_FILE_DELETED) == 0u) &&
                ((fstate & EFI_FILE_DATA_VALID) != 0u) &&
                (ffs_has_checksum || ffs[17] == FFS_FIXED_CHECKSUM);

            if (ftype != FFS_TYPE_FFS_PAD && ffs_valid) {
                size_t fdata_start = cur + fhdr_size;
                size_t fend = cur + fsize;

                if (ftype == FFS_TYPE_RAW) {
                    if (!scan_section_for_pll1(slice_buf, base_flash_offset,
                                               fv_rel, cur, ffs_has_checksum,
                                               fdata_start, fend, rep, verbose, &overflow)) {
                        return false;
                    }
                } else {
                    size_t scur = fdata_start;
                    while (scur < fend) {
                        size_t in_ffs = scur - fdata_start;
                        size_t aligned_in_ffs = (in_ffs + 3u) & ~(size_t)3u;
                        if (aligned_in_ffs < in_ffs || aligned_in_ffs > (fend - fdata_start)) {
                            break;
                        }
                        scur = fdata_start + aligned_in_ffs;
                        if (fend - scur < 4u) {
                            break;
                        }

                        const uint8_t *sh = slice_buf + scur;
                        size_t ssize = (size_t)sh[0] | ((size_t)sh[1] << 8) | ((size_t)sh[2] << 16);
                        uint8_t stype = sh[3];
                        size_t shdr_size = 4u;

                        if (ssize == 0xFFFFFFu) {
                            if (fend - scur < 8u) {
                                break;
                            }
                            ssize = (size_t)read_le32(sh + 4u);
                            shdr_size = 8u;
                        }
                        if (ssize < shdr_size || ssize > (fend - scur)) {
                            break;
                        }

                        /* Only inspect uncompressed executable / raw sections. */
                        if (stype == EFI_SECTION_PE32 ||
                            stype == EFI_SECTION_PIC ||
                            stype == EFI_SECTION_TE ||
                            stype == EFI_SECTION_RAW) {
                            if (!scan_section_for_pll1(slice_buf, base_flash_offset,
                                                       fv_rel, cur, ffs_has_checksum,
                                                       scur + shdr_size, scur + ssize,
                                                       rep, verbose, &overflow)) {
                                return false;
                            }
                        }

                        scur += ssize;
                    }
                }
            }

            cur += fsize;
        }

        size_t step = (size_t)fv_len;
        size_t step_rem = step % PATCH_NCL_FV_ALIGN;
        if (step_rem != 0u) {
            size_t pad = PATCH_NCL_FV_ALIGN - step_rem;
            if (SIZE_MAX - step < pad) {
                break;
            }
            step += pad;
        }
        if (step < PATCH_NCL_FV_ALIGN) {
            step = PATCH_NCL_FV_ALIGN;
        }
        if (SIZE_MAX - fv_flash < step) {
            break;
        }
        fv_flash += step;
    }

    return !overflow;
}

static bool apply_pll1_site_patch(
    uint8_t *slice_buf,
    size_t base_flash_offset,
    patch_ncl_pll1_site_info_t *site
) {
    size_t pd_rel = site->movk_pd_offset - base_flash_offset;
    size_t pu_rel = site->movk_pu_offset - base_flash_offset;

    if (read_le32(slice_buf + pd_rel) != PATCH_NCL_INSN_MOVK_PD_1G ||
        read_le32(slice_buf + pu_rel) != PATCH_NCL_INSN_MOVK_PU_1G) {
        return false;
    }

    write_le32(slice_buf + pd_rel, PATCH_NCL_INSN_MOVK_PD_2G);
    write_le32(slice_buf + pu_rel, PATCH_NCL_INSN_MOVK_PU_2G);
    site->state = PATCH_NCL_PLL1_PATCHED;
    return true;
}

typedef enum ncl_region_status {
    NCL_STATUS_PATCHABLE = 0,       /* >=1 populated slots, all supported UNPATCHED */
    NCL_STATUS_ALREADY_PATCHED = 1, /* >=1 populated slots, all supported PATCHED */
    NCL_STATUS_PARTIAL_PATCHED = 2, /* >=1 populated slots, mix of PATCHED & UNPATCHED */
    NCL_STATUS_NO_SUPPORTED_NCL = 3,/* all EMPTY, or all populated slots are UNSUPPORTED */
    NCL_STATUS_ERROR = 4,           /* INVALID slot, gap, mixed profiles, or mixed UNSUPPORTED + supported */
} ncl_region_status_t;

static ncl_region_status_t inspect_ncl_region_classified(
    const uint8_t *region_buf,
    size_t base_flash_offset,
    patch_ncl_report_t *rep,
    bool verbose
) {
    bool seen_empty = false;
    bool has_gap = false;
    bool has_invalid = false;
    size_t count_unpatched = 0u;
    size_t count_patched = 0u;
    size_t count_unsupported = 0u;
    patch_ncl_profile_t seen_profile = PATCH_NCL_PROFILE_NONE;

    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        size_t slot_rel = i * PATCH_NCL_SLOT_SIZE;
        size_t slot_off = base_flash_offset + slot_rel;
        patch_ncl_slot_info_t *info = &rep->slots[i];

        inspect_ncl_slot(region_buf + slot_rel, slot_off, i, info, verbose);

        if (info->state == PATCH_NCL_SLOT_EMPTY) {
            seen_empty = true;
            continue;
        }

        if (seen_empty) {
            has_gap = true;
            if (verbose) {
                yprintf("NCL slot #%llu at 0x%08llx is populated after an empty slot (non-contiguous layout)\n",
                        (unsigned long long)(i + 1u),
                        (unsigned long long)slot_off);
            }
        }

        rep->slots_found++;

        if (info->state == PATCH_NCL_SLOT_UNPATCHED || info->state == PATCH_NCL_SLOT_PATCHED) {
            if (seen_profile == PATCH_NCL_PROFILE_NONE) {
                seen_profile = info->profile;
            } else if (seen_profile != info->profile) {
                has_invalid = true;
                if (verbose) {
                    yprintf("NCL slot #%llu at 0x%08llx has mismatched board profile %s (previous slots: %s)\n",
                            (unsigned long long)(i + 1u),
                            (unsigned long long)slot_off,
                            profile_name(info->profile),
                            profile_name(seen_profile));
                }
            }
            if (info->state == PATCH_NCL_SLOT_UNPATCHED) {
                count_unpatched++;
            } else {
                count_patched++;
                rep->slots_already_patched++;
            }
        } else if (info->state == PATCH_NCL_SLOT_UNSUPPORTED) {
            count_unsupported++;
        } else {
            has_invalid = true;
        }
    }

    if (has_invalid || has_gap) {
        return NCL_STATUS_ERROR;
    }
    if (rep->slots_found == 0u) {
        return NCL_STATUS_NO_SUPPORTED_NCL;
    }
    if (count_unsupported > 0u) {
        if (count_unpatched > 0u || count_patched > 0u) {
            return NCL_STATUS_ERROR;
        }
        return NCL_STATUS_NO_SUPPORTED_NCL;
    }
    if (count_patched == rep->slots_found) {
        return NCL_STATUS_ALREADY_PATCHED;
    }
    if (count_unpatched == rep->slots_found) {
        return NCL_STATUS_PATCHABLE;
    }
    return NCL_STATUS_PARTIAL_PATCHED;
}

static bool validate_ncl_options(const patch_ncl_options_t *opts, bool verbose) {
    if (!opts) {
        return true;
    }
    if (opts->no_pll1 && opts->pll1_only) {
        if (verbose) {
            yprintf("Error: --no-pll1 and --pll1-only cannot be used together\n");
        }
        return false;
    }
    if (opts->no_pll1 && opts->patch_nic_pll1_2g) {
        if (verbose) {
            yprintf("Error: --no-pll1 and --nic-pll1-2g cannot be used together\n");
        }
        return false;
    }
    if (opts->pll1_only && opts->patch_nic_pll1_2g) {
        if (verbose) {
            yprintf("Error: --nic-pll1-2g and --pll1-only cannot be used together\n");
        }
        return false;
    }
    if (opts->pll1_only && opts->set_default_speed_25g) {
        if (verbose) {
            yprintf("Error: --pll1-only cannot be combined with --default-speed-25g\n");
        }
        return false;
    }
    return true;
}

int patch_ncl_patch_region(
    uint8_t *region_buf,
    size_t region_size,
    size_t base_flash_offset,
    const patch_ncl_options_t *opts,
    patch_ncl_report_t *report
) {
    patch_ncl_report_t local_report;
    patch_ncl_report_t *rep = report ? report : &local_report;
    memset(rep, 0, sizeof(*rep));

    if (!validate_ncl_options(opts, true)) {
        return 1;
    }

    bool dry_run = opts ? opts->dry_run : false;
    bool set_def_25g = opts ? opts->set_default_speed_25g : false;

    if (!region_buf || region_size < PATCH_NCL_REGION_SIZE ||
        region_size > SIZE_MAX - base_flash_offset) {
        yprintf("Invalid NCL region buffer (%llu bytes, need >= %u)\n",
                (unsigned long long)region_size,
                (unsigned)PATCH_NCL_REGION_SIZE);
        return 1;
    }

    ncl_region_status_t st = inspect_ncl_region_classified(region_buf, base_flash_offset, rep, true);

    if (st == NCL_STATUS_NO_SUPPORTED_NCL) {
        if (rep->slots_found == 0u) {
            yprintf("NCL slot #1 at 0x%08llx is empty (all 0xFF); slot 0 is required\n",
                    (unsigned long long)base_flash_offset);
            yprintf("No valid Hi1620 NCL slot found at 0x%08llx\n",
                    (unsigned long long)base_flash_offset);
        }
        return 1;
    }

    if (st == NCL_STATUS_ERROR) {
        return 1;
    }

    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        patch_ncl_slot_info_t *info = &rep->slots[i];
        if (info->state == PATCH_NCL_SLOT_UNPATCHED) {
            iprintf("Found %s %s NCL slot #%llu at 0x%08llx "
                    "(media=Fiber, speed_ability=0x%04x, default_speed=0x%02x)\n",
                    info->legacy_dac_an_on ? "upgradeable (legacy DAC AN-ON -> AN-OFF)" : "patchable",
                    profile_name(info->profile),
                    (unsigned long long)(i + 1u),
                    (unsigned long long)info->slot_offset,
                    (unsigned)info->speed_ability,
                    (unsigned)info->default_speed);
        } else if (info->state == PATCH_NCL_SLOT_PATCHED) {
            yprintf("NCL slot #%llu at 0x%08llx [%s] is already patched for 25G "
                    "(speed_ability=0x%04x, default_speed=0x%02x)\n",
                    (unsigned long long)(i + 1u),
                    (unsigned long long)info->slot_offset,
                    profile_name(info->profile),
                    (unsigned)info->speed_ability,
                    (unsigned)info->default_speed);
        }
    }

    if (st != NCL_STATUS_PATCHABLE) {
        return 1;
    }

    if (dry_run) {
        return 0;
    }

    /* Phase 2: all populated slots validated — apply patch atomically across all populated slots. */
    for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
        if (rep->slots[i].state != PATCH_NCL_SLOT_UNPATCHED) {
            continue;
        }
        size_t slot_rel = i * PATCH_NCL_SLOT_SIZE;
        apply_ncl_slot_patch(region_buf + slot_rel, rep->slots[i].profile, set_def_25g);
        rep->slots[i].speed_ability = PATCH_NCL_SPEED_ABIL_1G_10G_25G;
        if (set_def_25g) {
            rep->slots[i].default_speed = PATCH_NCL_SPEED_DEFAULT_25G;
        }
        rep->slots[i].state = PATCH_NCL_SLOT_PATCHED;
        rep->slots_patched++;
    }

    return 0;
}

bool patch_ncl_check_imp_chunks(
    const uint8_t ver_chunk[PATCH_NCL_IMP_VER_SIZE],
    const uint8_t stub_chunk[PATCH_NCL_IMP_CGE_STUB_SIZE],
    char *imp_version_out,
    size_t imp_version_cap
) {
    if (imp_version_out != NULL && imp_version_cap > 0u) {
        imp_version_out[0] = '\0';
    }
    if (ver_chunk == NULL || stub_chunk == NULL) {
        return false;
    }

    size_t ver_len = 0u;
    bool found_nul = false;
    bool printable = true;
    for (size_t i = 0u; i < PATCH_NCL_IMP_VER_SIZE; i++) {
        uint8_t c = ver_chunk[i];
        if (c == 0x00u) {
            found_nul = true;
            ver_len = i;
            break;
        }
        if (c < 0x20u || c > 0x7Eu) {
            printable = false;
            break;
        }
    }

    if (printable && found_nul && ver_len > 0u &&
        imp_version_out != NULL && imp_version_cap > 0u) {
        size_t copy_len = (ver_len < imp_version_cap - 1u) ? ver_len : (imp_version_cap - 1u);
        memcpy(imp_version_out, ver_chunk, copy_len);
        imp_version_out[copy_len] = '\0';
    }

    bool ver_matches = (memcmp(ver_chunk, PATCH_NCL_IMP_STUBBED_VER,
                               sizeof(PATCH_NCL_IMP_STUBBED_VER)) == 0);
    bool stub_matches = (memcmp(stub_chunk, k_imp_cge_stub_bytes,
                                sizeof(k_imp_cge_stub_bytes)) == 0);
    return ver_matches && stub_matches;
}

bool patch_ncl_check_imp_cge_stub(
    const uint8_t *slice_buf,
    size_t slice_size,
    size_t base_flash_offset,
    patch_ncl_report_t *report
) {
    if (report != NULL) {
        report->imp_checked = false;
        report->imp_cge_stubbed = false;
        report->imp_version[0] = '\0';
    }
    if (slice_buf == NULL || slice_size == 0u || slice_size > SIZE_MAX - base_flash_offset) {
        return false;
    }
    if (base_flash_offset > PATCH_NCL_IMP_REGION_OFFSET ||
        slice_size < (PATCH_NCL_IMP_REGION_END - base_flash_offset)) {
        return false;
    }

    const uint8_t *ver_ptr = slice_buf + (PATCH_NCL_IMP_VER_OFFSET - base_flash_offset);
    const uint8_t *stub_ptr = slice_buf + (PATCH_NCL_IMP_CGE_STUB_OFFSET - base_flash_offset);
    char ver_buf[PATCH_NCL_IMP_VER_SIZE];
    bool stubbed = patch_ncl_check_imp_chunks(ver_ptr, stub_ptr, ver_buf, sizeof(ver_buf));

    if (report != NULL) {
        report->imp_checked = true;
        report->imp_cge_stubbed = stubbed;
        memcpy(report->imp_version, ver_buf, sizeof(report->imp_version));
    }
    return stubbed;
}

void patch_ncl_warn_imp_cge_stub(const char *imp_version) {
    const char *ver = (imp_version != NULL && imp_version[0] != '\0')
                          ? imp_version
                          : PATCH_NCL_IMP_STUBBED_VER;
    yprintf("WARNING: 0x400000..0x450000 contains IMP %s with CGE (10G/25G) functions stubbed out!\n"
            "  NCL + FV00 patching alone will NOT bring up 10G/25G until IMP is replaced with\n"
            "  D920L11 IMP 10.02.11T51 (320 KiB at 0x400000), e.g.:\n"
            "    hisispi.efi write --offset 0x400000 -i imp_l11.bin --backup imp_orig.bin \\\n"
            "      --i-am-really-sure-this-can-brick-my-board\n",
            ver);
}

int patch_ncl_scan_and_patch_slice(
    uint8_t *slice_buf,
    size_t slice_size,
    size_t base_flash_offset,
    const patch_ncl_options_t *opts,
    patch_ncl_report_t *report
) {
    patch_ncl_report_t local_report;
    patch_ncl_report_t *rep = report ? report : &local_report;
    memset(rep, 0, sizeof(*rep));

    if (!validate_ncl_options(opts, true)) {
        return 1;
    }

    bool dry_run = opts ? opts->dry_run : false;
    bool set_def_25g = opts ? opts->set_default_speed_25g : false;
    bool no_pll1 = opts ? opts->no_pll1 : false;
    bool pll1_only = opts ? opts->pll1_only : false;

    if (!slice_buf || slice_size == 0u || slice_size > SIZE_MAX - base_flash_offset) {
        yprintf("Invalid BIOS image buffer\n");
        return 1;
    }

    bool want_ncl = !pll1_only;
    bool want_pll1 = !no_pll1;

    /* --no-pll1 / --ncl-only mode: validate & patch NCL region only. */
    if (want_ncl && !want_pll1) {
        if (base_flash_offset > PATCH_NCL_REGION_OFFSET ||
            slice_size < (PATCH_NCL_MIN_IMAGE_SIZE - base_flash_offset)) {
            yprintf("BIOS image too small for Hi1620 NCL region (%llu bytes at base 0x%08llx, need through 0x%08x)\n",
                    (unsigned long long)slice_size,
                    (unsigned long long)base_flash_offset,
                    (unsigned)PATCH_NCL_MIN_IMAGE_SIZE);
            return 1;
        }
        int rc = patch_ncl_patch_region(
            slice_buf + (PATCH_NCL_REGION_OFFSET - base_flash_offset),
            PATCH_NCL_REGION_SIZE,
            PATCH_NCL_REGION_OFFSET,
            opts,
            rep
        );
        if (patch_ncl_check_imp_cge_stub(slice_buf, slice_size, base_flash_offset, rep)) {
            patch_ncl_warn_imp_cge_stub(rep->imp_version);
        }
        return rc;
    }

    /* Check IMP firmware region (0x400000..0x450000) if present in slice (warning only). */
    bool imp_stubbed = patch_ncl_check_imp_cge_stub(slice_buf, slice_size, base_flash_offset, rep);

    /* Phase 1A: inspect NCL if requested (default mode / --nic-pll1-2g without --pll1-only). */
    size_t ncl_to_patch = 0u;
    if (!want_ncl) {
        rep->ncl_skipped = true;
    } else {
        if (base_flash_offset > PATCH_NCL_REGION_OFFSET ||
            slice_size < (PATCH_NCL_MIN_IMAGE_SIZE - base_flash_offset)) {
            yprintf("BIOS image too small for Hi1620 NCL region (%llu bytes at base 0x%08llx, need through 0x%08x)\n",
                    (unsigned long long)slice_size,
                    (unsigned long long)base_flash_offset,
                    (unsigned)PATCH_NCL_MIN_IMAGE_SIZE);
            return 1;
        }

        const uint8_t *ncl_ptr = slice_buf + (PATCH_NCL_REGION_OFFSET - base_flash_offset);
        ncl_region_status_t ncl_st = inspect_ncl_region_classified(ncl_ptr, PATCH_NCL_REGION_OFFSET, rep, true);

        if (ncl_st == NCL_STATUS_NO_SUPPORTED_NCL) {
            rep->ncl_skipped = true;
            yprintf("Warning: no supported Hi1620 Fiber NCL (D920L11 Port 0 / D920S10 Port 1) found at 0x%08x; "
                    "skipping NCL and proceeding with FV00 NIC_PLL1\n",
                    (unsigned)PATCH_NCL_REGION_OFFSET);
        } else if (ncl_st == NCL_STATUS_ERROR) {
            return 1;
        } else if (ncl_st == NCL_STATUS_PARTIAL_PATCHED) {
            yprintf("Error: NCL slots are partially patched (inconsistent state across slots)\n");
            return 1;
        } else if (ncl_st == NCL_STATUS_PATCHABLE) {
            ncl_to_patch = rep->slots_found;
            for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
                const patch_ncl_slot_info_t *info = &rep->slots[i];
                if (info->state == PATCH_NCL_SLOT_UNPATCHED) {
                    iprintf("Found %s %s NCL slot #%llu at 0x%08llx "
                            "(media=Fiber, speed_ability=0x%04x, default_speed=0x%02x)\n",
                            info->legacy_dac_an_on ? "upgradeable (legacy DAC AN-ON -> AN-OFF)" : "patchable",
                            profile_name(info->profile),
                            (unsigned long long)(i + 1u),
                            (unsigned long long)info->slot_offset,
                            (unsigned)info->speed_ability,
                            (unsigned)info->default_speed);
                }
            }
        } else {
            /* NCL_STATUS_ALREADY_PATCHED: allow FV00 NIC_PLL1 to still be patched if unpatched. */
            iprintf("NCL slots (%llu/%llu) are already patched for 25G\n",
                    (unsigned long long)rep->slots_already_patched,
                    (unsigned long long)rep->slots_found);
        }
    }

    /* Phase 1B: scan and validate FV00 NIC_PLL1 sites atomically before mutating anything. */
    if (!scan_fv_pll1_sites(slice_buf, slice_size, base_flash_offset, rep, true)) {
        if (imp_stubbed) {
            patch_ncl_warn_imp_cge_stub(rep->imp_version);
        }
        return 1;
    }

    if (imp_stubbed) {
        patch_ncl_warn_imp_cge_stub(rep->imp_version);
    }

    if (rep->pll1_sites_invalid > 0u) {
        yprintf("FV00 NIC_PLL1 validation failed (%llu invalid/corrupt site(s)); image not modified\n",
                (unsigned long long)rep->pll1_sites_invalid);
        return 1;
    }

    if (rep->pll1_sites_found == 0u) {
        yprintf("No valid FV00 NIC_PLL1 sequence found at flash offsets >= 0x%08x\n",
                (unsigned)PATCH_NCL_FV_SCAN_MIN_OFFSET);
        return 1;
    }

    size_t pll1_to_patch = rep->pll1_sites_found - rep->pll1_sites_already_patched;

    if (ncl_to_patch == 0u && pll1_to_patch == 0u) {
        if (rep->ncl_skipped) {
            yprintf("All %llu FV00 NIC_PLL1 site(s) are already at 2000 MHz; nothing to patch\n",
                    (unsigned long long)rep->pll1_sites_found);
        } else {
            yprintf("All %llu NCL slot(s) and %llu FV00 NIC_PLL1 site(s) are already patched; nothing to patch\n",
                    (unsigned long long)rep->slots_found,
                    (unsigned long long)rep->pll1_sites_found);
        }
        return 1;
    }

    if (dry_run) {
        return 0;
    }

    /* Phase 2: all targets validated — apply NCL and/or FV00 NIC_PLL1 patches in place. */
    if (ncl_to_patch > 0u) {
        uint8_t *ncl_ptr = slice_buf + (PATCH_NCL_REGION_OFFSET - base_flash_offset);
        for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
            if (rep->slots[i].state != PATCH_NCL_SLOT_UNPATCHED) {
                continue;
            }
            apply_ncl_slot_patch(ncl_ptr + i * PATCH_NCL_SLOT_SIZE, rep->slots[i].profile, set_def_25g);
            rep->slots[i].speed_ability = PATCH_NCL_SPEED_ABIL_1G_10G_25G;
            if (set_def_25g) {
                rep->slots[i].default_speed = PATCH_NCL_SPEED_DEFAULT_25G;
            }
            rep->slots[i].state = PATCH_NCL_SLOT_PATCHED;
            rep->slots_patched++;
        }
    }

    for (size_t i = 0; i < rep->pll1_sites_found; i++) {
        if (rep->pll1_sites[i].state != PATCH_NCL_PLL1_UNPATCHED) {
            continue;
        }
        if (!apply_pll1_site_patch(slice_buf, base_flash_offset, &rep->pll1_sites[i])) {
            yprintf("Internal error: FV00 NIC_PLL1 site at 0x%08llx changed unexpectedly\n",
                    (unsigned long long)rep->pll1_sites[i].site_offset);
            return 1;
        }
        rep->pll1_sites_patched++;
    }

    return 0;
}

int patch_ncl_scan_and_patch(
    uint8_t *buf,
    size_t img_size,
    const patch_ncl_options_t *opts,
    patch_ncl_report_t *report
) {
    return patch_ncl_scan_and_patch_slice(buf, img_size, 0u, opts, report);
}

int patch_ncl_verify_region(
    const uint8_t *region_buf,
    size_t region_size,
    size_t base_flash_offset,
    patch_ncl_report_t *report
) {
    patch_ncl_report_t local_report;
    patch_ncl_report_t *rep = report ? report : &local_report;
    memset(rep, 0, sizeof(*rep));

    if (!region_buf || region_size < PATCH_NCL_REGION_SIZE ||
        region_size > SIZE_MAX - base_flash_offset) {
        return -1;
    }

    ncl_region_status_t st = inspect_ncl_region_classified(region_buf, base_flash_offset, rep, false);
    if (st == NCL_STATUS_ALREADY_PATCHED) {
        return 0;
    }
    if (st == NCL_STATUS_PATCHABLE || st == NCL_STATUS_PARTIAL_PATCHED) {
        return 1;
    }
    return -1;
}

static bool ncl_slots_have_default_25g(const patch_ncl_report_t *rep) {
    for (size_t i = 0u; i < PATCH_NCL_SLOT_COUNT; i++) {
        if (rep->slots[i].state == PATCH_NCL_SLOT_PATCHED &&
            rep->slots[i].default_speed != PATCH_NCL_SPEED_DEFAULT_25G) {
            return false;
        }
    }
    return true;
}

int patch_ncl_verify_slice(
    const uint8_t *slice_buf,
    size_t slice_size,
    size_t base_flash_offset,
    const patch_ncl_options_t *opts,
    patch_ncl_report_t *report
) {
    patch_ncl_report_t local_report;
    patch_ncl_report_t *rep = report ? report : &local_report;
    memset(rep, 0, sizeof(*rep));

    if (!validate_ncl_options(opts, false)) {
        return -1;
    }

    bool set_def_25g = opts ? opts->set_default_speed_25g : false;
    bool no_pll1 = opts ? opts->no_pll1 : false;
    bool pll1_only = opts ? opts->pll1_only : false;

    if (!slice_buf || slice_size == 0u || slice_size > SIZE_MAX - base_flash_offset) {
        return -1;
    }

    bool want_ncl = !pll1_only;
    bool want_pll1 = !no_pll1;

    if (want_ncl && !want_pll1) {
        if (base_flash_offset > PATCH_NCL_REGION_OFFSET ||
            slice_size < (PATCH_NCL_MIN_IMAGE_SIZE - base_flash_offset)) {
            return -1;
        }
        int rc = patch_ncl_verify_region(
            slice_buf + (PATCH_NCL_REGION_OFFSET - base_flash_offset),
            PATCH_NCL_REGION_SIZE,
            PATCH_NCL_REGION_OFFSET,
            rep
        );
        (void)patch_ncl_check_imp_cge_stub(slice_buf, slice_size, base_flash_offset, rep);
        if (rc == 0 && set_def_25g && !ncl_slots_have_default_25g(rep)) {
            return 1;
        }
        return rc;
    }

    (void)patch_ncl_check_imp_cge_stub(slice_buf, slice_size, base_flash_offset, rep);

    bool ncl_all_patched = true;
    if (!want_ncl) {
        rep->ncl_skipped = true;
    } else {
        if (base_flash_offset > PATCH_NCL_REGION_OFFSET ||
            slice_size < (PATCH_NCL_MIN_IMAGE_SIZE - base_flash_offset)) {
            return -1;
        }
        const uint8_t *ncl_ptr = slice_buf + (PATCH_NCL_REGION_OFFSET - base_flash_offset);
        ncl_region_status_t ncl_st = inspect_ncl_region_classified(ncl_ptr, PATCH_NCL_REGION_OFFSET, rep, false);
        if (ncl_st == NCL_STATUS_NO_SUPPORTED_NCL) {
            rep->ncl_skipped = true;
        } else if (ncl_st == NCL_STATUS_ERROR) {
            return -1;
        } else if (ncl_st == NCL_STATUS_ALREADY_PATCHED) {
            ncl_all_patched = !set_def_25g || ncl_slots_have_default_25g(rep);
        } else {
            ncl_all_patched = false;
        }
    }

    if (!scan_fv_pll1_sites(slice_buf, slice_size, base_flash_offset, rep, false)) {
        return -1;
    }
    if (rep->pll1_sites_invalid > 0u || rep->pll1_sites_found == 0u) {
        return -1;
    }

    bool pll1_all_patched = (rep->pll1_sites_already_patched == rep->pll1_sites_found);
    if (rep->ncl_skipped) {
        return pll1_all_patched ? 0 : 1;
    }
    return (ncl_all_patched && pll1_all_patched) ? 0 : 1;
}

int patch_ncl_verify_image_opts(
    const uint8_t *buf,
    size_t img_size,
    const patch_ncl_options_t *opts,
    patch_ncl_report_t *report
) {
    return patch_ncl_verify_slice(buf, img_size, 0u, opts, report);
}

int patch_ncl_verify_image(
    const uint8_t *buf,
    size_t img_size,
    patch_ncl_report_t *report
) {
    return patch_ncl_verify_image_opts(buf, img_size, NULL, report);
}

#if !defined(IN_UEFI) && !defined(PATCH_NCL_LIB)
static bool read_all(int fd, uint8_t *buf, size_t size) {
    size_t done = 0;
    while (done < size) {
        size_t chunk = size - done;
        if (chunk > IO_CHUNK_MAX) {
            chunk = IO_CHUNK_MAX;
        }
        ssize_t n = read(fd, buf + done, chunk);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("read input file");
            return false;
        }
        if (n == 0) {
            fprintf(stderr, "Unexpected EOF reading input file (%llu/%llu bytes)\n",
                    (unsigned long long)done, (unsigned long long)size);
            return false;
        }
        done += (size_t)n;
    }
    return true;
}

static bool write_all(int fd, const uint8_t *buf, size_t size) {
    size_t done = 0;
    while (done < size) {
        size_t chunk = size - done;
        if (chunk > IO_CHUNK_MAX) {
            chunk = IO_CHUNK_MAX;
        }
        ssize_t n = write(fd, buf + done, chunk);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("write output file");
            return false;
        }
        if (n == 0) {
            fprintf(stderr, "Zero-byte write to output file (%llu/%llu bytes)\n",
                    (unsigned long long)done, (unsigned long long)size);
            return false;
        }
        done += (size_t)n;
    }
    if (fsync(fd) != 0) {
        perror("fsync output file");
        return false;
    }
    return true;
}

enum {
    OPT_HELP = 1,
    OPT_IN,
    OPT_OUT,
    OPT_DRY_RUN,
    OPT_VERIFY,
    OPT_YES,
    OPT_DEFAULT_SPEED_25G,
    OPT_NO_PLL1,
    OPT_NIC_PLL1_2G,
    OPT_PLL1_ONLY,
};

static const cli_option_t patch_ncl_opts[] = {
    { "help",              'h',  CLI_ARG_NONE,     OPT_HELP },
    { "in",                'i',  CLI_ARG_REQUIRED, OPT_IN },
    { "out",               'o',  CLI_ARG_REQUIRED, OPT_OUT },
    { "dry-run",           'n',  CLI_ARG_NONE,     OPT_DRY_RUN },
    { "verify",            '\0', CLI_ARG_NONE,     OPT_VERIFY },
    { "yes",               'y',  CLI_ARG_NONE,     OPT_YES },
    { "default-speed-25g", '\0', CLI_ARG_NONE,     OPT_DEFAULT_SPEED_25G },
    { "set-default-25g",   '\0', CLI_ARG_NONE,     OPT_DEFAULT_SPEED_25G },
    { "no-pll1",           '\0', CLI_ARG_NONE,     OPT_NO_PLL1 },
    { "ncl-only",          '\0', CLI_ARG_NONE,     OPT_NO_PLL1 },
    { "nic-pll1-2g",       '\0', CLI_ARG_NONE,     OPT_NIC_PLL1_2G },
    { "pll1-only",         '\0', CLI_ARG_NONE,     OPT_PLL1_ONLY },
};

static void print_usage(FILE *out, const char *prog) {
    fprintf(out,
            "Usage:\n"
            "  %s [-y|--yes] [--default-speed-25g] [--no-pll1|--pll1-only] <input_file> <output_file>\n"
            "  %s [-y|--yes] [--default-speed-25g] [--no-pll1|--pll1-only] -i <input_file> -o <output_file>\n"
            "  %s -n|--dry-run [--default-speed-25g] [--no-pll1|--pll1-only] [-i] <input_file> [output_file]\n"
            "  %s --verify [--default-speed-25g] [--no-pll1|--pll1-only] [-i] <input_file>\n"
            "  %s -h|--help\n"
            "\n"
            "Default behavior:\n"
            "  Patches BOTH supported Hi1620 Fiber NCL (D920L11 Port 0/MAC 0 or D920S10/TK630/Hi1620s_PC\n"
            "  Port 1/MAC 2; skips NCL with warning on Copper-only boards) AND FV00 NIC_PLL1 to 2000 MHz.\n"
            "\n"
            "Options:\n"
            "  -h, --help               Show this help message and exit\n"
            "  -i, --in <file>          Input SPI BIOS image (alias for positional <input_file>)\n"
            "  -o, --out <file>         Output SPI BIOS image (alias for positional <output_file>)\n"
            "  -n, --dry-run            Validate image without creating or modifying files\n"
            "      --verify             Verify target patch state (exit 0=patched, 1=unpatched, 2=error)\n"
            "      --default-speed-25g  Also update (or verify) target Fiber port default_speed to 25G (0x02)\n"
            "                           (default leaves stock speed; incompatible with --pll1-only)\n"
            "      --no-pll1            Skip FV00 NIC_PLL1; operate on NCL region only (alias: --ncl-only)\n"
            "      --nic-pll1-2g        Explicit/backward-compatible alias for default NCL + FV00 NIC_PLL1 mode\n"
            "      --pll1-only          Skip NCL completely and patch/verify FV00 NIC_PLL1 (2000 MHz) only\n"
            "  -y, --yes                Skip the 3-second warning delay\n",
            prog, prog, prog, prog, prog);
}

static bool argv_has_verify(int argc, char **argv) {
    if (argv == NULL) {
        return false;
    }
    for (int i = 1; i < argc; i++) {
        if (argv[i] == NULL) {
            continue;
        }
        if (strcmp(argv[i], "--") == 0) {
            break;
        }
        if (strcmp(argv[i], "--verify") == 0 ||
            strncmp(argv[i], "--verify=", 9u) == 0) {
            return true;
        }
    }
    return false;
}

static const char *slot_state_name(patch_ncl_slot_state_t st) {
    switch (st) {
    case PATCH_NCL_SLOT_EMPTY:
        return "EMPTY";
    case PATCH_NCL_SLOT_UNPATCHED:
        return "NOT PATCHED";
    case PATCH_NCL_SLOT_PATCHED:
        return "PATCHED";
    case PATCH_NCL_SLOT_UNSUPPORTED:
        return "UNSUPPORTED";
    case PATCH_NCL_SLOT_INVALID:
        return "INVALID";
    default:
        return "UNKNOWN";
    }
}

static const char *pll1_state_name(patch_ncl_pll1_state_t st) {
    switch (st) {
    case PATCH_NCL_PLL1_UNPATCHED:
        return "NOT PATCHED (1000 MHz)";
    case PATCH_NCL_PLL1_PATCHED:
        return "PATCHED (2000 MHz)";
    case PATCH_NCL_PLL1_INVALID:
        return "INVALID";
    default:
        return "UNKNOWN";
    }
}

int main(int argc, char **argv) {
    int ret = 1;
    int fdr = -1, fdw = -1;
    bool output_created = false;
    uint8_t *buf = NULL;
    struct stat st;

    const char *prog = (argc > 0 && argv && argv[0]) ? argv[0] : "patch_ncl";
    int parse_err_rc = argv_has_verify(argc, argv) ? 2 : 1;
    bool show_help = false;
    bool dry_run = false;
    bool verify = false;
    bool skip_sleep = false;
    bool set_def_25g = false;
    bool no_pll1 = false;
    bool patch_pll1 = false;
    bool pll1_only = false;
    const char *opt_in = NULL;
    const char *opt_out = NULL;
    const char *pos_args[2] = { NULL, NULL };
    size_t pos_count = 0;

    cli_parser_t parser;
    cli_parser_init(&parser, argc, argv, patch_ncl_opts,
                    sizeof(patch_ncl_opts) / sizeof(patch_ncl_opts[0]));

    for (;;) {
        const char *opt_arg = NULL;
        int opt = cli_parser_next(&parser, &opt_arg);
        if (opt == CLI_RESULT_END) {
            break;
        }
        switch (opt) {
        case OPT_HELP:
            show_help = true;
            break;
        case OPT_IN:
            if (opt_in != NULL) {
                fprintf(stderr, "Error: -i/--in specified multiple times\n");
                print_usage(stderr, prog);
                return parse_err_rc;
            }
            opt_in = opt_arg;
            break;
        case OPT_OUT:
            if (opt_out != NULL) {
                fprintf(stderr, "Error: -o/--out specified multiple times\n");
                print_usage(stderr, prog);
                return parse_err_rc;
            }
            opt_out = opt_arg;
            break;
        case OPT_DRY_RUN:
            dry_run = true;
            break;
        case OPT_VERIFY:
            verify = true;
            break;
        case OPT_YES:
            skip_sleep = true;
            break;
        case OPT_DEFAULT_SPEED_25G:
            set_def_25g = true;
            break;
        case OPT_NO_PLL1:
            no_pll1 = true;
            break;
        case OPT_NIC_PLL1_2G:
            patch_pll1 = true;
            break;
        case OPT_PLL1_ONLY:
            pll1_only = true;
            break;
        case CLI_RESULT_POSITIONAL:
            if (pos_count >= 2u) {
                fprintf(stderr, "Unexpected positional argument: %s\n", opt_arg);
                print_usage(stderr, prog);
                return parse_err_rc;
            }
            pos_args[pos_count++] = opt_arg;
            break;
        case CLI_RESULT_UNKNOWN:
            fprintf(stderr, "Unknown option: %s\n", parser.err_opt ? parser.err_opt : "");
            print_usage(stderr, prog);
            return parse_err_rc;
        case CLI_RESULT_MISSING_ARG:
            fprintf(stderr, "Missing argument for option: %s\n", parser.err_opt ? parser.err_opt : "");
            print_usage(stderr, prog);
            return parse_err_rc;
        case CLI_RESULT_UNEXPECTED_ARG:
            fprintf(stderr, "Unexpected argument for option: %s\n", parser.err_opt ? parser.err_opt : "");
            print_usage(stderr, prog);
            return parse_err_rc;
        default:
            print_usage(stderr, prog);
            return parse_err_rc;
        }
    }

    printf("Hi1620 BIOS 25G NCL / FV00 NIC_PLL1 (2000 MHz) patcher\n");

    if (show_help) {
        print_usage(stdout, prog);
        return 0;
    }

    if (dry_run && verify) {
        fprintf(stderr, "Error: --dry-run and --verify cannot be used together\n");
        print_usage(stderr, prog);
        return 2;
    }

    if (no_pll1 && pll1_only) {
        fprintf(stderr, "Error: --no-pll1 and --pll1-only cannot be used together\n");
        print_usage(stderr, prog);
        return verify ? 2 : 1;
    }

    if (no_pll1 && patch_pll1) {
        fprintf(stderr, "Error: --no-pll1 and --nic-pll1-2g cannot be used together\n");
        print_usage(stderr, prog);
        return verify ? 2 : 1;
    }

    if (pll1_only && patch_pll1) {
        fprintf(stderr, "Error: --nic-pll1-2g and --pll1-only cannot be used together\n");
        print_usage(stderr, prog);
        return verify ? 2 : 1;
    }

    if (pll1_only && set_def_25g) {
        fprintf(stderr, "Error: --pll1-only cannot be combined with --default-speed-25g / --set-default-25g\n");
        print_usage(stderr, prog);
        return verify ? 2 : 1;
    }

    /* Resolve input/output paths from -i/-o and/or positional arguments without ambiguity. */
    const char *input_path = opt_in;
    const char *output_path = opt_out;
    size_t pos_idx = 0;

    if (input_path == NULL && pos_idx < pos_count) {
        input_path = pos_args[pos_idx++];
    }
    if (output_path == NULL && pos_idx < pos_count) {
        output_path = pos_args[pos_idx++];
    }
    if (pos_idx < pos_count) {
        fprintf(stderr, "Error: unexpected positional argument '%s'\n", pos_args[pos_idx]);
        print_usage(stderr, prog);
        return verify ? 2 : 1;
    }

    if (verify) {
        ret = 2;
        if (input_path == NULL || output_path != NULL) {
            fprintf(stderr, "Error: --verify requires exactly one <input_file>\n");
            print_usage(stderr, prog);
            return 2;
        }
    } else if (dry_run) {
        if (input_path == NULL) {
            fprintf(stderr, "Error: --dry-run requires <input_file>\n");
            print_usage(stderr, prog);
            return 1;
        }
    } else {
        if (input_path == NULL || output_path == NULL) {
            print_usage(stderr, prog);
            return 1;
        }
    }

    if (!dry_run && !verify) {
        /* Pre-flight check before warning sleep; O_CREAT | O_EXCL enforces this atomically. */
        if (lstat(output_path, &st) == 0) {
            fprintf(stderr, "Output file %s already exists\n", output_path);
            goto end;
        } else if (errno != ENOENT) {
            perror("check output file");
            goto end;
        }
    }

    fdr = open(input_path, O_RDONLY);
    if (fdr < 0) {
        perror("open input file");
        goto end;
    }

    if (fstat(fdr, &st) != 0) {
        perror("fstat input file");
        goto end;
    }
    if (!S_ISREG(st.st_mode)) {
        fprintf(stderr, "Input file %s is not a regular file\n", input_path);
        goto end;
    }
    if (st.st_size <= 0) {
        fprintf(stderr, "Input file %s is empty\n", input_path);
        goto end;
    }
    if ((uintmax_t)st.st_size > (uintmax_t)MAX_BIOS_IMAGE_SIZE) {
        fprintf(stderr, "Input file %s is too large (%llu bytes, max %u)\n",
                input_path, (unsigned long long)st.st_size, MAX_BIOS_IMAGE_SIZE);
        goto end;
    }

    if (!dry_run && !verify) {
        int count = skip_sleep ? 1 : 3;
        for (int i = 0; i < count; i++) {
            fprintf(stderr, "\033[31mThis patch is ABSOLUTELY NO WARRANTY\033[0m\n");
            fprintf(stderr, "\033[31mUSE AT YOUR OWN RISK\033[0m\n");
            if (!skip_sleep) {
                sleep(1);
            }
        }
    }

    size_t img_size = (size_t)st.st_size;
    buf = malloc(img_size);
    if (!buf) {
        perror("malloc");
        goto end;
    }

    if (!read_all(fdr, buf, img_size)) {
        goto end;
    }

    patch_ncl_options_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.dry_run = dry_run;
    opts.set_default_speed_25g = set_def_25g;
    opts.no_pll1 = no_pll1;
    opts.patch_nic_pll1_2g = patch_pll1;
    opts.pll1_only = pll1_only;

    bool want_pll1 = !no_pll1;
    patch_ncl_report_t report;

    if (verify) {
        int vrc = patch_ncl_verify_image_opts(buf, img_size, &opts, &report);

        if (pll1_only) {
            printf("NCL region: skipped (--pll1-only)\n");
        } else {
            for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
                const patch_ncl_slot_info_t *info = &report.slots[i];
                if (info->slot_offset == 0u && i == 0u && img_size < PATCH_NCL_MIN_IMAGE_SIZE) {
                    break;
                }
                if (info->state == PATCH_NCL_SLOT_EMPTY) {
                    printf("NCL slot #%llu at 0x%08llx: EMPTY (all 0xFF)\n",
                           (unsigned long long)(i + 1u),
                           (unsigned long long)info->slot_offset);
                } else if (info->state == PATCH_NCL_SLOT_INVALID) {
                    printf("NCL slot #%llu at 0x%08llx: INVALID\n",
                           (unsigned long long)(i + 1u),
                           (unsigned long long)info->slot_offset);
                } else if (info->profile != PATCH_NCL_PROFILE_NONE) {
                    printf("NCL slot #%llu at 0x%08llx [%s]: %s%s "
                           "(media=0x%02x %s, phy=0x%02x, speed_ability=0x%04x, default_speed=0x%02x)\n",
                           (unsigned long long)(i + 1u),
                           (unsigned long long)info->slot_offset,
                           profile_name(info->profile),
                           slot_state_name(info->state),
                           info->legacy_dac_an_on ? " (legacy DAC AN-ON)" : "",
                           (unsigned)info->media_type,
                           media_type_name(info->media_type),
                           (unsigned)info->phy_addr,
                           (unsigned)info->speed_ability,
                           (unsigned)info->default_speed);
                } else {
                    printf("NCL slot #%llu at 0x%08llx: %s "
                           "(media=0x%02x %s, phy=0x%02x, speed_ability=0x%04x, default_speed=0x%02x)\n",
                           (unsigned long long)(i + 1u),
                           (unsigned long long)info->slot_offset,
                           slot_state_name(info->state),
                           (unsigned)info->media_type,
                           media_type_name(info->media_type),
                           (unsigned)info->phy_addr,
                           (unsigned)info->speed_ability,
                           (unsigned)info->default_speed);
                }
            }
            if (report.ncl_skipped && want_pll1) {
                yprintf("Warning: no supported Hi1620 Fiber NCL found; skipped NCL verification\n");
            }
        }

        if (want_pll1) {
            for (size_t i = 0; i < report.pll1_sites_found; i++) {
                const patch_ncl_pll1_site_info_t *s = &report.pll1_sites[i];
                printf("FV00 NIC_PLL1 site #%llu at 0x%08llx (FV=0x%08llx, reg=x%u, movk=[0x%08llx, 0x%08llx]): %s\n",
                       (unsigned long long)(i + 1u),
                       (unsigned long long)s->site_offset,
                       (unsigned long long)s->fv_offset,
                       (unsigned)s->base_reg,
                       (unsigned long long)s->movk_pd_offset,
                       (unsigned long long)s->movk_pu_offset,
                       pll1_state_name(s->state));
            }
        }

        if (report.imp_cge_stubbed) {
            patch_ncl_warn_imp_cge_stub(report.imp_version);
        }

        if (vrc == 0) {
            if (!want_pll1) {
                gprintf("Verified: all %llu NCL slot(s) are patched for 25G\n",
                        (unsigned long long)report.slots_found);
            } else if (report.ncl_skipped) {
                gprintf("Verified: all %llu FV00 NIC_PLL1 site(s) are at 2000 MHz\n",
                        (unsigned long long)report.pll1_sites_found);
            } else {
                gprintf("Verified: all %llu NCL slot(s) patched for 25G and all %llu FV00 NIC_PLL1 site(s) at 2000 MHz\n",
                        (unsigned long long)report.slots_found,
                        (unsigned long long)report.pll1_sites_found);
            }
            ret = 0;
        } else if (vrc == 1) {
            if (!want_pll1) {
                yprintf("Not fully patched: %llu/%llu NCL slot(s) patched\n",
                        (unsigned long long)report.slots_already_patched,
                        (unsigned long long)report.slots_found);
            } else if (report.ncl_skipped) {
                yprintf("Not fully patched: %llu/%llu FV00 NIC_PLL1 site(s) at 2000 MHz\n",
                        (unsigned long long)report.pll1_sites_already_patched,
                        (unsigned long long)report.pll1_sites_found);
            } else {
                yprintf("Not fully patched: %llu/%llu NCL slot(s) patched, %llu/%llu FV00 NIC_PLL1 site(s) at 2000 MHz\n",
                        (unsigned long long)report.slots_already_patched,
                        (unsigned long long)report.slots_found,
                        (unsigned long long)report.pll1_sites_already_patched,
                        (unsigned long long)report.pll1_sites_found);
            }
            ret = 1;
        } else {
            if (pll1_only) {
                fprintf(stderr, "Verification error: no valid FV00 NIC_PLL1 or corrupt image in %s\n",
                        input_path);
            } else if (want_pll1) {
                fprintf(stderr, "Verification error: invalid NCL/FV00 NIC_PLL1 or corrupt image in %s\n",
                        input_path);
            } else {
                fprintf(stderr, "Verification error: no valid Hi1620 Fiber NCL or corrupt image in %s\n",
                        input_path);
            }
            ret = 2;
        }
        goto end;
    }

    if (patch_ncl_scan_and_patch(buf, img_size, &opts, &report) != 0) {
        if (dry_run) {
            fprintf(stderr, "Dry-run validation failed\n");
        } else {
            fprintf(stderr, "Patch failed, file not changed\n");
        }
        goto end;
    }

    if (dry_run) {
        if (!want_pll1) {
            gprintf("Dry-run successful (%llu NCL slot(s) validated, default_speed=%s, no files modified)\n",
                    (unsigned long long)report.slots_found,
                    set_def_25g ? "25G (0x02)" : "unchanged");
        } else if (report.ncl_skipped) {
            gprintf("Dry-run successful (NCL skipped, %llu/%llu FV00 NIC_PLL1 site(s) to patch to 2000 MHz, no files modified)\n",
                    (unsigned long long)(report.pll1_sites_found - report.pll1_sites_already_patched),
                    (unsigned long long)report.pll1_sites_found);
        } else {
            gprintf("Dry-run successful (%llu NCL slot(s) validated, %llu/%llu FV00 NIC_PLL1 site(s) to patch to 2000 MHz, default_speed=%s, no files modified)\n",
                    (unsigned long long)report.slots_found,
                    (unsigned long long)(report.pll1_sites_found - report.pll1_sites_already_patched),
                    (unsigned long long)report.pll1_sites_found,
                    set_def_25g ? "25G (0x02)" : "unchanged");
        }
        ret = 0;
        goto end;
    }

    fdw = open(output_path, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fdw < 0) {
        perror("create output file");
        goto end;
    }
    output_created = true;

    if (!write_all(fdw, buf, img_size)) {
        goto end;
    }

    if (close(fdw) != 0) {
        fdw = -1;
        perror("close output file");
        goto end;
    }
    fdw = -1;

    if (!want_pll1) {
        gprintf("Patch successful (%llu NCL slot(s) patched, default_speed=%s), output file %s created\n",
                (unsigned long long)report.slots_patched,
                set_def_25g ? "25G (0x02)" : "unchanged",
                output_path);
    } else if (report.ncl_skipped) {
        gprintf("Patch successful (NCL skipped, %llu FV00 NIC_PLL1 site(s) patched to 2000 MHz), output file %s created\n",
                (unsigned long long)report.pll1_sites_patched,
                output_path);
    } else {
        gprintf("Patch successful (%llu NCL slot(s) patched, %llu FV00 NIC_PLL1 site(s) patched to 2000 MHz, default_speed=%s), output file %s created\n",
                (unsigned long long)report.slots_patched,
                (unsigned long long)report.pll1_sites_patched,
                set_def_25g ? "25G (0x02)" : "unchanged",
                output_path);
    }

    ret = 0;
end:
    if (buf) {
        free(buf);
    }
    if (fdr >= 0) {
        close(fdr);
    }
    if (fdw >= 0) {
        close(fdw);
    }
    if (ret != 0 && output_created && output_path) {
        unlink(output_path);
    }

    return ret;
}
#endif
