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
`libvelocityalloc.so` exposes a standalone C11 C ABI (`include/velocity/alloc.h`) for
evaluation: `velocity_alloc_malloc/calloc/realloc/aligned_alloc/free/usable_size` plus atomic
stats. Normal requests (0–32768 B) map to 16-byte-granularity size classes carved from
mmap-backed 64 KiB+ slabs; each allocation has a 32-byte header with magic/class/requested
metadata for realloc, usable size and double-free detection. Freed blocks go through
per-thread free caches (pthread key destructor flushes on thread exit) then per-class
mutex-protected global lists on overflow; slabs refill under the per-class lock. Requests
above 32768 B and over-aligned requests use direct anonymous mmap raw spans (over-aligned
allocations align a user pointer inside a raw allocation while storing the raw base).
This module is not linked into `libvelocity.so`, is not the CLI allocator, and does not
interpose `malloc`/`free`; `velocity_allocator_bench` measures it directly (latency,
usable-overhead fragmentation, peak RSS) against glibc in separate processes.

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
