#include "test_framework.h"

#include "common/cli.h"
#include "common/log.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum {
    OPT_HELP = 1,
    OPT_VERBOSE,
    OPT_QUIET,
    OPT_DRY_RUN,
    OPT_OUTPUT,
    OPT_OFFSET,
    OPT_CHAINLOAD,
    OPT_OPT_SHORT,
};

static const cli_option_t g_test_opts[] = {
    { "help",      'h', CLI_ARG_NONE,     OPT_HELP },
    { "verbose",   'v', CLI_ARG_NONE,     OPT_VERBOSE },
    { "quiet",     'q', CLI_ARG_NONE,     OPT_QUIET },
    { "dry-run",   'n', CLI_ARG_NONE,     OPT_DRY_RUN },
    { "output",    'o', CLI_ARG_REQUIRED, OPT_OUTPUT },
    { "offset",    0,   CLI_ARG_REQUIRED, OPT_OFFSET },
    { "chainload", 0,   CLI_ARG_OPTIONAL, OPT_CHAINLOAD },
    { NULL,        'c', CLI_ARG_OPTIONAL, OPT_OPT_SHORT },
};

#define TEST_OPT_COUNT (sizeof(g_test_opts) / sizeof(g_test_opts[0]))

static void test_cli_empty_and_null(void) {
    char *argv[] = { "acpifix" };
    cli_parser_t p;
    const char *arg = "sentinel";

    cli_parser_init(&p, 1, argv, g_test_opts, TEST_OPT_COUNT);
    ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_END);
    ASSERT_NULL(arg);

    cli_parser_init(&p, 0, NULL, g_test_opts, TEST_OPT_COUNT);
    ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_END);
    ASSERT_NULL(arg);

    ASSERT_EQ(cli_parser_next(NULL, &arg), CLI_RESULT_END);
}

static void test_cli_long_options(void) {
    char *argv[] = {
        "acpifix",
        "--help",
        "--output=dump.bin",
        "--output", "next.bin",
        "--offset=",
        "--verbose",
    };
    cli_parser_t p;
    const char *arg = NULL;

    cli_parser_init(&p, 7, argv, g_test_opts, TEST_OPT_COUNT);

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_HELP);
    ASSERT_NULL(arg);

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_OUTPUT);
    ASSERT_STR_EQ(arg, "dump.bin");

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_OUTPUT);
    ASSERT_STR_EQ(arg, "next.bin");

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_OFFSET);
    ASSERT_STR_EQ(arg, "");

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_VERBOSE);
    ASSERT_NULL(arg);

    ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_END);
}

static void test_cli_optional_arg_behavior(void) {
    /* GNU getopt_long rule: OPTIONAL long arg only accepts "=val", never next token. */
    char *argv[] = {
        "acpifix",
        "--chainload",
        "positional_after_opt",
        "--chainload=\\EFI\\Microsoft\\Boot\\bootmgfw.efi",
        "--chainload=",
        "-c",
        "positional_after_short_opt",
        "-cattached",
    };
    cli_parser_t p;
    const char *arg = NULL;

    cli_parser_init(&p, 8, argv, g_test_opts, TEST_OPT_COUNT);

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_CHAINLOAD);
    ASSERT_NULL(arg);

    ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_POSITIONAL);
    ASSERT_STR_EQ(arg, "positional_after_opt");

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_CHAINLOAD);
    ASSERT_STR_EQ(arg, "\\EFI\\Microsoft\\Boot\\bootmgfw.efi");

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_CHAINLOAD);
    ASSERT_STR_EQ(arg, "");

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_OPT_SHORT);
    ASSERT_NULL(arg);

    ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_POSITIONAL);
    ASSERT_STR_EQ(arg, "positional_after_short_opt");

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_OPT_SHORT);
    ASSERT_STR_EQ(arg, "attached");

    ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_END);
}

