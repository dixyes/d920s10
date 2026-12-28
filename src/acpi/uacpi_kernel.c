#include "acpi/uacpi_glue.h"
#include "common/log.h"
#include "uefi/uefi_env.h"

#pragma push_macro("_MSC_VER")
#undef _MSC_VER
#ifndef UACPI_OVERRIDE_TYPES
#define UACPI_OVERRIDE_TYPES
#endif
#include <uacpi/uacpi.h>
#pragma pop_macro("_MSC_VER")

#include "tlsf.h"

#define UACPI_KERNEL_ARENA_SIZE (8U * 1024U * 1024U) /* 8 MiB */

static const efi_guid_t k_acpi_guid  = ACPI_TABLE_GUID;
static const efi_guid_t k_acpi2_guid = ACPI_20_TABLE_GUID;

static void  *g_arena            = NULL;
static tlsf_t g_uacpi_kernel_tlsf = NULL;
static bool   g_uacpi_ready      = false;

uacpi_status uacpi_kernel_get_rsdp(uacpi_phys_addr *out_rsdp_address) {
    if (out_rsdp_address == NULL || ST == NULL || ST->ConfigurationTable == NULL) {
        return UACPI_STATUS_NOT_FOUND;
    }

    void *acpi1_rsdp = NULL;

    for (uintn_t i = 0; i < ST->NumberOfTableEntries; i++) {
        const efi_configuration_table_t *entry = &ST->ConfigurationTable[i];
        if (entry->VendorTable == NULL) {
            continue;
        }

        bool is_acpi2 = (memcmp(&entry->VendorGuid, &k_acpi2_guid, sizeof(k_acpi2_guid)) == 0);
        bool is_acpi1 = (!is_acpi2 &&
                         memcmp(&entry->VendorGuid, &k_acpi_guid, sizeof(k_acpi_guid)) == 0);
        if (!is_acpi2 && !is_acpi1) {
            continue;
        }

        if (memcmp("RSD PTR ", entry->VendorTable, 8) != 0) {
            continue;
        }

        if (is_acpi2) {
            *out_rsdp_address = (uacpi_phys_addr)(uintptr_t)entry->VendorTable;
            return UACPI_STATUS_OK;
        }

        if (acpi1_rsdp == NULL) {
            acpi1_rsdp = entry->VendorTable;
        }
    }

    if (acpi1_rsdp != NULL) {
        *out_rsdp_address = (uacpi_phys_addr)(uintptr_t)acpi1_rsdp;
        return UACPI_STATUS_OK;
    }

    return UACPI_STATUS_NOT_FOUND;
}

void *uacpi_kernel_map(uacpi_phys_addr addr, uacpi_size len) {
    (void)len;
    return (void *)(uintptr_t)addr;
}

void uacpi_kernel_unmap(void *addr, uacpi_size len) {
    (void)addr;
    (void)len;
}

void uacpi_kernel_log(uacpi_log_level lv, const uacpi_char *msg) {
    if (msg == NULL) {
        return;
    }

    switch (lv) {
    case UACPI_LOG_ERROR:
        log_error("uACPI ERROR: %s", msg);
        break;
    case UACPI_LOG_WARN:
        log_warn("uACPI WARN: %s", msg);
        break;
    case UACPI_LOG_INFO:
        log_verbose("uACPI INFO: %s", msg);
        break;
    case UACPI_LOG_TRACE:
        log_verbose("uACPI TRACE: %s", msg);
        break;
    case UACPI_LOG_DEBUG:
        log_verbose("uACPI DEBUG: %s", msg);
        break;
    default:
        log_verbose("uACPI: %s", msg);
        break;
    }
}

uacpi_handle uacpi_kernel_create_mutex(void) {
    return (uacpi_handle)1;
}

void uacpi_kernel_free_mutex(uacpi_handle handle) {
    (void)handle;
}

