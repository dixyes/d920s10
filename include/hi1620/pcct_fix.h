#ifndef ACPIFIX_HI1620_PCCT_FIX_H
#define ACPIFIX_HI1620_PCCT_FIX_H

#include "uefi/uefi_dxe.h"
#include "uefi/uefi_env.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ACPI PCCT table layout constants (ACPI 6.x Section 14.1) */
#define HI1620_PCCT_HEADER_SIZE         0x30U /* 36-byte SDT + 4-byte Flags + 8-byte Reserved */
#define HI1620_PCCT_MAX_TABLE_LEN       65536U
#define HI1620_PCCT_RESERVED_OFFSET     0x28U
#define HI1620_PCCT_RESERVED_SIZE       8U

#define HI1620_PCCT_SUBSPACE_TYPE2      2U    /* HW-Reduced Comm Subspace Type 2 */
#define HI1620_PCCT_TYPE2_MIN_LEN       0x5AU /* 90 bytes */
#define HI1620_PCCT_TYPE2_BASE_OFF      0x08U /* uint64_t BaseAddress */
#define HI1620_PCCT_TYPE2_LEN_OFF       0x10U /* uint64_t AddressLength */
#define HI1620_PCCT_TYPE2_DOORBELL_OFF  0x18U /* EFI_ACPI_GAS (12 bytes) */
#define HI1620_PCCT_TYPE2_CMD_LATENCY_OFF 0x34U /* uint32_t NominalLatency (us) */
#define HI1620_PCCT_TYPE2_ACK_OFF       0x3EU /* EFI_ACPI_GAS (12 bytes) */

/* Minimum PCCT Nominal/Command Latency (us): 5000 us -> Windows 30 ms timeout (> IMU 7 ms loop) */
#define HI1620_PCCT_MIN_CMD_LATENCY_US  5000U

#define HI1620_PCCT_MAX_SUBSPACE_LEN    (16ULL * 1024ULL * 1024ULL) /* 16 MiB sanity cap */
#define HI1620_PCCT_MAX_SUBSPACES       8U

/*
 * Target UEFI GCD capabilities & attributes for EfiRuntimeServicesData PCC shared memory:
 *   - CAPS  = UC | WC | RUNTIME (0x8000000000000003): preserves UC while adding WC
 *     (required by Huawei DxeCore CoreConvertSpaceFields checking (new_caps & Attr) == Attr).
 *   - ATTRS = WC | RUNTIME (0x8000000000000002): maps end-to-end through ArmCpuDxe ->
 *     winload -> ntoskrnl MiAddLoaderHalIoMappings to AttrIndx=3 (MAIR=0x44, Normal NC),
 *     bypassing AP caches for IMU coherency while supporting ARMv8.1 LSE atomics (ldclralh).
 */
#define HI1620_PCCT_RT_WC_CAPS              ((uint64_t)EFI_MEMORY_UC | (uint64_t)EFI_MEMORY_WC | (uint64_t)EFI_MEMORY_RUNTIME)
#define HI1620_PCCT_RT_WC_ATTRS             ((uint64_t)EFI_MEMORY_WC | (uint64_t)EFI_MEMORY_RUNTIME)
#define HI1620_PCCT_CONFLICTING_CACHE_ATTRS ((uint64_t)EFI_MEMORY_WT | (uint64_t)EFI_MEMORY_WB)

/* PCC Shared Memory (0x44000000) CPPC layout constants (ACPI 6.x Section 14.1.1) */
#define HI1620_PCCT_SHMEM_MIN_LEN       0x18U
#define HI1620_PCCT_SHMEM_SIG_BASE      0x50434300U
#define HI1620_PCCT_SHMEM_STATUS_OFF    0x06U
#define HI1620_PCCT_SHMEM_STATUS_COMPLETE 0x0001U
#define HI1620_PCCT_SHMEM_CPPC_BASE_OFF 0x08U
#define HI1620_PCCT_SHMEM_CPPC_STRIDE   0x64U
#define HI1620_PCCT_SHMEM_CPPC_MAX_SLOTS 128U

/* MADT (APIC) & SSDT _PSD repair constants */
#define HI1620_MADT_HEADER_SIZE         44U
#define HI1620_MADT_TYPE_GICC           0x0BU
#define HI1620_MADT_GICC_MIN_LEN        16U
#define HI1620_MADT_GICC_FLAGS_OFF      12U
#define HI1620_PCCT_MAX_SSDT_LEN        262144U

