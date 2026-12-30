# Known Issues / Limitations

## Validated on the project host (x86_64 Linux, Intel iGPU)
- Real GLX (`glx_smoke`) and EGL (`egl_smoke`) preload instrumentation using Mesa.
- Real Vulkan loader 1.4.370 + Intel ANV, including headless swapchain frame loop.
- Thread-level perf software counters available on this host (`perf_event_paranoid=2`).

## Pending hardware / environment validation (not claimed)
- No AMD GPU: amdgpu sysfs/hwmon telemetry only fixture-tested.
- No NVIDIA GPU: NVML backend and NVIDIA Vulkan driver untested; fallback tested.
- No real Proton+DXVK/VKD3D-Proton game title was run. Proton Experimental and bundled
  DXVK/VKD3D binaries are present, and Proton-like environment preservation was tested with
  a real Vulkan process. Direct3D calls before translation are not observed or claimed.
- Other CPU architectures are not built/validated.

## Measurement limitations
- CPU migrations are observed only when a thread's last-CPU field differs between samples.
- Per-thread perf counters are opt-in (`--perf-threads`); opening one counter set per thread
  may fail under stricter permissions and is then reported `unavailable` per thread.
- Vulkan present intervals are CPU present-call timestamps; fence/idle waits are CPU-side
  blocked durations. GPU execution and displayed-frame timing are not observed.
- Preload reports are flushed at normal process exit (`atexit`); termination by signal
  does not flush a report.
- OpenGL reports contain swap intervals, not GPU or display timing.
- Allocator contention is not observable via portable procfs interfaces.
- Benchmarks are on a non-isolated desktop (apps left running); long-run stability was
  measured over 3000-iteration sampling runs, not multi-hour soak tests. PSI
  (`/proc/pressure/*`) is absent, `perf record` sampling is blocked by
  `perf_event_paranoid=2` (`perf stat` works), and mimalloc is not installed on this host.
- Phase 19 steady-state and harness-control timings are host microbenchmarks. Controls
  bound metadata/queue/barrier/create-join coordination cost but do not model memory
  traffic, branch/cache/TLB effects or false sharing, and are never automatically
  subtracted. Profile B is a reversed-order lower-background reference, not isolated or
  quiescent. 16T runs are oversubscribed on this 4C/8T host. The final matrix uses
  identical statically linked harness binaries to avoid the ~17% per-call shared-library
  linkage artifact of the CMake benchmark binary; that is a measurement artifact, not an
  allocator difference. No claim smaller than observed spread is made.
- Phase 20 matrix conditions: Profile A and B each ran 5 independent reps x 6 allocators
  with desktop apps left running and no system/power tuning; 16T oversubscribed stress ran
  only 2 reps. Observed spread reached 44.8% (Velocity `class_cache_cycle` 8T Profile B);
  standard-summary throughput spread was 5.9% (A) / 24.0% (B) for P20 vs 1.7% / 1.5% for
  P19, including one Profile B rep-2 ambient-load outlier (28.72 vs 37.50-37.74 M logical
  ops/s). The 16T summary used 1 thread x 1000 ops x 1 run, so its P99/P95 tails are noisy
  and not acceptance evidence (P20 malloc P99 66,756 ns vs P19 38,263 ns while P95 improved
  277 vs 31,364 ns); its RSS at peak/slab bytes are also higher (4,514 vs 3,760 kB;
  2,297,856 vs 1,507,328 B, 23 slabs both). A 3-rep 2048-block memory run showed the
  1024-4096 B slab-sizing tradeoff (+4.6% slab bytes, +3.3% RSS at peak, +4.0% VmHWM final;
  usable overhead unchanged, full reclamation). The `max spread` columns in
  `BENCHMARK_RESULTS.md` are the maximum relative half-range across all summary fields,
  not just throughput.

## Phase 12 audit notes
- Vulkan present-interval statistics are global across queues; multiple queues interleave
  timestamps and are not separated per queue.
