# Hi1620 Platform Tools (`hisispi.efi`, `patch_bl`, & `patch_ncl`)

> **WARNING**: `patch_bl`, `patch_ncl`, and `hisispi.efi` modify SPI NOR / EL3 / SEC firmware. They are provided with **ABSOLUTELY NO WARRANTY — USE AT YOUR OWN RISK**. Keep an external SPI programmer backup before flashing.

ARMv8.2 introduces MPAM (Memory Partitioning and Monitoring). Hi1620 supports MPAMv1.0, but stock BL31 firmware leaves `MPAM3_EL3` uninitialized, causing Linux 6.13+ and other MPAM-aware OS kernels to fault during early boot. Additionally, Hi1620 desktop boards restrict SFP28 Fiber ports in the NCL table (`0x480000..0x4BFFFF`) — D920L11 / PT620 cap Port 0 (MAC 0) to 10G, while D920S10 / TK630 / Hi1620s_PC cap Port 1 (MAC 2) to 1G — and reduce `NIC_PLL1` from 2000 MHz to 1000 MHz in unsigned UEFI SEC (`FV00`), limiting `MAC_CORE_CLK` to 500 MHz (insufficient for 25G PCS).

---

## `patch_bl` (Host CLI & Embeddable Library)

Scans an entire BIOS dump for every valid ARM Trusted Firmware FIP containing `BL31` and patches BL31 in place to initialize `MPAM3_EL3` (`MPAMEN=1`, `TRAPLOWER=0`):
- Single-FIP boards: D920S10 / TK630 / Hi1620s_PC (`0xba0000`), D920L11 / PT620 (`0xbb0000`, non-4-byte-aligned BL31)
- Dual-FIP boards: W510 (`0xba0000` and `0xfa0000`)

Validation runs atomically across all discovered FIPs before any byte is modified.

### Usage

```bash
make patch_bl
./patch_bl [options] <input_file> [output_file]
```

### Options

| Option | Description |
| --- | --- |
| `-h`, `--help` | Show usage help and exit `0` |
| `-n`, `--dry-run` | Scan and validate all FIPs without writing an output file |
| `--verify` | Check whether all discovered FIPs are already patched (exit `0` = all patched, `1` = unpatched, `2` = error) |
| `-y`, `--yes` | Skip the 3-second warning delay (still prints the no-warranty notice) |

### Examples

```bash
./patch_bl --verify bios_dump.bin
./patch_bl --dry-run bios_dump.bin
./patch_bl bios_dump.bin bios_patched.bin
./patch_bl --yes bios_dump.bin bios_patched.bin
```

---

## `patch_ncl` (Host CLI & Embeddable Library)

By default, unlocks **both** supported Hi1620 25G SFP28 Fiber NCL profiles in `0x480000..0x4BFFFF` **and** `NIC_PLL1` 1000 MHz (`0x06280501` -> `0x04280501`) to 2000 MHz (`0x06240501` -> `0x04240501`) inside unsigned UEFI SEC volumes (`_FVH` at `>= 0x800000`, 64 KiB aligned, uncompressed section with `FFS_ATTRIB_CHECKSUM == 0`; never touches signed `BL1` or `NIC_PLL0`):
- **D920L11 / PT620**: Port 0 (MAC 0) Fiber 10G (`0x0003`) -> 1G/10G/25G (`0x0007`), SerDes EQ mode 0 (`PER_PORT`), MAC 0 SFP entries `[11..17]` + `[23]`.
- **D920S10 / TK630 / Hi1620s_PC**: Port 1 (MAC 2) Fiber 1G (`0x0001`) -> 1G/10G/25G (`0x0007`, leaving Port 0 Copper untouched), SerDes EQ mode 2 (`PER_PORT`), MAC 2 SFP entries `[11..17]` + `[18..21]` + `[23]`.
- **Entry `[11]` (25GBASE-CR passive copper DAC)**: Patched with AN OFF (`f0=0x02`, `spd=0x05`, `fec=0x01`, `mask=0x000000EC`: `02 05 01 00 EC 00 00 00`), matching all unwiped stock Huawei MAC SFP tables and verified live on D920S10 + Mellanox CX4-Lx 3m 25G passive DAC at 0 effective errors. Images previously patched with the legacy Clause 73 AN-ON entry `[11]` (`01 05 01 00 FC 01 00 00`) are recognized cleanly as upgradeable (`--verify` exits `1`; re-running `patch_ncl` / `hisispi.efi patch-ncl` upgrades entry `[11]` in place without re-flashing unchanged `FV00` blocks).
- **D920S10 / TK630 / Hi1620s_PC IMP `10.01.10T13` warning**: Stock S10/TK630/Hi1620s_PC BIOSes ship IMP firmware `10.01.10T13` (`0x400000..0x450000`, 320 KiB) with CGE (10G/25G+) functions compiled out as empty stubs (`0x40d50c`: `00 20 70 47 fc e7 00 bf 00 20 70 47`, version at `0x44ffe0`: `"10.01.10T13\0"`). Both `patch_ncl` (on full images >= `0x450000`) and `hisispi.efi patch-ncl` (via a 44-byte read-only SPI probe) detect this and emit an actionable `WARNING` without failing the patch/verify or modifying `0x400000..0x450000`. To bring up 10G/25G on D920S10/TK630/Hi1620s_PC, also flash D920L11 IMP `10.02.11T51` (320 KiB at `0x400000`) separately with `hisispi.efi write --offset 0x400000 -i imp_l11.bin --backup imp_orig.bin --i-am-really-sure-this-can-brick-my-board`.
- **Unsupported NCL boards (e.g. Copper-only W510)**: In default mode, warns and skips NCL while still scanning/verifying `FV00` `NIC_PLL1`.

