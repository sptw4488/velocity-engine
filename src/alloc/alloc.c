/*
 * Velocity Memory standalone allocator prototype.
 *
 * Design:
 *  - 16-byte aligned small allocations carved from mmap-backed 64 KiB+ slabs
 *    into power-of-two-ish size classes (16..32768 bytes).
 *  - Per-thread free caches (lock-free fast path) with mutex-protected global
 *    overflow lists per size class.
 *  - Large allocations (> 32768 bytes) and over-aligned allocations are backed
 *    directly by anonymous mmap regions.
 *  - Allocations carry a 32-byte header with magic/class/requested metadata for
 *    realloc, usable_size, double-free detection, and stats accounting.
 *
 * This module is intentionally standalone: it does not interpose malloc/free
 * and is not linked into libvelocity.so yet.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "velocity/alloc.h"

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define VEL_MAGIC_ACTIVE 0x56454C41u /* "VELA" */
#define VEL_MAGIC_FREED 0x46524545u  /* "FREE" */
#define VEL_HDR_SIZE 32u
#define VEL_MIN_ALIGN 16u
#define VEL_MAX_SMALL 32768u
#define VEL_TLS_CACHE_CAP 16u
#define VEL_CLASS_LARGE 0xFFFFu
#define VEL_FLAG_ALIGNED 0x0001u

static const size_t k_class_sizes[] = {
    16,    32,    48,    64,    80,    96,    112,   128,
    160,   192,   224,   256,   320,   384,   448,   512,
    640,   768,   896,   1024,  1280,  1536,  1792,  2048,
    2560,  3072,  3584,  4096,  5120,  6144,  7168,  8192,
    10240, 12288, 14336, 16384, 20480, 24576, 28672, 32768,
};
#define VEL_NUM_CLASSES (sizeof(k_class_sizes) / sizeof(k_class_sizes[0]))

typedef struct vel_hdr {
    uint32_t magic;
    uint16_t class_idx;
    uint16_t flags;
    uint64_t requested;
    uint64_t span_or_align; /* large: mapping span; aligned: alignment */
    void* raw;              /* aligned allocations: underlying raw user ptr */
} vel_hdr;

_Static_assert(sizeof(vel_hdr) == VEL_HDR_SIZE, "vel_hdr must be 32 bytes");
_Static_assert(VEL_MIN_ALIGN % _Alignof(vel_hdr) == 0, "header alignment");

typedef struct vel_tls_cache {
    void* entries[VEL_NUM_CLASSES][VEL_TLS_CACHE_CAP];
    uint16_t count[VEL_NUM_CLASSES];
    int registered;
} vel_tls_cache;

static _Thread_local vel_tls_cache g_tls;

static pthread_once_t g_init_once = PTHREAD_ONCE_INIT;
static pthread_mutex_t g_locks[VEL_NUM_CLASSES];
static void* g_free_lists[VEL_NUM_CLASSES];
static pthread_key_t g_tls_key;
static int g_tls_key_ok = 0;

typedef struct vel_stats_atomics {
    _Atomic uint64_t alloc_calls;
    _Atomic uint64_t calloc_calls;
    _Atomic uint64_t realloc_calls;
    _Atomic uint64_t aligned_alloc_calls;
    _Atomic uint64_t free_calls;
    _Atomic uint64_t failures;
    _Atomic uint64_t invalid_frees;
    _Atomic uint64_t bytes_live;
    _Atomic uint64_t bytes_live_peak;
    _Atomic uint64_t small_allocations;
    _Atomic uint64_t large_allocations;
    _Atomic uint64_t slabs_mapped;
    _Atomic uint64_t large_mappings;
    _Atomic uint64_t mapped_bytes_current;
    _Atomic uint64_t mapped_bytes_peak;
} vel_stats_atomics;

static vel_stats_atomics g_stats;

static void tls_destructor(void* arg);

static void init_global(void) {
    for (size_t i = 0; i < VEL_NUM_CLASSES; ++i) {
        pthread_mutex_init(&g_locks[i], NULL);
        g_free_lists[i] = NULL;
    }
    if (pthread_key_create(&g_tls_key, tls_destructor) == 0) {
        g_tls_key_ok = 1;
    }
}

