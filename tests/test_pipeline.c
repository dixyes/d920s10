#include "test_framework.h"
#include "mock_uefi.h"

#include "acpi/uacpi_glue.h"
#include "common/log.h"
#include "core/chainload.h"
#include "core/context.h"
#include "core/fix.h"
#include "core/pipeline.h"
#include "hi1620/hob_ddrc.h"

#include <stdint.h>
#include <string.h>

/* --- Minimal uACPI glue stubs for context tests --- */

static int g_stub_uacpi_init_calls = 0;
static int g_stub_uacpi_shutdown_calls = 0;
static int g_stub_uacpi_init_rc = 0;
static bool g_stub_uacpi_ready = false;

int uacpi_glue_init(void) {
    g_stub_uacpi_init_calls++;
    if (g_stub_uacpi_init_rc == 0) {
        g_stub_uacpi_ready = true;
    }
    return g_stub_uacpi_init_rc;
}

void uacpi_glue_shutdown(void) {
    g_stub_uacpi_shutdown_calls++;
    g_stub_uacpi_ready = false;
}

bool uacpi_glue_is_ready(void) {
    return g_stub_uacpi_ready;
}

size_t uacpi_glue_arena_size(void) {
    return 0;
}

static void reset_uacpi_stubs(void) {
    g_stub_uacpi_init_calls = 0;
    g_stub_uacpi_shutdown_calls = 0;
    g_stub_uacpi_init_rc = 0;
    g_stub_uacpi_ready = false;
}

/* --- Option parsing tests --- */

static void test_options_defaults_and_basic_flags(void) {
    acpifix_options_t opts;
    char *argv_empty[] = { "acpifix.efi" };

    ASSERT_EQ(acpifix_options_parse(&opts, 1, argv_empty), 0);
    ASSERT_FALSE(opts.show_help);
    ASSERT_FALSE(opts.show_licenses);
    ASSERT_FALSE(opts.list_fixes);
    ASSERT_FALSE(opts.dry_run);
    ASSERT_FALSE(opts.strict);
    ASSERT_EQ(opts.log_level, LOG_LEVEL_NORMAL);
    ASSERT_EQ(opts.gop_mode, GOP_MODE_AUTO);
    ASSERT_UINT_EQ(opts.gop_width, 0);
    ASSERT_UINT_EQ(opts.gop_height, 0);
    ASSERT_EQ(opts.chainload_mode, CHAINLOAD_AUTO);
    ASSERT_NULL(opts.chainload_path);
    ASSERT_NULL(opts.enable_list);
    ASSERT_NULL(opts.disable_list);
    ASSERT_NULL(opts.only_list);
    ASSERT_FALSE(opts.d3000_crt_explicit);
    ASSERT_UINT_EQ(opts.d3000_crt_temp, D3000_CRT_DEFAULT_TEMP);

    char *argv_flags[] = {
        "acpifix.efi",
        "-h", "-L", "-l", "-n", "-v",
        "--strict",
        "--enable=a,b",
        "--disable=c",
        "--only=d,e",
    };
    ASSERT_EQ(acpifix_options_parse(&opts, 10, argv_flags), 0);
    ASSERT_TRUE(opts.show_help);
    ASSERT_TRUE(opts.show_licenses);
    ASSERT_TRUE(opts.list_fixes);
    ASSERT_TRUE(opts.dry_run);
    ASSERT_TRUE(opts.strict);
    ASSERT_EQ(opts.log_level, LOG_LEVEL_VERBOSE);
    ASSERT_STR_EQ(opts.enable_list, "a,b");
    ASSERT_STR_EQ(opts.disable_list, "c");
    ASSERT_STR_EQ(opts.only_list, "d,e");

    char *argv_quiet[] = { "acpifix.efi", "--verbose", "--quiet" };
    ASSERT_EQ(acpifix_options_parse(&opts, 3, argv_quiet), 0);
    ASSERT_EQ(opts.log_level, LOG_LEVEL_QUIET);
}

