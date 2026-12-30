/*
 * Velocity Memory standalone allocator (C11, opt-in, no malloc interposition).
 *
 * Design:
 *  - 16-byte aligned small allocations carved from mmap-backed slabs into
 *    16..32768 byte size classes. Each slab embeds its own descriptor at the
 *    mapping base and owns a per-slab free list of globally cached blocks.
 *  - Per-thread free caches (capacity 16/class) are single-owner structures:
 *    the owner publishes each pop/push with a sequence counter (seqlock)
 *    instead of taking a per-operation spin lock. Snapshot does not read cache
 *    slots; verify stops new cache operations and retries a full cache+slab
 *    scan until every cache sequence is stable. Per-class 64-byte-padded spin
 *    locks protect slab lists, global per-slab free lists, and cache flush/
 *    overflow mutations (serialized against verify's all-class lock), and are
 *    taken on a cache miss (one block), cache overflow, or explicit flush.
 *  - Remote-free overflow handling: small-block headers carry the allocating
 *    thread cache token in their otherwise-unused small-block span field.
 *    The token is only compared for equality, never dereferenced, so thread
 *    exit or TLS address reuse degrades to the safe same-thread path. When a
 *    cache overflows on a block allocated by another thread, the freeing
 *    thread flushes its whole class cache (<=16 blocks) to global slab free
 *    lists under one class-lock acquisition and retains the new block as the
 *    first cache entry. This preserves the per-thread cap of 16 and slab
 *    outstanding ownership accounting while amortizing the class lock across
 *    a batch. Same-thread overflow keeps the documented one-block global push
 *    (cache stays full at 16), and batch allocation refill is not used because
 *    prefetched blocks would remain TLS-owned after allocation bursts, changing
 *    the existing flush/reclamation expectations.
 *  - Each slab tracks its outstanding (live + TLS-cached) block count under
 *    the class lock; TLS cache hit/fill transitions do not change it. A slab
 *    is reclaimed only when outstanding and global free-list accounting show
 *    every block is free, so no live block or TLS cache reference exists;
 *    reclamation removes the slab from the class lists and munmaps it (O(1),
 *    no free-list scan).
 *  - Partial-slab page madvise decommit is deliberately not implemented:
 *    slab metadata is embedded at the mapping base, free-list links live in
 *    freed block payloads, blocks may straddle pages, and TLS-cached blocks
 *    must remain readable for magic/ownership verification. Decommitting any
 *    page containing a cached/free/live block would corrupt metadata or break
 *    free-list/verification traversal; only completely idle slabs are
 *    unmapped, which returns all pages. This is documented in KNOWN_ISSUES and
 *    measured by the benchmark reclamation phase.
 *  - Cumulative/live operation statistics are maintained per thread and folded
 *    on snapshot/stats queries and thread teardown, avoiding shared atomic
 *    read-modify-writes on hot allocation/free paths. Peaks fold per-thread
 *    high-water marks plus the combined live gauge. Reset clears per-thread
 *    peaks and restarts the global peak at the current live gauge.
 *  - Large allocations (>32768) and over-aligned raw spans use direct mmap
 *    regions.
 *  - A 32-byte block header stores atomic magic/requested metadata plus
 *    class/flags/raw for realloc, usable size, double-free detection and
 *    verification.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "velocity/alloc.h"

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define VEL_MAGIC_ACTIVE 0x56454C41u /* "VELA" */
#define VEL_MAGIC_FREED 0x46524545u  /* "FREE" */
#define VEL_SLAB_MAGIC 0x534Cu       /* "SL" (uint16_t field) */
#define VEL_HDR_SIZE 32u
#define VEL_MIN_ALIGN 16u
#define VEL_MAX_SMALL 32768u
#define VEL_TLS_CACHE_CAP 16u
#define VEL_CLASS_LARGE 0xFFFFu
#define VEL_FLAG_ALIGNED 0x0001u
#define VEL_MAX_SLAB_BLOCKS 4096u
#define VEL_VERIFY_BITMAP_WORDS (VEL_MAX_SLAB_BLOCKS / 64u)

static const size_t k_class_sizes[] = {
    16,    32,    48,    64,    80,    96,    112,   128,
    160,   192,   224,   256,   320,   384,   448,   512,
    640,   768,   896,   1024,  1280,  1536,  1792,  2048,
    2560,  3072,  3584,  4096,  5120,  6144,  7168,  8192,
    10240, 12288, 14336, 16384, 20480, 24576, 28672, 32768,
};
#define VEL_NUM_CLASSES (sizeof(k_class_sizes) / sizeof(k_class_sizes[0]))

typedef struct vel_hdr {
    _Atomic uint32_t magic;
    uint16_t class_idx;
    uint16_t flags;
    _Atomic uint64_t requested;
    uint64_t span_or_align; /* large: mapping span; aligned: alignment;
                               small: allocating thread cache token */
    void* raw;              /* small: owning slab; aligned: underlying raw ptr */
} vel_hdr;

_Static_assert(sizeof(vel_hdr) == VEL_HDR_SIZE, "vel_hdr must be 32 bytes");
_Static_assert(VEL_MIN_ALIGN % _Alignof(vel_hdr) == 0, "header alignment");

typedef struct vel_slab {
    struct vel_slab* all_next;
    struct vel_slab* all_prev;
    struct vel_slab* avail_next;
    struct vel_slab* avail_prev;
    void* base;
    size_t bytes;
    size_t blocks_offset;
    size_t stride;
    size_t block_count;
    size_t payload_size;
    uint16_t class_idx;
    uint16_t magic;
    uint32_t reserved;
    void* free_list;   /* global free blocks, protected by class lock */
    size_t free_blocks;
    /* Blocks owned by live allocations or TLS caches (not on free_list).
     * Protected by the per-class lock: TLS moves between live and cached do
     * not change this count; global alloc/free/flush transitions do. */
    size_t outstanding;
    uint32_t verify_cached; /* legacy scratch field, unused */
    uint32_t reserved2;
} vel_slab;

typedef struct vel_thread_stats {
    _Atomic uint64_t alloc_calls;
    _Atomic uint64_t calloc_calls;
    _Atomic uint64_t realloc_calls;
    _Atomic uint64_t aligned_alloc_calls;
    _Atomic uint64_t free_calls;
    _Atomic uint64_t failures;
    _Atomic uint64_t invalid_frees;
    _Atomic int64_t bytes_live;
    _Atomic int64_t bytes_live_peak;
    _Atomic uint64_t small_allocations;
    _Atomic uint64_t large_allocations;
} vel_thread_stats;

typedef struct vel_tls_cache {
    struct vel_tls_cache* next;
    int registered;
    _Atomic int stop;       /* verify stop handshake */
    _Atomic int miss_pace;  /* set after observed class-lock contention */
    _Atomic uint64_t seq;   /* owner seqlock; even = quiescent */
    uint64_t verify_seq;    /* scratch used only by verify (class locks held) */
    vel_thread_stats stats;
    _Atomic(void*) entries[VEL_NUM_CLASSES][VEL_TLS_CACHE_CAP];
    _Atomic uint16_t count[VEL_NUM_CLASSES];
} vel_tls_cache;

static _Thread_local _Alignas(64) vel_tls_cache g_tls;

typedef struct vel_class_lock {
    _Atomic int locked;
    unsigned char pad[60];
} vel_class_lock;
_Static_assert(sizeof(vel_class_lock) == 64u, "class lock padding");

static pthread_once_t g_init_once = PTHREAD_ONCE_INIT;
static _Alignas(64) vel_class_lock g_locks[VEL_NUM_CLASSES];

static void class_lock(size_t ci) {
    _Atomic int* l = &g_locks[ci].locked;
    unsigned spins = 0;
    while (atomic_exchange_explicit(l, 1, memory_order_acquire) != 0) {
        if (atomic_load_explicit(&g_tls.miss_pace,
                                 memory_order_relaxed) == 0) {
            atomic_store_explicit(&g_tls.miss_pace, 1,
                                  memory_order_relaxed);
        }
        while (atomic_load_explicit(l, memory_order_relaxed) != 0) {
            if (++spins > 128u) {
                sched_yield();
                spins = 0;
            } else {
#if defined(__x86_64__) || defined(__i386__)
                __builtin_ia32_pause();
#endif
            }
        }
    }
}

static void class_unlock(size_t ci) {
    atomic_store_explicit(&g_locks[ci].locked, 0, memory_order_release);
}

static vel_slab* g_all_slabs[VEL_NUM_CLASSES];
static vel_slab* g_avail_slabs[VEL_NUM_CLASSES];
static pthread_mutex_t g_registry_lock;
static pthread_key_t g_tls_key;
static int g_tls_key_ok = 0;
static vel_tls_cache* g_tls_caches = NULL;

