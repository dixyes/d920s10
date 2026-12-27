#include "definitions.h"

#include "dsdt_fix.h"

uint64_t midr = 0;

static const efi_guid_t acpi_guid = ACPI_TABLE_GUID;
static const efi_guid_t acpi2_guid = ACPI_20_TABLE_GUID;
static const efi_guid_t gop_guid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
static const efi_guid_t acpi_proto_guid = EFI_ACPI_TABLE_PROTOCOL_GUID;
static const efi_guid_t acpi_sdt_guid = EFI_ACPI_SDT_PROTOCOL_GUID;
static const efi_guid_t smbios_guid = EFI_SMBIOS_PROTOCOL_GUID;
static const efi_guid_t dxe_services_guid = EFI_DXE_SERVICES_TABLE_GUID;
static const efi_guid_t hob_list_guid = EFI_HOB_LIST_GUID;

static int fetch_efi_memory_map(
    efi_memory_descriptor_t **out_map,
    uintn_t *out_size,
    uintn_t *out_desc_size
) {
    uintn_t map_size = 0;
    uintn_t map_key = 0;
    uintn_t desc_size = 0;
    uint32_t desc_ver = 0;
    efi_memory_descriptor_t *buf = NULL;

    efi_status_t st = BS->GetMemoryMap(&map_size, NULL, &map_key, &desc_size, &desc_ver);
    if (st != EFI_BUFFER_TOO_SMALL || map_size == 0 || desc_size == 0) {
        printf("fix_memmap: GetMemoryMap probe failed: 0x%lx\n", (unsigned long)st);
        return 1;
    }

    for (int attempt = 0; attempt < 4; attempt++) {
        map_size += desc_size * 8;
        if (buf) {
            BS->FreePool(buf);
            buf = NULL;
        }
        st = BS->AllocatePool(EfiLoaderData, map_size, (void **)&buf);
        if (EFI_ERROR(st) || !buf) {
            printf("fix_memmap: AllocatePool(%lu) failed: 0x%lx\n", (unsigned long)map_size, (unsigned long)st);
            return 1;
        }
        st = BS->GetMemoryMap(&map_size, buf, &map_key, &desc_size, &desc_ver);
        if (!EFI_ERROR(st)) {
            *out_map = buf;
            *out_size = map_size;
            *out_desc_size = desc_size;
            return 0;
        }
        if (st != EFI_BUFFER_TOO_SMALL) {
            BS->FreePool(buf);
            printf("fix_memmap: GetMemoryMap failed: 0x%lx\n", (unsigned long)st);
            return 1;
        }
    }
    if (buf) {
        BS->FreePool(buf);
    }
    printf("fix_memmap: GetMemoryMap failed after retries\n");
    return 1;
}

static int find_memmap_desc_for_addr(
    efi_memory_descriptor_t *map,
    uintn_t map_size,
    uintn_t desc_size,
    uint64_t addr,
    efi_memory_descriptor_t *out_desc
) {
    for (uintn_t off = 0; off + desc_size <= map_size; off += desc_size) {
        efi_memory_descriptor_t *d = (efi_memory_descriptor_t *)((uint8_t *)map + off);
        uint64_t start = d->PhysicalStart;
        uint64_t len = d->NumberOfPages << 12;
        if (len == 0 || start + len < start) {
            continue;
        }
        if (addr >= start && addr < start + len) {
            if (out_desc) {
                *out_desc = *d;
            }
            return 1;
        }
    }
    return 0;
}

static int hob_confirms_system_memory(uint64_t gap_start, uint64_t gap_end) {
    void *hob_start = NULL;
    for (uintn_t i = 0; i < ST->NumberOfTableEntries; i++) {
        if (!memcmp(&ST->ConfigurationTable[i].VendorGuid, &hob_list_guid, sizeof(efi_guid_t))) {
            hob_start = ST->ConfigurationTable[i].VendorTable;
            break;
        }
    }
    if (!hob_start) {
        printf("fix_memmap: EFI_HOB_LIST_GUID not found\n");
        return 0;
    }

    char *hob = (char *)hob_start;
    EFI_HOB_GENERIC_HEADER *hdr = (EFI_HOB_GENERIC_HEADER *)hob;
    while (hdr->HobType != 0xFFFF) {
        if (hdr->HobLength < sizeof(EFI_HOB_GENERIC_HEADER)) {
            break;
        }
        if (hdr->HobType == EFI_HOB_TYPE_RESOURCE_DESCRIPTOR &&
            hdr->HobLength >= sizeof(EFI_HOB_RESOURCE_DESCRIPTOR)) {
            EFI_HOB_RESOURCE_DESCRIPTOR *rd = (EFI_HOB_RESOURCE_DESCRIPTOR *)hdr;
            if (rd->ResourceType == EFI_RESOURCE_SYSTEM_MEMORY) {
                uint64_t r_start = rd->PhysicalStart;
                uint64_t r_end = r_start + rd->ResourceLength;
                if (r_end >= r_start && r_start <= gap_start && r_end >= gap_end) {
                    return 1;
                }
            }
        }
        hob += hdr->HobLength;
        hdr = (EFI_HOB_GENERIC_HEADER *)hob;
    }
    return 0;
}