static void test_options_gop_and_chainload(void) {
    acpifix_options_t opts;

    char *argv_no_gop[] = { "acpifix.efi", "--no-gop" };
    ASSERT_EQ(acpifix_options_parse(&opts, 2, argv_no_gop), 0);
    ASSERT_EQ(opts.gop_mode, GOP_MODE_OFF);

    char *argv_gop_res[] = { "acpifix.efi", "--gop-mode=1920x1080" };
    ASSERT_EQ(acpifix_options_parse(&opts, 2, argv_gop_res), 0);
    ASSERT_EQ(opts.gop_mode, GOP_MODE_EXPLICIT);
    ASSERT_UINT_EQ(opts.gop_width, 1920);
    ASSERT_UINT_EQ(opts.gop_height, 1080);

    char *argv_gop_auto[] = { "acpifix.efi", "--gop-mode=off", "--gop-mode=auto" };
    ASSERT_EQ(acpifix_options_parse(&opts, 3, argv_gop_auto), 0);
    ASSERT_EQ(opts.gop_mode, GOP_MODE_AUTO);
    ASSERT_UINT_EQ(opts.gop_width, 0);
    ASSERT_UINT_EQ(opts.gop_height, 0);

    char *argv_gop_off[] = { "acpifix.efi", "--gop-mode=off" };
    ASSERT_EQ(acpifix_options_parse(&opts, 2, argv_gop_off), 0);
    ASSERT_EQ(opts.gop_mode, GOP_MODE_OFF);

    char *argv_gop_bad[] = { "acpifix.efi", "--gop-mode=invalid" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_gop_bad), 0);

    char *argv_gop_zero[] = { "acpifix.efi", "--gop-mode=0x1080" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_gop_zero), 0);

    char *argv_cl_default[] = { "acpifix.efi", "--chainload" };
    ASSERT_EQ(acpifix_options_parse(&opts, 2, argv_cl_default), 0);
    ASSERT_EQ(opts.chainload_mode, CHAINLOAD_FORCE_ON);
    ASSERT_NULL(opts.chainload_path);

    char *argv_cl_path[] = { "acpifix.efi", "--chainload=\\EFI\\Custom\\boot.efi" };
    ASSERT_EQ(acpifix_options_parse(&opts, 2, argv_cl_path), 0);
    ASSERT_EQ(opts.chainload_mode, CHAINLOAD_FORCE_ON);
    ASSERT_STR_EQ(opts.chainload_path, "\\EFI\\Custom\\boot.efi");

    char *argv_no_cl[] = { "acpifix.efi", "--chainload=\\EFI\\foo.efi", "--no-chainload" };
    ASSERT_EQ(acpifix_options_parse(&opts, 3, argv_no_cl), 0);
    ASSERT_EQ(opts.chainload_mode, CHAINLOAD_FORCE_OFF);
    ASSERT_NULL(opts.chainload_path);
}

static void test_options_reject_unknown_and_positional(void) {
    acpifix_options_t opts;

    char *argv_unknown[] = { "acpifix.efi", "--does-not-exist" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_unknown), 0);

    char *argv_unknown_short[] = { "acpifix.efi", "-Z" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_unknown_short), 0);

    /* Reject legacy positional "chainload" hack. */
    char *argv_legacy[] = { "acpifix.efi", "chainload" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_legacy), 0);

    /* Reject missing required argument. */
    char *argv_missing[] = { "acpifix.efi", "--enable" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_missing), 0);

    /* Reject unexpected argument on boolean flag. */
    char *argv_unexp[] = { "acpifix.efi", "--dry-run=1" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_unexp), 0);

    /* Reject empty --chainload= path. */
    char *argv_empty_cl[] = { "acpifix.efi", "--chainload=" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_empty_cl), 0);
}

