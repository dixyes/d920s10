#include "test_framework.h"
#include "mock_uefi.h"

#include "core/context.h"
#include "core/fix.h"
#include "common/log.h"
#include "uefi/uefi_dxe.h"
#include "uefi/uefi_helpers.h"
#include "uefi/uefi_hob.h"

#include <stdint.h>
#include <string.h>

extern uint64_t fix_memmap_probe_addr(void);
extern void fix_memmap_set_test_stack_addr(uint64_t addr);

typedef struct {
    uint8_t *buf;
    size_t   cap;
    size_t   pos;
} hob_builder_t;

static void hb_init(hob_builder_t *hb, uint8_t *buf, size_t cap) {
    hb->buf = buf;
    hb->cap = cap;
    hb->pos = 0;
    memset(buf, 0, cap);
}

static void hb_append_raw(hob_builder_t *hb, const void *data, size_t len) {
    ASSERT_TRUE(hb->pos + len <= hb->cap);
    memcpy(hb->buf + hb->pos, data, len);
    hb->pos += len;
}

static void hb_append_resource(
    hob_builder_t *hb,
    uint32_t resource_type,
    uint64_t phys_start,
    uint64_t length
) {
    EFI_HOB_RESOURCE_DESCRIPTOR rd;
    memset(&rd, 0, sizeof(rd));
    rd.Header.HobType = EFI_HOB_TYPE_RESOURCE_DESCRIPTOR;
    rd.Header.HobLength = (uint16_t)sizeof(rd);
    rd.ResourceType = resource_type;
    rd.PhysicalStart = phys_start;
    rd.ResourceLength = length;
    hb_append_raw(hb, &rd, sizeof(rd));
}

static void hb_append_end(hob_builder_t *hb) {
    EFI_HOB_GENERIC_HEADER end;
    memset(&end, 0, sizeof(end));
    end.HobType = EFI_HOB_TYPE_END_OF_HOB_LIST;
    end.HobLength = (uint16_t)sizeof(end);
    hb_append_raw(hb, &end, sizeof(end));
}

static void init_ctx(boot_context_t *ctx, const void *hob_list) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->dxe_services = mock_get_dxe_services();
    ctx->hob_list = hob_list;
}

/* D920L11-like layout: hole [0x37c20000, 0x3bc00000) with stack at 0x39000100. */
static void setup_d920l11_memmap(void) {
    mock_memmap_clear();
    mock_memmap_add(EfiConventionalMemory, 0x30000000ULL,
                    (0x37c20000ULL - 0x30000000ULL) >> EFI_PAGE_SHIFT, EFI_MEMORY_WB);
    mock_memmap_add(EfiBootServicesData, 0x3bc00000ULL,
                    (0x3fc00000ULL - 0x3bc00000ULL) >> EFI_PAGE_SHIFT, EFI_MEMORY_WB);
}

static void test_memmap_metadata(void) {
    ASSERT_STR_EQ(g_fix_memmap.name, "memmap");
    ASSERT_EQ(g_fix_memmap.phase, PHASE_MEMORY);
    ASSERT_EQ(g_fix_memmap.priority, 10);
    ASSERT_TRUE(g_fix_memmap.default_enabled);
    ASSERT_NOT_NULL(g_fix_memmap.probe);
    ASSERT_NOT_NULL(g_fix_memmap.apply);
}

