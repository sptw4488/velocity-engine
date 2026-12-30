# Handoff

## Current State
- Phases 0–13 complete; Phase 14 prototype, Phase 15 (Velocity Memory hardening),
  Phase 16 (Isolated Memory Evaluation), Phase 17 (Velocity Memory performance),
  Phase 18 (Velocity Memory cross-thread performance), Phase 19 (Velocity Memory
  steady-state validation) and Phase 20 (Velocity Memory allocator deep optimization)
  delivered.
- Release candidate version: 0.2.0-rc2. Distribution artifacts built and verified in `dist/`
  (see `RELEASE_CHECKLIST.md`, `dist/SHA256SUMS`).
- Repository published on GitHub; `main` includes Session 8 URL updates, Session 9 CI fix,
  Session 10 Velocity Memory prototype, Session 11 hardening, Session 12 isolated memory
  evaluation, Session 13 Phase 17 performance work, Session 14 Phase 18 cross-thread
  performance work, Session 15 Phase 19 steady-state validation, and Session 16 Phase 20
  allocator deep optimization (check `git log -1` for the current commit).
- Release, strict `-Werror`, GCC/Clang and ASan/UBSan: 37/37 tests pass. Scoped LSan
  core/CLI: 34/34 pass. Clang TSan allocator coverage (`VELOCITY_ENABLE_TSAN=ON`):
  `alloc_unit`, `alloc_bench_smoke`, `alloc_bench_glibc_smoke`,
  `alloc_bench_steady_smoke` 4/4 pass. Opt-in shim build: 38/38 (experimental, never
  installed/auto-loaded). ASan/TSan steady runs report schema 6, 27 workload entries and
  12 controls with verify_ok=true and zero stderr.
- `BENCHMARK_RESULTS.md` includes Phase 11/12 overhead, stability, real Vulkan intervals,
  Phase 14/15 standalone Velocity Memory microbenchmarks, Phase 16 isolated child-process
  allocator evaluation, Phase 17 before/after performance results, Phase 18 schema-v5
  cross-thread results (profile A 3 reps / profile B 5 reps; remote_free_exchange +12–30%,
  thread_churn +37–44%), Phase 19 schema-6 steady-state validation (9 sustained workloads,
  4 harness-only controls, diagnostic attribution, profile A 3 reps / profile B 5 reps
  reversed-order non-isolated reference, 16T oversubscribed stress, rejected
  deferred-`munmap` experiment, no accepted allocator optimization), and Phase 20 deep
  optimization (owner-seqlock TLS caches, verify stop/retry, adaptive miss pacing,
  64-block <=4096 B slab sizing; identical static schema-6 harness binaries, Profile A/B
  5 reps each + 16T 2-rep oversubscribed stress, full competitor tables and spreads).
  Phase 20 headline medians: standard summary 37.55 vs 32.38 M logical ops/s in A
  (+16.0%; +16.7% B), ordinary steady workloads +12.8–23.7% in every A/B cell,
  `class_cache_cycle` +644/+173/+84/+40% A and +641/+160/+102/+25% B at 1/2/4/8T, 1T
  cross-thread cells +17–32% (thread churn ~flat), 8T mostly positive except consumers
  -6.9% A/-1.1% B; contended 2T/4T cells near-neutral/mixed with high spread (up to
  44.8% B class_cache_cycle 8T) and 16T churn -1.7%; full idle-slab reclamation unchanged
  (74 vs 165 peak slabs, 0 after flush) at the cost of ~0.27–0.32 MB extra peak RSS/slab
  bytes for 1024–4096 B classes in the 2048-block workload.
- Decision: RELEASE CANDIDATE READY for validated x86_64 Linux Intel/Mesa/ANV environment.
- Pending hardware validation (unclaimed): AMD/NVIDIA, real Proton D3D game, non-x86_64.

