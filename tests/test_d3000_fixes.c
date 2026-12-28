#include "test_framework.h"
#include "mock_uefi.h"

#include "common/log.h"
#include "core/context.h"
#include "core/fix.h"
#include "core/platform.h"
#include "uefi/uefi_acpi.h"

#include <stdint.h>
#include <string.h>

#define D3000_MIDR_SAMPLE 0x700f8620ULL
#define D3000_VAR_SIZE    0x4dU
#define D3000_ZCRT_OFF    0x27U

static const efi_guid_t k_feature_cfg_guid = {
    0x067130aaU, 0x3678U, 0x11eeU, { 0x8a, 0x78, 0xab, 0x80, 0x10, 0xdb, 0x2b, 0x5f }
};

#pragma pack(push, 1)
typedef struct {
    EFI_ACPI_DBG2_DEBUG_DEVICE_INFORMATION_STRUCT DdiHeader;
    EFI_ACPI_GAS Address;
    uint32_t     AddressSize;
    char         NamespaceString[11];
} d3000_dbg2_ddi_t;

typedef struct {
    EFI_ACPI_DEBUG_PORT_2_DESCRIPTION_TABLE Desc;
    d3000_dbg2_ddi_t                        Ddi;
} d3000_dbg2_table_t;
#pragma pack(pop)

_Static_assert(sizeof(d3000_dbg2_table_t) == 93, "D3000 DBG2 fixture must match 93-byte hardware table");

static uint8_t acpi_sum_bytes(const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    uint8_t sum = 0;
    for (size_t i = 0; i < len; i++) {
        sum = (uint8_t)(sum + p[i]);
    }
    return sum;
}

static EFI_ACPI_SDT_HEADER make_dummy_table(uint32_t sig) {
    EFI_ACPI_SDT_HEADER hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.Signature = sig;
    hdr.Length = (uint32_t)sizeof(hdr);
    hdr.Revision = 1U;
    return hdr;
}

static d3000_dbg2_table_t make_d3000_dbg2(uint64_t base_addr, uint16_t subtype, const char *ns) {
    d3000_dbg2_table_t tbl;
    memset(&tbl, 0, sizeof(tbl));

    tbl.Desc.Header.Signature = EFI_ACPI_SIG_DBG2;
    tbl.Desc.Header.Length = (uint32_t)sizeof(tbl);
    tbl.Desc.Header.Revision = EFI_ACPI_DBG2_TABLE_REVISION;
    memcpy(tbl.Desc.Header.OemId, "PHYTIU", 6);
    tbl.Desc.OffsetDbgDeviceInfo = (uint32_t)EFI_OFFSETOF(d3000_dbg2_table_t, Ddi);
    tbl.Desc.NumberDbgDeviceInfo = 1U;

    tbl.Ddi.DdiHeader.Revision = 0U;
    tbl.Ddi.DdiHeader.Length = (uint16_t)sizeof(d3000_dbg2_ddi_t);
    tbl.Ddi.DdiHeader.NumberofGenericAddressRegisters = 1U;
    tbl.Ddi.DdiHeader.NameSpaceStringLength = (uint16_t)sizeof(tbl.Ddi.NamespaceString);
    tbl.Ddi.DdiHeader.NameSpaceStringOffset = (uint16_t)EFI_OFFSETOF(d3000_dbg2_ddi_t, NamespaceString);
    tbl.Ddi.DdiHeader.PortType = EFI_ACPI_DBG2_PORT_TYPE_SERIAL;
    tbl.Ddi.DdiHeader.PortSubtype = subtype;
    tbl.Ddi.DdiHeader.BaseAddressRegisterOffset = (uint16_t)EFI_OFFSETOF(d3000_dbg2_ddi_t, Address);
    tbl.Ddi.DdiHeader.AddressSizeOffset = (uint16_t)EFI_OFFSETOF(d3000_dbg2_ddi_t, AddressSize);

    tbl.Ddi.Address.AddressSpaceId = EFI_ACPI_GAS_SYSTEM_MEMORY;
    tbl.Ddi.Address.RegisterBitWidth = 32U;
    tbl.Ddi.Address.AccessSize = EFI_ACPI_GAS_ACCESS_DWORD;
    tbl.Ddi.Address.Address = base_addr;
    tbl.Ddi.AddressSize = 0x1000U;
    memcpy(tbl.Ddi.NamespaceString, ns, sizeof(tbl.Ddi.NamespaceString));

    tbl.Desc.Header.Checksum = (uint8_t)(0U - acpi_sum_bytes(&tbl, sizeof(tbl)));
    return tbl;
}

