#include "uefi/uefi_env.h"
#include "uefi/uefi_hisi_spi.h"
#include "common/cli.h"
#include "common/log.h"
#include "core/platform.h"
#include "hi1620/patch_el3.h"
#include "hi1620/patch_ncl.h"

#include <errno.h>

#define HISISPI_IO_CHUNK_SIZE    4096u
#define HISISPI_ERASE_BLOCK_SIZE (64u * 1024u)
#define HISISPI_DEFAULT_SIZE     (16u * 1024u * 1024u)
#define HISISPI_SAFETY_FLAG      "--i-am-really-sure-this-can-brick-my-board"

#if defined(IN_UEFI)
#define HISISPI_FOPEN_READ  "r"
#define HISISPI_FOPEN_WRITE "w"
#else
#define HISISPI_FOPEN_READ  "rb"
#define HISISPI_FOPEN_WRITE "wb"
#endif

enum {
    OPT_HELP = 1,
    OPT_INPUT,
    OPT_OUTPUT,
    OPT_OFFSET,
    OPT_LENGTH,
    OPT_BACKUP,
    OPT_DRY_RUN,
    OPT_VERBOSE,
    OPT_QUIET,
    OPT_SAFETY_BRICK,
    OPT_DEFAULT_SPEED_25G,
    OPT_NO_PLL1,
    OPT_NIC_PLL1_2G,
    OPT_PLL1_ONLY,
    OPT_VERIFY,
};

static const cli_option_t g_hisispi_opts[] = {
    { "help",                                     'h', CLI_ARG_NONE,     OPT_HELP              },
    { "input",                                    'i', CLI_ARG_REQUIRED, OPT_INPUT             },
    { "output",                                   'o', CLI_ARG_REQUIRED, OPT_OUTPUT            },
    { "offset",                                   0,   CLI_ARG_REQUIRED, OPT_OFFSET            },
    { "length",                                   0,   CLI_ARG_REQUIRED, OPT_LENGTH            },
    { "backup",                                   0,   CLI_ARG_REQUIRED, OPT_BACKUP            },
    { "dry-run",                                  'n', CLI_ARG_NONE,     OPT_DRY_RUN           },
    { "verbose",                                  'v', CLI_ARG_NONE,     OPT_VERBOSE           },
    { "quiet",                                    'q', CLI_ARG_NONE,     OPT_QUIET             },
    { "i-am-really-sure-this-can-brick-my-board", 0,   CLI_ARG_NONE,     OPT_SAFETY_BRICK      },
    { "default-speed-25g",                        0,   CLI_ARG_NONE,     OPT_DEFAULT_SPEED_25G },
    { "set-default-25g",                          0,   CLI_ARG_NONE,     OPT_DEFAULT_SPEED_25G },
    { "no-pll1",                                  0,   CLI_ARG_NONE,     OPT_NO_PLL1           },
    { "ncl-only",                                 0,   CLI_ARG_NONE,     OPT_NO_PLL1           },
    { "nic-pll1-2g",                              0,   CLI_ARG_NONE,     OPT_NIC_PLL1_2G       },
    { "pll1-only",                                0,   CLI_ARG_NONE,     OPT_PLL1_ONLY         },
    { "verify",                                   0,   CLI_ARG_NONE,     OPT_VERIFY            },
};

typedef struct {
    const char *subcmd;
    const char *input_path;
    const char *output_path;
    const char *backup_path;
    uint64_t    offset;
    uint64_t    length;
    bool        has_offset;
    bool        has_length;
    bool        dry_run;
    bool        safety_confirmed;
    bool        default_speed_25g;
    bool        no_pll1;
    bool        nic_pll1_2g;
    bool        pll1_only;
    bool        verify;
} hisispi_args_t;

static void *pool_alloc(size_t size) {
    if (BS == NULL || BS->AllocatePool == NULL || size == 0) {
        return NULL;
    }
    void *ptr = NULL;
    efi_status_t st = BS->AllocatePool(EfiBootServicesData, (uintn_t)size, &ptr);
    if (EFI_ERROR(st) || ptr == NULL) {
        return NULL;
    }
    return ptr;
}

static void pool_free(void *ptr) {
    if (ptr != NULL && BS != NULL && BS->FreePool != NULL) {
        BS->FreePool(ptr);
    }
}

static bool file_flush_ok(FILE *fp) {
    if (fp == NULL) {
        return false;
    }
#if defined(IN_UEFI)
    /* posix-uefi fflush() returns !EFI_ERROR(status) (1 on success, 0 on error). */
    return fflush(fp) != 0;
#else
    return fflush(fp) == 0;
#endif
}

static bool file_close_ok(FILE *fp) {
    if (fp == NULL) {
        return false;
    }
#if defined(IN_UEFI)
    /* posix-uefi fclose() returns !EFI_ERROR(status) (1 on success, 0 on error). */
    return fclose(fp) != 0;
#else
    return fclose(fp) == 0;
#endif
}

static void print_usage(void) {
    printf("hisispi.efi - Hi1620 SPI NOR Flash Utility\n\n");
    printf("Usage:\n");
    printf("  hisispi.efi <subcommand> [options]\n\n");
    printf("Subcommands:\n");
    printf("  read        Dump SPI NOR region to a file (defaults: offset=0, length=16M, -o dump.bin)\n");
    printf("  verify      Compare SPI NOR region byte-for-byte against -i <file>\n");
    printf("  write       Erase & write -i <file> to SPI NOR (64 KiB aligned, read-back verified)\n");
    printf("  patch-el3   Online scan & patch BL31 MPAM EL3 stub in SPI NOR (changed 64 KiB blocks only)\n");
    printf("  patch-ncl   Online patch Hi1620 25G Fiber NCL (D920L11/D920S10) + FV00 NIC_PLL1 (2000 MHz)\n\n");
    printf("Options:\n");
    printf("  -h, --help          Show this help message and exit\n");
    printf("  -i, --input <f>     Input file path (required for verify and write)\n");
    printf("  -o, --output <f>    Output file path (default for read: dump.bin)\n");
    printf("  --offset <n>        Flash byte offset (supports dec, 0x hex, K/M suffixes; default: 0)\n");
    printf("  --length <n>        Byte length (supports dec, 0x hex, K/M suffixes)\n");
    printf("  --backup <f>        Save original flash region to <f> before any destructive write\n");
    printf("  -n, --dry-run       Validate and show plan without modifying flash\n");
    printf("  --verify            (patch-ncl) Read-only verify patch state (exit 0=patched, 1=unpatched, 2=error)\n");
    printf("  --default-speed-25g (patch-ncl) Also set target Fiber port default_speed to 25G (0x02)\n");
    printf("  --no-pll1           (patch-ncl) Skip FV00 NIC_PLL1; scan/patch 256 KiB NCL only (alias: --ncl-only)\n");
    printf("  --nic-pll1-2g       (patch-ncl) Explicit alias for default (supported Fiber NCL + FV00 NIC_PLL1 2000 MHz)\n");
    printf("  --pll1-only         (patch-ncl) Skip NCL and patch/verify FV00 NIC_PLL1 (2000 MHz) only\n");
    printf("  -v, --verbose       Enable verbose logging\n");
    printf("  -q, --quiet         Suppress non-error output\n");
    printf("  %s\n", HISISPI_SAFETY_FLAG);
    printf("                      Required safety acknowledgement for non-dry-run write / patch-el3 / patch-ncl\n");
}

static bool validate_range(uint64_t offset, uint64_t length, bool require_aligned) {
    if (length == 0) {
        log_error("[hisispi] Error: length must be greater than 0\n");
        return false;
    }
    if (offset > HISISPI_DEFAULT_SIZE || length > (uint64_t)HISISPI_DEFAULT_SIZE - offset) {
        log_error("[hisispi] Error: range [0x%llx, 0x%llx + 0x%llx) exceeds %u-byte flash limit\n",
                  (unsigned long long)offset,
                  (unsigned long long)offset,
                  (unsigned long long)length,
                  HISISPI_DEFAULT_SIZE);
        return false;
    }
    if (require_aligned) {
        if ((offset % HISISPI_ERASE_BLOCK_SIZE) != 0) {
            log_error("[hisispi] Error: offset 0x%llx is not %u-byte erase block aligned\n",
                      (unsigned long long)offset, HISISPI_ERASE_BLOCK_SIZE);
            return false;
        }
        if ((length % HISISPI_ERASE_BLOCK_SIZE) != 0) {
            log_error("[hisispi] Error: length 0x%llx (%llu bytes) is not %u-byte erase block aligned\n",
                      (unsigned long long)length,
                      (unsigned long long)length,
                      HISISPI_ERASE_BLOCK_SIZE);
            return false;
        }
    }
    return true;
}

