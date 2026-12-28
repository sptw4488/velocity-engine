#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Standalone Velocity Memory allocator C ABI (prototype, opt-in). */
#define VELOCITY_ALLOC_ABI_VERSION 1u

typedef struct velocity_alloc_stats {
    /* Successful public allocation calls (NULL realloc delegates to malloc). */
    uint64_t alloc_calls;
    uint64_t calloc_calls;
    /* Number of velocity_alloc_realloc calls, including NULL/zero-size forms. */
    uint64_t realloc_calls;
    uint64_t aligned_alloc_calls;
    /* Free calls that released a live block (free(NULL) is not counted). */
    uint64_t free_calls;

    uint64_t failures;
    uint64_t invalid_frees;

    /* Requested bytes currently owned by live allocations. */
    uint64_t bytes_live;
    uint64_t bytes_live_peak;

    uint64_t small_allocations;
    uint64_t large_allocations;

    uint64_t slabs_mapped;
    uint64_t large_mappings;
    uint64_t mapped_bytes_current;
    uint64_t mapped_bytes_peak;
} velocity_alloc_stats;

uint32_t velocity_alloc_abi_version(void);

void* velocity_alloc_malloc(size_t size);
void* velocity_alloc_calloc(size_t count, size_t size);
void* velocity_alloc_realloc(void* ptr, size_t size);
void* velocity_alloc_aligned_alloc(size_t alignment, size_t size);
void velocity_alloc_free(void* ptr);

/* Returns usable bytes for live allocations, or 0 for NULL/invalid pointers. */
size_t velocity_alloc_usable_size(const void* ptr);

/* Thread-safe snapshot of cumulative/current counters. */
void velocity_alloc_get_stats(velocity_alloc_stats* out);
/* Resets counters; call only when no other thread is using the allocator. */
void velocity_alloc_reset_stats(void);

#ifdef __cplusplus
}
#endif
