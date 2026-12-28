#!/bin/sh
# Verifies layer loading, loader negotiation, and diagnostics counters.
set -eu

LAYER_DIR="${1:?usage: test_vulkan_layer.sh <layer-dir> <vk-smoke>}"
SMOKE="${2:?usage: test_vulkan_layer.sh <layer-dir> <vk-smoke>}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
OUT="$TMP/vk.json"

set +e
VK_LAYER_PATH="$LAYER_DIR" VK_INSTANCE_LAYERS=VK_LAYER_VELOCITY_diagnostics \
  VELOCITY_VK_OUTPUT="$OUT" "$SMOKE" >"$TMP/smoke.out" 2>"$TMP/smoke.err"
STATUS=$?
set -e
if [ "$STATUS" -eq 77 ]; then
  echo "skipping: no Vulkan device available"
  exit 77
fi
if [ "$STATUS" -ne 0 ]; then
  echo "vulkan smoke failed ($STATUS)" >&2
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
assert d["instances_created"] >= 1, d
assert d["devices_created"] >= 1, d
assert d["queues_registered"] >= 1, d
assert d["submit_calls"] >= 1, d
assert d["fences_created"] >= 1, d
assert d["fence_wait_calls"] >= 1, d
assert d["semaphores_created"] >= 1, d
print("vulkan layer report ok")
PY
fi

# Run the real loader diagnostic under the layer too when available.
if command -v vulkaninfo >/dev/null 2>&1; then
  VK_LAYER_PATH="$LAYER_DIR" VK_INSTANCE_LAYERS=VK_LAYER_VELOCITY_diagnostics \
    timeout 15 vulkaninfo --summary >/dev/null 2>"$TMP/vkinfo.err" || true
  if grep -qi "cannot open shared object\|layer.*failed" "$TMP/vkinfo.err"; then
    echo "vulkaninfo reported layer load failure" >&2
    cat "$TMP/vkinfo.err" >&2
    exit 1
  fi
fi
echo "vulkan layer test passed"
