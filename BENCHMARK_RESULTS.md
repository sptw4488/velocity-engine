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

## Phase 19 Velocity Memory steady-state validation (Unreleased)
Started from clean Phase 18 commit `19ca96f92da02efb1617ca6d151ed494e1f60eb3` on
CachyOS x86_64 (kernel `7.4.0-1-cachyos`, Intel i5-1145G7 4C/8T, 15 GiB RAM), GCC 16.2.1
Release, Clang 23.1.7 available, glibc 2.44. Velocity code in `src/alloc/alloc.c` is
byte-identical to Phase 18 (`sha256 31f43072b35252dfecd936da183ee54b76f03f26949d085d1dde8b866a3985c6`
equals `HEAD:src/alloc/alloc.c`); no allocator optimization was accepted in Phase 19. The
static comparison binaries `/tmp/opencode/p19/bench_p19` and `/tmp/opencode/p19/bench_p18`
are byte-identical (`sha256 d55f8fcb8940b9da324fd3f14706bd123ff77deb4f60254039fe4f5675af8991`),
so `velocity_p19` vs `velocity_p18` is an A/A control. The CMake-built benchmark links
`libvelocityalloc.so` as a shared library and adds ~17% per-call overhead versus the static
comparison binary; the Phase 19 matrix therefore uses identical statically linked harness
binaries for every allocator (same GCC flags and harness source) so the comparison is not
confounded by linkage. That is a measurement artifact, not an allocator behavioral difference.

### Schema 6 harness and steady-state methodology
Schema 6 is an additive extension over schema 5: `BENCH_SCHEMA_VERSION` is 6 and every
schema-5 field, workload, seed and default behavior is preserved. New additive JSON objects
`steady_state` and `harness_control` are always emitted (disabled/empty with default CLI
usage), with `steady_state.workload_count` and `harness_control.control_count` reporting the
actual selected counts. New CLI options (documented in `src/alloc/allocator_bench.c`):
- `--steady-ms N`: enable sustained workloads for N ms per workload/thread count
  (`0` default disables; positive clamped 10..60000).
- `--steady-warmup-ms N`: untimed warm-up per steady case (default max(10, steady-ms/5)
  capped at steady-ms).
- `--steady-threads LIST`: thread counts for steady phases (default same as `--threads`).
- `--steady-workloads LIST|all`: workload names or `all` (default `all`).
- `--control-ms N`: harness-only controls (`0` when steady disabled, otherwise default
  `--steady-ms`; clamped 5..60000).

Nine deterministic sustained workloads cover same-thread mixed alloc/free/realloc
(`same_thread_mixed`), multiple small/medium/larger size classes (`multi_class_mix`),
sustained high-live-set pressure (`sustained_pressure`), class cache refill/overflow/drain
(`class_cache_cycle`), balanced MPMC handoff (`mpmc_handoff_balanced`), bulk remote-free
exchange (`remote_free_exchange_sustained`), producer/consumer imbalance in both directions
(`pc_imbalance_producers`, `pc_imbalance_consumers`) and sustained create/join churn
(`thread_churn_sustained`). Workers are time-bounded and check the clock per burst/retry
(64-op same-thread bursts, 64-slot MPMC burst batches of 16 blocks/4 batches, exchange
batches of 512 ops per barrier round), not per operation. MPMC uses a preallocated 256-slot
64-byte-padded Vyukov-style bounded batch queue (320-byte slots); exchange uses preallocated
block arrays and barriers per batch; all worker argument structures are 64-byte aligned and
preallocated. Each steady workload runs warm-up then measures sustained elapsed time, total
allocator calls, logical ops, calls/s, logical ops/s, ns per allocator call, scaling vs 1T
and scaling efficiency. Output includes content marks for allocated blocks, realloc
preservation checks (only when growing/non-shrinking), a Velocity snapshot after the steady
suite and `verify_ok`; a Velocity steady run requires zero live/cached blocks and zero
current slabs after flush. In the final matrix every run reported zero live allocations,
zero cached blocks, zero current slabs, zero mapped bytes, `verify_ok=true` and zero stderr.

Four harness-only controls estimate coordination overhead without allocator calls:
`same_thread_metadata_only` (size schedule/rng/burst/slot work), `mpmc_queue_only`
(preallocated queue enqueue/dequeue only), `exchange_barrier_only` (barriers and block-array
coordination only) and `thread_churn_create_join` (thread create/join lifecycle only). They
are reported separately with `auto_subtracted: false`, are never subtracted automatically
from allocator timings, and do not capture branch/cache/false-sharing effects or memory
footprint; they only bound part of harness cost. Steady timings and controls use medians
across independent process replications.

### Measurement conditions (final matrix)
The final matrix ran 2026-12-30 +0300 using independent processes per allocator with
counterbalanced order, `--json` output parsed for every run (`rc=0`, zero stderr,
`verify_ok=true`). `mimalloc` probe failed explicitly:
`allocator 'mimalloc' is not loadable (tried 3 library names): libmimalloc.so: cannot open shared object file`.
Allocator versions: glibc 2.44, jemalloc 5.4.0, gperftools 2.19.3 tcmalloc /
tcmalloc-minimal (`libtcmalloc*.so.4`, package files `.4.6.10`).