static void init_acpi_protocols(boot_context_t *ctx) {
    efi_guid_t acpi_tbl_guid = EFI_ACPI_TABLE_PROTOCOL_GUID;
    efi_guid_t acpi_sdt_guid = EFI_ACPI_SDT_PROTOCOL_GUID;

    void *iface = NULL;
    if (!EFI_ERROR(BS->LocateProtocol(&acpi_tbl_guid, NULL, &iface))) {
        ctx->acpi_table = (EFI_ACPI_TABLE_PROTOCOL *)iface;
    }
    iface = NULL;
    if (!EFI_ERROR(BS->LocateProtocol(&acpi_sdt_guid, NULL, &iface))) {
        ctx->acpi_sdt = (EFI_ACPI_SDT_PROTOCOL *)iface;
    }
}

static void seed_feature_config(uint8_t zcrt, uint32_t attr) {
    uint8_t buf[D3000_VAR_SIZE];
    for (size_t i = 0; i < sizeof(buf); i++) {
        buf[i] = (uint8_t)(0xA0U + (i & 0x1FU));
    }
    buf[D3000_ZCRT_OFF] = zcrt;
    mock_var_set(L"FeatureConfigVar", &k_feature_cfg_guid, attr, buf, sizeof(buf));
}

/* --- Platform MIDR detection tests --- */

static void test_platform_midr_matching(void) {
    ASSERT_TRUE(platform_is_hi1620_midr(HI1620_MIDR_VALUE));
    ASSERT_FALSE(platform_is_hi1620_midr(0x481fd011ULL));
    ASSERT_FALSE(platform_is_hi1620_midr(D3000_MIDR_SAMPLE));

    ASSERT_TRUE(platform_is_d3000_midr(0x700f8620ULL));
    ASSERT_TRUE(platform_is_d3000_midr(0x701f8621ULL));
    ASSERT_TRUE(platform_is_d3000_midr(0x702f862fULL));
    ASSERT_FALSE(platform_is_d3000_midr(0x700f8630ULL));
    ASSERT_FALSE(platform_is_d3000_midr(0x410f8620ULL));
    ASSERT_FALSE(platform_is_d3000_midr(HI1620_MIDR_VALUE));
    ASSERT_FALSE(platform_is_d3000_midr(0ULL));

    ASSERT_FALSE(boot_context_is_hi1620(NULL));
    ASSERT_FALSE(boot_context_is_d3000(NULL));

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.midr_el1 = D3000_MIDR_SAMPLE;
    ASSERT_TRUE(boot_context_is_d3000(&ctx));
    ASSERT_FALSE(boot_context_is_hi1620(&ctx));
}

/* --- d3000-pcct tests --- */

static void test_d3000_pcct_uninstalls_all_pcct(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    ASSERT_STR_EQ(g_fix_d3000_pcct.name, "d3000-pcct");
    ASSERT_EQ(g_fix_d3000_pcct.phase, PHASE_ACPI_TABLES);
    ASSERT_EQ(g_fix_d3000_pcct.priority, 10);
    ASSERT_TRUE(g_fix_d3000_pcct.default_enabled);

    EFI_ACPI_SDT_HEADER facp = make_dummy_table(EFI_SIGNATURE_32('F', 'A', 'C', 'P'));
    EFI_ACPI_SDT_HEADER pcct1 = make_dummy_table(EFI_ACPI_SIG_PCCT);
    EFI_ACPI_SDT_HEADER madt = make_dummy_table(EFI_SIGNATURE_32('A', 'P', 'I', 'C'));
    EFI_ACPI_SDT_HEADER pcct2 = make_dummy_table(EFI_ACPI_SIG_PCCT);

    mock_acpi_install_existing(&facp, sizeof(facp));
    mock_acpi_install_existing(&pcct1, sizeof(pcct1));
    mock_acpi_install_existing(&madt, sizeof(madt));
    mock_acpi_install_existing(&pcct2, sizeof(pcct2));

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.midr_el1 = D3000_MIDR_SAMPLE;
    ctx.has_pcct = true;
    init_acpi_protocols(&ctx);

    const char *reason = NULL;
    ASSERT_EQ(g_fix_d3000_pcct.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_d3000_pcct.apply(&ctx), FIX_STATUS_OK);

    ASSERT_FALSE(mock_acpi_has_signature(EFI_ACPI_SIG_PCCT));
    ASSERT_FALSE(ctx.has_pcct);
    ASSERT_UINT_EQ(mock_acpi_table_count(), 2U);
    ASSERT_TRUE(mock_acpi_has_signature(EFI_SIGNATURE_32('F', 'A', 'C', 'P')));
    ASSERT_TRUE(mock_acpi_has_signature(EFI_SIGNATURE_32('A', 'P', 'I', 'C')));
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
}

