# Progress Log

## Session 2 — Phase 11: Real-World Validation & Compatibility (complete)

### Audit
- Verified existing docs/code and 21 tests before changes.
- Host: CachyOS x86_64, Intel i5-1145G7, Intel iGPU i915, Vulkan loader 1.4.370 + ANV,
  real GLX/EGL (Mesa Iris Xe), Xvfb, glxgears, Steam + Proton Experimental installed.
- No AMD/NVIDIA hardware; no real Proton game workload executed.

### Implemented
1. **Thread-level CPU perf**
   - Optional per-thread `perf_event_open` counters (`ProcessCpuSampler(pid, per_thread_perf)`),
     enabled via `velocity cpu --perf-threads`; permission/kernel failures reported as
     `unavailable` reasons; process-wide counters unchanged.
   - Tests: self multi-thread sampler, CLI smoke with `--perf-threads`.
2. **Real OpenGL validation**
   - `tests/glx_smoke.c` (real X11/GLX/Mesa) and `tests/egl_smoke.c` (real EGL pbuffer),
     30 real swap calls each under `LD_PRELOAD=libvelocity.so`.
   - Verified real symbol resolution (`dlsym(RTLD_NEXT)`), activation gate, recursion safety,
     interval telemetry and output JSON.
3. **Vulkan + Proton**
   - `tests/vk_swapchain_smoke.cpp`: real headless Vulkan swapchain (`VK_EXT_headless_surface`
     + `VK_KHR_swapchain`) exercising acquire/submit/present under the layer; validates layer
     counters and present interval export.
   - `tests/test_proton_env.sh`: preserves Proton/Wine env vars through `velocity-launch`
     and runs real Vulkan smoke with Proton-like environment.
   - Proton Experimental detected; DXVK/VKD3D are bundled but no real D3D game workload was
     run. Direct3D call observation is not claimed.
4. **CI and compatibility**
   - `.github/workflows/ci.yml`: x86_64 Ubuntu 24.04 matrix GCC/Clang with `-Werror`, plus
     ASan/UBSan job.
   - Test labels (`unit`, `fixture`, `mock`, `real`, `graphics`, `vulkan`, `compat`,
     `packaging`, `perf`) and `docs/TESTING.md` categorize evidence.
   - Local ASan/UBSan build passes 28/28 with `ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0`.
5. **Packaging**
   - `tests/test_install_lifecycle.sh`: clean install, reinstall/upgrade, uninstall; verifies
     config/report preservation and manifest-only removal.
   - Manually validated `scripts/install.sh` from scratch into a temp prefix.
6. **Performance and stability**
   - `velocity benchmark --modes` compares off (bare timer) vs diagnostics vs opt-in optimized
     (mean/stddev/P50/P95/P99, RSS delta, first/last 10% drift).
   - `scripts/benchmark.py --modes` aggregating repeated measurements.
   - `tests/test_stability.sh`: 300-iteration mode benchmark + 40-sample monitor JSON validation.
   - Recorded real Vulkan present-interval distribution and 3000-iteration stability run.

### Verified (fresh)
- Release build: success; 28/28 tests pass.
- Strict `-Werror` build: success; 28/28 tests pass.
- ASan/UBSan build: 28/28 tests pass (with sanitizer LD_PRELOAD env).
- Real GLX/EGL/Vulkan/Proton-env tests pass on host hardware.
- Benchmark and install/uninstall lifecycle results recorded in `BENCHMARK_RESULTS.md`.

## Session 3 — Phase 12: Release Candidate (complete)

### Audit findings and fixes
- Preload GL/EGL: made activation state and all counters atomic; recursion guard now covers
  the real driver call; added multithreaded preload test (4 threads x 200 swaps = 800).
- Vulkan layer: queue map entries are removed on device destruction (prevents stale pointer
  reuse after handle address reuse); documented multi-queue present-interval limitation.
- CPU topology: physical cores keyed by (physical id, core id) instead of global core id.
- Memory: bracket-prefixed mappings (`[anon:*]`) classified anonymous; NUMA online parsing
  supports comma-separated ranges.
