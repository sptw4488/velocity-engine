# Progress Log

## Session 2 — Phase 11: Real-World Validation & Compatibility (complete)

### Audit
- Verified existing docs/code and 21 tests before changes.
- Host: CachyOS x86_64, Intel i5-1145G7, Intel iGPU i915, Vulkan loader 1.4.370 + ANV,
  real GLX/EGL (Mesa Iris Xe), Xvfb, glxgears, Steam + Proton Experimental installed.
- No AMD/NVIDIA hardware; no real Proton game workload executed.

### Implemented
1. **Thread-level CPU perf**
   - Optional per-thread `perf_event_open` counters (`ProcessCpuSampler(pid, per_thread_perf)`),
     enabled via `velocity cpu --perf-threads`; permission/kernel failures reported as
     `unavailable` reasons; process-wide counters unchanged.
   - Tests: self multi-thread sampler, CLI smoke with `--perf-threads`.
2. **Real OpenGL validation**
   - `tests/glx_smoke.c` (real X11/GLX/Mesa) and `tests/egl_smoke.c` (real EGL pbuffer),
     30 real swap calls each under `LD_PRELOAD=libvelocity.so`.
   - Verified real symbol resolution (`dlsym(RTLD_NEXT)`), activation gate, recursion safety,
     interval telemetry and output JSON.
3. **Vulkan + Proton**
   - `tests/vk_swapchain_smoke.cpp`: real headless Vulkan swapchain (`VK_EXT_headless_surface`
     + `VK_KHR_swapchain`) exercising acquire/submit/present under the layer; validates layer
     counters and present interval export.
   - `tests/test_proton_env.sh`: preserves Proton/Wine env vars through `velocity-launch`
     and runs real Vulkan smoke with Proton-like environment.
   - Proton Experimental detected; DXVK/VKD3D are bundled but no real D3D game workload was
     run. Direct3D call observation is not claimed.
4. **CI and compatibility**
   - `.github/workflows/ci.yml`: x86_64 Ubuntu 24.04 matrix GCC/Clang with `-Werror`, plus
     ASan/UBSan job.
   - Test labels (`unit`, `fixture`, `mock`, `real`, `graphics`, `vulkan`, `compat`,
     `packaging`, `perf`) and `docs/TESTING.md` categorize evidence.
   - Local ASan/UBSan build passes 28/28 with `ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0`.
5. **Packaging**
   - `tests/test_install_lifecycle.sh`: clean install, reinstall/upgrade, uninstall; verifies
     config/report preservation and manifest-only removal.
   - Manually validated `scripts/install.sh` from scratch into a temp prefix.
6. **Performance and stability**
   - `velocity benchmark --modes` compares off (bare timer) vs diagnostics vs opt-in optimized
     (mean/stddev/P50/P95/P99, RSS delta, first/last 10% drift).
   - `scripts/benchmark.py --modes` aggregating repeated measurements.
   - `tests/test_stability.sh`: 300-iteration mode benchmark + 40-sample monitor JSON validation.
   - Recorded real Vulkan present-interval distribution and 3000-iteration stability run.

### Verified (fresh)
- Release build: success; 28/28 tests pass.
- Strict `-Werror` build: success; 28/28 tests pass.
- ASan/UBSan build: 28/28 tests pass (with sanitizer LD_PRELOAD env).
- Real GLX/EGL/Vulkan/Proton-env tests pass on host hardware.
- Benchmark and install/uninstall lifecycle results recorded in `BENCHMARK_RESULTS.md`.

## Session 3 — Phase 12: Release Candidate (complete)

### Audit findings and fixes
- Preload GL/EGL: made activation state and all counters atomic; recursion guard now covers
  the real driver call; added multithreaded preload test (4 threads x 200 swaps = 800).
- Vulkan layer: queue map entries are removed on device destruction (prevents stale pointer
  reuse after handle address reuse); documented multi-queue present-interval limitation.
- CPU topology: physical cores keyed by (physical id, core id) instead of global core id.
- Memory: bracket-prefixed mappings (`[anon:*]`) classified anonymous; NUMA online parsing
  supports comma-separated ranges.
- Monitor: signal flag is `volatile sig_atomic_t` (no non-signal-safe atomic in handler).
- Config/trace inputs: regular-file checks and size limits (1 MiB config, 64 MiB trace);
  NaN/infinite frame values rejected.
- Packaging: Vulkan layer manifest uses relocatable relative library path; verified installed
  layer loads via temp-prefix `VK_LAYER_PATH`. Installed binaries/libraries checked for
  absence of RPATH/RUNPATH. Test scripts use active build directory, not hardcoded `build/`.
- LSan evaluation: core/CLI tests pass with `detect_leaks=1`; Vulkan smoke tests fail only
  due to a 184-byte leak in third-party `libVkLayer_pacer.so`. CI has a scoped LSan step and
  does not present `detect_leaks=0` runs as full leak validation.
- Release metadata: version 0.2.0-rc1, CHANGELOG.md, RELEASE_NOTES.md.
- CI expanded: GCC/Clang `-Werror`, ASan/UBSan, scoped LSan, Debian/Ubuntu/Fedora container
  build matrix.

### Verification
- Release build: 28/28 tests pass.
- Strict `-Werror`: 28/28 tests pass.
- ASan/UBSan: 28/28 tests pass (preload-safe env); LSan core/CLI: 25/25 selected tests pass.
- Installed layer manifest smoke test passed (temp-prefix install; real Vulkan).
- Real GLX, EGL, Vulkan headless swapchain, Proton env tests pass on host hardware.

### Decision
RELEASE CANDIDATE READY for x86_64 Linux on validated Intel/Mesa/ANV environment.
Pending validations (not blockers for RC scope, explicitly unclaimed): AMD/NVIDIA hardware,
real Proton+DXVK/VKD3D-Proton game title, non-x86_64 architectures.

## Session 4 — Phase 13: Release & Distribution (complete)
- Audited workspace: no secrets/personal paths; added `.gitignore`; initialized local Git repo
  without commit/push.
- Created reproducible `scripts/make_release.sh`.
- Built release packages:
  - `dist/velocity-engine-0.2.0-rc1-source.tar.gz`
  - `dist/velocity-engine-0.2.0-rc1-linux-x86_64.tar.gz`
  - `dist/SHA256SUMS` (sizes and checksums recorded in `RELEASE_CHECKLIST.md`).
- Clean-extract source archive verification: Release, strict `-Werror`, ASan/UBSan all 28/28 pass.
- Binary package verification: extraction, CLI commands, Vulkan layer via relative manifest,
  launcher with real Vulkan smoke, 31-file package manifest, uninstall simulation passed.
- Fixed `velocity-launch` installed/out-of-tree artifact discovery (`VELOCITY_ROOT` documented).
- Finalized README, CHANGELOG, RELEASE_NOTES, RELEASE_CHECKLIST; staged source for commit
  (no commit or push performed).

### Phase 13 decision
DISTRIBUTION READY for validated x86_64 Linux environment.

## Session 5 — Pre-Git final audit
- Verified staged files, whitespace (`git diff --cached --check`), no build/temp artifacts,
  no personal paths or secrets, and `dist/` not staged.
- Fixed documentation inconsistencies (README hardware/dependency sections, phase status,
  stale package checksum references removed from PROGRESS).
- Rebuilt release packages after documentation finalization so the source archive matches
  the staged source tree (RELEASE_CHECKLIST excluded from source archive by design) and
  refreshed its recorded checksums.

## Session 6 — GitHub publish & release setup
- Authenticated GitHub CLI via official device flow as `sptw4488`.
- Audited local repo: clean tree, commit `c6c0e7d`, annotated tag `v0.2.0-rc1`, no secrets/personal paths.
- Created repository `https://github.com/sptw4488/velocity-engine` (default branch `main`,
  wiki disabled, issues enabled, description and topics configured; visibility was private at
  creation and changed to PUBLIC in Session 8).
