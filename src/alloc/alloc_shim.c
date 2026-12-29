/*
 * Experimental opt-in LD_PRELOAD malloc shim for isolated evaluation only.
 *
 * This library is NOT part of normal Velocity Engine diagnostics, is not
 * installed by default, is never loaded by the CLI or application helpers,
 * and must only be preloaded into a dedicated child process that was created
 * for allocator evaluation. Build with -DVELOCITY_BUILD_MEMORY_SHIM=ON.
 *
 * It forwards standard allocation entry points to Velocity Memory and keeps
 * the glibc allocator as a recursion/bootstrap fallback (`__libc_*` symbols).
 * A thread-local guard prevents allocator initialization from recursing back
 * into the shim. A small shim-owned pointer table (allocated through glibc's
 * non-interposed `__libc_malloc`) records which pointers were returned by the
 * Velocity Memory path; unrecorded pointers (for example allocations made
 * internally by glibc before interposition, or explicitly through __libc_*)
 * are delegated to the corresponding __libc allocator. This avoids reading
 * allocator metadata before arbitrary foreign pointers, which would crash on
 * pointers that happen to start at an unmapped page boundary.
 *
 * Limits: glibc code that allocates through the interposed API but later
 * frees through a hidden non-interposed path (or vice versa with a pointer
 * routed to the wrong allocator) is not handled; the table is a correctness
 * aid for the isolated selftest, not a general-purpose malloc replacement.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "velocity/alloc.h"

#include <errno.h>
#include <sched.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

extern void* __libc_malloc(size_t size) __attribute__((weak));
extern void* __libc_calloc(size_t count, size_t size) __attribute__((weak));
extern void* __libc_realloc(void* ptr, size_t size) __attribute__((weak));
extern void __libc_free(void* ptr) __attribute__((weak));
extern void* __libc_memalign(size_t alignment, size_t size)
    __attribute__((weak));

static _Thread_local int t_shim_guard = 0;

#define SHIM_TABLE_BUCKETS 8192u

typedef struct shim_node {
    void* ptr;
    struct shim_node* next;
} shim_node;

static shim_node* g_buckets[SHIM_TABLE_BUCKETS];
static atomic_flag g_table_lock = ATOMIC_FLAG_INIT;

static void table_lock(void) {
    while (atomic_flag_test_and_set_explicit(&g_table_lock,
                                             memory_order_acquire)) {
        sched_yield();
    }
}

static void table_unlock(void) {
    atomic_flag_clear_explicit(&g_table_lock, memory_order_release);
}

static size_t ptr_bucket(const void* ptr) {
    uintptr_t v = (uintptr_t)ptr;
    v ^= v >> 17;
    v *= (uintptr_t)0x9e3779b97f4a7c15ULL;
    return (size_t)((v >> 32) & (SHIM_TABLE_BUCKETS - 1u));
}

static int table_insert_locked(void* ptr) {
    shim_node* node = (shim_node*)__libc_malloc(sizeof(shim_node));
    if (!node) return 0;
    size_t b = ptr_bucket(ptr);
    node->ptr = ptr;
    node->next = g_buckets[b];
    g_buckets[b] = node;
    return 1;
}

static int table_remove_locked(void* ptr) {
    size_t b = ptr_bucket(ptr);
    shim_node** link = &g_buckets[b];
    while (*link) {
        shim_node* node = *link;
        if (node->ptr == ptr) {
            *link = node->next;
            if (__libc_free) __libc_free(node);
            return 1;
        }
        link = &node->next;
    }
    return 0;
}

static int table_contains_locked(void* ptr) {
    shim_node* node = g_buckets[ptr_bucket(ptr)];
    while (node) {
        if (node->ptr == ptr) return 1;
        node = node->next;
    }
    return 0;
}

static int table_insert(void* ptr) {
    if (!ptr) return 1;
    table_lock();
    int ok = table_insert_locked(ptr);
    table_unlock();
    return ok;
}

static int is_power_of_two(size_t v) {
    return v != 0u && (v & (v - 1u)) == 0u;
}

static void* fallback_malloc(size_t size) {
    return __libc_malloc ? __libc_malloc(size) : NULL;
}

static void* fallback_calloc(size_t count, size_t size) {
    return __libc_calloc ? __libc_calloc(count, size) : NULL;
}

static void* fallback_realloc(void* ptr, size_t size) {
    return __libc_realloc ? __libc_realloc(ptr, size) : NULL;
}

static void fallback_free(void* ptr) {
    if (__libc_free) __libc_free(ptr);
}

static void* fallback_memalign(size_t alignment, size_t size) {
    return __libc_memalign ? __libc_memalign(alignment, size) : NULL;
}

static void* track_velocity_alloc(void* ptr) {
    if (!ptr) return NULL;
    if (!table_insert(ptr)) {
        t_shim_guard = 1;
        velocity_alloc_free(ptr);
        t_shim_guard = 0;
        errno = ENOMEM;
        return NULL;
    }
    return ptr;
}

void* malloc(size_t size) {
    if (t_shim_guard) return fallback_malloc(size);
    t_shim_guard = 1;
    void* ptr = velocity_alloc_malloc(size);
    t_shim_guard = 0;
    return track_velocity_alloc(ptr);
}

void* calloc(size_t count, size_t size) {
    if (t_shim_guard) return fallback_calloc(count, size);
    if (size != 0u && count > SIZE_MAX / size) {
        errno = ENOMEM;
        return NULL;
    }
    t_shim_guard = 1;
    void* ptr = velocity_alloc_calloc(count, size);
    t_shim_guard = 0;
    return track_velocity_alloc(ptr);
}

void* realloc(void* ptr, size_t size) {
    if (!ptr) return malloc(size);
    if (t_shim_guard) return fallback_realloc(ptr, size);
    table_lock();
    int owned = table_remove_locked(ptr);
    table_unlock();
    if (!owned) return fallback_realloc(ptr, size);
    if (!__libc_malloc || !__libc_free) {
        table_insert(ptr);
        errno = ENOMEM;
        return NULL;
    }
    shim_node* node = (shim_node*)__libc_malloc(sizeof(shim_node));
    if (!node) {
        table_lock();
        int restored = table_insert_locked(ptr);
        table_unlock();
        if (!restored) {
            t_shim_guard = 1;
            velocity_alloc_free(ptr);
            t_shim_guard = 0;
        }
        errno = ENOMEM;
        return NULL;
    }
    t_shim_guard = 1;
    void* out = velocity_alloc_realloc(ptr, size);
    t_shim_guard = 0;
    if (!out) {
        if (size != 0u) {
            /* Failed realloc leaves the original allocation live. */
            table_lock();
            node->ptr = ptr;
            size_t b = ptr_bucket(ptr);
            node->next = g_buckets[b];
            g_buckets[b] = node;
            table_unlock();
        } else {
            __libc_free(node);
        }
        return NULL;
    }
    table_lock();
    node->ptr = out;
    size_t b = ptr_bucket(out);
    node->next = g_buckets[b];
    g_buckets[b] = node;
    table_unlock();
    return out;
}

