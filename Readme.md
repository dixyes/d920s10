# acpifix (d920s10)

ARM64 UEFI firmware and ACPI fix framework with built-in fixes for Huawei Hi1620 / Kunpeng 920 boards (D920S10, TK620/TK630, D920L11, PT620, W510), Phytium Tengrui D3000, and Hi1620 SPI/BL31 tools.

## Quick Start

### Build & Test

```bash
git clone --recursive <repo-url> d920s10
cd d920s10
make -j"$(nproc)"           # builds acpifix.efi and hisispi.efi
make patch_bl               # builds host BL31 MPAM patcher
make -j"$(nproc)" test      # runs ARM64 unit tests via qemu-aarch64
```

### Basic Usage

```text
Shell> .\acpifix.efi                    # apply fixes and return to Shell
Shell> .\acpifix.efi --dry-run          # preview applicable fixes without modifying state
Shell> .\acpifix.efi --chainload        # apply fixes and chainload OS boot manager
Shell> .\hisispi.efi                    # show Hi1620 SPI NOR tool usage
```

Copy `acpifix.efi` to `EFI\BOOT\bootaa64.efi` to run fixes and automatically chainload the OS boot manager when launched directly from UEFI Boot Manager.

## Documentation

- [acpifix.efi CLI & Usage](docs/acpifix.md)
- [Supported UEFI & ACPI Fixes](docs/fixes.md)
- [Hi1620 Tools (`hisispi.efi` & `patch_bl`)](docs/hi1620-tools.md)
- [Architecture, Build & Testing](docs/architecture.md)

## License

```text
ACPI fix for D920S10 boot
Copyright (C) 2023  Yun Dou <dixyes@gmail.com>

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <https://www.gnu.org/licenses/>.
```
