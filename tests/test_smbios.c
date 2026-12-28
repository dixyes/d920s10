#include "test_framework.h"
#include "mock_uefi.h"

#include "uefi/uefi_helpers.h"
#include "uefi/uefi_smbios.h"
#include "common/log.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static size_t build_smbios_record(
    uint8_t *out,
    size_t out_cap,
    const void *formatted,
    uint8_t formatted_len,
    const char *const *strings,
    size_t string_count
) {
    size_t pos = 0;
    if (formatted_len > out_cap) {
        return 0;
    }
    memcpy(out, formatted, formatted_len);
    pos = formatted_len;

    if (string_count == 0) {
        if (pos + 2 > out_cap) {
            return 0;
        }
        out[pos++] = '\0';
        out[pos++] = '\0';
        return pos;
    }

    for (size_t i = 0; i < string_count; i++) {
        size_t slen = strlen(strings[i]);
        if (pos + slen + 1 > out_cap) {
            return 0;
        }
        memcpy(out + pos, strings[i], slen + 1);
        pos += slen + 1;
    }

    if (pos + 1 > out_cap) {
        return 0;
    }
    out[pos++] = '\0';
    return pos;
}

static void test_smbios_type0_and_type1_offsets(void) {
    /* Verify packed SMBIOS Type 0 layout including 8-byte BiosCharacteristics. */
    ASSERT_UINT_EQ(sizeof(EFI_SMBIOS_TABLE_HEADER), 4);
    ASSERT_UINT_EQ(EFI_OFFSETOF(SMBIOS_TABLE_TYPE0, Vendor), 4);
    ASSERT_UINT_EQ(EFI_OFFSETOF(SMBIOS_TABLE_TYPE0, BiosVersion), 5);
    ASSERT_UINT_EQ(EFI_OFFSETOF(SMBIOS_TABLE_TYPE0, BiosSegment), 6);
    ASSERT_UINT_EQ(EFI_OFFSETOF(SMBIOS_TABLE_TYPE0, BiosReleaseDate), 8);
    ASSERT_UINT_EQ(EFI_OFFSETOF(SMBIOS_TABLE_TYPE0, BiosSize), 9);
    ASSERT_UINT_EQ(EFI_OFFSETOF(SMBIOS_TABLE_TYPE0, BiosCharacteristics), 10);
    ASSERT_UINT_EQ(sizeof(((SMBIOS_TABLE_TYPE0 *)0)->BiosCharacteristics), 8);
    ASSERT_UINT_EQ(EFI_OFFSETOF(SMBIOS_TABLE_TYPE0, BIOSCharacteristicsExtensionBytes), 18);
    ASSERT_UINT_EQ(EFI_OFFSETOF(SMBIOS_TABLE_TYPE0, SystemBiosMajorRelease), 20);
    ASSERT_UINT_EQ(EFI_OFFSETOF(SMBIOS_TABLE_TYPE0, ExtendedBiosSize), 24);
    ASSERT_UINT_EQ(sizeof(SMBIOS_TABLE_TYPE0), 26);

    /* Verify packed SMBIOS Type 1 layout. */
    ASSERT_UINT_EQ(EFI_OFFSETOF(SMBIOS_TABLE_TYPE1, Manufacturer), 4);
    ASSERT_UINT_EQ(EFI_OFFSETOF(SMBIOS_TABLE_TYPE1, ProductName), 5);
    ASSERT_UINT_EQ(EFI_OFFSETOF(SMBIOS_TABLE_TYPE1, Version), 6);
    ASSERT_UINT_EQ(EFI_OFFSETOF(SMBIOS_TABLE_TYPE1, SerialNumber), 7);
    ASSERT_UINT_EQ(EFI_OFFSETOF(SMBIOS_TABLE_TYPE1, Uuid), 8);
    ASSERT_UINT_EQ(sizeof(SMBIOS_TABLE_TYPE1), 27);
}