- Layer/GL reports flush only at normal process exit; signals do not flush a report.
- LeakSanitizer with `detect_leaks=1` passes core/CLI tests but Vulkan smoke tests report a
  leak inside the third-party system layer `libVkLayer_pacer.so` (not Velocity Engine).
- CMake package export config is not provided; consumers use installed headers and link
  `libvelocity.so` directly. Installation is plain user-prefix files + Vulkan layer manifest.

## Velocity Memory prototype (Unreleased)
- `libvelocityalloc.so` is standalone and opt-in: it does not interpose `malloc`/`free`, is
  not linked into `libvelocity.so` or the CLI, and no application or test process uses it as
  its global allocator.
- Slabs are reclaimed via `munmap` only when completely idle: no live allocations, no
  TLS-cached references, and the global free list holds every block. Reclamation requires a
  thread-cache flush (`velocity_alloc_flush_thread_cache`) or thread exit for caches holding
  references; partially used slabs stay mapped. Partial-slab page `madvise` decommit was
  evaluated in Phase 17 and deliberately not implemented: slab descriptors are embedded at
  the mapping base, free-list links live in freed block payloads, blocks may straddle pages,
  and TLS-cached blocks must stay readable for magic/ownership verification; decommitting any
  page containing live, free-list, metadata or cached blocks would corrupt state or break
  verification. Schema 4+ (current schema 6) reports `partial_decommit_supported=false`
  and `partial_decommit_bytes=0`; full-slab reclamation returns per-run RSS to baseline in
  benchmark runs, but requires a cache flush or thread exit for cached blocks. Large mappings are unmapped on free, but shrinking a large realloc in place
  does not release tail pages.
- Phase 20 replaces per-thread cache spin locks with single-owner seqlock publication
  (odd `seq` + release fence before owner pop/push mutation, release-store `seq+2` after).
  Verification holds all class locks ascending then the registry lock (no cache locks),
  sets every registered cache's `stop` flag, scans cache snapshots and slabs, and retries
  the complete scan until every visited cache sequence is stable/even; stopped owners
  return miss/overflow fallbacks to the class-lock path until verify clears the flag.
  Snapshot remains lock-safe and momentarily approximate for live/cached gauges under
  concurrent owner pop/push because it does not read cache slots or stop owners;
  verification is the strict ownership/lifetime check. Neither snapshot nor verification
  safely validates arbitrary/unmapped pointers, and verification does not detect memory
  corruption outside allocator metadata. Very large slab counts make snapshot/verify
  O(total blocks) and they should be treated as diagnostic tools, not hot-path calls.
- Per-thread caches use a single-owner sequence-counter (seqlock) protocol with no per-op
  cache spin lock; flush, remote-free overflow and thread-exit destructor take the relevant
  class lock. Verify uses the stop/retry scan described above. Per-class locks are
  64-byte-padded atomic spinlocks; class-lock contention sets a per-thread `miss_pace`
  flag so only threads that observed contention execute a serializing atomic exchange at
  an empty cache's TLS->global miss, while uncontended/single-thread paths pay nothing.
  Small-block slabs keep 64 blocks per slab for payload <=4096 B (larger classes keep
  8-block sizing; 64 KiB floor, 4 KiB alignment). Raw latency/throughput remains slower
  than optimized production allocators (jemalloc/tcmalloc-minimal) on most raw steady
  workloads. Historical context: Phase 17 removed shared per-op statistics atomics, made
  `ensure_ready()`/class mapping fast and kept immutable headers untouched (single-thread
  throughput 14.57M -> 27.08M logical ops/s, 8T scaling 0.78x -> 3.02x); Phase 18 added
  remote-free overflow batching (TLS-cache token hint; compared only, never dereferenced)
  and padded class spinlocks; Phase 19 diagnostic counters showed TLS-hit workloads were
  cache-lock/bookkeeping-bound, `class_cache_cycle` suffered cache-overflow and
  slab-transition churn, and MPMC/exchange/P-C consumers were allocation-miss/class-lock
  dominated, while accepting no allocator optimization (a deferred-`munmap` candidate
  regressed 8T thread churn ~20-26%). Phase 20 accepted the seqlock caches, verify
  stop/retry, validation-only refactor, unconditional `outstanding` decrement, 64-block
  slab sizing for <=4096 B classes and adaptive miss pacing; it improved the standard
  summary +16.0-16.7% median, ordinary steady workloads +12.8-23.7%, `class_cache_cycle`
  +25-644% depending on profile/thread count, and 1T/8T/16T cross-thread cells generally,
  while some contended 2T/4T cells stayed near-neutral/mixed with high spread (up to
  28.3% on some cells) and 16T `thread_churn_sustained` was -1.7% (2 reps). Larger-class
  slab sizing costs ~0.27-0.32 MB more peak RSS in the 2048-block fragmentation case
  (usable overhead ratio unchanged, full reclamation and zero retained bytes). Per-thread
  stats are folded on snapshot/stats/reset/thread exit and live gauges remain momentarily
  approximate under concurrent mutation. No claim of allocator superiority or game
  performance is made.