typedef struct vel_stats_atomics {
    _Atomic uint64_t alloc_calls;
    _Atomic uint64_t calloc_calls;
    _Atomic uint64_t realloc_calls;
    _Atomic uint64_t aligned_alloc_calls;
    _Atomic uint64_t free_calls;
    _Atomic uint64_t failures;
    _Atomic uint64_t invalid_frees;
    _Atomic uint64_t bytes_live_peak;
    _Atomic uint64_t small_allocations;
    _Atomic uint64_t large_allocations;
    _Atomic uint64_t slabs_mapped; /* cumulative */
    _Atomic uint64_t large_mappings; /* cumulative */
    _Atomic uint64_t mapped_bytes_current;
    _Atomic uint64_t mapped_bytes_peak;
    _Atomic uint64_t slabs_current;
    _Atomic uint64_t slabs_reclaimed_total;
    _Atomic uint64_t slab_bytes_current;
    _Atomic uint64_t slab_bytes_mapped_total;
    _Atomic uint64_t slab_bytes_reclaimed_total;
    _Atomic uint64_t large_mappings_current;
    _Atomic uint64_t large_bytes_current;
    _Atomic uint64_t mapped_bytes_reclaimed_total;
} vel_stats_atomics;

static vel_stats_atomics g_stats;
/* Exited-thread/fallback contribution to the signed bytes_live gauge. */
static _Atomic int64_t g_bytes_live_base;

static void tls_destructor(void* arg);

/* ---------- basic helpers ---------- */

static size_t align_up(size_t value, size_t alignment) {
    return (value + alignment - 1u) & ~(alignment - 1u);
}

static int is_power_of_two(size_t value) {
    return value != 0u && (value & (value - 1u)) == 0u;
}

static uint64_t load_stat(const _Atomic uint64_t* v) {
    return atomic_load_explicit(v, memory_order_relaxed);
}

static void update_peak(_Atomic uint64_t* peak, uint64_t value) {
    uint64_t cur = atomic_load_explicit(peak, memory_order_relaxed);
    while (value > cur) {
        if (atomic_compare_exchange_weak_explicit(
                peak, &cur, value, memory_order_relaxed,
                memory_order_relaxed)) {
            break;
        }
    }
}

/* Single-writer relaxed add for per-thread stats slots (plain L1 ops). */
static inline void tstat_add_u64(_Atomic uint64_t* field, uint64_t v) {
    uint64_t cur = atomic_load_explicit(field, memory_order_relaxed);
    atomic_store_explicit(field, cur + v, memory_order_relaxed);
}

static inline void tstat_add_i64(_Atomic int64_t* field, int64_t v) {
    int64_t cur = atomic_load_explicit(field, memory_order_relaxed);
    atomic_store_explicit(field, cur + v, memory_order_relaxed);
}

static inline void stats_counter_add(_Atomic uint64_t* local,
                                     _Atomic uint64_t* global,
                                     uint64_t value) {
    if (g_tls.registered) {
        tstat_add_u64(local, value);
    } else {
        (void)atomic_fetch_add_explicit(
            global, value, memory_order_relaxed);
    }
}

#define STAT_INC(field)                                                        \
    stats_counter_add(&g_tls.stats.field, &g_stats.field, 1u)
#define STAT_ADD(field, value)                                                 \
    stats_counter_add(&g_tls.stats.field, &g_stats.field, (uint64_t)(value))

static void stats_live_add(uint64_t bytes) {
    if (g_tls.registered) {
        int64_t live = atomic_load_explicit(
                           &g_tls.stats.bytes_live, memory_order_relaxed) +
                       (int64_t)bytes;
        atomic_store_explicit(&g_tls.stats.bytes_live, live,
                              memory_order_relaxed);
        if (live > atomic_load_explicit(&g_tls.stats.bytes_live_peak,
                                        memory_order_relaxed)) {
            atomic_store_explicit(&g_tls.stats.bytes_live_peak, live,
                                  memory_order_relaxed);
        }
    } else {
        (void)atomic_fetch_add_explicit(
            &g_bytes_live_base, (int64_t)bytes, memory_order_relaxed);
    }
}

static void stats_live_sub(uint64_t bytes) {
    if (g_tls.registered) {
        tstat_add_i64(&g_tls.stats.bytes_live, -(int64_t)bytes);
    } else {
        (void)atomic_fetch_sub_explicit(
            &g_bytes_live_base, (int64_t)bytes, memory_order_relaxed);
    }
}

static void mapped_add(uint64_t bytes) {
    uint64_t now = atomic_fetch_add_explicit(
                       &g_stats.mapped_bytes_current, bytes,
                       memory_order_relaxed) +
                   bytes;
    update_peak(&g_stats.mapped_bytes_peak, now);
}

static void mapped_sub(uint64_t bytes) {
    (void)atomic_fetch_sub_explicit(
        &g_stats.mapped_bytes_current, bytes, memory_order_relaxed);
}

/* ---------- statistics folding ---------- */

typedef struct stats_totals {
    uint64_t alloc_calls;
    uint64_t calloc_calls;
    uint64_t realloc_calls;
    uint64_t aligned_alloc_calls;
    uint64_t free_calls;
    uint64_t failures;
    uint64_t invalid_frees;
    uint64_t small_allocations;
    uint64_t large_allocations;
    int64_t bytes_live;
    int64_t bytes_live_peak;
} stats_totals;

static void stats_read_cache(const vel_tls_cache* t, stats_totals* out) {
    out->alloc_calls += atomic_load_explicit(
        &t->stats.alloc_calls, memory_order_relaxed);
    out->calloc_calls += atomic_load_explicit(
        &t->stats.calloc_calls, memory_order_relaxed);
    out->realloc_calls += atomic_load_explicit(
        &t->stats.realloc_calls, memory_order_relaxed);
    out->aligned_alloc_calls += atomic_load_explicit(
        &t->stats.aligned_alloc_calls, memory_order_relaxed);
    out->free_calls += atomic_load_explicit(
        &t->stats.free_calls, memory_order_relaxed);
    out->failures += atomic_load_explicit(
        &t->stats.failures, memory_order_relaxed);
    out->invalid_frees += atomic_load_explicit(
        &t->stats.invalid_frees, memory_order_relaxed);
    out->small_allocations += atomic_load_explicit(
        &t->stats.small_allocations, memory_order_relaxed);
    out->large_allocations += atomic_load_explicit(
        &t->stats.large_allocations, memory_order_relaxed);
    out->bytes_live += atomic_load_explicit(
        &t->stats.bytes_live, memory_order_relaxed);
    int64_t tpeak = atomic_load_explicit(
        &t->stats.bytes_live_peak, memory_order_relaxed);
    if (tpeak > out->bytes_live_peak) out->bytes_live_peak = tpeak;
}

/* Caller holds g_registry_lock so the cache list and exited-thread fold are
 * stable; owner threads may update their own cache stats concurrently, which
 * is documented as momentarily approximate for live gauges. */
static void stats_fold_locked(stats_totals* out, uint64_t* peak_out) {
    memset(out, 0, sizeof(*out));
    out->alloc_calls = load_stat(&g_stats.alloc_calls);
    out->calloc_calls = load_stat(&g_stats.calloc_calls);
    out->realloc_calls = load_stat(&g_stats.realloc_calls);
    out->aligned_alloc_calls = load_stat(&g_stats.aligned_alloc_calls);
    out->free_calls = load_stat(&g_stats.free_calls);
    out->failures = load_stat(&g_stats.failures);
    out->invalid_frees = load_stat(&g_stats.invalid_frees);
    out->small_allocations = load_stat(&g_stats.small_allocations);
    out->large_allocations = load_stat(&g_stats.large_allocations);
    out->bytes_live = atomic_load_explicit(
        &g_bytes_live_base, memory_order_relaxed);
    for (vel_tls_cache* t = g_tls_caches; t; t = t->next) {
        stats_read_cache(t, out);
    }
    uint64_t live = out->bytes_live > 0
                        ? (uint64_t)out->bytes_live
                        : 0u;
    if (out->bytes_live_peak < 0) out->bytes_live_peak = 0;
    update_peak(&g_stats.bytes_live_peak, live);
    update_peak(&g_stats.bytes_live_peak,
                (uint64_t)out->bytes_live_peak);
    *peak_out = load_stat(&g_stats.bytes_live_peak);
}

/* Fold one exiting thread's stats into the global accumulators. Caller holds
 * g_registry_lock and the thread no longer mutates its cache. */
static void fold_cache_stats_locked(vel_tls_cache* t) {
    (void)atomic_fetch_add_explicit(&g_stats.alloc_calls,
        atomic_load_explicit(&t->stats.alloc_calls, memory_order_relaxed),
        memory_order_relaxed);
    (void)atomic_fetch_add_explicit(&g_stats.calloc_calls,
        atomic_load_explicit(&t->stats.calloc_calls, memory_order_relaxed),
        memory_order_relaxed);
    (void)atomic_fetch_add_explicit(&g_stats.realloc_calls,
        atomic_load_explicit(&t->stats.realloc_calls, memory_order_relaxed),
        memory_order_relaxed);
    (void)atomic_fetch_add_explicit(&g_stats.aligned_alloc_calls,
        atomic_load_explicit(&t->stats.aligned_alloc_calls,
                             memory_order_relaxed),
        memory_order_relaxed);
    (void)atomic_fetch_add_explicit(&g_stats.free_calls,
        atomic_load_explicit(&t->stats.free_calls, memory_order_relaxed),
        memory_order_relaxed);
    (void)atomic_fetch_add_explicit(&g_stats.failures,
        atomic_load_explicit(&t->stats.failures, memory_order_relaxed),
        memory_order_relaxed);
    (void)atomic_fetch_add_explicit(&g_stats.invalid_frees,
        atomic_load_explicit(&t->stats.invalid_frees,
                             memory_order_relaxed),
        memory_order_relaxed);
    (void)atomic_fetch_add_explicit(&g_stats.small_allocations,
        atomic_load_explicit(&t->stats.small_allocations,
                             memory_order_relaxed),
        memory_order_relaxed);
    (void)atomic_fetch_add_explicit(&g_stats.large_allocations,
        atomic_load_explicit(&t->stats.large_allocations,
                             memory_order_relaxed),
        memory_order_relaxed);
    (void)atomic_fetch_add_explicit(&g_bytes_live_base,
        atomic_load_explicit(&t->stats.bytes_live, memory_order_relaxed),
        memory_order_relaxed);
    int64_t tpeak = atomic_load_explicit(
        &t->stats.bytes_live_peak, memory_order_relaxed);
    if (tpeak > 0) {
        update_peak(&g_stats.bytes_live_peak, (uint64_t)tpeak);
    }
}