static void test_d3000_pcct_skip_conditions(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    init_acpi_protocols(&ctx);

    const char *reason = NULL;
    ctx.midr_el1 = HI1620_MIDR_VALUE;
    ctx.has_pcct = true;
    ASSERT_EQ(g_fix_d3000_pcct.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "not Phytium D3000");

    ctx.midr_el1 = D3000_MIDR_SAMPLE;
    ctx.has_pcct = false;
    reason = NULL;
    ASSERT_EQ(g_fix_d3000_pcct.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "PCCT not present");

    ctx.has_pcct = true;
    ctx.acpi_table = NULL;
    reason = NULL;
    ASSERT_EQ(g_fix_d3000_pcct.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "ACPI protocols unavailable");
}

/* --- d3000-dbg2 tests --- */

static void test_d3000_dbg2_patches_com0_to_uar0(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    ASSERT_STR_EQ(g_fix_d3000_dbg2.name, "d3000-dbg2");
    ASSERT_EQ(g_fix_d3000_dbg2.phase, PHASE_ACPI_TABLES);
    ASSERT_EQ(g_fix_d3000_dbg2.priority, 20);
    ASSERT_TRUE(g_fix_d3000_dbg2.default_enabled);

    d3000_dbg2_table_t dbg2 = make_d3000_dbg2(
        0x28008000ULL,
        EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_ARM_PL011_UART,
        "\\_SB_.COM0"
    );
    mock_acpi_install_existing(&dbg2, sizeof(dbg2));

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.midr_el1 = D3000_MIDR_SAMPLE;
    ctx.has_dbg2 = true;
    init_acpi_protocols(&ctx);

    const char *reason = NULL;
    ASSERT_EQ(g_fix_d3000_dbg2.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_d3000_dbg2.apply(&ctx), FIX_STATUS_OK);

    ASSERT_UINT_EQ(mock_acpi_table_count(), 1U);
    size_t out_len = 0;
    const void *installed = mock_acpi_get_table(0, &out_len);
    ASSERT_NOT_NULL(installed);
    ASSERT_UINT_EQ(out_len, sizeof(d3000_dbg2_table_t));
    ASSERT_UINT_EQ(acpi_sum_bytes(installed, out_len), 0U);

    d3000_dbg2_table_t after;
    memcpy(&after, installed, sizeof(after));
    ASSERT_UINT_EQ(after.Ddi.Address.Address, 0x28008000ULL);
    ASSERT_STR_EQ(after.Ddi.NamespaceString, "\\_SB_.UAR0");

    /* Idempotent: second probe must skip. */
    reason = NULL;
    ASSERT_EQ(g_fix_d3000_dbg2.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "DBG2 does not need UAR0 namepath fix");

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
}

