#include "velocity/alloc.h"

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            ++g_failures;                                                      \
        }                                                                      \
    } while (0)

static uint64_t next_rand(uint64_t* state) {
    uint64_t x = *state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    *state = x;
    return x;
}

static void test_basic_sizes(void) {
    static const size_t sizes[] = {
        0,     1,     2,     7,      15,    16,    17,    31,
        32,    33,    47,    63,     64,    65,    100,   255,
        256,   257,   1000,  4095,   4096,  4097,  8192,  16384,
        32768, 32769, 65536, 100000, 1000000,
    };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        size_t size = sizes[i];
        unsigned char* p = (unsigned char*)velocity_alloc_malloc(size);
        CHECK(p != NULL);
        if (!p) continue;
        CHECK(((uintptr_t)p % 16u) == 0u);
        CHECK(velocity_alloc_usable_size(p) >= size);
        if (size == 1) {
            p[0] = 0xA5;
            CHECK(p[0] == 0xA5);
        } else if (size > 1) {
            p[0] = 0xA5;
            p[size - 1] = 0x5A;
            CHECK(p[0] == 0xA5);
            CHECK(p[size - 1] == 0x5A);
        }
        velocity_alloc_free(p);
    }
    CHECK(velocity_alloc_usable_size(NULL) == 0);
    velocity_alloc_free(NULL);
}

static void test_calloc(void) {
    unsigned char* p = (unsigned char*)velocity_alloc_calloc(1000, 32);
    CHECK(p != NULL);
    if (p) {
        size_t nonzero = 0;
        for (size_t i = 0; i < 1000 * 32; ++i) {
            if (p[i] != 0) ++nonzero;
        }
        CHECK(nonzero == 0);
        velocity_alloc_free(p);
    }

    void* zero = velocity_alloc_calloc(0, 0);
    CHECK(zero != NULL);
    velocity_alloc_free(zero);

    errno = 0;
    void* overflow = velocity_alloc_calloc(SIZE_MAX, 2);
    CHECK(overflow == NULL);
    CHECK(errno == ENOMEM);
}

static void test_aligned_alloc(void) {
    static const size_t alignments[] = {
        1, 2, 4, 8, 16, 32, 64, 128, 256, 4096, 65536,
    };
    static const size_t sizes[] = {0, 1, 17, 1000, 70000};
    for (size_t ai = 0; ai < sizeof(alignments) / sizeof(alignments[0]);
         ++ai) {
        for (size_t si = 0; si < sizeof(sizes) / sizeof(sizes[0]); ++si) {
            size_t alignment = alignments[ai];
            size_t size = sizes[si];
            unsigned char* p = (unsigned char*)velocity_alloc_aligned_alloc(
                alignment, size);
            CHECK(p != NULL);
            if (!p) continue;
            CHECK(((uintptr_t)p % alignment) == 0u);
            CHECK(velocity_alloc_usable_size(p) >= size);
            if (size == 1) {
                p[0] = 0x3C;
                CHECK(p[0] == 0x3C);
            } else if (size > 1) {
                p[0] = 0x3C;
                p[size - 1] = 0xC3;
                CHECK(p[0] == 0x3C);
                CHECK(p[size - 1] == 0xC3);
            }
            velocity_alloc_free(p);
        }
    }

    static const size_t bad_alignments[] = {0, 3, 12, 24, 1000};
    for (size_t i = 0; i < sizeof(bad_alignments) / sizeof(bad_alignments[0]);
         ++i) {
        errno = 0;
        void* p = velocity_alloc_aligned_alloc(bad_alignments[i], 64);
        CHECK(p == NULL);
        CHECK(errno == EINVAL);
    }
}

static void test_realloc(void) {
    unsigned char* p = (unsigned char*)velocity_alloc_malloc(32);
    CHECK(p != NULL);
    if (!p) return;
    for (size_t i = 0; i < 32; ++i) p[i] = (unsigned char)i;

    unsigned char* q = (unsigned char*)velocity_alloc_realloc(p, 20000);
    CHECK(q != NULL);
    if (!q) {
        velocity_alloc_free(p);
        return;
    }
    for (size_t i = 0; i < 32; ++i) CHECK(q[i] == (unsigned char)i);
    for (size_t i = 32; i < 20000; ++i) q[i] = (unsigned char)(i & 0xFF);

    unsigned char* r = (unsigned char*)velocity_alloc_realloc(q, 100);
    CHECK(r != NULL);
    if (!r) {
        velocity_alloc_free(q);
        return;
    }
    for (size_t i = 0; i < 100; ++i) CHECK(r[i] == (unsigned char)(i & 0xFF));

    unsigned char* s = (unsigned char*)velocity_alloc_realloc(r, 3500);
    CHECK(s != NULL);
    if (s) {
        for (size_t i = 0; i < 100; ++i) {
            CHECK(s[i] == (unsigned char)(i & 0xFF));
        }
        velocity_alloc_free(s);
    }

    void* m = velocity_alloc_realloc(NULL, 128);
    CHECK(m != NULL);
    if (m) {
        memset(m, 0x7E, 128);
        void* gone = velocity_alloc_realloc(m, 0);
        CHECK(gone == NULL);
    }

    unsigned char* keep = (unsigned char*)velocity_alloc_malloc(64);
    CHECK(keep != NULL);
    if (keep) {
        memset(keep, 0x11, 64);
        errno = 0;
        void* huge = velocity_alloc_realloc(keep, SIZE_MAX - 8);
        CHECK(huge == NULL);
        CHECK(errno == ENOMEM);
        for (size_t i = 0; i < 64; ++i) CHECK(keep[i] == 0x11);
        velocity_alloc_free(keep);
    }

    unsigned char* aligned =
        (unsigned char*)velocity_alloc_aligned_alloc(256, 128);
    CHECK(aligned != NULL);
    if (aligned) {
        for (size_t i = 0; i < 128; ++i) aligned[i] = (unsigned char)i;
        unsigned char* grown =
            (unsigned char*)velocity_alloc_realloc(aligned, 200000);
        CHECK(grown != NULL);
        if (grown) {
            CHECK(((uintptr_t)grown % 256u) == 0u);
            for (size_t i = 0; i < 128; ++i) {
                CHECK(grown[i] == (unsigned char)i);
            }
            velocity_alloc_free(grown);
        } else {
            velocity_alloc_free(aligned);
        }
    }
}

static void test_double_free_detection(void) {
    velocity_alloc_stats before;
    velocity_alloc_stats after;
    velocity_alloc_get_stats(&before);
    void* p = velocity_alloc_malloc(64);
    CHECK(p != NULL);
    if (!p) return;
    velocity_alloc_free(p);
    velocity_alloc_free(p);
    velocity_alloc_get_stats(&after);
    CHECK(after.invalid_frees == before.invalid_frees + 1u);
}

static void test_stats_accounting(void) {
    velocity_alloc_stats before;
    velocity_alloc_stats after;
    velocity_alloc_get_stats(&before);

    void* a = velocity_alloc_malloc(100);
    void* b = velocity_alloc_calloc(10, 20);
    void* c = velocity_alloc_aligned_alloc(128, 50);
    CHECK(a != NULL && b != NULL && c != NULL);
    if (!a || !b || !c) {
        velocity_alloc_free(a);
        velocity_alloc_free(b);
        velocity_alloc_free(c);
        return;
    }
    velocity_alloc_get_stats(&after);
    CHECK(after.bytes_live == before.bytes_live + 100u + 200u + 50u);
    CHECK(after.alloc_calls == before.alloc_calls + 1u);
    CHECK(after.calloc_calls == before.calloc_calls + 1u);
    CHECK(after.aligned_alloc_calls == before.aligned_alloc_calls + 1u);
    CHECK(after.bytes_live_peak >= after.bytes_live);

    void* a2 = velocity_alloc_realloc(a, 500);
    CHECK(a2 != NULL);
    if (a2) {
        velocity_alloc_get_stats(&after);
        CHECK(after.bytes_live == before.bytes_live + 500u + 200u + 50u);
        a = a2;
    }
    velocity_alloc_free(a);
    velocity_alloc_free(b);
    velocity_alloc_free(c);

    velocity_alloc_get_stats(&after);
    CHECK(after.bytes_live == before.bytes_live);
    CHECK(after.free_calls == before.free_calls + 3u);
    CHECK(after.realloc_calls == before.realloc_calls + 1u);
}

static void test_large_mappings_release(void) {
    velocity_alloc_stats before;
    velocity_alloc_stats after;
    velocity_alloc_get_stats(&before);
    enum { COUNT = 32 };
    void* blocks[COUNT];
    for (int i = 0; i < COUNT; ++i) {
        blocks[i] = velocity_alloc_malloc(100000u + (size_t)i * 4096u);
        CHECK(blocks[i] != NULL);
        if (blocks[i]) {
            unsigned char* p = (unsigned char*)blocks[i];
            p[0] = (unsigned char)i;
            p[99999] = (unsigned char)(i + 1);
        }
    }
    velocity_alloc_get_stats(&after);
    CHECK(after.large_mappings >= before.large_mappings + COUNT);
    CHECK(after.mapped_bytes_current > before.mapped_bytes_current);
    for (int i = 0; i < COUNT; ++i) {
        if (blocks[i]) velocity_alloc_free(blocks[i]);
    }
    velocity_alloc_get_stats(&after);
    CHECK(after.mapped_bytes_current == before.mapped_bytes_current);
    CHECK(after.large_mappings == before.large_mappings + COUNT);
}

static void* thread_worker(void* arg) {
    uint64_t state = (uint64_t)(uintptr_t)arg * 0x9e3779b97f4a7c15ULL + 1u;
    for (int round = 0; round < 400; ++round) {
        enum { LIVE = 12 };
        unsigned char* ptrs[LIVE];
        size_t sizes[LIVE];
        memset(ptrs, 0, sizeof(ptrs));
        for (int i = 0; i < LIVE; ++i) {
            uint64_t r = next_rand(&state);
            sizes[i] = (size_t)(r % 5000u) + 2u;
            ptrs[i] = (unsigned char*)velocity_alloc_malloc(sizes[i]);
            CHECK(ptrs[i] != NULL);
            if (ptrs[i]) {
                ptrs[i][0] = 0xA1;
                ptrs[i][sizes[i] - 1] = 0xB2;
            }
            if ((i % 3) == 0 && ptrs[i]) {
                size_t ns = sizes[i] + 64u;
                unsigned char* grown = (unsigned char*)velocity_alloc_realloc(
                    ptrs[i], ns);
                if (grown) {
                    ptrs[i] = grown;
                    sizes[i] = ns;
                    grown[ns - 1] = 0xB2;
                    CHECK(grown[0] == 0xA1);
                }
            }
        }
        for (int i = 0; i < LIVE; ++i) {
            if (ptrs[i]) {
                CHECK(ptrs[i][0] == 0xA1);
                CHECK(ptrs[i][sizes[i] - 1] == 0xB2);
                velocity_alloc_free(ptrs[i]);
            }
        }
    }
    return NULL;
}