- **Profile A (real desktop load, primary)**: 3 replications x 6 allocators = 18 invocations,
  03:19:54–03:27:34 +0300 (450.7 s total; 24.3–26.0 s per invocation). Options:
  `--operations 300000 --frag-blocks 4096 --runs 3 --threads 1,2,4,8 --steady-ms 500
  --steady-warmup-ms 100 --control-ms 100 --steady-threads 1,2,4,8 --steady-workloads all --json`.
  Order per replication: velocity_p19, velocity_p18, glibc, jemalloc, tcmalloc,
  tcmalloc-minimal. Desktop apps remained active: Firefox/Isolated Web Co, WebExtensions,
  opencode, serein, alacritty, Xorg, Utility Process, RDD Process (plus matrix/background
  processes); no apps closed. Loadavg 1 min median 3.40 (range 1.43–4.15; start 1.43, end
  3.98); average CPU frequency median 1,261.45 MHz (range 1,075.0–1,800.5); thermal zone
  median 60.05 °C (55.05–61.05), package median 59.0 °C (55–60); MemAvailable median
  11,479,512 kB (range 11,221,996–11,501,568), swap free 15,660,344 kB at start; CPU
  utilization median 44.7% (43.15–45.4); governor `powersave`, `no_turbo=0`, platform
  profile empty, all cooling devices `cur_state=0`, PSI unavailable (`/proc/pressure/*`
  absent). All 18 JSONs schema 6, verify_ok=true, zero stderr.
- **Profile B (lower-background reference, reversed order, NOT isolated)**: 5 replications x
  6 allocators = 30 invocations, 03:27:37–03:40:28 +0300. Same options; reversed order per
  replication: tcmalloc-minimal, tcmalloc, jemalloc, glibc, velocity_p18, velocity_p19. Same
  desktop apps remained running and power settings were unchanged, so this is a
  lower-background/reversed-order reference, not a quiescent/isolated profile. Loadavg 1 min
  median 3.705 (range 2.0–5.45; start 4.04, end 4.93); frequency median 1,260.6 MHz (848.3–
  1,801.0); thermal zone median 60.05 °C (59.05–61.05), package median 59.0 °C (58–60);
  MemAvailable median 11,484,022 kB (range 11,434,980–11,521,480), swap free 15,660,432 kB
  at start; CPU utilization median 44.775% (43.09–45.5); same governor/cooling/power
  settings and PSI unavailable. All 30 JSONs schema 6, verify_ok=true, zero stderr.
- **16T oversubscribed stress (clearly marked, not a scaling claim)**: 2 replications x 6 =
  12 invocations, 03:40:29–03:41:17 +0300. Options: `--operations 1000 --frag-blocks 64
  --runs 1 --threads 1 --steady-ms 300 --steady-warmup-ms 60 --control-ms 50
  --steady-threads 16 --steady-workloads all --json`; order same as A. Loadavg 1 min median
  7.525 (range 4.03–8.75; start 4.03, end 8.29); frequency median 1,210.15 MHz (925.6–
  1,556.9); thermal zone median 62.05 °C (60.05–63.05), package median 60.0 °C (58–61);
  MemAvailable median 11,381,726 kB (range 11,361,852–11,457,960); CPU utilization median
  90.89% (87.85–91.55); same power settings/apps. All 12 JSONs schema 6, verify_ok=true,
  zero stderr; high spread expected on 4C/8T.

### Standard summary medians (Phase 19 matrix)
Each cell is the median of per-invocation medians across replications (Profile A 3 reps,
Profile B 5 reps, 16T 2 reps with 1000 measured ops and 1 run). `1T Mlog/s` is summary logical
throughput; `reclaim` is Velocity `slab_reclamation_ratio`; `verify` is allocator verify
status. Velocity summary RSS before/peak/after is 2,992/13,412/2,992 kB in A and B, peak
VmHWM 13,552 kB (A) / 13,556 kB (B), overloaded 16T 2,288/3,756/2,288 kB, peak 4,640 kB;
165 slabs (10,813,440 bytes) reclaim to 0 (ratio 1.000), retained 0, cached 256 -> 0 after
flush, usable overhead 1.0825 (16T: 23 slabs -> 0, cached 28 -> 0, overhead 1.0886). All
runs share `partial_decommit_supported=false` / `partial_decommit_bytes=0`.

**Profile A**

| Allocator | 1T Mlog/s | malloc P50/95/99 ns | free P50/95/99 ns | realloc P50/95/99 ns | RSS before/peak/after kB | peak VmHWM kB | overhead | reclaim | verify |
|---|---|---|---|---|---|---|---|---|---|
| velocity P19 (A/A) | 32.06 | 48/59/88 | 54/61/81 | 39/317/574 | 2992/13412/2992 | 13552 | 1.0825 | 1.000 | true |
| velocity P18 | 32.45 | 48/59/87 | 54/61/81 | 39/315/555 | 2992/13412/2992 | 13564 | 1.0825 | 1.000 | true |
| glibc | 11.29 | 109/216/278 | 60/90/117 | 173/410/575 | 10640/10676/10676 | 12436 | 1.0055 | n/a | true |
| jemalloc | 34.67 | 31/40/103 | 38/47/111 | 71/262/456 | 18628/18904/18904 | 18904 | 1.0825 | n/a | true |
| tcmalloc | 47.67 | 40/52/73 | 37/42/49 | 43/237/438 | 18900/18904/18904 | 21392 | 1.0704 | n/a | true |
| tcmalloc-minimal | 49.54 | 39/52/67 | 36/40/44 | 41/233/414 | 18320/18352/18352 | 20852 | 1.0704 | n/a | true |

