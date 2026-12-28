# Handoff

## Current State
- Phases 0–13 complete; Phase 14 (Velocity Memory standalone allocator prototype) milestone delivered.
- Release candidate version: 0.2.0-rc2. Distribution artifacts built and verified in `dist/`
  (see `RELEASE_CHECKLIST.md`, `dist/SHA256SUMS`).
- Repository published on GitHub; `main` includes Session 8 URL updates, Session 9 CI fix, and
  Session 10 Velocity Memory prototype (check `git log -1` for the current commit).
- Release, strict `-Werror`, GCC/Clang and ASan/UBSan: 32/32 tests pass. Scoped LSan core/CLI: 29/29 pass.
- `BENCHMARK_RESULTS.md` includes Phase 11/12 overhead, stability, real Vulkan intervals, and
  the standalone Velocity Memory prototype microbenchmark.
- Decision: RELEASE CANDIDATE READY for validated x86_64 Linux Intel/Mesa/ANV environment.
- Pending hardware validation (unclaimed): AMD/NVIDIA, real Proton D3D game, non-x86_64.

## GitHub / Distribution
- Repository: https://github.com/sptw4488/velocity-engine (PUBLIC; no license file included yet)
- Default branch: main. Release tag `v0.2.0-rc2` is the current candidate; `v0.2.0-rc1` remains at commit `c6c0e7d`.
- Release: https://github.com/sptw4488/velocity-engine/releases/tag/v0.2.0-rc2
  (pre-release with source archive, linux-x86_64 archive, SHA256SUMS).
- CI: GitHub Actions workflow `.github/workflows/ci.yml`.
  - Run `52389917309` on `main` failed only in the sanitizer job's LSan step: `real_gl_preload`
    exited 5 because `tests/test_real_gl.sh` used a `VAR=... shell_function` prefix; under dash
    that exported `LD_PRELOAD` into `xvfb-run` and its cleanup tools.
  - Fixed by scoping preload/instrumentation env to the smoke executables via `env`, plus
    `tests/test_real_gl_env.sh` (mock `xvfb-run` regression test). Local ASan/Release/LSan
    verification passed; remote CI run on the updated commit is authoritative.
- Note: follow-up commits after the release tag fix CI portability warnings; tags were not moved.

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

## Key New Phase 11/14 Surface
- `velocity cpu --perf-threads` (per-thread perf counters, unavailable reasons)
- `velocity benchmark --modes` (off/diagnostics/optimized overhead, drift, RSS)
- `libvelocityalloc.so` + `include/velocity/alloc.h`: standalone Velocity Memory allocator
  prototype (size classes, TLS caches, mmap slabs/large spans, aligned/calloc/realloc,
  overflow checks, stats). Not linked into runtime and not interposing malloc.
- `velocity-allocator-bench`: standalone latency P50/P95/P99, usable-overhead/fragmentation
  and peak RSS benchmark for velocity vs glibc in separate processes.
- Tests: `test_alloc.c` (unit + multithreaded/cross-thread/TLS-destructor stress),
  `alloc_bench_smoke`, `alloc_bench_glibc_smoke`, `real_gl_preload_env_isolation`,
  `glx_smoke`, `egl_smoke`, `vk_swapchain_smoke`, `test_proton_env.sh`,
  `test_install_lifecycle.sh`, `test_stability.sh`, CI workflow in `.github/workflows/ci.yml`.

## Next Steps (if continuing)
- Verify latest GitHub Actions run after pushing Session 9/10 commits.
- Extend Velocity Memory: slab reclaim/decommit, snapshot/verification API, configurable
  stats, then evaluate opt-in LD_PRELOAD shim in isolated children only after robustness.
- Acquire AMD/NVIDIA hardware and real Proton game workload for pending validation.
- Consider multi-hour soak test and CI packaging artifacts.