static void test_d3000_dbg2_skips_unrelated_and_malformed(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    init_acpi_protocols(&ctx);

    /* Non-D3000 skips. */
    ctx.midr_el1 = HI1620_MIDR_VALUE;
    ctx.has_dbg2 = true;
    const char *reason = NULL;
    ASSERT_EQ(g_fix_d3000_dbg2.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "not Phytium D3000");

    /* DBG2 absent skips. */
    ctx.midr_el1 = D3000_MIDR_SAMPLE;
    ctx.has_dbg2 = false;
    reason = NULL;
    ASSERT_EQ(g_fix_d3000_dbg2.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "DBG2 not present");

    /* Different base address skips. */
    ctx.has_dbg2 = true;
    d3000_dbg2_table_t wrong_addr = make_d3000_dbg2(
        0x28009000ULL,
        EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_ARM_PL011_UART,
        "\\_SB_.COM0"
    );
    mock_acpi_install_existing(&wrong_addr, sizeof(wrong_addr));
    ASSERT_EQ(g_fix_d3000_dbg2.probe(&ctx, &reason), FIX_PROBE_SKIP);

    /* Wrong port subtype skips. */
    mock_uefi_reset();
    init_acpi_protocols(&ctx);
    d3000_dbg2_table_t wrong_sub = make_d3000_dbg2(
        0x28008000ULL,
        EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_FULL_16550,
        "\\_SB_.COM0"
    );
    mock_acpi_install_existing(&wrong_sub, sizeof(wrong_sub));
    ASSERT_EQ(g_fix_d3000_dbg2.probe(&ctx, &reason), FIX_PROBE_SKIP);

    /* Malformed out-of-bounds DDI offsets skip safely. */
    mock_uefi_reset();
    init_acpi_protocols(&ctx);
    d3000_dbg2_table_t bad_off = make_d3000_dbg2(
        0x28008000ULL,
        EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_ARM_PL011_UART,
        "\\_SB_.COM0"
    );
    bad_off.Ddi.DdiHeader.NameSpaceStringOffset = 0x0400U;
    mock_acpi_install_existing(&bad_off, sizeof(bad_off));
    ASSERT_EQ(g_fix_d3000_dbg2.probe(&ctx, &reason), FIX_PROBE_SKIP);

    /* OffsetDbgDeviceInfo overlapping the 44-byte DBG2 header skips safely. */
    mock_uefi_reset();
    init_acpi_protocols(&ctx);
    d3000_dbg2_table_t overlap_off = make_d3000_dbg2(
        0x28008000ULL,
        EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_ARM_PL011_UART,
        "\\_SB_.COM0"
    );
    overlap_off.Desc.OffsetDbgDeviceInfo = 16U;
    mock_acpi_install_existing(&overlap_off, sizeof(overlap_off));
    ASSERT_EQ(g_fix_d3000_dbg2.probe(&ctx, &reason), FIX_PROBE_SKIP);

    /* Zero-length DDI skips safely without infinite loop. */
    mock_uefi_reset();
    init_acpi_protocols(&ctx);
    d3000_dbg2_table_t zero_ddi = make_d3000_dbg2(
        0x28008000ULL,
        EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_ARM_PL011_UART,
        "\\_SB_.COM0"
    );
    zero_ddi.Ddi.DdiHeader.Length = 0U;
    mock_acpi_install_existing(&zero_ddi, sizeof(zero_ddi));
    ASSERT_EQ(g_fix_d3000_dbg2.probe(&ctx, &reason), FIX_PROBE_SKIP);

    /* Prefix-only match ("\\_SB_.COM01" without NUL at byte 10) must not match. */
    mock_uefi_reset();
    init_acpi_protocols(&ctx);
    d3000_dbg2_table_t prefix_only = make_d3000_dbg2(
        0x28008000ULL,
        EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_ARM_PL011_UART,
        "\\_SB_.COM0"
    );
    prefix_only.Ddi.NamespaceString[10] = '1';
    mock_acpi_install_existing(&prefix_only, sizeof(prefix_only));
    ASSERT_EQ(g_fix_d3000_dbg2.probe(&ctx, &reason), FIX_PROBE_SKIP);

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
}

/* Custom ACPI Table protocol wrappers for failure/rollback testing */
static EFI_ACPI_TABLE_PROTOCOL *g_real_acpi_table = NULL;
static int g_fail_install_countdown = 0;
static bool g_fail_uninstall = false;

static efi_status_t EFIAPI stub_install_fail(
    EFI_ACPI_TABLE_PROTOCOL *self,
    const void *buf,
    uintn_t len,
    uintn_t *key
) {
    (void)self;
    if (g_fail_install_countdown > 0) {
        g_fail_install_countdown--;
        return EFI_OUT_OF_RESOURCES;
    }
    return g_real_acpi_table->InstallAcpiTable(g_real_acpi_table, buf, len, key);
}

