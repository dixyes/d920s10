# Supported UEFI & ACPI Fixes

All fixes are registered in a flat static table and executed in ascending `(phase, priority)` order. Each fix probes runtime hardware/firmware state (`MIDR_EL1`, SMBIOS, UEFI protocols, HOBs, ACPI tables) before deciding whether to apply or skip.

## Fix Modules

| Name | Phase (`id`) | Priority | Scope | Summary |
| --- | --- | --- | --- | --- |
| `gop` | `early-display` (`10`) | `10` | Generic UEFI | Selects GOP display resolution (`auto` prefers highest 16:9/16:10 up to 4K; supports explicit `WxH` or `off`) |
| `memmap` | `memory` (`20`) | `10` | Generic UEFI | Repairs undeclared RAM holes covering the active UEFI stack in `GetMemoryMap()` via DXE GCD services |
| `hi1620-pcct` | `acpi-tables` (`30`) | `10` | Hi1620 (`MIDR 0x481fd010`) | Uninstalls malformed firmware `PCCT` table(s) |
| `hi1620-serial` | `acpi-tables` (`30`) | `20` | Hi1620 (except W510) | Installs `DBG2` and `SPCR` tables for PL011 UART0 (`0x94080000`, `DWORD` access, GIC GSI `141`) |
| `d3000-pcct` | `acpi-tables` (`30`) | `10` | Phytium D3000 (`MIDR 0x70xx862x`) | Uninstalls firmware `PCCT` table(s) whose normal-cacheable shared-memory mapping conflicts with `TZ00._TMP` |
| `d3000-dbg2` | `acpi-tables` (`30`) | `20` | Phytium D3000 | Rewrites `DBG2` PL011 (`0x28008000`) namespace string from `\_SB_.COM0` to `\_SB_.UAR0` |
| `d3000-tzcrt` | `acpi-tables` (`30`) | `30` | Phytium D3000 (KunlunTech BIOS) | Repairs invalid `TZ00` critical trip temperature (`ZCRT`) in volatile `FeatureConfigVar` (default `105` °C, configurable via `--d3000-crt`) |
| `dsdt-missing-hid` | `dsdt-collect` (`40`) | `10` | Generic ACPI | Scans DSDT via uACPI for `Device` nodes lacking both `_HID` and `_ADR` and maps known `_CID` devices (`SC16IS750` -> `DIXY0101`, `RX8900` -> `DIXY0102`) via an ordered callback table |
| `hi1620-ddrc` | `dsdt-collect` (`40`) | `20` | Hi1620 (`MIDR 0x481fd010`) | Reads the Hi1620 memory map HOB to find online DDR channels and disables offline `HISI0233` DDRC devices via `Name(_STA, Zero)` |
| `hi1620-nic-subctrl` | `dsdt-collect` (`40`) | `30` | Hi1620 (`MIDR 0x481fd010`) | Injects `\_SB.NSBC` (`_HID = DIXY9201`, `_CRS = 0x1_4807_0000..0x1_4807_FFFF`) into the combined SSDT for runtime `NIC_PLL1` control |
| `ssdt-commit` | `dsdt-commit` (`50`) | `10` | Generic ACPI | Serializes all queued DSDT overrides and synthetic devices into a single deduplicated `SSDT`, installs it via `EFI_ACPI_TABLE_PROTOCOL`, and releases uACPI + its TLSF arena |

## Details & Board Quirks

### `memmap` (Undeclared RAM Hole)
Some OEM firmwares (notably D920L11 Byosoft BIOS) emit overlapping PEI `EFI_RESOURCE_SYSTEM_MEMORY` HOBs that cause `DxeCore` to reject a lower RAM window from GCD, leaving the active UEFI stack and page tables outside `GetMemoryMap()`.
- `memmap` only acts when the current stack address is missing from `GetMemoryMap()` and the enclosing gap is fully backed by an `EFI_RESOURCE_SYSTEM_MEMORY` HOB.
- It walks every GCD descriptor covering the gap, repairs each `EfiGcdMemoryTypeNonExistent` sub-range under `TPL_NOTIFY` (`FreeMemorySpace` if owned -> `AddMemorySpace` -> `AllocatePages(AllocateAddress, EfiBootServicesData)`), and re-reads `GetMemoryMap()` to verify coverage.

