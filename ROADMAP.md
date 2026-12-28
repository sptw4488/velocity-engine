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

## Remaining / pending hardware validation (explicitly not claimed)
- AMD GPU telemetry (amdgpu) on real hardware.
- NVIDIA GPU telemetry (NVML) and NVIDIA Vulkan driver.
- Real Proton + DXVK / VKD3D-Proton game title validation.
- Non-x86_64 architecture builds.
- GPU execution timing / displayed-frame timing / input-to-photon latency (requires
  different instrumentation or external measurement).
