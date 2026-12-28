# Technical Decisions

## TD-001 Layering
`libvelocity_core` (static C++20) holds reusable diagnostics/config/telemetry logic. `libvelocity.so` provides stable C ABI runtime + optional preload instrumentation. `velocity` CLI and `velocity-monitor` link the core. `libVkLayer_velocity.so` is separate and depends only on the Vulkan loader headers. Reasoning: independently testable, no forced linkage of layer into CLI.

## TD-002 Dependencies
No third-party dependency for foundation. Linux procfs/sysfs used directly; libdrm/Vulkan/GL headers remain optional detection targets. Stable JSON output is hand-written to avoid an extra dependency at foundation stage.

## TD-003 Configuration
INI-style `key = value` file at `~/.config/velocity-engine/velocity.conf`, with embedded defaults and strict validation of known keys/enums. Unknown keys produce validation errors rather than silent acceptance. Per-application profiles in `profiles/<app>.conf`.

## TD-004 Diagnostics default
All telemetry/instrumentation disabled unless explicitly enabled. Profile `diagnostics` requires no system changes and is default.

## TD-005 Error handling
C++ core uses explicit `Status`/`Result`-style returns and `std::optional` where appropriate; no exceptions across C ABI. Missing capability reported as `unavailable` with reason string rather than failing the whole command.

## TD-006 Paths
- Config: `$XDG_CONFIG_HOME` or `~/.config/velocity-engine`
- State: `$XDG_STATE_HOME` or `~/.local/state/velocity-engine`
- Data: `$XDG_DATA_HOME` or `~/.local/share/velocity-engine`
No writes outside these paths (plus explicit output paths requested by user).

## TD-007 Preload instrumentation safety
GLX/EGL hooks live in `libvelocity.so`, activate only when `VELOCITY_GL_INSTRUMENT=1`,
resolve real symbols with `dlsym(RTLD_NEXT)`, use a thread-local recursion guard, write
timestamps into a bounded atomic ring buffer, and write JSON only at process exit.

## TD-008 Vulkan layer chaining and visibility
Layer uses loader interface v2, advances `VkLayerInstanceLink`/`VkLayerDeviceLink` chains,
maps instance/device/queue handles to next-layer dispatch pointers, and marks exported
entry points `visibility("protected")` to prevent ELF preemption by libvulkan (verified by
fixing a loader recursion crash).

## TD-009 Honest telemetry
GPU and frame-time metrics are only emitted when read from real interfaces. Missing sysfs/NVML
or unobserved GPU execution/display timing are reported as unavailable/null with reasons.

## TD-010 Memory and allocator benchmark isolation
Allocator comparison runs a separate `velocity-alloc-bench` child per allocator with
`LD_PRELOAD`; no application process allocator is replaced.

## TD-011 Internal optimizations
Optimizations are user-space CPU collection switches only, off by default, reversible through
config, and benchmarked with interleaved diagnostics-vs-optimized sampling.

## TD-012 Per-thread perf counters
Optional per-thread `perf_event_open` software counters are opened per TID on first observation
and closed when the TID disappears. Process-wide counters remain independent. Denied counters
are reported `unavailable` with reasons; feature is opt-in via `--perf-threads`.

## TD-013 Evidence-based test categories
CTest labels and `docs/TESTING.md` separate unit, fixture, mock, real graphics, Vulkan,
compatibility, packaging, and perf tests. Hardware-dependent tests exit 77 when unavailable.
AMD/NVIDIA/Proton-game validation is explicitly pending rather than simulated as real.

## TD-014 Packaging lifecycle
Installation is user-prefix based; uninstall removes only manifest-listed files. User config
and report directories (XDG) are outside the install manifest and are verified preserved.

## TD-015 Velocity Memory standalone allocator prototype
The allocator is a separate C11 target (`libvelocityalloc.so`) with its own C ABI header and
tests, not linked into `libvelocity.so` and not interposing libc malloc. It uses size classes,
thread-local caches, mmap-backed slabs/large spans, explicit overflow/alignment checks and
atomic stats. Interposition/global replacement remains prohibited until the standalone
module is robust and opt-in per-process evaluation is explicitly configured and measured.
