# Testing and Validation Categories

Velocity Engine separates test evidence into categories so unavailable hardware is
never presented as validated. Run subsets with CTest label filters.

| Category | Label | Meaning |
|---|---|---|
| Unit / fixture | `unit`, `fixture` | Parser, config, statistics and synthetic fixture tests (no hardware dependency). |
| CLI integration | `cli`, `integration` | Exercises built CLI commands and JSON output on the host. |
| Simulated instrumentation | `mock`, `preload` | Fake GLX provider injected via `LD_PRELOAD` to verify interposition safety; mock `xvfb-run` test verifies preload env does not leak into the display wrapper. |
| Allocator unit/stress | `unit`, `allocator` | Standalone Velocity Memory API tests: size classes, exhaustive class-boundary mapping, alignment, overflow, realloc, stats, slab reclamation/active-block preservation, cache overflow ownership, cross-thread/TLS flush, cache-flush race workers with concurrent verify, TLS destructor burst churn, partial-slab live-hole reuse/reclamation safety, concurrent snapshot/verify, fragmentation edges, long multithreaded stress, Phase 18 A-alloc/B-free/many-alloc-one-free, 4-producer/4-consumer MPMC, remote-free reclamation/thread-exit/flush/verify churn, Phase 19 multi-class concurrent alloc/free/remote-free flow, and Phase 20 verify-stop/seqlock cache races plus 64-block slab burst reclamation. Also isolated memory-evaluation unit tests (ELF path validation, sanitized child env, parent allocator/env preservation, child failure/timeout/output-limit recovery, probe states). |
| Experimental shim | `unit`, `allocator`, `shim` | Opt-in shim build only (`VELOCITY_BUILD_MEMORY_SHIM=ON`): malloc/calloc/realloc/free/aligned/foreign-pointer semantics, early initialization recursion safety, threads/cross-thread frees, verification and process teardown in a dedicated `LD_PRELOAD` child. |
| Real graphics | `real`, `graphics` | Real system GLX/EGL drivers and real Vulkan loader/Intel ANV. Skips (77) if unavailable. |
| Vulkan layer | `real`, `graphics`, `vulkan` | Headless Vulkan device and headless swapchain frame loop under the layer. |
| Compatibility | `real`, `compat` | Proton/Wine environment variable preservation with a real Vulkan process. |
| Packaging | `integration`, `packaging` | User-local install, reinstall, uninstall and data preservation. |
| Performance | `perf`, `allocator` | Overhead/stability benchmarks and standalone (schema 6) allocator benchmark smoke with multithread scaling/efficiency, six contention workloads, nine time-bounded steady-state workloads and four allocator-free harness controls (warm-up/repeated runs, latency/throughput/fragmentation/RSS/reclamation, partial-decommit capability fields, snapshot/verify; isolated children for `memory-eval`; host variance recorded). |

## Commands

```sh
ctest --test-dir build --output-on-failure
ctest --test-dir build -L unit
ctest --test-dir build -L real
ctest --test-dir build -L packaging
ctest --test-dir build -L perf
ctest --test-dir build -L allocator
```

## Phase 20 allocator optimization validation notes
- `tests/test_alloc.c` adds two Phase 20 tests (existing assertions unchanged; final
  `invalid_frees == 1` preserved): `test_phase20_verify_stop_and_cache_paths` races repeated
  `velocity_alloc_verify` stop/retry scans and snapshots against remote-free overflow
  workers with/without periodic flush, then races hot TLS pop/push/overflow/flush paths and
  TLS-destructor `tls_exit_worker` threads against verify, checking content preservation and
  zero residual state after flush; `test_phase20_slab_burst_reclamation` allocates 64 blocks
  each at 1024/2048/4096 B, asserts exactly 3 current slabs (one per class), verifies
  content/verify, frees all, asserts `flush_thread_cache` returns 48 and leaves zero
  live/cached/slabs/mapped with verify OK. Both run inside `alloc_unit`.
