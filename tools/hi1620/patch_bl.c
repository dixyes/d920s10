#if !defined(IN_UEFI) && !defined(PATCH_BL_LIB)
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
#include "hi1620/patch_el3.h"

#define yprintf(...) do { fprintf(stderr, "\033[1;33m"); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\033[0m"); } while (0)
#define gprintf(...) do { fprintf(stdout, "\033[1;32m"); fprintf(stdout, __VA_ARGS__); fprintf(stdout, "\033[0m"); } while (0)
#define iprintf(...) printf(__VA_ARGS__)
#elif defined(IN_UEFI)
#include "uefi/uefi_env.h"
#include "common/log.h"
#include "hi1620/patch_el3.h"
#include <stdbool.h>

#define yprintf(...) log_warn(__VA_ARGS__)
#define gprintf(...) log_ok(__VA_ARGS__)
#define iprintf(...) log_info(__VA_ARGS__)
#else /* PATCH_BL_LIB */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "common/log.h"
#include "hi1620/patch_el3.h"

#define yprintf(...) log_warn(__VA_ARGS__)
#define gprintf(...) log_ok(__VA_ARGS__)
#define iprintf(...) log_info(__VA_ARGS__)
#endif

#define FIP_MAGIC 0x12345678AA640001ULL
#define FIP_HEADER_SIZE 16u
#define FIP_ENTRY_SIZE 40u
#define FIP_MAX_ENTRIES 64u
#define MAX_INIT_SITES 32u

#if !defined(IN_UEFI) && !defined(PATCH_BL_LIB)
#define MAX_BIOS_IMAGE_SIZE (256u * 1024u * 1024u)
#define IO_CHUNK_MAX 0x7ffff000u
#endif

static const uint8_t fip_magic_le[8] = {
    0x01, 0x00, 0x64, 0xAA, 0x78, 0x56, 0x34, 0x12,
};

static const uint8_t bl31_uuid[16] = {
    0x47, 0xD4, 0x08, 0x6D, 0x4C, 0xFE, 0x98, 0x46,
    0x9B, 0x95, 0x29, 0x50, 0xCB, 0xBD, 0x5A, 0x00,
};

typedef struct fip_entry_s {
    uint8_t uuid[16];
    uint64_t file_offset;
    uint64_t file_size;
    uint64_t flags;
} fip_entry;

typedef struct search_pattern_s {
    const uint8_t *pattern;
    const uint8_t *mask;
    size_t pattern_size;
} search_pattern;

typedef enum bl31_lookup_e {
    BL31_NOT_FOUND = 0,
    BL31_FOUND = 1,
    BL31_INVALID = 2,
} bl31_lookup_t;

typedef struct bl31_patch_plan_s {
    fip_entry bl31_entry;
    size_t stub_rel;
    size_t bl_sites[MAX_INIT_SITES];
    uint32_t bl_instrs[MAX_INIT_SITES];
    size_t site_count;
    bool already_patched;
} bl31_patch_plan_t;

static const uint8_t stub_cave_str[] = "Unhandled Interrupt Exception in EL3.\n";

static const search_pattern stub_patterns[] = {
    // These strings live in the RX section of EL3 code and serve as the stub cave.
    { stub_cave_str, NULL, sizeof(stub_cave_str) - 1u },
    { NULL, NULL, 0 },
};

static const uint8_t init_seq_bytes[] = {
    // msr     DAIFClr, #4
    // mov     x0, #0        -> replaced with BL to stub (x30 is dead here)
    // msr     CPTR_EL3, x0
    0xFF, 0x44, 0x03, 0xD5,
    0x00, 0x00, 0x80, 0xD2,
    0x40, 0x11, 0x1E, 0xD5,
};

static const search_pattern init_patterns[] = {
    { init_seq_bytes, NULL, sizeof(init_seq_bytes) },
    { NULL, NULL, 0 },
};