### Usage

```bash
make patch_ncl
./patch_ncl [options] <input_file> [output_file]
```

### Options

| Option | Description |
| --- | --- |
| `-h`, `--help` | Show usage help and exit `0` |
| `-i`, `--in <file>` | Input SPI BIOS image (alias for positional `<input_file>`) |
| `-o`, `--out <file>` | Output SPI BIOS image (alias for positional `<output_file>`) |
| `-n`, `--dry-run` | Validate image without creating or modifying files |
| `--verify` | Verify target patch state (exit `0` = patched, `1` = unpatched, `2` = error) |
| `--default-speed-25g` | Also update (or verify) target Fiber port `default_speed` to 25G (`0x02`); default preserves stock speed (`0x01` on L11, `0x00` on S10); rejected with `--pll1-only` |
| `--no-pll1` | Skip `FV00` `NIC_PLL1` and operate on the NCL region only (alias: `--ncl-only`); rejected with `--pll1-only` or `--nic-pll1-2g` |
| `--nic-pll1-2g` | Explicit/backward-compatible alias for the default NCL + `FV00` `NIC_PLL1` (2000 MHz) mode |
| `--pll1-only` | Skip NCL completely (even on L11/S10) and patch/verify `FV00` `NIC_PLL1` (2000 MHz) only |
| `-y`, `--yes` | Skip the 3-second warning delay |

### Examples

```bash
./patch_ncl --verify bios_dump.bin
./patch_ncl --dry-run bios_dump.bin
./patch_ncl bios_dump.bin bios_25g_2ghz.bin
./patch_ncl --no-pll1 bios_dump.bin bios_25g_ncl_only.bin
./patch_ncl --pll1-only bios_dump.bin bios_2ghz.bin
```

---

## `hisispi.efi` (UEFI SPI NOR Utility)

UEFI application using `HISI_SPI_FLASH_PROTOCOL` to read, verify, write, or online-patch Hi1620 SPI NOR flash. Running `hisispi.efi` with no arguments prints help and exits `0`.

### Usage

```text
hisispi.efi <subcommand> [options]
```

### Subcommands

| Subcommand | Description |
| --- | --- |
| `read` | Dump `[offset, offset + length)` to `-o <file>` (defaults: `offset=0`, `length=16M`, `-o dump.bin`) |
| `verify` | Compare SPI NOR region byte-for-byte against `-i <file>` and report the first mismatch |
| `write` | Erase and write `-i <file>` to SPI NOR in 64 KiB erase blocks with mandatory read-back verify |
| `patch-el3` | Read SPI NOR, run the embedded `patch_bl` multi-FIP MPAM patcher in memory, erase/write **only changed 64 KiB erase blocks**, and read-back verify |
| `patch-ncl` | Read SPI NOR, run the embedded `patch_ncl` NCL 25G (D920L11 Port 0 / D920S10 Port 1) + `FV00` `NIC_PLL1` (2000 MHz) patcher in memory, erase/write **only changed 64 KiB erase blocks**, and read-back verify |

