# Architecture

```
include/velocity/       Public headers (C++20 core + C ABI runtime.h, alloc.h)
src/core/               Config, logging, platform, CPU, process CPU, memory,
                        GPU/telemetry, frame stats, frame trace, profiles, JSON, monitor
src/runtime/            libvelocity.so: C ABI runtime + opt-in GLX/EGL preload hooks
src/layer/              libVkLayer_velocity.so: Vulkan observational layer
src/cli/                velocity CLI
src/monitor/            velocity-monitor
src/alloc/              libvelocityalloc.so: standalone Velocity Memory allocator prototype,
                        velocity-allocator-bench, experimental opt-in alloc_shim.c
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

Freed blocks go through per-thread caches (capacity 16/class) and overflow to per-slab
global free lists under 64-byte padded per-class atomic spinlocks; pthread key destructors
flush caches and fold per-thread stats on thread exit. Phase 20 replaces the per-operation
cache spin lock with a single-owner sequence counter (seqlock) protocol: owner pop/push
publishes odd/even `seq` with release ordering while verify snapshots caches in read mode
and retries the complete cache+slab scan on any sequence change. Verify sets every cache's
`stop` flag under all class locks and the registry lock; stopped caches fall back to the
global path until verify clears the flags, and flush/overflow/destructor cache mutations are
serialized by the class lock holding the same lock order as verify. Owner pop/push checks
`stop` and otherwise uses only atomic cache accesses, with no per-operation lock or fence
beyond the seqlock's release/acquire ordering. Class-lock contention sets a TLS `miss_pace`
flag; only threads that observed contention execute a serializing exchange at the TLS->global
miss transition to avoid a lock convoy, while uncontended single-thread paths pay nothing.
Small-block slab sizing keeps 64 blocks per slab for payload classes up to 4096 B (larger
classes retain 8-block sizing; all slabs keep the 64 KiB floor) so a 64-op burst fits one
slab without map/reclaim churn. Small blocks carry the allocating thread-cache token as a hint
(compared only for pointer inequality, never dereferenced): when a remote free overflows a
full cache, the freeing thread flushes the whole class cache (<=16 blocks) under one class
lock and retains the new block as cache entry 0, preserving the cap-16/ownership semantics;
same-thread overflow keeps the one-block global push. Each slab tracks `outstanding` blocks
(live + TLS-cached) under its class lock;
TLS cache hits/fills do not change it. When `outstanding` reaches zero and the global free
list contains every block, the slab is removed from class lists and `munmap`ed in O(1), so
active allocations or TLS cache references are never reclaimed. Phase 17 keeps per-thread
operation/byte statistics in TLS and folds them into global totals on snapshot/stats/reset
and teardown rather than doing shared atomic RMWs per call; `ensure_ready()` has a registered
fast path; size-class lookup (`class_for_size`) is O(1); small-block headers use atomic
`magic`/`requested` for race-free snapshot/verify reads and leave immutable fields unchanged
on pop/push. Phase 18 adds remote-free overflow batching plus 64-byte-padded class
spinlocks, publishing the TLS-cache token before ACTIVE release and reading it after ACTIVE
acquire; verification/snapshot ignore the token and stale/reused tokens safely degrade to
the same-thread overflow path. Verification lock order is class locks ascending -> registry
(no cache locks remain); owner operations are validated by the per-cache seqlock retry loop.
Partially used slabs stay mapped; partial-slab page `madvise` decommit is
deliberately not implemented because embedded slab descriptors, inline free-list links in
freed payloads, potentially page-straddling blocks, and TLS-cached headers that must remain
readable for verification make page decommit unsafe without a layout redesign. Only fully
idle slabs return pages via `munmap`.
Requests above 32768 B and over-aligned requests use direct anonymous mmap raw spans
(over-aligned allocations align a user pointer inside a raw allocation while storing the raw
base).

`velocity_alloc_snapshot_get` returns a versioned, lock-safe snapshot of live/cached/retained
bytes, fragmentation, slab/large/mapped/reclaimed accounting and counters without performing
allocations; `velocity_alloc_verify` checks slab/class geometry, free-list and cache ownership,
and accounting under class locks ascending -> registry plus the stop/seqlock cache scan retry
protocol and returns a status plus first-error report. Snapshot remains lock-safe and
momentarily approximate for live/cached gauges under concurrent owner pop/push because it
does not read cache slots or stop owners; verification is the strict ownership/lifetime check.
Verification inspects allocator metadata only and
does not claim arbitrary/unmapped pointers are safe to pass. This module is not linked into
`libvelocity.so`, is not the CLI allocator, and does not interpose `malloc`/`free`;
`velocity-allocator-bench` measures it directly (latency, throughput, usable-overhead
fragmentation, RSS and slab reclamation) against glibc and optional installed allocators in
separate benchmark processes.

## Isolated memory evaluation (explicit opt-in)
`velocity memory-eval status|run` (core: `src/core/memory_eval.cpp`,
`include/velocity/memory_eval.h`) never changes the calling process's allocator or
environment. Configuration key `[memory_evaluation] velocity_memory` defaults to false;
`--velocity-memory` / `--no-velocity-memory` override it for one invocation only. `status`
probes each candidate (`glibc`, `velocity`, `jemalloc`, `tcmalloc`, `tcmalloc-minimal`,
`mimalloc`) in a small isolated child and reports availability, mode, enable state and
reason. `run` executes the full `velocity-allocator-bench` workload in one child per selected
allocator.

Isolation details: the helper is located next to `/proc/self/exe`; each child uses
`fork`/`execve` without a shell, a sanitized environment allowlist (`PATH`, `LC_ALL`, `LANG`
and sanitizer options only — inherited `LD_PRELOAD`, `LD_LIBRARY_PATH` and `VELOCITY_BENCH_*`
are never forwarded), a new process group, bounded stdout/stderr capture (4 MiB), a
per-child timeout with `SIGKILL` to the process group, and mandatory `waitpid` reaping.
Optional production libraries are discovered in standard system library directories and
validated as absolute, canonical, regular 64-bit ELF `ET_DYN` matching the host machine
before use. jemalloc is loaded only in its isolated child via validated `LD_PRELOAD`
(initial-exec TLS blocks dlopen); tcmalloc/mimalloc are dlopened by the helper child.
Velocity Memory runs in a child linked directly against its C ABI and is included only when
explicitly enabled. Any child failure, timeout or missing library is reported per allocator
without affecting the parent or other children.

Schema 6 `velocity-allocator-bench` is additive over schema 5: it preserves every
schema-5 field, workload and deterministic seed (including schema-5's
`hot_small_classes`, `batched_handoff`, `remote_free_exchange` and `thread_churn`
contention workloads, schema-4's scaling fields and `partial_decommit_*` capability fields,
and `--probe`) and always emits additive `steady_state` and `harness_control` objects that
are disabled/empty by default. `--steady-ms` (positive clamps 10..60000, default 0)
enables nine time-bounded sustained workloads with `--steady-warmup-ms`, `--steady-threads`
and `--steady-workloads` (names or `all`): `same_thread_mixed`, `multi_class_mix`,
`sustained_pressure`, `class_cache_cycle`, `mpmc_handoff_balanced`,
`remote_free_exchange_sustained`, `pc_imbalance_producers`, `pc_imbalance_consumers` and
`thread_churn_sustained`. Workers preallocate communication state (64-byte-aligned worker
arguments, 64-op same-thread bursts, 320-byte padded 256-slot Vyukov-style MPMC batch
queue with 16-block batches, 512-op barrier exchange rounds with a two-slot continue flag,
per-burst time checks rather than per-operation barriers) and report rates, ns/call,
scaling vs 1T/efficiency, Velocity snapshot/reclamation and `verify_ok`. `--control-ms`
enables four allocator-free harness controls (`same_thread_metadata_only`,
`mpmc_queue_only`, `exchange_barrier_only`, `thread_churn_create_join`) reported with
`auto_subtracted: false`; they bound coordination cost and are never subtracted. Final
Phase 19 and Phase 20 measurements use identical statically linked harness binaries
because the CMake-built benchmark links `libvelocityalloc.so` as a shared library
(~17% per-call linkage artifact); this is disclosed and separate from allocator behavior.
Default
`--threads` remains `1,2,4,8`; 16+ threads are accepted for oversubscription checks. The
allocator TSan build option is `VELOCITY_ENABLE_TSAN=ON` (mutually exclusive with
ASan/UBSan); CI runs allocator TSan and opt-in shim jobs. Phase 19 made no allocator code
change (`src/alloc/alloc.c` remains byte-identical to Phase 18). Phase 20 changes only
`src/alloc/alloc.c` (owner-seqlock TLS caches, verify stop/retry, contention-adaptive miss
pacing, 64-block slab sizing for payload <= 4096 B, unconditional `outstanding` decrement)
and targeted Phase 20 tests; ABI v2, public structures, cap-16 ownership, flush/reclamation,
snapshot/verify APIs, stats and shim delegation remain unchanged.

## Experimental preload shim (opt-in target, never installed)
`src/alloc/alloc_shim.c` builds only with `-DVELOCITY_BUILD_MEMORY_SHIM=ON` as
`libvelocityalloc_shim.so`, is excluded from install rules, and is never loaded by the CLI,
runtime, launcher or normal tests. It interposes malloc/calloc/realloc/free, aligned and
memalign APIs and usable-size queries, forwarding allocations to Velocity Memory and
tracking shim-owned pointers in a hash table allocated via `__libc_malloc`; foreign pointers
are delegated to glibc `__libc_*`. A thread-local recursion guard protects initialization,
TLS-backed state serves concurrent threads, cross-thread frees consult the table, and the
self-test checks aligned semantics, foreign page-boundary pointers, threads, verification
and deliberate teardown allocation. It is a correctness experiment for isolated evaluation,
not a general-purpose allocator replacement; mixed hidden/interposed glibc allocation paths
remain unsupported, so it stays disabled by default and is not used for game processes.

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