- Phase 20 final-tree verification (GCC 16.2.1, Clang 23.1.7, CachyOS x86_64; logs in
  `/tmp/opencode/p20/verify/`):
  - GCC Release `-Werror` (`build`): 37/37; GCC strict Release `-Werror` (`build-strict`):
    37/37; Clang Release `-Werror` (`build-clang`): 37/37.
  - ASan/UBSan (`build-asan`, `ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0:halt_on_error=1`,
    `UBSAN_OPTIONS=print_stacktrace=1`): 37/37; scoped LSan (`detect_leaks=1`, excluding
    `vulkan_layer_smoke|vulkan_swapchain_smoke|proton_env_preservation`): 34/34.
  - Clang TSan (`build-tsan`,
    `TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1`):
    `alloc_unit`, `alloc_bench_smoke`, `alloc_bench_glibc_smoke`, `alloc_bench_steady_smoke`
    4/4. ASan and TSan steady runs reported schema 6, 27 workload entries (9 x 1/2/4T), 12
    control entries (4 x 1/2/4T), `steady_state.verify_ok=true`, zero stderr; repeated strict
    steady smoke passed 100/100 runs (schema 6, 18 workloads, 8 controls at 1/2T).
  - Opt-in shim (`build-shim`, `-DVELOCITY_BUILD_MEMORY_SHIM=ON`): 38/38.
    `tests/test_alloc_steady.sh` and `tests/test_memory_eval.sh`: rc=0. `git diff --check`:
    rc=0.
- Phase 20 final matrix uses GCC 16.2.1 static schema-6 harness binaries compiled with
  identical flags/harness source: `bench_p20_cand` (final Phase 20 `src/alloc/alloc.c`,
  `sha256 f43c9580...`) and `bench_p20_base` (exact Phase 19 `src/alloc/alloc.c`,
  `sha256 31f43072...` for `velocity_p19` and the competitor paths glibc/jemalloc/tcmalloc/
  tcmalloc-minimal). This avoids the ~17% CMake shared-library linkage artifact; functional
  and sanitizer tests use CMake builds. Profile A (real desktop apps active, 5 reps),
  Profile B (reversed allocator order, 5 reps, lower-background reference, **not**
  isolated) and 16T oversubscribed stress (2 reps) are recorded in `BENCHMARK_RESULTS.md`;
  constraints: `perf record` blocked by `perf_event_paranoid=2`, PSI absent, mimalloc
  unavailable.

## Phase 19 steady-state allocator validation notes
- Schema-6 benchmark tests: `tests/test_alloc_steady.sh` (CTest
  `alloc_bench_steady_smoke`) checks schema 5 compatibility/disabled default state, schema 6
  with `--steady-ms` enabling 9 workloads x 2 thread counts and 4 controls x 2 thread counts,
  finite rates, realloc preservation, logical-op accounting and zero residual snapshot state
  after flush. `tests/test_memory_eval.sh` asserts schema 6. `tests/test_alloc.c` adds
  `test_phase19_multiclass_concurrent_flow` (concurrent multi-class alloc/free, cross-thread
  frees and flow checks with verify/snapshot); existing Phase 18 tests are unchanged.
- Phase 19 final-tree verification (GCC 16.2.1, Clang 23.1.7, CachyOS x86_64; logs in
  `/tmp/opencode/p19/verify_final/`):
  - GCC Release `-Werror` (`build`): 37/37; GCC strict Release `-Werror` (`build-strict`):
    37/37; Clang Release `-Werror` (`build-clang`): 37/37.
  - ASan/UBSan (`build-asan`, `ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0:halt_on_error=1`,
    `UBSAN_OPTIONS=print_stacktrace=1`): 37/37; scoped LSan (`detect_leaks=1`, excluding
    `vulkan_layer_smoke|vulkan_swapchain_smoke|proton_env_preservation`): 34/34.
  - Clang TSan (`build-tsan`,
    `TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1`):
    `alloc_unit`, `alloc_bench_smoke`, `alloc_bench_glibc_smoke`, `alloc_bench_steady_smoke`
    4/4. ASan and TSan steady runs reported schema 6, 27 workload entries (9 x 1/2/4T), 12
    control entries (4 x 1/2/4T), `steady_state.verify_ok=true`, zero stderr; repeated strict
    steady smoke passed 100/100 runs (schema 6, 18 workloads, 8 controls at 1/2T).
  - Opt-in shim (`build-shim`, `-DVELOCITY_BUILD_MEMORY_SHIM=ON`): 38/38.
    `tests/test_alloc_steady.sh` and `tests/test_memory_eval.sh`: rc=0. `git diff --check`:
    rc=0.
