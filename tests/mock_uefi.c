#ifndef UNIT_TEST
#error "tests/mock_uefi.c must be compiled with -DUNIT_TEST"
#endif

#include "mock_uefi.h"

#define MOCK_MAX_CONFIG_TABLES 64
#define MOCK_MAX_MEMMAP        256
#define MOCK_MAX_GCD           256
#define MOCK_MAX_ACPI_TABLES   128
#define MOCK_MAX_SMBIOS        64
#define MOCK_MAX_GOP_MODES     32
#define MOCK_MAX_VARS          32
#define MOCK_VAR_NAME_MAX      128
#define MOCK_CONIN_CAP         1024
#define MOCK_DEVPATH_TEXT_MAX  512

typedef struct {
    wchar_t    name[MOCK_VAR_NAME_MAX];
    efi_guid_t guid;
    uint32_t   attr;
    uint8_t   *data;
    size_t     len;
} mock_var_entry_t;

typedef struct {
    EFI_DEVICE_PATH_PROTOCOL hdr;
    char                     text[MOCK_DEVPATH_TEXT_MAX];
} mock_devpath_t;

typedef struct {
    uint8_t *buf;
    size_t   len;
    uintn_t  key;
} mock_acpi_entry_t;

typedef struct {
    uint8_t *buf;
    size_t   len;
} mock_smbios_entry_t;

/* Forward declarations of mock tables */
static efi_system_table_t          g_st;
static efi_boot_services_t         g_bs;
static efi_runtime_services_t      g_rt;
static efi_loaded_image_protocol_t g_lip;
static int                         g_im_sentinel;
static int                         g_dev_handle_sentinel;
static int                         g_wait_for_key_sentinel;

efi_system_table_t          *ST  = &g_st;
efi_boot_services_t         *BS  = &g_bs;
efi_runtime_services_t      *RT  = &g_rt;
efi_handle_t                 IM  = (efi_handle_t)&g_im_sentinel;
efi_loaded_image_protocol_t *LIP = &g_lip;

/* CPU / environment state */
static uint64_t g_midr_el1 = 0;
static bool     g_is_shell = false;
static efi_tpl_t g_current_tpl = TPL_APPLICATION;

/* Pool tracker */
static void  **g_pool_ptrs  = NULL;
static size_t  g_pool_count = 0;
static size_t  g_pool_cap   = 0;

/* Configuration tables */
static efi_configuration_table_t g_config_tables[MOCK_MAX_CONFIG_TABLES];
static uintn_t                   g_config_table_count = 0;

/* Memory map */
static efi_memory_descriptor_t g_memmap[MOCK_MAX_MEMMAP];
static size_t                  g_memmap_count = 0;
static uintn_t                 g_memmap_key   = 1;
static bool                    g_memmap_fail_alloc = false;
static bool                    g_memmap_fail_free = false;

/* GCD */
static EFI_GCD_MEMORY_SPACE_DESCRIPTOR g_gcd[MOCK_MAX_GCD];
static size_t                          g_gcd_count = 0;
static bool                            g_gcd_fail_add = false;
static bool                            g_gcd_fail_set_attr = false;
static bool                            g_gcd_fail_set_caps = false;

/* ACPI */
static mock_acpi_entry_t g_acpi_tables[MOCK_MAX_ACPI_TABLES];
static size_t            g_acpi_count    = 0;
static uintn_t           g_acpi_next_key = 1;

/* SMBIOS */
static mock_smbios_entry_t g_smbios_records[MOCK_MAX_SMBIOS];
static size_t              g_smbios_count = 0;

/* GOP */
static efi_gop_mode_info_t g_gop_modes[MOCK_MAX_GOP_MODES];
static efi_gop_mode_t      g_gop_mode;
static efi_gop_t           g_gop;
static bool                g_gop_available = true;

/* Console */
static simple_input_interface_t       g_con_in;
static simple_text_output_mode_t      g_con_out_mode;
static simple_text_output_interface_t g_con_out;
static wchar_t                        g_conin_queue[MOCK_CONIN_CAP];
static size_t                         g_conin_head = 0;
static size_t                         g_conin_tail = 0;

/* Shell parameters protocol */
static EFI_SHELL_PARAMETERS_PROTOCOL g_shell_params;

/* HISI SPI Flash */
static HISI_SPI_FLASH_PROTOCOL g_hisi_spi;
static uint8_t                *g_spi_buf          = NULL;
static size_t                  g_spi_size         = 0;
static bool                    g_spi_corrupt_write = false;
static size_t                  g_spi_write_count  = 0;
static size_t                  g_spi_erase_count  = 0;

/* Chainload / Device Path */
static mock_devpath_t                     g_boot_dev_node;
static EFI_DEVICE_PATH_FROM_TEXT_PROTOCOL g_dp_from_text;
static EFI_DEVICE_PATH_TO_TEXT_PROTOCOL   g_dp_to_text;
static EFI_DEVICE_PATH_UTILITIES_PROTOCOL g_dp_utils;
static char                               g_last_loaded_path[MOCK_DEVPATH_TEXT_MAX];
static bool                               g_last_image_started = false;
static bool                               g_chainload_fail_load = false;

/* Protocol instances */
static EFI_DXE_SERVICES        g_dxe_services;
static EFI_ACPI_TABLE_PROTOCOL g_acpi_table_proto;
static EFI_ACPI_SDT_PROTOCOL   g_acpi_sdt_proto;
static EFI_SMBIOS_PROTOCOL     g_smbios_proto;

/* UEFI Variable store */
static mock_var_entry_t g_vars[MOCK_MAX_VARS];
static size_t           g_var_count = 0;
static bool             g_var_fail_write = false;
static size_t           g_var_write_count = 0;

static bool guid_eq(const efi_guid_t *a, const efi_guid_t *b) {
    return a != NULL && b != NULL && memcmp(a, b, sizeof(efi_guid_t)) == 0;
}

static uint8_t acpi_compute_checksum(const uint8_t *data, size_t len) {
    uint8_t sum = 0;
    for (size_t i = 0; i < len; i++) {
        sum = (uint8_t)(sum + data[i]);
    }
    return (uint8_t)(0U - sum);
}

/* --- Arch MIDR mock --- */

uint64_t arch_read_midr_el1(void) {
    return g_midr_el1;
}

void mock_set_midr_el1(uint64_t midr) {
    g_midr_el1 = midr;
}

void mock_set_is_shell(bool is_shell) {
    g_is_shell = is_shell;
}

/* --- Pool allocator with leak tracking --- */