**Profile B**

| Allocator | 1T Mlog/s | malloc P50/95/99 ns | free P50/95/99 ns | realloc P50/95/99 ns | RSS before/peak/after kB | peak VmHWM kB | overhead | reclaim | verify |
|---|---|---|---|---|---|---|---|---|---|
| velocity P19 (A/A) | 32.27 | 48/59/88 | 54/61/80 | 39/309/527 | 2992/13412/2992 | 13556 | 1.0825 | 1.000 | true |
| velocity P18 | 32.19 | 48/59/87 | 54/61/80 | 39/315/547 | 2992/13412/2992 | 13556 | 1.0825 | 1.000 | true |
| glibc | 11.30 | 109/215/277 | 60/90/115 | 172/412/569 | 10648/10684/10684 | 12448 | 1.0055 | n/a | true |
| jemalloc | 34.94 | 31/40/104 | 38/47/112 | 72/260/455 | 18652/18784/18784 | 18824 | 1.0825 | n/a | true |
| tcmalloc | 47.44 | 40/52/71 | 36/40/44 | 40/238/423 | 18896/18900/18900 | 21392 | 1.0704 | n/a | true |
| tcmalloc-minimal | 49.20 | 39/52/68 | 36/41/46 | 41/235/413 | 18316/18348/18348 | 20868 | 1.0704 | n/a | true |

**16T oversubscribed stress**

| Allocator | 1T Mlog/s | malloc P50/95/99 ns | free P50/95/99 ns | realloc P50/95/99 ns | RSS before/peak/after kB | peak VmHWM kB | overhead | reclaim | verify |
|---|---|---|---|---|---|---|---|---|---|
| velocity P19 (A/A) | 6.13 | 93/27624/37932 | 78/106/158 | 64/666/2962 | 2288/3756/2288 | 4640 | 1.0886 | 1.000 | true |
| velocity P18 | 5.99 | 98/33356/39833 | 79/108/176 | 64/580/3072 | 2288/3756/2288 | 4640 | 1.0886 | 1.000 | true |
| glibc | 4.09 | 172/388/2428 | 93/140/168 | 393/1755/3183 | 3314/3314/3314 | 3314 | 1.0068 | n/a | true |
| jemalloc | 7.49 | 40/152/2860 | 51/144/170 | 104/616/2881 | 6420/6420/6420 | 6420 | 1.0886 | n/a | true |
| tcmalloc | 11.78 | 64/360/908 | 51/61/72 | 59/616/2517 | 10102/10102/10102 | 10102 | 1.0744 | n/a | true |
| tcmalloc-minimal | 14.03 | 56/331/812 | 48/54/68 | 63/570/2142 | 9600/9600/9600 | 9600 | 1.0744 | n/a | true |

Velocity P19 vs P18 standard summary differences are an A/A control: A 32.06 vs 32.45 Mlog/s
(-1.2%), B 32.27 vs 32.19 (+0.2%), 16T 6.13 vs 5.99 (36.3% vs 15.3% max spread); latencies
match within 1–3 ns P50/P95 and within run spread for P99/realloc; RSS/reclamation identical.
Max per-invocation spread across the three standard summary throughput/phase metrics was
11.5% (A), 12.5% (B), 36.3% (16T) for P19 (P18: 11.5%/7.7%/15.3%). No before/after claim
smaller than variance is made. Competitors still lead Velocity in raw standard throughput
and latency (tcmalloc-minimal 49.54M A, 49.20M B, 14.03M 16T; glibc trails Velocity on 1T
throughput but has lower usable overhead and retains ~10.6 MB RSS after free). Velocity's
RSS return (2,992 kB after flush, all 165 slabs reclaimed) is the clearest structural
advantage; it remains a microbenchmark advantage, not an application claim.

### Phase 19 scaling and schema-5 contention medians (allocator calls/s, millions)
Same harness/JSON fields as Phase 18; values are medians across reps; `scaling` is
1T/2T/4T/8T, each contention cell is 1T/2T/4T/8T. These phases include harness/ring/
barrier/scheduler costs (see controls) and are retained for continuity with Phase 18.

**Profile A**