## GitHub / Distribution
- Repository: https://github.com/sptw4488/velocity-engine (PUBLIC; no license file included yet)
- Default branch: main. Release tag `v0.2.0-rc2` is the current candidate; `v0.2.0-rc1` remains at commit `c6c0e7d`.
- Release: https://github.com/sptw4488/velocity-engine/releases/tag/v0.2.0-rc2
  (pre-release with source archive, linux-x86_64 archive, SHA256SUMS).
- CI: GitHub Actions workflow `.github/workflows/ci.yml`.
  - Phase 18 commit `19ca96f` run `52562800825` passed 8/8 jobs.
  - Phase 19 commit `be3bfc7` run `52648891552` passed 8/8 jobs
    (`https://github.com/sptw4488/velocity-engine/actions/runs/52648891552`).
  - Phase 20 commit `6c960ba` run `52786593789` passed 8/8 jobs
    (`https://github.com/sptw4488/velocity-engine/actions/runs/52786593789`), including
    GCC/Clang build-test, ASan/UBSan+LSan sanitizers, allocator TSan, opt-in memory-shim
    and Ubuntu/Debian/Fedora distro builds. The workflow includes the allocator TSan regex
    `^(alloc_unit|alloc_bench_smoke|alloc_bench_glibc_smoke|alloc_bench_steady_smoke)$`
    and the opt-in memory-shim build/tests job.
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
Phase 20 steady benchmark invocation (schema 6):
```sh
./build/velocity-allocator-bench --allocator velocity --operations 300000 \
  --frag-blocks 4096 --runs 3 --threads 1,2,4,8 --steady-ms 500 --steady-warmup-ms 100 \
  --control-ms 100 --steady-threads 1,2,4,8 --steady-workloads all --json
```
Final Phase 20 validation details (GCC strict/Clang 37/37, ASan/UBSan 37/37, scoped LSan
34/34, Clang TSan 4/4, opt-in shim 38/38, steady/memory-eval scripts, matrix conditions)
are in `docs/TESTING.md` and `BENCHMARK_RESULTS.md`; validation logs are in
`/tmp/opencode/p20/verify/` and raw matrix artifacts in `/tmp/opencode/p20_final_{A,B,16T}`.

## Key New Phase 11/16 Surface
- `velocity cpu --perf-threads` (per-thread perf counters, unavailable reasons)
- `velocity benchmark --modes` (off/diagnostics/optimized overhead, drift, RSS)
- `libvelocityalloc.so` + `include/velocity/alloc.h` (ABI v2): standalone Velocity Memory
  allocator with size classes, single-owner seqlock TLS caches (cap 16/class),
  contention-adaptive miss pacing, 64-byte-padded class spinlocks, mmap slabs/large spans,
  aligned/calloc/realloc, overflow checks, legacy stats plus versioned
  `velocity_alloc_snapshot_get`, `velocity_alloc_verify` (stop/retry strict metadata scan),
  `velocity_alloc_flush_thread_cache`, and O(1) idle-slab `munmap` reclamation. Small-block
  slabs use 64-block sizing for <=4096 B payload classes (8 blocks above; 64 KiB floor).
  Not linked into runtime and not interposing malloc.
- `velocity memory-eval status|run` + `[memory_evaluation] velocity_memory` config opt-in
  and `--velocity-memory`/`--no-velocity-memory` CLI override: explicit child-process-only
  allocator evaluation with sanitized env, ELF library validation, timeout/group kill,
  bounded capture and reaping; parent allocator never replaced.
- `velocity-allocator-bench` (schema 6, additive over schema 5): warm-up and repeated runs,
  per-call malloc/free/realloc P50/P95/P99, single-timer-pair throughput, default
  `--threads 1,2,4,8` scaling with `scaling_efficiency`, deterministic schema-5
  `contention` phase (`hot_small_class`/`cross_thread_free`, `hot_small_classes`,
  `batched_handoff`, `remote_free_exchange`, `thread_churn`), plus additive schema-6
  `steady_state` (9 time-bounded workloads, warm-up, burst/batch coordination, scaling vs
  1T/efficiency, snapshot/verify) and `harness_control` (4 allocator-free controls,
  `auto_subtracted: false`) objects emitted disabled/empty by default. CLI: `--steady-ms`,
  `--steady-warmup-ms`, `--steady-threads`, `--steady-workloads`, `--control-ms`.
  Includes `--probe`, timer overhead, usable-overhead fragmentation, per-run RSS/VmHWM,
  Velocity slab-reclamation/retention metrics plus `partial_decommit_supported=false`/
  `partial_decommit_bytes=0`, optional jemalloc/tcmalloc/tcmalloc-minimal/mimalloc
  (jemalloc validated preload in isolated child), JSON/human output.