### `hi1620-pcct`
Uninstalls all `PCCT` tables present on Hi1620 regardless of CPU count; malformed firmware `PCCT` tables crash Windows ACPI initialization.

### `hi1620-serial`
- Installs `DBG2` and `SPCR` if absent, using `DWORD` (`AccessSize = 3`) for Hi1620 PL011 MMIO registers at `0x94080000`.
- Automatically skipped on W510 (`SMBIOS` product containing `W510` or `PGU-WBY0`), where serial tables cause issues.

### `d3000-pcct`
Uninstalls `PCCT` on Phytium D3000. Windows maps the `PCCT` shared memory region (`0x36D05C00`) as Normal Write-Back Cacheable, poisoning the 4 KiB page (`0x36D05000`) shared with `TZ00._TMP` (`0x36D05B50`) and causing a synchronous external abort (`WHEA_UNCORRECTABLE_ERROR`) when ACPI reads CPU temperature.

### `d3000-dbg2`
Replaces `DBG2` when it contains an ARM PL011 entry at `0x28008000` with namespace string `\_SB_.COM0`, patching it to `\_SB_.UAR0` so Windows kernel debugger serial ownership matches the DSDT device name. Leaves `SPCR` untouched (managed by BIOS Setup).

### `d3000-tzcrt`
KunlunTech D3000 firmware copies `FeatureConfigVar` (GUID `067130aa-3678-11ee-8a78-ab8010db2b5f`, size `0x4d`) byte `0x27` into `\_SB.TZ00.ZCRT` during `ExitBootServices()` without range checking; when left at `0` °C, Windows triggers an immediate thermal S5 shutdown at boot.
- By default, `d3000-tzcrt` updates byte `0x27` to `105` °C only if the current value is outside `50..150` °C.
- Passing `--d3000-crt=<50..150>` forces byte `0x27` to the requested value (skipping only if it already matches).
- Preserves the variable's existing attributes (no NVRAM flash write when volatile).

### `dsdt-missing-hid`, `hi1620-ddrc` & `hi1620-nic-subctrl` (`ssdt-commit`)
- All DSDT/SSDT collectors share a single lazily initialized uACPI namespace and a single `ssdt_builder_t`, emitting one combined `SSDT` with deduplicated `If (Zero) { External(...) }` declarations.
- `dsdt-missing-hid` does not auto-assign sequential `_HID`s; every `_HID` is explicitly allocated in `DIXY_ACPI_HID_REGISTRY.md` (`include/acpi/dixy_hid.h`) and selected via an ordered matcher callback array (`known_cid_matcher` maps `SC16IS750` -> `DIXY0101` and `RX8900` -> `DIXY0102`). Any unmatched device lacking `_HID`/`_ADR` is logged with its full path and `_CID` list while the walk continues exhaustively, and the fix returns `FAILED` (matched devices remain queued unless `--strict` aborts `ssdt-commit`).
- Before queuing `Name(_STA, Zero)` for an offline `HISI0233` DDRC, `hi1620-ddrc` checks whether the device node already defines a `_STA` child object in the DSDT; if a non-zero `_STA` already exists, it logs a warning and skips overriding that node to prevent `AE_ALREADY_EXISTS` namespace load errors.
- Disabling offline DDRCs prevents Linux `hisi_ddrc_pmu` hangs (equivalent to `initcall_blacklist=hisi_ddrc_pmu_module_init`) and avoids probing unpopulated controllers.
- `hi1620-nic-subctrl` exposes the Hi1620 `NIC_SUBCTRL` register block (`PA 0x1_4807_0000`, 64 KiB) as `\_SB.NSBC` (`_HID = "DIXY9201"`, `_UID = 0`, `_STA = 0x0F`, `QWordMemory` `ResourceConsumer`/`PosDecode`/`MinFixed`/`MaxFixed`/`NonCacheable`/`ReadWrite`) so a runtime OS driver (`a222pll.sys`) can manage `NIC_PLL1` 1G/2G switching for 25GbE. It does not touch `NIC_PLL1` in UEFI, is enabled by default on Hi1620 (skipped on other platforms), and skips idempotently if `\_SB.NSBC` or `_HID == "DIXY9201"` is already present in the namespace.
