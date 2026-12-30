/*
 * Standalone benchmark for the Velocity Memory allocator (opt-in, no interposer).
 *
 * CLI:
 *   --allocator NAME[,NAME...]  velocity | glibc | jemalloc | tcmalloc |
 *                               tcmalloc-minimal | mimalloc (comma-separated
 *                               names are run sequentially in this process)
 *   --operations N              measured latency/throughput workload ops
 *                               (default 200000, clamped 100..5000000)
 *   --frag-blocks N             blocks in fragmentation/RSS phase
 *                               (default 4096)
 *   --warmup N                  untimed warm-up operations (default max(1000,
 *                               operations/10); 0 disables)
 *   --runs N                    repeated measured runs (default 3, 1..20)
 *   --threads LIST              comma-separated thread counts for the
 *                               multithread scaling and contention phases
 *                               (default 1,2,4,8; each 1..32, max 8 entries)
 *   --probe                     tiny load/use probe used by isolated parent
 *                               orchestration; prints JSON when --json
 *   --steady-ms N               enable sustained steady-state workloads for
 *                               N ms per workload/thread count (default 0
 *                               disables; clamped 10..60000 when > 0)
 *   --steady-warmup-ms N        steady-state warm-up before each measured
 *                               steady workload (default max(10, steady_ms/5)
 *                               capped at steady_ms)
 *   --steady-threads LIST       comma-separated thread counts for steady
 *                               workloads (default: same as --threads)
 *   --steady-workloads LIST     comma-separated steady workload names or
 *                               "all" (default all)
 *   --control-ms N              harness-only control workloads for N ms per
 *                               control/thread count (default: steady_ms when
 *                               steady is enabled, else 0; clamped 5..60000)
 *   --json                      machine-readable (schema_version 6) output
 *
 * Workloads are deterministic (fixed seeds and schedule) so runs and
 * allocators see the same sizes/sequence. Latency samples include the
 * clock_gettime(CLOCK_MONOTONIC) call overhead, which is measured separately.
 * Throughput uses a single pair of clock reads around the workload (no
 * per-call timer), but still includes deterministic harness dispatch overhead.
 * This is a non-isolated host microbenchmark, not a claim of application or
 * game frame-time gains. Fragmentation/RSS runs first in each run; velocity-
 * specific snapshot reclamation metrics are captured before, at peak, and
 * after freeing with a thread-cache flush. The scaling phase reports both
 * scaling_vs_1_thread and per-thread scaling_efficiency; the contention phase
 * runs deterministic contention workloads at each requested thread count:
 * hot_small_class (single hot 64 B class), cross_thread_free (legacy 64-slot
 * SPSC ring, one block per handoff), hot_small_classes (rotating 16..128 B
 * classes), batched_handoff (batched random-size SPSC ring handoff),
 * remote_free_exchange (bulk alloc/remote-free rounds across threads) and
 * thread_churn (repeated create/join waves exiting with populated caches).
 * Schema 6 is an additive extension of schema 5: every schema-5 field and
 * workload (including deterministic seeds) is unchanged, and schema 6 adds an
 * optional `steady_state` object with time-bounded sustained workloads and a
 * harness-only control workload suite. Steady workloads cover same-thread
 * mixed alloc/free/realloc, multi-class small/medium/larger sizes, sustained
 * high-live-set pressure, class cache fill/overflow/drain bursts, balanced
 * MPMC handoff, bulk remote-free exchange, producer/consumer imbalance in
 * both directions and sustained thread churn. All coordination structures are
 * preallocated; barriers are per batch/round, never per operation. Harness
 * control workloads run the same coordination/RNG/queue/barrier/thread
 * lifecycle without allocator calls and are reported separately as overhead
 * estimates, never subtracted automatically from allocator timings. With
 * `--steady-ms 0` (default) the steady suite is skipped so existing smoke
 * invocations preserve their runtime while emitting the new disabled object.
 * Prefer separate processes per
 * allocator for isolated comparison (comma-separated mode shares one process
 * and therefore prior retained heap state). VmHWM peak_rss_kb fields are
 * process-lifetime high-water marks; rss_at_peak/after_free are per-run RSS.
 *
 * jemalloc is often built with initial-exec TLS and cannot be dlopen'd at
 * runtime. If installed, run it explicitly as a preloaded allocator:
 *   LD_PRELOAD=libjemalloc.so.2 VELOCITY_BENCH_PRELOAD_ALLOCATOR=jemalloc \
 *     ./velocity-allocator-bench --allocator jemalloc ...
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "velocity/alloc.h"

#include <dlfcn.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <errno.h>
#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

#define BENCH_MAX_RUNS 20
#define BENCH_MAX_ALLOCATORS 8
#define BENCH_WORKLOAD_VERSION 1u
#define BENCH_SCHEMA_VERSION 6u
#define BENCH_MAX_LIVE 512
#define BENCH_SIZE_MIN 16u
#define BENCH_SIZE_SPAN 4081u /* sizes 16..4096 inclusive */
#define BENCH_WORKLOAD_SEED 0x9e3779b97f4a7c15ULL
#define BENCH_WARMUP_SEED 0x243f6a8885a308d3ULL
#define BENCH_FRAG_SEED 0x0123456789abcdefULL
#define BENCH_TIMER_SAMPLES 1000
#define BENCH_MAX_THREAD_MODES 8
#define BENCH_MAX_THREADS 32
#define BENCH_CONTENTION_RING_CAP 64u
#define BENCH_CONTENTION_WORKLOADS 6u
#define BENCH_HANDOFF_BATCH 32u
#define BENCH_EXCHANGE_BATCH 256u
#define BENCH_CHURN_MAX_CHUNK 8192L
#define BENCH_CHURN_MIN_WAVES 8u
#define BENCH_STEADY_WORKLOADS 9u
#define BENCH_HARNESS_CONTROLS 4u
#define BENCH_STEADY_MAX_LIVE 1024
#define BENCH_STEADY_SAME_BURST 64
#define BENCH_STEADY_MPMC_CAP 256u
#define BENCH_STEADY_MPMC_BATCH 16u
#define BENCH_STEADY_MPMC_BURST 4 /* batches per producer/consumer burst */
#define BENCH_STEADY_EXCHANGE_BATCH 512u
#define BENCH_STEADY_CACHE_BURST 64u
#define BENCH_STEADY_CHURN_CHUNK 512L

static const char* const k_steady_workload_names[BENCH_STEADY_WORKLOADS] = {
    "same_thread_mixed",
    "multi_class_mix",
    "sustained_pressure",
    "class_cache_cycle",
    "mpmc_handoff_balanced",
    "remote_free_exchange_sustained",
    "pc_imbalance_producers",
    "pc_imbalance_consumers",
    "thread_churn_sustained",
};

static const char* const k_harness_control_names[BENCH_HARNESS_CONTROLS] = {
    "same_thread_metadata_only",
    "mpmc_queue_only",
    "exchange_barrier_only",
    "thread_churn_create_join",
};

typedef struct alloc_ops {
    const char* name;
    void* (*malloc_fn)(size_t);
    void (*free_fn)(void*);
    void* (*realloc_fn)(void*, size_t);
    size_t (*usable_fn)(const void*);
} alloc_ops;

typedef struct loaded_alloc {
    char name[32];
    char library[160];
    alloc_ops ops;
    void* handle;
} loaded_alloc;

#if defined(__GLIBC__)
static size_t glibc_usable(const void* ptr) {
    return ptr ? malloc_usable_size((void*)ptr) : 0u;
}
#endif

/* dlsym handles are copied into function pointers without ISO C casts. */
static int load_malloc_sym(void* handle, const char* name,
                           void* (**out)(size_t)) {
    void* sym = dlsym(handle, name);
    if (!sym || sizeof(sym) != sizeof(*out)) return 0;
    memcpy(out, &sym, sizeof(*out));
    return 1;
}

static int load_free_sym(void* handle, const char* name,
                         void (**out)(void*)) {
    void* sym = dlsym(handle, name);
    if (!sym || sizeof(sym) != sizeof(*out)) return 0;
    memcpy(out, &sym, sizeof(*out));
    return 1;
}

static int load_realloc_sym(void* handle, const char* name,
                            void* (**out)(void*, size_t)) {
    void* sym = dlsym(handle, name);
    if (!sym || sizeof(sym) != sizeof(*out)) return 0;
    memcpy(out, &sym, sizeof(*out));
    return 1;
}

static int load_usable_sym(void* handle, const char* name,
                           size_t (**out)(const void*)) {
    void* sym = dlsym(handle, name);
    if (!sym || sizeof(sym) != sizeof(*out)) return 0;
    memcpy(out, &sym, sizeof(*out));
    return 1;
}

static int load_dynamic_allocator(const char* name, loaded_alloc* out) {
    const char* candidates[6];
    size_t candidate_count = 0;
    if (strcmp(name, "jemalloc") == 0) {
        candidates[candidate_count++] = "libjemalloc.so.2";
        candidates[candidate_count++] = "libjemalloc.so.1";
        candidates[candidate_count++] = "libjemalloc.so";
    } else if (strcmp(name, "tcmalloc") == 0) {
        candidates[candidate_count++] = "libtcmalloc.so.4";
        candidates[candidate_count++] = "libtcmalloc_minimal.so.4";
        candidates[candidate_count++] = "libtcmalloc.so";
    } else if (strcmp(name, "tcmalloc-minimal") == 0) {
        candidates[candidate_count++] = "libtcmalloc_minimal.so.4";
        candidates[candidate_count++] = "libtcmalloc_minimal.so";
    } else if (strcmp(name, "mimalloc") == 0) {
        candidates[candidate_count++] = "libmimalloc.so.2";
        candidates[candidate_count++] = "libmimalloc.so.1";
        candidates[candidate_count++] = "libmimalloc.so";
    } else {
        return 0;
    }

    void* handle = NULL;
    const char* chosen = NULL;
    for (size_t i = 0; i < candidate_count; ++i) {
        handle = dlopen(candidates[i], RTLD_NOW | RTLD_LOCAL);
        if (handle) {
            chosen = candidates[i];
            break;
        }
    }
    if (!handle) {
        const char* err = dlerror();
        fprintf(stderr,
                "allocator '%s' is not loadable (tried %zu library names)%s%s\n",
                name, candidate_count, err ? ": " : "", err ? err : "");
        if (strcmp(name, "jemalloc") == 0) {
            fprintf(stderr,
                    "hint: if libjemalloc is installed but cannot be dlopen'd "
                    "(initial-exec TLS), run explicitly with "
                    "LD_PRELOAD=libjemalloc.so.2 "
                    "VELOCITY_BENCH_PRELOAD_ALLOCATOR=jemalloc "
                    "%s --allocator jemalloc ...\n",
                    "velocity-allocator-bench");
        }
        return 0;
    }

    loaded_alloc a;
    memset(&a, 0, sizeof(a));
    a.handle = handle;
    (void)snprintf(a.name, sizeof(a.name), "%s", name);
    (void)snprintf(a.library, sizeof(a.library), "%s", chosen);
    int ok = load_malloc_sym(handle, "malloc", &a.ops.malloc_fn) &&
             load_free_sym(handle, "free", &a.ops.free_fn) &&
             load_realloc_sym(handle, "realloc", &a.ops.realloc_fn) &&
             load_usable_sym(handle, "malloc_usable_size", &a.ops.usable_fn);
    if (!ok) {
        fprintf(stderr,
                "allocator '%s' (%s) lacks malloc/free/realloc/"
                "malloc_usable_size symbols\n",
                name, chosen);
        dlclose(handle);
        return 0;
    }
    a.ops.name = a.name;
    *out = a;
    out->ops.name = out->name;
    return 1;
}

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static uint64_t timer_resolution_ns(void) {
    struct timespec ts;
    if (clock_getres(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static uint64_t next_rand(uint64_t* state) {
    uint64_t x = *state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    *state = x;
    return x;
}

static void* bench_calloc_aligned(size_t count, size_t size) {
    if (count != 0u && size > SIZE_MAX / count) return NULL;
    size_t total = count * size;
    if (total == 0u) total = 64u;
    size_t rounded = (total + 63u) & ~(size_t)63u;
    void* p = NULL;
    if (posix_memalign(&p, 64u, rounded) != 0) return NULL;
    memset(p, 0, rounded);
    return p;
}

static uint64_t status_kb(const char* key) {
    FILE* f = fopen("/proc/self/status", "r");
    if (!f) return 0;
    char line[256];
    uint64_t value = 0;
    size_t key_len = strlen(key);
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, key, key_len) == 0) {
            (void)sscanf(line + key_len, "%" SCNu64, &value);
            break;
        }
    }
    fclose(f);
    return value;
}

static uint64_t peak_rss_kb(void) {
    return status_kb("VmHWM:");
}

static uint64_t current_rss_kb(void) {
    return status_kb("VmRSS:");
}

static int cmp_u64(const void* a, const void* b) {
    uint64_t x = *(const uint64_t*)a;
    uint64_t y = *(const uint64_t*)b;
    return (x > y) - (x < y);
}

static int cmp_double(const void* a, const void* b) {
    double x = *(const double*)a;
    double y = *(const double*)b;
    return (x > y) - (x < y);
}

static uint64_t percentile(const uint64_t* sorted, size_t n, double p) {
    if (n == 0u) return 0;
    size_t idx = (size_t)((p / 100.0) * (double)(n - 1u) + 0.5);
    if (idx >= n) idx = n - 1u;
    return sorted[idx];
}

static double median_u64(const uint64_t* values, size_t n) {
    if (n == 0u) return 0.0;
    uint64_t* copy = (uint64_t*)malloc(n * sizeof(uint64_t));
    if (!copy) return 0.0;
    memcpy(copy, values, n * sizeof(uint64_t));
    qsort(copy, n, sizeof(uint64_t), cmp_u64);
    double result = (n & 1u) ? (double)copy[n / 2u]
                             : ((double)copy[n / 2u - 1u] +
                                (double)copy[n / 2u]) /
                                   2.0;
    free(copy);
    return result;
}

static double median_double(const double* values, size_t n) {
    if (n == 0u) return 0.0;
    double* copy = (double*)malloc(n * sizeof(double));
    if (!copy) return 0.0;
    memcpy(copy, values, n * sizeof(double));
    qsort(copy, n, sizeof(double), cmp_double);
    double result = (n & 1u) ? copy[n / 2u]
                             : (copy[n / 2u - 1u] + copy[n / 2u]) / 2.0;
    free(copy);
    return result;
}

typedef struct latency {
    uint64_t* samples;
    size_t count;
    size_t capacity;
} latency;

static int latency_add(latency* l, uint64_t ns) {
    if (l->count >= l->capacity) {
        size_t cap = l->capacity ? l->capacity * 2u : 1024u;
        uint64_t* grown = (uint64_t*)realloc(l->samples,
                                             cap * sizeof(uint64_t));
        if (!grown) return 0;
        l->samples = grown;
        l->capacity = cap;
    }
    l->samples[l->count++] = ns;
    return 1;
}

static void latency_sort(latency* l) {
    if (l->count > 1u) qsort(l->samples, l->count, sizeof(uint64_t), cmp_u64);
}

static void latency_free(latency* l) {
    free(l->samples);
    l->samples = NULL;
    l->count = l->capacity = 0u;
}

typedef struct latency_summary {
    size_t count;
    uint64_t p50;
    uint64_t p95;
    uint64_t p99;
    uint64_t min_ns;
    uint64_t max_ns;
    double mean_ns;
} latency_summary;

static latency_summary summarize_latency(latency* l) {
    latency_summary s;
    memset(&s, 0, sizeof(s));
    latency_sort(l);
    s.count = l->count;
    if (l->count == 0u) return s;
    s.p50 = percentile(l->samples, l->count, 50.0);
    s.p95 = percentile(l->samples, l->count, 95.0);
    s.p99 = percentile(l->samples, l->count, 99.0);
    s.min_ns = l->samples[0];
    s.max_ns = l->samples[l->count - 1u];
    long double sum = 0.0L;
    for (size_t i = 0; i < l->count; ++i) sum += (long double)l->samples[i];
    s.mean_ns = (double)(sum / (long double)l->count);
    return s;
}

struct block {
    void* ptr;
    size_t size;
};

/* Deterministic workload shared by warm-up, latency and throughput. When
 * measure == 0 no per-call timers/samples are used. calls_out counts every
 * allocator call in the workload including final teardown frees. */
static int run_workload(const alloc_ops* ops, long operations, uint64_t seed,
                        int measure, latency* alloc_l, latency* free_l,
                        latency* realloc_l, uint64_t* calls_out) {
    struct block blocks[BENCH_MAX_LIVE];
    size_t live = 0u;
    uint64_t state = seed;
    uint64_t calls = 0u;

    for (long i = 0; i < operations; ++i) {
        uint64_t r = next_rand(&state);
        int do_realloc = (live > 0u) && ((r & 7u) == 0u);
        int do_free = (live >= BENCH_MAX_LIVE) ||
                      (live > 0u && ((r & 3u) == 0u));
        if (do_realloc) {
            size_t idx = (size_t)((r >> 16) % live);
            size_t new_size = blocks[idx].size + 64u;
            uint64_t t0 = 0u, t1 = 0u;
            if (measure) t0 = now_ns();
            void* q = ops->realloc_fn(blocks[idx].ptr, new_size);
            if (measure) t1 = now_ns();
            if (!q) return 0;
            blocks[idx].ptr = q;
            blocks[idx].size = new_size;
            ((unsigned char*)q)[0] = 1u;
            ++calls;
            if (measure && !latency_add(realloc_l, t1 - t0)) return 0;
        } else if (do_free) {
            size_t idx = (size_t)((r >> 24) % live);
            void* p = blocks[idx].ptr;
            uint64_t t0 = 0u, t1 = 0u;
            if (measure) t0 = now_ns();
            ops->free_fn(p);
            if (measure) t1 = now_ns();
            blocks[idx] = blocks[--live];
            ++calls;
            if (measure && !latency_add(free_l, t1 - t0)) return 0;
        } else {
            size_t size = BENCH_SIZE_MIN + (size_t)(r % BENCH_SIZE_SPAN);
            uint64_t t0 = 0u, t1 = 0u;
            if (measure) t0 = now_ns();
            void* p = ops->malloc_fn(size);
            if (measure) t1 = now_ns();
            if (!p) return 0;
            ((unsigned char*)p)[0] = (unsigned char)r;
            blocks[live].ptr = p;
            blocks[live].size = size;
            ++live;
            ++calls;
            if (measure && !latency_add(alloc_l, t1 - t0)) return 0;
        }
    }
    while (live > 0u) {
        --live;
        ops->free_fn(blocks[live].ptr);
        ++calls;
    }
    if (calls_out) *calls_out = calls;
    return 1;
}

typedef struct frag_summary {
    long frag_blocks;
    uint64_t requested_bytes;
    uint64_t usable_bytes;
    double usable_overhead_ratio;
    uint64_t rss_before_kb;
    uint64_t rss_at_peak_kb;
    uint64_t rss_after_free_kb;
    uint64_t peak_rss_kb; /* VmHWM sampled while fragmentation blocks live */
    uint64_t peak_rss_final_kb;
    int has_velocity;
    uint64_t slabs_before;
    uint64_t slabs_at_peak;
    uint64_t slabs_after_free;
    uint64_t slab_bytes_before;
    uint64_t slab_bytes_at_peak;
    uint64_t slab_bytes_after_free;
    uint64_t slab_bytes_allocated;
    uint64_t slabs_reclaimed_phase;
    uint64_t slab_bytes_reclaimed_phase;
    uint64_t cached_blocks_before;
    uint64_t cached_blocks_at_peak;
    uint64_t cached_blocks_after_free;
    uint64_t mapped_bytes_before;
    uint64_t mapped_bytes_at_peak;
    uint64_t mapped_bytes_after_free;
    uint64_t retained_bytes_after_free;
    double slab_reclamation_ratio;
    double slab_retention_ratio;
} frag_summary;

static int velocity_snapshot(velocity_alloc_snapshot* out) {
    memset(out, 0, sizeof(*out));
    return velocity_alloc_snapshot_get(out, sizeof(*out)) ==
           VELOCITY_ALLOC_OK;
}

