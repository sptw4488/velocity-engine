#include "velocity/alloc.h"

#include <errno.h>
#include <pthread.h>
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

    velocity_alloc_stats final_stats;
    velocity_alloc_get_stats(&final_stats);
    CHECK(final_stats.bytes_live == 0u);
    CHECK(final_stats.invalid_frees == 1u);

    if (g_failures != 0) {
        fprintf(stderr, "alloc tests: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("alloc tests passed (alloc_calls=%llu calloc=%llu realloc=%llu "
           "aligned=%llu frees=%llu large=%llu slabs=%llu)\n",
           (unsigned long long)final_stats.alloc_calls,
           (unsigned long long)final_stats.calloc_calls,
           (unsigned long long)final_stats.realloc_calls,
           (unsigned long long)final_stats.aligned_alloc_calls,
           (unsigned long long)final_stats.free_calls,
           (unsigned long long)final_stats.large_allocations,
           (unsigned long long)final_stats.slabs_mapped);
    return 0;
}
