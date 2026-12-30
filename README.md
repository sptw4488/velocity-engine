# Velocity Engine

Building a high-performance native Linux gaming optimization and diagnostics framework. Current focus: a standalone Memory allocator; native CPU/GPU optimization libraries are planned. Built with C17/C++20, Vulkan, OpenGL and Proton integration.
**Diagnostics-only by default.** No system-wide changes, no root required, no network telemetry.

Status: **0.2.0-rc2**. Phases 0–20 delivered; Phase 21 is in preparation (profiling/design gate not yet executed). 37/37 tests pass in Release, `-Werror`, GCC and Clang builds, and ASan/UBSan builds on the test host; the scoped LSan core/CLI subset passes 34/34, Clang TSan passes `alloc_unit`, `alloc_bench_smoke`, `alloc_bench_glibc_smoke` and `alloc_bench_steady_smoke` (4/4), and the optional experimental shim build (`-DVELOCITY_BUILD_MEMORY_SHIM=ON`) adds a self-test and passes 38/38.
Real GLX/EGL, headless Vulkan swapchain, and Proton-environment tests are included; unavailable hardware is explicitly listed as pending.
A standalone opt-in **Velocity Memory** allocator prototype (`libvelocityalloc.so`) is included for evaluation and benchmarking, with per-thread stats, single-owner seqlock TLS caches, contention-adaptive miss pacing, remote-free overflow batching with padded class spinlocks, burst-friendly slab sizing, safe idle-slab reclamation, a versioned snapshot/verification ABI (verify stop/retry strict metadata scan), repeated-run scaling/contention and sustained steady-state benchmarks, and explicitly opt-in isolated child-process evaluation (`velocity memory-eval`). It does **not** replace the system allocator, and its experimental preload shim is never installed or injected automatically.

## Current development status

**Project stage:** 0.2.0-rc2. Phases 0–20 are delivered. The current implementation is a validated Linux diagnostics/observability framework plus an experimental standalone Memory allocator prototype. The project is not yet a complete native gaming optimization suite.

### What exists today

- **Diagnostics and instrumentation:** CPU and memory diagnostics, GPU/driver telemetry, observational Vulkan layer, opt-in GLX/EGL instrumentation, frame-trace analysis, CLI/monitoring and Proton environment-preserving launch support.
- **Velocity Memory:** `libvelocityalloc.so`, a standalone C ABI v2 allocator prototype. Phase 20 completed its latest deep optimization and validation work: owner-seqlock TLS caches, verify stop/retry, contention-adaptive miss pacing, slab sizing changes, extensive correctness/sanitizer coverage and repeated schema-6 benchmarks.
- **Safety boundary:** Velocity Memory is not the system allocator, is not wired into game processes and does not replace glibc. The separate preload shim remains experimental, opt-in, uninstalled and never injected automatically.
- **Validation scope:** The recorded release-candidate validation is on x86_64 Linux with Intel/Mesa/ANV. AMD/NVIDIA hardware and real Proton game-performance validation remain pending.

### What is being developed next

| Phase | Work | Current state |
|---|---|---|
| 21 | Profile the unchanged Phase 20 allocator, establish at least 10 interleaved A/A repetitions, collect available `perf` / `perf c2c` / lock-contention evidence, then select at most two measured bottlenecks and design a safe change | Preparation; profiling has not yet run |
| 22 | Implement only an evidence-backed Memory design; preserve ABI v2, ownership, TLS cache cap 16, destructor/flush behavior, snapshot/verify, slab reclamation and shim delegation | Planned; depends on Phase 21 |
| 23 | Develop a separate native CPU optimization library with its own ABI, tests and workload-specific benchmarks | Planned; not present in the current build |
| 24 | Develop a separate native GPU optimization library with its own ABI, driver-aware tests and workload-specific benchmarks | Planned; not present in the current build |
| 25 | Validate the completed components together, test real games through Proton/Vulkan, and run the final comprehensive cross-component benchmark | Deferred until Phases 22–24 are complete |

**Important distinction:** the existing CPU/GPU code provides diagnostics, telemetry and instrumentation; it is not yet the planned native CPU/GPU optimization libraries. Phase 21 is profiling/design only, not an implementation phase. No game FPS uplift has been measured or is claimed. Component-level benchmarks during development are for diagnosis and regression checks; the final comprehensive benchmark comes after all planned components and optimizations are complete.

## Build

Requirements: CMake >= 3.20, Ninja, C++20 compiler, POSIX/Linux headers, libdl.
Optional: Vulkan headers/loader (layer build/tests), GLX/EGL headers, libdrm, NVML.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Allocator ThreadSanitizer build:
```sh
cmake -S . -B build-tsan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DVELOCITY_ENABLE_TSAN=ON -DVELOCITY_ENABLE_WERROR=ON -DVELOCITY_BUILD_VULKAN_LAYER=OFF
cmake --build build-tsan --target test_alloc velocity-allocator-bench
TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1 \
  ctest --test-dir build-tsan --output-on-failure \
  -R '^(alloc_unit|alloc_bench_smoke|alloc_bench_glibc_smoke|alloc_bench_steady_smoke)$'
```

