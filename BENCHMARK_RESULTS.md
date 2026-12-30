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
## Phase 20 Velocity Memory allocator deep optimization (Unreleased)
Started from clean Phase 19 commit `be3bfc7687b2e1a3ab6742a2c6d46865da0a7cc8` on
CachyOS x86_64 (kernel `7.4.0-1-cachyos`, Intel i5-1145G7 4C/8T, 15 GiB RAM), GCC 16.2.1
Release, Clang 23.1.7 available, glibc 2.44, jemalloc 5.4.0, gperftools 2.19.3
tcmalloc/tcmalloc-minimal; mimalloc remained unavailable. Phase 20 changes
`src/alloc/alloc.c` (`sha256 f43c95802a6861f073e87955bed2e32eefe27f1115db12b38b73f21e228861b9`)
and adds targeted Phase 20 tests. ABI v2, public structures, cap-16 TLS-cache semantics,
cross-thread ownership, snapshot/verify APIs, flush/thread-exit reclamation, stats and
opt-in shim delegation are unchanged.

### Root causes and accepted changes (implementation summary)
Phase 19 diagnostics and Phase 20 isolation experiments identified allocator-owned costs:
1. **Per-op TLS-cache spin lock and bookkeeping** on every pop/push dominated the TLS-hit
   `same_thread_mixed`, `multi_class_mix` and `sustained_pressure` workloads.
2. **Same-thread cache overflow/slab-transition churn** in `class_cache_cycle`: the 8-block
   slab target with the 64 KiB floor yielded only ~62/31/15 blocks for 1024/2048/4096 B
   classes, so a 64-op burst repeatedly mapped and reclaimed slabs under class locks
   (1T baseline was 7.2 M calls/s).
3. **Contended TLS-to-global miss transitions and remote-free overflow/flush work** in
   MPMC/exchange/P-C imbalance workloads, plus duplicate header validation and repeated
   cache-count stores on flush/overflow paths.

Accepted changes (full rationale/tradeoffs in `TECHNICAL_DECISIONS.md` TD-026):
- **Single-owner seqlock TLS cache**: owner pop/push stores odd `seq` + release fence,
  mutates cache entries/count/header, then release-stores even `seq+2`; no per-op cache spin
  lock is taken. Flush, remote-overflow batching and thread-exit destructor still take the
  class lock and are serialized against verify.
- **Verify stop/retry protocol**: `velocity_alloc_verify` holds all class locks ascending
  then registry, sets every registered cache's `stop=1`, scans cache snapshots and slabs,
  and retries the complete scan until every visited cache sequence is stable/even. Stopped
  caches return miss/overflow fallbacks to the class-lock path. Lock order is class locks
  ascending -> registry; there are no cache locks.
- **Validation-only header checks / delayed count publication / unconditional
  `slab->outstanding--`**: single magic validation per free/aligned/realloc path with a
  shared release helper; flush/overflow publish final cache count once; every globally
  pushed block decrements `outstanding` (the previous `> 0` guard could mask corruption).
- **Burst-friendly slab sizing**: `target_blocks = payload <= 4096 ? 64 : 8`, keeping the
  64 KiB floor and 4 KiB alignment. Larger classes retain 8-block sizing to bound RSS.
- **Contention-adaptive miss pacing**: class-lock contention sets the calling thread's TLS
  `miss_pace`; only such threads execute an atomic exchange when their cache is empty at the
  TLS->global miss transition. Uncontended single-thread paths pay nothing. An always-on
  pop-miss barrier/fence cost ~17% at 1T `class_cache_cycle` and was rejected.

### Measurement methodology and conditions (final Phase 20 matrix)
- **Identical statically linked schema-6 harness binaries** were built with the same GCC
  16.2.1 flags (`-O3 -DNDEBUG -std=c11 -D_GNU_SOURCE -Iinclude -Wall -Wextra -Wpedantic
  -Werror`) and the same `src/alloc/allocator_bench.c`: `/tmp/opencode/p20/bench_p20_cand`
  (`sha256 d36552ab...`, final Phase 20 `src/alloc/alloc.c`) for `velocity_p20`, and
  `/tmp/opencode/p20/bench_p20_base` (`sha256 2ee1c567...`, exact Phase 19 allocator) for
  `velocity_p19` and competitor paths. This avoids the ~17% CMake shared-library linkage
  artifact and isolates allocator behavior. Functional/sanitizer tests used CMake builds.
- **Independent processes** per allocator per replication, with inherited benchmark env
  cleared and jemalloc preload applied only to jemalloc; every invocation returned `rc=0`,
  wrote zero stderr, emitted valid schema-6 JSON (A/B: 24 contention entries, 36 steady
  entries, 16 controls; 16T: 6/9/4) and reported `summary.verify_ok=true` and
  `steady_state.verify_ok=true`. For Velocity, every run's post-steady snapshot was zero
  live allocations, cached blocks, current slabs and mapped bytes.
- **Profile A (primary, normal desktop, apps left running)**: 5 replications x 6 allocators
  = 30 invocations, 2026-12-30 18:22:42-18:35:31 +0300; order per rep:
  `velocity_p20, velocity_p19, glibc, jemalloc, tcmalloc, tcmalloc-minimal`. Options:
  `--operations 300000 --frag-blocks 4096 --runs 3 --threads 1,2,4,8 --steady-ms 500
  --steady-warmup-ms 100 --control-ms 100 --steady-threads 1,2,4,8 --steady-workloads all
  --json`. Load1 median 3.215 (range 0.77-4.91, start 0.77/end 3.33); CPU frequency median
  1,217.6 MHz (650-2,001); TCPU median 59.55 C (52.05-60.05); package 58.0 C (52-59);
  MemAvailable median 10,531,500 kB (10,205,444-10,593,040); process CPU utilization median
  44.95% (42.66-47.22); governor `powersave`, `no_turbo=0`, platform profile empty, PSI
  absent. Active desktop processes included serein, Firefox/Isolated Web Co, opencode,
  Xorg, WebExtensions/alacritty; no apps were closed and no power/system tuning was changed.