static void ensure_ready(void) {
    pthread_once(&g_init_once, init_global);
    if (!g_tls.registered) {
        if (g_tls_key_ok) {
            (void)pthread_setspecific(g_tls_key, &g_tls);
        }
        g_tls.registered = 1;
    }
}

static void update_peak(_Atomic uint64_t* peak, uint64_t value) {
    uint64_t cur = atomic_load_explicit(peak, memory_order_relaxed);
    while (value > cur) {
        if (atomic_compare_exchange_weak_explicit(
                peak, &cur, value, memory_order_relaxed, memory_order_relaxed)) {
            break;
        }
    }
}

static void stats_live_add(uint64_t bytes) {
    uint64_t now = atomic_fetch_add_explicit(
                       &g_stats.bytes_live, bytes, memory_order_relaxed) +
                   bytes;
    update_peak(&g_stats.bytes_live_peak, now);
}

static void stats_live_sub(uint64_t bytes) {
    (void)atomic_fetch_sub_explicit(
        &g_stats.bytes_live, bytes, memory_order_relaxed);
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

static void* tls_pop(size_t ci) {
    vel_tls_cache* t = &g_tls;
    if (t->count[ci] == 0) return NULL;
    uint16_t idx = --t->count[ci];
    return t->entries[ci][idx];
}

static int tls_push(size_t ci, void* block) {
    vel_tls_cache* t = &g_tls;
    if (t->count[ci] >= VEL_TLS_CACHE_CAP) return 0;
    t->entries[ci][t->count[ci]++] = block;
    return 1;
}

static void push_global(size_t ci, void* block) {
    void* payload = (char*)block + VEL_HDR_SIZE;
    pthread_mutex_lock(&g_locks[ci]);
    *(void**)payload = g_free_lists[ci];
    g_free_lists[ci] = block;
    pthread_mutex_unlock(&g_locks[ci]);
}

static void* pop_global_locked(size_t ci) {
    void* block = g_free_lists[ci];
    if (block) {
        g_free_lists[ci] = *(void**)((char*)block + VEL_HDR_SIZE);
    }
    return block;
}

static void tls_destructor(void* arg) {
    vel_tls_cache* t = (vel_tls_cache*)arg;
    if (!t) return;
    for (size_t ci = 0; ci < VEL_NUM_CLASSES; ++ci) {
        while (t->count[ci] > 0) {
            void* block = t->entries[ci][--t->count[ci]];
            push_global(ci, block);
        }
    }
}

static size_t class_for_size(size_t size) {
    for (size_t i = 0; i < VEL_NUM_CLASSES; ++i) {
        if (size <= k_class_sizes[i]) return i;
    }
    return VEL_CLASS_LARGE;
}

static size_t align_up(size_t value, size_t alignment) {
    return (value + alignment - 1u) & ~(alignment - 1u);
}

static int is_power_of_two(size_t value) {
    return value != 0u && (value & (value - 1u)) == 0u;
}

static void* new_slab(size_t ci) {
    size_t payload = k_class_sizes[ci];
    size_t stride = align_up(VEL_HDR_SIZE + payload, VEL_MIN_ALIGN);
    size_t slab_bytes = stride * 8u;
    if (slab_bytes < 65536u) slab_bytes = 65536u;
    slab_bytes = align_up(slab_bytes, (size_t)4096u);

    void* base = mmap(NULL, slab_bytes, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) return NULL;

    mapped_add((uint64_t)slab_bytes);
    (void)atomic_fetch_add_explicit(
        &g_stats.slabs_mapped, 1u, memory_order_relaxed);

    size_t count = slab_bytes / stride;
    for (size_t i = 0; i < count; ++i) {
        vel_hdr* hdr = (vel_hdr*)((char*)base + i * stride);
        hdr->magic = VEL_MAGIC_FREED;
        hdr->class_idx = (uint16_t)ci;
        hdr->flags = 0;
        hdr->requested = 0;
        hdr->span_or_align = 0;
        hdr->raw = NULL;
    }

    pthread_mutex_lock(&g_locks[ci]);
    for (size_t i = count; i > 0; --i) {
        void* block = (char*)base + (i - 1u) * stride;
        *(void**)((char*)block + VEL_HDR_SIZE) = g_free_lists[ci];
        g_free_lists[ci] = block;
    }
    void* result = pop_global_locked(ci);
    pthread_mutex_unlock(&g_locks[ci]);
    return result;
}

static void* alloc_small_block(size_t ci) {
    void* block = tls_pop(ci);
    if (block) return block;

    pthread_mutex_lock(&g_locks[ci]);
    block = pop_global_locked(ci);
    pthread_mutex_unlock(&g_locks[ci]);
    if (block) return block;

    return new_slab(ci);
}

/* Returns a normal (<=16-byte aligned or 16-byte aligned) allocation. */
static void* normal_alloc(size_t size, int* is_large) {
    size_t ci = class_for_size(size);
    if (ci < VEL_NUM_CLASSES) {
        void* block = alloc_small_block(ci);
        if (!block) {
            errno = ENOMEM;
            return NULL;
        }
        vel_hdr* hdr = (vel_hdr*)block;
        hdr->magic = VEL_MAGIC_ACTIVE;
        hdr->class_idx = (uint16_t)ci;
        hdr->flags = 0;
        hdr->requested = size;
        hdr->span_or_align = 0;
        hdr->raw = NULL;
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

    vel_hdr* hdr = (vel_hdr*)base;
    hdr->magic = VEL_MAGIC_ACTIVE;
    hdr->class_idx = VEL_CLASS_LARGE;
    hdr->flags = 0;
    hdr->requested = size;
    hdr->span_or_align = span;
    hdr->raw = NULL;
    *is_large = 1;
    return (char*)base + VEL_HDR_SIZE;
}

static void normal_free(void* ptr) {
    vel_hdr* hdr = (vel_hdr*)((char*)ptr - VEL_HDR_SIZE);
    if (hdr->magic != VEL_MAGIC_ACTIVE) {
        (void)atomic_fetch_add_explicit(
            &g_stats.invalid_frees, 1u, memory_order_relaxed);
        return;
    }

    if (hdr->flags & VEL_FLAG_ALIGNED) {
        void* raw = hdr->raw;
        hdr->magic = VEL_MAGIC_FREED;
        hdr->raw = NULL;
        if (raw) normal_free(raw);
        return;
    }

    if (hdr->class_idx == VEL_CLASS_LARGE) {
        size_t span = (size_t)hdr->span_or_align;
        hdr->magic = VEL_MAGIC_FREED;
        (void)munmap(hdr, span);
        mapped_sub((uint64_t)span);
        return;
    }

    if (hdr->class_idx >= VEL_NUM_CLASSES) {
        (void)atomic_fetch_add_explicit(
            &g_stats.invalid_frees, 1u, memory_order_relaxed);
        return;
    }

    size_t ci = hdr->class_idx;
    hdr->magic = VEL_MAGIC_FREED;
    hdr->requested = 0;
    hdr->span_or_align = 0;
    hdr->raw = NULL;
    void* block = hdr;
    if (!tls_push(ci, block)) {
        push_global(ci, block);
    }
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
    hdr->magic = VEL_MAGIC_ACTIVE;
    hdr->class_idx = VEL_CLASS_LARGE;
    hdr->flags = VEL_FLAG_ALIGNED;
    hdr->requested = size;
    hdr->span_or_align = alignment;
    hdr->raw = raw;
    *is_large = raw_large;
    return (void*)aligned_addr;
}

uint32_t velocity_alloc_abi_version(void) {
    return VELOCITY_ALLOC_ABI_VERSION;
}

void* velocity_alloc_malloc(size_t size) {
    ensure_ready();
    int is_large = 0;
    void* ptr = normal_alloc(size, &is_large);
    if (!ptr) {
        (void)atomic_fetch_add_explicit(
            &g_stats.failures, 1u, memory_order_relaxed);
        return NULL;
    }
    (void)atomic_fetch_add_explicit(
        &g_stats.alloc_calls, 1u, memory_order_relaxed);
    if (is_large) {
        (void)atomic_fetch_add_explicit(
            &g_stats.large_allocations, 1u, memory_order_relaxed);
    } else {
        (void)atomic_fetch_add_explicit(
            &g_stats.small_allocations, 1u, memory_order_relaxed);
    }
    stats_live_add((uint64_t)size);
    return ptr;
}

void* velocity_alloc_calloc(size_t count, size_t size) {
    ensure_ready();
    if (size != 0u && count > SIZE_MAX / size) {
        errno = ENOMEM;
        (void)atomic_fetch_add_explicit(
            &g_stats.failures, 1u, memory_order_relaxed);
        return NULL;
    }
    size_t total = count * size;
    int is_large = 0;
    void* ptr = normal_alloc(total, &is_large);
    if (!ptr) {
        (void)atomic_fetch_add_explicit(
            &g_stats.failures, 1u, memory_order_relaxed);
        return NULL;
    }
    if (total != 0u) memset(ptr, 0, total);
    (void)atomic_fetch_add_explicit(
        &g_stats.calloc_calls, 1u, memory_order_relaxed);
    if (is_large) {
        (void)atomic_fetch_add_explicit(
            &g_stats.large_allocations, 1u, memory_order_relaxed);
    } else {
        (void)atomic_fetch_add_explicit(
            &g_stats.small_allocations, 1u, memory_order_relaxed);
    }
    stats_live_add((uint64_t)total);
    return ptr;
}

void* velocity_alloc_aligned_alloc(size_t alignment, size_t size) {
    ensure_ready();
    if (!is_power_of_two(alignment)) {
        errno = EINVAL;
        (void)atomic_fetch_add_explicit(
            &g_stats.failures, 1u, memory_order_relaxed);
        return NULL;
    }
    int is_large = 0;
    void* ptr = aligned_alloc_internal(alignment, size, &is_large);
    if (!ptr) {
        (void)atomic_fetch_add_explicit(
            &g_stats.failures, 1u, memory_order_relaxed);
        return NULL;
    }
    (void)atomic_fetch_add_explicit(
        &g_stats.aligned_alloc_calls, 1u, memory_order_relaxed);
    if (is_large) {
        (void)atomic_fetch_add_explicit(
            &g_stats.large_allocations, 1u, memory_order_relaxed);
    } else {
        (void)atomic_fetch_add_explicit(
            &g_stats.small_allocations, 1u, memory_order_relaxed);
    }
    stats_live_add((uint64_t)size);
    return ptr;
}

static size_t usable_size_of_header(const vel_hdr* hdr) {
    if (!hdr || hdr->magic != VEL_MAGIC_ACTIVE) return 0;
    if (hdr->flags & VEL_FLAG_ALIGNED) return (size_t)hdr->requested;
    if (hdr->class_idx == VEL_CLASS_LARGE) {
        size_t span = (size_t)hdr->span_or_align;
        return span > VEL_HDR_SIZE ? span - VEL_HDR_SIZE : 0;
    }
    if (hdr->class_idx < VEL_NUM_CLASSES) {
        return k_class_sizes[hdr->class_idx];
    }
    return 0;
}

size_t velocity_alloc_usable_size(const void* ptr) {
    if (!ptr) return 0;
    const vel_hdr* hdr =
        (const vel_hdr*)((const char*)ptr - VEL_HDR_SIZE);
    return usable_size_of_header(hdr);
}

void* velocity_alloc_realloc(void* ptr, size_t size) {
    ensure_ready();
    (void)atomic_fetch_add_explicit(
        &g_stats.realloc_calls, 1u, memory_order_relaxed);

    if (!ptr) {
        return velocity_alloc_malloc(size);
    }
    if (size == 0u) {
        velocity_alloc_free(ptr);
        return NULL;
    }

    vel_hdr* hdr = (vel_hdr*)((char*)ptr - VEL_HDR_SIZE);
    if (hdr->magic != VEL_MAGIC_ACTIVE) {
        return NULL;
    }

    uint64_t old_requested = hdr->requested;
    size_t usable = usable_size_of_header(hdr);
    if (size <= usable) {
        hdr->requested = size;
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
        (void)atomic_fetch_add_explicit(
            &g_stats.failures, 1u, memory_order_relaxed);
        return NULL;
    }
    size_t copy_bytes = old_requested < size ? (size_t)old_requested : size;
    if (copy_bytes != 0u) memcpy(new_ptr, ptr, copy_bytes);

    stats_live_sub(old_requested);
    normal_free(ptr);
    if (is_large) {
        (void)atomic_fetch_add_explicit(
            &g_stats.large_allocations, 1u, memory_order_relaxed);
    } else {
        (void)atomic_fetch_add_explicit(
            &g_stats.small_allocations, 1u, memory_order_relaxed);
    }
    stats_live_add((uint64_t)size);
    return new_ptr;
}

void velocity_alloc_free(void* ptr) {
    if (!ptr) return;
    ensure_ready();
    vel_hdr* hdr = (vel_hdr*)((char*)ptr - VEL_HDR_SIZE);
    if (hdr->magic != VEL_MAGIC_ACTIVE) {
        (void)atomic_fetch_add_explicit(
            &g_stats.invalid_frees, 1u, memory_order_relaxed);
        return;
    }
    uint64_t requested = hdr->requested;
    /* Count raw large spans directly; aligned frees release their raw block
     * through normal_free() which must not double-count the public free. */
    if ((hdr->flags & VEL_FLAG_ALIGNED) == 0 &&
        hdr->class_idx == VEL_CLASS_LARGE) {
        size_t span = (size_t)hdr->span_or_align;
        vel_hdr* base = hdr;
        hdr->magic = VEL_MAGIC_FREED;
        (void)munmap(base, span);
        mapped_sub((uint64_t)span);
        (void)atomic_fetch_add_explicit(
            &g_stats.free_calls, 1u, memory_order_relaxed);
        stats_live_sub(requested);
        return;
    }
    normal_free(ptr);
    (void)atomic_fetch_add_explicit(
        &g_stats.free_calls, 1u, memory_order_relaxed);
    stats_live_sub(requested);
}

void velocity_alloc_get_stats(velocity_alloc_stats* out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->alloc_calls = atomic_load_explicit(
        &g_stats.alloc_calls, memory_order_relaxed);
    out->calloc_calls = atomic_load_explicit(
        &g_stats.calloc_calls, memory_order_relaxed);
    out->realloc_calls = atomic_load_explicit(
        &g_stats.realloc_calls, memory_order_relaxed);
    out->aligned_alloc_calls = atomic_load_explicit(
        &g_stats.aligned_alloc_calls, memory_order_relaxed);
    out->free_calls = atomic_load_explicit(
        &g_stats.free_calls, memory_order_relaxed);
    out->failures = atomic_load_explicit(
        &g_stats.failures, memory_order_relaxed);
    out->invalid_frees = atomic_load_explicit(
        &g_stats.invalid_frees, memory_order_relaxed);
    out->bytes_live = atomic_load_explicit(
        &g_stats.bytes_live, memory_order_relaxed);
    out->bytes_live_peak = atomic_load_explicit(
        &g_stats.bytes_live_peak, memory_order_relaxed);
    out->small_allocations = atomic_load_explicit(
        &g_stats.small_allocations, memory_order_relaxed);
    out->large_allocations = atomic_load_explicit(
        &g_stats.large_allocations, memory_order_relaxed);
    out->slabs_mapped = atomic_load_explicit(
        &g_stats.slabs_mapped, memory_order_relaxed);
    out->large_mappings = atomic_load_explicit(
        &g_stats.large_mappings, memory_order_relaxed);
    out->mapped_bytes_current = atomic_load_explicit(
        &g_stats.mapped_bytes_current, memory_order_relaxed);
    out->mapped_bytes_peak = atomic_load_explicit(
        &g_stats.mapped_bytes_peak, memory_order_relaxed);
}

void velocity_alloc_reset_stats(void) {
    atomic_store_explicit(&g_stats.alloc_calls, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_stats.calloc_calls, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_stats.realloc_calls, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.aligned_alloc_calls, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_stats.free_calls, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_stats.failures, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_stats.invalid_frees, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_stats.bytes_live, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.bytes_live_peak, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.small_allocations, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.large_allocations, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_stats.slabs_mapped, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.large_mappings, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.mapped_bytes_current, 0u, memory_order_relaxed);
    atomic_store_explicit(
        &g_stats.mapped_bytes_peak, 0u, memory_order_relaxed);
}
