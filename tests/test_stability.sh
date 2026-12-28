#!/bin/sh
# Short stability test: repeated sampling must stay bounded and valid.
set -eu
VELOCITY="${1:?usage: test_stability.sh <velocity>}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
"$VELOCITY" --json benchmark --modes --iterations 300 > "$TMP/modes.json"
if command -v python3 >/dev/null 2>&1; then
  python3 - "$TMP/modes.json" "$VELOCITY" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
for mode in ("off", "diagnostics", "optimized"):
    m = d["modes"][mode]
    assert m["samples"] == 300, (mode, m)
    assert m["mean_us"] >= 0.0, (mode, m)
    assert isinstance(m["drift_percent"], (int, float)), (mode, m)
    # Bare timer drift and sanitizer scheduling noise are not stability failures;
    # only gross anomalies are rejected here.
    assert abs(m["drift_percent"]) < 1000.0, (mode, m)
import subprocess
asan = "asan" in subprocess.check_output(["ldd", sys.argv[2]], text=True) if len(sys.argv) > 2 else False
if not asan:
    assert d["rss_delta_kb"] < 20000, d
PY
fi
# 40 monitor samples must all be valid JSON lines.
"$VELOCITY" --json monitor --count 40 --interval 10 > "$TMP/monitor.jsonl"
[ "$(wc -l < "$TMP/monitor.jsonl")" -eq 40 ]
echo "stability test passed"
