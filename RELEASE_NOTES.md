# Velocity Engine 0.2.0-rc2 — Release Notes

## Summary
Second release candidate of the modular Linux gaming diagnostics framework.
Diagnostics-only by default; no system changes, no root, no network telemetry.
Every optimization is opt-in and reversible.

This candidate includes the post-RC1 CI portability fixes verified on GitHub Actions:
GCC/Clang `-Werror` builds, ASan/UBSan, scoped LSan, and Ubuntu/Debian/Fedora container builds.

## Distribution artifacts
- Source archive: `velocity-engine-0.2.0-rc2-source.tar.gz`
- User-local binary package: `velocity-engine-0.2.0-rc2-linux-x86_64.tar.gz`
- Checksums: `SHA256SUMS`
Packages are generated from the exact `v0.2.0-rc2` tag commit.

## Validation status
Validated on the project host (x86_64 Linux, Intel iGPU): real GLX and EGL preload tests,
real headless Vulkan swapchain test, Proton/Wine environment preservation, install/uninstall
lifecycle, ASan/UBSan, LSan core/CLI, and all GitHub Actions jobs on the release commit.

Pending explicitly unclaimed validation: AMD/NVIDIA hardware and drivers, real
Proton+DXVK/VKD3D-Proton game title, non-x86_64 architectures, GPU execution/display/
input-to-photon timing. No license file is included; the repository was later made public
without an explicit license (default copyright applies), and license selection remains pending.

## Known Limitations
See `KNOWN_ISSUES.md`. Highlights: CPU-side presented timestamps only, preload reports
flush at normal exit, third-party `libVkLayer_pacer.so` leaks under Vulkan LSan,
benchmark variance on non-isolated hosts.
