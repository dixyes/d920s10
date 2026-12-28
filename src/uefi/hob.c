#include "uefi/uefi_helpers.h"
#include "uefi/uefi_hob.h"
#include "hi1620/hob_ddrc.h"
#include "common/log.h"

static const efi_guid_t k_hob_list_guid       = EFI_HOB_LIST_GUID;
static const efi_guid_t k_hisi_memory_map_guid = EFI_MEMORY_MAP_GUID;

static const uint64_t k_hi1620_socket_ddrc_base[MAX_SOCKET] = {
    0x94d20000ULL,
    0x9cd20000ULL,
};

_Static_assert(MAX_SOCKET == 2, "Hi1620 DDRC mapping expects MAX_SOCKET == 2");

const void *uefi_find_config_table(const efi_guid_t *guid) {
    if (guid == NULL || ST == NULL || ST->ConfigurationTable == NULL) {
        return NULL;
    }

    for (uintn_t i = 0; i < ST->NumberOfTableEntries; i++) {
        if (memcmp(&ST->ConfigurationTable[i].VendorGuid, guid, sizeof(efi_guid_t)) == 0) {
            return ST->ConfigurationTable[i].VendorTable;
        }
    }

    return NULL;
}

const void *uefi_hob_find_list(void) {
    return uefi_find_config_table(&k_hob_list_guid);
}

bool uefi_hob_confirms_system_memory(const void *hob_list, uint64_t gap_start, uint64_t gap_end) {
    if (hob_list == NULL || gap_end <= gap_start) {
        return false;
    }

    const uint8_t *hob = (const uint8_t *)hob_list;
    for (;;) {
        EFI_HOB_GENERIC_HEADER hdr;
        memcpy(&hdr, hob, sizeof(hdr));

        if (hdr.HobType == EFI_HOB_TYPE_END_OF_HOB_LIST) {
            break;
        }
        if (hdr.HobLength < sizeof(EFI_HOB_GENERIC_HEADER)) {
            log_warn("hob: malformed HOB header with length %u (< %zu), stopping walk\n",
                     (unsigned)hdr.HobLength, sizeof(EFI_HOB_GENERIC_HEADER));
            break;
        }

        if (hdr.HobType == EFI_HOB_TYPE_RESOURCE_DESCRIPTOR &&
            hdr.HobLength >= sizeof(EFI_HOB_RESOURCE_DESCRIPTOR)) {
            EFI_HOB_RESOURCE_DESCRIPTOR rd;
            memcpy(&rd, hob, sizeof(rd));
            if (rd.ResourceType == EFI_RESOURCE_SYSTEM_MEMORY) {
                uint64_t r_start = rd.PhysicalStart;
                uint64_t r_end   = r_start + rd.ResourceLength;
                if (r_end >= r_start && r_start <= gap_start && r_end >= gap_end) {
                    return true;
                }
            }
        }

        hob += hdr.HobLength;
    }

    return false;
}

int hob_get_online_ddrcs(const void *hob_list, uintptr_t *online_ddrcs_base, size_t max_entries) {
    if (online_ddrcs_base == NULL || max_entries < (size_t)(MAX_SOCKET * MAX_CHANNEL)) {
        return 1;
    }

    memset(online_ddrcs_base, 0, max_entries * sizeof(online_ddrcs_base[0]));

    if (hob_list == NULL) {
        log_warn("hob_get_online_ddrcs: HOB list is NULL\n");
        return 1;
    }

    const uint8_t *gbl_bytes = NULL;
    const uint8_t *hob = (const uint8_t *)hob_list;
    const size_t min_gbl_hob_len = sizeof(EFI_HOB_GUID_TYPE) + sizeof(GBL_INTERFACE);

    for (;;) {
        EFI_HOB_GENERIC_HEADER hdr;
        memcpy(&hdr, hob, sizeof(hdr));

        if (hdr.HobType == EFI_HOB_TYPE_END_OF_HOB_LIST) {
            break;
        }
        if (hdr.HobLength < sizeof(EFI_HOB_GENERIC_HEADER)) {
            log_warn("hob_get_online_ddrcs: malformed HOB length %u (< %zu), stopping walk\n",
                     (unsigned)hdr.HobLength, sizeof(EFI_HOB_GENERIC_HEADER));
            break;
        }

        if (hdr.HobType == EFI_HOB_TYPE_GUID_EXTENSION &&
            hdr.HobLength >= sizeof(EFI_HOB_GUID_TYPE)) {
            EFI_HOB_GUID_TYPE guid_hob;
            memcpy(&guid_hob, hob, sizeof(guid_hob));
            if (memcmp(&guid_hob.Name, &k_hisi_memory_map_guid, sizeof(efi_guid_t)) == 0) {
                if ((size_t)hdr.HobLength < min_gbl_hob_len) {
                    log_warn("hob_get_online_ddrcs: truncated memory map HOB (length %u, need %zu)\n",
                             (unsigned)hdr.HobLength, min_gbl_hob_len);
                    return 1;
                }
                gbl_bytes = hob + sizeof(EFI_HOB_GUID_TYPE);
                break;
            }
        }

        hob += hdr.HobLength;
    }

    if (gbl_bytes == NULL) {
        log_warn("hob_get_online_ddrcs: Hi1620 memory map GUID HOB not found\n");
        return 1;
    }

    for (int socket = 0; socket < MAX_SOCKET; socket++) {
        for (int ch = 0; ch < MAX_CHANNEL; ch++) {
            bool channel_online = false;
            size_t ch_off = EFI_OFFSETOF(GBL_INTERFACE, Channel)
                          + ((size_t)socket * MAX_CHANNEL + (size_t)ch) * sizeof(DDR_CHANNEL_DATA);

            for (int dimm = 0; dimm < MAX_DIMM; dimm++) {
                size_t enabled_off = ch_off
                                   + EFI_OFFSETOF(DDR_CHANNEL_DATA, Dimm)
                                   + (size_t)dimm * sizeof(DDR_DIMM_DATA)
                                   + EFI_OFFSETOF(DDR_DIMM_DATA, Enabled);
                if (gbl_bytes[enabled_off] != 0) {
                    channel_online = true;
                    break;
                }
            }

            if (channel_online) {
                uintptr_t addr = (uintptr_t)(k_hi1620_socket_ddrc_base[socket]
                               + 0x10000ULL * (uint64_t)ch);
                online_ddrcs_base[socket * MAX_CHANNEL + ch] = addr;
                log_verbose("hob_get_online_ddrcs: online socket %d channel %d at 0x%016llx\n",
                            socket, ch, (unsigned long long)addr);
            }
        }
    }

    return 0;
}
