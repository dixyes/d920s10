#ifndef ACPIFIX_UEFI_ENV_H
#define ACPIFIX_UEFI_ENV_H

#ifndef UNIT_TEST

#include <uefi.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef simple_input_interface_t       efi_simple_text_input_protocol_t;
typedef simple_text_output_interface_t efi_simple_text_output_protocol_t;

static inline uint64_t arch_read_midr_el1(void) {
    uint64_t val = 0;
#if defined(__aarch64__) || defined(_M_ARM64)
    __asm__ volatile("mrs %0, midr_el1" : "=r"(val));
#endif
    return val;
}

#else /* UNIT_TEST */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef EFIAPI
#define EFIAPI
#endif

typedef int64_t  intn_t;
typedef uint64_t uintn_t;
typedef uint8_t  boolean_t;
typedef char     char_t;
typedef uint64_t efi_status_t;
typedef uint64_t efi_tpl_t;
typedef uint64_t efi_physical_address_t;
typedef uint64_t efi_virtual_address_t;
typedef void    *efi_handle_t;
typedef void    *efi_event_t;

typedef struct {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
} efi_guid_t;

typedef struct {
    uint8_t Type;
    uint8_t SubType;
    uint8_t Length[2];
} efi_device_path_t;

typedef struct {
    uint32_t               Type;
    uint32_t               Pad;
    efi_physical_address_t PhysicalStart;
    efi_virtual_address_t  VirtualStart;
    uint64_t               NumberOfPages;
    uint64_t               Attribute;
} efi_memory_descriptor_t;

typedef struct {
    uint64_t Signature;
    uint32_t Revision;
    uint32_t HeaderSize;
    uint32_t CRC32;
    uint32_t Reserved;
} efi_table_header_t;

#define EFIERR(a)            (0x8000000000000000ULL | (uint64_t)(unsigned int)(a))
#define EFI_ERROR_MASK       0x8000000000000000ULL
#define EFI_ERROR(a)         (((intn_t)(a)) < 0)

#define EFI_SUCCESS               0ULL
#define EFI_LOAD_ERROR            EFIERR(1)
#define EFI_INVALID_PARAMETER     EFIERR(2)
#define EFI_UNSUPPORTED           EFIERR(3)
#define EFI_BAD_BUFFER_SIZE       EFIERR(4)
#define EFI_BUFFER_TOO_SMALL      EFIERR(5)
#define EFI_NOT_READY             EFIERR(6)
#define EFI_DEVICE_ERROR          EFIERR(7)
#define EFI_WRITE_PROTECTED       EFIERR(8)
#define EFI_OUT_OF_RESOURCES      EFIERR(9)
#define EFI_NOT_FOUND             EFIERR(14)
#define EFI_ACCESS_DENIED         EFIERR(15)
#define EFI_TIMEOUT               EFIERR(18)
#define EFI_ABORTED               EFIERR(21)
#define EFI_CRC_ERROR             EFIERR(27)
#define EFI_END_OF_FILE           EFIERR(31)

#define EFI_SIGNATURE_16(A, B)             ((uint16_t)(A) | ((uint16_t)(B) << 8))
#define EFI_SIGNATURE_32(A, B, C, D)       ((uint32_t)EFI_SIGNATURE_16(A, B) | ((uint32_t)EFI_SIGNATURE_16(C, D) << 16))
#define EFI_SIGNATURE_64(A, B, C, D, E, F, G, H) \
    ((uint64_t)EFI_SIGNATURE_32(A, B, C, D) | ((uint64_t)EFI_SIGNATURE_32(E, F, G, H) << 32))

#define TPL_APPLICATION 4
#define TPL_CALLBACK    8
#define TPL_NOTIFY      16
#define TPL_HIGH_LEVEL  31

#define EFI_PAGE_SIZE  4096U
#define EFI_PAGE_MASK  0xFFFU
#define EFI_PAGE_SHIFT 12U
#define EFI_SIZE_TO_PAGES(a) (((a) >> EFI_PAGE_SHIFT) + (((a) & EFI_PAGE_MASK) ? 1U : 0U))

#define NextMemoryDescriptor(Ptr, Size) ((efi_memory_descriptor_t *)(((uint8_t *)(Ptr)) + (Size)))