static void test_options_d3000_crt(void) {
    acpifix_options_t opts;

    char *argv_min[] = { "acpifix.efi", "--d3000-crt=50" };
    ASSERT_EQ(acpifix_options_parse(&opts, 2, argv_min), 0);
    ASSERT_TRUE(opts.d3000_crt_explicit);
    ASSERT_UINT_EQ(opts.d3000_crt_temp, 50U);

    char *argv_mid[] = { "acpifix.efi", "--d3000-crt=105" };
    ASSERT_EQ(acpifix_options_parse(&opts, 2, argv_mid), 0);
    ASSERT_TRUE(opts.d3000_crt_explicit);
    ASSERT_UINT_EQ(opts.d3000_crt_temp, 105U);

    char *argv_max[] = { "acpifix.efi", "--d3000-crt=150" };
    ASSERT_EQ(acpifix_options_parse(&opts, 2, argv_max), 0);
    ASSERT_TRUE(opts.d3000_crt_explicit);
    ASSERT_UINT_EQ(opts.d3000_crt_temp, 150U);

    char *argv_low[] = { "acpifix.efi", "--d3000-crt=49" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_low), 0);

    char *argv_high[] = { "acpifix.efi", "--d3000-crt=151" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_high), 0);

    char *argv_zero[] = { "acpifix.efi", "--d3000-crt=0" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_zero), 0);

    char *argv_neg[] = { "acpifix.efi", "--d3000-crt=-10" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_neg), 0);

    char *argv_alpha[] = { "acpifix.efi", "--d3000-crt=105C" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_alpha), 0);

    char *argv_empty[] = { "acpifix.efi", "--d3000-crt=" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_empty), 0);

    char *argv_overflow[] = { "acpifix.efi", "--d3000-crt=99999999999999999999" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_overflow), 0);

    char *argv_missing[] = { "acpifix.efi", "--d3000-crt" };
    ASSERT_NE(acpifix_options_parse(&opts, 2, argv_missing), 0);

    char *argv_space[] = { "acpifix.efi", "--d3000-crt", "95" };
    ASSERT_EQ(acpifix_options_parse(&opts, 3, argv_space), 0);
    ASSERT_TRUE(opts.d3000_crt_explicit);
    ASSERT_UINT_EQ(opts.d3000_crt_temp, 95U);

    char *argv_leading_zero[] = { "acpifix.efi", "--d3000-crt=050" };
    ASSERT_EQ(acpifix_options_parse(&opts, 2, argv_leading_zero), 0);
    ASSERT_TRUE(opts.d3000_crt_explicit);
    ASSERT_UINT_EQ(opts.d3000_crt_temp, 50U);

    char *argv_repeat[] = { "acpifix.efi", "--d3000-crt=80", "--d3000-crt=120" };
    ASSERT_EQ(acpifix_options_parse(&opts, 3, argv_repeat), 0);
    ASSERT_TRUE(opts.d3000_crt_explicit);
    ASSERT_UINT_EQ(opts.d3000_crt_temp, 120U);
}

/* --- Context initialization & chainload policy tests --- */

static void test_context_should_chainload_policy(void) {
    mock_uefi_reset();
    reset_uacpi_stubs();

    acpifix_options_t opts;
    boot_context_t ctx;

    /* 1. Shell + AUTO => false */
    mock_set_is_shell(true);
    acpifix_options_init_defaults(&opts);
    boot_context_init(&ctx, &opts);
    ASSERT_TRUE(ctx.is_uefi_shell);
    ASSERT_FALSE(boot_context_should_chainload(&ctx));
    boot_context_destroy(&ctx);

    /* 2. Boot Manager + AUTO => true */
    mock_set_is_shell(false);
    acpifix_options_init_defaults(&opts);
    boot_context_init(&ctx, &opts);
    ASSERT_FALSE(ctx.is_uefi_shell);
    ASSERT_TRUE(boot_context_should_chainload(&ctx));
    boot_context_destroy(&ctx);

    /* 3. Shell + FORCE_ON => true */
    mock_set_is_shell(true);
    acpifix_options_init_defaults(&opts);
    opts.chainload_mode = CHAINLOAD_FORCE_ON;
    boot_context_init(&ctx, &opts);
    ASSERT_TRUE(boot_context_should_chainload(&ctx));
    boot_context_destroy(&ctx);

    /* 4. Boot Manager + FORCE_OFF => false */
    mock_set_is_shell(false);
    acpifix_options_init_defaults(&opts);
    opts.chainload_mode = CHAINLOAD_FORCE_OFF;
    boot_context_init(&ctx, &opts);
    ASSERT_FALSE(boot_context_should_chainload(&ctx));
    boot_context_destroy(&ctx);

    /* 5. dry_run suppresses chainload even with FORCE_ON */
    mock_set_is_shell(false);
    acpifix_options_init_defaults(&opts);
    opts.chainload_mode = CHAINLOAD_FORCE_ON;
    opts.dry_run = true;
    boot_context_init(&ctx, &opts);
    ASSERT_FALSE(boot_context_should_chainload(&ctx));
    boot_context_destroy(&ctx);
}

