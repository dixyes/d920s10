#include "test_framework.h"
#include "mock_uefi.h"

#include "acpi/aml.h"
#include "acpi/dixy_hid.h"
#include "acpi/ssdt_builder.h"
#include "core/context.h"
#include "core/fix.h"
#include "common/log.h"
#include "hi1620/hob_ddrc.h"
#include "hi1620/pcct_fix.h"
#include "uefi/uefi_acpi.h"
#include "uefi/uefi_helpers.h"

#include <stdint.h>
#include <string.h>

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

static void init_protocols(boot_context_t *ctx) {
    efi_guid_t gop_guid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
    efi_guid_t acpi_tbl_guid = EFI_ACPI_TABLE_PROTOCOL_GUID;
    efi_guid_t acpi_sdt_guid = EFI_ACPI_SDT_PROTOCOL_GUID;

    void *iface = NULL;
    if (!EFI_ERROR(BS->LocateProtocol(&gop_guid, NULL, &iface))) {
        ctx->gop = (efi_gop_t *)iface;
    }
    iface = NULL;
    if (!EFI_ERROR(BS->LocateProtocol(&acpi_tbl_guid, NULL, &iface))) {
        ctx->acpi_table = (EFI_ACPI_TABLE_PROTOCOL *)iface;
    }
    iface = NULL;
    if (!EFI_ERROR(BS->LocateProtocol(&acpi_sdt_guid, NULL, &iface))) {
        ctx->acpi_sdt = (EFI_ACPI_SDT_PROTOCOL *)iface;
    }
}

/* --- GOP tests --- */