/*
 * Repair undeclared RAM hole in UEFI GetMemoryMap() (e.g. D920L11 Byosoft
 * firmware whose overlapping PEI Resource HOBs cause DxeCore to reject
 * 0x0..0x3fc00000 from GCD, leaving 0x37c20000..0x3bc00000 — containing the
 * active UEFI stack and TTBR0_EL2 — missing from GetMemoryMap()).
 *
 * Returns: 0 = fixed, 1 = error, 2 = skipped (already covered).
 */
static int fix_memory_map_hole(void) {
    volatile uint64_t stack_marker = 0;
    uint64_t sp_addr = (uint64_t)(uintptr_t)&stack_marker;

    efi_memory_descriptor_t *map = NULL;
    uintn_t map_size = 0, desc_size = 0;
    if (fetch_efi_memory_map(&map, &map_size, &desc_size)) {
        return 1;
    }

    if (find_memmap_desc_for_addr(map, map_size, desc_size, sp_addr, NULL)) {
        BS->FreePool(map);
        return 2;
    }

    uint64_t gap_start = 0;
    uint64_t gap_end = ~0ULL;
    int have_start = 0, have_end = 0;

    for (uintn_t off = 0; off + desc_size <= map_size; off += desc_size) {
        efi_memory_descriptor_t *d = (efi_memory_descriptor_t *)((uint8_t *)map + off);
        uint64_t start = d->PhysicalStart;
        uint64_t len = d->NumberOfPages << 12;
        if (len == 0 || start + len < start) {
            continue;
        }
        uint64_t end = start + len;
        if (end <= sp_addr) {
            if (!have_start || end > gap_start) {
                gap_start = end;
                have_start = 1;
            }
        }
        if (start > sp_addr) {
            if (!have_end || start < gap_end) {
                gap_end = start;
                have_end = 1;
            }
        }
    }
    BS->FreePool(map);

    if (!have_start || !have_end || gap_start >= gap_end ||
        (gap_start & 0xFFFULL) || (gap_end & 0xFFFULL)) {
        printf("fix_memmap: invalid gap around sp=0x%016lx (start=0x%016lx end=0x%016lx)\n",
               (unsigned long)sp_addr, (unsigned long)gap_start, (unsigned long)gap_end);
        return 1;
    }

    uint64_t gap_len = gap_end - gap_start;
    printf("fix_memmap: stack 0x%016lx in undeclared hole [0x%016lx, 0x%016lx) (%lu pages)\n",
           (unsigned long)sp_addr, (unsigned long)gap_start, (unsigned long)gap_end,
           (unsigned long)(gap_len >> 12));

    if (!hob_confirms_system_memory(gap_start, gap_end)) {
        printf("fix_memmap: gap not backed by EFI_RESOURCE_SYSTEM_MEMORY HOB, refusing\n");
        return 1;
    }

    EFI_DXE_SERVICES *gDS = NULL;
    for (uintn_t i = 0; i < ST->NumberOfTableEntries; i++) {
        if (!memcmp(&ST->ConfigurationTable[i].VendorGuid, &dxe_services_guid, sizeof(efi_guid_t))) {
            gDS = (EFI_DXE_SERVICES *)ST->ConfigurationTable[i].VendorTable;
            break;
        }
    }
    if (!gDS || gDS->Hdr.Signature != EFI_DXE_SERVICES_SIGNATURE) {
        printf("fix_memmap: EFI_DXE_SERVICES not found or bad signature\n");
        return 1;
    }

    /*
     * Walk every GCD descriptor covering [gap_start, gap_end).
     * Some firmware drivers split GCD entries (e.g. via attribute/stack updates),
     * so repair each EfiGcdMemoryTypeNonExistent sub-range individually and log
     * any non-NonExistent sub-ranges for inspection.
     */
    int repaired_any = 0;
    for (uint64_t cur = gap_start; cur < gap_end; ) {
        EFI_GCD_MEMORY_SPACE_DESCRIPTOR gcd;
        memset(&gcd, 0, sizeof(gcd));
        efi_status_t st = gDS->GetMemorySpaceDescriptor(cur, &gcd);
        if (EFI_ERROR(st)) {
            printf("fix_memmap: GetMemorySpaceDescriptor(0x%016lx) failed: 0x%lx\n",
                   (unsigned long)cur, (unsigned long)st);
            return 1;
        }
        uint64_t gcd_end = gcd.BaseAddress + gcd.Length;
        if (gcd.Length == 0 || gcd_end <= cur) {
            printf("fix_memmap: invalid GCD entry at 0x%016lx (base=0x%016lx len=0x%lx)\n",
                   (unsigned long)cur, (unsigned long)gcd.BaseAddress, (unsigned long)gcd.Length);
            return 1;
        }
        uint64_t seg_end = (gcd_end < gap_end) ? gcd_end : gap_end;
        uint64_t seg_len = seg_end - cur;
        printf("fix_memmap: gcd [0x%016lx, 0x%016lx) type=%d attr=0x%lx cap=0x%lx img=%p\n",
               (unsigned long)cur, (unsigned long)seg_end, (int)gcd.GcdMemoryType,
               (unsigned long)gcd.Attributes, (unsigned long)gcd.Capabilities, gcd.ImageHandle);

        if (gcd.GcdMemoryType == EfiGcdMemoryTypeNonExistent) {
            efi_tpl_t old_tpl = BS->RaiseTPL(TPL_NOTIFY);
            efi_status_t st_free = EFI_SUCCESS;
            if (gcd.ImageHandle != NULL) {
                st_free = gDS->FreeMemorySpace(cur, seg_len);
            }
            efi_status_t st_add = EFI_ABORTED;
            if (!EFI_ERROR(st_free)) {
                st_add = gDS->AddMemorySpace(
                    EfiGcdMemoryTypeSystemMemory,
                    cur,
                    seg_len,
                    EFI_MEMORY_WC | EFI_MEMORY_WT | EFI_MEMORY_WB
                );
            }
            efi_status_t st_alloc = EFI_ABORTED;
            efi_physical_address_t alloc_addr = cur;
            if (!EFI_ERROR(st_add)) {
                st_alloc = BS->AllocatePages(AllocateAddress, EfiBootServicesData, seg_len >> 12, &alloc_addr);
            }
            BS->RestoreTPL(old_tpl);

            if (EFI_ERROR(st_free)) {
                printf("fix_memmap: FreeMemorySpace([0x%016lx, +0x%lx)) failed: 0x%lx\n",
                       (unsigned long)cur, (unsigned long)seg_len, (unsigned long)st_free);
                return 1;
            }
            if (EFI_ERROR(st_add)) {
                printf("fix_memmap: AddMemorySpace([0x%016lx, +0x%lx)) failed: 0x%lx\n",
                       (unsigned long)cur, (unsigned long)seg_len, (unsigned long)st_add);
                return 1;
            }
            if (EFI_ERROR(st_alloc)) {
                printf("fix_memmap: AllocatePages([0x%016lx, +0x%lx)) failed: 0x%lx\n",
                       (unsigned long)cur, (unsigned long)seg_len, (unsigned long)st_alloc);
                return 1;
            }
            repaired_any = 1;
        }
        cur = seg_end;
    }

    if (!repaired_any) {
        printf("fix_memmap: no NonExistent GCD sub-ranges found in hole\n");
        return 1;
    }

    map = NULL;
    if (fetch_efi_memory_map(&map, &map_size, &desc_size)) {
        return 1;
    }
    efi_memory_descriptor_t verify_desc;
    int ok = find_memmap_desc_for_addr(map, map_size, desc_size, sp_addr, &verify_desc);
    BS->FreePool(map);
    if (!ok || verify_desc.Type != EfiBootServicesData) {
        printf("fix_memmap: verification failed for sp=0x%016lx (found=%d type=%u)\n",
               (unsigned long)sp_addr, ok, (unsigned)verify_desc.Type);
        return 1;
    }
    printf("fix_memmap: verified [0x%016lx, +0x%lx) type=BootSvcData attr=0x%lx\n",
           (unsigned long)verify_desc.PhysicalStart,
           (unsigned long)(verify_desc.NumberOfPages << 12),
           (unsigned long)verify_desc.Attribute);
    return 0;
}

