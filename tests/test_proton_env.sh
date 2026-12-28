#!/bin/sh
# Verifies velocity-launch preserves Proton/Wine environment variables and that
# the Vulkan layer works with a Proton-like environment present.
set -eu

LAUNCH="${1:?usage: test_proton_env.sh <velocity-launch> <vk_smoke> <layer-dir> [build-dir]}"
VK_SMOKE="${2:?}"
LAYER_DIR="${3:?}"
BUILD_DIR="${4:-}"
if [ -n "$BUILD_DIR" ]; then export VELOCITY_ROOT="$BUILD_DIR"; fi
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

out="$(STEAM_COMPAT_DATA_PATH="$TMP/compatdata" \
  STEAM_COMPAT_CLIENT_INSTALL_PATH="$TMP/steam" \
  WINEPREFIX="$TMP/prefix" \
  PROTON_VERSION="test-proton" \
  SteamGameId=999999 \
  "$LAUNCH" --vulkan --out-dir "$TMP/run" -- sh -c 'printf "%s|%s|%s|%s|%s|%s" "$STEAM_COMPAT_DATA_PATH" "$STEAM_COMPAT_CLIENT_INSTALL_PATH" "$WINEPREFIX" "$PROTON_VERSION" "$SteamGameId" "$VK_INSTANCE_LAYERS"')"
expected_prefix="$TMP/compatdata|$TMP/steam|$TMP/prefix|test-proton|999999|VK_LAYER_VELOCITY_diagnostics"
if [ "$out" != "$expected_prefix" ]; then
  echo "Proton environment not preserved: $out" >&2
  exit 1
fi

# Run the real Vulkan smoke under Proton-like env with the layer active.
VK_LAYER_PATH="$LAYER_DIR" VK_INSTANCE_LAYERS=VK_LAYER_VELOCITY_diagnostics \
  STEAM_COMPAT_DATA_PATH="$TMP/compatdata" WINEPREFIX="$TMP/prefix" \
  VELOCITY_VK_OUTPUT="$TMP/vk.json" "$VK_SMOKE" >/dev/null 2>"$TMP/vk.err" || {
    status=$?
    if [ "$status" -eq 77 ]; then
      echo "proton env test skipped: $(cat "$TMP/vk.err")"
      exit 77
    fi
    echo "vk smoke failed under Proton-like env" >&2
    cat "$TMP/vk.err" >&2
    exit 1
  }
if [ ! -s "$TMP/vk.json" ]; then
  echo "layer report missing under Proton-like env" >&2
  exit 1
fi
echo "proton environment test passed"