struct handoff {
    void* ptr;
    size_t size;
};

static void* cross_free_worker(void* arg) {
    struct handoff* h = (struct handoff*)arg;
    if (h->ptr) {
        unsigned char* p = (unsigned char*)h->ptr;
        CHECK(p[0] == 0x5D);
        CHECK(p[h->size - 1] == 0xD5);
        velocity_alloc_free(h->ptr);
    }
    return NULL;
}

static void test_threads(void) {
    velocity_alloc_stats before;
    velocity_alloc_stats after;
    velocity_alloc_get_stats(&before);

    enum { THREADS = 8 };
    pthread_t threads[THREADS];
    for (long i = 0; i < THREADS; ++i) {
        CHECK(pthread_create(&threads[i], NULL, thread_worker,
                             (void*)(uintptr_t)(i + 1)) == 0);
    }
    for (int i = 0; i < THREADS; ++i) pthread_join(threads[i], NULL);

    /* Cross-thread frees: allocate on main, free on workers (and reverse). */
    for (int round = 0; round < 64; ++round) {
        enum { N = 8 };
        struct handoff handoffs[N];
        pthread_t ws[N];
        for (int i = 0; i < N; ++i) {
            size_t size = 32u + (size_t)(round * 37 + i * 13) % 9000u;
            unsigned char* p = (unsigned char*)velocity_alloc_malloc(size);
            CHECK(p != NULL);
            if (p) {
                p[0] = 0x5D;
                p[size - 1] = 0xD5;
            }
            handoffs[i].ptr = p;
            handoffs[i].size = size;
            CHECK(pthread_create(&ws[i], NULL, cross_free_worker,
                                 &handoffs[i]) == 0);
        }
        for (int i = 0; i < N; ++i) pthread_join(ws[i], NULL);
    }

    /* Repeated short-lived threads exercise TLS cache destructor flushing. */
    for (int round = 0; round < 24; ++round) {
        pthread_t t;
        CHECK(pthread_create(&t, NULL, thread_worker, NULL) == 0);
        pthread_join(t, NULL);
    }

    velocity_alloc_get_stats(&after);
    CHECK(after.bytes_live == before.bytes_live);
}

static void snapshot_ok(velocity_alloc_snapshot* s) {
    CHECK(velocity_alloc_snapshot_get(s, sizeof(*s)) == VELOCITY_ALLOC_OK);
    CHECK(s->abi_version == VELOCITY_ALLOC_SNAPSHOT_ABI_VERSION);
    CHECK(s->struct_size == sizeof(*s));
    CHECK(s->allocator_abi_version == VELOCITY_ALLOC_ABI_VERSION);
}

static void verify_ok(void) {
    velocity_alloc_verify_report rep;
    memset(&rep, 0, sizeof(rep));
    velocity_alloc_status st =
        velocity_alloc_verify(&rep, sizeof(rep));
    if (st != VELOCITY_ALLOC_OK || rep.ok != 1u || rep.error_count != 0u) {
        fprintf(stderr,
                "verify failed: status=%d ok=%u errors=%u first=%u msg=%s\n",
                (int)st, rep.ok, rep.error_count, rep.first_status,
                rep.message);
    }
    CHECK(st == VELOCITY_ALLOC_OK);
    CHECK(rep.ok == 1u);
    CHECK(rep.error_count == 0u);
    CHECK(rep.abi_version == VELOCITY_ALLOC_VERIFY_ABI_VERSION);
    CHECK(rep.struct_size == sizeof(rep));
}

static void test_snapshot_validation(void) {
    velocity_alloc_verify_report rep;
    memset(&rep, 0, sizeof(rep));
    CHECK(velocity_alloc_snapshot_get(NULL, sizeof(velocity_alloc_snapshot)) ==
          VELOCITY_ALLOC_ERR_INVALID_ARGUMENT);
    velocity_alloc_snapshot small;
    memset(&small, 0, sizeof(small));
    CHECK(velocity_alloc_snapshot_get(&small, 4) ==
          VELOCITY_ALLOC_ERR_INVALID_ARGUMENT);
    CHECK(velocity_alloc_snapshot_get(&small,
                                      sizeof(velocity_alloc_snapshot) - 1u) ==
          VELOCITY_ALLOC_ERR_INVALID_ARGUMENT);
    CHECK(velocity_alloc_verify(&rep, 4) ==
          VELOCITY_ALLOC_ERR_INVALID_ARGUMENT);
    CHECK(velocity_alloc_verify(&rep, sizeof(rep) - 1u) ==
          VELOCITY_ALLOC_ERR_INVALID_ARGUMENT);
    CHECK(velocity_alloc_verify(NULL, 0) == VELOCITY_ALLOC_OK);
    CHECK(velocity_alloc_verify(&rep, sizeof(rep)) == VELOCITY_ALLOC_OK);
    CHECK(rep.struct_size == sizeof(rep));
    CHECK(rep.abi_version == VELOCITY_ALLOC_VERIFY_ABI_VERSION);
}

static void test_slab_reclamation(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.live_allocations == 0u);
    CHECK(base.slabs_current == 0u);
    CHECK(base.cached_blocks == 0u);
    verify_ok();

    enum { COUNT = 900 };
    static unsigned char* blocks[COUNT];
    for (int i = 0; i < COUNT; ++i) {
        blocks[i] = (unsigned char*)velocity_alloc_malloc(512);
        CHECK(blocks[i] != NULL);
        if (blocks[i]) {
            blocks[i][0] = (unsigned char)(i & 0xFF);
            blocks[i][511] = (unsigned char)((i * 7) & 0xFF);
        }
    }
    velocity_alloc_snapshot live;
    snapshot_ok(&live);
    CHECK(live.live_allocations == COUNT);
    CHECK(live.slabs_current >= base.slabs_current + 2u);
    CHECK(live.slab_bytes_current > 0u);
    CHECK(live.bytes_usable_live >= live.bytes_live);
    CHECK(live.fragmentation_overhead_bytes ==
          live.bytes_usable_live - live.bytes_live);
    CHECK(live.retained_bytes_current > 0u);
    verify_ok();

    for (int i = 1; i < COUNT; ++i) {
        if (blocks[i]) velocity_alloc_free(blocks[i]);
    }
    velocity_alloc_snapshot mid;
    snapshot_ok(&mid);
    CHECK(mid.live_allocations == 1u);
    CHECK(mid.slabs_current < live.slabs_current);
    CHECK(mid.slabs_reclaimed_total > base.slabs_reclaimed_total);
    CHECK(mid.slab_bytes_reclaimed_total > base.slab_bytes_reclaimed_total);
    CHECK(mid.reclaimed_bytes_total > base.reclaimed_bytes_total);
    CHECK(mid.slabs_current >= 1u);
    CHECK(mid.slabs_current + mid.slabs_reclaimed_total ==
          mid.slabs_mapped_total);
    CHECK(blocks[0] && blocks[0][0] == 0x00 && blocks[0][511] == 0x00);
    verify_ok();

    velocity_alloc_free(blocks[0]);
    uint64_t flushed = velocity_alloc_flush_thread_cache();
    CHECK(flushed == 16u);
    velocity_alloc_snapshot end;
    snapshot_ok(&end);
    CHECK(end.live_allocations == 0u);
    CHECK(end.slabs_current == 0u);
    CHECK(end.slab_bytes_current == 0u);
    CHECK(end.cached_blocks == 0u);
    CHECK(end.retained_bytes_current == 0u);
    CHECK(end.slabs_reclaimed_total >= base.slabs_reclaimed_total + 2u);
    CHECK(end.slab_bytes_reclaimed_total >= live.slab_bytes_current);
    CHECK(end.mapped_bytes_current == 0u);
    CHECK(end.live_allocations == 0u);
    CHECK(end.bytes_usable_live == 0u);
    CHECK(end.slabs_mapped_total ==
          end.slabs_reclaimed_total + end.slabs_current);
    CHECK(end.mapped_bytes_current ==
          end.slab_bytes_current + end.large_bytes_current);
    CHECK(end.reclaimed_bytes_total >= end.slab_bytes_reclaimed_total);
    verify_ok();
}

struct cross_flush_arg {
    int mode; /* 0: allocate+free in worker; 1: free main blocks in worker */
    int count;
    void** blocks;
    int failures;
};

static void* cross_flush_worker(void* arg) {
    struct cross_flush_arg* a = (struct cross_flush_arg*)arg;
    if (a->mode == 0) {
        for (int i = 0; i < a->count; ++i) {
            unsigned char* p = (unsigned char*)velocity_alloc_malloc(384);
            if (!p) {
                a->failures++;
                continue;
            }
            p[0] = 0x11;
            p[383] = 0x22;
            if (p[0] != 0x11 || p[383] != 0x22) a->failures++;
            velocity_alloc_free(p);
        }
    } else {
        for (int i = 0; i < a->count; ++i) {
            unsigned char* p = (unsigned char*)a->blocks[i];
            if (!p) continue;
            if (p[0] != 0x33 || p[383] != 0x44) a->failures++;
            velocity_alloc_free(p);
        }
    }
    return NULL;
}

static void test_cross_thread_flush(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.slabs_current == 0u);

    struct cross_flush_arg in_thread = {0, 600, NULL, 0};
    pthread_t t;
    CHECK(pthread_create(&t, NULL, cross_flush_worker, &in_thread) == 0);
    pthread_join(t, NULL);
    CHECK(in_thread.failures == 0);
    velocity_alloc_snapshot after_in;
    snapshot_ok(&after_in);
    CHECK(after_in.live_allocations == 0u);
    CHECK(after_in.cached_blocks == 0u);
    CHECK(after_in.slabs_current == 0u);
    CHECK(after_in.slabs_reclaimed_total > base.slabs_reclaimed_total);
    verify_ok();

    enum { COUNT = 600 };
    static void* blocks[COUNT];
    for (int i = 0; i < COUNT; ++i) {
        unsigned char* p = (unsigned char*)velocity_alloc_malloc(384);
        blocks[i] = p;
        CHECK(p != NULL);
        if (p) {
            p[0] = 0x33;
            p[383] = 0x44;
        }
    }
    struct cross_flush_arg free_in_worker = {1, COUNT, blocks, 0};
    CHECK(pthread_create(&t, NULL, cross_flush_worker, &free_in_worker) == 0);
    pthread_join(t, NULL);
    CHECK(free_in_worker.failures == 0);
    velocity_alloc_snapshot after_cross;
    snapshot_ok(&after_cross);
    CHECK(after_cross.live_allocations == 0u);
    CHECK(after_cross.cached_blocks == 0u);
    CHECK(after_cross.slabs_current == 0u);
    CHECK(after_cross.bytes_live == 0u);
    CHECK(after_cross.bytes_usable_live == 0u);
    CHECK(after_cross.slabs_mapped_total ==
          after_cross.slabs_reclaimed_total + after_cross.slabs_current);
    verify_ok();
}