| Allocator | scaling 1T/2T/4T/8T Mcalls/s | hot_small_class | hot_small_classes | cross_thread_free | batched_handoff | remote_free_exchange | thread_churn |
|---|---|---|---|---|---|---|---|
| velocity P19 (A/A) | 26.49/33.63/60.56/102.58 | 60.52/119.59/150.86/294.60 | 58.31/71.51/99.23/162.69 | 44.69/9.73/19.69/34.25 | 47.86/52.99/46.68/56.35 | 36.16/16.01/15.03/17.07 | 6.20/7.50/8.50/9.15 |
| velocity P18 | 26.85/41.53/61.66/92.90 | 60.43/117.76/150.75/298.10 | 58.11/65.37/103.50/142.94 | 44.91/10.35/19.50/33.97 | 47.45/40.30/45.84/55.57 | 35.96/15.94/15.69/17.92 | 6.14/7.50/8.54/9.18 |
| glibc | 10.40/21.11/32.04/41.47 | 160.00/320.01/472.12/662.23 | 165.27/326.09/398.60/598.40 | 104.37/12.24/22.36/35.13 | 136.17/24.41/32.20/52.92 | 125.70/23.54/36.28/46.85 | 25.02/37.29/50.56/16.21 |
| jemalloc | 30.23/61.42/73.01/131.55 | 200.87/399.80/351.38/680.15 | 106.75/211.30/311.68/428.36 | 82.89/14.10/32.10/60.92 | 120.57/39.28/63.81/82.35 | 75.05/30.57/53.45/82.12 | 9.00/16.75/23.67/27.86 |
| tcmalloc | 42.27/85.51/102.58/181.37 | 199.99/381.75/366.81/646.79 | 146.67/287.92/315.82/535.75 | 90.77/13.26/26.36/46.76 | 121.77/27.28/50.16/58.96 | 106.38/24.89/48.08/57.60 | 24.59/33.39/47.39/50.01 |
| tcmalloc-minimal | 45.07/87.52/106.05/181.27 | 212.29/421.85/428.48/699.86 | 147.86/291.18/318.45/500.46 | 97.29/13.45/25.00/48.91 | 126.07/27.43/50.84/86.98 | 115.05/23.83/42.18/58.33 | 22.68/35.38/48.24/49.59 |

**Profile B**

| Allocator | scaling 1T/2T/4T/8T Mcalls/s | hot_small_class | hot_small_classes | cross_thread_free | batched_handoff | remote_free_exchange | thread_churn |
|---|---|---|---|---|---|---|---|
| velocity P19 (A/A) | 27.38/33.43/67.60/101.66 | 60.37/120.72/150.99/295.83 | 58.23/66.29/97.12/150.65 | 44.93/10.61/20.04/32.30 | 47.68/24.42/43.32/55.62 | 36.01/15.42/14.86/17.44 | 6.23/7.52/8.32/9.14 |
| velocity P18 | 26.76/33.81/60.83/95.94 | 60.42/120.26/149.93/279.44 | 58.26/71.45/104.61/139.80 | 44.91/11.37/19.76/34.43 | 47.45/44.65/39.50/56.70 | 36.08/15.46/15.02/17.44 | 6.18/7.59/8.54/9.15 |
| glibc | 10.39/16.33/30.27/41.82 | 161.72/320.10/467.40/849.71 | 164.59/209.07/397.99/556.87 | 107.48/14.84/22.32/33.96 | 135.11/24.12/39.04/47.53 | 126.51/23.52/36.56/47.54 | 25.35/37.03/51.79/16.54 |
| jemalloc | 30.75/35.77/76.72/138.20 | 200.54/393.05/347.10/561.11 | 108.79/211.29/315.38/426.25 | 86.95/27.85/28.45/52.98 | 119.11/38.18/63.34/101.68 | 74.93/29.47/53.36/80.71 | 8.69/15.50/23.56/27.71 |
| tcmalloc | 43.35/84.80/104.79/182.95 | 199.28/399.37/375.06/530.27 | 145.99/169.70/315.31/529.61 | 92.08/13.50/25.20/45.04 | 122.01/27.41/48.94/86.01 | 107.02/78.12/45.62/56.78 | 22.56/30.31/48.05/50.46 |
| tcmalloc-minimal | 45.09/82.41/106.45/185.71 | 209.61/419.57/427.73/755.43 | 146.57/292.61/284.21/460.53 | 98.33/13.28/25.40/45.89 | 130.87/27.24/51.15/88.73 | 114.73/24.02/49.24/58.24 | 22.51/28.59/48.76/50.73 |

### Steady-state workload medians (allocator calls/s, millions; Profile A / Profile B)
Each entry is `Profile A / Profile B` medians across reps, 500 ms measured after 100 ms
warm-up per workload/thread count. Results are shown for all 9 workloads x 6 allocators x
threads 1/2/4/8. Spread for velocity_p19 across A/B reps had max values: same_thread_mixed
20.2% (B 4T), multi_class_mix 14.0% (A 4T), sustained_pressure 17.4% (B 4T),
class_cache_cycle 38.6% (B 4T), mpmc_handoff_balanced 13.4% (B 2T),
remote_free_exchange_sustained 14.1% (B 8T), pc_imbalance_producers 14.1% (B 2T),
pc_imbalance_consumers 17.1% (B 4T), thread_churn_sustained 10.4% (B 1T); competitor
class_cache_cycle and MPMC spreads were larger (up to 63.5% for velocity P18 class_cache_cycle
B 4T). No claim below spread is made.

