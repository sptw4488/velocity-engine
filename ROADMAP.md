# Roadmap

| Phase | Scope | Status |
|-------|-------|--------|
| 0 | Environment inspection, architecture, docs, skills inventory | Done |
| 1 | Build system, core library, config, logging, CLI skeleton, tests | Done |
| 2 | CPU diagnostics (per-thread, migrations, perf optional) | Done |
| 3 | Memory diagnostics (smaps, maps, pressure, allocator benchmark) | Done |
| 4 | Native runtime + LD_PRELOAD GLX/EGL instrumentation | Done |
| 5 | Vulkan observational layer with loader negotiation/chaining | Done |
| 6 | GPU telemetry backends (i915/xe, amdgpu, NVML optional) | Done |
| 7 | OpenGL/Proton compatibility docs, detection, launcher | Done |
| 8 | Frame-time/latency trace analysis | Done |
| 9 | Opt-in optimization engine (internal overhead) + comparison bench | Done |
| 10 | JSON-lines monitoring, benchmark harness, reports | Done |
| 11 | Real-world validation: thread perf, real GL/Vulkan/Proton env tests, CI, packaging lifecycle, perf/stability | Done |
| 12 | Release candidate audit, security/reliability fixes, CI expansion, release docs | Done |
| 13 | Release & distribution: source/binary packages, clean builds, checksums, checklist | Done |
| 14 | Velocity Memory standalone allocator prototype: C ABI, size classes/TLS caches/mmap slabs, stress tests, latency/fragmentation/RSS benchmark, install/CMake/docs | Done (prototype) |
| 15 | Further optimization modules and allocator hardening: slab reclaim (idle-slab munmap), snapshot/verify ABI v2, benchmark schema v2, tests/docs | Done (hardening) |
| 16 | Isolated Memory Evaluation: config/CLI opt-in, sanitized child-process runner, isolated preload/helper evaluation, experimental opt-in shim + semantics tests, schema v3 scaling benchmark, benchmark matrix, docs | Done |
| 17 | Velocity Memory Performance: profile-driven TLS/stats/contention optimization (per-thread stats, O(1) class mapping, padded class locks, atomic headers), partial-slab `madvise` safety evaluation, extended allocator/flush/TLS-churn tests, schema v4 contention/scaling-efficiency benchmark, allocator TSan + shim CI jobs, docs | Done |
| 18 | Velocity Memory Cross-Thread Performance: remote-free overflow batching with safe TLS-cache token hint, 64-byte-padded class spinlock, retained Phase 17 semantics/ABI, A-alloc/B-free/MPMC/churn/reclamation tests, schema v5 contention workloads, profile A/B repeated benchmark matrix, docs | Done |
| 19 | Velocity Memory Steady-State Validation: schema v6 additive steady workloads + harness-only controls, reliable warm-up/sustained measurements, allocation-miss/multi-class/P-C/churn attribution, rejected deferred-`munmap` candidate, Phase 19 multi-class test + steady smoke/CI, final profile A/B + 16T matrix, docs | Done |
| 20 | Velocity Memory Allocator Deep Optimization: owner-seqlock TLS cache publication with verify stop/retry, contention-adaptive miss pacing, validation-only refactor, burst-friendly slab sizing for ≤4096 B payload classes, Phase 20 race/burst tests, full A/B/16T matrix + docs | Done |

| 21 | Velocity Memory profile-first investigation: capture the unchanged Phase 20 baseline, establish interleaved A/A repeatability (≥10 repetitions), profile lock/cache/remote-free paths, select at most two measured bottlenecks, and produce a design without implementation | Preparation; baseline profiling not yet run |
| 22 | Velocity Memory follow-through: implement only an accepted Phase 21 design; preserve ABI v2, cache ownership/cap-16 semantics, TLS destructor/flush, snapshot/verify, slab accounting/reclamation and shim delegation | Planned |
| 23 | Native CPU optimization library: separate opt-in shared library, explicit ABI, workload-specific benchmarks, correctness and compatibility validation | Planned |
| 24 | Native GPU optimization library: separate opt-in shared library, explicit ABI, hardware/driver-aware validation and workload-specific benchmarks | Planned |
| 25 | Cross-component validation and Proton/Vulkan real-game testing after Memory, CPU and GPU libraries are implemented and validated; final comprehensive benchmark | Deferred until Phases 22–24 are complete |

## Remaining / pending hardware validation (explicitly not claimed)
- AMD GPU telemetry (amdgpu) on real hardware.
- NVIDIA GPU telemetry (NVML) and NVIDIA Vulkan driver.
- Real Proton + DXVK / VKD3D-Proton game title validation.
- Non-x86_64 architecture builds.
- GPU execution timing / displayed-frame timing / input-to-photon latency (requires
  different instrumentation or external measurement).
