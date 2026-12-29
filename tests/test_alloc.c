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