#define EFI_MEMORY_UC      0x0000000000000001ULL
#define EFI_MEMORY_WC      0x0000000000000002ULL
#define EFI_MEMORY_WT      0x0000000000000004ULL
#define EFI_MEMORY_WB      0x0000000000000008ULL
#define EFI_MEMORY_UCE     0x0000000000000010ULL
#define EFI_MEMORY_WP      0x0000000000001000ULL
#define EFI_MEMORY_RP      0x0000000000002000ULL
#define EFI_MEMORY_XP      0x0000000000004000ULL
#define EFI_MEMORY_RUNTIME 0x8000000000000000ULL
#define EFI_MEMORY_DESCRIPTOR_VERSION 1U

#define EFI_OPEN_PROTOCOL_BY_HANDLE_PROTOCOL  0x00000001U
#define EFI_OPEN_PROTOCOL_GET_PROTOCOL        0x00000002U
#define EFI_OPEN_PROTOCOL_TEST_PROTOCOL       0x00000004U
#define EFI_OPEN_PROTOCOL_BY_CHILD_CONTROLLER 0x00000008U
#define EFI_OPEN_PROTOCOL_BY_DRIVER           0x00000010U
#define EFI_OPEN_PROTOCOL_EXCLUSIVE           0x00000020U

#define EFI_VARIABLE_NON_VOLATILE                          0x00000001U
#define EFI_VARIABLE_BOOTSERVICE_ACCESS                    0x00000002U
#define EFI_VARIABLE_RUNTIME_ACCESS                        0x00000004U

#define ACPI_TABLE_GUID \
    { 0xeb9d2d30, 0x2d88, 0x11d3, { 0x9a, 0x16, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d } }
#define ACPI_20_TABLE_GUID \
    { 0x8868e871, 0xe4f1, 0x11d3, { 0xbc, 0x22, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81 } }
#define SMBIOS_TABLE_GUID \
    { 0xeb9d2d31, 0x2d88, 0x11d3, { 0x9a, 0x16, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d } }
#define SMBIOS3_TABLE_GUID \
    { 0xf2fd1544, 0x9794, 0x4a2c, { 0x99, 0x2e, 0xe5, 0xbb, 0xcf, 0x20, 0xe3, 0x94 } }
#define EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID \
    { 0x9042a9de, 0x23dc, 0x4a38, { 0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a } }
#define EFI_LOADED_IMAGE_PROTOCOL_GUID \
    { 0x5b1b31a1, 0x9562, 0x11d2, { 0x8e, 0x3f, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } }
#define EFI_DEVICE_PATH_PROTOCOL_GUID \
    { 0x09576e91, 0x6d3f, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } }

#define EFI_BLACK        0x00
#define EFI_BLUE         0x01
#define EFI_GREEN        0x02
#define EFI_CYAN         (EFI_BLUE | EFI_GREEN)
#define EFI_RED          0x04
#define EFI_MAGENTA      (EFI_BLUE | EFI_RED)
#define EFI_BROWN        (EFI_GREEN | EFI_RED)
#define EFI_LIGHTGRAY    (EFI_BLUE | EFI_GREEN | EFI_RED)
#define EFI_BRIGHT       0x08
#define EFI_DARKGRAY     (EFI_BRIGHT)
#define EFI_LIGHTBLUE    (EFI_BLUE | EFI_BRIGHT)
#define EFI_LIGHTGREEN   (EFI_GREEN | EFI_BRIGHT)
#define EFI_LIGHTCYAN    (EFI_CYAN | EFI_BRIGHT)
#define EFI_LIGHTRED     (EFI_RED | EFI_BRIGHT)
#define EFI_LIGHTMAGENTA (EFI_MAGENTA | EFI_BRIGHT)
#define EFI_YELLOW       (EFI_BROWN | EFI_BRIGHT)
#define EFI_WHITE        (EFI_BLUE | EFI_GREEN | EFI_RED | EFI_BRIGHT)
#define EFI_TEXT_ATTR(f, b) ((f) | ((b) << 4))

#define CHAR_NULL            0x0000
#define CHAR_BACKSPACE       0x0008
#define CHAR_TAB             0x0009
#define CHAR_LINEFEED        0x000A
#define CHAR_CARRIAGE_RETURN 0x000D
#define SCAN_NULL            0x0000
#define SCAN_ESC             0x0017

typedef enum {
    AllocateAnyPages,
    AllocateMaxAddress,
    AllocateAddress,
    MaxAllocateType
} efi_allocate_type_t;

