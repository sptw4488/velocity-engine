# Velocity Engine 0.2.0-rc1 — Release Checklist

> Historical checklist for the 0.2.0-rc1 tag/package session, preserved for provenance.
> Subsequent sessions published the repository (now PUBLIC), ran GitHub Actions CI,
> and published 0.2.0-rc2; see `PROGRESS.md` Sessions 6–10 and `HANDOFF.md` for current state.
> Test counts below (28/28) refer to that historical session; current tree has 32 tests.

Date: 2026-12-28
Host: CachyOS Linux 7.4.0-1-cachyos x86_64, Intel i5-1145G7, Intel i915 iGPU
Toolchain: GCC 16.2.1, Clang 23.1.7, CMake 4.5.2, Ninja 1.13.2

## 1. Git / source audit
- [x] Workspace inspected; no personal paths, credentials, tokens, or secrets found in source.
- [x] `.gitignore` added for build trees and `dist/`.
- [x] Git repository initialized locally (`git init`); at rc1 packaging time no commit and no push had been performed (later committed/pushed in Session 6).
- [x] Staged source files listed in git status; no build outputs or packages staged.
- [x] Source archive audited: no `build*/`, `dist/`, `.git/`, or personal paths.
- [x] Staged source tree matches the source archive (RELEASE_CHECKLIST excluded by design).
- [x] `git diff --cached --check` clean; no staged build outputs or temporary files.
- [x] Historical note: GitHub Actions was not executed remotely in this rc1 session; remote CI was configured and run in later sessions (see `PROGRESS.md` Session 6+).

## 2. Release packages
| Artifact | Size (bytes) | SHA256 |
|---|---|---|
| `velocity-engine-0.2.0-rc1-source.tar.gz` | 89126 | `bc404646bb27d85c1fefb9e80f3485d1da9db8b2805b04dc773529b5c7b02bdf` |
| `velocity-engine-0.2.0-rc1-linux-x86_64.tar.gz` | 363064 | `8167ceb5621b0ce4185e3ecc36b634d3ecb6218fa9763963b17a59496a289b74` |

- [x] `dist/SHA256SUMS` generated and verified (`sha256sum -c`).
- [x] Source archive clean-extract build verified with CMake + Ninja.
- [x] User-local binary package layout verified (31 files) with relocatable Vulkan layer manifest.
- [x] Runtime dependencies documented in README (glibc/libstdc++/libm/libgcc_s; optional Vulkan/libdrm/GLX/EGL/NVML).

## 3. Clean environment verification (extracted source archive)
- [x] Release build + ctest: **28/28 passed**.
- [x] Strict `-Werror` build + ctest: **28/28 passed**.
- [x] ASan/UBSan build + ctest (preload-safe env): **28/28 passed**.
- [x] Core/CLI LSan run (`detect_leaks=1`): 25/25 selected tests passed; 3 Vulkan/Proton
      tests excluded due to a leak in third-party system layer `libVkLayer_pacer.so`.
- [x] Clean install, reinstall/upgrade, uninstall via CMake manifest: verified.
- [x] Package extraction to temp prefix: `velocity --version`, `doctor`, `status`,
      `velocity-alloc-bench`, and Vulkan layer smoke verified.
- [x] Installed launcher sets Vulkan env and writes report with real `vk_smoke`.
- [x] Installed binaries/libraries contain no build-tree RPATH/RUNPATH.
- [x] Uninstall removes only manifest-listed files; user config/report preserved.
- [x] No system-wide directories or system loader files were modified; all installs were
      under temporary/user-selected prefixes.

## 4. Documentation
- [x] README.md finalized: build, install, usage, package extraction, hardware status, limitations.
- [x] CHANGELOG.md and RELEASE_NOTES.md verified for 0.2.0-rc1.
- [x] Supported vs pending hardware clearly separated (Intel/Mesa/ANV validated; AMD/NVIDIA pending).
- [x] Known limitations preserved in KNOWN_ISSUES.md.
- [x] Example CLI commands executed successfully against the current build/package.
- [x] No license file is included; license selection remains pending. The repository was made
      public in Session 8 without adding a LICENSE file.

## 5. Release decision
**DISTRIBUTION READY** — validated x86_64 Linux technical artifacts are reproducible and tested.
Pending, explicitly unclaimed: AMD/NVIDIA hardware, real Proton+DXVK/VKD3D-Proton game title,
non-x86_64 architectures, and license selection (remote CI was executed in later sessions).