- Pushed initial commit and tag without force; verified local/remote main and tag SHAs match.
- Published pre-release `v0.2.0-rc1` with source archive, binary archive and SHA256SUMS;
  downloaded assets and verified checksums.
- Initial CI on release commit failed on Clang unused field, GCC 12 warnings and Debian/Fedora
  portability tests. Fixed in follow-up commits:
  - `f39eb81` CI: fix GCC 12/Clang warnings and portable libdir tests
  - `0b31721` CI: avoid deprecated volatile compound assignments
  - `c2c3464` CI: add xauth dependency and relax noisy drift check
- Final CI run on `main` (52367031476): all 6 jobs passed (gcc, clang, sanitizers, ubuntu,
  debian, fedora). Release tag remains unchanged at `c6c0e7d`.

## Session 8 — Repository ownership/visibility update
- Canonical repository moved/renamed to `https://github.com/sptw4488/velocity-engine`.
- Updated old account references in documentation and local `origin` URL.
- Repository visibility changed to PUBLIC after full workspace and Git-history secret scan
  (no secrets found). No source code or performance behavior changed; existing tags,
  releases, branches, and commit history preserved.

## Session 9 — CI failure diagnosis and real_gl_preload isolation fix
- Verified remote state (`gh api`): PUBLIC repo `sptw4488/velocity-engine`, `main` at `9b189ba`,
  rc1/rc2 pre-releases and tags preserved; workspace and full Git-history secret scan clean.
- Root-caused failed CI run `52389917309` (sanitizers job, LSan step): `real_gl_preload` got
  `EGL real test failed (5)` with `xvfb-run: error: problem while cleaning up temporary directory`.
  `tests/test_real_gl.sh` used `LD_PRELOAD=... run_with_display ...`; under Ubuntu's dash,
  assigning env vars before a shell function exports them into all children inside the function,
  leaking `LD_PRELOAD=libvelocity.so` into `xvfb-run`/Xvfb/xauth/rm cleanup. Local bash did not
  export them, which explained why local runs passed.
- Fixed `tests/test_real_gl.sh` to scope `LD_PRELOAD`/`VELOCITY_GL_*` via `env` to the smoke
  executable only, inside both direct-display and `xvfb-run -a` paths; GLX/EGL skip 77 behavior
  preserved.
- Added `tests/test_real_gl_env.sh` regression test with mock `xvfb-run` that fails if any
  preload/instrumentation env leaks into the wrapper, and verifies the smoke executable receives it.
- Verification (Release, strict `-Werror`, GCC/Clang, ASan/UBSan, scoped LSan) recorded in
  HANDOFF/BENCHMARK_RESULTS; remote CI run on the new commit is authoritative.

## Session 10 — Phase 14: Velocity Memory standalone allocator prototype
- Added `include/velocity/alloc.h` and `src/alloc/alloc.c` (`libvelocityalloc.so`, C11 C ABI):
  16-byte-aligned small size classes (16..32768), per-thread free caches with pthread key
  destructor flush, mutex-protected per-class global overflow lists, mmap-backed 64 KiB+ slabs,
  direct mmap for large allocations, over-aligned allocations, zeroing/overflow checks,
  realloc growth/shrink with alignment preservation, double-free/invalid-free detection, and
  thread-safe atomic stats. Not linked into `libvelocity.so`; no malloc interposition.
- Added `tests/test_alloc.c`: basic sizes, calloc zeroing/overflow, aligned allocations and
  invalid alignment, realloc grow/shrink/overflow/large/aligned preservation, double-free
  detection, stats live-byte accounting, large mapping release, 8-thread stress, cross-thread
  free, and short-lived thread TLS destructor flush loops.
- Added `src/alloc/allocator_bench.c` (`velocity-allocator-bench`): per-call malloc/free/realloc
  latency P50/P95/P99, timer overhead baseline, usable-overhead fragmentation phase, VmHWM/RSS
  reporting, velocity vs glibc selected per process, JSON/human output.
- CMake integration: shared `velocity_alloc` target (`libvelocityalloc.so`), benchmark target,
  install rules, `alloc_unit`/`alloc_bench_smoke`/`alloc_bench_glibc_smoke` tests; docs updated.
- Verified: 32/32 tests pass in Release, strict `-Werror`, GCC and Clang; ASan/UBSan 32/32;
  scoped LSan 29/29; benchmark evidence recorded in `BENCHMARK_RESULTS.md`.

## Session 11 — Phase 15: Velocity Memory hardening
- Hardened `libvelocityalloc.so` (`include/velocity/alloc.h` ABI v2, `src/alloc/alloc.c`):
  - Embedded slab descriptors with per-class slab lists and per-slab global free lists;
    each slab tracks `outstanding` blocks (live + TLS-cached) under the per-class mutex.
    TLS cache hits/fills transition live<->cached without changing `outstanding`.
  - O(1) slab reclamation: when a slab has no live/cached references and its global free
    list contains every block, it is removed from class lists and `munmap`ed. Active or
    TLS-cached blocks prevent reclamation. No partial-slab `madvise` decommit.
  - Per-thread cache spin locks + registry; cache flush on overflow, explicit
    `velocity_alloc_flush_thread_cache()`, and pthread TLS destructor (flush before
    deregistration so snapshot/verify accounting stays consistent). Lock order is class
    locks ascending -> registry -> cache locks; normal paths never hold both class and
    cache locks except flush, so paths are deadlock-free.
  - Atomic counters/gauges for mapped bytes, slab current/mapped/reclaimed totals, large
    mappings, reclaimed bytes, operation counts/failures; legacy `velocity_alloc_get_stats`
    layout preserved and `velocity_alloc_reset_stats` preserves current gauges.
  - Versioned snapshot (`VELOCITY_ALLOC_SNAPSHOT_ABI_VERSION 1`) exposing live/cached/retained
    bytes, fragmentation indicators, slab/large/mapped/reclaimed accounting; snapshot walks
    under locks and performs no allocator calls. Versioned verification
    (`VELOCITY_ALLOC_VERIFY_ABI_VERSION 1`, `velocity_alloc_verify`) checks slab geometry,
    class/stride, free-list cycles/bounds/ownership, cache ownership/caps, active/free/cached
    accounting, and stat consistency, returning status enum + first error message. Guarded
    corrupted stride before division.
  - Hot-path tuning based on benchmark evidence: replaced per-operation packed slab atomics
    with per-class-locked `outstanding` accounting and derived live-allocation/usable gauges
    during the locked snapshot scan, removing redundant global atomics from malloc/free.
- Reworked `velocity-allocator-bench` to schema v2: deterministic shared workload, default
  warm-up (`max(1000, operations/10)`), repeated runs (default 3), median summary plus
  per-run arrays, single-timer-pair throughput, timer overhead/resolution, per-call
  malloc/free/realloc P50/P95/P99/min/max/mean, fragmentation/usable overhead, per-run RSS
  and process-lifetime VmHWM, velocity slab-reclamation/retention metrics, optional
  tcmalloc/tcmalloc-minimal/mimalloc dlopen and explicit preload path for jemalloc
  (initial-exec TLS prevents dlopen), JSON/human output. Linked `${CMAKE_DL_LIBS}`.
- Extended `tests/test_alloc.c`: snapshot/verify validation and struct/ABI checks, slab
  reclamation + active-block preservation, cache overflow ownership + flush accounting,
  cross-thread allocate/free and TLS flush, concurrent snapshot/verify during allocation
  stress, thread-churn verification, fragmentation/alignment/realloc edges, long
  multithreaded stress, stats gauge preservation. Added CTest `RESOURCE_LOCK install_manifest`
  to fix a parallel install/uninstall temp-manifest race exposed by `ctest -j4`.