- **Profile B (reversed allocator order, lower-background reference, NOT isolated)**:
  5 replications x 6 = 30 invocations, 18:35:31-18:48:20; order per rep:
  `tcmalloc-minimal, tcmalloc, jemalloc, glibc, velocity_p19, velocity_p20`. Same options.
  Load1 median 3.115 (range 2.08-4.41, start 3.06/end 2.72); frequency median 1,084.1 MHz
  (696.5-1,597.4); TCPU median 59.05 C (58.05-60.05); package 57.0 C (57-58); MemAvailable
  median 10,520,266 kB (10,442,788-10,645,080); CPU utilization median 44.745%
  (42.65-45.87). Same governor/cooling/power settings, apps still active.
- **16T oversubscribed stress (optional, not a scaling claim)**: 2 replications x 6 = 12
  invocations, 18:48:21-18:49:09; options `--operations 1000 --frag-blocks 64 --runs 1
  --threads 1 --steady-ms 300 --steady-warmup-ms 60 --control-ms 50 --steady-threads 16
  --steady-workloads all --json`; order as A. Load1 median 6.05 (range 3.5-7.07); frequency
  median 1,109.45 MHz (698.2-1,514.6); TCPU 60.05 C; MemAvailable median 10,554,106 kB;
  CPU utilization median 90.805% (88.43-91.56). The summary phase here is 1 thread x 1000
  ops x 1 run, so its throughput and percentile tails are noisy and not comparable to the
  300k-op A/B summary; 16T steady results are the oversubscribed stress signal.
- `mimalloc` probe: `allocator 'mimalloc' is not loadable (tried 3 library names):
  libmimalloc.so: cannot open shared object file`; `perf record` sampling remains blocked by
  `perf_event_paranoid=2` (perf stat works), `/proc/pressure/*` absent. Controls are
  allocator-free diagnostic bounds and are never automatically subtracted.

### Key Phase 20 results and acceptance evidence
- **Standard summary (4096 frag blocks, 300k ops)**: Profile A median 37.55 M logical
  ops/s vs Phase 19 32.38 (+16.0%; paired median +16.6%, 5/5 reps higher; throughput spread
  5.9%); Profile B median 37.63 vs 32.25 (+16.7% median; paired median +16.5%, 4/5 reps
  higher). In B rep 2, P20 measured 28.72 vs P19 32.10 during an ambient load spike (all
  other P20 reps 37.50-37.74; B P20 throughput spread 24.0%, max summary-metric spread
  31.3%); this outlier is disclosed rather than removed. Standard latency tails improved
  in A: malloc P50/95/99 48/58/80 ns vs 48/59/87, free 44/49/75 vs 54/61/81, realloc
  40/245/428 vs 39/310/518 (B: malloc 48/58/80 vs 48/59/88, free 44/49/75 vs 54/61/80,
  realloc 40/250/426 vs 39/314/506). Run-to-run spread is higher for P20 on several
  summary fields than for P19 (max summary spread 20.4% vs 8.0% in A, 31.3% vs 12.3% in B;
  driven by free P95 and the B rep-2 outlier), so medians are reported with spreads rather
  than single-run claims.
- **Ordinary steady workloads** (`same_thread_mixed`, `multi_class_mix`,
  `sustained_pressure`) improved in every A/B profile and thread count by **+12.8% to
  +23.7%** with paired direction 5/5 positive per cell. `same_thread_mixed` A medians
  51.98/97.58/185.03/223.90 M calls/s vs P19 45.09/83.43/161.08/198.46; `multi_class_mix`
  56.72/98.29/182.63/240.00 vs 49.37/87.04/159.30/202.01; `sustained_pressure`
  65.63/126.24/241.72/278.38 vs 54.77/102.03/201.16/228.55. B results are consistent
  (tables below).
- **`class_cache_cycle` (severe gap targeted)**: A 1/2/4/8T 53.58/40.87/31.57/30.88 M
  calls/s vs P19 7.20/14.97/17.15/22.03 (+644%, +173%, +84%, +40% median; paired +644%,
  +173%, +91%, +58%; 5/5 reps positive at every thread count); B 53.38/38.52/31.72/24.49
  vs 7.20/14.82/15.68/19.57 (+641%, +160%, +102%, +25%). The 8T B spread was 44.8%
  (A 25.0%), so high-contention 8T magnitude is approximate; the 1T gain is ~7.4x with
  ~1% spread. It still trails tcmalloc/tcmalloc-minimal (117-296 M calls/s in A/B at
  1-8T; 423-436 M at oversubscribed 16T) at all thread counts and glibc/jemalloc at 2-8T
  in absolute terms (while leading glibc/jemalloc at 1T).