static void test_cli_short_and_bundled(void) {
    char *argv[] = {
        "acpifix",
        "-nvq",
        "-o", "file1.bin",
        "-ofile2.bin",
        "-nvofile3.bin",
        "-hno", "file4.bin",
        "-ncval",
    };
    cli_parser_t p;
    const char *arg = NULL;

    cli_parser_init(&p, 9, argv, g_test_opts, TEST_OPT_COUNT);

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_DRY_RUN);
    ASSERT_NULL(arg);
    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_VERBOSE);
    ASSERT_NULL(arg);
    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_QUIET);
    ASSERT_NULL(arg);

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_OUTPUT);
    ASSERT_STR_EQ(arg, "file1.bin");

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_OUTPUT);
    ASSERT_STR_EQ(arg, "file2.bin");

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_DRY_RUN);
    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_VERBOSE);
    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_OUTPUT);
    ASSERT_STR_EQ(arg, "file3.bin");

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_HELP);
    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_DRY_RUN);
    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_OUTPUT);
    ASSERT_STR_EQ(arg, "file4.bin");

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_DRY_RUN);
    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_OPT_SHORT);
    ASSERT_STR_EQ(arg, "val");

    ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_END);
}

static void test_cli_double_dash_and_single_dash(void) {
    char *argv[] = {
        "hisispi",
        "read",
        "-",
        "-v",
        "--",
        "--help",
        "-nv",
        "--",
        "-",
    };
    cli_parser_t p;
    const char *arg = NULL;

    cli_parser_init(&p, 9, argv, g_test_opts, TEST_OPT_COUNT);

    ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_POSITIONAL);
    ASSERT_STR_EQ(arg, "read");

    ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_POSITIONAL);
    ASSERT_STR_EQ(arg, "-");

    ASSERT_EQ(cli_parser_next(&p, &arg), OPT_VERBOSE);
    ASSERT_NULL(arg);

    ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_POSITIONAL);
    ASSERT_STR_EQ(arg, "--help");

    ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_POSITIONAL);
    ASSERT_STR_EQ(arg, "-nv");

    ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_POSITIONAL);
    ASSERT_STR_EQ(arg, "--");

    ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_POSITIONAL);
    ASSERT_STR_EQ(arg, "-");

    ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_END);
}

static void test_cli_errors(void) {
    /* Unknown long option */
    {
        char *argv[] = { "acpifix", "--unknown", "--unknown=123", "-v" };
        cli_parser_t p;
        const char *arg = NULL;
        cli_parser_init(&p, 4, argv, g_test_opts, TEST_OPT_COUNT);

        ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_UNKNOWN);
        ASSERT_STR_EQ(p.err_opt, "--unknown");

        ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_UNKNOWN);
        ASSERT_STR_EQ(p.err_opt, "--unknown=123");

        ASSERT_EQ(cli_parser_next(&p, &arg), OPT_VERBOSE);
        ASSERT_NULL(p.err_opt);
        ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_END);
    }

    /* Unknown short option standalone and inside bundle */
    {
        char *argv[] = { "acpifix", "-z", "-nxv" };
        cli_parser_t p;
        const char *arg = NULL;
        cli_parser_init(&p, 3, argv, g_test_opts, TEST_OPT_COUNT);

        ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_UNKNOWN);
        ASSERT_STR_EQ(p.err_opt, "-z");

        ASSERT_EQ(cli_parser_next(&p, &arg), OPT_DRY_RUN);
        ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_UNKNOWN);
        ASSERT_STR_EQ(p.err_opt, "-x");
        ASSERT_EQ(cli_parser_next(&p, &arg), OPT_VERBOSE);
        ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_END);
    }

    /* Missing required argument for long and short options */
    {
        char *argv1[] = { "acpifix", "--output" };
        cli_parser_t p;
        const char *arg = NULL;
        cli_parser_init(&p, 2, argv1, g_test_opts, TEST_OPT_COUNT);
        ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_MISSING_ARG);
        ASSERT_STR_EQ(p.err_opt, "--output");
        ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_END);

        char *argv2[] = { "acpifix", "-no" };
        cli_parser_init(&p, 2, argv2, g_test_opts, TEST_OPT_COUNT);
        ASSERT_EQ(cli_parser_next(&p, &arg), OPT_DRY_RUN);
        ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_MISSING_ARG);
        ASSERT_STR_EQ(p.err_opt, "-o");
        ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_END);
    }

    /* Unexpected argument on CLI_ARG_NONE long option */
    {
        char *argv[] = { "acpifix", "--verbose=1", "--help=" };
        cli_parser_t p;
        const char *arg = NULL;
        cli_parser_init(&p, 3, argv, g_test_opts, TEST_OPT_COUNT);

        ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_UNEXPECTED_ARG);
        ASSERT_STR_EQ(p.err_opt, "--verbose=1");

        ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_UNEXPECTED_ARG);
        ASSERT_STR_EQ(p.err_opt, "--help=");

        ASSERT_EQ(cli_parser_next(&p, &arg), CLI_RESULT_END);
    }

    /* NULL out_arg is tolerated */
    {
        char *argv[] = { "acpifix", "-o", "foo", "pos" };
        cli_parser_t p;
        cli_parser_init(&p, 4, argv, g_test_opts, TEST_OPT_COUNT);
        ASSERT_EQ(cli_parser_next(&p, NULL), OPT_OUTPUT);
        ASSERT_EQ(cli_parser_next(&p, NULL), CLI_RESULT_POSITIONAL);
        ASSERT_EQ(cli_parser_next(&p, NULL), CLI_RESULT_END);
    }
}

