# Testing and Validation Categories

Velocity Engine separates test evidence into categories so unavailable hardware is
never presented as validated. Run subsets with CTest label filters.

| Category | Label | Meaning |
|---|---|---|
| Unit / fixture | `unit`, `fixture` | Parser, config, statistics and synthetic fixture tests (no hardware dependency). |
| CLI integration | `cli`, `integration` | Exercises built CLI commands and JSON output on the host. |
| Simulated instrumentation | `mock`, `preload` | Fake GLX provider injected via `LD_PRELOAD` to verify interposition safety; mock `xvfb-run` test verifies preload env does not leak into the display wrapper. |
| Allocator unit/stress | `unit`, `allocator` | Standalone Velocity Memory API tests: size classes, alignment, overflow, realloc, stats, slab reclamation/active-block preservation, cache overflow ownership, cross-thread/TLS flush, concurrent snapshot/verify, thread-churn verification, fragmentation edges and long multithreaded stress. |
| Real graphics | `real`, `graphics` | Real system GLX/EGL drivers and real Vulkan loader/Intel ANV. Skips (77) if unavailable. |
| Vulkan layer | `real`, `graphics`, `vulkan` | Headless Vulkan device and headless swapchain frame loop under the layer. |
| Compatibility | `real`, `compat` | Proton/Wine environment variable preservation with a real Vulkan process. |
| Packaging | `integration`, `packaging` | User-local install, reinstall, uninstall and data preservation. |
| Performance | `perf`, `allocator` | Overhead/stability benchmarks and standalone velocity-vs-glibc schema v2 benchmark smoke (warm-up/repeated runs, latency/throughput/fragmentation/RSS/reclamation; non-isolated host; variance recorded). |

## Commands

```sh
ctest --test-dir build --output-on-failure
ctest --test-dir build -L unit
ctest --test-dir build -L real
ctest --test-dir build -L packaging
ctest --test-dir build -L perf
ctest --test-dir build -L allocator
```

## Phase 15 allocator validation notes
- `alloc_unit` (`tests/test_alloc.c`) covers snapshot/verify ABI size/version checks, empty
  slab reclamation while preserving an active block, cache overflow (>16/class) ownership and
  flush accounting, cross-thread allocate/free with TLS flushing, concurrent snapshot/verify
  during allocation stress and short-lived thread churn, fragmentation/alignment/realloc
  edge cases, long multithreaded stress and stats gauge preservation.
- Local verification on the final tree: GCC Release/`-Werror`, GCC strict, Clang Release/
  `-Werror`, and ASan/UBSan each passed 32/32 tests; scoped LSan passed 29/29; Clang TSan on
  `src/alloc/alloc.c` + `tests/test_alloc.c` passed. Parallel CTest runs are protected from
  install/uninstall manifest races with `RESOURCE_LOCK install_manifest`.
- Benchmark smoke tests assert JSON output parses; full repeated-run comparisons are run
  manually in separate processes per allocator (`BENCHMARK_RESULTS.md`).

## Hardware pending validation (not tested on the project host)
- AMD GPU telemetry (amdgpu sysfs/hwmon) — fixture-tested only.
- NVIDIA GPU telemetry (NVML) — fallback/compile-tested only.
- NVIDIA/AMD Vulkan drivers — layer validated on Intel ANV only.
- Real Proton+DXVK/VKD3D-Proton game titles — environment preservation and Vulkan
  layer behavior validated; Direct3D call observation before translation is not claimed.
- Non-x86_64 architectures — not built/validated here.

## CI
`.github/workflows/ci.yml` builds and tests on x86_64 Linux (GCC and Clang),
with `-Werror`, plus an ASan/UBSan job and a scoped LSan core/CLI step.
Hardware-dependent tests exit with CTest skip code 77 when a device or display is unavailable.

CI run `52389917309` failed in the LSan step of `real_gl_preload`: under Ubuntu's dash,
`LD_PRELOAD=... run_with_display ...` exported the preload into `xvfb-run` and its cleanup
tools, causing `xvfb-run` exit 5 (masking the EGL skip code 77). `tests/test_real_gl.sh`
now runs `env LD_PRELOAD=... VELOCITY_GL_* smoke` so only the smoke executable is preloaded;
`real_gl_preload_env_isolation` uses a mock `xvfb-run` that fails if those variables leak
into the wrapper, and a mock smoke that requires them on the executable.

## Leak checking (Phase 12 evaluation)
- `ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=1` was run on the ASan/UBSan build.
- Core and CLI tests pass with LeakSanitizer active.
- Vulkan layer smoke tests report one 184-byte leak allocated by the system implicit layer
  `libVkLayer_pacer.so`, not by Velocity Engine. CI runs LSan on all tests except those three
  Vulkan/Proton smoke tests and documents this exclusion (29/29 selected tests on the current tree).
- The standard ASan/UBSan job uses `detect_leaks=0` for LD_PRELOAD safety; it is not presented
  as full leak validation. Allocator unit/stress tests run in both the ASan/UBSan and scoped
  LSan steps.
