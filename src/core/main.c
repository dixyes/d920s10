#include "common/log.h"
#include "core/chainload.h"
#include "core/context.h"
#include "core/fix.h"
#include "core/licenses.h"
#include "core/pipeline.h"

#include <stddef.h>

int main(int argc, char **argv) {
    acpifix_options_t opts;
    if (acpifix_options_parse(&opts, argc, argv) != 0) {
        return 1;
    }

    if (opts.show_help) {
        const char *prog = (argc > 0 && argv != NULL) ? argv[0] : "acpifix.efi";
        acpifix_print_usage(prog);
        return 0;
    }

    if (opts.show_licenses) {
        print_licenses();
        return 0;
    }

    size_t mod_count = 0;
    const fix_module_t *const *mods = fix_registry_list(&mod_count);

    if (opts.list_fixes) {
        pipeline_print_list(mods, mod_count);
        return 0;
    }

    log_set_level(opts.log_level);

    boot_context_t ctx;
    boot_context_init(&ctx, &opts);

    pipeline_summary_t summary;
    int pipe_rc = pipeline_run(&ctx, mods, mod_count, &summary);
    bool do_chainload = boot_context_should_chainload(&ctx) &&
                        !(opts.strict && summary.failed > 0);
    const char *chainload_path = opts.chainload_path;

    boot_context_destroy(&ctx);

    if (opts.strict && pipe_rc != 0) {
        log_error("acpifix: strict mode failed (%zu fix error(s))\n", summary.failed);
        return 1;
    }

    if (do_chainload) {
        if (chainload_bootmgr(chainload_path) != 0) {
            return 1;
        }
    }

    return 0;
}