static HISI_SPI_FLASH_PROTOCOL *locate_spi_protocol(void) {
    if (BS == NULL || BS->LocateProtocol == NULL) {
        log_error("[hisispi] Error: UEFI Boot Services unavailable\n");
        return NULL;
    }
    efi_guid_t guid = HISI_SPI_FLASH_PROTOCOL_GUID;
    HISI_SPI_FLASH_PROTOCOL *norp = NULL;
    efi_status_t st = BS->LocateProtocol(&guid, NULL, (void **)&norp);
    if (EFI_ERROR(st) || norp == NULL) {
        log_error("[hisispi] Error: LocateProtocol(HISI_SPI_FLASH_PROTOCOL) failed: 0x%016llx\n",
                  (unsigned long long)st);
        return NULL;
    }
    log_verbose("[hisispi] Located HISI_SPI_FLASH_PROTOCOL\n");
    return norp;
}

static bool get_file_size(FILE *fp, uint64_t *out_size) {
    if (fp == NULL || out_size == NULL) {
        return false;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        return false;
    }
    long pos = ftell(fp);
    if (pos < 0) {
        return false;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) {
        return false;
    }
    *out_size = (uint64_t)pos;
    return true;
}

static bool probe_backup_not_exists(const char *path) {
    FILE *existing = fopen(path, HISISPI_FOPEN_READ);
    if (existing != NULL) {
        (void)file_close_ok(existing);
        log_error("[hisispi] Error: backup file '%s' already exists; refusing to overwrite\n",
                  path);
        return false;
    }
    return true;
}

static bool write_buffer_to_file(const char *path, const uint8_t *buf, size_t len) {
    if (!probe_backup_not_exists(path)) {
        return false;
    }

    FILE *fp = fopen(path, HISISPI_FOPEN_WRITE);
    if (fp == NULL) {
        log_error("[hisispi] Error: failed to open '%s' for writing (errno=%d)\n", path, errno);
        return false;
    }

    size_t done = 0;
    while (done < len) {
        size_t chunk = len - done;
        if (chunk > HISISPI_IO_CHUNK_SIZE) {
            chunk = HISISPI_IO_CHUNK_SIZE;
        }
        size_t nw = fwrite(buf + done, 1, chunk, fp);
        if (nw != chunk) {
            log_error("[hisispi] Error: short write to '%s' at offset 0x%zx (wrote %zu/%zu, errno=%d)\n",
                      path, done, nw, chunk, errno);
            (void)file_close_ok(fp);
            (void)remove(path);
            return false;
        }
        done += chunk;
    }

    if (!file_flush_ok(fp)) {
        log_error("[hisispi] Error: fflush failed for '%s' (errno=%d)\n", path, errno);
        (void)file_close_ok(fp);
        (void)remove(path);
        return false;
    }

    if (!file_close_ok(fp)) {
        log_error("[hisispi] Error: fclose failed for '%s' (errno=%d)\n", path, errno);
        (void)remove(path);
        return false;
    }

    /* Mandatory read-back verification before any destructive flash operation. */
    uint8_t *vbuf = (uint8_t *)pool_alloc(HISISPI_IO_CHUNK_SIZE);
    if (vbuf == NULL) {
        log_error("[hisispi] Error: out of memory allocating backup verify buffer\n");
        (void)remove(path);
        return false;
    }

    FILE *vfp = fopen(path, HISISPI_FOPEN_READ);
    if (vfp == NULL) {
        log_error("[hisispi] Error: failed to re-open backup '%s' for verification (errno=%d)\n",
                  path, errno);
        pool_free(vbuf);
        (void)remove(path);
        return false;
    }

    bool verified = true;
    uint64_t fsz = 0;
    if (!get_file_size(vfp, &fsz) || fsz != (uint64_t)len) {
        log_error("[hisispi] Error: backup '%s' size mismatch on read-back (expected %zu, actual %llu)\n",
                  path, len, (unsigned long long)fsz);
        verified = false;
    }

    size_t vdone = 0;
    while (verified && vdone < len) {
        size_t chunk = len - vdone;
        if (chunk > HISISPI_IO_CHUNK_SIZE) {
            chunk = HISISPI_IO_CHUNK_SIZE;
        }
        size_t nr = fread(vbuf, 1, chunk, vfp);
        if (nr != chunk) {
            log_error("[hisispi] Error: backup '%s' short read-back at offset 0x%zx (read %zu/%zu)\n",
                      path, vdone, nr, chunk);
            verified = false;
            break;
        }
        if (memcmp(vbuf, buf + vdone, chunk) != 0) {
            log_error("[hisispi] Error: backup '%s' read-back verification mismatch at offset 0x%zx\n",
                      path, vdone);
            verified = false;
            break;
        }
        vdone += chunk;
    }

    if (verified) {
        uint8_t extra = 0;
        if (fread(&extra, 1, 1, vfp) != 0) {
            log_error("[hisispi] Error: backup '%s' has unexpected trailing bytes\n", path);
            verified = false;
        }
    }

    (void)file_close_ok(vfp);
    pool_free(vbuf);

    if (!verified) {
        (void)remove(path);
        return false;
    }

    return true;
}

static bool dump_flash_to_file(HISI_SPI_FLASH_PROTOCOL *norp,
                               uint64_t offset,
                               uint64_t length,
                               const char *output_path,
                               bool is_backup) {
    if (norp == NULL || norp->Read == NULL) {
        log_error("[hisispi] Error: HISI_SPI_FLASH_PROTOCOL->Read is unavailable\n");
        return false;
    }

    if (is_backup && !probe_backup_not_exists(output_path)) {
        return false;
    }

    uint8_t *buf = (uint8_t *)pool_alloc(HISISPI_IO_CHUNK_SIZE);
    if (buf == NULL) {
        log_error("[hisispi] Error: out of memory allocating %u-byte read buffer\n",
                  HISISPI_IO_CHUNK_SIZE);
        return false;
    }

    FILE *fp = fopen(output_path, HISISPI_FOPEN_WRITE);
    if (fp == NULL) {
        log_error("[hisispi] Error: failed to open '%s' for writing (errno=%d)\n",
                  output_path, errno);
        pool_free(buf);
        return false;
    }

    bool ok = true;
    uint64_t done = 0;
    while (done < length) {
        uint32_t chunk = (length - done > HISISPI_IO_CHUNK_SIZE)
                             ? HISISPI_IO_CHUNK_SIZE
                             : (uint32_t)(length - done);
        uint32_t cur_off = (uint32_t)(offset + done);

        efi_status_t st = norp->Read(norp, cur_off, buf, chunk);
        if (EFI_ERROR(st)) {
            log_error("[hisispi] Error: SPI Read failed at offset 0x%x (len=%u): status=0x%016llx\n",
                      cur_off, chunk, (unsigned long long)st);
            ok = false;
            break;
        }

        size_t nw = fwrite(buf, 1, (size_t)chunk, fp);
        if (nw != (size_t)chunk) {
            log_error("[hisispi] Error: write failed for '%s' at offset 0x%llx (wrote %zu/%u, errno=%d)\n",
                      output_path, (unsigned long long)done, nw, chunk, errno);
            ok = false;
            break;
        }

        done += chunk;
    }

    if (ok && !file_flush_ok(fp)) {
        log_error("[hisispi] Error: fflush failed for '%s' (errno=%d)\n", output_path, errno);
        ok = false;
    }

    if (!file_close_ok(fp)) {
        if (ok) {
            log_error("[hisispi] Error: fclose failed for '%s' (errno=%d)\n", output_path, errno);
        }
        ok = false;
    }

    if (!ok) {
        pool_free(buf);
        (void)remove(output_path);
        return false;
    }

    if (is_backup) {
        uint8_t *file_buf = (uint8_t *)pool_alloc(HISISPI_IO_CHUNK_SIZE);
        if (file_buf == NULL) {
            log_error("[hisispi] Error: out of memory allocating backup verify buffer\n");
            pool_free(buf);
            (void)remove(output_path);
            return false;
        }

        FILE *vfp = fopen(output_path, HISISPI_FOPEN_READ);
        if (vfp == NULL) {
            log_error("[hisispi] Error: failed to re-open backup '%s' for verification (errno=%d)\n",
                      output_path, errno);
            pool_free(file_buf);
            pool_free(buf);
            (void)remove(output_path);
            return false;
        }

        bool verified = true;
        uint64_t fsz = 0;
        if (!get_file_size(vfp, &fsz) || fsz != length) {
            log_error("[hisispi] Error: backup '%s' size mismatch on read-back (expected %llu, actual %llu)\n",
                      output_path, (unsigned long long)length, (unsigned long long)fsz);
            verified = false;
        }

        uint64_t vdone = 0;
        while (verified && vdone < length) {
            uint32_t chunk = (length - vdone > HISISPI_IO_CHUNK_SIZE)
                                 ? HISISPI_IO_CHUNK_SIZE
                                 : (uint32_t)(length - vdone);
            size_t nr = fread(file_buf, 1, (size_t)chunk, vfp);
            if (nr != (size_t)chunk) {
                log_error("[hisispi] Error: backup '%s' short read-back at offset 0x%llx (read %zu/%u)\n",
                          output_path, (unsigned long long)vdone, nr, chunk);
                verified = false;
                break;
            }
            uint32_t cur_off = (uint32_t)(offset + vdone);
            efi_status_t st = norp->Read(norp, cur_off, buf, chunk);
            if (EFI_ERROR(st)) {
                log_error("[hisispi] Error: SPI Read failed during backup verify at offset 0x%x: status=0x%016llx\n",
                          cur_off, (unsigned long long)st);
                verified = false;
                break;
            }
            if (memcmp(file_buf, buf, (size_t)chunk) != 0) {
                log_error("[hisispi] Error: backup '%s' read-back verification mismatch at offset 0x%llx\n",
                          output_path, (unsigned long long)vdone);
                verified = false;
                break;
            }
            vdone += chunk;
        }

        if (verified) {
            uint8_t extra = 0;
            if (fread(&extra, 1, 1, vfp) != 0) {
                log_error("[hisispi] Error: backup '%s' has unexpected trailing bytes\n",
                          output_path);
                verified = false;
            }
        }

        (void)file_close_ok(vfp);
        pool_free(file_buf);
        if (!verified) {
            pool_free(buf);
            (void)remove(output_path);
            return false;
        }
    }

    pool_free(buf);
    return true;
}