- Verification on final tree:
  - GCC 16.2.1 Release `-Werror`: 32/32 tests passed (`ctest --test-dir build -j4`).
  - GCC strict `-Werror` build: 32/32 passed (`build-strict`).
  - Clang 23.1.7 Release `-Werror`: 32/32 passed (`build-clang`).
  - ASan/UBSan (GCC, `detect_leaks=0`): 32/32 passed (`build-asan`).
  - Scoped LSan (`detect_leaks=1`, excluding 3 third-party `libVkLayer_pacer.so` tests): 29/29 passed.
  - Clang TSan on `src/alloc/alloc.c` + `tests/test_alloc.c`: alloc tests passed (no races).
  - Benchmark matrix: 3 processes x 3 runs each for velocity/glibc/tcmalloc/tcmalloc-minimal
    + explicit-preload jemalloc; all JSON parsed (`schema_version=2`), velocity `verify_ok=true`.
  - `git diff --check` clean. Docs updated (README, HANDOFF, PROGRESS, ROADMAP, KNOWN_ISSUES,
    BENCHMARK_RESULTS, CHANGELOG, TECHNICAL_DECISIONS, PROJECT_SPEC, docs/ARCHITECTURE.md,
    docs/TESTING.md).
- Benchmark outcome (300,000 latency ops, 8,192 frag blocks, non-isolated i5-1145G7):
  velocity 100% reclamation of 309 idle slabs (20,250,624 bytes) with 2,884 kB RSS after
  free/flush vs 18,972 kB glibc (per-run RSS; VmHWM includes warm-up phases). Velocity final
  malloc/free/realloc P50 111/80/62 ns, P95 129/85/400 ns, P99 160/101/701 ns; throughput
  16.8M logical ops/s vs glibc 11.3M. tcmalloc-minimal/jemalloc remain faster in raw
  single-thread latency. Detailed before/after tables in `BENCHMARK_RESULTS.md`; these are
  microbenchmark observations, not game/application gains.
- Remaining limitations: slabs only reclaimed when fully idle and TLS caches flushed (no
  partial-slab decommit); no config/CLI evaluation switch or isolated preload shim yet;
  verification validates allocator metadata only; benchmark timings include timer overhead
  and are single-host non-isolated.

## Session 12 — Phase 16: Isolated Memory Evaluation
- Config/CLI opt-in: added `[memory_evaluation] velocity_memory = false` to
  `include/velocity/config.h`, `src/core/config.cpp`, `config/velocity.conf.example` with
  strict section/boolean validation and serialization; `config show --json` exposes
  `velocity_memory_evaluation`. CLI override `--velocity-memory` / `--no-velocity-memory`
  applies to `memory-eval` only. Normal diagnostics and application behavior unchanged.
- New `include/velocity/memory_eval.h` + `src/core/memory_eval.cpp`:
  - helper discovery beside `/proc/self/exe`;
  - absolute canonical ELF64 `ET_DYN` host-machine library validation;
  - standard-directory discovery for jemalloc/tcmalloc/tcmalloc-minimal/mimalloc;
  - sanitized child environment allowlist (`PATH`, `LC_ALL`, `LANG`, sanitizer options);
    inherited `LD_PRELOAD`, `LD_LIBRARY_PATH`, `VELOCITY_BENCH_*` never forwarded;
  - no-shell fork/execve child runner with new process group, 4 MiB bounded output capture,
    timeout process-group `SIGKILL`, mandatory reaping, nonzero-exit/signal/missing-exec
    error reporting;
  - per-candidate `--probe` availability orchestration; velocity disabled unless opted in.
- New CLI `velocity memory-eval status|run`:
  - status reports configuration source/effective enable state, isolation metadata,
    experimental shim status (`auto_injected=false`), helper path, and per-allocator
    availability/mode/status/reason in text and JSON;
  - run accepts `--eval-allocators LIST`, `--operations`, `--frag-blocks`, `--runs`,
    comma-separated `--threads LIST`, `--timeout`; runs one isolated child per selected
    allocator; per-allocator failures/timeouts/unavailability are reported without affecting
    the parent or other children; parent allocator/environment never changed.
- `velocity-allocator-bench` schema v3: added `--probe`, `--threads LIST` scaling phase with
  worker start gate and per-thread deterministic seeds (zero seed guarded), additive
  `scaling` JSON/human fields and logical-ops/calls-per-sec metrics; existing measured
  fields and behavior preserved.
- Experimental isolated shim (`VELOCITY_BUILD_MEMORY_SHIM=ON`, default OFF):
  `src/alloc/alloc_shim.c` interposes malloc family with Velocity Memory backend, TLS
  recursion guard, glibc `__libc_*` fallback, and shim-owned pointer hash table allocated
  via `__libc_malloc` so foreign/page-boundary frees delegate safely. Never installed,
  never auto-loaded, excluded from normal runtime/CLI/launcher. `tests/shim_selftest.c` +
  `tests/test_shim.sh` cover basic/calloc/realloc/aligned/posix_memalign semantics, foreign
  pointers, early initialization, threads/cross-thread frees, verification, teardown.
  Documented as experimental/disabled: mixed hidden/interposed glibc allocation paths are
  unsupported, so it is not a general-purpose replacement.
- Fixed aligned `usable_size_of_header` in `alloc.c` to report actual capacity of aligned
  allocations (including zero-size aligned blocks) after shim tests exposed ownership edge.
- Tests added: `test_memory_eval.cpp` (validation/env/parent-allocator-preserved/no-leak/
  failure/timeout/bounded-output/probe), `test_memory_eval.sh` (config opt-in, CLI override,
  default disabled, unknown allocator, invalid threads, status/config JSON, env leakage),
  config tests in `test_core.cpp`, install assertion shim not installed + installed CLI
  status. CTest now 36 tests in normal builds, 37 with shim enabled.
- Verification on final tree:
  - GCC 16.2.1 Release `-Werror`: 36/36 (`ctest --test-dir build --output-on-failure -j4`).
  - GCC strict `-Werror` (`build-strict`): 36/36.
  - Clang 23.1.7 Release `-Werror` (`build-clang`): 36/36.
  - ASan/UBSan (`build-asan`, `ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0`, one
    display-contention flake in parallel `real_gl_preload` passed on rerun): 36/36.
  - Scoped LSan (`detect_leaks=1`, excluding 3 third-party `libVkLayer_pacer.so` tests):
    33/33.
  - Opt-in shim build (`build-shim`): 37/37; `shim_selftest` repeated 5x:
    `shim selftest PASS (blocks_checked=185 errors=0)`.
  - `git diff --check` clean.
- Benchmark matrix (isolated child per allocator, schema v3, 2 independent CLI invocations x
  3 runs, 300k ops, 8192 frag blocks, threads 1,2,4): glibc/velocity/jemalloc/tcmalloc/
  tcmalloc-minimal all ok and verify_ok; mimalloc unavailable (not installed). Velocity
  reclaimed 309/309 slabs (20,250,624 bytes, ratio 1.0) and RSS after free 2,884 kB vs
  glibc 18,972 kB; production allocators faster in raw latency and 4-thread scaling
  (velocity scaling 1.23x vs ~2.3–3.0x). Full tables in `BENCHMARK_RESULTS.md`.
- Remaining limitations: experimental shim not suitable as general malloc replacement;
  velocity multithread scaling and latency trail production allocators; benchmark is
  synthetic single-host microbenchmark with no game claim; no partial-slab decommit.

