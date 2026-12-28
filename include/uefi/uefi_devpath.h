#ifndef ACPIFIX_UEFI_DEVPATH_H
#define ACPIFIX_UEFI_DEVPATH_H

#include "uefi/uefi_env.h"

#ifndef EFI_DEVICE_PATH_PROTOCOL_GUID
#define EFI_DEVICE_PATH_PROTOCOL_GUID \
    { 0x09576e91, 0x6d3f, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } }
#endif

#define EFI_DEVICE_PATH_FROM_TEXT_PROTOCOL_GUID \
    { 0x05c99a21, 0xc70f, 0x4ad2, { 0x8a, 0x5f, 0x35, 0xdf, 0x33, 0x43, 0xf5, 0x1e } }

#define EFI_DEVICE_PATH_TO_TEXT_PROTOCOL_GUID \
    { 0x8b843e20, 0x8132, 0x4852, { 0x90, 0xcc, 0x55, 0x1a, 0x4e, 0x4a, 0x7f, 0x1c } }

#define EFI_DEVICE_PATH_UTILITIES_PROTOCOL_GUID \
    { 0x0379be4e, 0xd706, 0x437d, { 0xb0, 0x37, 0xed, 0xb8, 0x2f, 0xb7, 0x72, 0xa4 } }

typedef efi_device_path_t EFI_DEVICE_PATH_PROTOCOL;

typedef EFI_DEVICE_PATH_PROTOCOL *(EFIAPI *EFI_DEVICE_PATH_FROM_TEXT_NODE)(
    const wchar_t *TextDeviceNode
);

typedef EFI_DEVICE_PATH_PROTOCOL *(EFIAPI *EFI_DEVICE_PATH_FROM_TEXT_PATH)(
    const wchar_t *TextDevicePath
);

typedef struct {
    EFI_DEVICE_PATH_FROM_TEXT_NODE ConvertTextToDeviceNode;
    EFI_DEVICE_PATH_FROM_TEXT_PATH ConvertTextToDevicePath;
} EFI_DEVICE_PATH_FROM_TEXT_PROTOCOL;

typedef wchar_t *(EFIAPI *EFI_DEVICE_PATH_TO_TEXT_NODE)(
    const EFI_DEVICE_PATH_PROTOCOL *DeviceNode,
    boolean_t                       DisplayOnly,
    boolean_t                       AllowShortcuts
);

typedef wchar_t *(EFIAPI *EFI_DEVICE_PATH_TO_TEXT_PATH)(
    const EFI_DEVICE_PATH_PROTOCOL *DevicePath,
    boolean_t                       DisplayOnly,
    boolean_t                       AllowShortcuts
);

typedef struct {
    EFI_DEVICE_PATH_TO_TEXT_NODE ConvertDeviceNodeToText;
    EFI_DEVICE_PATH_TO_TEXT_PATH ConvertDevicePathToText;
} EFI_DEVICE_PATH_TO_TEXT_PROTOCOL;

typedef uintn_t (EFIAPI *EFI_DEVICE_PATH_UTILS_GET_DEVICE_PATH_SIZE)(
    const EFI_DEVICE_PATH_PROTOCOL *DevicePath
);

typedef EFI_DEVICE_PATH_PROTOCOL *(EFIAPI *EFI_DEVICE_PATH_UTILS_DUP_DEVICE_PATH)(
    const EFI_DEVICE_PATH_PROTOCOL *DevicePath
);

typedef EFI_DEVICE_PATH_PROTOCOL *(EFIAPI *EFI_DEVICE_PATH_UTILS_APPEND_PATH)(
    const EFI_DEVICE_PATH_PROTOCOL *Src1,
    const EFI_DEVICE_PATH_PROTOCOL *Src2
);

typedef EFI_DEVICE_PATH_PROTOCOL *(EFIAPI *EFI_DEVICE_PATH_UTILS_APPEND_NODE)(
    const EFI_DEVICE_PATH_PROTOCOL *DevicePath,
    const EFI_DEVICE_PATH_PROTOCOL *DeviceNode
);

typedef EFI_DEVICE_PATH_PROTOCOL *(EFIAPI *EFI_DEVICE_PATH_UTILS_APPEND_INSTANCE)(
    const EFI_DEVICE_PATH_PROTOCOL *DevicePath,
    const EFI_DEVICE_PATH_PROTOCOL *DevicePathInstance
);

typedef EFI_DEVICE_PATH_PROTOCOL *(EFIAPI *EFI_DEVICE_PATH_UTILS_GET_NEXT_INSTANCE)(
    EFI_DEVICE_PATH_PROTOCOL **DevicePathInstance,
    uintn_t                   *DevicePathInstanceSize
);

typedef EFI_DEVICE_PATH_PROTOCOL *(EFIAPI *EFI_DEVICE_PATH_UTILS_CREATE_NODE)(
    uint8_t  NodeType,
    uint8_t  NodeSubType,
    uint16_t NodeLength
);

typedef boolean_t (EFIAPI *EFI_DEVICE_PATH_UTILS_IS_MULTI_INSTANCE)(
    const EFI_DEVICE_PATH_PROTOCOL *DevicePath
);

typedef struct {
    EFI_DEVICE_PATH_UTILS_GET_DEVICE_PATH_SIZE GetDevicePathSize;
    EFI_DEVICE_PATH_UTILS_DUP_DEVICE_PATH      DuplicateDevicePath;
    EFI_DEVICE_PATH_UTILS_APPEND_PATH          AppendDevicePath;
    EFI_DEVICE_PATH_UTILS_APPEND_NODE          AppendDeviceNode;
    EFI_DEVICE_PATH_UTILS_APPEND_INSTANCE      AppendDevicePathInstance;
    EFI_DEVICE_PATH_UTILS_GET_NEXT_INSTANCE    GetNextDevicePathInstance;
    EFI_DEVICE_PATH_UTILS_IS_MULTI_INSTANCE    IsDevicePathMultiInstance;
    EFI_DEVICE_PATH_UTILS_CREATE_NODE          CreateDeviceNode;
} EFI_DEVICE_PATH_UTILITIES_PROTOCOL;

#endif /* ACPIFIX_UEFI_DEVPATH_H */