static int run_fragmentation(const alloc_ops* ops, int velocity_mode,
                             long frag_blocks, frag_summary* out) {
    memset(out, 0, sizeof(*out));
    out->frag_blocks = frag_blocks;
    out->has_velocity = velocity_mode;
    if (frag_blocks < 4) frag_blocks = 4;
    struct block* blocks =
        (struct block*)calloc((size_t)frag_blocks, sizeof(struct block));
    if (!blocks) return 0;
    uint64_t state = BENCH_FRAG_SEED;
    long live = 0;
    uint64_t requested = 0u;
    uint64_t usable = 0u;

    velocity_alloc_snapshot before;
    memset(&before, 0, sizeof(before));
    if (velocity_mode && !velocity_snapshot(&before)) {
        free(blocks);
        return 0;
    }
    out->rss_before_kb = current_rss_kb();
    if (velocity_mode) {
        out->slabs_before = before.slabs_current;
        out->slab_bytes_before = before.slab_bytes_current;
        out->cached_blocks_before = before.cached_blocks;
        out->mapped_bytes_before = before.mapped_bytes_current;
    }

    for (long i = 0; i < frag_blocks; ++i) {
        uint64_t r = next_rand(&state);
        size_t size = BENCH_SIZE_MIN + (size_t)(r % BENCH_SIZE_SPAN);
        void* p = ops->malloc_fn(size);
        if (!p) {
            for (long j = 0; j < live; ++j) ops->free_fn(blocks[j].ptr);
            free(blocks);
            return 0;
        }
        ((unsigned char*)p)[0] = (unsigned char)r;
        blocks[live].ptr = p;
        blocks[live].size = size;
        requested += size;
        usable += ops->usable_fn(p);
        ++live;
    }
    /* Free every other block to create holes, then allocate small fillers. */
    for (long i = 0; i < live; ++i) {
        if ((i & 1) == 0) {
            requested -= blocks[i].size;
            usable -= ops->usable_fn(blocks[i].ptr);
            ops->free_fn(blocks[i].ptr);
            blocks[i].ptr = NULL;
        }
    }
    long fillers = frag_blocks / 4;
    struct block* extra =
        (struct block*)calloc((size_t)fillers, sizeof(struct block));
    if (!extra) {
        for (long i = 0; i < live; ++i) {
            if (blocks[i].ptr) ops->free_fn(blocks[i].ptr);
        }
        free(blocks);
        return 0;
    }
    for (long i = 0; i < fillers; ++i) {
        uint64_t r = next_rand(&state);
        size_t size = BENCH_SIZE_MIN + (size_t)(r % 241u);
        void* p = ops->malloc_fn(size);
        if (!p) {
            for (long j = 0; j < i; ++j) ops->free_fn(extra[j].ptr);
            free(extra);
            for (long j = 0; j < live; ++j) {
                if (blocks[j].ptr) ops->free_fn(blocks[j].ptr);
            }
            free(blocks);
            return 0;
        }
        extra[i].ptr = p;
        extra[i].size = size;
        requested += size;
        usable += ops->usable_fn(p);
    }
    out->requested_bytes = requested;
    out->usable_bytes = usable;
    out->usable_overhead_ratio =
        requested ? (double)usable / (double)requested : 0.0;
    out->rss_at_peak_kb = current_rss_kb();
    out->peak_rss_kb = peak_rss_kb();

    velocity_alloc_snapshot peak;
    memset(&peak, 0, sizeof(peak));
    if (velocity_mode && !velocity_snapshot(&peak)) {
        for (long i = 0; i < fillers; ++i) ops->free_fn(extra[i].ptr);
        for (long i = 0; i < live; ++i) {
            if (blocks[i].ptr) ops->free_fn(blocks[i].ptr);
        }
        free(extra);
        free(blocks);
        return 0;
    }
    if (velocity_mode) {
        out->slabs_at_peak = peak.slabs_current;
        out->slab_bytes_at_peak = peak.slab_bytes_current;
        out->cached_blocks_at_peak = peak.cached_blocks;
        out->mapped_bytes_at_peak = peak.mapped_bytes_current;
    }

    for (long i = 0; i < fillers; ++i) ops->free_fn(extra[i].ptr);
    for (long i = 0; i < live; ++i) {
        if (blocks[i].ptr) ops->free_fn(blocks[i].ptr);
    }
    free(extra);
    free(blocks);

    if (velocity_mode) {
        (void)velocity_alloc_flush_thread_cache();
    }
    out->rss_after_free_kb = current_rss_kb();
    velocity_alloc_snapshot after;
    memset(&after, 0, sizeof(after));
    if (velocity_mode && !velocity_snapshot(&after)) return 0;
    if (velocity_mode) {
        out->slabs_after_free = after.slabs_current;
        out->slab_bytes_after_free = after.slab_bytes_current;
        out->cached_blocks_after_free = after.cached_blocks;
        out->mapped_bytes_after_free = after.mapped_bytes_current;
        out->retained_bytes_after_free = after.retained_bytes_current;
        out->slab_bytes_allocated =
            peak.slab_bytes_mapped_total > before.slab_bytes_mapped_total
                ? peak.slab_bytes_mapped_total - before.slab_bytes_mapped_total
                : 0u;
        out->slabs_reclaimed_phase =
            after.slabs_reclaimed_total > before.slabs_reclaimed_total
                ? after.slabs_reclaimed_total - before.slabs_reclaimed_total
                : 0u;
        out->slab_bytes_reclaimed_phase =
            after.slab_bytes_reclaimed_total >
                    before.slab_bytes_reclaimed_total
                ? after.slab_bytes_reclaimed_total -
                      before.slab_bytes_reclaimed_total
                : 0u;
        out->slab_reclamation_ratio =
            out->slab_bytes_allocated
                ? (double)out->slab_bytes_reclaimed_phase /
                      (double)out->slab_bytes_allocated
                : 0.0;
        out->slab_retention_ratio =
            peak.slab_bytes_current
                ? (double)after.slab_bytes_current /
                      (double)peak.slab_bytes_current
                : 0.0;
    }
    return 1;
}

typedef struct throughput_summary {
    long logical_ops;
    uint64_t allocator_calls;
    uint64_t elapsed_ns;
    double logical_ops_per_sec;
    double allocator_calls_per_sec;
    double ns_per_allocator_call;
} throughput_summary;

typedef struct scaling_summary {
    int threads;
    long operations_per_thread;
    uint64_t total_allocator_calls;
    uint64_t elapsed_ns;
    double logical_ops_per_sec;
    double allocator_calls_per_sec;
    double scaling_vs_1_thread;
    double scaling_efficiency;
} scaling_summary;

typedef struct contention_summary {
    int threads;
    char workload[32];
    long operations_per_thread;
    uint64_t total_allocator_calls;
    uint64_t elapsed_ns;
    double logical_ops_per_sec;
    double allocator_calls_per_sec;
    double scaling_vs_1_thread;
    double scaling_efficiency;
} contention_summary;

typedef struct run_result {
    latency_summary timer_l;
    latency_summary malloc_l;
    latency_summary free_l;
    latency_summary realloc_l;
    throughput_summary throughput;
    frag_summary frag;
    int verify_ok;
    int has_velocity;
    velocity_alloc_snapshot velocity_end;
} run_result;

typedef struct steady_summary {
    int threads;
    int mode;
    char workload[40];
    int producers;
    int consumers;
    int serialized_single_thread;
    int warmup_ms;
    int duration_ms;
    uint64_t total_allocator_calls;
    uint64_t logical_ops;
    uint64_t elapsed_ns;
    double allocator_calls_per_sec;
    double logical_ops_per_sec;
    double ns_per_allocator_call;
    double scaling_vs_1_thread;
    double scaling_efficiency;
} steady_summary;

typedef struct harness_control_summary {
    char name[48];
    int threads;
    int duration_ms;
    uint64_t coordination_ops;
    uint64_t elapsed_ns;
    double coordination_ops_per_sec;
    double ns_per_coordination_op;
} harness_control_summary;

typedef struct steady_config {
    int enabled;
    int duration_ms;
    int warmup_ms;
    int control_ms;
    unsigned workload_mask;
    int thread_counts[BENCH_MAX_THREAD_MODES];
    int thread_count;
} steady_config;

typedef struct result_set {
    loaded_alloc alloc;
    long operations;
    long frag_blocks;
    long warmup_operations;
    int runs;
    uint64_t timer_resolution_ns;
    run_result run_results[BENCH_MAX_RUNS];
    run_result summary;
    int has_velocity;
    int thread_counts[BENCH_MAX_THREAD_MODES];
    int thread_count;
    scaling_summary scaling[BENCH_MAX_THREAD_MODES];
    contention_summary contention[BENCH_CONTENTION_WORKLOADS]
                                 [BENCH_MAX_THREAD_MODES];
    int steady_enabled;
    int steady_duration_ms;
    int steady_warmup_ms;
    int control_duration_ms;
    unsigned steady_workload_mask;
    int steady_thread_count;
    int steady_threads[BENCH_MAX_THREAD_MODES];
    steady_summary steady[BENCH_STEADY_WORKLOADS][BENCH_MAX_THREAD_MODES];
    harness_control_summary control[BENCH_HARNESS_CONTROLS]
                                   [BENCH_MAX_THREAD_MODES];
    int steady_verify_ok;
    velocity_alloc_snapshot steady_snapshot;
} result_set;

static latency_summary median_latency_summary(const run_result* runs, int n,
                                              size_t offset) {
    latency_summary out;
    memset(&out, 0, sizeof(out));
    uint64_t p50[BENCH_MAX_RUNS], p95[BENCH_MAX_RUNS];
    uint64_t p99[BENCH_MAX_RUNS], minv[BENCH_MAX_RUNS], maxv[BENCH_MAX_RUNS];
    double mean[BENCH_MAX_RUNS];
    size_t count = 0u;
    for (int i = 0; i < n; ++i) {
        const latency_summary* s =
            (const latency_summary*)((const char*)&runs[i] + offset);
        count = s->count;
        p50[i] = s->p50;
        p95[i] = s->p95;
        p99[i] = s->p99;
        minv[i] = s->min_ns;
        maxv[i] = s->max_ns;
        mean[i] = s->mean_ns;
    }
    out.count = count;
    out.p50 = (uint64_t)(median_u64(p50, (size_t)n) + 0.5);
    out.p95 = (uint64_t)(median_u64(p95, (size_t)n) + 0.5);
    out.p99 = (uint64_t)(median_u64(p99, (size_t)n) + 0.5);
    out.min_ns = (uint64_t)(median_u64(minv, (size_t)n) + 0.5);
    out.max_ns = (uint64_t)(median_u64(maxv, (size_t)n) + 0.5);
    out.mean_ns = median_double(mean, (size_t)n);
    return out;
}

static void summarize_run(const result_set* rs, run_result* out) {
    memset(out, 0, sizeof(*out));
    int n = rs->runs;
    out->timer_l =
        median_latency_summary(rs->run_results, n, offsetof(run_result, timer_l));
    out->malloc_l = median_latency_summary(
        rs->run_results, n, offsetof(run_result, malloc_l));
    out->free_l =
        median_latency_summary(rs->run_results, n, offsetof(run_result, free_l));
    out->realloc_l = median_latency_summary(
        rs->run_results, n, offsetof(run_result, realloc_l));

    out->throughput.logical_ops = rs->operations;
    out->throughput.allocator_calls = rs->run_results[0].throughput.allocator_calls;
    uint64_t elapsed[BENCH_MAX_RUNS];
    double lops[BENCH_MAX_RUNS], cps[BENCH_MAX_RUNS], npc[BENCH_MAX_RUNS];
    for (int i = 0; i < n; ++i) {
        elapsed[i] = rs->run_results[i].throughput.elapsed_ns;
        lops[i] = rs->run_results[i].throughput.logical_ops_per_sec;
        cps[i] = rs->run_results[i].throughput.allocator_calls_per_sec;
        npc[i] = rs->run_results[i].throughput.ns_per_allocator_call;
    }
    out->throughput.elapsed_ns =
        (uint64_t)(median_u64(elapsed, (size_t)n) + 0.5);
    out->throughput.logical_ops_per_sec = median_double(lops, (size_t)n);
    out->throughput.allocator_calls_per_sec = median_double(cps, (size_t)n);
    out->throughput.ns_per_allocator_call = median_double(npc, (size_t)n);

    out->frag = rs->run_results[0].frag;
    uint64_t rss_before[BENCH_MAX_RUNS], rss_peak[BENCH_MAX_RUNS];
    uint64_t rss_after[BENCH_MAX_RUNS], hwm_peak[BENCH_MAX_RUNS];
    uint64_t hwm_final[BENCH_MAX_RUNS];
    uint64_t slab_before[BENCH_MAX_RUNS], slab_peak[BENCH_MAX_RUNS];
    uint64_t slab_after[BENCH_MAX_RUNS], slab_alloc[BENCH_MAX_RUNS];
    uint64_t slab_recl_slabs[BENCH_MAX_RUNS], slab_recl_bytes[BENCH_MAX_RUNS];
    uint64_t cached_before[BENCH_MAX_RUNS], cached_peak[BENCH_MAX_RUNS];
    uint64_t cached_after[BENCH_MAX_RUNS];
    uint64_t mapped_before[BENCH_MAX_RUNS], mapped_peak[BENCH_MAX_RUNS];
    uint64_t mapped_after[BENCH_MAX_RUNS], retained_after[BENCH_MAX_RUNS];
    uint64_t requested[BENCH_MAX_RUNS], usable[BENCH_MAX_RUNS];
    uint64_t slabs_before_a[BENCH_MAX_RUNS], slabs_peak_a[BENCH_MAX_RUNS];
    uint64_t slabs_after_a[BENCH_MAX_RUNS];
    double overhead_ratio[BENCH_MAX_RUNS];
    double reclaim_ratio[BENCH_MAX_RUNS], retention_ratio[BENCH_MAX_RUNS];
    for (int i = 0; i < n; ++i) {
        const run_result* r = &rs->run_results[i];
        const frag_summary* f = &r->frag;
        rss_before[i] = f->rss_before_kb;
        rss_peak[i] = f->rss_at_peak_kb;
        rss_after[i] = f->rss_after_free_kb;
        hwm_peak[i] = f->peak_rss_kb;
        hwm_final[i] = f->peak_rss_final_kb;
        slab_before[i] = f->slab_bytes_before;
        slab_peak[i] = f->slab_bytes_at_peak;
        slab_after[i] = f->slab_bytes_after_free;
        slab_alloc[i] = f->slab_bytes_allocated;
        slab_recl_slabs[i] = f->slabs_reclaimed_phase;
        slab_recl_bytes[i] = f->slab_bytes_reclaimed_phase;
        cached_before[i] = f->cached_blocks_before;
        cached_peak[i] = f->cached_blocks_at_peak;
        cached_after[i] = f->cached_blocks_after_free;
        mapped_before[i] = f->mapped_bytes_before;
        mapped_peak[i] = f->mapped_bytes_at_peak;
        mapped_after[i] = f->mapped_bytes_after_free;
        retained_after[i] = f->retained_bytes_after_free;
        slabs_before_a[i] = f->slabs_before;
        slabs_peak_a[i] = f->slabs_at_peak;
        slabs_after_a[i] = f->slabs_after_free;
        requested[i] = f->requested_bytes;
        usable[i] = f->usable_bytes;
        overhead_ratio[i] = f->usable_overhead_ratio;
        reclaim_ratio[i] = f->slab_reclamation_ratio;
        retention_ratio[i] = f->slab_retention_ratio;
    }
    out->frag.requested_bytes =
        (uint64_t)(median_u64(requested, (size_t)n) + 0.5);
    out->frag.usable_bytes =
        (uint64_t)(median_u64(usable, (size_t)n) + 0.5);
    out->frag.usable_overhead_ratio =
        median_double(overhead_ratio, (size_t)n);
    out->frag.rss_before_kb =
        (uint64_t)(median_u64(rss_before, (size_t)n) + 0.5);
    out->frag.rss_at_peak_kb =
        (uint64_t)(median_u64(rss_peak, (size_t)n) + 0.5);
    out->frag.rss_after_free_kb =
        (uint64_t)(median_u64(rss_after, (size_t)n) + 0.5);
    out->frag.peak_rss_kb =
        (uint64_t)(median_u64(hwm_peak, (size_t)n) + 0.5);
    out->frag.peak_rss_final_kb =
        (uint64_t)(median_u64(hwm_final, (size_t)n) + 0.5);
    out->frag.slab_bytes_before =
        (uint64_t)(median_u64(slab_before, (size_t)n) + 0.5);
    out->frag.slab_bytes_at_peak =
        (uint64_t)(median_u64(slab_peak, (size_t)n) + 0.5);
    out->frag.slab_bytes_after_free =
        (uint64_t)(median_u64(slab_after, (size_t)n) + 0.5);
    out->frag.slab_bytes_allocated =
        (uint64_t)(median_u64(slab_alloc, (size_t)n) + 0.5);
    out->frag.slabs_reclaimed_phase =
        (uint64_t)(median_u64(slab_recl_slabs, (size_t)n) + 0.5);
    out->frag.slab_bytes_reclaimed_phase =
        (uint64_t)(median_u64(slab_recl_bytes, (size_t)n) + 0.5);
    out->frag.cached_blocks_before =
        (uint64_t)(median_u64(cached_before, (size_t)n) + 0.5);
    out->frag.cached_blocks_at_peak =
        (uint64_t)(median_u64(cached_peak, (size_t)n) + 0.5);
    out->frag.cached_blocks_after_free =
        (uint64_t)(median_u64(cached_after, (size_t)n) + 0.5);
    out->frag.mapped_bytes_before =
        (uint64_t)(median_u64(mapped_before, (size_t)n) + 0.5);
    out->frag.mapped_bytes_at_peak =
        (uint64_t)(median_u64(mapped_peak, (size_t)n) + 0.5);
    out->frag.mapped_bytes_after_free =
        (uint64_t)(median_u64(mapped_after, (size_t)n) + 0.5);
    out->frag.retained_bytes_after_free =
        (uint64_t)(median_u64(retained_after, (size_t)n) + 0.5);
    out->frag.slabs_before =
        (uint64_t)(median_u64(slabs_before_a, (size_t)n) + 0.5);
    out->frag.slabs_at_peak =
        (uint64_t)(median_u64(slabs_peak_a, (size_t)n) + 0.5);
    out->frag.slabs_after_free =
        (uint64_t)(median_u64(slabs_after_a, (size_t)n) + 0.5);
    out->frag.slab_reclamation_ratio =
        median_double(reclaim_ratio, (size_t)n);
    out->frag.slab_retention_ratio =
        median_double(retention_ratio, (size_t)n);

    int all_verify = 1;
    for (int i = 0; i < n; ++i) {
        if (!rs->run_results[i].verify_ok) all_verify = 0;
    }
    out->verify_ok = all_verify;
    out->has_velocity = rs->has_velocity;
    if (rs->has_velocity) {
        out->velocity_end = rs->run_results[n - 1].velocity_end;
    }
}

static int execute_scaling(const loaded_alloc* alloc, long operations,
                           const int* thread_counts, int thread_count,
                           result_set* rs);
static int execute_contention(const loaded_alloc* alloc, long operations,
                              const int* thread_counts, int thread_count,
                              result_set* rs);
static int execute_steady(const loaded_alloc* alloc,
                          const steady_config* cfg, result_set* rs);
static int execute_harness_controls(const steady_config* cfg, result_set* rs);

