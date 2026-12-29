# Handoff

## Current State
- Phases 0–13 complete; Phase 14 prototype, Phase 15 (Velocity Memory hardening),
  Phase 16 (Isolated Memory Evaluation), Phase 17 (Velocity Memory performance) and
  Phase 18 (Velocity Memory cross-thread performance) delivered.
- Release candidate version: 0.2.0-rc2. Distribution artifacts built and verified in `dist/`
  (see `RELEASE_CHECKLIST.md`, `dist/SHA256SUMS`).
- Repository published on GitHub; `main` includes Session 8 URL updates, Session 9 CI fix,
  Session 10 Velocity Memory prototype, Session 11 hardening, Session 12 isolated memory
  evaluation, Session 13 Phase 17 performance work, and Session 14 Phase 18 cross-thread
  performance work (check `git log -1` for the current commit).
- Release, strict `-Werror`, GCC/Clang and ASan/UBSan: 36/36 tests pass. Scoped LSan core/CLI:
  33/33 pass. Clang TSan allocator coverage (`VELOCITY_ENABLE_TSAN=ON`): `alloc_unit` +
  `alloc_bench_smoke` 2/2 pass. Opt-in shim build: 37/37 (experimental, never
  installed/auto-loaded).
- `BENCHMARK_RESULTS.md` includes Phase 11/12 overhead, stability, real Vulkan intervals,
  Phase 14/15 standalone Velocity Memory microbenchmarks, Phase 16 isolated child-process
  allocator evaluation (latency/throughput/scaling/RSS/reclamation across glibc, velocity,
  jemalloc, tcmalloc, tcmalloc-minimal), Phase 17 before/after performance results
  (velocity single-thread 14.57M -> 27.08M logical ops/s inv 1, 8T scaling 0.78x -> 3.02x
  inv 1 / 2.83x inv 2, schema v4 contention + scaling efficiency, RSS/reclamation), and
  Phase 18 schema-v5 cross-thread results in both profile A (real desktop load, 3 reps) and
  profile B (reversed-order lower-background reference, 5 reps) against glibc/jemalloc/
  tcmalloc/tcmalloc-minimal, including isolated producer/consumer perf evidence and
  limitations (remote_free_exchange +12–30%, thread_churn +37–44% medians; standard 1T
  ~1.4% token cost; mimalloc unavailable; perf record blocked).
- Decision: RELEASE CANDIDATE READY for validated x86_64 Linux Intel/Mesa/ANV environment.
- Pending hardware validation (unclaimed): AMD/NVIDIA, real Proton D3D game, non-x86_64.

## GitHub / Distribution
- Repository: https://github.com/sptw4488/velocity-engine (PUBLIC; no license file included yet)
- Default branch: main. Release tag `v0.2.0-rc2` is the current candidate; `v0.2.0-rc1` remains at commit `c6c0e7d`.
- Release: https://github.com/sptw4488/velocity-engine/releases/tag/v0.2.0-rc2
  (pre-release with source archive, linux-x86_64 archive, SHA256SUMS).
- CI: GitHub Actions workflow `.github/workflows/ci.yml`.
  - Run `52552184869` on Phase 17 commit `2ceb6c6` passed 8/8 jobs (including new
    `allocator-tsan` Clang TSan anchored `^(alloc_unit|alloc_bench_smoke)$` and
    `memory-shim` opt-in shim build + 37 tests jobs).
  - Run `52542909472` on commit `e23b2ac` passed 6/6 jobs (GCC/Clang, ASan/UBSan+LSan,
    Debian/Ubuntu/Fedora).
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

## Key New Phase 11/16 Surface
- `velocity cpu --perf-threads` (per-thread perf counters, unavailable reasons)
- `velocity benchmark --modes` (off/diagnostics/optimized overhead, drift, RSS)
- `libvelocityalloc.so` + `include/velocity/alloc.h` (ABI v2): standalone Velocity Memory
  allocator with size classes, locked TLS caches, mmap slabs/large spans, aligned/calloc/realloc,
  overflow checks, legacy stats plus versioned `velocity_alloc_snapshot_get`,
  `velocity_alloc_verify`, `velocity_alloc_flush_thread_cache`, and O(1) idle-slab `munmap`
  reclamation. Not linked into runtime and not interposing malloc.
- `velocity memory-eval status|run` + `[memory_evaluation] velocity_memory` config opt-in
  and `--velocity-memory`/`--no-velocity-memory` CLI override: explicit child-process-only
  allocator evaluation with sanitized env, ELF library validation, timeout/group kill,
  bounded capture and reaping; parent allocator never replaced.
- `velocity-allocator-bench` (schema v5, additive over v4): warm-up and repeated runs,
  per-call malloc/free/realloc P50/P95/P99, single-timer-pair throughput, default
  `--threads 1,2,4,8` scaling with `scaling_efficiency`, deterministic `contention` phase
  preserving `hot_small_class`/`cross_thread_free` and adding `hot_small_classes`,
  `batched_handoff`, `remote_free_exchange` and `thread_churn`, `--probe`, timer overhead,
  usable-overhead fragmentation, per-run RSS/VmHWM, velocity slab-reclamation/retention
  metrics plus `partial_decommit_supported=false`/`partial_decommit_bytes=0`, optional
  jemalloc/tcmalloc/tcmalloc-minimal/mimalloc (jemalloc validated preload in isolated
  child), JSON/human output.
- Experimental opt-in shim target `libvelocityalloc_shim.so` (`VELOCITY_BUILD_MEMORY_SHIM=ON`,
  default OFF; never installed/auto-loaded) with self-test; documented as unsuitable as a
  general malloc replacement.
- Tests: `test_alloc.c` (unit, snapshot/verify validation, slab reclamation/active-block
  preservation, cache overflow ownership, cross-thread/TLS flush, concurrent snapshot/verify,
  thread churn, fragmentation/alignment/realloc edges, long multithreaded stress, plus
  Phase 17 exhaustive size-class boundaries, cache flush races with concurrent verify, TLS
  destructor burst churn, partial-slab live-hole reclamation safety, 8-thread mixed long
  stress, and Phase 18 A-alloc/B-free/many-alloc-one-free, 4-producer/4-consumer MPMC,
  remote-free reclamation/thread-exit/flush/verify-churn tests),
  `alloc_bench_smoke`, `alloc_bench_glibc_smoke`, `real_gl_preload_env_isolation`,
  `glx_smoke`, `egl_smoke`, `vk_swapchain_smoke`, `test_proton_env.sh`,
  `test_install_lifecycle.sh`, `test_stability.sh`, CI workflow in `.github/workflows/ci.yml`.

## Next Steps (if continuing)
- Velocity Memory still trails jemalloc/tcmalloc-minimal in raw single-thread latency and
  throughput and in absolute cross-thread contention; Phase 18's schema v5 profile A/B
  contention results and partial-slab `madvise` safety rationale are recorded in
  `BENCHMARK_RESULTS.md` / `KNOWN_ISSUES.md`. Further contention work would need to target
  ring/handoff-independent remote-free throughput and larger/longer workloads to reduce
  short-phase variance; any future partial-slab decommit requires a slab/metadata layout
  change (out-of-band metadata, side free lists, and safe non-cached page sets) with new
  tests.
- Investigate glibc-compatible shim edge cases only if an isolated evaluation need remains;
  keep the shim experimental, uninstalled and never auto-injected.
- Acquire AMD/NVIDIA hardware and real Proton game workload for pending validation.
- Consider multi-hour soak test and CI packaging artifacts.