Targets:
- `velocity` — CLI
- `velocity-monitor` — real-time monitor (`--json` for JSON lines)
- `velocity-alloc-bench` — isolated allocator benchmark helper (child-process LD_PRELOAD comparison)
- `velocity-allocator-bench` — warm-up/repeated-run latency, throughput, multithread scaling/efficiency, contention workloads, time-bounded steady-state workloads, allocator-free harness controls, fragmentation, RSS and slab-reclamation benchmark (schema 6; velocity/glibc plus optional jemalloc/tcmalloc/tcmalloc-minimal/mimalloc; `--probe` for isolated availability checks; see `BENCHMARK_RESULTS.md` for Phase 17–20 measurements and design notes)
- `libvelocityalloc.so` — standalone Velocity Memory allocator prototype (C11 ABI v2; opt-in, no interposition)
- optional `libvelocityalloc_shim.so` — experimental `LD_PRELOAD` shim built only with `VELOCITY_BUILD_MEMORY_SHIM=ON`; never installed or auto-loaded
- `libvelocity.so` — runtime C ABI + opt-in GLX/EGL swap instrumentation
- `libVkLayer_velocity.so` — observational Vulkan layer
- `velocity-alloc-bench`, `velocity-allocator-bench`, and `libvelocity_core.a`

## Install / Uninstall (user-local)

```sh
./scripts/install.sh                 # installs to ~/.local
./scripts/uninstall.sh               # removes only manifest-listed files
```
Installs `velocity`, `velocity-monitor`, `velocity-alloc-bench`, `velocity-allocator-bench`,
`velocity-launch`, `libvelocity.so`, `libvelocityalloc.so`, `libVkLayer_velocity.so`,
headers, Vulkan layer manifest, and config example.
Use `PREFIX=/path ./scripts/install.sh` for another prefix.

## Usage

```sh
velocity doctor                     # capability/environment report
velocity inspect                    # CPU/memory/GPU topology + capabilities
velocity status                     # current process/system snapshot
velocity monitor --count 5          # live monitor (add --json for JSON lines)
velocity --json report              # machine-readable JSON snapshot
velocity cpu [--pid PID] [--perf-threads]  # per-thread CPU diagnostics, delays, migrations
velocity memory [--pid PID]         # smaps_rollup, mappings, pressure, THP/NUMA
velocity memory-eval status         # allocator availability/config/evaluation status
velocity memory-eval run --velocity-memory --eval-allocators glibc,velocity,jemalloc,tcmalloc,tcmalloc-minimal \
  --operations 300000 --frag-blocks 8192 --runs 3 --threads 1,2,4,8 --timeout 120
velocity gpu                        # GPU detection + telemetry backends
velocity frames <trace>             # frame-time/latency analysis (CSV/JSON)
velocity benchmark --iterations 100 # internal collection overhead
velocity benchmark --allocators     # isolated glibc/tcmalloc/jemalloc/mimalloc comparison
velocity benchmark --compare-optimizations  # diagnostics vs low-overhead collection
velocity benchmark --modes          # off vs diagnostics vs opt-in optimized overhead
velocity profile list|show <name>
velocity config show|validate
```

### Per-game launch (opt-in instrumentation)

```sh
velocity-launch --vulkan --opengl -- <game or %command%>
# or diagnostics only:
velocity-launch -- <command>
```

- Vulkan layer activation is explicit per process via `VK_INSTANCE_LAYERS`/`VK_LAYER_PATH`.
- OpenGL preload requires `VELOCITY_GL_INSTRUMENT=1` and writes only when
  `VELOCITY_GL_OUTPUT` is set. `velocity-launch` configures both safely.
- Reports go to `~/.local/state/velocity-engine/runs/<timestamp>/`.
- See `docs/COMPATIBILITY.md` for Steam/Proton/Wine/DXVK/VKD3D-Proton observability.

### Benchmark harness

