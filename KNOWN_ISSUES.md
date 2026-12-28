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

## Velocity Memory prototype (Unreleased)
- `libvelocityalloc.so` is standalone and opt-in: it does not interpose `malloc`/`free`, is
  not linked into `libvelocity.so` or the CLI, and no application or test process uses it as
  its global allocator.
- Slabs are mapped per size class and never unmapped during process lifetime; freed blocks
  return to per-thread/global free lists only. Large mappings are unmapped on free, but
  shrinking a large realloc in place does not release tail pages.
- `velocity_alloc_usable_size()` returns requested bytes for over-aligned allocations and
  class capacity for normal small/large allocations. `realloc` preserves alignment when grown.
- Over-aligned allocations consume an internal raw allocation (rounded up), so their RSS is
  higher than requested; single global per-class overflow locks are used on cache miss/overflow.
- Double-free/invalid-free detection relies on header magic; it is not a substitute for
  sanitizers and cannot validate arbitrary/unmapped pointers.
- `velocity-allocator-bench` is a non-isolated host microbenchmark; timing includes
  `clock_gettime` overhead (~28–29 ns P50 here). Results are not application performance
  claims or allocator superiority evidence.
- No config/CLI switch exists yet to select Velocity Memory for an application; next work is
  slab reclaim/verification APIs and further optimization modules before considering any
  isolated opt-in preload shim.

## Platform behavior
- PSI (`/proc/pressure/*`) unavailable on the host; reported unavailable.
- Tested iGPU exposes no `gt/*`/`hwmon` sysfs telemetry; GPU metric values unavailable.
- ASan/UBSan builds require `ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0` for
  LD_PRELOAD tests; CI sets this for the sanitizer job. The scoped LSan step excludes the
  three Vulkan/Proton smoke tests due to third-party `libVkLayer_pacer.so`.
- On dash (`/bin/sh` on Ubuntu/Debian), `VAR=... shell_function ...` exports `VAR` into all
  children spawned by the function. `tests/test_real_gl.sh` therefore scopes `LD_PRELOAD`
  through `env` at the smoke executable; `real_gl_preload_env_isolation` guards this.

## CLI behavior
- `velocity report` always emits JSON.
- `velocity frames` consumes JSON traces produced by instrumentation or CSV
  (`category,duration_ns`); it does not capture traces itself.
