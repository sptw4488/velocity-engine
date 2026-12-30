# Technical Decisions

## TD-001 Layering
`libvelocity_core` (static C++20) holds reusable diagnostics/config/telemetry logic. `libvelocity.so` provides stable C ABI runtime + optional preload instrumentation. `velocity` CLI and `velocity-monitor` link the core. `libVkLayer_velocity.so` is separate and depends only on the Vulkan loader headers. Reasoning: independently testable, no forced linkage of layer into CLI.

## TD-002 Dependencies
No third-party dependency for foundation. Linux procfs/sysfs used directly; libdrm/Vulkan/GL headers remain optional detection targets. Stable JSON output is hand-written to avoid an extra dependency at foundation stage.

## TD-003 Configuration
INI-style `key = value` file at `~/.config/velocity-engine/velocity.conf`, with embedded defaults and strict validation of known keys/enums. Unknown keys produce validation errors rather than silent acceptance. Per-application profiles in `profiles/<app>.conf`.

## TD-004 Diagnostics default
All telemetry/instrumentation disabled unless explicitly enabled. Profile `diagnostics` requires no system changes and is default.

## TD-005 Error handling
C++ core uses explicit `Status`/`Result`-style returns and `std::optional` where appropriate; no exceptions across C ABI. Missing capability reported as `unavailable` with reason string rather than failing the whole command.

## TD-006 Paths
- Config: `$XDG_CONFIG_HOME` or `~/.config/velocity-engine`
- State: `$XDG_STATE_HOME` or `~/.local/state/velocity-engine`
- Data: `$XDG_DATA_HOME` or `~/.local/share/velocity-engine`
No writes outside these paths (plus explicit output paths requested by user).

## TD-007 Preload instrumentation safety
GLX/EGL hooks live in `libvelocity.so`, activate only when `VELOCITY_GL_INSTRUMENT=1`,
resolve real symbols with `dlsym(RTLD_NEXT)`, use a thread-local recursion guard, write
timestamps into a bounded atomic ring buffer, and write JSON only at process exit.

## TD-008 Vulkan layer chaining and visibility
Layer uses loader interface v2, advances `VkLayerInstanceLink`/`VkLayerDeviceLink` chains,
maps instance/device/queue handles to next-layer dispatch pointers, and marks exported
entry points `visibility("protected")` to prevent ELF preemption by libvulkan (verified by
fixing a loader recursion crash).

## TD-009 Honest telemetry
GPU and frame-time metrics are only emitted when read from real interfaces. Missing sysfs/NVML
or unobserved GPU execution/display timing are reported as unavailable/null with reasons.

## TD-010 Memory and allocator benchmark isolation
Allocator comparison runs a separate `velocity-alloc-bench` child per allocator with
`LD_PRELOAD`; no application process allocator is replaced.

## TD-011 Internal optimizations
Optimizations are user-space CPU collection switches only, off by default, reversible through
config, and benchmarked with interleaved diagnostics-vs-optimized sampling.

## TD-012 Per-thread perf counters
Optional per-thread `perf_event_open` software counters are opened per TID on first observation
and closed when the TID disappears. Process-wide counters remain independent. Denied counters
are reported `unavailable` with reasons; feature is opt-in via `--perf-threads`.

## TD-013 Evidence-based test categories
CTest labels and `docs/TESTING.md` separate unit, fixture, mock, real graphics, Vulkan,
compatibility, packaging, and perf tests. Hardware-dependent tests exit 77 when unavailable.
AMD/NVIDIA/Proton-game validation is explicitly pending rather than simulated as real.

## TD-014 Packaging lifecycle
Installation is user-prefix based; uninstall removes only manifest-listed files. User config
and report directories (XDG) are outside the install manifest and are verified preserved.

## TD-015 Velocity Memory standalone allocator prototype
The allocator is a separate C11 target (`libvelocityalloc.so`) with its own C ABI header and
tests, not linked into `libvelocity.so` and not interposing libc malloc. It uses size classes,
thread-local caches, mmap-backed slabs/large spans, explicit overflow/alignment checks and
atomic stats. Interposition/global replacement remains prohibited until the standalone
module is robust and opt-in per-process evaluation is explicitly configured and measured.

