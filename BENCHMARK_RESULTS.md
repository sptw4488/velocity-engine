# Benchmark Results

Environment: CachyOS 7.4.0-1-cachyos x86_64, Intel i5-1145G7 (4C/8T), non-isolated desktop.
Harness: `python3 scripts/benchmark.py --repeats 3 --iterations 500 --modes --allocators`.
Higher `speedup_mean_ratio` means lower CPU sampling overhead.
"RSS delta" is the process RSS change during the benchmark.

## Off vs diagnostics vs opt-in optimized (framework sampling overhead)
`off` is a bare timer loop (not an application runtime). `diagnostics` uses the default
diagnostics profile. `optimized` enables `low_overhead_collector` and `cache_static_queries`.

| Mode | Metric | Mean | Stddev | Min | Max |
|---|---|---|---|---|---|
| off | mean_us | 0.030 | 0.002 | 0.029 | 0.033 |
| off | p95_us | 0.033 | 0.005 | 0.030 | 0.038 |
| off | p99_us | 0.035 | 0.008 | 0.030 | 0.044 |
| diagnostics | mean_us | 266.629 | 20.259 | 250.595 | 289.398 |
| diagnostics | p95_us | 372.841 | 40.453 | 333.173 | 414.036 |
| diagnostics | p99_us | 464.420 | 63.089 | 392.310 | 509.436 |
| optimized | mean_us | 155.810 | 10.831 | 143.619 | 164.322 |
| optimized | p95_us | 223.654 | 30.150 | 194.481 | 254.695 |
| optimized | p99_us | 284.095 | 75.194 | 218.331 | 366.073 |

RSS delta across runs: mean 176 kB. Per-run sampling drift was noisy on this non-isolated
desktop (last 10% vs first 10%: diagnostics -23.9%..+33.5%, optimized -30.5%..-1.1%).

## Diagnostics vs low_overhead + cache_static (CPU collection only)
| Metric | Mean | Stddev | Min | Max |
|---|---|---|---|---|
| diagnostics_mean_us | 190.30 | 13.90 | 176.61 | 204.41 |
| low_overhead_mean_us | 69.92 | 3.22 | 67.70 | 73.61 |
| speedup_mean_ratio | 2.720 | 0.096 | 2.609 | 2.777 |

## Internal diagnostics collection (CpuSampler + memory snapshot)
| Metric | Mean | Stddev | Min | Max |
|---|---|---|---|---|
| mean_us | 298.00 | 22.23 | 276.12 | 320.57 |
| p95_us | 382.49 | 28.73 | 351.44 | 408.14 |

## Long-run stability (3000 iterations per mode, single run)
| Mode | Mean us | Stddev us | P95 us | P99 us | Drift % |
|---|---|---|---|---|---|
| off | 0.029 | 0.008 | 0.032 | 0.038 | -1.9 |
| diagnostics | 282.798 | 76.897 | 406.148 | 505.319 | -13.6 |
| optimized | 146.527 | 46.229 | 221.809 | 310.751 | -13.2 |

Process RSS delta over the 3000-iteration run: 248 kB. No crash or unbounded growth observed.

## Real Vulkan frame interval distribution (headless swapchain, Intel ANV)
20-frame headless swapchain loop under `VK_LAYER_VELOCITY_diagnostics`, analyzed with
`velocity frames` (19 present intervals):

| Metric | Value |
|---|---|
| mean_ms | 0.5074 |
| p50_ms | 0.0713 |
| p95_ms | 2.370 |
| p99_ms | 2.6844 |
| min_ms | 0.0671 |
| max_ms | 2.763 |
| stddev_ms | 0.8633 |

This is a synthetic loop with queue-idle waits between frames, not a game workload; CPU-side
present timestamps only.

## Allocator microbenchmark (isolated child processes)
| Allocator | ns/op | Peak RSS (kB) | Status |
|---|---|---|---|
| glibc | 360.28 | 5684 | ok |
| tcmalloc | 110.78 | 9944 | ok |

jemalloc/mimalloc were not loadable on the host and were skipped. LD_PRELOAD is used only
in the benchmark children; application allocators are never replaced.

## Limitations
- Non-isolated desktop; variance includes scheduler and GPU driver noise.
- Framework overhead measurements, not application frame-time impact.
- GPU execution time and display timing are not observable with current instrumentation.
- "off" is a bare timer loop and is not representative of a game runtime.

## Phase 12 release-candidate regression check
Re-run after RC hardening (`scripts/benchmark.py --repeats 2 --iterations 300 --modes`;
non-isolated host, higher ambient variance than Phase 11):

| Mode | Mean us | Stddev | P95 us | P99 us |
|---|---|---|---|---|
| off (bare timer) | 0.036 | 0.001 | 0.042 | 0.046 |
| diagnostics | 354.883 | 7.461 | 439.126 | 1386.687 |
| optimized (opt-in) | 178.743 | 6.018 | 212.883 | 608.468 |

RSS delta: 172 kB across runs. Diagnostics/optimized overhead remains ~2x lower with the
opt-in switches; no regression in functionality. Variance is dominated by host scheduling
activity and is reported rather than hidden.

## Phase 14 Velocity Memory prototype benchmark (Unreleased)
Command (separate process per allocator, 3 runs each; non-isolated CachyOS host,
Intel i5-1145G7, GCC 16.2.1, Release build):

```sh
./build/velocity-allocator-bench --allocator velocity --operations 300000 --frag-blocks 8192 --json
./build/velocity-allocator-bench --allocator glibc    --operations 300000 --frag-blocks 8192 --json
```

Latency values are ns per individual call (median of 3 runs; ranges in brackets);
`clock_gettime(CLOCK_MONOTONIC)` overhead measured separately was ~28–29 ns P50,
so timer cost is included in both allocators' numbers.

| Allocator | Metric | P50 ns (range) | P95 ns (range) | P99 ns (range) |
|---|---|---|---|---|
| velocity | malloc | 110 (109–119) | 143 (134–158) | 185 (155–207) |
| velocity | free | 66 (62–67) | 87 (79–96) | 111 (93–137) |
| velocity | realloc | 58 (53–69) | 443 (405–551) | 638 (606–1004) |
| glibc | malloc | 115 (110–143) | 247 (230–301) | 437 (395–527) |
| glibc | free | 64 (61–74) | 102 (92–123) | 151 (122–204) |
| glibc | realloc | 184 (170–241) | 545 (448–746) | 1187 (729–1609) |

Fragmentation phase (8,192 random blocks 16–4,097 B, free every other block, allocate
2,048 small fillers 16–256 B; metrics captured while all remaining blocks were live):

