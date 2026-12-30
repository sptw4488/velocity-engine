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
fully idle state. Historical note: Phase 20 superseded the per-cache spin locks with
single-owner seqlock publication and a verify stop/retry scan; the current lock order is
class locks ascending -> registry lock with no cache locks (see TD-026). Reclamation,
`outstanding` accounting and the whole-slab-only rule are unchanged.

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
cache semantics, which was rejected for Phase 17. Historical note: Phase 20 replaced the
per-operation cache spin lock with owner-seqlock publication and verify stop/retry (TD-026);
Phase 17's layout/stats decisions and the rejected batch refill/flush semantics remain.
Batch refill/flush and flush-on-overflow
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
-> registry -> cache locks. Historical note: Phase 20 removed the cache lock from owner
pop/push and changed verification to the stop/retry protocol and lock order class locks
ascending -> registry with no cache locks (TD-026); remote-free batching and token semantics
are unchanged. Stale/reused TLS tokens safely degrade to the same-thread path.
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

## TD-026 Phase 20 owner-seqlock TLS caches, adaptive miss pacing and slab burst sizing
Policy: no success claim smaller than observed variance; only changes that improve
allocator-owned cost without regressing ordinary paths, ownership/lifetime guarantees or
reclamation are retained.

Decision: replace the per-thread cache's per-operation spin lock with single-owner seqlock
publication, keep cross-thread cache mutations serialized by the existing class lock, and
retain strict verification through a stop/retry protocol.
- Each `vel_tls_cache` has atomic `entries`/`count`, an atomic `seq`, a `stop` flag, and a
  verify-only `verify_seq` scratch field. Owner pop/push executes under its own seqlock:
  store odd `seq` + release fence, mutate entry/count/header, release-store even `seq+2`.
  Snapshot does not read cache slots and remains momentarily approximate for gauges under
  owner mutation; verification is the strict ownership/lifetime check.
- Lock order remains class locks ascending -> registry lock. Owner pop/push takes no class,
  registry or cache lock. Flush, remote-overflow batching and thread-exit destructor still
  take the relevant class lock, which serializes them against verify's all-class region.
- `velocity_alloc_verify` locks all classes, locks the registry, sets every registered
  cache's `stop=1`, clears per-slab `verify_cached`, and attempts a complete cache snapshot
  plus slab/free-list/metadata scan. Caches whose `seq` is odd or changes during the attempt
  invalidate the attempt and the whole scan retries until every visited cache has a stable,
  even sequence across the complete scan. Stopped caches return miss/overflow fallbacks so
  their owners fall through to the class-lock path (blocking behind verify) until `stop` is
  cleared. This prevents livelock/ownership races without resurrecting a per-op cache lock.
- `stop` is acquire-checked on owner pop/push; no new cache operation starts after verify
  observes a stable attempt, and any in-flight operation is caught by the sequence change.
- Validation-only refactor: free/aligned/realloc paths validate `VEL_MAGIC_ACTIVE` once and
  share a `release_active_block` helper; realloc and `usable_size_active` skip a duplicate
  magic load on a header already validated in the same call. No API or invalid-free count
  behavior changes.
- Flush and remote-overflow flush drain entries using a local count and publish the final
  cache count once (`0` or `1` after retaining the new remote-free block), reducing repeated
  count stores while class lock excludes verify. Slab `outstanding` decrement in
  `slab_push_global_locked` is unconditional (every pushed block was counted in outstanding;
  the old `> 0` guard could mask accounting corruption rather than preserve reclamation).
- Slab sizing: `target_blocks = payload <= 4096 ? 64 : 8` with the existing 64 KiB floor and
  4 KiB alignment. Baseline 8-block sizing with the 64 KiB floor yielded only ~62/31/15
  blocks for 1024/2048/4096 B classes, so 64-op alloc/free bursts forced repeated slab
  map/reclaim cycles and class-lock transitions (dominant cost in `class_cache_cycle` and
  related overflow patterns). Smaller classes already hit the 64 KiB floor; classes >4096 B
  keep 8-block sizing to bound RSS. Tradeoff measured and disclosed: at most ~0.27–0.32 MB
  extra peak RSS on the 2048-block fragmentation workload (usable overhead ratio unchanged,
  full reclamation and zero retained bytes unchanged); the standard summary at 4096 blocks
  showed slightly fewer peak slabs/bytes and similar/lower peak RSS.
- Contention-adaptive miss pacing: when `class_lock()` sees contention it sets the calling
  thread's TLS `miss_pace` flag. `tls_pop_block` on an empty cache for such a thread performs
  an atomic exchange on `miss_pace` before returning a miss (serializing the TLS->global
  transition for threads that already observed class-lock contention). Uncontended and
  single-thread paths pay only the initial cache check and never execute the exchange; this
  avoids the ~17% `class_cache_cycle` single-thread cost measured for an always-on barrier
  while preventing contended miss lock convoys.

Rejected/abandoned Phase 20 candidates (disposable copies under `/tmp/opencode/p20`, not in
repository unless noted):
- Batch TLS refill changed cache-ownership/lifetime test expectations
  (`tests/test_alloc.c:556/557` and `1449/1450/1451` failed) and was rejected rather than
  weakening tests.
- Ticket/MCS/pthread mutex class locks, TTAS/spin/yield variants and layout-shift tuning did
  not consistently beat the padded atomic spinlock across workloads.
- Deferred/reclaim-deferral and same-thread batch flush either changed reclamation/lifetime
  semantics or regressed sustained churn/exchange (extending Phase 19 findings).
- Owner-aware remote-free-into-allocator-cache requires dereferencing/locking another
  thread's cache lifetime and was rejected as an ownership-safety change.
- Partial-slab `madvise` remains unsafe with embedded slab descriptors, inline free-list
  links, page-straddling blocks and readable TLS-cached headers; not implemented.
- Lock-removal-only isolation candidate regressed paired `mpmc_handoff_balanced` (-11.5%),
  showing that removing synchronization without pacing/overflow fixes is not sufficient.
- Validation-only refactor alone, pop-miss pause variants and always-on pop-miss
  barrier/fence: always-on fence cost ~17% at 1T `class_cache_cycle`; adaptive contended-only
  pacing was retained instead.

Verified Phase 20 behavior: ABI v2, public structures, cap-16 cache semantics, ownership,
snapshot/verify APIs, flush/thread-exit reclamation, stats and opt-in shim delegation are
unchanged. New tests cover verify stop/retry races with remote overflow/flush/TLS-exit/hot
paths and 64-block slab burst reclamation for 1024/2048/4096 B. Full benchmark/verification
evidence is recorded in `BENCHMARK_RESULTS.md` and `docs/TESTING.md`.
