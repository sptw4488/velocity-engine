#!/bin/sh
# Verifies the per-process launcher sets only the requested environment.
set -eu

LAUNCH="${1:?usage: test_launch.sh <velocity-launch> [build-dir]}"
BUILD_DIR="${2:-}"
if [ -n "$BUILD_DIR" ]; then export VELOCITY_ROOT="$BUILD_DIR"; fi
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

out="$(env -u LD_PRELOAD -u VK_INSTANCE_LAYERS -u VELOCITY_GL_INSTRUMENT \
  "$LAUNCH" --out-dir "$TMP/none" -- sh -c 'printf "%s|%s|%s" "${VELOCITY_GL_INSTRUMENT:-none}" "${VK_INSTANCE_LAYERS:-none}" "${VELOCITY_VK_OUTPUT:-none}"')"
if [ "$out" != "none|none|none" ]; then
  echo "unexpected default env: $out" >&2
  exit 1
fi

out="$(env -u LD_PRELOAD -u VK_INSTANCE_LAYERS -u VELOCITY_GL_INSTRUMENT \
  "$LAUNCH" --opengl --out-dir "$TMP/gl" -- sh -c 'printf "%s|%s|%s" "${VELOCITY_GL_INSTRUMENT:-none}" "${VELOCITY_GL_OUTPUT:-none}" "${LD_PRELOAD:-none}"')"
case "$out" in
  1\|"$TMP/gl"/opengl.json\|*libvelocity.so*) ;;
  *) echo "unexpected opengl env: $out" >&2; exit 1 ;;
esac

out="$(env -u VK_INSTANCE_LAYERS -u VELOCITY_VK_OUTPUT \
  "$LAUNCH" --vulkan --out-dir "$TMP/vk" -- sh -c 'printf "%s|%s|%s" "${VK_INSTANCE_LAYERS:-none}" "${VELOCITY_VK_OUTPUT:-none}" "${VK_LAYER_PATH:-none}"')"
case "$out" in
  VK_LAYER_VELOCITY_diagnostics\|"$TMP/vk"/vulkan.json\|*) ;;
  *) echo "unexpected vulkan env: $out" >&2; exit 1 ;;
esac

if "$LAUNCH" --out-dir "$TMP/x" >/dev/null 2>&1; then
  echo "launcher should fail without a command" >&2
  exit 1
fi
echo "launch wrapper test passed"
