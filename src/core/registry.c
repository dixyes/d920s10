#include "core/fix.h"

#include <stddef.h>
#include <string.h>

static const fix_module_t *const g_fix_modules[] = {
    &g_fix_gop,
    &g_fix_memmap,
    &g_fix_hi1620_pcct,
    &g_fix_hi1620_serial,
    &g_fix_d3000_pcct,
    &g_fix_d3000_dbg2,
    &g_fix_d3000_tzcrt,
    &g_fix_dsdt_missing_hid,
    &g_fix_hi1620_ddrc,
    &g_fix_hi1620_nic_subctrl,
    &g_fix_ssdt_commit,
};

const fix_module_t *const *fix_registry_list(size_t *out_count) {
    if (out_count != NULL) {
        *out_count = sizeof(g_fix_modules) / sizeof(g_fix_modules[0]);
    }
    return g_fix_modules;
}

const fix_module_t *fix_registry_find(const char *name) {
    if (name == NULL || name[0] == '\0') {
        return NULL;
    }

    size_t count = sizeof(g_fix_modules) / sizeof(g_fix_modules[0]);
    for (size_t i = 0; i < count; i++) {
        if (g_fix_modules[i] != NULL &&
            g_fix_modules[i]->name != NULL &&
            strcmp(g_fix_modules[i]->name, name) == 0) {
            return g_fix_modules[i];
        }
    }

    return NULL;
}
