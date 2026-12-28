#include "uefi/uefi_helpers.h"
#include "common/log.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define ACPI_UNINSTALL_MAX_ITERATIONS 65536U

int uefi_acpi_uninstall_by_sig(
    EFI_ACPI_SDT_PROTOCOL *acpi_sdt,
    EFI_ACPI_TABLE_PROTOCOL *acpi_table,
    uint32_t signature,
    const char *log_prefix,
    size_t *out_uninstalled
) {
    const char *prefix = (log_prefix != NULL && log_prefix[0] != '\0') ? log_prefix : "acpi";

    if (out_uninstalled != NULL) {
        *out_uninstalled = 0;
    }

    if (acpi_table == NULL || acpi_table->UninstallAcpiTable == NULL ||
        acpi_sdt == NULL || acpi_sdt->GetAcpiTable == NULL) {
        log_error("%s: ACPI protocols unavailable\n", prefix);
        return -1;
    }

    char target_sig[5];
    memcpy(target_sig, &signature, 4);
    target_sig[4] = '\0';

    uintn_t idx = 0;
    size_t uninstalled = 0;
    bool have_last_uninstalled_key = false;
    uintn_t last_uninstalled_key = 0;
    bool finished = false;
    int rc = 0;

    for (uintn_t iter = 0; iter < ACPI_UNINSTALL_MAX_ITERATIONS; iter++) {
        EFI_ACPI_SDT_HEADER *table = NULL;
        EFI_ACPI_TABLE_VERSION version = 0;
        uintn_t key = 0;

        efi_status_t ret = acpi_sdt->GetAcpiTable(idx, &table, &version, &key);
        if (ret == EFI_NOT_FOUND) {
            finished = true;
            break;
        }
        if (EFI_ERROR(ret)) {
            log_error("%s: GetAcpiTable(%llu) failed: 0x%016llx\n",
                      prefix, (unsigned long long)idx, (unsigned long long)ret);
            rc = -1;
            break;
        }
        if (table == NULL) {
            have_last_uninstalled_key = false;
            idx++;
            continue;
        }

        char sig[5];
        memcpy(sig, &table->Signature, 4);
        sig[4] = '\0';
        log_verbose("%s: table[%llu] = \"%s\" (key=0x%llx)\n",
                    prefix, (unsigned long long)idx, sig, (unsigned long long)key);

        if (table->Signature == signature) {
            if (have_last_uninstalled_key && key == last_uninstalled_key) {
                log_error("%s: %s key 0x%016llx still present after uninstall\n",
                          prefix, target_sig, (unsigned long long)key);
                rc = -1;
                break;
            }

            log_info("%s: uninstalling %s at index %llu (key=0x%llx)\n",
                     prefix, target_sig, (unsigned long long)idx, (unsigned long long)key);
            ret = acpi_table->UninstallAcpiTable(acpi_table, key);
            if (EFI_ERROR(ret)) {
                log_error("%s: UninstallAcpiTable(key=0x%016llx) failed: 0x%016llx\n",
                          prefix, (unsigned long long)key, (unsigned long long)ret);
                rc = -1;
                break;
            }

            uninstalled++;
            have_last_uninstalled_key = true;
            last_uninstalled_key = key;
            /* Do not increment idx: subsequent tables shift down after removal. */
            continue;
        }

        have_last_uninstalled_key = false;
        idx++;
    }

    if (rc == 0 && !finished) {
        log_error("%s: exceeded %u ACPI table scan iterations\n",
                  prefix, (unsigned)ACPI_UNINSTALL_MAX_ITERATIONS);
        rc = -1;
    }

    if (out_uninstalled != NULL) {
        *out_uninstalled = uninstalled;
    }

    return rc;
}
