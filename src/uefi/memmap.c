#include "uefi/uefi_helpers.h"
#include "common/log.h"

int uefi_memmap_fetch(
    efi_memory_descriptor_t **out_map,
    uintn_t *out_size,
    uintn_t *out_desc_size
) {
    if (out_map == NULL || out_size == NULL || out_desc_size == NULL) {
        return 1;
    }
    *out_map = NULL;
    *out_size = 0;
    *out_desc_size = 0;

    if (BS == NULL || BS->GetMemoryMap == NULL ||
        BS->AllocatePool == NULL || BS->FreePool == NULL) {
        log_error("uefi_memmap_fetch: BootServices unavailable\n");
        return 1;
    }

    uintn_t map_size = 0;
    uintn_t map_key = 0;
    uintn_t desc_size = 0;
    uint32_t desc_ver = 0;
    efi_memory_descriptor_t *buf = NULL;

    efi_status_t st = BS->GetMemoryMap(&map_size, NULL, &map_key, &desc_size, &desc_ver);
    if (st != EFI_BUFFER_TOO_SMALL || map_size == 0 ||
        desc_size < sizeof(efi_memory_descriptor_t)) {
        log_error("uefi_memmap_fetch: GetMemoryMap probe failed: 0x%016llx\n",
                  (unsigned long long)st);
        return 1;
    }

    for (int attempt = 0; attempt < 4; attempt++) {
        uintn_t pad = desc_size * 8U;
        if (pad / 8U != desc_size || map_size > UINT64_MAX - pad) {
            if (buf != NULL) {
                BS->FreePool(buf);
            }
            log_error("uefi_memmap_fetch: memory map size overflow\n");
            return 1;
        }
        uintn_t alloc_size = map_size + pad;

        if (buf != NULL) {
            BS->FreePool(buf);
            buf = NULL;
        }

        st = BS->AllocatePool(EfiLoaderData, alloc_size, (void **)&buf);
        if (EFI_ERROR(st) || buf == NULL) {
            log_error("uefi_memmap_fetch: AllocatePool(%llu) failed: 0x%016llx\n",
                      (unsigned long long)alloc_size, (unsigned long long)st);
            return 1;
        }

        map_size = alloc_size;
        st = BS->GetMemoryMap(&map_size, buf, &map_key, &desc_size, &desc_ver);
        if (!EFI_ERROR(st)) {
            if (desc_size < sizeof(efi_memory_descriptor_t)) {
                BS->FreePool(buf);
                log_error("uefi_memmap_fetch: invalid descriptor size %llu\n",
                          (unsigned long long)desc_size);
                return 1;
            }
            *out_map = buf;
            *out_size = map_size;
            *out_desc_size = desc_size;
            return 0;
        }

        if (st != EFI_BUFFER_TOO_SMALL) {
            BS->FreePool(buf);
            log_error("uefi_memmap_fetch: GetMemoryMap failed: 0x%016llx\n",
                      (unsigned long long)st);
            return 1;
        }
    }

    if (buf != NULL) {
        BS->FreePool(buf);
    }
    log_error("uefi_memmap_fetch: GetMemoryMap failed after retries\n");
    return 1;
}

bool uefi_memmap_find_addr(
    const efi_memory_descriptor_t *map,
    uintn_t map_size,
    uintn_t desc_size,
    uint64_t addr,
    efi_memory_descriptor_t *out_desc
) {
    if (map == NULL || desc_size < sizeof(efi_memory_descriptor_t) || map_size < desc_size) {
        return false;
    }

    const uint8_t *base = (const uint8_t *)map;
    uintn_t count = map_size / desc_size;

    for (uintn_t i = 0; i < count; i++) {
        efi_memory_descriptor_t d;
        memcpy(&d, base + i * desc_size, sizeof(d));

        if (d.NumberOfPages == 0 || d.NumberOfPages > (UINT64_MAX >> EFI_PAGE_SHIFT)) {
            continue;
        }

        uint64_t start = d.PhysicalStart;
        uint64_t len   = d.NumberOfPages << EFI_PAGE_SHIFT;
        uint64_t end   = start + len;
        if (end < start) {
            continue;
        }

        if (addr >= start && addr < end) {
            if (out_desc != NULL) {
                *out_desc = d;
            }
            return true;
        }
    }

    return false;
}