**same_thread_mixed** (M allocator calls/s; Profile A / Profile B)

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P19 (A/A) | 44.98 / 44.76 | 83.43 / 83.44 | 162.92 / 162.48 | 197.37 / 196.54 |
| velocity P18 | 44.43 / 44.75 | 83.79 / 84.06 | 162.29 / 160.97 | 197.23 / 195.97 |
| glibc | 19.81 / 20.11 | 39.25 / 39.78 | 73.99 / 77.74 | 73.86 / 74.21 |
| jemalloc | 51.53 / 50.23 | 100.09 / 101.90 | 196.50 / 198.52 | 213.82 / 211.42 |
| tcmalloc | 71.37 / 71.51 | 136.65 / 138.21 | 264.40 / 262.85 | 311.66 / 318.54 |
| tcmalloc-minimal | 73.44 / 73.87 | 142.48 / 143.12 | 274.14 / 275.98 | 328.58 / 330.61 |

**multi_class_mix** (M allocator calls/s; Profile A / Profile B)

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P19 (A/A) | 49.30 / 48.86 | 82.76 / 83.32 | 154.02 / 159.38 | 203.72 / 202.65 |
| velocity P18 | 48.81 / 48.93 | 82.50 / 83.95 | 156.34 / 162.13 | 205.60 / 199.97 |
| glibc | 42.96 / 43.32 | 83.11 / 82.23 | 168.26 / 168.52 | 146.37 / 146.87 |
| jemalloc | 61.93 / 61.92 | 122.31 / 125.54 | 240.91 / 242.85 | 269.06 / 265.56 |
| tcmalloc | 94.25 / 94.44 | 182.43 / 183.01 | 349.66 / 349.61 | 391.46 / 408.41 |
| tcmalloc-minimal | 98.80 / 98.98 | 191.83 / 190.89 | 367.46 / 364.56 | 421.13 / 414.72 |

**sustained_pressure** (M allocator calls/s; Profile A / Profile B)

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P19 (A/A) | 54.78 / 54.77 | 102.92 / 103.74 | 203.63 / 189.72 | 228.31 / 229.48 |
| velocity P18 | 54.30 / 54.30 | 103.11 / 101.94 | 204.26 / 200.71 | 230.78 / 228.42 |
| glibc | 32.67 / 32.95 | 65.54 / 65.45 | 127.11 / 128.33 | 117.97 / 117.35 |
| jemalloc | 94.70 / 93.26 | 188.15 / 183.98 | 361.72 / 354.69 | 418.70 / 410.03 |
| tcmalloc | 112.90 / 114.02 | 220.21 / 221.45 | 433.04 / 427.73 | 466.61 / 479.84 |
| tcmalloc-minimal | 116.98 / 115.91 | 229.02 / 226.58 | 440.50 / 432.30 | 505.01 / 500.25 |

**class_cache_cycle** (M allocator calls/s; Profile A / Profile B)

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P19 (A/A) | 7.11 / 7.20 | 15.19 / 15.64 | 23.24 / 22.79 | 20.49 / 21.36 |
| velocity P18 | 7.22 / 7.18 | 15.66 / 15.50 | 22.61 / 17.41 | 17.41 / 23.11 |
| glibc | 38.03 / 38.03 | 72.21 / 72.29 | 138.14 / 137.71 | 143.52 / 149.17 |
| jemalloc | 26.69 / 26.87 | 53.07 / 51.89 | 99.30 / 102.20 | 105.19 / 104.93 |
| tcmalloc | 119.40 / 118.54 | 124.64 / 124.20 | 180.62 / 184.88 | 318.13 / 314.78 |
| tcmalloc-minimal | 118.98 / 121.03 | 124.78 / 127.97 | 181.26 / 180.14 | 321.90 / 315.97 |

**mpmc_handoff_balanced** (M allocator calls/s; Profile A / Profile B)

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P19 (A/A) | 49.64 / 49.03 | 12.79 / 12.65 | 14.76 / 15.05 | 20.16 / 20.16 |
| velocity P18 | 49.74 / 49.22 | 12.23 / 12.39 | 15.02 / 14.95 | 20.01 / 20.15 |
| glibc | 125.23 / 126.16 | 3.24 / 3.23 | 5.37 / 5.42 | 8.36 / 8.18 |
| jemalloc | 105.65 / 105.75 | 22.67 / 22.35 | 59.69 / 58.20 | 58.71 / 59.00 |
| tcmalloc | 111.93 / 114.38 | 13.14 / 13.71 | 14.57 / 14.51 | 17.59 / 17.66 |
| tcmalloc-minimal | 120.05 / 119.55 | 12.70 / 12.70 | 14.33 / 14.54 | 17.91 / 17.83 |

**remote_free_exchange_sustained** (M allocator calls/s; Profile A / Profile B)

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P19 (A/A) | 36.00 / 36.02 | 11.40 / 11.50 | 11.62 / 11.62 | 9.85 / 10.64 |
| velocity P18 | 36.00 / 35.91 | 11.54 / 11.63 | 11.42 / 10.70 | 10.60 / 10.63 |
| glibc | 103.80 / 102.85 | 30.08 / 30.05 | 51.16 / 48.84 | 59.69 / 59.14 |
| jemalloc | 65.84 / 64.22 | 34.29 / 34.80 | 63.18 / 65.90 | 87.39 / 83.33 |
| tcmalloc | 114.74 / 115.02 | 33.14 / 33.32 | 52.67 / 53.50 | 70.28 / 69.31 |
| tcmalloc-minimal | 119.08 / 117.76 | 32.25 / 34.14 | 53.66 / 51.62 | 69.69 / 69.77 |

