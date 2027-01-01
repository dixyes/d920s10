#ifndef ACPIFIX_MOCK_UEFI_H
#define ACPIFIX_MOCK_UEFI_H

#include "uefi/uefi_env.h"
#include "uefi/uefi_acpi.h"
#include "uefi/uefi_smbios.h"
#include "uefi/uefi_dxe.h"
#include "uefi/uefi_hob.h"
#include "uefi/uefi_devpath.h"
#include "uefi/uefi_shell.h"
#include "uefi/uefi_hisi_spi.h"

/* Reset all mock UEFI state and free internal buffers. */
void mock_uefi_reset(void);

/* Pool allocation leak tracking (AllocatePool - FreePool). */
size_t mock_uefi_live_pool_allocs(void);

/* CPU / execution environment mocks. */
void mock_set_midr_el1(uint64_t midr);
void mock_set_is_shell(bool is_shell);

/* UEFI Configuration Table helpers. */
void mock_add_config_table(const efi_guid_t *guid, void *table);
void mock_remove_config_table(const efi_guid_t *guid);
EFI_DXE_SERVICES *mock_get_dxe_services(void);

/* Memory map + GCD helpers. */
void mock_memmap_clear(void);
void mock_memmap_add(uint32_t type, uint64_t phys_start, uint64_t num_pages, uint64_t attr);
void mock_gcd_clear(void);
void mock_gcd_add(uint64_t base, uint64_t len, EFI_GCD_MEMORY_TYPE type,
                  uint64_t cap, uint64_t attr, efi_handle_t img);
void mock_gcd_set_fail_add(bool fail);
void mock_gcd_set_fail_set_attr(bool fail);
void mock_gcd_set_fail_set_caps(bool fail);
void mock_memmap_set_fail_alloc(bool fail);
void mock_memmap_set_fail_free(bool fail);

/* ACPI Table & SDT protocol helpers. */
void mock_acpi_install_existing(const void *table, size_t len);
size_t mock_acpi_table_count(void);
const void *mock_acpi_get_table(size_t index, size_t *out_len);
bool mock_acpi_has_signature(uint32_t sig);

/* SMBIOS protocol helpers. */
void mock_smbios_add_record(const void *record, size_t len);

/* GOP helpers. */
void mock_gop_clear(void);
void mock_gop_add_mode(uint32_t w, uint32_t h, uint32_t pixel_format);
uint32_t mock_gop_current_mode(void);
void mock_gop_set_available(bool available);

/* ConIn scripted input queue. */
void mock_conin_push_string(const char *s);

/* HISI SPI Flash protocol helpers. */
void mock_spi_init(size_t size_bytes, uint8_t fill_byte);
uint8_t *mock_spi_buf(size_t *out_size);
void mock_spi_set_corrupt_write(bool enable);
size_t mock_spi_write_count(void);
size_t mock_spi_erase_count(void);

/* Chainload mock helpers. */
const char *mock_last_loaded_path(void);
bool mock_last_image_started(void);
void mock_chainload_set_fail_load(bool fail);

/* UEFI Runtime Services variable store helpers. */
void mock_var_clear(void);
void mock_var_set(const wchar_t *name, const efi_guid_t *guid, uint32_t attr,
                  const void *data, size_t len);
bool mock_var_get(const wchar_t *name, const efi_guid_t *guid, uint32_t *out_attr,
                  void *out_data, size_t *inout_len);
void mock_var_set_fail_write(bool fail);
size_t mock_var_write_count(void);

#endif /* ACPIFIX_MOCK_UEFI_H */