/* ---------- initialization / TLS cache ---------- */

static void init_global(void) {
    for (size_t i = 0; i < VEL_NUM_CLASSES; ++i) {
        g_locks[i].locked = 0;
        g_all_slabs[i] = NULL;
        g_avail_slabs[i] = NULL;
    }
    pthread_mutex_init(&g_registry_lock, NULL);
    if (pthread_key_create(&g_tls_key, tls_destructor) == 0) {
        g_tls_key_ok = 1;
    }
}

static void ensure_ready_slow(void) {
    pthread_once(&g_init_once, init_global);
    if (!g_tls.registered && g_tls_key_ok) {
        if (pthread_setspecific(g_tls_key, &g_tls) == 0) {
            pthread_mutex_lock(&g_registry_lock);
            g_tls.next = g_tls_caches;
            g_tls_caches = &g_tls;
            g_tls.registered = 1;
            pthread_mutex_unlock(&g_registry_lock);
        }
    }
}

static inline void ensure_ready(void) {
    if (!g_tls.registered) ensure_ready_slow();
}

static inline uint64_t cache_seq_begin(vel_tls_cache* t) {
    uint64_t seq = atomic_load_explicit(&t->seq, memory_order_relaxed);
    atomic_store_explicit(&t->seq, seq + 1u, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    return seq;
}

static inline void cache_seq_end(vel_tls_cache* t, uint64_t seq) {
    atomic_store_explicit(&t->seq, seq + 2u, memory_order_release);
}

static inline int cache_is_stopped(const vel_tls_cache* t) {
    return atomic_load_explicit(&t->stop, memory_order_acquire) != 0;
}

static void lock_all_classes(void) {
    for (size_t i = 0; i < VEL_NUM_CLASSES; ++i) {
        class_lock(i);
    }
}

static void unlock_all_classes(void) {
    for (size_t i = VEL_NUM_CLASSES; i > 0; --i) {
        class_unlock(i - 1u);
    }
}

/* Lock order: class locks (ascending) -> registry. Owner TLS pop/push uses
 * only the per-cache seqlock and never takes a class or registry lock.
 * Flush/overflow/destructor cache mutations take the relevant class lock, so
 * verify (which holds all class locks while scanning cache snapshots) is
 * serialized against them without a cache lock. Verify sets each cache's
 * stop flag and retries until every owner sequence is quiescent and stable
 * across the full scan. */

/* ---------- slab list helpers (class lock held) ---------- */

static void slab_add_all_locked(size_t ci, vel_slab* slab) {
    slab->all_prev = NULL;
    slab->all_next = g_all_slabs[ci];
    if (g_all_slabs[ci]) g_all_slabs[ci]->all_prev = slab;
    g_all_slabs[ci] = slab;
}

static void slab_remove_all_locked(size_t ci, vel_slab* slab) {
    if (slab->all_prev) {
        slab->all_prev->all_next = slab->all_next;
    } else if (g_all_slabs[ci] == slab) {
        g_all_slabs[ci] = slab->all_next;
    }
    if (slab->all_next) slab->all_next->all_prev = slab->all_prev;
    slab->all_prev = NULL;
    slab->all_next = NULL;
}

static void slab_add_avail_locked(size_t ci, vel_slab* slab) {
    slab->avail_prev = NULL;
    slab->avail_next = g_avail_slabs[ci];
    if (g_avail_slabs[ci]) g_avail_slabs[ci]->avail_prev = slab;
    g_avail_slabs[ci] = slab;
}

static void slab_remove_avail_locked(size_t ci, vel_slab* slab) {
    if (slab->avail_prev) {
        slab->avail_prev->avail_next = slab->avail_next;
    } else if (g_avail_slabs[ci] == slab) {
        g_avail_slabs[ci] = slab->avail_next;
    }
    if (slab->avail_next) slab->avail_next->avail_prev = slab->avail_prev;
    slab->avail_prev = NULL;
    slab->avail_next = NULL;
}

static void reclaim_slab_locked(size_t ci, vel_slab* slab) {
    if (!slab || slab->magic != VEL_SLAB_MAGIC) return;
    if (slab->outstanding != 0u) return;
    if (slab->free_blocks != slab->block_count) return;
    if (slab->free_list == NULL) return;

    slab_remove_avail_locked(ci, slab);
    slab_remove_all_locked(ci, slab);
    void* base = slab->base;
    size_t bytes = slab->bytes;
    slab->magic = 0;
    (void)munmap(base, bytes);

    (void)atomic_fetch_sub_explicit(
        &g_stats.slabs_current, 1u, memory_order_relaxed);
    (void)atomic_fetch_sub_explicit(
        &g_stats.slab_bytes_current, (uint64_t)bytes, memory_order_relaxed);
    (void)atomic_fetch_add_explicit(
        &g_stats.slabs_reclaimed_total, 1u, memory_order_relaxed);
    (void)atomic_fetch_add_explicit(
        &g_stats.slab_bytes_reclaimed_total, (uint64_t)bytes,
        memory_order_relaxed);
    (void)atomic_fetch_add_explicit(
        &g_stats.mapped_bytes_reclaimed_total, (uint64_t)bytes,
        memory_order_relaxed);
    mapped_sub((uint64_t)bytes);
}

/* Push a freed block into its slab global free list (class lock held). */
static void slab_push_global_locked(size_t ci, vel_hdr* hdr) {
    vel_slab* slab = (vel_slab*)hdr->raw;
    int was_empty = (slab->free_list == NULL);
    *(void**)((char*)hdr + VEL_HDR_SIZE) = slab->free_list;
    slab->free_list = hdr;
    slab->free_blocks++;
    if (was_empty) slab_add_avail_locked(ci, slab);
    slab->outstanding--;
    if (slab->outstanding == 0u) {
        reclaim_slab_locked(ci, slab);
    }
}

/* ---------- TLS cache operations ---------- */

static void* tls_pop_block(size_t ci, size_t requested) {
    vel_tls_cache* t = &g_tls;
    if (!t->registered) return NULL;
    if (cache_is_stopped(t)) return NULL;
    uint16_t count =
        atomic_load_explicit(&t->count[ci], memory_order_relaxed);
    if (count == 0u) {
        /* If this thread has observed class-lock contention, reinsert the
         * serialization point at the TLS->global transition. Uncontended
         * threads pay nothing; contended threads avoid the lock convoy that
         * removing the old per-op cache lock would otherwise expose. */
        if (atomic_load_explicit(&t->miss_pace, memory_order_relaxed) != 0) {
            (void)atomic_exchange_explicit(&t->miss_pace, 1,
                                           memory_order_relaxed);
        }
        return NULL;
    }
    uint64_t seq = cache_seq_begin(t);
    uint16_t idx = (uint16_t)(count - 1u);
    vel_hdr* hdr = (vel_hdr*)atomic_load_explicit(
        &t->entries[ci][idx], memory_order_relaxed);
    atomic_store_explicit(&t->count[ci], idx, memory_order_relaxed);
    /* class_idx/flags/raw are immutable for small blocks; publish the
     * allocating-cache token, requested size and ACTIVE state. The token is
     * a batching hint used when this block is later freed remotely. */
    hdr->span_or_align = (uint64_t)(uintptr_t)t;
    atomic_store_explicit(&hdr->requested, (uint64_t)requested,
                          memory_order_relaxed);
    atomic_store_explicit(&hdr->magic, VEL_MAGIC_ACTIVE,
                          memory_order_release);
    cache_seq_end(t, seq);
    return hdr;
}

/* Flush one class of a thread cache to global slab free lists. Takes the
 * class lock, which also serializes against verify's all-class snapshot and
 * against allocator operations on this slab; never call with it held. */
static uint64_t flush_cache_class(vel_tls_cache* t, size_t ci) {
    uint64_t moved = 0;
    class_lock(ci);
    uint16_t count =
        atomic_load_explicit(&t->count[ci], memory_order_relaxed);
    while (count > 0u) {
        uint16_t idx = (uint16_t)(count - 1u);
        vel_hdr* hdr = (vel_hdr*)atomic_load_explicit(
            &t->entries[ci][idx], memory_order_relaxed);
        slab_push_global_locked(ci, hdr);
        ++moved;
        count = idx;
    }
    atomic_store_explicit(&t->count[ci], 0u, memory_order_relaxed);
    class_unlock(ci);
    return moved;
}

/* Returns 1 if the block was cached; a full cache leaves the block for the
 * caller's global free-list path (preserves the per-thread cache cap). */
static int tls_push_block(size_t ci, vel_hdr* hdr) {
    vel_tls_cache* t = &g_tls;
    if (!t->registered) return 0;
    if (cache_is_stopped(t)) return 0;
    uint16_t count =
        atomic_load_explicit(&t->count[ci], memory_order_relaxed);
    if (count >= VEL_TLS_CACHE_CAP) return 0;
    uint64_t seq = cache_seq_begin(t);
    atomic_store_explicit(&hdr->magic, VEL_MAGIC_FREED,
                          memory_order_release);
    atomic_store_explicit(&t->entries[ci][count], hdr,
                          memory_order_relaxed);
    atomic_store_explicit(&t->count[ci], (uint16_t)(count + 1u),
                          memory_order_relaxed);
    cache_seq_end(t, seq);
    return 1;
}

/* Remote-free overflow batching: when a full cache overflows on a block that
 * was allocated by another thread, flush the whole class cache (<= 16 blocks)
 * to the global slab free lists under one class-lock acquisition and retain
 * the new freed block as the first cache entry. The cache cap of 16 is never
 * exceeded and every block remains owned (outstanding) until pushed global.
 * Same-thread overflow keeps the one-block global push path, preserving the
 * existing cache-cap-16 ownership/flush behavior encoded by the tests. */
static void tls_overflow_remote(size_t ci, vel_hdr* hdr) {
    vel_tls_cache* t = &g_tls;
    class_lock(ci);
    uint16_t count =
        atomic_load_explicit(&t->count[ci], memory_order_relaxed);
    while (count > 0u) {
        uint16_t idx = (uint16_t)(count - 1u);
        vel_hdr* cached = (vel_hdr*)atomic_load_explicit(
            &t->entries[ci][idx], memory_order_relaxed);
        slab_push_global_locked(ci, cached);
        count = idx;
    }
    atomic_store_explicit(&hdr->magic, VEL_MAGIC_FREED,
                          memory_order_release);
    atomic_store_explicit(&hdr->requested, 0u, memory_order_relaxed);
    atomic_store_explicit(&t->entries[ci][0], hdr,
                          memory_order_relaxed);
    atomic_store_explicit(&t->count[ci], 1u, memory_order_relaxed);
    class_unlock(ci);
}

static void tls_destructor(void* arg) {
    vel_tls_cache* t = (vel_tls_cache*)arg;
    if (!t) return;
    for (size_t ci = 0; ci < VEL_NUM_CLASSES; ++ci) {
        if (atomic_load_explicit(&t->count[ci], memory_order_relaxed) !=
            0u) {
            (void)flush_cache_class(t, ci);
        }
    }
    pthread_mutex_lock(&g_registry_lock);
    fold_cache_stats_locked(t);
    vel_tls_cache** pp = &g_tls_caches;
    while (*pp) {
        if (*pp == t) {
            *pp = t->next;
            break;
        }
        pp = &(*pp)->next;
    }
    t->next = NULL;
    pthread_mutex_unlock(&g_registry_lock);
    t->registered = 0;
}

uint64_t velocity_alloc_flush_thread_cache(void) {
    ensure_ready();
    uint64_t moved = 0;
    for (size_t ci = 0; ci < VEL_NUM_CLASSES; ++ci) {
        if (atomic_load_explicit(&g_tls.count[ci],
                                 memory_order_relaxed) != 0u) {
            moved += flush_cache_class(&g_tls, ci);
        }
    }
    return moved;
}

/* ---------- slab creation / small allocation ---------- */

static size_t class_for_size(size_t size) {
    /* Classes cover 8 x 16-byte steps up to 128, then groups of four
     * doubling steps up to 32768; map directly without a linear scan. */
    if (size > VEL_MAX_SMALL) return VEL_CLASS_LARGE;
    if (size <= 128u) {
        return size == 0u ? 0u : (size - 1u) >> 4;
    }
    size_t v = size - 1u;
    unsigned bucket;
#if defined(__GNUC__) || defined(__clang__)
    bucket = 31u - (unsigned)__builtin_clz((unsigned)v);
#else
    bucket = 0u;
    for (size_t t = v; t >= 256u; t >>= 1) ++bucket;
    bucket += 8u;
#endif
    /* v in [2^bucket, 2^(bucket+1)); bucket 7 -> class 8 (step 32). */
    size_t step_shift = (size_t)bucket - 2u;
    size_t base = (size_t)bucket * 4u - 20u;
    size_t offset = (v - ((size_t)1u << bucket)) >> step_shift;
    return base + offset;
}

static vel_slab* create_slab(size_t ci) {
    size_t payload = k_class_sizes[ci];
    size_t stride = align_up(VEL_HDR_SIZE + payload, VEL_MIN_ALIGN);
    size_t blocks_offset = align_up(sizeof(vel_slab), VEL_MIN_ALIGN);
    /* Classes up to 4096 bytes keep 64 blocks per slab so one 64-op
     * alloc/free burst fits without repeated slab map/reclaim cycles. Larger
     * classes keep the 8-block baseline sizing to bound RSS. */
    size_t target_blocks = payload <= 4096u ? 64u : 8u;
    size_t slab_bytes = stride * target_blocks;
    if (slab_bytes < 65536u) slab_bytes = 65536u;
    slab_bytes = align_up(slab_bytes, (size_t)4096u);
    if (slab_bytes <= blocks_offset + stride) {
        slab_bytes = align_up(blocks_offset + stride, (size_t)4096u);
    }
    size_t count = (slab_bytes - blocks_offset) / stride;
    if (count == 0u) return NULL;
    if (count > VEL_MAX_SLAB_BLOCKS) return NULL;

    void* base = mmap(NULL, slab_bytes, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) return NULL;

    vel_slab* slab = (vel_slab*)base;
    memset(slab, 0, sizeof(*slab));
    slab->base = base;
    slab->bytes = slab_bytes;
    slab->blocks_offset = blocks_offset;
    slab->stride = stride;
    slab->block_count = count;
    slab->payload_size = payload;
    slab->class_idx = (uint16_t)ci;
    slab->magic = VEL_SLAB_MAGIC;
    slab->outstanding = 0u;

    void* free_list = NULL;
    for (size_t i = count; i > 0u; --i) {
        vel_hdr* hdr =
            (vel_hdr*)((char*)base + blocks_offset + (i - 1u) * stride);
        atomic_store_explicit(&hdr->magic, VEL_MAGIC_FREED,
                              memory_order_relaxed);
        hdr->class_idx = (uint16_t)ci;
        hdr->flags = 0;
        atomic_store_explicit(&hdr->requested, 0u, memory_order_relaxed);
        hdr->span_or_align = 0;
        hdr->raw = slab;
        *(void**)((char*)hdr + VEL_HDR_SIZE) = free_list;
        free_list = hdr;
    }
    slab->free_list = free_list;
    slab->free_blocks = count;
    return slab;
}

static void note_slab_mapped_locked(vel_slab* slab) {
    (void)atomic_fetch_add_explicit(
        &g_stats.slabs_mapped, 1u, memory_order_relaxed);
    (void)atomic_fetch_add_explicit(
        &g_stats.slabs_current, 1u, memory_order_relaxed);
    (void)atomic_fetch_add_explicit(
        &g_stats.slab_bytes_mapped_total, (uint64_t)slab->bytes,
        memory_order_relaxed);
    (void)atomic_fetch_add_explicit(
        &g_stats.slab_bytes_current, (uint64_t)slab->bytes,
        memory_order_relaxed);
    mapped_add((uint64_t)slab->bytes);
}

static void* alloc_small_block(size_t ci, size_t requested) {
    void* block = tls_pop_block(ci, requested);
    if (block) return block;

    class_lock(ci);
    vel_slab* slab = g_avail_slabs[ci];
    if (slab) {
        void* b = slab->free_list;
        slab->free_list = *(void**)((char*)b + VEL_HDR_SIZE);
        slab->free_blocks--;
        if (!slab->free_list) slab_remove_avail_locked(ci, slab);
        vel_hdr* hdr = (vel_hdr*)b;
        hdr->span_or_align = (uint64_t)(uintptr_t)&g_tls;
        atomic_store_explicit(&hdr->requested, (uint64_t)requested,
                              memory_order_relaxed);
        atomic_store_explicit(&hdr->magic, VEL_MAGIC_ACTIVE,
                              memory_order_release);
        slab->outstanding++;
        class_unlock(ci);
        return b;
    }
    class_unlock(ci);

    slab = create_slab(ci);
    if (!slab) {
        errno = ENOMEM;
        return NULL;
    }
    class_lock(ci);
    slab_add_all_locked(ci, slab);
    note_slab_mapped_locked(slab);
    void* b = slab->free_list;
    slab->free_list = *(void**)((char*)b + VEL_HDR_SIZE);
    slab->free_blocks--;
    vel_hdr* hdr = (vel_hdr*)b;
    hdr->span_or_align = (uint64_t)(uintptr_t)&g_tls;
    atomic_store_explicit(&hdr->requested, (uint64_t)requested,
                          memory_order_relaxed);
    atomic_store_explicit(&hdr->magic, VEL_MAGIC_ACTIVE,
                          memory_order_release);
    slab->outstanding++;
    if (slab->free_list) slab_add_avail_locked(ci, slab);
    class_unlock(ci);
    return b;
}

/* ---------- core allocation/free ---------- */

static void* normal_alloc(size_t size, int* is_large) {
    size_t ci = class_for_size(size);
    if (ci < VEL_NUM_CLASSES) {
        void* block = alloc_small_block(ci, size);
        if (!block) {
            errno = ENOMEM;
            return NULL;
        }
        *is_large = 0;
        return (char*)block + VEL_HDR_SIZE;
    }

    if (size > SIZE_MAX - VEL_HDR_SIZE - 4095u) {
        errno = ENOMEM;
        return NULL;
    }
    size_t span = align_up(VEL_HDR_SIZE + size, (size_t)4096u);
    void* base = mmap(NULL, span, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) {
        errno = ENOMEM;
        return NULL;
    }
    mapped_add((uint64_t)span);
    (void)atomic_fetch_add_explicit(
        &g_stats.large_mappings, 1u, memory_order_relaxed);
    (void)atomic_fetch_add_explicit(
        &g_stats.large_mappings_current, 1u, memory_order_relaxed);
    (void)atomic_fetch_add_explicit(
        &g_stats.large_bytes_current, (uint64_t)span, memory_order_relaxed);

    vel_hdr* hdr = (vel_hdr*)base;
    hdr->class_idx = VEL_CLASS_LARGE;
    hdr->flags = 0;
    atomic_store_explicit(&hdr->requested, (uint64_t)size,
                          memory_order_relaxed);
    hdr->span_or_align = span;
    hdr->raw = NULL;
    atomic_store_explicit(&hdr->magic, VEL_MAGIC_ACTIVE,
                          memory_order_release);
    *is_large = 1;
    return (char*)base + VEL_HDR_SIZE;
}

static void release_active_block(vel_hdr* hdr);

/* Internal/aligned raw release validates the header exactly once. */
static void release_checked_block(vel_hdr* hdr) {
    if (atomic_load_explicit(&hdr->magic, memory_order_acquire) !=
        VEL_MAGIC_ACTIVE) {
        STAT_INC(invalid_frees);
        return;
    }
    release_active_block(hdr);
}

/* Release a block whose ACTIVE magic was already validated by the caller. */
static void release_active_block(vel_hdr* hdr) {
    if (hdr->flags & VEL_FLAG_ALIGNED) {
        void* raw = hdr->raw;
        atomic_store_explicit(&hdr->magic, VEL_MAGIC_FREED,
                              memory_order_release);
        hdr->raw = NULL;
        if (raw) {
            release_checked_block(
                (vel_hdr*)((char*)raw - VEL_HDR_SIZE));
        }
        return;
    }

    if (hdr->class_idx == VEL_CLASS_LARGE) {
        size_t span = (size_t)hdr->span_or_align;
        atomic_store_explicit(&hdr->magic, VEL_MAGIC_FREED,
                              memory_order_release);
        (void)munmap(hdr, span);
        mapped_sub((uint64_t)span);
        (void)atomic_fetch_add_explicit(
            &g_stats.mapped_bytes_reclaimed_total, (uint64_t)span,
            memory_order_relaxed);
        (void)atomic_fetch_sub_explicit(
            &g_stats.large_mappings_current, 1u, memory_order_relaxed);
        (void)atomic_fetch_sub_explicit(
            &g_stats.large_bytes_current, (uint64_t)span,
            memory_order_relaxed);
        return;
    }

    if (hdr->class_idx >= VEL_NUM_CLASSES) {
        STAT_INC(invalid_frees);
        return;
    }

    size_t ci = hdr->class_idx;
    vel_slab* slab = (vel_slab*)hdr->raw;
    if (!slab || slab->magic != VEL_SLAB_MAGIC || slab->class_idx != ci) {
        STAT_INC(invalid_frees);
        return;
    }
    if (tls_push_block(ci, hdr)) return;
    if (g_tls.registered &&
        hdr->span_or_align != (uint64_t)(uintptr_t)&g_tls) {
        tls_overflow_remote(ci, hdr);
        return;
    }

    class_lock(ci);
    atomic_store_explicit(&hdr->magic, VEL_MAGIC_FREED,
                          memory_order_release);
    atomic_store_explicit(&hdr->requested, 0u, memory_order_relaxed);
    hdr->span_or_align = 0;
    slab_push_global_locked(ci, hdr);
    class_unlock(ci);
}

static void* aligned_alloc_internal(size_t alignment, size_t size,
                                    int* is_large) {
    if (alignment <= VEL_MIN_ALIGN) {
        return normal_alloc(size, is_large);
    }
    if (size > SIZE_MAX - VEL_HDR_SIZE - alignment) {
        errno = ENOMEM;
        return NULL;
    }
    size_t raw_size = size + alignment + VEL_HDR_SIZE;
    int raw_large = 0;
    void* raw = normal_alloc(raw_size, &raw_large);
    if (!raw) return NULL;

    uintptr_t raw_addr = (uintptr_t)raw;
    uintptr_t aligned_addr =
        (raw_addr + VEL_HDR_SIZE + alignment - 1u) &
        ~(uintptr_t)(alignment - 1u);
    vel_hdr* hdr = (vel_hdr*)(aligned_addr - VEL_HDR_SIZE);
    hdr->class_idx = VEL_CLASS_LARGE;
    hdr->flags = VEL_FLAG_ALIGNED;
    atomic_store_explicit(&hdr->requested, (uint64_t)size,
                          memory_order_relaxed);
    hdr->span_or_align = alignment;
    hdr->raw = raw;
    atomic_store_explicit(&hdr->magic, VEL_MAGIC_ACTIVE,
                          memory_order_release);
    *is_large = raw_large;
    return (void*)aligned_addr;
}

static size_t usable_size_of_header(const vel_hdr* hdr);

static size_t usable_size_active(const vel_hdr* hdr) {
    if (hdr->flags & VEL_FLAG_ALIGNED) {
        if (!hdr->raw) return 0;
        const vel_hdr* raw_hdr =
            (const vel_hdr*)((const char*)hdr->raw - VEL_HDR_SIZE);
        size_t raw_usable = usable_size_of_header(raw_hdr);
        uintptr_t raw_user = (uintptr_t)hdr->raw;
        uintptr_t aligned_user = (uintptr_t)((const char*)hdr + VEL_HDR_SIZE);
        if (aligned_user <= raw_user) return 0;
        size_t consumed = (size_t)(aligned_user - raw_user);
        return raw_usable > consumed ? raw_usable - consumed : 0;
    }
    if (hdr->class_idx == VEL_CLASS_LARGE) {
        size_t span = (size_t)hdr->span_or_align;
        return span > VEL_HDR_SIZE ? span - VEL_HDR_SIZE : 0;
    }
    if (hdr->class_idx < VEL_NUM_CLASSES) {
        return k_class_sizes[hdr->class_idx];
    }
    return 0;
}

static size_t usable_size_of_header(const vel_hdr* hdr) {
    if (!hdr ||
        atomic_load_explicit(&hdr->magic, memory_order_acquire) !=
            VEL_MAGIC_ACTIVE) {
        return 0;
    }
    return usable_size_active(hdr);
}

/* ---------- public API ---------- */

uint32_t velocity_alloc_abi_version(void) {
    return VELOCITY_ALLOC_ABI_VERSION;
}

void* velocity_alloc_malloc(size_t size) {
    ensure_ready();
    int is_large = 0;
    void* ptr = normal_alloc(size, &is_large);
    if (!ptr) {
        STAT_INC(failures);
        return NULL;
    }
    STAT_INC(alloc_calls);
    if (is_large) {
        STAT_INC(large_allocations);
    } else {
        STAT_INC(small_allocations);
    }
    stats_live_add((uint64_t)size);
    return ptr;
}

void* velocity_alloc_calloc(size_t count, size_t size) {
    ensure_ready();
    if (size != 0u && count > SIZE_MAX / size) {
        errno = ENOMEM;
        STAT_INC(failures);
        return NULL;
    }
    size_t total = count * size;
    int is_large = 0;
    void* ptr = normal_alloc(total, &is_large);
    if (!ptr) {
        STAT_INC(failures);
        return NULL;
    }
    if (total != 0u) memset(ptr, 0, total);
    STAT_INC(calloc_calls);
    if (is_large) {
        STAT_INC(large_allocations);
    } else {
        STAT_INC(small_allocations);
    }
    stats_live_add((uint64_t)total);
    return ptr;
}

void* velocity_alloc_aligned_alloc(size_t alignment, size_t size) {
    ensure_ready();
    if (!is_power_of_two(alignment)) {
        errno = EINVAL;
        STAT_INC(failures);
        return NULL;
    }
    int is_large = 0;
    void* ptr = aligned_alloc_internal(alignment, size, &is_large);
    if (!ptr) {
        STAT_INC(failures);
        return NULL;
    }
    STAT_INC(aligned_alloc_calls);
    if (is_large) {
        STAT_INC(large_allocations);
    } else {
        STAT_INC(small_allocations);
    }
    stats_live_add((uint64_t)size);
    return ptr;
}

size_t velocity_alloc_usable_size(const void* ptr) {
    if (!ptr) return 0;
    const vel_hdr* hdr =
        (const vel_hdr*)((const char*)ptr - VEL_HDR_SIZE);
    return usable_size_of_header(hdr);
}

void* velocity_alloc_realloc(void* ptr, size_t size) {
    ensure_ready();
    STAT_INC(realloc_calls);

    if (!ptr) {
        return velocity_alloc_malloc(size);
    }
    if (size == 0u) {
        velocity_alloc_free(ptr);
        return NULL;
    }

    vel_hdr* hdr = (vel_hdr*)((char*)ptr - VEL_HDR_SIZE);
    if (atomic_load_explicit(&hdr->magic, memory_order_acquire) !=
        VEL_MAGIC_ACTIVE) {
        return NULL;
    }

    uint64_t old_requested =
        atomic_load_explicit(&hdr->requested, memory_order_relaxed);
    size_t old_usable = usable_size_active(hdr);
    if (size <= old_usable) {
        /* Live block belongs to the calling thread; requested is atomic so
         * verifiers can read it concurrently without a class lock. */
        atomic_store_explicit(&hdr->requested, (uint64_t)size,
                              memory_order_relaxed);
        if (size >= old_requested) {
            stats_live_add((uint64_t)size - old_requested);
        } else {
            stats_live_sub(old_requested - (uint64_t)size);
        }
        return ptr;
    }

    size_t alignment = (hdr->flags & VEL_FLAG_ALIGNED)
                           ? (size_t)hdr->span_or_align
                           : 0u;
    int is_large = 0;
    void* new_ptr = aligned_alloc_internal(alignment, size, &is_large);
    if (!new_ptr) {
        STAT_INC(failures);
        return NULL;
    }
    size_t copy_bytes =
        old_requested < size ? (size_t)old_requested : size;
    if (copy_bytes != 0u) memcpy(new_ptr, ptr, copy_bytes);

    stats_live_sub(old_requested);
    release_active_block(hdr);
    if (is_large) {
        STAT_INC(large_allocations);
    } else {
        STAT_INC(small_allocations);
    }
    stats_live_add((uint64_t)size);
    return new_ptr;
}

void velocity_alloc_free(void* ptr) {
    if (!ptr) return;
    ensure_ready();
    vel_hdr* hdr = (vel_hdr*)((char*)ptr - VEL_HDR_SIZE);
    if (atomic_load_explicit(&hdr->magic, memory_order_acquire) !=
        VEL_MAGIC_ACTIVE) {
        STAT_INC(invalid_frees);
        return;
    }
    uint64_t requested =
        atomic_load_explicit(&hdr->requested, memory_order_relaxed);
    release_active_block(hdr);
    STAT_INC(free_calls);
    stats_live_sub(requested);
}

/* ---------- snapshot ---------- */

static uint64_t percent_ppm(uint64_t numerator, uint64_t denominator) {
    if (denominator == 0u) return 0u;
    double ratio = (double)numerator / (double)denominator;
    if (ratio <= 0.0) return 0u;
    if (ratio > 1.0e12) return 1000000000000ULL;
    return (uint64_t)(ratio * 1000000.0);
}

velocity_alloc_status velocity_alloc_snapshot_get(
    velocity_alloc_snapshot* out, size_t out_size) {
    if (!out || out_size < VELOCITY_ALLOC_SNAPSHOT_MIN_SIZE) {
        return VELOCITY_ALLOC_ERR_INVALID_ARGUMENT;
    }
    ensure_ready();

    uint64_t slabs = 0, slab_bytes = 0, live_blocks = 0;
    uint64_t cached_blocks = 0, cached_bytes = 0, live_small_usable = 0;
    stats_totals tot;
    uint64_t live_peak = 0u;
    memset(&tot, 0, sizeof(tot));
    lock_all_classes();
    pthread_mutex_lock(&g_registry_lock);
    for (size_t ci = 0; ci < VEL_NUM_CLASSES; ++ci) {
        for (vel_slab* s = g_all_slabs[ci]; s; s = s->all_next) {
            size_t active = 0;
            uintptr_t start = (uintptr_t)s->base + s->blocks_offset;
            for (size_t i = 0; i < s->block_count; ++i) {
                const vel_hdr* hdr =
                    (const vel_hdr*)(start + i * s->stride);
                if (atomic_load_explicit(&hdr->magic,
                                         memory_order_relaxed) ==
                    VEL_MAGIC_ACTIVE) {
                    active++;
                }
            }
            uint64_t cached = 0;
            if (s->block_count >= active + s->free_blocks) {
                cached = (uint64_t)(s->block_count - active -
                                    s->free_blocks);
            }
            slabs++;
            slab_bytes += (uint64_t)s->bytes;
            live_blocks += active;
            cached_blocks += cached;
            cached_bytes += cached * (uint64_t)s->payload_size;
            live_small_usable +=
                (uint64_t)active * (uint64_t)s->payload_size;
        }
    }
    stats_fold_locked(&tot, &live_peak);
    pthread_mutex_unlock(&g_registry_lock);
    unlock_all_classes();

    velocity_alloc_snapshot s;
    memset(&s, 0, sizeof(s));
    s.abi_version = VELOCITY_ALLOC_SNAPSHOT_ABI_VERSION;
    s.struct_size =
        (uint32_t)(out_size < sizeof(s) ? out_size : sizeof(s));
    s.allocator_abi_version = VELOCITY_ALLOC_ABI_VERSION;
    s.alloc_calls = tot.alloc_calls;
    s.calloc_calls = tot.calloc_calls;
    s.realloc_calls = tot.realloc_calls;
    s.aligned_alloc_calls = tot.aligned_alloc_calls;
    s.free_calls = tot.free_calls;
    s.failures = tot.failures;
    s.invalid_frees = tot.invalid_frees;
    s.bytes_live = tot.bytes_live > 0 ? (uint64_t)tot.bytes_live : 0u;
    s.bytes_live_peak = live_peak;
    s.small_allocations = tot.small_allocations;
    s.large_allocations = tot.large_allocations;
    s.live_small_blocks = live_blocks;
    s.cached_blocks = cached_blocks;
    s.cached_bytes = cached_bytes;
    s.slabs_current = slabs;
    s.slabs_mapped_total = load_stat(&g_stats.slabs_mapped);
    s.slabs_reclaimed_total = load_stat(&g_stats.slabs_reclaimed_total);
    s.slab_bytes_current = slab_bytes;
    s.slab_bytes_mapped_total =
        load_stat(&g_stats.slab_bytes_mapped_total);
    s.slab_bytes_reclaimed_total =
        load_stat(&g_stats.slab_bytes_reclaimed_total);
    s.large_mappings_current = load_stat(&g_stats.large_mappings_current);
    s.large_mappings_total = load_stat(&g_stats.large_mappings);
    s.large_bytes_current = load_stat(&g_stats.large_bytes_current);
    uint64_t large_usable =
        s.large_bytes_current >=
                (uint64_t)s.large_mappings_current * VEL_HDR_SIZE
            ? s.large_bytes_current -
                  (uint64_t)s.large_mappings_current * VEL_HDR_SIZE
            : 0u;
    /* One underlying raw block/mapping per public live allocation. */
    s.live_allocations = live_blocks + s.large_mappings_current;
    s.bytes_usable_live = live_small_usable + large_usable;
    s.mapped_bytes_current = load_stat(&g_stats.mapped_bytes_current);
    s.mapped_bytes_peak = load_stat(&g_stats.mapped_bytes_peak);
    s.reclaimed_bytes_total =
        load_stat(&g_stats.mapped_bytes_reclaimed_total);
    s.retained_bytes_current =
        slab_bytes > live_small_usable ? slab_bytes - live_small_usable : 0u;
    s.fragmentation_overhead_bytes =
        s.bytes_usable_live > s.bytes_live
            ? s.bytes_usable_live - s.bytes_live
            : 0u;
    s.fragmentation_ratio_ppm =
        s.bytes_live ? percent_ppm(s.bytes_usable_live, s.bytes_live)
                     : 1000000ULL;
    s.retained_ratio_ppm =
        slab_bytes ? percent_ppm(s.retained_bytes_current, slab_bytes) : 0u;

    size_t write_size = out_size < sizeof(s) ? out_size : sizeof(s);
    memcpy(out, &s, write_size);
    return VELOCITY_ALLOC_OK;
}

/* ---------- verification ---------- */

typedef struct verify_ctx {
    velocity_alloc_status first;
    uint32_t errors;
    char message[160];
} verify_ctx;

static void verify_fail(verify_ctx* v, velocity_alloc_status status,
                        const char* fmt, ...) {
    v->errors++;
    if (v->first == VELOCITY_ALLOC_OK) {
        v->first = status;
        va_list ap;
        va_start(ap, fmt);
        (void)vsnprintf(v->message, sizeof(v->message), fmt, ap);
        va_end(ap);
    }
}

static int slab_locate_block(const vel_slab* slab, const void* block,
                             size_t* index_out) {
    uintptr_t start = (uintptr_t)slab->base + slab->blocks_offset;
    uintptr_t end = (uintptr_t)slab->base + slab->bytes;
    uintptr_t addr = (uintptr_t)block;
    if (addr < start || addr >= end) return 0;
    size_t off = (size_t)(addr - start);
    if (slab->stride == 0u || (off % slab->stride) != 0u) return 0;
    size_t idx = off / slab->stride;
    if (idx >= slab->block_count) return 0;
    if (index_out) *index_out = idx;
    return 1;
}

static vel_slab* find_slab_for_block_locked(size_t ci, const void* block) {
    uintptr_t addr = (uintptr_t)block;
    for (vel_slab* s = g_all_slabs[ci]; s; s = s->all_next) {
        uintptr_t start = (uintptr_t)s->base + s->blocks_offset;
        uintptr_t end = (uintptr_t)s->base + s->bytes;
        if (addr >= start && addr < end) {
            if (slab_locate_block(s, block, NULL)) return s;
        }
    }
    return NULL;
}

velocity_alloc_status velocity_alloc_verify(
    velocity_alloc_verify_report* report, size_t report_size) {
    if (report && report_size < VELOCITY_ALLOC_VERIFY_MIN_SIZE) {
        return VELOCITY_ALLOC_ERR_INVALID_ARGUMENT;
    }
    ensure_ready();

    verify_ctx v;
    uint64_t total_slabs = 0, total_blocks = 0, total_live = 0;
    uint64_t total_free = 0, total_cached = 0, total_nodes = 0;
    uint64_t total_slab_bytes = 0;
    unsigned retries = 0;

    lock_all_classes();
    pthread_mutex_lock(&g_registry_lock);
    for (vel_tls_cache* t = g_tls_caches; t; t = t->next) {
        atomic_store_explicit(&t->stop, 1u, memory_order_release);
    }

    for (;;) {
    int unstable = 0;
    memset(&v, 0, sizeof(v));
    v.first = VELOCITY_ALLOC_OK;
    total_slabs = total_blocks = total_live = 0;
    total_free = total_cached = total_nodes = 0;
    total_slab_bytes = 0;

    for (size_t ci = 0; ci < VEL_NUM_CLASSES; ++ci) {
        for (vel_slab* s = g_all_slabs[ci]; s; s = s->all_next) {
            s->verify_cached = 0;
        }
    }

    /* Validate TLS cache ownership and mark per-slab cached entry counts.
     * A cache is read only as a seqlock snapshot; any concurrent owner
     * operation changes seq and forces the whole attempt to be discarded. */
    for (vel_tls_cache* t = g_tls_caches; t && !unstable; t = t->next) {
        uint64_t s0 =
            atomic_load_explicit(&t->seq, memory_order_acquire);
        atomic_thread_fence(memory_order_acquire);
        if ((s0 & 1u) != 0u) {
            unstable = 1;
            break;
        }
        t->verify_seq = s0;
        for (size_t ci = 0; ci < VEL_NUM_CLASSES && !unstable; ++ci) {
            uint16_t raw_count = atomic_load_explicit(
                &t->count[ci], memory_order_relaxed);
            if (raw_count > VEL_TLS_CACHE_CAP) {
                verify_fail(&v, VELOCITY_ALLOC_ERR_CACHE_OWNERSHIP,
                            "cache class %zu count %u exceeds cap", ci,
                            (unsigned)raw_count);
            }
            size_t limit = raw_count;
            if (limit > VEL_TLS_CACHE_CAP) limit = VEL_TLS_CACHE_CAP;
            for (size_t j = 0; j < limit; ++j) {
                void* block = atomic_load_explicit(
                    &t->entries[ci][j], memory_order_relaxed);
                if (!block) {
                    verify_fail(&v, VELOCITY_ALLOC_ERR_CACHE_OWNERSHIP,
                                "cache class %zu slot %zu NULL", ci, j);
                    continue;
                }
                vel_slab* slab =
                    find_slab_for_block_locked(ci, block);
                if (!slab) {
                    verify_fail(&v, VELOCITY_ALLOC_ERR_CACHE_OWNERSHIP,
                                "cache class %zu slot %zu block not in class "
                                "slab", ci, j);
                    continue;
                }
                vel_hdr* hdr = (vel_hdr*)block;
                if (atomic_load_explicit(&hdr->magic,
                                         memory_order_relaxed) !=
                        VEL_MAGIC_FREED ||
                    hdr->class_idx != ci || hdr->raw != slab ||
                    hdr->flags != 0) {
                    verify_fail(&v, VELOCITY_ALLOC_ERR_CACHE_OWNERSHIP,
                                "cache class %zu slot %zu header mismatch",
                                ci, j);
                    continue;
                }
                slab->verify_cached++;
            }
        }
        uint64_t smid =
            atomic_load_explicit(&t->seq, memory_order_acquire);
        if (smid != s0) unstable = 1;
    }

    if (!unstable) {
    /* Validate every slab and its blocks/free list. */
    for (size_t ci = 0; ci < VEL_NUM_CLASSES; ++ci) {
        size_t expected_stride = align_up(
            VEL_HDR_SIZE + k_class_sizes[ci], VEL_MIN_ALIGN);
        for (vel_slab* s = g_all_slabs[ci]; s; s = s->all_next) {
            total_slabs++;
            if (s->magic != VEL_SLAB_MAGIC) {
                verify_fail(&v, VELOCITY_ALLOC_ERR_SLAB_METADATA,
                            "class %zu slab %p bad magic", ci, (void*)s);
                continue;
            }
            if (s->class_idx != ci) {
                verify_fail(&v, VELOCITY_ALLOC_ERR_SIZE_CLASS,
                            "slab %p class_idx %u expected %zu", (void*)s,
                            (unsigned)s->class_idx, ci);
            }
            if (s->base != (void*)s || s->bytes == 0u ||
                s->blocks_offset < sizeof(vel_slab) ||
                (s->blocks_offset % VEL_MIN_ALIGN) != 0u ||
                s->blocks_offset >= s->bytes) {
                verify_fail(&v, VELOCITY_ALLOC_ERR_SLAB_METADATA,
                            "class %zu slab %p geometry invalid", ci,
                            (void*)s);
                s->verify_cached = 0;
                continue;
            }
            if (s->payload_size != k_class_sizes[ci] ||
                s->stride != expected_stride) {
                verify_fail(&v, VELOCITY_ALLOC_ERR_SIZE_CLASS,
                            "class %zu slab %p payload/stride mismatch", ci,
                            (void*)s);
            }
            /* Guard corrupted stride before dividing; verification must
             * report bad metadata rather than fault on it. */
            size_t expected_blocks =
                s->stride ? (s->bytes - s->blocks_offset) / s->stride : 0u;
            if (s->stride == 0u || expected_blocks == 0u ||
                expected_blocks != s->block_count ||
                s->block_count > VEL_MAX_SLAB_BLOCKS) {
                verify_fail(&v, VELOCITY_ALLOC_ERR_SLAB_METADATA,
                            "class %zu slab %p block_count %zu expected %zu",
                            ci, (void*)s, s->block_count, expected_blocks);
                s->verify_cached = 0;
                continue;
            }
            total_slab_bytes += (uint64_t)s->bytes;

            uint64_t bits[VEL_VERIFY_BITMAP_WORDS];
            memset(bits, 0, sizeof(bits));
            size_t nodes = 0;
            void* node = s->free_list;
            int list_broken = 0;
            while (node) {
                size_t idx = 0;
                if (nodes >= s->block_count) {
                    verify_fail(&v, VELOCITY_ALLOC_ERR_FREE_LIST,
                                "class %zu slab %p free list cycle/too long",
                                ci, (void*)s);
                    list_broken = 1;
                    break;
                }
                if (!slab_locate_block(s, node, &idx)) {
                    verify_fail(&v, VELOCITY_ALLOC_ERR_FREE_LIST,
                                "class %zu slab %p free node %p invalid", ci,
                                (void*)s, node);
                    list_broken = 1;
                    break;
                }
                uint64_t mask = 1ULL << (idx % 64u);
                if (bits[idx / 64u] & mask) {
                    verify_fail(&v, VELOCITY_ALLOC_ERR_FREE_LIST,
                                "class %zu slab %p free node %p duplicate",
                                ci, (void*)s, node);
                    list_broken = 1;
                    break;
                }
                bits[idx / 64u] |= mask;
                vel_hdr* hdr = (vel_hdr*)node;
                if (atomic_load_explicit(&hdr->magic,
                                         memory_order_relaxed) !=
                        VEL_MAGIC_FREED ||
                    hdr->class_idx != ci || hdr->raw != s) {
                    verify_fail(&v, VELOCITY_ALLOC_ERR_FREE_LIST,
                                "class %zu slab %p free node %p header bad",
                                ci, (void*)s, node);
                }
                nodes++;
                node = *(void**)((char*)node + VEL_HDR_SIZE);
            }
            total_nodes += nodes;
            if (!list_broken) {
                if (nodes != s->free_blocks) {
                    verify_fail(&v, VELOCITY_ALLOC_ERR_ACCOUNTING,
                                "class %zu slab %p free_blocks %zu list %zu",
                                ci, (void*)s, s->free_blocks, nodes);
                }
                if (nodes + s->outstanding != s->block_count) {
                    verify_fail(&v, VELOCITY_ALLOC_ERR_ACCOUNTING,
                                "class %zu slab %p free list/outstanding "
                                "mismatch", ci, (void*)s);
                }
            }

            size_t active = 0, freed_not_free = 0;
            uintptr_t start =
                (uintptr_t)s->base + s->blocks_offset;
            for (size_t i = 0; i < s->block_count; ++i) {
                vel_hdr* hdr = (vel_hdr*)(start + i * s->stride);
                uint32_t hmagic = atomic_load_explicit(
                    &hdr->magic, memory_order_relaxed);
                uint64_t hreq = atomic_load_explicit(
                    &hdr->requested, memory_order_relaxed);
                if (hmagic == VEL_MAGIC_ACTIVE) {
                    if (hdr->class_idx != ci || hdr->raw != s ||
                        hdr->flags != 0 || hreq > s->payload_size) {
                        verify_fail(&v, VELOCITY_ALLOC_ERR_SLAB_METADATA,
                                    "class %zu slab %p active block %zu bad",
                                    ci, (void*)s, i);
                    }
                    active++;
                } else if (hmagic == VEL_MAGIC_FREED) {
                    if (hdr->class_idx != ci || hdr->raw != s) {
                        verify_fail(&v, VELOCITY_ALLOC_ERR_SLAB_METADATA,
                                    "class %zu slab %p freed block %zu bad",
                                    ci, (void*)s, i);
                    }
                    if (!(bits[i / 64u] & (1ULL << (i % 64u)))) {
                        freed_not_free++;
                    }
                } else {
                    verify_fail(&v, VELOCITY_ALLOC_ERR_SLAB_METADATA,
                                "class %zu slab %p block %zu magic bad", ci,
                                (void*)s, i);
                }
            }
            if (s->outstanding != active + freed_not_free) {
                verify_fail(&v, VELOCITY_ALLOC_ERR_ACCOUNTING,
                            "class %zu slab %p outstanding %zu computed %zu",
                            ci, (void*)s, s->outstanding,
                            active + freed_not_free);
            }
            if (freed_not_free != (size_t)s->verify_cached) {
                verify_fail(&v, VELOCITY_ALLOC_ERR_CACHE_OWNERSHIP,
                            "class %zu slab %p cached blocks %zu cache scan "
                            "%u",
                            ci, (void*)s, freed_not_free,
                            (unsigned)s->verify_cached);
            }
            if (active + nodes + freed_not_free != s->block_count) {
                verify_fail(&v, VELOCITY_ALLOC_ERR_ACCOUNTING,
                            "class %zu slab %p block total mismatch", ci,
                            (void*)s);
            }
            total_blocks += s->block_count;
            total_live += active;
            total_cached += freed_not_free;
            total_free += nodes;
            s->verify_cached = 0;
        }
    }

    uint64_t stat_slabs =
        atomic_load_explicit(&g_stats.slabs_current, memory_order_relaxed);
    uint64_t stat_slab_bytes =
        atomic_load_explicit(&g_stats.slab_bytes_current,
                             memory_order_relaxed);
    if (stat_slabs != total_slabs) {
        verify_fail(&v, VELOCITY_ALLOC_ERR_ACCOUNTING,
                    "slabs_current stat %llu walked %llu",
                    (unsigned long long)stat_slabs,
                    (unsigned long long)total_slabs);
    }
    if (stat_slab_bytes != total_slab_bytes) {
        verify_fail(&v, VELOCITY_ALLOC_ERR_ACCOUNTING,
                    "slab_bytes_current stat %llu walked %llu",
                    (unsigned long long)stat_slab_bytes,
                    (unsigned long long)total_slab_bytes);
    }
    } /* !unstable slab scan */

    if (!unstable) {
        atomic_thread_fence(memory_order_acquire);
        for (vel_tls_cache* t = g_tls_caches; t; t = t->next) {
            uint64_t s1 =
                atomic_load_explicit(&t->seq, memory_order_acquire);
            if ((s1 & 1u) != 0u || s1 != t->verify_seq) {
                unstable = 1;
                break;
            }
        }
    }
    if (!unstable) break;
    if (++retries > 64u) {
        sched_yield();
        retries = 0;
    } else {
#if defined(__x86_64__) || defined(__i386__)
        __builtin_ia32_pause();
#endif
    }
    } /* retry loop */

    for (vel_tls_cache* t = g_tls_caches; t; t = t->next) {
        atomic_store_explicit(&t->stop, 0u, memory_order_release);
    }
    pthread_mutex_unlock(&g_registry_lock);
    unlock_all_classes();

    if (report) {
        velocity_alloc_verify_report r;
        memset(&r, 0, sizeof(r));
        r.abi_version = VELOCITY_ALLOC_VERIFY_ABI_VERSION;
        r.struct_size = (uint32_t)sizeof(r);
        r.ok = (v.errors == 0u) ? 1u : 0u;
        r.error_count = v.errors;
        r.first_status = (uint32_t)v.first;
        r.slabs_checked = total_slabs;
        r.blocks_checked = total_blocks;
        r.live_blocks_checked = total_live;
        r.free_blocks_checked = total_free;
        r.cached_blocks_checked = total_cached;
        r.free_list_nodes_checked = total_nodes;
        if (v.errors != 0u) {
            (void)snprintf(r.message, sizeof(r.message), "%s", v.message);
        }
        size_t write_size =
            report_size < sizeof(r) ? report_size : sizeof(r);
        memcpy(report, &r, write_size);
    }
    return v.first;
}

/* ---------- legacy stats API ---------- */

void velocity_alloc_get_stats(velocity_alloc_stats* out) {
    if (!out) return;
    ensure_ready();
    stats_totals tot;
    uint64_t live_peak = 0u;
    pthread_mutex_lock(&g_registry_lock);
    stats_fold_locked(&tot, &live_peak);
    pthread_mutex_unlock(&g_registry_lock);

    memset(out, 0, sizeof(*out));
    out->alloc_calls = tot.alloc_calls;
    out->calloc_calls = tot.calloc_calls;
    out->realloc_calls = tot.realloc_calls;
    out->aligned_alloc_calls = tot.aligned_alloc_calls;
    out->free_calls = tot.free_calls;
    out->failures = tot.failures;
    out->invalid_frees = tot.invalid_frees;
    out->bytes_live = tot.bytes_live > 0 ? (uint64_t)tot.bytes_live : 0u;
    out->bytes_live_peak = live_peak;
    out->small_allocations = tot.small_allocations;
    out->large_allocations = tot.large_allocations;
    out->slabs_mapped = load_stat(&g_stats.slabs_mapped);
    out->large_mappings = load_stat(&g_stats.large_mappings);
    out->mapped_bytes_current = load_stat(&g_stats.mapped_bytes_current);
    out->mapped_bytes_peak = load_stat(&g_stats.mapped_bytes_peak);
}

void velocity_alloc_reset_stats(void) {
    ensure_ready();
    pthread_mutex_lock(&g_registry_lock);
    for (vel_tls_cache* t = g_tls_caches; t; t = t->next) {
        atomic_store_explicit(&t->stats.alloc_calls, 0u,
                              memory_order_relaxed);
        atomic_store_explicit(&t->stats.calloc_calls, 0u,
                              memory_order_relaxed);
        atomic_store_explicit(&t->stats.realloc_calls, 0u,
                              memory_order_relaxed);
        atomic_store_explicit(&t->stats.aligned_alloc_calls, 0u,
                              memory_order_relaxed);
        atomic_store_explicit(&t->stats.free_calls, 0u,
                              memory_order_relaxed);
        atomic_store_explicit(&t->stats.failures, 0u,
                              memory_order_relaxed);
        atomic_store_explicit(&t->stats.invalid_frees, 0u,
                              memory_order_relaxed);
        atomic_store_explicit(&t->stats.small_allocations, 0u,
                              memory_order_relaxed);
        atomic_store_explicit(&t->stats.large_allocations, 0u,
                              memory_order_relaxed);
        atomic_store_explicit(&t->stats.bytes_live_peak, 0,
                              memory_order_relaxed);
    }
    atomic_store_explicit(&g_stats.alloc_calls, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_stats.calloc_calls, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_stats.realloc_calls, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.aligned_alloc_calls, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_stats.free_calls, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_stats.failures, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_stats.invalid_frees, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.small_allocations, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.large_allocations, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_stats.slabs_mapped, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.large_mappings, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.slabs_reclaimed_total, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.slab_bytes_mapped_total, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.slab_bytes_reclaimed_total, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.mapped_bytes_reclaimed_total, 0u, memory_order_relaxed);
    /* Current gauges stay accurate; peaks restart from current values. */
    int64_t live = atomic_load_explicit(
        &g_bytes_live_base, memory_order_relaxed);
    for (vel_tls_cache* t = g_tls_caches; t; t = t->next) {
        live += atomic_load_explicit(
            &t->stats.bytes_live, memory_order_relaxed);
    }
    uint64_t live_u = live > 0 ? (uint64_t)live : 0u;
    uint64_t mapped = load_stat(&g_stats.mapped_bytes_current);
    atomic_store_explicit(
        &g_stats.bytes_live_peak, live_u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.mapped_bytes_peak, mapped, memory_order_relaxed);
    pthread_mutex_unlock(&g_registry_lock);
}
