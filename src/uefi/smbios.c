#include "uefi/uefi_helpers.h"
#include "common/log.h"

#define SMBIOS_FALLBACK_MAX_BYTES 4096U

const char *uefi_smbios_get_string(
    const EFI_SMBIOS_TABLE_HEADER *dm,
    size_t max_bytes,
    uint8_t str_index
) {
    if (dm == NULL || str_index == 0) {
        return NULL;
    }

    size_t limit = (max_bytes == 0) ? SMBIOS_FALLBACK_MAX_BYTES : max_bytes;
    if (dm->Length < sizeof(EFI_SMBIOS_TABLE_HEADER) || (size_t)dm->Length >= limit) {
        return NULL;
    }

    const uint8_t *base = (const uint8_t *)dm;
    size_t pos = (size_t)dm->Length;
    unsigned int cur_index = 1U;

    while (pos < limit) {
        /* Empty string marks the end of the SMBIOS string-set. */
        if (base[pos] == '\0') {
            return NULL;
        }

        size_t str_start = pos;
        while (pos < limit && base[pos] != '\0') {
            pos++;
        }
        /* Missing NUL terminator before bound. */
        if (pos >= limit) {
            return NULL;
        }

        if (cur_index == (unsigned int)str_index) {
            return (const char *)(base + str_start);
        }

        pos++;
        cur_index++;
    }

    return NULL;
}

static void smbios_copy_field(
    char *dst,
    size_t dst_size,
    const EFI_SMBIOS_TABLE_HEADER *dm,
    uint8_t str_index
) {
    if (dst == NULL || dst_size == 0) {
        return;
    }
    dst[0] = '\0';

    const char *src = uefi_smbios_get_string(dm, 0, str_index);
    if (src == NULL) {
        return;
    }

    size_t len = strlen(src);
    if (len >= dst_size) {
        len = dst_size - 1U;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

void uefi_smbios_collect(EFI_SMBIOS_PROTOCOL *smbios, uefi_smbios_info_t *out) {
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));

    if (smbios == NULL || smbios->GetNext == NULL) {
        return;
    }

    /* Type 0: BIOS Information */
    EFI_SMBIOS_HANDLE handle = EFI_SMBIOS_HANDLE_PI_RESERVED;
    EFI_SMBIOS_TYPE type = EFI_SMBIOS_TYPE_BIOS_INFORMATION;
    EFI_SMBIOS_TABLE_HEADER *rec = NULL;
    efi_status_t st = smbios->GetNext(smbios, &handle, &type, &rec, NULL);
    if (!EFI_ERROR(st) && rec != NULL) {
        if (rec->Length >= EFI_OFFSETOF(SMBIOS_TABLE_TYPE0, BiosSize)) {
            const SMBIOS_TABLE_TYPE0 *t0 = (const SMBIOS_TABLE_TYPE0 *)rec;
            smbios_copy_field(out->bios_vendor, sizeof(out->bios_vendor), rec, t0->Vendor);
            smbios_copy_field(out->bios_version, sizeof(out->bios_version), rec, t0->BiosVersion);
            smbios_copy_field(out->bios_date, sizeof(out->bios_date), rec, t0->BiosReleaseDate);
            out->has_type0 = true;
            log_verbose("smbios: BIOS vendor='%s' version='%s' date='%s'\n",
                        out->bios_vendor, out->bios_version, out->bios_date);
        } else {
            log_warn("smbios: Type 0 record length %u is too short\n", (unsigned)rec->Length);
        }
    }

    /* Type 1: System Information */
    handle = EFI_SMBIOS_HANDLE_PI_RESERVED;
    type = EFI_SMBIOS_TYPE_SYSTEM_INFORMATION;
    rec = NULL;
    st = smbios->GetNext(smbios, &handle, &type, &rec, NULL);
    if (!EFI_ERROR(st) && rec != NULL) {
        if (rec->Length >= EFI_OFFSETOF(SMBIOS_TABLE_TYPE1, Version)) {
            const SMBIOS_TABLE_TYPE1 *t1 = (const SMBIOS_TABLE_TYPE1 *)rec;
            smbios_copy_field(out->sys_manufacturer, sizeof(out->sys_manufacturer), rec, t1->Manufacturer);
            smbios_copy_field(out->sys_product, sizeof(out->sys_product), rec, t1->ProductName);
            out->has_type1 = true;
            log_verbose("smbios: System manufacturer='%s' product='%s'\n",
                        out->sys_manufacturer, out->sys_product);
        } else {
            log_warn("smbios: Type 1 record length %u is too short\n", (unsigned)rec->Length);
        }
    }
}