static int install_dbg2 (EFI_ACPI_TABLE_PROTOCOL *acpi_table) {
    uintn_t table_key;

    static const EFI_ACPI_DEBUG_PORT_2_TABLE Dbg2 = {
        {
            ARM_ACPI_HEADER(
                0x32474244 /*EFI_ACPI_6_1_DEBUG_PORT_2_TABLE_SIGNATURE, "DBG2" in le*/,
                EFI_ACPI_DEBUG_PORT_2_TABLE,
                0 /*EFI_ACPI_DEBUG_PORT_2_TABLE_REVISION*/
                ),
            offsetof(EFI_ACPI_DEBUG_PORT_2_TABLE, Ddi),
            NUMBER_DEBUG_DEVICE_INFO
        },
        {
            {
                {
                    0 /*EFI_ACPI_DBG2_DEBUG_DEVICE_INFORMATION_STRUCT_REVISION*/,
                    sizeof(EFI_ACPI_DBG2_DDI_STRUCT),
                    NUMBER_OF_GENERIC_ADDRESS,
                    NAMESPACE_STRING_SIZE,
                    offsetof(EFI_ACPI_DBG2_DDI_STRUCT, NamespaceString),
                    0,  //OemDataLength
                    0,  //OemDataOffset
                    EFI_ACPI_DBG2_PORT_TYPE_SERIAL,
                    EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_ARM_PL011_UART,
                    {EFI_ACPI_RESERVED_BYTE, EFI_ACPI_RESERVED_BYTE},
                    offsetof(EFI_ACPI_DBG2_DDI_STRUCT, Address),
                    offsetof(EFI_ACPI_DBG2_DDI_STRUCT, AddressSize),
                },
                {
                    {
                    EFI_ACPI_6_1_SYSTEM_MEMORY,
                    32,
                    0,
                    EFI_ACPI_6_1_BYTE,
                    //0x400094080000/*FixedPcdGet64 (PcdSerialDbgRegisterBase)*/
                    0x94080000L/*FixedPcdGet64 (PcdSerialDbgRegisterBase)*/
                    }
                },
            {
                UART_LENGTH
            },
            NAMESPACE_STRING
            }
        }
    };
    switch (midr & 0xFFFFFFFF) {
        case 0x481fd010:
            // Hisilicon Hi1620, use PL011 at 0x94080000 (default)
            break;
        default:
            printf("install_dbg2: unknown midr_el1 %016lx, cannot set dbg2\n", midr);
            return 1;
    }

    efi_status_t ret = acpi_table->InstallAcpiTable(acpi_table, &Dbg2, sizeof(Dbg2), &table_key);
    if (EFI_SUCCESS != ret) {
        printf("failed InstallAcpiTable DBG2\n");
        return 1;
    }
    printf("DBG2 registered %d\n", table_key);

    return 0;
}

