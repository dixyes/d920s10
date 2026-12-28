# Architecture, Build & Testing Notes

This document only covers design invariants and build/runtime pitfalls that contributors and users need to know.

## Execution Model & Invariants

- **Flat Fix Pipeline**: Fixes execute in ascending `(phase, priority)` order and probe runtime firmware state before acting. By default execution is best-effort; `--strict` stops on the first failure and blocks automatic chainloading.
- **Shared DSDT / SSDT Lifecycle**: All `dsdt-collect` fixes share one lazily initialized uACPI namespace (backed by an 8 MiB TLSF arena) and append overrides to one `ssdt_builder`. `ssdt-commit` installs a single combined SSDT and unconditionally tears down uACPI to free the arena.
  - Do **not** call `uacpi_initialize()` / `uacpi_state_reset()` directly inside individual fixes.
  - Passing `--only=<collector>` keeps `ssdt-commit` enabled automatically unless `ssdt-commit` is also listed in `--disable`.

## Build & Runtime Pitfalls

- **`posix-uefi` Fork & Build**: `third_party/posix-uefi` is a modified fork of bzt's `posix-uefi` (its `printf` buffer is off the stack to avoid stack overflows). Its own makefile is intentionally unused because host include paths can make `uintptr_t` 32-bit; the top-level `Makefile` builds its sources directly into `build/efi/posix-uefi/libuefi.a`.
- **`posix-uefi` `stdio` Quirks**: Under `IN_UEFI`, `fopen()` rejects binary `'b'` mode flags with `EINVAL` (use `"r"` / `"w"`), and `fflush()` / `fclose()` return non-zero on success (`!EFI_ERROR`), opposite of POSIX `0`.
- **Clean Parallel Builds**: All generated sources and objects go under `build/` so submodules remain clean and `make -j` is race-free. Own C sources compile with `-std=c11 -Wall -Wextra -Werror`.
- **Debug Artifacts**: CI uploads `*.pdb` and `build/efi/**/*.o` alongside `*.efi` by design to support post-mortem debugging.

## Testing (`make test`)

- Unit tests cross-compile as static ARM64 binaries (`clang --target=aarch64-linux-gnu -static -DUNIT_TEST`) and run under `qemu-aarch64` against an in-memory UEFI mock (with `AllocatePool`/`FreePool` leak tracking).
- `iasl` is optional: if `/usr/bin/iasl` is installed, generated SSDTs are also cross-checked with `iasl -d`; otherwise those checks report `SKIP`.
- Requires `clang`, `lld`, `llvm`, `gcc-aarch64-linux-gnu`, and `qemu-user`.
