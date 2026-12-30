# Velocity Engine — Project Specification (Source of Truth)

Modular, low-overhead Linux gaming diagnostics and optimization framework.

## Goals
- General-purpose Linux gaming performance analysis and safe, measurable optimization.
- CPU utilization/scheduling/bottleneck diagnostics; memory allocation/pressure/paging analysis.
- GPU telemetry and driver detection (Intel/AMD/NVIDIA; i915/xe, amdgpu, NVIDIA).
- Vulkan and OpenGL instrumentation; CPU/GPU synchronization, frame-time and latency diagnostics.
- Native Linux, Steam, Proton, Wine (DXVK/VKD3D-Proton) compatibility.
- Low-overhead telemetry/benchmarking; optional reversible userspace optimizations.
- Prioritize stable frametimes, low latency, compatibility, minimal overhead over max FPS.

## Non-negotiable Rules
- Diagnostics-only default; optimizations opt-in, independently configurable.
- No FPS limiter, forced V-Sync, artificial delays, fake timing.
- No blind clock/governor/affinity/scheduler manipulation; no automatic kernel/system-wide changes.
- No global loader mods or library replacement; no unsafe API interception or anti-cheat bypass.
- No kernel modules/patches; no automatic allocator replacement; no root requirement; no network telemetry by default.
- No placebo tweaks or unsupported claims. Every optimization: purpose, compatibility, rollback, benchmark evidence.
- Report limitations rather than faking functionality.

## Native Optimization Library Roadmap

The long-term target is a set of native, user-space optimization libraries for Memory, CPU and GPU. Each component must remain independently buildable, testable and opt-in, with an explicit ABI and workload-specific evidence.

- **Memory:** `libvelocityalloc.so` exists as a standalone allocator prototype (C ABI v2), developed through Phase 20. It remains experimental and is not the process-wide allocator. Phase 21 starts with profiling and design; no new optimization is accepted without measured evidence and correctness/lifetime tests.
- **CPU:** a dedicated native CPU optimization shared library is planned, but does not exist in the current build. The existing CPU core sources implement diagnostics, not that optimization library.
- **GPU:** a dedicated native GPU optimization shared library is planned, but does not exist in the current build. The existing GPU core and Vulkan layer provide telemetry/instrumentation, not that optimization library.

Do not replace glibc, the system allocator or the dynamic linker. Do not automatically preload or inject these components into applications. Benchmark each library against relevant baselines for its own workloads, report variance and regressions, and preserve compatibility. During development, benchmarks are diagnostic/regression gates; the final comprehensive cross-component benchmark is deferred until all planned libraries and optimizations are complete. Real Proton game-performance validation is also deferred until the Memory, CPU and GPU components are implemented and validated.

## Portability
Runtime capability detection. Modular backends: Intel/AMD/NVIDIA GPUs, i915/xe/amdgpu/NVIDIA drivers, ANV/RADV/NVIDIA Vulkan, GLX/EGL, native/Steam/Proton/Wine/DXVK/VKD3D-Proton. Multiple CPU architectures where APIs/toolchains permit. Missing capabilities must not break the framework.

## Technology
C11/C17 low-level interfaces; C++20 core; CMake + Ninja; Linux/POSIX; ELF/dynamic linking; Vulkan Loader/Layer APIs; GLX/EGL; optional libdrm/NVML. Minimal dependencies. Safe ownership, RAII, thread safety, bounded resources, explicit error handling, maintainable modules.