| Allocator | Requested live bytes | Usable bytes | Usable overhead ratio | Peak RSS (kB) |
|---|---|---|---|---|
| velocity | 8,646,148 | 9,361,552 | 1.0827 | 21,820–21,836 |
| glibc | 8,646,148 | 8,692,368 | 1.0053 | 18,912 |

Velocity prototype stats at end of run 1: `alloc_calls=141856`, `free_calls=141856`,
`realloc_calls=37280`, `bytes_live=0`, `bytes_live_peak=16852491`, `slabs_mapped=310`,
`large_mappings=0`, `mapped_bytes_current=20316160`. At Phase 14 the prototype retained mapped slabs
for process lifetime, so RSS was ~15% higher than glibc in this fragmentation phase despite
comparable class payload overhead; Phase 15 below removes this limitation for idle slabs.

Existing helper (`velocity-alloc-bench`, different random 512-block malloc/realloc/free
workload, single 20,000-iteration run): glibc default `ns_per_op=224.03`, `peak_rss_kb=5708`;
tcmalloc LD_PRELOAD `ns_per_op=114.42`, `peak_rss_kb=9888`. `velocity --json benchmark
--allocators --iterations 4000`: glibc `ns_per_op=342.36` / `peak_rss_kb=5476`, tcmalloc
`ns_per_op=508.18` / `peak_rss_kb=9868`. These helper numbers use a different workload and
are not a head-to-head performance claim for the prototype.

Interpretation constraints: this is a single-host microbenchmark including timer overhead and
ambient scheduling noise; it does not demonstrate application-level gains or superiority over
glibc/tcmalloc/jemalloc/mimalloc, and no process allocator is replaced.

## Phase 15 Velocity Memory hardening benchmark (Unreleased)
Environment: CachyOS x86_64, Intel i5-1145G7 (4C/8T), GCC 16.2.1, Clang 23.1.7 available,
Release build, non-isolated host. Commands (separate process per allocator; 3 runs inside
each process, 3 processes per allocator, `--operations 300000 --frag-blocks 8192`):

```sh
./build/velocity-allocator-bench --allocator velocity --operations 300000 --frag-blocks 8192 --json
./build/velocity-allocator-bench --allocator glibc    --operations 300000 --frag-blocks 8192 --json
./build/velocity-allocator-bench --allocator tcmalloc --operations 300000 --frag-blocks 8192 --json
./build/velocity-allocator-bench --allocator tcmalloc-minimal --operations 300000 --frag-blocks 8192 --json
LD_PRELOAD=libjemalloc.so.2 VELOCITY_BENCH_PRELOAD_ALLOCATOR=jemalloc \
  ./build/velocity-allocator-bench --allocator jemalloc --operations 300000 --frag-blocks 8192 --json
```

The Phase 14 baseline was captured before Phase 15 edits with the schema v1 harness (one
measured run per process, no warm-up); Phase 15 uses schema v2 (30,000-op warm-up, 3
measured runs per process, median summary, deterministic shared workload). Absolute
before/after differences therefore include harness/workload changes and ambient host noise;
they are local evidence, not a controlled A/B claim.

### Before/after latency and throughput (median of 3 processes; ranges in parentheses)
| Allocator | Metric | Period | P50 ns | P95 ns | P99 ns |
|---|---|---|---|---|---|
| velocity | malloc | Phase 14 baseline | 109 (109–112) | 136 (132–137) | 157 (155–162) |
| velocity | malloc | Phase 15 final | 111 (110–111) | 129 (129–130) | 160 (158–160) |
| velocity | free | Phase 14 baseline | 63 (63–63) | 79 (72–83) | 94 (92–96) |
| velocity | free | Phase 15 final | 80 (80–80) | 85 (85–85) | 101 (99–104) |
| velocity | realloc | Phase 14 baseline | 53 (53–54) | 446 (422–451) | 790 (772–821) |
| velocity | realloc | Phase 15 final | 62 (61–62) | 400 (400–406) | 701 (687–706) |
| glibc | malloc | Phase 14 baseline | 110 (109–112) | 228 (228–238) | 394 (388–416) |
| glibc | malloc | Phase 15 final | 109 (109–109) | 218 (217–219) | 296 (295–298) |
| glibc | free | Phase 14 baseline | 61 (60–62) | 90 (90–96) | 120 (119–129) |
| glibc | free | Phase 15 final | 60 (60–60) | 91 (91–92) | 119 (119–119) |
| glibc | realloc | Phase 14 baseline | 168 (167–172) | 450 (441–486) | 778 (752–859) |
| glibc | realloc | Phase 15 final | 170 (168–170) | 419 (418–421) | 598 (589–605) |

Timer overhead measured by empty `clock_gettime(CLOCK_MONOTONIC)` pairs (reported as
resolution 1 ns): final velocity P50/P95/P99 29/30/31 ns, glibc 28/29/30 ns; per-call
latencies include timer cost. Phase 15 tuning evidence: the initial hardened hot path
(per-operation slab state atomics + extra live counters) measured ~150/173/197 ns
malloc P50/P95/P99 and ~104/111/133 ns free; replacing packed state atomics with
per-class-locked `outstanding` and deriving live/usable gauges in the locked snapshot scan
brought final numbers to 111/129/160 ns malloc and 80/85/101 ns free without weakening
reclamation or verification invariants.

Final schema v2 throughput (single clock pair around workload, includes harness dispatch;
not comparable to Phase 14 which did not report throughput):

| Allocator | Logical ops/s (median, range) | Allocator calls/s | ns/allocator call |
|---|---|---|---|
| velocity | 16,807,391 (16,510,171–16,832,805) | 16,836,076 | 59.40 |
| glibc | 11,283,522 (11,283,522–11,410,439) | 11,302,779 | 88.47 |
| tcmalloc | 47,299,536 (46,840,280–47,817,795) | 47,380,260 | 21.11 |
| tcmalloc-minimal | 49,973,489 (48,906,213–49,973,489) | 50,058,777 | 19.98 |
| jemalloc (preloaded) | 35,216,033 (35,066,187–35,216,033) | 35,276,135 | 28.35 |

### Fragmentation, RSS and reclamation
Phase 15 final fragmentation/RSS (median summary per process; velocity values identical
across runs because allocation sizes/schedule are deterministic):

| Allocator | Requested live bytes | Usable bytes | Usable overhead ratio | RSS at peak kB | RSS after free kB | VmHWM peak/final kB |
|---|---|---|---|---|---|---|
| velocity | 8,646,148 | 9,361,552 | 1.082743 | 22,388 | 2,884 | 22,656 / 22,656 |
| glibc | 8,646,148 | 8,692,784 | 1.005394 | 18,976 | 18,972 | 19,796 / 23,384 |
| tcmalloc | 8,646,148 | 9,246,336 | 1.069417 | 27,632 | 27,632 | 30,284 / 31,672 |
| tcmalloc-minimal | 8,646,148 | 9,246,336 | 1.069417 | 27,176 | 27,176 | 29,748 / 31,216 |
| jemalloc | 8,646,148 | 9,361,552 | 1.082743 | 28,656 | 28,656 | 28,656 / 29,176 |

