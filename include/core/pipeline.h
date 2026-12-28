#ifndef ACPIFIX_CORE_PIPELINE_H
#define ACPIFIX_CORE_PIPELINE_H

#include <stdbool.h>
#include <stddef.h>

#include "core/context.h"
#include "core/fix.h"

typedef struct pipeline_summary {
    size_t ok;
    size_t skipped;
    size_t failed;
    bool aborted;
} pipeline_summary_t;

bool pipeline_is_module_enabled(const acpifix_options_t *opts, const fix_module_t *mod);
int pipeline_run(
    boot_context_t *ctx,
    const fix_module_t *const *modules,
    size_t count,
    pipeline_summary_t *out_summary
);
void pipeline_print_list(const fix_module_t *const *modules, size_t count);

#endif /* ACPIFIX_CORE_PIPELINE_H */