static int install_spcr (EFI_ACPI_TABLE_PROTOCOL *acpi_table) {
    uintn_t table_key;

    static const EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE Spcr = {
        ARM_ACPI_HEADER ( 0x52435053 /* EFI_ACPI_6_2_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE_SIGNATURE, "SPCR" in le */,
                        EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE,
                        0x02 /*EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE_REVISION*/),
        // UINT8                                   InterfaceType;
        0x03 /*EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE_INTERFACE_TYPE_ARM_PL011_UART*/,
        // UINT8                                   Reserved1[3];
        {
        EFI_ACPI_RESERVED_BYTE,
        EFI_ACPI_RESERVED_BYTE,
        EFI_ACPI_RESERVED_BYTE
        },
        // EFI_ACPI_6_2_GENERIC_ADDRESS_STRUCTURE  BaseAddress;
        { 0/*EFI_ACPI_5_0_SYSTEM_MEMORY*/, 32, 0, 3/*EFI_ACPI_5_0_DWORD*/, 0x94080000 }/*ARM_GAS32 (FixedPcdGet64 (PcdSerialRegisterBase))*/,
        // UINT8                                   InterruptType;
        0x8 /*EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE_INTERRUPT_TYPE_GIC*/,
        // UINT8                                   Irq;
        0,                                         // Not used on ARM
        // UINT32                                  GlobalSystemInterrupt;
        141,
        // UINT8                                   BaudRate;
        7/*EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE_BAUD_RATE_115200*/,
        // UINT8                                   Parity;
        0/*EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE_PARITY_NO_PARITY*/,
        // UINT8                                   StopBits;
        1/*EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE_STOP_BITS_1*/,
        // UINT8                                   FlowControl;
        0/*SPCR_FLOW_CONTROL_NONE*/,
        // UINT8                                   TerminalType;
        3 /*EFI_ACPI_SERIAL_PORT_CONSOLE_REDIRECTION_TABLE_TERMINAL_TYPE_ANSI*/,
        // UINT8                                   Reserved2;
        EFI_ACPI_RESERVED_BYTE,
        // UINT16                                  PciDeviceId;
        0xFFFF,
        // UINT16                                  PciVendorId;
        0xFFFF,
        // UINT8                                   PciBusNumber;
        0x00,
        // UINT8                                   PciDeviceNumber;
        0x00,
        // UINT8                                   PciFunctionNumber;
        0x00,
        // UINT32                                  PciFlags;
        0x00000000,
        // UINT8                                   PciSegment;
        0x00,
        // UINT32                                  Reserved3;
        EFI_ACPI_RESERVED_DWORD
    };
    switch (midr & 0xFFFFFFFF) {
        case 0x481fd010:
            // Hisilicon Hi1620, use PL011 at 0x94080000 (default)
            break;
        default:
            printf("install_dbg2: unknown midr_el1 %016lx, cannot set dbg2\n", midr);
            return 1;
    }

    efi_status_t ret = acpi_table->InstallAcpiTable(acpi_table, &Spcr, sizeof(Spcr), &table_key);
    if (EFI_SUCCESS != ret) {
        printf("failed InstallAcpiTable SPCR\n");
        return 1;
    }
    printf("SPCR registered %d\n", table_key);
    return 0;
}

