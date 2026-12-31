# `acpifix.efi` CLI & Usage

`acpifix.efi` is an ARM64 UEFI application that probes hardware/firmware state, runs registered UEFI/ACPI fix modules in phase/priority order, and optionally chainloads an OS boot manager.

## Usage

```text
acpifix.efi [options]
```

No positional arguments are accepted; all control is through `getopt_long`-style options.

## Options

| Option | Argument | Description |
| --- | --- | --- |
| `-h`, `--help` | none | Print usage help and exit `0` |
| `-L`, `--licenses` | none | Print embedded project and third-party licenses and exit `0` |
| `-l`, `--list` | none | List all registered fix modules (name, phase, priority, default state, description) and exit `0` |
| `-n`, `--dry-run` | none | Run `probe()` for enabled fixes and print planned actions without modifying firmware state; suppresses chainloading |
| `-v`, `--verbose` | none | Enable verbose diagnostic output |
| `-q`, `--quiet` | none | Suppress non-error output |
| `--strict` | none | Stop on the first failed fix and prevent automatic chainloading |
| `--enable=<list>` | comma-separated names | Explicitly enable one or more fix modules |
| `--disable=<list>` | comma-separated names | Explicitly disable one or more fix modules |
| `--only=<list>` | comma-separated names | Run only the listed fix modules (`ssdt-commit` remains enabled automatically if a DSDT collector is selected, unless explicitly disabled) |
| `--no-gop` | none | Shorthand for `--gop-mode=off` |
| `--gop-mode=<mode>` | `auto`, `off`, or `WxH` | Select GOP display mode (`auto` chooses the highest preferred 16:9/16:10 mode up to 4K; e.g. `--gop-mode=1024x768`) |
| `--chainload[=<path>]` | optional EFI path | Force chainloading after fixes complete (default path list if omitted, or explicit path such as `\EFI\Microsoft\Boot\bootmgfw.efi`) |
| `--no-chainload` | none | Never chainload even when launched directly from UEFI Boot Manager |
| `--d3000-crt=<50..150>` | integer °C | Override Phytium D3000 `TZ00` critical shutdown temperature in `FeatureConfigVar` (default: repair invalid values to `105` °C) |

## Chainload Policy

1. If `--dry-run` is active, chainloading is always skipped.
2. If `--chainload` or `--no-chainload` is passed, it overrides the default.
3. Otherwise, `acpifix.efi` checks for `EFI_SHELL_PARAMETERS_PROTOCOL` on its own image handle:
   - **Launched from UEFI Shell**: applies fixes and returns to Shell.
   - **Launched directly from Boot Manager** (e.g. installed as `EFI\BOOT\bootaa64.efi`): automatically chainloads the OS boot manager.
4. When no custom path is passed to `--chainload`, it tries in order:
   - `\EFI\Microsoft\Boot\bootmgfw.efi`
   - `\EFI\Microsoft\Boot\cdboot_noprompt.efi`
   - `\EFI\Microsoft\Boot\bootmgr.efi`

## Examples

```text
Shell> .\acpifix.efi --list
Shell> .\acpifix.efi --dry-run --verbose
Shell> .\acpifix.efi --gop-mode=1024x768
Shell> .\acpifix.efi --disable=gop --chainload
Shell> .\acpifix.efi --disable=hi1620-nic-subctrl --chainload
Shell> .\acpifix.efi --only=memmap,hi1620-pcct --strict
Shell> .\acpifix.efi --only=hi1620-nic-subctrl
Shell> .\acpifix.efi --chainload=\EFI\ubuntu\grubaa64.efi
```