static int execute_runs(const loaded_alloc* alloc, long operations,
                        long frag_blocks, long warmup_operations, int runs,
                        const int* thread_counts, int thread_count,
                        const steady_config* scfg, result_set* rs) {
    memset(rs, 0, sizeof(*rs));
    rs->thread_count = thread_count;
    for (int i = 0; i < thread_count; ++i) {
        rs->thread_counts[i] = thread_counts[i];
    }
    rs->alloc = *alloc;
    rs->operations = operations;
    rs->frag_blocks = frag_blocks;
    rs->warmup_operations = warmup_operations;
    rs->runs = runs;
    rs->timer_resolution_ns = timer_resolution_ns();
    rs->has_velocity = (strcmp(alloc->name, "velocity") == 0);
    rs->steady_verify_ok = 0;
    if (scfg) {
        rs->steady_enabled = scfg->enabled;
        rs->steady_duration_ms = scfg->enabled ? scfg->duration_ms : 0;
        rs->steady_warmup_ms = scfg->enabled ? scfg->warmup_ms : 0;
        rs->control_duration_ms = scfg->control_ms;
        rs->steady_workload_mask = scfg->workload_mask;
        rs->steady_thread_count = scfg->thread_count;
        for (int i = 0; i < scfg->thread_count; ++i) {
            rs->steady_threads[i] = scfg->thread_counts[i];
        }
    }

    if (warmup_operations > 0) {
        if (!run_workload(&alloc->ops, warmup_operations, BENCH_WARMUP_SEED,
                          0, NULL, NULL, NULL, NULL)) {
            fprintf(stderr, "warm-up workload failed\n");
            return 0;
        }
        if (rs->has_velocity) {
            (void)velocity_alloc_flush_thread_cache();
            velocity_alloc_reset_stats();
        }
    }

    for (int run = 0; run < runs; ++run) {
        run_result* rr = &rs->run_results[run];
        memset(rr, 0, sizeof(*rr));
        rr->has_velocity = rs->has_velocity;

        latency timer_l = {0}, alloc_l = {0}, free_l = {0}, realloc_l = {0};
        for (int i = 0; i < BENCH_TIMER_SAMPLES; ++i) {
            uint64_t t0 = now_ns();
            uint64_t t1 = now_ns();
            if (!latency_add(&timer_l, t1 - t0)) return 0;
        }

        if (!run_fragmentation(&alloc->ops, rs->has_velocity, frag_blocks,
                               &rr->frag)) {
            fprintf(stderr, "fragmentation phase failed\n");
            latency_free(&timer_l);
            return 0;
        }

        if (!run_workload(&alloc->ops, operations, BENCH_WORKLOAD_SEED, 1,
                          &alloc_l, &free_l, &realloc_l, NULL)) {
            fprintf(stderr, "latency workload failed\n");
            latency_free(&timer_l);
            latency_free(&alloc_l);
            latency_free(&free_l);
            latency_free(&realloc_l);
            return 0;
        }

        uint64_t calls = 0u;
        uint64_t t0 = now_ns();
        if (!run_workload(&alloc->ops, operations, BENCH_WORKLOAD_SEED, 0,
                          NULL, NULL, NULL, &calls)) {
            fprintf(stderr, "throughput workload failed\n");
            latency_free(&timer_l);
            latency_free(&alloc_l);
            latency_free(&free_l);
            latency_free(&realloc_l);
            return 0;
        }
        uint64_t t1 = now_ns();
        rr->timer_l = summarize_latency(&timer_l);
        rr->malloc_l = summarize_latency(&alloc_l);
        rr->free_l = summarize_latency(&free_l);
        rr->realloc_l = summarize_latency(&realloc_l);
        rr->throughput.logical_ops = operations;
        rr->throughput.allocator_calls = calls;
        rr->throughput.elapsed_ns = t1 - t0;
        double elapsed_s = (double)(t1 - t0) / 1000000000.0;
        rr->throughput.logical_ops_per_sec =
            elapsed_s > 0.0 ? (double)operations / elapsed_s : 0.0;
        rr->throughput.allocator_calls_per_sec =
            elapsed_s > 0.0 ? (double)calls / elapsed_s : 0.0;
        rr->throughput.ns_per_allocator_call =
            calls ? (double)(t1 - t0) / (double)calls : 0.0;
        rr->frag.peak_rss_final_kb = peak_rss_kb();

        if (rs->has_velocity) {
            (void)velocity_alloc_flush_thread_cache();
            if (!velocity_snapshot(&rr->velocity_end)) {
                fprintf(stderr, "velocity snapshot failed\n");
                return 0;
            }
            velocity_alloc_verify_report rep;
            memset(&rep, 0, sizeof(rep));
            rr->verify_ok = (velocity_alloc_verify(&rep, sizeof(rep)) ==
                                 VELOCITY_ALLOC_OK &&
                             rep.ok == 1u);
            if (!rr->verify_ok) {
                fprintf(stderr, "velocity verify failed: %s\n", rep.message);
                return 0;
            }
        } else {
            rr->verify_ok = 1;
        }
        latency_free(&timer_l);
        latency_free(&alloc_l);
        latency_free(&free_l);
        latency_free(&realloc_l);
    }
    summarize_run(rs, &rs->summary);
    if (!execute_scaling(alloc, operations, rs->thread_counts,
                         rs->thread_count, rs)) {
        return 0;
    }
    if (!execute_contention(alloc, operations, rs->thread_counts,
                            rs->thread_count, rs)) {
        return 0;
    }
    if (scfg && scfg->enabled) {
        if (!execute_steady(alloc, scfg, rs)) return 0;
    }
    if (scfg && scfg->control_ms > 0) {
        if (!execute_harness_controls(scfg, rs)) return 0;
    }
    return 1;
}

typedef struct scaling_gate {
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int start;
    uint64_t deadline_ns;
} scaling_gate;

typedef struct __attribute__((aligned(64))) thread_worker_arg {
    const alloc_ops* ops;
    long operations;
    uint64_t seed;
    uint64_t calls;
    int ok;
    scaling_gate* gate;
} thread_worker_arg;

static void* scaling_worker(void* arg) {
    thread_worker_arg* w = (thread_worker_arg*)arg;
    w->calls = 0u;
    if (w->gate) {
        pthread_mutex_lock(&w->gate->mu);
        while (!w->gate->start) {
            pthread_cond_wait(&w->gate->cv, &w->gate->mu);
        }
        pthread_mutex_unlock(&w->gate->mu);
    }
    w->ok = run_workload(w->ops, w->operations, w->seed, 0, NULL, NULL,
                         NULL, &w->calls);
    return NULL;
}

static int execute_scaling(const loaded_alloc* alloc, long operations,
                           const int* thread_counts, int thread_count,
                           result_set* rs) {
    rs->thread_count = thread_count;
    for (int i = 0; i < thread_count; ++i) {
        rs->thread_counts[i] = thread_counts[i];
    }
    for (int m = 0; m < thread_count; ++m) {
        int nt = thread_counts[m];
        if (nt < 1) nt = 1;
        if (nt > BENCH_MAX_THREADS) nt = BENCH_MAX_THREADS;
        pthread_t* tids =
            (pthread_t*)calloc((size_t)nt, sizeof(pthread_t));
        thread_worker_arg* args =
            (thread_worker_arg*)bench_calloc_aligned((size_t)nt,
                                                 sizeof(thread_worker_arg));
        if (!tids || !args) {
            free(tids);
            free(args);
            fprintf(stderr, "out of memory for scaling phase\n");
            return 0;
        }
        scaling_gate gate;
        int gate_ok = pthread_mutex_init(&gate.mu, NULL) == 0;
        if (gate_ok) {
            gate_ok = pthread_cond_init(&gate.cv, NULL) == 0;
            if (!gate_ok) pthread_mutex_destroy(&gate.mu);
        }
        gate.start = 0;
        if (!gate_ok) {
            free(tids);
            free(args);
            fprintf(stderr, "scaling phase synchronization init failed\n");
            return 0;
        }
        for (int t = 0; t < nt; ++t) {
            args[t].ops = &alloc->ops;
            args[t].operations = operations;
            uint64_t seed = BENCH_WORKLOAD_SEED ^
                            (0x9e3779b97f4a7c15ULL *
                             (uint64_t)(t + 1));
            if (seed == 0u) seed = 1u; /* xorshift would stay zero forever */
            args[t].seed = seed;
            args[t].gate = &gate;
        }
        int created = 0;
        int create_failed = 0;
        for (int t = 0; t < nt; ++t) {
            if (pthread_create(&tids[t], NULL, scaling_worker, &args[t]) !=
                0) {
                create_failed = 1;
                break;
            }
            ++created;
        }
        uint64_t t0 = now_ns();
        pthread_mutex_lock(&gate.mu);
        gate.start = 1;
        pthread_cond_broadcast(&gate.cv);
        pthread_mutex_unlock(&gate.mu);
        for (int t = 0; t < created; ++t) {
            (void)pthread_join(tids[t], NULL);
        }
        uint64_t t1 = now_ns();
        pthread_cond_destroy(&gate.cv);
        pthread_mutex_destroy(&gate.mu);
        if (create_failed) {
            free(tids);
            free(args);
            fprintf(stderr, "scaling phase thread creation failed\n");
            return 0;
        }
        uint64_t calls = 0u;
        int all_ok = 1;
        for (int t = 0; t < nt; ++t) {
            calls += args[t].calls;
            if (!args[t].ok) all_ok = 0;
        }
        free(tids);
        free(args);
        if (!all_ok) {
            fprintf(stderr, "scaling phase workload failed\n");
            return 0;
        }
        scaling_summary* s = &rs->scaling[m];
        memset(s, 0, sizeof(*s));
        s->threads = nt;
        s->operations_per_thread = operations;
        s->total_allocator_calls = calls;
        s->elapsed_ns = t1 - t0;
        double elapsed_s = (double)(t1 - t0) / 1000000000.0;
        double logical_ops = (double)operations * (double)nt;
        s->logical_ops_per_sec =
            elapsed_s > 0.0 ? logical_ops / elapsed_s : 0.0;
        s->allocator_calls_per_sec =
            elapsed_s > 0.0 ? (double)calls / elapsed_s : 0.0;
    }
    double baseline = 0.0;
    for (int m = 0; m < thread_count; ++m) {
        if (rs->scaling[m].threads == 1) {
            baseline = rs->scaling[m].allocator_calls_per_sec;
            break;
        }
    }
    for (int m = 0; m < thread_count; ++m) {
        if (baseline > 0.0) {
            rs->scaling[m].scaling_vs_1_thread =
                rs->scaling[m].allocator_calls_per_sec / baseline;
        } else {
            rs->scaling[m].scaling_vs_1_thread = 0.0;
        }
        rs->scaling[m].scaling_efficiency =
            rs->scaling[m].threads > 0
                ? rs->scaling[m].scaling_vs_1_thread /
                      (double)rs->scaling[m].threads
                : 0.0;
    }
    return 1;
}

typedef struct contention_ring {
    struct block slots[BENCH_CONTENTION_RING_CAP];
    _Atomic uint64_t head;
    _Atomic uint64_t tail;
    unsigned char pad[48];
} contention_ring;

typedef struct __attribute__((aligned(64))) contention_worker_arg {
    const alloc_ops* ops;
    long operations;
    uint64_t seed;
    int id;
    int threads;
    int mode; /* 0: hot_small_class, 1: cross_thread_free,
                 2: hot_small_classes, 3: batched_handoff */
    contention_ring* rings;
    scaling_gate* gate;
    uint64_t calls;
    int ok;
} contention_worker_arg;

static int contention_wait_gate(scaling_gate* gate) {
    if (!gate) return 1;
    pthread_mutex_lock(&gate->mu);
    while (!gate->start) {
        pthread_cond_wait(&gate->cv, &gate->mu);
    }
    int go = (gate->start == 1);
    pthread_mutex_unlock(&gate->mu);
    return go;
}

static void contention_consume_one(contention_worker_arg* w,
                                   contention_ring* in, uint64_t* consumed) {
    uint64_t head = atomic_load_explicit(&in->head, memory_order_acquire);
    uint64_t tail = atomic_load_explicit(&in->tail, memory_order_relaxed);
    if (tail >= head) return;
    struct block b = in->slots[tail & (BENCH_CONTENTION_RING_CAP - 1u)];
    if (b.ptr) {
        unsigned char* p = (unsigned char*)b.ptr;
        if (p[0] != 0xC3 || p[b.size - 1u] != 0x3C) w->ok = 0;
        atomic_store_explicit(&in->tail, tail + 1u, memory_order_release);
        w->ops->free_fn(b.ptr);
        ++w->calls;
    } else {
        atomic_store_explicit(&in->tail, tail + 1u, memory_order_release);
    }
    ++(*consumed);
}

static void* contention_worker(void* arg) {
    contention_worker_arg* w = (contention_worker_arg*)arg;
    w->ok = 1;
    w->calls = 0u;
    if (!contention_wait_gate(w->gate)) return NULL;
    uint64_t state = w->seed;
    if (w->mode == 0) {
        for (long i = 0; i < w->operations; ++i) {
            uint64_t r = next_rand(&state);
            unsigned char* p = (unsigned char*)w->ops->malloc_fn(64u);
            if (!p) {
                w->ok = 0;
                break;
            }
            p[0] = (unsigned char)(r & 0xFFu);
            p[63] = (unsigned char)((r >> 8) & 0xFFu);
            if (p[0] != (unsigned char)(r & 0xFFu) ||
                p[63] != (unsigned char)((r >> 8) & 0xFFu)) {
                w->ok = 0;
            }
            w->ops->free_fn(p);
            w->calls += 2u;
        }
        return NULL;
    }
    if (w->mode == 2) {
        for (long i = 0; i < w->operations; ++i) {
            uint64_t r = next_rand(&state);
            size_t size = 16u * (size_t)((r & 7u) + 1u);
            unsigned char* p = (unsigned char*)w->ops->malloc_fn(size);
            if (!p) {
                w->ok = 0;
                break;
            }
            p[0] = (unsigned char)((r >> 8) & 0xFFu);
            p[size - 1u] = (unsigned char)((r >> 16) & 0xFFu);
            if (p[0] != (unsigned char)((r >> 8) & 0xFFu) ||
                p[size - 1u] != (unsigned char)((r >> 16) & 0xFFu)) {
                w->ok = 0;
            }
            w->ops->free_fn(p);
            w->calls += 2u;
        }
        return NULL;
    }

    int nt = w->threads > 0 ? w->threads : 1;
    contention_ring* out = &w->rings[(w->id + 1) % nt];
    contention_ring* in = &w->rings[w->id];
    if (w->mode == 3) {
        long produced = 0;
        long consumed = 0;
        const uint64_t batch = BENCH_HANDOFF_BATCH;
        while (produced < w->operations || consumed < w->operations) {
            int progress = 0;
            uint64_t head =
                atomic_load_explicit(&out->head, memory_order_relaxed);
            uint64_t tail =
                atomic_load_explicit(&out->tail, memory_order_acquire);
            uint64_t space = (uint64_t)BENCH_CONTENTION_RING_CAP -
                             (head - tail);
            if (produced < w->operations && space > 0u) {
                uint64_t k = space < batch ? space : batch;
                long need = w->operations - produced;
                if ((long)k > need) k = (uint64_t)need;
                for (uint64_t j = 0; j < k; ++j) {
                    uint64_t r = next_rand(&state);
                    size_t size = 16u + (size_t)(r % 497u);
                    unsigned char* p =
                        (unsigned char*)w->ops->malloc_fn(size);
                    if (p) {
                        p[0] = 0xC3;
                        p[size - 1u] = 0x3C;
                    } else {
                        w->ok = 0;
                    }
                    uint64_t idx = (head + j) &
                                   (uint64_t)(BENCH_CONTENTION_RING_CAP - 1u);
                    out->slots[idx].ptr = p;
                    out->slots[idx].size = size;
                    ++w->calls;
                }
                atomic_store_explicit(&out->head, head + k,
                                      memory_order_release);
                produced += (long)k;
                progress = 1;
            }
            uint64_t in_head =
                atomic_load_explicit(&in->head, memory_order_acquire);
            uint64_t in_tail =
                atomic_load_explicit(&in->tail, memory_order_relaxed);
            uint64_t avail = in_head - in_tail;
            if (consumed < w->operations && avail > 0u) {
                uint64_t k = avail < batch ? avail : batch;
                long need = w->operations - consumed;
                if ((long)k > need) k = (uint64_t)need;
                for (uint64_t j = 0; j < k; ++j) {
                    uint64_t idx = (in_tail + j) &
                                   (uint64_t)(BENCH_CONTENTION_RING_CAP - 1u);
                    struct block b = in->slots[idx];
                    if (b.ptr) {
                        unsigned char* p = (unsigned char*)b.ptr;
                        if (p[0] != 0xC3 || p[b.size - 1u] != 0x3C) {
                            w->ok = 0;
                        }
                        w->ops->free_fn(b.ptr);
                        ++w->calls;
                    }
                }
                atomic_store_explicit(&in->tail, in_tail + k,
                                      memory_order_release);
                consumed += (long)k;
                progress = 1;
            }
            if (!progress) sched_yield();
        }
        return NULL;
    }

    long produced = 0;
    uint64_t consumed = 0u;
    while (produced < w->operations) {
        uint64_t head =
            atomic_load_explicit(&out->head, memory_order_relaxed);
        uint64_t tail =
            atomic_load_explicit(&out->tail, memory_order_acquire);
        int produced_one = 0;
        if (head - tail < BENCH_CONTENTION_RING_CAP) {
            uint64_t r = next_rand(&state);
            size_t size = 16u + (size_t)(r % 497u);
            unsigned char* p = (unsigned char*)w->ops->malloc_fn(size);
            if (p) {
                p[0] = 0xC3;
                p[size - 1u] = 0x3C;
            } else {
                w->ok = 0;
            }
            out->slots[head & (BENCH_CONTENTION_RING_CAP - 1u)].ptr = p;
            out->slots[head & (BENCH_CONTENTION_RING_CAP - 1u)].size = size;
            atomic_store_explicit(&out->head, head + 1u,
                                  memory_order_release);
            ++produced;
            ++w->calls;
            produced_one = 1;
        }
        uint64_t in_head =
            atomic_load_explicit(&in->head, memory_order_acquire);
        uint64_t in_tail =
            atomic_load_explicit(&in->tail, memory_order_relaxed);
        if (in_tail < in_head) {
            contention_consume_one(w, in, &consumed);
        } else if (!produced_one) {
            sched_yield();
        }
    }
    while (consumed < (uint64_t)w->operations) {
        uint64_t in_head =
            atomic_load_explicit(&in->head, memory_order_acquire);
        uint64_t in_tail =
            atomic_load_explicit(&in->tail, memory_order_relaxed);
        if (in_tail < in_head) {
            contention_consume_one(w, in, &consumed);
        } else {
            sched_yield();
        }
    }
    return NULL;
}

typedef struct __attribute__((aligned(64))) exchange_worker_arg {
    const alloc_ops* ops;
    long operations;
    uint64_t seed;
    int id;
    int threads;
    struct block* blocks; /* threads * BENCH_EXCHANGE_BATCH */
    pthread_barrier_t* barrier;
    scaling_gate* gate;
    uint64_t calls;
    int ok;
} exchange_worker_arg;

static void* exchange_worker(void* arg) {
    exchange_worker_arg* w = (exchange_worker_arg*)arg;
    w->ok = 1;
    w->calls = 0u;
    if (!contention_wait_gate(w->gate)) return NULL;
    uint64_t state = w->seed;
    const size_t cap = (size_t)BENCH_EXCHANGE_BATCH;
    struct block* mine = &w->blocks[(size_t)w->id * cap];
    struct block* next =
        &w->blocks[(size_t)((w->id + 1) % w->threads) * cap];
    long remaining = w->operations;
    while (remaining > 0) {
        long k = remaining < (long)cap ? remaining : (long)cap;
        for (long i = 0; i < k; ++i) {
            uint64_t r = next_rand(&state);
            size_t size = 16u + (size_t)(r % 497u);
            unsigned char* p = (unsigned char*)w->ops->malloc_fn(size);
            if (p) {
                p[0] = 0xC3;
                p[size - 1u] = 0x3C;
            } else {
                w->ok = 0;
            }
            mine[i].ptr = p;
            mine[i].size = size;
            ++w->calls;
        }
        pthread_barrier_wait(w->barrier);
        for (long i = 0; i < k; ++i) {
            struct block b = next[i];
            if (b.ptr) {
                unsigned char* p = (unsigned char*)b.ptr;
                if (p[0] != 0xC3 || p[b.size - 1u] != 0x3C) w->ok = 0;
                w->ops->free_fn(b.ptr);
                ++w->calls;
            }
            next[i].ptr = NULL;
        }
        remaining -= k;
        pthread_barrier_wait(w->barrier);
    }
    return NULL;
}

typedef struct __attribute__((aligned(64))) churn_wave_arg {
    const alloc_ops* ops;
    long chunk;
    long capacity;
    uint64_t seed;
    int id;
    int threads;
    struct block* blocks; /* threads * capacity */
    pthread_barrier_t* barrier;
    scaling_gate* gate;
    uint64_t calls;
    int ok;
} churn_wave_arg;

static void* churn_wave_worker(void* arg) {
    churn_wave_arg* w = (churn_wave_arg*)arg;
    w->ok = 1;
    w->calls = 0u;
    if (!contention_wait_gate(w->gate)) return NULL;
    uint64_t state = w->seed;
    struct block* mine =
        &w->blocks[(size_t)w->id * (size_t)w->capacity];
    struct block* next =
        &w->blocks[(size_t)((w->id + 1) % w->threads) * (size_t)w->capacity];
    for (long i = 0; i < w->chunk; ++i) {
        uint64_t r = next_rand(&state);
        size_t size = 16u + (size_t)(r % 497u);
        unsigned char* p = (unsigned char*)w->ops->malloc_fn(size);
        if (p) {
            p[0] = 0xC3;
            p[size - 1u] = 0x3C;
        } else {
            w->ok = 0;
        }
        mine[i].ptr = p;
        mine[i].size = size;
        ++w->calls;
    }
    pthread_barrier_wait(w->barrier);
    for (long i = 0; i < w->chunk; ++i) {
        struct block b = next[i];
        if (b.ptr) {
            unsigned char* p = (unsigned char*)b.ptr;
            if (p[0] != 0xC3 || p[b.size - 1u] != 0x3C) w->ok = 0;
            w->ops->free_fn(b.ptr);
            ++w->calls;
        }
        next[i].ptr = NULL;
    }
    /* Exit with populated TLS caches; pthread_join waits for teardown. */
    return NULL;
}