static int uinstall_pcct(EFI_ACPI_TABLE_PROTOCOL *acpi_table, EFI_ACPI_SDT_PROTOCOL *acpi_sdt) {
    efi_status_t ret;
    EFI_ACPI_SDT_HEADER *pTable = NULL;
    EFI_ACPI_TABLE_VERSION dummy;
    uintn_t key;
    char sign[5] = { 0 };
    for (int i = 0; i < 256; i++) {
        ret = acpi_sdt->GetAcpiTable(i, &pTable, &dummy, &key);
        if (EFI_SUCCESS != ret) {
            printf("not found %d\n", i);
            break;
        }
        memcpy(sign, &pTable->Signature, 4);
        printf("found \"%s\" at %d\n", sign, i);

        if (pTable->Signature == 0x54434350 /* PCCT */) {
            printf("uninstall PCCT at %d\n", i);

            // pTable->Signature = 0x584d454f;

            ret = acpi_table->UninstallAcpiTable(acpi_table, key);
            if (EFI_SUCCESS != ret) {
                printf("failed UninstallAcpiTable PCCT\n");
                return 1;
            }
            break;
        }
    }
    return 0;
}

static int set_fhd(efi_gop_t *gop) {
    efi_status_t ret;

    uint64_t max_pixels = 0, max_prefered_pixels = 0;
    uintn_t isiz;
    efi_gop_mode_info_t *info;
    intn_t max_mode = -1, prefered_mode = -1;
    for (intn_t try_mode = gop->Mode->MaxMode - 1; try_mode >= 0; try_mode--) {
        info = NULL;
        isiz = sizeof(efi_gop_mode_info_t);
        ret = gop->QueryMode(gop, try_mode, &isiz, &info);
        if (EFI_ERROR(ret) || info->PixelFormat > PixelBitMask) {
            goto next;
        }

        if (
            (info->HorizontalResolution == 3840 && info->VerticalResolution == 2160 ) ||
            (info->HorizontalResolution == 2560 && info->VerticalResolution == 1600 ) ||
            (info->HorizontalResolution == 2560 && info->VerticalResolution == 1440 ) ||
            (info->HorizontalResolution == 2240 && info->VerticalResolution == 1400 ) ||
            (info->HorizontalResolution == 1920 && info->VerticalResolution == 1080 ) ||
            (info->HorizontalResolution == 1280 && info->VerticalResolution == 720 ) ||
            0
        ) {
            // prefered
            if (info->VerticalResolution * info->HorizontalResolution > max_prefered_pixels) {
                max_prefered_pixels = info->VerticalResolution * info->HorizontalResolution;
                prefered_mode = try_mode;
            }
        }

        if (info->VerticalResolution * info->HorizontalResolution <= max_pixels){
            // smaller than previous, skip
            goto next;
        }

        max_pixels = info->VerticalResolution * info->HorizontalResolution;
        max_mode = try_mode;
next:
        if (info) {
            BS->FreePool(info);
        }
    }

    intn_t final_mode = prefered_mode != -1 ? prefered_mode : max_mode;
    if (final_mode < 0) {
        fprintf(stderr, "set_fhd: no valid video mode found\n");
        return 1;
    }

    printf(
        "set_fhd: setting to mode %d\n",
        final_mode
    );
    ret = gop->SetMode(gop, final_mode);
    if (EFI_ERROR(ret)) {
        fprintf(stderr, "set_fhd: unable to set video mode: %d\n", ret);
        return 1;
    }
    return 0;
}

