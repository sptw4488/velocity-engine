#!/usr/bin/env python3
"""Reproducible Velocity Engine benchmark harness.

Runs repeated controlled measurements of internal diagnostics overhead and the
diagnostics-vs-low-overhead comparison, aggregating mean/stddev/min/max.
Does not benchmark application frame times unless an external trace is supplied.
"""
import argparse
import datetime
import json
import os
import platform
import statistics
import subprocess
import sys

def run_json(cmd):
    out = subprocess.check_output(cmd, text=True)
    return json.loads(out)

def agg(values):
    if not values:
        return {"n": 0, "mean": 0.0, "stddev": 0.0, "min": 0.0, "max": 0.0}
    return {
        "n": len(values),
        "mean": statistics.mean(values),
        "stddev": statistics.stdev(values) if len(values) > 1 else 0.0,
        "min": min(values),
        "max": max(values),
    }

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--velocity", default=os.path.join(os.path.dirname(__file__), "..", "build", "velocity"))
    ap.add_argument("--repeats", type=int, default=3)
    ap.add_argument("--iterations", type=int, default=100)
    ap.add_argument("--output", default="")
    ap.add_argument("--allocators", action="store_true")
    ap.add_argument("--modes", action="store_true")
    args = ap.parse_args()

    velocity = os.path.abspath(args.velocity)
    if not os.path.isfile(velocity):
        print(f"velocity binary not found: {velocity}", file=sys.stderr)
        return 1
    repeats = max(1, args.repeats)
    iterations = max(1, args.iterations)

    base_runs = []
    opt_runs = []
    mode_runs = []
    alloc = None
    for i in range(repeats):
        base_runs.append(run_json([velocity, "--json", "benchmark", "--iterations", str(iterations)]))
        opt_runs.append(run_json([velocity, "--json", "benchmark", "--compare-optimizations",
                                  "--iterations", str(iterations)]))
        if args.modes:
            mode_runs.append(run_json([velocity, "--json", "benchmark", "--modes",
                                       "--iterations", str(iterations)]))
        print(f"completed repeat {i + 1}/{repeats}", file=sys.stderr)
    if args.allocators:
        alloc = run_json([velocity, "--json", "benchmark", "--allocators", "--iterations",
                          str(max(1000, iterations * 50))])

    base_mean = agg([r["mean_us"] for r in base_runs])
    base_p95 = agg([r["p95_us"] for r in base_runs])
    diag_mean = agg([r["diagnostics_mean_us"] for r in opt_runs])
    opt_mean = agg([r["low_overhead_mean_us"] for r in opt_runs])
    speedup = agg([r["speedup_mean_ratio"] for r in opt_runs])

    lines = []
    lines.append("# Velocity Engine Benchmark Report")
    lines.append("")
    lines.append(f"- Generated: {datetime.datetime.now().isoformat(timespec='seconds')}")
    lines.append(f"- Host: {platform.platform()}")
    lines.append(f"- Kernel: {platform.release()}")
    lines.append(f"- Build: velocity at {velocity}")
    lines.append(f"- Repeats: {repeats}; iterations per repeat: {iterations}")
    lines.append(f"- Profile: default diagnostics; no system settings changed")
    lines.append("")
    lines.append("## Internal diagnostics collection (CpuSampler + memory snapshot)")
    lines.append("")
    lines.append("| Metric | Mean | Stddev | Min | Max |")
    lines.append("|---|---|---|---|---|")
    lines.append(f"| mean_us | {base_mean['mean']:.2f} | {base_mean['stddev']:.2f} | {base_mean['min']:.2f} | {base_mean['max']:.2f} |")
    lines.append(f"| p95_us | {base_p95['mean']:.2f} | {base_p95['stddev']:.2f} | {base_p95['min']:.2f} | {base_p95['max']:.2f} |")
    lines.append("")
    lines.append("## CPU collection: diagnostics vs low_overhead + cache_static")
    lines.append("")
    lines.append("| Metric | Mean | Stddev | Min | Max |")
    lines.append("|---|---|---|---|---|")
    lines.append(f"| diagnostics_mean_us | {diag_mean['mean']:.2f} | {diag_mean['stddev']:.2f} | {diag_mean['min']:.2f} | {diag_mean['max']:.2f} |")
    lines.append(f"| low_overhead_mean_us | {opt_mean['mean']:.2f} | {opt_mean['stddev']:.2f} | {opt_mean['min']:.2f} | {opt_mean['max']:.2f} |")
    lines.append(f"| speedup_mean_ratio | {speedup['mean']:.3f} | {speedup['stddev']:.3f} | {speedup['min']:.3f} | {speedup['max']:.3f} |")
    lines.append("")
    if args.modes and mode_runs:
        lines.append("## Modes: off vs diagnostics vs opt-in optimized (framework overhead)")
        lines.append("")
        lines.append("| Mode | Metric | Mean | Stddev | Min | Max |")
        lines.append("|---|---|---|---|---|---|")
        for mode in ("off", "diagnostics", "optimized"):
            for metric in ("mean_us", "p95_us", "p99_us", "drift_percent"):
                vals = [r["modes"][mode][metric] for r in mode_runs]
                a = agg(vals)
                lines.append(f"| {mode} | {metric} | {a['mean']:.3f} | {a['stddev']:.3f} | {a['min']:.3f} | {a['max']:.3f} |")
        rss_delta = agg([r.get("rss_delta_kb", 0) for r in mode_runs])
        lines.append("")
        lines.append(f"RSS delta across runs: mean {rss_delta['mean']:.1f} kB, max {rss_delta['max']:.1f} kB.")
        lines.append("'off' is a bare measurement loop; all modes measure framework sampling overhead only.")
        lines.append("drift_percent compares the last 10% to the first 10% of samples within each run.")
        lines.append("")
    if alloc is not None:
        lines.append("## Allocator microbenchmark (isolated child processes)")
        lines.append("")
        lines.append("| Allocator | ns/op | Peak RSS (kB) | Status |")
        lines.append("|---|---|---|---|")
        for r in alloc.get("results", []):
            lines.append(f"| {r['allocator']} | {r['ns_per_op']:.2f} | {r['peak_rss_kb']} | {'ok' if r['ok'] else 'failed'} |")
        lines.append("")
        lines.append("LD_PRELOAD was used only in the isolated benchmark children; application allocators are never replaced.")
        lines.append("")
    lines.append("## Limitations")
    lines.append("")
    lines.append("- Measurements are taken on a non-isolated desktop; variance includes scheduler noise.")
    lines.append("- These measure framework overhead only, not application frame-time impact.")
    lines.append("- GPU execution and display timing are not observable with current instrumentation.")
    lines.append("")

    report = "\n".join(lines) + "\n"
    if args.output:
        with open(args.output, "w", encoding="utf-8") as f:
            f.write(report)
        print(f"wrote {args.output}", file=sys.stderr)
    else:
        sys.stdout.write(report)
    return 0

if __name__ == "__main__":
    sys.exit(main())