typedef enum {
    HI1620_PCCT_OK = 0,
    HI1620_PCCT_ERR_INVALID_ARG,
    HI1620_PCCT_ERR_BAD_SIGNATURE,
    HI1620_PCCT_ERR_BAD_LENGTH,
    HI1620_PCCT_ERR_MALFORMED_SUBTABLE,
    HI1620_PCCT_ERR_NO_TYPE2_SUBSPACE,
    HI1620_PCCT_ERR_TOO_MANY_SUBSPACES,
    HI1620_PCCT_ERR_BAD_SUBSPACE_RANGE,
    HI1620_PCCT_ERR_NO_MEMORY,
    HI1620_PCCT_ERR_MEMMAP_NOT_FOUND,
    HI1620_PCCT_ERR_MEMMAP_MIXED_TYPE,
    HI1620_PCCT_ERR_UNSUPPORTED_MEM_TYPE,
    HI1620_PCCT_ERR_FREE_PAGES,
    HI1620_PCCT_ERR_ALLOC_PAGES,
    HI1620_PCCT_ERR_SET_ATTRS,
} hi1620_pcct_status_t;

typedef struct {
    uint64_t base_address;
    uint64_t address_length;
    size_t   subtable_offset;
    uint8_t  subtable_length;
    uint32_t subtable_index;
} hi1620_pcct_subspace_t;

typedef struct {
    /* Primary (first Type 2) subspace for convenient access */
    uint64_t               base_address;
    uint64_t               address_length;
    size_t                 type2_count;
    hi1620_pcct_subspace_t subspaces[HI1620_PCCT_MAX_SUBSPACES];
    bool                   reserved_cleared;
    size_t                 gas_access_width_fixes;
    size_t                 cmd_latency_fixes;
    bool                   checksum_updated;
    bool                   modified;
} hi1620_pcct_patch_report_t;

typedef struct {
    bool   signature_matched;
    bool   status_complete_set;
    size_t lowest_nonlinear_fixes;
    size_t guaranteed_perf_fixes;
    bool   modified;
} hi1620_pcct_shmem_report_t;

typedef struct {
    bool         already_safe;
    bool         retyped;
    bool         attrs_applied;
    uint32_t     target_mem_type;
    uint32_t     original_mem_type;
    uint64_t     original_mem_attr;
    bool         original_mem_type_known;
    uint64_t     num_pages;
    efi_status_t efi_status;
    bool         rollback_attempted;
    bool         rollback_succeeded;
    efi_status_t rollback_efi_status;
} hi1620_pcct_retype_report_t;

typedef struct {
    void *ctx;

    /* Required: allocate/free temporary backup buffer */
    void *(*alloc_buf)(void *ctx, size_t size);
    void (*free_buf)(void *ctx, void *buf);

    /* Required: copy subspace memory out before FreePages and back after AllocatePages */
    void (*read_phys)(void *ctx, uint64_t phys_addr, void *dst, size_t len);
    void (*write_phys)(void *ctx, uint64_t phys_addr, const void *src, size_t len);

    /* Required: UEFI page allocator primitives */
    efi_status_t (*free_pages)(void *ctx, uint64_t base, uint64_t num_pages);
    efi_status_t (*alloc_pages)(
        void *ctx,
        efi_allocate_type_t alloc_type,
        efi_memory_type_t mem_type,
        uint64_t num_pages,
        uint64_t *inout_addr
    );

    /*
     * Required: query current UEFI memory type and attributes covering [base, base + len).
     * Returns HI1620_PCCT_OK with *out_mem_type and optional *out_attr set if uniformly
     * covered, or HI1620_PCCT_ERR_MEMMAP_NOT_FOUND / HI1620_PCCT_ERR_MEMMAP_MIXED_TYPE.
     */
    hi1620_pcct_status_t (*query_mem_type)(
        void *ctx,
        uint64_t base,
        uint64_t len,
        uint32_t *out_mem_type,
        uint64_t *out_attr
    );

    /* Optional: TPL guards around FreePages + AllocatePages + write_phys / SetMemorySpaceAttributes */
    efi_tpl_t (*raise_tpl)(void *ctx, efi_tpl_t new_tpl);
    void (*restore_tpl)(void *ctx, efi_tpl_t old_tpl);

    /*
     * Optional: DXE GCD GetMemorySpaceDescriptor / SetMemorySpaceCapabilities /
     * SetMemorySpaceAttributes callbacks, invoked unconditionally at TPL_CALLBACK
     * to preserve existing Capabilities/Attributes while adding EFI_MEMORY_WC,
     * force ArmCpuDxe to flush D-cache and flip the live ARM64 hardware PTE to
     * Normal Non-Cacheable (EFI_MEMORY_WC | EFI_MEMORY_RUNTIME), and narrow
     * Capabilities to HI1620_PCCT_RT_WC_CAPS so WT/WB bits are stripped.
     */
    efi_status_t (*gcd_get_desc)(
        void *ctx,
        uint64_t base,
        EFI_GCD_MEMORY_SPACE_DESCRIPTOR *out_desc
    );
    efi_status_t (*gcd_set_caps)(void *ctx, uint64_t base, uint64_t len, uint64_t caps);
    efi_status_t (*gcd_set_attrs)(void *ctx, uint64_t base, uint64_t len, uint64_t attrs);
} hi1620_pcct_mem_ops_t;

