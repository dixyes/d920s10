#ifndef ACPIFIX_HI1620_HOB_DDRC_H
#define ACPIFIX_HI1620_HOB_DDRC_H

#include "uefi/uefi_env.h"

#define HI1620_MIDR_VALUE 0x481fd010ULL
#define HI1620_MIDR_MASK  0xFFFFFFFFULL

/* From edk2-platforms/Silicon/Hisilicon/Include/Guid/MemoryMapData.h */
#define EFI_MEMORY_MAP_GUID \
    { 0xf8870015, 0x6994, 0x4b98, { 0x95, 0xa2, 0xbd, 0x56, 0xda, 0x91, 0xc0, 0x7f } }

/* From edk2-platforms/Silicon/Hisilicon/Hi1620/Include/PlatformArch.h */
#define MAX_SOCKET    2
#define MAX_CHANNEL   8
#define MAX_DIMM      2
#define MAX_RANK_DIMM 4

/* From edk2-platforms/Silicon/Hisilicon/Include/Library/HwMemInitLib.h */
#define SPD_MODULE_PART      18
#define SPD_MODULE_PART_DDR4 20

struct DDR_RANK_DATA {
    uint8_t Enabled;
};

typedef struct _DDR_DIMM_DATA {
    uint8_t              Enabled;
    uint8_t              DramType;
    uint8_t              ModuleType;
    uint8_t              BankNum;
    uint8_t              RowBits;
    uint8_t              ColBits;
    uint8_t              SpdVdd;
    uint8_t              RankNum;
    uint8_t              PrimaryBusWidth;
    uint8_t              ExtensionBusWidth;
    uint8_t              SpdModPart[SPD_MODULE_PART];
    uint8_t              SpdModPartDDR4[SPD_MODULE_PART_DDR4];
    uint16_t             SpdMMfgId;
    uint32_t             SpdSerialNum;
    uint32_t             RankSize;
    uint16_t             DimmSize;
    uint16_t             DimmSpeed;
    uint16_t             SpdMMDate;
    struct DDR_RANK_DATA Rank[MAX_RANK_DIMM];
} DDR_DIMM_DATA;

typedef struct _DDR_CHANNEL_DATA {
    uint8_t       Enabled;
    DDR_DIMM_DATA Dimm[MAX_DIMM];
    uint8_t       CurrentDimmNum;
} DDR_CHANNEL_DATA;

typedef struct _GBL_DATA_INTERFACE {
    DDR_CHANNEL_DATA Channel[MAX_SOCKET][MAX_CHANNEL];
    uint32_t         DdrFreqIdx;
    uint32_t         Freq;
    uint32_t         EccEn;
    uint32_t         MemSize;
    uint8_t          SetupExist;
} GBL_INTERFACE;

int hob_get_online_ddrcs(const void *hob_list, uintptr_t *online_ddrcs_base, size_t max_entries);

#endif /* ACPIFIX_HI1620_HOB_DDRC_H */