- Monitor: signal flag is `volatile sig_atomic_t` (no non-signal-safe atomic in handler).
- Config/trace inputs: regular-file checks and size limits (1 MiB config, 64 MiB trace);
  NaN/infinite frame values rejected.
- Packaging: Vulkan layer manifest uses relocatable relative library path; verified installed
  layer loads via temp-prefix `VK_LAYER_PATH`. Installed binaries/libraries checked for
  absence of RPATH/RUNPATH. Test scripts use active build directory, not hardcoded `build/`.
- LSan evaluation: core/CLI tests pass with `detect_leaks=1`; Vulkan smoke tests fail only
  due to a 184-byte leak in third-party `libVkLayer_pacer.so`. CI has a scoped LSan step and
  does not present `detect_leaks=0` runs as full leak validation.
- Release metadata: version 0.2.0-rc1, CHANGELOG.md, RELEASE_NOTES.md.
- CI expanded: GCC/Clang `-Werror`, ASan/UBSan, scoped LSan, Debian/Ubuntu/Fedora container
  build matrix.

### Verification
- Release build: 28/28 tests pass.
- Strict `-Werror`: 28/28 tests pass.
- ASan/UBSan: 28/28 tests pass (preload-safe env); LSan core/CLI: 25/25 selected tests pass.
- Installed layer manifest smoke test passed (temp-prefix install; real Vulkan).
- Real GLX, EGL, Vulkan headless swapchain, Proton env tests pass on host hardware.

### Decision
RELEASE CANDIDATE READY for x86_64 Linux on validated Intel/Mesa/ANV environment.
Pending validations (not blockers for RC scope, explicitly unclaimed): AMD/NVIDIA hardware,
real Proton+DXVK/VKD3D-Proton game title, non-x86_64 architectures.

## Session 4 — Phase 13: Release & Distribution (complete)
- Audited workspace: no secrets/personal paths; added `.gitignore`; initialized local Git repo
  without commit/push.
- Created reproducible `scripts/make_release.sh`.
- Built release packages:
  - `dist/velocity-engine-0.2.0-rc1-source.tar.gz`
  - `dist/velocity-engine-0.2.0-rc1-linux-x86_64.tar.gz`
  - `dist/SHA256SUMS` (sizes and checksums recorded in `RELEASE_CHECKLIST.md`).
- Clean-extract source archive verification: Release, strict `-Werror`, ASan/UBSan all 28/28 pass.
- Binary package verification: extraction, CLI commands, Vulkan layer via relative manifest,
  launcher with real Vulkan smoke, 31-file package manifest, uninstall simulation passed.
- Fixed `velocity-launch` installed/out-of-tree artifact discovery (`VELOCITY_ROOT` documented).
- Finalized README, CHANGELOG, RELEASE_NOTES, RELEASE_CHECKLIST; staged source for commit
  (no commit or push performed).

### Phase 13 decision
DISTRIBUTION READY for validated x86_64 Linux environment.

## Session 5 — Pre-Git final audit
- Verified staged files, whitespace (`git diff --cached --check`), no build/temp artifacts,
  no personal paths or secrets, and `dist/` not staged.
- Fixed documentation inconsistencies (README hardware/dependency sections, phase status,
  stale package checksum references removed from PROGRESS).
- Rebuilt release packages after documentation finalization so the source archive matches
  the staged source tree (RELEASE_CHECKLIST excluded from source archive by design) and
  refreshed its recorded checksums.

## Session 6 — GitHub publish & release setup
- Authenticated GitHub CLI via official device flow as `sptw4488`.
- Audited local repo: clean tree, commit `c6c0e7d`, annotated tag `v0.2.0-rc1`, no secrets/personal paths.
- Created repository `https://github.com/sptw4488/velocity-engine` (default branch `main`,
  wiki disabled, issues enabled, description and topics configured; visibility was private at
  creation and changed to PUBLIC in Session 8).
- Pushed initial commit and tag without force; verified local/remote main and tag SHAs match.
- Published pre-release `v0.2.0-rc1` with source archive, binary archive and SHA256SUMS;
  downloaded assets and verified checksums.
