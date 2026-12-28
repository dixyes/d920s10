#include "core/fix.h"
#include "core/context.h"
#include "common/log.h"
#include "uefi/uefi_dxe.h"
#include "uefi/uefi_helpers.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef UNIT_TEST
static uint64_t g_test_stack_addr = 0ULL;

void fix_memmap_set_test_stack_addr(uint64_t addr) {
    g_test_stack_addr = addr;
}
#endif

uint64_t fix_memmap_probe_addr(void) {
#ifdef UNIT_TEST
    if (g_test_stack_addr != 0ULL) {
        return g_test_stack_addr;
    }
#endif
    volatile uint64_t stack_marker = 0ULL;
    volatile uintptr_t addr = (uintptr_t)&stack_marker;
    return (uint64_t)addr;
}

static fix_probe_t memmap_locate_hole(
    boot_context_t *ctx,
    uint64_t *out_sp_addr,
    uint64_t *out_gap_start,
    uint64_t *out_gap_end,
    const char **reason
) {
    if (ctx == NULL) {
        if (reason != NULL) {
            *reason = "invalid boot context";
        }
        return FIX_PROBE_ERROR;
    }
    if (BS == NULL || BS->FreePool == NULL) {
        log_error("fix_memmap: BootServices unavailable\n");
        if (reason != NULL) {
            *reason = "BootServices unavailable";
        }
        return FIX_PROBE_ERROR;
    }

    uint64_t sp_addr = fix_memmap_probe_addr();
    if (out_sp_addr != NULL) {
        *out_sp_addr = sp_addr;
    }

    efi_memory_descriptor_t *map = NULL;
    uintn_t map_size = 0;
    uintn_t desc_size = 0;
    if (uefi_memmap_fetch(&map, &map_size, &desc_size) != 0) {
        if (reason != NULL) {
            *reason = "failed to fetch UEFI memory map";
        }
        return FIX_PROBE_ERROR;
    }

    if (uefi_memmap_find_addr(map, map_size, desc_size, sp_addr, NULL)) {
        BS->FreePool(map);
        if (reason != NULL) {
            *reason = "stack already covered";
        }
        return FIX_PROBE_SKIP;
    }

    uint64_t gap_start = 0ULL;
    uint64_t gap_end = ~0ULL;
    bool have_start = false;
    bool have_end = false;

    const uint8_t *base = (const uint8_t *)map;
    uintn_t count = map_size / desc_size;
    for (uintn_t i = 0; i < count; i++) {
        efi_memory_descriptor_t d;
        memcpy(&d, base + i * desc_size, sizeof(d));
        if (d.NumberOfPages == 0ULL || d.NumberOfPages > (UINT64_MAX >> EFI_PAGE_SHIFT)) {
            continue;
        }
        uint64_t start = d.PhysicalStart;
        uint64_t len   = d.NumberOfPages << EFI_PAGE_SHIFT;
        uint64_t end   = start + len;
        if (end < start) {
            continue;
        }
        if (end <= sp_addr) {
            if (!have_start || end > gap_start) {
                gap_start = end;
                have_start = true;
            }
        }
        if (start > sp_addr) {
            if (!have_end || start < gap_end) {
                gap_end = start;
                have_end = true;
            }
        }
    }
    BS->FreePool(map);

    if (!have_start || !have_end || gap_start >= gap_end ||
        (gap_start & 0xFFFULL) != 0ULL || (gap_end & 0xFFFULL) != 0ULL) {
        log_error("fix_memmap: invalid gap around sp=0x%016llx (start=0x%016llx end=0x%016llx)\n",
                  (unsigned long long)sp_addr,
                  (unsigned long long)gap_start,
                  (unsigned long long)gap_end);
        if (reason != NULL) {
            *reason = "invalid undeclared gap around stack";
        }
        return FIX_PROBE_ERROR;
    }

    if (!uefi_hob_confirms_system_memory(ctx->hob_list, gap_start, gap_end)) {
        log_error("fix_memmap: gap [0x%016llx, 0x%016llx) not backed by EFI_RESOURCE_SYSTEM_MEMORY HOB, refusing\n",
                  (unsigned long long)gap_start,
                  (unsigned long long)gap_end);
        if (reason != NULL) {
            *reason = "gap not backed by system memory HOB";
        }
        return FIX_PROBE_ERROR;
    }

    if (ctx->dxe_services == NULL ||
        ctx->dxe_services->Hdr.Signature != EFI_DXE_SERVICES_SIGNATURE ||
        ctx->dxe_services->GetMemorySpaceDescriptor == NULL ||
        ctx->dxe_services->AddMemorySpace == NULL ||
        ctx->dxe_services->FreeMemorySpace == NULL) {
        log_error("fix_memmap: EFI_DXE_SERVICES not found or invalid\n");
        if (reason != NULL) {
            *reason = "EFI_DXE_SERVICES unavailable";
        }
        return FIX_PROBE_ERROR;
    }

    if (out_gap_start != NULL) {
        *out_gap_start = gap_start;
    }
    if (out_gap_end != NULL) {
        *out_gap_end = gap_end;
    }

    return FIX_PROBE_APPLY;
}

