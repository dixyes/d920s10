#ifndef ACPIFIX_CORE_CONTEXT_H
#define ACPIFIX_CORE_CONTEXT_H

#include <stdbool.h>
#include <stdint.h>

#include "acpi/ssdt_builder.h"
#include "common/log.h"
#include "core/platform.h"
#include "uefi/uefi_acpi.h"
#include "uefi/uefi_dxe.h"
#include "uefi/uefi_env.h"
#include "uefi/uefi_helpers.h"
#include "uefi/uefi_smbios.h"

typedef enum {
    GOP_MODE_AUTO     = 0,
    GOP_MODE_EXPLICIT = 1,
    GOP_MODE_OFF      = 2,
} gop_mode_kind_t;

typedef enum {
    CHAINLOAD_AUTO      = 0,
    CHAINLOAD_FORCE_ON  = 1,
    CHAINLOAD_FORCE_OFF = 2,
} chainload_mode_t;

#define D3000_CRT_MIN_TEMP     50U
#define D3000_CRT_MAX_TEMP     150U
#define D3000_CRT_DEFAULT_TEMP 105U

typedef struct acpifix_options {
    bool show_help;
    bool show_licenses;
    bool list_fixes;
    bool dry_run;
    bool strict;
    log_level_t log_level;
    gop_mode_kind_t gop_mode;
    uint32_t gop_width;
    uint32_t gop_height;
    chainload_mode_t chainload_mode;
    const char *chainload_path;
    const char *enable_list;
    const char *disable_list;
    const char *only_list;
    bool d3000_crt_explicit;
    uint8_t d3000_crt_temp;
} acpifix_options_t;

typedef struct boot_context {
    acpifix_options_t opts;
    uint64_t midr_el1;
    uefi_smbios_info_t smbios;
    bool is_w510;
    bool is_uefi_shell;
    efi_gop_t *gop;
    EFI_ACPI_TABLE_PROTOCOL *acpi_table;
    EFI_ACPI_SDT_PROTOCOL *acpi_sdt;
    EFI_DXE_SERVICES *dxe_services;
    const void *hob_list;
    bool has_pcct;
    bool has_dbg2;
    bool has_spcr;
    bool uacpi_active;
    ssdt_builder_t ssdt;
} boot_context_t;

void acpifix_options_init_defaults(acpifix_options_t *opts);
int acpifix_options_parse(acpifix_options_t *opts, int argc, char **argv);
void acpifix_print_usage(const char *prog);

void boot_context_init(boot_context_t *ctx, const acpifix_options_t *opts);
void boot_context_destroy(boot_context_t *ctx);
int boot_context_ensure_uacpi(boot_context_t *ctx);
bool boot_context_should_chainload(const boot_context_t *ctx);

static inline bool boot_context_is_hi1620(const boot_context_t *ctx) {
    return ctx != NULL && platform_is_hi1620_midr(ctx->midr_el1);
}

static inline bool boot_context_is_d3000(const boot_context_t *ctx) {
    return ctx != NULL && platform_is_d3000_midr(ctx->midr_el1);
}

#endif /* ACPIFIX_CORE_CONTEXT_H */