static void test_gop_auto_prefers_1080p_over_non_preferred(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    ASSERT_STR_EQ(g_fix_gop.name, "gop");
    ASSERT_EQ(g_fix_gop.phase, PHASE_EARLY_DISPLAY);
    ASSERT_EQ(g_fix_gop.priority, 10);
    ASSERT_TRUE(g_fix_gop.default_enabled);

    mock_gop_clear();
    mock_gop_add_mode(800U, 600U, PixelBlueGreenRedReserved8BitPerColor);    /* 0 */
    mock_gop_add_mode(1600U, 1200U, PixelBlueGreenRedReserved8BitPerColor);  /* 1 */
    mock_gop_add_mode(1920U, 1080U, PixelBlueGreenRedReserved8BitPerColor);  /* 2 (preferred) */
    mock_gop_add_mode(2048U, 1536U, PixelBlueGreenRedReserved8BitPerColor);  /* 3 (larger 4:3, non-preferred) */
    mock_gop_add_mode(3840U, 2160U, PixelBltOnly);                           /* 4 (invalid format) */

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.opts.gop_mode = GOP_MODE_AUTO;
    init_protocols(&ctx);

    const char *reason = NULL;
    ASSERT_EQ(g_fix_gop.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_gop.apply(&ctx), FIX_STATUS_OK);
    ASSERT_UINT_EQ(mock_gop_current_mode(), 2U);

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_gop_auto_fallback_to_max_valid(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    mock_gop_clear();
    mock_gop_add_mode(800U, 600U, PixelBlueGreenRedReserved8BitPerColor);   /* 0 */
    mock_gop_add_mode(1600U, 1200U, PixelBitMask);                          /* 1 (max valid) */
    mock_gop_add_mode(1024U, 768U, PixelRedGreenBlueReserved8BitPerColor);  /* 2 */
    mock_gop_add_mode(2048U, 1536U, PixelBltOnly);                          /* 3 (ignored) */

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.opts.gop_mode = GOP_MODE_AUTO;
    init_protocols(&ctx);

    ASSERT_EQ(g_fix_gop.probe(&ctx, NULL), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_gop.apply(&ctx), FIX_STATUS_OK);
    ASSERT_UINT_EQ(mock_gop_current_mode(), 1U);

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_gop_explicit_match_and_missing(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    mock_gop_clear();
    mock_gop_add_mode(800U, 600U, PixelBlueGreenRedReserved8BitPerColor);   /* 0 */
    mock_gop_add_mode(1024U, 768U, PixelBlueGreenRedReserved8BitPerColor);  /* 1 */
    mock_gop_add_mode(1920U, 1080U, PixelBlueGreenRedReserved8BitPerColor); /* 2 */

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.opts.gop_mode = GOP_MODE_EXPLICIT;
    ctx.opts.gop_width = 1024U;
    ctx.opts.gop_height = 768U;
    init_protocols(&ctx);

    ASSERT_EQ(g_fix_gop.probe(&ctx, NULL), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_gop.apply(&ctx), FIX_STATUS_OK);
    ASSERT_UINT_EQ(mock_gop_current_mode(), 1U);

    /* Missing explicit mode must fail cleanly without leaking QueryMode buffers. */
    ctx.opts.gop_width = 1440U;
    ctx.opts.gop_height = 900U;
    ASSERT_EQ(g_fix_gop.probe(&ctx, NULL), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_gop.apply(&ctx), FIX_STATUS_FAILED);
    ASSERT_UINT_EQ(mock_gop_current_mode(), 1U);

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_gop_off_and_unavailable_skip(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    init_protocols(&ctx);

    /* GOP_MODE_OFF skips. */
    ctx.opts.gop_mode = GOP_MODE_OFF;
    const char *reason = NULL;
    ASSERT_EQ(g_fix_gop.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "disabled by --gop-mode=off");

    /* Missing GOP skips. */
    ctx.opts.gop_mode = GOP_MODE_AUTO;
    ctx.gop = NULL;
    reason = NULL;
    ASSERT_EQ(g_fix_gop.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "EFI_GRAPHICS_OUTPUT_PROTOCOL unavailable");

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

/* --- PCCT tests --- */

static const uint8_t k_test_hi1620_s10_pcct[138] = {
    0x50, 0x43, 0x43, 0x54, 0x8A, 0x00, 0x00, 0x00, 0x01, 0xA6, 0x48, 0x49, 0x53, 0x49, 0x20, 0x20,
    0x48, 0x49, 0x50, 0x30, 0x38, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0x00, 0x48, 0x49, 0x53, 0x49,
    0x24, 0x11, 0x15, 0x20, 0x00, 0x00, 0x00, 0x00, 0xCB, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x02, 0x5A, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x44, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x20, 0x00, 0x01, 0x08, 0x00, 0x01, 0x02,
    0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x20,
    0x00, 0x01, 0x08, 0x00, 0x01, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static void test_pcct_hi1620_repairs_pcct_and_reserves_memory(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    ASSERT_STR_EQ(g_fix_hi1620_pcct.name, "hi1620-pcct");
    ASSERT_EQ(g_fix_hi1620_pcct.phase, PHASE_ACPI_TABLES);
    ASSERT_EQ(g_fix_hi1620_pcct.priority, 10);
    ASSERT_TRUE(g_fix_hi1620_pcct.default_enabled);

    EFI_ACPI_SDT_HEADER facp = make_dummy_table(EFI_SIGNATURE_32('F', 'A', 'C', 'P'));
    EFI_ACPI_SDT_HEADER madt = make_dummy_table(EFI_SIGNATURE_32('A', 'P', 'I', 'C'));
    mock_acpi_install_existing(&facp, sizeof(facp));
    mock_acpi_install_existing(k_test_hi1620_s10_pcct, sizeof(k_test_hi1620_s10_pcct));
    mock_acpi_install_existing(&madt, sizeof(madt));

    mock_memmap_clear();
    mock_memmap_add(EfiLoaderData, 0x44000000ULL, 16ULL, EFI_MEMORY_UC | EFI_MEMORY_RUNTIME);
    mock_gcd_clear();
    mock_gcd_add(0x44000000ULL, 0x10000ULL, EfiGcdMemoryTypeSystemMemory,
                 EFI_MEMORY_UC | EFI_MEMORY_RUNTIME, 0ULL, NULL);

    /* Opaque payload (LE32 "PCC\0" = 0x00434350 != ACPI 0x50434300) must be preserved byte-for-byte. */
    uint8_t *pcc_mem = (uint8_t *)malloc(0x10000U);
    ASSERT_NOT_NULL(pcc_mem);
    for (size_t i = 0; i < 0x10000U; i++) {
        pcc_mem[i] = (uint8_t)((i * 37U + 11U) & 0xFFU);
    }
    memcpy(pcc_mem, "PCC\0", 4U);
    uint8_t *expected_pcc = (uint8_t *)malloc(0x10000U);
    ASSERT_NOT_NULL(expected_pcc);
    memcpy(expected_pcc, pcc_mem, 0x10000U);

    fix_hi1620_pcct_set_test_phys_mem(0x44000000ULL, pcc_mem, 0x10000U);

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.midr_el1 = HI1620_MIDR_VALUE;
    ctx.has_pcct = true;
    ctx.dxe_services = mock_get_dxe_services();
    init_protocols(&ctx);

    const char *reason = NULL;
    ASSERT_EQ(g_fix_hi1620_pcct.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);

    /* PCCT remains installed and patched, and memory is now EfiRuntimeServicesData (WC|RUNTIME). */
    ASSERT_TRUE(ctx.has_pcct);
    ASSERT_TRUE(mock_acpi_has_signature(EFI_ACPI_SIG_PCCT));
    ASSERT_UINT_EQ(mock_acpi_table_count(), 3U);

    bool checked_pcct = false;
    for (size_t i = 0; i < mock_acpi_table_count(); i++) {
        size_t len = 0;
        const uint8_t *tbl = (const uint8_t *)mock_acpi_get_table(i, &len);
        ASSERT_NOT_NULL(tbl);
        uint32_t sig = 0;
        memcpy(&sig, tbl, sizeof(sig));
        if (sig == EFI_ACPI_SIG_PCCT) {
            ASSERT_UINT_EQ(len, sizeof(k_test_hi1620_s10_pcct));
            ASSERT_UINT_EQ(acpi_sum_bytes(tbl, len), 0U);
            uint64_t reserved = 1ULL;
            memcpy(&reserved, tbl + 0x28U, sizeof(reserved));
            ASSERT_UINT_EQ(reserved, 0ULL);
            ASSERT_UINT_EQ(tbl[0x4BU], EFI_ACPI_GAS_ACCESS_DWORD);
            ASSERT_UINT_EQ(tbl[0x71U], EFI_ACPI_GAS_ACCESS_DWORD);
            uint32_t latency = 0;
            memcpy(&latency, tbl + 0x64U, sizeof(latency));
            ASSERT_UINT_EQ(latency, HI1620_PCCT_MIN_CMD_LATENCY_US);
            checked_pcct = true;
        }
    }
    ASSERT_TRUE(checked_pcct);

    efi_memory_descriptor_t *map = NULL;
    uintn_t map_size = 0;
    uintn_t desc_size = 0;
    ASSERT_EQ(uefi_memmap_fetch(&map, &map_size, &desc_size), 0);
    efi_memory_descriptor_t desc;
    memset(&desc, 0, sizeof(desc));
    ASSERT_TRUE(uefi_memmap_find_addr(map, map_size, desc_size, 0x44000000ULL, &desc));
    ASSERT_UINT_EQ(desc.Type, (uint32_t)EfiRuntimeServicesData);
    ASSERT_UINT_EQ(desc.NumberOfPages, 16ULL);
    ASSERT_UINT_EQ(desc.Attribute, HI1620_PCCT_RT_WC_ATTRS);
    BS->FreePool(map);

    ASSERT_MEM_EQ(pcc_mem, expected_pcc, 0x10000U);

    /* Successful PCCT repair must also queue \_SB.CPLL (DIXY9202) into ctx.ssdt. */
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 1U);
    uint8_t *cpll_ssdt = NULL;
    size_t cpll_ssdt_len = 0U;
    ASSERT_EQ(ssdt_builder_build(&ctx.ssdt, &cpll_ssdt, &cpll_ssdt_len), AML_OK);
    ASSERT_NOT_NULL(cpll_ssdt);
    ASSERT_TRUE(cpll_ssdt_len > 36U);
    ASSERT_MEM_EQ(cpll_ssdt, "SSDT", 4U);
    ASSERT_UINT_EQ(acpi_sum_bytes(cpll_ssdt, cpll_ssdt_len), 0U);
    bool found_cpll = false;
    bool found_hid = false;
    for (size_t i = 36U; i + 4U <= cpll_ssdt_len; i++) {
        if (memcmp(cpll_ssdt + i, "CPLL", 4U) == 0) {
            found_cpll = true;
        }
        if (i + 8U <= cpll_ssdt_len &&
            memcmp(cpll_ssdt + i, DIXY_HID_HI1620_CPU_PLL, 8U) == 0) {
            found_hid = true;
        }
    }
    ASSERT_TRUE(found_cpll);
    ASSERT_TRUE(found_hid);
    free(cpll_ssdt);
    ssdt_builder_free(&ctx.ssdt);

    fix_hi1620_pcct_set_test_phys_mem(0ULL, NULL, 0U);
    free(expected_pcc);
    free(pcc_mem);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_pcct_hi1620_fallback_uninstalls_malformed_or_duplicate_pcct(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    EFI_ACPI_SDT_HEADER facp = make_dummy_table(EFI_SIGNATURE_32('F', 'A', 'C', 'P'));
    EFI_ACPI_SDT_HEADER pcct1 = make_dummy_table(EFI_ACPI_SIG_PCCT);
    EFI_ACPI_SDT_HEADER madt = make_dummy_table(EFI_SIGNATURE_32('A', 'P', 'I', 'C'));
    EFI_ACPI_SDT_HEADER pcct2 = make_dummy_table(EFI_ACPI_SIG_PCCT);
    EFI_ACPI_SDT_HEADER gtdt = make_dummy_table(EFI_SIGNATURE_32('G', 'T', 'D', 'T'));

    mock_acpi_install_existing(&facp, sizeof(facp));
    mock_acpi_install_existing(&pcct1, sizeof(pcct1));
    mock_acpi_install_existing(&madt, sizeof(madt));
    mock_acpi_install_existing(&pcct2, sizeof(pcct2));
    mock_acpi_install_existing(&gtdt, sizeof(gtdt));

    ASSERT_TRUE(mock_acpi_has_signature(EFI_ACPI_SIG_PCCT));
    ASSERT_UINT_EQ(mock_acpi_table_count(), 5U);

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.midr_el1 = HI1620_MIDR_VALUE;
    ctx.has_pcct = true;
    ctx.dxe_services = mock_get_dxe_services();
    init_protocols(&ctx);

    const char *reason = NULL;
    ASSERT_EQ(g_fix_hi1620_pcct.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_hi1620_pcct.apply(&ctx), FIX_STATUS_OK);

    ASSERT_FALSE(mock_acpi_has_signature(EFI_ACPI_SIG_PCCT));
    ASSERT_FALSE(ctx.has_pcct);
    ASSERT_UINT_EQ(ssdt_builder_count(&ctx.ssdt), 0U);
    ASSERT_UINT_EQ(mock_acpi_table_count(), 3U);
    ASSERT_TRUE(mock_acpi_has_signature(EFI_SIGNATURE_32('F', 'A', 'C', 'P')));
    ASSERT_TRUE(mock_acpi_has_signature(EFI_SIGNATURE_32('A', 'P', 'I', 'C')));
    ASSERT_TRUE(mock_acpi_has_signature(EFI_SIGNATURE_32('G', 'T', 'D', 'T')));

    ssdt_builder_free(&ctx.ssdt);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_pcct_skip_conditions(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    init_protocols(&ctx);

    /* Non-Hi1620 skips. */
    ctx.midr_el1 = 0x410fd080ULL;
    ctx.has_pcct = true;
    const char *reason = NULL;
    ASSERT_EQ(g_fix_hi1620_pcct.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "not Hi1620");

    /* PCCT absent skips. */
    ctx.midr_el1 = HI1620_MIDR_VALUE;
    ctx.has_pcct = false;
    reason = NULL;
    ASSERT_EQ(g_fix_hi1620_pcct.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "PCCT not present");

    /* Missing ACPI protocols skips. */
    ctx.has_pcct = true;
    ctx.acpi_sdt = NULL;
    reason = NULL;
    ASSERT_EQ(g_fix_hi1620_pcct.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "ACPI protocols unavailable");

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

/* --- Serial tables (DBG2 + SPCR) tests --- */

static void test_serial_tables_hi1620_installs_dbg2_and_spcr(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    ASSERT_STR_EQ(g_fix_hi1620_serial.name, "hi1620-serial");
    ASSERT_EQ(g_fix_hi1620_serial.phase, PHASE_ACPI_TABLES);
    ASSERT_EQ(g_fix_hi1620_serial.priority, 20);
    ASSERT_TRUE(g_fix_hi1620_serial.default_enabled);

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.midr_el1 = HI1620_MIDR_VALUE;
    ctx.is_w510 = false;
    ctx.has_dbg2 = false;
    ctx.has_spcr = false;
    init_protocols(&ctx);

    const char *reason = NULL;
    ASSERT_EQ(g_fix_hi1620_serial.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_hi1620_serial.apply(&ctx), FIX_STATUS_OK);

    ASSERT_TRUE(ctx.has_dbg2);
    ASSERT_TRUE(ctx.has_spcr);
    ASSERT_TRUE(mock_acpi_has_signature(EFI_ACPI_SIG_DBG2));
    ASSERT_TRUE(mock_acpi_has_signature(EFI_ACPI_SIG_SPCR));
    ASSERT_UINT_EQ(mock_acpi_table_count(), 2U);

    /* Inspect installed DBG2 and SPCR contents. */
    bool checked_dbg2 = false;
    bool checked_spcr = false;
    for (size_t i = 0; i < mock_acpi_table_count(); i++) {
        size_t len = 0;
        const void *tbl = mock_acpi_get_table(i, &len);
        ASSERT_NOT_NULL(tbl);
        ASSERT_TRUE(len >= sizeof(EFI_ACPI_SDT_HEADER));
        ASSERT_UINT_EQ(acpi_sum_bytes(tbl, len), 0U);

        uint32_t sig = 0;
        memcpy(&sig, tbl, sizeof(sig));
        if (sig == EFI_ACPI_SIG_DBG2) {
            ASSERT_UINT_EQ(len, sizeof(EFI_ACPI_DEBUG_PORT_2_TABLE));
            EFI_ACPI_DEBUG_PORT_2_TABLE dbg2;
            memcpy(&dbg2, tbl, sizeof(dbg2));
            ASSERT_UINT_EQ(dbg2.Desc.Header.Length, sizeof(EFI_ACPI_DEBUG_PORT_2_TABLE));
            ASSERT_UINT_EQ(dbg2.Desc.NumberDbgDeviceInfo, 1U);
            ASSERT_UINT_EQ(dbg2.Ddi[0].DdiHeader.PortType, EFI_ACPI_DBG2_PORT_TYPE_SERIAL);
            ASSERT_UINT_EQ(dbg2.Ddi[0].DdiHeader.PortSubtype,
                           EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_ARM_PL011_UART);
            ASSERT_UINT_EQ(dbg2.Ddi[0].Address[0].AddressSpaceId, EFI_ACPI_GAS_SYSTEM_MEMORY);
            ASSERT_UINT_EQ(dbg2.Ddi[0].Address[0].RegisterBitWidth, 32U);
            ASSERT_UINT_EQ(dbg2.Ddi[0].Address[0].AccessSize, EFI_ACPI_GAS_ACCESS_DWORD);
            ASSERT_UINT_EQ(dbg2.Ddi[0].Address[0].Address, 0x94080000ULL);
            ASSERT_UINT_EQ(dbg2.Ddi[0].AddressSize[0], 0x1000U);
            ASSERT_STR_EQ(dbg2.Ddi[0].NamespaceString, "\\_SB.COM0");
            checked_dbg2 = true;
        } else if (sig == EFI_ACPI_SIG_SPCR) {
            ASSERT_UINT_EQ(len, sizeof(EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE));
            EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE spcr;
            memcpy(&spcr, tbl, sizeof(spcr));
            ASSERT_UINT_EQ(spcr.Header.Length, sizeof(EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE));
            ASSERT_UINT_EQ(spcr.Header.Revision, EFI_ACPI_SPCR_TABLE_REVISION);
            ASSERT_UINT_EQ(spcr.InterfaceType, EFI_ACPI_SPCR_INTERFACE_TYPE_ARM_PL011_UART);
            ASSERT_UINT_EQ(spcr.BaseAddress.AddressSpaceId, EFI_ACPI_GAS_SYSTEM_MEMORY);
            ASSERT_UINT_EQ(spcr.BaseAddress.RegisterBitWidth, 32U);
            ASSERT_UINT_EQ(spcr.BaseAddress.AccessSize, EFI_ACPI_GAS_ACCESS_DWORD);
            ASSERT_UINT_EQ(spcr.BaseAddress.Address, 0x94080000ULL);
            ASSERT_UINT_EQ(spcr.InterruptType, EFI_ACPI_SPCR_INTERRUPT_TYPE_GIC);
            ASSERT_UINT_EQ(spcr.GlobalSystemInterrupt, 141U);
            ASSERT_UINT_EQ(spcr.BaudRate, EFI_ACPI_SPCR_BAUD_RATE_115200);
            ASSERT_UINT_EQ(spcr.Parity, EFI_ACPI_SPCR_PARITY_NONE);
            ASSERT_UINT_EQ(spcr.StopBits, EFI_ACPI_SPCR_STOP_BITS_1);
            ASSERT_UINT_EQ(spcr.FlowControl, EFI_ACPI_SPCR_FLOW_CONTROL_NONE);
            ASSERT_UINT_EQ(spcr.TerminalType, EFI_ACPI_SPCR_TERMINAL_TYPE_ANSI);
            checked_spcr = true;
        }
    }
    ASSERT_TRUE(checked_dbg2);
    ASSERT_TRUE(checked_spcr);

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_serial_tables_partial_install(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.midr_el1 = HI1620_MIDR_VALUE;
    ctx.has_dbg2 = true;
    ctx.has_spcr = false;
    init_protocols(&ctx);

    ASSERT_EQ(g_fix_hi1620_serial.probe(&ctx, NULL), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_hi1620_serial.apply(&ctx), FIX_STATUS_OK);
    ASSERT_UINT_EQ(mock_acpi_table_count(), 1U);
    ASSERT_FALSE(mock_acpi_has_signature(EFI_ACPI_SIG_DBG2));
    ASSERT_TRUE(mock_acpi_has_signature(EFI_ACPI_SIG_SPCR));

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_serial_tables_skip_conditions(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    boot_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    init_protocols(&ctx);

    /* Non-Hi1620 skips. */
    ctx.midr_el1 = 0x410fd0c0ULL;
    const char *reason = NULL;
    ASSERT_EQ(g_fix_hi1620_serial.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "not Hi1620");

    /* W510 quirk skips. */
    ctx.midr_el1 = HI1620_MIDR_VALUE;
    ctx.is_w510 = true;
    reason = NULL;
    ASSERT_EQ(g_fix_hi1620_serial.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "disabled on W510");

    /* Already-present skips. */
    ctx.is_w510 = false;
    ctx.has_dbg2 = true;
    ctx.has_spcr = true;
    reason = NULL;
    ASSERT_EQ(g_fix_hi1620_serial.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "DBG2 and SPCR already present");

    /* Missing ACPI Table Protocol skips. */
    ctx.has_dbg2 = false;
    ctx.has_spcr = false;
    ctx.acpi_table = NULL;
    reason = NULL;
    ASSERT_EQ(g_fix_hi1620_serial.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "ACPI Table Protocol unavailable");

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

int main(int argc, char **argv) {
    static const test_case_t cases[] = {
        TEST_CASE(test_gop_auto_prefers_1080p_over_non_preferred),
        TEST_CASE(test_gop_auto_fallback_to_max_valid),
        TEST_CASE(test_gop_explicit_match_and_missing),
        TEST_CASE(test_gop_off_and_unavailable_skip),
        TEST_CASE(test_pcct_hi1620_repairs_pcct_and_reserves_memory),
        TEST_CASE(test_pcct_hi1620_fallback_uninstalls_malformed_or_duplicate_pcct),
        TEST_CASE(test_pcct_skip_conditions),
        TEST_CASE(test_serial_tables_hi1620_installs_dbg2_and_spcr),
        TEST_CASE(test_serial_tables_partial_install),
        TEST_CASE(test_serial_tables_skip_conditions),
    };
    return test_run_suite("test_acpi_fixes", cases, sizeof(cases) / sizeof(cases[0]), argc, argv);
}