## Session 13 — Phase 17: Velocity Memory Performance
- Profiled/identified hot-path causes before optimizing: global per-op `g_stats` atomic RMWs
  (controlled probe ~22.7M -> ~58.9M single-thread alloc/free calls/s when removed), per-cache
  spin lock on every hit/fill (~59M -> ~67.2M in probe when removed; retained for verify
  freeze correctness), per-class `pthread_mutex_t` on cache miss/overflow, repeated immutable
  header writes on free, and `pthread_once` in `ensure_ready()`. No guess-driven tuning was
  kept when tests showed semantic changes or no clear win (batch refill/flush and lock-free
  cache experiments were reverted; cache cap 16/class and single-block pop/overflow behavior
  preserved).
- `src/alloc/alloc.c` changes:
  - Per-thread statistics (`vel_thread_stats`) for counters/bytes live/peak; folded into
    global accumulators on `velocity_alloc_snapshot_get`, `velocity_alloc_get_stats`,
    `velocity_alloc_reset_stats` (peaks restart at current live gauge) and TLS destructor.
    Unregistered threads/fallback use global atomics; no shared atomic RMW on registered hot
    paths.
  - `ensure_ready()` fast branch on registered TLS state; `pthread_once` only on slow init.
  - Atomic `vel_hdr.magic`/`requested` (relaxed/acquire/release) for concurrent snapshot/
    verify reads; immutable small-block fields no longer rewritten on pop/push; only one
    global path reset on overflow.
  - Restored per-cache spin lock with documented lock order class locks ascending ->
    registry -> cache locks; verify freezes caches via `lock_registry_and_caches`; padded
    cache-aligned TLS cache and 64-byte-per-class padded mutexes; O(1) `class_for_size`
    mapping replaces linear scan.
  - Partial-slab page `madvise` decommit explicitly evaluated and not implemented: slab
    metadata at mapping base, inline free-list links in freed payloads, potentially
    page-straddling blocks, and TLS-cached blocks requiring readable magic/ownership make
    page decommit unsafe without a layout/verification redesign. Fully idle slabs remain
    O(1) `munmap` reclaimed; snapshot/benchmark report full-slab reclamation and RSS return.
    `allocator_bench.c` schema v4 reports `partial_decommit_supported=false`,
    `partial_decommit_bytes=0`.
  - Updated allocator design comments (schema v4, partial-decommit rationale, per-thread
    stats/reset semantics).
- `tests/test_alloc.c` Phase 17 coverage added while preserving all existing tests:
  exhaustive 1..32768 B size-class boundary mapping/usable-size/alignment accounting;
  concurrent flush-race workers (alloc/realloc/free, cross-thread handoffs, per-thread
  `velocity_alloc_flush_thread_cache`, concurrent snapshot/verify loop); TLS destructor
  burst thread churn; partial-slab live-hole reuse/reclamation safety (verifying holes reuse
  without decommitting live metadata and final full reclamation); long 8-thread mixed
  alloc/aligned/realloc stress with concurrent verify. CTest remains 36 normal / 37 shim.
- `src/alloc/allocator_bench.c` schema v4 (additive over v3):
  - default `--threads` is now `1,2,4,8` (up to 8 entries, 1..32; CLI memory-eval default
    updated to match) and scaling rows include `scaling_efficiency`;
  - new deterministic `contention` phase with `hot_small_class` (all threads hammering one
    64B class) and `cross_thread_free` (64-slot SPSC handoff ring between neighboring
    threads), JSON/human output;
  - reclamation JSON adds `partial_decommit_supported`/`partial_decommit_bytes`;
  - top-level schema version bumped to 4; `tests/test_memory_eval.sh` asserts schema 4 and
    contention output.
- Build/CI:
  - CMake option `VELOCITY_ENABLE_TSAN=ON` adds `-fsanitize=thread -fno-omit-frame-pointer`
    to compile/link and rejects combining it with `VELOCITY_ENABLE_SANITIZERS`.
  - `.github/workflows/ci.yml` adds `allocator-tsan` job (Clang TSan configure/build of
    `test_alloc` + `velocity-allocator-bench`, anchored CTest regex `^(alloc_unit|alloc_bench_smoke)$`)
    and `memory-shim` job (opt-in `VELOCITY_BUILD_MEMORY_SHIM=ON` build + full CTest).
- Verification on the final tree (GCC 16.2.1, Clang 23.1.7, CachyOS x86_64):
  - GCC Release `-Werror` (`build`): 36/36 (`ctest --test-dir build --output-on-failure -j4`).
  - GCC strict `-Werror` (`build-strict`): 36/36.
  - Clang Release `-Werror` (`build-clang`): 36/36.
  - ASan/UBSan (`build-asan`, `ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0`,
    `UBSAN_OPTIONS=print_stacktrace=1`): 36/36; scoped LSan (`detect_leaks=1`, excluding
    `vulkan_layer_smoke|vulkan_swapchain_smoke|proton_env_preservation`): 33/33.
  - Clang TSan (`build-tsan`, `-DVELOCITY_ENABLE_TSAN=ON -DVELOCITY_ENABLE_WERROR=ON
    -DVELOCITY_BUILD_VULKAN_LAYER=OFF`, `TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1`):
    direct `test_alloc` passed; `ctest -R '^(alloc_unit|alloc_bench_smoke)$'` 2/2 passed.
  - Opt-in shim build (`build-shim`): 37/37; `tests/test_shim.sh` repeated 5x:
    `shim selftest PASS (blocks_checked=185 errors=0)`.
  - `git diff --check` clean.
- Phase 17 benchmark before/after (separate processes per allocator, 2 invocations x 3 runs,
  300k ops, 4096 frag blocks, threads 1,2,4,8 plus oversubscribed 16; before from commit
  e23b2ac schema v3, after schema v4):
  - Velocity single-thread logical throughput 14.57M -> 27.08M ops/s inv 1 / 26.00M inv 2
    (~1.86x / ~1.78x); malloc/free/realloc P50 111/82/71 ns -> 52/57/41 ns;
    jemalloc 34.50M and tcmalloc-minimal 48.38M logical ops/s after, so raw production
    allocator lead remains.
  - Velocity scaling 0.60/0.75/0.78x at 2/4/8T before -> 1.58/2.70/3.02x (inv 1) and
    1.66/2.35/2.83x (inv 2); efficiency 0.79/0.67/0.38 (inv 1). Contention hot_small_class
    1.59x at 8T (inv 2 1.84x), cross_thread_free still degrades (0.79x at 8T inv 1, 0.70x
    inv 2). Full tables/limitations in `BENCHMARK_RESULTS.md`.
  - Fragmentation/RSS/reclamation after: velocity RSS 2,964/13,384/2,964 kB
    (before/peak/after), 165 slabs / 10,813,440 bytes reclaimed ratio 1.0, 0 retained,
    256 cached -> 0 after flush, verify_ok every run; glibc after-free 10,680 kB,
    jemalloc 18,848 kB, tcmalloc-minimal 18,400 kB.
  - Partial-slab `madvise`: not implemented (unsafe with embedded metadata/inline free-list/
    TLS-cached headers); schema fields false/0 and full-slab reclamation measured instead.
- Remaining limitations: velocity still slower than jemalloc/tcmalloc-minimal single-thread
  and in cross-thread-free contention; partial-slab decommit not implemented; TSan CI and shim
  CI jobs verified on Phase 17 commit `2ceb6c6` (run `52552184869`: 8/8 jobs passed);
  benchmark is synthetic non-isolated single-host
  microbenchmark (16T oversubscribed, glibc inv 1 variance) with timer overhead included; no
  game/application performance claim.

## Session 14 — Phase 18: Velocity Memory Cross-Thread Performance
- Starting state: `main` at `4e5f904b836ea5e1b8355a8891290a4258a2d67d` (Phase 17 docs commit),
  clean tree, ABI v2, schema v4 baseline captured in `/tmp/opencode/p18_base_*.json`.
