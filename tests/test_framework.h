#ifndef ACP_TEST_FRAMEWORK_H
#define ACP_TEST_FRAMEWORK_H

#if !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include <inttypes.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if defined(__GNUC__) || defined(__clang__)
#define TF_UNUSED __attribute__((unused))
#define TF_PRINTF(fmt_idx, arg_idx) __attribute__((format(printf, fmt_idx, arg_idx)))
#else
#define TF_UNUSED
#define TF_PRINTF(fmt_idx, arg_idx)
#endif

typedef struct {
    const char *name;
    void (*fn)(void);
} test_case_t;

#define TEST_CASE(fn) { #fn, (fn) }

enum {
    TF_STATUS_OK = 0,
    TF_STATUS_FAIL = 1,
    TF_STATUS_SKIP = 2,
};

typedef struct {
    jmp_buf jmp;
    int in_test;
    int status;
    char msg[512];
} tf_state_t;

static tf_state_t tf_state;

static inline int tf_use_color(void) {
    if (getenv("FORCE_COLOR") != NULL) {
        return 1;
    }
    if (getenv("NO_COLOR") != NULL) {
        return 0;
    }
    return isatty(STDOUT_FILENO) ? 1 : 0;
}

static TF_UNUSED TF_PRINTF(3, 4) _Noreturn void
tf_fail_msg(const char *file, int line, const char *fmt, ...) {
    int n = snprintf(tf_state.msg, sizeof(tf_state.msg), "%s:%d: ", file, line);
    if (n < 0) {
        n = 0;
    }
    if ((size_t)n < sizeof(tf_state.msg)) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(tf_state.msg + (size_t)n, sizeof(tf_state.msg) - (size_t)n, fmt, ap);
        va_end(ap);
    }
    tf_state.status = TF_STATUS_FAIL;
    if (tf_state.in_test) {
        longjmp(tf_state.jmp, TF_STATUS_FAIL);
    }
    fprintf(stderr, "FATAL assertion outside test_run_suite: %s\n", tf_state.msg);
    abort();
}

static TF_UNUSED _Noreturn void
tf_skip_msg(const char *file, int line, const char *reason) {
    if (reason != NULL && reason[0] != '\0') {
        snprintf(tf_state.msg, sizeof(tf_state.msg), "%s", reason);
    } else {
        snprintf(tf_state.msg, sizeof(tf_state.msg), "%s:%d", file, line);
    }
    tf_state.status = TF_STATUS_SKIP;
    if (tf_state.in_test) {
        longjmp(tf_state.jmp, TF_STATUS_SKIP);
    }
    fprintf(stderr, "TEST_SKIP outside test_run_suite: %s\n", tf_state.msg);
    abort();
}

