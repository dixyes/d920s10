#ifndef ACPIFIX_UEFI_HELPERS_H
#define ACPIFIX_UEFI_HELPERS_H

#include "uefi/uefi_env.h"
#include "uefi/uefi_acpi.h"
#include "uefi/uefi_smbios.h"

/* Find a vendor table by GUID in ST->ConfigurationTable. */
const void *uefi_find_config_table(const efi_guid_t *guid);

/* Locate the PI HOB list (EFI_HOB_LIST_GUID) in ST->ConfigurationTable. */
const void *uefi_hob_find_list(void);

/* Check whether a System Memory Resource Descriptor HOB covers [gap_start, gap_end). */
bool uefi_hob_confirms_system_memory(const void *hob_list, uint64_t gap_start, uint64_t gap_end);

/*
 * Safely extract a 1-based string from an SMBIOS structure's unformatted
 * string section without walking past max_bytes (or 4096 bytes when
 * max_bytes == 0). Returns NULL on invalid input, out-of-range index, or
 * missing NUL terminator within bounds.
 */
const char *uefi_smbios_get_string(
    const EFI_SMBIOS_TABLE_HEADER *dm,
    size_t max_bytes,
    uint8_t str_index
);

typedef struct {
    char bios_vendor[64];
    char bios_version[64];
    char bios_date[64];
    char sys_manufacturer[64];
    char sys_product[64];
    bool has_type0;
    bool has_type1;
} uefi_smbios_info_t;

/* Collect SMBIOS Type 0 and Type 1 strings into fixed NUL-terminated buffers. */
void uefi_smbios_collect(EFI_SMBIOS_PROTOCOL *smbios, uefi_smbios_info_t *out);

/* Fetch the current UEFI memory map into a BS->AllocatePool buffer (caller frees). */
int uefi_memmap_fetch(
    efi_memory_descriptor_t **out_map,
    uintn_t *out_size,
    uintn_t *out_desc_size
);

/* Find the memory map descriptor covering physical address addr. */
bool uefi_memmap_find_addr(
    const efi_memory_descriptor_t *map,
    uintn_t map_size,
    uintn_t desc_size,
    uint64_t addr,
    efi_memory_descriptor_t *out_desc
);

/* Uninstall all ACPI tables matching signature via SDT + Table protocols. */
int uefi_acpi_uninstall_by_sig(
    EFI_ACPI_SDT_PROTOCOL *acpi_sdt,
    EFI_ACPI_TABLE_PROTOCOL *acpi_table,
    uint32_t signature,
    const char *log_prefix,
    size_t *out_uninstalled
);

#endif /* ACPIFIX_UEFI_HELPERS_H */