static void test_cache_overflow_ownership(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.slabs_current == 0u);
    CHECK(base.cached_blocks == 0u);

    enum { COUNT = 64 };
    void* blocks[COUNT];
    for (int i = 0; i < COUNT; ++i) {
        blocks[i] = velocity_alloc_malloc(100);
        CHECK(blocks[i] != NULL);
    }
    for (int i = 0; i < COUNT; ++i) {
        if (blocks[i]) velocity_alloc_free(blocks[i]);
    }
    velocity_alloc_snapshot cached;
    snapshot_ok(&cached);
    /* The TLS cache holds at most 16 blocks per class; the rest go global. */
    CHECK(cached.cached_blocks <= 16u);
    CHECK(cached.cached_blocks > 0u);
    CHECK(cached.live_allocations == 0u);
    CHECK(cached.retained_bytes_current > 0u);
    verify_ok();

    uint64_t flushed = velocity_alloc_flush_thread_cache();
    CHECK(flushed == cached.cached_blocks);
    velocity_alloc_snapshot end;
    snapshot_ok(&end);
    CHECK(end.cached_blocks == 0u);
    CHECK(end.cached_bytes == 0u);
    CHECK(end.slabs_current == 0u);
    CHECK(end.mapped_bytes_current == 0u);
    CHECK(end.live_allocations == 0u);
    CHECK(end.bytes_live == 0u);
    CHECK(end.bytes_usable_live == 0u);
    CHECK(end.slabs_mapped_total ==
          end.slabs_reclaimed_total + end.slabs_current);
    verify_ok();
}

static void* concurrent_worker(void* arg) {
    uint64_t state =
        (uint64_t)(uintptr_t)arg * 0x9e3779b97f4a7c15ULL + 7u;
    for (int round = 0; round < 500; ++round) {
        enum { LIVE = 10 };
        unsigned char* ptrs[LIVE];
        size_t sizes[LIVE];
        memset(ptrs, 0, sizeof(ptrs));
        for (int i = 0; i < LIVE; ++i) {
            uint64_t r = next_rand(&state);
            if ((r & 15u) == 0u) {
                size_t align = (size_t)1u << (4u + (r % 5u));
                sizes[i] = 32u + (size_t)((r >> 8) % 2000u);
                ptrs[i] = (unsigned char*)velocity_alloc_aligned_alloc(
                    align, sizes[i]);
                if (ptrs[i]) CHECK(((uintptr_t)ptrs[i] % align) == 0u);
            } else {
                sizes[i] = (size_t)((r >> 8) % 12000u) + 2u;
                ptrs[i] = (unsigned char*)velocity_alloc_malloc(sizes[i]);
            }
            CHECK(ptrs[i] != NULL);
            if (ptrs[i]) {
                ptrs[i][0] = 0x7A;
                ptrs[i][sizes[i] - 1] = 0xA7;
            }
            if ((i % 4) == 0 && ptrs[i]) {
                size_t ns = sizes[i] + 128u;
                unsigned char* grown = (unsigned char*)velocity_alloc_realloc(
                    ptrs[i], ns);
                if (grown) {
                    ptrs[i] = grown;
                    sizes[i] = ns;
                    grown[ns - 1] = 0xA7;
                    CHECK(grown[0] == 0x7A);
                }
            }
        }
        for (int i = 0; i < LIVE; ++i) {
            if (ptrs[i]) {
                CHECK(ptrs[i][0] == 0x7A);
                CHECK(ptrs[i][sizes[i] - 1] == 0xA7);
                velocity_alloc_free(ptrs[i]);
            }
        }
    }
    return NULL;
}

static void test_concurrent_snapshot_verify(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);

    enum { THREADS = 4 };
    pthread_t threads[THREADS];
    for (long i = 0; i < THREADS; ++i) {
        CHECK(pthread_create(&threads[i], NULL, concurrent_worker,
                             (void*)(uintptr_t)(i + 1)) == 0);
    }
    for (int iter = 0; iter < 60; ++iter) {
        velocity_alloc_snapshot snap;
        snapshot_ok(&snap);
        CHECK(snap.abi_version == VELOCITY_ALLOC_SNAPSHOT_ABI_VERSION);
        uint64_t overhead =
            snap.bytes_usable_live > snap.bytes_live
                ? snap.bytes_usable_live - snap.bytes_live
                : 0u;
        CHECK(snap.fragmentation_overhead_bytes == overhead);
        CHECK(snap.slabs_current <= snap.slabs_mapped_total);
        CHECK(snap.slab_bytes_current <= snap.slab_bytes_mapped_total);
        velocity_alloc_verify_report rep;
        memset(&rep, 0, sizeof(rep));
        velocity_alloc_status st =
            velocity_alloc_verify(&rep, sizeof(rep));
        if (st != VELOCITY_ALLOC_OK) {
            fprintf(stderr, "concurrent verify failed: status=%d msg=%s\n",
                    (int)st, rep.message);
        }
        CHECK(st == VELOCITY_ALLOC_OK);
        CHECK(rep.ok == 1u);
    }
    for (int i = 0; i < THREADS; ++i) pthread_join(threads[i], NULL);

    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot end;
    snapshot_ok(&end);
    CHECK(end.live_allocations == base.live_allocations);
    CHECK(end.bytes_live == base.bytes_live);
    CHECK(end.cached_blocks == 0u);
    verify_ok();
}

static void test_long_multithreaded_stress(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);

    enum { THREADS = 6 };
    pthread_t threads[THREADS];
    for (long i = 0; i < THREADS; ++i) {
        CHECK(pthread_create(&threads[i], NULL, concurrent_worker,
                             (void*)(uintptr_t)(i + 100)) == 0);
    }
    for (int i = 0; i < THREADS; ++i) pthread_join(threads[i], NULL);
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot end;
    snapshot_ok(&end);
    CHECK(end.live_allocations == base.live_allocations);
    CHECK(end.bytes_live == 0u);
    CHECK(end.bytes_usable_live == 0u);
    CHECK(end.cached_blocks == 0u);
    CHECK(end.slabs_current == 0u);
    verify_ok();
}

static void test_reset_stats_preserves_gauges(void) {
    (void)velocity_alloc_flush_thread_cache();
    void* p = velocity_alloc_malloc(300);
    CHECK(p != NULL);
    if (!p) return;
    velocity_alloc_snapshot before;
    snapshot_ok(&before);
    CHECK(before.live_allocations == 1u);
    CHECK(before.bytes_live == 300u);
    velocity_alloc_reset_stats();
    velocity_alloc_snapshot after;
    snapshot_ok(&after);
    CHECK(after.alloc_calls == 0u);
    CHECK(after.free_calls == 0u);
    CHECK(after.live_allocations == before.live_allocations);
    CHECK(after.bytes_live == before.bytes_live);
    CHECK(after.bytes_usable_live == before.bytes_usable_live);
    CHECK(after.slabs_current == before.slabs_current);
    CHECK(after.slab_bytes_current == before.slab_bytes_current);
    CHECK(after.mapped_bytes_current == before.mapped_bytes_current);
    CHECK(after.bytes_live_peak == after.bytes_live);
    velocity_alloc_free(p);
    (void)velocity_alloc_flush_thread_cache();
    verify_ok();
}


static void* short_lived_worker(void* arg) {
    uint64_t state =
        (uint64_t)(uintptr_t)arg * 0x9e3779b97f4a7c15ULL + 0x55u;
    for (int round = 0; round < 100; ++round) {
        enum { LIVE = 8 };
        unsigned char* ptrs[LIVE];
        size_t sizes[LIVE];
        for (int i = 0; i < LIVE; ++i) {
            uint64_t r = next_rand(&state);
            sizes[i] = 16u + (size_t)(r % 8192u);
            ptrs[i] = (unsigned char*)velocity_alloc_malloc(sizes[i]);
            CHECK(ptrs[i] != NULL);
            if (ptrs[i]) {
                ptrs[i][0] = 0x21;
                ptrs[i][sizes[i] - 1] = 0x12;
            }
        }
        for (int i = 0; i < LIVE; ++i) {
            if (ptrs[i]) {
                CHECK(ptrs[i][0] == 0x21);
                CHECK(ptrs[i][sizes[i] - 1] == 0x12);
                velocity_alloc_free(ptrs[i]);
            }
        }
    }
    return NULL;
}

static _Atomic int g_churn_stop = 0;

static void* verify_loop_worker(void* arg) {
    (void)arg;
    while (!atomic_load_explicit(&g_churn_stop, memory_order_relaxed)) {
        velocity_alloc_snapshot snap;
        snapshot_ok(&snap);
        CHECK(snap.slabs_current <= snap.slabs_mapped_total);
        velocity_alloc_verify_report rep;
        memset(&rep, 0, sizeof(rep));
        velocity_alloc_status st =
            velocity_alloc_verify(&rep, sizeof(rep));
        if (st != VELOCITY_ALLOC_OK) {
            fprintf(stderr,
                    "verify during churn failed: status=%d msg=%s\n",
                    (int)st, rep.message);
        }
        CHECK(st == VELOCITY_ALLOC_OK);
        CHECK(rep.ok == 1u);
        sched_yield();
    }
    return NULL;
}