static int run_thread_churn_case(const loaded_alloc* alloc, long operations,
                                 int nt, unsigned mode, uint64_t* calls_out,
                                 uint64_t* elapsed_ns_out, int* all_ok_out) {
    long waves = (operations + BENCH_CHURN_MAX_CHUNK - 1) /
                 BENCH_CHURN_MAX_CHUNK;
    if (waves < (long)BENCH_CHURN_MIN_WAVES) {
        waves = (long)BENCH_CHURN_MIN_WAVES;
    }
    long base_chunk = operations / waves;
    long rem = operations % waves;
    long max_chunk = base_chunk + (rem > 0 ? 1 : 0);
    if (max_chunk < 1) max_chunk = 1;
    struct block* blocks =
        (struct block*)calloc((size_t)nt * (size_t)max_chunk,
                              sizeof(struct block));
    pthread_t* tids = (pthread_t*)calloc((size_t)nt, sizeof(pthread_t));
    churn_wave_arg* args =
        (churn_wave_arg*)bench_calloc_aligned((size_t)nt, sizeof(churn_wave_arg));
    if (!blocks || !tids || !args) {
        free(blocks);
        free(tids);
        free(args);
        fprintf(stderr, "out of memory for contention phase\n");
        return 0;
    }
    scaling_gate gate;
    int gate_ok = pthread_mutex_init(&gate.mu, NULL) == 0;
    if (gate_ok) {
        gate_ok = pthread_cond_init(&gate.cv, NULL) == 0;
        if (!gate_ok) pthread_mutex_destroy(&gate.mu);
    }
    gate.start = 0;
    pthread_barrier_t barrier;
    if (!gate_ok || pthread_barrier_init(&barrier, NULL, (unsigned)nt) != 0) {
        if (gate_ok) {
            pthread_cond_destroy(&gate.cv);
            pthread_mutex_destroy(&gate.mu);
        }
        free(blocks);
        free(tids);
        free(args);
        fprintf(stderr, "contention phase sync init failed\n");
        return 0;
    }
    uint64_t calls = 0u;
    int all_ok = 1;
    int failed = 0;
    uint64_t t0 = now_ns();
    for (long wave = 0; wave < waves; ++wave) {
        long chunk = base_chunk + (wave < rem ? 1 : 0);
        pthread_mutex_lock(&gate.mu);
        gate.start = 0;
        pthread_mutex_unlock(&gate.mu);
        for (int t = 0; t < nt; ++t) {
            args[t].ops = &alloc->ops;
            args[t].chunk = chunk;
            args[t].capacity = max_chunk;
            uint64_t seed =
                BENCH_WORKLOAD_SEED ^
                (0xd1b54a32d192ed03ULL * (uint64_t)(t + 1)) ^
                ((uint64_t)mode << 32) ^
                (0x9e3779b97f4a7c15ULL * (uint64_t)(wave + 1));
            if (seed == 0u) seed = 1u;
            args[t].seed = seed;
            args[t].id = t;
            args[t].threads = nt;
            args[t].blocks = blocks;
            args[t].barrier = &barrier;
            args[t].gate = &gate;
            args[t].calls = 0u;
            args[t].ok = 1;
        }
        int created = 0;
        int create_failed = 0;
        for (int t = 0; t < nt; ++t) {
            if (pthread_create(&tids[t], NULL, churn_wave_worker,
                               &args[t]) != 0) {
                create_failed = 1;
                break;
            }
            ++created;
        }
        pthread_mutex_lock(&gate.mu);
        gate.start = create_failed ? 2 : 1;
        pthread_cond_broadcast(&gate.cv);
        pthread_mutex_unlock(&gate.mu);
        for (int t = 0; t < created; ++t) (void)pthread_join(tids[t], NULL);
        if (create_failed) {
            failed = 1;
            break;
        }
        for (int t = 0; t < nt; ++t) {
            calls += args[t].calls;
            if (!args[t].ok) all_ok = 0;
        }
    }
    uint64_t t1 = now_ns();
    pthread_barrier_destroy(&barrier);
    pthread_cond_destroy(&gate.cv);
    pthread_mutex_destroy(&gate.mu);
    free(blocks);
    free(tids);
    free(args);
    if (failed) {
        fprintf(stderr, "contention phase thread creation failed\n");
        return 0;
    }
    *calls_out = calls;
    *elapsed_ns_out = t1 - t0;
    *all_ok_out = all_ok;
    return 1;
}

static int execute_contention(const loaded_alloc* alloc, long operations,
                              const int* thread_counts, int thread_count,
                              result_set* rs) {
    static const char* const names[BENCH_CONTENTION_WORKLOADS] = {
        "hot_small_class", "cross_thread_free", "hot_small_classes",
        "batched_handoff", "remote_free_exchange", "thread_churn"};
    for (unsigned mode = 0; mode < BENCH_CONTENTION_WORKLOADS; ++mode) {
        for (int m = 0; m < thread_count; ++m) {
            int nt = thread_counts[m];
            if (nt < 1) nt = 1;
            if (nt > BENCH_MAX_THREADS) nt = BENCH_MAX_THREADS;
            uint64_t calls = 0u;
            int all_ok = 1;
            uint64_t elapsed = 0u;
            if (mode == 5u) {
                if (!run_thread_churn_case(alloc, operations, nt, mode,
                                           &calls, &elapsed, &all_ok)) {
                    return 0;
                }
                if (!all_ok) {
                    fprintf(stderr,
                            "contention phase workload failed (%s)\n",
                            names[mode]);
                    return 0;
                }
            } else {
                pthread_t* tids =
                    (pthread_t*)calloc((size_t)nt, sizeof(pthread_t));
                contention_worker_arg* args =
                    (contention_worker_arg*)bench_calloc_aligned(
                        (size_t)nt, sizeof(contention_worker_arg));
                contention_ring* rings =
                    (contention_ring*)calloc((size_t)nt,
                                             sizeof(contention_ring));
                exchange_worker_arg* ex_args = NULL;
                struct block* exchange_blocks = NULL;
                pthread_barrier_t exchange_barrier;
                int exchange_barrier_ok = 0;
                if (mode == 4u) {
                    ex_args = (exchange_worker_arg*)bench_calloc_aligned(
                        (size_t)nt, sizeof(exchange_worker_arg));
                    exchange_blocks = (struct block*)calloc(
                        (size_t)nt * (size_t)BENCH_EXCHANGE_BATCH,
                        sizeof(struct block));
                }
                if (!tids || !args || !rings ||
                    (mode == 4u && (!ex_args || !exchange_blocks))) {
                    free(tids);
                    free(args);
                    free(rings);
                    free(ex_args);
                    free(exchange_blocks);
                    fprintf(stderr, "out of memory for contention phase\n");
                    return 0;
                }
                scaling_gate gate;
                int gate_ok = pthread_mutex_init(&gate.mu, NULL) == 0;
                if (gate_ok) {
                    gate_ok = pthread_cond_init(&gate.cv, NULL) == 0;
                    if (!gate_ok) pthread_mutex_destroy(&gate.mu);
                }
                gate.start = 0;
                if (gate_ok && mode == 4u) {
                    exchange_barrier_ok =
                        pthread_barrier_init(&exchange_barrier, NULL,
                                             (unsigned)nt) == 0;
                }
                if (!gate_ok || (mode == 4u && !exchange_barrier_ok)) {
                    if (gate_ok) {
                        pthread_cond_destroy(&gate.cv);
                        pthread_mutex_destroy(&gate.mu);
                    }
                    free(tids);
                    free(args);
                    free(rings);
                    free(ex_args);
                    free(exchange_blocks);
                    fprintf(stderr, "contention phase sync init failed\n");
                    return 0;
                }
                for (int t = 0; t < nt; ++t) {
                    uint64_t seed = BENCH_WORKLOAD_SEED ^
                                    (0xd1b54a32d192ed03ULL *
                                     (uint64_t)(t + 1)) ^
                                    ((uint64_t)mode << 32);
                    if (seed == 0u) seed = 1u;
                    if (mode == 4u) {
                        ex_args[t].ops = &alloc->ops;
                        ex_args[t].operations = operations;
                        ex_args[t].seed = seed;
                        ex_args[t].id = t;
                        ex_args[t].threads = nt;
                        ex_args[t].blocks = exchange_blocks;
                        ex_args[t].barrier = &exchange_barrier;
                        ex_args[t].gate = &gate;
                        ex_args[t].calls = 0u;
                        ex_args[t].ok = 1;
                    } else {
                        args[t].ops = &alloc->ops;
                        args[t].operations = operations;
                        args[t].seed = seed;
                        args[t].id = t;
                        args[t].threads = nt;
                        args[t].mode = (int)mode;
                        args[t].rings = rings;
                        args[t].gate = &gate;
                        args[t].calls = 0u;
                        args[t].ok = 1;
                    }
                }
                int created = 0;
                int create_failed = 0;
                for (int t = 0; t < nt; ++t) {
                    if (pthread_create(
                            &tids[t], NULL,
                            mode == 4u ? exchange_worker
                                       : contention_worker,
                            mode == 4u ? (void*)&ex_args[t]
                                       : (void*)&args[t]) != 0) {
                        create_failed = 1;
                        break;
                    }
                    ++created;
                }
                uint64_t t0 = now_ns();
                pthread_mutex_lock(&gate.mu);
                gate.start = create_failed ? 2 : 1;
                pthread_cond_broadcast(&gate.cv);
                pthread_mutex_unlock(&gate.mu);
                for (int t = 0; t < created; ++t) {
                    (void)pthread_join(tids[t], NULL);
                }
                elapsed = now_ns() - t0;
                if (mode == 4u) {
                    pthread_barrier_destroy(&exchange_barrier);
                }
                pthread_cond_destroy(&gate.cv);
                pthread_mutex_destroy(&gate.mu);
                if (create_failed) {
                    free(tids);
                    free(args);
                    free(rings);
                    free(ex_args);
                    free(exchange_blocks);
                    fprintf(stderr,
                            "contention phase thread creation failed\n");
                    return 0;
                }
                if (mode == 4u) {
                    for (int t = 0; t < nt; ++t) {
                        calls += ex_args[t].calls;
                        if (!ex_args[t].ok) all_ok = 0;
                    }
                } else {
                    for (int t = 0; t < nt; ++t) {
                        calls += args[t].calls;
                        if (!args[t].ok) all_ok = 0;
                    }
                }
                free(tids);
                free(args);
                free(rings);
                free(ex_args);
                free(exchange_blocks);
                if (!all_ok) {
                    fprintf(stderr,
                            "contention phase workload failed (%s)\n",
                            names[mode]);
                    return 0;
                }
            }
            contention_summary* c = &rs->contention[mode][m];
            memset(c, 0, sizeof(*c));
            c->threads = nt;
            (void)snprintf(c->workload, sizeof(c->workload), "%s",
                           names[mode]);
            c->operations_per_thread = operations;
            c->total_allocator_calls = calls;
            c->elapsed_ns = elapsed;
            double elapsed_s = (double)elapsed / 1000000000.0;
            double logical_ops = (double)operations * (double)nt;
            c->logical_ops_per_sec =
                elapsed_s > 0.0 ? logical_ops / elapsed_s : 0.0;
            c->allocator_calls_per_sec =
                elapsed_s > 0.0 ? (double)calls / elapsed_s : 0.0;
        }
        double baseline = 0.0;
        for (int m = 0; m < thread_count; ++m) {
            if (rs->contention[mode][m].threads == 1) {
                baseline = rs->contention[mode][m].allocator_calls_per_sec;
                break;
            }
        }
        for (int m = 0; m < thread_count; ++m) {
            contention_summary* c = &rs->contention[mode][m];
            if (baseline > 0.0) {
                c->scaling_vs_1_thread =
                    c->allocator_calls_per_sec / baseline;
            }
            c->scaling_efficiency =
                c->threads > 0
                    ? c->scaling_vs_1_thread / (double)c->threads
                    : 0.0;
        }
    }
    return 1;
}


/* ---------- Phase 19 sustained steady-state workloads and harness controls ---------- */

static inline void steady_backoff(unsigned* spins) {
    if (*spins >= 128u) {
        sched_yield();
        *spins = 0u;
        return;
    }
    ++(*spins);
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#endif
}

static uint64_t steady_ms_to_ns(int ms) {
    return (uint64_t)ms * 1000000ULL;
}

static int steady_gate_init(scaling_gate* gate) {
    if (pthread_mutex_init(&gate->mu, NULL) != 0) return 0;
    if (pthread_cond_init(&gate->cv, NULL) != 0) {
        pthread_mutex_destroy(&gate->mu);
        return 0;
    }
    gate->start = 0;
    gate->deadline_ns = 0u;
    return 1;
}

static void steady_gate_destroy(scaling_gate* gate) {
    pthread_cond_destroy(&gate->cv);
    pthread_mutex_destroy(&gate->mu);
}

static void steady_gate_release(scaling_gate* gate, uint64_t deadline_ns,
                                int start) {
    pthread_mutex_lock(&gate->mu);
    gate->deadline_ns = deadline_ns;
    gate->start = start;
    pthread_cond_broadcast(&gate->cv);
    pthread_mutex_unlock(&gate->mu);
}

static void steady_mark_block(struct block* b) {
    unsigned char* p = (unsigned char*)b->ptr;
    p[0] = 0x5Au;
    p[b->size - 1u] = 0xA5u;
}

static int steady_block_ok(const struct block* b) {
    if (!b->ptr || b->size < 2u) return 0;
    const unsigned char* p = (const unsigned char*)b->ptr;
    return p[0] == 0x5Au && p[b->size - 1u] == 0xA5u;
}

static inline uint32_t steady_hash(uint32_t phase, int id) {
    return phase * 2654435761u + (uint32_t)(id + 1) * 2246822519u;
}

static inline uint32_t steady_range(uint32_t x, uint32_t range) {
    return (uint32_t)(((uint64_t)x * (uint64_t)range) >> 32);
}

static inline size_t steady_pick_index(uint32_t phase, size_t live) {
    uint32_t x = (phase >> 8) & 0xFFFFu;
    return (size_t)(((uint64_t)x * (uint64_t)live) >> 16);
}

static const size_t k_steady_multi_sizes[] = {
    16u,    32u,    48u,    64u,    96u,    128u,   192u,   256u,
    384u,   512u,   768u,   1024u,  1536u,  2048u,  3072u,  4096u,
    6144u,  8192u,  12288u, 16384u, 20480u, 24576u, 28672u, 32768u,
};
#define STEADY_MULTI_SIZE_COUNT \
    (sizeof(k_steady_multi_sizes) / sizeof(k_steady_multi_sizes[0]))

static inline size_t steady_schedule_size(int mode, uint32_t phase, int id) {
    uint32_t h = steady_hash(phase, id);
    if (mode == 1) {
        unsigned idx = steady_range(h, (uint32_t)STEADY_MULTI_SIZE_COUNT);
        return k_steady_multi_sizes[idx];
    }
    return (size_t)BENCH_SIZE_MIN + (size_t)steady_range(h, BENCH_SIZE_SPAN);
}

static inline size_t steady_small_size(uint32_t phase, int id) {
    return 16u + (size_t)steady_range(steady_hash(phase, id), 497u);
}

typedef struct __attribute__((aligned(64))) steady_same_arg {
    const alloc_ops* ops;
    int mode;
    int id;
    int nt;
    int live_cap;
    scaling_gate* gate;
    struct block* blocks;
    uint64_t calls;
    uint64_t logical_ops;
    int ok;
} steady_same_arg;

static void* steady_same_worker(void* arg) {
    steady_same_arg* w = (steady_same_arg*)arg;
    w->ok = 1;
    w->calls = 0u;
    w->logical_ops = 0u;
    if (!contention_wait_gate(w->gate)) {
        w->ok = 0;
        return NULL;
    }
    uint64_t deadline = w->gate->deadline_ns;
    uint32_t phase = 0u;
    size_t cap = (size_t)w->live_cap;
    struct block* blocks = w->blocks;
    int ok = 1;

    if (w->mode == 3) {
        static const size_t cache_sizes[8] = {16u,  32u,  64u,  128u,
                                              256u, 512u, 1024u, 4096u};
        while (ok && now_ns() < deadline) {
            size_t size = cache_sizes[(phase++) & 7u];
            size_t live = 0u;
            for (size_t i = 0u; i < BENCH_STEADY_CACHE_BURST; ++i) {
                void* p = w->ops->malloc_fn(size);
                ++w->calls;
                if (!p) {
                    ok = 0;
                    break;
                }
                blocks[live].ptr = p;
                blocks[live].size = size;
                steady_mark_block(&blocks[live]);
                ++live;
                ++w->logical_ops;
            }
            for (size_t i = 0u; i < live; ++i) {
                if (!steady_block_ok(&blocks[i])) ok = 0;
                w->ops->free_fn(blocks[i].ptr);
                ++w->calls;
                ++w->logical_ops;
            }
        }
        w->ok = ok;
        return NULL;
    }

    if (w->mode == 2) {
        size_t live = 0u;
        while (ok && now_ns() < deadline) {
            for (int burst = 0; burst < BENCH_STEADY_SAME_BURST; ++burst) {
                uint32_t p = phase++;
                if (live < cap) {
                    size_t size = steady_schedule_size(0, p, w->id);
                    void* ptr = w->ops->malloc_fn(size);
                    ++w->calls;
                    if (!ptr) {
                        ok = 0;
                        break;
                    }
                    blocks[live].ptr = ptr;
                    blocks[live].size = size;
                    steady_mark_block(&blocks[live]);
                    ++live;
                    ++w->logical_ops;
                } else {
                    size_t idx = steady_pick_index(p, live);
                    if (!steady_block_ok(&blocks[idx])) ok = 0;
                    w->ops->free_fn(blocks[idx].ptr);
                    ++w->calls;
                    blocks[idx] = blocks[--live];
                    size_t size = steady_schedule_size(0, p, w->id);
                    void* ptr = w->ops->malloc_fn(size);
                    ++w->calls;
                    if (!ptr) {
                        ok = 0;
                        break;
                    }
                    blocks[live].ptr = ptr;
                    blocks[live].size = size;
                    steady_mark_block(&blocks[live]);
                    ++live;
                    ++w->logical_ops;
                }
            }
        }
        for (size_t i = 0u; i < live; ++i) {
            if (!steady_block_ok(&blocks[i])) ok = 0;
            w->ops->free_fn(blocks[i].ptr);
            ++w->calls;
            ++w->logical_ops;
        }
        w->ok = ok;
        return NULL;
    }

    size_t live = 0u;
    while (ok && now_ns() < deadline) {
        for (int burst = 0; burst < BENCH_STEADY_SAME_BURST; ++burst) {
            uint32_t p = phase++;
            if (w->mode == 0 && live > 0u && (p & 7u) == 0u) {
                size_t idx = steady_pick_index(p, live);
                if (!steady_block_ok(&blocks[idx])) ok = 0;
                size_t old_size = blocks[idx].size;
                size_t new_size = old_size + 64u;
                if (new_size > 4096u) {
                    new_size = steady_schedule_size(0, phase++, w->id);
                }
                void* q = w->ops->realloc_fn(blocks[idx].ptr, new_size);
                ++w->calls;
                if (!q) {
                    ok = 0;
                    break;
                }
                const unsigned char* qp = (const unsigned char*)q;
                if (qp[0] != 0x5Au ||
                    (new_size >= old_size &&
                     qp[old_size - 1u] != 0xA5u)) {
                    ok = 0;
                }
                blocks[idx].ptr = q;
                blocks[idx].size = new_size;
                steady_mark_block(&blocks[idx]);
                ++w->logical_ops;
                continue;
            }
            int do_free = (live >= cap) ||
                          (live > 0u && (p & 3u) == 0u);
            if (do_free) {
                size_t idx = steady_pick_index(p, live);
                if (!steady_block_ok(&blocks[idx])) ok = 0;
                w->ops->free_fn(blocks[idx].ptr);
                ++w->calls;
                blocks[idx] = blocks[--live];
                ++w->logical_ops;
            } else {
                size_t size = steady_schedule_size(w->mode, p, w->id);
                void* ptr = w->ops->malloc_fn(size);
                ++w->calls;
                if (!ptr) {
                    ok = 0;
                    break;
                }
                blocks[live].ptr = ptr;
                blocks[live].size = size;
                steady_mark_block(&blocks[live]);
                ++live;
                ++w->logical_ops;
            }
        }
    }
    for (size_t i = 0u; i < live; ++i) {
        if (!steady_block_ok(&blocks[i])) ok = 0;
        w->ops->free_fn(blocks[i].ptr);
        ++w->calls;
        ++w->logical_ops;
    }
    w->ok = ok;
    return NULL;
}

static int steady_live_cap_for_mode(int mode) {
    if (mode == 0) return 512;
    if (mode == 1) return 384;
    if (mode == 2) return BENCH_STEADY_MAX_LIVE;
    return (int)BENCH_STEADY_CACHE_BURST;
}

static int steady_run_same_case(const alloc_ops* ops, int mode, int nt,
                                uint64_t duration_ns, uint64_t* calls_out,
                                uint64_t* ops_out, uint64_t* elapsed_out) {
    if (nt < 1) nt = 1;
    if (nt > BENCH_MAX_THREADS) nt = BENCH_MAX_THREADS;
    int live_cap = steady_live_cap_for_mode(mode);
    struct block* blocks = (struct block*)calloc(
        (size_t)nt * (size_t)live_cap, sizeof(struct block));
    pthread_t* tids = (pthread_t*)calloc((size_t)nt, sizeof(pthread_t));
    steady_same_arg* args =
        (steady_same_arg*)bench_calloc_aligned((size_t)nt, sizeof(steady_same_arg));
    if (!blocks || !tids || !args) {
        free(blocks);
        free(tids);
        free(args);
        fprintf(stderr, "out of memory for steady-state phase\n");
        return 0;
    }
    scaling_gate gate;
    if (!steady_gate_init(&gate)) {
        free(blocks);
        free(tids);
        free(args);
        fprintf(stderr, "steady-state gate init failed\n");
        return 0;
    }
    for (int t = 0; t < nt; ++t) {
        args[t].ops = ops;
        args[t].mode = mode;
        args[t].id = t;
        args[t].nt = nt;
        args[t].live_cap = live_cap;
        args[t].gate = &gate;
        args[t].blocks = &blocks[(size_t)t * (size_t)live_cap];
        args[t].calls = 0u;
        args[t].ok = 1;
    }
    int created = 0;
    int create_failed = 0;
    for (int t = 0; t < nt; ++t) {
        if (pthread_create(&tids[t], NULL, steady_same_worker, &args[t]) !=
            0) {
            create_failed = 1;
            break;
        }
        ++created;
    }
    uint64_t t0 = now_ns();
    steady_gate_release(&gate, t0 + duration_ns, create_failed ? 2 : 1);
    for (int t = 0; t < created; ++t) (void)pthread_join(tids[t], NULL);
    uint64_t t1 = now_ns();
    steady_gate_destroy(&gate);
    uint64_t calls = 0u;
    uint64_t logical = 0u;
    int all_ok = !create_failed;
    for (int t = 0; t < nt; ++t) {
        calls += args[t].calls;
        logical += args[t].logical_ops;
        if (args[t].ok != 1) all_ok = 0;
    }
    free(blocks);
    free(tids);
    free(args);
    if (!all_ok) {
        if (create_failed) {
            fprintf(stderr, "steady-state thread creation failed\n");
        } else {
            fprintf(stderr, "steady-state workload failed (threads=%d)\n",
                    nt);
        }
        return 0;
    }
    *calls_out = calls;
    *ops_out = logical;
    *elapsed_out = t1 - t0;
    return 1;
}