- **Cross-thread / remote-free / P-C / churn**: at 1T, MPMC +19.1% (both profiles), remote
  exchange +31.8% A/+31.0% B, producers +20.6%/+18.7%, consumers +20.2%/+17.1%, and
  thread churn +2.1% A/-0.0% B (paired +4.5% A/3/5, +1.7% B/3/5; focused 10x400 ms paired
  +2.70%). At 8T, A remote exchange +15.4% and producers +13.0%; B remote exchange +3.3%
  and producers +5.8%; MPMC +0.6% A/+2.6% B; consumers -6.9% A/-1.1% B. At 16T,
  `same_thread_mixed`/`multi_class_mix`/`sustained_pressure` improved +20.1/+14.7/+24.9%,
  `class_cache_cycle` +34.1%, and cross-thread cells +7.1% to +10.0% (consumers P20 spread
  20.7%) except `thread_churn_sustained` -1.7%. **2T/4T contended cells are near-neutral
  and mixed with high spread**: A/B median deltas for MPMC 2T -3.6%/-0.1% (paired -0.8%/
  -2.3%), 4T -4.8%/+2.9% (paired +3.5%/+3.2%); remote exchange 2T +12.8% A/-4.1% B, 4T
  +0.9%/-1.0%; producers 2T -3.8% A/-6.8% B (spread 26.3%/7.3%; paired 2/5 and 1/5
  positive); consumers 2T +1.4% A/-1.1% B, 8T -6.9% A/-1.1% B (A spread 22.2%). Focused
  comparisons are consistent with near-neutral-to-small-positive effects rather than the
  noisy final cells: MPMC 2T 12x800 ms median +0.16%/paired +1.33%; consumers 8T 10x400 ms
  median +0.16%/paired +1.86%; screening 5-rep paired producers 1/2/4/8T +20.1/+4.9/+9.6/
  +4.2% and consumers +19.4/+12.0/+11.3/0.0%. These small differences do not exceed observed
  spread in the final matrix and are not claimed as final-matrix gains.
  `thread_churn_sustained` median-based deltas were +2.1/+1.7/+1.5% in A at 1/2/4T, -0.0%/
  +0.6%/+2.9% in B at 1/2/4T (B 4T +2.9% with 1.5% spread), A 8T -0.9% (spread 10.9%), B 8T
  +1.6%, and 16T -1.7% (spread 1.2% vs P19 0.1%) — effectively flat with a small
  oversubscribed loss.
- **Memory / fragmentation / reclamation**: standard 4096-block matrix P20 74 peak slabs /
  10,764,288 slab bytes / 13,364 kB RSS at peak / 13,564 kB VmHWM vs P19 165 slabs /
  10,813,440 bytes / 13,412 kB / 13,564 kB (fewer peak slabs and slightly lower RSS at peak,
  identical 1.0825 usable-overhead ratio and VmHWM, 256 cached blocks at peak -> 0, 0
  slabs/bytes/retained after flush, reclamation ratio 1.000; RSS after free 2,988 vs
  2,992 kB in A and 2,992 vs 2,984 kB in B).
  A separate 3-rep static memory run (`--operations 20000 --frag-blocks 2048 --runs 3`,
  schema 6, summary verify true) showed the larger-class slab sizing tradeoff clearly:
  throughput 29.83 -> 35.44 M logical ops/s (+18.8%), usable overhead unchanged 1.083477,
  peak slabs 92 -> 47, but peak slab bytes 6,029,312 -> 6,307,840 (+4.6%) and RSS at peak
  8,264 -> 8,536 kB (+272 kB/+3.3%; peak final 7,968 -> 8,288 kB/+4.0%), with full
  reclamation (0 slabs/bytes/cached/retained after free). Extra slab size applies only to
  1024-4096 B classes; smaller classes already hit the 64 KiB floor. The 16T profile
  (64 frag blocks, 1000 ops, 1 run) shows higher peak RSS 4,514 vs 3,760 kB and peak slab
  bytes 2,297,856 vs 1,507,328 B (23 slabs in both) because its small 64-block fragmentation
  phase allocates larger 1024-4096 B class slabs; its summary throughput/tails are noisy
  (single 1000-op run; P20 p95 277 ns vs P19 31,364 ns but P99 66,756 vs 38,263 ns) and
  are not treated as reliable acceptance evidence.
- **Rejected candidates (disposable copies, not in repo)**: batch TLS refill failed existing
  cache-ownership/lifetime assertions (`tests/test_alloc.c:556/557`, `1449/1450/1451`) and
  was rejected rather than weakening tests; ticket/MCS/pthread-mutex class locks, TTAS/
  spin/yield and layout-shift variants did not consistently beat the padded class spinlock;
  lock-removal-only candidate regressed paired MPMC by 11.5%; always-on pop-miss barrier/
  fence cost ~17% at 1T `class_cache_cycle`; owner-aware remote-free-into-cache and
  deferred-reclamation trade ownership/reclamation guarantees; partial-slab `madvise`
  remains unsafe with embedded metadata/layout. Measured tradeoffs and reasons are in
  `TECHNICAL_DECISIONS.md` TD-026; the full Phase 20 matrix tables follow.

### Standard summary medians (Phase 20 matrix)
Each cell is the median across 5 independent invocations (A/B) or 2 (16T). `Summary Mlog/s`
is the standard 1-thread 300k-op workload summary (16T used 1 thread x 1000 ops x 1 run);
`VmHWM peak/final kB` are process high-water marks sampled during/final fragmentation phase.
`overhead` is usable-overhead ratio, `reclaim` is Velocity slab reclamation ratio;
competitors have no Velocity reclamation metrics (n/a). `max spread` is the maximum relative
half-range `(max-min)/median` over all summary fields (latencies, throughput, RSS,
fragmentation and reclamation), not just throughput. All A/B/16T runs reported
`verify_ok=true`.

**Profile A**

| Allocator | Summary Mlog/s | malloc P50/95/99 ns | free P50/95/99 ns | realloc P50/95/99 ns | RSS before/peak/after kB | VmHWM peak/final kB | overhead | reclaim | verify | max spread |
|---|---|---|---|---|---|---|---|---|---|---|
| velocity P20 | 37.55 | 48/58/80 | 44/49/75 | 40/245/428 | 2988/13364/2988 | 13564/13564 | 1.0825 | 1.000 | True | 20.4% |
| velocity P19 (baseline) | 32.38 | 48/59/87 | 54/61/81 | 39/310/518 | 2992/13412/2992 | 13564/13564 | 1.0825 | 1.000 | True | 8.0% |
| glibc | 11.38 | 109/215/276 | 60/89/115 | 171/409/541 | 10668/10704/10704 | 12448/14584 | 1.0055 | n/a | True | 28.5% |
| jemalloc | 35.15 | 31/39/98 | 38/47/111 | 72/258/433 | 18680/18840/18840 | 18840/19148 | 1.0825 | n/a | True | 15.9% |
| tcmalloc | 47.53 | 40/52/72 | 36/40/44 | 41/239/426 | 18940/18944/18944 | 21416/23816 | 1.0704 | n/a | True | 11.1% |
| tcmalloc-minimal | 49.43 | 39/52/72 | 35/39/44 | 41/236/424 | 18368/18400/18400 | 20904/23244 | 1.0704 | n/a | True | 15.8% |