static void test_verify_during_thread_churn(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.live_allocations == 0u);

    atomic_store_explicit(&g_churn_stop, 0, memory_order_relaxed);
    pthread_t verifier;
    CHECK(pthread_create(&verifier, NULL, verify_loop_worker, NULL) == 0);
    for (int round = 0; round < 24; ++round) {
        pthread_t worker;
        CHECK(pthread_create(&worker, NULL, short_lived_worker,
                             (void*)(uintptr_t)(round + 1)) == 0);
        pthread_join(worker, NULL);
    }
    atomic_store_explicit(&g_churn_stop, 1, memory_order_relaxed);
    pthread_join(verifier, NULL);

    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot end;
    snapshot_ok(&end);
    CHECK(end.live_allocations == 0u);
    CHECK(end.bytes_live == 0u);
    CHECK(end.cached_blocks == 0u);
    CHECK(end.slabs_current == 0u);
    verify_ok();
}

static void test_fragmentation_alignment_edges(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.slabs_current == 0u);

    enum { N = 1200 };
    static unsigned char* blocks[N];
    static size_t sizes[N];
    uint64_t state = 0xabcdef123456789ULL;
    uint64_t requested = 0u;
    for (int i = 0; i < N; ++i) {
        uint64_t r = next_rand(&state);
        sizes[i] = 1u + (size_t)(r % 4096u);
        blocks[i] = (unsigned char*)velocity_alloc_malloc(sizes[i]);
        CHECK(blocks[i] != NULL);
        if (blocks[i]) {
            blocks[i][0] = (unsigned char)(i & 0xFF);
            blocks[i][sizes[i] - 1] = (unsigned char)((i >> 3) & 0xFF);
            requested += sizes[i];
        }
    }
    for (int i = 0; i < N; i += 2) {
        if (blocks[i]) {
            CHECK(blocks[i][0] == (unsigned char)(i & 0xFF));
            velocity_alloc_free(blocks[i]);
            blocks[i] = NULL;
            requested -= sizes[i];
        }
    }
    velocity_alloc_snapshot frag;
    snapshot_ok(&frag);
    CHECK(frag.live_allocations == (uint64_t)(N / 2));
    CHECK(frag.bytes_live == requested);
    CHECK(frag.bytes_usable_live >= frag.bytes_live);
    CHECK(frag.fragmentation_overhead_bytes ==
          frag.bytes_usable_live - frag.bytes_live);
    CHECK(frag.retained_bytes_current > 0u);
    CHECK(frag.slabs_current > 0u);
    verify_ok();

    for (int i = 0; i < N; ++i) {
        if (blocks[i]) {
            CHECK(blocks[i][0] == (unsigned char)(i & 0xFF));
            CHECK(blocks[i][sizes[i] - 1] ==
                  (unsigned char)((i >> 3) & 0xFF));
            velocity_alloc_free(blocks[i]);
            blocks[i] = NULL;
        }
    }
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot empty;
    snapshot_ok(&empty);
    CHECK(empty.live_allocations == 0u);
    CHECK(empty.bytes_live == 0u);
    CHECK(empty.slabs_current == 0u);
    CHECK(empty.mapped_bytes_current == 0u);

    /* Over-aligned in-place shrink then grow preserves alignment and data. */
    unsigned char* aligned =
        (unsigned char*)velocity_alloc_aligned_alloc(4096, 3000);
    CHECK(aligned != NULL);
    if (aligned) {
        CHECK(((uintptr_t)aligned % 4096u) == 0u);
        for (size_t i = 0; i < 3000; ++i) aligned[i] = (unsigned char)(i & 0xFF);
        unsigned char* shrunk =
            (unsigned char*)velocity_alloc_realloc(aligned, 128);
        CHECK(shrunk == aligned);
        if (shrunk) {
            CHECK(((uintptr_t)shrunk % 4096u) == 0u);
            for (size_t i = 0; i < 128; ++i) {
                CHECK(shrunk[i] == (unsigned char)(i & 0xFF));
                shrunk[i] = (unsigned char)(255u - (i & 0xFF));
            }
            unsigned char* regrown =
                (unsigned char*)velocity_alloc_realloc(shrunk, 2000);
            CHECK(regrown != NULL);
            if (regrown) {
                CHECK(((uintptr_t)regrown % 4096u) == 0u);
                for (size_t i = 0; i < 128; ++i) {
                    CHECK(regrown[i] == (unsigned char)(255u - (i & 0xFF)));
                }
                velocity_alloc_free(regrown);
            }
        }
    }
    /* Small -> large -> small realloc edge. */
    unsigned char* p = (unsigned char*)velocity_alloc_malloc(64);
    CHECK(p != NULL);
    if (p) {
        memset(p, 0x5A, 64);
        p = (unsigned char*)velocity_alloc_realloc(p, 70000);
        CHECK(p != NULL);
        if (p) {
            for (size_t i = 0; i < 64; ++i) CHECK(p[i] == 0x5A);
            p = (unsigned char*)velocity_alloc_realloc(p, 32);
            CHECK(p != NULL);
            if (p) {
                for (size_t i = 0; i < 32; ++i) CHECK(p[i] == 0x5A);
                velocity_alloc_free(p);
            }
        }
    }
    (void)velocity_alloc_flush_thread_cache();
    snapshot_ok(&empty);
    CHECK(empty.live_allocations == 0u);
    CHECK(empty.bytes_live == 0u);
    CHECK(empty.slabs_current == 0u);
    verify_ok();
}


/* Phase 17: exhaustive size-class boundary accounting (fast direct mapping). */
static void test_class_mapping_boundaries(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.live_allocations == 0u);

    for (size_t size = 1u; size <= 32768u; ++size) {
        unsigned char* p = (unsigned char*)velocity_alloc_malloc(size);
        CHECK(p != NULL);
        if (!p) continue;
        CHECK(((uintptr_t)p % 16u) == 0u);
        size_t usable = velocity_alloc_usable_size(p);
        CHECK(usable >= size);
        CHECK(usable <= 32768u);
        p[0] = (unsigned char)(size & 0xFFu);
        CHECK(p[0] == (unsigned char)(size & 0xFFu));
        if (size > 1u) {
            p[size - 1u] = (unsigned char)((size >> 8u) & 0xFFu);
            CHECK(p[size - 1u] == (unsigned char)((size >> 8u) & 0xFFu));
        }
        velocity_alloc_free(p);
    }
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot end;
    snapshot_ok(&end);
    CHECK(end.live_allocations == 0u);
    CHECK(end.bytes_live == 0u);
    CHECK(end.slabs_current == 0u);
    CHECK(end.mapped_bytes_current == 0u);
    verify_ok();
}

struct flush_race_arg {
    int id;
    struct handoff* handoffs;
    int handoff_count;
    _Atomic int* handoff_index;
    _Atomic int* stop;
};

static void* flush_race_worker(void* arg) {
    struct flush_race_arg* a = (struct flush_race_arg*)arg;
    uint64_t state = (uint64_t)(uintptr_t)(a->id + 1) * 0x9e3779b97f4a7c15ULL;
    for (int round = 0; round < 160; ++round) {
        enum { LIVE = 8 };
        unsigned char* ptrs[LIVE];
        size_t sizes[LIVE];
        for (int i = 0; i < LIVE; ++i) {
            uint64_t r = next_rand(&state);
            sizes[i] = 17u + (size_t)(r % 1800u);
            ptrs[i] = (unsigned char*)velocity_alloc_malloc(sizes[i]);
            CHECK(ptrs[i] != NULL);
            if (ptrs[i]) {
                ptrs[i][0] = 0x31;
                ptrs[i][sizes[i] - 1u] = 0x13;
            }
            if ((i % 3) == 0 && ptrs[i]) {
                size_t grown_size = sizes[i] + 48u;
                unsigned char* grown = (unsigned char*)velocity_alloc_realloc(
                    ptrs[i], grown_size);
                if (grown) {
                    ptrs[i] = grown;
                    sizes[i] = grown_size;
                    grown[0] = 0x31;
                    grown[grown_size - 1u] = 0x13;
                }
            }
        }
        for (int i = 0; i < LIVE; ++i) {
            if (ptrs[i]) {
                CHECK(ptrs[i][0] == 0x31);
                CHECK(ptrs[i][sizes[i] - 1u] == 0x13);
                velocity_alloc_free(ptrs[i]);
            }
        }
        if ((round % 5) == 0) {
            (void)velocity_alloc_flush_thread_cache();
        }
        for (;;) {
            int idx = atomic_fetch_add_explicit(a->handoff_index, 1,
                                                memory_order_relaxed);
            if (idx >= a->handoff_count) break;
            struct handoff* h = &a->handoffs[idx];
            if (h->ptr) {
                CHECK(((unsigned char*)h->ptr)[0] == 0x5D);
                CHECK(((unsigned char*)h->ptr)[h->size - 1u] == 0xD5);
                velocity_alloc_free(h->ptr);
            }
        }
        if ((round % 9) == 0) {
            velocity_alloc_snapshot snap;
            snapshot_ok(&snap);
            CHECK(snap.slabs_current <= snap.slabs_mapped_total);
        }
        if (atomic_load_explicit(a->stop, memory_order_relaxed)) break;
    }
    return NULL;
}

static void test_cache_flush_races(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.live_allocations == 0u);
    CHECK(base.slabs_current == 0u);

    enum { HANDOFFS = 160, THREADS = 4 };
    static struct handoff handoffs[HANDOFFS];
    for (int i = 0; i < HANDOFFS; ++i) {
        size_t size = 128u + (size_t)(i % 5) * 128u;
        unsigned char* p = (unsigned char*)velocity_alloc_malloc(size);
        CHECK(p != NULL);
        if (p) {
            p[0] = 0x5D;
            p[size - 1u] = 0xD5;
        }
        handoffs[i].ptr = p;
        handoffs[i].size = size;
    }
    _Atomic int handoff_index = 0;
    atomic_store_explicit(&g_churn_stop, 0, memory_order_relaxed);
    pthread_t verifier;
    CHECK(pthread_create(&verifier, NULL, verify_loop_worker, NULL) == 0);

    pthread_t workers[THREADS];
    struct flush_race_arg args[THREADS];
    for (int t = 0; t < THREADS; ++t) {
        args[t].id = t;
        args[t].handoffs = handoffs;
        args[t].handoff_count = HANDOFFS;
        args[t].handoff_index = &handoff_index;
        args[t].stop = &g_churn_stop;
        CHECK(pthread_create(&workers[t], NULL, flush_race_worker,
                             &args[t]) == 0);
    }
    for (int t = 0; t < THREADS; ++t) pthread_join(workers[t], NULL);
    atomic_store_explicit(&g_churn_stop, 1, memory_order_relaxed);
    pthread_join(verifier, NULL);

    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot end;
    snapshot_ok(&end);
    CHECK(end.live_allocations == 0u);
    CHECK(end.bytes_live == 0u);
    CHECK(end.cached_blocks == 0u);
    CHECK(end.slabs_current == 0u);
    CHECK(end.mapped_bytes_current == 0u);
    verify_ok();
}