- Initial CI on release commit failed on Clang unused field, GCC 12 warnings and Debian/Fedora
  portability tests. Fixed in follow-up commits:
  - `f39eb81` CI: fix GCC 12/Clang warnings and portable libdir tests
  - `0b31721` CI: avoid deprecated volatile compound assignments
  - `c2c3464` CI: add xauth dependency and relax noisy drift check
- Final CI run on `main` (52367031476): all 6 jobs passed (gcc, clang, sanitizers, ubuntu,
  debian, fedora). Release tag remains unchanged at `c6c0e7d`.

## Session 8 — Repository ownership/visibility update
- Canonical repository moved/renamed to `https://github.com/sptw4488/velocity-engine`.
- Updated old account references in documentation and local `origin` URL.
- Repository visibility changed to PUBLIC after full workspace and Git-history secret scan
  (no secrets found). No source code or performance behavior changed; existing tags,
  releases, branches, and commit history preserved.

## Session 9 — CI failure diagnosis and real_gl_preload isolation fix
- Verified remote state (`gh api`): PUBLIC repo `sptw4488/velocity-engine`, `main` at `9b189ba`,
  rc1/rc2 pre-releases and tags preserved; workspace and full Git-history secret scan clean.
- Root-caused failed CI run `52389917309` (sanitizers job, LSan step): `real_gl_preload` got
  `EGL real test failed (5)` with `xvfb-run: error: problem while cleaning up temporary directory`.
  `tests/test_real_gl.sh` used `LD_PRELOAD=... run_with_display ...`; under Ubuntu's dash,
  assigning env vars before a shell function exports them into all children inside the function,
  leaking `LD_PRELOAD=libvelocity.so` into `xvfb-run`/Xvfb/xauth/rm cleanup. Local bash did not
  export them, which explained why local runs passed.
- Fixed `tests/test_real_gl.sh` to scope `LD_PRELOAD`/`VELOCITY_GL_*` via `env` to the smoke
  executable only, inside both direct-display and `xvfb-run -a` paths; GLX/EGL skip 77 behavior
  preserved.
- Added `tests/test_real_gl_env.sh` regression test with mock `xvfb-run` that fails if any
  preload/instrumentation env leaks into the wrapper, and verifies the smoke executable receives it.
- Verification (Release, strict `-Werror`, GCC/Clang, ASan/UBSan, scoped LSan) recorded in
  HANDOFF/BENCHMARK_RESULTS; remote CI run on the new commit is authoritative.

## Session 10 — Phase 14: Velocity Memory standalone allocator prototype
- Added `include/velocity/alloc.h` and `src/alloc/alloc.c` (`libvelocityalloc.so`, C11 C ABI):
  16-byte-aligned small size classes (16..32768), per-thread free caches with pthread key
  destructor flush, mutex-protected per-class global overflow lists, mmap-backed 64 KiB+ slabs,
  direct mmap for large allocations, over-aligned allocations, zeroing/overflow checks,
  realloc growth/shrink with alignment preservation, double-free/invalid-free detection, and
  thread-safe atomic stats. Not linked into `libvelocity.so`; no malloc interposition.
- Added `tests/test_alloc.c`: basic sizes, calloc zeroing/overflow, aligned allocations and
  invalid alignment, realloc grow/shrink/overflow/large/aligned preservation, double-free
  detection, stats live-byte accounting, large mapping release, 8-thread stress, cross-thread
  free, and short-lived thread TLS destructor flush loops.
- Added `src/alloc/allocator_bench.c` (`velocity-allocator-bench`): per-call malloc/free/realloc
  latency P50/P95/P99, timer overhead baseline, usable-overhead fragmentation phase, VmHWM/RSS
  reporting, velocity vs glibc selected per process, JSON/human output.
- CMake integration: shared `velocity_alloc` target (`libvelocityalloc.so`), benchmark target,
  install rules, `alloc_unit`/`alloc_bench_smoke`/`alloc_bench_glibc_smoke` tests; docs updated.
- Verified: 32/32 tests pass in Release, strict `-Werror`, GCC and Clang; ASan/UBSan 32/32;
  scoped LSan 29/29; benchmark evidence recorded in `BENCHMARK_RESULTS.md`.