**Profile B**

| Allocator | Summary Mlog/s | malloc P50/95/99 ns | free P50/95/99 ns | realloc P50/95/99 ns | RSS before/peak/after kB | VmHWM peak/final kB | overhead | reclaim | verify | max spread |
|---|---|---|---|---|---|---|---|---|---|---|
| velocity P20 | 37.63 | 48/58/80 | 44/49/75 | 40/250/426 | 2992/13368/2992 | 13564/13564 | 1.0825 | 1.000 | True | 31.3% |
| velocity P19 (baseline) | 32.25 | 48/59/88 | 54/61/80 | 39/314/506 | 2984/13404/2984 | 13564/13564 | 1.0825 | 1.000 | True | 12.3% |
| glibc | 11.44 | 109/215/276 | 60/90/115 | 171/408/549 | 10668/10704/10704 | 12448/14584 | 1.0055 | n/a | True | 4.0% |
| jemalloc | 35.17 | 31/39/98 | 38/47/112 | 71/255/418 | 18668/18860/18840 | 18860/19200 | 1.0825 | n/a | True | 5.3% |
| tcmalloc | 47.23 | 40/52/73 | 35/39/44 | 40/235/403 | 18936/18940/18940 | 21428/23812 | 1.0704 | n/a | True | 10.7% |
| tcmalloc-minimal | 48.98 | 39/52/71 | 35/39/45 | 41/233/413 | 18368/18400/18400 | 20900/23244 | 1.0704 | n/a | True | 17.9% |

**Profile 16T**

| Allocator | Summary Mlog/s | malloc P50/95/99 ns | free P50/95/99 ns | realloc P50/95/99 ns | RSS before/peak/after kB | VmHWM peak/final kB | overhead | reclaim | verify | max spread |
|---|---|---|---|---|---|---|---|---|---|---|
| velocity P20 | 12.12 | 94/277/66756 | 60/84/134 | 66/544/5024 | 2286/4514/2286 | 5146/5262 | 1.0886 | 1.000 | True | 35.2% |
| velocity P19 (baseline) | 6.59 | 92/31364/38263 | 74/112/188 | 64/570/2986 | 2292/3760/2292 | 4640/4912 | 1.0886 | 1.000 | True | 18.1% |
| glibc | 5.41 | 136/317/1886 | 68/115/137 | 298/826/2342 | 3338/3338/3338 | 3338/3402 | 1.0068 | n/a | True | 53.5% |
| jemalloc | 6.16 | 46/169/3156 | 58/160/231 | 116/638/3060 | 6388/6388/6388 | 6388/6624 | 1.0886 | n/a | True | 19.7% |
| tcmalloc | 12.67 | 62/355/918 | 50/59/66 | 58/585/2364 | 10072/10072/10072 | 10072/10172 | 1.0744 | n/a | True | 20.2% |
| tcmalloc-minimal | 13.83 | 45/268/704 | 40/46/56 | 49/493/1808 | 9592/9592/9592 | 9592/9692 | 1.0744 | n/a | True | 57.5% |

### Standard memory, latency and reclamation details (Velocity P20 vs P19)
| Profile | Allocator | slabs peak->after | slab bytes peak->after | cached peak->after | mapped bytes peak->after | retained bytes | summary alloc calls M/s | max summary spread |
|---|---|---|---|---|---|---|---|---|
| A | velocity P20 | 74->0 | 10764288->0 | 256->0 | 10764288->0 | 0 | 37.62 | 20.4% |
| A | velocity P19 (baseline) | 165->0 | 10813440->0 | 256->0 | 10813440->0 | 0 | 32.44 | 8.0% |
| B | velocity P20 | 74->0 | 10764288->0 | 256->0 | 10764288->0 | 0 | 37.69 | 31.3% |
| B | velocity P19 (baseline) | 165->0 | 10813440->0 | 256->0 | 10813440->0 | 0 | 32.31 | 12.3% |
| 16T | velocity P20 | 23->0 | 2297856->0 | 28->0 | 2297856->0 | 0 | 18.31 | 35.2% |
| 16T | velocity P19 (baseline) | 23->0 | 1507328->0 | 28->0 | 1507328->0 | 0 | 9.95 | 18.1% |



### Steady-state workload medians (M allocator calls/s; Profile A / Profile B)
Each cell is `median A / median B`; spreads below are P20 relative half-range
`(max-min)/median` across 5 reps. Values include harness queue/barrier/burst overhead
(see controls); they are not pure allocator timings. All workloads content/mark checked,
`steady_state.verify_ok=true`, and zero residual snapshot state for Velocity.

**same_thread_mixed**

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P20 | 51.98 / 51.90 | 97.58 / 97.80 | 185.03 / 187.18 | 223.90 / 230.13 |
| velocity P19 (baseline) | 45.09 / 45.19 | 83.43 / 82.49 | 161.08 / 161.63 | 198.46 / 198.24 |
| glibc | 19.71 / 19.73 | 39.56 / 39.41 | 76.83 / 78.06 | 72.72 / 73.58 |
| jemalloc | 51.06 / 50.86 | 100.39 / 99.70 | 197.19 / 199.09 | 209.12 / 212.45 |
| tcmalloc | 71.64 / 71.69 | 137.29 / 136.46 | 258.61 / 266.39 | 312.46 / 315.37 |
| tcmalloc-minimal | 73.80 / 74.04 | 144.05 / 142.12 | 273.16 / 275.00 | 332.18 / 331.86 |

