#!/bin/sh
# Regression test for test_real_gl.sh: LD_PRELOAD and GL instrumentation env
# must reach only the smoke executable, never xvfb-run or its cleanup tools.
set -eu

SCRIPT="${1:?usage: test_real_gl_env.sh <test_real_gl.sh>}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$TMP/bin"

cat >"$TMP/bin/xvfb-run" <<'MOCK'
#!/bin/sh
if [ -n "${LD_PRELOAD:-}" ] || [ -n "${VELOCITY_GL_INSTRUMENT:-}" ] || \
   [ -n "${VELOCITY_GL_OUTPUT:-}" ]; then
  echo "mock xvfb-run: leaked preload/instrumentation environment" >&2
  exit 5
fi
if [ "${1:-}" = "-a" ]; then shift; fi
exec "$@"
MOCK

cat >"$TMP/bin/mock_smoke" <<'MOCK'
#!/bin/sh
if [ "${LD_PRELOAD:-}" != "${MOCK_EXPECT_LIB:-}" ]; then
  echo "mock smoke: LD_PRELOAD not scoped to executable" >&2
  exit 1
fi
if [ "${VELOCITY_GL_INSTRUMENT:-}" = "1" ]; then
  [ -n "${VELOCITY_GL_OUTPUT:-}" ] || exit 1
  cat >"$VELOCITY_GL_OUTPUT" <<'JSON'
{"swap_count":30,"glx_swaps":30,"egl_swaps":30,"recorded_intervals":20,"stats":{"samples":20}}
JSON
fi
exit 0
MOCK

chmod +x "$TMP/bin/xvfb-run" "$TMP/bin/mock_smoke"
LIB="$TMP/libvelocity-mock.so"
export MOCK_EXPECT_LIB="$LIB"
unset DISPLAY || true
set +e
PATH="$TMP/bin:$PATH" sh "$SCRIPT" "$LIB" \
  "$TMP/bin/mock_smoke" "$TMP/bin/mock_smoke" >"$TMP/out.log" 2>&1
STATUS=$?
set -e
if [ "$STATUS" -ne 0 ]; then
  echo "test_real_gl.sh failed (status $STATUS):" >&2
  cat "$TMP/out.log" >&2
  exit 1
fi
grep -q "real GLX preload test passed" "$TMP/out.log" || {
  cat "$TMP/out.log" >&2
  exit 1
}
grep -q "real EGL preload test passed" "$TMP/out.log" || {
  cat "$TMP/out.log" >&2
  exit 1
}
echo "real GL preload env isolation test passed"
