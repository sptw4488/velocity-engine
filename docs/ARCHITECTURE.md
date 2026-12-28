# Architecture

```
include/velocity/       Public headers (C++20 core + C ABI runtime.h)
src/core/               Config, logging, platform, CPU, process CPU, memory,
                        GPU/telemetry, frame stats, frame trace, profiles, JSON, monitor
src/runtime/            libvelocity.so: C ABI runtime + opt-in GLX/EGL preload hooks
src/layer/              libVkLayer_velocity.so: Vulkan observational layer
src/cli/                velocity CLI
src/monitor/            velocity-monitor
src/bench/              velocity-alloc-bench helper
tests/                  Unit, CLI, preload, Vulkan layer, launch, install/uninstall tests
scripts/                install/uninstall, velocity-launch, benchmark.py
config/                 Example user configuration
docs/                   ARCHITECTURE.md, COMPATIBILITY.md
```

## Runtime flow
1. CLI loads user config (defaults: diagnostics profile, no system changes).
2. Core modules query procfs/sysfs; optional interfaces are probed and reported as unavailable
   with reasons when absent.
3. Text/JSON output is rendered; no files written except explicit report/benchmark outputs.
4. Optional instrumentation is activated only per process:
   - OpenGL: `LD_PRELOAD=libvelocity.so` + `VELOCITY_GL_INSTRUMENT=1`; hooks resolve real
     symbols via `dlsym(RTLD_NEXT)`, protect against recursion, store bounded lock-free
     intervals, write JSON at exit.
   - Vulkan: loader layer with `VkNegotiateLayerInterfaceVersion` v2 and `VK_LAYER_LINK_INFO`
     chaining; per-instance/device dispatch maps under shared mutexes; observational-only
     counters and bounded present intervals.
5. `velocity frames` analyzes generated JSON or CSV traces with explicit category separation.

## Optimization model
All switches are user-space config booleans, off by default in diagnostics, individually
reversible:
- `low_overhead_collector`: skips optional per-sample cpufreq/pressure queries.
- `cache_static_queries`: caches static topology/frequency limits.
No system settings, clocks, governors, affinity, schedulers, loaders, or allocators are modified.

## Error handling
Missing capabilities produce `unavailable` fields/reasons rather than failures. C ABI uses
integer status codes; C++ core uses explicit `Status`/optionals.
