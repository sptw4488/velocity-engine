# Changelog

All notable changes to Velocity Engine. Release-candidate build: 0.2.0-rc2.

## [0.2.0-rc2] - CI portability fixes
### Fixed
- GCC 12 `-Werror` failures in JSON string construction and volatile compound assignments.
- Clang `-Wunused-private-field` failure after removing unused `prev_ticks_`.
- Install tests now detect `lib/` vs `lib64/` layouts (Fedora compatibility).
- GitHub CI installs `xauth` for Xvfb GL tests.
- Stability test no longer treats bare-timer/sanitizer drift noise as failure.
- CI documented: GCC, Clang, ASan/UBSan, LSan core/CLI, Ubuntu, Debian, Fedora jobs pass on main.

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
