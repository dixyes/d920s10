# Hi1620 25GbE `NIC_PLL1` & `acpifix` / `patch_ncl` Design

> Status: **Implemented**
> Scope: `d920s10` (`acpifix.efi`, `patch_ncl`, `hisispi.efi`)
> Companion Windows driver design: [`a222-agent-docs/A222PLL_DESIGN.md`](../../a222-agent-docs/A222PLL_DESIGN.md)

---

## 1. Prerequisite: `dsdt-missing-hid` Callback Refactor & Vendor ID Allocation

Before adding synthetic ACPI devices (such as `a222pll`'s `NSBC`), the existing `dsdt-missing-hid` auto-allocation (`DIXY0001`, `DIXY0002`, ...) must be removed so synthetic `_HID` numbering is explicit, stable across boards, and globally collision-free.

### 1.1 Vendor ID Namespace (`DIXY`)
- Do **not** allocate arbitrary product numbers inside third-party namespaces (`HISI`, `NXP`, `SECC`), since those vendors may ship colliding IDs in the future.
- All fixed synthetic `_HID`s follow the workspace-wide registry [`DIXY_ACPI_HID_REGISTRY.md`](../../DIXY_ACPI_HID_REGISTRY.md) using the single-macro prefix `DIXY`:
  - `DIXY0001..00FF`: reserved (unassigned; `DIXY0001` stays free)
  - `DIXY0101`: `SC16IS750` (NXP I2C/SPI UART bridge; `COM1` & `COM2`)
  - `DIXY0102`: `RX8900` (Epson I2C RTC; `RTC0`)
  - `DIXY9201`: Hi1620 `NIC_SUBCTRL` (`\_SB.NSBC`, bound by `a222pll.sys`)
  - `DIXYF001..F0FF`: test-only fixtures (`test_dsdt_ssdt.c`)

### 1.2 `ssdt_builder` Change
- Remove `next_auto_hid` from `ssdt_builder_t` (`include/acpi/ssdt_builder.h`, `src/acpi/ssdt_builder.c`).
- `ssdt_builder_add_hid()` requires a non-NULL, non-empty `hid` string; passing `NULL` returns `AML_ERR_INVALID_ARG`.
- Update `tests/test_dsdt_ssdt.c` accordingly.

### 1.3 `dsdt-missing-hid` Callback Array Architecture
Replace the unconditional `ssdt_builder_add_hid(..., NULL)` in `src/fixes/fix_dsdt_missing_hid.c` with an ordered array of matcher callbacks:

```c
typedef enum {
    MISSING_HID_CONTINUE = 0,     /* Not matched; try next callback */
    MISSING_HID_ASSIGN_HID,       /* Queue Scope(path) { Name(_HID, *out_hid) } */
    MISSING_HID_IGNORE_SKIP,      /* Explicitly leave node untouched (no error) */
    MISSING_HID_DELETE,           /* Reserved for future DSDT deletion/disable; currently returns error (UNSUPPORTED) */
} missing_hid_action_t;

typedef struct {
    uacpi_namespace_node            *node;
    const uacpi_namespace_node_info *info;
    const char                      *full_path;
} missing_hid_device_t;

typedef missing_hid_action_t (*missing_hid_matcher_fn)(
    const missing_hid_device_t *dev,
    const char **out_hid
);
```

- **Registered matchers (v1)**: Only `known_cid_matcher`:
  - Checks `dev->info->flags & UACPI_NS_NODE_INFO_HAS_CID` and iterates `dev->info->cid.ids[0 .. num_ids - 1]`.
  - Matches against a static `{ cid, hid }` table (per [`DIXY_ACPI_HID_REGISTRY.md`](../../DIXY_ACPI_HID_REGISTRY.md)):
    - `"SC16IS750"` -> `"DIXY0101"` (shared by `\_SB.I2C0.COM1` and `\_SB.SPI0.COM2`)
    - `"RX8900"` -> `"DIXY0102"` (`\_SB.I2C4.RTC0`)
  - Returns `MISSING_HID_ASSIGN_HID` on match, else `MISSING_HID_CONTINUE`.
- **Exhaustive walk & error reporting**:
  - For every device missing both `_HID` and `_ADR`, evaluate matchers in order until one returns an action other than `MISSING_HID_CONTINUE`.
  - `MISSING_HID_ASSIGN_HID`: validate `*out_hid != NULL`, queue via `ssdt_builder_add_hid()`.
  - `MISSING_HID_IGNORE_SKIP`: log and continue.
  - `MISSING_HID_DELETE`: log explicit `UNSUPPORTED` error, mark `failed = true`, and continue walking.
  - **Unmatched (fell off end of array)**: log error with full ACPI path and all `_CID` strings (or `<none>`), mark `failed = true`, and **continue scanning** the rest of the DSDT so every missing rule is reported in one run.
  - After the walk completes, return `FIX_STATUS_FAILED` if any device was unmatched or errored (matched entries queued before/after remain in `ssdt_builder` unless `--strict` aborts `ssdt-commit`).

---

## 2. Hardware Root Cause (Verified on D920L11)

On Hi1620S desktop boards (D920L11, PT620, D920S10, TK630, Hi1620s_PC, W510), UEFI SEC (`FV00`) intentionally reduces the NIC subsystem PLLs from their native 2000 MHz design frequency to 1000 MHz for desktop power saving (`"PLL0 decrease to 1Ghz"` / `"PLL1 decrease to 1Ghz"`):

- `NIC_SUBCTRL` base: `PA 0x1_4807_0000` (64 KiB, **absent from stock DSDT**, zero overlap with `SPI0`/`SFC0`/`I2C0..4`/`GPIO`/`EMMC`/`NAD`/`SCMI`).
- `NIC_PLL1` control (`PA 0x1_4807_0010`):
  - Stock desktop value: `0x04280501` (`refdiv=1`, `fbdiv=20`, `VCO=2000 MHz`, `postdiv1=2`, `postdiv2=1` -> **1000 MHz**).
  - Native 25G value: `0x04240501` (`refdiv=1`, `fbdiv=20`, `VCO=2000 MHz`, `postdiv1=1`, `postdiv2=1` -> **2000 MHz**; identical VCO).
- `MAC_CORE_CLK = NIC_PLL1 / 2`:
  - At `NIC_PLL1 = 1000 MHz`: `MAC_CORE_CLK = 500 MHz`. Sufficient for 10G PCS (`322.265625 MHz`), but too slow for 25G PCS (`805.6640625 MHz`), causing `(805.664 - 500) / 805.664 = 37.94%` errored 66b blocks (`Raw Physical BER = 6E-3`) even in pure digital parallel loopback.
  - At `NIC_PLL1 = 2000 MHz`: `MAC_CORE_CLK = 1000 MHz > 805.664 MHz`. IMP firmware (`sub_3c20`) dynamically reads `PA 0x1_4807_0010` on speed configuration (`0x0309`) and programs `10600f14/f18 = 1,000,000,000,000` (`1000 MHz`). Live D920L11 ↔ CX4-Lx 25GBASE-LR RS-FEC verified at **0 effective errors** (`Effective BER = 15E-255`, 22.47 Gbps RX in WinPE Debug).

### Official PLL1 Re-lock Sequence (from Hi1620 BL1 / SEC)

1. Verify `*(0x1_4807_0010) == 0x04280501` (or target value). Refuse unexpected VCO/divider configurations.
2. Bypass PLL1: write `0x11` to `0x1_4807_00a4`, then `0x11` to `0x1_4807_00a0` (clears bit 1 = PLL1 select, preserves PLL0/PLL4).
3. Power down PLL1 with new divider: write `0x06240501` (bit 25 = PD) to `0x1_4807_0010`.
4. Delay `>= 10 us`.
5. Power up PLL1: write `0x04240501` to `0x1_4807_0010`.
6. Poll `0x1_4807_5000` until bit 1 == 1 (expected `0x13`, timeout e.g. 10 ms).
7. Un-bypass PLL1: write `0x13` to `0x1_4807_00a0`, then `0x13` to `0x1_4807_00a4`.

---

## 3. Part 1: `acpifix.efi` — `hi1620-nic-subctrl` Module

### 3.1 Design Goals & Constraints
- **Does NOT modify `NIC_PLL1` frequency in UEFI.** Runtime frequency switching is delegated to the Windows helper driver (`a222pll.sys`), while users who want 2000 MHz from boot (e.g., Linux or Windows without `a222pll`) use `patch_ncl --nic-pll1-2g`.
- Exposes `NIC_SUBCTRL` (`0x1_4807_0000`, 64 KiB) to the OS cleanly via an injected ACPI SSDT device node so `a222pll.sys` receives the MMIO region through standard PnP resource assignment without any `_CRS` overlap with native peripherals (`SPI0`, `SFC0`, `I2C0..4`, `GPIO`, `EMMC`, `NAD`, `SCMI`).

### 3.2 Module Registration & CLI
- **Module name**: `hi1620-nic-subctrl`
- **Phase / ordering**: DSDT/SSDT collector phase (before `ssdt-commit`, alongside `hi1620-ddrc` and `dsdt-missing-hid`).
- **Default state**: **Enabled by default on Hi1620** (skipped automatically on non-Hi1620 platforms such as D3000).
  - If the OS does not have `a222pll.sys` installed, an unbound ACPI node causes no side effects and does not change hardware clocks.
  - Can be turned off via `--disable=hi1620-nic-subctrl` or selectively run via `--only=hi1620-nic-subctrl`.
- **`--dry-run` & idempotency**: `probe()` checks `boot_context_is_hi1620(ctx)` and `ctx->acpi_table != NULL` (keeping `--dry-run` free of uACPI arena allocation or DSDT OpRegion evaluation); `apply()` lazily initializes uACPI and skips idempotently (`FIX_STATUS_SKIPPED`) if `\_SB.NSBC` or `_HID == "DIXY9201"` already exists.

### 3.3 Injected SSDT Device Specification

> `_HID = "DIXY9201"` per [`DIXY_ACPI_HID_REGISTRY.md`](../../DIXY_ACPI_HID_REGISTRY.md) (`DIXY0001..00FF` remains reserved).

```asl
Scope (\_SB)
{
    Device (NSBC)
    {
        Name (_HID, "DIXY9201")
        Name (_UID, Zero)
        Name (_STA, 0x0F)
        Name (_CRS, ResourceTemplate ()
        {
            QWordMemory (
                ResourceConsumer, PosDecode, MinFixed, MaxFixed,
                NonCacheable, ReadWrite,
                0x0000000000000000, // Granularity
                0x0000000148070000, // Range Minimum (NIC_SUBCTRL)
                0x000000014807FFFF, // Range Maximum
                0x0000000000000000, // Translation Offset
                0x0000000000010000, // Length (64 KiB)
                ,, , AddressRangeMemory, TypeStatic
            )
        })
    }
}
```

### 3.4 `ssdt_builder` Extension
- Extend `ssdt_builder_t` to support adding a `Scope (\_SB) { Device (...) { ... } }` entry (clean AML emitter in `src/acpi/aml.c` + `src/acpi/ssdt_builder.c`) so `ssdt-commit` packs `hi1620-nic-subctrl` into the same combined SSDT table as `hi1620-ddrc` and `dsdt-missing-hid`.
- Add unit tests in `tests/test_dsdt_ssdt.c` verifying AML encoding, `_HID`, `QWordMemory(0x1_4807_0000, 0x10000)`, and uACPI namespace parse/load verification.

---

## 4. Part 2: `patch_ncl` & `hisispi` — Default `FV00` `NIC_PLL1` 2 GHz & Multi-Board NCL Patch

### 4.1 Firmware Boundary & Safety Analysis
- **Target ONLY unsigned `FV00`** (UEFI SEC volume, e.g., `0x800000..0x860000` on 16 MiB desktop images):
  - `FV00` `FFS[1]` (SEC `FVMAIN_SEC.Fv`) is uncompressed and has `FFS_ATTRIB_CHECKSUM = 0` (`data_checksum = 0xAA`). No BootROM signature or FFS data checksum covers this payload.
- **Do NOT touch `BL1`** (`0x000000` / `0x200000`):
  - `BL1` carries a header hash/signature (`0x2C..0x3F`). Modifying it without re-signing risks a non-bootable board.
  - `NimbusFreqHandler` (`0x15BD0` in D920L11 BL1) is not invoked during normal boot; it only runs on runtime IMU power-management mailbox requests (e.g., low-power/S3).

### 4.2 Pattern-Based Matching (No Hardcoded Offsets)
Across all 6 verified desktop Hi1620S BIOS images (`D920L11`, `PT620`, `D920S10`, `TK630`, `Hi1620s_PC`, `W510`), `FV00` contains the exact ARM64 sequence for `NIC_PLL1` (`x24 = 0x1_4807_0010`) immediately after `NIC_PLL0` (`x19 = 0x1_4807_0000`):

```asm
; Unpatched (1000 MHz, postdiv1=2)
mov  w1, #0x501              ; 0x5280a021
movk w1, #0x628, lsl #16     ; 0x72a0c501   -> patched to #0x624 (0x72a0c481)
mov  x0, x24                 ; 0xaa1803e0   (or register-agnostic match on xN != x19)
bl   MmioWrite32             ; 0x94xxxxxx
mov  x0, #1                  ; 0xd2800020
bl   MicroSecondDelay        ; 0x94xxxxxx
mov  w1, #0x501              ; 0x5280a021
movk w1, #0x428, lsl #16     ; 0x72a08501   -> patched to #0x424 (0x72a08481)
mov  x0, x24                 ; 0xaa1803e0   (must match same xN as above)
bl   MmioWrite32             ; 0x94xxxxxx
```

**Strict structural anchors required before patching** (to avoid ever mispatching `PLL0` or unrelated code):
1. Locate an uncompressed `_FVH` volume inside the image (scan `0x800000..end` on 64 KiB boundaries; note W510 has dual FV copies at `0x800000` and `0xC00000` — inspect and patch every matching FV consistently!).
2. Within the same function window (`<= 256` bytes), verify the preceding **`PLL0` sequence** (`0x06280501` -> delay -> `0x04280501` on a *different* base register `xM != xN`) AND the following **`0x04280601` (1200 MHz IO PLL)** sequence (`mov w1, #0x601; movk w1, #0x628, lsl #16` -> `0x428`), proving unambiguously that the middle `0x06280501 -> 0x04280501` pair is **`NIC_PLL1`** (`0x1_4807_0010`) and NOT `NIC_PLL0` (`0x1_4807_0000`).
3. Verify the enclosing FFS header checksum, `State` (`EFI_FILE_DATA_VALID` set and `EFI_FILE_DELETED` clear), `FFS_ATTRIB_CHECKSUM == 0`, and `ffs[17] == 0xAA` (`FFS_FIXED_CHECKSUM`); refuse if checksum-protected, compressed, or unrecognized.
4. Detect already-patched state (`#0x624` / `#0x424` at the exact same anchored `NIC_PLL1` slot) cleanly for idempotent re-runs and `--verify`.
5. Note: `NIC_PLL0` (`0x1_4807_0000`) is intentionally **left untouched at 1000 MHz** (verified unnecessary for 25G; minimizes power/thermal delta).

### 4.3 CLI Semantics (`patch_ncl` & `hisispi`)

Supported NCL Fiber profiles:
- **D920L11 / PT620**: Port 0 (`0x00d0`, MAC 0) Fiber `0x0003` -> `0x0007`, SerDes `eq_mode[0]` (`0x0ba0`) -> `PER_PORT`, MAC 0 SFP entries `[11..17]` + `[23]`.
- **D920S10 / TK630 / Hi1620s_PC**: Port 1 (`0x00f0`, MAC 2) Fiber `0x0001` -> `0x0007` (Port 0 Copper untouched), SerDes `eq_mode[2]` (`0x0ba8`) -> `PER_PORT`, MAC 2 SFP (`0x1368`, hdr `0x00000011`) entries `[11..17]` + `[18..21]` + `[23]`.
- **Entry `[11]` (25GBASE-CR passive copper DAC)**: Uses AN OFF (`02 05 01 00 EC 00 00 00`, `f0=0x02`, `spd_def=0x05`, `fec_def=0x01`, `speed_mask=0x000000EC`), matching all unwiped stock Huawei MAC SFP tables and verified live on D920S10 + Mellanox CX4-Lx 3m 25G passive DAC at 0 effective errors. Legacy images previously patched with AN ON (`01 05 01 00 FC 01 00 00`) are recognized as cleanly upgradeable (`--verify` returns `1`; re-running `patch_ncl` / `hisispi.efi patch-ncl` updates only entry `[11]`, 3 bytes per slot).
- **D920S10 / TK630 / Hi1620s_PC CGE-stubbed IMP `10.01.10T13` (`0x400000..0x450000`, 320 KiB)**: Stock S10/TK630/Hi1620s_PC BIOS images ship IMP `10.01.10T13` (`0x44ffe0` = `"10.01.10T13\0"`) where all CGE (10G/25G+) functions are compiled out as empty stubs (`movs r0, #0; bx lr` at `0x40d50c`: `00 20 70 47 fc e7 00 bf 00 20 70 47`). `patch_ncl` (on full images/slices covering `0x400000..0x450000`) and `hisispi.efi patch-ncl` (via a 44-byte read-only SPI probe) detect this signature and emit an actionable `WARNING` without modifying `0x400000..0x450000` or failing `--verify`. Bringing up 10G/25G on D920S10/TK630/Hi1620s_PC requires replacing the 320 KiB IMP region with D920L11 IMP `10.02.11T51` (`0x44ffe0` = `"10.02.11T51\0"`, full CGE + GPIO SFP support) via `hisispi.efi write --offset 0x400000 -i imp_l11.bin --backup imp_orig.bin --i-am-really-sure-this-can-brick-my-board`.

| Invocation | NCL Partition | `FV00` `NIC_PLL1` | Behavior on unsupported NCL (e.g. Copper-only W510) |
| --- | --- | --- | --- |
| `patch_ncl in out` (default; alias `--nic-pll1-2g`) | Patch 25G if L11 or S10 Fiber NCL present | Patch to 2000 MHz | Warns/skips NCL, patches `FV00` only |
| `patch_ncl --no-pll1 in out` (alias `--ncl-only`) | Patch 25G (L11 or S10) | Untouched | Fails |
| `patch_ncl --pll1-only in out` | Untouched (even on L11/S10) | Patch to 2000 MHz | Patches `FV00` only |
| `patch_ncl --verify in` (default; alias `--nic-pll1-2g`) | Verify 25G (if L11 or S10 Fiber NCL) | Verify 2000 MHz | Verifies `FV00` 2000 MHz |
| `patch_ncl --verify --no-pll1 in` | Verify 25G (L11 or S10) | Not checked | Fails (`exit 2`) |
| `patch_ncl --verify --pll1-only in` | Not checked | Verify 2000 MHz | Verifies `FV00` 2000 MHz |

- Mutual exclusion: `--no-pll1` + `--pll1-only`, `--no-pll1` + `--nic-pll1-2g`, `--nic-pll1-2g` + `--pll1-only`, and `--default-speed-25g` (alias `--set-default-25g`) + `--pll1-only` are rejected with usage errors. When combined with `--verify` (and not `--pll1-only`), `--default-speed-25g` additionally verifies target port `default_speed == 0x02`.
- `hisispi.efi`: `patch-ncl` defaults to reading `[0x480000, 0x1000000)` to patch/verify both supported Fiber NCL and `FV00` `NIC_PLL1` (flashing **only the modified 64 KiB erase blocks** with read-back verify); `--no-pll1` (`--ncl-only`) reads only the 256 KiB NCL region `[0x480000, 0x4C0000)`, and `--pll1-only` reads `[0x800000, 0x1000000)`.

### 4.4 Verification Summary
- Offline unit tests in `tests/test_patch_ncl.c` and `tests/test_hisispi.c` against synthetic fixtures + real BIOS regression checks across all verified Hi1620 desktop BIOSes (`D920L11`, `PT620`, `D920S10`, `TK630`, `Hi1620s_PC`, `W510` dual-FV):
  - Confirm exact byte diff is strictly 14 bytes/slot (56 bytes for 4 L11 slots) or 17 bytes (1 S10 slot) for NCL (with entry `[11]` AN OFF `02 05 01 00 EC 00 00 00`), 3 bytes/slot when upgrading legacy AN-ON `[11]` -> AN-OFF `[11]`, and 2 `movk` instructions (4 changed bytes: 2 bytes per instruction) per patched `NIC_PLL1` site (e.g. 4 bytes on single-site `D920L11`/`PT620` or 1-unpatched-site `D920S10`/`TK630`/`Hi1620s_PC`; 8 bytes for 2 unpatched sites across dual FVs; stock `W510` already has all 4 sites across its dual FVs at 2000 MHz).
  - Confirm IMP CGE-stub detection reports `imp_cge_stubbed = true` (`10.01.10T13`) and emits the warning on D920S10/TK630/Hi1620s_PC without mutating `0x400000..0x450000` or breaking `--verify`, and stays silent on D920L11 (`10.02.11T51`), W510 (`10.01.01T77`), and standalone 256 KiB NCL slices.
  - Confirm `--verify` exit codes (`0` patched, `1` unpatched or legacy AN-ON `[11]`, `2` invalid/corrupt or CLI error) and idempotency.
- Hardware test on D920L11:
  - Test `acpifix.efi` SSDT injection (`--dry-run` + boot WinPE -> verify `ACPI\DIXY9201` in Device Manager with `_CRS = 0x1_4807_0000..0x1_4807_FFFF` and 0 resource conflicts).
  - Test `patch_ncl --nic-pll1-2g` / `--pll1-only` flash + cold boot -> verify `PA 0x1_4807_0010 == 0x04240501` at boot without runtime pokes.
