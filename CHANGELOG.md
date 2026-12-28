# Changelog

All notable changes to Velocity Engine. Release-candidate build: 0.2.0-rc2.

## [Unreleased] - CI reliability and Velocity Memory prototype
### Added
- Standalone Velocity Memory allocator prototype (`libvelocityalloc.so`,
  `include/velocity/alloc.h`): size classes (16–32768 B), per-thread free caches with
  destructor flush, mmap-backed slabs and large spans, over-aligned allocations,
  calloc/realloc with overflow checks, double-free detection, atomic stats.
  Not linked into `libvelocity.so` and not interposing `malloc`/`free`.
- `velocity-allocator-bench` standalone latency (P50/P95/P99), usable-overhead
  fragmentation and peak-RSS benchmark for velocity vs glibc (separate processes, JSON).
- `tests/test_alloc.c` unit/multithread/cross-thread/TLS-churn tests and
  `tests/test_real_gl_env.sh` mock `xvfb-run` environment-isolation regression test.
- CMake shared target/install rules for `velocity_alloc`, benchmark target, and four new
  CTest entries (`alloc_unit`, `alloc_bench_smoke`, `alloc_bench_glibc_smoke`,
  `real_gl_preload_env_isolation`).

### Fixed
- `tests/test_real_gl.sh`: `LD_PRELOAD`/`VELOCITY_GL_*` now apply only to the smoke
  executables via `env`, preventing dash from exporting the preload into `xvfb-run` and
  its cleanup tools (root cause of CI run `52389917309` LSan `real_gl_preload` exit 5).
- Corrected stale docs: repository is public (without a LICENSE file), real GLX/EGL tests
  exist, and historical rc1 checklist status is marked as historical.

### Verification
- Release, strict `-Werror`, GCC, Clang, ASan/UBSan: 32/32 tests pass; scoped LSan 29/29.
  3 Vulkan/Proton tests remain excluded from LSan due to third-party `libVkLayer_pacer.so`.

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