uacpi_status uacpi_kernel_acquire_mutex(uacpi_handle handle, uacpi_u16 timeout) {
    (void)handle;
    (void)timeout;
    return UACPI_STATUS_OK;
}

void uacpi_kernel_release_mutex(uacpi_handle handle) {
    (void)handle;
}

static int init_arena_once(void) {
    if (g_uacpi_kernel_tlsf != NULL) {
        return 0;
    }

    if (BS == NULL || BS->AllocatePool == NULL) {
        log_error("uACPI: BootServices AllocatePool unavailable\n");
        return -1;
    }

    efi_status_t ret = BS->AllocatePool(
        EfiBootServicesData, UACPI_KERNEL_ARENA_SIZE, &g_arena
    );
    if (ret != EFI_SUCCESS || g_arena == NULL) {
        log_error(
            "uACPI: AllocatePool(%u MiB) failed: 0x%016llx\n",
            (unsigned int)(UACPI_KERNEL_ARENA_SIZE / (1024U * 1024U)),
            (unsigned long long)ret
        );
        g_arena = NULL;
        return -1;
    }

    g_uacpi_kernel_tlsf = tlsf_create_with_pool(g_arena, UACPI_KERNEL_ARENA_SIZE);
    if (g_uacpi_kernel_tlsf == NULL) {
        log_error("uACPI: tlsf_create_with_pool failed\n");
        if (BS->FreePool != NULL) {
            (void)BS->FreePool(g_arena);
        }
        g_arena = NULL;
        return -1;
    }

    return 0;
}

uacpi_status uacpi_kernel_initialize(uacpi_init_level current_init_lvl) {
    (void)current_init_lvl;
    return init_arena_once() == 0 ? UACPI_STATUS_OK : UACPI_STATUS_OUT_OF_MEMORY;
}

void uacpi_kernel_deinitialize(void) {
    if (g_uacpi_kernel_tlsf != NULL) {
        tlsf_destroy(g_uacpi_kernel_tlsf);
        g_uacpi_kernel_tlsf = NULL;
    }

    if (g_arena != NULL) {
        if (BS != NULL && BS->FreePool != NULL) {
            efi_status_t ret = BS->FreePool(g_arena);
            if (ret != EFI_SUCCESS) {
                log_error(
                    "uACPI: deinitialize failed to free arena: 0x%016llx\n",
                    (unsigned long long)ret
                );
            }
        }
        g_arena = NULL;
    }
}

void *uacpi_kernel_alloc(uacpi_size size) {
    if (init_arena_once() != 0) {
        log_error("uACPI: uacpi_kernel_alloc failed to initialize arena\n");
        return UACPI_NULL;
    }
    return tlsf_malloc(g_uacpi_kernel_tlsf, size);
}

void uacpi_kernel_free(void *mem) {
    if (mem == NULL || g_uacpi_kernel_tlsf == NULL) {
        return;
    }
    tlsf_free(g_uacpi_kernel_tlsf, mem);
}

uacpi_u64 uacpi_kernel_get_nanoseconds_since_boot(void) {
#ifdef UNIT_TEST
    static uacpi_u64 monotonic_ns = 0;
    monotonic_ns += 1000ULL;
    return monotonic_ns;
#else
    static uacpi_u64 freq = 0;
    uacpi_u64 ticks = 0;

    if (freq == 0) {
        __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(freq));
        if (freq == 0) {
            return 0;
        }
    }
    __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(ticks));

    return (ticks / freq) * 1000000000ULL + ((ticks % freq) * 1000000000ULL) / freq;
#endif
}

void uacpi_kernel_sleep(uacpi_u64 msec) {
    if (BS != NULL && BS->Stall != NULL) {
        (void)BS->Stall((uintn_t)(msec * 1000ULL));
    }
}

void uacpi_kernel_stall(uacpi_u8 usec) {
    if (BS != NULL && BS->Stall != NULL) {
        (void)BS->Stall((uintn_t)usec);
    }
}