- Root-cause investigation:
  - Legacy `cross_thread_free` 64-slot SPSC ring is ring/handoff/yield dominated; every
    allocator including glibc/jemalloc collapses at 2T, so it is a poor signal of
    allocator-only remote-free work. Velocity TLS hits were ~100%.
  - Isolated producer/consumer probes exposed per-class mutex contention on remote-free cache
    overflow and allocation miss. Mode5 batch64 repeated 5-run medians (2T, 300k ops):
    base 2.27M, remote batching 8.40M, spinlock-only 6.37M, remote+spin 9.95M calls/s.
    `perf stat` on mode5 batch64: baseline 582.3M cycles / 116.8M instructions / 7,773
    cache misses / 378,153 branch misses / 0.2412 s; Phase 18 243.3M cycles / 87.5M
    instructions / 5,144 cache misses / 138,155 branch misses / 0.06636 s (~3.6x faster).
  - `perf record` sampling blocked by `kernel.perf_event_paranoid=2`; `perf stat` works.
- Allocator implementation (`src/alloc/alloc.c`):
  - Small-block `span_or_align` stores the allocating thread-cache token (written before
    ACTIVE release, read after ACTIVE acquire; pointer inequality only, never dereferenced;
    refreshed on pop/global alloc); stale/reused tokens safely fall back to same-thread path.
  - `tls_overflow_remote` handles full-cache overflow on remotely allocated blocks: takes
    class then cache lock with existing lock order, pushes all cached blocks (<=16) to global
    slab free lists under one class lock, retains the newly freed block as cache entry 0.
    Preserves cap-16/class, ownership, slab `outstanding`, flush/reclamation, snapshot/verify
    and ABI v2. Same-thread overflow keeps one-block global push.
  - Per-class locks replaced with 64-byte-padded atomic spinlocks (`vel_class_lock`: atomic
    exchange acquire, relaxed spin + pause with `sched_yield` fallback after 128 spins,
    release unlock; 64-byte static assert).
  - Rejected: class-only spinlock without batching (no consistent standard gain, ring
    collapse unchanged); batch TLS refill, same-thread batch flush, and owner-aware
    remote-free-into-allocator-cache (change documented cache/lifetime/test semantics).
    Partial-slab `madvise` remains unimplemented (unsafe with embedded metadata/inline
    free-list/page-straddling blocks/readable TLS headers); only idle slabs `munmap`.
- Benchmark (`src/alloc/allocator_bench.c`, schema 5 additive over 4): preserves all
  schema-v4 fields/workloads/seeds and adds `hot_small_classes`, `batched_handoff`,
  `remote_free_exchange`, `thread_churn` contention workloads (6 total, 24 entries at
  threads 1,2,4,8). `tests/test_memory_eval.sh` asserts schema 5. Comparison binaries
  `bench_p18` and `bench_p17` built with identical GCC 16.2.1 Release flags; `bench_p17`
  links exact Phase 17 `alloc_head.c` with same schema-v5 harness.
- Tests (`tests/test_alloc.c`, existing tests unchanged): Phase 18 A-alloc/B-free across all
  40 small classes + large spans with overflow and 4-producer/1-freer; 4-producer/4-consumer
  bounded mutex/cond queue MPMC; 6-round 4-remote-freer reclamation/churn with periodic
  flushes, thread exit with pending remote frees and concurrent snapshot/verify. All included
  in allocator TSan scope; no test weakened.
- Benchmark matrix (independent processes, `--operations 300000 --frag-blocks 4096
  --runs 3 --threads 1,2,4,8 --json`; glibc 2.44, jemalloc 5.4.0, gperftools 2.19.3
  tcmalloc/tcmalloc-minimal; mimalloc unavailable):
  - Profile A (real desktop load, 3 reps x 6 allocators, 18 invocations, 40.1 s, order
    p18/p17/glibc/jemalloc/tcmalloc/tcmalloc-minimal; loadavg1 median 1.78, freq median
    2,000.25 MHz, TCPU median 50.05 C, governor powersave/no_turbo=0/cooling 0; desktop apps
    Firefox/opencode/serein/Xorg/alacritty left running).
  - Profile B (lower-background reference, reversed order, 5 reps x 6 = 30 invocations,
    66.1 s; loadavg1 median 2.52, freq median 1,999.85 MHz, TCPU median 53.05 C; not fully
    quiescent because apps were not closed and power config unchanged).
  - All 48 JSONs schema 5, verify_ok=true, zero stderr. Phase 18 vs Phase 17 medians:
    `remote_free_exchange` +14.4/+14.4/+30.0/+3.8% (A) and +11.8/+24.7/+19.0/+4.5% (B) at
    1/2/4/8T; `thread_churn` +11.5/+40.0/+39.4/+42.1% (A) and +9.7/+37.2/+36.7/+44.2% (B).
    Ring/hot-class workloads noisy or flat (no gain claimed). Standard single-thread
    summary throughput ~32.50M -> 32.06M (A) / 32.54M -> 32.03M (B) (~1.4% token cost);
    free P95/P99 61/80 vs 63/86 ns (A), 61/82 vs 64/84 ns (B); no meaningful ordinary-path
    regression. Velocity RSS 2,940/13,360/2,940 kB, 165 slabs / 10,813,440 bytes reclaimed
    ratio 1.0, retained/cached 0, partial false/0, verify true. Full competitor tables and
    limitations in `BENCHMARK_RESULTS.md`.
- Verification on final tree (GCC 16.2.1, Clang 23.1.7, CachyOS 7.4.0-1-cachyos x86_64):
  - GCC Release `-Werror` (`build`): 36/36.
  - GCC strict Release `-Werror` (`build-strict`): 36/36.
  - Clang Release `-Werror` (`build-clang`): 36/36.
  - ASan/UBSan (`build-asan`, detect_leaks=0): 36/36; scoped LSan (detect_leaks=1 excluding
    `vulkan_layer_smoke|vulkan_swapchain_smoke|proton_env_preservation`): 33/33.
  - Clang TSan (`build-tsan`, halt_on_error=1:second_deadlock_stack=1): direct `test_alloc`
    passed; `ctest -R '^(alloc_unit|alloc_bench_smoke)$'` 2/2.
  - Opt-in shim (`build-shim`): 37/37; `tests/test_shim.sh` absolute paths repeated 5x all
    `shim selftest PASS (blocks_checked=185 errors=0)`.
  - `ctest -R 'memory_eval|alloc_bench'` 7/7; manual schema-v5 benchmark smoke parsed schema
    5, verify_ok=true, 24 contention entries across 6 workloads, partial false; `git diff
    --check` clean.
- Remaining limitations: velocity still trails jemalloc/tcmalloc-minimal in absolute
  single-thread and contention throughput; short contention phases have high variance and
  harness ring/barrier overhead; profile B still non-isolated desktop; partial-slab madvise
  not implemented; mimalloc unavailable; PSI absent; perf record blocked; no game/FPS claim.
  Recommended Phase 19: longer/steady-state remote-free benchmark workloads and/or targeted
  fast-path/slab lock improvements only if profiling shows allocator-owned cost beyond
  harness noise; evaluate allocation-side misses and multi-class contention conservatively.

## Session 15 — Phase 19: Velocity Memory Steady-State Validation
- Starting state: `main` at `19ca96f92da02efb1617ca6d151ed494e1f60eb3` (Phase 18), clean
  tree, ABI v2. Repo path `/home/yuta/İndirilenler/velocity-engine`.
- Implemented schema 6 as an additive extension over schema 5 in
  `src/alloc/allocator_bench.c`: preserves every schema-5 field, seed and workload and
  always emits additive `steady_state` and `harness_control` objects (disabled/empty by
  default). New options: `--steady-ms` (default 0 disables; positive clamps 10..60000),
  `--steady-warmup-ms` (default max(10, steady-ms/5) capped at steady-ms),
  `--steady-threads` (default `--threads`), `--steady-workloads` (names or `all`) and
  `--control-ms` (0 when steady disabled, otherwise defaults to steady-ms, clamps
  5..60000). JSON reports actual `steady_state.workload_count` and
  `harness_control.control_count`.