static int chainload_bootmgr() {
    efi_status_t ret;

    printf("chainload bootmgr\n");

    const char_t *try_paths[] = {
        "\\EFI\\Microsoft\\Boot\\bootmgfw.efi",
        "\\EFI\\Microsoft\\Boot\\cdboot_noprompt.efi",
        "\\EFI\\Microsoft\\Boot\\bootmgr.efi",
        NULL
    };

    FILE *dummy;
    int i = 0;
    for (; try_paths[i] != NULL; i++) {
        dummy = fopen(try_paths[i], "*");
        if (dummy) {
            fclose(dummy);
            break;
        }
    }

    if (!dummy) {
        printf("failed to find bootmgfw.efi, cannot chainload\n");
        return 1;
    }

    efi_handle_t handle;
    wchar_t wpath[64];
    mbstowcs(wpath, try_paths[i], 64);

    const efi_guid_t dpftpGuid = EFI_DEVICE_PATH_FROM_TEXT_PROTOCOL_GUID;
    EFI_DEVICE_PATH_FROM_TEXT_PROTOCOL *dpftp;
    ret = BS->LocateProtocol((void*)&dpftpGuid, NULL, (void**)&dpftp);
    if (EFI_SUCCESS != ret) {
        printf("failed LocateProtocol EFI_DEVICE_PATH_FROM_TEXT_PROTOCOL: %d\n", ret);
        return 1;
    }

    const efi_guid_t dpttpGuid = EFI_DEVICE_PATH_TO_TEXT_PROTOCOL_GUID;
    EFI_DEVICE_PATH_TO_TEXT_PROTOCOL *dpttp;
    ret = BS->LocateProtocol((void*)&dpttpGuid, NULL, (void**)&dpttp);
    if (EFI_SUCCESS != ret) {
        printf("failed LocateProtocol EFI_DEVICE_PATH_TO_TEXT_PROTOCOL: %d\n", ret);
        return 1;
    }

    const efi_guid_t dpupGuid = EFI_DEVICE_PATH_UTILITIES_PROTOCOL_GUID;
    EFI_DEVICE_PATH_UTILITIES_PROTOCOL *dpup;
    ret = BS->LocateProtocol((void*)&dpupGuid, NULL, (void**)&dpup);
    if (EFI_SUCCESS != ret) {
        printf("failed LocateProtocol EFI_DEVICE_PATH_UTILITIES_PROTOCOL: %d\n", ret);
        return 1;
    }

    char buf[64];

    EFI_DEVICE_PATH_PROTOCOL *dev_node;
    const efi_guid_t dppGuid = EFI_DEVICE_PATH_PROTOCOL_GUID;
    ret = BS->OpenProtocol(
        LIP->DeviceHandle,
        (void *)&dppGuid,
        (void **)&dev_node,
        IM,
        NULL,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL
    );
    if (EFI_SUCCESS != ret) {
        printf("failed OpenProtocol: %d\n", ret);
        return 1;
    }
    // wcstombs(buf, dpttp->ConvertDeviceNodeToText(dev_node, 0, 0), 64);
    // printf("cao %s\n", buf);

    EFI_DEVICE_PATH_PROTOCOL *dev_path = dpftp->ConvertTextToDevicePath(wpath);
    if (!dev_path) {
        printf("failed ConvertTextToDevicePath\n");
        return 1;
    }
    // wcstombs(buf, dpttp->ConvertDevicePathToText(dev_path, 0, 0), 64);
    // printf("cao2 %s\n", buf);

    dev_path = dpup->AppendDevicePath(dev_node, dev_path);
    if (!dev_path) {
        printf("failed AppendDevicePath\n");
        return 1;
    }
    wcstombs(buf, dpttp->ConvertDevicePathToText(dev_path, 0, 0), 64);
    printf("load %s\n", buf);

    ret = BS->LoadImage(0, IM, (void*)dev_path, NULL, 0, &handle);
    if (EFI_SUCCESS != ret) {
        printf("failed LoadImage %s: %d\n", try_paths[i], ret);
        return 1;
    }

    printf("start %s\n", try_paths[i]);
    ret = BS->StartImage(handle, NULL, NULL);
    if (EFI_SUCCESS != ret) {
        printf("failed StartImage %s: %d\n", try_paths[i], ret);
        return 1;
    }

    return 0;
}

// from util-linux
static char *dmi_string(const EFI_SMBIOS_TABLE_HEADER *dm, uint8_t s)
{
	char *bp = (char *)dm;

	if (!s || !bp)
		return NULL;

	bp += dm->Length;
	while (s > 1 && *bp) {
		bp += strlen(bp);
		bp++;
		s--;
	}

	return !*bp ? NULL : bp;
}

