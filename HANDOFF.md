# Handoff

## Current State
- Phases 0–13 complete. Release candidate version: 0.2.0-rc2.
- Distribution artifacts built and verified in `dist/` (see `RELEASE_CHECKLIST.md`, `dist/SHA256SUMS`).
- Local git repo initialized; source staged for commit, no commit/push performed.
- Release, strict `-Werror`, ASan/UBSan: 28/28 tests pass. LSan core/CLI: 25/25 pass.
- `BENCHMARK_RESULTS.md` includes Phase 11/12 overhead, stability and real Vulkan intervals.
- Decision: RELEASE CANDIDATE READY for validated x86_64 Linux Intel/Mesa/ANV environment.
- Pending hardware validation (unclaimed): AMD/NVIDIA, real Proton D3D game, non-x86_64.

## GitHub / Distribution
- Repository: https://github.com/umut12sj/velocity-engine (PRIVATE; keep private until license selected)
- Default branch: main. Release tag `v0.2.0-rc2` is the current candidate; `v0.2.0-rc1` remains at commit `c6c0e7d`.
- Release: https://github.com/umut12sj/velocity-engine/releases/tag/v0.2.0-rc2
  (pre-release with source archive, linux-x86_64 archive, SHA256SUMS).
- CI: GitHub Actions green on main after follow-up fixes (`.github/workflows/ci.yml`).
- Note: follow-up commits after the release tag fix CI portability warnings; tag was not moved.

## Environment
- CachyOS 7.4.0 x86_64, GCC 16.2.1, CMake 4.5.2, Ninja 1.13.2 (Clang 23.1.7 available).
- Intel i5-1145G7 / i915 iGPU; Vulkan loader 1.4.370 + Intel ANV; real Mesa GLX/EGL.
- Steam + Proton Experimental installed. No AMD/NVIDIA hardware. PSI unavailable.
- `perf_event_paranoid=2`; self process + per-thread software counters work.

## Build / Test
```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```
Sanitizer:
```sh
cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DVELOCITY_ENABLE_SANITIZERS=ON -DVELOCITY_ENABLE_WERROR=ON
cmake --build build-asan
ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 ctest --test-dir build-asan --output-on-failure
```

## Key New Phase 11 Surface
- `velocity cpu --perf-threads` (per-thread perf counters, unavailable reasons)
- `velocity benchmark --modes` (off/diagnostics/optimized overhead, drift, RSS)
- Tests: `glx_smoke`, `egl_smoke`, `vk_swapchain_smoke`, `test_proton_env.sh`,
  `test_install_lifecycle.sh`, `test_stability.sh`, CI workflow in `.github/workflows/ci.yml`.

## Next Steps (if continuing)
- Run CI on GitHub Actions and validate GCC/Clang + sanitizer jobs.
- Acquire AMD/NVIDIA hardware and real Proton game workload for pending validation.
- Consider multi-hour soak test and CI packaging artifacts.