Velocity slab reclamation during the fragmentation phase (final median): 309 slabs mapped
at peak (20,250,624 slab bytes), 309 reclaimed after free + thread-cache flush
(20,250,624 bytes; reclamation ratio 1.0), 0 slabs and 0 retained bytes after free
(retention ratio 0.0), 256 cached blocks at peak and 0 after flush. Across all three runs in
process 1, velocity mapped/reclaimed 377 slabs (24,707,072 bytes) and finished with
`live_allocations=0`, `cached_blocks=0`, `mapped_bytes_current=0`, verified `ok=true` on
every run. Per-run RSS (not VmHWM) returns to ~2.9 MB after free/flush versus glibc's
~19.0 MB retained arena. VmHWM fields are process-lifetime high-water marks and include
warm-up/latency phases, so cross-allocator VmHWM comparisons are only indicative. Phase 14
noted slabs were never unmapped; Phase 15 removes that limitation for fully idle slabs.

### Optional allocator comparison (final schema v2, median)
| Allocator | malloc P50/P95/P99 ns | free P50/P95/P99 ns | realloc P50/P95/P99 ns |
|---|---|---|---|
| tcmalloc (`libtcmalloc.so.4`) | 40 / 52 / 74 | 36 / 41 / 46 | 42 / 239 / 445 |
| tcmalloc-minimal (`libtcmalloc_minimal.so.4`) | 39 / 52 / 74 | 36 / 41 / 45 | 41 / 244 / 468 |
| jemalloc (`libjemalloc.so.2`, explicit LD_PRELOAD) | 32 / 41 / 109 | 39 / 48 / 114 | 75 / 258 / 446 |

`jemalloc` could not be `dlopen`ed on this host (`cannot allocate memory in static TLS
block`); the preload path above was used in the benchmark process only. `mimalloc` was not
installed. Optional allocators report `verify_ok=true` only as a harness-success flag; the
metadata verifier applies to velocity only.

Interpretation constraints: single-host non-isolated microbenchmarks include timer overhead
and ambient scheduling noise; tcmalloc/minimal and jemalloc remain faster than velocity in
raw single-thread latency; velocity's demonstrated Phase 15 improvement is safe idle-slab
reclamation and lower post-free RSS while preserving correctness, not superiority over
production allocators or guaranteed game/application gains.

## Phase 16 isolated memory evaluation benchmark (Unreleased)
Environment: CachyOS 7.4.0-1-cachyos x86_64, Intel i5-1145G7 (4C/8T), load average
~1.7 during capture, GCC 16.2.1 Release build, non-isolated desktop. Every allocator was
measured in its own child process via the opt-in isolated evaluation CLI (schema v3),
with the same deterministic workload and 3 repeated measured runs per child. The matrix
was run twice (two independent CLI invocations) to check reproducibility. No game or
application performance is claimed.

```sh
./build/velocity --json memory-eval run \
  --eval-allocators glibc,velocity,jemalloc,tcmalloc,tcmalloc-minimal \
  --operations 300000 --frag-blocks 8192 --runs 3 --threads 1,2,4 \
  --timeout 120 --velocity-memory
```
Each run used a sanitized child environment; `glibc` ran in a libc child, `velocity` in a
direct-ABI child (explicit `--velocity-memory` opt-in), `jemalloc` in a validated-preload
child, and `tcmalloc`/`tcmalloc-minimal` in helper dlopen children. `mimalloc` was not
installed and was reported unavailable/skipped. All results below are medians of the 3 runs
inside invocation 1; invocation 2 values are noted for key metrics to show repeatability.
Timer overhead was 28/30/30 ns P50/P95/P99 (glibc) and 28/29/30 ns (velocity) and is
included in per-call latency.

### Latency (ns per call, median P50 / P95 / P99)
| Allocator | malloc | free | realloc |
|---|---|---|---|
| glibc | 112 / 227 / 324 | 61 / 95 / 133 | 178 / 482 / 953 |
| velocity | 109 / 134 / 178 | 81 / 92 / 119 | 63 / 433 / 757 |
| jemalloc | 31 / 47 / 108 | 39 / 56 / 131 | 73 / 331 / 890 |
| tcmalloc | 41 / 56 / 80 | 36 / 45 / 57 | 43 / 290 / 663 |
| tcmalloc-minimal | 39 / 55 / 76 | 36 / 47 / 57 | 45 / 279 / 557 |

Invocation 2 medians were consistent: glibc malloc 112/227/317, free 61/95/133, realloc
179/492/943; velocity malloc 109/135/175, free 81/92/115, realloc 63/444/781; jemalloc
malloc 31/43/108, free 39/49/118, realloc 73/302/650; tcmalloc malloc 41/55/82, free
36/45/55, realloc 41/302/602; tcmalloc-minimal malloc 39/54/81, free 36/46/59, realloc
43/300/672. Velocity's low malloc P50/P95 and realloc P50 are partly offset by slower free
P50 than production allocators.

### Throughput and multithread scaling
Measured in the same child, single timer pair around each workload; scaling is total
allocator calls/sec divided by the 1-thread value for the same allocator.

| Allocator | Logical ops/s (inv 1) | Allocator calls/s | ns/call | Scaling 1T/2T/4T | Logical ops/s (inv 2) |
|---|---|---|---|---|---|
| glibc | 10,700,484 | 10,718,747 | 93.29 | 1.00 / 1.42 / 3.04 | 11,134,739 |
| velocity | 16,470,032 | 16,498,141 | 60.61 | 1.00 / 0.94 / 1.23 | 16,281,387 |
| jemalloc | 32,225,544 | 32,280,543 | 30.98 | 1.00 / 1.17 / 2.29 | 34,645,497 |
| tcmalloc | 42,181,634 | 42,253,624 | 23.67 | 1.00 / 1.36 / 2.60 | 45,272,188 |
| tcmalloc-minimal | 49,540,160 | 49,624,709 | 20.15 | 1.00 / 1.93 / 2.52 | 44,034,267 |

Scaling captures the harness workload and host contention; velocity currently shows weak
multithread scaling (1.23x at 4 threads) while production allocators reach ~2.3-3.0x. The
4C/8T mobile CPU and non-isolated desktop limit interpretation beyond relative sanity checks.

### Fragmentation, RSS and Velocity slab reclamation
Fragmentation phase: 8,192 random blocks (16–4,097 B), free every other block, allocate filler
blocks; values are medians captured while remaining blocks are live and after free/flush.
VmHWM fields are process-lifetime high-water marks; per-run RSS is the meaningful retention
comparison here.