static void* tls_exit_worker(void* arg) {
    int id = (int)(uintptr_t)arg;
    enum { COUNT = 24 };
    unsigned char* ptrs[COUNT];
    for (int i = 0; i < COUNT; ++i) {
        size_t size = 192u + (size_t)((id + i) % 4) * 64u;
        ptrs[i] = (unsigned char*)velocity_alloc_malloc(size);
        CHECK(ptrs[i] != NULL);
        if (ptrs[i]) {
            ptrs[i][0] = (unsigned char)(id + 1);
            ptrs[i][size - 1u] = (unsigned char)(id + 2);
        }
    }
    for (int i = 0; i < COUNT; ++i) {
        if (ptrs[i]) {
            CHECK(ptrs[i][0] == (unsigned char)(id + 1));
            velocity_alloc_free(ptrs[i]);
        }
    }
    /* Exit with populated TLS caches so the destructor must flush/reclaim. */
    return NULL;
}

static void test_tls_destructor_flush_burst(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.live_allocations == 0u);

    atomic_store_explicit(&g_churn_stop, 0, memory_order_relaxed);
    pthread_t verifier;
    CHECK(pthread_create(&verifier, NULL, verify_loop_worker, NULL) == 0);
    enum { THREADS = 8 };
    for (int round = 0; round < 6; ++round) {
        pthread_t tids[THREADS];
        for (int t = 0; t < THREADS; ++t) {
            CHECK(pthread_create(&tids[t], NULL, tls_exit_worker,
                                 (void*)(uintptr_t)(round * THREADS + t)) ==
                  0);
        }
        for (int t = 0; t < THREADS; ++t) pthread_join(tids[t], NULL);
    }
    atomic_store_explicit(&g_churn_stop, 1, memory_order_relaxed);
    pthread_join(verifier, NULL);

    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot end;
    snapshot_ok(&end);
    CHECK(end.live_allocations == 0u);
    CHECK(end.bytes_live == 0u);
    CHECK(end.cached_blocks == 0u);
    CHECK(end.slabs_current == 0u);
    CHECK(end.mapped_bytes_current == 0u);
    verify_ok();
}

static void test_partial_slab_reclamation_safety(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.slabs_current == 0u);

    enum { COUNT = 1200 };
    static unsigned char* blocks[COUNT];
    for (int i = 0; i < COUNT; ++i) {
        blocks[i] = (unsigned char*)velocity_alloc_malloc(512);
        CHECK(blocks[i] != NULL);
        if (blocks[i]) {
            blocks[i][0] = (unsigned char)(i & 0xFF);
            blocks[i][511] = (unsigned char)((i * 5) & 0xFF);
        }
    }
    velocity_alloc_snapshot live;
    snapshot_ok(&live);
    CHECK(live.live_allocations == COUNT);
    CHECK(live.slabs_current >= 2u);
    CHECK(live.mapped_bytes_current >= live.slab_bytes_current);

    for (int i = 0; i < COUNT; ++i) {
        if ((i % 4) != 0 && blocks[i]) {
            CHECK(blocks[i][0] == (unsigned char)(i & 0xFF));
            CHECK(blocks[i][511] == (unsigned char)((i * 5) & 0xFF));
            velocity_alloc_free(blocks[i]);
            blocks[i] = NULL;
        }
    }
    velocity_alloc_snapshot partial;
    snapshot_ok(&partial);
    CHECK(partial.live_allocations == (uint64_t)(COUNT / 4));
    CHECK(partial.slabs_current >= 1u);
    CHECK(partial.slab_bytes_current > 0u);
    CHECK(partial.mapped_bytes_current > 0u);
    CHECK(partial.retained_bytes_current > 0u);
    verify_ok();

    /* Reuse holes while other blocks remain live: layout/metadata must stay
       valid, and freed blocks must never be decommitted underneath reuse. */
    enum { REFILL = 300 };
    static unsigned char* refill[REFILL];
    for (int i = 0; i < REFILL; ++i) {
        refill[i] = (unsigned char*)velocity_alloc_malloc(512);
        CHECK(refill[i] != NULL);
        if (refill[i]) {
            refill[i][0] = 0xA7;
            refill[i][511] = 0x7A;
        }
    }
    for (int i = 0; i < COUNT; ++i) {
        if (blocks[i]) {
            CHECK(blocks[i][0] == (unsigned char)(i & 0xFF));
            CHECK(blocks[i][511] == (unsigned char)((i * 5) & 0xFF));
        }
    }
    for (int i = 0; i < REFILL; ++i) {
        if (refill[i]) {
            CHECK(refill[i][0] == 0xA7);
            CHECK(refill[i][511] == 0x7A);
            velocity_alloc_free(refill[i]);
        }
    }
    verify_ok();

    for (int i = 0; i < COUNT; ++i) {
        if (blocks[i]) {
            CHECK(blocks[i][0] == (unsigned char)(i & 0xFF));
            CHECK(blocks[i][511] == (unsigned char)((i * 5) & 0xFF));
            velocity_alloc_free(blocks[i]);
            blocks[i] = NULL;
        }
    }
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot end;
    snapshot_ok(&end);
    CHECK(end.live_allocations == 0u);
    CHECK(end.bytes_live == 0u);
    CHECK(end.slabs_current == 0u);
    CHECK(end.slab_bytes_current == 0u);
    CHECK(end.mapped_bytes_current == 0u);
    CHECK(end.cached_blocks == 0u);
    verify_ok();
}

static void* phase17_long_worker(void* arg) {
    uint64_t state = (uint64_t)(uintptr_t)arg * 0xd6e8feb86659fd93ULL + 13u;
    for (int round = 0; round < 500; ++round) {
        enum { LIVE = 10 };
        unsigned char* ptrs[LIVE];
        size_t sizes[LIVE];
        for (int i = 0; i < LIVE; ++i) {
            uint64_t r = next_rand(&state);
            if ((r & 7u) == 0u) {
                size_t align = (size_t)1u << (4u + (r % 4u));
                sizes[i] = 24u + (size_t)((r >> 8) % 1800u);
                ptrs[i] = (unsigned char*)velocity_alloc_aligned_alloc(
                    align, sizes[i]);
                if (ptrs[i]) CHECK(((uintptr_t)ptrs[i] % align) == 0u);
            } else {
                sizes[i] = 8u + (size_t)((r >> 8) % 9000u);
                ptrs[i] = (unsigned char*)velocity_alloc_malloc(sizes[i]);
            }
            CHECK(ptrs[i] != NULL);
            if (ptrs[i]) {
                ptrs[i][0] = 0x61;
                ptrs[i][sizes[i] - 1u] = 0x16;
            }
            if ((i % 5) == 0 && ptrs[i]) {
                size_t ns = sizes[i] + 96u;
                unsigned char* grown = (unsigned char*)velocity_alloc_realloc(
                    ptrs[i], ns);
                if (grown) {
                    ptrs[i] = grown;
                    sizes[i] = ns;
                    grown[ns - 1u] = 0x16;
                    CHECK(grown[0] == 0x61);
                }
            }
        }
        for (int i = 0; i < LIVE; ++i) {
            if (ptrs[i]) {
                CHECK(ptrs[i][0] == 0x61);
                CHECK(ptrs[i][sizes[i] - 1u] == 0x16);
                velocity_alloc_free(ptrs[i]);
            }
        }
        if ((round % 64) == 0) {
            (void)velocity_alloc_flush_thread_cache();
        }
    }
    return NULL;
}

static void test_phase17_long_stress(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.live_allocations == 0u);

    enum { THREADS = 8 };
    pthread_t tids[THREADS];
    atomic_store_explicit(&g_churn_stop, 0, memory_order_relaxed);
    pthread_t verifier;
    CHECK(pthread_create(&verifier, NULL, verify_loop_worker, NULL) == 0);
    for (int t = 0; t < THREADS; ++t) {
        CHECK(pthread_create(&tids[t], NULL, phase17_long_worker,
                             (void*)(uintptr_t)(t + 1)) == 0);
    }
    for (int t = 0; t < THREADS; ++t) pthread_join(tids[t], NULL);
    atomic_store_explicit(&g_churn_stop, 1, memory_order_relaxed);
    pthread_join(verifier, NULL);

    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot end;
    snapshot_ok(&end);
    CHECK(end.live_allocations == 0u);
    CHECK(end.bytes_live == 0u);
    CHECK(end.cached_blocks == 0u);
    CHECK(end.slabs_current == 0u);
    CHECK(end.mapped_bytes_current == 0u);
    verify_ok();
}

/* ---------- Phase 18 remote-free concurrency and lifecycle tests ---------- */

struct phase18_block {
    void* ptr;
    size_t size;
};

struct remote_free_batch_arg {
    struct phase18_block* blocks;
    size_t count;
    size_t begin;
    size_t end;
    int flush_periodically;
    int failures;
};

static void* remote_free_batch_worker(void* arg) {
    struct remote_free_batch_arg* a = (struct remote_free_batch_arg*)arg;
    a->failures = 0;
    size_t n = 0;
    for (size_t i = a->begin; i < a->end; ++i) {
        unsigned char* p = (unsigned char*)a->blocks[i].ptr;
        if (!p) {
            a->failures++;
            continue;
        }
        if (p[0] != 0x5A || p[a->blocks[i].size - 1u] != 0xA5) {
            a->failures++;
        }
        velocity_alloc_free(p);
        ++n;
        if (a->flush_periodically && (n % 64u) == 0u) {
            (void)velocity_alloc_flush_thread_cache();
        }
    }
    /* Exit without flushing: the TLS destructor must flush remaining remote
       blocks cached by this thread. */
    return NULL;
}

struct remote_producer_arg {
    struct phase18_block* blocks;
    size_t base;
    size_t count;
    uint64_t seed;
    int failures;
};

static void* remote_producer_worker(void* arg) {
    struct remote_producer_arg* a = (struct remote_producer_arg*)arg;
    a->failures = 0;
    uint64_t state = a->seed;
    for (size_t i = 0; i < a->count; ++i) {
        uint64_t r = next_rand(&state);
        size_t size = 16u + (size_t)(r % 497u);
        unsigned char* p = (unsigned char*)velocity_alloc_malloc(size);
        if (!p) {
            a->blocks[a->base + i].ptr = NULL;
            a->failures++;
            continue;
        }
        p[0] = 0x5A;
        p[size - 1u] = 0xA5;
        a->blocks[a->base + i].ptr = p;
        a->blocks[a->base + i].size = size;
    }
    return NULL;
}