static efi_status_t EFIAPI stub_uninstall_maybe_fail(
    EFI_ACPI_TABLE_PROTOCOL *self,
    uintn_t key
) {
    (void)self;
    if (g_fail_uninstall) {
        return EFI_DEVICE_ERROR;
    }
    return g_real_acpi_table->UninstallAcpiTable(g_real_acpi_table, key);
}

static efi_status_t EFIAPI stub_uninstall_noop(
    EFI_ACPI_TABLE_PROTOCOL *self,
    uintn_t key
) {
    (void)self;
    (void)key;
    return EFI_SUCCESS;
}

static void test_d3000_pcct_stuck_key_and_uninstall_failure(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    EFI_ACPI_SDT_HEADER pcct = make_dummy_table(EFI_ACPI_SIG_PCCT);
    mock_acpi_install_existing(&pcct, sizeof(pcct));

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.midr_el1 = D3000_MIDR_SAMPLE;
    ctx.has_pcct = true;
    init_acpi_protocols(&ctx);
    g_real_acpi_table = ctx.acpi_table;

    /* Stuck key: UninstallAcpiTable returns EFI_SUCCESS without removing table. */
    EFI_ACPI_TABLE_PROTOCOL stuck_proto = {
        .InstallAcpiTable = g_real_acpi_table->InstallAcpiTable,
        .UninstallAcpiTable = stub_uninstall_noop,
    };
    ctx.acpi_table = &stuck_proto;
    ASSERT_EQ(g_fix_d3000_pcct.apply(&ctx), FIX_STATUS_FAILED);
    ASSERT_TRUE(ctx.has_pcct);

    /* UninstallAcpiTable error leaves has_pcct intact. */
    EFI_ACPI_TABLE_PROTOCOL err_proto = {
        .InstallAcpiTable = g_real_acpi_table->InstallAcpiTable,
        .UninstallAcpiTable = stub_uninstall_maybe_fail,
    };
    g_fail_uninstall = true;
    ctx.acpi_table = &err_proto;
    ASSERT_EQ(g_fix_d3000_pcct.apply(&ctx), FIX_STATUS_FAILED);
    ASSERT_TRUE(ctx.has_pcct);
    g_fail_uninstall = false;
}

static void test_d3000_dbg2_install_failure_and_rollback(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    d3000_dbg2_table_t dbg2 = make_d3000_dbg2(
        0x28008000ULL,
        EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_ARM_PL011_UART,
        "\\_SB_.COM0"
    );
    mock_acpi_install_existing(&dbg2, sizeof(dbg2));

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.midr_el1 = D3000_MIDR_SAMPLE;
    ctx.has_dbg2 = true;
    init_acpi_protocols(&ctx);
    g_real_acpi_table = ctx.acpi_table;

    EFI_ACPI_TABLE_PROTOCOL wrap = {
        .InstallAcpiTable = stub_install_fail,
        .UninstallAcpiTable = stub_uninstall_maybe_fail,
    };
    ctx.acpi_table = &wrap;

    /* 1. Uninstall failure fails cleanly with zero leaks. */
    g_fail_uninstall = true;
    ASSERT_EQ(g_fix_d3000_dbg2.apply(&ctx), FIX_STATUS_FAILED);
    ASSERT_TRUE(ctx.has_dbg2);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
    g_fail_uninstall = false;

    /* 2. First InstallAcpiTable fails, rollback succeeds: original table restored. */
    g_fail_install_countdown = 1;
    ASSERT_EQ(g_fix_d3000_dbg2.apply(&ctx), FIX_STATUS_FAILED);
    ASSERT_TRUE(ctx.has_dbg2);
    ASSERT_UINT_EQ(mock_acpi_table_count(), 1U);
    const d3000_dbg2_table_t *restored = (const d3000_dbg2_table_t *)mock_acpi_get_table(0, NULL);
    ASSERT_NOT_NULL(restored);
    ASSERT_STR_EQ(restored->Ddi.NamespaceString, "\\_SB_.COM0");
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);

    /* 3. Both install and rollback fail: has_dbg2 cleared, zero leaks. */
    g_fail_install_countdown = 2;
    ASSERT_EQ(g_fix_d3000_dbg2.apply(&ctx), FIX_STATUS_FAILED);
    ASSERT_FALSE(ctx.has_dbg2);
    ASSERT_UINT_EQ(mock_acpi_table_count(), 0U);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
}