```sh
python3 scripts/benchmark.py --repeats 3 --iterations 100 --allocators
# Velocity Memory prototype (standalone; compare in separate processes):
./build/velocity-allocator-bench --allocator velocity --operations 300000 --frag-blocks 8192 --json
./build/velocity-allocator-bench --allocator glibc --operations 300000 --frag-blocks 8192 --json
# Optional installed allocators (isolated processes; jemalloc uses explicit preload
# in the benchmark process only when dlopen fails due to initial-exec TLS):
./build/velocity-allocator-bench --allocator tcmalloc-minimal --json
LD_PRELOAD=libjemalloc.so.2 VELOCITY_BENCH_PRELOAD_ALLOCATOR=jemalloc \
  ./build/velocity-allocator-bench --allocator jemalloc --json
```
The benchmark defaults to 3 repeated runs with warm-up and `--threads 1,2,4,8`; CLI options
(`--runs`, `--warmup`, `--allocator`, `--operations`, `--frag-blocks`, `--threads LIST`,
`--probe`, `--steady-ms`, `--steady-warmup-ms`, `--steady-threads`, `--steady-workloads`,
`--control-ms`, `--json`) are documented at the top of `src/alloc/allocator_bench.c`.
Schema 6 is an additive extension over schema 5: it preserves all schema-5 fields,
workloads and seeds and always emits additive `steady_state` and `harness_control` objects
(disabled/empty by default). `--steady-ms` enables nine time-bounded workloads with
warm-up and sustained measurement; `--control-ms` runs four allocator-free controls that
bound coordination cost but are never subtracted (`auto_subtracted: false`). Schema 6 also
retains schema-5 contention workloads (`hot_small_class`, `cross_thread_free`,
`hot_small_classes`, `batched_handoff`, `remote_free_exchange`, `thread_churn`),
`scaling_efficiency`, and `partial_decommit_supported`/`partial_decommit_bytes` reclamation
fields (partial-slab page decommit is not implemented because embedded metadata/inline
free-list links/TLS headers make page-level decommit unsafe; idle slabs are still
`munmap`ed in O(1)). Steady timings are microbenchmarks on a non-isolated host, not
application/frame-time claims.

### Isolated memory evaluation (opt-in)
`velocity memory-eval status|run` evaluates allocators only in separate child processes and
never changes the CLI or application process allocator. Velocity Memory is disabled by
default; enable it explicitly per config (`[memory_evaluation] velocity_memory = true`) or
per invocation (`--velocity-memory`, or disable with `--no-velocity-memory`). The CLI
sanitizes the child environment (does not forward inherited `LD_PRELOAD`, `LD_LIBRARY_PATH`
or `VELOCITY_BENCH_*`), validates absolute ELF `ET_DYN` library paths before isolated
preloads, uses fork/execve without a shell, enforces per-child timeouts with process-group
termination, bounds output capture and always reaps children. See `docs/ARCHITECTURE.md`
and `TECHNICAL_DECISIONS.md` (TD-018/TD-019) for isolation and shim details.

## Implemented diagnostics

- **CPU**: topology, utilization, load, cpufreq (when exposed), PSI (when available),
  per-thread activity/migrations/run delay/context switches, optional perf software counters.
- **Memory**: system RAM/swap/PSI/THP/NUMA; per-process PSS/RSS/shared/private/swap/THP
  and mapping categories; allocator microbenchmark in isolated children.
- **GPU**: DRM device/driver/backend detection; real sysfs metrics for i915/xe and amdgpu;
  NVML via dlopen for NVIDIA; unavailable metrics explicitly marked.
- **Vulkan layer**: loader negotiation/chaining, submission/present/acquire/swapchain/
  semaphore/fence/pipeline/shader counters, fence/idle CPU wait timing, present interval stats.
- **OpenGL**: opt-in GLX/EGL swap interval capture with bounded telemetry.
- **Frame analysis**: P50/P90/P95/P99/P99.9, 1%/0.1% lows, separate submission/presentation/
  GPU/waits only when present in trace.
- **Optimizations (opt-in, reversible)**: low-overhead CPU collection and static query
  caching. Default diagnostics profile leaves them off and makes no system changes.
- **Isolated memory evaluation**: `velocity memory-eval status|run` reports allocator
  availability/configuration/shims, then benchmarks glibc, optional production allocators
  (jemalloc via isolated preload child; tcmalloc/tcmalloc-minimal/mimalloc via validated
  helper dlopen) and explicitly enabled Velocity Memory in separate child processes with
  P50/P95/P99 latency, throughput, multithread scaling, RSS, usable-overhead fragmentation
  and slab reclamation.
- **Velocity Memory (prototype)**: standalone C11 allocator library with size classes,
  single-owner seqlock per-thread caches (cap 16/class), contention-adaptive miss pacing,
  remote-free overflow batching with padded class spinlocks, 64-block slab sizing for
  <=4096 B payload classes (8 blocks above; 64 KiB floor), mmap-backed slabs/large
  allocations, alignment/overflow checks, realloc with alignment preservation,
  double-free detection, atomic counters/gauges, O(1) `munmap` reclamation of completely
  idle slabs, thread-cache flushing, and versioned thread-safe snapshot/verification APIs
  (`velocity_alloc_snapshot_get`, `velocity_alloc_verify` with stop/retry strict metadata
  scan, `velocity_alloc_flush_thread_cache`). Available as `libvelocityalloc.so`; not linked
  into the runtime, not used as the global allocator, and not a drop-in `malloc` replacement.
  An experimental, separate opt-in `LD_PRELOAD` shim target exists for isolated evaluation
  only; it is never installed or auto-injected.

