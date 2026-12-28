#ifndef ACPIFIX_UEFI_DXE_H
#define ACPIFIX_UEFI_DXE_H

#include "uefi/uefi_env.h"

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

typedef efi_status_t (EFIAPI *EFI_GET_MEMORY_SPACE_DESCRIPTOR)(
    efi_physical_address_t           BaseAddress,
    EFI_GCD_MEMORY_SPACE_DESCRIPTOR *Descriptor
);

typedef struct {
    efi_table_header_t              Hdr;
    EFI_ADD_MEMORY_SPACE            AddMemorySpace;
    void                           *AllocateMemorySpace;
    EFI_FREE_MEMORY_SPACE           FreeMemorySpace;
    void                           *RemoveMemorySpace;
    EFI_GET_MEMORY_SPACE_DESCRIPTOR GetMemorySpaceDescriptor;
    void                           *SetMemorySpaceAttributes;
    void                           *GetMemorySpaceMap;
} EFI_DXE_SERVICES;

#endif /* ACPIFIX_UEFI_DXE_H */