static void test_memmap_single_gcd_segment_repair(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    uint8_t hob_buf[256];
    hob_builder_t hb;
    hb_init(&hb, hob_buf, sizeof(hob_buf));
    hb_append_resource(&hb, EFI_RESOURCE_SYSTEM_MEMORY, 0x00000000ULL, 0x3fc00000ULL);
    hb_append_end(&hb);

    setup_d920l11_memmap();
    mock_gcd_clear();
    mock_gcd_add(0x37c20000ULL, 0x3bc00000ULL - 0x37c20000ULL,
                 EfiGcdMemoryTypeNonExistent, 0ULL, 0ULL, NULL);

    const uint64_t fake_sp = 0x39000100ULL;
    fix_memmap_set_test_stack_addr(fake_sp);
    ASSERT_UINT_EQ(fix_memmap_probe_addr(), fake_sp);

    boot_context_t ctx;
    init_ctx(&ctx, hob_buf);

    const char *reason = NULL;
    ASSERT_EQ(g_fix_memmap.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_memmap.apply(&ctx), FIX_STATUS_OK);

    /* Verify stack is now covered as EfiBootServicesData in GetMemoryMap(). */
    efi_memory_descriptor_t *map = NULL;
    uintn_t map_size = 0;
    uintn_t desc_size = 0;
    ASSERT_EQ(uefi_memmap_fetch(&map, &map_size, &desc_size), 0);

    efi_memory_descriptor_t desc;
    memset(&desc, 0, sizeof(desc));
    ASSERT_TRUE(uefi_memmap_find_addr(map, map_size, desc_size, fake_sp, &desc));
    ASSERT_UINT_EQ(desc.Type, (uint32_t)EfiBootServicesData);
    ASSERT_UINT_EQ(desc.PhysicalStart, 0x37c20000ULL);
    ASSERT_UINT_EQ(desc.NumberOfPages, (0x3bc00000ULL - 0x37c20000ULL) >> EFI_PAGE_SHIFT);
    BS->FreePool(map);

    /* Second probe should now skip because stack is already covered. */
    reason = NULL;
    ASSERT_EQ(g_fix_memmap.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "stack already covered");

    fix_memmap_set_test_stack_addr(0ULL);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_memmap_split_multi_gcd_with_image_handle(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    uint8_t hob_buf[256];
    hob_builder_t hb;
    hb_init(&hb, hob_buf, sizeof(hob_buf));
    hb_append_resource(&hb, EFI_RESOURCE_SYSTEM_MEMORY, 0x00000000ULL, 0x3fc00000ULL);
    hb_append_end(&hb);

    setup_d920l11_memmap();
    mock_gcd_clear();

    /* Split [0x37c20000, 0x3bc00000) into 3 GCD descriptors, two with non-NULL ImageHandle. */
    int dummy_img1 = 0;
    int dummy_img2 = 0;
    mock_gcd_add(0x37c20000ULL, 0x01000000ULL,
                 EfiGcdMemoryTypeNonExistent, 0ULL, 0ULL, (efi_handle_t)&dummy_img1);
    mock_gcd_add(0x38c20000ULL, 0x01000000ULL,
                 EfiGcdMemoryTypeNonExistent, 0ULL, 0ULL, NULL);
    mock_gcd_add(0x39c20000ULL, 0x3bc00000ULL - 0x39c20000ULL,
                 EfiGcdMemoryTypeNonExistent, 0ULL, 0ULL, (efi_handle_t)&dummy_img2);

    const uint64_t fake_sp = 0x3a000080ULL;
    fix_memmap_set_test_stack_addr(fake_sp);

    boot_context_t ctx;
    init_ctx(&ctx, hob_buf);

    const char *reason = NULL;
    ASSERT_EQ(g_fix_memmap.probe(&ctx, &reason), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_memmap.apply(&ctx), FIX_STATUS_OK);

    /* Verify all 3 segments are now SystemMemory in GCD with ImageHandle cleared. */
    EFI_DXE_SERVICES *gDS = mock_get_dxe_services();
    const uint64_t check_addrs[3] = { 0x37c20000ULL, 0x38c20000ULL, 0x39c20000ULL };
    for (size_t i = 0; i < 3; i++) {
        EFI_GCD_MEMORY_SPACE_DESCRIPTOR gcd;
        memset(&gcd, 0, sizeof(gcd));
        ASSERT_UINT_EQ(gDS->GetMemorySpaceDescriptor(check_addrs[i], &gcd), EFI_SUCCESS);
        ASSERT_EQ(gcd.GcdMemoryType, EfiGcdMemoryTypeSystemMemory);
        ASSERT_NULL(gcd.ImageHandle);
    }

    /* Verify all 3 sub-ranges are in GetMemoryMap() as EfiBootServicesData. */
    efi_memory_descriptor_t *map = NULL;
    uintn_t map_size = 0;
    uintn_t desc_size = 0;
    ASSERT_EQ(uefi_memmap_fetch(&map, &map_size, &desc_size), 0);
    for (size_t i = 0; i < 3; i++) {
        efi_memory_descriptor_t desc;
        memset(&desc, 0, sizeof(desc));
        ASSERT_TRUE(uefi_memmap_find_addr(map, map_size, desc_size, check_addrs[i], &desc));
        ASSERT_UINT_EQ(desc.Type, (uint32_t)EfiBootServicesData);
    }
    BS->FreePool(map);

    fix_memmap_set_test_stack_addr(0ULL);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_memmap_hob_refusal(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    setup_d920l11_memmap();
    mock_gcd_clear();
    mock_gcd_add(0x37c20000ULL, 0x3bc00000ULL - 0x37c20000ULL,
                 EfiGcdMemoryTypeNonExistent, 0ULL, 0ULL, NULL);

    const uint64_t fake_sp = 0x39000100ULL;
    fix_memmap_set_test_stack_addr(fake_sp);

    /* Case 1: NULL HOB list. */
    boot_context_t ctx;
    init_ctx(&ctx, NULL);
    const char *reason = NULL;
    ASSERT_EQ(g_fix_memmap.probe(&ctx, &reason), FIX_PROBE_ERROR);
    ASSERT_NOT_NULL(reason);
    ASSERT_EQ(g_fix_memmap.apply(&ctx), FIX_STATUS_FAILED);

    /* Case 2: HOB only declares MMIO (ResourceType != EFI_RESOURCE_SYSTEM_MEMORY). */
    uint8_t hob_buf[256];
    hob_builder_t hb;
    hb_init(&hb, hob_buf, sizeof(hob_buf));
    hb_append_resource(&hb, 1U, 0x00000000ULL, 0x3fc00000ULL);
    hb_append_end(&hb);

    init_ctx(&ctx, hob_buf);
    reason = NULL;
    ASSERT_EQ(g_fix_memmap.probe(&ctx, &reason), FIX_PROBE_ERROR);
    ASSERT_EQ(g_fix_memmap.apply(&ctx), FIX_STATUS_FAILED);

    /* Case 3: System memory HOB does not cover the full gap. */
    hb_init(&hb, hob_buf, sizeof(hob_buf));
    hb_append_resource(&hb, EFI_RESOURCE_SYSTEM_MEMORY, 0x00000000ULL, 0x39000000ULL);
    hb_append_end(&hb);

    init_ctx(&ctx, hob_buf);
    reason = NULL;
    ASSERT_EQ(g_fix_memmap.probe(&ctx, &reason), FIX_PROBE_ERROR);
    ASSERT_EQ(g_fix_memmap.apply(&ctx), FIX_STATUS_FAILED);

    fix_memmap_set_test_stack_addr(0ULL);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_memmap_already_covered_skip(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    mock_memmap_clear();
    mock_memmap_add(EfiBootServicesData, 0x30000000ULL, 0x10000ULL, EFI_MEMORY_WB);

    const uint64_t fake_sp = 0x35000200ULL;
    fix_memmap_set_test_stack_addr(fake_sp);

    boot_context_t ctx;
    init_ctx(&ctx, NULL);

    const char *reason = NULL;
    ASSERT_EQ(g_fix_memmap.probe(&ctx, &reason), FIX_PROBE_SKIP);
    ASSERT_STR_EQ(reason, "stack already covered");
    ASSERT_EQ(g_fix_memmap.apply(&ctx), FIX_STATUS_SKIPPED);

    fix_memmap_set_test_stack_addr(0ULL);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_memmap_add_memory_space_failure(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    uint8_t hob_buf[256];
    hob_builder_t hb;
    hb_init(&hb, hob_buf, sizeof(hob_buf));
    hb_append_resource(&hb, EFI_RESOURCE_SYSTEM_MEMORY, 0x00000000ULL, 0x3fc00000ULL);
    hb_append_end(&hb);

    setup_d920l11_memmap();
    mock_gcd_clear();
    mock_gcd_add(0x37c20000ULL, 0x3bc00000ULL - 0x37c20000ULL,
                 EfiGcdMemoryTypeNonExistent, 0ULL, 0ULL, NULL);
    mock_gcd_set_fail_add(true);

    fix_memmap_set_test_stack_addr(0x39000100ULL);

    boot_context_t ctx;
    init_ctx(&ctx, hob_buf);

    ASSERT_EQ(g_fix_memmap.probe(&ctx, NULL), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_memmap.apply(&ctx), FIX_STATUS_FAILED);

    fix_memmap_set_test_stack_addr(0ULL);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_memmap_allocate_pages_failure(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    uint8_t hob_buf[256];
    hob_builder_t hb;
    hb_init(&hb, hob_buf, sizeof(hob_buf));
    hb_append_resource(&hb, EFI_RESOURCE_SYSTEM_MEMORY, 0x00000000ULL, 0x3fc00000ULL);
    hb_append_end(&hb);

    setup_d920l11_memmap();
    mock_gcd_clear();
    mock_gcd_add(0x37c20000ULL, 0x3bc00000ULL - 0x37c20000ULL,
                 EfiGcdMemoryTypeNonExistent, 0ULL, 0ULL, NULL);
    mock_memmap_set_fail_alloc(true);

    fix_memmap_set_test_stack_addr(0x39000100ULL);

    boot_context_t ctx;
    init_ctx(&ctx, hob_buf);

    ASSERT_EQ(g_fix_memmap.probe(&ctx, NULL), FIX_PROBE_APPLY);
    ASSERT_EQ(g_fix_memmap.apply(&ctx), FIX_STATUS_FAILED);

    fix_memmap_set_test_stack_addr(0ULL);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_memmap_bad_dxe_services(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    uint8_t hob_buf[256];
    hob_builder_t hb;
    hb_init(&hb, hob_buf, sizeof(hob_buf));
    hb_append_resource(&hb, EFI_RESOURCE_SYSTEM_MEMORY, 0x00000000ULL, 0x3fc00000ULL);
    hb_append_end(&hb);

    setup_d920l11_memmap();
    fix_memmap_set_test_stack_addr(0x39000100ULL);

    boot_context_t ctx;
    init_ctx(&ctx, hob_buf);
    ctx.dxe_services = NULL;

    ASSERT_EQ(g_fix_memmap.probe(&ctx, NULL), FIX_PROBE_ERROR);

    EFI_DXE_SERVICES bad_dxe;
    memset(&bad_dxe, 0, sizeof(bad_dxe));
    bad_dxe.Hdr.Signature = 0xDEADBEEFULL;
    ctx.dxe_services = &bad_dxe;
    ASSERT_EQ(g_fix_memmap.probe(&ctx, NULL), FIX_PROBE_ERROR);

    fix_memmap_set_test_stack_addr(0ULL);
    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

int main(int argc, char **argv) {
    static const test_case_t cases[] = {
        TEST_CASE(test_memmap_metadata),
        TEST_CASE(test_memmap_single_gcd_segment_repair),
        TEST_CASE(test_memmap_split_multi_gcd_with_image_handle),
        TEST_CASE(test_memmap_hob_refusal),
        TEST_CASE(test_memmap_already_covered_skip),
        TEST_CASE(test_memmap_add_memory_space_failure),
        TEST_CASE(test_memmap_allocate_pages_failure),
        TEST_CASE(test_memmap_bad_dxe_services),
    };
    return test_run_suite("test_memmap", cases, sizeof(cases) / sizeof(cases[0]), argc, argv);
}