## Supported vs untested hardware

| Area | Validated on this host | Pending (not claimed) |
|---|---|---|
| CPU x86_64 | Intel i5-1145G7 topology, utilization, run delay, perf self/thread SW counters | Other CPU architectures |
| GPU telemetry | Intel i915 detection (no sysfs metrics exposed on host) | AMD amdgpu, NVIDIA NVML (fixture/fallback only) |
| OpenGL | Real GLX + EGL Mesa apps under LD_PRELOAD | Real game titles |
| Vulkan | Loader 1.4.370 + Intel ANV headless swapchain | AMD/NVIDIA Vulkan drivers, real game swapchains |
| Compatibility | Proton env preservation with real Vulkan process | Proton + DXVK/VKD3D-Proton game title |

## Runtime dependencies

- Linux x86_64, glibc, libstdc++, libm, libgcc_s (no root required).
- Optional and detected at runtime: Vulkan loader/driver, libdrm, GLX/EGL, NVML, Mesa.
- Build requires CMake >= 3.20, Ninja, C++20 compiler, POSIX headers, libdl.
- No license file is included yet. The repository is public without an explicit license
  (default copyright applies); the project owner still needs to choose and add license terms.

## Honest limitations (current)

- GPU execution time, displayed-frame timing, and input-to-photon latency are not observed
  and are never claimed.
- Vulkan layer validated on Intel ANV only; AMD/NVIDIA hardware validation unavailable.
- Real OpenGL preload is validated with system Mesa GLX and EGL smoke apps (`glx_smoke`,
  `egl_smoke`), not real game titles.
- On the tested Intel host no i915 `gt/*`/`hwmon` telemetry exists; GPU metrics report unavailable.
- Velocity Memory is a prototype evaluated through direct API calls; it does not replace the
  process allocator and is not wired into applications. Slabs are reclaimed only when fully
  idle (no live blocks and no TLS-cached references; call `velocity_alloc_flush_thread_cache`
  or exit the owning thread); partially used slabs stay mapped and no partial-slab
  `madvise` decommit is implemented. Snapshot/verification inspect allocator metadata only
  and cannot safely validate arbitrary/unmapped pointers. Its benchmark is a local
  microbenchmark on a non-isolated host, not evidence of application or game performance
  gains. Phase 20 accepted owner-seqlock TLS caches, verify stop/retry, adaptive miss pacing
  and <=4096 B slab burst sizing: identical static schema-6 Profile A/B matrices showed
  standard summary +16.0–16.7% median, ordinary steady workloads +12.8–23.7% in every
  cell, and `class_cache_cycle` +25–644% depending on profile/threads, with full idle-slab
  reclamation unchanged (0 slabs/bytes/cached/retained after flush; 2,988 kB RSS after
  flush in Profile A). Contended 2T/4T MPMC/remote-exchange/P-C cells were near-neutral/
  mixed with high spread (up to 44.8%), 16T oversubscribed `thread_churn_sustained` was
  -1.7% in 2 reps, and larger-class slab sizing costs ~0.27–0.32 MB extra peak RSS in the
  2048-block fragmentation workload (usable overhead unchanged). All spreads, caveats,
  rejected candidates and harness-control limitations are documented in
  `BENCHMARK_RESULTS.md` and `TECHNICAL_DECISIONS.md` (TD-026).
- The experimental preload shim (`VELOCITY_BUILD_MEMORY_SHIM=ON`) interposes the malloc family
  only in an isolated child and tracks ownership through a shim-owned pointer table while
  delegating foreign frees to glibc `__libc_*`. It passes its own semantics/selftest
  (malloc/calloc/realloc/free/aligned, foreign pointers, early initialization, threads,
  cross-thread frees, verification and process teardown) but glibc paths that mix interposed
  and hidden allocation entry points are not handled; treat it as an experimental test target,
  not a general malloc replacement, and never inject it into normal game processes.
- No kernel modules, no clock/governor/affinity/scheduler changes, no automatic allocator
  replacement, no network telemetry.

## Testing
See `docs/TESTING.md` for evidence categories (unit/fixture/mock/real/packaging/perf)
and pending hardware validation. The `memory-eval`, config, isolation, shim and benchmark
regression tests are listed there. CI: `.github/workflows/ci.yml`.
The sanitizer job runs `ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0` for the
preload-safe suite and a scoped `detect_leaks=1` core/CLI run (three Vulkan/Proton tests
excluded for a leak in the third-party `libVkLayer_pacer.so`).

See `KNOWN_ISSUES.md` for the full list.
