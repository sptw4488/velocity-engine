#ifndef VELOCITY_RUNTIME_H
#define VELOCITY_RUNTIME_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VELOCITY_ABI_VERSION 1

typedef struct velocity_runtime velocity_runtime;

/* Initialize a per-process runtime. config_path may be NULL for defaults.
 * Returns 0 on success, negative error code on failure. */
int velocity_runtime_init(velocity_runtime** out, const char* config_path);

/* Destroy a runtime instance. Safe to call with NULL. */
void velocity_runtime_destroy(velocity_runtime* rt);

/* Library version string (static storage). */
const char* velocity_runtime_version(void);

/* ABI version. */
int velocity_runtime_abi_version(void);

/* Validate a config file; returns 0 valid, nonzero invalid.
 * Writes message into errbuf when provided. */
int velocity_runtime_validate_config(const char* path, char* errbuf, size_t errlen);

/* Returns 1 if the runtime has no optimizations/system changes enabled. */
int velocity_runtime_is_diagnostics_only(const velocity_runtime* rt);

#ifdef __cplusplus
}
#endif

#endif /* VELOCITY_RUNTIME_H */