static void test_context_hardware_smbios_acpi_and_uacpi(void) {
    mock_uefi_reset();
    reset_uacpi_stubs();

    mock_set_midr_el1(HI1620_MIDR_VALUE);

    /* Add SMBIOS Type 1 with PGU-WBY0 (W510) */
    struct {
        SMBIOS_TABLE_TYPE1 t1;
        char strings[32];
    } __attribute__((packed)) rec1;
    memset(&rec1, 0, sizeof(rec1));
    rec1.t1.Hdr.Type = EFI_SMBIOS_TYPE_SYSTEM_INFORMATION;
    rec1.t1.Hdr.Length = (uint8_t)sizeof(SMBIOS_TABLE_TYPE1);
    rec1.t1.Manufacturer = 1;
    rec1.t1.ProductName = 2;
    memcpy(rec1.strings, "HUAWEI\0PGU-WBY0\0", 16);
    mock_smbios_add_record(&rec1, sizeof(rec1));

    /* Add ACPI tables via SDT mock fallback (no RSDP in config table). */
    EFI_ACPI_SDT_HEADER pcct_hdr;
    memset(&pcct_hdr, 0, sizeof(pcct_hdr));
    pcct_hdr.Signature = EFI_ACPI_SIG_PCCT;
    pcct_hdr.Length = sizeof(pcct_hdr);
    mock_acpi_install_existing(&pcct_hdr, sizeof(pcct_hdr));

    EFI_ACPI_SDT_HEADER spcr_hdr;
    memset(&spcr_hdr, 0, sizeof(spcr_hdr));
    spcr_hdr.Signature = EFI_ACPI_SIG_SPCR;
    spcr_hdr.Length = sizeof(spcr_hdr);
    mock_acpi_install_existing(&spcr_hdr, sizeof(spcr_hdr));

    acpifix_options_t opts;
    acpifix_options_init_defaults(&opts);
    boot_context_t ctx;
    boot_context_init(&ctx, &opts);

    ASSERT_TRUE(boot_context_is_hi1620(&ctx));
    ASSERT_TRUE(ctx.is_w510);
    ASSERT_NOT_NULL(ctx.gop);
    ASSERT_NOT_NULL(ctx.acpi_table);
    ASSERT_NOT_NULL(ctx.acpi_sdt);
    ASSERT_NOT_NULL(ctx.dxe_services);
    ASSERT_TRUE(ctx.has_pcct);
    ASSERT_FALSE(ctx.has_dbg2);
    ASSERT_TRUE(ctx.has_spcr);

    /* Ensure uACPI lazy init is idempotent and cleaned up on destroy. */
    ASSERT_EQ(boot_context_ensure_uacpi(&ctx), 0);
    ASSERT_EQ(boot_context_ensure_uacpi(&ctx), 0);
    ASSERT_EQ(g_stub_uacpi_init_calls, 1);
    ASSERT_TRUE(ctx.uacpi_active);

    boot_context_destroy(&ctx);
    ASSERT_FALSE(ctx.uacpi_active);
    ASSERT_EQ(g_stub_uacpi_shutdown_calls, 1);

    /* Verify RSDP + XSDT path (including non-NUL-terminated 6-byte OemId). */
    mock_uefi_reset();
    mock_set_midr_el1(0x410fd034ULL);

    EFI_ACPI_SDT_HEADER dbg2_hdr;
    memset(&dbg2_hdr, 0, sizeof(dbg2_hdr));
    dbg2_hdr.Signature = EFI_ACPI_SIG_DBG2;
    dbg2_hdr.Length = sizeof(dbg2_hdr);

    struct {
        EFI_ACPI_SDT_HEADER hdr;
        uint64_t entries[1];
    } __attribute__((packed)) xsdt;
    memset(&xsdt, 0, sizeof(xsdt));
    xsdt.hdr.Signature = EFI_ACPI_SIG_XSDT;
    xsdt.hdr.Length = (uint32_t)sizeof(xsdt);
    xsdt.entries[0] = (uint64_t)(uintptr_t)&dbg2_hdr;

    EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER rsdp;
    memset(&rsdp, 0, sizeof(rsdp));
    memcpy(&rsdp.Signature, "RSD PTR ", 8);
    memcpy(rsdp.OemId, "HISILI", 6); /* No NUL terminator on purpose */
    rsdp.Revision = EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER_REVISION;
    rsdp.Length = sizeof(rsdp);
    rsdp.XsdtAddress = (uint64_t)(uintptr_t)&xsdt;

    static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
    mock_add_config_table(&acpi2_guid, &rsdp);

    boot_context_init(&ctx, &opts);
    ASSERT_FALSE(boot_context_is_hi1620(&ctx));
    ASSERT_FALSE(ctx.is_w510);
    ASSERT_FALSE(ctx.has_pcct);
    ASSERT_TRUE(ctx.has_dbg2);
    ASSERT_FALSE(ctx.has_spcr);
    boot_context_destroy(&ctx);
}

