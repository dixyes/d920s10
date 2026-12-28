#include "core/fix.h"
#include "core/context.h"
#include "common/log.h"
#include "hi1620/hob_ddrc.h"
#include "uefi/uefi_acpi.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HI1620_PL011_BASE 0x94080000ULL
#define HI1620_PL011_GSI  141U

static fix_probe_t fix_hi1620_serial_probe(boot_context_t *ctx, const char **reason) {
    if (ctx == NULL) {
        if (reason != NULL) {
            *reason = "invalid boot context";
        }
        return FIX_PROBE_ERROR;
    }

    if ((ctx->midr_el1 & HI1620_MIDR_MASK) != HI1620_MIDR_VALUE) {
        if (reason != NULL) {
            *reason = "not Hi1620";
        }
        return FIX_PROBE_SKIP;
    }

    if (ctx->is_w510) {
        if (reason != NULL) {
            *reason = "disabled on W510";
        }
        return FIX_PROBE_SKIP;
    }

    if (ctx->acpi_table == NULL) {
        if (reason != NULL) {
            *reason = "ACPI Table Protocol unavailable";
        }
        return FIX_PROBE_SKIP;
    }

    if (ctx->has_dbg2 && ctx->has_spcr) {
        if (reason != NULL) {
            *reason = "DBG2 and SPCR already present";
        }
        return FIX_PROBE_SKIP;
    }

    return FIX_PROBE_APPLY;
}

static int install_dbg2(EFI_ACPI_TABLE_PROTOCOL *acpi_table) {
    static const EFI_ACPI_DEBUG_PORT_2_TABLE dbg2 = {
        .Desc = {
            .Header = ARM_ACPI_HEADER(
                EFI_ACPI_SIG_DBG2,
                EFI_ACPI_DEBUG_PORT_2_TABLE,
                EFI_ACPI_DBG2_TABLE_REVISION
            ),
            .OffsetDbgDeviceInfo = (uint32_t)EFI_OFFSETOF(EFI_ACPI_DEBUG_PORT_2_TABLE, Ddi),
            .NumberDbgDeviceInfo = EFI_ACPI_DBG2_NUMBER_DEBUG_DEVICE_INFO,
        },
        .Ddi = {
            {
                .DdiHeader = {
                    .Revision                        = EFI_ACPI_DBG2_DDI_REVISION,
                    .Length                          = (uint16_t)sizeof(EFI_ACPI_DBG2_DDI_STRUCT),
                    .NumberofGenericAddressRegisters = EFI_ACPI_DBG2_NUMBER_OF_GENERIC_ADDRESS,
                    .NameSpaceStringLength           = (uint16_t)EFI_ACPI_DBG2_NAMESPACE_STRING_SIZE,
                    .NameSpaceStringOffset           = (uint16_t)EFI_OFFSETOF(EFI_ACPI_DBG2_DDI_STRUCT, NamespaceString),
                    .OemDataLength                   = 0U,
                    .OemDataOffset                   = 0U,
                    .PortType                        = EFI_ACPI_DBG2_PORT_TYPE_SERIAL,
                    .PortSubtype                     = EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_ARM_PL011_UART,
                    .Reserved                        = { EFI_ACPI_RESERVED_BYTE, EFI_ACPI_RESERVED_BYTE },
                    .BaseAddressRegisterOffset       = (uint16_t)EFI_OFFSETOF(EFI_ACPI_DBG2_DDI_STRUCT, Address),
                    .AddressSizeOffset               = (uint16_t)EFI_OFFSETOF(EFI_ACPI_DBG2_DDI_STRUCT, AddressSize),
                },
                .Address = {
                    {
                        .AddressSpaceId    = EFI_ACPI_GAS_SYSTEM_MEMORY,
                        .RegisterBitWidth  = 32U,
                        .RegisterBitOffset = 0U,
                        .AccessSize        = EFI_ACPI_GAS_ACCESS_DWORD,
                        .Address           = HI1620_PL011_BASE,
                    },
                },
                .AddressSize = {
                    EFI_ACPI_DBG2_UART_LENGTH,
                },
                .NamespaceString = EFI_ACPI_DBG2_NAMESPACE_STRING,
            },
        },
    };

    uintn_t table_key = 0;
    efi_status_t ret = acpi_table->InstallAcpiTable(
        acpi_table,
        &dbg2,
        sizeof(dbg2),
        &table_key
    );
    if (EFI_ERROR(ret)) {
        log_error("fix_hi1620_serial: InstallAcpiTable(DBG2) failed: 0x%016llx\n",
                  (unsigned long long)ret);
        return 1;
    }

    log_ok("fix_hi1620_serial: installed DBG2 (key=0x%llx)\n",
           (unsigned long long)table_key);
    return 0;
}

