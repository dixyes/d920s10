#ifndef ACPIFIX_UEFI_DXE_H
#define ACPIFIX_UEFI_DXE_H

#include "uefi/uefi_env.h"

#include <stddef.h>

#ifndef EFI_MEMORY_UC
#define EFI_MEMORY_UC      0x0000000000000001ULL
#endif
#ifndef EFI_MEMORY_WC
#define EFI_MEMORY_WC      0x0000000000000002ULL
#endif
#ifndef EFI_MEMORY_WT
#define EFI_MEMORY_WT      0x0000000000000004ULL
#endif
#ifndef EFI_MEMORY_WB
#define EFI_MEMORY_WB      0x0000000000000008ULL
#endif
#ifndef EFI_MEMORY_RUNTIME
#define EFI_MEMORY_RUNTIME 0x8000000000000000ULL
#endif

/* From edk2/MdePkg/Include/Pi/PiDxeCis.h */
#define EFI_DXE_SERVICES_TABLE_GUID \
    { 0x05ad34ba, 0x6f02, 0x4214, { 0x95, 0x2e, 0x4d, 0xa0, 0x39, 0x8e, 0x2b, 0xb9 } }

#define EFI_DXE_SERVICES_SIGNATURE 0x565245535f455844ULL

typedef enum {
    EfiGcdMemoryTypeNonExistent    = 0,
    EfiGcdMemoryTypeReserved       = 1,
    EfiGcdMemoryTypeSystemMemory   = 2,
    EfiGcdMemoryTypeMemoryMappedIo = 3,
    EfiGcdMemoryTypePersistent     = 4,
    EfiGcdMemoryTypeMoreReliable   = 5,
    EfiGcdMemoryTypeMaximum        = 6
} EFI_GCD_MEMORY_TYPE;

typedef struct {
    efi_physical_address_t BaseAddress;
    uint64_t               Length;
    uint64_t               Capabilities;
    uint64_t               Attributes;
    EFI_GCD_MEMORY_TYPE    GcdMemoryType;
    efi_handle_t           ImageHandle;
    efi_handle_t           DeviceHandle;
} EFI_GCD_MEMORY_SPACE_DESCRIPTOR;

typedef efi_status_t (EFIAPI *EFI_ADD_MEMORY_SPACE)(
    EFI_GCD_MEMORY_TYPE    GcdMemoryType,
    efi_physical_address_t BaseAddress,
    uint64_t               Length,
    uint64_t               Capabilities
);

typedef efi_status_t (EFIAPI *EFI_FREE_MEMORY_SPACE)(
    efi_physical_address_t BaseAddress,
    uint64_t               Length
);

typedef efi_status_t (EFIAPI *EFI_REMOVE_MEMORY_SPACE)(
    efi_physical_address_t BaseAddress,
    uint64_t               Length
);

typedef efi_status_t (EFIAPI *EFI_GET_MEMORY_SPACE_DESCRIPTOR)(
    efi_physical_address_t           BaseAddress,
    EFI_GCD_MEMORY_SPACE_DESCRIPTOR *Descriptor
);

typedef efi_status_t (EFIAPI *EFI_SET_MEMORY_SPACE_ATTRIBUTES)(
    efi_physical_address_t BaseAddress,
    uint64_t               Length,
    uint64_t               Attributes
);

typedef efi_status_t (EFIAPI *EFI_SET_MEMORY_SPACE_CAPABILITIES)(
    efi_physical_address_t BaseAddress,
    uint64_t               Length,
    uint64_t               Capabilities
);

typedef struct {
    efi_table_header_t                Hdr;
    EFI_ADD_MEMORY_SPACE              AddMemorySpace;
    void                             *AllocateMemorySpace;
    EFI_FREE_MEMORY_SPACE             FreeMemorySpace;
    EFI_REMOVE_MEMORY_SPACE           RemoveMemorySpace;
    EFI_GET_MEMORY_SPACE_DESCRIPTOR   GetMemorySpaceDescriptor;
    EFI_SET_MEMORY_SPACE_ATTRIBUTES   SetMemorySpaceAttributes;
    void                             *GetMemorySpaceMap;
    void                             *AddIoSpace;
    void                             *AllocateIoSpace;
    void                             *FreeIoSpace;
    void                             *RemoveIoSpace;
    void                             *GetIoSpaceDescriptor;
    void                             *GetIoSpaceMap;
    void                             *Dispatch;
    void                             *Schedule;
    void                             *Trust;
    void                             *ProcessFirmwareVolume;
    EFI_SET_MEMORY_SPACE_CAPABILITIES SetMemorySpaceCapabilities;
} EFI_DXE_SERVICES;

_Static_assert(offsetof(EFI_DXE_SERVICES, SetMemorySpaceCapabilities) == 0xA0U,
               "SetMemorySpaceCapabilities offset mismatch");

#endif /* ACPIFIX_UEFI_DXE_H */
