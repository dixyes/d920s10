# Hi1620 Platform Tools (`hisispi.efi` & `patch_bl`)

> **WARNING**: Both `patch_bl` and `hisispi.efi` modify SPI NOR / EL3 firmware. They are provided with **ABSOLUTELY NO WARRANTY — USE AT YOUR OWN RISK**. Keep an external SPI programmer backup before flashing.

ARMv8.2 introduces MPAM (Memory Partitioning and Monitoring). Hi1620 supports MPAMv1.0, but stock BL31 firmware leaves `MPAM3_EL3` uninitialized, causing Linux 6.13+ and other MPAM-aware OS kernels to fault during early boot.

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

### Options

| Option | Argument | Description |
| --- | --- | --- |
| `-h`, `--help` | none | Print usage help and exit `0` |
| `-i`, `--input <file>` | path | Input file (required for `verify` and `write`) |
| `-o`, `--output <file>` | path | Output file (default `dump.bin` for `read`) |
| `--offset <bytes>` | size | Flash byte offset (`dec`, `0x` hex, `K`/`M` suffix; default `0`) |
| `--length <bytes>` | size | Byte length (`dec`, `0x` hex, `K`/`M` suffix; default `16M` for `read`/`patch-el3`, input file size for `write`/`verify`) |
| `--backup <file>` | path | Dump the original flash region to `<file>` and verify before any destructive write |
| `-n`, `--dry-run` | none | Validate inputs / scan FIPs and show planned sector writes without touching flash |
| `-v`, `--verbose` / `-q`, `--quiet` | none | Adjust output verbosity |
| `--i-am-really-sure-this-can-brick-my-board` | none | Required syntactic safety acknowledgement for non-dry-run `write` and `patch-el3` |

### Safety Guardrails (`write` & `patch-el3`)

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
Shell> .\hisispi.efi write -i patched.bin --offset 0xbb0000 --length 0x10000 --backup orig_fip.bin --i-am-really-sure-this-can-brick-my-board
```