/* --- Pipeline tests with mock modules --- */

#define MAX_EVENTS 32

typedef struct {
    const char *probe_order[MAX_EVENTS];
    size_t probe_count;
    const char *apply_order[MAX_EVENTS];
    size_t apply_count;
} trace_t;

static trace_t g_trace;

static void trace_reset(void) {
    memset(&g_trace, 0, sizeof(g_trace));
}

static void record_probe(const char *name) {
    if (g_trace.probe_count < MAX_EVENTS) {
        g_trace.probe_order[g_trace.probe_count++] = name;
    }
}

static void record_apply(const char *name) {
    if (g_trace.apply_count < MAX_EVENTS) {
        g_trace.apply_order[g_trace.apply_count++] = name;
    }
}

#define DEFINE_MOCK_MOD(sym, mod_name, mod_phase, mod_prio, mod_def, probe_res, apply_res) \
    static fix_probe_t probe_##sym(boot_context_t *ctx, const char **reason) {             \
        (void)ctx;                                                                         \
        record_probe(mod_name);                                                            \
        if ((probe_res) == FIX_PROBE_SKIP && reason != NULL) {                             \
            *reason = "mock skip";                                                         \
        } else if ((probe_res) == FIX_PROBE_ERROR && reason != NULL) {                     \
            *reason = "mock probe error";                                                  \
        }                                                                                  \
        return (probe_res);                                                                \
    }                                                                                      \
    static fix_status_t apply_##sym(boot_context_t *ctx) {                                 \
        (void)ctx;                                                                         \
        record_apply(mod_name);                                                            \
        return (apply_res);                                                                \
    }                                                                                      \
    static const fix_module_t g_mock_##sym = {                                             \
        .name = mod_name,                                                                  \
        .description = "mock " mod_name,                                                   \
        .phase = (mod_phase),                                                              \
        .priority = (mod_prio),                                                            \
        .default_enabled = (mod_def),                                                      \
        .probe = probe_##sym,                                                              \
        .apply = apply_##sym,                                                              \
    }