| Allocator | Requested live bytes | Usable bytes | Usable overhead | RSS before kB | RSS at peak kB | RSS after free kB | VmHWM peak/final kB |
|---|---|---|---|---|---|---|---|
| glibc | 8,646,148 | 8,692,784 | 1.005394 | 18,844 | 18,976 | 18,972 | 19,796 / 23,384 |
| velocity | 8,646,148 | 9,361,552 | 1.082743 | 2,884 | 22,388 | 2,884 | 22,656 / 22,656 |
| jemalloc | 8,646,148 | 9,361,552 | 1.082743 | 26,768 | 28,252 | 28,252 | 28,252 / 28,196 |
| tcmalloc | 8,646,148 | 9,246,336 | 1.069417 | 27,456 | 27,632 | 27,632 | 30,284 / 31,672 |
| tcmalloc-minimal | 8,646,148 | 9,246,336 | 1.069417 | 26,996 | 27,172 | 27,172 | 29,744 / 31,212 |

Velocity slab accounting in invocation 1: 309 slabs / 20,250,624 bytes at peak, 309 slabs /
20,250,624 bytes reclaimed in the fragmentation phase (reclamation ratio 1.0), 0 slabs /
0 retained bytes after free+flush (retention ratio 0.0), 256 cached blocks at peak -> 0 after
flush; `verify_ok=true` on every run. Across both invocations, velocity RSS after free was
2,880–2,884 kB versus glibc 18,968–18,972 kB; jemalloc/tcmalloc-minimal/tcmalloc retained
27–28 MB in this workload. The production allocators' RSS includes their loaded shared
libraries; absolute RSS is not a pure heap comparison. Velocity's higher usable overhead
(1.0827) is the tradeoff for 16-byte class granularity and header accounting.

### Stability and interpretation constraints
- Both independent CLI invocations produced 3/3 successful runs per allocator
  (`glibc`, `velocity`, `jemalloc`, `tcmalloc`, `tcmalloc-minimal`), all `verify_ok=true`,
  with consistent medians (see invocation 2 values above).
- Workloads are single-host microbenchmarks with timer overhead included, ambient desktop
  load, and a synthetic random allocation pattern; they are not real game/engine traces.
- Velocity Memory remains an opt-in prototype; no automatic allocator replacement occurs.
  The experimental preload shim is not used by this benchmark matrix or installed.

## Phase 17 Velocity Memory performance optimization (Unreleased)
Environment: same CachyOS x86_64 host, Intel i5-1145G7 (4C/8T), non-isolated desktop,
GCC 16.2.1 Release build. **Before** data was captured at commit
`e23b2acd8f30f2859f5bc28ce62822d9363c02b8` using schema v3 (`/tmp/opencode/p17_base_*.json`).
**After** data was captured on the Phase 17 tree with schema v4, two independent benchmark
processes per allocator, each with 3 measured runs, 300,000 latency operations, 4,096
fragmentation blocks, and `--threads 1,2,4,8,16`. Every allocator ran in its own process;
legacy workload fields and seeds are unchanged. The 16-thread point is included as an
oversubscription check on this 4C/8T CPU and is not a target for ideal scaling.

```sh
./build/velocity-allocator-bench --allocator velocity --operations 300000 \
  --frag-blocks 4096 --runs 3 --threads 1,2,4,8,16 --json
./build/velocity-allocator-bench --allocator glibc --operations 300000 \
  --frag-blocks 4096 --runs 3 --threads 1,2,4,8,16 --json
LD_PRELOAD=/usr/lib/libjemalloc.so.2 VELOCITY_BENCH_PRELOAD_ALLOCATOR=jemalloc \
  ./build/velocity-allocator-bench --allocator jemalloc --operations 300000 \
  --frag-blocks 4096 --runs 3 --threads 1,2,4,8,16 --json
./build/velocity-allocator-bench --allocator tcmalloc-minimal --operations 300000 \
  --frag-blocks 4096 --runs 3 --threads 1,2,4,8,16 --json
```

Schema v4 is additive: it adds `scaling_efficiency` (scaling divided by thread count),
a `contention` array for two deterministic workloads (`hot_small_class` and
`cross_thread_free` using a 64-entry SPSC handoff ring between neighboring threads), and
`partial_decommit_supported`/`partial_decommit_bytes` reclamation fields. Old schema v3
fields remain present; the baseline did not have the contention or efficiency fields.

### Root causes and implemented changes
Controlled allocator probes and source review identified the single-thread and scaling
costs:
1. Every allocator call executed shared atomic read-modify-writes on global statistics
   (`g_stats`). Removing them in a controlled probe raised single-thread alloc/free calls
   from ~22.7M to ~58.9M calls/s. Counters/byte gauges are now per-thread and folded into
   global totals on snapshot/stats queries and thread teardown (peaks remain per-thread
   high-water marks plus the folded live gauge).
2. Every cache hit/fill took a TLS spin lock; removing it in the probe raised ~67.2M
   calls/s, but the lock is retained because snapshot/verify need to freeze each cache
   without racing the owner. Lock-free cache redesign was not retained because it requires
   a verification protocol change and showed no clear end-to-end win.
3. Cache misses/overflow took padded per-class `pthread_mutex_t` locks for slab lists and
   global free lists. Class locks are now 64-byte padded/aligned and O(1) class mapping
   replaced the linear size-class scan. Batch refill/flush and flush-on-overflow were
   measured and reverted because they change documented per-thread cache ownership/cap
   semantics (cap 16/class) covered by allocator tests.
4. Small-block free/alloc rewrote immutable header fields and used a `pthread_once` call on
   every operation. `ensure_ready()` now has a registered fast path, immutable small-block
   header fields are not rewritten, and only `magic`/`requested` are updated atomically
   (`requested`/`magic` are atomic for TSan-clean concurrent snapshot/verify reads).
5. Partial-slab page `madvise` decommit was evaluated and **not implemented**: slab metadata
   is embedded at the mapping base, free-list links live in freed block payloads, blocks can
   straddle pages, and TLS-cached blocks must remain readable for magic/ownership checks.
   Decommitting any page containing live, free-list, metadata, or cached blocks would corrupt
   allocator state or break verification; only completely idle slabs are unmapped in O(1).
   Schema v4 reports `partial_decommit_supported=false` and `partial_decommit_bytes=0`.
   Full-slab reclamation returns process RSS to baseline (below).