static fix_probe_t fix_memmap_probe(boot_context_t *ctx, const char **reason) {
    return memmap_locate_hole(ctx, NULL, NULL, NULL, reason);
}

static fix_status_t fix_memmap_apply(boot_context_t *ctx) {
    uint64_t sp_addr = 0ULL;
    uint64_t gap_start = 0ULL;
    uint64_t gap_end = 0ULL;
    const char *reason = NULL;

    fix_probe_t probe_res = memmap_locate_hole(ctx, &sp_addr, &gap_start, &gap_end, &reason);
    if (probe_res == FIX_PROBE_SKIP) {
        return FIX_STATUS_SKIPPED;
    }
    if (probe_res != FIX_PROBE_APPLY) {
        return FIX_STATUS_FAILED;
    }

    if (BS == NULL || BS->RaiseTPL == NULL || BS->RestoreTPL == NULL ||
        BS->AllocatePages == NULL || BS->FreePool == NULL) {
        log_error("fix_memmap: required BootServices unavailable\n");
        return FIX_STATUS_FAILED;
    }

    uint64_t gap_len = gap_end - gap_start;
    log_info("fix_memmap: stack 0x%016llx in undeclared hole [0x%016llx, 0x%016llx) (%llu pages)\n",
             (unsigned long long)sp_addr,
             (unsigned long long)gap_start,
             (unsigned long long)gap_end,
             (unsigned long long)(gap_len >> EFI_PAGE_SHIFT));

    EFI_DXE_SERVICES *gDS = ctx->dxe_services;
    bool repaired_any = false;

    for (uint64_t cur = gap_start; cur < gap_end; ) {
        EFI_GCD_MEMORY_SPACE_DESCRIPTOR gcd;
        memset(&gcd, 0, sizeof(gcd));
        efi_status_t st = gDS->GetMemorySpaceDescriptor(cur, &gcd);
        if (EFI_ERROR(st)) {
            log_error("fix_memmap: GetMemorySpaceDescriptor(0x%016llx) failed: 0x%016llx\n",
                      (unsigned long long)cur, (unsigned long long)st);
            return FIX_STATUS_FAILED;
        }

        uint64_t gcd_end = gcd.BaseAddress + gcd.Length;
        if (gcd.Length == 0ULL || gcd_end < gcd.BaseAddress || gcd_end <= cur) {
            log_error("fix_memmap: invalid GCD entry at 0x%016llx (base=0x%016llx len=0x%llx)\n",
                      (unsigned long long)cur,
                      (unsigned long long)gcd.BaseAddress,
                      (unsigned long long)gcd.Length);
            return FIX_STATUS_FAILED;
        }

        uint64_t seg_end = (gcd_end < gap_end) ? gcd_end : gap_end;
        uint64_t seg_len = seg_end - cur;
        if (seg_len == 0ULL || (cur & 0xFFFULL) != 0ULL || (seg_len & 0xFFFULL) != 0ULL) {
            log_error("fix_memmap: unaligned GCD segment [0x%016llx, 0x%016llx)\n",
                      (unsigned long long)cur, (unsigned long long)seg_end);
            return FIX_STATUS_FAILED;
        }

        log_verbose("fix_memmap: gcd [0x%016llx, 0x%016llx) type=%d attr=0x%llx cap=0x%llx img=%p\n",
                    (unsigned long long)cur,
                    (unsigned long long)seg_end,
                    (int)gcd.GcdMemoryType,
                    (unsigned long long)gcd.Attributes,
                    (unsigned long long)gcd.Capabilities,
                    gcd.ImageHandle);

        if (gcd.GcdMemoryType == EfiGcdMemoryTypeNonExistent) {
            efi_tpl_t old_tpl = BS->RaiseTPL(TPL_NOTIFY);
            efi_status_t st_free = EFI_SUCCESS;
            if (gcd.ImageHandle != NULL) {
                st_free = gDS->FreeMemorySpace(cur, seg_len);
            }

            efi_status_t st_add = EFI_ABORTED;
            if (!EFI_ERROR(st_free)) {
                st_add = gDS->AddMemorySpace(
                    EfiGcdMemoryTypeSystemMemory,
                    cur,
                    seg_len,
                    EFI_MEMORY_WC | EFI_MEMORY_WT | EFI_MEMORY_WB
                );
            }

            efi_status_t st_alloc = EFI_ABORTED;
            efi_physical_address_t alloc_addr = cur;
            if (!EFI_ERROR(st_add)) {
                st_alloc = BS->AllocatePages(
                    AllocateAddress,
                    EfiBootServicesData,
                    (uintn_t)(seg_len >> EFI_PAGE_SHIFT),
                    &alloc_addr
                );
            }
            BS->RestoreTPL(old_tpl);

            if (EFI_ERROR(st_free)) {
                log_error("fix_memmap: FreeMemorySpace([0x%016llx, +0x%llx)) failed: 0x%016llx\n",
                          (unsigned long long)cur,
                          (unsigned long long)seg_len,
                          (unsigned long long)st_free);
                return FIX_STATUS_FAILED;
            }
            if (EFI_ERROR(st_add)) {
                log_error("fix_memmap: AddMemorySpace([0x%016llx, +0x%llx)) failed: 0x%016llx\n",
                          (unsigned long long)cur,
                          (unsigned long long)seg_len,
                          (unsigned long long)st_add);
                return FIX_STATUS_FAILED;
            }
            if (EFI_ERROR(st_alloc)) {
                log_error("fix_memmap: AllocatePages([0x%016llx, +0x%llx)) failed: 0x%016llx\n",
                          (unsigned long long)cur,
                          (unsigned long long)seg_len,
                          (unsigned long long)st_alloc);
                return FIX_STATUS_FAILED;
            }
            repaired_any = true;
        }

        cur = seg_end;
    }

    if (!repaired_any) {
        log_error("fix_memmap: no NonExistent GCD sub-ranges found in hole\n");
        return FIX_STATUS_FAILED;
    }

    efi_memory_descriptor_t *map = NULL;
    uintn_t map_size = 0;
    uintn_t desc_size = 0;
    if (uefi_memmap_fetch(&map, &map_size, &desc_size) != 0) {
        return FIX_STATUS_FAILED;
    }

    efi_memory_descriptor_t verify_desc;
    memset(&verify_desc, 0, sizeof(verify_desc));
    bool ok = uefi_memmap_find_addr(map, map_size, desc_size, sp_addr, &verify_desc);
    BS->FreePool(map);

    if (!ok || verify_desc.Type != (uint32_t)EfiBootServicesData) {
        log_error("fix_memmap: verification failed for sp=0x%016llx (found=%d type=%u)\n",
                  (unsigned long long)sp_addr, ok ? 1 : 0, (unsigned)verify_desc.Type);
        return FIX_STATUS_FAILED;
    }

    log_ok("fix_memmap: verified [0x%016llx, +0x%llx) type=BootSvcData attr=0x%llx\n",
           (unsigned long long)verify_desc.PhysicalStart,
           (unsigned long long)(verify_desc.NumberOfPages << EFI_PAGE_SHIFT),
           (unsigned long long)verify_desc.Attribute);
    return FIX_STATUS_OK;
}

const fix_module_t g_fix_memmap = {
    .name            = "memmap",
    .description     = "Repair undeclared RAM hole covering UEFI stack in GetMemoryMap",
    .phase           = PHASE_MEMORY,
    .priority        = 10,
    .default_enabled = true,
    .probe           = fix_memmap_probe,
    .apply           = fix_memmap_apply,
};
