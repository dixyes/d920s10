#ifndef ACPIFIX_UEFI_SHELL_H
#define ACPIFIX_UEFI_SHELL_H

#include "uefi/uefi_env.h"

#ifndef EFI_SHELL_PARAMETERS_PROTOCOL_GUID
#define EFI_SHELL_PARAMETERS_PROTOCOL_GUID \
    { 0x752f3136, 0x4e16, 0x4fdc, { 0xa2, 0x2a, 0xe5, 0xf4, 0x68, 0x12, 0xf4, 0xca } }
#endif

#ifdef UNIT_TEST
typedef struct {
    wchar_t      **Argv;
    uintn_t        Argc;
    efi_handle_t   StdIn;
    efi_handle_t   StdOut;
    efi_handle_t   StdErr;
} efi_shell_parameters_protocol_t;
#endif

typedef efi_shell_parameters_protocol_t EFI_SHELL_PARAMETERS_PROTOCOL;

#endif /* ACPIFIX_UEFI_SHELL_H */