static efi_status_t EFIAPI mock_allocate_pool(
    efi_memory_type_t pool_type,
    uintn_t size,
    void **buffer
) {
    (void)pool_type;
    if (buffer == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    size_t alloc_size = (size > 0) ? (size_t)size : 1U;
    void *ptr = malloc(alloc_size);
    if (ptr == NULL) {
        *buffer = NULL;
        return EFI_OUT_OF_RESOURCES;
    }

    if (g_pool_count == g_pool_cap) {
        size_t new_cap = (g_pool_cap == 0) ? 64U : g_pool_cap * 2U;
        void **new_arr = (void **)realloc(g_pool_ptrs, new_cap * sizeof(void *));
        if (new_arr == NULL) {
            free(ptr);
            *buffer = NULL;
            return EFI_OUT_OF_RESOURCES;
        }
        g_pool_ptrs = new_arr;
        g_pool_cap = new_cap;
    }

    g_pool_ptrs[g_pool_count++] = ptr;
    *buffer = ptr;
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_free_pool(void *buffer) {
    if (buffer == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    for (size_t i = 0; i < g_pool_count; i++) {
        if (g_pool_ptrs[i] == buffer) {
            g_pool_ptrs[i] = g_pool_ptrs[g_pool_count - 1];
            g_pool_count--;
            free(buffer);
            return EFI_SUCCESS;
        }
    }

    return EFI_INVALID_PARAMETER;
}

size_t mock_uefi_live_pool_allocs(void) {
    return g_pool_count;
}

/* --- TPL & Stall --- */

static efi_tpl_t EFIAPI mock_raise_tpl(efi_tpl_t new_tpl) {
    efi_tpl_t prev = g_current_tpl;
    g_current_tpl = new_tpl;
    return prev;
}

static efi_tpl_t EFIAPI mock_restore_tpl(efi_tpl_t old_tpl) {
    efi_tpl_t prev = g_current_tpl;
    g_current_tpl = old_tpl;
    return prev;
}

static efi_status_t EFIAPI mock_stall(uintn_t microseconds) {
    (void)microseconds;
    return EFI_SUCCESS;
}

/* --- Configuration tables --- */

void mock_add_config_table(const efi_guid_t *guid, void *table) {
    if (guid == NULL) {
        return;
    }
    for (uintn_t i = 0; i < g_config_table_count; i++) {
        if (guid_eq(&g_config_tables[i].VendorGuid, guid)) {
            g_config_tables[i].VendorTable = table;
            return;
        }
    }
    if (g_config_table_count < MOCK_MAX_CONFIG_TABLES) {
        g_config_tables[g_config_table_count].VendorGuid = *guid;
        g_config_tables[g_config_table_count].VendorTable = table;
        g_config_table_count++;
        g_st.NumberOfTableEntries = g_config_table_count;
    }
}

void mock_remove_config_table(const efi_guid_t *guid) {
    if (guid == NULL) {
        return;
    }
    for (uintn_t i = 0; i < g_config_table_count; i++) {
        if (guid_eq(&g_config_tables[i].VendorGuid, guid)) {
            g_config_tables[i] = g_config_tables[g_config_table_count - 1];
            g_config_table_count--;
            g_st.NumberOfTableEntries = g_config_table_count;
            return;
        }
    }
}

EFI_DXE_SERVICES *mock_get_dxe_services(void) {
    return &g_dxe_services;
}

/* --- Memory map & GCD --- */

void mock_memmap_clear(void) {
    g_memmap_count = 0;
    g_memmap_key++;
}

void mock_memmap_add(uint32_t type, uint64_t phys_start, uint64_t num_pages, uint64_t attr) {
    if (g_memmap_count >= MOCK_MAX_MEMMAP || num_pages == 0) {
        return;
    }
    efi_memory_descriptor_t *d = &g_memmap[g_memmap_count++];
    memset(d, 0, sizeof(*d));
    d->Type = type;
    d->PhysicalStart = phys_start;
    d->VirtualStart = 0;
    d->NumberOfPages = num_pages;
    d->Attribute = attr;
    g_memmap_key++;
}

static bool memmap_split_at(uint64_t addr) {
    for (size_t i = 0; i < g_memmap_count; i++) {
        uint64_t start = g_memmap[i].PhysicalStart;
        uint64_t len = g_memmap[i].NumberOfPages << EFI_PAGE_SHIFT;
        uint64_t end = start + len;
        if (addr > start && addr < end) {
            if (g_memmap_count >= MOCK_MAX_MEMMAP) {
                return false;
            }
            efi_memory_descriptor_t right = g_memmap[i];
            g_memmap[i].NumberOfPages = (addr - start) >> EFI_PAGE_SHIFT;
            right.PhysicalStart = addr;
            right.NumberOfPages = (end - addr) >> EFI_PAGE_SHIFT;
            g_memmap[g_memmap_count++] = right;
            return true;
        }
    }
    return true;
}

static efi_status_t EFIAPI mock_get_memory_map(
    uintn_t *memory_map_size,
    efi_memory_descriptor_t *memory_map,
    uintn_t *map_key,
    uintn_t *descriptor_size,
    uint32_t *descriptor_version
) {
    if (memory_map_size == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    uintn_t desc_size = sizeof(efi_memory_descriptor_t);
    uintn_t needed = (uintn_t)(g_memmap_count * desc_size);

    if (descriptor_size != NULL) {
        *descriptor_size = desc_size;
    }
    if (descriptor_version != NULL) {
        *descriptor_version = EFI_MEMORY_DESCRIPTOR_VERSION;
    }
    if (map_key != NULL) {
        *map_key = g_memmap_key;
    }

    if (memory_map == NULL || *memory_map_size < needed) {
        *memory_map_size = needed;
        return EFI_BUFFER_TOO_SMALL;
    }

    if (needed > 0) {
        memcpy(memory_map, g_memmap, needed);
    }
    *memory_map_size = needed;
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_allocate_pages(
    efi_allocate_type_t type,
    efi_memory_type_t memory_type,
    uintn_t no_pages,
    efi_physical_address_t *memory
) {
    if (g_memmap_fail_alloc) {
        return EFI_OUT_OF_RESOURCES;
    }
    if (memory == NULL || no_pages == 0) {
        return EFI_INVALID_PARAMETER;
    }

    if (type == AllocateAnyPages || type == AllocateMaxAddress) {
        void *buf = NULL;
        efi_status_t st = mock_allocate_pool(memory_type, no_pages << EFI_PAGE_SHIFT, &buf);
        if (EFI_ERROR(st)) {
            return st;
        }
        *memory = (efi_physical_address_t)(uintptr_t)buf;
        return EFI_SUCCESS;
    }

    if (type != AllocateAddress) {
        return EFI_INVALID_PARAMETER;
    }

    uint64_t req_start = *memory;
    if ((req_start & EFI_PAGE_MASK) != 0) {
        return EFI_INVALID_PARAMETER;
    }
    if (no_pages > (UINT64_MAX >> EFI_PAGE_SHIFT)) {
        return EFI_INVALID_PARAMETER;
    }
    uint64_t req_len = no_pages << EFI_PAGE_SHIFT;
    uint64_t req_end = req_start + req_len;
    if (req_end <= req_start) {
        return EFI_INVALID_PARAMETER;
    }

    /* Verify entire [req_start, req_end) is covered by EfiConventionalMemory BEFORE splitting. */
    uint64_t cur = req_start;
    uint64_t saved_attr = EFI_MEMORY_WB;
    while (cur < req_end) {
        bool found = false;
        for (size_t i = 0; i < g_memmap_count; i++) {
            uint64_t start = g_memmap[i].PhysicalStart;
            uint64_t end = start + (g_memmap[i].NumberOfPages << EFI_PAGE_SHIFT);
            if (g_memmap[i].Type == (uint32_t)EfiConventionalMemory &&
                cur >= start && cur < end) {
                saved_attr = g_memmap[i].Attribute;
                cur = (end < req_end) ? end : req_end;
                found = true;
                break;
            }
        }
        if (!found) {
            return EFI_NOT_FOUND;
        }
    }

    if (!memmap_split_at(req_start) || !memmap_split_at(req_end)) {
        return EFI_OUT_OF_RESOURCES;
    }

    /* Remove covered conventional descriptors and insert the allocated range. */
    size_t dst = 0;
    for (size_t i = 0; i < g_memmap_count; i++) {
        uint64_t start = g_memmap[i].PhysicalStart;
        uint64_t end = start + (g_memmap[i].NumberOfPages << EFI_PAGE_SHIFT);
        if (start >= req_start && end <= req_end) {
            continue;
        }
        g_memmap[dst++] = g_memmap[i];
    }
    g_memmap_count = dst;

    mock_memmap_add((uint32_t)memory_type, req_start, no_pages, saved_attr);
    return EFI_SUCCESS;
}

static bool mock_mem_type_freeable(uint32_t mem_type) {
    return mem_type != (uint32_t)EfiConventionalMemory &&
           mem_type != (uint32_t)EfiReservedMemoryType &&
           mem_type != (uint32_t)EfiMemoryMappedIO &&
           mem_type != (uint32_t)EfiMemoryMappedIOPortSpace;
}

static efi_status_t EFIAPI mock_free_pages(efi_physical_address_t memory, uintn_t no_pages) {
    if (g_memmap_fail_free) {
        return EFI_NOT_FOUND;
    }
    if (no_pages == 0) {
        return EFI_INVALID_PARAMETER;
    }

    /* Check if this pointer came from AllocateAnyPages/AllocateMaxAddress pool fallback. */
    for (size_t i = 0; i < g_pool_count; i++) {
        if ((efi_physical_address_t)(uintptr_t)g_pool_ptrs[i] == memory) {
            return mock_free_pool(g_pool_ptrs[i]);
        }
    }

    uint64_t req_start = memory;
    if ((req_start & EFI_PAGE_MASK) != 0) {
        return EFI_INVALID_PARAMETER;
    }
    if (no_pages > (UINT64_MAX >> EFI_PAGE_SHIFT)) {
        return EFI_INVALID_PARAMETER;
    }
    uint64_t req_len = no_pages << EFI_PAGE_SHIFT;
    uint64_t req_end = req_start + req_len;
    if (req_end <= req_start) {
        return EFI_INVALID_PARAMETER;
    }

    /* Verify entire [req_start, req_end) is covered by freeable memory BEFORE splitting. */
    uint64_t cur = req_start;
    uint64_t saved_attr = EFI_MEMORY_WB;
    while (cur < req_end) {
        bool found = false;
        for (size_t i = 0; i < g_memmap_count; i++) {
            uint64_t start = g_memmap[i].PhysicalStart;
            uint64_t end = start + (g_memmap[i].NumberOfPages << EFI_PAGE_SHIFT);
            if (mock_mem_type_freeable(g_memmap[i].Type) &&
                cur >= start && cur < end) {
                saved_attr = g_memmap[i].Attribute;
                cur = (end < req_end) ? end : req_end;
                found = true;
                break;
            }
        }
        if (!found) {
            return EFI_NOT_FOUND;
        }
    }

    if (!memmap_split_at(req_start) || !memmap_split_at(req_end)) {
        return EFI_OUT_OF_RESOURCES;
    }

    /* Remove covered allocated descriptors and insert EfiConventionalMemory. */
    size_t dst = 0;
    for (size_t i = 0; i < g_memmap_count; i++) {
        uint64_t start = g_memmap[i].PhysicalStart;
        uint64_t end = start + (g_memmap[i].NumberOfPages << EFI_PAGE_SHIFT);
        if (start >= req_start && end <= req_end) {
            continue;
        }
        g_memmap[dst++] = g_memmap[i];
    }
    g_memmap_count = dst;

    mock_memmap_add((uint32_t)EfiConventionalMemory, req_start, no_pages, saved_attr);
    return EFI_SUCCESS;
}

void mock_memmap_set_fail_alloc(bool fail) {
    g_memmap_fail_alloc = fail;
}

void mock_memmap_set_fail_free(bool fail) {
    g_memmap_fail_free = fail;
}

void mock_gcd_clear(void) {
    g_gcd_count = 0;
}

void mock_gcd_add(uint64_t base, uint64_t len, EFI_GCD_MEMORY_TYPE type,
                  uint64_t cap, uint64_t attr, efi_handle_t img) {
    if (g_gcd_count >= MOCK_MAX_GCD || len == 0) {
        return;
    }
    EFI_GCD_MEMORY_SPACE_DESCRIPTOR *d = &g_gcd[g_gcd_count++];
    memset(d, 0, sizeof(*d));
    d->BaseAddress = base;
    d->Length = len;
    d->GcdMemoryType = type;
    d->Capabilities = cap;
    d->Attributes = attr;
    d->ImageHandle = img;
    d->DeviceHandle = NULL;
}

void mock_gcd_set_fail_add(bool fail) {
    g_gcd_fail_add = fail;
}

void mock_gcd_set_fail_set_attr(bool fail) {
    g_gcd_fail_set_attr = fail;
}

void mock_gcd_set_fail_set_caps(bool fail) {
    g_gcd_fail_set_caps = fail;
}

static bool gcd_split_at(uint64_t addr) {
    for (size_t i = 0; i < g_gcd_count; i++) {
        uint64_t start = g_gcd[i].BaseAddress;
        uint64_t end = start + g_gcd[i].Length;
        if (addr > start && addr < end) {
            if (g_gcd_count >= MOCK_MAX_GCD) {
                return false;
            }
            EFI_GCD_MEMORY_SPACE_DESCRIPTOR right = g_gcd[i];
            g_gcd[i].Length = addr - start;
            right.BaseAddress = addr;
            right.Length = end - addr;
            g_gcd[g_gcd_count++] = right;
            return true;
        }
    }
    return true;
}

static efi_status_t EFIAPI mock_gcd_get_descriptor(
    efi_physical_address_t base_address,
    EFI_GCD_MEMORY_SPACE_DESCRIPTOR *descriptor
) {
    if (descriptor == NULL) {
        return EFI_INVALID_PARAMETER;
    }
    for (size_t i = 0; i < g_gcd_count; i++) {
        uint64_t start = g_gcd[i].BaseAddress;
        uint64_t end = start + g_gcd[i].Length;
        if (base_address >= start && base_address < end) {
            *descriptor = g_gcd[i];
            return EFI_SUCCESS;
        }
    }
    return EFI_NOT_FOUND;
}

static efi_status_t EFIAPI mock_gcd_free_memory_space(
    efi_physical_address_t base_address,
    uint64_t length
) {
    if (length == 0 || base_address + length <= base_address) {
        return EFI_INVALID_PARAMETER;
    }
    uint64_t end_addr = base_address + length;
    if (!gcd_split_at(base_address) || !gcd_split_at(end_addr)) {
        return EFI_OUT_OF_RESOURCES;
    }
    for (size_t i = 0; i < g_gcd_count; i++) {
        uint64_t start = g_gcd[i].BaseAddress;
        uint64_t end = start + g_gcd[i].Length;
        if (start >= base_address && end <= end_addr) {
            g_gcd[i].ImageHandle = NULL;
            g_gcd[i].DeviceHandle = NULL;
        }
    }
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_gcd_add_memory_space(
    EFI_GCD_MEMORY_TYPE gcd_memory_type,
    efi_physical_address_t base_address,
    uint64_t length,
    uint64_t capabilities
) {
    if (g_gcd_fail_add) {
        return EFI_ACCESS_DENIED;
    }
    if (length == 0 || base_address + length <= base_address) {
        return EFI_INVALID_PARAMETER;
    }
    uint64_t end_addr = base_address + length;

    /* Verify covered range is NonExistent BEFORE splitting. */
    uint64_t cur = base_address;
    while (cur < end_addr) {
        bool found = false;
        for (size_t i = 0; i < g_gcd_count; i++) {
            uint64_t start = g_gcd[i].BaseAddress;
            uint64_t end = start + g_gcd[i].Length;
            if (cur >= start && cur < end) {
                if (g_gcd[i].GcdMemoryType != EfiGcdMemoryTypeNonExistent) {
                    return EFI_ACCESS_DENIED;
                }
                cur = (end < end_addr) ? end : end_addr;
                found = true;
                break;
            }
        }
        if (!found) {
            return EFI_NOT_FOUND;
        }
    }

    if (!gcd_split_at(base_address) || !gcd_split_at(end_addr)) {
        return EFI_OUT_OF_RESOURCES;
    }

    /* Replace covered GCD entries with the new descriptor. */
    size_t dst = 0;
    for (size_t i = 0; i < g_gcd_count; i++) {
        uint64_t start = g_gcd[i].BaseAddress;
        uint64_t end = start + g_gcd[i].Length;
        if (start >= base_address && end <= end_addr) {
            continue;
        }
        g_gcd[dst++] = g_gcd[i];
    }
    g_gcd_count = dst;

    mock_gcd_add(base_address, length, gcd_memory_type, capabilities, 0, NULL);

    if (gcd_memory_type == EfiGcdMemoryTypeSystemMemory && (length >> EFI_PAGE_SHIFT) > 0) {
        mock_memmap_add(EfiConventionalMemory, base_address, length >> EFI_PAGE_SHIFT, capabilities);
    }

    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_gcd_set_memory_space_capabilities(
    efi_physical_address_t base_address,
    uint64_t length,
    uint64_t capabilities
) {
    if (g_gcd_fail_set_caps) {
        return EFI_UNSUPPORTED;
    }
    if (length == 0 || base_address + length <= base_address) {
        return EFI_INVALID_PARAMETER;
    }
    uint64_t end_addr = base_address + length;

    /*
     * Match real EDK2 DxeCore CoreConvertSpaceFields:
     *   - covered range must exist in GCD (not NonExistent)
     *   - new Capabilities must remain a superset of current Attributes
     */
    uint64_t cur = base_address;
    while (cur < end_addr) {
        bool found = false;
        for (size_t i = 0; i < g_gcd_count; i++) {
            uint64_t start = g_gcd[i].BaseAddress;
            uint64_t end = start + g_gcd[i].Length;
            if (cur >= start && cur < end) {
                if (g_gcd[i].GcdMemoryType == EfiGcdMemoryTypeNonExistent) {
                    return EFI_NOT_FOUND;
                }
                if ((capabilities & g_gcd[i].Attributes) != g_gcd[i].Attributes) {
                    return EFI_UNSUPPORTED;
                }
                cur = (end < end_addr) ? end : end_addr;
                found = true;
                break;
            }
        }
        if (!found) {
            return EFI_NOT_FOUND;
        }
    }

    if (!gcd_split_at(base_address) || !gcd_split_at(end_addr)) {
        return EFI_OUT_OF_RESOURCES;
    }

    for (size_t i = 0; i < g_gcd_count; i++) {
        uint64_t start = g_gcd[i].BaseAddress;
        uint64_t end = start + g_gcd[i].Length;
        if (start >= base_address && end <= end_addr) {
            g_gcd[i].Capabilities = capabilities;
        }
    }

    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_gcd_set_memory_space_attributes(
    efi_physical_address_t base_address,
    uint64_t length,
    uint64_t attributes
) {
    if (g_gcd_fail_set_attr) {
        return EFI_UNSUPPORTED;
    }
    if (length == 0 || base_address + length <= base_address) {
        return EFI_INVALID_PARAMETER;
    }
    uint64_t end_addr = base_address + length;

    /* Verify covered range exists in GCD and supports requested capabilities. */
    uint64_t cur = base_address;
    while (cur < end_addr) {
        bool found = false;
        for (size_t i = 0; i < g_gcd_count; i++) {
            uint64_t start = g_gcd[i].BaseAddress;
            uint64_t end = start + g_gcd[i].Length;
            if (cur >= start && cur < end) {
                if (g_gcd[i].GcdMemoryType == EfiGcdMemoryTypeNonExistent) {
                    return EFI_NOT_FOUND;
                }
                if ((g_gcd[i].Capabilities & attributes) != attributes) {
                    return EFI_UNSUPPORTED;
                }
                cur = (end < end_addr) ? end : end_addr;
                found = true;
                break;
            }
        }
        if (!found) {
            return EFI_NOT_FOUND;
        }
    }

    if (!gcd_split_at(base_address) || !gcd_split_at(end_addr)) {
        return EFI_OUT_OF_RESOURCES;
    }

    for (size_t i = 0; i < g_gcd_count; i++) {
        uint64_t start = g_gcd[i].BaseAddress;
        uint64_t end = start + g_gcd[i].Length;
        if (start >= base_address && end <= end_addr) {
            g_gcd[i].Attributes = attributes;
        }
    }

    /* Reflect updated attributes into GetMemoryMap descriptors covering [base_address, end_addr). */
    if (memmap_split_at(base_address) && memmap_split_at(end_addr)) {
        for (size_t i = 0; i < g_memmap_count; i++) {
            uint64_t start = g_memmap[i].PhysicalStart;
            uint64_t end = start + (g_memmap[i].NumberOfPages << EFI_PAGE_SHIFT);
            if (start >= base_address && end <= end_addr) {
                g_memmap[i].Attribute = attributes;
            }
        }
        g_memmap_key++;
    }

    return EFI_SUCCESS;
}

/* --- ACPI Table & SDT protocols --- */

void mock_acpi_install_existing(const void *table, size_t len) {
    if (table == NULL || len < sizeof(EFI_ACPI_SDT_HEADER) || g_acpi_count >= MOCK_MAX_ACPI_TABLES) {
        return;
    }
    uint8_t *copy = (uint8_t *)malloc(len);
    if (copy == NULL) {
        return;
    }
    memcpy(copy, table, len);
    g_acpi_tables[g_acpi_count].buf = copy;
    g_acpi_tables[g_acpi_count].len = len;
    g_acpi_tables[g_acpi_count].key = g_acpi_next_key++;
    g_acpi_count++;
}

size_t mock_acpi_table_count(void) {
    return g_acpi_count;
}

const void *mock_acpi_get_table(size_t index, size_t *out_len) {
    if (index >= g_acpi_count) {
        if (out_len != NULL) {
            *out_len = 0;
        }
        return NULL;
    }
    if (out_len != NULL) {
        *out_len = g_acpi_tables[index].len;
    }
    return g_acpi_tables[index].buf;
}

bool mock_acpi_has_signature(uint32_t sig) {
    for (size_t i = 0; i < g_acpi_count; i++) {
        if (g_acpi_tables[i].len >= sizeof(EFI_ACPI_SDT_HEADER)) {
            uint32_t table_sig = 0;
            memcpy(&table_sig, g_acpi_tables[i].buf, sizeof(table_sig));
            if (table_sig == sig) {
                return true;
            }
        }
    }
    return false;
}

static efi_status_t EFIAPI mock_acpi_install_table(
    EFI_ACPI_TABLE_PROTOCOL *self,
    const void *acpi_table_buffer,
    uintn_t acpi_table_buffer_size,
    uintn_t *table_key
) {
    (void)self;
    if (acpi_table_buffer == NULL || table_key == NULL ||
        acpi_table_buffer_size < sizeof(EFI_ACPI_SDT_HEADER)) {
        return EFI_INVALID_PARAMETER;
    }
    if (g_acpi_count >= MOCK_MAX_ACPI_TABLES) {
        return EFI_OUT_OF_RESOURCES;
    }

    uint8_t *copy = (uint8_t *)malloc((size_t)acpi_table_buffer_size);
    if (copy == NULL) {
        return EFI_OUT_OF_RESOURCES;
    }
    memcpy(copy, acpi_table_buffer, (size_t)acpi_table_buffer_size);

    /* Recalculate ACPI table checksum (offset 9 in EFI_ACPI_SDT_HEADER). */
    copy[9] = 0;
    copy[9] = acpi_compute_checksum(copy, (size_t)acpi_table_buffer_size);

    uintn_t key = g_acpi_next_key++;
    g_acpi_tables[g_acpi_count].buf = copy;
    g_acpi_tables[g_acpi_count].len = (size_t)acpi_table_buffer_size;
    g_acpi_tables[g_acpi_count].key = key;
    g_acpi_count++;

    *table_key = key;
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_acpi_uninstall_table(
    EFI_ACPI_TABLE_PROTOCOL *self,
    uintn_t table_key
) {
    (void)self;
    for (size_t i = 0; i < g_acpi_count; i++) {
        if (g_acpi_tables[i].key == table_key) {
            free(g_acpi_tables[i].buf);
            for (size_t j = i + 1; j < g_acpi_count; j++) {
                g_acpi_tables[j - 1] = g_acpi_tables[j];
            }
            g_acpi_count--;
            return EFI_SUCCESS;
        }
    }
    return EFI_NOT_FOUND;
}

static efi_status_t EFIAPI mock_acpi_sdt_get_table(
    uintn_t index,
    EFI_ACPI_SDT_HEADER **table,
    EFI_ACPI_TABLE_VERSION *version,
    uintn_t *table_key
) {
    if (table == NULL || version == NULL || table_key == NULL) {
        return EFI_INVALID_PARAMETER;
    }
    if (index >= g_acpi_count) {
        *table = NULL;
        return EFI_NOT_FOUND;
    }
    *table = (EFI_ACPI_SDT_HEADER *)g_acpi_tables[index].buf;
    *version = 0x1EU; /* ACPI 2.0+ bitmask */
    *table_key = g_acpi_tables[index].key;
    return EFI_SUCCESS;
}

/* --- SMBIOS protocol --- */

void mock_smbios_add_record(const void *record, size_t len) {
    if (record == NULL || len < sizeof(EFI_SMBIOS_TABLE_HEADER) ||
        g_smbios_count >= MOCK_MAX_SMBIOS) {
        return;
    }
    uint8_t *copy = (uint8_t *)malloc(len);
    if (copy == NULL) {
        return;
    }
    memcpy(copy, record, len);

    EFI_SMBIOS_TABLE_HEADER *hdr = (EFI_SMBIOS_TABLE_HEADER *)copy;
    if (hdr->Handle == 0) {
        hdr->Handle = (EFI_SMBIOS_HANDLE)(g_smbios_count + 1);
    }

    g_smbios_records[g_smbios_count].buf = copy;
    g_smbios_records[g_smbios_count].len = len;
    g_smbios_count++;
}

static efi_status_t EFIAPI mock_smbios_get_next(
    const EFI_SMBIOS_PROTOCOL *self,
    EFI_SMBIOS_HANDLE *smbios_handle,
    EFI_SMBIOS_TYPE *type,
    EFI_SMBIOS_TABLE_HEADER **record,
    efi_handle_t *producer_handle
) {
    (void)self;
    if (smbios_handle == NULL || record == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    size_t start_idx = 0;
    if (*smbios_handle != EFI_SMBIOS_HANDLE_PI_RESERVED) {
        bool found_prev = false;
        for (size_t i = 0; i < g_smbios_count; i++) {
            const EFI_SMBIOS_TABLE_HEADER *h = (const EFI_SMBIOS_TABLE_HEADER *)g_smbios_records[i].buf;
            if (h->Handle == *smbios_handle) {
                start_idx = i + 1;
                found_prev = true;
                break;
            }
        }
        if (!found_prev) {
            *smbios_handle = EFI_SMBIOS_HANDLE_PI_RESERVED;
            *record = NULL;
            return EFI_NOT_FOUND;
        }
    }

    for (size_t i = start_idx; i < g_smbios_count; i++) {
        EFI_SMBIOS_TABLE_HEADER *h = (EFI_SMBIOS_TABLE_HEADER *)g_smbios_records[i].buf;
        if (type != NULL && h->Type != *type) {
            continue;
        }
        *smbios_handle = h->Handle;
        *record = h;
        if (producer_handle != NULL) {
            *producer_handle = NULL;
        }
        return EFI_SUCCESS;
    }

    *smbios_handle = EFI_SMBIOS_HANDLE_PI_RESERVED;
    *record = NULL;
    return EFI_NOT_FOUND;
}

/* --- GOP protocol --- */

void mock_gop_clear(void) {
    memset(g_gop_modes, 0, sizeof(g_gop_modes));
    memset(&g_gop_mode, 0, sizeof(g_gop_mode));
    g_gop_mode.SizeOfInfo = sizeof(efi_gop_mode_info_t);
}

void mock_gop_add_mode(uint32_t w, uint32_t h, uint32_t pixel_format) {
    if (g_gop_mode.MaxMode >= MOCK_MAX_GOP_MODES) {
        return;
    }
    uint32_t idx = g_gop_mode.MaxMode++;
    efi_gop_mode_info_t *info = &g_gop_modes[idx];
    memset(info, 0, sizeof(*info));
    info->Version = 0;
    info->HorizontalResolution = w;
    info->VerticalResolution = h;
    info->PixelFormat = (efi_gop_pixel_format_t)pixel_format;
    info->PixelsPerScanLine = w;
    if (idx == 0) {
        g_gop_mode.Mode = 0;
        g_gop_mode.Information = &g_gop_modes[0];
    }
}

uint32_t mock_gop_current_mode(void) {
    return g_gop_mode.Mode;
}

void mock_gop_set_available(bool available) {
    g_gop_available = available;
}

static efi_status_t EFIAPI mock_gop_query_mode(
    void *self,
    uint32_t mode_number,
    uintn_t *size_of_info,
    efi_gop_mode_info_t **info
) {
    (void)self;
    if (size_of_info == NULL || info == NULL || mode_number >= g_gop_mode.MaxMode) {
        return EFI_INVALID_PARAMETER;
    }
    efi_gop_mode_info_t *copy = NULL;
    efi_status_t st = mock_allocate_pool(EfiBootServicesData, sizeof(*copy), (void **)&copy);
    if (EFI_ERROR(st)) {
        return st;
    }
    *copy = g_gop_modes[mode_number];
    *size_of_info = sizeof(*copy);
    *info = copy;
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_gop_set_mode(void *self, uint32_t mode_number) {
    (void)self;
    if (mode_number >= g_gop_mode.MaxMode) {
        return EFI_UNSUPPORTED;
    }
    g_gop_mode.Mode = mode_number;
    g_gop_mode.Information = &g_gop_modes[mode_number];
    return EFI_SUCCESS;
}

/* --- Console input / output --- */

void mock_conin_push_string(const char *s) {
    if (s == NULL) {
        return;
    }
    for (size_t i = 0; s[i] != '\0'; i++) {
        size_t next_tail = (g_conin_tail + 1U) % MOCK_CONIN_CAP;
        if (next_tail == g_conin_head) {
            break; /* Queue full */
        }
        g_conin_queue[g_conin_tail] = (wchar_t)(unsigned char)s[i];
        g_conin_tail = next_tail;
    }
}

static efi_status_t EFIAPI mock_conin_reset(void *self, boolean_t ext) {
    (void)self;
    (void)ext;
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_conin_read_key(void *self, efi_input_key_t *key) {
    (void)self;
    if (key == NULL) {
        return EFI_INVALID_PARAMETER;
    }
    if (g_conin_head == g_conin_tail) {
        return EFI_NOT_READY;
    }
    key->ScanCode = SCAN_NULL;
    key->UnicodeChar = g_conin_queue[g_conin_head];
    g_conin_head = (g_conin_head + 1U) % MOCK_CONIN_CAP;
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_wait_for_event(
    uintn_t number_of_events,
    efi_event_t *events,
    uintn_t *index
) {
    if (events == NULL || number_of_events == 0) {
        return EFI_INVALID_PARAMETER;
    }
    for (uintn_t i = 0; i < number_of_events; i++) {
        if (events[i] == g_con_in.WaitForKey) {
            if (g_conin_head != g_conin_tail) {
                if (index != NULL) {
                    *index = i;
                }
                return EFI_SUCCESS;
            }
            return EFI_NOT_READY;
        }
    }
    if (index != NULL) {
        *index = 0;
    }
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_conout_reset(void *self, boolean_t ext) {
    (void)self;
    (void)ext;
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_conout_output_string(void *self, wchar_t *str) {
    (void)self;
    (void)str;
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_conout_set_attribute(void *self, uintn_t attribute) {
    (void)self;
    g_con_out_mode.Attribute = (int32_t)attribute;
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_conout_clear_screen(void *self) {
    (void)self;
    return EFI_SUCCESS;
}

/* --- HISI SPI Flash protocol --- */

void mock_spi_init(size_t size_bytes, uint8_t fill_byte) {
    free(g_spi_buf);
    g_spi_buf = NULL;
    g_spi_size = 0;
    g_spi_write_count = 0;
    g_spi_erase_count = 0;
    g_spi_corrupt_write = false;

    if (size_bytes == 0) {
        return;
    }
    g_spi_buf = (uint8_t *)malloc(size_bytes);
    if (g_spi_buf == NULL) {
        return;
    }
    memset(g_spi_buf, fill_byte, size_bytes);
    g_spi_size = size_bytes;
}

uint8_t *mock_spi_buf(size_t *out_size) {
    if (out_size != NULL) {
        *out_size = g_spi_size;
    }
    return g_spi_buf;
}

void mock_spi_set_corrupt_write(bool enable) {
    g_spi_corrupt_write = enable;
}

size_t mock_spi_write_count(void) {
    return g_spi_write_count;
}

size_t mock_spi_erase_count(void) {
    return g_spi_erase_count;
}

static bool spi_range_valid(uint32_t offset, uint32_t length) {
    if (g_spi_buf == NULL) {
        return false;
    }
    if ((size_t)offset > g_spi_size || (size_t)length > g_spi_size - (size_t)offset) {
        return false;
    }
    return true;
}

static efi_status_t EFIAPI mock_spi_erase(
    HISI_SPI_FLASH_PROTOCOL *self,
    uint32_t offset,
    uint32_t length
) {
    (void)self;
    /* Match Hi1620 SFCDriver: Erase strictly requires 64 KiB block alignment. */
    if (length == 0 || (offset % 65536u) != 0 || (length % 65536u) != 0 ||
        !spi_range_valid(offset, length)) {
        return EFI_INVALID_PARAMETER;
    }
    memset(g_spi_buf + offset, 0xFF, length);
    g_spi_erase_count++;
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_spi_write(
    HISI_SPI_FLASH_PROTOCOL *self,
    uint32_t offset,
    const uint8_t *buffer,
    uint32_t length
) {
    (void)self;
    if (buffer == NULL || !spi_range_valid(offset, length)) {
        return EFI_INVALID_PARAMETER;
    }
    memcpy(g_spi_buf + offset, buffer, length);
    if (g_spi_corrupt_write && length > 0) {
        g_spi_buf[offset] ^= 0xFFU;
    }
    g_spi_write_count++;
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_spi_read(
    HISI_SPI_FLASH_PROTOCOL *self,
    uint32_t offset,
    uint8_t *buffer,
    uint32_t length
) {
    (void)self;
    if (buffer == NULL || !spi_range_valid(offset, length)) {
        return EFI_INVALID_PARAMETER;
    }
    memcpy(buffer, g_spi_buf + offset, length);
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_spi_erase_write(
    HISI_SPI_FLASH_PROTOCOL *self,
    uint32_t offset,
    const uint8_t *buffer,
    uint32_t length
) {
    efi_status_t st = mock_spi_erase(self, offset, length);
    if (EFI_ERROR(st)) {
        return st;
    }
    return mock_spi_write(self, offset, buffer, length);
}

/* --- Device Path & Chainload protocols --- */

static mock_devpath_t *alloc_mock_devpath(const char *text) {
    mock_devpath_t *dp = NULL;
    if (EFI_ERROR(mock_allocate_pool(EfiBootServicesData, sizeof(*dp), (void **)&dp))) {
        return NULL;
    }
    memset(dp, 0, sizeof(*dp));
    dp->hdr.Type = 0x04;
    dp->hdr.SubType = 0x04;
    uint16_t sz = (uint16_t)sizeof(*dp);
    dp->hdr.Length[0] = (uint8_t)(sz & 0xFFU);
    dp->hdr.Length[1] = (uint8_t)((sz >> 8) & 0xFFU);
    if (text != NULL) {
        snprintf(dp->text, sizeof(dp->text), "%s", text);
    }
    return dp;
}

static EFI_DEVICE_PATH_PROTOCOL *EFIAPI mock_dp_from_text_path(const wchar_t *wtext) {
    if (wtext == NULL) {
        return NULL;
    }
    char narrow[MOCK_DEVPATH_TEXT_MAX];
    size_t i = 0;
    for (; i + 1 < sizeof(narrow) && wtext[i] != 0; i++) {
        narrow[i] = (char)(wtext[i] & 0xFFU);
    }
    narrow[i] = '\0';
    mock_devpath_t *dp = alloc_mock_devpath(narrow);
    return (dp != NULL) ? &dp->hdr : NULL;
}

static wchar_t *EFIAPI mock_dp_to_text_path(
    const EFI_DEVICE_PATH_PROTOCOL *device_path,
    boolean_t display_only,
    boolean_t allow_shortcuts
) {
    (void)display_only;
    (void)allow_shortcuts;
    if (device_path == NULL) {
        return NULL;
    }
    const mock_devpath_t *dp = (const mock_devpath_t *)device_path;
    size_t len = strlen(dp->text);
    wchar_t *wbuf = NULL;
    if (EFI_ERROR(mock_allocate_pool(EfiBootServicesData, (len + 1U) * sizeof(wchar_t), (void **)&wbuf))) {
        return NULL;
    }
    for (size_t i = 0; i < len; i++) {
        wbuf[i] = (wchar_t)(unsigned char)dp->text[i];
    }
    wbuf[len] = 0;
    return wbuf;
}

static uintn_t EFIAPI mock_dp_get_size(const EFI_DEVICE_PATH_PROTOCOL *device_path) {
    if (device_path == NULL) {
        return 0;
    }
    return sizeof(mock_devpath_t);
}

static EFI_DEVICE_PATH_PROTOCOL *EFIAPI mock_dp_dup(const EFI_DEVICE_PATH_PROTOCOL *device_path) {
    if (device_path == NULL) {
        return NULL;
    }
    const mock_devpath_t *src = (const mock_devpath_t *)device_path;
    mock_devpath_t *dp = alloc_mock_devpath(src->text);
    return (dp != NULL) ? &dp->hdr : NULL;
}

static EFI_DEVICE_PATH_PROTOCOL *EFIAPI mock_dp_append_path(
    const EFI_DEVICE_PATH_PROTOCOL *src1,
    const EFI_DEVICE_PATH_PROTOCOL *src2
) {
    const mock_devpath_t *d1 = (const mock_devpath_t *)src1;
    const mock_devpath_t *d2 = (const mock_devpath_t *)src2;
    char combined[MOCK_DEVPATH_TEXT_MAX];
    snprintf(combined, sizeof(combined), "%s%s",
             (d1 != NULL) ? d1->text : "",
             (d2 != NULL) ? d2->text : "");
    mock_devpath_t *dp = alloc_mock_devpath(combined);
    return (dp != NULL) ? &dp->hdr : NULL;
}

static efi_status_t EFIAPI mock_load_image(
    boolean_t boot_policy,
    efi_handle_t parent_image_handle,
    efi_device_path_t *file_path,
    void *source_buffer,
    uintn_t source_size,
    efi_handle_t *image_handle
) {
    (void)boot_policy;
    (void)parent_image_handle;
    (void)source_buffer;
    (void)source_size;

    if (file_path == NULL || image_handle == NULL) {
        return EFI_INVALID_PARAMETER;
    }
    if (g_chainload_fail_load) {
        return EFI_NOT_FOUND;
    }

    const mock_devpath_t *dp = (const mock_devpath_t *)file_path;
    snprintf(g_last_loaded_path, sizeof(g_last_loaded_path), "%s", dp->text);
    *image_handle = (efi_handle_t)(uintptr_t)0xCAFE0001ULL;
    return EFI_SUCCESS;
}

static efi_status_t EFIAPI mock_start_image(
    efi_handle_t image_handle,
    uintn_t *exit_data_size,
    wchar_t **exit_data
) {
    (void)image_handle;
    if (exit_data_size != NULL) {
        *exit_data_size = 0;
    }
    if (exit_data != NULL) {
        *exit_data = NULL;
    }
    g_last_image_started = true;
    return EFI_SUCCESS;
}

const char *mock_last_loaded_path(void) {
    return g_last_loaded_path;
}

bool mock_last_image_started(void) {
    return g_last_image_started;
}

void mock_chainload_set_fail_load(bool fail) {
    g_chainload_fail_load = fail;
}

/* --- UEFI Runtime Services Variable store --- */

static bool var_name_eq(const wchar_t *a, const wchar_t *b) {
    if (a == NULL || b == NULL) {
        return false;
    }
    size_t i = 0;
    while (a[i] != 0 && b[i] != 0) {
        if (a[i] != b[i]) {
            return false;
        }
        i++;
    }
    return a[i] == 0 && b[i] == 0;
}

static bool var_name_fits(const wchar_t *src, size_t max_chars) {
    if (src == NULL || src[0] == 0 || max_chars < 2U) {
        return false;
    }
    for (size_t i = 0; i < max_chars; i++) {
        if (src[i] == 0) {
            return true;
        }
    }
    return false;
}

static size_t var_name_copy(wchar_t *dst, size_t dst_cap, const wchar_t *src) {
    size_t i = 0;
    while (i + 1U < dst_cap && src[i] != 0) {
        dst[i] = src[i];
        i++;
    }
    if (dst_cap > 0) {
        dst[i] = 0;
    }
    return i;
}

void mock_var_clear(void) {
    for (size_t i = 0; i < g_var_count; i++) {
        free(g_vars[i].data);
        g_vars[i].data = NULL;
    }
    g_var_count = 0;
    g_var_fail_write = false;
    g_var_write_count = 0;
}

static efi_status_t mock_var_store_set(
    const wchar_t *name,
    const efi_guid_t *guid,
    uint32_t attr,
    const void *data,
    size_t len
) {
    if (!var_name_fits(name, MOCK_VAR_NAME_MAX) || guid == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    size_t idx = g_var_count;
    for (size_t i = 0; i < g_var_count; i++) {
        if (var_name_eq(g_vars[i].name, name) && guid_eq(&g_vars[i].guid, guid)) {
            idx = i;
            break;
        }
    }

    if (len == 0) {
        if (idx < g_var_count) {
            free(g_vars[idx].data);
            g_vars[idx] = g_vars[g_var_count - 1];
            g_vars[g_var_count - 1].data = NULL;
            g_var_count--;
            return EFI_SUCCESS;
        }
        return EFI_NOT_FOUND;
    }

    if (data == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    if (idx == g_var_count && g_var_count >= MOCK_MAX_VARS) {
        return EFI_OUT_OF_RESOURCES;
    }

    uint8_t *copy = (uint8_t *)malloc(len);
    if (copy == NULL) {
        return EFI_OUT_OF_RESOURCES;
    }
    memcpy(copy, data, len);

    if (idx == g_var_count) {
        memset(&g_vars[idx], 0, sizeof(g_vars[idx]));
        var_name_copy(g_vars[idx].name, MOCK_VAR_NAME_MAX, name);
        g_vars[idx].guid = *guid;
        g_var_count++;
    } else {
        free(g_vars[idx].data);
    }

    g_vars[idx].attr = attr;
    g_vars[idx].data = copy;
    g_vars[idx].len = len;
    return EFI_SUCCESS;
}

void mock_var_set(const wchar_t *name, const efi_guid_t *guid, uint32_t attr,
                  const void *data, size_t len) {
    (void)mock_var_store_set(name, guid, attr, data, len);
}

bool mock_var_get(const wchar_t *name, const efi_guid_t *guid, uint32_t *out_attr,
                  void *out_data, size_t *inout_len) {
    if (name == NULL || guid == NULL) {
        return false;
    }
    for (size_t i = 0; i < g_var_count; i++) {
        if (var_name_eq(g_vars[i].name, name) && guid_eq(&g_vars[i].guid, guid)) {
            if (out_attr != NULL) {
                *out_attr = g_vars[i].attr;
            }
            if (inout_len != NULL) {
                size_t cap = *inout_len;
                *inout_len = g_vars[i].len;
                if (out_data != NULL && cap >= g_vars[i].len) {
                    memcpy(out_data, g_vars[i].data, g_vars[i].len);
                }
            }
            return true;
        }
    }
    return false;
}

void mock_var_set_fail_write(bool fail) {
    g_var_fail_write = fail;
}

size_t mock_var_write_count(void) {
    return g_var_write_count;
}

static efi_status_t EFIAPI mock_rt_get_variable(
    wchar_t *variable_name,
    efi_guid_t *vendor_guid,
    uint32_t *attributes,
    uintn_t *data_size,
    void *data
) {
    if (variable_name == NULL || variable_name[0] == 0 ||
        vendor_guid == NULL || data_size == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    for (size_t i = 0; i < g_var_count; i++) {
        if (var_name_eq(g_vars[i].name, variable_name) &&
            guid_eq(&g_vars[i].guid, vendor_guid)) {
            if (attributes != NULL) {
                *attributes = g_vars[i].attr;
            }
            if (*data_size < g_vars[i].len) {
                *data_size = (uintn_t)g_vars[i].len;
                return EFI_BUFFER_TOO_SMALL;
            }
            if (data == NULL) {
                return EFI_INVALID_PARAMETER;
            }
            memcpy(data, g_vars[i].data, g_vars[i].len);
            *data_size = (uintn_t)g_vars[i].len;
            return EFI_SUCCESS;
        }
    }

    return EFI_NOT_FOUND;
}

static efi_status_t EFIAPI mock_rt_set_variable(
    wchar_t *variable_name,
    efi_guid_t *vendor_guid,
    uint32_t attributes,
    uintn_t data_size,
    void *data
) {
    if (variable_name == NULL || variable_name[0] == 0 || vendor_guid == NULL) {
        return EFI_INVALID_PARAMETER;
    }
    if (data_size > 0 && data == NULL) {
        return EFI_INVALID_PARAMETER;
    }
    if (g_var_fail_write) {
        return EFI_DEVICE_ERROR;
    }

    /* Per UEFI Spec 8.2, Attributes == 0 or DataSize == 0 deletes the variable. */
    efi_status_t st = mock_var_store_set(
        variable_name,
        vendor_guid,
        attributes,
        data,
        (attributes == 0U) ? 0U : (size_t)data_size
    );
    if (!EFI_ERROR(st)) {
        g_var_write_count++;
    }
    return st;
}

/* --- LocateProtocol / OpenProtocol --- */

static efi_status_t EFIAPI mock_locate_protocol(
    efi_guid_t *protocol,
    void *registration,
    void **iface
) {
    (void)registration;
    if (protocol == NULL || iface == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    static const efi_guid_t gop_guid       = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
    static const efi_guid_t acpi_tbl_guid  = EFI_ACPI_TABLE_PROTOCOL_GUID;
    static const efi_guid_t acpi_sdt_guid  = EFI_ACPI_SDT_PROTOCOL_GUID;
    static const efi_guid_t smbios_guid    = EFI_SMBIOS_PROTOCOL_GUID;
    static const efi_guid_t hisi_spi_guid  = HISI_SPI_FLASH_PROTOCOL_GUID;
    static const efi_guid_t dp_from_guid   = EFI_DEVICE_PATH_FROM_TEXT_PROTOCOL_GUID;
    static const efi_guid_t dp_to_guid     = EFI_DEVICE_PATH_TO_TEXT_PROTOCOL_GUID;
    static const efi_guid_t dp_utils_guid  = EFI_DEVICE_PATH_UTILITIES_PROTOCOL_GUID;

    if (guid_eq(protocol, &gop_guid)) {
        if (!g_gop_available) {
            *iface = NULL;
            return EFI_NOT_FOUND;
        }
        *iface = &g_gop;
        return EFI_SUCCESS;
    }
    if (guid_eq(protocol, &acpi_tbl_guid)) {
        *iface = &g_acpi_table_proto;
        return EFI_SUCCESS;
    }
    if (guid_eq(protocol, &acpi_sdt_guid)) {
        *iface = &g_acpi_sdt_proto;
        return EFI_SUCCESS;
    }
    if (guid_eq(protocol, &smbios_guid)) {
        *iface = &g_smbios_proto;
        return EFI_SUCCESS;
    }
    if (guid_eq(protocol, &hisi_spi_guid)) {
        if (g_spi_buf == NULL) {
            *iface = NULL;
            return EFI_NOT_FOUND;
        }
        *iface = &g_hisi_spi;
        return EFI_SUCCESS;
    }
    if (guid_eq(protocol, &dp_from_guid)) {
        *iface = &g_dp_from_text;
        return EFI_SUCCESS;
    }
    if (guid_eq(protocol, &dp_to_guid)) {
        *iface = &g_dp_to_text;
        return EFI_SUCCESS;
    }
    if (guid_eq(protocol, &dp_utils_guid)) {
        *iface = &g_dp_utils;
        return EFI_SUCCESS;
    }

    *iface = NULL;
    return EFI_NOT_FOUND;
}

static efi_status_t EFIAPI mock_open_protocol(
    efi_handle_t handle,
    efi_guid_t *protocol,
    void **iface,
    efi_handle_t agent_handle,
    efi_handle_t controller_handle,
    uint32_t attributes
) {
    (void)agent_handle;
    (void)controller_handle;
    (void)attributes;

    if (protocol == NULL || iface == NULL) {
        return EFI_INVALID_PARAMETER;
    }

    static const efi_guid_t shell_guid = EFI_SHELL_PARAMETERS_PROTOCOL_GUID;
    static const efi_guid_t dp_guid    = EFI_DEVICE_PATH_PROTOCOL_GUID;
    static const efi_guid_t lip_guid   = EFI_LOADED_IMAGE_PROTOCOL_GUID;

    if (handle == IM && guid_eq(protocol, &shell_guid)) {
        if (!g_is_shell) {
            *iface = NULL;
            return EFI_UNSUPPORTED;
        }
        *iface = &g_shell_params;
        return EFI_SUCCESS;
    }

    if (handle == g_lip.DeviceHandle && guid_eq(protocol, &dp_guid)) {
        *iface = &g_boot_dev_node.hdr;
        return EFI_SUCCESS;
    }

    if (handle == IM && guid_eq(protocol, &lip_guid)) {
        *iface = &g_lip;
        return EFI_SUCCESS;
    }

    *iface = NULL;
    return EFI_UNSUPPORTED;
}

/* --- Master reset --- */

void mock_uefi_reset(void) {
    /* Free any tracked AllocatePool allocations */
    for (size_t i = 0; i < g_pool_count; i++) {
        free(g_pool_ptrs[i]);
    }
    g_pool_count = 0;

    /* Free ACPI table copies */
    for (size_t i = 0; i < g_acpi_count; i++) {
        free(g_acpi_tables[i].buf);
    }
    g_acpi_count = 0;
    g_acpi_next_key = 1;

    /* Free SMBIOS copies */
    for (size_t i = 0; i < g_smbios_count; i++) {
        free(g_smbios_records[i].buf);
    }
    g_smbios_count = 0;

    /* Free SPI buffer */
    free(g_spi_buf);
    g_spi_buf = NULL;
    g_spi_size = 0;
    g_spi_corrupt_write = false;
    g_spi_write_count = 0;
    g_spi_erase_count = 0;

    /* Reset UEFI variable store */
    mock_var_clear();

    /* Reset CPU / environment */
    g_midr_el1 = 0;
    g_is_shell = false;
    g_current_tpl = TPL_APPLICATION;

    /* Reset configuration tables */
    memset(g_config_tables, 0, sizeof(g_config_tables));
    g_config_table_count = 0;

    /* Reset memmap & GCD */
    g_memmap_count = 0;
    g_memmap_key = 1;
    g_memmap_fail_alloc = false;
    g_memmap_fail_free = false;
    g_gcd_count = 0;
    g_gcd_fail_add = false;
    g_gcd_fail_set_attr = false;
    g_gcd_fail_set_caps = false;

    /* Reset GOP */
    mock_gop_clear();
    g_gop_available = true;
    memset(&g_gop, 0, sizeof(g_gop));
    g_gop.QueryMode = mock_gop_query_mode;
    g_gop.SetMode = mock_gop_set_mode;
    g_gop.Mode = &g_gop_mode;

    /* Reset console */
    g_conin_head = 0;
    g_conin_tail = 0;
    memset(&g_con_in, 0, sizeof(g_con_in));
    g_con_in.Reset = mock_conin_reset;
    g_con_in.ReadKeyStroke = mock_conin_read_key;
    g_con_in.WaitForKey = (efi_event_t)&g_wait_for_key_sentinel;

    memset(&g_con_out_mode, 0, sizeof(g_con_out_mode));
    g_con_out_mode.Attribute = EFI_LIGHTGRAY;
    memset(&g_con_out, 0, sizeof(g_con_out));
    g_con_out.Reset = mock_conout_reset;
    g_con_out.OutputString = mock_conout_output_string;
    g_con_out.SetAttribute = mock_conout_set_attribute;
    g_con_out.ClearScreen = mock_conout_clear_screen;
    g_con_out.Mode = &g_con_out_mode;

    /* Reset Shell parameters */
    memset(&g_shell_params, 0, sizeof(g_shell_params));

    /* Reset SPI protocol */
    memset(&g_hisi_spi, 0, sizeof(g_hisi_spi));
    g_hisi_spi.Erase = mock_spi_erase;
    g_hisi_spi.Write = mock_spi_write;
    g_hisi_spi.Read = mock_spi_read;
    g_hisi_spi.EraseWrite = mock_spi_erase_write;

    /* Reset Device Path & Chainload */
    memset(&g_boot_dev_node, 0, sizeof(g_boot_dev_node));
    g_boot_dev_node.hdr.Type = 0x04;
    g_boot_dev_node.hdr.SubType = 0x01;
    g_boot_dev_node.hdr.Length[0] = (uint8_t)(sizeof(g_boot_dev_node) & 0xFFU);
    g_boot_dev_node.hdr.Length[1] = (uint8_t)((sizeof(g_boot_dev_node) >> 8) & 0xFFU);
    g_boot_dev_node.text[0] = '\0';

    memset(&g_dp_from_text, 0, sizeof(g_dp_from_text));
    g_dp_from_text.ConvertTextToDeviceNode = mock_dp_from_text_path;
    g_dp_from_text.ConvertTextToDevicePath = mock_dp_from_text_path;

    memset(&g_dp_to_text, 0, sizeof(g_dp_to_text));
    g_dp_to_text.ConvertDeviceNodeToText = mock_dp_to_text_path;
    g_dp_to_text.ConvertDevicePathToText = mock_dp_to_text_path;

    memset(&g_dp_utils, 0, sizeof(g_dp_utils));
    g_dp_utils.GetDevicePathSize = mock_dp_get_size;
    g_dp_utils.DuplicateDevicePath = mock_dp_dup;
    g_dp_utils.AppendDevicePath = mock_dp_append_path;
    g_dp_utils.AppendDeviceNode = mock_dp_append_path;

    g_last_loaded_path[0] = '\0';
    g_last_image_started = false;
    g_chainload_fail_load = false;

    /* Reset DXE Services */
    memset(&g_dxe_services, 0, sizeof(g_dxe_services));
    g_dxe_services.Hdr.Signature = EFI_DXE_SERVICES_SIGNATURE;
    g_dxe_services.Hdr.HeaderSize = (uint32_t)sizeof(EFI_DXE_SERVICES);
    g_dxe_services.AddMemorySpace = mock_gcd_add_memory_space;
    g_dxe_services.FreeMemorySpace = mock_gcd_free_memory_space;
    g_dxe_services.GetMemorySpaceDescriptor = mock_gcd_get_descriptor;
    g_dxe_services.SetMemorySpaceAttributes = mock_gcd_set_memory_space_attributes;
    g_dxe_services.SetMemorySpaceCapabilities = mock_gcd_set_memory_space_capabilities;

    /* Reset ACPI protocols */
    memset(&g_acpi_table_proto, 0, sizeof(g_acpi_table_proto));
    g_acpi_table_proto.InstallAcpiTable = mock_acpi_install_table;
    g_acpi_table_proto.UninstallAcpiTable = mock_acpi_uninstall_table;

    memset(&g_acpi_sdt_proto, 0, sizeof(g_acpi_sdt_proto));
    g_acpi_sdt_proto.AcpiVersion = 0x1EU;
    g_acpi_sdt_proto.GetAcpiTable = mock_acpi_sdt_get_table;

    /* Reset SMBIOS protocol */
    memset(&g_smbios_proto, 0, sizeof(g_smbios_proto));
    g_smbios_proto.GetNext = mock_smbios_get_next;
    g_smbios_proto.MajorVersion = 3;
    g_smbios_proto.MinorVersion = 2;

    /* Reset Boot Services */
    memset(&g_bs, 0, sizeof(g_bs));
    g_bs.RaiseTPL = mock_raise_tpl;
    g_bs.RestoreTPL = mock_restore_tpl;
    g_bs.AllocatePages = mock_allocate_pages;
    g_bs.FreePages = mock_free_pages;
    g_bs.GetMemoryMap = mock_get_memory_map;
    g_bs.AllocatePool = mock_allocate_pool;
    g_bs.FreePool = mock_free_pool;
    g_bs.WaitForEvent = mock_wait_for_event;
    g_bs.LoadImage = mock_load_image;
    g_bs.StartImage = mock_start_image;
    g_bs.Stall = mock_stall;
    g_bs.OpenProtocol = mock_open_protocol;
    g_bs.LocateProtocol = mock_locate_protocol;

    /* Reset Loaded Image Protocol */
    memset(&g_lip, 0, sizeof(g_lip));
    g_lip.Revision = 0x1000;
    g_lip.SystemTable = &g_st;
    g_lip.DeviceHandle = (efi_handle_t)&g_dev_handle_sentinel;
    g_lip.FilePath = &g_boot_dev_node.hdr;

    /* Reset Runtime Services */
    memset(&g_rt, 0, sizeof(g_rt));
    g_rt.GetVariable = mock_rt_get_variable;
    g_rt.SetVariable = mock_rt_set_variable;

    /* Reset System Table */
    memset(&g_st, 0, sizeof(g_st));
    g_st.ConIn = &g_con_in;
    g_st.ConOut = &g_con_out;
    g_st.StdErr = &g_con_out;
    g_st.RuntimeServices = &g_rt;
    g_st.BootServices = &g_bs;
    g_st.NumberOfTableEntries = 0;
    g_st.ConfigurationTable = g_config_tables;

    /* Bind globals */
    ST = &g_st;
    BS = &g_bs;
    RT = &g_rt;
    IM = (efi_handle_t)&g_im_sentinel;
    LIP = &g_lip;

    /* Register DXE Services table in ConfigurationTable by default */
    static const efi_guid_t dxe_guid = EFI_DXE_SERVICES_TABLE_GUID;
    mock_add_config_table(&dxe_guid, &g_dxe_services);
}