static const uint8_t stub_text[] = {
    0x00, 0x00, 0x90, 0xD2, // mov x0, #0x8000
    0x00, 0x3C, 0x50, 0xD3, // lsl x0, x0, #48  (x0 = 0x8000000000000000)
    0x00, 0xA5, 0x1E, 0xD5, // msr S3_6_C10_C5_0, x0  (MPAM3_EL3: MPAMEN=1, TRAPLOWER=0)
    0xDF, 0x3F, 0x03, 0xD5, // isb
    0x00, 0x00, 0x80, 0xD2, // mov x0, #0
    0xC0, 0x03, 0x5F, 0xD6, // ret
};

static uint64_t read_le64(const uint8_t *p) {
    return ((uint64_t)p[0])
         | ((uint64_t)p[1] << 8)
         | ((uint64_t)p[2] << 16)
         | ((uint64_t)p[3] << 24)
         | ((uint64_t)p[4] << 32)
         | ((uint64_t)p[5] << 40)
         | ((uint64_t)p[6] << 48)
         | ((uint64_t)p[7] << 56);
}

static uint32_t read_le32(const uint8_t *p) {
    return ((uint32_t)p[0])
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static void write_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static bool uuid_is_zero(const uint8_t uuid[16]) {
    for (size_t i = 0; i < 16; i++) {
        if (uuid[i] != 0) {
            return false;
        }
    }
    return true;
}

static bool pattern_matches_at(const search_pattern *p, const uint8_t *buf) {
    if (p->mask) {
        for (size_t k = 0; k < p->pattern_size; k++) {
            if ((uint8_t)(buf[k] & p->mask[k]) != p->pattern[k]) {
                return false;
            }
        }
        return true;
    }
    return memcmp(buf, p->pattern, p->pattern_size) == 0;
}

static bool find_pattern_one(const search_pattern *p, const uint8_t *buf, size_t buf_size,
                             size_t start_off, size_t step, size_t *out_off) {
    if (!p->pattern || p->pattern_size == 0 || step == 0 || buf_size < p->pattern_size) {
        return false;
    }
    size_t limit = buf_size - p->pattern_size;
    for (size_t j = start_off; j <= limit; j += step) {
        if (pattern_matches_at(p, buf + j)) {
            *out_off = j;
            return true;
        }
        if (limit - j < step) {
            break;
        }
    }
    return false;
}

static bl31_lookup_t find_bl31_entry(size_t size, const uint8_t *buf,
                                     fip_entry *out_entry, size_t *out_fip_span) {
    if (size < FIP_HEADER_SIZE) {
        return BL31_NOT_FOUND;
    }

    uint64_t magic = read_le64(buf);
    if (magic != FIP_MAGIC) {
        return BL31_NOT_FOUND;
    }

    bool found = false;
    bool terminated = false;
    fip_entry bl31 = { { 0 }, 0, 0, 0 };
    size_t toc_end = FIP_HEADER_SIZE;
    size_t fip_span = FIP_HEADER_SIZE;

    for (size_t i = 0; i < FIP_MAX_ENTRIES; i++) {
        size_t entry_off = FIP_HEADER_SIZE + i * FIP_ENTRY_SIZE;
        if (entry_off + FIP_ENTRY_SIZE > size) {
            break;
        }

        fip_entry entry;
        memcpy(entry.uuid, buf + entry_off, 16);
        entry.file_offset = read_le64(buf + entry_off + 16);
        entry.file_size = read_le64(buf + entry_off + 24);
        entry.flags = read_le64(buf + entry_off + 32);
        toc_end = entry_off + FIP_ENTRY_SIZE;

        if (uuid_is_zero(entry.uuid)) {
            terminated = true;
            break;
        }

        if (entry.file_offset <= size && entry.file_size <= size - entry.file_offset) {
            size_t end = (size_t)(entry.file_offset + entry.file_size);
            if (end > fip_span) {
                fip_span = end;
            }
        }

        if (memcmp(entry.uuid, bl31_uuid, sizeof(bl31_uuid)) == 0) {
            if (found) {
                yprintf("Duplicate BL31 entry in FIP\n");
                return BL31_INVALID;
            }
            bl31 = entry;
            found = true;
        }
    }

    if (!found) {
        return BL31_NOT_FOUND;
    }

    if (!terminated) {
        yprintf("FIP ToC is missing zero-UUID terminator within %u entries\n", FIP_MAX_ENTRIES);
        return BL31_INVALID;
    }

    if (bl31.file_size == 0 || bl31.file_offset < toc_end ||
        bl31.file_offset > size || bl31.file_size > size - bl31.file_offset) {
        yprintf("BL31 entry out of bounds: offset 0x%08llx, size 0x%08llx (toc_end 0x%08llx, available 0x%08llx)\n",
                (unsigned long long)bl31.file_offset, (unsigned long long)bl31.file_size,
                (unsigned long long)toc_end, (unsigned long long)size);
        return BL31_INVALID;
    }

    if (fip_span < toc_end) {
        fip_span = toc_end;
    }
    *out_entry = bl31;
    if (out_fip_span) {
        *out_fip_span = fip_span;
    }
    return BL31_FOUND;
}

/*
 * Check whether a BL31 image is already cleanly patched:
 *  - NO unpatched init_seq_bytes remain at any 4-byte-aligned offset;
 *  - stub_text is present at a 4-byte-aligned offset relative to bl31_base;
 *  - at least one AArch64 BL instruction outside the stub targets stub_rel.
 */
static bool check_bl31_patched(const uint8_t *bl31_base, size_t bl31_size,
                               size_t *out_stub_rel, size_t *out_bl_count) {
    if (!bl31_base || bl31_size < sizeof(stub_text) + 4u || bl31_size > (size_t)INT64_MAX) {
        return false;
    }

    for (size_t p_idx = 0; init_patterns[p_idx].pattern != NULL; p_idx++) {
        size_t dummy = 0;
        if (find_pattern_one(&init_patterns[p_idx], bl31_base, bl31_size, 0, 4, &dummy)) {
            return false;
        }
    }

    search_pattern stub_pat = { stub_text, NULL, sizeof(stub_text) };
    size_t cursor = 0;
    size_t stub_rel = 0;
    while (find_pattern_one(&stub_pat, bl31_base, bl31_size, cursor, 4, &stub_rel)) {
        size_t bl_count = 0;
        size_t stub_end = stub_rel + sizeof(stub_text);
        for (size_t off = 0; off + 4u <= bl31_size; off += 4u) {
            if (off >= stub_rel && off < stub_end) {
                continue;
            }
            uint32_t instr = read_le32(bl31_base + off);
            if ((instr & 0xFC000000u) != 0x94000000u) {
                continue;
            }
            uint32_t raw_imm26 = instr & 0x03FFFFFFu;
            int64_t imm26 = (raw_imm26 & 0x02000000u)
                          ? ((int64_t)raw_imm26 - 0x04000000LL)
                          : (int64_t)raw_imm26;
            int64_t target = (int64_t)off + imm26 * 4LL;
            if (target == (int64_t)stub_rel) {
                bl_count++;
            }
        }
        if (bl_count > 0) {
            if (out_stub_rel) {
                *out_stub_rel = stub_rel;
            }
            if (out_bl_count) {
                *out_bl_count = bl_count;
            }
            return true;
        }
        if (bl31_size - stub_rel <= 4u) {
            break;
        }
        cursor = stub_rel + 4u;
    }

    return false;
}

static int plan_bl31_patch(const uint8_t *fip_buf, const fip_entry *bl31_entry,
                           bl31_patch_plan_t *plan, bool verbose) {
    memset(plan, 0, sizeof(*plan));
    plan->bl31_entry = *bl31_entry;

    const uint8_t *bl31_base = fip_buf + (size_t)bl31_entry->file_offset;
    size_t bl31_size = (size_t)bl31_entry->file_size;

    if (verbose) {
        iprintf("BL31 entry found at FIP+0x%08llx, size 0x%08llx\n",
                (unsigned long long)bl31_entry->file_offset,
                (unsigned long long)bl31_entry->file_size);
    }

    // Pass 1a: locate stub cave inside BL31
    const search_pattern *matched_stub = NULL;
    size_t stub_raw_rel = 0;
    for (size_t i = 0; stub_patterns[i].pattern != NULL; i++) {
        if (find_pattern_one(&stub_patterns[i], bl31_base, bl31_size, 0, 1, &stub_raw_rel)) {
            matched_stub = &stub_patterns[i];
            break;
        }
    }
    if (!matched_stub) {
        size_t existing_stub = 0;
        size_t existing_bl_count = 0;
        if (check_bl31_patched(bl31_base, bl31_size, &existing_stub, &existing_bl_count)) {
            plan->already_patched = true;
            plan->stub_rel = existing_stub;
            plan->site_count = existing_bl_count;
            if (verbose) {
                yprintf("BL31 appears to be already patched (stub present at FIP+0x%08llx)\n",
                        (unsigned long long)(bl31_entry->file_offset + existing_stub));
            }
        } else {
            search_pattern existing_pat = { stub_text, NULL, sizeof(stub_text) };
            if (find_pattern_one(&existing_pat, bl31_base, bl31_size, 0, 4, &existing_stub)) {
                if (verbose) {
                    yprintf("BL31 contains stub_text at FIP+0x%08llx but is not cleanly patched\n",
                            (unsigned long long)(bl31_entry->file_offset + existing_stub));
                }
            } else if (verbose) {
                yprintf("Stub pattern not found in BL31 image\n");
            }
        }
        return 1;
    }

    if (verbose) {
        iprintf("Found stub pattern at FIP+0x%08llx\n",
                (unsigned long long)(bl31_entry->file_offset + stub_raw_rel));
    }

    // Align stub_start to a 4-byte boundary relative to the start of BL31
    size_t pad = (4u - (stub_raw_rel & 3u)) & 3u;
    if (pad > bl31_size - stub_raw_rel) {
        if (verbose) {
            yprintf("Aligned stub overflows BL31 image bounds\n");
        }
        return 1;
    }
    size_t stub_rel = stub_raw_rel + pad;
    if (pad + sizeof(stub_text) > matched_stub->pattern_size) {
        if (verbose) {
            yprintf("Aligned stub (%llu bytes) does not fit inside matched cave (%llu bytes)\n",
                    (unsigned long long)(pad + sizeof(stub_text)),
                    (unsigned long long)matched_stub->pattern_size);
        }
        return 1;
    }
    if (stub_rel > bl31_size || bl31_size - stub_rel < sizeof(stub_text)) {
        if (verbose) {
            yprintf("Aligned stub overflows BL31 image bounds\n");
        }
        return 1;
    }
    if (verbose) {
        iprintf("Aligned stub start to FIP+0x%08llx\n",
                (unsigned long long)(bl31_entry->file_offset + stub_rel));
    }

    // Pass 1b: collect and validate every 4-byte-aligned init site before mutating buf
    size_t site_count = 0;

    for (size_t p_idx = 0; init_patterns[p_idx].pattern != NULL; p_idx++) {
        const search_pattern *pat = &init_patterns[p_idx];
        size_t cursor = 0;
        size_t init_rel = 0;
        while (find_pattern_one(pat, bl31_base, bl31_size, cursor, 4, &init_rel)) {
            if (site_count >= MAX_INIT_SITES) {
                if (verbose) {
                    yprintf("Too many init sites (> %u) in BL31 image\n", MAX_INIT_SITES);
                }
                return 1;
            }
            size_t site_end = init_rel + pat->pattern_size;
            size_t stub_end = stub_rel + sizeof(stub_text);
            if (init_rel < stub_end && stub_rel < site_end) {
                if (verbose) {
                    yprintf("Init site at FIP+0x%08llx overlaps stub cave\n",
                            (unsigned long long)(bl31_entry->file_offset + init_rel));
                }
                return 1;
            }

            size_t bl_site_rel = init_rel + 4u;
            if (stub_rel > (size_t)INT64_MAX || bl_site_rel > (size_t)INT64_MAX) {
                if (verbose) {
                    yprintf("Offset out of signed 64-bit range\n");
                }
                return 1;
            }
            int64_t bl_offset = ((int64_t)stub_rel - (int64_t)bl_site_rel) / 4;
            if (bl_offset < -0x2000000 || bl_offset > 0x1FFFFFF) {
                if (verbose) {
                    yprintf("Stub out of AArch64 BL range from FIP+0x%08llx\n",
                            (unsigned long long)(bl31_entry->file_offset + bl_site_rel));
                }
                return 1;
            }

            plan->bl_sites[site_count] = bl_site_rel;
            plan->bl_instrs[site_count] = 0x94000000u | ((uint32_t)bl_offset & 0x3FFFFFFu);
            site_count++;

            if (verbose) {
                iprintf("Found init pattern at FIP+0x%08llx (patching BL at FIP+0x%08llx)\n",
                        (unsigned long long)(bl31_entry->file_offset + init_rel),
                        (unsigned long long)(bl31_entry->file_offset + bl_site_rel));
            }

            cursor = site_end;
        }
    }

    if (site_count == 0) {
        size_t existing_stub = 0;
        size_t existing_bl_count = 0;
        if (check_bl31_patched(bl31_base, bl31_size, &existing_stub, &existing_bl_count)) {
            plan->already_patched = true;
            plan->stub_rel = existing_stub;
            plan->site_count = existing_bl_count;
            if (verbose) {
                yprintf("BL31 appears to be already patched (stub present at FIP+0x%08llx)\n",
                        (unsigned long long)(bl31_entry->file_offset + existing_stub));
            }
        } else if (verbose) {
            yprintf("Init pattern not found in BL31 image\n");
        }
        return 1;
    }

    plan->stub_rel = stub_rel;
    plan->site_count = site_count;
    return 0;
}

static void apply_bl31_patch(uint8_t *fip_buf, const bl31_patch_plan_t *plan) {
    uint8_t *bl31_base = fip_buf + (size_t)plan->bl31_entry.file_offset;
    for (size_t i = 0; i < plan->site_count; i++) {
        write_le32(bl31_base + plan->bl_sites[i], plan->bl_instrs[i]);
    }
    memcpy(bl31_base + plan->stub_rel, stub_text, sizeof(stub_text));
}

int patch_el3(size_t size, char *buf) {
    if (!buf || size < FIP_HEADER_SIZE) {
        yprintf("Buffer too small for FIP header: %llu bytes\n", (unsigned long long)size);
        return 1;
    }

    uint8_t *ubuf = (uint8_t *)buf;
    uint64_t magic = read_le64(ubuf);
    if (magic != FIP_MAGIC) {
        yprintf("Invalid FIP header magic: 0x%016llx, bad dump or mismatch endian\n",
                (unsigned long long)magic);
        return 1;
    }

    fip_entry bl31_entry;
    bl31_lookup_t status = find_bl31_entry(size, ubuf, &bl31_entry, NULL);
    if (status == BL31_NOT_FOUND) {
        yprintf("BL31 entry not found in FIP\n");
        return 1;
    }
    if (status == BL31_INVALID) {
        return 1;
    }

    bl31_patch_plan_t plan;
    if (plan_bl31_patch(ubuf, &bl31_entry, &plan, true) != 0) {
        return 1;
    }

    apply_bl31_patch(ubuf, &plan);
    return 0;
}

int patch_bl_scan_and_patch(
    uint8_t *buf,
    size_t img_size,
    bool dry_run,
    patch_bl_report_t *report
) {
    patch_bl_report_t local_report;
    patch_bl_report_t *rep = report ? report : &local_report;
    memset(rep, 0, sizeof(*rep));

    if (!buf || img_size < FIP_HEADER_SIZE) {
        yprintf("Invalid BIOS image buffer (%llu bytes)\n", (unsigned long long)img_size);
        return 1;
    }

    size_t fip_offsets[PATCH_BL_MAX_FIPS];
    fip_entry bl31_entries[PATCH_BL_MAX_FIPS];
    size_t fip_count = 0;
    bool any_error = false;

    // Phase 1: scan and validate EVERY valid FIP with BL31 before mutating any byte.
    size_t off = 0;
    while (off <= img_size - FIP_HEADER_SIZE) {
        const uint8_t *hit = memchr(buf + off, fip_magic_le[0],
                                    (img_size - FIP_HEADER_SIZE) - off + 1u);
        if (!hit) {
            break;
        }
        off = (size_t)(hit - buf);
        if (memcmp(buf + off, fip_magic_le, sizeof(fip_magic_le)) != 0) {
            off++;
            continue;
        }

        fip_entry bl31_entry;
        size_t fip_span = 0;
        bl31_lookup_t status = find_bl31_entry(img_size - off, buf + off, &bl31_entry, &fip_span);
        if (status == BL31_NOT_FOUND) {
            off++;
            continue;
        }
        if (status == BL31_INVALID) {
            yprintf("Corrupt or truncated FIP at 0x%08llx\n", (unsigned long long)off);
            return 1;
        }

        if (fip_count >= PATCH_BL_MAX_FIPS) {
            yprintf("Too many FIPs (> %u) in BIOS image\n", PATCH_BL_MAX_FIPS);
            return 1;
        }

        iprintf("Found FIP with BL31 at image offset 0x%08llx\n", (unsigned long long)off);

        bl31_patch_plan_t plan;
        int plan_rc = plan_bl31_patch(buf + off, &bl31_entry, &plan, true);

        patch_bl_fip_info_t *info = &rep->fips[fip_count];
        info->fip_offset = off;
        info->bl31_offset = off + (size_t)bl31_entry.file_offset;
        info->bl31_size = (size_t)bl31_entry.file_size;
        info->already_patched = plan.already_patched;

        if (plan.already_patched) {
            info->stub_offset = info->bl31_offset + plan.stub_rel;
            info->site_count = plan.site_count;
            rep->fips_already_patched++;
        } else if (plan_rc == 0) {
            info->stub_offset = info->bl31_offset + plan.stub_rel;
            info->site_count = plan.site_count;
        } else {
            info->stub_offset = 0;
            info->site_count = 0;
        }

        if (plan_rc != 0) {
            any_error = true;
        }

        fip_offsets[fip_count] = off;
        bl31_entries[fip_count] = bl31_entry;
        fip_count++;
        rep->fips_found = fip_count;

        if (fip_span > img_size - off) {
            break;
        }
        off += fip_span;
    }

    if (rep->fips_found == 0) {
        yprintf("No valid FIP with BL31 found (expected magic 0x%016llx)\n",
                (unsigned long long)FIP_MAGIC);
        return 1;
    }

    if (any_error) {
        return 1;
    }

    if (dry_run) {
        return 0;
    }

    // Phase 2: all FIPs validated — apply patches across all FIPs.
    for (size_t i = 0; i < fip_count; i++) {
        bl31_patch_plan_t plan;
        if (plan_bl31_patch(buf + fip_offsets[i], &bl31_entries[i], &plan, false) != 0) {
            return 1;
        }
        apply_bl31_patch(buf + fip_offsets[i], &plan);
        rep->fips_patched++;
    }

    return 0;
}

int patch_bl_verify_image(
    const uint8_t *buf,
    size_t img_size,
    patch_bl_report_t *report
) {
    patch_bl_report_t local_report;
    patch_bl_report_t *rep = report ? report : &local_report;
    memset(rep, 0, sizeof(*rep));

    if (!buf || img_size < FIP_HEADER_SIZE) {
        return -1;
    }

    size_t off = 0;
    while (off <= img_size - FIP_HEADER_SIZE) {
        const uint8_t *hit = memchr(buf + off, fip_magic_le[0],
                                    (img_size - FIP_HEADER_SIZE) - off + 1u);
        if (!hit) {
            break;
        }
        off = (size_t)(hit - buf);
        if (memcmp(buf + off, fip_magic_le, sizeof(fip_magic_le)) != 0) {
            off++;
            continue;
        }

        fip_entry bl31_entry;
        size_t fip_span = 0;
        bl31_lookup_t status = find_bl31_entry(img_size - off, buf + off, &bl31_entry, &fip_span);
        if (status == BL31_NOT_FOUND) {
            off++;
            continue;
        }
        if (status == BL31_INVALID) {
            yprintf("Corrupt or truncated FIP at 0x%08llx\n", (unsigned long long)off);
            return -1;
        }

        const uint8_t *bl31_base = buf + off + (size_t)bl31_entry.file_offset;
        size_t bl31_size = (size_t)bl31_entry.file_size;
        size_t stub_rel = 0;
        size_t bl_count = 0;
        bool patched = check_bl31_patched(bl31_base, bl31_size, &stub_rel, &bl_count);

        size_t idx = rep->fips_found;
        rep->fips_found++;
        if (patched) {
            rep->fips_already_patched++;
        }

        if (idx < PATCH_BL_MAX_FIPS) {
            patch_bl_fip_info_t *info = &rep->fips[idx];
            info->fip_offset = off;
            info->bl31_offset = off + (size_t)bl31_entry.file_offset;
            info->bl31_size = bl31_size;
            info->stub_offset = patched ? (info->bl31_offset + stub_rel) : 0u;
            info->site_count = patched ? bl_count : 0u;
            info->already_patched = patched;
        }

        if (fip_span > img_size - off) {
            break;
        }
        off += fip_span;
    }

    if (rep->fips_found == 0) {
        return -1;
    }

    return (rep->fips_already_patched == rep->fips_found) ? 0 : 1;
}

#if !defined(IN_UEFI) && !defined(PATCH_BL_LIB)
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
    OPT_DRY_RUN,
    OPT_VERIFY,
    OPT_YES,
};

