#ifndef ACPIFIX_UEFI_ACPI_H
#define ACPIFIX_UEFI_ACPI_H

#include "uefi/uefi_env.h"

#define EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER_REVISION 0x02U

#define EFI_ACPI_SDT_PROTOCOL_GUID \
    { 0xeb97088e, 0xcfdf, 0x49c6, { 0xbe, 0x4b, 0xd9, 0x06, 0xa5, 0xb2, 0x0e, 0x86 } }

#define EFI_ACPI_TABLE_PROTOCOL_GUID \
    { 0xffe06bdd, 0x6107, 0x46a6, { 0x7b, 0xb2, 0x5a, 0x9c, 0x7e, 0xc5, 0x27, 0x5c } }

/* Common ACPI table signatures (little-endian) */
#define EFI_ACPI_SIG_XSDT 0x54445358U /* "XSDT" */
#define EFI_ACPI_SIG_APIC 0x43495041U /* "APIC" (MADT) */
#define EFI_ACPI_SIG_PCCT 0x54434350U /* "PCCT" */
#define EFI_ACPI_SIG_DBG2 0x32474244U /* "DBG2" */
#define EFI_ACPI_SIG_SPCR 0x52435053U /* "SPCR" */
#define EFI_ACPI_SIG_SSDT 0x54445353U /* "SSDT" */
#define EFI_ACPI_SIG_DSDT 0x54445344U /* "DSDT" */

/* Generic Address Structure (GAS) Address Space IDs */
#define EFI_ACPI_GAS_SYSTEM_MEMORY 0U
#define EFI_ACPI_GAS_SYSTEM_IO     1U

/* Generic Address Structure (GAS) Access Sizes */
#define EFI_ACPI_GAS_ACCESS_UNDEFINED 0U
#define EFI_ACPI_GAS_ACCESS_BYTE      1U
#define EFI_ACPI_GAS_ACCESS_WORD      2U
#define EFI_ACPI_GAS_ACCESS_DWORD     3U
#define EFI_ACPI_GAS_ACCESS_QWORD     4U

#define EFI_ACPI_RESERVED_BYTE  0x00U
#define EFI_ACPI_RESERVED_DWORD 0x00000000U

/* DBG2 constants */
#define EFI_ACPI_DBG2_TABLE_REVISION 0U
#define EFI_ACPI_DBG2_DDI_REVISION   0U

#define EFI_ACPI_DBG2_PORT_TYPE_SERIAL                                                0x8000U
#define EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_FULL_16550                                  0x0000U
#define EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_16550_SUBSET_COMPATIBLE_WITH_MS_DBGP_SPEC   0x0001U
#define EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_ARM_PL011_UART                              0x0003U
#define EFI_ACPI_DBG2_PORT_TYPE_1394                                                  0x8001U
#define EFI_ACPI_DBG2_PORT_SUBTYPE_1394_STANDARD                                      0x0000U
#define EFI_ACPI_DBG2_PORT_TYPE_USB                                                   0x8002U
#define EFI_ACPI_DBG2_PORT_SUBTYPE_USB_XHCI                                           0x0000U
#define EFI_ACPI_DBG2_PORT_SUBTYPE_USB_EHCI                                           0x0001U
#define EFI_ACPI_DBG2_PORT_TYPE_NET                                                   0x8003U

#define EFI_ACPI_DBG2_NUMBER_DEBUG_DEVICE_INFO  1
#define EFI_ACPI_DBG2_NUMBER_OF_GENERIC_ADDRESS 1
#define EFI_ACPI_DBG2_NAMESPACE_STRING          "\\_SB.COM0"
#define EFI_ACPI_DBG2_NAMESPACE_STRING_SIZE     sizeof("\\_SB.COM0")
#define EFI_ACPI_DBG2_UART_LENGTH               0x1000U

/* SPCR constants */
#define EFI_ACPI_SPCR_TABLE_REVISION                0x02U
#define EFI_ACPI_SPCR_INTERFACE_TYPE_ARM_PL011_UART 0x03U
#define EFI_ACPI_SPCR_INTERRUPT_TYPE_GIC            0x08U
#define EFI_ACPI_SPCR_BAUD_RATE_115200              7U
#define EFI_ACPI_SPCR_PARITY_NONE                   0U
#define EFI_ACPI_SPCR_STOP_BITS_1                   1U
#define EFI_ACPI_SPCR_FLOW_CONTROL_NONE             0U
#define EFI_ACPI_SPCR_TERMINAL_TYPE_ANSI            3U

/* ARM ACPI table header defaults */
#define EFI_ACPI_ARM_OEM_ID           'H', 'I', 'S', 'I', ' ', ' '
#define EFI_ACPI_ARM_OEM_TABLE_ID     'H', 'I', 'P', '0', '8', ' ', ' ', ' '
#define EFI_ACPI_ARM_OEM_REVISION     0x00000000U
#define EFI_ACPI_ARM_CREATOR_ID       0x49534948U /* "HISI" */
#define EFI_ACPI_ARM_CREATOR_REVISION 0x20151124U

#define ARM_ACPI_HEADER(Signature, Type, Revision) { \
    (Signature),                                     \
    (uint32_t)sizeof(Type),                          \
    (Revision),                                      \
    0,                                               \
    { EFI_ACPI_ARM_OEM_ID },                         \
    { EFI_ACPI_ARM_OEM_TABLE_ID },                   \
    EFI_ACPI_ARM_OEM_REVISION,                       \
    EFI_ACPI_ARM_CREATOR_ID,                         \
    EFI_ACPI_ARM_CREATOR_REVISION                    \
}

#pragma pack(push, 1)