static bool read_confirm_line(char *buf, size_t buf_size) {
    if (buf == NULL || buf_size < 2 || ST == NULL || ST->ConIn == NULL ||
        ST->ConIn->ReadKeyStroke == NULL || BS == NULL || BS->WaitForEvent == NULL) {
        return false;
    }

    size_t len = 0;
    for (;;) {
        uintn_t idx = 0;
        efi_event_t ev = ST->ConIn->WaitForKey;
        efi_status_t st = BS->WaitForEvent(1, &ev, &idx);
        if (EFI_ERROR(st)) {
            return false;
        }

        efi_input_key_t key;
        memset(&key, 0, sizeof(key));
        st = ST->ConIn->ReadKeyStroke(ST->ConIn, &key);
        if (st == EFI_NOT_READY) {
            continue;
        }
        if (EFI_ERROR(st)) {
            return false;
        }

        /* Abort on ESC (ScanCode == 0x17) or Ctrl-C (UnicodeChar == 0x03). */
        if (key.ScanCode == 0x17 || key.UnicodeChar == 0x03) {
            printf("\n");
#ifndef IN_UEFI
            fflush(stdout);
#endif
            return false;
        }

        if (key.UnicodeChar == '\r' || key.UnicodeChar == '\n') {
            buf[len] = '\0';
            printf("\n");
#ifndef IN_UEFI
            fflush(stdout);
#endif
            return true;
        }

        if (key.UnicodeChar == '\b' || key.UnicodeChar == 0x007F) {
            if (len > 0) {
                len--;
                printf("\b \b");
#ifndef IN_UEFI
                fflush(stdout);
#endif
            }
            continue;
        }

        if (key.ScanCode == 0 && key.UnicodeChar >= 0x20 && key.UnicodeChar <= 0x7E) {
            if (len + 1 < buf_size) {
                char ch = (char)key.UnicodeChar;
                buf[len++] = ch;
                printf("%c", ch);
#ifndef IN_UEFI
                fflush(stdout);
#endif
            }
        }
    }
}

static bool confirm_dangerous_flash(void) {
    char line[64];

    printf("[hisispi] Confirmation 1/2: Type YES to proceed (ESC or Ctrl-C to abort): ");
#ifndef IN_UEFI
    fflush(stdout);
#endif
    if (!read_confirm_line(line, sizeof(line)) || strcmp(line, "YES") != 0) {
        log_warn("[hisispi] Confirmation 1/2 failed or aborted. Flash was NOT modified.\n");
        return false;
    }

    printf("[hisispi] Confirmation 2/2: Type FLASH to start writing (ESC or Ctrl-C to abort): ");
#ifndef IN_UEFI
    fflush(stdout);
#endif
    if (!read_confirm_line(line, sizeof(line)) || strcmp(line, "FLASH") != 0) {
        log_warn("[hisispi] Confirmation 2/2 failed or aborted. Flash was NOT modified.\n");
        return false;
    }

    return true;
}

static bool check_safety_flag(const hisispi_args_t *args, const char *action_name) {
    if (!args->safety_confirmed) {
        log_error("[hisispi] REFUSED: '%s' modifies SPI NOR flash and can brick your board.\n",
                  action_name);
        log_error("[hisispi] Pass %s to acknowledge this risk (or use --dry-run to preview).\n",
                  HISISPI_SAFETY_FLAG);
        return false;
    }
    return true;
}

static int cmd_read(const hisispi_args_t *args) {
    uint64_t offset = args->has_offset ? args->offset : 0u;
    uint64_t length = args->has_length ? args->length : (uint64_t)HISISPI_DEFAULT_SIZE;
    const char *output = (args->output_path != NULL) ? args->output_path : "dump.bin";

    if (!validate_range(offset, length, false)) {
        return 1;
    }

    HISI_SPI_FLASH_PROTOCOL *norp = locate_spi_protocol();
    if (norp == NULL) {
        return 1;
    }

    log_info("[hisispi] Reading SPI NOR [0x%llx, 0x%llx) (%llu bytes) -> '%s'\n",
             (unsigned long long)offset,
             (unsigned long long)(offset + length),
             (unsigned long long)length,
             output);

    if (!dump_flash_to_file(norp, offset, length, output, false)) {
        return 1;
    }

    log_ok("[hisispi] Read complete: %llu bytes written to '%s'\n",
           (unsigned long long)length, output);
    return 0;
}

static int cmd_verify(const hisispi_args_t *args) {
    if (args->input_path == NULL) {
        log_error("[hisispi] Error: 'verify' requires -i/--input <file>\n");
        return 1;
    }

    FILE *fp = fopen(args->input_path, HISISPI_FOPEN_READ);
    if (fp == NULL) {
        log_error("[hisispi] Error: failed to open input file '%s' (errno=%d)\n",
                  args->input_path, errno);
        return 1;
    }

    uint64_t file_size = 0;
    if (!get_file_size(fp, &file_size)) {
        log_error("[hisispi] Error: failed to determine size of '%s'\n", args->input_path);
        (void)file_close_ok(fp);
        return 1;
    }

    uint64_t offset = args->has_offset ? args->offset : 0u;
    uint64_t length = args->has_length ? args->length : file_size;

    if (args->has_length && file_size < length) {
        log_error("[hisispi] Error: input file '%s' is only %llu bytes, smaller than --length %llu\n",
                  args->input_path,
                  (unsigned long long)file_size,
                  (unsigned long long)length);
        (void)file_close_ok(fp);
        return 1;
    }

    if (!validate_range(offset, length, false)) {
        (void)file_close_ok(fp);
        return 1;
    }

    HISI_SPI_FLASH_PROTOCOL *norp = locate_spi_protocol();
    if (norp == NULL || norp->Read == NULL) {
        if (norp != NULL) {
            log_error("[hisispi] Error: HISI_SPI_FLASH_PROTOCOL->Read is unavailable\n");
        }
        (void)file_close_ok(fp);
        return 1;
    }

    int ret = 1;
    uint8_t *file_buf = (uint8_t *)pool_alloc(HISISPI_IO_CHUNK_SIZE);
    uint8_t *flash_buf = (uint8_t *)pool_alloc(HISISPI_IO_CHUNK_SIZE);
    if (file_buf == NULL || flash_buf == NULL) {
        log_error("[hisispi] Error: out of memory allocating verify buffers\n");
        goto cleanup;
    }

    log_info("[hisispi] Verifying SPI NOR [0x%llx, 0x%llx) (%llu bytes) against '%s'\n",
             (unsigned long long)offset,
             (unsigned long long)(offset + length),
             (unsigned long long)length,
             args->input_path);

    uint64_t done = 0;
    while (done < length) {
        uint32_t chunk = (length - done > HISISPI_IO_CHUNK_SIZE)
                             ? HISISPI_IO_CHUNK_SIZE
                             : (uint32_t)(length - done);
        size_t nr = fread(file_buf, 1, (size_t)chunk, fp);
        if (nr != (size_t)chunk) {
            log_error("[hisispi] Error: short read from '%s' at offset 0x%llx (read %zu/%u)\n",
                      args->input_path, (unsigned long long)done, nr, chunk);
            goto cleanup;
        }

        uint32_t cur_off = (uint32_t)(offset + done);
        efi_status_t st = norp->Read(norp, cur_off, flash_buf, chunk);
        if (EFI_ERROR(st)) {
            log_error("[hisispi] Error: SPI Read failed at offset 0x%x (len=%u): status=0x%016llx\n",
                      cur_off, chunk, (unsigned long long)st);
            goto cleanup;
        }

        if (memcmp(file_buf, flash_buf, (size_t)chunk) != 0) {
            for (uint32_t i = 0; i < chunk; i++) {
                if (file_buf[i] != flash_buf[i]) {
                    log_error("[hisispi] VERIFY MISMATCH at flash offset 0x%llx (file offset 0x%llx): "
                              "expected 0x%02x, actual 0x%02x\n",
                              (unsigned long long)(offset + done + i),
                              (unsigned long long)(done + i),
                              (unsigned)file_buf[i],
                              (unsigned)flash_buf[i]);
                    goto cleanup;
                }
            }
        }

        done += chunk;
    }

    log_ok("[hisispi] Verify PASSED: %llu bytes match '%s'\n",
           (unsigned long long)length, args->input_path);
    ret = 0;

cleanup:
    pool_free(flash_buf);
    pool_free(file_buf);
    (void)file_close_ok(fp);
    return ret;
}

