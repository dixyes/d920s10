#ifndef ACPIFIX_UEFI_SMBIOS_H
#define ACPIFIX_UEFI_SMBIOS_H

#include "uefi/uefi_env.h"

#define EFI_SMBIOS_PROTOCOL_GUID \
    { 0x03583ff6, 0xcb36, 0x4940, { 0x94, 0x7e, 0xb9, 0xb3, 0x9f, 0x4a, 0xfa, 0xf7 } }

#define EFI_SMBIOS_HANDLE_PI_RESERVED      0xFFFEU
#define EFI_SMBIOS_TYPE_BIOS_INFORMATION   0U
#define EFI_SMBIOS_TYPE_SYSTEM_INFORMATION 1U

typedef struct _EFI_SMBIOS_PROTOCOL EFI_SMBIOS_PROTOCOL;

typedef uint16_t EFI_SMBIOS_HANDLE;
typedef uint8_t  EFI_SMBIOS_TYPE;

#pragma pack(push, 1)

typedef struct {
    EFI_SMBIOS_TYPE   Type;
    uint8_t           Length;
    EFI_SMBIOS_HANDLE Handle;
} EFI_SMBIOS_TABLE_HEADER;

typedef struct {
    uint16_t Size : 14;
    uint16_t Unit : 2;
} EXTENDED_BIOS_ROM_SIZE;

typedef struct {
    EFI_SMBIOS_TABLE_HEADER Hdr;
    uint8_t                 Vendor;
    uint8_t                 BiosVersion;
    uint16_t                BiosSegment;
    uint8_t                 BiosReleaseDate;
    uint8_t                 BiosSize;
    uint64_t                BiosCharacteristics;
    uint8_t                 BIOSCharacteristicsExtensionBytes[2];
    uint8_t                 SystemBiosMajorRelease;
    uint8_t                 SystemBiosMinorRelease;
    uint8_t                 EmbeddedControllerFirmwareMajorRelease;
    uint8_t                 EmbeddedControllerFirmwareMinorRelease;
    EXTENDED_BIOS_ROM_SIZE  ExtendedBiosSize;
} SMBIOS_TABLE_TYPE0;

typedef struct {
    EFI_SMBIOS_TABLE_HEADER Hdr;
    uint8_t                 Manufacturer;
    uint8_t                 ProductName;
    uint8_t                 Version;
    uint8_t                 SerialNumber;
    efi_guid_t              Uuid;
    uint8_t                 WakeUpType;
    uint8_t                 SKUNumber;
    uint8_t                 Family;
} SMBIOS_TABLE_TYPE1;

#pragma pack(pop)

_Static_assert(EFI_OFFSETOF(SMBIOS_TABLE_TYPE0, BiosCharacteristics) == 10,
               "SMBIOS_TABLE_TYPE0.BiosCharacteristics must be at offset 10");
_Static_assert(EFI_OFFSETOF(SMBIOS_TABLE_TYPE0, BIOSCharacteristicsExtensionBytes) == 18,
               "SMBIOS_TABLE_TYPE0.BIOSCharacteristicsExtensionBytes must be at offset 18");

typedef efi_status_t (EFIAPI *EFI_SMBIOS_ADD)(
    const EFI_SMBIOS_PROTOCOL *This,
    efi_handle_t               ProducerHandle,
    EFI_SMBIOS_HANDLE         *SmbiosHandle,
    EFI_SMBIOS_TABLE_HEADER   *Record
);

typedef efi_status_t (EFIAPI *EFI_SMBIOS_UPDATE_STRING)(
    const EFI_SMBIOS_PROTOCOL *This,
    EFI_SMBIOS_HANDLE         *SmbiosHandle,
    uintn_t                   *StringNumber,
    char                      *String
);

typedef efi_status_t (EFIAPI *EFI_SMBIOS_REMOVE)(
    const EFI_SMBIOS_PROTOCOL *This,
    EFI_SMBIOS_HANDLE          SmbiosHandle
);

typedef efi_status_t (EFIAPI *EFI_SMBIOS_GET_NEXT)(
    const EFI_SMBIOS_PROTOCOL *This,
    EFI_SMBIOS_HANDLE         *SmbiosHandle,
    EFI_SMBIOS_TYPE           *Type,
    EFI_SMBIOS_TABLE_HEADER  **Record,
    efi_handle_t              *ProducerHandle
);

struct _EFI_SMBIOS_PROTOCOL {
    EFI_SMBIOS_ADD           Add;
    EFI_SMBIOS_UPDATE_STRING UpdateString;
    EFI_SMBIOS_REMOVE        Remove;
    EFI_SMBIOS_GET_NEXT      GetNext;
    uint8_t                  MajorVersion;
    uint8_t                  MinorVersion;
};

#endif /* ACPIFIX_UEFI_SMBIOS_H */