## TD-016 Slab reclamation, snapshot and verification
Velocity Memory keeps each slab descriptor embedded at the mapping base and protects
per-class slab/free lists with per-class mutexes. A per-slab `outstanding` count (live plus
TLS-cached blocks) is updated only on global alloc/free/flush transitions under the class
lock, so TLS cache hits/fills do not change it. A slab is reclaimed only when `outstanding`
is zero and its global free list contains every block; reclamation removes it from class
lists and `munmap`s it without scanning. Snapshot/verify acquire all class locks in ascending
order, then the thread registry lock, then all cache spin locks; normal allocation/free paths
hold at most one class lock or one cache lock, and flush acquires class then cache, preserving
deadlock freedom. Verification checks metadata/free-list/cache/accounting invariants but only
for allocator-owned memory; it does not promise safe validation of arbitrary/unmapped pointers.
No partial-slab `madvise` decommit is implemented; reclamation is whole-slab and requires
fully idle state.

## TD-017 Allocator benchmark methodology (schema v2)
The benchmark uses deterministic seeded workloads shared across allocators, an explicit
warm-up phase, repeated independent measured runs (default 3), and median summaries with
per-run arrays. Per-call latencies include `clock_gettime(CLOCK_MONOTONIC)` overhead, which is
measured separately; throughput uses one timer pair around the workload to avoid per-call
timer cost. Fragmentation/RSS metrics are sampled per run, while `VmHWM` fields are documented
as process-lifetime high-water marks. Optional allocators are loaded into the benchmark
process only (dlopen for tcmalloc/mimalloc; explicit `LD_PRELOAD` benchmark hint for jemalloc
when initial-exec TLS blocks dlopen). This remains a non-isolated host microbenchmark and is
never presented as guaranteed application/frame-time gains.

## TD-018 Isolated memory evaluation orchestration
`velocity memory-eval` is an explicit opt-in evaluation interface; it never replaces the
parent CLI allocator. `[memory_evaluation] velocity_memory` defaults false and CLI
`--velocity-memory`/`--no-velocity-memory` override it for one invocation. Allocator
availability and workloads run in fresh fork/execve children (no shell) launched from the
co-located `velocity-allocator-bench` helper. Children receive a minimal allowlisted
environment (PATH/locale/sanitizer options); inherited LD_PRELOAD, LD_LIBRARY_PATH and
VELOCITY_BENCH_* are dropped. Preload/preload labels are validated; optional library paths
must resolve to regular absolute 64-bit ELF ET_DYN objects matching the host machine.
Children get their own process group, 4 MiB bounded output capture, per-child timeout with
group SIGKILL and unconditional reaping; failures degrade to per-allocator error/skipped
entries while the parent continues. Parent allocator identity and environment are asserted
unchanged in unit tests.

## TD-019 Experimental preload shim boundary
The `LD_PRELOAD` malloc shim is a separate CMake opt-in target
(`VELOCITY_BUILD_MEMORY_SHIM=ON`, default OFF), never installed and never loaded by normal
commands/tests/games. It forwards the malloc family to Velocity Memory, tracks shim-owned
pointers in a hash table allocated via glibc `__libc_malloc`, delegates unowned/foreign
pointers to `__libc_*`, and uses a TLS recursion guard plus synchronized table for threads.
It exists solely to test isolated preload semantics; because glibc can mix hidden and
interposed allocation paths, it is documented as experimental/disabled by default rather
than a general replacement.

## TD-020 Isolated benchmark schema v3
`velocity-allocator-bench` schema v3 keeps schema v2 measured fields and adds `--probe`,
comma-separated `--threads LIST` scaling phases (worker start gate; per-thread deterministic
seeds; `allocator_calls_per_sec`, `logical_ops_per_sec`, `elapsed_ns`,
`scaling_vs_1_thread`) and additive `scaling` JSON/human fields. `memory-eval run` runs one
fresh child per allocator; jemalloc uses validated isolated preload, tcmalloc/mimalloc use
helper dlopen, velocity runs directly against its C ABI in the child, and results remain
single-host microbenchmarks without game-performance claims.

