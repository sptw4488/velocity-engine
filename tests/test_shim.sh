#!/bin/sh
# Runs the experimental malloc shim semantics test in a dedicated child only.
set -eu

SHIM="$1"
HELPER="$2"

case "$SHIM" in
  /*) ;;
  *) echo "shim path must be absolute: $SHIM" >&2; exit 1 ;;
esac
[ -x "$HELPER" ] || { echo "missing shim selftest helper: $HELPER" >&2; exit 1; }

OUT="$(LD_PRELOAD="$SHIM" "$HELPER")"
echo "$OUT"
echo "$OUT" | grep -q "shim selftest PASS"