DEFINE_MOCK_MOD(gop,         "gop",              PHASE_EARLY_DISPLAY, 10, true,  FIX_PROBE_APPLY, FIX_STATUS_OK);
DEFINE_MOCK_MOD(memmap,      "memmap",           PHASE_MEMORY,        10, true,  FIX_PROBE_APPLY, FIX_STATUS_OK);
DEFINE_MOCK_MOD(acpi_late,   "acpi-late",        PHASE_ACPI_TABLES,   20, true,  FIX_PROBE_APPLY, FIX_STATUS_OK);
DEFINE_MOCK_MOD(acpi_a,      "acpi-tie-a",       PHASE_ACPI_TABLES,   10, true,  FIX_PROBE_APPLY, FIX_STATUS_OK);
DEFINE_MOCK_MOD(acpi_b,      "acpi-tie-b",       PHASE_ACPI_TABLES,   10, true,  FIX_PROBE_APPLY, FIX_STATUS_OK);
DEFINE_MOCK_MOD(dsdt_hid,    "dsdt-missing-hid", PHASE_DSDT_COLLECT,  10, true,  FIX_PROBE_APPLY, FIX_STATUS_OK);
DEFINE_MOCK_MOD(opt_off,     "optional-off",     PHASE_DSDT_COLLECT,  20, false, FIX_PROBE_APPLY, FIX_STATUS_OK);
DEFINE_MOCK_MOD(ssdt_commit, "ssdt-commit",      PHASE_DSDT_COMMIT,   10, true,  FIX_PROBE_APPLY, FIX_STATUS_OK);
DEFINE_MOCK_MOD(probe_skip,  "probe-skip",       PHASE_ACPI_TABLES,   30, true,  FIX_PROBE_SKIP,  FIX_STATUS_OK);
DEFINE_MOCK_MOD(probe_err,   "probe-err",        PHASE_MEMORY,        15, true,  FIX_PROBE_ERROR, FIX_STATUS_OK);
DEFINE_MOCK_MOD(apply_fail,  "apply-fail",       PHASE_MEMORY,        20, true,  FIX_PROBE_APPLY, FIX_STATUS_FAILED);

static void test_pipeline_sorts_by_phase_and_priority(void) {
    mock_uefi_reset();
    trace_reset();

    /* Deliberately out-of-order array; acpi-tie-a appears before acpi-tie-b. */
    const fix_module_t *mods[] = {
        &g_mock_ssdt_commit,
        &g_mock_acpi_late,
        &g_mock_dsdt_hid,
        &g_mock_acpi_a,
        &g_mock_memmap,
        &g_mock_acpi_b,
        &g_mock_gop,
    };

    acpifix_options_t opts;
    acpifix_options_init_defaults(&opts);
    boot_context_t ctx;
    boot_context_init(&ctx, &opts);

    pipeline_summary_t summary;
    ASSERT_EQ(pipeline_run(&ctx, mods, sizeof(mods) / sizeof(mods[0]), &summary), 0);
    ASSERT_EQ(summary.ok, 7);
    ASSERT_EQ(summary.skipped, 0);
    ASSERT_EQ(summary.failed, 0);
    ASSERT_FALSE(summary.aborted);

    ASSERT_EQ(g_trace.apply_count, 7);
    ASSERT_STR_EQ(g_trace.apply_order[0], "gop");
    ASSERT_STR_EQ(g_trace.apply_order[1], "memmap");
    ASSERT_STR_EQ(g_trace.apply_order[2], "acpi-tie-a");
    ASSERT_STR_EQ(g_trace.apply_order[3], "acpi-tie-b");
    ASSERT_STR_EQ(g_trace.apply_order[4], "acpi-late");
    ASSERT_STR_EQ(g_trace.apply_order[5], "dsdt-missing-hid");
    ASSERT_STR_EQ(g_trace.apply_order[6], "ssdt-commit");

    boot_context_destroy(&ctx);
}