**pc_imbalance_producers** (M allocator calls/s; Profile A / Profile B)

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P19 (A/A) | 49.28 / 49.62 | 12.66 / 12.75 | 15.06 / 15.28 | 14.77 / 14.77 |
| velocity P18 | 49.62 / 49.48 | 12.04 / 12.67 | 15.64 / 15.36 | 14.96 / 14.78 |
| glibc | 125.79 / 126.46 | 3.24 / 3.28 | 6.10 / 6.23 | 9.72 / 8.79 |
| jemalloc | 103.83 / 107.65 | 22.19 / 21.48 | 28.51 / 28.17 | 22.66 / 22.23 |
| tcmalloc | 110.21 / 112.37 | 12.93 / 13.09 | 12.59 / 12.72 | 16.19 / 16.17 |
| tcmalloc-minimal | 118.25 / 119.59 | 12.40 / 13.03 | 12.81 / 12.75 | 16.86 / 15.93 |

**pc_imbalance_consumers** (M allocator calls/s; Profile A / Profile B)

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P19 (A/A) | 49.70 / 49.07 | 12.47 / 12.30 | 15.58 / 15.24 | 12.43 / 12.89 |
| velocity P18 | 49.82 / 49.23 | 13.38 / 12.56 | 15.52 / 15.34 | 12.09 / 12.51 |
| glibc | 122.49 / 124.78 | 3.09 / 3.22 | 3.06 / 2.92 | 2.56 / 2.56 |
| jemalloc | 108.19 / 108.23 | 21.94 / 22.54 | 27.44 / 28.02 | 18.67 / 18.48 |
| tcmalloc | 114.60 / 114.15 | 12.97 / 12.73 | 17.11 / 17.86 | 13.04 / 13.21 |
| tcmalloc-minimal | 118.92 / 119.37 | 13.32 / 12.72 | 17.73 / 17.74 | 13.36 / 13.28 |

**thread_churn_sustained** (M allocator calls/s; Profile A / Profile B)

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P19 (A/A) | 1.68 / 1.66 | 2.76 / 2.75 | 3.66 / 3.65 | 4.08 / 4.05 |
| velocity P18 | 1.57 / 1.63 | 2.76 / 2.76 | 3.63 / 3.63 | 4.06 / 4.07 |
| glibc | 13.32 / 12.81 | 16.03 / 15.95 | 21.19 / 20.88 | 10.74 / 10.71 |
| jemalloc | 5.58 / 5.59 | 7.69 / 7.75 | 12.12 / 12.17 | 8.93 / 9.12 |
| tcmalloc | 14.55 / 14.25 | 13.42 / 13.36 | 14.45 / 14.70 | 15.57 / 15.86 |
| tcmalloc-minimal | 13.75 / 14.61 | 13.42 / 13.48 | 13.79 / 14.22 | 15.82 / 15.30 |

### 16T oversubscribed stress steady results (M allocator calls/s)
Single table for the 16T-only run (2 reps, 300 ms measured after 60 ms warm-up; 4C/8T
host, therefore oversubscribed and noisy). These are not scaling claims.

| Workload | velocity P19 (A/A) | velocity P18 | glibc | jemalloc | tcmalloc | tcmalloc-minimal |
|---|---|---|---|---|---|---|
| same_thread_mixed | 191.62 | 189.27 | 86.61 | 213.12 | 318.60 | 326.40 |
| multi_class_mix | 202.02 | 201.01 | 160.48 | 264.77 | 394.86 | 397.52 |
| sustained_pressure | 216.62 | 218.58 | 126.77 | 427.06 | 474.14 | 476.10 |
| class_cache_cycle | 22.26 | 22.46 | 149.26 | 105.31 | 443.67 | 456.23 |
| mpmc_handoff_balanced | 20.11 | 18.52 | 9.25 | 57.91 | 10.82 | 10.45 |
| remote_free_exchange_sustained | 22.83 | 22.90 | 60.81 | 88.57 | 74.50 | 75.24 |
| pc_imbalance_producers | 14.33 | 14.72 | 9.01 | 20.58 | 16.38 | 16.38 |
| pc_imbalance_consumers | 11.31 | 10.55 | 2.59 | 17.86 | 13.41 | 13.41 |
| thread_churn_sustained | 4.47 | 4.47 | 12.49 | 13.19 | 15.20 | 15.09 |

### Harness-control medians (ns per coordination operation)
Controls contain no allocator calls and are shown as bounds on harness/coordination cost;
`auto_subtracted` is false in every JSON output.

**Profile A**

| Control | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| same_thread_metadata_only | 3.61 | 2.05 | 1.21 | 0.81 |
| mpmc_queue_only | 3.36 | 10.04 | 6.80 | 9.78 |
| exchange_barrier_only | 2.06 | 3.38 | 3.15 | 2.42 |
| thread_churn_create_join | 24390.51 | 20909.23 | 19603.21 | 27324.50 |

**Profile B**