static void test_smbios_get_string_normal(void) {
    SMBIOS_TABLE_TYPE0 t0;
    memset(&t0, 0, sizeof(t0));
    t0.Hdr.Type = EFI_SMBIOS_TYPE_BIOS_INFORMATION;
    t0.Hdr.Length = (uint8_t)sizeof(t0);
    t0.Hdr.Handle = 1;
    t0.Vendor = 1;
    t0.BiosVersion = 2;
    t0.BiosReleaseDate = 3;

    const char *strs[] = { "Byosoft", "D920L11-1.0", "01/15/2024" };
    uint8_t buf[128];
    size_t len = build_smbios_record(buf, sizeof(buf), &t0, (uint8_t)sizeof(t0), strs, 3);
    ASSERT_TRUE(len > sizeof(t0));

    const EFI_SMBIOS_TABLE_HEADER *hdr = (const EFI_SMBIOS_TABLE_HEADER *)buf;
    ASSERT_STR_EQ(uefi_smbios_get_string(hdr, len, 1), "Byosoft");
    ASSERT_STR_EQ(uefi_smbios_get_string(hdr, len, 2), "D920L11-1.0");
    ASSERT_STR_EQ(uefi_smbios_get_string(hdr, len, 3), "01/15/2024");

    /* Fallback max_bytes == 0 should still work properly. */
    ASSERT_STR_EQ(uefi_smbios_get_string(hdr, 0, 1), "Byosoft");
    ASSERT_STR_EQ(uefi_smbios_get_string(hdr, 0, 3), "01/15/2024");
}

static void test_smbios_get_string_index_zero_and_oob(void) {
    SMBIOS_TABLE_TYPE0 t0;
    memset(&t0, 0, sizeof(t0));
    t0.Hdr.Type = EFI_SMBIOS_TYPE_BIOS_INFORMATION;
    t0.Hdr.Length = (uint8_t)sizeof(t0);
    t0.Hdr.Handle = 1;

    const char *strs[] = { "OnlyOne" };
    uint8_t buf[128];
    size_t len = build_smbios_record(buf, sizeof(buf), &t0, (uint8_t)sizeof(t0), strs, 1);
    const EFI_SMBIOS_TABLE_HEADER *hdr = (const EFI_SMBIOS_TABLE_HEADER *)buf;

    ASSERT_NULL(uefi_smbios_get_string(NULL, 64, 1));
    ASSERT_NULL(uefi_smbios_get_string(hdr, len, 0));
    ASSERT_NULL(uefi_smbios_get_string(hdr, len, 2));
    ASSERT_NULL(uefi_smbios_get_string(hdr, len, 255));

    /* Empty string section ("\0\0"). */
    len = build_smbios_record(buf, sizeof(buf), &t0, (uint8_t)sizeof(t0), NULL, 0);
    ASSERT_NULL(uefi_smbios_get_string(hdr, len, 1));

    /* Header length smaller than EFI_SMBIOS_TABLE_HEADER. */
    uint8_t short_hdr[16];
    memset(short_hdr, 0, sizeof(short_hdr));
    short_hdr[1] = 2; /* Length = 2 < 4 */
    ASSERT_NULL(uefi_smbios_get_string((const EFI_SMBIOS_TABLE_HEADER *)short_hdr,
                                       sizeof(short_hdr), 1));
    ASSERT_NULL(uefi_smbios_get_string((const EFI_SMBIOS_TABLE_HEADER *)short_hdr, 0, 1));
}

static void test_smbios_get_string_malformed_bounded(void) {
    uint8_t buf[64];
    memset(buf, 'A', sizeof(buf));

    EFI_SMBIOS_TABLE_HEADER *hdr = (EFI_SMBIOS_TABLE_HEADER *)buf;
    hdr->Type = EFI_SMBIOS_TYPE_SYSTEM_INFORMATION;
    hdr->Length = 16;
    hdr->Handle = 2;

    /* No NUL terminator anywhere in the string area within max_bytes. */
    ASSERT_NULL(uefi_smbios_get_string(hdr, 24, 1));

    /* dm->Length >= max_bytes must return NULL. */
    ASSERT_NULL(uefi_smbios_get_string(hdr, 16, 1));
    ASSERT_NULL(uefi_smbios_get_string(hdr, 8, 1));

    /* String 1 is NUL-terminated, but string 2 is missing NUL before max_bytes. */
    buf[16] = 'O';
    buf[17] = 'K';
    buf[18] = '\0';
    buf[19] = 'B';
    buf[20] = 'A';
    buf[21] = 'D';
    /* No NUL at index 22 within max_bytes=22 */
    ASSERT_STR_EQ(uefi_smbios_get_string(hdr, 22, 1), "OK");
    ASSERT_NULL(uefi_smbios_get_string(hdr, 22, 2));

    /* Buffer ends right after string 1's NUL (no trailing double-NUL). */
    ASSERT_STR_EQ(uefi_smbios_get_string(hdr, 19, 1), "OK");
    ASSERT_NULL(uefi_smbios_get_string(hdr, 19, 2));
}