static int cmd_write(const hisispi_args_t *args) {
    if (args->input_path == NULL) {
        log_error("[hisispi] Error: 'write' requires -i/--input <file>\n");
        return 1;
    }

    FILE *fp = fopen(args->input_path, HISISPI_FOPEN_READ);
    if (fp == NULL) {
        log_error("[hisispi] Error: failed to open input file '%s' (errno=%d)\n",
                  args->input_path, errno);
        return 1;
    }

    uint64_t file_size = 0;
    if (!get_file_size(fp, &file_size)) {
        log_error("[hisispi] Error: failed to determine size of '%s'\n", args->input_path);
        (void)file_close_ok(fp);
        return 1;
    }

    uint64_t offset = args->has_offset ? args->offset : 0u;
    uint64_t length = args->has_length ? args->length : file_size;

    if (args->has_length && file_size < length) {
        log_error("[hisispi] Error: input file '%s' is only %llu bytes, smaller than --length %llu\n",
                  args->input_path,
                  (unsigned long long)file_size,
                  (unsigned long long)length);
        (void)file_close_ok(fp);
        return 1;
    }

    if (!validate_range(offset, length, true)) {
        (void)file_close_ok(fp);
        return 1;
    }

    uint64_t blocks = length / HISISPI_ERASE_BLOCK_SIZE;

    if (args->dry_run) {
        log_header("[hisispi] DRY-RUN write plan (flash will NOT be modified):\n");
        log_info("  Input file : %s\n", args->input_path);
        log_info("  Flash range: 0x%llx .. 0x%llx (%llu bytes, %llu blocks of %u bytes)\n",
                 (unsigned long long)offset,
                 (unsigned long long)(offset + length),
                 (unsigned long long)length,
                 (unsigned long long)blocks,
                 HISISPI_ERASE_BLOCK_SIZE);
        log_info("  Backup file: %s\n",
                 (args->backup_path != NULL) ? args->backup_path : "(none)");
        (void)file_close_ok(fp);
        return 0;
    }

    if (!check_safety_flag(args, "write")) {
        (void)file_close_ok(fp);
        return 1;
    }

    HISI_SPI_FLASH_PROTOCOL *norp = locate_spi_protocol();
    if (norp == NULL || norp->Read == NULL || norp->EraseWrite == NULL) {
        if (norp != NULL) {
            log_error("[hisispi] Error: HISI_SPI_FLASH_PROTOCOL missing Read/EraseWrite\n");
        }
        (void)file_close_ok(fp);
        return 1;
    }

    log_warn("\n================ DANGER: SPI NOR FLASH WRITE ================\n");
    log_warn("  Input file : %s\n", args->input_path);
    log_warn("  Flash range: 0x%llx .. 0x%llx (%llu bytes, %llu x 64 KiB blocks)\n",
             (unsigned long long)offset,
             (unsigned long long)(offset + length),
             (unsigned long long)length,
             (unsigned long long)blocks);
    log_warn("  Backup file: %s\n",
             (args->backup_path != NULL) ? args->backup_path : "(NONE - strongly recommended!)");
    log_warn("  Power loss or bad image during flashing can BRICK this board!\n");
    log_warn("=============================================================\n");

    if (!confirm_dangerous_flash()) {
        (void)file_close_ok(fp);
        return 1;
    }

    if (args->backup_path != NULL) {
        log_info("[hisispi] Backing up original flash [0x%llx, 0x%llx) -> '%s'...\n",
                 (unsigned long long)offset,
                 (unsigned long long)(offset + length),
                 args->backup_path);
        if (!dump_flash_to_file(norp, offset, length, args->backup_path, true)) {
            log_error("[hisispi] Error: backup failed; aborting BEFORE touching flash!\n");
            (void)file_close_ok(fp);
            return 1;
        }
        log_ok("[hisispi] Backup saved to '%s'\n", args->backup_path);
    }

    int ret = 1;
    uint8_t *write_buf = (uint8_t *)pool_alloc(HISISPI_ERASE_BLOCK_SIZE);
    uint8_t *verify_buf = (uint8_t *)pool_alloc(HISISPI_ERASE_BLOCK_SIZE);
    if (write_buf == NULL || verify_buf == NULL) {
        log_error("[hisispi] Error: out of memory allocating write/verify buffers\n");
        goto cleanup;
    }

    log_info("[hisispi] Writing %llu block(s) (64 KiB each) to SPI NOR...\n",
             (unsigned long long)blocks);
    for (uint64_t done = 0; done < length; done += HISISPI_ERASE_BLOCK_SIZE) {
        size_t nr = fread(write_buf, 1, HISISPI_ERASE_BLOCK_SIZE, fp);
        if (nr != HISISPI_ERASE_BLOCK_SIZE) {
            log_error("[hisispi] Error: short read from '%s' at offset 0x%llx (read %zu/%u)\n",
                      args->input_path, (unsigned long long)done, nr, HISISPI_ERASE_BLOCK_SIZE);
            goto cleanup;
        }

        uint32_t cur_off = (uint32_t)(offset + done);
        efi_status_t st = norp->EraseWrite(norp, cur_off, write_buf, HISISPI_ERASE_BLOCK_SIZE);
        if (EFI_ERROR(st)) {
            log_error("[hisispi] CRITICAL: EraseWrite failed at offset 0x%x: status=0x%016llx\n",
                      cur_off, (unsigned long long)st);
            goto cleanup;
        }
        log_verbose("[hisispi] Wrote 64 KiB block at 0x%x\n", cur_off);
    }

    log_info("[hisispi] Performing mandatory read-back verification...\n");
    if (fseek(fp, 0, SEEK_SET) != 0) {
        log_error("[hisispi] CRITICAL: failed to rewind '%s' for read-back verification\n",
                  args->input_path);
        goto cleanup;
    }

    for (uint64_t done = 0; done < length; done += HISISPI_ERASE_BLOCK_SIZE) {
        size_t nr = fread(write_buf, 1, HISISPI_ERASE_BLOCK_SIZE, fp);
        if (nr != HISISPI_ERASE_BLOCK_SIZE) {
            log_error("[hisispi] CRITICAL: failed to re-read '%s' at offset 0x%llx for verify\n",
                      args->input_path, (unsigned long long)done);
            goto cleanup;
        }

        uint32_t cur_off = (uint32_t)(offset + done);
        efi_status_t st = norp->Read(norp, cur_off, verify_buf, HISISPI_ERASE_BLOCK_SIZE);
        if (EFI_ERROR(st)) {
            log_error("[hisispi] CRITICAL: read-back failed at offset 0x%x: status=0x%016llx\n",
                      cur_off, (unsigned long long)st);
            goto cleanup;
        }

        if (memcmp(write_buf, verify_buf, HISISPI_ERASE_BLOCK_SIZE) != 0) {
            for (uint32_t i = 0; i < HISISPI_ERASE_BLOCK_SIZE; i++) {
                if (write_buf[i] != verify_buf[i]) {
                    log_error("[hisispi] CRITICAL READ-BACK VERIFY FAILURE at flash offset 0x%llx: "
                              "expected 0x%02x, actual 0x%02x! DO NOT REBOOT before restoring backup!\n",
                              (unsigned long long)(offset + done + i),
                              (unsigned)write_buf[i],
                              (unsigned)verify_buf[i]);
                    goto cleanup;
                }
            }
        }
    }

    log_ok("[hisispi] Write and read-back verification PASSED (%llu bytes, %llu x 64 KiB blocks)\n",
           (unsigned long long)length, (unsigned long long)blocks);
    ret = 0;

cleanup:
    pool_free(verify_buf);
    pool_free(write_buf);
    (void)file_close_ok(fp);
    return ret;
}

