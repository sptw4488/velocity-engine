/* Semantics test for the opt-in experimental Velocity Memory preload shim.
 * Run only via tests/test_shim.sh with LD_PRELOAD pointing at the shim. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "velocity/alloc.h"

#include <errno.h>
#include <malloc.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern void* __libc_malloc(size_t size);

static int g_failures = 0;
static int g_early_ok = 0;
static void* g_early_ptr = NULL;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            ++g_failures;                                                      \
        }                                                                      \
    } while (0)

__attribute__((constructor(101))) static void shim_early_constructor(void) {
    g_early_ptr = malloc(96);
    if (g_early_ptr) {
        memset(g_early_ptr, 0xA5, 96);
        g_early_ok =
            velocity_alloc_usable_size(g_early_ptr) >= 96 ? 1 : 0;
    }
}

static void test_basic(void) {
    static const size_t sizes[] = {0,   1,    7,     16,    17,
                                   64,  255,  1000,  4096,  32769,
                                   70000};
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        size_t size = sizes[i];
        unsigned char* p = (unsigned char*)malloc(size);
        CHECK(p != NULL);
        if (!p) continue;
        CHECK(((uintptr_t)p % 16u) == 0u);
        CHECK(malloc_usable_size(p) >= size);
        if (size == 1) {
            p[0] = 0x11;
            CHECK(p[0] == 0x11);
        } else if (size > 1) {
            p[0] = 0x11;
            p[size - 1] = 0x22;
            CHECK(p[0] == 0x11);
            CHECK(p[size - 1] == 0x22);
        }
        free(p);
    }
    free(NULL);
    CHECK(malloc_usable_size(NULL) == 0u);
}

static void test_calloc(void) {
    unsigned char* p = (unsigned char*)calloc(512, 16);
    CHECK(p != NULL);
    if (p) {
        size_t nonzero = 0;
        for (size_t i = 0; i < 512u * 16u; ++i) {
            if (p[i] != 0) ++nonzero;
        }
        CHECK(nonzero == 0);
        free(p);
    }
    volatile size_t huge = SIZE_MAX;
    volatile size_t two = 2;
    errno = 0;
    CHECK(calloc(huge, two) == NULL);
    CHECK(errno == ENOMEM);
    void* z = calloc(0, 0);
    CHECK(z != NULL);
    free(z);
}

static void test_realloc(void) {
    unsigned char* p = (unsigned char*)malloc(32);
    CHECK(p != NULL);
    if (!p) return;
    for (size_t i = 0; i < 32; ++i) p[i] = (unsigned char)i;
    unsigned char* q = (unsigned char*)realloc(p, 20000);
    CHECK(q != NULL);
    if (!q) {
        free(p);
        return;
    }
    for (size_t i = 0; i < 32; ++i) CHECK(q[i] == (unsigned char)i);
    for (size_t i = 32; i < 20000; ++i) q[i] = (unsigned char)(i & 0xFF);
    unsigned char* r = (unsigned char*)realloc(q, 100);
    CHECK(r != NULL);
    if (!r) {
        free(q);
        return;
    }
    for (size_t i = 0; i < 100; ++i) CHECK(r[i] == (unsigned char)i);
    free(r);

    void* from_null = realloc(NULL, 128);
    CHECK(from_null != NULL);
    free(from_null);

    volatile size_t huge = SIZE_MAX;
    volatile size_t two = 2;
    errno = 0;
    CHECK(reallocarray(NULL, huge, two) == NULL);
    CHECK(errno == ENOMEM);
    void* arr = reallocarray(NULL, 8, 16);
    CHECK(arr != NULL);
    free(arr);
}

static void test_aligned(void) {
    static const size_t alignments[] = {1,   2,   4,   8,   16,
                                        32,  64,  128, 256, 4096,
                                        65536};
    static const size_t sizes[] = {0, 1, 17, 1000, 70000};
    for (size_t ai = 0; ai < sizeof(alignments) / sizeof(alignments[0]);
         ++ai) {
        for (size_t si = 0; si < sizeof(sizes) / sizeof(sizes[0]); ++si) {
            size_t alignment = alignments[ai];
            size_t size = sizes[si];
            unsigned char* p = (unsigned char*)aligned_alloc(alignment, size);
            CHECK(p != NULL);
            if (!p) continue;
            CHECK(((uintptr_t)p % alignment) == 0u);
            CHECK(malloc_usable_size(p) >= size);
            if (size == 1) {
                p[0] = 0x3C;
                CHECK(p[0] == 0x3C);
            } else if (size > 1) {
                p[0] = 0x3C;
                p[size - 1] = 0xC3;
                CHECK(p[0] == 0x3C);
                CHECK(p[size - 1] == 0xC3);
            }
            free(p);
        }
    }
    static const size_t bad[] = {0, 3, 12, 24};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        errno = 0;
        CHECK(aligned_alloc(bad[i], 64) == NULL);
        CHECK(errno == EINVAL);
    }

    void* out = NULL;
    CHECK(posix_memalign(&out, 64, 100) == 0);
    CHECK(out != NULL && ((uintptr_t)out % 64u) == 0u);
    free(out);
    out = NULL;
    CHECK(posix_memalign(&out, 4, 16) == EINVAL);
    CHECK(posix_memalign(&out, 24, 16) == EINVAL);

    void* m = memalign(128, 77);
    CHECK(m != NULL && ((uintptr_t)m % 128u) == 0u);
    free(m);

    long page = sysconf(_SC_PAGESIZE);
    size_t pgsz = page > 0 ? (size_t)page : 4096u;
    void* v = valloc(33);
    CHECK(v != NULL && ((uintptr_t)v % pgsz) == 0u);
    free(v);
    void* pv = pvalloc(33);
    CHECK(pv != NULL && ((uintptr_t)pv % pgsz) == 0u);
    CHECK(malloc_usable_size(pv) >= pgsz);
    free(pv);
}

static void test_foreign_pointers(void) {
    /* Direct glibc allocation freed/reallocated through the shim must delegate
     * instead of corrupting Velocity metadata. */
    unsigned char* foreign = (unsigned char*)__libc_malloc(48);
    CHECK(foreign != NULL);
    if (foreign) {
        for (size_t i = 0; i < 48; ++i) foreign[i] = (unsigned char)i;
        unsigned char* grown = (unsigned char*)realloc(foreign, 256);
        CHECK(grown != NULL);
        if (grown) {
            for (size_t i = 0; i < 48; ++i) {
                CHECK(grown[i] == (unsigned char)i);
            }
            free(grown);
        } else {
            free(foreign);
        }
    }
    char* dup = strdup("velocity-shim-strdup");
    CHECK(dup != NULL);
    if (dup) {
        CHECK(strcmp(dup, "velocity-shim-strdup") == 0);
        free(dup);
    }
}