## TD-021 Phase 17 allocator hot-path redesign
Profiling showed shared global `g_stats` atomic RMWs on every allocation/free, TLS cache
spin-lock traffic, per-class mutex acquisition on cache miss/overflow, immutable header
rewrites on free, and `pthread_once` on every call. Phase 17 moves counters/bytes gauges
into per-thread TLS state and folds them on snapshot/stats/reset/thread exit; keeps relaxed
per-op TLS updates single-writer; adds a registered fast path in `ensure_ready()`; makes
`vel_hdr.magic` and `requested` atomic for TSan-clean snapshot/verify reads while leaving
immutable small-block fields alone; uses 64-byte-padded per-class mutexes, cache-aligned TLS
state and O(1) `class_for_size`. The per-cache spin lock is retained because verification
freezes all caches under lock order class locks ascending -> registry -> cache locks; removing
it or switching to lock-free caches requires redesigning verification and changed documented
cache semantics, which was rejected for Phase 17. Batch refill/flush and flush-on-overflow
were also rejected because existing tests encode single-block cache cap-16 ownership/flush
semantics. Partial-slab page `madvise` decommit is rejected as unsafe with the current
layout: slab descriptors are embedded at mapping bases, free-list links live in freed block
payloads, blocks may straddle pages, and TLS-cached blocks must remain readable for
magic/ownership verification. Only fully idle slabs are `munmap`ed in O(1); benchmark schema
v4 reports `partial_decommit_supported=false`/`partial_decommit_bytes=0` and measures
full-slab reclamation/RSS return instead.

## TD-022 Isolated benchmark schema v4 (contention + scaling efficiency)
`velocity-allocator-bench` schema v4 keeps all schema v3 measured/scaling fields and adds
`scaling_efficiency` (`scaling_vs_1_thread / threads`), a deterministic `contention` array
with `hot_small_class` (all worker threads allocate/free the same 64-byte class) and
`cross_thread_free` (64-slot SPSC ring handing blocks to the next worker for cross-thread
frees), and reclamation fields documenting partial-decommit support/bytes. Default
`--threads` is `1,2,4,8` in both helper and `memory-eval` CLI; 16+ threads remain accepted
(up to 32, max 8 entries) for oversubscription checks. `memory-eval` passes the helper JSON
through unchanged in one sanitized child per allocator, so the schema bump is additive and
the parent process allocator/environment contract is unchanged.

## TD-023 Phase 18 remote-free overflow batching and padded class spinlocks
Remote frees overflowing a full per-thread cache contended on per-class mutexes. Phase 18
stores the allocating thread-cache token in the unused small-block `span_or_align` field
(only compared for pointer inequality, never dereferenced; written before ACTIVE release and
read after ACTIVE acquire, refreshed on every pop/global allocation). When a full cache
overflows on a block with a different token, `tls_overflow_remote` takes the class lock then
the cache lock, pushes all cached blocks (<=16) to global slab free lists under one class
lock and retains the new block as entry 0. Same-thread overflow keeps the documented
one-block global push, preserving cap-16/ownership semantics, slab `outstanding` accounting,
cache-flush/reclamation behavior, snapshot/verify and ABI v2. Class locks are 64-byte-padded
atomic spinlocks (`vel_class_lock`: atomic exchange acquire, relaxed spin with pause and
`sched_yield` after 128 spins, release unlock) preserving lock order class locks ascending
-> registry -> cache locks. Stale/reused TLS tokens safely degrade to the same-thread path.
Class-only spinlocks without batching were rejected (no consistent standard gain; legacy
ring collapse unchanged); batch TLS refill, same-thread batch flush and owner-aware
remote-free-into-allocator-cache were rejected because they change documented cache
lifetime/ownership semantics; partial-slab `madvise` remains rejected as unsafe with the
current embedded-metadata layout.

## TD-024 Isolated benchmark schema v5 (remote-free contention workloads)
Schema 5 is an additive extension over schema 4 preserving all existing JSON fields,
workloads and deterministic seeds, and adding four contention workloads across the requested
thread counts: `hot_small_classes` (rotating 16..128 B classes), `batched_handoff` (batched
random-size 16..512 B SPSC ring handoff), `remote_free_exchange` (per-thread bulk
alloc/remote-free rounds synchronized by barriers) and `thread_churn` (repeated create/join
waves exiting with populated caches). Legacy `hot_small_class` and `cross_thread_free`
remain. Comparisons use identical compiler flags and, for Phase 17 vs Phase 18, the same
schema-v5 harness linked against the Phase 17 allocator copy so only allocator code differs;
each allocator runs in an independent process, repeated across independent process
replications, with medians and both real-desktop (profile A) and lower-background/reversed
order (profile B) conditions recorded separately in `BENCHMARK_RESULTS.md`.