- Experimental opt-in shim target `libvelocityalloc_shim.so` (`VELOCITY_BUILD_MEMORY_SHIM=ON`,
  default OFF; never installed/auto-loaded) with self-test; documented as unsuitable as a
  general malloc replacement.
- Tests: `test_alloc.c` (unit, snapshot/verify validation, slab reclamation/active-block
  preservation, cache overflow ownership, cross-thread/TLS flush, concurrent snapshot/verify,
  thread churn, fragmentation/alignment/realloc edges, long multithreaded stress, plus
  Phase 17 exhaustive size-class boundaries, cache flush races with concurrent verify, TLS
  destructor burst churn, partial-slab live-hole reclamation safety, 8-thread mixed long
  stress, and Phase 18 A-alloc/B-free/many-alloc-one-free, 4-producer/4-consumer MPMC,
  remote-free reclamation/thread-exit/flush/verify-churn tests, Phase 19 multi-class
  concurrent alloc/free/remote-free flow test, and Phase 20 verify-stop/seqlock cache race
  tests plus 64-block slab burst reclamation test),
  `alloc_bench_smoke`, `alloc_bench_glibc_smoke`, `alloc_bench_steady_smoke`
  (`tests/test_alloc_steady.sh`), `real_gl_preload_env_isolation`,
  `glx_smoke`, `egl_smoke`, `vk_swapchain_smoke`, `test_proton_env.sh`,
  `test_install_lifecycle.sh`, `test_stability.sh`, CI workflow in `.github/workflows/ci.yml`.

## Next Steps (if continuing)

1. **Phase 21 — profile before designing.** Use the unchanged Phase 20 implementation as the baseline. Record the exact commit, source hashes, harness source/binary, compiler flags and linkage for every run. Use the Profile A/B definitions already documented in `BENCHMARK_RESULTS.md`; Profile B is lower-background and reversed-order, not isolated. Run at least 10 interleaved A/A repetitions, report medians/spread/noise, and set regression thresholds before evaluating candidates.
2. Use `perf`, `perf c2c` and lock-contention evidence where available. Explicitly report permission/hardware limitations (the recorded host had `perf_event_paranoid=2`, no PSI and no mimalloc). Do not change governor, clocks, scheduler, affinity, system tuning, or close desktop applications.
3. Select at most two profile-supported allocator bottlenecks. For each, document workload, thread count, metric, observed signal vs A/A noise and a minimum justified improvement threshold. Defer other candidates. Phase 21 is profiling/design only; do not implement during this phase.
4. Keep ABI v2 and all ownership/lifetime invariants: TLS cache cap 16, single-owner semantics, verify stop/retry, destructor flush, explicit flush, snapshots, verification, slab accounting/reclamation, and shim foreign-pointer delegation. A separate slab-metadata layout is only a candidate hypothesis, not an approved solution; prove lifetime/reclamation safety before any partial decommit.
5. After Memory work is complete, develop separate native CPU and GPU optimization libraries. The current CPU/GPU core sources and Vulkan layer are diagnostics/telemetry/instrumentation; the repository does not yet build `libvelocitycpu.so` or `libvelocitygpu.so`.
6. Defer real Proton/Vulkan game-performance testing until the Memory, CPU and GPU optimization libraries are implemented and validated. Keep component-level development benchmarks diagnostic; run the final comprehensive cross-component benchmark only after all planned components/optimizations are complete.
7. Keep the allocator preload shim experimental, opt-in, uninstalled and never auto-injected. Do not replace system glibc or the system dynamic linker.