static void print_fip_report(uint64_t base_offset, const patch_bl_report_t *report) {
    size_t count = report->fips_found;
    if (count > PATCH_BL_MAX_FIPS) {
        count = PATCH_BL_MAX_FIPS;
    }
    log_info("[hisispi] Discovered %zu FIP(s) with BL31 (patched=%zu, already_patched=%zu):\n",
             report->fips_found, report->fips_patched, report->fips_already_patched);
    for (size_t i = 0; i < count; i++) {
        const patch_bl_fip_info_t *fi = &report->fips[i];
        log_info("  FIP #%zu: fip_off=0x%llx, bl31_off=0x%llx, bl31_size=0x%zx, "
                 "stub_off=0x%llx, init_sites=%zu%s\n",
                 i + 1u,
                 (unsigned long long)(base_offset + fi->fip_offset),
                 (unsigned long long)(base_offset + fi->bl31_offset),
                 fi->bl31_size,
                 (unsigned long long)(base_offset + fi->stub_offset),
                 fi->site_count,
                 fi->already_patched ? " [ALREADY PATCHED]" : "");
    }
}

static int cmd_patch_el3(const hisispi_args_t *args) {
    if (args->input_path != NULL || args->output_path != NULL) {
        log_error("[hisispi] Error: -i/--input and -o/--output are not valid with 'patch-el3'\n");
        return 1;
    }

    uint64_t offset = args->has_offset ? args->offset : 0u;
    uint64_t length = args->has_length ? args->length : (uint64_t)HISISPI_DEFAULT_SIZE;

    if (!validate_range(offset, length, true)) {
        return 1;
    }

    if (!args->dry_run && !check_safety_flag(args, "patch-el3")) {
        return 1;
    }

    HISI_SPI_FLASH_PROTOCOL *norp = locate_spi_protocol();
    if (norp == NULL || norp->Read == NULL || (!args->dry_run && norp->EraseWrite == NULL)) {
        if (norp != NULL) {
            log_error("[hisispi] Error: HISI_SPI_FLASH_PROTOCOL missing required operations\n");
        }
        return 1;
    }

    int ret = 1;
    uint8_t *orig_buf = (uint8_t *)pool_alloc((size_t)length);
    uint8_t *work_buf = (uint8_t *)pool_alloc((size_t)length);
    uint8_t *verify_buf = NULL;
    if (orig_buf == NULL || work_buf == NULL) {
        log_error("[hisispi] Error: out of memory allocating %llu-byte patch buffers\n",
                  (unsigned long long)length);
        goto cleanup;
    }

    log_info("[hisispi] Reading SPI NOR [0x%llx, 0x%llx) (%llu bytes) for EL3 MPAM scan...\n",
             (unsigned long long)offset,
             (unsigned long long)(offset + length),
             (unsigned long long)length);

    for (uint64_t done = 0; done < length; done += HISISPI_IO_CHUNK_SIZE) {
        uint32_t cur_off = (uint32_t)(offset + done);
        efi_status_t st = norp->Read(norp, cur_off, orig_buf + done, HISISPI_IO_CHUNK_SIZE);
        if (EFI_ERROR(st)) {
            log_error("[hisispi] Error: SPI Read failed at offset 0x%x: status=0x%016llx\n",
                      cur_off, (unsigned long long)st);
            goto cleanup;
        }
    }

    memcpy(work_buf, orig_buf, (size_t)length);

    patch_bl_report_t report;
    memset(&report, 0, sizeof(report));

    /*
     * Patch the in-memory working copy (flash is never touched here) so we can
     * validate every FIP and compute the exact number of changed 64 KiB erase
     * blocks even in --dry-run mode.
     */
    int patch_rc = patch_bl_scan_and_patch(work_buf, (size_t)length, false, &report);
    if (report.fips_found > 0) {
        print_fip_report(offset, &report);
    }
    if (patch_rc != 0) {
        log_error("[hisispi] Error: EL3 MPAM scan/patch failed (rc=%d); flash was NOT modified\n",
                  patch_rc);
        goto cleanup;
    }

    uint64_t changed_blocks = 0;
    for (uint64_t rel = 0; rel < length; rel += HISISPI_ERASE_BLOCK_SIZE) {
        if (memcmp(orig_buf + rel, work_buf + rel, HISISPI_ERASE_BLOCK_SIZE) != 0) {
            changed_blocks++;
            log_verbose("[hisispi] 64 KiB block 0x%llx will be modified\n",
                        (unsigned long long)(offset + rel));
        }
    }

    uint64_t total_blocks = length / HISISPI_ERASE_BLOCK_SIZE;
    log_info("[hisispi] Changed 64 KiB erase blocks: %llu / %llu\n",
             (unsigned long long)changed_blocks,
             (unsigned long long)total_blocks);

    if (args->dry_run) {
        log_ok("[hisispi] DRY-RUN complete: %zu FIP(s) patchable, %llu x 64 KiB block(s) would change (flash untouched)\n",
               report.fips_found, (unsigned long long)changed_blocks);
        ret = 0;
        goto cleanup;
    }

    if (changed_blocks == 0) {
        log_warn("[hisispi] No blocks changed; nothing to write to flash.\n");
        ret = 0;
        goto cleanup;
    }

    log_warn("\n================ DANGER: ONLINE EL3 FLASH PATCH ================\n");
    log_warn("  Flash range    : 0x%llx .. 0x%llx (%llu bytes)\n",
             (unsigned long long)offset,
             (unsigned long long)(offset + length),
             (unsigned long long)length);
    log_warn("  FIPs to patch  : %zu\n", report.fips_found);
    log_warn("  Blocks to write: %llu / %llu (64 KiB erase blocks)\n",
             (unsigned long long)changed_blocks,
             (unsigned long long)total_blocks);
    log_warn("  Backup file    : %s\n",
             (args->backup_path != NULL) ? args->backup_path : "(NONE - strongly recommended!)");
    log_warn("  Power loss or corruption during EL3 patching can BRICK this board!\n");
    log_warn("================================================================\n");

    if (!confirm_dangerous_flash()) {
        goto cleanup;
    }

    if (args->backup_path != NULL) {
        log_info("[hisispi] Writing original flash snapshot to backup '%s'...\n",
                 args->backup_path);
        if (!write_buffer_to_file(args->backup_path, orig_buf, (size_t)length)) {
            log_error("[hisispi] Error: backup failed; aborting BEFORE touching flash!\n");
            goto cleanup;
        }
        log_ok("[hisispi] Backup saved to '%s'\n", args->backup_path);
    }

    verify_buf = (uint8_t *)pool_alloc(HISISPI_ERASE_BLOCK_SIZE);
    if (verify_buf == NULL) {
        log_error("[hisispi] Error: out of memory allocating verify buffer\n");
        goto cleanup;
    }

    log_info("[hisispi] Writing %llu changed 64 KiB block(s) to SPI NOR...\n",
             (unsigned long long)changed_blocks);
    for (uint64_t rel = 0; rel < length; rel += HISISPI_ERASE_BLOCK_SIZE) {
        if (memcmp(orig_buf + rel, work_buf + rel, HISISPI_ERASE_BLOCK_SIZE) == 0) {
            continue;
        }
        uint32_t cur_off = (uint32_t)(offset + rel);
        efi_status_t st = norp->EraseWrite(norp, cur_off, work_buf + rel, HISISPI_ERASE_BLOCK_SIZE);
        if (EFI_ERROR(st)) {
            log_error("[hisispi] CRITICAL: EraseWrite failed at offset 0x%x: status=0x%016llx\n",
                      cur_off, (unsigned long long)st);
            goto cleanup;
        }
        log_verbose("[hisispi] Patched 64 KiB block at 0x%x\n", cur_off);
    }

    log_info("[hisispi] Performing mandatory read-back verification of %llu written block(s)...\n",
             (unsigned long long)changed_blocks);
    for (uint64_t rel = 0; rel < length; rel += HISISPI_ERASE_BLOCK_SIZE) {
        if (memcmp(orig_buf + rel, work_buf + rel, HISISPI_ERASE_BLOCK_SIZE) == 0) {
            continue;
        }
        uint32_t cur_off = (uint32_t)(offset + rel);
        efi_status_t st = norp->Read(norp, cur_off, verify_buf, HISISPI_ERASE_BLOCK_SIZE);
        if (EFI_ERROR(st)) {
            log_error("[hisispi] CRITICAL: read-back failed at offset 0x%x: status=0x%016llx\n",
                      cur_off, (unsigned long long)st);
            goto cleanup;
        }
        if (memcmp(verify_buf, work_buf + rel, HISISPI_ERASE_BLOCK_SIZE) != 0) {
            for (uint32_t i = 0; i < HISISPI_ERASE_BLOCK_SIZE; i++) {
                if (verify_buf[i] != work_buf[rel + i]) {
                    log_error("[hisispi] CRITICAL READ-BACK VERIFY FAILURE at flash offset 0x%llx: "
                              "expected 0x%02x, actual 0x%02x! DO NOT REBOOT before restoring backup!\n",
                              (unsigned long long)(offset + rel + i),
                              (unsigned)work_buf[rel + i],
                              (unsigned)verify_buf[i]);
                    goto cleanup;
                }
            }
        }
    }

    log_ok("[hisispi] EL3 patch applied and verified (%zu FIP(s), %llu x 64 KiB block(s) updated)\n",
           report.fips_found, (unsigned long long)changed_blocks);
    ret = 0;

cleanup:
    pool_free(verify_buf);
    pool_free(work_buf);
    pool_free(orig_buf);
    return ret;
}