/* Compute 8-bit modular sum of buf[0..len). Valid ACPI table sums to 0. */
uint8_t hi1620_pcct_checksum_sum(const uint8_t *buf, size_t len);

/* Human-readable short string for a hi1620_pcct_status_t code. */
const char *hi1620_pcct_status_str(hi1620_pcct_status_t status);

/*
 * Parse and validate a PCCT table without modifying it.
 * Extracts all Type 2 subspaces and validates BaseAddress/AddressLength bounds.
 */
hi1620_pcct_status_t hi1620_pcct_parse(
    const uint8_t *table,
    size_t table_len,
    hi1620_pcct_patch_report_t *out_report
);

/*
 * Validate and patch a PCCT table in place:
 *   1. Zero header Reserved (0x28..0x2F) if non-zero.
 *   2. For every Subtable Type 2 (len >= 0x5A):
 *      - Fix Doorbell GAS (+0x18) and Platform ACK GAS (+0x3E):
 *        if SpaceId == SystemMemory (0), BitWidth == 32, BitOffset == 0,
 *        AccessSize == Byte (1), and Address is 4-byte aligned,
 *        upgrade AccessSize to Dword (3).
 *      - Raise Nominal/Command Latency (+0x34) to at least HI1620_PCCT_MIN_CMD_LATENCY_US (5000 us).
 *   3. Recompute ACPI header checksum cleanly if any byte changed or checksum was invalid.
 */
hi1620_pcct_status_t hi1620_pcct_patch_in_place(
    uint8_t *table,
    size_t table_len,
    hi1620_pcct_patch_report_t *out_report
);

/*
 * Patch PCC shared memory region in place:
 *   1. Verify signature at +0x00 matches (0x50434300 | (subspace_id & 0xFF)).
 *      If not matching, leave untouched and return HI1620_PCCT_OK (signature_matched = false).
 *   2. Set Status bit 0 (CommandComplete) at +0x06 if clear.
 *   3. Clamp LowestNonlinearPerf (+0x08) up to LowestPerf (+0x0C) and set
 *      GuaranteedPerf (+0x10) to NominalPerf (+0x04) when 0 or < LowestPerf
 *      across up to 128 CPPC slots (base +0x08, stride 0x64) whenever
 *      Highest >= Nominal >= Lowest > 0.
 */
hi1620_pcct_status_t hi1620_pcct_patch_shmem(
    uint8_t *shmem,
    size_t shmem_len,
    uint32_t subspace_id,
    hi1620_pcct_shmem_report_t *out_report
);

/*
 * Count enabled ARM GICC entries (subtable type 0x0B, flags bit 0 set) in MADT ("APIC").
 */
hi1620_pcct_status_t hi1620_madt_count_enabled_cpus(
    const uint8_t *madt,
    size_t madt_len,
    uint32_t *out_count
);

/*
 * Patch firmware SSDT _PSD packages in place where NumProcessors > active_cpus
 * down to active_cpus (preserving AML length/PkgLength) and update ACPI checksum.
 */
hi1620_pcct_status_t hi1620_ssdt_patch_psd_num_procs(
    uint8_t *ssdt,
    size_t ssdt_len,
    uint32_t active_cpus,
    size_t *out_patched_count
);

/*
 * Query whether a UEFI memory map covers [base, base + len) uniformly with a
 * single memory type and uniform attributes (also rejecting overlapping
 * descriptors of conflicting type or attribute).
 */
hi1620_pcct_status_t hi1620_pcct_memmap_check_range(
    const efi_memory_descriptor_t *map,
    uintn_t map_size,
    uintn_t desc_size,
    uint64_t base,
    uint64_t len,
    uint32_t *out_mem_type,
    uint64_t *out_attr
);

/*
 * Safely re-type [base, base + len) to EfiRuntimeServicesData with
 * EFI_MEMORY_WC | EFI_MEMORY_RUNTIME (so Windows maps it as Normal Non-Cacheable
 * runtime memory and coerces acpi.sys MmMapIoSpaceEx PTEs to Normal NC, coherent
 * with the uncached IMU while supporting ARMv8.1 LSE atomics), preserving all
 * bytes in [base, base + len) verbatim across FreePages -> AllocatePages.
 */
hi1620_pcct_status_t hi1620_pcct_retype_memory(
    uint64_t base,
    uint64_t len,
    const hi1620_pcct_mem_ops_t *ops,
    hi1620_pcct_retype_report_t *out_report
);

#ifdef UNIT_TEST
void fix_hi1620_pcct_set_test_phys_mem(uint64_t phys_base, uint8_t *host_buf, size_t len);
#endif

#endif /* ACPIFIX_HI1620_PCCT_FIX_H */