typedef struct steady_mpmc_batch {
    uint32_t count;
    struct block items[BENCH_STEADY_MPMC_BATCH];
} steady_mpmc_batch;

typedef struct steady_mpmc_slot {
    _Atomic uint64_t seq;
    steady_mpmc_batch batch;
    unsigned char pad[48];
} steady_mpmc_slot;

_Static_assert(sizeof(steady_mpmc_slot) == 320u, "MPMC slot padding");

typedef struct steady_mpmc_queue {
    steady_mpmc_slot* slots;
    uint64_t mask;
    _Atomic uint64_t enqueue_pos;
    unsigned char pad_enq[56];
    _Atomic uint64_t dequeue_pos;
} steady_mpmc_queue;

static void steady_mpmc_init(steady_mpmc_queue* q, steady_mpmc_slot* slots) {
    q->slots = slots;
    q->mask = (uint64_t)BENCH_STEADY_MPMC_CAP - 1u;
    atomic_init(&q->enqueue_pos, 0u);
    atomic_init(&q->dequeue_pos, 0u);
    for (uint64_t i = 0u; i < (uint64_t)BENCH_STEADY_MPMC_CAP; ++i) {
        atomic_init(&slots[i].seq, i);
    }
}

static int steady_mpmc_enqueue_batch(steady_mpmc_queue* q,
                                     const steady_mpmc_batch* batch) {
    uint64_t pos =
        atomic_load_explicit(&q->enqueue_pos, memory_order_relaxed);
    for (;;) {
        steady_mpmc_slot* slot = &q->slots[pos & q->mask];
        uint64_t seq =
            atomic_load_explicit(&slot->seq, memory_order_acquire);
        int64_t dif = (int64_t)seq - (int64_t)pos;
        if (dif == 0) {
            if (atomic_compare_exchange_weak_explicit(
                    &q->enqueue_pos, &pos, pos + 1u,
                    memory_order_relaxed, memory_order_relaxed)) {
                slot->batch = *batch;
                atomic_store_explicit(&slot->seq, pos + 1u,
                                      memory_order_release);
                return 1;
            }
        } else if (dif < 0) {
            return 0;
        } else {
            pos = atomic_load_explicit(&q->enqueue_pos,
                                       memory_order_relaxed);
        }
    }
}

static int steady_mpmc_dequeue_batch(steady_mpmc_queue* q,
                                     steady_mpmc_batch* out) {
    uint64_t pos =
        atomic_load_explicit(&q->dequeue_pos, memory_order_relaxed);
    for (;;) {
        steady_mpmc_slot* slot = &q->slots[pos & q->mask];
        uint64_t seq =
            atomic_load_explicit(&slot->seq, memory_order_acquire);
        int64_t dif = (int64_t)seq - (int64_t)(pos + 1u);
        if (dif == 0) {
            if (atomic_compare_exchange_weak_explicit(
                    &q->dequeue_pos, &pos, pos + 1u,
                    memory_order_relaxed, memory_order_relaxed)) {
                *out = slot->batch;
                atomic_store_explicit(&slot->seq,
                                      pos + q->mask + 1u,
                                      memory_order_release);
                return 1;
            }
        } else if (dif < 0) {
            return 0;
        } else {
            pos = atomic_load_explicit(&q->dequeue_pos,
                                       memory_order_relaxed);
        }
    }
}

typedef struct __attribute__((aligned(64))) steady_mpmc_arg {
    const alloc_ops* ops;
    steady_mpmc_queue* queue;
    int id;
    int nt;
    int producers;
    int mode;
    int control;
    uint64_t seed;
    scaling_gate* gate;
    _Atomic int* producers_done;
    unsigned char* dummy;
    uint64_t calls;
    uint64_t logical_ops;
    int ok;
} steady_mpmc_arg;

static inline uint32_t steady_mpmc_phase(const steady_mpmc_arg* w) {
    return (uint32_t)(w->id + 1) * 1000003u;
}

static int steady_mpmc_fill_batch(steady_mpmc_arg* w, uint32_t* phase,
                                  steady_mpmc_batch* out) {
    out->count = BENCH_STEADY_MPMC_BATCH;
    for (uint32_t i = 0u; i < (uint32_t)BENCH_STEADY_MPMC_BATCH; ++i) {
        uint32_t p = (*phase)++;
        size_t size = steady_small_size(p, w->id);
        struct block* item = &out->items[i];
        item->size = size;
        if (w->control) {
            unsigned char* d = w->dummy;
            d[(p + i) & 63u] = (unsigned char)(size & 0xFFu);
            d[(p + i * 7u) & 63u] = 0x3Cu;
            item->ptr = (void*)d;
            ++w->logical_ops;
            continue;
        }
        void* mem = w->ops->malloc_fn(size);
        ++w->calls;
        if (!mem) {
            for (uint32_t j = 0u; j < i; ++j) {
                if (out->items[j].ptr) {
                    w->ops->free_fn(out->items[j].ptr);
                    ++w->calls;
                }
                ++w->logical_ops;
            }
            out->count = 0u;
            return 0;
        }
        ((unsigned char*)mem)[0] = 0xC3u;
        ((unsigned char*)mem)[size - 1u] = 0x3Cu;
        item->ptr = mem;
        ++w->logical_ops;
    }
    return 1;
}

static void steady_mpmc_release_batch(steady_mpmc_arg* w,
                                      steady_mpmc_batch* batch) {
    for (uint32_t i = 0u; i < batch->count; ++i) {
        if (!w->control && batch->items[i].ptr) {
            w->ops->free_fn(batch->items[i].ptr);
            ++w->calls;
        }
        ++w->logical_ops;
    }
    batch->count = 0u;
}

static void steady_mpmc_consume_batch(steady_mpmc_arg* w,
                                      const steady_mpmc_batch* batch) {
    for (uint32_t i = 0u; i < batch->count; ++i) {
        struct block b = batch->items[i];
        if (!w->control) {
            const unsigned char* p = (const unsigned char*)b.ptr;
            if (!p || b.size < 2u || p[0] != 0xC3u ||
                p[b.size - 1u] != 0x3Cu) {
                w->ok = 0;
            }
            if (b.ptr) {
                w->ops->free_fn(b.ptr);
            }
            ++w->calls;
        }
        ++w->logical_ops;
    }
}

static void steady_mpmc_serialized(steady_mpmc_arg* w) {
    uint64_t deadline = w->gate->deadline_ns;
    uint32_t phase = steady_mpmc_phase(w);
    unsigned spins = 0u;
    while (w->ok && now_ns() < deadline) {
        for (int b = 0; b < BENCH_STEADY_MPMC_BURST; ++b) {
            steady_mpmc_batch batch;
            if (!steady_mpmc_fill_batch(w, &phase, &batch)) {
                w->ok = 0;
                break;
            }
            int enqueued = 0;
            for (;;) {
                if (steady_mpmc_enqueue_batch(w->queue, &batch)) {
                    enqueued = 1;
                    break;
                }
                steady_backoff(&spins);
            }
            if (!enqueued) {
                steady_mpmc_release_batch(w, &batch);
                w->ok = 0;
                break;
            }
        }
        steady_mpmc_batch out;
        while (steady_mpmc_dequeue_batch(w->queue, &out)) {
            steady_mpmc_consume_batch(w, &out);
        }
    }
}

static void steady_mpmc_producer(steady_mpmc_arg* w) {
    uint64_t deadline = w->gate->deadline_ns;
    uint32_t phase = steady_mpmc_phase(w);
    unsigned spins = 0u;
    uint64_t retries = 0u;
    while (w->ok && now_ns() < deadline) {
        int stop = 0;
        for (int b = 0; b < BENCH_STEADY_MPMC_BURST && !stop; ++b) {
            steady_mpmc_batch batch;
            if (!steady_mpmc_fill_batch(w, &phase, &batch)) {
                w->ok = 0;
                stop = 1;
                break;
            }
            int enqueued = 0;
            for (;;) {
                if (steady_mpmc_enqueue_batch(w->queue, &batch)) {
                    enqueued = 1;
                    break;
                }
                if ((retries & 63u) == 0u && now_ns() >= deadline) break;
                ++retries;
                steady_backoff(&spins);
            }
            if (!enqueued) {
                steady_mpmc_release_batch(w, &batch);
                stop = 1;
                break;
            }
            retries = 0u;
        }
        if (stop) break;
    }
    atomic_fetch_add_explicit(w->producers_done, 1, memory_order_release);
}

static void steady_mpmc_consumer(steady_mpmc_arg* w) {
    unsigned spins = 0u;
    for (;;) {
        int got = 0;
        for (int b = 0; b < BENCH_STEADY_MPMC_BURST; ++b) {
            steady_mpmc_batch batch;
            if (!steady_mpmc_dequeue_batch(w->queue, &batch)) break;
            steady_mpmc_consume_batch(w, &batch);
            got = 1;
        }
        if (got) {
            spins = 0u;
            continue;
        }
        if (atomic_load_explicit(w->producers_done, memory_order_acquire) >=
            w->producers) {
            steady_mpmc_batch batch;
            if (!steady_mpmc_dequeue_batch(w->queue, &batch)) break;
            steady_mpmc_consume_batch(w, &batch);
            continue;
        }
        steady_backoff(&spins);
    }
}

static void* steady_mpmc_worker(void* arg) {
    steady_mpmc_arg* w = (steady_mpmc_arg*)arg;
    w->ok = 1;
    w->calls = 0u;
    w->logical_ops = 0u;
    if (!contention_wait_gate(w->gate)) {
        w->ok = 0;
        return NULL;
    }
    if (w->nt == 1) {
        steady_mpmc_serialized(w);
        return NULL;
    }
    if (w->id < w->producers) {
        steady_mpmc_producer(w);
    } else {
        steady_mpmc_consumer(w);
    }
    return NULL;
}

static void steady_pc_split(int mode, int nt, int* producers, int* consumers,
                            int* serialized) {
    *producers = 0;
    *consumers = 0;
    *serialized = 0;
    if (mode != 4 && mode != 6 && mode != 7) return;
    if (nt <= 1) {
        *producers = 1;
        *consumers = 1;
        *serialized = 1;
        return;
    }
    if (mode == 4) {
        *producers = (nt + 1) / 2;
        *consumers = nt - *producers;
    } else if (mode == 6) {
        *producers = nt - 1;
        *consumers = 1;
    } else {
        *producers = 1;
        *consumers = nt - 1;
    }
}

static int steady_run_mpmc_case(const alloc_ops* ops, int mode, int nt,
                                uint64_t duration_ns, int control,
                                uint64_t* calls_out, uint64_t* ops_out,
                                uint64_t* elapsed_out) {
    if (nt < 1) nt = 1;
    if (nt > BENCH_MAX_THREADS) nt = BENCH_MAX_THREADS;
    steady_mpmc_slot* slots = (steady_mpmc_slot*)calloc(
        (size_t)BENCH_STEADY_MPMC_CAP, sizeof(steady_mpmc_slot));
    unsigned char* dummy = NULL;
    if (control) {
        dummy = (unsigned char*)calloc((size_t)nt * 64u, 1u);
        if (dummy) memset(dummy, 0x5Au, (size_t)nt * 64u);
    }
    pthread_t* tids = (pthread_t*)calloc((size_t)nt, sizeof(pthread_t));
    steady_mpmc_arg* args =
        (steady_mpmc_arg*)bench_calloc_aligned((size_t)nt, sizeof(steady_mpmc_arg));
    if (!slots || (control && !dummy) || !tids || !args) {
        free(slots);
        free(dummy);
        free(tids);
        free(args);
        fprintf(stderr, "out of memory for steady MPMC phase\n");
        return 0;
    }
    steady_mpmc_queue queue;
    steady_mpmc_init(&queue, slots);
    _Atomic int producers_done;
    atomic_init(&producers_done, 0);
    int producers = 1;
    int consumers = 1;
    int serialized = 0;
    steady_pc_split(mode, nt, &producers, &consumers, &serialized);
    (void)consumers;
    (void)serialized;
    scaling_gate gate;
    if (!steady_gate_init(&gate)) {
        free(slots);
        free(dummy);
        free(tids);
        free(args);
        fprintf(stderr, "steady MPMC gate init failed\n");
        return 0;
    }
    for (int t = 0; t < nt; ++t) {
        args[t].ops = ops;
        args[t].queue = &queue;
        args[t].id = t;
        args[t].nt = nt;
        args[t].producers = producers;
        args[t].mode = mode;
        args[t].control = control;
        args[t].gate = &gate;
        args[t].producers_done = &producers_done;
        args[t].dummy = control ? &dummy[(size_t)t * 64u] : NULL;
        args[t].calls = 0u;
        args[t].logical_ops = 0u;
        args[t].ok = 1;
    }
    int created = 0;
    int create_failed = 0;
    for (int t = 0; t < nt; ++t) {
        if (pthread_create(&tids[t], NULL, steady_mpmc_worker, &args[t]) !=
            0) {
            create_failed = 1;
            break;
        }
        ++created;
    }
    uint64_t t0 = now_ns();
    steady_gate_release(&gate, t0 + duration_ns, create_failed ? 2 : 1);
    for (int t = 0; t < created; ++t) (void)pthread_join(tids[t], NULL);
    uint64_t t1 = now_ns();
    steady_gate_destroy(&gate);
    uint64_t calls = 0u;
    uint64_t logical = 0u;
    int all_ok = !create_failed;
    for (int t = 0; t < nt; ++t) {
        calls += args[t].calls;
        logical += args[t].logical_ops;
        if (args[t].ok != 1) all_ok = 0;
    }
    free(slots);
    free(dummy);
    free(tids);
    free(args);
    if (!all_ok) {
        if (create_failed) {
            fprintf(stderr, "steady MPMC thread creation failed\n");
        } else {
            fprintf(stderr,
                    "steady MPMC workload failed (mode=%d threads=%d)\n",
                    mode, nt);
        }
        return 0;
    }
    *calls_out = calls;
    *ops_out = logical;
    *elapsed_out = t1 - t0;
    return 1;
}

typedef struct steady_exchange_shared {
    /* Two slots prevent the fast path's next-iteration store from
       overwriting the value a slower peer has not read yet. */
    _Atomic int continue_flag[2];
} steady_exchange_shared;

typedef struct __attribute__((aligned(64))) steady_exchange_arg {
    const alloc_ops* ops;
    int id;
    int nt;
    int control;
    scaling_gate* gate;
    struct block* blocks; /* nt * 2 * batch */
    unsigned char* touch; /* control: nt * 2 * batch * 8 */
    pthread_barrier_t* barrier;
    steady_exchange_shared* shared;
    uint64_t calls;
    uint64_t logical_ops;
    int ok;
} steady_exchange_arg;

static struct block* steady_exchange_blocks(steady_exchange_arg* w, int tid,
                                            int buf) {
    size_t batch = (size_t)BENCH_STEADY_EXCHANGE_BATCH;
    return &w->blocks[((size_t)tid * 2u + (size_t)buf) * batch];
}

static unsigned char* steady_exchange_touch(steady_exchange_arg* w, int tid,
                                            int buf) {
    size_t span =
        (size_t)BENCH_STEADY_EXCHANGE_BATCH * 8u;
    return &w->touch[((size_t)tid * 2u + (size_t)buf) * span];
}

static void steady_exchange_alloc_range(steady_exchange_arg* w,
                                        struct block* mine,
                                        unsigned char* touch,
                                        uint32_t* phase) {
    const size_t batch = (size_t)BENCH_STEADY_EXCHANGE_BATCH;
    for (size_t i = 0u; i < batch; ++i) {
        uint32_t p = (*phase)++;
        size_t size = steady_small_size(p, w->id);
        if (w->control) {
            touch[i * 8u] = (unsigned char)(size & 0xFFu);
            ++w->logical_ops;
            continue;
        }
        void* mem = w->ops->malloc_fn(size);
        ++w->calls;
        if (mem) {
            ((unsigned char*)mem)[0] = 0xC3u;
            ((unsigned char*)mem)[size - 1u] = 0x3Cu;
            mine[i].ptr = mem;
            mine[i].size = size;
        } else {
            mine[i].ptr = NULL;
            mine[i].size = 0u;
            w->ok = 0;
        }
        ++w->logical_ops;
    }
}

static void steady_exchange_free_range(steady_exchange_arg* w,
                                       struct block* next,
                                       unsigned char* touch) {
    const size_t batch = (size_t)BENCH_STEADY_EXCHANGE_BATCH;
    for (size_t i = 0u; i < batch; ++i) {
        if (w->control) {
            touch[i * 8u] ^= 0x5Au;
            ++w->logical_ops;
            continue;
        }
        struct block b = next[i];
        if (b.ptr) {
            const unsigned char* p = (const unsigned char*)b.ptr;
            if (b.size < 2u || p[0] != 0xC3u ||
                p[b.size - 1u] != 0x3Cu) {
                w->ok = 0;
            }
            w->ops->free_fn(b.ptr);
            ++w->calls;
        }
        next[i].ptr = NULL;
        next[i].size = 0u;
        ++w->logical_ops;
    }
}

static void* steady_exchange_worker(void* arg) {
    steady_exchange_arg* w = (steady_exchange_arg*)arg;
    w->ok = 1;
    w->calls = 0u;
    w->logical_ops = 0u;
    if (!contention_wait_gate(w->gate)) {
        w->ok = 0;
        return NULL;
    }
    uint64_t deadline = w->gate->deadline_ns;
    int nt = w->nt > 0 ? w->nt : 1;
    int neighbor = (w->id + 1) % nt;
    uint32_t phase = (uint32_t)(w->id + 1) * 1000003u;
    int cur = 0;

    steady_exchange_alloc_range(
        w, steady_exchange_blocks(w, w->id, cur),
        w->control ? steady_exchange_touch(w, w->id, cur) : NULL, &phase);
    (void)pthread_barrier_wait(w->barrier);

    for (;;) {
        int other = cur ^ 1;
        steady_exchange_free_range(
            w, steady_exchange_blocks(w, neighbor, cur),
            w->control ? steady_exchange_touch(w, neighbor, cur) : NULL);
        steady_exchange_alloc_range(
            w, steady_exchange_blocks(w, w->id, other),
            w->control ? steady_exchange_touch(w, w->id, other) : NULL,
            &phase);
        if (w->id == 0) {
            int cont = now_ns() < deadline ? 1 : 0;
            atomic_store_explicit(&w->shared->continue_flag[cur], cont,
                                  memory_order_release);
        }
        (void)pthread_barrier_wait(w->barrier);
        int cont = atomic_load_explicit(&w->shared->continue_flag[cur],
                                        memory_order_acquire);
        cur = other;
        if (!cont) break;
    }

    steady_exchange_free_range(
        w, steady_exchange_blocks(w, neighbor, cur),
        w->control ? steady_exchange_touch(w, neighbor, cur) : NULL);
    return NULL;
}