static void test_phase18_a_alloc_b_free_and_many_alloc_one_free(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.live_allocations == 0u);
    CHECK(base.slabs_current == 0u);

    /* A allocates / B frees across every small size class plus a large span,
       more blocks than the per-class cache cap to drive remote overflow. */
    enum { PER_CLASS = 24, SMALL_CLASSES = 40, LARGE_COUNT = 4 };
    enum { TOTAL = PER_CLASS * SMALL_CLASSES + LARGE_COUNT };
    static size_t class_sizes[SMALL_CLASSES] = {
        16,    32,    48,    64,    80,    96,    112,   128,
        160,   192,   224,   256,   320,   384,   448,   512,
        640,   768,   896,   1024,  1280,  1536,  1792,  2048,
        2560,  3072,  3584,  4096,  5120,  6144,  7168,  8192,
        10240, 12288, 14336, 16384, 20480, 24576, 28672, 32768,
    };
    static struct phase18_block blocks[TOTAL];
    size_t idx = 0;
    for (size_t c = 0; c < SMALL_CLASSES; ++c) {
        for (int j = 0; j < PER_CLASS; ++j) {
            size_t size = class_sizes[c];
            unsigned char* p = (unsigned char*)velocity_alloc_malloc(size);
            CHECK(p != NULL);
            if (p) {
                p[0] = 0x5A;
                p[size - 1u] = 0xA5;
            }
            blocks[idx].ptr = p;
            blocks[idx].size = size;
            ++idx;
        }
    }
    for (int j = 0; j < LARGE_COUNT; ++j) {
        size_t size = 40000u + (size_t)j * 4096u;
        unsigned char* p = (unsigned char*)velocity_alloc_malloc(size);
        CHECK(p != NULL);
        if (p) {
            p[0] = 0x5A;
            p[size - 1u] = 0xA5;
        }
        blocks[idx].ptr = p;
        blocks[idx].size = size;
        ++idx;
    }
    verify_ok();

    pthread_t free_threads[2];
    struct remote_free_batch_arg fargs[2];
    for (int t = 0; t < 2; ++t) {
        fargs[t].blocks = blocks;
        fargs[t].count = TOTAL;
        fargs[t].begin = (size_t)t * (TOTAL / 2u);
        fargs[t].end =
            t == 1 ? TOTAL : (size_t)(t + 1) * (TOTAL / 2u);
        fargs[t].flush_periodically = t == 1;
        CHECK(pthread_create(&free_threads[t], NULL,
                             remote_free_batch_worker, &fargs[t]) == 0);
    }
    for (int t = 0; t < 2; ++t) {
        pthread_join(free_threads[t], NULL);
        CHECK(fargs[t].failures == 0);
    }
    velocity_alloc_snapshot after_ab;
    snapshot_ok(&after_ab);
    CHECK(after_ab.live_allocations == 0u);
    CHECK(after_ab.bytes_live == 0u);
    CHECK(after_ab.cached_blocks == 0u);
    CHECK(after_ab.slabs_current == 0u);
    CHECK(after_ab.mapped_bytes_current == 0u);
    CHECK(after_ab.slabs_reclaimed_total > base.slabs_reclaimed_total);
    verify_ok();

    /* Many producers allocate, one thread (main) frees everything. */
    enum { PRODUCERS = 4, PER_PRODUCER = 320 };
    static struct phase18_block many[PRODUCERS * PER_PRODUCER];
    pthread_t producers[PRODUCERS];
    struct remote_producer_arg pargs[PRODUCERS];
    for (int t = 0; t < PRODUCERS; ++t) {
        pargs[t].blocks = many;
        pargs[t].base = (size_t)t * PER_PRODUCER;
        pargs[t].count = PER_PRODUCER;
        pargs[t].seed =
            0x9e3779b97f4a7c15ULL * (uint64_t)(t + 1) + 0x1234u;
        pargs[t].failures = 0;
        CHECK(pthread_create(&producers[t], NULL, remote_producer_worker,
                             &pargs[t]) == 0);
    }
    for (int t = 0; t < PRODUCERS; ++t) {
        pthread_join(producers[t], NULL);
        CHECK(pargs[t].failures == 0);
    }
    for (size_t i = 0; i < PRODUCERS * PER_PRODUCER; ++i) {
        if (many[i].ptr) {
            unsigned char* p = (unsigned char*)many[i].ptr;
            CHECK(p[0] == 0x5A);
            CHECK(p[many[i].size - 1u] == 0xA5);
            velocity_alloc_free(p);
        }
    }
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot after_many;
    snapshot_ok(&after_many);
    CHECK(after_many.live_allocations == 0u);
    CHECK(after_many.bytes_live == 0u);
    CHECK(after_many.cached_blocks == 0u);
    CHECK(after_many.slabs_current == 0u);
    CHECK(after_many.mapped_bytes_current == 0u);
    verify_ok();
}

typedef struct mpmc_item {
    void* ptr;
    size_t size;
} mpmc_item;

typedef struct mpmc_queue {
    pthread_mutex_t mu;
    pthread_cond_t not_empty;
    pthread_cond_t not_full;
    mpmc_item slots[128];
    unsigned head;
    unsigned tail;
    unsigned count;
    int producers_done;
} mpmc_queue;

struct mpmc_producer_arg {
    mpmc_queue* q;
    long count;
    uint64_t seed;
    int failures;
};

struct mpmc_consumer_arg {
    mpmc_queue* q;
    int failures;
    long consumed;
};

static void* mpmc_producer(void* arg) {
    struct mpmc_producer_arg* a = (struct mpmc_producer_arg*)arg;
    a->failures = 0;
    uint64_t state = a->seed;
    for (long i = 0; i < a->count; ++i) {
        uint64_t r = next_rand(&state);
        size_t size = 16u + (size_t)(r % 497u);
        unsigned char* p = (unsigned char*)velocity_alloc_malloc(size);
        if (!p) {
            a->failures++;
            continue;
        }
        p[0] = 0x3C;
        p[size - 1u] = 0xC3;
        pthread_mutex_lock(&a->q->mu);
        while (a->q->count >= 128u) {
            pthread_cond_wait(&a->q->not_full, &a->q->mu);
        }
        a->q->slots[a->q->tail].ptr = p;
        a->q->slots[a->q->tail].size = size;
        a->q->tail = (a->q->tail + 1u) % 128u;
        a->q->count++;
        pthread_cond_signal(&a->q->not_empty);
        pthread_mutex_unlock(&a->q->mu);
    }
    pthread_mutex_lock(&a->q->mu);
    a->q->producers_done++;
    pthread_cond_broadcast(&a->q->not_empty);
    pthread_mutex_unlock(&a->q->mu);
    return NULL;
}

static void* mpmc_consumer(void* arg) {
    struct mpmc_consumer_arg* a = (struct mpmc_consumer_arg*)arg;
    a->failures = 0;
    a->consumed = 0;
    for (;;) {
        pthread_mutex_lock(&a->q->mu);
        while (a->q->count == 0u && a->q->producers_done < 4) {
            pthread_cond_wait(&a->q->not_empty, &a->q->mu);
        }
        if (a->q->count == 0u && a->q->producers_done >= 4) {
            pthread_mutex_unlock(&a->q->mu);
            break;
        }
        mpmc_item it = a->q->slots[a->q->head];
        a->q->head = (a->q->head + 1u) % 128u;
        a->q->count--;
        pthread_cond_signal(&a->q->not_full);
        pthread_mutex_unlock(&a->q->mu);
        unsigned char* p = (unsigned char*)it.ptr;
        if (p[0] != 0x3C || p[it.size - 1u] != 0xC3) {
            a->failures++;
        }
        velocity_alloc_free(p);
        a->consumed++;
    }
    return NULL;
}

static void test_phase18_multiproducer_multiconsumer(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.live_allocations == 0u);

    enum { PRODUCERS = 4, CONSUMERS = 4 };
    mpmc_queue q;
    memset(&q, 0, sizeof(q));
    CHECK(pthread_mutex_init(&q.mu, NULL) == 0);
    CHECK(pthread_cond_init(&q.not_empty, NULL) == 0);
    CHECK(pthread_cond_init(&q.not_full, NULL) == 0);
    pthread_t producers[PRODUCERS];
    pthread_t consumers[CONSUMERS];
    struct mpmc_producer_arg pargs[PRODUCERS];
    struct mpmc_consumer_arg cargs[CONSUMERS];
    for (int t = 0; t < CONSUMERS; ++t) {
        cargs[t].q = &q;
        cargs[t].failures = 0;
        cargs[t].consumed = 0;
        CHECK(pthread_create(&consumers[t], NULL, mpmc_consumer,
                             &cargs[t]) == 0);
    }
    for (int t = 0; t < PRODUCERS; ++t) {
        pargs[t].q = &q;
        pargs[t].count = 350;
        pargs[t].seed =
            0x2545f4914f6cdd1dULL * (uint64_t)(t + 1) + 0x77u;
        pargs[t].failures = 0;
        CHECK(pthread_create(&producers[t], NULL, mpmc_producer,
                             &pargs[t]) == 0);
    }
    long total_consumed = 0;
    for (int t = 0; t < PRODUCERS; ++t) {
        pthread_join(producers[t], NULL);
        CHECK(pargs[t].failures == 0);
    }
    for (int t = 0; t < CONSUMERS; ++t) {
        pthread_join(consumers[t], NULL);
        CHECK(cargs[t].failures == 0);
        total_consumed += cargs[t].consumed;
    }
    CHECK(total_consumed == PRODUCERS * 350);
    pthread_cond_destroy(&q.not_full);
    pthread_cond_destroy(&q.not_empty);
    pthread_mutex_destroy(&q.mu);

    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot end;
    snapshot_ok(&end);
    CHECK(end.live_allocations == 0u);
    CHECK(end.bytes_live == 0u);
    CHECK(end.cached_blocks == 0u);
    CHECK(end.slabs_current == 0u);
    CHECK(end.mapped_bytes_current == 0u);
    verify_ok();
}