uacpi_handle uacpi_kernel_create_event(void) {
    return (uacpi_handle)1;
}

void uacpi_kernel_free_event(uacpi_handle handle) {
    (void)handle;
}

uacpi_bool uacpi_kernel_wait_for_event(uacpi_handle handle, uacpi_u16 timeout) {
    (void)handle;
    (void)timeout;
    return UACPI_TRUE;
}

void uacpi_kernel_signal_event(uacpi_handle handle) {
    (void)handle;
}

void uacpi_kernel_reset_event(uacpi_handle handle) {
    (void)handle;
}

uacpi_status uacpi_kernel_handle_firmware_request(uacpi_firmware_request *req) {
    (void)req;
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_io_map(
    uacpi_io_addr base, uacpi_size len, uacpi_handle *out_handle
) {
    (void)len;
    if (out_handle != NULL) {
        *out_handle = (uacpi_handle)(uintptr_t)base;
    }
    return UACPI_STATUS_OK;
}

void uacpi_kernel_io_unmap(uacpi_handle handle) {
    (void)handle;
}

uacpi_status uacpi_kernel_pci_device_open(
    uacpi_pci_address address, uacpi_handle *out_handle
) {
    (void)address;
    if (out_handle != NULL) {
        *out_handle = (uacpi_handle)1;
    }
    return UACPI_STATUS_OK;
}

void uacpi_kernel_pci_device_close(uacpi_handle handle) {
    (void)handle;
}

/* ARM64 has no x86 SystemIO port space; never dereference port numbers. */
uacpi_status uacpi_kernel_io_read8(
    uacpi_handle handle, uacpi_size offset, uacpi_u8 *out_value
) {
    (void)handle;
    (void)offset;
    if (out_value != NULL) {
        *out_value = 0;
    }
    return UACPI_STATUS_UNIMPLEMENTED;
}

uacpi_status uacpi_kernel_io_read16(
    uacpi_handle handle, uacpi_size offset, uacpi_u16 *out_value
) {
    (void)handle;
    (void)offset;
    if (out_value != NULL) {
        *out_value = 0;
    }
    return UACPI_STATUS_UNIMPLEMENTED;
}

uacpi_status uacpi_kernel_io_read32(
    uacpi_handle handle, uacpi_size offset, uacpi_u32 *out_value
) {
    (void)handle;
    (void)offset;
    if (out_value != NULL) {
        *out_value = 0;
    }
    return UACPI_STATUS_UNIMPLEMENTED;
}

uacpi_status uacpi_kernel_io_write8(
    uacpi_handle handle, uacpi_size offset, uacpi_u8 in_value
) {
    (void)handle;
    (void)offset;
    (void)in_value;
    return UACPI_STATUS_UNIMPLEMENTED;
}

uacpi_status uacpi_kernel_io_write16(
    uacpi_handle handle, uacpi_size offset, uacpi_u16 in_value
) {
    (void)handle;
    (void)offset;
    (void)in_value;
    return UACPI_STATUS_UNIMPLEMENTED;
}

uacpi_status uacpi_kernel_io_write32(
    uacpi_handle handle, uacpi_size offset, uacpi_u32 in_value
) {
    (void)handle;
    (void)offset;
    (void)in_value;
    return UACPI_STATUS_UNIMPLEMENTED;
}

/* PCI config space stubs (unused in reduced hardware mode). */
uacpi_status uacpi_kernel_pci_read8(
    uacpi_handle device, uacpi_size offset, uacpi_u8 *value
) {
    (void)device;
    (void)offset;
    if (value != NULL) {
        *value = 0xFFU;
    }
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_read16(
    uacpi_handle device, uacpi_size offset, uacpi_u16 *value
) {
    (void)device;
    (void)offset;
    if (value != NULL) {
        *value = 0xFFFFU;
    }
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_read32(
    uacpi_handle device, uacpi_size offset, uacpi_u32 *value
) {
    (void)device;
    (void)offset;
    if (value != NULL) {
        *value = 0xFFFFFFFFU;
    }
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_write8(
    uacpi_handle device, uacpi_size offset, uacpi_u8 value
) {
    (void)device;
    (void)offset;
    (void)value;
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_write16(
    uacpi_handle device, uacpi_size offset, uacpi_u16 value
) {
    (void)device;
    (void)offset;
    (void)value;
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_pci_write32(
    uacpi_handle device, uacpi_size offset, uacpi_u32 value
) {
    (void)device;
    (void)offset;
    (void)value;
    return UACPI_STATUS_OK;
}

/* Spinlock stubs (single-threaded UEFI boot environment). */
uacpi_handle uacpi_kernel_create_spinlock(void) {
    return (uacpi_handle)1;
}

void uacpi_kernel_free_spinlock(uacpi_handle handle) {
    (void)handle;
}

uacpi_cpu_flags uacpi_kernel_lock_spinlock(uacpi_handle handle) {
    (void)handle;
    return 0;
}

void uacpi_kernel_unlock_spinlock(uacpi_handle handle, uacpi_cpu_flags flags) {
    (void)handle;
    (void)flags;
}

/* Thread ID stub (single-threaded, non-NONE). */
uacpi_thread_id uacpi_kernel_get_thread_id(void) {
    return (uacpi_thread_id)1;
}

/* Interrupt stubs (unreachable in reduced hardware mode). */
uacpi_interrupt_state uacpi_kernel_disable_interrupts(void) {
    return 0;
}

void uacpi_kernel_restore_interrupts(uacpi_interrupt_state state) {
    (void)state;
}

uacpi_status uacpi_kernel_install_interrupt_handler(
    uacpi_u32 irq, uacpi_interrupt_handler handler, uacpi_handle ctx,
    uacpi_handle *out_irq_handle
) {
    (void)irq;
    (void)handler;
    (void)ctx;
    if (out_irq_handle != NULL) {
        *out_irq_handle = UACPI_NULL;
    }
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_uninstall_interrupt_handler(
    uacpi_interrupt_handler handler, uacpi_handle irq_handle
) {
    (void)handler;
    (void)irq_handle;
    return UACPI_STATUS_OK;
}

/* Work scheduling stubs (unused without notify/events). */
uacpi_status uacpi_kernel_schedule_work(
    uacpi_work_type type, uacpi_work_handler handler, uacpi_handle ctx
) {
    (void)type;
    (void)handler;
    (void)ctx;
    return UACPI_STATUS_OK;
}

uacpi_status uacpi_kernel_wait_for_work_completion(void) {
    return UACPI_STATUS_OK;
}

/* Shared lazy uACPI lifecycle API. */
int uacpi_glue_init(void) {
    if (g_uacpi_ready) {
        return 0;
    }

    uacpi_status st = uacpi_initialize(0);
    if (uacpi_unlikely_error(st)) {
        log_error("uACPI: uacpi_initialize failed: %s\n", uacpi_status_to_string(st));
        uacpi_state_reset();
        return -1;
    }

    st = uacpi_namespace_load();
    if (uacpi_unlikely_error(st)) {
        log_error("uACPI: uacpi_namespace_load failed: %s\n", uacpi_status_to_string(st));
        uacpi_state_reset();
        return -1;
    }

    g_uacpi_ready = true;
    return 0;
}

void uacpi_glue_shutdown(void) {
    if (!g_uacpi_ready) {
        return;
    }

    uacpi_state_reset();
    g_uacpi_ready = false;
}

bool uacpi_glue_is_ready(void) {
    return g_uacpi_ready;
}

size_t uacpi_glue_arena_size(void) {
    return (size_t)UACPI_KERNEL_ARENA_SIZE;
}
