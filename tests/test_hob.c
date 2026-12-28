#include "test_framework.h"
#include "mock_uefi.h"

#include "uefi/uefi_helpers.h"
#include "uefi/uefi_hob.h"
#include "hi1620/hob_ddrc.h"
#include "common/log.h"

#include <stdint.h>
#include <string.h>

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

static void hb_append_end(hob_builder_t *hb) {
    EFI_HOB_GENERIC_HEADER end;
    memset(&end, 0, sizeof(end));
    end.HobType = EFI_HOB_TYPE_END_OF_HOB_LIST;
    end.HobLength = (uint16_t)sizeof(end);
    hb_append_raw(hb, &end, sizeof(end));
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

static void hb_append_guid(
    hob_builder_t *hb,
    const efi_guid_t *guid,
    const void *payload,
    size_t payload_len
) {
    size_t total = sizeof(EFI_HOB_GUID_TYPE) + payload_len;
    ASSERT_TRUE(total <= UINT16_MAX);
    EFI_HOB_GUID_TYPE gh;
    memset(&gh, 0, sizeof(gh));
    gh.Header.HobType = EFI_HOB_TYPE_GUID_EXTENSION;
    gh.Header.HobLength = (uint16_t)total;
    gh.Name = *guid;
    hb_append_raw(hb, &gh, sizeof(gh));
    if (payload_len > 0) {
        hb_append_raw(hb, payload, payload_len);
    }
}

static void test_hob_find_list(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    ASSERT_NULL(uefi_hob_find_list());

    uint8_t dummy_hob[32];
    memset(dummy_hob, 0, sizeof(dummy_hob));
    static const efi_guid_t hob_guid = EFI_HOB_LIST_GUID;
    mock_add_config_table(&hob_guid, dummy_hob);

    ASSERT_TRUE(uefi_hob_find_list() == dummy_hob);
    ASSERT_TRUE(uefi_find_config_table(&hob_guid) == dummy_hob);
    ASSERT_NULL(uefi_find_config_table(NULL));

    mock_remove_config_table(&hob_guid);
    ASSERT_NULL(uefi_hob_find_list());

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_hob_confirms_system_memory_match_and_partial(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    uint8_t buf[512];
    hob_builder_t hb;
    hb_init(&hb, buf, sizeof(buf));

    /* Non-system-memory resource should be ignored. */
    hb_append_resource(&hb, 1U, 0x00000000ULL, 0x40000000ULL);
    /* System memory covering 0x0 .. 0x3fc00000 (like D920L11). */
    hb_append_resource(&hb, EFI_RESOURCE_SYSTEM_MEMORY, 0x00000000ULL, 0x3fc00000ULL);
    /* Separate exact system memory range [0x100000000, 0x200000000). */
    hb_append_resource(&hb, EFI_RESOURCE_SYSTEM_MEMORY, 0x100000000ULL, 0x100000000ULL);
    hb_append_end(&hb);

    /* Exact match */
    ASSERT_TRUE(uefi_hob_confirms_system_memory(buf, 0x100000000ULL, 0x200000000ULL));
    /* Enclosing match */
    ASSERT_TRUE(uefi_hob_confirms_system_memory(buf, 0x37c20000ULL, 0x3bc00000ULL));
    /* Partial non-cover (extends past end) */
    ASSERT_FALSE(uefi_hob_confirms_system_memory(buf, 0x37c20000ULL, 0x40000000ULL));
    /* Partial non-cover (starts before start) */
    ASSERT_FALSE(uefi_hob_confirms_system_memory(buf, 0x0f0000000ULL, 0x150000000ULL));
    /* Completely uncovered */
    ASSERT_FALSE(uefi_hob_confirms_system_memory(buf, 0x50000000ULL, 0x60000000ULL));
    /* Invalid arguments */
    ASSERT_FALSE(uefi_hob_confirms_system_memory(NULL, 0x1000ULL, 0x2000ULL));
    ASSERT_FALSE(uefi_hob_confirms_system_memory(buf, 0x2000ULL, 0x2000ULL));
    ASSERT_FALSE(uefi_hob_confirms_system_memory(buf, 0x3000ULL, 0x2000ULL));

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_hob_confirms_system_memory_overflow_and_zero_length(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    /* Overflowing ResourceLength (PhysicalStart + ResourceLength wraps around 2^64). */
    uint8_t buf[256];
    hob_builder_t hb;
    hb_init(&hb, buf, sizeof(buf));
    hb_append_resource(&hb, EFI_RESOURCE_SYSTEM_MEMORY, 0xffffffffffff0000ULL, 0x20000ULL);
    hb_append_end(&hb);
    ASSERT_FALSE(uefi_hob_confirms_system_memory(buf, 0xffffffffffff0000ULL, 0xffffffffffff8000ULL));
    ASSERT_FALSE(uefi_hob_confirms_system_memory(buf, 0x0ULL, 0x1000ULL));

    /* Zero-length HOB must terminate cleanly without infinite loop. */
    hb_init(&hb, buf, sizeof(buf));
    EFI_HOB_GENERIC_HEADER bad;
    memset(&bad, 0, sizeof(bad));
    bad.HobType = EFI_HOB_TYPE_HANDOFF;
    bad.HobLength = 0;
    hb_append_raw(&hb, &bad, sizeof(bad));
    /* Even if a valid resource follows, walk must stop at the corrupt zero-length HOB. */
    hb_append_resource(&hb, EFI_RESOURCE_SYSTEM_MEMORY, 0x10000000ULL, 0x10000000ULL);
    hb_append_end(&hb);
    ASSERT_FALSE(uefi_hob_confirms_system_memory(buf, 0x10000000ULL, 0x10001000ULL));

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_hob_get_online_ddrcs_valid(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    GBL_INTERFACE gbl;
    memset(&gbl, 0, sizeof(gbl));
    /* Socket 0: channel 0 (DIMM 0), channel 3 (DIMM 1) */
    gbl.Channel[0][0].Dimm[0].Enabled = 1;
    gbl.Channel[0][3].Dimm[1].Enabled = 1;
    /* Socket 1: channel 2 (DIMM 0), channel 7 (DIMM 0 and 1) */
    gbl.Channel[1][2].Dimm[0].Enabled = 1;
    gbl.Channel[1][7].Dimm[0].Enabled = 1;
    gbl.Channel[1][7].Dimm[1].Enabled = 1;

    static const efi_guid_t other_guid = {
        0x11111111, 0x2222, 0x3333, { 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb }
    };
    static const efi_guid_t memmap_guid = EFI_MEMORY_MAP_GUID;

    uint8_t buf[4096];
    hob_builder_t hb;
    hb_init(&hb, buf, sizeof(buf));
    hb_append_resource(&hb, EFI_RESOURCE_SYSTEM_MEMORY, 0x0, 0x40000000ULL);
    uint8_t dummy_payload[16] = { 0xAB };
    hb_append_guid(&hb, &other_guid, dummy_payload, sizeof(dummy_payload));
    hb_append_guid(&hb, &memmap_guid, &gbl, sizeof(gbl));
    hb_append_end(&hb);

    uintptr_t bases[MAX_SOCKET * MAX_CHANNEL];
    /* Pre-fill with sentinel to ensure hob_get_online_ddrcs zeroes unused slots. */
    for (size_t i = 0; i < MAX_SOCKET * MAX_CHANNEL; i++) {
        bases[i] = (uintptr_t)0xdeadbeefULL;
    }

    ASSERT_EQ(hob_get_online_ddrcs(buf, bases, MAX_SOCKET * MAX_CHANNEL), 0);

    for (int s = 0; s < MAX_SOCKET; s++) {
        for (int ch = 0; ch < MAX_CHANNEL; ch++) {
            uintptr_t expected = 0;
            if (s == 0 && ch == 0) {
                expected = (uintptr_t)0x94d20000ULL;
            } else if (s == 0 && ch == 3) {
                expected = (uintptr_t)0x94d50000ULL;
            } else if (s == 1 && ch == 2) {
                expected = (uintptr_t)0x9cd40000ULL;
            } else if (s == 1 && ch == 7) {
                expected = (uintptr_t)0x9cd90000ULL;
            }
            ASSERT_UINT_EQ(bases[s * MAX_CHANNEL + ch], expected);
        }
    }

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_hob_get_online_ddrcs_errors_and_truncated(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    uintptr_t bases[MAX_SOCKET * MAX_CHANNEL];
    static const efi_guid_t memmap_guid = EFI_MEMORY_MAP_GUID;
    static const efi_guid_t other_guid = {
        0xaaaaaaaa, 0xbbbb, 0xcccc, { 1, 2, 3, 4, 5, 6, 7, 8 }
    };

    /* NULL and undersized output arguments */
    ASSERT_NE(hob_get_online_ddrcs(NULL, bases, MAX_SOCKET * MAX_CHANNEL), 0);
    ASSERT_NE(hob_get_online_ddrcs(bases, NULL, MAX_SOCKET * MAX_CHANNEL), 0);
    ASSERT_NE(hob_get_online_ddrcs(bases, bases, MAX_SOCKET * MAX_CHANNEL - 1), 0);

    /* Truncated memory map GUID HOB must be rejected safely without OOB read. */
    uint8_t buf[256];
    hob_builder_t hb;
    hb_init(&hb, buf, sizeof(buf));
    uint8_t short_payload[32];
    memset(short_payload, 1, sizeof(short_payload));
    hb_append_guid(&hb, &memmap_guid, short_payload, sizeof(short_payload));
    hb_append_end(&hb);
    ASSERT_NE(hob_get_online_ddrcs(buf, bases, MAX_SOCKET * MAX_CHANNEL), 0);

    /* Missing memory map GUID HOB returns non-zero. */
    hb_init(&hb, buf, sizeof(buf));
    hb_append_guid(&hb, &other_guid, short_payload, sizeof(short_payload));
    hb_append_end(&hb);
    ASSERT_NE(hob_get_online_ddrcs(buf, bases, MAX_SOCKET * MAX_CHANNEL), 0);

    /* Zero-length HOB terminates without infinite loop and returns non-zero. */
    hb_init(&hb, buf, sizeof(buf));
    EFI_HOB_GENERIC_HEADER bad;
    memset(&bad, 0, sizeof(bad));
    bad.HobType = EFI_HOB_TYPE_GUID_EXTENSION;
    bad.HobLength = 0;
    hb_append_raw(&hb, &bad, sizeof(bad));
    ASSERT_NE(hob_get_online_ddrcs(buf, bases, MAX_SOCKET * MAX_CHANNEL), 0);

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

int main(int argc, char **argv) {
    static const test_case_t cases[] = {
        TEST_CASE(test_hob_find_list),
        TEST_CASE(test_hob_confirms_system_memory_match_and_partial),
        TEST_CASE(test_hob_confirms_system_memory_overflow_and_zero_length),
        TEST_CASE(test_hob_get_online_ddrcs_valid),
        TEST_CASE(test_hob_get_online_ddrcs_errors_and_truncated),
    };
    return test_run_suite("test_hob", cases, sizeof(cases) / sizeof(cases[0]), argc, argv);
}