typedef struct {
    uint32_t Signature;
    uint32_t Length;
    uint8_t  Revision;
    uint8_t  Checksum;
    char     OemId[6];
    char     OemTableId[8];
    uint32_t OemRevision;
    uint32_t CreatorId;
    uint32_t CreatorRevision;
} EFI_ACPI_SDT_HEADER;

typedef EFI_ACPI_SDT_HEADER EFI_ACPI_DESCRIPTION_HEADER;

typedef struct {
    uint64_t Signature;
    uint8_t  Checksum;
    char     OemId[6];
    uint8_t  Revision;
    uint32_t RsdtAddress;
    uint32_t Length;
    uint64_t XsdtAddress;
    uint8_t  ExtendedChecksum;
    uint8_t  Reserved[3];
} EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER;

typedef struct {
    uint8_t  AddressSpaceId;
    uint8_t  RegisterBitWidth;
    uint8_t  RegisterBitOffset;
    uint8_t  AccessSize;
    uint64_t Address;
} EFI_ACPI_GAS;

typedef struct {
    uint8_t  Revision;
    uint16_t Length;
    uint8_t  NumberofGenericAddressRegisters;
    uint16_t NameSpaceStringLength;
    uint16_t NameSpaceStringOffset;
    uint16_t OemDataLength;
    uint16_t OemDataOffset;
    uint16_t PortType;
    uint16_t PortSubtype;
    uint8_t  Reserved[2];
    uint16_t BaseAddressRegisterOffset;
    uint16_t AddressSizeOffset;
} EFI_ACPI_DBG2_DEBUG_DEVICE_INFORMATION_STRUCT;

typedef struct {
    EFI_ACPI_DESCRIPTION_HEADER Header;
    uint32_t                    OffsetDbgDeviceInfo;
    uint32_t                    NumberDbgDeviceInfo;
} EFI_ACPI_DEBUG_PORT_2_DESCRIPTION_TABLE;

typedef struct {
    EFI_ACPI_DBG2_DEBUG_DEVICE_INFORMATION_STRUCT DdiHeader;
    EFI_ACPI_GAS Address[EFI_ACPI_DBG2_NUMBER_OF_GENERIC_ADDRESS];
    uint32_t     AddressSize[EFI_ACPI_DBG2_NUMBER_OF_GENERIC_ADDRESS];
    char         NamespaceString[EFI_ACPI_DBG2_NAMESPACE_STRING_SIZE];
} EFI_ACPI_DBG2_DDI_STRUCT;

typedef struct {
    EFI_ACPI_DEBUG_PORT_2_DESCRIPTION_TABLE Desc;
    EFI_ACPI_DBG2_DDI_STRUCT                Ddi[EFI_ACPI_DBG2_NUMBER_DEBUG_DEVICE_INFO];
} EFI_ACPI_DEBUG_PORT_2_TABLE;

typedef struct {
    EFI_ACPI_DESCRIPTION_HEADER Header;
    uint8_t      InterfaceType;
    uint8_t      Reserved1[3];
    EFI_ACPI_GAS BaseAddress;
    uint8_t      InterruptType;
    uint8_t      Irq;
    uint32_t     GlobalSystemInterrupt;
    uint8_t      BaudRate;
    uint8_t      Parity;
    uint8_t      StopBits;
    uint8_t      FlowControl;
    uint8_t      TerminalType;
    uint8_t      Reserved2;
    uint16_t     PciDeviceId;
    uint16_t     PciVendorId;
    uint8_t      PciBusNumber;
    uint8_t      PciDeviceNumber;
    uint8_t      PciFunctionNumber;
    uint32_t     PciFlags;
    uint8_t      PciSegment;
    uint32_t     Reserved3;
} EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE;

#pragma pack(pop)

_Static_assert(sizeof(EFI_ACPI_SDT_HEADER) == 36, "EFI_ACPI_SDT_HEADER must be 36 bytes");
_Static_assert(sizeof(EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER) == 36,
               "EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER must be 36 bytes");
_Static_assert(sizeof(EFI_ACPI_GAS) == 12, "EFI_ACPI_GAS must be 12 bytes");
_Static_assert(sizeof(EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE) == 80,
               "EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE must be 80 bytes");

typedef struct _EFI_ACPI_TABLE_PROTOCOL EFI_ACPI_TABLE_PROTOCOL;

typedef efi_status_t (EFIAPI *EFI_ACPI_TABLE_INSTALL_ACPI_TABLE)(
    EFI_ACPI_TABLE_PROTOCOL *This,
    const void              *AcpiTableBuffer,
    uintn_t                  AcpiTableBufferSize,
    uintn_t                 *TableKey
);

typedef efi_status_t (EFIAPI *EFI_ACPI_TABLE_UNINSTALL_ACPI_TABLE)(
    EFI_ACPI_TABLE_PROTOCOL *This,
    uintn_t                  TableKey
);

struct _EFI_ACPI_TABLE_PROTOCOL {
    EFI_ACPI_TABLE_INSTALL_ACPI_TABLE   InstallAcpiTable;
    EFI_ACPI_TABLE_UNINSTALL_ACPI_TABLE UninstallAcpiTable;
};

typedef uint32_t EFI_ACPI_TABLE_VERSION;

typedef efi_status_t (EFIAPI *EFI_ACPI_GET_ACPI_TABLE2)(
    uintn_t                 Index,
    EFI_ACPI_SDT_HEADER   **Table,
    EFI_ACPI_TABLE_VERSION *Version,
    uintn_t                *TableKey
);

typedef struct _EFI_ACPI_SDT_PROTOCOL {
    EFI_ACPI_TABLE_VERSION   AcpiVersion;
    EFI_ACPI_GET_ACPI_TABLE2 GetAcpiTable;
} EFI_ACPI_SDT_PROTOCOL;

#endif /* ACPIFIX_UEFI_ACPI_H */