- Added nine deterministic sustained workloads: `same_thread_mixed`, `multi_class_mix`,
  `sustained_pressure`, `class_cache_cycle`, `mpmc_handoff_balanced`,
  `remote_free_exchange_sustained`, `pc_imbalance_producers`,
  `pc_imbalance_consumers`, `thread_churn_sustained`. Workers use warm-up + sustained
  measured time, preallocated communication structures, time checks per burst/retry (64-op
  same-thread bursts; 64-slot padded Vyukov-style MPMC batch queue with 16-block batches,
  4 batches/burst, 320-byte slots; 512-op exchange batches with barriers; per-batch
  barrier coordination for churn). Worker argument structs are 64-byte aligned and
  allocated via `bench_calloc_aligned`. Content marks, realloc preservation checks,
  logical-op accounting and `steady_state.verify_ok`/snapshot (zero live/cached/slabs after
  flush required for Velocity) cover all workloads. Fixed an intermittent exchange hang by
  using a two-slot `_Atomic int continue_flag[2]` indexed by the alternating buffer.
- Added four harness-only controls (`same_thread_metadata_only`, `mpmc_queue_only`,
  `exchange_barrier_only`, `thread_churn_create_join`) that issue no allocator calls and
  report `auto_subtracted: false`; they bound coordination cost and are never automatically
  subtracted.
- Added Phase 19 tests: `test_phase19_multiclass_concurrent_flow` in `tests/test_alloc.c`,
  `tests/test_alloc_steady.sh` (schema 6 enabled/disabled, 9 workloads x 2 thread counts,
  4 controls x 2 thread counts, finite rates, zero residual snapshot state), updated
  `tests/test_memory_eval.sh` assertions to schema 6, added CTest entries and extended the
  CI TSan regex to `^(alloc_unit|alloc_bench_smoke|alloc_bench_glibc_smoke|alloc_bench_steady_smoke)$`.
- Evidence-based decision: no allocator optimization accepted. A disposable
  deferred-`munmap` candidate improved contended 8T remote-free exchange in Profile A
  (9.85 -> 17.15 M allocator calls/s) but regressed sustained 8T thread churn (4.08 -> 3.27
  M A; 4.05 -> 3.00 M B) and did not improve standard summary; a remote-overflow-only
  variant did not fix the churn regression. Rejected and `src/alloc/alloc.c` restored
  byte-for-byte to Phase 18 (`sha256 31f43072...` = `HEAD:src/alloc/alloc.c`); final matrix
  uses identical static harness binaries, so `velocity_p19`/`velocity_p18` is an A/A
  control (sha256 `d55f8fcb...`). Earlier rejected designs remain documented.
- Diagnostic instrumentation (disposable copy, not shipped) showed: TLS-hit-dominated
  same-thread/multi-class/pressure workloads have low class-lock contention (cache lock
  cost dominates); `class_cache_cycle` has ~169k same-thread cache overflows/locks at 1T
  and ~104k contended class locks at 8T; MPMC/exchange/P-C imbalance consumers have
  `pop_hit=0` (allocation misses/global path) with heavy remote-overflow flush and class
  contention (exchange 8T ~42k contended, 347 slab create/reclaim); thread churn has
  thousands of flushes/slab transitions plus ~27 us create/join control cost. Full
  attribution and limitations in `BENCHMARK_RESULTS.md`.
- Final matrix (independent processes, counterbalanced A/B order, 16T clearly marked
  oversubscribed stress; glibc 2.44, jemalloc 5.4.0, gperftools 2.19.3 tcmalloc/
  tcmalloc-minimal; mimalloc unavailable):
  - Profile A real desktop (apps left running): 3 reps x 6 allocators = 18 invocations,
    03:19:54–03:27:34 +0300; loadavg1 median 3.40, freq median 1,261.45 MHz, TCPU median
    60.05 C, pkg 59.0 C, MemAvailable median 11,479,512 kB, CPU util median 44.7%,
    governor powersave/no_turbo=0, PSI absent. All 18 JSONs schema 6, verify_ok=true, zero
    stderr. Velocity P19 standard 1T 32.06 M logical ops/s, malloc P50/95/99 48/59/88 ns,
    RSS 2,992/13,412/2,992 kB, 165 slabs -> 0 (ratio 1.000), cached 256 -> 0, verify true;
    P18 A/A 32.45 M, 48/59/87 ns, same RSS/reclamation. P19/P18 max spread 11.5%.
  - Profile B reversed-order lower-background reference (NOT isolated/quiescent; same apps
    and power settings): 5 reps x 6 = 30 invocations, 03:27:37–03:40:28; loadavg1 median
    3.705, freq median 1,260.6 MHz, TCPU median 60.05 C, MemAvailable median 11,484,022 kB,
    CPU util median 44.775%. All 30 JSONs schema 6, verify true, zero stderr. P19/P18 1T
    32.27/32.19 M; max spread 12.5%/7.7%.
  - 16T oversubscribed stress: 2 reps x 6 = 12 invocations, 03:40:29–03:41:17; loadavg1
    median 7.525, freq median 1,210.15 MHz, TCPU median 62.05 C, MemAvailable median
    11,381,726 kB, CPU util median 90.89%; all 12 JSONs schema 6, verify true, zero stderr,
    high spread (P19 36.3%). No scaling claim.
  - Steady medians and full competitor tables in `BENCHMARK_RESULTS.md`: Velocity P19 roughly
    45/83/163/197 M calls/s in same_thread_mixed A (44.98/83.43/162.92/197.37) and
    49/204 M in multi_class_mix A/8T; class_cache_cycle 7.11/15.19/23.24/20.49 M A (far
    behind tcmalloc-minimal 118.98/124.78/181.26/321.90); MPMC A 49.64/12.79/14.76/20.16 M;
    remote exchange A 36.00/11.40/11.62/9.85 M; thread_churn A 1.68/2.76/3.66/4.08 M.
    P18 A/A is within spread on every steady workload; no before/after claim below variance.
    Competitors still lead most raw rates; Velocity's RSS return remains its clearest
    structural advantage.
  - Harness controls (ns/op, Profile A 1/2/4/8T): metadata 3.61/2.05/1.21/0.81,
    mpmc_queue 3.36/10.04/6.80/9.78, exchange_barrier 2.06/3.38/3.15/2.42, create_join
    24390.51/20909.23/19603.21/27324.50; controls are never subtracted.
- Final verification after allocator restore (logs `/tmp/opencode/p19/verify_final/`):
  - GCC Release `-Werror` (`build`): 37/37; strict (`build-strict`): 37/37; Clang 23.1.7
    Release `-Werror` (`build-clang`): 37/37; ASan/UBSan (`build-asan`,
    detect_leaks=0/halt_on_error=1): 37/37; scoped LSan (`detect_leaks=1`, excluding
    Vulkan layer/swapchain/Proton env): 34/34.
  - Clang TSan (`build-tsan`, halt_on_error=1:second_deadlock_stack=1): 4/4
    (`alloc_unit`, `alloc_bench_smoke`, `alloc_bench_glibc_smoke`,
    `alloc_bench_steady_smoke`). ASan and TSan steady runs: schema 6, 27 steady entries
    (9 x 1/2/4T), 12 controls (4 x 1/2/4T), verify_ok true, zero stderr; repeated strict
    steady smoke 0/100 failures (18 steady entries, 8 controls at 1/2T).
  - Opt-in shim (`build-shim`): 38/38. `tests/test_alloc_steady.sh` and
    `tests/test_memory_eval.sh`: rc=0. `git diff --check`: rc=0.
  - Measurement artifact disclosed: CMake benchmark links `libvelocityalloc.so` as a
    shared library and incurs ~17% per-call overhead vs static comparison binaries; final
    matrix uses byte-identical statically linked harness binaries (`bench_p19` ==
    `bench_p18`) for every allocator. This is a linkage measurement artifact, not an
    allocator behavior difference.