- Cross-thread contention remains weaker than production allocators in absolute terms.
  Legacy `cross_thread_free` stayed below 1T at 8T for Velocity and most competitors because
  the 64-slot SPSC ring/yield handoff dominates; `hot_small_class`/`hot_small_classes` scale
  sublinearly due to shared size-class/cache ownership; several contention phases are short
  and noisy. Phase 18 improved remote-free-heavy bulk exchange and thread churn; Phase 20
  improved ordinary/TLS-hit steady workloads and `class_cache_cycle` strongly, with mixed/
  near-neutral high-spread 2T/4T MPMC/remote-exchange/P-C cells (e.g. MPMC 2T -3.6% A/-0.1%
  B, 4T -4.8% A/+2.9% B; producers 2T -3.8% A/-6.8% B; consumers 8T -6.9% A/-1.1% B) and
  16T thread churn -1.7%; focused/screening paired comparisons showed small
  near-neutral-to-positive effects for MPMC 2T (+1.33% paired over 12x800 ms), consumers
  8T (+1.86% paired over 10x400 ms), and producers/consumers 2T (+4.9%/+12.0% paired in a
  5-rep screen). No final-matrix claim below observed spread is made. Benchmark contention
  results include harness ring atomics, barriers and `sched_yield` waits. Partial-slab
  `madvise` decommit remains unimplemented (unsafe with embedded metadata, inline free-list
  links, page-straddling blocks and readable TLS-cached headers); only fully idle slabs are
  `munmap`-reclaimed.
- `velocity_alloc_usable_size()` returns requested bytes for over-aligned allocations (and
  reports raw backing in snapshot usable bytes); `realloc` preserves alignment when grown.
- Double-free/invalid-free detection relies on header magic; it is not a substitute for
  sanitizers and cannot validate arbitrary/unmapped pointers.
- `velocity-allocator-bench` is a non-isolated host microbenchmark; per-call timing includes
  `clock_gettime` overhead (~28–30 ns P50 here), throughput uses one timer pair, and VmHWM
  fields are process-lifetime high-water marks affected by warm-up/repeated runs. Comma-
  separated `--allocator` runs share one process heap. Explicit `LD_PRELOAD` is needed for
  jemalloc when initial-exec TLS blocks dlopen (benchmark process only). Schema 6's steady
  workloads are time-bounded rather than per-operation-barriered and preallocate worker
  structures, but still include harness batching/barrier/queue costs disclosed by the
  controls; they are not allocator-only timings. Some steady workloads had spread up to
  44.8% (Velocity `class_cache_cycle` 8T in Profile B, Phase 20); 16T steady spread reached
  20.7% (`pc_imbalance_consumers`) and 16T summary spread 35.2% with only 2 reps. Results
  are not application performance claims or allocator superiority evidence.
- `[memory_evaluation] velocity_memory` / `velocity memory-eval` is an isolated evaluation
  interface only; it does not select Velocity Memory for applications or replace the CLI
  process allocator.
