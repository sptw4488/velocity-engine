# Changelog

All notable changes to Velocity Engine. Release-candidate build: 0.2.0-rc2.

## [Unreleased] - CI reliability, Velocity Memory prototype, Phase 15 hardening, Phase 16 isolated evaluation, Phase 17 performance + Phase 18 cross-thread performance + Phase 19 steady-state validation
### Added
- Standalone Velocity Memory allocator prototype (`libvelocityalloc.so`,
  `include/velocity/alloc.h`, ABI v2): size classes (16–32768 B), locked per-thread free
  caches with explicit flush API and destructor flush, mmap-backed slabs and large spans,
  over-aligned allocations, calloc/realloc with overflow checks, double-free detection,
  atomic counters/gauges. Not linked into `libvelocity.so` and not interposing `malloc`/`free`.
- Phase 15 allocator hardening: per-slab `outstanding` accounting + O(1) `munmap`
  reclamation of completely idle slabs (active or TLS-cached blocks prevent reclaim);
  thread-safe versioned snapshot (`velocity_alloc_snapshot_get`, snapshot ABI v1) exposing
  live/cached/retained bytes, slab/mapped/reclaimed accounting and fragmentation; thread-safe
  metadata verification (`velocity_alloc_verify`, verify ABI v1, status enum + report);
  thread-cache flush (`velocity_alloc_flush_thread_cache`); legacy stats layout preserved.
- `velocity-allocator-bench` schema v2: warm-up and repeated runs, deterministic shared
  workload, per-call malloc/free/realloc P50/P95/P99, single-timer-pair throughput, timer
  overhead, usable-overhead fragmentation, RSS/VmHWM, slab reclamation/retention metrics,
  optional jemalloc/tcmalloc/tcmalloc-minimal/mimalloc selection (jemalloc explicit preload
  path), JSON/human output.
- Extended `tests/test_alloc.c` with snapshot/verify validation, slab reclamation and
  active-block preservation, cache overflow ownership/flush, cross-thread alloc/free + TLS
  flush, concurrent snapshot/verify stress, short-lived thread churn verification,
  fragmentation/alignment/realloc edges, long multithreaded stress and gauge preservation.
- `tests/test_real_gl_env.sh` mock `xvfb-run` environment-isolation regression test and
  CMake shared target/install rules for `velocity_alloc`, benchmark target, and four new
  CTest entries (`alloc_unit`, `alloc_bench_smoke`, `alloc_bench_glibc_smoke`,
  `real_gl_preload_env_isolation`).
- Phase 16 isolated memory evaluation: `[memory_evaluation] velocity_memory` config opt-in
  (default false) and CLI `--velocity-memory`/`--no-velocity-memory` override;
  `velocity memory-eval status|run` with sanitized child environment, validated ELF
  preload paths, no-shell fork/exec children, process-group timeout kill, bounded capture,
  reaping and per-allocator failure reporting; parent process allocator/env unchanged.
- `velocity-allocator-bench` schema v3 with `--probe`, comma-separated `--threads LIST`
  multithread scaling and additive `scaling` output fields, preserving schema v2 fields.
- Experiments: separate opt-in `VELOCITY_BUILD_MEMORY_SHIM=ON` target
  `libvelocityalloc_shim.so` (default OFF, never installed/auto-loaded) with ownership-table
  shim and `shim_semantics` self-test; aligned `usable_size_of_header` fix for actual aligned
  capacity. Tests: `test_memory_eval.cpp`, `test_memory_eval.sh`, config tests, install
  assertion that shim is not installed, and isolated benchmark matrix results in
  `BENCHMARK_RESULTS.md`.

- Phase 17 Velocity Memory performance: per-thread counters/byte gauges folded on
  snapshot/stats/reset/thread exit (removes shared per-op `g_stats` atomics); fast
  registered `ensure_ready()` path; atomic `magic`/`requested` block headers with immutable
  small-block fields; 64-byte-padded per-class mutexes and cache-aligned TLS state; O(1)
  `class_for_size` mapping. Cache spin lock retained for verify freeze correctness; batch
  refill/flush and lock-free cache experiments reverted when tests encoded original cache
  semantics or showed no clear win.
- `velocity-allocator-bench` schema v4 (additive over v3): default `--threads 1,2,4,8`
  (including CLI `memory-eval` default), `scaling_efficiency` field, new deterministic
  `contention` phase (`hot_small_class`, `cross_thread_free` SPSC ring), and reclamation
  `partial_decommit_supported=false` / `partial_decommit_bytes=0` fields documenting that
  safe partial-slab page `madvise` decommit is not implemented (embedded slab metadata,
  inline free-list links and TLS-cached headers make page decommit unsafe; idle slabs stay
  O(1) `munmap` reclaimed).