typedef enum {
    EfiReservedMemoryType,
    EfiLoaderCode,
    EfiLoaderData,
    EfiBootServicesCode,
    EfiBootServicesData,
    EfiRuntimeServicesCode,
    EfiRuntimeServicesData,
    EfiConventionalMemory,
    EfiUnusableMemory,
    EfiACPIReclaimMemory,
    EfiACPIMemoryNVS,
    EfiMemoryMappedIO,
    EfiMemoryMappedIOPortSpace,
    EfiPalCode,
    EfiPersistentMemory,
    EfiUnacceptedMemoryType,
    EfiMaxMemoryType
} efi_memory_type_t;

typedef enum {
    TimerCancel,
    TimerPeriodic,
    TimerRelative,
    TimerTypeMax
} efi_timer_delay_t;

typedef enum {
    AllHandles,
    ByRegisterNotify,
    ByProtocol
} efi_locate_search_type_t;

typedef enum {
    EfiResetCold,
    EfiResetWarm,
    EfiResetShutdown
} efi_reset_type_t;

typedef struct {
    uint16_t ScanCode;
    wchar_t  UnicodeChar;
} efi_input_key_t;

typedef efi_status_t (EFIAPI *efi_input_reset_t)(void *This, boolean_t ExtendedVerification);
typedef efi_status_t (EFIAPI *efi_input_read_key_t)(void *This, efi_input_key_t *Key);

typedef struct {
    efi_input_reset_t    Reset;
    efi_input_read_key_t ReadKeyStroke;
    efi_event_t          WaitForKey;
} simple_input_interface_t;

typedef simple_input_interface_t efi_simple_text_input_protocol_t;

typedef efi_status_t (EFIAPI *efi_text_reset_t)(void *This, boolean_t ExtendedVerification);
typedef efi_status_t (EFIAPI *efi_text_output_string_t)(void *This, wchar_t *String);
typedef efi_status_t (EFIAPI *efi_text_test_string_t)(void *This, wchar_t *String);
typedef efi_status_t (EFIAPI *efi_text_query_mode_t)(void *This, uintn_t ModeNumber, uintn_t *Column, uintn_t *Row);
typedef efi_status_t (EFIAPI *efi_text_set_mode_t)(void *This, uintn_t ModeNumber);
typedef efi_status_t (EFIAPI *efi_text_set_attribute_t)(void *This, uintn_t Attribute);
typedef efi_status_t (EFIAPI *efi_text_clear_screen_t)(void *This);
typedef efi_status_t (EFIAPI *efi_text_set_cursor_t)(void *This, uintn_t Column, uintn_t Row);
typedef efi_status_t (EFIAPI *efi_text_enable_cursor_t)(void *This, boolean_t Enable);

typedef struct {
    int32_t   MaxMode;
    int32_t   Mode;
    int32_t   Attribute;
    int32_t   CursorColumn;
    int32_t   CursorRow;
    boolean_t CursorVisible;
} simple_text_output_mode_t;

typedef struct {
    efi_text_reset_t         Reset;
    efi_text_output_string_t OutputString;
    efi_text_test_string_t   TestString;
    efi_text_query_mode_t    QueryMode;
    efi_text_set_mode_t      SetMode;
    efi_text_set_attribute_t SetAttribute;
    efi_text_clear_screen_t  ClearScreen;
    efi_text_set_cursor_t    SetCursorPosition;
    efi_text_enable_cursor_t EnableCursor;
    simple_text_output_mode_t *Mode;
} simple_text_output_interface_t;

typedef simple_text_output_interface_t efi_simple_text_output_protocol_t;

typedef enum {
    PixelRedGreenBlueReserved8BitPerColor,
    PixelBlueGreenRedReserved8BitPerColor,
    PixelBitMask,
    PixelBltOnly,
    PixelFormatMax
} efi_gop_pixel_format_t;

typedef enum {
    EfiBltVideoFill,
    EfiBltVideoToBltBuffer,
    EfiBltBufferToVideo,
    EfiBltVideoToVideo,
    EfiGraphicsOutputBltOperationMax
} efi_gop_blt_operation_t;

typedef struct {
    uint32_t RedMask;
    uint32_t GreenMask;
    uint32_t BlueMask;
    uint32_t ReservedMask;
} efi_gop_pixel_bitmask_t;

