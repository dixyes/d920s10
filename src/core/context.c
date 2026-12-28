#include "core/context.h"

#include "acpi/uacpi_glue.h"
#include "common/cli.h"
#include "common/log.h"
#include "uefi/uefi_shell.h"

#include <stdio.h>
#include <string.h>

enum {
    OPT_HELP = 1,
    OPT_LICENSES,
    OPT_LIST,
    OPT_DRY_RUN,
    OPT_VERBOSE,
    OPT_QUIET,
    OPT_STRICT,
    OPT_ENABLE,
    OPT_DISABLE,
    OPT_ONLY,
    OPT_NO_GOP,
    OPT_GOP_MODE,
    OPT_CHAINLOAD,
    OPT_NO_CHAINLOAD,
    OPT_D3000_CRT,
};

static const cli_option_t k_acpifix_cli_opts[] = {
    { "help",         'h', CLI_ARG_NONE,     OPT_HELP },
    { "licenses",     'L', CLI_ARG_NONE,     OPT_LICENSES },
    { "list",         'l', CLI_ARG_NONE,     OPT_LIST },
    { "dry-run",      'n', CLI_ARG_NONE,     OPT_DRY_RUN },
    { "verbose",      'v', CLI_ARG_NONE,     OPT_VERBOSE },
    { "quiet",        'q', CLI_ARG_NONE,     OPT_QUIET },
    { "strict",       0,   CLI_ARG_NONE,     OPT_STRICT },
    { "enable",       0,   CLI_ARG_REQUIRED, OPT_ENABLE },
    { "disable",      0,   CLI_ARG_REQUIRED, OPT_DISABLE },
    { "only",         0,   CLI_ARG_REQUIRED, OPT_ONLY },
    { "no-gop",       0,   CLI_ARG_NONE,     OPT_NO_GOP },
    { "gop-mode",     0,   CLI_ARG_REQUIRED, OPT_GOP_MODE },
    { "chainload",    0,   CLI_ARG_OPTIONAL, OPT_CHAINLOAD },
    { "no-chainload", 0,   CLI_ARG_NONE,     OPT_NO_CHAINLOAD },
    { "d3000-crt",    0,   CLI_ARG_REQUIRED, OPT_D3000_CRT },
};

static char ascii_tolower_ch(char c) {
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }
    return c;
}

