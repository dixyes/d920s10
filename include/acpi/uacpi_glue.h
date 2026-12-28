#ifndef ACPIFIX_UACPI_GLUE_H
#define ACPIFIX_UACPI_GLUE_H

#include <stdbool.h>
#include <stddef.h>

/*
 * Lazily initialize the shared uACPI runtime (uacpi_initialize(0) +
 * uacpi_namespace_load()). Idempotent once initialized.
 * Returns 0 on success, non-zero on failure (cleaning up any partial state).
 */
int uacpi_glue_init(void);

/*
 * Tear down the shared uACPI runtime and release its TLSF arena.
 * Idempotent: safe to call when not initialized or called multiple times.
 */
void uacpi_glue_shutdown(void);

/* Returns true if the shared uACPI namespace is currently loaded and ready. */
bool uacpi_glue_is_ready(void);

/* Returns the configured TLSF arena size in bytes for the uACPI kernel layer. */
size_t uacpi_glue_arena_size(void);

#endif /* ACPIFIX_UACPI_GLUE_H */