static const cli_option_t patch_bl_opts[] = {
    { "help",    'h',  CLI_ARG_NONE, OPT_HELP },
    { "dry-run", 'n',  CLI_ARG_NONE, OPT_DRY_RUN },
    { "verify",  '\0', CLI_ARG_NONE, OPT_VERIFY },
    { "yes",     'y',  CLI_ARG_NONE, OPT_YES },
};

static void print_usage(FILE *out, const char *prog) {
    fprintf(out,
            "Usage:\n"
            "  %s [-y|--yes] <input_file> <output_file>\n"
            "  %s -n|--dry-run <input_file> [output_file]\n"
            "  %s --verify <input_file>\n"
            "  %s -h|--help\n"
            "\n"
            "Options:\n"
            "  -h, --help      Show this help message and exit\n"
            "  -n, --dry-run   Validate image without creating or modifying files\n"
            "      --verify    Check whether all FIP/BL31 images are patched (exit 0=patched, 1=unpatched, 2=error)\n"
            "  -y, --yes       Skip the 3-second warning delay\n",
            prog, prog, prog, prog);
}

int main(int argc, char **argv) {
    int ret = 1;
    int fdr = -1, fdw = -1;
    bool output_created = false;
    uint8_t *buf = NULL;
    struct stat st;

    const char *prog = (argc > 0 && argv && argv[0]) ? argv[0] : "patch_bl";
    bool show_help = false;
    bool dry_run = false;
    bool verify = false;
    bool skip_sleep = false;
    const char *pos_args[2] = { NULL, NULL };
    size_t pos_count = 0;

    cli_parser_t parser;
    cli_parser_init(&parser, argc, argv, patch_bl_opts,
                    sizeof(patch_bl_opts) / sizeof(patch_bl_opts[0]));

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
        case OPT_DRY_RUN:
            dry_run = true;
            break;
        case OPT_VERIFY:
            verify = true;
            break;
        case OPT_YES:
            skip_sleep = true;
            break;
        case CLI_RESULT_POSITIONAL:
            if (pos_count >= 2u) {
                fprintf(stderr, "Unexpected positional argument: %s\n", opt_arg);
                print_usage(stderr, prog);
                return verify ? 2 : 1;
            }
            pos_args[pos_count++] = opt_arg;
            break;
        case CLI_RESULT_UNKNOWN:
            fprintf(stderr, "Unknown option: %s\n", parser.err_opt ? parser.err_opt : "");
            print_usage(stderr, prog);
            return verify ? 2 : 1;
        case CLI_RESULT_MISSING_ARG:
            fprintf(stderr, "Missing argument for option: %s\n", parser.err_opt ? parser.err_opt : "");
            print_usage(stderr, prog);
            return verify ? 2 : 1;
        case CLI_RESULT_UNEXPECTED_ARG:
            fprintf(stderr, "Unexpected argument for option: %s\n", parser.err_opt ? parser.err_opt : "");
            print_usage(stderr, prog);
            return verify ? 2 : 1;
        default:
            print_usage(stderr, prog);
            return verify ? 2 : 1;
        }
    }

    printf("This patch is for Hi1620 BIOS (D920S10/D920L11/W510), to patch EL3 code to enable MPAM\n");

    if (show_help) {
        print_usage(stdout, prog);
        return 0;
    }

    if (dry_run && verify) {
        fprintf(stderr, "Error: --dry-run and --verify cannot be used together\n");
        print_usage(stderr, prog);
        return 2;
    }

    if (verify) {
        ret = 2;
        if (pos_count != 1u) {
            fprintf(stderr, "Error: --verify requires exactly one <input_file>\n");
            print_usage(stderr, prog);
            return 2;
        }
    } else if (dry_run) {
        if (pos_count < 1u) {
            fprintf(stderr, "Error: --dry-run requires <input_file>\n");
            print_usage(stderr, prog);
            return 1;
        }
    } else {
        if (pos_count != 2u) {
            print_usage(stderr, prog);
            return 1;
        }
    }

    const char *input_path = pos_args[0];
    const char *output_path = (pos_count >= 2u) ? pos_args[1] : NULL;

    if (!dry_run && !verify) {
        // Pre-flight check before warning sleep; O_CREAT | O_EXCL below enforces this atomically.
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

    patch_bl_report_t report;

    if (verify) {
        int vrc = patch_bl_verify_image(buf, img_size, &report);
        size_t shown = report.fips_found < PATCH_BL_MAX_FIPS ? report.fips_found : PATCH_BL_MAX_FIPS;
        for (size_t i = 0; i < shown; i++) {
            const patch_bl_fip_info_t *info = &report.fips[i];
            if (info->already_patched) {
                printf("FIP #%llu at 0x%08llx (BL31 0x%08llx, size 0x%08llx): PATCHED (stub 0x%08llx, %llu site(s))\n",
                       (unsigned long long)(i + 1u),
                       (unsigned long long)info->fip_offset,
                       (unsigned long long)info->bl31_offset,
                       (unsigned long long)info->bl31_size,
                       (unsigned long long)info->stub_offset,
                       (unsigned long long)info->site_count);
            } else {
                printf("FIP #%llu at 0x%08llx (BL31 0x%08llx, size 0x%08llx): NOT PATCHED\n",
                       (unsigned long long)(i + 1u),
                       (unsigned long long)info->fip_offset,
                       (unsigned long long)info->bl31_offset,
                       (unsigned long long)info->bl31_size);
            }
        }
        if (vrc == 0) {
            gprintf("Verified: all %llu FIP(s) are patched\n",
                    (unsigned long long)report.fips_found);
            ret = 0;
        } else if (vrc == 1) {
            yprintf("Not fully patched: %llu/%llu FIP(s) patched\n",
                    (unsigned long long)report.fips_already_patched,
                    (unsigned long long)report.fips_found);
            ret = 1;
        } else {
            fprintf(stderr, "Verification error: no valid FIP with BL31 or corrupt image in %s\n",
                    input_path);
            ret = 2;
        }
        goto end;
    }

    if (patch_bl_scan_and_patch(buf, img_size, dry_run, &report) != 0) {
        if (dry_run) {
            fprintf(stderr, "Dry-run validation failed\n");
        } else {
            fprintf(stderr, "Patch failed, file not changed\n");
        }
        goto end;
    }

    if (dry_run) {
        gprintf("Dry-run successful (%llu FIP(s) validated, no files modified)\n",
                (unsigned long long)report.fips_found);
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

    gprintf("Patch successful (%llu FIP(s) patched), output file %s created\n",
            (unsigned long long)report.fips_patched, output_path);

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
