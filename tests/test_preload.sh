#!/bin/sh
# LD_PRELOAD safety and instrumented-interval smoke test.
set -eu

LIB="${1:?usage: test_preload.sh <libvelocity.so> <helper-exe> [threads-exe]}"
HELPER="${2:?usage: test_preload.sh <libvelocity.so> <helper-exe> [threads-exe]}"
THREADS="${3:-}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# 1) Without activation env: must not create output and must not crash.
OUT="$TMP/off.json"
LD_PRELOAD="$LIB" VELOCITY_GL_OUTPUT="$OUT" "$HELPER" >/dev/null
if [ -e "$OUT" ]; then
  echo "output written without activation" >&2
  exit 1
fi

# 2) Explicit activation: counts swaps and writes bounded telemetry.
OUT="$TMP/on.json"
LD_PRELOAD="$LIB" VELOCITY_GL_INSTRUMENT=1 VELOCITY_GL_OUTPUT="$OUT" "$HELPER" >/dev/null
if [ ! -s "$OUT" ]; then
  echo "instrumented output missing" >&2
  exit 1
fi
grep -q '"swap_count": 20' "$OUT"
grep -q '"glx_swaps": 20' "$OUT"
if command -v python3 >/dev/null 2>&1; then
  python3 - "$OUT" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["swap_count"] == 20, d
assert d["glx_swaps"] == 20, d
assert d["recorded_intervals"] >= 15, d
assert d["stats"]["samples"] == d["recorded_intervals"], d
PY
fi

# 3) Stress: multiple preloaded runs in parallel must not deadlock or crash.
for i in 1 2 3 4; do
  LD_PRELOAD="$LIB" VELOCITY_GL_INSTRUMENT=1 VELOCITY_GL_OUTPUT="$TMP/stress$i.json" "$HELPER" >/dev/null &
done
wait
if [ -n "$THREADS" ]; then
  OUT="$TMP/threads.json"
  LD_PRELOAD="$LIB" VELOCITY_GL_INSTRUMENT=1 VELOCITY_GL_OUTPUT="$OUT" "$THREADS" >/dev/null
  if [ ! -s "$OUT" ]; then
    echo "threaded instrumented output missing" >&2
    exit 1
  fi
  if command -v python3 >/dev/null 2>&1; then
    python3 - "$OUT" <<'PYTHREADS'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["swap_count"] == 800, d
assert d["glx_swaps"] == 800, d
PYTHREADS
  fi
fi
echo "preload test passed"