### Single-thread latency and throughput (median P50 / P95 / P99 ns; throughput calls/s)
| Allocator / tree | malloc | free | realloc | Logical ops/s | Allocator calls/s | ns/call |
|---|---|---|---|---|---|---|
| velocity before (schema v3, e23b2ac) | 111 / 157 / 200 | 82 / 111 / 143 | 71 / 472 / 754 | 14,569,999 | 14,594,865 | 68.52 |
| velocity after inv 1 (schema v4) | 52 / 74 / 119 | 57 / 74 / 100 | 41 / 400 / 733 | 27,081,397 | 27,127,616 | 36.86 |
| velocity after inv 2 (schema v4) | 52 / 78 / 120 | 57 / 77 / 105 | 41 / 396 / 700 | 25,998,985 | 26,043,357 | 38.40 |
| glibc after inv 1 | 112 / 224 / 297 | 60 / 91 / 120 | 179 / 468 / 874 | 10,330,204 | 10,347,835 | 96.64 |
| jemalloc after inv 1 | 32 / 42 / 107 | 39 / 49 / 113 | 72 / 309 / 636 | 34,499,905 | 34,558,785 | 28.94 |
| tcmalloc-minimal after inv 1 | 41 / 61 / 89 | 36 / 52 / 64 | 50 / 305 / 621 | 48,377,819 | 48,460,384 | 20.64 |

Velocity single-thread logical throughput improved from 14.57M to 27.08M ops/s (~1.86x,
inv 2 26.00M / ~1.78x) and malloc/free/realloc P50 dropped from 111/82/71 ns to 52/57/41 ns.
Jemalloc and tcmalloc-minimal remain faster on raw single-thread latency/throughput; no
allocator-superiority claim is made.

### Multithread scaling (allocator calls/s; scaling vs 1T; efficiency = scaling/threads)
Before values are from schema v3 at commit `e23b2ac`. After values are invocation 1;
invocation 2 runs are noted for repeatability.

| Allocator / tree | 1T | 2T | 4T | 8T | 16T (oversubscribed) |
|---|---|---|---|---|---|
| velocity before (calls/s) | 14,906,717 | 9,006,630 | 11,131,717 | 11,581,039 | n/a |
| velocity before scaling | 1.00 | 0.60 | 0.75 | 0.78 | n/a |
| velocity after inv 1 (calls/s) | 23,799,257 | 37,549,760 | 64,146,084 | 71,882,839 | 66,028,195 |
| velocity after inv 1 scaling / eff. | 1.00 / 1.00 | 1.58 / 0.79 | 2.70 / 0.67 | 3.02 / 0.38 | 2.77 / 0.17 |
| velocity after inv 2 scaling / eff. | 1.00 / 1.00 | 1.66 / 0.83 | 2.35 / 0.59 | 2.83 / 0.35 | 2.65 / 0.17 |
| glibc after inv 1 scaling / eff. | 1.00 / 1.00 | 1.40 / 0.70 | 2.73 / 0.68 | 3.42 / 0.43 | 0.79 / 0.05 |
| jemalloc after inv 1 scaling / eff. | 1.00 / 1.00 | 1.62 / 0.81 | 2.38 / 0.59 | 3.73 / 0.47 | 3.26 / 0.20 |
| tcmalloc-minimal after inv 1 scaling / eff. | 1.00 / 1.00 | 1.62 / 0.81 | 2.21 / 0.55 | 3.14 / 0.39 | 2.64 / 0.17 |

Velocity multithread scaling moved from sublinear (0.60–0.78x at 2/4/8T) to 1.58–1.66x at
2T, 2.35–2.70x at 4T and 2.83–3.02x at 8T across the two invocations, close to the
production allocators at 4/8T on this host. 16T oversubscription is noisy (glibc inv 1
collapsed to 0.79x, demonstrating host scheduling variance). Per-call timer overhead was
~27–30 ns P50/P95/P99 and is included in latency numbers.

### Contention workloads (schema v4, invocation 1; scaling vs 1T)
| Allocator | hot_small_class 1T/2T/4T/8T/16T | cross_thread_free 1T/2T/4T/8T/16T |
|---|---|---|
| velocity | 1.00 / 0.72 / 0.91 / 1.59 / 2.97 | 1.00 / 0.26 / 0.46 / 0.79 / 0.73 |
| glibc | 1.00 / 2.05 / 0.88 / 1.47 / 3.05 | 1.00 / 0.15 / 0.19 / 0.27 / 0.31 |
| jemalloc | 1.00 / 0.72 / 0.96 / 1.10 / 1.98 | 1.00 / 0.16 / 0.33 / 0.51 / 0.57 |
| tcmalloc-minimal | 1.00 / 1.72 / 0.93 / 1.23 / 2.01 | 1.00 / 0.20 / 0.30 / 0.41 / 0.59 |

`hot_small_class` has all threads hammering one 64-byte size class (cache/class-lock
contention); velocity scales to 1.59x at 8T and 2.97x at 16T (inv 2: 1.84x / 3.21x), with
first-order contention still limiting efficiency (0.20/0.19). `cross_thread_free` hands
blocks to the next thread through a 64-slot SPSC ring and forces cross-thread frees; every
allocator degrades at 2T due to cross-cache ownership transfer and ring/scheduler overhead,
and velocity remains below 1T at 8T (0.79x inv 1, 0.70x inv 2). Both contention workloads
include ring atomics and `sched_yield` spin waits, so absolute rates are microbenchmark
harness numbers, not application claims.

### Fragmentation, RSS and slab reclamation (after inv 1; inv 2 RSS identical)
| Allocator | Requested live bytes | Usable bytes | Usable overhead | RSS before kB | RSS at peak kB | RSS after free kB | VmHWM peak/final kB |
|---|---|---|---|---|---|---|---|
| glibc | 4,343,014 | 4,366,704 | 1.005455 | 10,644 | 10,680 | 10,680 | 12,524 / 14,596 |
| velocity | 4,343,014 | 4,701,120 | 1.082456 | 2,964 | 13,384 | 2,964 | 13,644 / 13,644 |
| jemalloc | 4,343,014 | 4,701,120 | 1.082456 | 18,656 | 18,848 | 18,848 | 18,848 / 19,212 |
| tcmalloc-minimal | 4,343,014 | 4,648,736 | 1.070394 | 18,368 | 18,400 | 18,400 | 20,936 / 22,408 |

Velocity before fragmentation RSS was 2,940 / 13,360 / 2,940 kB (before/peak/after) and
165 slabs / 10,813,440 bytes were mapped at peak and reclaimed after free+flush (ratio 1.0,
0 retained, 256 cached blocks -> 0 after flush, `verify_ok=true`). After Phase 17 the same
165 slabs / 10,813,440 bytes were reclaimed in both invocations (`slab_reclamation_ratio=1.0`,
`slab_retention_ratio=0.0`, `partial_decommit_supported=false`,
`partial_decommit_bytes=0`); per-run RSS returned to 2,964 kB after free+flush, far below
glibc/jemalloc/tcmalloc-minimal retention. VmHWM is process-lifetime and includes warm-up
and all benchmark phases.

