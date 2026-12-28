#include "core/pipeline.h"

#include "common/log.h"

#include <stdio.h>
#include <string.h>

#define PIPELINE_MAX_MODULES 64U

static bool is_ascii_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static bool csv_contains_name(const char *csv, const char *name) {
    if (csv == NULL || name == NULL || name[0] == '\0') {
        return false;
    }

    size_t name_len = strlen(name);
    const char *p = csv;
    while (*p != '\0') {
        const char *comma = strchr(p, ',');
        const char *seg_end = (comma != NULL) ? comma : (p + strlen(p));

        const char *tok_start = p;
        while (tok_start < seg_end && is_ascii_space(*tok_start)) {
            tok_start++;
        }
        const char *tok_end = seg_end;
        while (tok_end > tok_start && is_ascii_space(tok_end[-1])) {
            tok_end--;
        }

        size_t tok_len = (size_t)(tok_end - tok_start);
        if (tok_len == name_len && memcmp(tok_start, name, name_len) == 0) {
            return true;
        }

        if (comma == NULL) {
            break;
        }
        p = comma + 1;
    }

    return false;
}

static bool module_comes_before(const fix_module_t *a, const fix_module_t *b) {
    if (a->phase != b->phase) {
        return a->phase < b->phase;
    }
    return a->priority < b->priority;
}

static size_t sort_modules(
    const fix_module_t *const *modules,
    size_t count,
    const fix_module_t **out_ordered
) {
    size_t n = 0;
    for (size_t i = 0; i < count && n < PIPELINE_MAX_MODULES; i++) {
        if (modules[i] != NULL) {
            out_ordered[n++] = modules[i];
        }
    }

    /* Stable insertion sort by (phase asc, priority asc). */
    for (size_t i = 1; i < n; i++) {
        const fix_module_t *key = out_ordered[i];
        size_t j = i;
        while (j > 0 && module_comes_before(key, out_ordered[j - 1])) {
            out_ordered[j] = out_ordered[j - 1];
            j--;
        }
        out_ordered[j] = key;
    }

    return n;
}

static const char *phase_to_string(fix_phase_t phase) {
    switch (phase) {
    case PHASE_EARLY_DISPLAY: return "early-display";
    case PHASE_MEMORY:        return "memory";
    case PHASE_ACPI_TABLES:   return "acpi-tables";
    case PHASE_DSDT_COLLECT:  return "dsdt-collect";
    case PHASE_DSDT_COMMIT:   return "dsdt-commit";
    default:                  return "unknown";
    }
}

bool pipeline_is_module_enabled(const acpifix_options_t *opts, const fix_module_t *mod) {
    if (mod == NULL || mod->name == NULL) {
        return false;
    }
    if (opts == NULL) {
        return mod->default_enabled;
    }

    bool enabled;
    if (opts->only_list != NULL) {
        enabled = csv_contains_name(opts->only_list, mod->name);
        if (!enabled && mod->phase == PHASE_DSDT_COMMIT) {
            enabled = true;
        }
        if (enabled && csv_contains_name(opts->disable_list, mod->name)) {
            enabled = false;
        }
    } else {
        enabled = mod->default_enabled;
        if (csv_contains_name(opts->enable_list, mod->name)) {
            enabled = true;
        }
        if (csv_contains_name(opts->disable_list, mod->name)) {
            enabled = false;
        }
    }

    if (opts->gop_mode == GOP_MODE_OFF && strcmp(mod->name, "gop") == 0) {
        enabled = false;
    }

    return enabled;
}

int pipeline_run(
    boot_context_t *ctx,
    const fix_module_t *const *modules,
    size_t count,
    pipeline_summary_t *out_summary
) {
    pipeline_summary_t summary;
    memset(&summary, 0, sizeof(summary));

    if (ctx == NULL || (modules == NULL && count > 0)) {
        if (out_summary != NULL) {
            *out_summary = summary;
        }
        return 1;
    }

    if (count > PIPELINE_MAX_MODULES) {
        log_error("pipeline: too many fix modules (%zu > %u)\n",
                  count, (unsigned)PIPELINE_MAX_MODULES);
        if (out_summary != NULL) {
            *out_summary = summary;
        }
        return 1;
    }

    const fix_module_t *ordered[PIPELINE_MAX_MODULES];
    size_t n = sort_modules(modules, count, ordered);

    for (size_t i = 0; i < n; i++) {
        const fix_module_t *mod = ordered[i];
        const char *name = (mod->name != NULL) ? mod->name : "(unnamed)";

        if (!pipeline_is_module_enabled(&ctx->opts, mod)) {
            summary.skipped++;
            log_verbose("[%s] skipped (disabled)\n", name);
            continue;
        }

        const char *reason = NULL;
        fix_probe_t probe_rc = FIX_PROBE_APPLY;
        if (mod->probe != NULL) {
            probe_rc = mod->probe(ctx, &reason);
        }

        if (probe_rc == FIX_PROBE_SKIP) {
            summary.skipped++;
            if (reason != NULL && reason[0] != '\0') {
                log_warn("[%s] SKIPPED: %s\n", name, reason);
            } else {
                log_warn("[%s] SKIPPED\n", name);
            }
            continue;
        }

        if (probe_rc == FIX_PROBE_ERROR) {
            summary.failed++;
            if (reason != NULL && reason[0] != '\0') {
                log_error("[%s] FAILED (probe): %s\n", name, reason);
            } else {
                log_error("[%s] FAILED (probe)\n", name);
            }
            if (ctx->opts.strict) {
                summary.aborted = true;
                break;
            }
            continue;
        }

        if (ctx->opts.dry_run) {
            summary.ok++;
            log_info("[dry-run] would apply: %s\n", name);
            continue;
        }

        fix_status_t status = (mod->apply != NULL) ? mod->apply(ctx) : FIX_STATUS_FAILED;
        switch (status) {
        case FIX_STATUS_OK:
            summary.ok++;
            log_ok("[%s] OK\n", name);
            break;
        case FIX_STATUS_SKIPPED:
            summary.skipped++;
            log_warn("[%s] SKIPPED\n", name);
            break;
        case FIX_STATUS_FAILED:
        default:
            summary.failed++;
            log_error("[%s] FAILED\n", name);
            if (ctx->opts.strict) {
                summary.aborted = true;
            }
            break;
        }

        if (summary.aborted) {
            break;
        }
    }

    log_header("acpifix: %zu ok, %zu skipped, %zu failed%s\n",
               summary.ok,
               summary.skipped,
               summary.failed,
               summary.aborted ? " (aborted)" : "");

    if (out_summary != NULL) {
        *out_summary = summary;
    }

    return (summary.failed == 0) ? 0 : 1;
}

void pipeline_print_list(const fix_module_t *const *modules, size_t count) {
    if (modules == NULL || count == 0) {
        printf("No fix modules registered.\n");
        return;
    }

    const fix_module_t *ordered[PIPELINE_MAX_MODULES];
    size_t limited = (count > PIPELINE_MAX_MODULES) ? PIPELINE_MAX_MODULES : count;
    size_t n = sort_modules(modules, limited, ordered);

    printf("%-22s %-14s %4s  %-7s  %s\n",
           "NAME", "PHASE", "PRIO", "DEFAULT", "DESCRIPTION");
    for (size_t i = 0; i < n; i++) {
        const fix_module_t *m = ordered[i];
        printf("%-22s %-14s %4d  %-7s  %s\n",
               m->name != NULL ? m->name : "(unnamed)",
               phase_to_string(m->phase),
               m->priority,
               m->default_enabled ? "enabled" : "off",
               m->description != NULL ? m->description : "");
    }
}