static void test_pipeline_enable_disable_and_only(void) {
    mock_uefi_reset();

    const fix_module_t *mods[] = {
        &g_mock_gop,
        &g_mock_memmap,
        &g_mock_dsdt_hid,
        &g_mock_opt_off,
        &g_mock_ssdt_commit,
    };
    const size_t n = sizeof(mods) / sizeof(mods[0]);

    /* 1. --enable=optional-off --disable=memmap --no-gop */
    {
        trace_reset();
        acpifix_options_t opts;
        acpifix_options_init_defaults(&opts);
        opts.enable_list = "optional-off";
        opts.disable_list = "memmap";
        opts.gop_mode = GOP_MODE_OFF;

        boot_context_t ctx;
        boot_context_init(&ctx, &opts);
        pipeline_summary_t summary;
        ASSERT_EQ(pipeline_run(&ctx, mods, n, &summary), 0);

        ASSERT_EQ(summary.ok, 3);
        ASSERT_EQ(summary.skipped, 2);
        ASSERT_EQ(g_trace.apply_count, 3);
        ASSERT_STR_EQ(g_trace.apply_order[0], "dsdt-missing-hid");
        ASSERT_STR_EQ(g_trace.apply_order[1], "optional-off");
        ASSERT_STR_EQ(g_trace.apply_order[2], "ssdt-commit");
        boot_context_destroy(&ctx);
    }

    /* 2. --only=dsdt-missing-hid still keeps PHASE_DSDT_COMMIT enabled */
    {
        trace_reset();
        acpifix_options_t opts;
        acpifix_options_init_defaults(&opts);
        opts.only_list = "dsdt-missing-hid";

        boot_context_t ctx;
        boot_context_init(&ctx, &opts);
        pipeline_summary_t summary;
        ASSERT_EQ(pipeline_run(&ctx, mods, n, &summary), 0);

        ASSERT_EQ(summary.ok, 2);
        ASSERT_EQ(summary.skipped, 3);
        ASSERT_EQ(g_trace.apply_count, 2);
        ASSERT_STR_EQ(g_trace.apply_order[0], "dsdt-missing-hid");
        ASSERT_STR_EQ(g_trace.apply_order[1], "ssdt-commit");
        boot_context_destroy(&ctx);
    }

    /* 3. --only=dsdt-missing-hid --disable=ssdt-commit disables commit explicitly */
    {
        trace_reset();
        acpifix_options_t opts;
        acpifix_options_init_defaults(&opts);
        opts.only_list = "dsdt-missing-hid";
        opts.disable_list = "ssdt-commit";

        boot_context_t ctx;
        boot_context_init(&ctx, &opts);
        pipeline_summary_t summary;
        ASSERT_EQ(pipeline_run(&ctx, mods, n, &summary), 0);

        ASSERT_EQ(summary.ok, 1);
        ASSERT_EQ(summary.skipped, 4);
        ASSERT_EQ(g_trace.apply_count, 1);
        ASSERT_STR_EQ(g_trace.apply_order[0], "dsdt-missing-hid");
        boot_context_destroy(&ctx);
    }
}

static void test_pipeline_dry_run_never_applies(void) {
    mock_uefi_reset();
    trace_reset();

    const fix_module_t *mods[] = {
        &g_mock_gop,
        &g_mock_memmap,
        &g_mock_probe_skip,
        &g_mock_opt_off,
    };

    acpifix_options_t opts;
    acpifix_options_init_defaults(&opts);
    opts.dry_run = true;

    boot_context_t ctx;
    boot_context_init(&ctx, &opts);

    pipeline_summary_t summary;
    ASSERT_EQ(pipeline_run(&ctx, mods, sizeof(mods) / sizeof(mods[0]), &summary), 0);

    ASSERT_EQ(summary.ok, 2);
    ASSERT_EQ(summary.skipped, 2);
    ASSERT_EQ(summary.failed, 0);
    ASSERT_FALSE(summary.aborted);

    /* Probe called for the 3 enabled modules; apply NEVER called. */
    ASSERT_EQ(g_trace.probe_count, 3);
    ASSERT_EQ(g_trace.apply_count, 0);
    ASSERT_STR_EQ(g_trace.probe_order[0], "gop");
    ASSERT_STR_EQ(g_trace.probe_order[1], "memmap");
    ASSERT_STR_EQ(g_trace.probe_order[2], "probe-skip");

    boot_context_destroy(&ctx);
}