static EFI_SMBIOS_PROTOCOL *locate_mock_smbios(void) {
    efi_guid_t guid = EFI_SMBIOS_PROTOCOL_GUID;
    EFI_SMBIOS_PROTOCOL *proto = NULL;
    efi_status_t st = BS->LocateProtocol(&guid, NULL, (void **)&proto);
    ASSERT_UINT_EQ(st, EFI_SUCCESS);
    ASSERT_NOT_NULL(proto);
    return proto;
}

static void test_smbios_collect_w510(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    SMBIOS_TABLE_TYPE0 t0;
    memset(&t0, 0, sizeof(t0));
    t0.Hdr.Type = EFI_SMBIOS_TYPE_BIOS_INFORMATION;
    t0.Hdr.Length = (uint8_t)sizeof(t0);
    t0.Vendor = 1;
    t0.BiosVersion = 2;
    t0.BiosReleaseDate = 3;
    const char *t0_strs[] = { "HUAWEI", "1.15", "06/01/2020" };

    SMBIOS_TABLE_TYPE1 t1;
    memset(&t1, 0, sizeof(t1));
    t1.Hdr.Type = EFI_SMBIOS_TYPE_SYSTEM_INFORMATION;
    t1.Hdr.Length = (uint8_t)sizeof(t1);
    t1.Manufacturer = 1;
    t1.ProductName = 2;
    const char *t1_strs[] = { "HUAWEI", "PGU-WBY0" };

    uint8_t rec0[128], rec1[128];
    size_t len0 = build_smbios_record(rec0, sizeof(rec0), &t0, (uint8_t)sizeof(t0), t0_strs, 3);
    size_t len1 = build_smbios_record(rec1, sizeof(rec1), &t1, (uint8_t)sizeof(t1), t1_strs, 2);
    mock_smbios_add_record(rec0, len0);
    mock_smbios_add_record(rec1, len1);

    EFI_SMBIOS_PROTOCOL *smbios = locate_mock_smbios();
    uefi_smbios_info_t info;
    uefi_smbios_collect(smbios, &info);

    ASSERT_TRUE(info.has_type0);
    ASSERT_TRUE(info.has_type1);
    ASSERT_STR_EQ(info.bios_vendor, "HUAWEI");
    ASSERT_STR_EQ(info.bios_version, "1.15");
    ASSERT_STR_EQ(info.bios_date, "06/01/2020");
    ASSERT_STR_EQ(info.sys_manufacturer, "HUAWEI");
    ASSERT_STR_EQ(info.sys_product, "PGU-WBY0");

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_smbios_collect_d920l11(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    SMBIOS_TABLE_TYPE0 t0;
    memset(&t0, 0, sizeof(t0));
    t0.Hdr.Type = EFI_SMBIOS_TYPE_BIOS_INFORMATION;
    t0.Hdr.Length = (uint8_t)sizeof(t0);
    t0.Vendor = 1;
    t0.BiosVersion = 2;
    t0.BiosReleaseDate = 3;
    const char *t0_strs[] = { "Byosoft", "D920L11-2.0", "11/20/2024" };

    SMBIOS_TABLE_TYPE1 t1;
    memset(&t1, 0, sizeof(t1));
    t1.Hdr.Type = EFI_SMBIOS_TYPE_SYSTEM_INFORMATION;
    t1.Hdr.Length = (uint8_t)sizeof(t1);
    t1.Manufacturer = 1;
    t1.ProductName = 2;
    const char *t1_strs[] = { "Huawei", "D920L11" };

    uint8_t rec0[128], rec1[128];
    size_t len0 = build_smbios_record(rec0, sizeof(rec0), &t0, (uint8_t)sizeof(t0), t0_strs, 3);
    size_t len1 = build_smbios_record(rec1, sizeof(rec1), &t1, (uint8_t)sizeof(t1), t1_strs, 2);
    mock_smbios_add_record(rec0, len0);
    mock_smbios_add_record(rec1, len1);

    EFI_SMBIOS_PROTOCOL *smbios = locate_mock_smbios();
    uefi_smbios_info_t info;
    uefi_smbios_collect(smbios, &info);

    ASSERT_TRUE(info.has_type0);
    ASSERT_TRUE(info.has_type1);
    ASSERT_STR_EQ(info.bios_vendor, "Byosoft");
    ASSERT_STR_EQ(info.bios_version, "D920L11-2.0");
    ASSERT_STR_EQ(info.bios_date, "11/20/2024");
    ASSERT_STR_EQ(info.sys_manufacturer, "Huawei");
    ASSERT_STR_EQ(info.sys_product, "D920L11");

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

static void test_smbios_collect_null_safe_and_truncation(void) {
    mock_uefi_reset();
    log_set_level(LOG_LEVEL_QUIET);

    /* Type 0 with zero string indices (NULL-safe) and overlong string truncation. */
    char long_vendor[100];
    memset(long_vendor, 'X', sizeof(long_vendor) - 1);
    long_vendor[sizeof(long_vendor) - 1] = '\0';

    SMBIOS_TABLE_TYPE0 t0;
    memset(&t0, 0, sizeof(t0));
    t0.Hdr.Type = EFI_SMBIOS_TYPE_BIOS_INFORMATION;
    t0.Hdr.Length = (uint8_t)sizeof(t0);
    t0.Vendor = 1;
    t0.BiosVersion = 0;     /* index 0 -> empty string, never NULL */
    t0.BiosReleaseDate = 9; /* out-of-range -> empty string, never NULL */
    const char *t0_strs[] = { long_vendor };

    SMBIOS_TABLE_TYPE1 t1;
    memset(&t1, 0, sizeof(t1));
    t1.Hdr.Type = EFI_SMBIOS_TYPE_SYSTEM_INFORMATION;
    t1.Hdr.Length = (uint8_t)sizeof(t1);
    t1.Manufacturer = 0;
    t1.ProductName = 0;

    uint8_t rec0[256], rec1[64];
    size_t len0 = build_smbios_record(rec0, sizeof(rec0), &t0, (uint8_t)sizeof(t0), t0_strs, 1);
    size_t len1 = build_smbios_record(rec1, sizeof(rec1), &t1, (uint8_t)sizeof(t1), NULL, 0);
    mock_smbios_add_record(rec0, len0);
    mock_smbios_add_record(rec1, len1);

    EFI_SMBIOS_PROTOCOL *smbios = locate_mock_smbios();
    uefi_smbios_info_t info;
    memset(&info, 0xCC, sizeof(info));
    uefi_smbios_collect(smbios, &info);

    ASSERT_TRUE(info.has_type0);
    ASSERT_TRUE(info.has_type1);
    ASSERT_UINT_EQ(strlen(info.bios_vendor), sizeof(info.bios_vendor) - 1);
    ASSERT_STR_EQ(info.bios_version, "");
    ASSERT_STR_EQ(info.bios_date, "");
    ASSERT_STR_EQ(info.sys_manufacturer, "");
    ASSERT_STR_EQ(info.sys_product, "");

    /* NULL protocol yields clean zeroed struct. */
    uefi_smbios_collect(NULL, &info);
    ASSERT_FALSE(info.has_type0);
    ASSERT_FALSE(info.has_type1);
    ASSERT_STR_EQ(info.bios_vendor, "");
    ASSERT_STR_EQ(info.sys_product, "");

    /* NULL output pointer is ignored safely. */
    uefi_smbios_collect(smbios, NULL);

    ASSERT_UINT_EQ(mock_uefi_live_pool_allocs(), 0);
}

int main(int argc, char **argv) {
    static const test_case_t cases[] = {
        TEST_CASE(test_smbios_type0_and_type1_offsets),
        TEST_CASE(test_smbios_get_string_normal),
        TEST_CASE(test_smbios_get_string_index_zero_and_oob),
        TEST_CASE(test_smbios_get_string_malformed_bounded),
        TEST_CASE(test_smbios_collect_w510),
        TEST_CASE(test_smbios_collect_d920l11),
        TEST_CASE(test_smbios_collect_null_safe_and_truncation),
    };
    return test_run_suite("test_smbios", cases, sizeof(cases) / sizeof(cases[0]), argc, argv);
}