typedef struct {
    uint32_t                Version;
    uint32_t                HorizontalResolution;
    uint32_t                VerticalResolution;
    efi_gop_pixel_format_t  PixelFormat;
    efi_gop_pixel_bitmask_t PixelInformation;
    uint32_t                PixelsPerScanLine;
} efi_gop_mode_info_t;

typedef struct {
    uint32_t               MaxMode;
    uint32_t               Mode;
    efi_gop_mode_info_t   *Information;
    uintn_t                SizeOfInfo;
    efi_physical_address_t FrameBufferBase;
    uintn_t                FrameBufferSize;
} efi_gop_mode_t;

typedef efi_status_t (EFIAPI *efi_gop_query_mode_t)(
    void *This, uint32_t ModeNumber, uintn_t *SizeOfInfo, efi_gop_mode_info_t **Info
);
typedef efi_status_t (EFIAPI *efi_gop_set_mode_t)(void *This, uint32_t ModeNumber);
typedef efi_status_t (EFIAPI *efi_gop_blt_t)(
    void *This, uint32_t *BltBuffer, efi_gop_blt_operation_t BltOperation,
    uintn_t SourceX, uintn_t SourceY, uintn_t DestinationX, uintn_t DestinationY,
    uintn_t Width, uintn_t Height, uintn_t Delta
);

typedef struct {
    efi_gop_query_mode_t QueryMode;
    efi_gop_set_mode_t   SetMode;
    efi_gop_blt_t        Blt;
    efi_gop_mode_t      *Mode;
} efi_gop_t;

typedef struct {
    efi_handle_t AgentHandle;
    efi_handle_t ControllerHandle;
    uint32_t     Attributes;
    uint32_t     OpenCount;
} efi_open_protocol_information_entry_t;