| Control | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| same_thread_metadata_only | 3.62 | 2.05 | 1.16 | 0.83 |
| mpmc_queue_only | 3.36 | 8.82 | 9.44 | 10.57 |
| exchange_barrier_only | 2.06 | 3.43 | 3.18 | 2.44 |
| thread_churn_create_join | 23621.96 | 21055.69 | 19775.46 | 27267.04 |

**16T**

| Control | 16T |
|---|---|
| same_thread_metadata_only | 0.86 |
| mpmc_queue_only | 9.31 |
| exchange_barrier_only | 2.71 |
| thread_churn_create_join | 30350.84 |

The metadata-only control is 0.8–3.6 ns per operation, while sustained same-thread
workloads spend roughly 22–29 ns per allocator call at 1T; the harness logic is therefore a
small part of those cases, but it does not represent allocator lock/TLB/cache effects.
Queue-only (3.4–10.6 ns) and barrier-only (2.1–3.4 ns) controls are a material fraction of
the MPMC/exchange per-call times (for example ~10–35% in order of magnitude at 2–8T) and
confirm that those workloads are partly coordination-bound; they still omit memory traffic,
branch/cache effects and contention on allocator locks. Thread create/join alone costs
~20–30 µs per thread, explaining the low thread-churn rates and preventing attribution of
all churn cost to the allocator. These controls are never subtracted automatically and no
claim is made that subtracting them yields allocator-only time.

### Allocation-side and contention attribution (diagnostic counters)
An instrumented disposable copy of the allocator/benchmark (outside the committed tree;
`/tmp/opencode/diag/`) emitted internal event counters for one run of each steady workload at
1/2/4/8T. These are relative diagnostic counts, not normalized rates and not part of the
shipped API; they identify which Velocity paths were active:

- **Same-thread, multi-class and sustained-pressure workloads**: TLS cache hits dominate
  (`pop_hit` ~0.85–1.30 M counter events per diagnostic run); class locks are comparatively
  rare (~0.5–15 k, contended 0–1,820) while cache-lock events are ~1.5–2.6 M. The measured
  cost is therefore mainly the per-op TLS-cache lock/bookkeeping and block marking/checking
  plus the selected size classes, not shared class contention. Velocity remains behind
  tcmalloc/jemalloc in these absolute rates, but there is no evidence here for a shared
  class-lock fix to those workloads.
- **`class_cache_cycle`**: per-thread cache capacity is deliberately exceeded and drained.
  At 1T, `push_full` and same-thread overflow (`same_ov`) are ~169.5 k events, class locks
  ~341 k, and slab create/reclaim 1,773 each; at 4T class locks are ~525 k with ~61.4 k
  contended and slab create/reclaim 449, and at 8T ~480 k class locks with ~103.8 k contended
  (about 22%) and 184 slab create/reclaim. This is a genuine Velocity-owned bottleneck on
  the class lock/global free-list/slab-transition path: Velocity's 7.1–23 M calls/s is far
  below glibc/jemalloc/tcmalloc (26–322 M in the table). The 8T/16T results also have high
  spread (up to 38.6% for Velocity in A/B; larger for some competitors).
- **MPMC handoff, remote-free exchange and producer/consumer imbalance**: consumer-side
  cache hits are zero in the diagnostic counters (`pop_hit=0`); allocations made after
  handoff therefore take the allocation-miss/global path rather than a TLS hit. Remote frees
  fill and overflow caches (`remote_ov` ~17–47 k, `remote_flush_blocks` ~278–749 k depending
  on workload/threads), and class contention is high at 8T (MPMC ~41.2 k, exchange ~41.9 k,
  P/C producers ~20.8 k, P/C consumers ~8.3 k contended class-lock events). The exchange at
  8T also shows 347 slab creates/reclaims (vs 57 MPMC and 21 P/C consumers), consistent with
  churn between global slab free lists and caches. Velocity's exchange throughput falls to
  ~10–11 M calls/s at 4–8T versus 60–87 M for the comparison allocators, so both
  allocation-side misses and remote-free overflow/class synchronization are implicated.
  This is a real allocator-side target, not just harness queue/barrier cost, although the
  queue/barrier controls show that coordination is also material.
- **`thread_churn_sustained`**: at 8T the counters show 4,379 flush calls, 36,656 flushed
  blocks, 6,669 remote overflows and 1,771 slab create/reclaim events, in addition to the
  ~27 µs create/join control cost. Thread exit/TLS-cache flush and slab reclamation work are
  a large part of the gap to competitors; the create/join control prevents treating the
  whole gap as allocator overhead.
- **Layout/TLS/cache-line contention**: worker argument/slot structures and slots are
  64-byte/320-byte padded to avoid obvious false sharing, and the controls bound queue and
  barrier cost, but the diagnostic counters do not measure cache misses, TLB pressure or
  false sharing directly. No claim of a measured cache-line effect is made.
  `perf record` sampling remains blocked by `kernel.perf_event_paranoid=2`; `perf stat`
  works, and PSI is absent.

### Evidence-based optimization decision and rejected deferred-`munmap` candidate
No allocator optimization was accepted in Phase 19. `src/alloc/alloc.c` is byte-for-byte
the Phase 18 implementation, so Phase 17/18 gains and all documented semantics/ABI remain
unchanged; `velocity_p19` vs `velocity_p18` is an A/A control, and every observed A/A
difference is within run spread. The only new behavior is schema-6 harness/measurement code,
tests and documentation.