/* --- d3000-tzcrt tests --- */

static void test_d3000_tzcrt_default_fixes_invalid_and_preserves_attr(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    ASSERT_STR_EQ(g_fix_d3000_tzcrt.name, "d3000-tzcrt");
    ASSERT_EQ(g_fix_d3000_tzcrt.phase, PHASE_ACPI_TABLES);
    ASSERT_EQ(g_fix_d3000_tzcrt.priority, 30);
    ASSERT_TRUE(g_fix_d3000_tzcrt.default_enabled);

    const uint32_t volatile_attr =
        EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS;
    seed_feature_config(0U, volatile_attr);

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.midr_el1 = D3000_MIDR_SAMPLE;
    ctx.opts.d3000_crt_explicit = false;
    ctx.opts.d3000_crt_temp = D3000_CRT_DEFAULT_TEMP;

    const char *reason = NULL;
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_d3000_tzcrt.apply(&ctx), FIX_STATUS_OK);
    ASSERT_UINT_EQ(mock_var_write_count(), 1U);

    uint32_t out_attr = 0;
    uint8_t out_buf[D3000_VAR_SIZE];
    size_t out_len = sizeof(out_buf);
    ASSERT_TRUE(mock_var_get(L"FeatureConfigVar", &k_feature_cfg_guid,
                             &out_attr, out_buf, &out_len));
    ASSERT_UINT_EQ(out_len, D3000_VAR_SIZE);
    ASSERT_UINT_EQ(out_attr, volatile_attr);
    ASSERT_UINT_EQ(out_attr & EFI_VARIABLE_NON_VOLATILE, 0U);
    ASSERT_UINT_EQ(out_buf[D3000_ZCRT_OFF], D3000_CRT_DEFAULT_TEMP);
    for (size_t i = 0; i < sizeof(out_buf); i++) {
        if (i == D3000_ZCRT_OFF) {
            continue;
        }
        ASSERT_UINT_EQ(out_buf[i], (uint8_t)(0xA0U + (i & 0x1FU)));
    }

    /* Second probe must skip now that ZCRT is valid. */
    reason = NULL;
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "TZ00 ZCRT already valid");

    /* Values below 50 or above 150 are repaired in default mode. */
    seed_feature_config(49U, volatile_attr);
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, NULL), FIX_PROBE_APPLY);
    seed_feature_config(151U, volatile_attr);
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, NULL), FIX_PROBE_APPLY);

    /* Boundary valid values (50, 85, 150) are left untouched in default mode. */
    seed_feature_config(50U, volatile_attr);
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, NULL), FIX_PROBE_SKIP);
    seed_feature_config(85U, volatile_attr);
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, NULL), FIX_PROBE_SKIP);
    seed_feature_config(150U, volatile_attr);
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, NULL), FIX_PROBE_SKIP);
}