- Phase 19 final matrix uses identical statically linked harness binaries
  (`bench_p19`/`bench_p18` byte-identical) because the CMake benchmark links
  `libvelocityalloc.so` dynamically (~17% per-call linkage artifact); Functional/sanitizer
  tests use CMake builds. Profile A (real desktop apps active, 3 reps) and Profile B
  (reversed allocator order, 5 reps, lower-background reference, **not** isolated) plus 16T
  oversubscribed stress (2 reps) are recorded in `BENCHMARK_RESULTS.md`; constraints:
  `perf record` blocked by `perf_event_paranoid=2`, PSI absent, mimalloc unavailable.
- No allocator optimization was accepted in Phase 19. A deferred-`munmap` candidate improved
  contended 8T remote-free exchange but regressed sustained 8T thread churn, so
  `src/alloc/alloc.c` remains byte-identical to Phase 18 and `velocity_p19`/`velocity_p18`
  form an A/A control.

## Phase 18 cross-thread allocator validation notes
- `test_alloc.c` additions (existing tests unchanged): `test_phase18_a_alloc_b_free_and_many_alloc_one_free`
  allocates in thread A and frees in thread B across all 40 small size classes plus large
  spans with cache overflow, and exercises 4 producers / 1 main freer; preserves full pattern
  checks and verifies zero live/cached/slab state, reclamation and `verify_ok`.
  `test_phase18_multiproducer_multiconsumer` runs 4 producers and 4 consumers over a bounded
  mutex/condition queue (1,400 allocations) verifying counts, zero residual state and
  `verify_ok`. `test_phase18_remote_reclamation_and_churn` runs 6 rounds of 600 x 512 B
  allocations freed by 4 remote workers with periodic flushes, thread exit with pending
  remote frees, a concurrent snapshot/verify thread, and asserts slab reclamation each round.
- `test_memory_eval.sh` asserts `"schema_version": 5`; schema 5 adds four contention
  workloads while preserving all schema-v4 fields/workloads/seeds. Manual benchmark smoke:
  `./build/velocity-allocator-bench --allocator velocity --operations 4000 --frag-blocks 256
  --runs 1 --threads 1,2,4,8 --json` parsed schema 5, `verify_ok=true`, 24 contention entries
  across six workloads, `partial_decommit_supported=false`.
- Local verification on the Phase 18 final tree (GCC 16.2.1, Clang 23.1.7, CachyOS x86_64):
  - GCC Release `-Werror` (`build`): 36/36 (`ctest --test-dir build --output-on-failure -j4`).
  - GCC strict Release `-Werror` (`build-strict`): 36/36.
  - Clang Release `-Werror` (`build-clang`): 36/36.
  - ASan/UBSan (`build-asan`, `ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0`,
    `UBSAN_OPTIONS=print_stacktrace=1`): 36/36; scoped LSan (`detect_leaks=1`, excluding
    `vulkan_layer_smoke|vulkan_swapchain_smoke|proton_env_preservation`): 33/33.
  - Clang TSan (`build-tsan`, `TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1`):
    direct `test_alloc` passed and `ctest -R '^(alloc_unit|alloc_bench_smoke)$'` 2/2 passed
    (TSan scope now includes the new Phase 18 remote tests).
  - Opt-in shim (`build-shim`, `-DVELOCITY_BUILD_MEMORY_SHIM=ON`): 37/37;
    `tests/test_shim.sh` with absolute paths repeated 5x:
    `shim selftest PASS (blocks_checked=185 errors=0)`.
  - `ctest -R 'memory_eval|alloc_bench'` 7/7; `git diff --check` clean.
