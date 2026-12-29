# Architecture

```
include/velocity/       Public headers (C++20 core + C ABI runtime.h, alloc.h)
src/core/               Config, logging, platform, CPU, process CPU, memory,
                        GPU/telemetry, frame stats, frame trace, profiles, JSON, monitor
src/runtime/            libvelocity.so: C ABI runtime + opt-in GLX/EGL preload hooks
src/layer/              libVkLayer_velocity.so: Vulkan observational layer
src/cli/                velocity CLI
src/monitor/            velocity-monitor
src/alloc/              libvelocityalloc.so: standalone Velocity Memory allocator prototype
src/bench/              velocity-alloc-bench helper
tests/                  Unit, CLI, preload, Vulkan layer, launch, install/uninstall tests
scripts/                install/uninstall, velocity-launch, benchmark.py
config/                 Example user configuration
docs/                   ARCHITECTURE.md, COMPATIBILITY.md
```

## Runtime flow
1. CLI loads user config (defaults: diagnostics profile, no system changes).
2. Core modules query procfs/sysfs; optional interfaces are probed and reported as unavailable
   with reasons when absent.
3. Text/JSON output is rendered; no files written except explicit report/benchmark outputs.
4. Optional instrumentation is activated only per process:
   - OpenGL: `LD_PRELOAD=libvelocity.so` + `VELOCITY_GL_INSTRUMENT=1`; hooks resolve real
     symbols via `dlsym(RTLD_NEXT)`, protect against recursion, store bounded lock-free
     intervals, write JSON at exit.
   - Vulkan: loader layer with `VkNegotiateLayerInterfaceVersion` v2 and `VK_LAYER_LINK_INFO`
     chaining; per-instance/device dispatch maps under shared mutexes; observational-only
     counters and bounded present intervals.
5. `velocity frames` analyzes generated JSON or CSV traces with explicit category separation.

## Velocity Memory allocator prototype (opt-in, not interposed)
`libvelocityalloc.so` exposes a standalone C11 C ABI (`include/velocity/alloc.h`, ABI v2) for
evaluation: `velocity_alloc_malloc/calloc/realloc/aligned_alloc/free/usable_size`,
`velocity_alloc_usable_size`, legacy stats plus `velocity_alloc_snapshot_get`,
`velocity_alloc_flush_thread_cache` and `velocity_alloc_verify`. Normal requests (0–32768 B)
map to 16-byte-granularity size classes carved from mmap-backed 64 KiB+ slabs; each slab
embeds its descriptor and owns a per-slab global free list, and every block has a 32-byte
header with magic/class/requested metadata for realloc, usable size and double-free detection.

Freed blocks go through per-thread caches (capacity 16/class, protected by a small spin lock
visible to snapshot/verify/flush) and overflow to per-slab global free lists under per-class
mutexes; pthread key destructors flush caches on thread exit. Each slab tracks `outstanding`
blocks (live + TLS-cached) under its class lock; TLS cache hits/fills do not change it. When
`outstanding` reaches zero and the global free list contains every block, the slab is removed
from class lists and `munmap`ed in O(1), so active allocations or TLS cache references are
never reclaimed. Partially used slabs stay mapped (no partial-slab `madvise` decommit).
Requests above 32768 B and over-aligned requests use direct anonymous mmap raw spans
(over-aligned allocations align a user pointer inside a raw allocation while storing the raw
base).

`velocity_alloc_snapshot_get` returns a versioned, lock-safe snapshot of live/cached/retained
bytes, fragmentation, slab/large/mapped/reclaimed accounting and counters without performing
allocations; `velocity_alloc_verify` checks slab/class geometry, free-list and cache ownership,
and accounting under the same lock ordering (class locks ascending -> registry -> cache locks)
and returns a status plus first-error report. Verification inspects allocator metadata only and
does not claim arbitrary/unmapped pointers are safe to pass. This module is not linked into
`libvelocity.so`, is not the CLI allocator, and does not interpose `malloc`/`free`;
`velocity-allocator-bench` measures it directly (latency, throughput, usable-overhead
fragmentation, RSS and slab reclamation) against glibc and optional installed allocators in
separate benchmark processes.

## Optimization model
All switches are user-space config booleans, off by default in diagnostics, individually
reversible:
- `low_overhead_collector`: skips optional per-sample cpufreq/pressure queries.
- `cache_static_queries`: caches static topology/frequency limits.
No system settings, clocks, governors, affinity, schedulers, loaders, or (global) allocators
are modified. The standalone Velocity Memory prototype is not wired into any process.

## Error handling
Missing capabilities produce `unavailable` fields/reasons rather than failures. C ABI uses
integer status codes; C++ core uses explicit `Status`/optionals.