- Extended `tests/test_alloc.c` with exhaustive size-class boundary mapping, cache-flush
  race workers with concurrent snapshot/verify, TLS-destructor churn burst, partial-slab
  live-hole reuse/reclamation safety, and 8-thread mixed long stress.
- CMake `VELOCITY_ENABLE_TSAN=ON` option (mutually exclusive with sanitizers) and CI jobs:
  `allocator-tsan` (Clang TSan `alloc_unit` + `alloc_bench_smoke`) and `memory-shim`
  (opt-in shim build + 37 tests).
- Phase 18 Velocity Memory cross-thread performance:
  - Small-block headers store the allocating thread-cache token as a batching hint
    (`span_or_align`, published before ACTIVE release and read after ACTIVE acquire;
    compared only for pointer inequality, never dereferenced).
  - Remote free overflow on a full cache flushes all cached blocks (<=16) to global slab
    free lists under one class-lock acquisition and retains the new block as cache entry 0;
    same-thread overflow keeps the one-block global push, preserving cache cap-16/ownership
    semantics, slab `outstanding` accounting, snapshot/verify and ABI v2.
  - Per-class locks replaced with 64-byte-padded atomic spinlocks (`vel_class_lock`, 64-byte
    static assert; acquire exchange, relaxed spin + pause, `sched_yield` fallback, release).
  - `velocity-allocator-bench` schema v5 (additive over v4): adds `hot_small_classes`,
    `batched_handoff`, `remote_free_exchange`, `thread_churn` contention workloads while
    preserving all schema-v4 fields/workloads/seeds; `tests/test_memory_eval.sh` asserts 5.
  - Extended `tests/test_alloc.c` with A-alloc/B-free across all small classes + large spans
    and 4-producer/1-freer, 4-producer/4-consumer bounded-queue MPMC, and remote-free
    reclamation/thread-exit-with-pending-frees/periodic-flush/concurrent verify churn tests.
  - Rejected: class-only spinlock without remote batching (no consistent standard-benchmark
    gain, ring collapse unchanged); batch TLS refill, same-thread batch flush and
    owner-aware remote-free-into-allocator-cache (change documented semantics/lifetimes);
    partial-slab `madvise` remains unimplemented for safety reasons.
- Phase 19 Velocity Memory steady-state validation:
  - `velocity-allocator-bench` schema 6 (additive over schema 5): preserves all schema-5
    fields/workloads/seeds and always emits additive `steady_state` and `harness_control`
    objects (disabled/empty by default). New CLI options `--steady-ms`,
    `--steady-warmup-ms`, `--steady-threads`, `--steady-workloads` and `--control-ms`;
    actual workload/control counts are emitted.
  - Nine deterministic sustained workloads with warm-up + time-bounded measurement:
    `same_thread_mixed`, `multi_class_mix`, `sustained_pressure`,
    `class_cache_cycle`, `mpmc_handoff_balanced`, `remote_free_exchange_sustained`,
    `pc_imbalance_producers`, `pc_imbalance_consumers`, `thread_churn_sustained`.
    Preallocated 64-byte-aligned worker args, 64-op same-thread bursts, padded 256-slot
    Vyukov-style MPMC batch queue (16-block batches, 320-byte slots), 512-op barrier
    exchange rounds, content marks, realloc preservation checks, logical-op accounting,
    scaling vs 1T/efficiency, schema-6 snapshot/verify (Velocity requires zero live/
    cached/current slabs after flush). Two-slot continue flag fixes intermittent exchange
    hang.
  - Four allocator-free harness controls (`same_thread_metadata_only`, `mpmc_queue_only`,
    `exchange_barrier_only`, `thread_churn_create_join`) with `auto_subtracted: false`;
    documented as partial coordination bounds, never automatically subtracted.
  - Tests: `test_phase19_multiclass_concurrent_flow` in `tests/test_alloc.c`;
    `tests/test_alloc_steady.sh` schema-6 enabled/disabled, 9 workloads x 2 thread counts,
    4 controls x 2 counts, finite rates and zero residual snapshot state; added CTest
    `alloc_bench_steady_smoke`; `tests/test_memory_eval.sh` asserts schema 6; CI TSan regex
    extended to `^(alloc_unit|alloc_bench_smoke|alloc_bench_glibc_smoke|alloc_bench_steady_smoke)$`.
  - Allocation-side/contention attribution from disposable diagnostic counters: TLS-hit
    same-thread/multi-class/pressure workloads are cache-lock/bookkeeping dominated;
    `class_cache_cycle` has heavy same-thread cache overflow and contended class locks;
    MPMC/exchange/P-C imbalance consumers have `pop_hit=0` allocation misses with heavy
    remote-overflow flushing and class contention; thread churn adds create/join and
    slab-transition/flush cost.
  - No allocator optimization accepted: a deferred-`munmap` candidate improved Profile A
    8T remote-free exchange (9.85 -> 17.15 M calls/s) but regressed 8T thread churn ~20%
    (A) / ~26% (B) and did not improve standard summary; a remote-only deferral variant did
    not remove the regression. `src/alloc/alloc.c` was restored byte-for-byte to Phase 18;
    final static harness binaries are byte-identical (`velocity_p19`/`velocity_p18` A/A).
    Earlier rejected designs remain; partial-slab `madvise` still unimplemented.
  - Phase 19 profile A (3 reps)/B (5 reps, reversed order, NOT isolated/non-quiescent)/16T
    oversubscribed stress matrix completed against glibc/jemalloc/tcmalloc/tcmalloc-minimal
    (mimalloc unavailable); all JSONs schema 6, `verify_ok=true`, zero stderr. Velocity
    standard RSS 2,992/13,412/2,992 kB, 165 slabs -> 0 (ratio 1.000), cached 256 -> 0;
    P19/P18 differences are within spread; competitors still lead most raw rates. Full
    tables/controls/limitations in `BENCHMARK_RESULTS.md`.
  - Verification: GCC Release `-Werror` 37/37, GCC strict 37/37, Clang 37/37, ASan/UBSan
    37/37, scoped LSan 34/34, allocator TSan 4/4, opt-in shim 38/38; ASan/TSan steady runs
    27 entries + 12 controls, verify true/zero stderr; repeated strict steady smoke 0/100
    failures; `tests/test_alloc_steady.sh` and `tests/test_memory_eval.sh` rc=0;
    `git diff --check` clean.