static int steady_run_exchange_case(const alloc_ops* ops, int nt,
                                    uint64_t duration_ns, int control,
                                    uint64_t* calls_out, uint64_t* ops_out,
                                    uint64_t* elapsed_out) {
    if (nt < 1) nt = 1;
    if (nt > BENCH_MAX_THREADS) nt = BENCH_MAX_THREADS;
    size_t batch = (size_t)BENCH_STEADY_EXCHANGE_BATCH;
    struct block* blocks = NULL;
    unsigned char* touch = NULL;
    if (control) {
        touch = (unsigned char*)calloc((size_t)nt * 2u * batch * 8u, 1u);
    } else {
        blocks = (struct block*)calloc((size_t)nt * 2u * batch,
                                       sizeof(struct block));
    }
    pthread_t* tids = (pthread_t*)calloc((size_t)nt, sizeof(pthread_t));
    steady_exchange_arg* args = (steady_exchange_arg*)bench_calloc_aligned(
        (size_t)nt, sizeof(steady_exchange_arg));
    pthread_barrier_t barrier;
    int barrier_ok = pthread_barrier_init(&barrier, NULL, (unsigned)nt) == 0;
    if ((control && !touch) || (!control && !blocks) || !tids || !args ||
        !barrier_ok) {
        if (barrier_ok) pthread_barrier_destroy(&barrier);
        free(blocks);
        free(touch);
        free(tids);
        free(args);
        fprintf(stderr, "out of memory/init failure for steady exchange\n");
        return 0;
    }
    steady_exchange_shared shared;
    atomic_init(&shared.continue_flag[0], 1);
    atomic_init(&shared.continue_flag[1], 1);
    scaling_gate gate;
    if (!steady_gate_init(&gate)) {
        pthread_barrier_destroy(&barrier);
        free(blocks);
        free(touch);
        free(tids);
        free(args);
        fprintf(stderr, "steady exchange gate init failed\n");
        return 0;
    }
    for (int t = 0; t < nt; ++t) {
        args[t].ops = ops;
        args[t].id = t;
        args[t].nt = nt;
        args[t].control = control;
        args[t].gate = &gate;
        args[t].blocks = blocks;
        args[t].touch = touch;
        args[t].barrier = &barrier;
        args[t].shared = &shared;
        args[t].calls = 0u;
        args[t].logical_ops = 0u;
        args[t].ok = 1;
    }
    int created = 0;
    int create_failed = 0;
    for (int t = 0; t < nt; ++t) {
        if (pthread_create(&tids[t], NULL, steady_exchange_worker,
                           &args[t]) != 0) {
            create_failed = 1;
            break;
        }
        ++created;
    }
    uint64_t t0 = now_ns();
    steady_gate_release(&gate, t0 + duration_ns, create_failed ? 2 : 1);
    for (int t = 0; t < created; ++t) (void)pthread_join(tids[t], NULL);
    uint64_t t1 = now_ns();
    steady_gate_destroy(&gate);
    pthread_barrier_destroy(&barrier);
    uint64_t calls = 0u;
    uint64_t logical = 0u;
    int all_ok = !create_failed;
    for (int t = 0; t < nt; ++t) {
        calls += args[t].calls;
        logical += args[t].logical_ops;
        if (args[t].ok != 1) all_ok = 0;
    }
    free(blocks);
    free(touch);
    free(tids);
    free(args);
    if (!all_ok) {
        if (create_failed) {
            fprintf(stderr, "steady exchange thread creation failed\n");
        } else {
            fprintf(stderr,
                    "steady exchange workload failed (threads=%d)\n", nt);
        }
        return 0;
    }
    *calls_out = calls;
    *ops_out = logical;
    *elapsed_out = t1 - t0;
    return 1;
}

static int steady_run_churn_case(const alloc_ops* ops, int nt,
                                 uint64_t duration_ns, uint64_t* calls_out,
                                 uint64_t* ops_out, uint64_t* elapsed_out) {
    if (nt < 1) nt = 1;
    if (nt > BENCH_MAX_THREADS) nt = BENCH_MAX_THREADS;
    long chunk = BENCH_STEADY_CHURN_CHUNK;
    struct block* blocks = (struct block*)calloc(
        (size_t)nt * (size_t)chunk, sizeof(struct block));
    pthread_t* tids = (pthread_t*)calloc((size_t)nt, sizeof(pthread_t));
    churn_wave_arg* args =
        (churn_wave_arg*)bench_calloc_aligned((size_t)nt, sizeof(churn_wave_arg));
    pthread_barrier_t barrier;
    int barrier_ok = pthread_barrier_init(&barrier, NULL, (unsigned)nt) == 0;
    if (!blocks || !tids || !args || !barrier_ok) {
        if (barrier_ok) pthread_barrier_destroy(&barrier);
        free(blocks);
        free(tids);
        free(args);
        fprintf(stderr, "out of memory/init failure for steady churn\n");
        return 0;
    }
    scaling_gate gate;
    if (!steady_gate_init(&gate)) {
        pthread_barrier_destroy(&barrier);
        free(blocks);
        free(tids);
        free(args);
        fprintf(stderr, "steady churn gate init failed\n");
        return 0;
    }
    uint64_t calls = 0u;
    uint64_t logical = 0u;
    int all_ok = 1;
    uint64_t waves = 0u;
    uint64_t t0 = now_ns();
    uint64_t deadline = t0 + duration_ns;
    while (now_ns() < deadline) {
        pthread_mutex_lock(&gate.mu);
        gate.start = 0;
        pthread_mutex_unlock(&gate.mu);
        for (int t = 0; t < nt; ++t) {
            args[t].ops = ops;
            args[t].chunk = chunk;
            args[t].capacity = chunk;
            uint64_t seed =
                BENCH_WORKLOAD_SEED ^
                ((uint64_t)(t + 1) * 0x9e3779b97f4a7c15ULL) ^
                ((waves + 1u) * 0xd1b54a32d192ed03ULL) ^
                (8ULL << 32);
            if (seed == 0u) seed = 1u;
            args[t].seed = seed;
            args[t].id = t;
            args[t].threads = nt;
            args[t].blocks = blocks;
            args[t].barrier = &barrier;
            args[t].gate = &gate;
            args[t].calls = 0u;
            args[t].ok = 1;
        }
        int created = 0;
        int create_failed = 0;
        for (int t = 0; t < nt; ++t) {
            if (pthread_create(&tids[t], NULL, churn_wave_worker,
                               &args[t]) != 0) {
                create_failed = 1;
                break;
            }
            ++created;
        }
        steady_gate_release(&gate, deadline, create_failed ? 2 : 1);
        for (int t = 0; t < created; ++t) {
            (void)pthread_join(tids[t], NULL);
        }
        if (create_failed) {
            all_ok = 0;
            break;
        }
        for (int t = 0; t < nt; ++t) {
            calls += args[t].calls;
            if (args[t].ok != 1) all_ok = 0;
        }
        logical += (uint64_t)nt * (uint64_t)chunk * 2u;
        ++waves;
    }
    uint64_t t1 = now_ns();
    steady_gate_destroy(&gate);
    pthread_barrier_destroy(&barrier);
    free(blocks);
    free(tids);
    free(args);
    if (!all_ok) {
        fprintf(stderr, "steady churn workload failed (threads=%d)\n", nt);
        return 0;
    }
    *calls_out = calls;
    *ops_out = logical;
    *elapsed_out = t1 - t0;
    return 1;
}

typedef struct __attribute__((aligned(64))) steady_control_same_arg {
    int id;
    scaling_gate* gate;
    unsigned char* scratch;
    uint64_t ops;
} steady_control_same_arg;

static void* steady_control_same_worker(void* arg) {
    steady_control_same_arg* w = (steady_control_same_arg*)arg;
    w->ops = 0u;
    if (!contention_wait_gate(w->gate)) return NULL;
    uint64_t deadline = w->gate->deadline_ns;
    unsigned char* scratch = w->scratch;
    uint32_t phase = 0u;
    size_t live = 0u;
    while (now_ns() < deadline) {
        for (int burst = 0; burst < BENCH_STEADY_SAME_BURST; ++burst) {
            uint32_t p = phase++;
            size_t size = steady_schedule_size(0, p, w->id);
            if (live == 0u || (p & 3u) == 0u) {
                if (live > 0u) --live;
            } else if (live < 384u) {
                ++live;
            }
            size_t slot = (size_t)(p & 15u);
            scratch[slot * 64u] = (unsigned char)(size & 0xFFu);
            scratch[slot * 64u + (size & 63u)] =
                (unsigned char)((size >> 8) & 0xFFu);
            ++w->ops;
        }
    }
    return NULL;
}

static int steady_run_control_same(int nt, uint64_t duration_ns,
                                   uint64_t* ops_out,
                                   uint64_t* elapsed_out) {
    if (nt < 1) nt = 1;
    if (nt > BENCH_MAX_THREADS) nt = BENCH_MAX_THREADS;
    unsigned char* scratch =
        (unsigned char*)calloc((size_t)nt * 16u * 64u, 1u);
    pthread_t* tids = (pthread_t*)calloc((size_t)nt, sizeof(pthread_t));
    steady_control_same_arg* args = (steady_control_same_arg*)bench_calloc_aligned(
        (size_t)nt, sizeof(steady_control_same_arg));
    if (!scratch || !tids || !args) {
        free(scratch);
        free(tids);
        free(args);
        fprintf(stderr, "out of memory for harness control\n");
        return 0;
    }
    scaling_gate gate;
    if (!steady_gate_init(&gate)) {
        free(scratch);
        free(tids);
        free(args);
        fprintf(stderr, "harness control gate init failed\n");
        return 0;
    }
    for (int t = 0; t < nt; ++t) {
        args[t].id = t;
        args[t].gate = &gate;
        args[t].scratch = &scratch[(size_t)t * 16u * 64u];
        args[t].ops = 0u;
    }
    int created = 0;
    int create_failed = 0;
    for (int t = 0; t < nt; ++t) {
        if (pthread_create(&tids[t], NULL, steady_control_same_worker,
                           &args[t]) != 0) {
            create_failed = 1;
            break;
        }
        ++created;
    }
    uint64_t t0 = now_ns();
    steady_gate_release(&gate, t0 + duration_ns, create_failed ? 2 : 1);
    for (int t = 0; t < created; ++t) (void)pthread_join(tids[t], NULL);
    uint64_t t1 = now_ns();
    steady_gate_destroy(&gate);
    uint64_t ops = 0u;
    for (int t = 0; t < nt; ++t) ops += args[t].ops;
    free(scratch);
    free(tids);
    free(args);
    if (create_failed) {
        fprintf(stderr, "harness control thread creation failed\n");
        return 0;
    }
    *ops_out = ops;
    *elapsed_out = t1 - t0;
    return 1;
}

typedef struct __attribute__((aligned(64))) steady_control_churn_arg {
    scaling_gate* gate;
    pthread_barrier_t* barrier;
    int ok;
} steady_control_churn_arg;

static void* steady_control_churn_worker(void* arg) {
    steady_control_churn_arg* w = (steady_control_churn_arg*)arg;
    w->ok = 1;
    if (!contention_wait_gate(w->gate)) {
        w->ok = 0;
        return NULL;
    }
    (void)pthread_barrier_wait(w->barrier);
    return NULL;
}

static int steady_run_control_churn(int nt, uint64_t duration_ns,
                                    uint64_t* ops_out,
                                    uint64_t* elapsed_out) {
    if (nt < 1) nt = 1;
    if (nt > BENCH_MAX_THREADS) nt = BENCH_MAX_THREADS;
    pthread_t* tids = (pthread_t*)calloc((size_t)nt, sizeof(pthread_t));
    steady_control_churn_arg* args = (steady_control_churn_arg*)bench_calloc_aligned(
        (size_t)nt, sizeof(steady_control_churn_arg));
    pthread_barrier_t barrier;
    int barrier_ok = pthread_barrier_init(&barrier, NULL, (unsigned)nt) == 0;
    if (!tids || !args || !barrier_ok) {
        if (barrier_ok) pthread_barrier_destroy(&barrier);
        free(tids);
        free(args);
        fprintf(stderr, "out of memory/init failure for churn control\n");
        return 0;
    }
    scaling_gate gate;
    if (!steady_gate_init(&gate)) {
        pthread_barrier_destroy(&barrier);
        free(tids);
        free(args);
        fprintf(stderr, "churn control gate init failed\n");
        return 0;
    }
    uint64_t ops = 0u;
    uint64_t t0 = now_ns();
    uint64_t deadline = t0 + duration_ns;
    while (now_ns() < deadline) {
        pthread_mutex_lock(&gate.mu);
        gate.start = 0;
        pthread_mutex_unlock(&gate.mu);
        for (int t = 0; t < nt; ++t) {
            args[t].gate = &gate;
            args[t].barrier = &barrier;
            args[t].ok = 1;
        }
        int created = 0;
        int create_failed = 0;
        for (int t = 0; t < nt; ++t) {
            if (pthread_create(&tids[t], NULL, steady_control_churn_worker,
                               &args[t]) != 0) {
                create_failed = 1;
                break;
            }
            ++created;
        }
        steady_gate_release(&gate, deadline, create_failed ? 2 : 1);
        for (int t = 0; t < created; ++t) {
            (void)pthread_join(tids[t], NULL);
        }
        if (create_failed) {
            steady_gate_destroy(&gate);
            pthread_barrier_destroy(&barrier);
            free(tids);
            free(args);
            fprintf(stderr, "churn control thread creation failed\n");
            return 0;
        }
        ops += (uint64_t)nt;
    }
    uint64_t t1 = now_ns();
    steady_gate_destroy(&gate);
    pthread_barrier_destroy(&barrier);
    free(tids);
    free(args);
    *ops_out = ops;
    *elapsed_out = t1 - t0;
    return 1;
}

static int execute_steady(const loaded_alloc* alloc,
                          const steady_config* cfg, result_set* rs) {
    for (unsigned mode = 0u; mode < BENCH_STEADY_WORKLOADS; ++mode) {
        if ((cfg->workload_mask & (1u << mode)) == 0u) continue;
        for (int m = 0; m < cfg->thread_count; ++m) {
            int nt = cfg->thread_counts[m];
            if (nt < 1) nt = 1;
            if (nt > BENCH_MAX_THREADS) nt = BENCH_MAX_THREADS;
            int producers = 0, consumers = 0, serialized = 0;
            steady_pc_split((int)mode, nt, &producers, &consumers,
                            &serialized);
            uint64_t calls = 0u, ops = 0u, elapsed = 0u;
            int ok = 1;
            if (cfg->warmup_ms > 0) {
                uint64_t wns = steady_ms_to_ns(cfg->warmup_ms);
                switch (mode) {
                case 0u:
                case 1u:
                case 2u:
                case 3u:
                    ok = steady_run_same_case(&alloc->ops, (int)mode, nt,
                                              wns, &calls, &ops, &elapsed);
                    break;
                case 4u:
                case 6u:
                case 7u:
                    ok = steady_run_mpmc_case(&alloc->ops, (int)mode, nt,
                                              wns, 0, &calls, &ops,
                                              &elapsed);
                    break;
                case 5u:
                    ok = steady_run_exchange_case(&alloc->ops, nt, wns, 0,
                                                  &calls, &ops, &elapsed);
                    break;
                default:
                    ok = steady_run_churn_case(&alloc->ops, nt, wns, &calls,
                                               &ops, &elapsed);
                    break;
                }
                if (!ok) {
                    fprintf(stderr,
                            "steady warm-up failed (%s threads=%d)\n",
                            k_steady_workload_names[mode], nt);
                    return 0;
                }
            }
            uint64_t dns = steady_ms_to_ns(cfg->duration_ms);
            switch (mode) {
            case 0u:
            case 1u:
            case 2u:
            case 3u:
                ok = steady_run_same_case(&alloc->ops, (int)mode, nt, dns,
                                          &calls, &ops, &elapsed);
                break;
            case 4u:
            case 6u:
            case 7u:
                ok = steady_run_mpmc_case(&alloc->ops, (int)mode, nt, dns, 0,
                                          &calls, &ops, &elapsed);
                break;
            case 5u:
                ok = steady_run_exchange_case(&alloc->ops, nt, dns, 0,
                                              &calls, &ops, &elapsed);
                break;
            default:
                ok = steady_run_churn_case(&alloc->ops, nt, dns, &calls,
                                           &ops, &elapsed);
                break;
            }
            if (!ok) {
                fprintf(stderr, "steady workload failed (%s threads=%d)\n",
                        k_steady_workload_names[mode], nt);
                return 0;
            }
            steady_summary* s = &rs->steady[mode][m];
            memset(s, 0, sizeof(*s));
            s->threads = nt;
            s->mode = (int)mode;
            (void)snprintf(s->workload, sizeof(s->workload), "%s",
                           k_steady_workload_names[mode]);
            s->producers = producers;
            s->consumers = consumers;
            s->serialized_single_thread = serialized;
            s->warmup_ms = cfg->warmup_ms;
            s->duration_ms = cfg->duration_ms;
            s->total_allocator_calls = calls;
            s->logical_ops = ops;
            s->elapsed_ns = elapsed;
            double elapsed_s = (double)elapsed / 1000000000.0;
            s->allocator_calls_per_sec =
                elapsed_s > 0.0 ? (double)calls / elapsed_s : 0.0;
            s->logical_ops_per_sec =
                elapsed_s > 0.0 ? (double)ops / elapsed_s : 0.0;
            s->ns_per_allocator_call =
                calls ? (double)elapsed / (double)calls : 0.0;
        }
    }
    for (unsigned mode = 0u; mode < BENCH_STEADY_WORKLOADS; ++mode) {
        if ((cfg->workload_mask & (1u << mode)) == 0u) continue;
        double baseline = 0.0;
        for (int m = 0; m < cfg->thread_count; ++m) {
            if (rs->steady[mode][m].threads == 1) {
                baseline =
                    rs->steady[mode][m].allocator_calls_per_sec;
                break;
            }
        }
        for (int m = 0; m < cfg->thread_count; ++m) {
            steady_summary* s = &rs->steady[mode][m];
            if (baseline > 0.0) {
                s->scaling_vs_1_thread =
                    s->allocator_calls_per_sec / baseline;
            }
            s->scaling_efficiency =
                s->threads > 0
                    ? s->scaling_vs_1_thread / (double)s->threads
                    : 0.0;
        }
    }
    if (rs->has_velocity) {
        (void)velocity_alloc_flush_thread_cache();
        velocity_alloc_snapshot snap;
        if (!velocity_snapshot(&snap)) {
            fprintf(stderr, "steady velocity snapshot failed\n");
            return 0;
        }
        velocity_alloc_verify_report rep;
        memset(&rep, 0, sizeof(rep));
        velocity_alloc_status st =
            velocity_alloc_verify(&rep, sizeof(rep));
        if (st != VELOCITY_ALLOC_OK || rep.ok != 1u) {
            fprintf(stderr, "steady velocity verify failed: %s\n",
                    rep.message);
            return 0;
        }
        rs->steady_snapshot = snap;
        if (snap.live_allocations != 0u || snap.bytes_live != 0u ||
            snap.cached_blocks != 0u || snap.slabs_current != 0u) {
            fprintf(stderr,
                    "steady state leak/reclamation check failed: "
                    "live=%" PRIu64 " bytes=%" PRIu64 " cached=%" PRIu64
                    " slabs=%" PRIu64 "\n",
                    snap.live_allocations, snap.bytes_live,
                    snap.cached_blocks, snap.slabs_current);
            return 0;
        }
    } else {
        memset(&rs->steady_snapshot, 0, sizeof(rs->steady_snapshot));
    }
    rs->steady_verify_ok = 1;
    return 1;
}

static int execute_harness_controls(const steady_config* cfg,
                                    result_set* rs) {
    uint64_t dns = steady_ms_to_ns(cfg->control_ms);
    for (unsigned c = 0u; c < BENCH_HARNESS_CONTROLS; ++c) {
        for (int m = 0; m < cfg->thread_count; ++m) {
            int nt = cfg->thread_counts[m];
            if (nt < 1) nt = 1;
            if (nt > BENCH_MAX_THREADS) nt = BENCH_MAX_THREADS;
            uint64_t calls = 0u, ops = 0u, elapsed = 0u;
            int ok = 1;
            switch (c) {
            case 0u:
                ok = steady_run_control_same(nt, dns, &ops, &elapsed);
                break;
            case 1u:
                ok = steady_run_mpmc_case(NULL, 4, nt, dns, 1, &calls, &ops,
                                          &elapsed);
                break;
            case 2u:
                ok = steady_run_exchange_case(NULL, nt, dns, 1, &calls,
                                              &ops, &elapsed);
                break;
            default:
                ok = steady_run_control_churn(nt, dns, &ops, &elapsed);
                break;
            }
            if (!ok) {
                fprintf(stderr,
                        "harness control failed (%s threads=%d)\n",
                        k_harness_control_names[c], nt);
                return 0;
            }
            harness_control_summary* hc = &rs->control[c][m];
            memset(hc, 0, sizeof(*hc));
            (void)snprintf(hc->name, sizeof(hc->name), "%s",
                           k_harness_control_names[c]);
            hc->threads = nt;
            hc->duration_ms = cfg->control_ms;
            hc->coordination_ops = ops;
            hc->elapsed_ns = elapsed;
            double elapsed_s = (double)elapsed / 1000000000.0;
            hc->coordination_ops_per_sec =
                elapsed_s > 0.0 ? (double)ops / elapsed_s : 0.0;
            hc->ns_per_coordination_op =
                ops ? (double)elapsed / (double)ops : 0.0;
        }
    }
    return 1;
}

static void print_json_string(const char* s) {
    putchar('"');
    if (!s) s = "";
    for (const unsigned char* p = (const unsigned char*)s; *p; ++p) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') {
            putchar('\\');
            putchar((int)c);
        } else if (c == '\n') {
            fputs("\\n", stdout);
        } else if (c == '\r') {
            fputs("\\r", stdout);
        } else if (c == '\t') {
            fputs("\\t", stdout);
        } else if (c < 0x20u) {
            printf("\\u%04x", (unsigned)c);
        } else {
            putchar((int)c);
        }
    }
    putchar('"');
}