static const char *hisispi_slot_state_name(
    patch_ncl_slot_state_t st,
    bool already_patched,
    bool planned
) {
    switch (st) {
    case PATCH_NCL_SLOT_EMPTY:
        return "EMPTY";
    case PATCH_NCL_SLOT_UNPATCHED:
        return "NOT PATCHED";
    case PATCH_NCL_SLOT_PATCHED:
        return (planned && !already_patched) ? "NOT PATCHED -> PATCHED" : "PATCHED";
    case PATCH_NCL_SLOT_UNSUPPORTED:
        return "UNSUPPORTED";
    case PATCH_NCL_SLOT_INVALID:
        return "INVALID";
    default:
        return "UNKNOWN";
    }
}

static const char *hisispi_pll1_state_name(
    patch_ncl_pll1_state_t st,
    bool already_patched,
    bool planned
) {
    switch (st) {
    case PATCH_NCL_PLL1_UNPATCHED:
        return "UNPATCHED (1000 MHz)";
    case PATCH_NCL_PLL1_PATCHED:
        return (planned && !already_patched) ? "1000 MHz -> 2000 MHz" : "2000 MHz";
    case PATCH_NCL_PLL1_INVALID:
        return "INVALID";
    default:
        return "UNKNOWN";
    }
}

static const char *hisispi_profile_name(patch_ncl_profile_t profile) {
    switch (profile) {
    case PATCH_NCL_PROFILE_D920L11_PORT0_MAC0:
        return "D920L11 Port 0/MAC 0";
    case PATCH_NCL_PROFILE_D920S10_PORT1_MAC2:
        return "D920S10 Port 1/MAC 2";
    default:
        return NULL;
    }
}

static void print_ncl_report(
    const patch_ncl_report_t *report,
    bool want_pll1,
    bool pll1_only,
    bool planned
) {
    if (pll1_only) {
        log_info("[hisispi] NCL region: skipped (--pll1-only)\n");
    } else {
        log_info("[hisispi] Inspected %u NCL slot(s) (found=%zu, %s=%zu, already_patched=%zu%s):\n",
                 (unsigned)PATCH_NCL_SLOT_COUNT,
                 report->slots_found,
                 planned ? "to_patch" : "patched",
                 report->slots_patched,
                 report->slots_already_patched,
                 report->ncl_skipped ? ", SKIPPED" : "");
        for (size_t i = 0; i < PATCH_NCL_SLOT_COUNT; i++) {
            const patch_ncl_slot_info_t *si = &report->slots[i];
            if (si->state == PATCH_NCL_SLOT_EMPTY) {
                log_info("  Slot #%zu at 0x%08zx: EMPTY (all 0xFF)\n", i + 1u, si->slot_offset);
            } else if (si->state == PATCH_NCL_SLOT_INVALID) {
                log_info("  Slot #%zu at 0x%08zx: INVALID\n", i + 1u, si->slot_offset);
            } else {
                const char *prof = hisispi_profile_name(si->profile);
                if (prof != NULL) {
                    log_info("  Slot #%zu at 0x%08zx [%s]: %s (media=0x%02x, phy=0x%02x, speed_ability=0x%04x, default_speed=0x%02x)%s%s\n",
                             i + 1u,
                             si->slot_offset,
                             prof,
                             hisispi_slot_state_name(si->state, si->already_patched, planned),
                             (unsigned)si->media_type,
                             (unsigned)si->phy_addr,
                             (unsigned)si->speed_ability,
                             (unsigned)si->default_speed,
                             si->legacy_dac_an_on ? " [LEGACY DAC AN-ON]" : "",
                             si->already_patched ? " [ALREADY PATCHED]" : "");
                } else {
                    log_info("  Slot #%zu at 0x%08zx: %s (media=0x%02x, phy=0x%02x, speed_ability=0x%04x, default_speed=0x%02x)%s\n",
                             i + 1u,
                             si->slot_offset,
                             hisispi_slot_state_name(si->state, si->already_patched, planned),
                             (unsigned)si->media_type,
                             (unsigned)si->phy_addr,
                             (unsigned)si->speed_ability,
                             (unsigned)si->default_speed,
                             si->already_patched ? " [ALREADY PATCHED]" : "");
                }
            }
        }
    }

    if (want_pll1) {
        log_info("[hisispi] Discovered %zu FV00 NIC_PLL1 site(s) (%s=%zu, already_2g=%zu, invalid=%zu):\n",
                 report->pll1_sites_found,
                 planned ? "to_patch" : "patched",
                 report->pll1_sites_patched,
                 report->pll1_sites_already_patched,
                 report->pll1_sites_invalid);
        size_t count = report->pll1_sites_found;
        if (count > PATCH_NCL_MAX_PLL1_SITES) {
            count = PATCH_NCL_MAX_PLL1_SITES;
        }
        for (size_t i = 0; i < count; i++) {
            const patch_ncl_pll1_site_info_t *s = &report->pll1_sites[i];
            log_info("  PLL1 #%zu: fv=0x%08zx, ffs=0x%08zx, site=0x%08zx, movk=[0x%08zx, 0x%08zx], reg=x%u [%s]%s\n",
                     i + 1u,
                     s->fv_offset,
                     s->ffs_offset,
                     s->site_offset,
                     s->movk_pd_offset,
                     s->movk_pu_offset,
                     (unsigned)s->base_reg,
                     hisispi_pll1_state_name(s->state, s->already_patched, planned),
                     s->already_patched ? " [ALREADY 2000 MHz]" : "");
        }
    }
}

static void hisispi_probe_imp_cge_stub(
    HISI_SPI_FLASH_PROTOCOL *norp,
    patch_ncl_report_t *report
) {
    if (norp == NULL || norp->Read == NULL || report == NULL || report->imp_checked) {
        return;
    }

    uint8_t ver_chunk[PATCH_NCL_IMP_VER_SIZE];
    uint8_t stub_chunk[PATCH_NCL_IMP_CGE_STUB_SIZE];

    if (EFI_ERROR(norp->Read(norp, PATCH_NCL_IMP_VER_OFFSET, ver_chunk, sizeof(ver_chunk))) ||
        EFI_ERROR(norp->Read(norp, PATCH_NCL_IMP_CGE_STUB_OFFSET, stub_chunk, sizeof(stub_chunk)))) {
        return;
    }

    report->imp_checked = true;
    report->imp_cge_stubbed = patch_ncl_check_imp_chunks(
        ver_chunk,
        stub_chunk,
        report->imp_version,
        sizeof(report->imp_version)
    );
}