static void test_d3000_tzcrt_explicit_override_and_errors(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    const uint32_t volatile_attr =
        EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS;
    seed_feature_config(85U, volatile_attr);

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.midr_el1 = D3000_MIDR_SAMPLE;
    ctx.opts.d3000_crt_explicit = true;
    ctx.opts.d3000_crt_temp = 95U;

    /* Explicit override modifies even a valid existing value. */
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, NULL), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_d3000_tzcrt.apply(&ctx), FIX_STATUS_OK);
    ASSERT_UINT_EQ(mock_var_write_count(), 1U);

    uint8_t out_buf[D3000_VAR_SIZE];
    size_t out_len = sizeof(out_buf);
    ASSERT_TRUE(mock_var_get(L"FeatureConfigVar", &k_feature_cfg_guid,
                             NULL, out_buf, &out_len));
    ASSERT_UINT_EQ(out_buf[D3000_ZCRT_OFF], 95U);

    /* Explicit override skips when value already matches. */
    const char *reason = NULL;
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "TZ00 ZCRT already matches target");

    /* Write error propagates as FIX_STATUS_FAILED. */
    ctx.opts.d3000_crt_temp = 110U;
    mock_var_set_fail_write(true);
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, NULL), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_d3000_tzcrt.apply(&ctx), FIX_STATUS_FAILED);
    mock_var_set_fail_write(false);

    /* Wrong size skips. */
    uint8_t short_buf[16];
    memset(short_buf, 0, sizeof(short_buf));
    mock_var_set(L"FeatureConfigVar", &k_feature_cfg_guid, volatile_attr,
                 short_buf, sizeof(short_buf));
    reason = NULL;
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "FeatureConfigVar unexpected size");

    /* Oversized variable skips cleanly via EFI_BUFFER_TOO_SMALL. */
    uint8_t big_buf[128];
    memset(big_buf, 0, sizeof(big_buf));
    mock_var_set(L"FeatureConfigVar", &k_feature_cfg_guid, volatile_attr,
                 big_buf, sizeof(big_buf));
    reason = NULL;
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "FeatureConfigVar unexpected size");

    /* Missing variable skips. */
    mock_var_clear();
    reason = NULL;
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "FeatureConfigVar not present");

    /* Non-D3000 skips. */
    ctx.midr_el1 = HI1620_MIDR_VALUE;
    reason = NULL;
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "not Phytium D3000");

    /* Missing RT skips. */
    ctx.midr_el1 = D3000_MIDR_SAMPLE;
    efi_runtime_services_t *saved_rt = RT;
    RT = NULL;
    reason = NULL;
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "UEFI Runtime Services unavailable");
    RT = saved_rt;

    /* Zero-initialized opts (d3000_crt_temp == 0, explicit == false) falls back to 105 C. */
    mock_uefi_reset();
    seed_feature_config(0U, volatile_attr);
    memset(&ctx, 0, sizeof(ctx));
    ctx.midr_el1 = D3000_MIDR_SAMPLE;
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, NULL), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_d3000_tzcrt.apply(&ctx), FIX_STATUS_OK);
    out_len = sizeof(out_buf);
    ASSERT_TRUE(mock_var_get(L"FeatureConfigVar", &k_feature_cfg_guid,
                             NULL, out_buf, &out_len));
    ASSERT_UINT_EQ(out_buf[D3000_ZCRT_OFF], D3000_CRT_DEFAULT_TEMP);
    /* Direct apply on already-valid variable skips. */
    ASSERT_EQ(g_fix_d3000_tzcrt.apply(&ctx), FIX_STATUS_SKIPPED);

    /* Explicit mode with out-of-range programmatic temp must fail safely. */
    ctx.opts.d3000_crt_explicit = true;
    ctx.opts.d3000_crt_temp = 20U;
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, &reason), FIX_PROBE_ERROR);
    ASSERT_EQ(g_fix_d3000_tzcrt.apply(&ctx), FIX_STATUS_FAILED);

    /* attr == 0 must NOT trigger SetVariable deletion semantics. */
    mock_uefi_reset();
    seed_feature_config(0U, 0U);
    memset(&ctx, 0, sizeof(ctx));
    ctx.midr_el1 = D3000_MIDR_SAMPLE;
    reason = NULL;
    ASSERT_EQ(g_fix_d3000_tzcrt.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "FeatureConfigVar missing boot-service access attribute");
    ASSERT_EQ(g_fix_d3000_tzcrt.apply(&ctx), FIX_STATUS_FAILED);
    ASSERT_UINT_EQ(mock_var_write_count(), 0U);
    out_len = sizeof(out_buf);
    ASSERT_TRUE(mock_var_get(L"FeatureConfigVar", &k_feature_cfg_guid,
                             NULL, out_buf, &out_len));

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0U);
}

int main(int argc, char **argv) {
    static const test_case_t cases[] = {
        TEST_CASE(test_platform_midr_matching),
        TEST_CASE(test_d3000_pcct_uninstalls_all_pcct),
        TEST_CASE(test_d3000_pcct_skip_conditions),
        TEST_CASE(test_d3000_pcct_stuck_key_and_uninstall_failure),
        TEST_CASE(test_d3000_dbg2_patches_com0_to_uar0),
        TEST_CASE(test_d3000_dbg2_skips_unrelated_and_malformed),
        TEST_CASE(test_d3000_dbg2_install_failure_and_rollback),
        TEST_CASE(test_d3000_tzcrt_default_fixes_invalid_and_preserves_attr),
        TEST_CASE(test_d3000_tzcrt_explicit_override_and_errors),
    };
    return test_run_suite("test_d3000_fixes", cases, sizeof(cases) / sizeof(cases[0]), argc, argv);
}