typedef efi_tpl_t (EFIAPI *efi_raise_tpl_t)(efi_tpl_t NewTpl);
typedef efi_tpl_t (EFIAPI *efi_restore_tpl_t)(efi_tpl_t OldTpl);
typedef efi_status_t (EFIAPI *efi_allocate_pages_t)(
    efi_allocate_type_t Type, efi_memory_type_t MemoryType,
    uintn_t NoPages, efi_physical_address_t *Memory
);
typedef efi_status_t (EFIAPI *efi_free_pages_t)(efi_physical_address_t Memory, uintn_t NoPages);
typedef efi_status_t (EFIAPI *efi_get_memory_map_t)(
    uintn_t *MemoryMapSize, efi_memory_descriptor_t *MemoryMap,
    uintn_t *MapKey, uintn_t *DescriptorSize, uint32_t *DescriptorVersion
);
typedef efi_status_t (EFIAPI *efi_allocate_pool_t)(efi_memory_type_t PoolType, uintn_t Size, void **Buffer);
typedef efi_status_t (EFIAPI *efi_free_pool_t)(void *Buffer);
typedef void (EFIAPI *efi_event_notify_t)(efi_event_t Event, void *Context);
typedef efi_status_t (EFIAPI *efi_create_event_t)(
    uint32_t Type, efi_tpl_t NotifyTpl, efi_event_notify_t NotifyFunction,
    void *NextContext, efi_event_t *Event
);
typedef efi_status_t (EFIAPI *efi_set_timer_t)(efi_event_t Event, efi_timer_delay_t Type, uint64_t TriggerTime);
typedef efi_status_t (EFIAPI *efi_wait_for_event_t)(uintn_t NumberOfEvents, efi_event_t *Event, uintn_t *Index);
typedef efi_status_t (EFIAPI *efi_signal_event_t)(efi_event_t Event);
typedef efi_status_t (EFIAPI *efi_close_event_t)(efi_event_t Event);
typedef efi_status_t (EFIAPI *efi_check_event_t)(efi_event_t Event);
typedef efi_status_t (EFIAPI *efi_handle_protocol_t)(efi_handle_t Handle, efi_guid_t *Protocol, void **Interface);
typedef efi_status_t (EFIAPI *efi_register_protocol_notify_t)(efi_guid_t *Protocol, efi_event_t Event, void **Registration);
typedef efi_status_t (EFIAPI *efi_locate_handle_t)(
    efi_locate_search_type_t SearchType, efi_guid_t *Protocol,
    void *SearchKey, uintn_t *BufferSize, efi_handle_t *Buffer
);
typedef efi_status_t (EFIAPI *efi_locate_device_path_t)(
    efi_guid_t *Protocol, efi_device_path_t **DevicePath, efi_handle_t *Device
);
typedef efi_status_t (EFIAPI *efi_install_configuration_table_t)(efi_guid_t *Guid, void *Table);
typedef efi_status_t (EFIAPI *efi_image_load_t)(
    boolean_t BootPolicy, efi_handle_t ParentImageHandle, efi_device_path_t *FilePath,
    void *SourceBuffer, uintn_t SourceSize, efi_handle_t *ImageHandle
);
typedef efi_status_t (EFIAPI *efi_image_start_t)(
    efi_handle_t ImageHandle, uintn_t *ExitDataSize, wchar_t **ExitData
);
typedef efi_status_t (EFIAPI *efi_exit_t)(
    efi_handle_t ImageHandle, efi_status_t ExitStatus, uintn_t ExitDataSize, wchar_t *ExitData
);
typedef efi_status_t (EFIAPI *efi_exit_boot_services_t)(efi_handle_t ImageHandle, uintn_t MapKey);
typedef efi_status_t (EFIAPI *efi_get_next_monotonic_t)(uint64_t *Count);
typedef efi_status_t (EFIAPI *efi_stall_t)(uintn_t Microseconds);
typedef efi_status_t (EFIAPI *efi_set_watchdog_timer_t)(
    uintn_t Timeout, uint64_t WatchdogCode, uintn_t DataSize, wchar_t *WatchdogData
);
typedef efi_status_t (EFIAPI *efi_connect_controller_t)(
    efi_handle_t ControllerHandle, efi_handle_t *DriverImageHandle,
    efi_device_path_t *RemainingDevicePath, boolean_t Recursive
);
typedef efi_status_t (EFIAPI *efi_disconnect_controller_t)(
    efi_handle_t ControllerHandle, efi_handle_t DriverImageHandle, efi_handle_t ChildHandle
);
typedef efi_status_t (EFIAPI *efi_open_protocol_t)(
    efi_handle_t Handle, efi_guid_t *Protocol, void **Interface,
    efi_handle_t AgentHandle, efi_handle_t ControllerHandle, uint32_t Attributes
);
typedef efi_status_t (EFIAPI *efi_close_protocol_t)(
    efi_handle_t Handle, efi_guid_t *Protocol, efi_handle_t AgentHandle, efi_handle_t ControllerHandle
);
typedef efi_status_t (EFIAPI *efi_open_protocol_information_t)(
    efi_handle_t Handle, efi_guid_t *Protocol,
    efi_open_protocol_information_entry_t **EntryBuffer, uintn_t *EntryCount
);
typedef efi_status_t (EFIAPI *efi_protocols_per_handle_t)(
    efi_handle_t Handle, efi_guid_t ***ProtocolBuffer, uintn_t *ProtocolBufferCount
);
typedef efi_status_t (EFIAPI *efi_locate_handle_buffer_t)(
    efi_locate_search_type_t SearchType, efi_guid_t *Protocol,
    void *SearchKey, uintn_t *NoHandles, efi_handle_t **Handles
);
typedef efi_status_t (EFIAPI *efi_locate_protocol_t)(efi_guid_t *Protocol, void *Registration, void **Interface);
typedef efi_status_t (EFIAPI *efi_calculate_crc32_t)(void *Data, uintn_t DataSize, uint32_t *Crc32);