static int cmd_patch_ncl(const hisispi_args_t *args) {
    if (args->input_path != NULL || args->output_path != NULL) {
        log_error("[hisispi] Error: -i/--input and -o/--output are not valid with 'patch-ncl'\n");
        return args->verify ? 2 : 1;
    }

    if (args->dry_run && args->verify) {
        log_error("[hisispi] Error: --dry-run and --verify cannot be used together\n");
        return 2;
    }

    if (args->verify && args->backup_path != NULL) {
        log_error("[hisispi] Error: --backup cannot be used with --verify\n");
        return 2;
    }

    if (args->no_pll1 && args->pll1_only) {
        log_error("[hisispi] Error: --no-pll1 and --pll1-only cannot be used together\n");
        return args->verify ? 2 : 1;
    }

    if (args->no_pll1 && args->nic_pll1_2g) {
        log_error("[hisispi] Error: --no-pll1 and --nic-pll1-2g cannot be used together\n");
        return args->verify ? 2 : 1;
    }

    if (args->pll1_only && args->nic_pll1_2g) {
        log_error("[hisispi] Error: --nic-pll1-2g and --pll1-only cannot be used together\n");
        return args->verify ? 2 : 1;
    }

    if (args->pll1_only && args->default_speed_25g) {
        log_error("[hisispi] Error: --pll1-only cannot be combined with --default-speed-25g / --set-default-25g\n");
        return args->verify ? 2 : 1;
    }

    bool want_pll1 = !args->no_pll1;

    uint64_t def_offset = args->pll1_only
                              ? (uint64_t)PATCH_NCL_FV_SCAN_MIN_OFFSET
                              : (uint64_t)PATCH_NCL_REGION_OFFSET;
    uint64_t offset = args->has_offset ? args->offset : def_offset;

    uint64_t def_length;
    if (want_pll1) {
        def_length = (offset < (uint64_t)HISISPI_DEFAULT_SIZE)
                         ? ((uint64_t)HISISPI_DEFAULT_SIZE - offset)
                         : 0u;
    } else {
        def_length = (uint64_t)PATCH_NCL_REGION_SIZE;
    }

    uint64_t length = args->has_length ? args->length : def_length;

    if (!validate_range(offset, length, true)) {
        return args->verify ? 2 : 1;
    }

    if (!args->pll1_only) {
        if (offset > (uint64_t)PATCH_NCL_REGION_OFFSET ||
            offset + length < (uint64_t)PATCH_NCL_MIN_IMAGE_SIZE) {
            log_error("[hisispi] Error: range [0x%llx, 0x%llx) must cover NCL region [0x%08x, 0x%08x)\n",
                      (unsigned long long)offset,
                      (unsigned long long)(offset + length),
                      (unsigned)PATCH_NCL_REGION_OFFSET,
                      (unsigned)PATCH_NCL_MIN_IMAGE_SIZE);
            return args->verify ? 2 : 1;
        }
    }

    if (want_pll1 && offset + length <= (uint64_t)PATCH_NCL_FV_SCAN_MIN_OFFSET) {
        log_error("[hisispi] Error: range [0x%llx, 0x%llx) does not reach FV00 region (>= 0x%08x)\n",
                  (unsigned long long)offset,
                  (unsigned long long)(offset + length),
                  (unsigned)PATCH_NCL_FV_SCAN_MIN_OFFSET);
        return args->verify ? 2 : 1;
    }

    if (!args->dry_run && !args->verify && !check_safety_flag(args, "patch-ncl")) {
        return 1;
    }

    HISI_SPI_FLASH_PROTOCOL *norp = locate_spi_protocol();
    if (norp == NULL || norp->Read == NULL ||
        (!args->dry_run && !args->verify && norp->EraseWrite == NULL)) {
        if (norp != NULL) {
            log_error("[hisispi] Error: HISI_SPI_FLASH_PROTOCOL missing required operations\n");
        }
        return args->verify ? 2 : 1;
    }

    int ret = args->verify ? 2 : 1;
    uint8_t *orig_buf = (uint8_t *)pool_alloc((size_t)length);
    uint8_t *work_buf = args->verify ? NULL : (uint8_t *)pool_alloc((size_t)length);
    uint8_t *verify_buf = NULL;
    if (orig_buf == NULL || (!args->verify && work_buf == NULL)) {
        log_error("[hisispi] Error: out of memory allocating %llu-byte patch buffers\n",
                  (unsigned long long)length);
        goto cleanup;
    }

    log_info("[hisispi] Reading SPI NOR [0x%llx, 0x%llx) (%llu bytes) for %s...\n",
             (unsigned long long)offset,
             (unsigned long long)(offset + length),
             (unsigned long long)length,
             args->pll1_only ? "FV00 NIC_PLL1 scan"
                             : (want_pll1 ? "NCL 25G + FV00 NIC_PLL1 scan"
                                          : "Hi1620 25G NCL scan"));

    for (uint64_t done = 0; done < length; done += HISISPI_IO_CHUNK_SIZE) {
        uint32_t cur_off = (uint32_t)(offset + done);
        efi_status_t st = norp->Read(norp, cur_off, orig_buf + done, HISISPI_IO_CHUNK_SIZE);
        if (EFI_ERROR(st)) {
            log_error("[hisispi] Error: SPI Read failed at offset 0x%x: status=0x%016llx\n",
                      cur_off, (unsigned long long)st);
            goto cleanup;
        }
    }

    patch_ncl_options_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.dry_run = false;
    opts.set_default_speed_25g = args->default_speed_25g;
    opts.no_pll1 = args->no_pll1;
    opts.patch_nic_pll1_2g = args->nic_pll1_2g;
    opts.pll1_only = args->pll1_only;

    patch_ncl_report_t report;
    memset(&report, 0, sizeof(report));

    if (args->verify) {
        int vrc = patch_ncl_verify_slice(orig_buf, (size_t)length, (size_t)offset, &opts, &report);
        hisispi_probe_imp_cge_stub(norp, &report);
        print_ncl_report(&report, want_pll1, args->pll1_only, false);
        if (report.imp_cge_stubbed) {
            patch_ncl_warn_imp_cge_stub(report.imp_version);
        }
        if (vrc == 0) {
            log_ok("[hisispi] Verify PASSED: target patch state verified\n");
            ret = 0;
        } else if (vrc == 1) {
            log_warn("[hisispi] Verify: target is NOT fully patched yet\n");
            ret = 1;
        } else {
            log_error("[hisispi] Error: verify failed (invalid/corrupt or unsupported flash contents)\n");
            ret = 2;
        }
        goto cleanup;
    }

    memcpy(work_buf, orig_buf, (size_t)length);

    int patch_rc = patch_ncl_scan_and_patch_slice(
        work_buf,
        (size_t)length,
        (size_t)offset,
        &opts,
        &report
    );
    bool imp_checked_in_lib = report.imp_checked;
    if (!imp_checked_in_lib) {
        hisispi_probe_imp_cge_stub(norp, &report);
    }
    print_ncl_report(&report, want_pll1, args->pll1_only, true);
    if (!imp_checked_in_lib && report.imp_cge_stubbed) {
        patch_ncl_warn_imp_cge_stub(report.imp_version);
    }
    if (patch_rc != 0) {
        log_error("[hisispi] Error: patch-ncl scan/patch failed (rc=%d); flash was NOT modified\n",
                  patch_rc);
        goto cleanup;
    }

    uint64_t changed_blocks = 0;
    for (uint64_t rel = 0; rel < length; rel += HISISPI_ERASE_BLOCK_SIZE) {
        if (memcmp(orig_buf + rel, work_buf + rel, HISISPI_ERASE_BLOCK_SIZE) != 0) {
            changed_blocks++;
            log_verbose("[hisispi] 64 KiB block 0x%llx will be modified\n",
                        (unsigned long long)(offset + rel));
        }
    }

    uint64_t total_blocks = length / HISISPI_ERASE_BLOCK_SIZE;
    log_info("[hisispi] Changed 64 KiB erase blocks: %llu / %llu\n",
             (unsigned long long)changed_blocks,
             (unsigned long long)total_blocks);

    if (args->dry_run) {
        log_ok("[hisispi] DRY-RUN complete: NCL slots=%zu%s, FV00 PLL1 sites=%zu, %llu x 64 KiB block(s) would change (flash untouched)\n",
               report.slots_patched,
               report.ncl_skipped ? " (skipped)" : "",
               report.pll1_sites_patched,
               (unsigned long long)changed_blocks);
        ret = 0;
        goto cleanup;
    }

    if (changed_blocks == 0) {
        log_warn("[hisispi] No blocks changed; nothing to write to flash.\n");
        ret = 0;
        goto cleanup;
    }

    log_warn("\n================ DANGER: ONLINE NCL / PLL1 FLASH PATCH ================\n");
    log_warn("  Flash range    : 0x%llx .. 0x%llx (%llu bytes)\n",
             (unsigned long long)offset,
             (unsigned long long)(offset + length),
             (unsigned long long)length);
    if (report.ncl_skipped) {
        log_warn("  NCL slots      : skipped\n");
    } else {
        log_warn("  NCL slots      : %zu to patch (default_speed=%s)\n",
                 report.slots_patched,
                 args->default_speed_25g ? "25G (0x02)" : "unchanged");
    }
    if (want_pll1) {
        log_warn("  FV00 NIC_PLL1  : %zu / %zu site(s) to patch to 2000 MHz\n",
                 report.pll1_sites_patched,
                 report.pll1_sites_found);
    }
    log_warn("  Blocks to write: %llu / %llu (64 KiB erase blocks)\n",
             (unsigned long long)changed_blocks,
             (unsigned long long)total_blocks);
    log_warn("  Backup file    : %s\n",
             (args->backup_path != NULL) ? args->backup_path : "(NONE - strongly recommended!)");
    log_warn("  Power loss or corruption during flashing can BRICK this board!\n");
    log_warn("=======================================================================\n");

    if (!confirm_dangerous_flash()) {
        goto cleanup;
    }

    if (args->backup_path != NULL) {
        log_info("[hisispi] Writing original flash snapshot to backup '%s'...\n",
                 args->backup_path);
        if (!write_buffer_to_file(args->backup_path, orig_buf, (size_t)length)) {
            log_error("[hisispi] Error: backup failed; aborting BEFORE touching flash!\n");
            goto cleanup;
        }
        log_ok("[hisispi] Backup saved to '%s'\n", args->backup_path);
    }

    verify_buf = (uint8_t *)pool_alloc(HISISPI_ERASE_BLOCK_SIZE);
    if (verify_buf == NULL) {
        log_error("[hisispi] Error: out of memory allocating verify buffer\n");
        goto cleanup;
    }

    log_info("[hisispi] Writing %llu changed 64 KiB block(s) to SPI NOR...\n",
             (unsigned long long)changed_blocks);
    for (uint64_t rel = 0; rel < length; rel += HISISPI_ERASE_BLOCK_SIZE) {
        if (memcmp(orig_buf + rel, work_buf + rel, HISISPI_ERASE_BLOCK_SIZE) == 0) {
            continue;
        }
        uint32_t cur_off = (uint32_t)(offset + rel);
        efi_status_t st = norp->EraseWrite(norp, cur_off, work_buf + rel, HISISPI_ERASE_BLOCK_SIZE);
        if (EFI_ERROR(st)) {
            log_error("[hisispi] CRITICAL: EraseWrite failed at offset 0x%x: status=0x%016llx\n",
                      cur_off, (unsigned long long)st);
            goto cleanup;
        }
        log_verbose("[hisispi] Patched 64 KiB block at 0x%x\n", cur_off);
    }

    log_info("[hisispi] Performing mandatory read-back verification of %llu written block(s)...\n",
             (unsigned long long)changed_blocks);
    for (uint64_t rel = 0; rel < length; rel += HISISPI_ERASE_BLOCK_SIZE) {
        if (memcmp(orig_buf + rel, work_buf + rel, HISISPI_ERASE_BLOCK_SIZE) == 0) {
            continue;
        }
        uint32_t cur_off = (uint32_t)(offset + rel);
        efi_status_t st = norp->Read(norp, cur_off, verify_buf, HISISPI_ERASE_BLOCK_SIZE);
        if (EFI_ERROR(st)) {
            log_error("[hisispi] CRITICAL: read-back failed at offset 0x%x: status=0x%016llx\n",
                      cur_off, (unsigned long long)st);
            goto cleanup;
        }
        if (memcmp(verify_buf, work_buf + rel, HISISPI_ERASE_BLOCK_SIZE) != 0) {
            for (uint32_t i = 0; i < HISISPI_ERASE_BLOCK_SIZE; i++) {
                if (verify_buf[i] != work_buf[rel + i]) {
                    log_error("[hisispi] CRITICAL READ-BACK VERIFY FAILURE at flash offset 0x%llx: "
                              "expected 0x%02x, actual 0x%02x! DO NOT REBOOT before restoring backup!\n",
                              (unsigned long long)(offset + rel + i),
                              (unsigned)work_buf[rel + i],
                              (unsigned)verify_buf[i]);
                    goto cleanup;
                }
            }
        }
    }

    log_ok("[hisispi] Patch applied and verified (NCL slots=%zu, FV00 PLL1 sites=%zu, %llu x 64 KiB block(s) updated)\n",
           report.slots_patched, report.pll1_sites_patched, (unsigned long long)changed_blocks);
    ret = 0;

cleanup:
    pool_free(verify_buf);
    pool_free(work_buf);
    pool_free(orig_buf);
    return ret;
}

