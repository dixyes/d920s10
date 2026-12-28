#ifndef COMMON_CLI_H
#define COMMON_CLI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    CLI_ARG_NONE     = 0,
    CLI_ARG_REQUIRED = 1,
    CLI_ARG_OPTIONAL = 2,
} cli_arg_mode_t;

enum {
    CLI_RESULT_END            =  0,
    CLI_RESULT_POSITIONAL     = -1,
    CLI_RESULT_UNKNOWN        = -2,
    CLI_RESULT_MISSING_ARG    = -3,
    CLI_RESULT_UNEXPECTED_ARG = -4,
};

typedef struct {
    const char *long_name;
    char short_name;
    cli_arg_mode_t arg_mode;
    int id;
} cli_option_t;

typedef struct {
    int argc;
    char *const *argv;
    const cli_option_t *opts;
    size_t opt_count;
    int index;
    size_t short_pos;
    bool end_of_opts;
    const char *err_opt;
    char err_buf[4];
} cli_parser_t;

void cli_parser_init(cli_parser_t *p, int argc, char *const *argv,
                     const cli_option_t *opts, size_t opt_count);

int cli_parser_next(cli_parser_t *p, const char **out_arg);

bool cli_parse_u64_size(const char *s, uint64_t *out);

bool cli_parse_resolution(const char *s, uint32_t *out_w, uint32_t *out_h);

#endif /* COMMON_CLI_H */