### Phase 17 limitations
- Non-isolated 4C/8T host; 16T is oversubscribed and variance is visible (glibc inv 1
  anomaly); `hot_small_class` and `cross_thread_free` include harness ring/yield overhead.
- Baseline schema v3 lacks contention and scaling-efficiency fields; after data is schema v4
  and was run twice in independent processes for repeatability.
- Velocity still trails jemalloc/tcmalloc-minimal in raw single-thread latency and
  throughput, and cross-thread-free contention remains weak.
- No partial-slab `madvise` decommit; full-slab reclamation only. Timer overhead is included
  and these are synthetic microbenchmarks — no game/frame-time claim is made.

## Phase 18 Velocity Memory cross-thread performance (Unreleased)
Environment: same CachyOS x86_64 host (kernel `7.4.0-1-cachyos`, Intel i5-1145G7 4C/8T,
15 GiB RAM), GCC 16.2.1 Release build. Compare binaries were built with identical flags
(`-O3 -DNDEBUG -Wall -Wextra -Wpedantic -Werror -pthread -Iinclude -D_GNU_SOURCE ... -ldl`):
`/tmp/opencode/bench_p18` linked the Phase 18 `src/alloc/alloc.c`, and
`/tmp/opencode/bench_p17` linked the exact Phase 17 allocator copy
(`/tmp/opencode/alloc_head.c`) with the same schema-v5 benchmark harness, so Phase 17 vs
Phase 18 differs only in the allocator implementation. Reference allocators: glibc 2.44,
jemalloc 5.4.0 (isolated `LD_PRELOAD`), gperftools 2.19.3 tcmalloc and tcmalloc-minimal
(`libtcmalloc*.so.4`, package files reported as `.4.6.10`); mimalloc is unavailable on the
host (`libmimalloc.so` not found, probe reports explicit unavailable reason). Each allocator
ran in an independent process per invocation; each invocation used `--operations 300000
--frag-blocks 4096 --runs 3 --threads 1,2,4,8 --json` (warm-up + 3 measured runs per phase;
one timer pair for throughput, per-call latencies include timer overhead). Schema 5 is an
additive extension over schema 4 preserving all existing fields/workloads/seeds and adding
four contention workloads (`hot_small_classes`, `batched_handoff`,
`remote_free_exchange`, `thread_churn`); legacy `hot_small_class` and `cross_thread_free`
are retained. A schema-v4 starting-point baseline was also captured before the Phase 18
harness changes (`/tmp/opencode/p18_base_*.json`, 2 invocations x 3 runs); it is reported
separately where schemas differ.

Two host profiles were recorded without closing applications or changing power settings:
- **Profile A (real desktop load, primary practical)**: 3 independent replications x 6
  allocators = 18 invocations, 40.1 s total, order per replication: velocity_p18,
  velocity_p17, glibc, jemalloc, tcmalloc, tcmalloc-minimal (2026-12-29
  19:14:25–19:15:05 +0300). Background apps: Firefox/Isolated Web Co, opencode, serein,
  Xorg, alacritty. Loadavg 1 min median 1.78 (range 0.57–1.83; start 0.57, end 1.85);
  average CPU frequency median 2,000.25 MHz (range 1,500.5–2,001.4); TCPU median 50.05 °C
  (47.05–53.05), package median 50.0 °C (47–53); governor `powersave`, `no_turbo=0`,
  platform profile empty, all cooling `cur_state=0`; MemAvailable 10.0/9.98 GiB
  start/end, swap free 15,998,972 kB constant. All 18 JSONs schema 5, verify_ok=true,
  zero stderr.
- **Profile B (lower-background diagnostic reference, reversed order)**: 5 independent
  replications x 6 allocators = 30 invocations, 66.1 s total, order per replication:
  tcmalloc-minimal, tcmalloc, jemalloc, glibc, velocity_p17, velocity_p18 (2026-12-29
  19:15:16–19:16:23 +0300). Same foreground desktop apps remained running (fully quiescent
  isolation was not attempted because the policy forbids automatically closing user apps);
  loadavg 1 min median 2.52 (range 1.64–3.09; start 1.64, end 3.09); average frequency
  median 1,999.85 MHz (range 1,699.5–2,016.6); TCPU median 53.05 °C (49.05–57.05), package
  median 53.0 °C (48–57); same governor/cooling/power settings; MemAvailable
  9.99/9.96 GiB start/end. All 30 JSONs schema 5, verify_ok=true, zero stderr.
- `/proc/pressure/*` is absent on this host/kernel invocation (PSI unavailable).
  Hardware-sampling profiling (`perf record`) is blocked by `kernel.perf_event_paranoid=2`;
  `perf stat` works and was used for isolated controlled probes.

### Root causes and profiling evidence
1. The legacy 64-slot SPSC handoff workloads (`cross_thread_free`, `batched_handoff`) are
   dominated by ring atomics/`sched_yield` handoff and collapse at 2T for every allocator
   (including glibc/jemalloc/tcmalloc), so they are poor signals of allocator-only remote-free
   work. Velocity TLS hits were already ~100% in that workload.
2. Isolated producer/consumer probes exposed per-class mutex contention on cache overflow
   and allocation misses. Repeated 5-run medians (2T, 300k operations, calls/s) on the same
   machine:
   - mode4 batch1: base 5.09M, remote batching 5.40M, padded spinlock 5.78M,
     remote+spin 7.10M.
   - mode4 batch64: base 7.28M, remote 10.46M, spin 10.42M, remote+spin 14.11M.
   - mode5 batch1: base 2.20M, remote 3.95M, spin 3.22M, remote+spin 5.99M.
   - mode5 batch64: base 2.27M, remote 8.40M, spin 6.37M, remote+spin 9.95M.
   Controlled `perf stat -e cycles,instructions,cache-misses,branches,branch-misses
   --repeat 3 -- /tmp/opencode/pc_{base,rs} 5 2 300000 64` (mode5 batch64) measured:
   baseline 582,287,697 cycles (±3.94%), 116,837,787 instructions, 7,773 cache misses,
   30,785,430 branches, 378,153 branch misses, 0.2412 s ±0.0100; Phase 18
   243,297,906 cycles (±6.08%), 87,548,386 instructions, 5,144 cache misses, 20,518,143
   branches, 138,155 branch misses, 0.06636 s ±0.00354 (~3.6x faster, fewer branches/misses).
3. A class-lock-only spinlock without remote batching gave no consistent standard
   benchmark gain and did not fix the legacy ring collapse; it was recorded and the combined
   remote-batching + spinlock design retained only after the isolated producer/consumer
   probes and sanitizer tests above.

### Implemented allocator changes
- Small-block headers store the allocating thread's TLS-cache token (`span_or_align`, written
  before ACTIVE release and read after ACTIVE acquire; compared only for pointer inequality,
  never dereferenced). Stale/reused TLS addresses safely degrade to the same-thread path.