int main(int argc, char **argv) {
    if (argc > 1 && (!strcmp(argv[1], "--licenses") || !strcmp(argv[1], "-L"))) {
        print_licenses();
        return 0;
    }

    efi_status_t ret;
    efi_gop_t *gop = NULL;
    EFI_ACPI_TABLE_PROTOCOL *acpi_table = NULL;
    EFI_ACPI_SDT_PROTOCOL *acpi_sdt = NULL;
    EFI_SMBIOS_PROTOCOL *smbios = NULL;

    uint8_t cpus = 0; // up to 4 way?
    boolean_t has_pcct = 0;
    boolean_t has_spcr = 0;
    boolean_t has_dbg2 = 0;
    boolean_t is_w510 = 0;

    EFI_SMBIOS_HANDLE smbios_handle;
    EFI_SMBIOS_TYPE smbios_type;
    EFI_SMBIOS_TABLE_HEADER *smbios_table;
    const char *p_str;

    efi_configuration_table_t *p_table;
    EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER *rsdp;
    EFI_ACPI_SDT_HEADER *xsdt, **sdt;

    {
        uint64_t __midr;
        asm volatile("mrs %0, midr_el1" : "=r"(__midr));
        midr = __midr;
    }

    ret = BS->LocateProtocol((void*)&gop_guid, NULL, (void**)&gop);
    if(EFI_ERROR(ret) || !gop) {
        fprintf(stderr, "failed LocateProtocol EFI_GRAPHICS_OUTPUT_PROTOCOL: %d\n", ret);
    } else {
        // this will clear console, so do at first
        if (!gop) {
            yprintf("Set Resolution: SKIPPED, cannot get GOP\n");
        } else {
            if (set_fhd(gop)) {
                rprintf("Set Resolution: FAILED\n");
            } else {
                gprintf("Set Resolution: OK\n");
            }
        }
    }

    // get EFI_SMBIOS_PROTOCOL
    ret = BS->LocateProtocol((void*)&smbios_guid, NULL, (void**)&smbios);
    if (EFI_SUCCESS != ret || NULL == smbios) {
        printf("failed LocateProtocol EFI_SMBIOS_PROTOCOL: %d\n", ret);
    } else {
        // get SMBIOS tables

        // type 0
        smbios_handle = 0xFFFE;
        smbios_type = 0;
        smbios_table = NULL;
        ret = smbios->GetNext(
            smbios,
            &smbios_handle,
            &smbios_type,
            &smbios_table,
            NULL
        );
        if (EFI_SUCCESS != ret || NULL == smbios_table) {
            printf("failed get dmi type 0: %d\n", ret);
        } else {
            p_str = dmi_string(smbios_table, ((SMBIOS_TABLE_TYPE0 *) smbios_table)->Vendor);
            printf("BIOS Vendor: %s\n", p_str);
            printf("BIOS Version: %s\n", dmi_string(smbios_table, ((SMBIOS_TABLE_TYPE0 *) smbios_table)->BiosVersion));
            printf("BIOS Release Date: %s\n", dmi_string(smbios_table, ((SMBIOS_TABLE_TYPE0 *) smbios_table)->BiosReleaseDate));
        }

        // type 1
        smbios_handle = 0xFFFE;
        smbios_type = 1;
        smbios_table = NULL;
        ret = smbios->GetNext(
            smbios,
            &smbios_handle,
            &smbios_type,
            &smbios_table,
            NULL
        );
        if (EFI_SUCCESS != ret || NULL == smbios_table) {
            printf("failed get dmi type 1: %d\n", ret);
        } else {
            printf("System Manufacturer: %s\n", dmi_string(smbios_table, ((SMBIOS_TABLE_TYPE1 *) smbios_table)->Manufacturer));
            p_str = dmi_string(smbios_table, ((SMBIOS_TABLE_TYPE1 *) smbios_table)->ProductName);
            printf("System Product Name: %s\n", p_str);
            if (p_str && (
                memmem(p_str, strlen(p_str), "W510", 4) ||
                memmem(p_str, strlen(p_str), "PGU-WBY0", 8)
            )) {
                is_w510 = 1;
            }
        }

        // type 4
        smbios_handle = 0xFFFE;
        smbios_type = 4;
        while (1) {
            smbios_table = NULL;
            ret = smbios->GetNext(
                smbios,
                &smbios_handle,
                &smbios_type,
                &smbios_table,
                NULL
            );
            if (smbios_handle == 0xFFFE) {
                break;
            }
            if (EFI_SUCCESS != ret || NULL == smbios_table) {
                printf("failed dmi type 4: %d\n", ret);
                break;
            } else {
                cpus++;
            }
        }
    }

    for (uintn_t i = 0; i < ST->NumberOfTableEntries; i++) {
        p_table = &ST->ConfigurationTable[i];
        if (
            memcmp(&p_table->VendorGuid, &acpi_guid, sizeof(acpi_guid)) &&
            memcmp(&p_table->VendorGuid, &acpi2_guid, sizeof(acpi2_guid))
        ) {
            //printf("not acpi %d\n", i);
            continue;
        }

        if (memcmp("RSD PTR ", (void *)(p_table->VendorTable), 8)) {
            continue;
        }

        rsdp = (void *)(p_table->VendorTable);
        printf("Version: %d  OEM ID: \"%s\"\n", (int)(rsdp->Revision), rsdp->OemId);
        if (rsdp->Revision < EFI_ACPI_2_0_ROOT_SYSTEM_DESCRIPTION_POINTER_REVISION) {
            printf("No XSDT table found.\n");
            continue;
        }

        xsdt = (void *)(rsdp->XsdtAddress);
        if (memcmp("XSDT", (char *)(&xsdt->Signature), 4)) {
            char bufSig[sizeof(xsdt->Signature) + 1] = {0};
            memcpy(bufSig, &xsdt->Signature, sizeof(xsdt->Signature));
            printf("ERROR: Invalid XSDT table found: \"%s\".\n", bufSig);
            continue;
        }

        sdt = (void*)&xsdt[1];
        if (xsdt->Length < sizeof(*xsdt)) {
            printf("ERROR: Invalid XSDT table length: %d.\n", xsdt->Length);
            continue;
        }
        for (uintn_t j = 0; j < (xsdt->Length - sizeof(*xsdt)) / 8; j++) {
            char bufSig[sizeof(sdt[0]->Signature) + 1] = {0};
            char bufOid[sizeof(sdt[0]->OemId) + 1] = {0};
            char bufOtid[sizeof(sdt[0]->OemTableId) + 1] = {0};
            memcpy(bufSig, &sdt[j]->Signature, sizeof(sdt[0]->Signature));
            memcpy(bufOid, sdt[j]->OemId, sizeof(sdt[0]->OemId));
            memcpy(bufOtid, sdt[j]->OemTableId, sizeof(sdt[0]->OemTableId));
            //printf("sign: \"%s\", oemid: \"%s\", oemtabid: \"%s\", version: %d\n", bufSig, bufOid, bufOtid, (uintn_t)sdt[j]->Revision);

            switch (sdt[j]->Signature) {
            case 0x54434350: /* PCCT */
                has_pcct = 1;
                break;
            case 0x32474244: /* DBG2 */
                has_dbg2 = 1;
                break;
            case 0x52435053: /* SPCR */
                has_spcr = 1;
                break;
            }
        }
    }

    // get EFI_ACPI_TABLE_PROTOCOL
    ret = BS->LocateProtocol((void*)&acpi_proto_guid, NULL, (void**)&acpi_table);
    if (EFI_SUCCESS != ret || NULL == acpi_table) {
        printf("failed LocateProtocol EFI_ACPI_TABLE_PROTOCOL: %d\n", ret);
    }

    // get EFI_ACPI_SDT_PROTOCOL
    ret = BS->LocateProtocol((void*)&acpi_sdt_guid, NULL, (void **)&acpi_sdt);
    if (EFI_SUCCESS != ret || NULL == acpi_sdt) {
        printf("failed LocateProtocol EFI_ACPI_SDT_PROTOCOL: %d\n", ret);
    }

    brprintf("Start patching\n");

    brprintf("(*) Repair UEFI memory map hole\n");
    {
        int mm_ret = fix_memory_map_hole();
        if (mm_ret == 2) {
            yprintf("SKIPPED, stack already covered\n");
        } else if (mm_ret != 0) {
            rprintf("FAILED\n");
        } else {
            gprintf("OK\n");
        }
    }

    brprintf("(Windows) Uninstall PCCT\n");
    // Always uninstall PCCT: the firmware PCCT table is malformed and crashes
    // Windows regardless of CPU count.
    (void)cpus;
    if (!has_pcct) {
        yprintf("SKIPPED, not exist\n");
    } else if (!acpi_table) {
        yprintf("SKIPPED, cannot get ACPI Protocol\n");
    } else if (!acpi_sdt) {
        yprintf("SKIPPED, cannot get ACPI SDT Protocol\n");
    } else {
        if (uinstall_pcct(acpi_table, acpi_sdt)) {
            rprintf("FAILED\n");
        } else {
            gprintf("OK\n");
        }
    }

    brprintf("(Windows) Add DBG2\n");
    if (has_dbg2) {
        yprintf("SKIPPED, already have DBG2\n");
    } else if (is_w510) {
        yprintf("SKIPPED, not work for W510\n");
    } else if (!acpi_table) {
        yprintf("SKIPPED, cannot get ACPI Protocol\n");
    } else {
        if (install_dbg2(acpi_table)) {
            rprintf("FAILED\n");
        } else {
            gprintf("OK\n");
        }
    }

    brprintf("(Windows) Add SPCR\n");
    if (has_spcr) {
        yprintf("SKIPPED, already have SPCR\n");
    } else if (is_w510) {
        yprintf("SKIPPED, not work for W510\n");
    }  else if (!acpi_table) {
        yprintf("SKIPPED, cannot get ACPI Protocol\n");
    } else {
        if (install_spcr(acpi_table)) {
            rprintf("FAILED\n");
        } else {
            gprintf("OK\n");
        }
    }

    brprintf("(*) DSDT fixes\n");
    if (!acpi_table) {
        yprintf("SKIPPED, cannot get ACPI Protocol\n");
    } else {
        if (fix_dsdt(acpi_table)) {
            rprintf("FAILED\n");
        } else {
            gprintf("OK\n");
        }
    }

    // chainload
    if (argc == 0 || (argc > 1 && !strcmp(argv[1], "chainload"))) {
        chainload_bootmgr();
    } else {
        printf("done\n");
    }

    return 0;
}
