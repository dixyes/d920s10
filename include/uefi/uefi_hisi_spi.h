#ifndef ACPIFIX_UEFI_HISI_SPI_H
#define ACPIFIX_UEFI_HISI_SPI_H

#include "uefi/uefi_env.h"

#define HISI_SPI_FLASH_PROTOCOL_GUID \
    { 0x339132dc, 0xced7, 0x4f84, { 0xaa, 0xe7, 0x2e, 0xc4, 0xf9, 0x14, 0x38, 0x2f } }

typedef struct _HISI_SPI_FLASH_PROTOCOL HISI_SPI_FLASH_PROTOCOL;

typedef efi_status_t (EFIAPI *HISI_SPI_FLASH_ERASE_INTERFACE)(
    HISI_SPI_FLASH_PROTOCOL *This,
    uint32_t                 Offset,
    uint32_t                 ulLength
);

typedef efi_status_t (EFIAPI *HISI_SPI_FLASH_WRITE_INTERFACE)(
    HISI_SPI_FLASH_PROTOCOL *This,
    uint32_t                 Offset,
    const uint8_t           *Buffer,
    uint32_t                 ulLength
);

typedef efi_status_t (EFIAPI *HISI_SPI_FLASH_READ_INTERFACE)(
    HISI_SPI_FLASH_PROTOCOL *This,
    uint32_t                 Offset,
    uint8_t                 *Buffer,
    uint32_t                 ulLength
);

typedef efi_status_t (EFIAPI *HISI_SPI_FLASH_ERASE_WRITE_INTERFACE)(
    HISI_SPI_FLASH_PROTOCOL *This,
    uint32_t                 Offset,
    const uint8_t           *Buffer,
    uint32_t                 ulLength
);

struct _HISI_SPI_FLASH_PROTOCOL {
    HISI_SPI_FLASH_ERASE_INTERFACE       Erase;
    HISI_SPI_FLASH_WRITE_INTERFACE       Write;
    HISI_SPI_FLASH_READ_INTERFACE        Read;
    HISI_SPI_FLASH_ERASE_WRITE_INTERFACE EraseWrite;
};

#endif /* ACPIFIX_UEFI_HISI_SPI_H */