### Changed
- Velocity Memory freed small blocks are cached per thread (cap 16/class) with a spin lock
  visible to snapshot/verify/flush, then move to per-slab global lists under per-class locks;
  slab state uses per-class-locked `outstanding` accounting rather than per-operation packed
  atomics, and snapshot derives live-allocation/usable gauges during its locked walk.
- `velocity-allocator-bench` defaults to 3 runs + warm-up; existing CLI flags and schema v1
  convenience fields are preserved alongside `schema_version=2`.

### Fixed
- `tests/test_real_gl.sh`: `LD_PRELOAD`/`VELOCITY_GL_*` now apply only to the smoke
  executables via `env`, preventing dash from exporting the preload into `xvfb-run` and
  its cleanup tools (root cause of CI run `52389917309` LSan `real_gl_preload` exit 5).
- Verification guards corrupted zero stride before dividing slab geometry, and parallel
  install/uninstall CTest entries use a shared `RESOURCE_LOCK` to avoid manifest races.
- Idle slabs are now unmapped/reclaimed (Phase 14 retained every slab until process exit).
- Corrected stale docs: repository is public (without a LICENSE file), real GLX/EGL tests
  exist, and historical rc1 checklist status is marked as historical.

### Verification
- Phase 19 final tree: GCC Release `-Werror` 37/37, GCC strict 37/37, Clang 23.1.7 37/37,
  ASan/UBSan 37/37 (`detect_leaks=0`, `halt_on_error=1`), scoped LSan 34/34 (3
  Vulkan/Proton tests excluded due to third-party `libVkLayer_pacer.so`), Clang TSan 4/4
  (`alloc_unit`, `alloc_bench_smoke`, `alloc_bench_glibc_smoke`,
  `alloc_bench_steady_smoke`), opt-in shim 38/38; ASan/TSan steady runs schema 6 with 27
  workload entries + 12 controls, `verify_ok=true`, zero stderr; repeated strict steady
  smoke 0/100 failures; `tests/test_alloc_steady.sh` and `tests/test_memory_eval.sh` rc=0;
  `git diff --check` clean. Benchmark profile A/B + 16T medians are recorded in
  `BENCHMARK_RESULTS.md`; P19 vs P18 is an A/A control within spread and no allocator
  optimization was accepted.
- Phase 18 final tree: GCC Release `-Werror` 36/36, GCC strict 36/36, Clang 36/36,
  ASan/UBSan 36/36, scoped LSan 33/33 (3 Vulkan/Proton tests excluded due to third-party
  `libVkLayer_pacer.so`), Clang TSan direct `test_alloc` passed + `alloc_unit`/
  `alloc_bench_smoke` 2/2, opt-in shim build 37/37 with `shim selftest PASS
  (blocks_checked=185 errors=0)` repeated 5x, `memory_eval|alloc_bench` 7/7, schema-v5
  benchmark smoke parsed 24 contention entries with `verify_ok=true`, `git diff --check`
  clean. Profile A (3 reps) and B (5 reps) medians: `remote_free_exchange` +12–30% and
  `thread_churn` +37–44% vs Phase 17 with identical schema-v5 harness/flags; standard 1T
  ~1.4% token cost; isolated producer/consumer ~3.6x faster under `perf stat`.