static void print_latency_json(const latency_summary* s) {
    printf("{\"count\": %zu, \"p50\": %" PRIu64 ", \"p95\": %" PRIu64
           ", \"p99\": %" PRIu64 ", \"min\": %" PRIu64
           ", \"max\": %" PRIu64 ", \"mean_ns\": %.3f}",
           s->count, s->p50, s->p95, s->p99, s->min_ns, s->max_ns,
           s->mean_ns);
}

static void print_timer_json(const latency_summary* s) {
    printf("{\"p50\": %" PRIu64 ", \"p95\": %" PRIu64 ", \"p99\": %" PRIu64
           "}",
           s->p50, s->p95, s->p99);
}

static void print_throughput_json(const throughput_summary* t) {
    printf("{\"logical_ops\": %ld, \"allocator_calls\": %" PRIu64
           ", \"elapsed_ns\": %" PRIu64
           ", \"logical_ops_per_sec\": %.3f"
           ", \"allocator_calls_per_sec\": %.3f"
           ", \"ns_per_allocator_call\": %.3f}",
           t->logical_ops, t->allocator_calls, t->elapsed_ns,
           t->logical_ops_per_sec, t->allocator_calls_per_sec,
           t->ns_per_allocator_call);
}

static void print_fragmentation_json(const frag_summary* f) {
    printf("{\"frag_blocks\": %ld"
           ", \"requested_bytes\": %" PRIu64
           ", \"usable_bytes\": %" PRIu64
           ", \"usable_overhead_ratio\": %.6f"
           ", \"rss_before_kb\": %" PRIu64
           ", \"rss_at_peak_kb\": %" PRIu64
           ", \"rss_after_free_kb\": %" PRIu64
           ", \"peak_rss_kb\": %" PRIu64
           ", \"peak_rss_final_kb\": %" PRIu64 "}",
           f->frag_blocks, f->requested_bytes, f->usable_bytes,
           f->usable_overhead_ratio, f->rss_before_kb, f->rss_at_peak_kb,
           f->rss_after_free_kb, f->peak_rss_kb, f->peak_rss_final_kb);
}

static void print_reclamation_json(const frag_summary* f) {
    if (!f->has_velocity) {
        printf("{\"supported\": false"
               ", \"partial_decommit_supported\": false"
               ", \"partial_decommit_bytes\": 0}");
        return;
    }
    printf("{\"supported\": true"
           ", \"slabs_before\": %" PRIu64
           ", \"slabs_at_peak\": %" PRIu64
           ", \"slabs_after_free\": %" PRIu64
           ", \"slab_bytes_before\": %" PRIu64
           ", \"slab_bytes_at_peak\": %" PRIu64
           ", \"slab_bytes_after_free\": %" PRIu64
           ", \"slab_bytes_allocated\": %" PRIu64
           ", \"slabs_reclaimed_phase\": %" PRIu64
           ", \"slab_bytes_reclaimed_phase\": %" PRIu64
           ", \"cached_blocks_before\": %" PRIu64
           ", \"cached_blocks_at_peak\": %" PRIu64
           ", \"cached_blocks_after_free\": %" PRIu64
           ", \"mapped_bytes_before\": %" PRIu64
           ", \"mapped_bytes_at_peak\": %" PRIu64
           ", \"mapped_bytes_after_free\": %" PRIu64
           ", \"retained_bytes_after_free\": %" PRIu64
           ", \"slab_reclamation_ratio\": %.6f"
           ", \"slab_retention_ratio\": %.6f"
           ", \"partial_decommit_supported\": false"
           ", \"partial_decommit_bytes\": 0}",
           f->slabs_before, f->slabs_at_peak, f->slabs_after_free,
           f->slab_bytes_before, f->slab_bytes_at_peak,
           f->slab_bytes_after_free, f->slab_bytes_allocated,
           f->slabs_reclaimed_phase, f->slab_bytes_reclaimed_phase,
           f->cached_blocks_before, f->cached_blocks_at_peak,
           f->cached_blocks_after_free, f->mapped_bytes_before,
           f->mapped_bytes_at_peak, f->mapped_bytes_after_free,
           f->retained_bytes_after_free, f->slab_reclamation_ratio,
           f->slab_retention_ratio);
}

static void print_velocity_stats_json(const velocity_alloc_snapshot* s) {
    printf("{\"alloc_calls\": %" PRIu64 ", \"calloc_calls\": %" PRIu64
           ", \"realloc_calls\": %" PRIu64
           ", \"aligned_alloc_calls\": %" PRIu64
           ", \"free_calls\": %" PRIu64
           ", \"failures\": %" PRIu64
           ", \"invalid_frees\": %" PRIu64
           ", \"live_allocations\": %" PRIu64
           ", \"bytes_live\": %" PRIu64
           ", \"bytes_usable_live\": %" PRIu64
           ", \"bytes_live_peak\": %" PRIu64
           ", \"small_allocations\": %" PRIu64
           ", \"large_allocations\": %" PRIu64
           ", \"slabs_mapped\": %" PRIu64
           ", \"slabs_reclaimed_total\": %" PRIu64
           ", \"large_mappings\": %" PRIu64
           ", \"mapped_bytes_current\": %" PRIu64
           ", \"mapped_bytes_peak\": %" PRIu64 "}",
           s->alloc_calls, s->calloc_calls, s->realloc_calls,
           s->aligned_alloc_calls, s->free_calls, s->failures,
           s->invalid_frees, s->live_allocations, s->bytes_live,
           s->bytes_usable_live, s->bytes_live_peak, s->small_allocations,
           s->large_allocations, s->slabs_mapped_total,
           s->slabs_reclaimed_total, s->large_mappings_total,
           s->mapped_bytes_current, s->mapped_bytes_peak);
}

static void print_velocity_snapshot_json(const velocity_alloc_snapshot* s) {
    printf("{\"live_allocations\": %" PRIu64
           ", \"bytes_live\": %" PRIu64
           ", \"bytes_usable_live\": %" PRIu64
           ", \"cached_blocks\": %" PRIu64
           ", \"cached_bytes\": %" PRIu64
           ", \"retained_bytes_current\": %" PRIu64
           ", \"slabs_current\": %" PRIu64
           ", \"slabs_mapped_total\": %" PRIu64
           ", \"slabs_reclaimed_total\": %" PRIu64
           ", \"slab_bytes_current\": %" PRIu64
           ", \"slab_bytes_mapped_total\": %" PRIu64
           ", \"slab_bytes_reclaimed_total\": %" PRIu64
           ", \"large_mappings_current\": %" PRIu64
           ", \"mapped_bytes_current\": %" PRIu64
           ", \"mapped_bytes_peak\": %" PRIu64
           ", \"reclaimed_bytes_total\": %" PRIu64
           ", \"fragmentation_overhead_bytes\": %" PRIu64
           ", \"fragmentation_ratio_ppm\": %" PRIu64
           ", \"retained_ratio_ppm\": %" PRIu64 "}",
           s->live_allocations, s->bytes_live, s->bytes_usable_live,
           s->cached_blocks, s->cached_bytes, s->retained_bytes_current,
           s->slabs_current, s->slabs_mapped_total, s->slabs_reclaimed_total,
           s->slab_bytes_current, s->slab_bytes_mapped_total,
           s->slab_bytes_reclaimed_total, s->large_mappings_current,
           s->mapped_bytes_current, s->mapped_bytes_peak,
           s->reclaimed_bytes_total, s->fragmentation_overhead_bytes,
           s->fragmentation_ratio_ppm, s->retained_ratio_ppm);
}

static void print_run_json(const result_set* rs, const run_result* r,
                           int run_index) {
    printf("    {\n");
    printf("      \"run\": %d,\n", run_index);
    printf("      \"timer_overhead_ns\": ");
    print_timer_json(&r->timer_l);
    printf(",\n      \"latency_ns\": {\n");
    printf("        \"malloc\": ");
    print_latency_json(&r->malloc_l);
    printf(",\n        \"free\": ");
    print_latency_json(&r->free_l);
    printf(",\n        \"realloc\": ");
    print_latency_json(&r->realloc_l);
    printf("\n      },\n      \"throughput\": ");
    print_throughput_json(&r->throughput);
    printf(",\n      \"fragmentation\": ");
    print_fragmentation_json(&r->frag);
    printf(",\n      \"reclamation\": ");
    print_reclamation_json(&r->frag);
    if (r->has_velocity) {
        printf(",\n      \"velocity_final_snapshot\": ");
        print_velocity_snapshot_json(&r->velocity_end);
    }
    printf(",\n      \"verify_ok\": %s\n    }", r->verify_ok ? "true" : "false");
    (void)rs;
}

static void print_steady_state_json(const result_set* rs) {
    printf("  \"steady_state\": {\n");
    printf("    \"enabled\": %s,\n",
           rs->steady_enabled ? "true" : "false");
    printf("    \"duration_ms\": %d,\n", rs->steady_duration_ms);
    printf("    \"warmup_ms\": %d,\n", rs->steady_warmup_ms);
    printf("    \"control_ms\": %d,\n", rs->control_duration_ms);
    int selected_workloads = 0;
    if (rs->steady_enabled) {
        for (unsigned mode = 0u; mode < BENCH_STEADY_WORKLOADS; ++mode) {
            if ((rs->steady_workload_mask & (1u << mode)) != 0u) {
                ++selected_workloads;
            }
        }
    }
    printf("    \"workload_count\": %d,\n", selected_workloads);
    printf("    \"thread_counts\": [");
    if (rs->steady_enabled) {
        for (int i = 0; i < rs->steady_thread_count; ++i) {
            printf("%s%d", i ? ", " : "", rs->steady_threads[i]);
        }
    }
    printf("],\n");
    printf("    \"verify_ok\": %s,\n",
           rs->steady_verify_ok ? "true" : "false");
    printf("    \"snapshot\": ");
    if (rs->has_velocity && rs->steady_enabled) {
        print_velocity_snapshot_json(&rs->steady_snapshot);
    } else {
        printf("null");
    }
    printf(",\n    \"workloads\": [\n");
    int total = 0;
    if (rs->steady_enabled) {
        for (unsigned mode = 0u; mode < BENCH_STEADY_WORKLOADS; ++mode) {
            if ((rs->steady_workload_mask & (1u << mode)) == 0u) continue;
            total += rs->steady_thread_count;
        }
    }
    int entry = 0;
    if (rs->steady_enabled) {
        for (unsigned mode = 0u; mode < BENCH_STEADY_WORKLOADS; ++mode) {
            if ((rs->steady_workload_mask & (1u << mode)) == 0u) continue;
            for (int i = 0; i < rs->steady_thread_count; ++i) {
                const steady_summary* st = &rs->steady[mode][i];
                printf("      {\"workload\": ");
                print_json_string(st->workload);
                printf(", \"threads\": %d"
                       ", \"producers\": %d"
                       ", \"consumers\": %d"
                       ", \"serialized_single_thread\": %s"
                       ", \"warmup_ms\": %d"
                       ", \"duration_ms\": %d"
                       ", \"total_allocator_calls\": %" PRIu64
                       ", \"logical_ops\": %" PRIu64
                       ", \"elapsed_ns\": %" PRIu64
                       ", \"allocator_calls_per_sec\": %.3f"
                       ", \"logical_ops_per_sec\": %.3f"
                       ", \"ns_per_allocator_call\": %.3f"
                       ", \"scaling_vs_1_thread\": %.6f"
                       ", \"scaling_efficiency\": %.6f}%s\n",
                       st->threads, st->producers, st->consumers,
                       st->serialized_single_thread ? "true" : "false",
                       st->warmup_ms, st->duration_ms,
                       st->total_allocator_calls, st->logical_ops,
                       st->elapsed_ns, st->allocator_calls_per_sec,
                       st->logical_ops_per_sec,
                       st->ns_per_allocator_call,
                       st->scaling_vs_1_thread, st->scaling_efficiency,
                       ++entry < total ? "," : "");
            }
        }
    }
    printf("    ]\n  },\n");
}

static void print_harness_control_json(const result_set* rs) {
    int enabled = rs->control_duration_ms > 0;
    printf("  \"harness_control\": {\n");
    printf("    \"enabled\": %s,\n", enabled ? "true" : "false");
    printf("    \"duration_ms\": %d,\n", rs->control_duration_ms);
    printf("    \"auto_subtracted\": false,\n");
    printf("    \"control_count\": %d,\n",
           enabled ? (int)BENCH_HARNESS_CONTROLS : 0);
    printf("    \"controls\": [\n");
    int total = enabled ? (int)BENCH_HARNESS_CONTROLS *
                              rs->steady_thread_count
                        : 0;
    int entry = 0;
    if (enabled) {
        for (unsigned c = 0u; c < BENCH_HARNESS_CONTROLS; ++c) {
            for (int i = 0; i < rs->steady_thread_count; ++i) {
                const harness_control_summary* hc = &rs->control[c][i];
                printf("      {\"name\": ");
                print_json_string(hc->name);
                printf(", \"threads\": %d"
                       ", \"duration_ms\": %d"
                       ", \"coordination_ops\": %" PRIu64
                       ", \"elapsed_ns\": %" PRIu64
                       ", \"coordination_ops_per_sec\": %.3f"
                       ", \"ns_per_coordination_op\": %.3f}%s\n",
                       hc->threads, hc->duration_ms,
                       hc->coordination_ops, hc->elapsed_ns,
                       hc->coordination_ops_per_sec,
                       hc->ns_per_coordination_op,
                       ++entry < total ? "," : "");
            }
        }
    }
    printf("    ]\n  },\n");
}

static void print_result_json(const result_set* rs) {
    printf("{\n");
    printf("  \"schema_version\": %u,\n", BENCH_SCHEMA_VERSION);
    printf("  \"allocator\": ");
    print_json_string(rs->alloc.name);
    printf(",\n  \"library\": ");
    print_json_string(rs->alloc.library);
    printf(",\n  \"workload\": {\n");
    printf("    \"workload_version\": %u,\n", BENCH_WORKLOAD_VERSION);
    printf("    \"operations\": %ld,\n", rs->operations);
    printf("    \"frag_blocks\": %ld,\n", rs->frag_blocks);
    printf("    \"warmup_operations\": %ld,\n", rs->warmup_operations);
    printf("    \"run_count\": %d,\n", rs->runs);
    printf("    \"live_block_limit\": %d,\n", BENCH_MAX_LIVE);
    printf("    \"size_min_bytes\": %u,\n", BENCH_SIZE_MIN);
    printf("    \"size_max_bytes\": %u,\n",
           BENCH_SIZE_MIN + BENCH_SIZE_SPAN - 1u);
    printf("    \"workload_seed\": \"0x%016" PRIx64 "\"\n",
           (uint64_t)BENCH_WORKLOAD_SEED);
    printf("  },\n");
    printf("  \"timer\": {\n");
    printf("    \"clock\": \"CLOCK_MONOTONIC\",\n");
    printf("    \"resolution_ns\": %" PRIu64 ",\n",
           rs->timer_resolution_ns);
    printf("    \"overhead_ns\": ");
    print_timer_json(&rs->summary.timer_l);
    printf(",\n    \"latency_samples_include_timer_overhead\": true,\n");
    printf("    \"throughput_uses_single_timer_pair\": true\n");
    printf("  },\n");
    printf("  \"summary\": {\n");
    printf("    \"latency_ns\": {\n");
    printf("      \"malloc\": ");
    print_latency_json(&rs->summary.malloc_l);
    printf(",\n      \"free\": ");
    print_latency_json(&rs->summary.free_l);
    printf(",\n      \"realloc\": ");
    print_latency_json(&rs->summary.realloc_l);
    printf("\n    },\n    \"throughput\": ");
    print_throughput_json(&rs->summary.throughput);
    printf(",\n    \"fragmentation\": ");
    print_fragmentation_json(&rs->summary.frag);
    printf(",\n    \"reclamation\": ");
    print_reclamation_json(&rs->summary.frag);
    printf(",\n    \"verify_ok\": %s\n  },\n",
           rs->summary.verify_ok ? "true" : "false");
    printf("  \"scaling\": [\n");
    for (int i = 0; i < rs->thread_count; ++i) {
        const scaling_summary* sc = &rs->scaling[i];
        printf("    {\"threads\": %d, \"operations_per_thread\": %ld"
               ", \"total_allocator_calls\": %" PRIu64
               ", \"elapsed_ns\": %" PRIu64
               ", \"logical_ops_per_sec\": %.3f"
               ", \"allocator_calls_per_sec\": %.3f"
               ", \"scaling_vs_1_thread\": %.6f"
               ", \"scaling_efficiency\": %.6f}%s\n",
               sc->threads, sc->operations_per_thread,
               sc->total_allocator_calls, sc->elapsed_ns,
               sc->logical_ops_per_sec, sc->allocator_calls_per_sec,
               sc->scaling_vs_1_thread, sc->scaling_efficiency,
               i + 1 < rs->thread_count ? "," : "");
    }
    printf("  ],\n");
    printf("  \"contention\": [\n");
    {
        int total_entries = (int)BENCH_CONTENTION_WORKLOADS * rs->thread_count;
        int entry = 0;
        for (unsigned mode = 0; mode < BENCH_CONTENTION_WORKLOADS; ++mode) {
            for (int i = 0; i < rs->thread_count; ++i) {
                const contention_summary* c = &rs->contention[mode][i];
                printf("    {\"workload\": ");
                print_json_string(c->workload);
                printf(", \"threads\": %d, \"operations_per_thread\": %ld"
                       ", \"total_allocator_calls\": %" PRIu64
                       ", \"elapsed_ns\": %" PRIu64
                       ", \"logical_ops_per_sec\": %.3f"
                       ", \"allocator_calls_per_sec\": %.3f"
                       ", \"scaling_vs_1_thread\": %.6f"
                       ", \"scaling_efficiency\": %.6f}%s\n",
                       c->threads, c->operations_per_thread,
                       c->total_allocator_calls, c->elapsed_ns,
                       c->logical_ops_per_sec, c->allocator_calls_per_sec,
                       c->scaling_vs_1_thread, c->scaling_efficiency,
                       ++entry < total_entries ? "," : "");
            }
        }
    }
    printf("  ],\n");
    print_steady_state_json(rs);
    print_harness_control_json(rs);
    printf("  \"runs\": [\n");
    for (int i = 0; i < rs->runs; ++i) {
        print_run_json(rs, &rs->run_results[i], i + 1);
        printf("%s\n", i + 1 < rs->runs ? "," : "");
    }
    printf("  ],\n");
    /* Convenience fields from the summary (schema v1 familiarity). */
    printf("  \"operations\": %ld,\n", rs->operations);
    printf("  \"frag_blocks\": %ld,\n", rs->frag_blocks);
    printf("  \"timer_overhead_ns\": ");
    print_timer_json(&rs->summary.timer_l);
    printf(",\n  \"latency_ns\": {\n");
    printf("    \"malloc\": ");
    print_latency_json(&rs->summary.malloc_l);
    printf(",\n    \"free\": ");
    print_latency_json(&rs->summary.free_l);
    printf(",\n    \"realloc\": ");
    print_latency_json(&rs->summary.realloc_l);
    printf("\n  },\n  \"fragmentation\": ");
    print_fragmentation_json(&rs->summary.frag);
    if (rs->has_velocity) {
        printf(",\n  \"velocity_stats\": ");
        print_velocity_stats_json(&rs->summary.velocity_end);
    }
    printf("\n}\n");
}

static void print_latency_human(const latency_summary* s) {
    printf("p50=%" PRIu64 " p95=%" PRIu64 " p99=%" PRIu64
           " count=%zu",
           s->p50, s->p95, s->p99, s->count);
}