## Architecture
- `libvelocity.so` — Runtime: init/config, CPU/memory diagnostics, telemetry, optional native instrumentation, per-process, minimal overhead.
- `libVkLayer_velocity.so` — Vulkan layer: loader negotiation, dispatch, instance/device lifecycle, queue submit/present instrumentation, acquire/fence/semaphore/pipeline diagnostics, safe chaining and lifetimes. Start observational.
- `libvelocityalloc.so` — standalone Velocity Memory allocator prototype (C11 ABI v2): size classes with O(1) mapping, single-owner seqlock per-thread caches (cap 16/class) with verify stop/retry strict scan and per-thread folded stats, contention-adaptive miss pacing, remote-free overflow batching with safe TLS-cache token hint, 64-byte-padded class spinlocks, 64-block slab sizing for <=4096 B payload classes (8 blocks above; 64 KiB floor), mmap slabs/large spans, O(1) idle-slab munmap reclamation (no partial-slab madvise decommit), versioned snapshot/verification APIs, stats, tests/TSan/benchmarks (schema 6 additive scaling/efficiency/contention plus steady-state and allocator-free harness-control workloads). Phase 20 accepted the seqlock caches, verify stop/retry, adaptive miss pacing, validation-only refactor, unconditional `outstanding` decrement and slab burst sizing; ABI v2 and cache/ownership/reclamation/shim semantics are unchanged. Opt-in and not linked into the runtime or interposing system malloc during prototype stage.
- OpenGL integration — optional GLX/EGL instrumentation, context/swap-call diagnostics, safe symbol resolution and recursion protection.
- `velocity` CLI — `doctor`, `inspect`, `status`, `monitor`, `report`, `benchmark`, `profile list`, `profile show`, `config show`, `config validate`.
- `velocity-monitor` — optional low-resource real-time monitoring.

## Diagnostics
- CPU: topology, utilization, per-thread activity, migrations, context switches, scheduling delays, CPU pressure (PSI), frequency, perf counters where permitted.
- Memory: RSS, virtual memory, page faults, allocation activity where observable, pressure, NUMA, mappings, allocator contention, THP. Benchmark glibc malloc, jemalloc, mimalloc, tcmalloc where practical; never replace allocator automatically.
- GPU: optional Intel/AMD/NVIDIA telemetry backends; only genuinely available metrics; clearly mark unavailable metrics; never fabricate values or manipulate clocks.
- Frame-time/latency: intervals, P50/P90/P95/P99/P99.9, 1%/0.1% lows, CPU submission time, GPU execution time when reliably measurable, presentation duration, sync waits/stalls, scheduling/allocation delays. Distinguish CPU submission, GPU execution, presentation, displayed-frame timing, input-to-photon latency. Never claim unobservable metrics.

## Instrumentation & Compatibility
- ELF interposition / LD_PRELOAD only where justified. Safe `dlsym(RTLD_NEXT, ...)`, recursion protection, thread safety, correct resolution, bounded buffers, no blocking in rendering hooks, explicit per-process activation.
- Document what Vulkan/OpenGL can and cannot observe for Proton/DirectX. Never patch/replace Proton/Wine/DXVK/VKD3D-Proton.

## Optimization Engine
Profiles: `diagnostics` (default), `balanced`, `low-latency`, `gaming`, `custom`. Initially optimize internal overhead/redundant queries/allocations/blocking/telemetry efficiency. No automatic system changes. Every optimization independently switchable, reversible, tested, benchmarked.

## Benchmarking & Testing
Compare: baseline app, diagnostics enabled, individual optional features. Measure CPU/memory overhead, instrumentation cost, reliability, frame-time impact where observable. Repeated controlled measurements; record sample counts, conditions, variance, limitations.
Required tests: unit/integration, Vulkan layer smoke, OpenGL where available, LD_PRELOAD safety, thread-safety/stress, regression, install/removal. Hardware tests optional with fixtures. Never hide failures or present mocks as real implementations.

## Configuration & Installation
User paths: `~/.config/velocity-engine/`, `~/.local/state/velocity-engine/`, `~/.local/share/velocity-engine/`. Validated config, per-subsystem controls, GPU backend selection, telemetry settings, per-application profiles, output preferences. User-local install default. Build/install/uninstall/per-game/diagnostics/troubleshooting docs. Uninstall only installed files.

## Workflow Phases
1. Environment inspection and architecture.
2. Build system, core library, configuration, logging, CLI, tests.
3. CPU diagnostics.
4. Memory diagnostics.
5. Native runtime and ELF instrumentation.
6. Vulkan layer.
7. GPU backends.
8. OpenGL and Proton compatibility.
9. Frame-time and latency analysis.
10. Opt-in optimization engine.
11. CLI, monitoring, reports.
12. Full validation and release preparation.

## Definition of Done
Implementation exists, builds, passes relevant tests, documents limitations, verified behavior.