Velocity P20 spread: A: 1T 0.6%, 2T 1.7%, 4T 13.0%, 8T 5.4%; B: 1T 3.0%, 2T 4.4%, 4T 5.4%, 8T 0.3%.

**multi_class_mix**

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P20 | 56.72 / 56.64 | 98.29 / 96.32 | 182.63 / 181.44 | 240.00 / 236.90 |
| velocity P19 (baseline) | 49.37 / 49.29 | 87.04 / 83.85 | 159.30 / 156.42 | 202.01 / 201.57 |
| glibc | 43.33 / 43.39 | 83.03 / 83.09 | 169.44 / 169.85 | 148.76 / 143.00 |
| jemalloc | 57.54 / 60.61 | 121.41 / 119.67 | 235.38 / 235.42 | 262.68 / 260.01 |
| tcmalloc | 94.97 / 94.73 | 182.77 / 182.03 | 334.71 / 350.24 | 396.72 / 405.08 |
| tcmalloc-minimal | 98.56 / 98.89 | 191.08 / 191.31 | 371.51 / 366.41 | 419.64 / 417.88 |

Velocity P20 spread: A: 1T 1.2%, 2T 7.1%, 4T 8.0%, 8T 4.0%; B: 1T 1.4%, 2T 8.4%, 4T 7.6%, 8T 9.7%.

**sustained_pressure**

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P20 | 65.63 / 65.83 | 126.24 / 124.96 | 241.72 / 243.24 | 278.38 / 281.68 |
| velocity P19 (baseline) | 54.77 / 54.75 | 102.03 / 101.51 | 201.16 / 202.48 | 228.55 / 230.75 |
| glibc | 32.68 / 32.98 | 65.38 / 64.26 | 127.68 / 128.30 | 108.41 / 135.10 |
| jemalloc | 92.86 / 93.73 | 185.69 / 183.95 | 361.90 / 365.23 | 424.36 / 428.09 |
| tcmalloc | 112.92 / 114.13 | 222.80 / 221.62 | 420.72 / 430.62 | 480.70 / 482.80 |
| tcmalloc-minimal | 117.21 / 116.84 | 219.94 / 221.90 | 433.71 / 424.56 | 509.90 / 490.49 |

Velocity P20 spread: A: 1T 3.1%, 2T 3.6%, 4T 5.7%, 8T 1.4%; B: 1T 1.6%, 2T 7.5%, 4T 2.3%, 8T 3.2%.

**class_cache_cycle**

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P20 | 53.58 / 53.38 | 40.87 / 38.52 | 31.57 / 31.72 | 30.88 / 24.49 |
| velocity P19 (baseline) | 7.20 / 7.20 | 14.97 / 14.82 | 17.15 / 15.68 | 22.03 / 19.57 |
| glibc | 38.02 / 38.01 | 70.91 / 71.49 | 137.66 / 137.32 | 147.30 / 143.88 |
| jemalloc | 26.74 / 26.66 | 51.97 / 52.98 | 102.87 / 102.41 | 105.56 / 105.53 |
| tcmalloc | 117.76 / 119.15 | 118.20 / 119.02 | 161.69 / 160.76 | 293.12 / 291.38 |
| tcmalloc-minimal | 121.68 / 121.87 | 117.46 / 122.17 | 159.47 / 161.86 | 296.35 / 296.08 |

Velocity P20 spread: A: 1T 1.1%, 2T 11.9%, 4T 15.4%, 8T 25.0%; B: 1T 1.4%, 2T 19.5%, 4T 6.7%, 8T 44.8%.

**mpmc_handoff_balanced**

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P20 | 58.80 / 59.36 | 11.76 / 11.29 | 14.09 / 14.37 | 17.92 / 18.17 |
| velocity P19 (baseline) | 49.37 / 49.84 | 12.20 / 11.30 | 14.80 / 13.97 | 17.81 / 17.72 |
| glibc | 126.99 / 127.04 | 2.96 / 2.94 | 4.64 / 4.62 | 7.13 / 7.18 |
| jemalloc | 107.18 / 105.82 | 18.99 / 18.98 | 56.48 / 59.74 | 53.21 / 53.72 |
| tcmalloc | 113.82 / 114.59 | 11.24 / 12.74 | 12.90 / 12.87 | 15.69 / 15.92 |
| tcmalloc-minimal | 118.26 / 121.73 | 11.37 / 11.56 | 12.68 / 12.70 | 16.28 / 15.72 |

Velocity P20 spread: A: 1T 3.7%, 2T 20.8%, 4T 28.3%, 8T 16.3%; B: 1T 4.8%, 2T 17.7%, 4T 4.9%, 8T 2.7%.

**remote_free_exchange_sustained**

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P20 | 47.23 / 47.16 | 11.97 / 10.64 | 11.20 / 10.54 | 11.19 / 10.03 |
| velocity P19 (baseline) | 35.85 / 36.00 | 10.61 / 11.09 | 11.11 / 10.65 | 9.69 / 9.71 |
| glibc | 102.21 / 103.82 | 28.46 / 26.68 | 47.73 / 48.80 | 54.00 / 52.91 |
| jemalloc | 65.26 / 65.41 | 31.19 / 30.28 | 65.41 / 68.22 | 77.81 / 85.23 |
| tcmalloc | 115.10 / 114.68 | 32.72 / 27.40 | 45.34 / 45.74 | 64.73 / 62.18 |
| tcmalloc-minimal | 119.77 / 119.98 | 32.03 / 27.40 | 47.06 / 47.50 | 62.89 / 64.05 |

Velocity P20 spread: A: 1T 1.9%, 2T 28.1%, 4T 13.1%, 8T 30.4%; B: 1T 0.9%, 2T 7.4%, 4T 5.3%, 8T 12.9%.