static void test_phase18_remote_reclamation_and_churn(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.live_allocations == 0u);
    CHECK(base.slabs_current == 0u);

    enum { ROUNDS = 6, THREADS = 4, COUNT = 600 };
    static struct phase18_block blocks[COUNT];
    atomic_store_explicit(&g_churn_stop, 0, memory_order_relaxed);
    pthread_t verifier;
    CHECK(pthread_create(&verifier, NULL, verify_loop_worker, NULL) == 0);
    for (int round = 0; round < ROUNDS; ++round) {
        for (int i = 0; i < COUNT; ++i) {
            size_t size = 512u; /* multiple slabs per round */
            unsigned char* p = (unsigned char*)velocity_alloc_malloc(size);
            CHECK(p != NULL);
            if (p) {
                p[0] = 0x5A;
                p[size - 1u] = 0xA5;
            }
            blocks[i].ptr = p;
            blocks[i].size = size;
        }
        pthread_t tids[THREADS];
        struct remote_free_batch_arg args[THREADS];
        for (int t = 0; t < THREADS; ++t) {
            args[t].blocks = blocks;
            args[t].count = COUNT;
            args[t].begin = (size_t)t * (COUNT / THREADS);
            args[t].end = t == THREADS - 1
                              ? COUNT
                              : (size_t)(t + 1) * (COUNT / THREADS);
            args[t].flush_periodically = (t % 2) == 0;
            CHECK(pthread_create(&tids[t], NULL, remote_free_batch_worker,
                                 &args[t]) == 0);
        }
        for (int t = 0; t < THREADS; ++t) {
            pthread_join(tids[t], NULL);
            CHECK(args[t].failures == 0);
        }
        velocity_alloc_snapshot after;
        snapshot_ok(&after);
        CHECK(after.live_allocations == 0u);
        CHECK(after.bytes_live == 0u);
        CHECK(after.cached_blocks == 0u);
        CHECK(after.slabs_current == 0u);
        CHECK(after.slab_bytes_current == 0u);
        CHECK(after.mapped_bytes_current == 0u);
        CHECK(after.slabs_reclaimed_total > base.slabs_reclaimed_total);
    }
    atomic_store_explicit(&g_churn_stop, 1, memory_order_relaxed);
    pthread_join(verifier, NULL);

    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot end;
    snapshot_ok(&end);
    CHECK(end.live_allocations == 0u);
    CHECK(end.cached_blocks == 0u);
    CHECK(end.slabs_current == 0u);
    verify_ok();
}


struct phase19_block {
    unsigned char* ptr;
    size_t size;
};

struct phase19_arg {
    int id;
    int threads;
    int rounds;
    struct phase19_block* blocks; /* threads * batch */
    size_t batch;
    pthread_barrier_t* barrier;
    uint64_t state;
    uint64_t failures;
};

static const size_t p19_sizes[] = {
    16u,    32u,    48u,    64u,    96u,    128u,   192u,   256u,
    384u,   512u,   768u,   1024u,  1536u,  2048u,  3072u,  4096u,
    6144u,  8192u,  12288u, 16384u, 20480u, 24576u, 32256u, 32768u,
};

static void* phase19_multiclass_worker(void* raw) {
    struct phase19_arg* w = (struct phase19_arg*)raw;
    w->state = 0x9e3779b97f4a7c15ULL * (uint64_t)(w->id + 1) ^
               0xd1b54a32d192ed03ULL;
    struct phase19_block* mine = &w->blocks[(size_t)w->id * w->batch];
    struct phase19_block* next =
        &w->blocks[(size_t)((w->id + 1) % w->threads) * w->batch];
    const size_t n_sizes = sizeof(p19_sizes) / sizeof(p19_sizes[0]);
    for (int round = 0; round < w->rounds; ++round) {
        for (size_t i = 0; i < w->batch; ++i) {
            uint64_t r = next_rand(&w->state);
            size_t size = p19_sizes[((size_t)(w->id * 5) + i * 3u +
                                     (size_t)round) %
                                    n_sizes];
            if (size < 16u) size = 16u;
            if (size > 32768u) size = 32768u;
            if ((i % 23u) == 0u && (round & 1) == 0) {
                size = 40000u + (size_t)((r % 16u) * 1024u);
            }
            unsigned char* p = (unsigned char*)velocity_alloc_malloc(size);
            if (!p) {
                ++w->failures;
                mine[i].ptr = NULL;
                mine[i].size = 0u;
                continue;
            }
            p[0] = 0x5Au;
            p[size - 1u] = 0xA5u;
            if ((i % 5u) == 0u && size <= 32768u) {
                size_t old_size = size;
                size_t new_size = old_size + 64u;
                if (new_size > 32768u) new_size = 32768u;
                if (new_size != old_size) {
                    unsigned char* q =
                        (unsigned char*)velocity_alloc_realloc(p, new_size);
                    if (!q) {
                        ++w->failures;
                        velocity_alloc_free(p);
                        mine[i].ptr = NULL;
                        mine[i].size = 0u;
                        continue;
                    }
                    if (q[0] != 0x5Au || q[old_size - 1u] != 0xA5u) {
                        ++w->failures;
                    }
                    p = q;
                    size = new_size;
                    p[0] = 0x5Au;
                    p[size - 1u] = 0xA5u;
                }
            }
            mine[i].ptr = p;
            mine[i].size = size;
        }
        (void)pthread_barrier_wait(w->barrier);
        for (size_t i = 0; i < w->batch; ++i) {
            struct phase19_block b = next[i];
            if (b.ptr) {
                if (b.size < 2u || b.ptr[0] != 0x5Au ||
                    b.ptr[b.size - 1u] != 0xA5u) {
                    ++w->failures;
                }
                velocity_alloc_free(b.ptr);
            }
            next[i].ptr = NULL;
            next[i].size = 0u;
        }
        (void)pthread_barrier_wait(w->barrier);
        if (((round + w->id) % 7) == 0) {
            (void)velocity_alloc_flush_thread_cache();
        }
        if ((round % 11) == 0) {
            velocity_alloc_snapshot snap;
            snapshot_ok(&snap);
            if (snap.slabs_current > snap.slabs_mapped_total) ++w->failures;
        }
    }
    return NULL;
}

static void test_phase19_multiclass_concurrent_flow(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.live_allocations == 0u);
    CHECK(base.slabs_current == 0u);

    enum { THREADS = 4, BATCH = 96, ROUNDS = 36 };
    static struct phase19_block blocks[THREADS * BATCH];
    memset(blocks, 0, sizeof(blocks));
    pthread_barrier_t barrier;
    CHECK(pthread_barrier_init(&barrier, NULL, THREADS) == 0);
    pthread_t tids[THREADS];
    struct phase19_arg args[THREADS];
    for (int t = 0; t < THREADS; ++t) {
        args[t].id = t;
        args[t].threads = THREADS;
        args[t].rounds = ROUNDS;
        args[t].blocks = blocks;
        args[t].batch = BATCH;
        args[t].barrier = &barrier;
        args[t].state = 0u;
        args[t].failures = 0u;
    }
    atomic_store_explicit(&g_churn_stop, 0, memory_order_relaxed);
    pthread_t verifier;
    CHECK(pthread_create(&verifier, NULL, verify_loop_worker, NULL) == 0);
    for (int t = 0; t < THREADS; ++t) {
        CHECK(pthread_create(&tids[t], NULL, phase19_multiclass_worker,
                             &args[t]) == 0);
    }
    for (int t = 0; t < THREADS; ++t) {
        pthread_join(tids[t], NULL);
        CHECK(args[t].failures == 0u);
    }
    atomic_store_explicit(&g_churn_stop, 1, memory_order_relaxed);
    pthread_join(verifier, NULL);
    pthread_barrier_destroy(&barrier);

    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot after;
    snapshot_ok(&after);
    CHECK(after.live_allocations == 0u);
    CHECK(after.bytes_live == 0u);
    CHECK(after.bytes_usable_live == 0u);
    CHECK(after.cached_blocks == 0u);
    CHECK(after.slabs_current == 0u);
    CHECK(after.slab_bytes_current == 0u);
    CHECK(after.mapped_bytes_current == 0u);
    CHECK(after.slabs_reclaimed_total > base.slabs_reclaimed_total);
    verify_ok();

    /* Repeated short-lived waves exit with populated caches and remote-free
       handoffs, then reclamation is checked after every wave. */
    for (int wave = 0; wave < 10; ++wave) {
        enum { WAVE_THREADS = 3, WAVE_BATCH = 64, WAVE_ROUNDS = 3 };
        static struct phase19_block wblocks[WAVE_THREADS * WAVE_BATCH];
        memset(wblocks, 0, sizeof(wblocks));
        pthread_barrier_t wbarrier;
        CHECK(pthread_barrier_init(&wbarrier, NULL, WAVE_THREADS) == 0);
        pthread_t wtids[WAVE_THREADS];
        struct phase19_arg wargs[WAVE_THREADS];
        for (int t = 0; t < WAVE_THREADS; ++t) {
            wargs[t].id = t;
            wargs[t].threads = WAVE_THREADS;
            wargs[t].rounds = WAVE_ROUNDS;
            wargs[t].blocks = wblocks;
            wargs[t].batch = WAVE_BATCH;
            wargs[t].barrier = &wbarrier;
            wargs[t].state = 0u;
            wargs[t].failures = 0u;
            CHECK(pthread_create(&wtids[t], NULL, phase19_multiclass_worker,
                                 &wargs[t]) == 0);
        }
        for (int t = 0; t < WAVE_THREADS; ++t) {
            pthread_join(wtids[t], NULL);
            CHECK(wargs[t].failures == 0u);
        }
        pthread_barrier_destroy(&wbarrier);
        (void)velocity_alloc_flush_thread_cache();
        velocity_alloc_snapshot snap;
        snapshot_ok(&snap);
        CHECK(snap.live_allocations == 0u);
        CHECK(snap.cached_blocks == 0u);
        CHECK(snap.slabs_current == 0u);
        verify_ok();
    }
}

struct p20_block {
    unsigned char* ptr;
    size_t size;
};

struct p20_free_arg {
    struct p20_block* blocks;
    size_t begin;
    size_t end;
    int flush_periodically;
    _Atomic int* done;
    uint64_t failures;
};

static void* p20_free_worker(void* raw) {
    struct p20_free_arg* w = (struct p20_free_arg*)raw;
    for (size_t i = w->begin; i < w->end; ++i) {
        unsigned char* p = w->blocks[i].ptr;
        size_t size = w->blocks[i].size;
        if (!p || size < 2u) {
            ++w->failures;
            continue;
        }
        if (p[0] != 0x6B || p[size - 1u] != 0xB6) ++w->failures;
        velocity_alloc_free(p);
        if (w->flush_periodically && (i % 24u) == 0u) {
            (void)velocity_alloc_flush_thread_cache();
        }
    }
    atomic_fetch_add_explicit(w->done, 1, memory_order_release);
    return NULL;
}