static int install_spcr(EFI_ACPI_TABLE_PROTOCOL *acpi_table) {
    static const EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE spcr = {
        .Header = ARM_ACPI_HEADER(
            EFI_ACPI_SIG_SPCR,
            EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE,
            EFI_ACPI_SPCR_TABLE_REVISION
        ),
        .InterfaceType = EFI_ACPI_SPCR_INTERFACE_TYPE_ARM_PL011_UART,
        .Reserved1 = {
            EFI_ACPI_RESERVED_BYTE,
            EFI_ACPI_RESERVED_BYTE,
            EFI_ACPI_RESERVED_BYTE,
        },
        .BaseAddress = {
            .AddressSpaceId    = EFI_ACPI_GAS_SYSTEM_MEMORY,
            .RegisterBitWidth  = 32U,
            .RegisterBitOffset = 0U,
            .AccessSize        = EFI_ACPI_GAS_ACCESS_DWORD,
            .Address           = HI1620_PL011_BASE,
        },
        .InterruptType         = EFI_ACPI_SPCR_INTERRUPT_TYPE_GIC,
        .Irq                   = 0U,
        .GlobalSystemInterrupt = HI1620_PL011_GSI,
        .BaudRate              = EFI_ACPI_SPCR_BAUD_RATE_115200,
        .Parity                = EFI_ACPI_SPCR_PARITY_NONE,
        .StopBits              = EFI_ACPI_SPCR_STOP_BITS_1,
        .FlowControl           = EFI_ACPI_SPCR_FLOW_CONTROL_NONE,
        .TerminalType          = EFI_ACPI_SPCR_TERMINAL_TYPE_ANSI,
        .Reserved2             = EFI_ACPI_RESERVED_BYTE,
        .PciDeviceId           = 0xFFFFU,
        .PciVendorId           = 0xFFFFU,
        .PciBusNumber          = 0x00U,
        .PciDeviceNumber       = 0x00U,
        .PciFunctionNumber     = 0x00U,
        .PciFlags              = 0x00000000U,
        .PciSegment            = 0x00U,
        .Reserved3             = EFI_ACPI_RESERVED_DWORD,
    };

    uintn_t table_key = 0;
    efi_status_t ret = acpi_table->InstallAcpiTable(
        acpi_table,
        &spcr,
        sizeof(spcr),
        &table_key
    );
    if (EFI_ERROR(ret)) {
        log_error("fix_hi1620_serial: InstallAcpiTable(SPCR) failed: 0x%016llx\n",
                  (unsigned long long)ret);
        return 1;
    }

    log_ok("fix_hi1620_serial: installed SPCR (key=0x%llx)\n",
           (unsigned long long)table_key);
    return 0;
}

static fix_status_t fix_hi1620_serial_apply(boot_context_t *ctx) {
    if (ctx == NULL ||
        ctx->acpi_table == NULL || ctx->acpi_table->InstallAcpiTable == NULL) {
        log_error("fix_hi1620_serial: ACPI Table Protocol unavailable\n");
        return FIX_STATUS_FAILED;
    }

    if ((ctx->midr_el1 & HI1620_MIDR_MASK) != HI1620_MIDR_VALUE) {
        log_error("fix_hi1620_serial: unsupported MIDR_EL1 0x%016llx\n",
                  (unsigned long long)ctx->midr_el1);
        return FIX_STATUS_FAILED;
    }

    if (ctx->is_w510) {
        return FIX_STATUS_SKIPPED;
    }

    if (ctx->has_dbg2 && ctx->has_spcr) {
        return FIX_STATUS_SKIPPED;
    }

    if (!ctx->has_dbg2) {
        if (install_dbg2(ctx->acpi_table) != 0) {
            return FIX_STATUS_FAILED;
        }
        ctx->has_dbg2 = true;
    }

    if (!ctx->has_spcr) {
        if (install_spcr(ctx->acpi_table) != 0) {
            return FIX_STATUS_FAILED;
        }
        ctx->has_spcr = true;
    }

    return FIX_STATUS_OK;
}

const fix_module_t g_fix_hi1620_serial = {
    .name            = "hi1620-serial",
    .description     = "Install Hi1620 PL011 ACPI DBG2 and SPCR serial tables",
    .phase           = PHASE_ACPI_TABLES,
    .priority        = 20,
    .default_enabled = true,
    .probe           = fix_hi1620_serial_probe,
    .apply           = fix_hi1620_serial_apply,
};