static bool ascii_strieq(const char *a, const char *b) {
    if (a == NULL || b == NULL) {
        return false;
    }
    while (*a != '\0' && *b != '\0') {
        if (ascii_tolower_ch(*a) != ascii_tolower_ch(*b)) {
            return false;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static bool parse_u8_range(const char *s, uint8_t min_val, uint8_t max_val, uint8_t *out) {
    if (s == NULL || s[0] == '\0' || out == NULL) {
        return false;
    }
    unsigned int acc = 0;
    for (size_t i = 0; s[i] != '\0'; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return false;
        }
        acc = acc * 10U + (unsigned int)(s[i] - '0');
        if (acc > (unsigned int)max_val) {
            return false;
        }
    }
    if (acc < (unsigned int)min_val || acc > (unsigned int)max_val) {
        return false;
    }
    *out = (uint8_t)acc;
    return true;
}

void acpifix_options_init_defaults(acpifix_options_t *opts) {
    if (opts == NULL) {
        return;
    }
    memset(opts, 0, sizeof(*opts));
    opts->log_level = LOG_LEVEL_NORMAL;
    opts->gop_mode = GOP_MODE_AUTO;
    opts->chainload_mode = CHAINLOAD_AUTO;
    opts->d3000_crt_explicit = false;
    opts->d3000_crt_temp = D3000_CRT_DEFAULT_TEMP;
}

void acpifix_print_usage(const char *prog) {
    const char *name = (prog != NULL && prog[0] != '\0') ? prog : "acpifix.efi";
    printf("Usage: %s [OPTIONS]\n", name);
    printf("\n");
    printf("ARM64 UEFI / ACPI boot fixup utility.\n");
    printf("\n");
    printf("Options:\n");
    printf("  -h, --help                   Show this help message and exit\n");
    printf("  -L, --licenses               Print third-party and project licenses and exit\n");
    printf("  -l, --list                   List registered fix modules and exit\n");
    printf("  -n, --dry-run                Probe fixes without applying changes or chainloading\n");
    printf("  -v, --verbose                Enable verbose diagnostic logging\n");
    printf("  -q, --quiet                  Suppress non-error log output\n");
    printf("      --strict                 Abort pipeline on first fix failure and skip chainload\n");
    printf("      --enable=<list>          Comma-separated fix names to force-enable\n");
    printf("      --disable=<list>         Comma-separated fix names to force-disable\n");
    printf("      --only=<list>            Run only the listed comma-separated fixes\n");
    printf("      --no-gop                 Disable GOP resolution adjustment\n");
    printf("      --gop-mode=<auto|WxH|off>\n");
    printf("                               Set GOP mode selection (default: auto)\n");
    printf("      --chainload[=<path>]     Force chainload (optional custom EFI path)\n");
    printf("      --no-chainload           Do not chainload after applying fixes\n");
    printf("      --d3000-crt=<50..150>    Override D3000 TZ00 critical trip temp in C (default: %u)\n",
           (unsigned)D3000_CRT_DEFAULT_TEMP);
}

int acpifix_options_parse(acpifix_options_t *opts, int argc, char **argv) {
    if (opts == NULL) {
        return 1;
    }

    acpifix_options_init_defaults(opts);

    cli_parser_t parser;
    cli_parser_init(
        &parser,
        argc,
        argv,
        k_acpifix_cli_opts,
        sizeof(k_acpifix_cli_opts) / sizeof(k_acpifix_cli_opts[0])
    );

    const char *arg = NULL;
    int opt_id;
    while ((opt_id = cli_parser_next(&parser, &arg)) != CLI_RESULT_END) {
        switch (opt_id) {
        case OPT_HELP:
            opts->show_help = true;
            break;
        case OPT_LICENSES:
            opts->show_licenses = true;
            break;
        case OPT_LIST:
            opts->list_fixes = true;
            break;
        case OPT_DRY_RUN:
            opts->dry_run = true;
            break;
        case OPT_VERBOSE:
            opts->log_level = LOG_LEVEL_VERBOSE;
            break;
        case OPT_QUIET:
            opts->log_level = LOG_LEVEL_QUIET;
            break;
        case OPT_STRICT:
            opts->strict = true;
            break;
        case OPT_ENABLE:
            opts->enable_list = arg;
            break;
        case OPT_DISABLE:
            opts->disable_list = arg;
            break;
        case OPT_ONLY:
            opts->only_list = arg;
            break;
        case OPT_NO_GOP:
            opts->gop_mode = GOP_MODE_OFF;
            opts->gop_width = 0;
            opts->gop_height = 0;
            break;
        case OPT_GOP_MODE:
            if (arg == NULL || arg[0] == '\0') {
                log_error("acpifix: --gop-mode requires a value (auto, off, or WxH)\n");
                return 1;
            }
            if (ascii_strieq(arg, "auto")) {
                opts->gop_mode = GOP_MODE_AUTO;
                opts->gop_width = 0;
                opts->gop_height = 0;
            } else if (ascii_strieq(arg, "off")) {
                opts->gop_mode = GOP_MODE_OFF;
                opts->gop_width = 0;
                opts->gop_height = 0;
            } else {
                uint32_t w = 0;
                uint32_t h = 0;
                if (!cli_parse_resolution(arg, &w, &h)) {
                    log_error("acpifix: invalid --gop-mode '%s' (expected auto, off, or WxH)\n", arg);
                    return 1;
                }
                opts->gop_mode = GOP_MODE_EXPLICIT;
                opts->gop_width = w;
                opts->gop_height = h;
            }
            break;
        case OPT_CHAINLOAD:
            if (arg != NULL && arg[0] == '\0') {
                log_error("acpifix: --chainload path cannot be empty\n");
                return 1;
            }
            opts->chainload_mode = CHAINLOAD_FORCE_ON;
            opts->chainload_path = arg;
            break;
        case OPT_NO_CHAINLOAD:
            opts->chainload_mode = CHAINLOAD_FORCE_OFF;
            opts->chainload_path = NULL;
            break;
        case OPT_D3000_CRT: {
            uint8_t temp = 0;
            if (!parse_u8_range(arg, D3000_CRT_MIN_TEMP, D3000_CRT_MAX_TEMP, &temp)) {
                log_error("acpifix: invalid --d3000-crt '%s' (expected integer in %u..%u)\n",
                          arg != NULL ? arg : "",
                          (unsigned)D3000_CRT_MIN_TEMP,
                          (unsigned)D3000_CRT_MAX_TEMP);
                return 1;
            }
            opts->d3000_crt_explicit = true;
            opts->d3000_crt_temp = temp;
            break;
        }
        case CLI_RESULT_UNKNOWN:
            log_error("acpifix: unknown option: %s\n",
                      parser.err_opt != NULL ? parser.err_opt : "(unknown)");
            return 1;
        case CLI_RESULT_MISSING_ARG:
            log_error("acpifix: option requires an argument: %s\n",
                      parser.err_opt != NULL ? parser.err_opt : "(unknown)");
            return 1;
        case CLI_RESULT_UNEXPECTED_ARG:
            log_error("acpifix: option does not take an argument: %s\n",
                      parser.err_opt != NULL ? parser.err_opt : "(unknown)");
            return 1;
        case CLI_RESULT_POSITIONAL:
            log_error("acpifix: unexpected positional argument: '%s'\n",
                      arg != NULL ? arg : "");
            return 1;
        default:
            log_error("acpifix: internal CLI parser error (%d)\n", opt_id);
            return 1;
        }
    }

    return 0;
}

static void record_acpi_sig(boot_context_t *ctx, uint32_t sig) {
    switch (sig) {
    case EFI_ACPI_SIG_PCCT:
        ctx->has_pcct = true;
        break;
    case EFI_ACPI_SIG_DBG2:
        ctx->has_dbg2 = true;
        break;
    case EFI_ACPI_SIG_SPCR:
        ctx->has_spcr = true;
        break;
    default:
        break;
    }
}

static void scan_acpi_tables(boot_context_t *ctx) {
    bool found_xsdt = false;

    if (ST != NULL && ST->ConfigurationTable != NULL) {
        static const efi_guid_t k_acpi_guid = ACPI_TABLE_GUID;
        static const efi_guid_t k_acpi2_guid = ACPI_20_TABLE_GUID;

        for (uintn_t i = 0; i < ST->NumberOfTableEntries; i++) {
            const efi_configuration_table_t *entry = &ST->ConfigurationTable[i];
            if (memcmp(&entry->VendorGuid, &k_acpi_guid, sizeof(efi_guid_t)) != 0 &&
                memcmp(&entry->VendorGuid, &k_acpi2_guid, sizeof(efi_guid_t)) != 0) {
                continue;
            }
            if (entry->VendorTable == NULL) {
                continue;
            }
            if (memcmp(entry->VendorTable, "RSD PTR ", 8) != 0) {
                continue;
            }

            const EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER *rsdp =
                (const EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER *)entry->VendorTable;
            log_verbose("ctx: ACPI RSDP rev=%u oem=\"%.6s\"\n",
                        (unsigned)rsdp->Revision, rsdp->OemId);

            if (rsdp->Revision < EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER_REVISION ||
                rsdp->XsdtAddress == 0) {
                log_verbose("ctx: ACPI RSDP has no XSDT\n");
                continue;
            }

            const EFI_ACPI_SDT_HEADER *xsdt =
                (const EFI_ACPI_SDT_HEADER *)(uintptr_t)rsdp->XsdtAddress;
            if (xsdt->Signature != EFI_ACPI_SIG_XSDT) {
                log_warn("ctx: invalid XSDT signature 0x%08x\n", (unsigned)xsdt->Signature);
                continue;
            }
            if (xsdt->Length < sizeof(*xsdt)) {
                log_warn("ctx: invalid XSDT length %u\n", (unsigned)xsdt->Length);
                continue;
            }

            found_xsdt = true;
            size_t num_entries = (size_t)(xsdt->Length - sizeof(*xsdt)) / sizeof(uint64_t);
            const uint8_t *table_addrs = (const uint8_t *)xsdt + sizeof(*xsdt);

            for (size_t j = 0; j < num_entries; j++) {
                uint64_t addr = 0;
                memcpy(&addr, table_addrs + j * sizeof(uint64_t), sizeof(addr));
                if (addr == 0) {
                    continue;
                }
                const EFI_ACPI_SDT_HEADER *hdr =
                    (const EFI_ACPI_SDT_HEADER *)(uintptr_t)addr;
                record_acpi_sig(ctx, hdr->Signature);
            }
        }
    }

    if (!found_xsdt && ctx->acpi_sdt != NULL && ctx->acpi_sdt->GetAcpiTable != NULL) {
        for (uintn_t idx = 0; idx < 256U; idx++) {
            EFI_ACPI_SDT_HEADER *hdr = NULL;
            EFI_ACPI_TABLE_VERSION ver = 0;
            uintn_t key = 0;
            efi_status_t st = ctx->acpi_sdt->GetAcpiTable(idx, &hdr, &ver, &key);
            if (EFI_ERROR(st) || hdr == NULL) {
                break;
            }
            record_acpi_sig(ctx, hdr->Signature);
        }
    }

    log_verbose("ctx: ACPI snapshot: PCCT=%d DBG2=%d SPCR=%d\n",
                ctx->has_pcct ? 1 : 0,
                ctx->has_dbg2 ? 1 : 0,
                ctx->has_spcr ? 1 : 0);
}

void boot_context_init(boot_context_t *ctx, const acpifix_options_t *opts) {
    if (ctx == NULL) {
        return;
    }

    memset(ctx, 0, sizeof(*ctx));
    if (opts != NULL) {
        ctx->opts = *opts;
    } else {
        acpifix_options_init_defaults(&ctx->opts);
    }

    ssdt_builder_init(&ctx->ssdt);
    ctx->midr_el1 = arch_read_midr_el1();
    log_verbose("ctx: MIDR_EL1=0x%016llx\n", (unsigned long long)ctx->midr_el1);

    /* Detect UEFI Shell via EFI_SHELL_PARAMETERS_PROTOCOL on our image handle. */
    if (BS != NULL && BS->OpenProtocol != NULL && IM != NULL) {
        efi_guid_t shell_params_guid = EFI_SHELL_PARAMETERS_PROTOCOL_GUID;
        void *shell_proto = NULL;
        efi_status_t st = BS->OpenProtocol(
            IM,
            &shell_params_guid,
            &shell_proto,
            IM,
            NULL,
            EFI_OPEN_PROTOCOL_GET_PROTOCOL
        );
        ctx->is_uefi_shell = (st == EFI_SUCCESS && shell_proto != NULL);
    }
    log_verbose("ctx: execution environment: %s\n",
                ctx->is_uefi_shell ? "UEFI Shell" : "Boot Manager");

    if (BS != NULL && BS->LocateProtocol != NULL) {
        efi_guid_t gop_guid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
        efi_gop_t *gop = NULL;
        if (!EFI_ERROR(BS->LocateProtocol(&gop_guid, NULL, (void **)&gop)) && gop != NULL) {
            ctx->gop = gop;
        }

        efi_guid_t acpi_table_guid = EFI_ACPI_TABLE_PROTOCOL_GUID;
        EFI_ACPI_TABLE_PROTOCOL *acpi_table = NULL;
        if (!EFI_ERROR(BS->LocateProtocol(&acpi_table_guid, NULL, (void **)&acpi_table)) &&
            acpi_table != NULL) {
            ctx->acpi_table = acpi_table;
        }

        efi_guid_t acpi_sdt_guid = EFI_ACPI_SDT_PROTOCOL_GUID;
        EFI_ACPI_SDT_PROTOCOL *acpi_sdt = NULL;
        if (!EFI_ERROR(BS->LocateProtocol(&acpi_sdt_guid, NULL, (void **)&acpi_sdt)) &&
            acpi_sdt != NULL) {
            ctx->acpi_sdt = acpi_sdt;
        }

        efi_guid_t smbios_guid = EFI_SMBIOS_PROTOCOL_GUID;
        EFI_SMBIOS_PROTOCOL *smbios = NULL;
        if (!EFI_ERROR(BS->LocateProtocol(&smbios_guid, NULL, (void **)&smbios)) &&
            smbios != NULL) {
            uefi_smbios_collect(smbios, &ctx->smbios);
            if (ctx->smbios.sys_product[0] != '\0' &&
                (strstr(ctx->smbios.sys_product, "W510") != NULL ||
                 strstr(ctx->smbios.sys_product, "PGU-WBY0") != NULL)) {
                ctx->is_w510 = true;
            }
        }
    }

    {
        static const efi_guid_t k_dxe_services_guid = EFI_DXE_SERVICES_TABLE_GUID;
        const void *dxe_ptr = uefi_find_config_table(&k_dxe_services_guid);
        if (dxe_ptr != NULL) {
            const EFI_DXE_SERVICES *ds = (const EFI_DXE_SERVICES *)dxe_ptr;
            if (ds->Hdr.Signature == EFI_DXE_SERVICES_SIGNATURE) {
                ctx->dxe_services = (EFI_DXE_SERVICES *)(uintptr_t)dxe_ptr;
            } else {
                log_warn("ctx: EFI_DXE_SERVICES bad signature 0x%016llx\n",
                         (unsigned long long)ds->Hdr.Signature);
            }
        }
    }

    ctx->hob_list = uefi_hob_find_list();
    scan_acpi_tables(ctx);
}

void boot_context_destroy(boot_context_t *ctx) {
    if (ctx == NULL) {
        return;
    }
    ssdt_builder_free(&ctx->ssdt);
    if (ctx->uacpi_active) {
        uacpi_glue_shutdown();
        ctx->uacpi_active = false;
    }
}

int boot_context_ensure_uacpi(boot_context_t *ctx) {
    if (ctx == NULL) {
        return 1;
    }
    if (ctx->uacpi_active) {
        return 0;
    }
    int rc = uacpi_glue_init();
    if (rc == 0) {
        ctx->uacpi_active = true;
    }
    return rc;
}

bool boot_context_should_chainload(const boot_context_t *ctx) {
    if (ctx == NULL || ctx->opts.dry_run) {
        return false;
    }
    switch (ctx->opts.chainload_mode) {
    case CHAINLOAD_FORCE_ON:
        return true;
    case CHAINLOAD_FORCE_OFF:
        return false;
    case CHAINLOAD_AUTO:
    default:
        return !ctx->is_uefi_shell;
    }
}