- On a full cache overflow for a block allocated by another thread, `tls_overflow_remote`
  takes the class lock then the cache lock, pushes all cached blocks (<=16) to global slab
  free lists in one class-lock acquisition, and inserts the newly freed block as cache entry
  0. Cache cap 16/class, ownership and `outstanding` slab accounting are preserved.
- Per-class locks are 64-byte-padded atomic spinlocks (`vel_class_lock`, 64 bytes verified by
  `_Static_assert`; atomic exchange acquire, relaxed spin with x86 pause, `sched_yield`
  fallback after 128 spins, release unlock).
- Same-thread overflow keeps the one-block global push; batch TLS refill, same-thread batch
  flush, and owner-aware remote-free-into-allocator-cache were rejected because they change
  documented cache/lifetime/test semantics. Partial-slab `madvise` remains unimplemented
  (embedded metadata, inline free-list links, page-straddling blocks, readable TLS-cached
  headers; schema reports `partial_decommit_supported=false`/`bytes=0`).

### Standard workload summary (profiles A/B; medians across independent process reps)
Each cell is the median of the benchmark's per-invocation median of 3 runs. RSS is per-run
after free+flush; retained/cached/reclaim metrics are Velocity-specific. `realloc p95/p99`
and allocator `verify_ok` are included for completeness.

**Profile A (3 reps)**
| Allocator | 1T Mops/s | 2T | 4T | 8T | 8T eff | free P50/P95/P99 ns | malloc P50/P95/P99 ns | realloc P95/P99 ns | RSS after kB | retained | cached | reclaim ratio | verify |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| velocity Phase 18 | 27.16 | 44.04 | 61.03 | 91.67 | 0.420 | 54/61/80 | 49/60/89 | 311/533 | 2,940 | 0 | 0 | 1.000 | true |
| velocity Phase 17 | 27.42 | 45.52 | 60.01 | 95.55 | 0.434 | 54/63/86 | 48/61/98 | 312/527 | 2,944 | 0 | 0 | 1.000 | true |
| glibc | 10.50 | 18.66 | 29.63 | 52.81 | 0.628 | 60/91/118 | 109/216/277 | 415/587 | 10,656 | n/a | n/a | n/a | true |
| jemalloc | 31.46 | 61.74 | 72.68 | 135.85 | 0.540 | 39/48/114 | 31/40/99 | 260/434 | 18,756 | n/a | n/a | n/a | true |
| tcmalloc | 43.43 | 85.28 | 103.68 | 145.86 | 0.420 | 36/40/44 | 40/52/70 | 234/428 | 18,968 | n/a | n/a | n/a | true |
| tcmalloc-minimal | 45.29 | 85.56 | 106.56 | 188.37 | 0.519 | 36/39/44 | 39/52/70 | 234/404 | 18,412 | n/a | n/a | n/a | true |

**Profile B (5 reps)**
| Allocator | 1T Mops/s | 2T | 4T | 8T | 8T eff | free P50/P95/P99 ns | malloc P50/P95/P99 ns | realloc P95/P99 ns | RSS after kB | retained | cached | reclaim ratio | verify |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| velocity Phase 18 | 26.71 | 43.86 | 61.60 | 98.10 | 0.450 | 54/61/82 | 49/60/91 | 330/594 | 2,940 | 0 | 0 | 1.000 | true |
| velocity Phase 17 | 27.70 | 45.56 | 58.17 | 80.20 | 0.359 | 54/64/84 | 48/62/97 | 314/531 | 2,944 | 0 | 0 | 1.000 | true |
| glibc | 10.49 | 16.56 | 32.29 | 51.91 | 0.631 | 60/90/116 | 109/215/277 | 410/566 | 10,656 | n/a | n/a | n/a | true |
| jemalloc | 31.02 | 35.85 | 76.03 | 138.43 | 0.551 | 39/49/114 | 31/40/109 | 266/471 | 18,788 | n/a | n/a | n/a | true |
| tcmalloc | 43.77 | 54.79 | 104.46 | 168.17 | 0.480 | 36/40/45 | 40/52/72 | 244/431 | 18,964 | n/a | n/a | n/a | true |
| tcmalloc-minimal | 43.42 | 56.73 | 105.58 | 151.33 | 0.505 | 36/40/45 | 39/52/69 | 236/425 | 18,380 | n/a | n/a | n/a | true |

Single-thread Phase 18 vs Phase 17 summary latency/throughput changes were small: Profile A
logical throughput 32.50M -> 32.06M (-1.4%), Profile B 32.54M -> 32.03M (-1.5%) (summary
single-thread workload differs from the scaling-phase 1T column above); free P95/P99
61/80 vs 63/86 ns (A) and 61/82 vs 64/84 ns (B), malloc P95 60 vs 61/62 ns, realloc P95/P99
within ambient noise (A 311/533 vs 312/527; B 330/594 vs 314/531). This is treated as a
small token-maintenance/branch cost on ordinary paths, not a regression in correctness or a
meaningful throughput loss relative to the contention gains; the standard 8T scaling varied
widely across profiles (91.67 vs 95.55 A; 98.10 vs 80.20 B), so no standard-workload scaling
claim is made.

Fragmentation/reclamation (identical medians in A and B for Velocity): RSS before/peak/after
2,940/13,360/2,940 kB; usable overhead ratio 1.082 (4,343,014 requested / 4,701,120 usable);
165 slabs / 10,813,440 bytes at peak -> 0 after free+flush; `slab_reclamation_ratio=1.0`,
`slab_retention_ratio=0.0`, retained 0, cached 0, `partial_decommit_supported=false`,
`partial_decommit_bytes=0`. Competitor after-free RSS medians: glibc 10,656 kB; jemalloc
18,756 kB (A) / 18,788 kB (B); tcmalloc 18,968/18,964 kB; tcmalloc-minimal 18,412/18,380 kB.
Usable overhead: glibc 1.005, jemalloc 1.082, tcmalloc/tcmalloc-minimal 1.070.

