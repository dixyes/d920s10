#ifndef ACPIFIX_HI1620_PATCH_EL3_H
#define ACPIFIX_HI1620_PATCH_EL3_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PATCH_BL_MAX_FIPS 16u

typedef struct patch_bl_fip_info {
    size_t fip_offset;
    size_t bl31_offset;   /* relative to image start */
    size_t bl31_size;
    size_t stub_offset;   /* relative to image start */
    size_t site_count;
    bool already_patched;
} patch_bl_fip_info_t;

typedef struct patch_bl_report {
    size_t fips_found;
    size_t fips_patched;
    size_t fips_already_patched;
    patch_bl_fip_info_t fips[PATCH_BL_MAX_FIPS];
} patch_bl_report_t;

/* Legacy single-FIP buffer entry point (buffer must start at FIP_MAGIC). */
int patch_el3(size_t size, char *buf);

/*
 * Scan an entire BIOS/SPI image for every valid FIP containing BL31.
 * - dry_run == true: validates and populates *report without mutating buf.
 * - dry_run == false: validates all FIPs first, then patches all FIPs in place
 *   (returns non-zero without mutating buf if any FIP is corrupt, unpatchable,
 *   or already patched).
 */
int patch_bl_scan_and_patch(
    uint8_t *buf,
    size_t img_size,
    bool dry_run,
    patch_bl_report_t *report
);

/*
 * Inspect an image to check whether every valid FIP containing BL31 is already
 * patched with the MPAM EL3 stub.
 * Returns:
 *   0  if >= 1 FIP with BL31 was found and ALL of them are already patched
 *   1  if >= 1 FIP with BL31 was found and at least one is NOT patched yet
 *  -1  on error (no valid FIP found, corrupt/truncated FIP, or invalid args)
 */
int patch_bl_verify_image(
    const uint8_t *buf,
    size_t img_size,
    patch_bl_report_t *report
);

#endif /* ACPIFIX_HI1620_PATCH_EL3_H */
