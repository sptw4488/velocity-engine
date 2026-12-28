/*
 * Standalone benchmark for the Velocity Memory allocator prototype.
 *
 * Modes:
 *   --allocator velocity | glibc   (default: velocity)
 *   --operations N                 (default: 200000, latency phase)
 *   --frag-blocks N                (default: 4096, fragmentation/RSS phase)
 *   --json                         machine-readable output
 *
 * The benchmark measures individual malloc/free/realloc call latencies
 * (including clock_gettime overhead), fragmentation/usable overhead, and peak
 * RSS. It is a local evidence tool, not an assertion of allocator superiority.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "velocity/alloc.h"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(__GLIBC__)
#include <malloc.h>
#endif

typedef struct alloc_ops {
    const char* name;
    void* (*malloc_fn)(size_t);
    void (*free_fn)(void*);
    void* (*realloc_fn)(void*, size_t);
    size_t (*usable_fn)(const void*);
} alloc_ops;

#if defined(__GLIBC__)
static size_t glibc_usable(const void* ptr) {
    return ptr ? malloc_usable_size((void*)ptr) : 0u;
}
#endif

static const alloc_ops* select_ops(const char* name) {
    static const alloc_ops velocity_ops = {
        "velocity",
        velocity_alloc_malloc,
        velocity_alloc_free,
        velocity_alloc_realloc,
        velocity_alloc_usable_size,
    };
#if defined(__GLIBC__)
    static const alloc_ops glibc_ops = {
        "glibc",
        malloc,
        free,
        realloc,
        glibc_usable,
    };
    if (strcmp(name, "glibc") == 0) return &glibc_ops;
#endif
    if (strcmp(name, "velocity") == 0) return &velocity_ops;
    return NULL;
}

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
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

static uint64_t status_kb(const char* key) {
    FILE* f = fopen("/proc/self/status", "r");
    if (!f) return 0;
    char line[256];
    uint64_t value = 0;
    size_t key_len = strlen(key);
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, key, key_len) == 0) {
            sscanf(line + key_len, "%" SCNu64, &value);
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

static uint64_t percentile(const uint64_t* sorted, size_t n, double p) {
    if (n == 0) return 0;
    size_t idx = (size_t)((p / 100.0) * (double)(n - 1) + 0.5);
    if (idx >= n) idx = n - 1;
    return sorted[idx];
}

typedef struct latency {
    uint64_t* samples;
    size_t count;
    size_t capacity;
} latency;

static int latency_add(latency* l, uint64_t ns) {
    if (l->count >= l->capacity) {
        size_t cap = l->capacity ? l->capacity * 2 : 1024;
        uint64_t* grown = (uint64_t*)realloc(l->samples, cap * sizeof(uint64_t));
        if (!grown) return 0;
        l->samples = grown;
        l->capacity = cap;
    }
    l->samples[l->count++] = ns;
    return 1;
}

static void latency_sort(latency* l) {
    if (l->count > 1) qsort(l->samples, l->count, sizeof(uint64_t), cmp_u64);
}

static void latency_free(latency* l) {
    free(l->samples);
    l->samples = NULL;
    l->count = l->capacity = 0;
}

struct block {
    void* ptr;
    size_t size;
};

static int run_latency(const alloc_ops* ops, long operations, latency* alloc_l,
                       latency* free_l, latency* realloc_l) {
    enum { MAX_LIVE = 512 };
    struct block blocks[MAX_LIVE];
    size_t live = 0;
    uint64_t state = 0x9e3779b97f4a7c15ULL;

    for (long i = 0; i < operations; ++i) {
        uint64_t r = next_rand(&state);
        int do_realloc = (live > 0) && ((r & 7u) == 0u);
        int do_free = (live >= MAX_LIVE) || (live > 0 && ((r & 3u) == 0u));
        if (do_realloc) {
            size_t idx = (size_t)((r >> 16) % live);
            size_t new_size = blocks[idx].size + 64u;
            uint64_t t0 = now_ns();
            void* q = ops->realloc_fn(blocks[idx].ptr, new_size);
            uint64_t t1 = now_ns();
            if (!q) return 0;
            blocks[idx].ptr = q;
            blocks[idx].size = new_size;
            ((unsigned char*)q)[0] = 1;
            if (!latency_add(realloc_l, t1 - t0)) return 0;
        } else if (do_free) {
            size_t idx = (size_t)((r >> 24) % live);
            void* p = blocks[idx].ptr;
            uint64_t t0 = now_ns();
            ops->free_fn(p);
            uint64_t t1 = now_ns();
            blocks[idx] = blocks[--live];
            if (!latency_add(free_l, t1 - t0)) return 0;
        } else {
            size_t size = 16u + (size_t)(r % 4081u);
            uint64_t t0 = now_ns();
            void* p = ops->malloc_fn(size);
            uint64_t t1 = now_ns();
            if (!p) return 0;
            ((unsigned char*)p)[0] = (unsigned char)r;
            blocks[live].ptr = p;
            blocks[live].size = size;
            ++live;
            if (!latency_add(alloc_l, t1 - t0)) return 0;
        }
    }
    while (live > 0) {
        --live;
        ops->free_fn(blocks[live].ptr);
    }
    return 1;
}

static int run_fragmentation(const alloc_ops* ops, long frag_blocks,
                             uint64_t* requested_out, uint64_t* usable_out,
                             uint64_t* frag_peak_rss_kb_out) {
    if (frag_blocks < 4) frag_blocks = 4;
    struct block* blocks =
        (struct block*)calloc((size_t)frag_blocks, sizeof(struct block));
    if (!blocks) return 0;
    uint64_t state = 0x123456789abcdefULL;
    long live = 0;
    uint64_t requested = 0;
    uint64_t usable = 0;

    for (long i = 0; i < frag_blocks; ++i) {
        uint64_t r = next_rand(&state);
        size_t size = 16u + (size_t)(r % 4081u);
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
        size_t size = 16u + (size_t)(r % 241u);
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
    *requested_out = requested;
    *usable_out = usable;
    *frag_peak_rss_kb_out = peak_rss_kb();
    for (long i = 0; i < fillers; ++i) {
        requested -= extra[i].size;
        usable -= ops->usable_fn(extra[i].ptr);
        ops->free_fn(extra[i].ptr);
    }
    for (long i = 0; i < live; ++i) {
        if (blocks[i].ptr) {
            requested -= blocks[i].size;
            usable -= ops->usable_fn(blocks[i].ptr);
            ops->free_fn(blocks[i].ptr);
        }
    }
    free(extra);
    free(blocks);
    return 1;
}

static void print_latency_json(const char* name, const latency* l) {
    printf("    \"%s\": {\"count\": %zu, \"p50\": %" PRIu64
           ", \"p95\": %" PRIu64 ", \"p99\": %" PRIu64 "}",
           name, l->count, percentile(l->samples, l->count, 50.0),
           percentile(l->samples, l->count, 95.0),
           percentile(l->samples, l->count, 99.0));
}

int main(int argc, char** argv) {
    const char* allocator_name = "velocity";
    long operations = 200000;
    long frag_blocks = 4096;
    int json = 0;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--allocator") == 0 && i + 1 < argc) {
            allocator_name = argv[++i];
        } else if (strcmp(argv[i], "--operations") == 0 && i + 1 < argc) {
            operations = strtol(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--frag-blocks") == 0 && i + 1 < argc) {
            frag_blocks = strtol(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--json") == 0) {
            json = 1;
        } else {
            fprintf(stderr, "usage: %s [--allocator velocity|glibc] "
                            "[--operations N] [--frag-blocks N] [--json]\n",
                    argv[0]);
            return 2;
        }
    }
    if (operations < 100) operations = 100;
    if (operations > 5000000) operations = 5000000;
    const alloc_ops* ops = select_ops(allocator_name);
    if (!ops) {
        fprintf(stderr, "unsupported allocator: %s\n", allocator_name);
        return 2;
    }

    /* Timer baseline: empty clock_gettime pairs. */
    latency timer_l = {0};
    for (long i = 0; i < 1000; ++i) {
        uint64_t t0 = now_ns();
        uint64_t t1 = now_ns();
        if (!latency_add(&timer_l, t1 - t0)) return 3;
    }

    /* Fragmentation phase runs first so its VmHWM is not dominated by the
     * latency churn working set. */
    uint64_t frag_requested_live = 0;
    uint64_t frag_usable_live = 0;
    uint64_t frag_peak_rss_kb = 0;
    uint64_t rss_before_frag = current_rss_kb();
    if (!run_fragmentation(ops, frag_blocks, &frag_requested_live,
                           &frag_usable_live, &frag_peak_rss_kb)) {
        fprintf(stderr, "fragmentation phase failed\n");
        return 3;
    }

    latency alloc_l = {0}, free_l = {0}, realloc_l = {0};
    if (!run_latency(ops, operations, &alloc_l, &free_l, &realloc_l)) {
        fprintf(stderr, "latency phase failed\n");
        return 3;
    }
    uint64_t rss_after_all = peak_rss_kb();
    latency_sort(&timer_l);
    latency_sort(&alloc_l);
    latency_sort(&free_l);
    latency_sort(&realloc_l);

    velocity_alloc_stats vstats;
    memset(&vstats, 0, sizeof(vstats));
    if (strcmp(ops->name, "velocity") == 0) {
        velocity_alloc_get_stats(&vstats);
    }

    if (json) {
        printf("{\n");
        printf("  \"allocator\": \"%s\",\n", ops->name);
        printf("  \"operations\": %ld,\n", operations);
        printf("  \"frag_blocks\": %ld,\n", frag_blocks);
        printf("  \"timer_overhead_ns\": {\"p50\": %" PRIu64
               ", \"p95\": %" PRIu64
               ", \"p99\": %" PRIu64 "},\n",
               percentile(timer_l.samples, timer_l.count, 50.0),
               percentile(timer_l.samples, timer_l.count, 95.0),
               percentile(timer_l.samples, timer_l.count, 99.0));
        printf("  \"latency_ns\": {\n");
        print_latency_json("malloc", &alloc_l);
        printf(",\n");
        print_latency_json("free", &free_l);
        printf(",\n");
        print_latency_json("realloc", &realloc_l);
        printf("\n  },\n");
        printf("  \"fragmentation\": {\n");
        printf("    \"requested_bytes\": %" PRIu64 ",\n",
               frag_requested_live);
        printf("    \"usable_bytes\": %" PRIu64 ",\n", frag_usable_live);
        printf("    \"usable_overhead_ratio\": %.6f,\n",
               frag_requested_live
                   ? (double)frag_usable_live /
                         (double)frag_requested_live
                   : 0.0);
        printf("    \"rss_before_kb\": %" PRIu64 ",\n", rss_before_frag);
        printf("    \"peak_rss_kb\": %" PRIu64 ",\n", frag_peak_rss_kb);
        printf("    \"peak_rss_final_kb\": %" PRIu64 "\n", rss_after_all);
        printf("  }");
        if (strcmp(ops->name, "velocity") == 0) {
            printf(",\n  \"velocity_stats\": {\n");
            printf("    \"alloc_calls\": %" PRIu64 ",\n",
                   vstats.alloc_calls);
            printf("    \"free_calls\": %" PRIu64 ",\n", vstats.free_calls);
            printf("    \"realloc_calls\": %" PRIu64 ",\n",
                   vstats.realloc_calls);
            printf("    \"failures\": %" PRIu64 ",\n", vstats.failures);
            printf("    \"invalid_frees\": %" PRIu64 ",\n",
                   vstats.invalid_frees);
            printf("    \"bytes_live\": %" PRIu64 ",\n", vstats.bytes_live);
            printf("    \"bytes_live_peak\": %" PRIu64 ",\n",
                   vstats.bytes_live_peak);
            printf("    \"small_allocations\": %" PRIu64 ",\n",
                   vstats.small_allocations);
            printf("    \"large_allocations\": %" PRIu64 ",\n",
                   vstats.large_allocations);
            printf("    \"slabs_mapped\": %" PRIu64 ",\n",
                   vstats.slabs_mapped);
            printf("    \"large_mappings\": %" PRIu64 ",\n",
                   vstats.large_mappings);
            printf("    \"mapped_bytes_current\": %" PRIu64 ",\n",
                   vstats.mapped_bytes_current);
            printf("    \"mapped_bytes_peak\": %" PRIu64 "\n",
                   vstats.mapped_bytes_peak);
            printf("  }");
        }
        printf("\n}\n");
    } else {
        printf("allocator=%s\n", ops->name);
        printf("operations=%ld\n", operations);
        printf("timer_overhead_ns p50=%" PRIu64 " p95=%" PRIu64
               " p99=%" PRIu64 "\n",
               percentile(timer_l.samples, timer_l.count, 50.0),
               percentile(timer_l.samples, timer_l.count, 95.0),
               percentile(timer_l.samples, timer_l.count, 99.0));
        printf("malloc_ns p50=%" PRIu64 " p95=%" PRIu64 " p99=%" PRIu64
               " count=%zu\n",
               percentile(alloc_l.samples, alloc_l.count, 50.0),
               percentile(alloc_l.samples, alloc_l.count, 95.0),
               percentile(alloc_l.samples, alloc_l.count, 99.0),
               alloc_l.count);
        printf("free_ns p50=%" PRIu64 " p95=%" PRIu64 " p99=%" PRIu64
               " count=%zu\n",
               percentile(free_l.samples, free_l.count, 50.0),
               percentile(free_l.samples, free_l.count, 95.0),
               percentile(free_l.samples, free_l.count, 99.0),
               free_l.count);
        printf("realloc_ns p50=%" PRIu64 " p95=%" PRIu64 " p99=%" PRIu64
               " count=%zu\n",
               percentile(realloc_l.samples, realloc_l.count, 50.0),
               percentile(realloc_l.samples, realloc_l.count, 95.0),
               percentile(realloc_l.samples, realloc_l.count, 99.0),
               realloc_l.count);
        printf("fragmentation blocks=%ld requested=%" PRIu64
               " usable=%" PRIu64 " overhead=%.4f rss_before_kb=%" PRIu64
               " peak_rss_kb=%" PRIu64 " peak_rss_final_kb=%" PRIu64 "\n",
               frag_blocks, frag_requested_live, frag_usable_live,
               frag_requested_live
                   ? (double)frag_usable_live /
                         (double)frag_requested_live
                   : 0.0,
               rss_before_frag, frag_peak_rss_kb, rss_after_all);
    }

    latency_free(&timer_l);
    latency_free(&alloc_l);
    latency_free(&free_l);
    latency_free(&realloc_l);
    return 0;
}