static void test_cli_parse_u64_size_valid(void) {
    uint64_t val = 0;

    ASSERT_TRUE(cli_parse_u64_size("0", &val));
    ASSERT_UINT_EQ(val, 0ULL);

    ASSERT_TRUE(cli_parse_u64_size("4096", &val));
    ASSERT_UINT_EQ(val, 4096ULL);

    ASSERT_TRUE(cli_parse_u64_size("18446744073709551615", &val));
    ASSERT_UINT_EQ(val, UINT64_MAX);

    ASSERT_TRUE(cli_parse_u64_size("0x0", &val));
    ASSERT_UINT_EQ(val, 0ULL);

    ASSERT_TRUE(cli_parse_u64_size("0X1000", &val));
    ASSERT_UINT_EQ(val, 0x1000ULL);

    ASSERT_TRUE(cli_parse_u64_size("0xdeadBEEF", &val));
    ASSERT_UINT_EQ(val, 0xDEADBEEFULL);

    ASSERT_TRUE(cli_parse_u64_size("0xFFFFFFFFFFFFFFFF", &val));
    ASSERT_UINT_EQ(val, UINT64_MAX);

    /* Case-insensitive K/KiB/M/MiB/G/GiB suffixes */
    ASSERT_TRUE(cli_parse_u64_size("4K", &val));
    ASSERT_UINT_EQ(val, 4096ULL);

    ASSERT_TRUE(cli_parse_u64_size("4k", &val));
    ASSERT_UINT_EQ(val, 4096ULL);

    ASSERT_TRUE(cli_parse_u64_size("4KiB", &val));
    ASSERT_UINT_EQ(val, 4096ULL);

    ASSERT_TRUE(cli_parse_u64_size("4kib", &val));
    ASSERT_UINT_EQ(val, 4096ULL);

    ASSERT_TRUE(cli_parse_u64_size("16M", &val));
    ASSERT_UINT_EQ(val, 16ULL * 1024ULL * 1024ULL);

    ASSERT_TRUE(cli_parse_u64_size("16mib", &val));
    ASSERT_UINT_EQ(val, 16ULL * 1024ULL * 1024ULL);

    ASSERT_TRUE(cli_parse_u64_size("2G", &val));
    ASSERT_UINT_EQ(val, 2ULL * 1024ULL * 1024ULL * 1024ULL);

    ASSERT_TRUE(cli_parse_u64_size("2GiB", &val));
    ASSERT_UINT_EQ(val, 2ULL * 1024ULL * 1024ULL * 1024ULL);

    ASSERT_TRUE(cli_parse_u64_size("0x10K", &val));
    ASSERT_UINT_EQ(val, 16ULL * 1024ULL);

    ASSERT_TRUE(cli_parse_u64_size("0x10MiB", &val));
    ASSERT_UINT_EQ(val, 16ULL * 1024ULL * 1024ULL);

    ASSERT_TRUE(cli_parse_u64_size("0G", &val));
    ASSERT_UINT_EQ(val, 0ULL);

    /* Max value without overflow with G suffix: (2^34 - 1) * 2^30 */
    ASSERT_TRUE(cli_parse_u64_size("17179869183G", &val));
    ASSERT_UINT_EQ(val, 17179869183ULL * 1024ULL * 1024ULL * 1024ULL);
}

