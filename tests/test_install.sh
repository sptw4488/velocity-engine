#!/bin/sh
# Verifies user-local installation and manifest-only removal in a temporary prefix.
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${1:-$ROOT/build}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

PREFIX="$TMP/prefix"
cmake --install "$BUILD_DIR" --prefix "$PREFIX" --strip >/dev/null

for f in \
  "$PREFIX/bin/velocity" \
  "$PREFIX/bin/velocity-monitor" \
  "$PREFIX/bin/velocity-launch" \
  "$PREFIX/lib/libvelocity.so" \
  "$PREFIX/include/velocity/runtime.h" \
  "$PREFIX/share/velocity-engine/velocity.conf.example"; do
  if [ ! -e "$f" ]; then
    echo "missing installed file: $f" >&2
    exit 1
  fi
done

# Create an unrelated user file in the prefix and ensure uninstall leaves it.
UNRELATED="$PREFIX/share/velocity-engine/user-note.txt"
echo "keep me" > "$UNRELATED"

"$ROOT/scripts/uninstall.sh" "$BUILD_DIR/install_manifest.txt" "$PREFIX" >/dev/null

for f in \
  "$PREFIX/bin/velocity" \
  "$PREFIX/bin/velocity-monitor" \
  "$PREFIX/lib/libvelocity.so.0" \
  "$PREFIX/include/velocity/runtime.h"; do
  if [ -e "$f" ]; then
    echo "not removed: $f" >&2
    exit 1
  fi
done
if [ ! -f "$UNRELATED" ]; then
  echo "unrelated file was removed" >&2
  exit 1
fi
echo "install/uninstall test passed"