- Phase 17 final tree: GCC Release `-Werror` 36/36, GCC strict 36/36, Clang 36/36,
  ASan/UBSan 36/36, scoped LSan 33/33 (3 Vulkan/Proton tests excluded due to third-party
  `libVkLayer_pacer.so`), Clang TSan `alloc_unit` + `alloc_bench_smoke` 2/2 (direct
  `test_alloc` passed), opt-in shim build 37/37 with `shim selftest PASS
  (blocks_checked=185 errors=0)` repeated 5x. Benchmark before/after (schema v3 -> v4):
  velocity single-thread 14.57M -> 27.08M logical ops/s inv 1 (26.00M inv 2), 8T scaling
  0.78x -> 3.02x inv 1 (2.83x inv 2), reclamation ratio 1.0 and RSS after free 2,964 kB.
- Phase 16 final tree: Release, strict `-Werror`, GCC, Clang, ASan/UBSan 36/36; scoped LSan
  33/33 (3 Vulkan/Proton tests excluded due to third-party `libVkLayer_pacer.so`); opt-in
  shim build 37/37 with repeated `shim selftest PASS (blocks_checked=185 errors=0)`.
- Phase 15 verification was 32/32 (scoped LSan 29/29) and Clang TSan on allocator
  sources/tests passed. Phase 16 isolated matrix (schema v3, 2 invocations x 3 runs)
  validated glibc/velocity/jemalloc/tcmalloc/tcmalloc-minimal with `verify_ok=true`;
  recorded in `BENCHMARK_RESULTS.md`.

## [0.2.0-rc2] - CI portability fixes
### Fixed
- GCC 12 `-Werror` failures in JSON string construction and volatile compound assignments.
- Clang `-Wunused-private-field` failure after removing unused `prev_ticks_`.
- Install tests now detect `lib/` vs `lib64/` layouts (Fedora compatibility).
- GitHub CI installs `xauth` for Xvfb GL tests.
- Stability test no longer treats bare-timer/sanitizer drift noise as failure.
- CI at the `v0.2.0-rc2` tag: GCC, Clang, ASan/UBSan, LSan core/CLI, Ubuntu, Debian, Fedora jobs passed on main. (A later docs commit run `52389917309` exposed the dash `real_gl_preload` preload leak fixed under Unreleased.)

## [0.2.0-rc1] - Phase 11–13
### Added
- Optional per-thread `perf_event_open` software counters (`velocity cpu --perf-threads`)
  with explicit per-thread unavailable reasons.
- Real GLX and EGL smoke tests using system Mesa drivers with `LD_PRELOAD` instrumentation.
- Real headless Vulkan swapchain smoke test (`VK_EXT_headless_surface` + `VK_KHR_swapchain`).
- Proton/Wine environment preservation test with real Vulkan process.
- Per-game launcher `velocity-launch` (opt-in Vulkan layer / OpenGL preload).
- Benchmark modes comparison (`--modes`) covering off/diagnostics/optimized overhead,
  RSS, P95/P99 and sampling drift; reproducible `scripts/benchmark.py` harness.
- CI workflow: GCC/Clang `-Werror`, ASan/UBSan, core/CLI LSan step, distro build matrix.
- Release-candidate hardening: input size limits, parser validation, thread-safety fixes.

### Changed
- Vulkan layer manifest uses a relocatable library path relative to the manifest.
- CPU topology physical-core counting now keys on (physical id, core id).
- Monitor signal handler uses `sig_atomic_t`.
- Preload GLX/EGL counters and activation state are atomic; recursion guard covers the real call.

### Fixed
- `velocity-launch` honors `VELOCITY_ROOT` and out-of-tree build layouts; tests pass in
  clean extracted source packages.
- Vulkan layer now removes queue map entries when a device is destroyed (stale pointer fix).
- Anonymous `[anon:*]` mappings are categorized as anonymous in memory diagnostics.
- NUMA online ranges with comma-separated ranges are parsed fully.
- Frame traces reject non-finite values and oversized files; configs reject >1 MiB files.
- Test install/uninstall scripts use the active build directory instead of a hardcoded `build/`.

## [0.1.0] - Phase 0–10
- Initial modular diagnostics framework, CLI, CPU/memory/GPU diagnostics, Vulkan layer,
  OpenGL preload, profiles, monitoring, reports, benchmarking.
