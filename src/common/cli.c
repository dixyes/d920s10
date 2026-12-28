#include "common/cli.h"

#if defined(IN_UEFI)
#include <uefi.h>
#else
#include <string.h>
#endif

static char ascii_tolower(char c) {
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }
    return c;
}

static bool ascii_strieq(const char *a, const char *b) {
    while (*a != '\0' && *b != '\0') {
        if (ascii_tolower(*a) != ascii_tolower(*b)) {
            return false;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static const cli_option_t *find_long_opt(const cli_parser_t *p,
                                         const char *name, size_t name_len) {
    if (p->opts == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < p->opt_count; i++) {
        const char *ln = p->opts[i].long_name;
        if (ln != NULL && strlen(ln) == name_len &&
            memcmp(ln, name, name_len) == 0) {
            return &p->opts[i];
        }
    }
    return NULL;
}

static const cli_option_t *find_short_opt(const cli_parser_t *p, char c) {
    if (p->opts == NULL || c == '\0') {
        return NULL;
    }
    for (size_t i = 0; i < p->opt_count; i++) {
        if (p->opts[i].short_name == c) {
            return &p->opts[i];
        }
    }
    return NULL;
}

void cli_parser_init(cli_parser_t *p, int argc, char *const *argv,
                     const cli_option_t *opts, size_t opt_count) {
    if (p == NULL) {
        return;
    }
    p->argc = argc;
    p->argv = argv;
    p->opts = opts;
    p->opt_count = opt_count;
    p->index = 1;
    p->short_pos = 0;
    p->end_of_opts = false;
    p->err_opt = NULL;
    p->err_buf[0] = '\0';
    p->err_buf[1] = '\0';
    p->err_buf[2] = '\0';
    p->err_buf[3] = '\0';
}

int cli_parser_next(cli_parser_t *p, const char **out_arg) {
    if (out_arg != NULL) {
        *out_arg = NULL;
    }
    if (p == NULL) {
        return CLI_RESULT_END;
    }
    p->err_opt = NULL;

    if (p->argv == NULL || p->argc <= 1) {
        return CLI_RESULT_END;
    }

    for (;;) {
        if (p->index >= p->argc) {
            return CLI_RESULT_END;
        }

        const char *arg = p->argv[p->index];
        if (arg == NULL) {
            return CLI_RESULT_END;
        }

        /* After "--", every remaining token is positional. */
        if (p->end_of_opts) {
            p->index++;
            if (out_arg != NULL) {
                *out_arg = arg;
            }
            return CLI_RESULT_POSITIONAL;
        }

        /* Continue or start a short option bundle. */
        if (p->short_pos > 0) {
            char c = arg[p->short_pos];
            p->err_buf[0] = '-';
            p->err_buf[1] = c;
            p->err_buf[2] = '\0';

            const cli_option_t *opt = find_short_opt(p, c);
            if (opt == NULL) {
                if (arg[p->short_pos + 1] != '\0') {
                    p->short_pos++;
                } else {
                    p->short_pos = 0;
                    p->index++;
                }
                p->err_opt = p->err_buf;
                return CLI_RESULT_UNKNOWN;
            }

            if (opt->arg_mode == CLI_ARG_NONE) {
                if (arg[p->short_pos + 1] != '\0') {
                    p->short_pos++;
                } else {
                    p->short_pos = 0;
                    p->index++;
                }
                return opt->id;
            }

            if (opt->arg_mode == CLI_ARG_REQUIRED) {
                if (arg[p->short_pos + 1] != '\0') {
                    if (out_arg != NULL) {
                        *out_arg = &arg[p->short_pos + 1];
                    }
                    p->short_pos = 0;
                    p->index++;
                    return opt->id;
                }
                p->short_pos = 0;
                p->index++;
                if (p->index < p->argc && p->argv[p->index] != NULL) {
                    if (out_arg != NULL) {
                        *out_arg = p->argv[p->index];
                    }
                    p->index++;
                    return opt->id;
                }
                p->err_opt = p->err_buf;
                return CLI_RESULT_MISSING_ARG;
            }

            /* CLI_ARG_OPTIONAL: takes attached remainder only, never next token. */
            if (arg[p->short_pos + 1] != '\0') {
                if (out_arg != NULL) {
                    *out_arg = &arg[p->short_pos + 1];
                }
            }
            p->short_pos = 0;
            p->index++;
            return opt->id;
        }

        /* Single "-" or non-option token is positional. */
        if (arg[0] != '-' || arg[1] == '\0') {
            p->index++;
            if (out_arg != NULL) {
                *out_arg = arg;
            }
            return CLI_RESULT_POSITIONAL;
        }

        /* Long option or "--" terminator. */
        if (arg[1] == '-') {
            if (arg[2] == '\0') {
                p->end_of_opts = true;
                p->index++;
                continue;
            }

            const char *name = arg + 2;
            const char *eq = strchr(name, '=');
            size_t name_len = (eq != NULL) ? (size_t)(eq - name) : strlen(name);
            const cli_option_t *opt = find_long_opt(p, name, name_len);
            p->index++;

            if (opt == NULL) {
                p->err_opt = arg;
                return CLI_RESULT_UNKNOWN;
            }

            if (opt->arg_mode == CLI_ARG_NONE) {
                if (eq != NULL) {
                    p->err_opt = arg;
                    return CLI_RESULT_UNEXPECTED_ARG;
                }
                return opt->id;
            }

            if (opt->arg_mode == CLI_ARG_REQUIRED) {
                if (eq != NULL) {
                    if (out_arg != NULL) {
                        *out_arg = eq + 1;
                    }
                    return opt->id;
                }
                if (p->index < p->argc && p->argv[p->index] != NULL) {
                    if (out_arg != NULL) {
                        *out_arg = p->argv[p->index];
                    }
                    p->index++;
                    return opt->id;
                }
                p->err_opt = arg;
                return CLI_RESULT_MISSING_ARG;
            }

            /* CLI_ARG_OPTIONAL: takes "=val" only, never next token. */
            if (eq != NULL && out_arg != NULL) {
                *out_arg = eq + 1;
            }
            return opt->id;
        }

        /* Begin short option parsing at arg[1]. */
        p->short_pos = 1;
    }
}

bool cli_parse_u64_size(const char *s, uint64_t *out) {
    if (s == NULL || out == NULL || *s == '\0') {
        return false;
    }

    uint64_t base = 10;
    const char *p = s;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        base = 16;
        p += 2;
    }

    uint64_t val = 0;
    size_t digits = 0;
    while (*p != '\0') {
        uint64_t digit;
        if (*p >= '0' && *p <= '9') {
            digit = (uint64_t)(*p - '0');
        } else if (base == 16 && *p >= 'a' && *p <= 'f') {
            digit = (uint64_t)(*p - 'a' + 10);
        } else if (base == 16 && *p >= 'A' && *p <= 'F') {
            digit = (uint64_t)(*p - 'A' + 10);
        } else {
            break;
        }

        if (val > (UINT64_MAX - digit) / base) {
            return false;
        }
        val = val * base + digit;
        digits++;
        p++;
    }

    if (digits == 0) {
        return false;
    }

    uint64_t mult = 1;
    if (*p != '\0') {
        if (ascii_strieq(p, "k") || ascii_strieq(p, "kib")) {
            mult = 1024ULL;
        } else if (ascii_strieq(p, "m") || ascii_strieq(p, "mib")) {
            mult = 1024ULL * 1024ULL;
        } else if (ascii_strieq(p, "g") || ascii_strieq(p, "gib")) {
            mult = 1024ULL * 1024ULL * 1024ULL;
        } else {
            return false;
        }
    }

    if (val > UINT64_MAX / mult) {
        return false;
    }

    *out = val * mult;
    return true;
}

bool cli_parse_resolution(const char *s, uint32_t *out_w, uint32_t *out_h) {
    if (s == NULL || out_w == NULL || out_h == NULL || *s == '\0') {
        return false;
    }

    const char *p = s;
    uint64_t w = 0;
    size_t w_digits = 0;
    while (*p >= '0' && *p <= '9') {
        uint64_t d = (uint64_t)(*p - '0');
        w = w * 10ULL + d;
        if (w > UINT32_MAX) {
            return false;
        }
        w_digits++;
        p++;
    }
    if (w_digits == 0 || w == 0) {
        return false;
    }

    if (*p != 'x' && *p != 'X') {
        return false;
    }
    p++;

    uint64_t h = 0;
    size_t h_digits = 0;
    while (*p >= '0' && *p <= '9') {
        uint64_t d = (uint64_t)(*p - '0');
        h = h * 10ULL + d;
        if (h > UINT32_MAX) {
            return false;
        }
        h_digits++;
        p++;
    }
    if (h_digits == 0 || h == 0 || *p != '\0') {
        return false;
    }

    *out_w = (uint32_t)w;
    *out_h = (uint32_t)h;
    return true;
}