typedef struct {
    efi_table_header_t                Hdr;

    efi_raise_tpl_t                   RaiseTPL;
    efi_restore_tpl_t                 RestoreTPL;

    efi_allocate_pages_t              AllocatePages;
    efi_free_pages_t                  FreePages;
    efi_get_memory_map_t              GetMemoryMap;
    efi_allocate_pool_t               AllocatePool;
    efi_free_pool_t                   FreePool;

    efi_create_event_t                CreateEvent;
    efi_set_timer_t                   SetTimer;
    efi_wait_for_event_t              WaitForEvent;
    efi_signal_event_t                SignalEvent;
    efi_close_event_t                 CloseEvent;
    efi_check_event_t                 CheckEvent;

    void                             *InstallProtocolInterface;
    void                             *ReinstallProtocolInterface;
    void                             *UninstallProtocolInterface;
    efi_handle_protocol_t             HandleProtocol;
    efi_handle_protocol_t             PCHandleProtocol;
    efi_register_protocol_notify_t    RegisterProtocolNotify;
    efi_locate_handle_t               LocateHandle;
    efi_locate_device_path_t          LocateDevicePath;
    efi_install_configuration_table_t InstallConfigurationTable;

    efi_image_load_t                  LoadImage;
    efi_image_start_t                 StartImage;
    efi_exit_t                        Exit;
    void                             *UnloadImage;
    efi_exit_boot_services_t          ExitBootServices;

    efi_get_next_monotonic_t          GetNextHighMonotonicCount;
    efi_stall_t                       Stall;
    efi_set_watchdog_timer_t          SetWatchdogTimer;

    efi_connect_controller_t          ConnectController;
    efi_disconnect_controller_t       DisconnectController;

    efi_open_protocol_t               OpenProtocol;
    efi_close_protocol_t              CloseProtocol;
    efi_open_protocol_information_t   OpenProtocolInformation;

    efi_protocols_per_handle_t        ProtocolsPerHandle;
    efi_locate_handle_buffer_t        LocateHandleBuffer;
    efi_locate_protocol_t             LocateProtocol;
    void                             *InstallMultipleProtocolInterfaces;
    void                             *UninstallMultipleProtocolInterfaces;

    efi_calculate_crc32_t             CalculateCrc32;
} efi_boot_services_t;

typedef struct {
    uint32_t          Revision;
    efi_handle_t      ParentHandle;
    void             *SystemTable;
    efi_handle_t      DeviceHandle;
    efi_device_path_t *FilePath;
    void             *Reserved;
    uint32_t          LoadOptionsSize;
    void             *LoadOptions;
    void             *ImageBase;
    uint64_t          ImageSize;
    efi_memory_type_t ImageCodeType;
    efi_memory_type_t ImageDataType;
} efi_loaded_image_protocol_t;

typedef struct {
    efi_guid_t VendorGuid;
    void      *VendorTable;
} efi_configuration_table_t;

typedef efi_status_t (EFIAPI *efi_get_variable_t)(
    wchar_t *VariableName, efi_guid_t *VendorGuid, uint32_t *Attributes,
    uintn_t *DataSize, void *Data
);
typedef efi_status_t (EFIAPI *efi_set_variable_t)(
    wchar_t *VariableName, efi_guid_t *VendorGuid, uint32_t Attributes,
    uintn_t DataSize, void *Data
);

typedef struct {
    efi_table_header_t Hdr;
    void              *GetTime;
    void              *SetTime;
    void              *GetWakeupTime;
    void              *SetWakeupTime;
    void              *SetVirtualAddressMap;
    void              *ConvertPointer;
    efi_get_variable_t GetVariable;
    void              *GetNextVariableName;
    efi_set_variable_t SetVariable;
    void              *GetNextHighMonotonicCount;
    void              *ResetSystem;
    void              *UpdateCapsule;
    void              *QueryCapsuleCapabilities;
    void              *QueryVariableInfo;
} efi_runtime_services_t;

typedef struct {
    efi_table_header_t              Hdr;

    wchar_t                        *FirmwareVendor;
    uint32_t                        FirmwareRevision;

    efi_handle_t                    ConsoleInHandle;
    simple_input_interface_t       *ConIn;

    efi_handle_t                    ConsoleOutHandle;
    simple_text_output_interface_t *ConOut;

    efi_handle_t                    ConsoleErrorHandle;
    simple_text_output_interface_t *StdErr;

    efi_runtime_services_t         *RuntimeServices;
    efi_boot_services_t            *BootServices;

    uintn_t                         NumberOfTableEntries;
    efi_configuration_table_t      *ConfigurationTable;
} efi_system_table_t;

extern efi_system_table_t          *ST;
extern efi_boot_services_t         *BS;
extern efi_runtime_services_t      *RT;
extern efi_handle_t                 IM;
extern efi_loaded_image_protocol_t *LIP;

#define gST ST
#define gBS BS
#define gRT RT

extern uint64_t arch_read_midr_el1(void);

#endif /* UNIT_TEST */

#if defined(__GNUC__) || defined(__clang__)
#define EFI_OFFSETOF(type, member) __builtin_offsetof(type, member)
#else
#define EFI_OFFSETOF(type, member) offsetof(type, member)
#endif

#endif /* ACPIFIX_UEFI_ENV_H */
