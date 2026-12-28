#include "core/chainload.h"

#include "common/log.h"
#include "uefi/uefi_devpath.h"
#include "uefi/uefi_env.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHAINLOAD_WPATH_MAX 512U
#define CHAINLOAD_TEXT_MAX  512U

static const char *const k_default_bootmgr_paths[] = {
    "\\EFI\\Microsoft\\Boot\\bootmgfw.efi",
    "\\EFI\\Microsoft\\Boot\\cdboot_noprompt.efi",
    "\\EFI\\Microsoft\\Boot\\bootmgr.efi",
};

static const char *select_bootmgr_path(const char *override_path) {
    if (override_path != NULL) {
        if (override_path[0] == '\0') {
            log_error("chainload: empty override path\n");
            return NULL;
        }
        return override_path;
    }

#if defined(IN_UEFI)
    size_t count = sizeof(k_default_bootmgr_paths) / sizeof(k_default_bootmgr_paths[0]);
    for (size_t i = 0; i < count; i++) {
        FILE *f = fopen(k_default_bootmgr_paths[i], "*");
        if (f != NULL) {
            fclose(f);
            return k_default_bootmgr_paths[i];
        }
    }
    log_error("chainload: failed to locate Windows boot manager on ESP\n");
    return NULL;
#else
    return k_default_bootmgr_paths[0];
#endif
}

int chainload_bootmgr(const char *override_path) {
    if (BS == NULL || IM == NULL || LIP == NULL || LIP->DeviceHandle == NULL) {
        log_error("chainload: UEFI Boot Services or LoadedImage handle unavailable\n");
        return 1;
    }

    const char *chosen_path = select_bootmgr_path(override_path);
    if (chosen_path == NULL) {
        return 1;
    }

    size_t path_len = strlen(chosen_path);
    if (path_len == 0 || path_len >= CHAINLOAD_WPATH_MAX) {
        log_error("chainload: path length %zu out of range (max %u)\n",
                  path_len, (unsigned)(CHAINLOAD_WPATH_MAX - 1U));
        return 1;
    }

    wchar_t wpath[CHAINLOAD_WPATH_MAX];
    size_t wlen = mbstowcs(wpath, chosen_path, CHAINLOAD_WPATH_MAX - 1U);
    if (wlen == (size_t)-1 || wlen >= CHAINLOAD_WPATH_MAX) {
        log_error("chainload: failed to convert path '%s'\n", chosen_path);
        return 1;
    }
    wpath[wlen] = (wchar_t)0;

    efi_guid_t dpftp_guid = EFI_DEVICE_PATH_FROM_TEXT_PROTOCOL_GUID;
    EFI_DEVICE_PATH_FROM_TEXT_PROTOCOL *dpftp = NULL;
    efi_status_t ret = BS->LocateProtocol(&dpftp_guid, NULL, (void **)&dpftp);
    if (EFI_ERROR(ret) || dpftp == NULL || dpftp->ConvertTextToDevicePath == NULL) {
        log_error("chainload: LocateProtocol(DevicePathFromText) failed: 0x%016llx\n",
                  (unsigned long long)ret);
        return 1;
    }

    efi_guid_t dpttp_guid = EFI_DEVICE_PATH_TO_TEXT_PROTOCOL_GUID;
    EFI_DEVICE_PATH_TO_TEXT_PROTOCOL *dpttp = NULL;
    ret = BS->LocateProtocol(&dpttp_guid, NULL, (void **)&dpttp);
    if (EFI_ERROR(ret) || dpttp == NULL || dpttp->ConvertDevicePathToText == NULL) {
        log_error("chainload: LocateProtocol(DevicePathToText) failed: 0x%016llx\n",
                  (unsigned long long)ret);
        return 1;
    }

    efi_guid_t dpup_guid = EFI_DEVICE_PATH_UTILITIES_PROTOCOL_GUID;
    EFI_DEVICE_PATH_UTILITIES_PROTOCOL *dpup = NULL;
    ret = BS->LocateProtocol(&dpup_guid, NULL, (void **)&dpup);
    if (EFI_ERROR(ret) || dpup == NULL || dpup->AppendDevicePath == NULL) {
        log_error("chainload: LocateProtocol(DevicePathUtilities) failed: 0x%016llx\n",
                  (unsigned long long)ret);
        return 1;
    }

    efi_guid_t dpp_guid = EFI_DEVICE_PATH_PROTOCOL_GUID;
    EFI_DEVICE_PATH_PROTOCOL *dev_node = NULL;
    ret = BS->OpenProtocol(
        LIP->DeviceHandle,
        &dpp_guid,
        (void **)&dev_node,
        IM,
        NULL,
        EFI_OPEN_PROTOCOL_GET_PROTOCOL
    );
    if (EFI_ERROR(ret) || dev_node == NULL) {
        log_error("chainload: OpenProtocol(DevicePath) failed: 0x%016llx\n",
                  (unsigned long long)ret);
        return 1;
    }

    EFI_DEVICE_PATH_PROTOCOL *text_dp = NULL;
    EFI_DEVICE_PATH_PROTOCOL *full_dp = NULL;
    wchar_t *dp_text = NULL;
    int rc = 1;

    text_dp = dpftp->ConvertTextToDevicePath(wpath);
    if (text_dp == NULL) {
        log_error("chainload: ConvertTextToDevicePath('%s') failed\n", chosen_path);
        goto cleanup;
    }

    full_dp = dpup->AppendDevicePath(dev_node, text_dp);
    if (full_dp == NULL) {
        log_error("chainload: AppendDevicePath('%s') failed\n", chosen_path);
        goto cleanup;
    }

    BS->FreePool(text_dp);
    text_dp = NULL;

    dp_text = dpttp->ConvertDevicePathToText(full_dp, 0, 0);
    if (dp_text != NULL) {
        char text_buf[CHAINLOAD_TEXT_MAX];
        text_buf[0] = '\0';
        size_t n = wcstombs(text_buf, dp_text, sizeof(text_buf) - 1U);
        if (n == (size_t)-1) {
            text_buf[0] = '\0';
        } else {
            if (n >= sizeof(text_buf)) {
                n = sizeof(text_buf) - 1U;
            }
            text_buf[n] = '\0';
        }
        BS->FreePool(dp_text);
        dp_text = NULL;

        log_info("chainload: loading %s\n", text_buf[0] != '\0' ? text_buf : chosen_path);
    } else {
        log_info("chainload: loading %s\n", chosen_path);
    }

    efi_handle_t handle = NULL;
    ret = BS->LoadImage(0, IM, full_dp, NULL, 0, &handle);

    BS->FreePool(full_dp);
    full_dp = NULL;

    if (EFI_ERROR(ret)) {
        log_error("chainload: LoadImage('%s') failed: 0x%016llx\n",
                  chosen_path, (unsigned long long)ret);
        goto cleanup;
    }

    log_info("chainload: starting %s\n", chosen_path);
    ret = BS->StartImage(handle, NULL, NULL);
    if (EFI_ERROR(ret)) {
        log_error("chainload: StartImage('%s') failed: 0x%016llx\n",
                  chosen_path, (unsigned long long)ret);
        goto cleanup;
    }

    rc = 0;

cleanup:
    if (dp_text != NULL) {
        BS->FreePool(dp_text);
    }
    if (full_dp != NULL) {
        BS->FreePool(full_dp);
    }
    if (text_dp != NULL) {
        BS->FreePool(text_dp);
    }
    return rc;
}