- Remaining limitations: Profile B is still non-isolated desktop (apps kept open); PSI
  absent; `perf record` blocked by `perf_event_paranoid=2`; mimalloc unavailable; 16T
  oversubscribed/noisy; class_cache_cycle spread up to 38.6%; no partial-slab `madvise`;
  no allocator optimization accepted. Recommended Phase 20: target allocation-miss/global
  path and per-class synchronization/cache overflow overhead in handoff/remote-free
  workloads (and thread-exit flush/reclamation cost) only after a full correctness/lifetime
  design; keep ABI v2 and Phase 17/18 semantics; continue repeated non-isolated profile
  comparisons with honest variance reporting.

## Session 16 — Phase 20: Velocity Memory Allocator Deep Optimization
- Starting state: `main` at `be3bfc7687b2e1a3ab6742a2c6d46865da0a7cc8` (Phase 19), clean
  tree, ABI v2. Repo path `/home/yuta/İndirilenler/velocity-engine`. Backups:
  `/tmp/opencode/p20/orig/alloc.c` (P19 sha256 `31f43072...`) and original tests.
- Accepted allocator changes in `src/alloc/alloc.c` (`sha256 f43c9580...`):
  - Owner-seqlock TLS caches: removed per-op cache spin lock; owner pop/push stores odd
    `seq` + release fence, mutates entries/count/header, release-stores even `seq+2`.
    Flush, remote-overflow batching and thread-exit destructor still take the class lock.
  - Verify stop/retry: verify holds all class locks ascending then registry, sets every
    registered cache `stop=1`, scans caches+slabs and retries the full scan until every
    visited cache sequence is stable/even; stopped owners fall back to class-lock path;
    lock order class locks ascending -> registry with no cache locks.
  - Contention-adaptive miss pacing: class-lock contention sets calling thread's TLS
    `miss_pace`; only such threads perform an atomic exchange on an empty-cache TLS->global
    miss. Uncontended/single-thread paths do not execute it (always-on fence cost ~17% at
    1T `class_cache_cycle` and was rejected).
  - Validation-only refactor (`VEL_MAGIC_ACTIVE` once + shared `release_active_block`),
    delayed cache count publication in flush/remote-overflow, unconditional
    `slab->outstanding--` in global push, slab burst sizing
    `target_blocks = payload <= 4096 ? 64 : 8` (64 KiB floor, 4 KiB alignment; >4096 B
    classes keep 8-block sizing).
- Tests (`tests/test_alloc.c`, existing assertions unchanged; final `invalid_frees == 1`
  preserved): `test_phase20_verify_stop_and_cache_paths` races repeated verify/snapshot
  against remote-free overflow with/without periodic flush, then against hot TLS
  pop/push/overflow/flush and TLS-destructor threads, checking content and zero residual
  state; `test_phase20_slab_burst_reclamation` allocates 64 blocks at 1024/2048/4096 B,
  asserts exactly 3 current slabs, frees, asserts flush returns 48 and zero
  live/cached/slabs/mapped with verify OK. Both run in `alloc_unit`.
- Rejected candidates (disposable copies under `/tmp/opencode/p20`, not shipped): batch TLS
  refill (failed `tests/test_alloc.c:556/557`, `1449/1450/1451`), ticket/MCS/pthread mutex
  class locks, TTAS/spin/yield and layout-shift variants, deferred-reclamation and
  same-thread batch flush, owner-aware remote-free-into-cache, lock-removal-only
  (paired MPMC -11.5%), validation-only alone, pop-miss pause variants, always-on pop-miss
  barrier/fence.
- Final static matrix (schema-6 harness `src/alloc/allocator_bench.c`; identical GCC 16.2.1
  flags `-O3 -DNDEBUG -std=c11 -D_GNU_SOURCE -Iinclude -Wall -Wextra -Wpedantic -Werror`;
  `bench_p20_cand` sha256 `d36552ab...` for `velocity_p20`, `bench_p20_base` sha256
  `2ee1c567...` for `velocity_p19` and competitor paths; all 72 invocations rc=0, valid
  schema-6 JSON, zero stderr, `summary.verify_ok`/`steady_state.verify_ok=true`, Velocity
  post-steady snapshot zero live/cached/slabs/mapped; mimalloc probe rc=2 missing):
  - Profile A (real desktop, apps active, 5 reps x 6 allocators = 30 invocations,
    18:22:42–18:35:31 +0300, order velocity_p20/velocity_p19/glibc/jemalloc/tcmalloc/
    tcmalloc-minimal; `--operations 300000 --frag-blocks 4096 --runs 3 --threads 1,2,4,8
    --steady-ms 500 --steady-warmup-ms 100 --control-ms 100 --steady-threads 1,2,4,8
    --steady-workloads all --json`): load1 median 3.215 (0.77–4.91), freq median
    1,217.6 MHz (650–2,001), TCPU 59.55 C, pkg 58 C, MemAvailable 10,531,500 kB, CPU util
    44.95%, governor powersave/no_turbo=0, PSI absent.
  - Profile B (same options, lower-background reversed-order reference, NOT isolated;
    5 reps x 6 = 30 invocations, 18:35:31–18:48:20; order tcmalloc-minimal/tcmalloc/
    jemalloc/glibc/velocity_p19/velocity_p20): load1 median 3.115, freq 1,084.1 MHz, TCPU
    59.05 C, MemAvailable 10,520,266 kB, CPU util 44.745%.
  - 16T oversubscribed (2 reps x 6 = 12 invocations, 18:48:21–18:49:09; `--operations 1000
    --frag-blocks 64 --runs 1 --threads 1 --steady-ms 300 --steady-warmup-ms 60
    --control-ms 50 --steady-threads 16 --steady-workloads all --json`): load1 median 6.05,
    freq 1,109.45 MHz, TCPU 60.05 C, MemAvailable 10,554,106 kB, CPU util 90.805%; not a
    scaling claim.