- Experimental preload shim (`libvelocityalloc_shim.so`, built only with
  `VELOCITY_BUILD_MEMORY_SHIM=ON`, never installed or auto-injected) passes its own
  malloc/calloc/realloc/free/aligned, foreign-pointer, early-init, thread/cross-thread,
  verification and teardown self-test. It remains experimental because glibc can allocate
  through hidden non-interposed paths and free through interposed paths (or vice versa);
  the shim is not a general malloc replacement and must not be injected into normal games.
- Isolated `memory-eval` benchmarks are synthetic single-host microbenchmarks with timer
  overhead and ambient load; Phase 17 velocity scaling is 2.35–2.70x at 4T and 2.83–3.02x at
  8T across two invocations, but raw latency/throughput still trails jemalloc/tcmalloc-minimal
  and cross-thread contention remains behind production allocators in absolute terms. Phase
  18 profile A/B results (schema v5) improve `remote_free_exchange` and `thread_churn` but
  profile B is still a non-isolated desktop and several contention workloads are harness/
  scheduler dominated. Phase 19 schema-6 steady results (Profile A 3 reps, Profile B 5 reps
  reversed order, both non-isolated desktop conditions; 16T oversubscribed stress) accepted
  no allocator optimization: P19 vs P18 was an A/A control within spread. Phase 20 schema-6
  results (Profile A/B 5 reps each, identical static harness, 16T 2 reps) accepted
  owner-seqlock TLS caches, verify stop/retry, adaptive miss pacing and <=4096 B slab burst
  sizing: standard summary +16.0-16.7% median, ordinary steady +12.8-23.7% (paired 5/5 per
  cell), `class_cache_cycle` +25-644% across profiles/threads, 1T/8T/16T cross-thread cells
  generally improved, while contentious 2T/4T cells were near-neutral/mixed with high spread
  and 16T thread churn was -1.7%. Velocity still trails tcmalloc/jemalloc in raw steady
  rates on most workloads, but retains its full idle-slab RSS-return/reclamation advantage
  (0 slabs/bytes/cached/retained after flush; 2,988 kB RSS after flush in Profile A) at the
  cost of ~0.27-0.32 MB extra peak RSS/slab bytes for 1024-4096 B classes in the
  2048-block workload. mimalloc is unavailable on the host, `/proc/pressure/*` is absent,
  and `perf record` sampling is blocked by `perf_event_paranoid=2` (`perf stat` works).
  The 16-thread point is oversubscribed on this 4C/8T host, has only 2 reps and noisy
  single-run summary tails. No game/application performance claim is made.
- Allocator TSan coverage is limited to `alloc_unit`, `alloc_bench_smoke`,
  `alloc_bench_glibc_smoke` and `alloc_bench_steady_smoke` under the
  `VELOCITY_ENABLE_TSAN=ON` Clang build (and the CI `allocator-tsan` job); other tests are
  not run under TSan. The opt-in shim CI job runs the 38-test shim build; the shim remains
  experimental, uninstalled and never auto-injected.

## Platform behavior
- PSI (`/proc/pressure/*`) unavailable on the host; reported unavailable.
- Tested iGPU exposes no `gt/*`/`hwmon` sysfs telemetry; GPU metric values unavailable.
- ASan/UBSan builds require `ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0` for
  LD_PRELOAD tests; CI sets this for the sanitizer job. The scoped LSan step excludes the
  three Vulkan/Proton smoke tests due to third-party `libVkLayer_pacer.so`.
- On dash (`/bin/sh` on Ubuntu/Debian), `VAR=... shell_function ...` exports `VAR` into all
  children spawned by the function. `tests/test_real_gl.sh` therefore scopes `LD_PRELOAD`
  through `env` at the smoke executable; `real_gl_preload_env_isolation` guards this.

## CLI behavior
- `velocity report` always emits JSON.
- `velocity frames` consumes JSON traces produced by instrumentation or CSV
  (`category,duration_ns`); it does not capture traces itself.