static void print_result_human(const result_set* rs) {
    printf("allocator=%s library=%s schema=%u operations=%ld frag_blocks=%ld "
           "runs=%d warmup=%ld timer_resolution_ns=%" PRIu64 "\n",
           rs->alloc.name, rs->alloc.library, BENCH_SCHEMA_VERSION,
           rs->operations, rs->frag_blocks, rs->runs,
           rs->warmup_operations, rs->timer_resolution_ns);
    printf("timer_overhead_ns p50=%" PRIu64 " p95=%" PRIu64 " p99=%" PRIu64
           "\n",
           rs->summary.timer_l.p50, rs->summary.timer_l.p95,
           rs->summary.timer_l.p99);
    for (int i = 0; i < rs->runs; ++i) {
        const run_result* r = &rs->run_results[i];
        printf("run %d:\n", i + 1);
        printf("  malloc_ns ");
        print_latency_human(&r->malloc_l);
        printf("\n  free_ns ");
        print_latency_human(&r->free_l);
        printf("\n  realloc_ns ");
        print_latency_human(&r->realloc_l);
        printf("\n  throughput logical_ops_per_sec=%.2f "
               "allocator_calls_per_sec=%.2f ns_per_call=%.2f calls=%" PRIu64
               "\n",
               r->throughput.logical_ops_per_sec,
               r->throughput.allocator_calls_per_sec,
               r->throughput.ns_per_allocator_call,
               r->throughput.allocator_calls);
        printf("  fragmentation requested=%" PRIu64 " usable=%" PRIu64
               " overhead=%.4f rss_before_kb=%" PRIu64
               " rss_peak_kb=%" PRIu64 " rss_after_free_kb=%" PRIu64
               " peak_rss_kb=%" PRIu64 " peak_rss_final_kb=%" PRIu64 "\n",
               r->frag.requested_bytes, r->frag.usable_bytes,
               r->frag.usable_overhead_ratio, r->frag.rss_before_kb,
               r->frag.rss_at_peak_kb, r->frag.rss_after_free_kb,
               r->frag.peak_rss_kb, r->frag.peak_rss_final_kb);
        if (r->frag.has_velocity) {
            printf("  reclamation slabs_peak=%" PRIu64
                   " slabs_after_free=%" PRIu64
                   " slab_bytes_allocated=%" PRIu64
                   " slab_bytes_reclaimed=%" PRIu64
                   " reclamation_ratio=%.4f retention_ratio=%.4f "
                   "cached_after_flush=%" PRIu64 " verify_ok=%s\n",
                   r->frag.slabs_at_peak, r->frag.slabs_after_free,
                   r->frag.slab_bytes_allocated,
                   r->frag.slab_bytes_reclaimed_phase,
                   r->frag.slab_reclamation_ratio,
                   r->frag.slab_retention_ratio,
                   r->frag.cached_blocks_after_free,
                   r->verify_ok ? "true" : "false");
        }
    }
    printf("summary:\n");
    printf("  malloc_ns ");
    print_latency_human(&rs->summary.malloc_l);
    printf("\n  free_ns ");
    print_latency_human(&rs->summary.free_l);
    printf("\n  realloc_ns ");
    print_latency_human(&rs->summary.realloc_l);
    printf("\n  throughput logical_ops_per_sec=%.2f "
           "allocator_calls_per_sec=%.2f ns_per_call=%.2f\n",
           rs->summary.throughput.logical_ops_per_sec,
           rs->summary.throughput.allocator_calls_per_sec,
           rs->summary.throughput.ns_per_allocator_call);
    printf("  fragmentation requested=%" PRIu64 " usable=%" PRIu64
           " overhead=%.4f rss_before_kb=%" PRIu64 " rss_peak_kb=%" PRIu64
           " rss_after_free_kb=%" PRIu64 " peak_rss_kb=%" PRIu64
           " peak_rss_final_kb=%" PRIu64 "\n",
           rs->summary.frag.requested_bytes, rs->summary.frag.usable_bytes,
           rs->summary.frag.usable_overhead_ratio,
           rs->summary.frag.rss_before_kb,
           rs->summary.frag.rss_at_peak_kb,
           rs->summary.frag.rss_after_free_kb,
           rs->summary.frag.peak_rss_kb,
           rs->summary.frag.peak_rss_final_kb);
    if (rs->summary.frag.has_velocity) {
        printf("  reclamation slabs_peak=%" PRIu64
               " slabs_after_free=%" PRIu64
               " slab_bytes_allocated=%" PRIu64
               " slab_bytes_reclaimed=%" PRIu64
               " reclamation_ratio=%.4f retention_ratio=%.4f\n",
               rs->summary.frag.slabs_at_peak,
               rs->summary.frag.slabs_after_free,
               rs->summary.frag.slab_bytes_allocated,
               rs->summary.frag.slab_bytes_reclaimed_phase,
               rs->summary.frag.slab_reclamation_ratio,
               rs->summary.frag.slab_retention_ratio);
    }
    printf("  scaling:");
    for (int i = 0; i < rs->thread_count; ++i) {
        const scaling_summary* sc = &rs->scaling[i];
        printf(" [threads=%d allocator_calls_per_sec=%.2f "
               "logical_ops_per_sec=%.2f scaling_vs_1=%.4f "
               "efficiency=%.4f]",
               sc->threads, sc->allocator_calls_per_sec,
               sc->logical_ops_per_sec, sc->scaling_vs_1_thread,
               sc->scaling_efficiency);
    }
    printf("\n");
    for (unsigned mode = 0; mode < BENCH_CONTENTION_WORKLOADS; ++mode) {
        printf("  contention[%s]:", rs->contention[mode][0].workload);
        for (int i = 0; i < rs->thread_count; ++i) {
            const contention_summary* c = &rs->contention[mode][i];
            printf(" [threads=%d allocator_calls_per_sec=%.2f "
                   "scaling_vs_1=%.4f efficiency=%.4f]",
                   c->threads, c->allocator_calls_per_sec,
                   c->scaling_vs_1_thread, c->scaling_efficiency);
        }
        printf("\n");
    }
    if (rs->steady_enabled) {
        printf("  steady_state: duration_ms=%d warmup_ms=%d verify_ok=%s\n",
               rs->steady_duration_ms, rs->steady_warmup_ms,
               rs->steady_verify_ok ? "true" : "false");
        for (unsigned mode = 0u; mode < BENCH_STEADY_WORKLOADS; ++mode) {
            if ((rs->steady_workload_mask & (1u << mode)) == 0u) continue;
            printf("    steady[%s]:",
                   k_steady_workload_names[mode]);
            for (int i = 0; i < rs->steady_thread_count; ++i) {
                const steady_summary* st = &rs->steady[mode][i];
                printf(" [threads=%d calls_per_sec=%.2f "
                       "logical_ops_per_sec=%.2f scaling_vs_1=%.4f]",
                       st->threads, st->allocator_calls_per_sec,
                       st->logical_ops_per_sec,
                       st->scaling_vs_1_thread);
            }
            printf("\n");
        }
    }
    if (rs->control_duration_ms > 0) {
        printf("  harness_control: duration_ms=%d auto_subtracted=false\n",
               rs->control_duration_ms);
        for (unsigned c = 0u; c < BENCH_HARNESS_CONTROLS; ++c) {
            printf("    control[%s]:", k_harness_control_names[c]);
            for (int i = 0; i < rs->steady_thread_count; ++i) {
                const harness_control_summary* hc = &rs->control[c][i];
                printf(" [threads=%d ops_per_sec=%.2f ns_per_op=%.2f]",
                       hc->threads, hc->coordination_ops_per_sec,
                       hc->ns_per_coordination_op);
            }
            printf("\n");
        }
    }
}

static int prepare_allocator(const char* name, loaded_alloc* out) {
    memset(out, 0, sizeof(*out));
    if (strcmp(name, "velocity") == 0) {
        static const alloc_ops velocity_ops = {
            "velocity",
            velocity_alloc_malloc,
            velocity_alloc_free,
            velocity_alloc_realloc,
            velocity_alloc_usable_size,
        };
        out->ops = velocity_ops;
        (void)snprintf(out->name, sizeof(out->name), "velocity");
        (void)snprintf(out->library, sizeof(out->library),
                       "linked libvelocityalloc (standalone C ABI)");
        return 1;
    }
    const char* preload_alloc =
        getenv("VELOCITY_BENCH_PRELOAD_ALLOCATOR");
    if (strcmp(name, "jemalloc") == 0 && preload_alloc &&
        strcmp(preload_alloc, "jemalloc") == 0) {
        static const alloc_ops preloaded_ops = {
            "jemalloc",
            malloc,
            free,
            realloc,
            glibc_usable,
        };
        out->ops = preloaded_ops;
        (void)snprintf(out->name, sizeof(out->name), "jemalloc");
        const char* preload_lib = getenv("VELOCITY_BENCH_PRELOAD_LIB");
        (void)snprintf(out->library, sizeof(out->library), "%s",
                       preload_lib && *preload_lib
                           ? preload_lib
                           : "LD_PRELOAD (jemalloc)");
        return 1;
    }
#if defined(__GLIBC__)
    if (strcmp(name, "glibc") == 0) {
        static const alloc_ops glibc_ops = {
            "glibc",
            malloc,
            free,
            realloc,
            glibc_usable,
        };
        out->ops = glibc_ops;
        (void)snprintf(out->name, sizeof(out->name), "glibc");
        (void)snprintf(out->library, sizeof(out->library), "libc");
        return 1;
    }
#endif
    if (strcmp(name, "jemalloc") == 0 || strcmp(name, "tcmalloc") == 0 ||
        strcmp(name, "tcmalloc-minimal") == 0 ||
        strcmp(name, "mimalloc") == 0) {
        return load_dynamic_allocator(name, out);
    }
    fprintf(stderr,
            "unsupported allocator: %s (expected velocity, glibc, jemalloc, "
            "tcmalloc, tcmalloc-minimal, mimalloc)\n",
            name);
    return 0;
}

static void usage(const char* argv0) {
    fprintf(stderr,
            "usage: %s [--allocator velocity|glibc|jemalloc|tcmalloc|"
            "tcmalloc-minimal|mimalloc[,NAME...]] [--operations N] "
            "[--frag-blocks N] [--warmup N] [--runs N] [--threads LIST] "
            "[--steady-ms N] [--steady-warmup-ms N] [--control-ms N] "
            "[--steady-threads LIST] [--steady-workloads LIST|all] "
            "[--probe] [--json]\n",
            argv0);
}

int main(int argc, char** argv) {
    const char* allocator_arg = "velocity";
    long operations = 200000;
    long frag_blocks = 4096;
    long warmup = -1;
    int runs = 3;
    int json = 0;
    int probe = 0;
    const char* threads_arg = "1,2,4,8";
    long steady_ms = 0;
    long steady_warmup_ms = -1;
    long control_ms = -1;
    const char* steady_threads_arg = NULL;
    const char* steady_workloads_arg = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--allocator") == 0 && i + 1 < argc) {
            allocator_arg = argv[++i];
        } else if (strcmp(argv[i], "--operations") == 0 && i + 1 < argc) {
            operations = strtol(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--frag-blocks") == 0 && i + 1 < argc) {
            frag_blocks = strtol(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--warmup") == 0 && i + 1 < argc) {
            warmup = strtol(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--runs") == 0 && i + 1 < argc) {
            runs = (int)strtol(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--threads") == 0 && i + 1 < argc) {
            threads_arg = argv[++i];
        } else if (strcmp(argv[i], "--steady-ms") == 0 && i + 1 < argc) {
            char* end = NULL;
            steady_ms = strtol(argv[++i], &end, 10);
            if (!end || *end != '\0' || steady_ms < 0) {
                fprintf(stderr, "invalid --steady-ms value\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--steady-warmup-ms") == 0 &&
                   i + 1 < argc) {
            char* end = NULL;
            steady_warmup_ms = strtol(argv[++i], &end, 10);
            if (!end || *end != '\0' || steady_warmup_ms < 0) {
                fprintf(stderr, "invalid --steady-warmup-ms value\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--control-ms") == 0 && i + 1 < argc) {
            char* end = NULL;
            control_ms = strtol(argv[++i], &end, 10);
            if (!end || *end != '\0' || control_ms < 0) {
                fprintf(stderr, "invalid --control-ms value\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--steady-threads") == 0 &&
                   i + 1 < argc) {
            steady_threads_arg = argv[++i];
        } else if (strcmp(argv[i], "--steady-workloads") == 0 &&
                   i + 1 < argc) {
            steady_workloads_arg = argv[++i];
        } else if (strcmp(argv[i], "--probe") == 0) {
            probe = 1;
        } else if (strcmp(argv[i], "--json") == 0) {
            json = 1;
        } else {
            usage(argv[0]);
            return 2;
        }
    }
    int thread_counts[BENCH_MAX_THREAD_MODES];
    int thread_count = 0;
    {
        char threads_copy[256];
        (void)snprintf(threads_copy, sizeof(threads_copy), "%s",
                       threads_arg);
        char* save_t = NULL;
        for (char* tok = strtok_r(threads_copy, ",", &save_t); tok;
             tok = strtok_r(NULL, ",", &save_t)) {
            while (*tok == ' ') ++tok;
            char* end = tok + strlen(tok);
            while (end > tok && end[-1] == ' ') *--end = '\0';
            if (*tok == '\0') continue;
            char* num_end = NULL;
            long value = strtol(tok, &num_end, 10);
            if (!num_end || *num_end != '\0' || value < 1 ||
                value > BENCH_MAX_THREADS) {
                fprintf(stderr,
                        "invalid --threads entry '%s' (expected 1..%d)\n",
                        tok, BENCH_MAX_THREADS);
                return 2;
            }
            if (thread_count >= BENCH_MAX_THREAD_MODES) {
                fprintf(stderr, "too many --threads entries (max %d)\n",
                        BENCH_MAX_THREAD_MODES);
                return 2;
            }
            int duplicate = 0;
            for (int t = 0; t < thread_count; ++t) {
                if (thread_counts[t] == (int)value) duplicate = 1;
            }
            if (!duplicate) thread_counts[thread_count++] = (int)value;
        }
        if (thread_count == 0) {
            fprintf(stderr, "--threads requires at least one value\n");
            return 2;
        }
    }
    steady_config scfg;
    memset(&scfg, 0, sizeof(scfg));
    if (steady_ms > 0) {
        if (steady_ms < 10) steady_ms = 10;
        if (steady_ms > 60000) steady_ms = 60000;
    }
    scfg.enabled = steady_ms > 0;
    scfg.duration_ms = (int)steady_ms;
    if (steady_warmup_ms < 0) {
        if (scfg.enabled) {
            steady_warmup_ms = steady_ms / 5;
            if (steady_warmup_ms < 10) steady_warmup_ms = 10;
            if (steady_warmup_ms > steady_ms) steady_warmup_ms = steady_ms;
        } else {
            steady_warmup_ms = 0;
        }
    } else if (steady_warmup_ms > 60000) {
        steady_warmup_ms = 60000;
    }
    scfg.warmup_ms = (int)steady_warmup_ms;
    if (control_ms < 0) {
        control_ms = scfg.enabled ? steady_ms : 0;
    } else if (control_ms > 0) {
        if (control_ms < 5) control_ms = 5;
        if (control_ms > 60000) control_ms = 60000;
    }
    scfg.control_ms = (int)control_ms;
    if (steady_threads_arg) {
        char steady_copy[256];
        (void)snprintf(steady_copy, sizeof(steady_copy), "%s",
                       steady_threads_arg);
        char* save_s = NULL;
        for (char* tok = strtok_r(steady_copy, ",", &save_s); tok;
             tok = strtok_r(NULL, ",", &save_s)) {
            while (*tok == ' ') ++tok;
            char* end = tok + strlen(tok);
            while (end > tok && end[-1] == ' ') *--end = '\0';
            if (*tok == '\0') continue;
            char* num_end = NULL;
            long value = strtol(tok, &num_end, 10);
            if (!num_end || *num_end != '\0' || value < 1 ||
                value > BENCH_MAX_THREADS) {
                fprintf(stderr,
                        "invalid --steady-threads entry '%s' (expected "
                        "1..%d)\n",
                        tok, BENCH_MAX_THREADS);
                return 2;
            }
            if (scfg.thread_count >= BENCH_MAX_THREAD_MODES) {
                fprintf(stderr,
                        "too many --steady-threads entries (max %d)\n",
                        BENCH_MAX_THREAD_MODES);
                return 2;
            }
            int duplicate = 0;
            for (int t = 0; t < scfg.thread_count; ++t) {
                if (scfg.thread_counts[t] == (int)value) duplicate = 1;
            }
            if (!duplicate) {
                scfg.thread_counts[scfg.thread_count++] = (int)value;
            }
        }
        if (scfg.thread_count == 0) {
            fprintf(stderr,
                    "--steady-threads requires at least one value\n");
            return 2;
        }
    } else {
        scfg.thread_count = thread_count;
        for (int t = 0; t < thread_count; ++t) {
            scfg.thread_counts[t] = thread_counts[t];
        }
    }
    scfg.workload_mask = 0xFFFFFFFFu;
    if (steady_workloads_arg) {
        scfg.workload_mask = 0u;
        char workload_copy[512];
        (void)snprintf(workload_copy, sizeof(workload_copy), "%s",
                       steady_workloads_arg);
        char* save_w = NULL;
        for (char* tok = strtok_r(workload_copy, ",", &save_w); tok;
             tok = strtok_r(NULL, ",", &save_w)) {
            while (*tok == ' ') ++tok;
            char* end = tok + strlen(tok);
            while (end > tok && end[-1] == ' ') *--end = '\0';
            if (*tok == '\0') continue;
            if (strcmp(tok, "all") == 0) {
                scfg.workload_mask = 0xFFFFFFFFu;
                continue;
            }
            int found = 0;
            for (unsigned w = 0u; w < BENCH_STEADY_WORKLOADS; ++w) {
                if (strcmp(tok, k_steady_workload_names[w]) == 0) {
                    scfg.workload_mask |= (1u << w);
                    found = 1;
                    break;
                }
            }
            if (!found) {
                fprintf(stderr, "unknown steady workload '%s'\n", tok);
                return 2;
            }
        }
        if (scfg.workload_mask == 0u) {
            fprintf(stderr,
                    "--steady-workloads requires at least one name or "
                    "all\n");
            return 2;
        }
    }
    if (probe) {
        loaded_alloc a;
        if (!prepare_allocator(allocator_arg, &a)) return 2;
        int ok = 1;
        void* p = a.ops.malloc_fn(64u);
        if (!p) {
            ok = 0;
        } else {
            memset(p, 0x5A, 64u);
            if (a.ops.usable_fn(p) < 64u) ok = 0;
            void* q = a.ops.realloc_fn(p, 256u);
            if (!q) {
                a.ops.free_fn(p);
                ok = 0;
            } else {
                if (((unsigned char*)q)[0] != 0x5Au) ok = 0;
                a.ops.free_fn(q);
            }
        }
        if (json) {
            printf("{\"probe_ok\": %s, \"allocator\": ",
                   ok ? "true" : "false");
            print_json_string(a.name);
            printf(", \"library\": ");
            print_json_string(a.library);
            printf("}\n");
        } else {
            printf("probe allocator=%s library=%s ok=%s\n", a.name,
                   a.library, ok ? "true" : "false");
        }
        if (a.handle) dlclose(a.handle);
        return ok ? 0 : 2;
    }
    if (operations < 100) operations = 100;
    if (operations > 5000000) operations = 5000000;
    if (frag_blocks < 4) frag_blocks = 4;
    if (frag_blocks > 1000000) frag_blocks = 1000000;
    if (runs < 1) runs = 1;
    if (runs > BENCH_MAX_RUNS) runs = BENCH_MAX_RUNS;
    if (warmup < 0) {
        warmup = operations / 10;
        if (warmup < 1000) warmup = 1000;
    }
    if (warmup > 5000000) warmup = 5000000;

    char allocator_copy[256];
    (void)snprintf(allocator_copy, sizeof(allocator_copy), "%s",
                   allocator_arg);
    loaded_alloc allocs[BENCH_MAX_ALLOCATORS];
    int alloc_count = 0;
    char* save = NULL;
    for (char* token = strtok_r(allocator_copy, ",", &save); token;
         token = strtok_r(NULL, ",", &save)) {
        while (*token == ' ') ++token;
        char* end = token + strlen(token);
        while (end > token && end[-1] == ' ') *--end = '\0';
        if (*token == '\0') continue;
        if (alloc_count >= BENCH_MAX_ALLOCATORS) {
            fprintf(stderr, "too many allocators (max %d)\n",
                    BENCH_MAX_ALLOCATORS);
            for (int i = 0; i < alloc_count; ++i) {
                if (allocs[i].handle) dlclose(allocs[i].handle);
            }
            return 2;
        }
        if (!prepare_allocator(token, &allocs[alloc_count])) {
            for (int i = 0; i < alloc_count; ++i) {
                if (allocs[i].handle) dlclose(allocs[i].handle);
            }
            return 2;
        }
        ++alloc_count;
    }
    if (alloc_count == 0) {
        fprintf(stderr, "no allocator selected\n");
        return 2;
    }

    result_set* results =
        (result_set*)calloc((size_t)alloc_count, sizeof(result_set));
    if (!results) {
        fprintf(stderr, "out of memory allocating results\n");
        for (int i = 0; i < alloc_count; ++i) {
            if (allocs[i].handle) dlclose(allocs[i].handle);
        }
        return 3;
    }
    int status = 0;
    for (int i = 0; i < alloc_count; ++i) {
        if (!execute_runs(&allocs[i], operations, frag_blocks, warmup, runs,
                          thread_counts, thread_count, &scfg,
                          &results[i])) {
            status = 3;
            break;
        }
    }
    if (status == 0) {
        if (json) {
            if (alloc_count == 1) {
                print_result_json(&results[0]);
            } else {
                printf("{\n  \"schema_version\": %u,\n  "
                       "\"results\": [\n",
                       BENCH_SCHEMA_VERSION);
                for (int i = 0; i < alloc_count; ++i) {
                    printf("    ");
                    /* Indent is cosmetic; nested valid JSON follows. */
                    print_result_json(&results[i]);
                    printf("%s\n", i + 1 < alloc_count ? "," : "");
                }
                printf("  ]\n}\n");
            }
        } else {
            for (int i = 0; i < alloc_count; ++i) {
                if (i) printf("\n");
                print_result_human(&results[i]);
            }
        }
    }
    free(results);
    for (int i = 0; i < alloc_count; ++i) {
        if (allocs[i].handle) dlclose(allocs[i].handle);
    }
    return status;
}