static bool hisispi_argv_has_verify(int argc, char **argv) {
    if (argv == NULL) {
        return false;
    }
    for (int i = 1; i < argc; i++) {
        if (argv[i] == NULL) {
            continue;
        }
        if (strcmp(argv[i], "--") == 0) {
            break;
        }
        if (strcmp(argv[i], "--verify") == 0 ||
            strncmp(argv[i], "--verify=", 9u) == 0) {
            return true;
        }
    }
    return false;
}

int hisispi_run(int argc, char **argv) {
    log_set_level(LOG_LEVEL_NORMAL);

    if (argc <= 1 || argv == NULL) {
        print_usage();
        return 0;
    }

    int parse_err_rc = hisispi_argv_has_verify(argc, argv) ? 2 : 1;

    hisispi_args_t args;
    memset(&args, 0, sizeof(args));

    cli_parser_t parser;
    cli_parser_init(&parser, argc, argv, g_hisispi_opts,
                    sizeof(g_hisispi_opts) / sizeof(g_hisispi_opts[0]));

    const char *opt_arg = NULL;
    int id;
    while ((id = cli_parser_next(&parser, &opt_arg)) != CLI_RESULT_END) {
        switch (id) {
            case OPT_HELP:
                print_usage();
                return 0;
            case OPT_INPUT:
                args.input_path = opt_arg;
                break;
            case OPT_OUTPUT:
                args.output_path = opt_arg;
                break;
            case OPT_OFFSET:
                if (!cli_parse_u64_size(opt_arg, &args.offset)) {
                    log_error("[hisispi] Error: invalid --offset value '%s'\n",
                              opt_arg ? opt_arg : "");
                    return parse_err_rc;
                }
                args.has_offset = true;
                break;
            case OPT_LENGTH:
                if (!cli_parse_u64_size(opt_arg, &args.length)) {
                    log_error("[hisispi] Error: invalid --length value '%s'\n",
                              opt_arg ? opt_arg : "");
                    return parse_err_rc;
                }
                args.has_length = true;
                break;
            case OPT_BACKUP:
                args.backup_path = opt_arg;
                break;
            case OPT_DRY_RUN:
                args.dry_run = true;
                break;
            case OPT_VERBOSE:
                log_set_level(LOG_LEVEL_VERBOSE);
                break;
            case OPT_QUIET:
                log_set_level(LOG_LEVEL_QUIET);
                break;
            case OPT_SAFETY_BRICK:
                args.safety_confirmed = true;
                break;
            case OPT_DEFAULT_SPEED_25G:
                args.default_speed_25g = true;
                break;
            case OPT_NO_PLL1:
                args.no_pll1 = true;
                break;
            case OPT_NIC_PLL1_2G:
                args.nic_pll1_2g = true;
                break;
            case OPT_PLL1_ONLY:
                args.pll1_only = true;
                break;
            case OPT_VERIFY:
                args.verify = true;
                break;
            case CLI_RESULT_POSITIONAL:
                if (args.subcmd == NULL) {
                    args.subcmd = opt_arg;
                } else {
                    log_error("[hisispi] Error: unexpected positional argument '%s'\n",
                              opt_arg ? opt_arg : "");
                    return parse_err_rc;
                }
                break;
            case CLI_RESULT_UNKNOWN:
                log_error("[hisispi] Error: unknown option '%s'\n",
                          parser.err_opt ? parser.err_opt : "");
                return parse_err_rc;
            case CLI_RESULT_MISSING_ARG:
                log_error("[hisispi] Error: option '%s' requires an argument\n",
                          parser.err_opt ? parser.err_opt : "");
                return parse_err_rc;
            case CLI_RESULT_UNEXPECTED_ARG:
                log_error("[hisispi] Error: option '%s' does not accept an argument\n",
                          parser.err_opt ? parser.err_opt : "");
                return parse_err_rc;
            default:
                log_error("[hisispi] Error: CLI parse failure (%d)\n", id);
                return parse_err_rc;
        }
    }

    if (args.subcmd == NULL) {
        log_error("[hisispi] Error: missing subcommand (use --help for usage)\n");
        return parse_err_rc;
    }

    uint64_t midr = arch_read_midr_el1();
    if (!platform_is_hi1620_midr(midr)) {
        log_error("[hisispi] REFUSED: unsupported CPU MIDR_EL1=0x%016llx "
                  "(expected Hi1620 0x%08llx)\n",
                  (unsigned long long)midr,
                  (unsigned long long)HI1620_MIDR_VALUE);
        return args.verify ? 2 : 1;
    }

    if (strcmp(args.subcmd, "patch-ncl") == 0) {
        return cmd_patch_ncl(&args);
    }

    if (args.no_pll1 || args.nic_pll1_2g || args.pll1_only || args.verify || args.default_speed_25g) {
        log_error("[hisispi] Error: --default-speed-25g, --no-pll1, --nic-pll1-2g, --pll1-only, and --verify are only valid with 'patch-ncl'\n");
        return args.verify ? 2 : 1;
    }

    if (strcmp(args.subcmd, "read") == 0) {
        return cmd_read(&args);
    }
    if (strcmp(args.subcmd, "verify") == 0) {
        return cmd_verify(&args);
    }
    if (strcmp(args.subcmd, "write") == 0) {
        return cmd_write(&args);
    }
    if (strcmp(args.subcmd, "patch-el3") == 0) {
        return cmd_patch_el3(&args);
    }

    log_error("[hisispi] Error: unknown subcommand '%s' (expected read, verify, write, patch-el3, or patch-ncl)\n",
              args.subcmd);
    return 1;
}

#ifndef UNIT_TEST
int main(int argc, char **argv) {
    return hisispi_run(argc, argv);
}
#endif
