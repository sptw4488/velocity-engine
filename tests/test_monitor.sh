#!/bin/sh
# Verifies monitor JSON-lines output.
set -eu
VELOCITY="${1:?usage: test_monitor.sh <velocity>}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
"$VELOCITY" --json monitor --count 3 --interval 15 > "$TMP/monitor.jsonl"
LINES="$(wc -l < "$TMP/monitor.jsonl")"
if [ "$LINES" -ne 3 ]; then
  echo "expected 3 monitor lines, got $LINES" >&2
  cat "$TMP/monitor.jsonl" >&2
  exit 1
fi
if command -v python3 >/dev/null 2>&1; then
  python3 - "$TMP/monitor.jsonl" <<'PY'
import json, sys
rows = [json.loads(l) for l in open(sys.argv[1]) if l.strip()]
assert len(rows) == 3, rows
for r in rows:
    assert "timestamp_ms" in r and "cpu_percent" in r, r
    assert 0 <= r["mem_used_percent"] <= 100, r
PY
fi
echo "monitor json test passed"
