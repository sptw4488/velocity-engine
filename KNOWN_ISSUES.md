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
- Benchmarks are on a non-isolated desktop (apps left running); long-run stability was
  measured over 3000-iteration sampling runs, not multi-hour soak tests. PSI
  (`/proc/pressure/*`) is absent, `perf record` sampling is blocked by
  `perf_event_paranoid=2` (`perf stat` works), and mimalloc is not installed on this host.
- Phase 19 steady-state and harness-control timings are host microbenchmarks. Controls
  bound metadata/queue/barrier/create-join coordination cost but do not model memory
  traffic, branch/cache/TLB effects or false sharing, and are never automatically
  subtracted. Profile B is a reversed-order lower-background reference, not isolated or
  quiescent. 16T runs are oversubscribed on this 4C/8T host. The final matrix uses
  identical statically linked harness binaries to avoid the ~17% per-call shared-library
  linkage artifact of the CMake benchmark binary; that is a measurement artifact, not an
  allocator difference. No claim smaller than observed spread is made.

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
- Slabs are reclaimed via `munmap` only when completely idle: no live allocations, no
  TLS-cached references, and the global free list holds every block. Reclamation requires a
  thread-cache flush (`velocity_alloc_flush_thread_cache`) or thread exit for caches holding
  references; partially used slabs stay mapped. Partial-slab page `madvise` decommit was
  evaluated in Phase 17 and deliberately not implemented: slab descriptors are embedded at
  the mapping base, free-list links live in freed block payloads, blocks may straddle pages,
  and TLS-cached blocks must stay readable for magic/ownership verification; decommitting any
  page containing live, free-list, metadata or cached blocks would corrupt state or break
  verification. Schema 4+ (current schema 6) reports `partial_decommit_supported=false`
  and `partial_decommit_bytes=0`; full-slab reclamation returns per-run RSS to baseline in
  benchmark runs, but requires a cache flush or thread exit for cached blocks. Large mappings are unmapped on free, but shrinking a large realloc in place
  does not release tail pages.
- Snapshot/verification APIs inspect allocator-owned metadata while holding class/registry/cache
  locks. Current gauges can be momentarily approximate under concurrent mutation; snapshot and
  verification do not safely validate arbitrary/unmapped pointers, and verification does not
  detect memory corruption outside allocator metadata. Very large slab counts make snapshot/
  verify O(total blocks) and they should be treated as diagnostic tools, not hot-path calls.
- Per-thread caches use a spin lock and per-slab/free-list state uses one 64-byte-padded
  atomic spinlock per size class; this adds cost relative to a lock-free TLS fast path, and
  raw latency/throughput remains slower than optimized production allocators
  (jemalloc/tcmalloc-minimal) on the host. Phase 17 removed shared per-op statistics atomics,
  made `ensure_ready()`/class mapping fast and kept immutable headers untouched; single-thread
  throughput improved from 14.57M to 27.08M logical ops/s and 8T scaling from 0.78x to 3.02x
  (inv 1), with contention and repeatability results in `BENCHMARK_RESULTS.md`. Phase 18 adds
  remote-free overflow batching (TLS-cache token hint; compared only, never dereferenced) and
  64-byte-padded class spinlocks while preserving cap-16/ownership semantics and ABI v2.
  Isolated producer/consumer probes measure up to ~3.6x faster under `perf stat`, and the
  schema-v5 `remote_free_exchange` and `thread_churn` medians improved ~12–30% and ~37–44%
  respectively across profiles A/B; standard single-thread throughput shows a small ~1.4%
  token-maintenance cost, and raw production allocator comparisons still favor
  jemalloc/tcmalloc-minimal. Phase 19 steady-state diagnostics (disposable instrumented
  copy, not shipped) showed TLS-hit-dominated same-thread/multi-class/pressure workloads
  are mainly cache-lock/bookkeeping-bound, while `class_cache_cycle` suffers same-thread
  cache overflow and class-lock/slab-transition cost, and MPMC/remote-exchange/P-C
  imbalance consumers have `pop_hit=0` allocation misses with heavy remote-overflow flush
  and class contention. `thread_churn_sustained` includes large thread create/join flush
  and slab reclamation work. Phase 19 accepted no allocator optimization: a
  deferred-`munmap` candidate improved 8T remote-exchange in Profile A (9.85 -> 17.15 M
  allocator calls/s) but regressed 8T thread churn (~20-26% in A/B) and did not improve the
  standard summary, so `src/alloc/alloc.c` remains byte-identical to Phase 18. Per-thread
  stats are folded on snapshot/stats/reset/thread exit and live gauges remain momentarily
  approximate under concurrent mutation. No claim of allocator superiority or game
  performance is made.