static void test_cli_parse_u64_size_invalid(void) {
    static const char *const bad_inputs[] = {
        NULL,
        "",
        " ",
        " 10",
        "10 ",
        "-1",
        "-0",
        "+1",
        "0x",
        "0X",
        "0xK",
        "K",
        "MiB",
        "10KB",
        "10MB",
        "10GB",
        "10Ki",
        "10KK",
        "10T",
        "12abc",
        "0x123g4",
        /* Decimal overflow */
        "18446744073709551616",
        "99999999999999999999",
        /* Hex overflow */
        "0x10000000000000000",
        /* Suffix multiplier overflow */
        "17179869184G",
        "17592186044416M",
        "18014398509481984K",
    };

    for (size_t i = 0; i < sizeof(bad_inputs) / sizeof(bad_inputs[0]); i++) {
        uint64_t val = 0xCAFEBABEULL;
        ASSERT_FALSE(cli_parse_u64_size(bad_inputs[i], &val));
        ASSERT_UINT_EQ(val, 0xCAFEBABEULL);
    }

    ASSERT_FALSE(cli_parse_u64_size("1024", NULL));
}

static void test_cli_parse_resolution_valid(void) {
    uint32_t w = 0, h = 0;

    ASSERT_TRUE(cli_parse_resolution("1920x1080", &w, &h));
    ASSERT_UINT_EQ(w, 1920);
    ASSERT_UINT_EQ(h, 1080);

    ASSERT_TRUE(cli_parse_resolution("1024X768", &w, &h));
    ASSERT_UINT_EQ(w, 1024);
    ASSERT_UINT_EQ(h, 768);

    ASSERT_TRUE(cli_parse_resolution("1x1", &w, &h));
    ASSERT_UINT_EQ(w, 1);
    ASSERT_UINT_EQ(h, 1);

    ASSERT_TRUE(cli_parse_resolution("4294967295x4294967295", &w, &h));
    ASSERT_UINT_EQ(w, UINT32_MAX);
    ASSERT_UINT_EQ(h, UINT32_MAX);
}

static void test_cli_parse_resolution_invalid(void) {
    static const char *const bad_inputs[] = {
        NULL,
        "",
        "0x1080",
        "1920x0",
        "0x0",
        "1920",
        "1920x",
        "x1080",
        "1920x1080x32",
        "-1920x1080",
        "1920x-1080",
        "+1920x1080",
        " 1920x1080",
        "1920x1080 ",
        "1920x1080px",
        "4294967296x1080",
        "1920x4294967296",
        "abcdx1080",
        "1920xabcd",
    };

    for (size_t i = 0; i < sizeof(bad_inputs) / sizeof(bad_inputs[0]); i++) {
        uint32_t w = 111, h = 222;
        ASSERT_FALSE(cli_parse_resolution(bad_inputs[i], &w, &h));
        ASSERT_UINT_EQ(w, 111);
        ASSERT_UINT_EQ(h, 222);
    }

    uint32_t tmp = 0;
    ASSERT_FALSE(cli_parse_resolution("1920x1080", NULL, &tmp));
    ASSERT_FALSE(cli_parse_resolution("1920x1080", &tmp, NULL));
}

