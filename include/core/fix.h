#ifndef ACPIFIX_CORE_FIX_H
#define ACPIFIX_CORE_FIX_H

#include <stdbool.h>
#include <stddef.h>

typedef struct boot_context boot_context_t;

typedef enum {
    PHASE_EARLY_DISPLAY = 10,
    PHASE_MEMORY        = 20,
    PHASE_ACPI_TABLES   = 30,
    PHASE_DSDT_COLLECT  = 40,
    PHASE_DSDT_COMMIT   = 50,
} fix_phase_t;

typedef enum {
    FIX_PROBE_APPLY = 0,
    FIX_PROBE_SKIP  = 1,
    FIX_PROBE_ERROR = 2,
} fix_probe_t;

typedef enum {
    FIX_STATUS_OK      = 0,
    FIX_STATUS_SKIPPED = 1,
    FIX_STATUS_FAILED  = 2,
} fix_status_t;

typedef struct fix_module {
    const char *name;
    const char *description;
    fix_phase_t phase;
    int priority;
    bool default_enabled;
    fix_probe_t (*probe)(boot_context_t *ctx, const char **reason);
    fix_status_t (*apply)(boot_context_t *ctx);
} fix_module_t;

extern const fix_module_t g_fix_gop;
extern const fix_module_t g_fix_memmap;
extern const fix_module_t g_fix_hi1620_pcct;
extern const fix_module_t g_fix_hi1620_serial;
extern const fix_module_t g_fix_d3000_pcct;
extern const fix_module_t g_fix_d3000_dbg2;
extern const fix_module_t g_fix_d3000_tzcrt;
extern const fix_module_t g_fix_dsdt_missing_hid;
extern const fix_module_t g_fix_hi1620_ddrc;
extern const fix_module_t g_fix_hi1620_nic_subctrl;
extern const fix_module_t g_fix_ssdt_commit;

const fix_module_t *const *fix_registry_list(size_t *out_count);
const fix_module_t *fix_registry_find(const char *name);

#endif /* ACPIFIX_CORE_FIX_H */