## TD-025 Phase 19 steady-state schema v6 and rejected deferred-`munmap` candidate
Policy: no success claim smaller than observed variance; measurements must separate harness
overhead from allocator behavior without pretending it can be blindly subtracted.

Schema 6 is an additive extension over schema 5: `BENCH_SCHEMA_VERSION` becomes 6, every
schema-5 field/workload/seed is preserved, and `steady_state` plus `harness_control`
objects are always emitted (disabled/empty by default so schema-5 CLI behavior is unchanged
unless `--steady-ms`/`--control-ms` are passed). Steady workloads are time-bounded rather
than per-operation barriered: same-thread work runs 64-op bursts, MPMC uses a preallocated
256-slot padded (320-byte) Vyukov-style bounded batch queue (16-block batches, 4
batches/burst), remote exchange uses preallocated block arrays with barriers per 512-op
batch and a two-slot `_Atomic int continue_flag[2]` (the original single flag allowed a
fast peer to overwrite the continue value before a slower peer observed it), and thread
churn coordinates per-batch create/join waves. Workers check time per burst/retry, not per
operation; worker arguments are 64-byte aligned and allocated once. Content marks, realloc
preservation checks, logical-op accounting, scaling vs 1T/efficiency and
`steady_state.verify_ok` (Velocity requires zero live/cached/current slabs after flush) are
reported. Four allocator-free controls (`same_thread_metadata_only`, `mpmc_queue_only`,
`exchange_barrier_only`, `thread_churn_create_join`) report coordination bounds with
`auto_subtracted: false`; they omit memory traffic, branch/cache/TLB and false-sharing
effects and are never subtracted. The two-slot continue flag is required for correctness;
single-slot exchange deadlocked intermittently under stress.

Measurement artifact: the CMake-built `velocity-allocator-bench` links `libvelocityalloc.so`
as a shared library while competitor allocators are linked into the executable, adding
~17% per-call overhead to Velocity in that binary. Final Phase 19 comparison therefore uses
one byte-identical statically linked harness binary for every allocator
(`velocity_p19` == `velocity_p18`, sha256 `d55f8fcb...`). CMake builds remain authoritative
for functional/sanitizer tests.

Allocator decision: no optimization accepted. Diagnostic counters from a disposable
instrumented copy (outside the committed tree) showed TLS-hit-dominated same-thread,
multi-class and sustained-pressure workloads are cache-lock/bookkeeping-bound; class cache
overflow/drain drives `class_cache_cycle`; MPMC/remote-exchange/P-C imbalance consumers
have `pop_hit=0` allocation misses with heavy remote-overflow flushing and class contention;
thread churn adds flush/slab-transition and ~20–30 µs create/join control cost. A
deferred-`munmap` candidate (deferring slab reclamation when remote frees overflow caches)
substantially improved contended 8T remote-free exchange in Profile A (9.85 -> 17.15 M
allocator calls/s; A/B 9.85/10.64 -> 17.15/17.22 M) but consistently regressed sustained 8T
thread churn (A 4.08 -> 3.27 M, B 4.05 -> 3.00 M; -20% to -26%) and did not improve the
standard summary (A 32.06 -> 31.66 M, B 32.27 -> 31.80 M); a remote-overflow-only deferral
did not remove the churn regression. It was rejected as a trade of one workload for a
Phase 18 gain and as added reclamation-delay lifetime complexity. `src/alloc/alloc.c` was
restored byte-for-byte from Phase 18 (sha256 `31f43072...`), so all Phase 17/18 gains,
ABI v2, cap-16 ownership, flush/reclamation, snapshot/verify, stats and shim delegation are
unchanged. Earlier rejected designs remain (class-only spinlocks without batching, batch
TLS refill, same-thread batch flush, owner-aware remote-free-into-allocator-cache,
partial-slab `madvise`). Phase 20 should target allocation-miss/global-path and per-class
synchronization in handoff/remote-free workloads, class cache overflow/drain behavior and
thread-exit flush/reclamation only with a full correctness/lifetime design.