struct thread_arg {
    void* to_free;
    void* allocated;
    size_t size;
    int failures;
};

static void* thread_worker(void* p) {
    struct thread_arg* a = (struct thread_arg*)p;
    static _Thread_local int tls_value = 7;
    tls_value += 5;
    if (tls_value != 12) a->failures++;
    if (a->to_free) {
        unsigned char* q = (unsigned char*)a->to_free;
        if (q[0] != 0x5A || q[a->size - 1] != 0xA5) a->failures++;
        free(a->to_free);
        a->to_free = NULL;
    }
    unsigned char* own = (unsigned char*)malloc(257);
    if (!own) {
        a->failures++;
        return NULL;
    }
    memset(own, 0x33, 257);
    own[0] = 0x5A;
    own[256] = 0xA5;
    a->allocated = own;
    a->size = 257;
    void* small = calloc(8, 8);
    if (!small) a->failures++;
    free(small);
    return NULL;
}

static void test_threads(void) {
    void* main_block = malloc(256);
    CHECK(main_block != NULL);
    if (main_block) {
        unsigned char* b = (unsigned char*)main_block;
        b[0] = 0x5A;
        b[255] = 0xA5;
    }
    struct thread_arg arg;
    memset(&arg, 0, sizeof(arg));
    arg.to_free = main_block;
    arg.size = 256;
    pthread_t t;
    CHECK(pthread_create(&t, NULL, thread_worker, &arg) == 0);
    CHECK(pthread_join(t, NULL) == 0);
    CHECK(arg.failures == 0);
    CHECK(arg.to_free == NULL);
    if (arg.allocated) {
        unsigned char* b = (unsigned char*)arg.allocated;
        CHECK(b[0] == 0x5A && b[256] == 0xA5);
        free(arg.allocated);
    }
    for (int i = 0; i < 8; ++i) {
        pthread_t ws[4];
        struct thread_arg args[4];
        memset(args, 0, sizeof(args));
        for (int j = 0; j < 4; ++j) {
            CHECK(pthread_create(&ws[j], NULL, thread_worker, &args[j]) == 0);
        }
        for (int j = 0; j < 4; ++j) {
            CHECK(pthread_join(ws[j], NULL) == 0);
            CHECK(args[j].failures == 0);
            if (args[j].allocated) free(args[j].allocated);
        }
    }
}

int main(void) {
    CHECK(g_early_ok == 1);
    if (g_early_ptr) {
        unsigned char* b = (unsigned char*)g_early_ptr;
        CHECK(b[0] == 0xA5 && b[95] == 0xA5);
        free(g_early_ptr);
    }
    test_basic();
    test_calloc();
    test_realloc();
    test_aligned();
    test_foreign_pointers();
    test_threads();
    (void)velocity_alloc_flush_thread_cache();
    velocity_alloc_verify_report rep;
    memset(&rep, 0, sizeof(rep));
    velocity_alloc_status st = velocity_alloc_verify(&rep, sizeof(rep));
    CHECK(st == VELOCITY_ALLOC_OK);
    CHECK(rep.ok == 1u);
    CHECK(rep.error_count == 0u);
    if (st != VELOCITY_ALLOC_OK) {
        fprintf(stderr, "verify message: %s\n", rep.message);
    }
    /* Deliberately leave one allocation for process teardown. */
    void* teardown = malloc(123);
    CHECK(teardown != NULL);
    if (teardown) memset(teardown, 0x7E, 123);
    printf("shim selftest %s (blocks_checked=%llu errors=%u)\n",
           g_failures == 0 ? "PASS" : "FAIL",
           (unsigned long long)rep.blocks_checked, rep.error_count);
    return g_failures == 0 ? 0 : 1;
}