void free(void* ptr) {
    if (!ptr) return;
    if (t_shim_guard) {
        fallback_free(ptr);
        return;
    }
    table_lock();
    int owned = table_remove_locked(ptr);
    table_unlock();
    if (owned) {
        t_shim_guard = 1;
        velocity_alloc_free(ptr);
        t_shim_guard = 0;
    } else {
        fallback_free(ptr);
    }
}

void* aligned_alloc(size_t alignment, size_t size) {
    if (!is_power_of_two(alignment)) {
        errno = EINVAL;
        return NULL;
    }
    if (t_shim_guard) return fallback_memalign(alignment, size);
    t_shim_guard = 1;
    void* ptr = velocity_alloc_aligned_alloc(alignment, size);
    t_shim_guard = 0;
    return track_velocity_alloc(ptr);
}

int posix_memalign(void** out, size_t alignment, size_t size) {
    if (alignment < sizeof(void*) || !is_power_of_two(alignment)) {
        return EINVAL;
    }
    if (t_shim_guard) {
        void* p = fallback_memalign(alignment, size);
        if (!p) return ENOMEM;
        *out = p;
        return 0;
    }
    int saved_errno = errno;
    t_shim_guard = 1;
    void* p = velocity_alloc_aligned_alloc(alignment, size);
    t_shim_guard = 0;
    errno = saved_errno;
    if (!p) return ENOMEM;
    if (!table_insert(p)) {
        t_shim_guard = 1;
        velocity_alloc_free(p);
        t_shim_guard = 0;
        return ENOMEM;
    }
    *out = p;
    return 0;
}

void* memalign(size_t alignment, size_t size) {
    if (!is_power_of_two(alignment)) {
        errno = EINVAL;
        return NULL;
    }
    if (t_shim_guard) return fallback_memalign(alignment, size);
    t_shim_guard = 1;
    void* ptr = velocity_alloc_aligned_alloc(alignment, size);
    t_shim_guard = 0;
    return track_velocity_alloc(ptr);
}

static size_t shim_page_size(void) {
    long page = sysconf(_SC_PAGESIZE);
    return page > 0 ? (size_t)page : 4096u;
}

void* valloc(size_t size) {
    return aligned_alloc(shim_page_size(), size);
}

void* pvalloc(size_t size) {
    size_t page = shim_page_size();
    if (size > SIZE_MAX - (page - 1u)) {
        errno = ENOMEM;
        return NULL;
    }
    size_t rounded = ((size + page - 1u) / page) * page;
    return aligned_alloc(page, rounded);
}

void* reallocarray(void* ptr, size_t count, size_t size) {
    if (size != 0u && count > SIZE_MAX / size) {
        errno = ENOMEM;
        return NULL;
    }
    return realloc(ptr, count * size);
}

size_t malloc_usable_size(void* ptr) {
    if (!ptr) return 0u;
    if (t_shim_guard) return 0u;
    table_lock();
    int owned = table_contains_locked(ptr);
    table_unlock();
    if (!owned) return 0u;
    t_shim_guard = 1;
    size_t usable = velocity_alloc_usable_size(ptr);
    t_shim_guard = 0;
    return usable;
}