A targeted deferred-`munmap` experiment was implemented in a disposable copy and measured
with the same static harness in the same profiles. The candidate deferred slab reclamation
to reduce class-lock/global-list work in contended remote-free exchange. It improved the
contended 8T exchange rate substantially in Profile A (17.15 vs 9.85 M allocator calls/s
final; A/B exchange medians 17.15/17.22 vs 9.85/10.64 M) but consistently regressed
sustained 8T thread churn (Profile A 3.27 vs 4.08 M calls/s, -20%; Profile B 3.00 vs 4.05 M,
-26%) and did not improve the standard summary (A 31.66 vs 32.06 M, B 31.80 vs 32.27 M);
the 16T oversubscribed comparison was mixed/noisy and did not show a consistent exchange
gain. Because it trades one demonstrated workload for a consistent Phase 18 gain and adds
reclamation-delay lifetime complexity, it was rejected. Restoring only the remote-overflow
deferral condition did not remove the churn regression. The experiment is archived under
`/tmp/opencode/p19_final_*_remoteonly_rejected/`; it is not in the repository. Earlier
rejected designs remain as documented in `TECHNICAL_DECISIONS.md`: class-only spinlocks
without batching, batch TLS refill, same-thread batch flush, owner-aware
remote-free-into-allocator-cache, and partial-slab `madvise` (unsafe with current embedded
metadata/layout).

### Verification on the final Phase 19 tree
Commands were run after restoring `src/alloc/alloc.c` to Phase 18 bytes; logs are in
`/tmp/opencode/p19/verify_final/`:
- GCC Release `-Werror` (`ctest --test-dir build --output-on-failure -j4`): **37/37**.
- GCC strict Release `-Werror` (`build-strict`): **37/37**.
- Clang 23.1.7 Release `-Werror` (`build-clang`): **37/37**.
- ASan/UBSan (`build-asan`, `detect_leaks=0`, `halt_on_error=1`,
  `verify_asan_link_order=0`): **37/37**; scoped LSan (`detect_leaks=1`, excluding
  `vulkan_layer_smoke|vulkan_swapchain_smoke|proton_env_preservation`): **34/34**.
- Clang TSan (`build-tsan`, `halt_on_error=1:second_deadlock_stack=1`):
  `alloc_unit`, `alloc_bench_smoke`, `alloc_bench_glibc_smoke`,
  `alloc_bench_steady_smoke`: **4/4**.
- ASan and TSan steady runs: schema 6, 27 workload entries (9 workloads x 1/2/4T),
  12 control entries (4 x 1/2/4T), `steady_state.verify_ok=true`, `summary.verify_ok=true`,
  zero stderr; repeated strict steady smoke: 0/100 failures with schema 6, 18 steady
  entries and 8 controls at 1/2T.
- Opt-in shim (`build-shim`, `-DVELOCITY_BUILD_MEMORY_SHIM=ON`): **38/38**;
  `tests/test_alloc_steady.sh` and `tests/test_memory_eval.sh`: rc=0
  (`allocator steady-state benchmark test passed`; `memory-eval CLI test passed`).
- `git diff --check`: rc=0. New allocator multi-class concurrent flow test is included in
  `alloc_unit`; new `alloc_bench_steady_smoke` is a CTest entry and in the CI TSan regex.
- `mimalloc` probe failed explicitly on this host (`libmimalloc.so` not present); `perf
  record` unavailable due to `perf_event_paranoid=2`; `/proc/pressure/*` absent; desktop
  apps were left running and power configuration unchanged.

### Phase 19 limitations and conclusions
- Conditions are synthetic host microbenchmarks on a real, non-isolated desktop with active
  applications (Profile A primary; Profile B reversed-order lower-background reference is
  **not** isolated/quiescent). Load average, CPU frequency/temperature, memory pressure
  availability and power settings are recorded above; PSI is absent.
- Final matrix uses identical statically linked harness binaries to avoid the CMake
  shared-library `libvelocityalloc.so` linkage artifact (~17% per-call overhead observed
  against static comparison binaries). This is a measurement artifact, separate from
  allocator behavior, and is disclosed here; CMake-built binaries were used for functional/
  sanitizer tests.
- 16T is oversubscribed on the 4C/8T host and not a scaling claim; 16T maximum spread for
  Velocity P19 was 36.3%. Several detailed workloads have spread >10% (up to 38.6% for
  class_cache_cycle); no success claim smaller than observed variance is made.
- No partial-slab `madvise` decommit; only fully idle slabs are reclaimed via `munmap`.
  Full-slab reclamation required flush/thread-exit and returned RSS to baseline after the
  standard benchmark (Velocity 165 slabs -> 0, ratio 1.000, retained/cached 0).
- No allocator optimization was accepted in Phase 19; evidence points Phase 20 at
  allocation-miss/global-path and per-class synchronization overhead in handoff/remote-free
  workloads, class cache overflow/drain behavior, and thread-exit flush/reclamation cost,
  with a full correctness/lifetime design before any code change. The RSS-return advantage
  remains Velocity's clearest structural benefit; no game/application performance claim is
  made and competitors still lead raw throughput on most workloads.