- Results (medians; full tables/competitors in `BENCHMARK_RESULTS.md`):
  - Standard summary (300k ops, 4096 frag blocks): A P20 37.55 vs P19 32.38 M logical
    ops/s (+16.0% median, +16.6% paired, 5/5 reps higher; throughput spread 5.9% vs 1.7%);
    B 37.63 vs 32.25 (+16.7%/+16.5%, 4/5 higher; B rep 2 outlier 28.72 vs 32.10 disclosed).
    A latency P50/95/99: malloc 48/58/80 vs 48/59/87 ns, free 44/49/75 vs 54/61/81,
    realloc 40/245/428 vs 39/310/518; B malloc 48/58/80 vs 48/59/88, free 44/49/75 vs
    54/61/80, realloc 40/250/426 vs 39/314/506. RSS at peak A 13,364 vs 13,412 kB (VmHWM
    13,564 both), usable overhead 1.0825 both, 74 vs 165 peak slabs, 10,764,288 vs
    10,813,440 slab bytes, 256 cached at peak -> 0, 0 slabs/bytes/retained after flush,
    reclamation ratio 1.000, RSS after free 2,988 vs 2,992 kB.
  - Ordinary steady workloads improved in every A/B profile and thread count by +12.8% to
    +23.7% (paired 5/5 positive per cell): same_thread_mixed A 51.98/97.58/185.03/223.90 M
    vs P19 45.09/83.43/161.08/198.46; multi_class_mix 56.72/98.29/182.63/240.00 vs
    49.37/87.04/159.30/202.01; sustained_pressure 65.63/126.24/241.72/278.38 vs
    54.77/102.03/201.16/228.55.
  - `class_cache_cycle`: A 53.58/40.87/31.57/30.88 M vs P19 7.20/14.97/17.15/22.03
    (+644/+173/+84/+40% median; paired +644/+173/+91/+58%; 5/5 positive each); B
    53.38/38.52/31.72/24.49 vs 7.20/14.82/15.68/19.57 (+641/+160/+102/+25%; 8T B spread
    44.8%, A 25.0%); still trails tcmalloc/tcmalloc-minimal (117–296 M) at all counts and
    glibc/jemalloc at 2–8T.
  - Cross-thread at 1T: MPMC +19.1% both; exchange +31.8/+31.0%; producers +20.6/+18.7%;
    consumers +20.2/+17.1%; churn +2.1/-0.0% median (paired +4.5/+1.7%; focused 10x400 ms
    paired +2.70%). 8T: A exchange +15.4%, producers +13.0%, MPMC +0.6%, consumers -6.9%;
    B MPMC +2.6%, exchange +3.3%, producers +5.8%, consumers -1.1%; churn -0.9/+1.6%.
    Mixed/high-spread 2T/4T cells: MPMC 2T -3.6/-0.1%, 4T -4.8/+2.9% (paired -0.8/-2.3%,
    +3.5/+3.2%); exchange 2T +12.8/-4.1%, 4T +0.9/-1.0%; producers 2T -3.8/-6.8% (paired
    -0.5/-4.8%, 2/5 and 1/5 positive); consumers 2T +1.4/-1.1%, 4T -1.2/+0.2%. Focused
    comparison evidence: MPMC 2T 12x800 ms median +0.16%/paired +1.33%; consumers 8T
    10x400 ms median +0.16%/paired +1.86%; screening 5-rep paired producers 1/2/4/8T
    +20.1/+4.9/+9.6/+4.2%, consumers +19.4/+12.0/+11.3/0.0%. No final-matrix claim below
    spread.
  - 16T oversubscribed steady: ordinary +20.1/+14.7/+24.9%, class_cache_cycle +34.1%,
    MPMC/exchange/producers/consumers +7.1/+7.6/+7.3/+10.0% (consumers P20 spread 20.7%),
    thread churn -1.7% (4.50 vs 4.58 M; spread 1.2% vs 0.1%). 16T summary (1000 ops, 1 run)
    P20 12.12 vs 6.59 M logical ops/s, RSS at peak 4,514 vs 3,760 kB, slab bytes 2,297,856
    vs 1,507,328 (23 slabs both), malloc P95 277 vs 31,364 ns but P99 66,756 vs 38,263 ns
    and realloc P99 5,024 vs 2,986 ns (noisy/single-run; disclosed, not acceptance).
  - 2048-block memory run (3 reps, 20,000 ops, static): throughput 29.83 -> 35.44 M
    logical ops/s (+18.8%), usable overhead 1.083477 unchanged, peak slabs 92 -> 47,
    slab bytes 6,029,312 -> 6,307,840 (+4.6%), RSS at peak 8,264 -> 8,536 kB (+272 kB/
    +3.3%; VmHWM final 7,968 -> 8,288 kB/+4.0%), 0 slabs/bytes/cached/retained after free.
    Tradeoff applies only to 1024–4096 B classes (smaller classes already at 64 KiB floor).
- Verification on final tree (logs `/tmp/opencode/p20/verify/`; exact source sha256
  `f43c95802a6861f073e87955bed2e32eefe27f1115db12b38b73f21e228861b9`):
  - GCC Release `-Werror` 37/37; GCC strict Release `-Werror` 37/37; Clang 23.1.7 Release
    `-Werror` 37/37; ASan/UBSan 37/37; scoped LSan 34/34; Clang TSan
    `alloc_unit|alloc_bench_smoke|alloc_bench_glibc_smoke|alloc_bench_steady_smoke` 4/4;
    opt-in shim 38/38.
  - `tests/test_alloc_steady.sh` and `tests/test_memory_eval.sh` rc=0; repeated strict
    steady smoke 0/100 failures; ASan/TSan steady JSON schema 6, 27 workloads, 12 controls,
    verify true, snapshot zero, zero stderr; `git diff --check` rc=0.
- Remaining limitations: contended 2T/4T cells near-neutral/mixed with high spread (up to
  28.3% for A MPMC 4T); overall steady spread reached 44.8% for B `class_cache_cycle` 8T;
  16T is 2-rep oversubscribed and shows churn -1.7%, higher RSS/slab bytes and noisy
  P99; larger-class slab sizing adds ~0.27–0.32 MB peak RSS in the 2048-block case while
  reducing map/reclaim churn; both profiles are non-isolated desktops (B is not isolated);
  no partial-slab `madvise`; `perf record` blocked by `perf_event_paranoid=2`; PSI absent;
  mimalloc unavailable; no game/FPS/universal-superiority claim. Recommended Phase 21:
  separate slab metadata from block payloads to safely evaluate partial-slab decommit and
  reduce thread-exit flush/reclamation cost; target 2T/4T remote-free contention only with
  ownership/lifetime-preserving designs; keep A/B/16T profiling honest about desktop noise
  and harness controls.

## Session 17 — Phase 21 Preparation and Native-Library Roadmap Alignment (2026-12-30)

- Documentation-only update. No allocator, CPU, GPU, runtime or benchmark code changed in this session; no new tests or performance measurements were run.
- Verified GitHub `main` at `8964c09814afc03be9856aa0cf72873c3766ee52` (Phase 20 CI verification record), directly following Phase 20 implementation commit `6c960ba7f19e411bc86a93462aa9fdef7a85eacd`. Phase 20 remains the latest implemented allocator phase; its recorded CI run passed 8/8 jobs.
- **Phase 21 has not yet produced profiling results or implementation changes.** Its entry gate is to profile the unchanged Phase 20 build first, capture exact source/harness/compiler/linkage identity, and run at least 10 interleaved A/A repetitions before proposing optimizations. Report medians, spread and measurement noise; define regression thresholds before comparing candidates.
- Use the existing Profile A/B definitions in `BENCHMARK_RESULTS.md` and `docs/TESTING.md`: Profile A is the active desktop profile; Profile B is a lower-background, reversed-order reference and is **not isolated**. Do not invent or silently redefine either profile. 16T remains optional oversubscribed stress on this 4C/8T host, not a normal scaling point.
- Profile with available `perf`, `perf c2c` and lock-contention evidence where permissions and hardware support it. Record unavailable counters/tools explicitly; do not weaken system security settings, change governors/clocks/schedulers/affinity, or close the user's applications to improve benchmark results.
- Select no more than two bottlenecks, and only when profiling supports them. For each, record the workload, thread count, measured metric, A/A noise and a minimum improvement threshold justified by that evidence. Defer all other candidates. Phase 21 is profiling/design only; implementation belongs after a design is accepted.
- Preserve allocator ABI v2, public API, TLS cache cap 16 and ownership, seqlock/verify stop-retry behavior, destructor flushing, explicit cache flush, snapshots, verification, slab accounting/reclamation, and experimental shim foreign-pointer delegation. Any future metadata/layout redesign must prove lifetime, reclamation and partial-decommit safety before use.
- The current build contains `libvelocityalloc.so`; it does not contain independent `libvelocitycpu.so` or `libvelocitygpu.so` targets. Existing CPU/GPU core and Vulkan sources are diagnostics/telemetry/instrumentation, not native CPU/GPU optimization libraries.
- Real Proton game-performance testing remains deferred until the planned Memory, CPU and GPU optimization components are implemented and validated. No game/FPS uplift is claimed. The final comprehensive cross-component benchmark remains postponed until that work is complete.