### Options

| Option | Argument | Description |
| --- | --- | --- |
| `-h`, `--help` | none | Print usage help and exit `0` |
| `-i`, `--input <file>` | path | Input file (required for `verify` and `write`) |
| `-o`, `--output <file>` | path | Output file (default `dump.bin` for `read`) |
| `--offset <bytes>` | size | Flash byte offset (`dec`, `0x` hex, `K`/`M` suffix; default `0`, or `0x480000` for `patch-ncl`, `0x800000` for `patch-ncl --pll1-only`) |
| `--length <bytes>` | size | Byte length (`dec`, `0x` hex, `K`/`M` suffix; default `16M` for `read`/`patch-el3`, `0xB80000` for default `patch-ncl`, `256K` for `patch-ncl --no-pll1`, `8M` for `patch-ncl --pll1-only`, input file size for `write`/`verify`) |
| `--backup <file>` | path | Dump the original flash region to `<file>` and verify before any destructive write |
| `-n`, `--dry-run` | none | Validate inputs / scan targets and show planned sector writes without touching flash |
| `--verify` | none | (`patch-ncl`) Read-only verify of NCL and/or `FV00` `NIC_PLL1` patch state (exit `0`/`1`/`2`) |
| `--default-speed-25g` | none | (`patch-ncl`) Also set target Fiber port `default_speed` to 25G (`0x02`) |
| `--no-pll1` | none | (`patch-ncl`) Skip `FV00` `NIC_PLL1`; scan/patch only the 256 KiB NCL region `0x480000..0x4BFFFF` (alias: `--ncl-only`) |
| `--nic-pll1-2g` | none | (`patch-ncl`) Explicit alias for default (supported Fiber NCL + `FV00` `NIC_PLL1` 2000 MHz) |
| `--pll1-only` | none | (`patch-ncl`) Skip NCL and patch/verify `FV00` `NIC_PLL1` (2000 MHz) only |
| `-v`, `--verbose` / `-q`, `--quiet` | none | Adjust output verbosity |
| `--i-am-really-sure-this-can-brick-my-board` | none | Required syntactic safety acknowledgement for non-dry-run `write`, `patch-el3`, and `patch-ncl` |

### Safety Guardrails (`write`, `patch-el3`, & `patch-ncl`)

Non-dry-run destructive commands enforce all protections before modifying flash:
1. All subcommands require a Hi1620 CPU (`MIDR_EL1 == 0x481fd010`) before accessing SPI NOR.
2. Must include `--i-am-really-sure-this-can-brick-my-board`.
3. `offset` and `length` must be 64 KiB erase-block aligned (matching Hi1620 `SFCDriver`) and within the 16 MiB flash limit.
4. Interactive double confirmation via UEFI console (`YES`, then `FLASH`; `ESC` or `Ctrl-C` aborts).
5. Optional pre-write `--backup <file>` completes and flushes before erasing, followed by mandatory byte-for-byte read-back verification of every written block.

### Examples

```text
Shell> .\hisispi.efi read -o backup.bin
Shell> .\hisispi.efi verify -i backup.bin
Shell> .\hisispi.efi patch-el3 --dry-run
Shell> .\hisispi.efi patch-el3 --backup orig.bin --i-am-really-sure-this-can-brick-my-board
Shell> .\hisispi.efi patch-ncl --verify
Shell> .\hisispi.efi patch-ncl --dry-run
Shell> .\hisispi.efi patch-ncl --backup orig_ncl_fv.bin --i-am-really-sure-this-can-brick-my-board
Shell> .\hisispi.efi patch-ncl --no-pll1 --backup orig_ncl.bin --i-am-really-sure-this-can-brick-my-board
Shell> .\hisispi.efi patch-ncl --pll1-only --backup orig_fv.bin --i-am-really-sure-this-can-brick-my-board
Shell> .\hisispi.efi write --offset 0x400000 -i imp_l11.bin --backup imp_orig.bin --i-am-really-sure-this-can-brick-my-board
Shell> .\hisispi.efi write -i patched.bin --offset 0xbb0000 --length 0x10000 --backup orig_fip.bin --i-am-really-sure-this-can-brick-my-board
```
