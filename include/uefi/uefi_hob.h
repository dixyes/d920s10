#ifndef ACPIFIX_UEFI_HOB_H
#define ACPIFIX_UEFI_HOB_H

#include "uefi/uefi_env.h"

/* From edk2/MdePkg/Include/Pi/PiHob.h */
#define EFI_HOB_LIST_GUID \
    { 0x7739f24c, 0x93d7, 0x11d4, { 0x9a, 0x3a, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d } }

#define EFI_HOB_TYPE_HANDOFF             0x0001U
#define EFI_HOB_TYPE_RESOURCE_DESCRIPTOR 0x0003U
#define EFI_HOB_TYPE_GUID_EXTENSION      0x0004U
#define EFI_HOB_TYPE_END_OF_HOB_LIST     0xFFFFU

#define EFI_RESOURCE_SYSTEM_MEMORY       0x00000000U

typedef struct {
    uint16_t HobType;
    uint16_t HobLength;
    uint32_t Reserved;
} EFI_HOB_GENERIC_HEADER;

typedef struct {
    EFI_HOB_GENERIC_HEADER Header;
    efi_guid_t             Name;
} EFI_HOB_GUID_TYPE;

typedef struct {
    EFI_HOB_GENERIC_HEADER Header;
    efi_guid_t             Owner;
    uint32_t               ResourceType;
    uint32_t               ResourceAttribute;
    efi_physical_address_t PhysicalStart;
    uint64_t               ResourceLength;
} EFI_HOB_RESOURCE_DESCRIPTOR;

#endif /* ACPIFIX_UEFI_HOB_H */