#define ASSERT_TRUE(cond)                                                            \
    do {                                                                             \
        if (!(cond)) {                                                               \
            tf_fail_msg(__FILE__, __LINE__, "ASSERT_TRUE(%s) failed", #cond);        \
        }                                                                            \
    } while (0)

#define ASSERT_FALSE(cond)                                                           \
    do {                                                                             \
        if (cond) {                                                                  \
            tf_fail_msg(__FILE__, __LINE__, "ASSERT_FALSE(%s) failed", #cond);       \
        }                                                                            \
    } while (0)

#define ASSERT_EQ(actual, expected)                                                  \
    do {                                                                             \
        int64_t _tf_a = (int64_t)(actual);                                           \
        int64_t _tf_e = (int64_t)(expected);                                         \
        if (_tf_a != _tf_e) {                                                        \
            tf_fail_msg(__FILE__, __LINE__,                                          \
                        "ASSERT_EQ(%s, %s) failed: actual=%" PRId64                  \
                        ", expected=%" PRId64,                                       \
                        #actual, #expected, _tf_a, _tf_e);                           \
        }                                                                            \
    } while (0)

#define ASSERT_NE(actual, expected)                                                  \
    do {                                                                             \
        int64_t _tf_a = (int64_t)(actual);                                           \
        int64_t _tf_e = (int64_t)(expected);                                         \
        if (_tf_a == _tf_e) {                                                        \
            tf_fail_msg(__FILE__, __LINE__,                                          \
                        "ASSERT_NE(%s, %s) failed: both equal %" PRId64,             \
                        #actual, #expected, _tf_a);                                  \
        }                                                                            \
    } while (0)

#define ASSERT_UINT_EQ(actual, expected)                                             \
    do {                                                                             \
        uint64_t _tf_a = (uint64_t)(actual);                                         \
        uint64_t _tf_e = (uint64_t)(expected);                                       \
        if (_tf_a != _tf_e) {                                                        \
            tf_fail_msg(__FILE__, __LINE__,                                          \
                        "ASSERT_UINT_EQ(%s, %s) failed: actual=0x%" PRIx64           \
                        " (%" PRIu64 "), expected=0x%" PRIx64 " (%" PRIu64 ")",      \
                        #actual, #expected, _tf_a, _tf_a, _tf_e, _tf_e);             \
        }                                                                            \
    } while (0)

#define ASSERT_STR_EQ(actual, expected)                                              \
    do {                                                                             \
        const char *_tf_a = (actual);                                                \
        const char *_tf_e = (expected);                                              \
        if (_tf_a == NULL && _tf_e == NULL) {                                        \
            /* equal */                                                              \
        } else if (_tf_a == NULL || _tf_e == NULL || strcmp(_tf_a, _tf_e) != 0) {    \
            tf_fail_msg(__FILE__, __LINE__,                                          \
                        "ASSERT_STR_EQ(%s, %s) failed: actual=%s%s%s, "              \
                        "expected=%s%s%s",                                           \
                        #actual, #expected,                                          \
                        _tf_a ? "\"" : "", _tf_a ? _tf_a : "NULL",                   \
                        _tf_a ? "\"" : "",                                           \
                        _tf_e ? "\"" : "", _tf_e ? _tf_e : "NULL",                   \
                        _tf_e ? "\"" : "");                                          \
        }                                                                            \
    } while (0)

#define ASSERT_MEM_EQ(actual, expected, len)                                         \
    do {                                                                             \
        const void *_tf_ap = (actual);                                               \
        const void *_tf_ep = (expected);                                             \
        size_t _tf_len = (size_t)(len);                                              \
        if (_tf_len > 0 && (_tf_ap == NULL || _tf_ep == NULL)) {                     \
            tf_fail_msg(__FILE__, __LINE__,                                          \
                        "ASSERT_MEM_EQ(%s, %s, %s) failed: NULL buffer "             \
                        "(actual=%p, expected=%p, len=%zu)",                         \
                        #actual, #expected, #len, _tf_ap, _tf_ep, _tf_len);          \
        } else if (_tf_len > 0) {                                                    \
            const uint8_t *_tf_a = (const uint8_t *)_tf_ap;                          \
            const uint8_t *_tf_e = (const uint8_t *)_tf_ep;                          \
            for (size_t _tf_i = 0; _tf_i < _tf_len; _tf_i++) {                       \
                if (_tf_a[_tf_i] != _tf_e[_tf_i]) {                                  \
                    tf_fail_msg(__FILE__, __LINE__,                                  \
                                "ASSERT_MEM_EQ(%s, %s, %s) failed at offset %zu: "   \
                                "actual=0x%02x, expected=0x%02x",                    \
                                #actual, #expected, #len, _tf_i,                     \
                                (unsigned)_tf_a[_tf_i], (unsigned)_tf_e[_tf_i]);     \
                }                                                                    \
            }                                                                        \
        }                                                                            \
    } while (0)

#define ASSERT_NULL(ptr)                                                             \
    do {                                                                             \
        const void *_tf_p = (const void *)(ptr);                                     \
        if (_tf_p != NULL) {                                                         \
            tf_fail_msg(__FILE__, __LINE__,                                          \
                        "ASSERT_NULL(%s) failed: ptr=%p", #ptr, _tf_p);              \
        }                                                                            \
    } while (0)

#define ASSERT_NOT_NULL(ptr)                                                         \
    do {                                                                             \
        const void *_tf_p = (const void *)(ptr);                                     \
        if (_tf_p == NULL) {                                                         \
            tf_fail_msg(__FILE__, __LINE__,                                          \
                        "ASSERT_NOT_NULL(%s) failed: ptr=NULL", #ptr);               \
        }                                                                            \
    } while (0)

#define TEST_SKIP(reason) tf_skip_msg(__FILE__, __LINE__, (reason))

static TF_UNUSED int tf_exec_case(void (*fn)(void)) {
    tf_state.status = TF_STATUS_OK;
    tf_state.msg[0] = '\0';
    tf_state.in_test = 1;
    if (setjmp(tf_state.jmp) == 0) {
        fn();
    }
    tf_state.in_test = 0;
    return tf_state.status;
}

static TF_UNUSED int
test_run_suite(const char *suite_name, const test_case_t *cases, size_t count,
               int argc, char **argv) {
    const char *filter = NULL;
    if (argc > 1 && argv != NULL && argv[1] != NULL && argv[1][0] != '-') {
        filter = argv[1];
    }

    int color = tf_use_color();
    const char *tag_ok = color ? "\033[32m[ OK ]\033[0m" : "[ OK ]";
    const char *tag_fail = color ? "\033[31m[FAIL]\033[0m" : "[FAIL]";
    const char *tag_skip = color ? "\033[33m[SKIP]\033[0m" : "[SKIP]";

    size_t passed = 0;
    size_t failed = 0;
    size_t skipped = 0;

    printf("=== %s ===\n", suite_name ? suite_name : "test suite");

    for (size_t i = 0; i < count; i++) {
        const char *name = cases[i].name ? cases[i].name : "(unnamed)";
        if (filter != NULL && strstr(name, filter) == NULL) {
            continue;
        }

        int st = tf_exec_case(cases[i].fn);
        if (st == TF_STATUS_OK) {
            passed++;
            printf("%s %s\n", tag_ok, name);
        } else if (st == TF_STATUS_SKIP) {
            skipped++;
            if (tf_state.msg[0] != '\0') {
                printf("%s %s (%s)\n", tag_skip, name, tf_state.msg);
            } else {
                printf("%s %s\n", tag_skip, name);
            }
        } else {
            failed++;
            printf("%s %s\n", tag_fail, name);
            if (tf_state.msg[0] != '\0') {
                printf("       %s\n", tf_state.msg);
            }
        }
    }

    printf("--- %s: %zu passed, %zu failed, %zu skipped ---\n",
           suite_name ? suite_name : "test suite", passed, failed, skipped);
    fflush(stdout);

    return failed == 0 ? 0 : 1;
}

#endif /* ACP_TEST_FRAMEWORK_H */
