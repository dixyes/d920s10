#ifndef COMMON_LOG_H
#define COMMON_LOG_H

#if defined(__GNUC__) || defined(__clang__)
#define LOG_PRINTF_ATTR(fmt_idx, arg_idx) \
    __attribute__((format(printf, fmt_idx, arg_idx)))
#else
#define LOG_PRINTF_ATTR(fmt_idx, arg_idx)
#endif

typedef enum {
    LOG_LEVEL_QUIET   = 0,
    LOG_LEVEL_NORMAL  = 1,
    LOG_LEVEL_VERBOSE = 2,
} log_level_t;

void log_set_level(log_level_t level);
log_level_t log_get_level(void);

void log_header(const char *fmt, ...) LOG_PRINTF_ATTR(1, 2);
void log_ok(const char *fmt, ...) LOG_PRINTF_ATTR(1, 2);
void log_warn(const char *fmt, ...) LOG_PRINTF_ATTR(1, 2);
void log_error(const char *fmt, ...) LOG_PRINTF_ATTR(1, 2);
void log_info(const char *fmt, ...) LOG_PRINTF_ATTR(1, 2);
void log_verbose(const char *fmt, ...) LOG_PRINTF_ATTR(1, 2);

#endif /* COMMON_LOG_H */
