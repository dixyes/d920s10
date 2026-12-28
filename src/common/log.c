#include "common/log.h"

#if defined(IN_UEFI)
#include <uefi.h>
#else
#include <stdarg.h>
#include <stdio.h>
#endif

static log_level_t g_log_level = LOG_LEVEL_NORMAL;

void log_set_level(log_level_t level) {
    g_log_level = level;
}

log_level_t log_get_level(void) {
    return g_log_level;
}

#if defined(IN_UEFI)

static void log_vemit_uefi(uintn_t fg_attr, const char *fmt, va_list ap) {
    if (fmt == NULL || ST == NULL || ST->ConOut == NULL) {
        return;
    }

    uintn_t saved_attr = EFI_LIGHTGRAY;
    int can_set_attr = (ST->ConOut->SetAttribute != NULL);
    if (ST->ConOut->Mode != NULL) {
        saved_attr = (uintn_t)ST->ConOut->Mode->Attribute;
    }

    uintn_t bg_attr = saved_attr & 0x70u;
    if (can_set_attr) {
        ST->ConOut->SetAttribute(ST->ConOut, fg_attr | bg_attr);
    }

    vprintf(fmt, ap);

    if (can_set_attr) {
        ST->ConOut->SetAttribute(ST->ConOut, saved_attr);
    }
}

void log_header(const char *fmt, ...) {
    if (g_log_level < LOG_LEVEL_NORMAL) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    log_vemit_uefi(EFI_WHITE, fmt, ap);
    va_end(ap);
}

void log_ok(const char *fmt, ...) {
    if (g_log_level < LOG_LEVEL_NORMAL) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    log_vemit_uefi(EFI_LIGHTGREEN, fmt, ap);
    va_end(ap);
}

void log_warn(const char *fmt, ...) {
    if (g_log_level < LOG_LEVEL_NORMAL) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    log_vemit_uefi(EFI_YELLOW, fmt, ap);
    va_end(ap);
}

void log_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    log_vemit_uefi(EFI_LIGHTRED, fmt, ap);
    va_end(ap);
}

void log_info(const char *fmt, ...) {
    if (g_log_level < LOG_LEVEL_NORMAL) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    log_vemit_uefi(EFI_LIGHTGRAY, fmt, ap);
    va_end(ap);
}

void log_verbose(const char *fmt, ...) {
    if (g_log_level < LOG_LEVEL_VERBOSE) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    log_vemit_uefi(EFI_LIGHTGRAY, fmt, ap);
    va_end(ap);
}

#else

void log_header(const char *fmt, ...) {
    if (g_log_level < LOG_LEVEL_NORMAL || fmt == NULL) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

void log_ok(const char *fmt, ...) {
    if (g_log_level < LOG_LEVEL_NORMAL || fmt == NULL) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

void log_warn(const char *fmt, ...) {
    if (g_log_level < LOG_LEVEL_NORMAL || fmt == NULL) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

void log_error(const char *fmt, ...) {
    if (fmt == NULL) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

void log_info(const char *fmt, ...) {
    if (g_log_level < LOG_LEVEL_NORMAL || fmt == NULL) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

void log_verbose(const char *fmt, ...) {
    if (g_log_level < LOG_LEVEL_VERBOSE || fmt == NULL) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

#endif