- Benchmark profile A/B conditions, medians, competitor matrix, isolated producer/consumer
  probes and limitations are recorded in `BENCHMARK_RESULTS.md`; `perf record` is blocked by
  `kernel.perf_event_paranoid=2` (`perf stat` works), `/proc/pressure/*` is absent and
  mimalloc is unavailable on this host.

## Phase 17 allocator performance/TSan validation notes
- `test_alloc.c` additions: exhaustive 1..32768 B size-class mapping/usable/alignment/
  round-trip accounting; `test_cache_flush_races` runs four workers doing alloc/realloc/free,
  cross-thread handoffs and per-thread `velocity_alloc_flush_thread_cache()` while a verifier
  thread loops snapshot/verify; `test_tls_destructor_flush_burst` churns 8-thread bursts that
  exit with populated caches; `test_partial_slab_reclamation_safety` checks live-hole reuse
  while co-resident blocks stay readable/verified and verifies final full-slab reclamation;
  `test_phase17_long_stress` runs 8 mixed alloc/aligned/realloc workers for 500 rounds with
  a concurrent verifier. Existing cache-cap-16, flush-count, cross-thread ownership and
  reset-peak expectations are preserved.
- `test_memory_eval.sh` asserted schema 4 and `contention` output in Phase 17 (asserts
  schema 5 after Phase 18 above). The helper default
  `--threads` is `1,2,4,8`; `VELOCITY_ENABLE_TSAN=ON` enables `-fsanitize=thread` and is
  rejected when combined with `VELOCITY_ENABLE_SANITIZERS=ON`.
- Local verification on the Phase 17 tree (historical): GCC 16.2.1 Release `-Werror` 36/36; GCC strict
  `-Werror` 36/36; Clang 23.1.7 Release `-Werror` 36/36; ASan/UBSan 36/36; scoped LSan
  33/33 (3 Vulkan/Proton tests excluded for third-party `libVkLayer_pacer.so`); Clang TSan
  (`build-tsan`, `TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1`) direct `test_alloc`
  passed and `ctest -R '^(alloc_unit|alloc_bench_smoke)$'` 2/2; opt-in shim build 37/37 with
  `shim selftest PASS (blocks_checked=185 errors=0)` repeated 5x.
- CI adds `allocator-tsan` (Clang TSan, anchored allocator tests) and `memory-shim` (opt-in
  shim build + full CTest) jobs; verified on Phase 17 commit `2ceb6c6` (run `52552184869`,
  8/8 jobs passed including both new jobs).

## Phase 16 isolated memory evaluation validation notes
- Config/CLI tests: `test_core.cpp` covers default-disabled, wrong-section rejection, boolean
  validation and serialization for `[memory_evaluation] velocity_memory`; `config show`
  exposes `velocity_memory_evaluation`. `test_memory_eval.sh` covers explicit config opt-in,
  disabled default, `--no-velocity-memory` override rejection, unknown allocator and invalid
  `--threads` rejection, config/JSON status fields, and parent `LD_PRELOAD`/`LD_LIBRARY_PATH`/
  `VELOCITY_BENCH_*` non-leakage into children.
- `test_memory_eval.cpp` covers absolute canonical ELF `ET_DYN` validation, sanitized child
  env (no inherited preload/library/bench/secret variables), no parent allocator replacement
  (checked via `dladdr`/`dlsym` before and after probe), child nonzero exit/missing executable/
  timeout process-group kill/bounded-output recovery, and probe states for glibc, velocity
  disabled/enabled and missing helper.
- `tests/test_install.sh` asserts the experimental shim is never installed and the installed
  CLI can run `memory-eval status`.