**pc_imbalance_producers**

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P20 | 59.58 / 59.11 | 11.52 / 10.70 | 14.67 / 13.93 | 14.83 / 13.77 |
| velocity P19 (baseline) | 49.40 / 49.80 | 11.99 / 11.47 | 14.19 / 13.72 | 13.12 / 13.02 |
| glibc | 128.41 / 127.91 | 2.93 / 2.83 | 5.84 / 5.32 | 8.14 / 9.27 |
| jemalloc | 106.22 / 106.77 | 18.41 / 18.81 | 26.57 / 24.36 | 21.03 / 20.97 |
| tcmalloc | 113.73 / 114.79 | 11.42 / 11.10 | 11.39 / 11.32 | 16.43 / 16.26 |
| tcmalloc-minimal | 119.75 / 120.04 | 12.42 / 12.20 | 11.50 / 11.10 | 16.82 / 16.90 |

Velocity P20 spread: A: 1T 4.2%, 2T 26.3%, 4T 22.7%, 8T 16.1%; B: 1T 7.9%, 2T 7.3%, 4T 8.4%, 8T 6.9%.

**pc_imbalance_consumers**

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P20 | 59.30 / 58.13 | 12.55 / 11.09 | 15.40 / 15.56 | 11.85 / 11.34 |
| velocity P19 (baseline) | 49.32 / 49.64 | 12.38 / 11.21 | 15.59 / 15.52 | 12.72 / 11.47 |
| glibc | 126.83 / 128.76 | 3.01 / 2.83 | 2.93 / 2.89 | 2.19 / 2.26 |
| jemalloc | 106.64 / 106.67 | 22.72 / 20.22 | 27.71 / 28.02 | 16.31 / 15.91 |
| tcmalloc | 113.69 / 115.45 | 12.61 / 12.30 | 17.29 / 17.63 | 11.37 / 11.61 |
| tcmalloc-minimal | 120.14 / 121.91 | 11.60 / 11.85 | 17.72 / 17.72 | 11.67 / 11.52 |

Velocity P20 spread: A: 1T 6.5%, 2T 13.2%, 4T 4.6%, 8T 22.2%; B: 1T 4.3%, 2T 18.9%, 4T 4.2%, 8T 15.6%.

**thread_churn_sustained**

| Allocator | 1T | 2T | 4T | 8T |
|---|---|---|---|---|
| velocity P20 | 1.66 / 1.71 | 2.78 / 2.75 | 3.69 / 3.74 | 4.07 / 4.16 |
| velocity P19 (baseline) | 1.63 / 1.71 | 2.73 / 2.73 | 3.64 / 3.64 | 4.11 / 4.09 |
| glibc | 12.69 / 13.32 | 15.42 / 15.14 | 20.53 / 20.53 | 10.89 / 11.26 |
| jemalloc | 5.39 / 5.70 | 7.67 / 7.67 | 12.23 / 12.29 | 9.62 / 9.61 |
| tcmalloc | 14.97 / 14.02 | 12.46 / 12.31 | 14.89 / 14.41 | 15.34 / 15.38 |
| tcmalloc-minimal | 15.01 / 15.21 | 13.11 / 12.62 | 13.73 / 15.00 | 15.44 / 15.11 |

Velocity P20 spread: A: 1T 7.2%, 2T 4.2%, 4T 10.0%, 8T 10.9%; B: 1T 8.2%, 2T 2.2%, 4T 1.5%, 8T 2.4%.

### Velocity P20 vs P19 steady deltas (median-based; P20 relative spread in parentheses)
| Workload | A 1T | A 2T | A 4T | A 8T | B 1T | B 2T | B 4T | B 8T |
|---|---|---|---|---|---|---|---|---|
| same_thread_mixed | +15.3% (0.6%) | +17.0% (1.7%) | +14.9% (13.0%) | +12.8% (5.4%) | +14.9% (3.0%) | +18.6% (4.4%) | +15.8% (5.4%) | +16.1% (0.3%) |
| multi_class_mix | +14.9% (1.2%) | +12.9% (7.1%) | +14.6% (8.0%) | +18.8% (4.0%) | +14.9% (1.4%) | +14.9% (8.4%) | +16.0% (7.6%) | +17.5% (9.7%) |
| sustained_pressure | +19.8% (3.1%) | +23.7% (3.6%) | +20.2% (5.7%) | +21.8% (1.4%) | +20.2% (1.6%) | +23.1% (7.5%) | +20.1% (2.3%) | +22.1% (3.2%) |
| class_cache_cycle | +644.2% (1.1%) | +173.1% (11.9%) | +84.1% (15.4%) | +40.2% (25.0%) | +641.0% (1.4%) | +159.9% (19.5%) | +102.3% (6.7%) | +25.1% (44.8%) |
| mpmc_handoff_balanced | +19.1% (3.7%) | -3.6% (20.8%) | -4.8% (28.3%) | +0.6% (16.3%) | +19.1% (4.8%) | -0.1% (17.7%) | +2.9% (4.9%) | +2.6% (2.7%) |
| remote_free_exchange_sustained | +31.8% (1.9%) | +12.8% (28.1%) | +0.9% (13.1%) | +15.4% (30.4%) | +31.0% (0.9%) | -4.1% (7.4%) | -1.0% (5.3%) | +3.3% (12.9%) |
| pc_imbalance_producers | +20.6% (4.2%) | -3.8% (26.3%) | +3.4% (22.7%) | +13.0% (16.1%) | +18.7% (7.9%) | -6.8% (7.3%) | +1.5% (8.4%) | +5.8% (6.9%) |
| pc_imbalance_consumers | +20.2% (6.5%) | +1.4% (13.2%) | -1.2% (4.6%) | -6.9% (22.2%) | +17.1% (4.3%) | -1.1% (18.9%) | +0.2% (4.2%) | -1.1% (15.6%) |
| thread_churn_sustained | +2.1% (7.2%) | +1.7% (4.2%) | +1.5% (10.0%) | -0.9% (10.9%) | -0.0% (8.2%) | +0.6% (2.2%) | +2.9% (1.5%) | +1.6% (2.4%) |