static void test_pipeline_best_effort_vs_strict(void) {
    mock_uefi_reset();

    const fix_module_t *mods[] = {
        &g_mock_gop,
        &g_mock_apply_fail,
        &g_mock_acpi_a,
    };
    const size_t n = sizeof(mods) / sizeof(mods[0]);

    /* Best-effort: continues after apply-fail */
    {
        trace_reset();
        acpifix_options_t opts;
        acpifix_options_init_defaults(&opts);
        opts.strict = false;

        boot_context_t ctx;
        boot_context_init(&ctx, &opts);
        pipeline_summary_t summary;
        ASSERT_NE(pipeline_run(&ctx, mods, n, &summary), 0);

        ASSERT_EQ(summary.ok, 2);
        ASSERT_EQ(summary.failed, 1);
        ASSERT_FALSE(summary.aborted);
        ASSERT_EQ(g_trace.apply_count, 3);
        ASSERT_STR_EQ(g_trace.apply_order[0], "gop");
        ASSERT_STR_EQ(g_trace.apply_order[1], "apply-fail");
        ASSERT_STR_EQ(g_trace.apply_order[2], "acpi-tie-a");
        boot_context_destroy(&ctx);
    }

    /* Strict: stops immediately after apply-fail */
    {
        trace_reset();
        acpifix_options_t opts;
        acpifix_options_init_defaults(&opts);
        opts.strict = true;

        boot_context_t ctx;
        boot_context_init(&ctx, &opts);
        pipeline_summary_t summary;
        ASSERT_NE(pipeline_run(&ctx, mods, n, &summary), 0);

        ASSERT_EQ(summary.ok, 1);
        ASSERT_EQ(summary.failed, 1);
        ASSERT_TRUE(summary.aborted);
        ASSERT_EQ(g_trace.apply_count, 2);
        ASSERT_STR_EQ(g_trace.apply_order[0], "gop");
        ASSERT_STR_EQ(g_trace.apply_order[1], "apply-fail");
        boot_context_destroy(&ctx);
    }

    /* Strict: stops immediately on FIX_PROBE_ERROR */
    {
        const fix_module_t *probe_err_mods[] = {
            &g_mock_gop,
            &g_mock_probe_err,
            &g_mock_acpi_a,
        };
        trace_reset();
        acpifix_options_t opts;
        acpifix_options_init_defaults(&opts);
        opts.strict = true;

        boot_context_t ctx;
        boot_context_init(&ctx, &opts);
        pipeline_summary_t summary;
        ASSERT_NE(pipeline_run(&ctx, probe_err_mods, 3, &summary), 0);

        ASSERT_EQ(summary.ok, 1);
        ASSERT_EQ(summary.failed, 1);
        ASSERT_TRUE(summary.aborted);
        ASSERT_EQ(g_trace.apply_count, 1);
        ASSERT_STR_EQ(g_trace.apply_order[0], "gop");
        boot_context_destroy(&ctx);
    }
}

/* --- Chainload tests --- */

static void test_chainload_default_override_and_leak_free(void) {
    /* 1. Default Microsoft path */
    mock_uefi_reset();
    ASSERT_EQ(chainload_bootmgr(NULL), 0);
    ASSERT_STR_EQ(mock_last_loaded_path(), "\\EFI\\Microsoft\\Boot\\bootmgfw.efi");
    ASSERT_TRUE(mock_last_image_started());
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);

    /* 2. Custom override path */
    mock_uefi_reset();
    ASSERT_EQ(chainload_bootmgr("\\EFI\\Custom\\loader.efi"), 0);
    ASSERT_STR_EQ(mock_last_loaded_path(), "\\EFI\\Custom\\loader.efi");
    ASSERT_TRUE(mock_last_image_started());
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);

    /* 3. LoadImage failure must still leak zero pool allocations */
    mock_uefi_reset();
    mock_chainload_set_fail_load(true);
    ASSERT_NE(chainload_bootmgr("\\EFI\\Missing\\boot.efi"), 0);
    ASSERT_FALSE(mock_last_image_started());
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

int main(int argc, char **argv) {
    /* Keep unit test output concise during expected-error CLI tests. */
    log_set_level(LOG_LEVEL_QUIET);

    static const test_case_t cases[] = {
        TEST_CASE(test_options_defaults_and_basic_flags),
        TEST_CASE(test_options_gop_and_chainload),
        TEST_CASE(test_options_reject_unknown_and_positional),
        TEST_CASE(test_options_d3000_crt),
        TEST_CASE(test_context_should_chainload_policy),
        TEST_CASE(test_context_hardware_smbios_acpi_and_uacpi),
        TEST_CASE(test_pipeline_sorts_by_phase_and_priority),
        TEST_CASE(test_pipeline_enable_disable_and_only),
        TEST_CASE(test_pipeline_dry_run_never_applies),
        TEST_CASE(test_pipeline_best_effort_vs_strict),
        TEST_CASE(test_chainload_default_override_and_leak_free),
    };
    return test_run_suite("test_pipeline", cases, sizeof(cases) / sizeof(cases[0]),
                          argc, argv);
}
