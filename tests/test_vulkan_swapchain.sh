#!/bin/sh
# Validates the Vulkan layer with a real headless swapchain frame loop.
set -eu

LAYER_DIR="${1:?usage: test_vulkan_swapchain.sh <layer-dir> <vk-swapchain-smoke>}"
SMOKE="${2:?}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
OUT="$TMP/vk.json"

set +e
VK_LAYER_PATH="$LAYER_DIR" VK_INSTANCE_LAYERS=VK_LAYER_VELOCITY_diagnostics \
  VELOCITY_VK_OUTPUT="$OUT" "$SMOKE" >"$TMP/smoke.out" 2>"$TMP/smoke.err"
STATUS=$?
set -e
if [ "$STATUS" -eq 77 ]; then
  echo "skipping: headless swapchain unavailable ($(cat "$TMP/smoke.out"))"
  exit 77
fi
if [ "$STATUS" -ne 0 ]; then
  echo "vulkan swapchain smoke failed ($STATUS)" >&2
  cat "$TMP/smoke.out" "$TMP/smoke.err" >&2
  exit 1
fi
if [ ! -s "$OUT" ]; then
  echo "layer report missing" >&2
  cat "$TMP/smoke.err" >&2
  exit 1
fi
if command -v python3 >/dev/null 2>&1; then
  python3 - "$OUT" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["swapchains_created"] >= 1, d
assert d["swapchains_destroyed"] >= 1, d
assert d["acquire_calls"] == 20, d
assert d["present_calls"] == 20, d
assert d["submit_calls"] >= 20, d
assert d["present_interval_samples"] >= 15, d
assert len(d["present_intervals_ms"]) == d["present_interval_samples"], d
assert d["queue_wait_idle_calls"] >= 20, d
print("vulkan swapchain layer report ok")
PY
fi
echo "vulkan swapchain test passed"
