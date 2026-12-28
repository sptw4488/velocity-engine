# Velocity Engine 0.2.0-rc1 — Release Notes

## Summary
Release candidate of the modular Linux gaming diagnostics framework.
Diagnostics-only by default; no system changes, no root, no network telemetry.
Every optimization is opt-in and reversible.

## Highlights
- Real-host validation on x86_64 Linux (Intel iGPU): real GLX and EGL preload tests,
  real headless Vulkan swapchain test under the layer, Proton/Wine env preservation test.
- Thread-level perf counters opt-in; permission denials reported, never fabricated.
- 28-test suite with CTest labels separating unit/fixture/mock/real/packaging/perf.
- CI: GCC/Clang with `-Werror`, ASan/UBSan, LSan (core/CLI), Debian/Ubuntu/Fedora builds.

## Build & Install
```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./scripts/install.sh            # user-local ~/.local
./scripts/uninstall.sh          # removes only manifest-listed files
```
Rollback = reinstall previous build; user config and reports under XDG paths are preserved.

## Validation Status
Validated on this host: GLX/EGL Mesa, Vulkan loader 1.4.370 + Intel ANV, perf self/thread
software counters, install/uninstall lifecycle, ASan/UBSan/LSan scoped tests.
Pending (not claimed): AMD/NVIDIA hardware and drivers, real Proton+DXVK/VKD3D-Proton
game title, non-x86_64 architectures, GPU execution/display/input-to-photon timing.

## Distribution artifacts
- Source archive: `velocity-engine-0.2.0-rc1-source.tar.gz` (clean extract builds with
  Release, `-Werror`, and ASan/UBSan; 28/28 tests pass in each).
- User-local binary package: `velocity-engine-0.2.0-rc1-linux-x86_64.tar.gz` (extract into
  `~/.local` with `--strip-components=1`; relocatable Vulkan layer manifest verified).
- Checksums: `dist/SHA256SUMS`.

## Known Limitations
See `KNOWN_ISSUES.md`. Highlights: CPU-side presented timestamps only, preload reports
flush at normal exit, third-party `libVkLayer_pacer.so` leaks under Vulkan LSan,
benchmark variance on non-isolated hosts.
