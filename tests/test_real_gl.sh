#!/bin/sh
# Real GLX/EGL preload validation using system graphics drivers.
set -eu

LIB="${1:?usage: test_real_gl.sh <libvelocity.so> <glx_smoke> <egl_smoke>}"
GLX_SMOKE="${2:?}"
EGL_SMOKE="${3:?}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
ANY_RAN=0

run_with_display() {
  if [ -n "${DISPLAY:-}" ]; then
    "$@"
  elif command -v xvfb-run >/dev/null 2>&1; then
    xvfb-run -a "$@"
  else
    return 77
  fi
}

# GLX
# Keep the preload/instrumentation environment scoped to the smoke executable:
# with dash, `VAR=... shell_function ...` exports VAR into every child spawned
# inside the function (including xvfb-run and its cleanup tools).
GLX_OUT="$TMP/glx.json"
set +e
run_with_display env LD_PRELOAD="$LIB" VELOCITY_GL_INSTRUMENT=1 \
  VELOCITY_GL_OUTPUT="$GLX_OUT" "$GLX_SMOKE" >"$TMP/glx.log" 2>&1
GLX_STATUS=$?
set -e
if [ "$GLX_STATUS" -eq 77 ]; then
  echo "GLX skipped: $(cat "$TMP/glx.log")"
else
  if [ "$GLX_STATUS" -ne 0 ] || [ ! -s "$GLX_OUT" ]; then
    echo "GLX real test failed ($GLX_STATUS)" >&2
    cat "$TMP/glx.log" >&2
    exit 1
  fi
  if command -v python3 >/dev/null 2>&1; then
    python3 - "$GLX_OUT" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["swap_count"] == 30, d
assert d["glx_swaps"] == 30, d
assert d["recorded_intervals"] >= 20, d
assert d["stats"]["samples"] >= 20, d
PY
  fi
  ANY_RAN=1
  echo "real GLX preload test passed"
fi

# EGL
EGL_OUT="$TMP/egl.json"
set +e
run_with_display env LD_PRELOAD="$LIB" VELOCITY_GL_INSTRUMENT=1 \
  VELOCITY_GL_OUTPUT="$EGL_OUT" "$EGL_SMOKE" >"$TMP/egl.log" 2>&1
EGL_STATUS=$?
set -e
if [ "$EGL_STATUS" -eq 77 ]; then
  echo "EGL skipped: $(cat "$TMP/egl.log")"
else
  if [ "$EGL_STATUS" -ne 0 ] || [ ! -s "$EGL_OUT" ]; then
    echo "EGL real test failed ($EGL_STATUS)" >&2
    cat "$TMP/egl.log" >&2
    exit 1
  fi
  if command -v python3 >/dev/null 2>&1; then
    python3 - "$EGL_OUT" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["swap_count"] == 30, d
assert d["egl_swaps"] == 30, d
assert d["recorded_intervals"] >= 20, d
PY
  fi
  ANY_RAN=1
  echo "real EGL preload test passed"
fi

# No activation -> no report even on real app.
NO_OUT="$TMP/off.json"
run_with_display env LD_PRELOAD="$LIB" VELOCITY_GL_OUTPUT="$NO_OUT" \
  "$GLX_SMOKE" >/dev/null 2>&1 || true
if [ -e "$NO_OUT" ]; then
  echo "report written without activation" >&2
  exit 1
fi
if [ "$ANY_RAN" -eq 0 ]; then
  echo "no real GLX/EGL application could be initialized"
  exit 77
fi
echo "real GL preload test completed"