### 16T oversubscribed steady medians (M allocator calls/s) and P20 vs P19 deltas
| Workload | velocity P20 | velocity P19 (baseline) | glibc | jemalloc | tcmalloc | tcmalloc-minimal |
|---|---|---|---|---|---|---|
| same_thread_mixed | 229.84 | 191.35 | 86.58 | 207.17 | 316.18 | 327.14 |
| multi_class_mix | 239.00 | 208.36 | 170.65 | 260.35 | 397.68 | 415.65 |
| sustained_pressure | 276.54 | 221.36 | 127.47 | 433.55 | 471.32 | 487.46 |
| class_cache_cycle | 27.80 | 20.74 | 158.33 | 105.88 | 422.91 | 435.71 |
| mpmc_handoff_balanced | 17.92 | 16.73 | 8.55 | 55.21 | 8.11 | 8.89 |
| remote_free_exchange_sustained | 22.01 | 20.47 | 52.69 | 86.38 | 64.59 | 66.31 |
| pc_imbalance_producers | 13.92 | 12.98 | 8.69 | 20.02 | 15.48 | 15.77 |
| pc_imbalance_consumers | 10.59 | 9.62 | 2.39 | 15.43 | 12.03 | 11.88 |
| thread_churn_sustained | 4.50 | 4.58 | 12.46 | 12.92 | 14.96 | 15.44 |

16T P20 vs P19 delta (median):
- same_thread_mixed: +20.1% (P20 spread 0.1%, P19 spread 3.7%)
- multi_class_mix: +14.7% (P20 spread 0.8%, P19 spread 2.2%)
- sustained_pressure: +24.9% (P20 spread 0.4%, P19 spread 1.1%)
- class_cache_cycle: +34.1% (P20 spread 4.5%, P19 spread 10.7%)
- mpmc_handoff_balanced: +7.1% (P20 spread 2.6%, P19 spread 0.2%)
- remote_free_exchange_sustained: +7.6% (P20 spread 0.9%, P19 spread 0.9%)
- pc_imbalance_producers: +7.3% (P20 spread 2.1%, P19 spread 1.4%)
- pc_imbalance_consumers: +10.0% (P20 spread 20.7%, P19 spread 4.4%)
- thread_churn_sustained: -1.7% (P20 spread 1.2%, P19 spread 0.1%)



### Scaling and legacy schema-5 contention medians (M calls/s)
Scaling is the standard workload across thread counts; contention columns are the legacy
schema-5 phases (short phases, several harness/scheduler-dominated; no 16T contention run
in this profile). Values are medians for each profile separately (A/B each 5 reps). The 16T
profile passed `--threads 1` with only steady threads set to 16 and a 1000-op/1-run summary;
its 1T scaling/summary cells are short/cold-run artifacts and are not used for any claim.

**Profile A**

| Allocator | scaling 1T/2T/4T/8T | hot_small_class | hot_small_classes | cross_thread_free | batched_handoff | remote_free_exchange | thread_churn |
|---|---|---|---|---|---|---|---|
| velocity P20 | 29.81/38.15/69.72/114.85 | 83.29/161.68/201.01/369.08 | 73.26/77.01/109.83/159.07 | 45.59/10.54/19.00/33.87 | 55.64/19.87/40.02/59.88 | 40.21/14.49/15.17/18.08 | 6.68/7.80/8.70/9.41 |
| velocity P19 (baseline) | 27.34/46.54/61.33/103.18 | 60.50/117.15/150.51/293.59 | 58.44/68.05/91.96/137.91 | 45.06/9.45/17.45/30.99 | 47.66/23.41/39.97/53.50 | 35.99/17.71/14.66/16.07 | 6.27/7.46/8.49/9.18 |
| glibc | 10.39/16.59/30.18/51.80 | 166.23/233.40/462.50/626.58 | 164.96/325.96/398.58/602.84 | 104.36/12.45/19.16/29.50 | 136.34/22.85/33.06/41.34 | 126.05/22.99/34.40/43.19 | 25.26/34.72/51.33/17.25 |
| jemalloc | 31.04/62.66/74.59/138.95 | 201.57/383.66/352.02/636.45 | 108.28/209.23/309.90/429.72 | 88.64/13.27/27.87/51.47 | 119.89/34.95/61.69/91.56 | 75.67/30.58/54.29/85.12 | 9.08/16.07/24.01/28.86 |
| tcmalloc | 43.49/84.22/105.45/184.15 | 199.40/391.69/397.90/740.51 | 147.44/167.32/305.37/431.66 | 89.79/14.13/22.40/42.94 | 122.17/30.53/45.27/77.57 | 108.14/20.31/42.02/55.56 | 22.71/32.47/48.49/50.11 |
| tcmalloc-minimal | 45.28/87.88/108.85/188.16 | 210.19/392.70/421.05/727.84 | 142.98/286.83/350.84/481.63 | 96.33/10.98/21.44/40.23 | 130.91/23.38/42.48/76.72 | 116.03/21.38/39.55/49.68 | 22.04/29.93/49.95/53.91 |

**Profile B**