static void capture_log_burst(char *out_buf, size_t out_cap,
                              char *err_buf, size_t err_cap) {
    int out_pipe[2] = { -1, -1 };
    int err_pipe[2] = { -1, -1 };
    ASSERT_EQ(pipe(out_pipe), 0);
    ASSERT_EQ(pipe(err_pipe), 0);

    fflush(stdout);
    fflush(stderr);
    int saved_out = dup(STDOUT_FILENO);
    int saved_err = dup(STDERR_FILENO);
    ASSERT_TRUE(saved_out >= 0);
    ASSERT_TRUE(saved_err >= 0);

    dup2(out_pipe[1], STDOUT_FILENO);
    dup2(err_pipe[1], STDERR_FILENO);
    close(out_pipe[1]);
    close(err_pipe[1]);

    log_header("HDR;");
    log_ok("OK;");
    log_warn("WARN;");
    log_info("INFO;");
    log_verbose("VERB;");
    log_error("ERR;");

    fflush(stdout);
    fflush(stderr);

    dup2(saved_out, STDOUT_FILENO);
    dup2(saved_err, STDERR_FILENO);
    close(saved_out);
    close(saved_err);

    ssize_t n_out = read(out_pipe[0], out_buf, out_cap - 1);
    ssize_t n_err = read(err_pipe[0], err_buf, err_cap - 1);
    close(out_pipe[0]);
    close(err_pipe[0]);

    out_buf[n_out > 0 ? (size_t)n_out : 0] = '\0';
    err_buf[n_err > 0 ? (size_t)n_err : 0] = '\0';
}

static void test_log_levels(void) {
    char out_buf[256];
    char err_buf[256];

    ASSERT_EQ(log_get_level(), LOG_LEVEL_NORMAL);

    /* NORMAL: header/ok/warn/info on stdout, error on stderr, verbose suppressed */
    capture_log_burst(out_buf, sizeof(out_buf), err_buf, sizeof(err_buf));
    ASSERT_STR_EQ(out_buf, "HDR;OK;WARN;INFO;");
    ASSERT_STR_EQ(err_buf, "ERR;");

    /* QUIET: only error printed */
    log_set_level(LOG_LEVEL_QUIET);
    ASSERT_EQ(log_get_level(), LOG_LEVEL_QUIET);
    capture_log_burst(out_buf, sizeof(out_buf), err_buf, sizeof(err_buf));
    ASSERT_STR_EQ(out_buf, "");
    ASSERT_STR_EQ(err_buf, "ERR;");

    /* VERBOSE: all messages printed */
    log_set_level(LOG_LEVEL_VERBOSE);
    ASSERT_EQ(log_get_level(), LOG_LEVEL_VERBOSE);
    capture_log_burst(out_buf, sizeof(out_buf), err_buf, sizeof(err_buf));
    ASSERT_STR_EQ(out_buf, "HDR;OK;WARN;INFO;VERB;");
    ASSERT_STR_EQ(err_buf, "ERR;");

    /* Restore default */
    log_set_level(LOG_LEVEL_NORMAL);
    ASSERT_EQ(log_get_level(), LOG_LEVEL_NORMAL);
}

int main(int argc, char **argv) {
    static const test_case_t cases[] = {
        TEST_CASE(test_cli_empty_and_null),
        TEST_CASE(test_cli_long_options),
        TEST_CASE(test_cli_optional_arg_behavior),
        TEST_CASE(test_cli_short_and_bundled),
        TEST_CASE(test_cli_double_dash_and_single_dash),
        TEST_CASE(test_cli_errors),
        TEST_CASE(test_cli_parse_u64_size_valid),
        TEST_CASE(test_cli_parse_u64_size_invalid),
        TEST_CASE(test_cli_parse_resolution_valid),
        TEST_CASE(test_cli_parse_resolution_invalid),
        TEST_CASE(test_log_levels),
    };
    return test_run_suite("test_cli", cases, sizeof(cases) / sizeof(cases[0]),
                          argc, argv);
}