### Contention workloads (allocator calls/s in millions; median across reps; 1T/2T/4T/8T)
| Profile | Allocator | hot_small_class | cross_thread_free | hot_small_classes | batched_handoff | remote_free_exchange | thread_churn |
|---|---|---|---|---|---|---|---|
| A | velocity Phase 18 | 60.41 / 34.79 / 50.88 / 85.48 | 44.98 / 8.23 / 14.02 / 27.72 | 58.26 / 31.64 / 98.87 / 73.69 | 47.65 / 24.18 / 21.39 / 38.72 | 36.02 / 12.07 / 13.18 / 16.39 | 6.27 / 7.54 / 8.04 / 8.99 |
| A | velocity Phase 17 | 61.41 / 33.94 / 49.08 / 86.34 | 45.47 / 8.97 / 14.13 / 27.07 | 59.89 / 32.48 / 61.34 / 78.62 | 47.85 / 14.79 / 22.00 / 36.00 | 31.48 / 10.55 / 10.14 / 15.79 | 5.62 / 5.39 / 5.77 / 6.33 |
| A | glibc | 158.35 / 307.35 / 120.34 / 195.98 | 106.58 / 12.21 / 16.68 / 26.94 | 164.96 / 198.92 / 276.85 / 205.01 | 133.37 / 84.26 / 18.67 / 30.52 | 121.78 / 17.28 / 25.25 / 38.33 | 25.25 / 18.82 / 26.97 / 15.86 |
| A | jemalloc | 200.91 / 133.77 / 160.91 / 201.23 | 86.81 / 11.59 / 19.72 / 37.94 | 105.83 / 92.58 / 135.35 / 201.26 | 119.76 / 21.20 / 45.28 / 47.88 | 75.46 / 58.16 / 42.61 / 62.56 | 8.65 / 15.38 / 23.08 / 27.48 |
| A | tcmalloc | 198.71 / 125.71 / 299.10 / 208.80 | 87.74 / 9.62 / 18.56 / 34.46 | 143.88 / 99.25 / 166.56 / 210.29 | 120.99 / 15.61 / 35.72 / 46.65 | 108.05 / 15.44 / 26.45 / 43.08 | 21.15 / 26.21 / 41.74 / 47.62 |
| A | tcmalloc-minimal | 211.81 / 127.69 / 179.65 / 193.65 | 95.58 / 9.19 / 16.93 / 32.81 | 146.58 / 117.64 / 148.10 / 205.05 | 126.71 / 16.15 / 30.99 / 43.95 | 113.53 / 14.03 / 28.07 / 38.22 | 23.52 / 29.75 / 41.01 / 47.72 |
| B | velocity Phase 18 | 60.49 / 32.18 / 49.01 / 86.91 | 44.64 / 9.26 / 15.98 / 26.41 | 58.18 / 63.01 / 58.18 / 81.39 | 47.38 / 16.87 / 24.86 / 36.55 | 35.68 / 13.68 / 14.31 / 17.64 | 6.12 / 7.47 / 7.97 / 9.04 |
| B | velocity Phase 17 | 61.18 / 34.12 / 53.69 / 88.25 | 45.18 / 9.96 / 15.54 / 26.93 | 59.59 / 29.09 / 59.17 / 82.47 | 48.65 / 15.36 / 24.16 / 35.44 | 31.91 / 10.97 / 12.03 / 16.88 | 5.58 / 5.44 / 5.83 / 6.26 |
| B | glibc | 160.01 / 285.08 / 125.44 / 195.96 | 107.08 / 12.23 / 17.62 / 25.06 | 164.51 / 327.59 / 276.32 / 201.38 | 132.87 / 29.83 / 19.21 / 32.44 | 126.63 / 17.29 / 25.35 / 37.10 | 25.11 / 20.10 / 27.78 / 15.07 |
| B | jemalloc | 201.94 / 137.53 / 157.29 / 192.51 | 87.67 / 11.10 / 20.97 / 38.56 | 107.13 / 96.79 / 139.59 / 201.90 | 119.80 / 21.20 / 43.87 / 62.14 | 75.58 / 30.04 / 39.72 / 62.31 | 8.80 / 15.64 / 23.05 / 27.96 |
| B | tcmalloc | 198.52 / 123.42 / 218.87 / 233.32 | 91.51 / 9.54 / 18.51 / 35.62 | 145.12 / 116.25 / 165.64 / 221.08 | 119.69 / 17.57 / 31.43 / 47.03 | 107.76 / 16.43 / 29.11 / 42.05 | 22.76 / 23.82 / 42.38 / 47.39 |
| B | tcmalloc-minimal | 215.62 / 137.38 / 171.09 / 193.64 | 95.14 / 10.41 / 18.82 / 33.97 | 146.70 / 114.88 / 144.39 / 200.61 | 127.88 / 15.90 / 26.01 / 43.77 | 115.70 / 16.50 / 27.85 / 41.10 | 23.73 / 29.63 / 40.57 / 48.36 |

Phase 17 -> Phase 18 contention medians (showing gain beyond run-to-run spread):
- `remote_free_exchange` (bulk alloc/remote-free rounds using cross-thread barriers):
  Profile A +14.4% / +14.4% / +30.0% / +3.8% at 1/2/4/8T; Profile B +11.8% / +24.7% /
  +19.0% / +4.5%. 1T also improves because the freeing thread uses remote-aware overflow
  path when exchanging blocks.
- `thread_churn` (repeated create/join waves exiting with populated caches): Profile A
  +11.5% / +40.0% / +39.4% / +42.1% at 1/2/4/8T; Profile B +9.7% / +37.2% / +36.7% / +44.2%.
- `batched_handoff` was noisy (A +63.5% at 2T but -2.8% at 4T; B +9.8%/+2.9%/+3.1% at
  2/4/8T), and `hot_small_classes` / `hot_small_class` / legacy `cross_thread_free` showed
  no consistent Phase 18 gain (some values within or below noise). These workloads include
  ring/barrier/yield and scheduler noise; no gain is claimed for them.
- Velocity still trails glibc/jemalloc/tcmalloc variants in raw single-thread throughput/
  latency and most contention workloads; Phase 18's measurable improvement is specifically
  remote-free-heavy bulk exchange and thread churn, matching the isolated producer/consumer
  probe (~3.6x faster under `perf stat`).

### Phase 18 limitations
- Non-isolated desktop host for both profiles; Profile B is lower-background/reversed-order
  reference but still has user apps running (not quiescent). No app closing or power policy
  changes were made. Short contention phases (tens of ms) show substantial run-to-run and
  process-to-process variance; several workloads are dominated by harness ring/barrier/
  scheduler overhead, so medians and spread were recorded rather than single-run claims.
- `perf record` sampling is blocked (`perf_event_paranoid=2`); `perf stat` counters and
  repeated isolated producer/consumer probes provide the low-level evidence. PSI absent.
- mimalloc unavailable on host; benchmark matrix has 5 allocators (velocity Phase 17/18,
  glibc, jemalloc, tcmalloc, tcmalloc-minimal).
- Schema-v4 starting baseline used the pre-Phase-18 harness and lacks the four new
  contention workloads; Phase 17 vs Phase 18 comparisons use the same schema-v5 harness and
  binaries built with identical flags. Existing schema-v4 fields are preserved additively.
- No partial-slab `madvise` decommit; full-slab reclamation only. Timer overhead is included
  and these are synthetic microbenchmarks — no game/frame-time claim is made.