| Allocator | scaling 1T/2T/4T/8T | hot_small_class | hot_small_classes | cross_thread_free | batched_handoff | remote_free_exchange | thread_churn |
|---|---|---|---|---|---|---|---|
| velocity P20 | 29.81/53.72/69.11/117.36 | 83.10/157.70/198.57/397.21 | 73.42/69.45/102.84/163.50 | 50.09/10.26/18.74/35.00 | 54.66/21.73/38.16/56.31 | 40.26/21.61/15.47/17.81 | 6.75/7.79/8.75/9.34 |
| velocity P19 (baseline) | 27.32/33.95/60.87/101.64 | 60.53/120.37/150.52/294.01 | 58.45/56.37/92.13/133.69 | 45.01/9.43/16.92/30.14 | 47.18/37.51/39.94/52.58 | 36.07/14.05/14.10/16.07 | 6.34/7.54/8.58/9.27 |
| glibc | 10.44/16.58/31.19/54.55 | 164.22/319.97/467.08/907.81 | 165.14/199.20/397.25/620.38 | 106.59/11.66/17.31/28.12 | 136.57/20.65/36.36/42.06 | 126.69/22.29/31.95/42.33 | 25.25/34.25/51.57/16.52 |
| jemalloc | 31.06/37.27/74.15/140.71 | 199.48/175.51/331.17/464.56 | 107.90/210.69/304.64/563.06 | 89.51/12.89/25.59/47.66 | 119.32/36.60/58.07/69.08 | 75.51/25.46/49.24/83.82 | 9.58/16.25/24.38/29.22 |
| tcmalloc | 43.77/84.12/105.05/182.75 | 199.83/397.50/391.28/699.31 | 147.43/294.50/318.01/408.74 | 90.78/11.19/21.98/38.69 | 121.94/118.61/43.52/75.09 | 107.74/32.35/40.81/53.68 | 22.39/34.03/49.55/52.57 |
| tcmalloc-minimal | 45.16/88.58/108.98/189.56 | 212.56/421.45/408.19/695.54 | 146.64/178.67/346.24/469.02 | 94.23/10.96/21.41/39.68 | 130.84/24.75/43.43/76.10 | 114.33/22.01/38.43/50.34 | 22.82/32.70/50.00/53.93 |

**Profile 16T**

| Allocator | scaling 1T/2T/4T/8T | hot_small_class | hot_small_classes | cross_thread_free | batched_handoff | remote_free_exchange | thread_churn |
|---|---|---|---|---|---|---|---|
| velocity P20 | 0.71 | n/a | n/a | n/a | n/a | n/a | n/a |
| velocity P19 (baseline) | 0.71 | n/a | n/a | n/a | n/a | n/a | n/a |
| glibc | 1.48 | n/a | n/a | n/a | n/a | n/a | n/a |
| jemalloc | 1.13 | n/a | n/a | n/a | n/a | n/a | n/a |
| tcmalloc | 2.62 | n/a | n/a | n/a | n/a | n/a | n/a |
| tcmalloc-minimal | 3.59 | n/a | n/a | n/a | n/a | n/a | n/a |



### Harness controls (ns/op, median; allocator-free, never subtracted)
Control values bound metadata, MPMC queue, barrier and thread create/join costs only; they
do not model allocator memory traffic or cache/TLB effects.

| Profile | Control | 1T | 2T | 4T | 8T |
|---|---|---|---|---|---|
| A | same_thread_metadata_only | 3.60 | 2.08 | 1.21 | 0.83 |
| A | mpmc_queue_only | 3.24 | 13.49 | 11.89 | 11.23 |
| A | exchange_barrier_only | 2.02 | 3.64 | 3.36 | 2.59 |
| A | thread_churn_create_join | 24368.20 | 21243.23 | 19734.18 | 27258.14 |
| B | same_thread_metadata_only | 3.59 | 2.09 | 1.21 | 0.83 |
| B | mpmc_queue_only | 3.23 | 12.69 | 11.69 | 12.76 |
| B | exchange_barrier_only | 2.02 | 3.77 | 3.55 | 2.60 |
| B | thread_churn_create_join | 24593.51 | 21094.42 | 19757.54 | 27314.38 |
| 16T | same_thread_metadata_only | 0.86 |
| 16T | mpmc_queue_only | 12.35 |
| 16T | exchange_barrier_only | 3.14 |
| 16T | thread_churn_create_join | 30321.26 |

### JSON validation and limitations
- A/B/16T JSON validation: all 72 invocations `rc=0`, valid schema 6, zero stderr, expected
  counts (A/B 24 contention/36 steady/16 controls; 16T 6/9/4), `summary.verify_ok=true`,
  `steady_state.verify_ok=true`; Velocity post-steady snapshot live/cached/slabs/mapped all
  zero; mimalloc probe failed explicitly.
- Conditions: both A and B are real non-isolated desktops with apps left running (B is a
  lower-background reversed-order reference, not isolated); no apps closed, no
  governor/power/affinity/scheduler/system tuning. High spread on contended 2T/4T/8T cells
  (up to 44.8% for B class_cache_cycle 8T) limits claims there; the 16T point is
  oversubscribed on 4C/8T and has only 2 reps. No perf sampling (perf_event_paranoid=2),
  no PSI, no partial-slab `madvise`, no game/FPS/application claim.
- Remaining bottlenecks: TLS-hit and class-cache-cycle paths improved substantially but
  absolute throughput still trails tcmalloc-minimal/jemalloc on most ordinary/contended
  workloads; remote-free/MPMC/P-C 2T/4T remain contention-bound near Phase 19 levels, and
  thread churn stays ~1.7-4.5 M calls/s (far below tcmalloc-minimal ~12.6-15.4 M) because
  create/join and flush/reclamation work dominate. Velocity's clearest structural advantage
  remains full idle-slab RSS return to baseline (2,988/2,992 kB after flush vs ~10.7 MB
  glibc, ~18.8 MB jemalloc, ~18.9 MB tcmalloc, ~18.4 MB tcmalloc-minimal in A/B), at the
  cost of a small disclosed
  peak-memory increase for larger 1024-4096 B slabs. Recommended next phase: separate slab
  metadata from block payloads to safely evaluate partial-slab decommit/reclamation and
  reduce thread-exit flush cost only with new layout/lifetime tests, or target remote-free
  contention with ownership-preserving designs; keep A/B profiling honest about harness
  costs and desktop noise.
