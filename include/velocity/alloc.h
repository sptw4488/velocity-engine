#ifndef VELOCITY_ALLOC_H
#define VELOCITY_ALLOC_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Standalone Velocity Memory allocator C ABI (opt-in, no malloc interposition). */
#define VELOCITY_ALLOC_ABI_VERSION 2u
#define VELOCITY_ALLOC_SNAPSHOT_ABI_VERSION 1u
#define VELOCITY_ALLOC_VERIFY_ABI_VERSION 1u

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

    /* Cumulative slabs/mappings created (historical names, cumulative). */
    uint64_t slabs_mapped;
    uint64_t large_mappings;
    uint64_t mapped_bytes_current;
    uint64_t mapped_bytes_peak;
} velocity_alloc_stats;

typedef enum velocity_alloc_status {
    VELOCITY_ALLOC_OK = 0,
    VELOCITY_ALLOC_ERR_INVALID_ARGUMENT = 1,
    VELOCITY_ALLOC_ERR_SLAB_METADATA = 2,
    VELOCITY_ALLOC_ERR_SIZE_CLASS = 3,
    VELOCITY_ALLOC_ERR_FREE_LIST = 4,
    VELOCITY_ALLOC_ERR_CACHE_OWNERSHIP = 5,
    VELOCITY_ALLOC_ERR_ACCOUNTING = 6,
    VELOCITY_ALLOC_ERR_BUSY = 7
} velocity_alloc_status;

/* Versioned allocator snapshot. Callers pass sizeof(velocity_alloc_snapshot)
 * as out_size; future versions may append fields while preserving this prefix.
 * All loads are lock/atomic safe for concurrent callers; no allocator calls
 * are made internally (no recursive allocation). Current-gauges are sampled
 * under per-class locks and may be momentarily approximate under concurrent
 * operations; byte/call counters and slab current/reclaimed totals are
 * atomically maintained. */
typedef struct velocity_alloc_snapshot {
    uint32_t abi_version;
    uint32_t struct_size;
    uint32_t allocator_abi_version;
    uint32_t flags; /* 0 */

    /* Cumulative operation counters. */
    uint64_t alloc_calls;
    uint64_t calloc_calls;
    uint64_t realloc_calls;
    uint64_t aligned_alloc_calls;
    uint64_t free_calls;
    uint64_t failures;
    uint64_t invalid_frees;

    /* Live user allocations. */
    uint64_t live_allocations;    /* active underlying small blocks + large maps */
    uint64_t bytes_live;          /* requested bytes of live allocations */
    uint64_t bytes_usable_live;   /* underlying usable capacity: small class
                                   * payload + large mapping payload (includes
                                   * raw backing for over-aligned allocations) */
    uint64_t bytes_live_peak;
    uint64_t small_allocations;
    uint64_t large_allocations;
    uint64_t live_small_blocks;

    /* Retained / cached memory (TLS caches hold freed blocks). */
    uint64_t cached_blocks;
    uint64_t cached_bytes;        /* usable payload bytes in TLS caches */
    uint64_t retained_bytes_current; /* mapped slab bytes minus live small payload */

    /* Slab mapping lifecycle. */
    uint64_t slabs_current;
    uint64_t slabs_mapped_total;
    uint64_t slabs_reclaimed_total;
    uint64_t slab_bytes_current;
    uint64_t slab_bytes_mapped_total;
    uint64_t slab_bytes_reclaimed_total;

    /* Large direct-mmap allocations. */
    uint64_t large_mappings_current;
    uint64_t large_mappings_total;
    uint64_t large_bytes_current;

    /* Combined mapped/reclaimed accounting. */
    uint64_t mapped_bytes_current;
    uint64_t mapped_bytes_peak;
    uint64_t reclaimed_bytes_total; /* slabs reclaimed + large mappings unmapped */

    /* Fragmentation indicators derived from live accounting. */
    uint64_t fragmentation_overhead_bytes; /* bytes_usable_live - bytes_live */
    uint64_t fragmentation_ratio_ppm;      /* usable_live * 1e6 / bytes_live */
    uint64_t retained_ratio_ppm;           /* retained_bytes * 1e6 / slab_bytes */
} velocity_alloc_snapshot;

#define VELOCITY_ALLOC_SNAPSHOT_MIN_SIZE (sizeof(velocity_alloc_snapshot))

typedef struct velocity_alloc_verify_report {
    uint32_t abi_version;
    uint32_t struct_size;
    uint32_t ok;            /* 1 if verification found no errors */
    uint32_t error_count;
    uint32_t first_status;  /* velocity_alloc_status of first error */
    uint32_t reserved;

    uint64_t slabs_checked;
    uint64_t blocks_checked;
    uint64_t live_blocks_checked;
    uint64_t free_blocks_checked;
    uint64_t cached_blocks_checked;
    uint64_t free_list_nodes_checked;

    /* Human-readable first error detail; empty when ok == 1. */
    char message[160];
} velocity_alloc_verify_report;

#define VELOCITY_ALLOC_VERIFY_MIN_SIZE (sizeof(velocity_alloc_verify_report))

uint32_t velocity_alloc_abi_version(void);

void* velocity_alloc_malloc(size_t size);
void* velocity_alloc_calloc(size_t count, size_t size);
void* velocity_alloc_realloc(void* ptr, size_t size);
void* velocity_alloc_aligned_alloc(size_t alignment, size_t size);
void velocity_alloc_free(void* ptr);

/* Returns usable bytes for live allocations, or 0 for NULL/invalid pointers.
 * This inspects only allocator metadata and cannot validate arbitrary or
 * unmapped pointers (callers must pass pointers returned by this allocator). */
size_t velocity_alloc_usable_size(const void* ptr);

/* Thread-safe snapshot of cumulative/current counters. Returns OK or
 * VELOCITY_ALLOC_ERR_INVALID_ARGUMENT for NULL/too-small out_size. */
velocity_alloc_status velocity_alloc_snapshot_get(
    velocity_alloc_snapshot* out, size_t out_size);

/* Flushes the calling thread's free caches to per-slab global free lists,
 * allowing completely unused slabs to be reclaimed. Returns number of blocks
 * flushed. Does not release live allocations. */
uint64_t velocity_alloc_flush_thread_cache(void);

/* Internal integrity verification. Checks slab metadata, size classes, slab
 * free lists, TLS cache ownership and per-slab block accounting. Returns
 * VELOCITY_ALLOC_OK (report.ok == 1) or the first error status. It only
 * inspects allocator-owned metadata/blocks; it does not claim arbitrary or
 * unmapped pointers can be safely validated. report may be NULL to just get
 * the status. No allocations are performed. */
velocity_alloc_status velocity_alloc_verify(
    velocity_alloc_verify_report* report, size_t report_size);

/* Legacy cumulative/current stats (ABI v1 layout preserved). */
void velocity_alloc_get_stats(velocity_alloc_stats* out);
/* Resets cumulative counters and peaks; preserves current live/mapped gauges.
 * Call only when quiescent. */
void velocity_alloc_reset_stats(void);

#ifdef __cplusplus
}
#endif

#endif /* VELOCITY_ALLOC_H */