- Cross-thread contention remains weaker than production allocators in absolute terms.
  Legacy `cross_thread_free` stayed below 1T at 8T for Velocity and most competitors because
  the 64-slot SPSC ring/yield handoff dominates; `hot_small_class`/`hot_small_classes` scale
  sublinearly due to shared size-class/cache ownership; several contention phases are short
  and noisy. Phase 18 improves remote-free-heavy bulk exchange and thread churn, but does not
  claim gains for ring-dominated workloads. Benchmark contention results include harness ring
  atomics, barriers and `sched_yield` waits. Partial-slab `madvise` decommit remains
  unimplemented (unsafe with embedded metadata, inline free-list links, page-straddling
  blocks and readable TLS-cached headers); only fully idle slabs are `munmap`-reclaimed.
- `velocity_alloc_usable_size()` returns requested bytes for over-aligned allocations (and
  reports raw backing in snapshot usable bytes); `realloc` preserves alignment when grown.
- Double-free/invalid-free detection relies on header magic; it is not a substitute for
  sanitizers and cannot validate arbitrary/unmapped pointers.
- `velocity-allocator-bench` is a non-isolated host microbenchmark; per-call timing includes
  `clock_gettime` overhead (~28–30 ns P50 here), throughput uses one timer pair, and VmHWM
  fields are process-lifetime high-water marks affected by warm-up/repeated runs. Comma-
  separated `--allocator` runs share one process heap. Explicit `LD_PRELOAD` is needed for
  jemalloc when initial-exec TLS blocks dlopen (benchmark process only). Schema 6's steady
  workloads are time-bounded rather than per-operation-barriered and preallocate worker
  structures, but still include harness batching/barrier/queue costs disclosed by the
  controls; they are not allocator-only timings. Some steady workloads had spread up to
  38.6% (Velocity `class_cache_cycle` in Profile B) and 16T spread up to 36.3%. Results are
  not application performance claims or allocator superiority evidence.
- `[memory_evaluation] velocity_memory` / `velocity memory-eval` is an isolated evaluation
  interface only; it does not select Velocity Memory for applications or replace the CLI
  process allocator.
- Experimental preload shim (`libvelocityalloc_shim.so`, built only with
  `VELOCITY_BUILD_MEMORY_SHIM=ON`, never installed or auto-injected) passes its own
  malloc/calloc/realloc/free/aligned, foreign-pointer, early-init, thread/cross-thread,
  verification and teardown self-test. It remains experimental because glibc can allocate
  through hidden non-interposed paths and free through interposed paths (or vice versa);
  the shim is not a general malloc replacement and must not be injected into normal games.
- Isolated `memory-eval` benchmarks are synthetic single-host microbenchmarks with timer
  overhead and ambient load; Phase 17 velocity scaling is 2.35–2.70x at 4T and 2.83–3.02x at
  8T across two invocations, but raw latency/throughput still trails jemalloc/tcmalloc-minimal
  and cross-thread contention remains behind production allocators in absolute terms. Phase
  18 profile A/B results (schema v5) improve `remote_free_exchange` and `thread_churn` but
  profile B is still a non-isolated desktop and several contention workloads are harness/
  scheduler dominated. Phase 19 schema-6 steady results (Profile A 3 reps, Profile B 5 reps
  reversed order, both non-isolated desktop conditions; 16T oversubscribed stress) show no
  accepted allocator optimization: P19 vs P18 is an A/A control with differences within
  spread, while Velocity still trails tcmalloc/jemalloc in raw steady rates on most
  workloads (notably `class_cache_cycle`, remote exchange and thread churn) and retains its
  clear RSS-return/reclamation advantage (165 slabs -> 0, 2,992 kB RSS after flush in
  Profile A). mimalloc is unavailable on the host, `/proc/pressure/*` is absent, and
  `perf record` sampling is blocked by `perf_event_paranoid=2` (`perf stat` works).
  The 16-thread point is oversubscribed on this 4C/8T host and noisy. No
  game/application performance claim is made.
- Allocator TSan coverage is limited to `alloc_unit`, `alloc_bench_smoke`,
  `alloc_bench_glibc_smoke` and `alloc_bench_steady_smoke` under the
  `VELOCITY_ENABLE_TSAN=ON` Clang build (and the CI `allocator-tsan` job); other tests are
  not run under TSan. The opt-in shim CI job runs the 38-test shim build; the shim remains
  experimental, uninstalled and never auto-injected.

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
