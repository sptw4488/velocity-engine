# Changelog

All notable changes to Velocity Engine. Release-candidate build: 0.2.0-rc2.

## [Unreleased] - CI reliability and Velocity Memory prototype + Phase 15 hardening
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
- Release, strict `-Werror`, GCC, Clang, ASan/UBSan: 32/32 tests pass; scoped LSan 29/29.
  3 Vulkan/Proton tests remain excluded from LSan due to third-party `libVkLayer_pacer.so`.
- Clang TSan on allocator sources/tests passed; Phase 15 benchmark matrix validated all
  JSON runs (`schema_version=2`, velocity `verify_ok=true`) and recorded in
  `BENCHMARK_RESULTS.md`.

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