- Opt-in `velocity_alloc_shim` build: `shim_semantics` runs `tests/shim_selftest.c` under
  `LD_PRELOAD=libvelocityalloc_shim.so` in a dedicated child and checks allocation/free,
  calloc zeroing/overflow, realloc grow/shrink and failure preservation, aligned and
  posix_memalign semantics, foreign-page-boundary free delegation, early initialization
  recursion, multithread and cross-thread free ownership, allocator verification and process
  teardown. It is excluded from normal builds/installs and never preloaded into game processes.
- Local verification on the final tree: GCC Release/`-Werror` 36/36, GCC strict 36/36, Clang
  Release/`-Werror` 36/36, ASan/UBSan 36/36, scoped LSan 33/33 (3 Vulkan/Proton tests excluded
  for third-party `libVkLayer_pacer.so`), and opt-in shim build 37/37. Shim self-test was
  repeated 5x with identical `PASS (blocks_checked=185 errors=0)` output.

## Phase 15 allocator validation notes
- `alloc_unit` (`tests/test_alloc.c`) covers snapshot/verify ABI size/version checks, empty
  slab reclamation while preserving an active block, cache overflow (>16/class) ownership and
  flush accounting, cross-thread allocate/free with TLS flushing, concurrent snapshot/verify
  during allocation stress and short-lived thread churn, fragmentation/alignment/realloc
  edge cases, long multithreaded stress and stats gauge preservation.
- Phase 15 verification was 32/32 tests (scoped LSan 29/29) before the Phase 16 additions;
  Clang TSan on `src/alloc/alloc.c` + `tests/test_alloc.c` passed. Parallel CTest runs are
  protected from install/uninstall manifest races with `RESOURCE_LOCK install_manifest`.
- Benchmark smoke tests assert JSON output parses; full repeated-run comparisons are run
  manually in separate processes per allocator (`BENCHMARK_RESULTS.md`).

## Hardware pending validation (not tested on the project host)
- AMD GPU telemetry (amdgpu sysfs/hwmon) — fixture-tested only.
- NVIDIA GPU telemetry (NVML) — fallback/compile-tested only.
- NVIDIA/AMD Vulkan drivers — layer validated on Intel ANV only.
- Real Proton+DXVK/VKD3D-Proton game titles — environment preservation and Vulkan
  layer behavior validated; Direct3D call observation before translation is not claimed.
- Non-x86_64 architectures — not built/validated here.

## CI
`.github/workflows/ci.yml` builds and tests on x86_64 Linux (GCC and Clang),
with `-Werror`, plus an ASan/UBSan job and a scoped LSan core/CLI step, an allocator
Clang TSan job (`alloc_unit` + `alloc_bench_smoke`), and an opt-in shim build/test job.
Hardware-dependent tests exit with CTest skip code 77 when a device or display is unavailable.

CI run `52389917309` failed in the LSan step of `real_gl_preload`: under Ubuntu's dash,
`LD_PRELOAD=... run_with_display ...` exported the preload into `xvfb-run` and its cleanup
tools, causing `xvfb-run` exit 5 (masking the EGL skip code 77). `tests/test_real_gl.sh`
now runs `env LD_PRELOAD=... VELOCITY_GL_* smoke` so only the smoke executable is preloaded;
`real_gl_preload_env_isolation` uses a mock `xvfb-run` that fails if those variables leak
into the wrapper, and a mock smoke that requires them on the executable.

## Leak checking (Phase 12 evaluation)
- `ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=1` was run on the ASan/UBSan build.
- Core and CLI tests pass with LeakSanitizer active.
- Vulkan layer smoke tests report one 184-byte leak allocated by the system implicit layer
  `libVkLayer_pacer.so`, not by Velocity Engine. CI runs LSan on all tests except those three
  Vulkan/Proton smoke tests and documents this exclusion (29/29 selected tests on the current tree).
- The standard ASan/UBSan job uses `detect_leaks=0` for LD_PRELOAD safety; it is not presented
  as full leak validation. Allocator unit/stress tests run in both the ASan/UBSan and scoped
  LSan steps.