struct p20_hot_arg {
    int id;
    int rounds;
    uint64_t failures;
};

static void* p20_hot_worker(void* raw) {
    struct p20_hot_arg* w = (struct p20_hot_arg*)raw;
    static const size_t sizes[4] = {64u, 384u, 1024u, 4096u};
    enum { BURST = 20 };
    unsigned char* ptrs[BURST];
    for (int round = 0; round < w->rounds; ++round) {
        size_t size = sizes[((size_t)round + (size_t)w->id) & 3u];
        unsigned char head = (unsigned char)(0x30 + w->id);
        unsigned char tail = (unsigned char)(0xC0 + w->id);
        for (int i = 0; i < BURST; ++i) {
            unsigned char* p =
                (unsigned char*)velocity_alloc_malloc(size);
            if (!p) {
                ++w->failures;
                ptrs[i] = NULL;
                continue;
            }
            p[0] = head;
            p[size - 1u] = tail;
            ptrs[i] = p;
        }
        for (int i = 0; i < BURST; ++i) {
            unsigned char* p = ptrs[i];
            if (!p) continue;
            if (p[0] != head || p[size - 1u] != tail) ++w->failures;
            velocity_alloc_free(p);
        }
        if ((round % 13) == 0) {
            (void)velocity_alloc_flush_thread_cache();
        }
    }
    return NULL;
}

static void test_phase20_verify_stop_and_cache_paths(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.live_allocations == 0u);
    CHECK(base.slabs_current == 0u);
    verify_ok();

    /* Remote frees overflowing a populated worker cache and periodic worker
       flushes race repeated verify stop/retry scans. */
    enum { BLOCKS = 400 };
    static struct p20_block blocks[BLOCKS];
    for (int i = 0; i < BLOCKS; ++i) {
        size_t size = 512u;
        unsigned char* p = (unsigned char*)velocity_alloc_malloc(size);
        CHECK(p != NULL);
        if (p) {
            p[0] = 0x6B;
            p[size - 1u] = 0xB6;
        }
        blocks[i].ptr = p;
        blocks[i].size = size;
    }
    _Atomic int done = 0;
    struct p20_free_arg fargs[2];
    pthread_t free_threads[2];
    for (int t = 0; t < 2; ++t) {
        fargs[t].blocks = blocks;
        fargs[t].begin = (size_t)t * (BLOCKS / 2);
        fargs[t].end = (size_t)(t + 1) * (BLOCKS / 2);
        fargs[t].flush_periodically = (t == 0);
        fargs[t].done = &done;
        fargs[t].failures = 0u;
        CHECK(pthread_create(&free_threads[t], NULL, p20_free_worker,
                             &fargs[t]) == 0);
    }
    unsigned verifies = 0u;
    while (atomic_load_explicit(&done, memory_order_acquire) < 2) {
        velocity_alloc_snapshot snap;
        snapshot_ok(&snap);
        CHECK(snap.slabs_current <= snap.slabs_mapped_total);
        CHECK(snap.slab_bytes_current <= snap.slab_bytes_mapped_total);
        verify_ok();
        ++verifies;
        sched_yield();
    }
    CHECK(verifies > 0u);
    for (int t = 0; t < 2; ++t) {
        pthread_join(free_threads[t], NULL);
        CHECK(fargs[t].failures == 0u);
    }
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot freed;
    snapshot_ok(&freed);
    CHECK(freed.live_allocations == 0u);
    CHECK(freed.cached_blocks == 0u);
    CHECK(freed.slabs_current == 0u);
    CHECK(freed.mapped_bytes_current == 0u);
    verify_ok();

    /* Hot TLS pop/push/overflow/flush paths and thread-exit destructors race
       repeated verify scans and stop/fallback transitions. */
    enum { HOT = 4, EXITS = 12, ROUNDS = 180 };
    pthread_t hot[4];
    struct p20_hot_arg hargs[HOT];
    for (int t = 0; t < HOT; ++t) {
        hargs[t].id = t;
        hargs[t].rounds = ROUNDS;
        hargs[t].failures = 0u;
        CHECK(pthread_create(&hot[t], NULL, p20_hot_worker,
                             &hargs[t]) == 0);
    }
    pthread_t exits[EXITS];
    for (int t = 0; t < EXITS; ++t) {
        CHECK(pthread_create(&exits[t], NULL, tls_exit_worker,
                             (void*)(uintptr_t)(t + 1)) == 0);
    }
    for (int iter = 0; iter < 60; ++iter) {
        velocity_alloc_snapshot snap;
        snapshot_ok(&snap);
        CHECK(snap.slabs_current <= snap.slabs_mapped_total);
        CHECK(snap.slab_bytes_current <= snap.slab_bytes_mapped_total);
        verify_ok();
        if ((iter & 7) == 0) {
            unsigned char* p =
                (unsigned char*)velocity_alloc_malloc(1024u);
            CHECK(p != NULL);
            if (p) {
                p[0] = 0x41;
                p[1023] = 0x14;
                CHECK(p[0] == 0x41 && p[1023] == 0x14);
                velocity_alloc_free(p);
            }
        }
        sched_yield();
    }
    for (int t = 0; t < HOT; ++t) {
        pthread_join(hot[t], NULL);
        CHECK(hargs[t].failures == 0u);
    }
    for (int t = 0; t < EXITS; ++t) pthread_join(exits[t], NULL);
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot end;
    snapshot_ok(&end);
    CHECK(end.live_allocations == 0u);
    CHECK(end.bytes_live == 0u);
    CHECK(end.bytes_usable_live == 0u);
    CHECK(end.cached_blocks == 0u);
    CHECK(end.slabs_current == 0u);
    CHECK(end.slab_bytes_current == 0u);
    CHECK(end.mapped_bytes_current == 0u);
    verify_ok();
}

static void test_phase20_slab_burst_reclamation(void) {
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_snapshot base;
    snapshot_ok(&base);
    CHECK(base.live_allocations == 0u);
    CHECK(base.slabs_current == 0u);
    verify_ok();

    enum { CLASSES = 3, BLOCKS = 64 };
    static const size_t sizes[CLASSES] = {1024u, 2048u, 4096u};
    unsigned char* ptrs[CLASSES][BLOCKS];
    for (int c = 0; c < CLASSES; ++c) {
        for (int i = 0; i < BLOCKS; ++i) {
            unsigned char* p =
                (unsigned char*)velocity_alloc_malloc(sizes[c]);
            CHECK(p != NULL);
            ptrs[c][i] = p;
            if (p) {
                p[0] = (unsigned char)(0x20 + c);
                p[sizes[c] - 1u] = (unsigned char)(0xD0 + c);
            }
        }
    }
    velocity_alloc_snapshot peak;
    snapshot_ok(&peak);
    CHECK(peak.live_allocations == (uint64_t)(CLASSES * BLOCKS));
    /* One slab per tested class must fit a 64-block burst without churn. */
    CHECK(peak.slabs_current == (uint64_t)CLASSES);
    verify_ok();

    for (int c = 0; c < CLASSES; ++c) {
        for (int i = 0; i < BLOCKS; ++i) {
            unsigned char* p = ptrs[c][i];
            if (!p) continue;
            CHECK(p[0] == (unsigned char)(0x20 + c));
            CHECK(p[sizes[c] - 1u] == (unsigned char)(0xD0 + c));
            velocity_alloc_free(p);
        }
    }
    /* Same-thread frees retain the cap-16 blocks per class in TLS caches;
       flushing returns all 48 and reclaims all three slabs. */
    uint64_t moved = velocity_alloc_flush_thread_cache();
    CHECK(moved == 48u);
    velocity_alloc_snapshot end;
    snapshot_ok(&end);
    CHECK(end.live_allocations == 0u);
    CHECK(end.cached_blocks == 0u);
    CHECK(end.slabs_current == 0u);
    CHECK(end.slab_bytes_current == 0u);
    CHECK(end.mapped_bytes_current == 0u);
    verify_ok();
}

int main(void) {
    CHECK(velocity_alloc_abi_version() == VELOCITY_ALLOC_ABI_VERSION);
    test_basic_sizes();
    test_calloc();
    test_aligned_alloc();
    test_realloc();
    test_double_free_detection();
    test_stats_accounting();
    test_large_mappings_release();
    test_threads();
    test_snapshot_validation();
    test_slab_reclamation();
    test_cross_thread_flush();
    test_cache_overflow_ownership();
    test_concurrent_snapshot_verify();
    test_verify_during_thread_churn();
    test_fragmentation_alignment_edges();
    test_long_multithreaded_stress();
    test_class_mapping_boundaries();
    test_cache_flush_races();
    test_tls_destructor_flush_burst();
    test_partial_slab_reclamation_safety();
    test_phase17_long_stress();
    test_phase18_a_alloc_b_free_and_many_alloc_one_free();
    test_phase18_multiproducer_multiconsumer();
    test_phase18_remote_reclamation_and_churn();
    test_phase19_multiclass_concurrent_flow();
    test_phase20_verify_stop_and_cache_paths();
    test_phase20_slab_burst_reclamation();

    velocity_alloc_stats final_stats;
    velocity_alloc_get_stats(&final_stats);
    CHECK(final_stats.bytes_live == 0u);
    CHECK(final_stats.invalid_frees == 1u);

    test_reset_stats_preserves_gauges();
    velocity_alloc_snapshot final_snap;
    snapshot_ok(&final_snap);
    CHECK(final_snap.live_allocations == 0u);
    CHECK(final_snap.bytes_live == 0u);
    CHECK(final_snap.slabs_current == 0u);

    if (g_failures != 0) {
        fprintf(stderr, "alloc tests: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("alloc tests passed (alloc_calls=%llu calloc=%llu realloc=%llu "
           "aligned=%llu frees=%llu large=%llu slabs_mapped=%llu "
           "slabs_reclaimed=%llu reclaimed_bytes=%llu)\n",
           (unsigned long long)final_snap.alloc_calls,
           (unsigned long long)final_snap.calloc_calls,
           (unsigned long long)final_snap.realloc_calls,
           (unsigned long long)final_snap.aligned_alloc_calls,
           (unsigned long long)final_snap.free_calls,
           (unsigned long long)final_snap.large_allocations,
           (unsigned long long)final_snap.slabs_mapped_total,
           (unsigned long long)final_snap.slabs_reclaimed_total,
           (unsigned long long)final_snap.reclaimed_bytes_total);
    return 0;
}
