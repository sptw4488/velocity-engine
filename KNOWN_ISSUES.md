# Known Issues / Limitations

## Validated on the project host (x86_64 Linux, Intel iGPU)
- Real GLX (`glx_smoke`) and EGL (`egl_smoke`) preload instrumentation using Mesa.
- Real Vulkan loader 1.4.370 + Intel ANV, including headless swapchain frame loop.
- Thread-level perf software counters available on this host (`perf_event_paranoid=2`).

## Pending hardware / environment validation (not claimed)
- No AMD GPU: amdgpu sysfs/hwmon telemetry only fixture-tested.
- No NVIDIA GPU: NVML backend and NVIDIA Vulkan driver untested; fallback tested.
- No real Proton+DXVK/VKD3D-Proton game title was run. Proton Experimental and bundled
  DXVK/VKD3D binaries are present, and Proton-like environment preservation was tested with
  a real Vulkan process. Direct3D calls before translation are not observed or claimed.
- Other CPU architectures are not built/validated.

## Measurement limitations
- CPU migrations are observed only when a thread's last-CPU field differs between samples.
- Per-thread perf counters are opt-in (`--perf-threads`); opening one counter set per thread
  may fail under stricter permissions and is then reported `unavailable` per thread.
- Vulkan present intervals are CPU present-call timestamps; fence/idle waits are CPU-side
  blocked durations. GPU execution and displayed-frame timing are not observed.
- Preload reports are flushed at normal process exit (`atexit`); termination by signal
  does not flush a report.
- OpenGL reports contain swap intervals, not GPU or display timing.
- Allocator contention is not observable via portable procfs interfaces.
- Benchmarks are on a non-isolated desktop; long-run stability was measured over
  3000-iteration sampling runs, not multi-hour soak tests.

## Phase 12 audit notes
- Vulkan present-interval statistics are global across queues; multiple queues interleave
  timestamps and are not separated per queue.
- Layer/GL reports flush only at normal process exit; signals do not flush a report.
- LeakSanitizer with `detect_leaks=1` passes core/CLI tests but Vulkan smoke tests report a
  leak inside the third-party system layer `libVkLayer_pacer.so` (not Velocity Engine).
- CMake package export config is not provided; consumers use installed headers and link
  `libvelocity.so` directly. Installation is plain user-prefix files + Vulkan layer manifest.

## Platform behavior
- PSI (`/proc/pressure/*`) unavailable on the host; reported unavailable.
- Tested iGPU exposes no `gt/*`/`hwmon` sysfs telemetry; GPU metric values unavailable.
- ASan/UBSan builds require `ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0` for
  LD_PRELOAD tests; CI sets this for the sanitizer job.

## CLI behavior
- `velocity report` always emits JSON.
- `velocity frames` consumes JSON traces produced by instrumentation or CSV
  (`category,duration_ns`); it does not capture traces itself.
