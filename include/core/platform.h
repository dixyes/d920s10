#ifndef ACPIFIX_CORE_PLATFORM_H
#define ACPIFIX_CORE_PLATFORM_H

#include <stdbool.h>
#include <stdint.h>

/* HiSilicon Kunpeng 920 / Hi1620 (TSV110) */
#define HI1620_MIDR_VALUE 0x481fd010ULL
#define HI1620_MIDR_MASK  0xFFFFFFFFULL

/* Phytium Tengrui D3000 (Implementer 0x70, FTC862 PartNum 0x862; ignore Variant/Arch/Revision) */
#define D3000_MIDR_VALUE  0x70008620ULL
#define D3000_MIDR_MASK   0xFF00FFF0ULL

static inline bool platform_is_hi1620_midr(uint64_t midr) {
    return (midr & HI1620_MIDR_MASK) == HI1620_MIDR_VALUE;
}

static inline bool platform_is_d3000_midr(uint64_t midr) {
    return (midr & D3000_MIDR_MASK) == D3000_MIDR_VALUE;
}

#endif /* ACPIFIX_CORE_PLATFORM_H */
