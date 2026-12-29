#!/bin/sh
# Verifies user-local installation and manifest-only removal in a temporary prefix.
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${1:-$ROOT/build}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

PREFIX="$TMP/prefix"
cmake --install "$BUILD_DIR" --prefix "$PREFIX" --strip >/dev/null

if [ -e "$PREFIX/lib/libvelocity.so" ]; then
  LIBDIR="$PREFIX/lib"
elif [ -e "$PREFIX/lib64/libvelocity.so" ]; then
  LIBDIR="$PREFIX/lib64"
else
  echo "missing installed libvelocity.so in lib/ or lib64/" >&2
  exit 1
fi

for f in \
  "$PREFIX/bin/velocity" \
  "$PREFIX/bin/velocity-monitor" \
  "$PREFIX/bin/velocity-alloc-bench" \
  "$PREFIX/bin/velocity-allocator-bench" \
  "$PREFIX/bin/velocity-launch" \
  "$LIBDIR/libvelocity.so" \
  "$LIBDIR/libvelocityalloc.so" \
  "$PREFIX/include/velocity/runtime.h" \
  "$PREFIX/include/velocity/alloc.h" \
  "$PREFIX/share/velocity-engine/velocity.conf.example"; do
  if [ ! -e "$f" ]; then
    echo "missing installed file: $f" >&2
    exit 1
  fi
done

if [ -e "$LIBDIR/libvelocityalloc_shim.so" ] || \
   [ -e "$PREFIX/bin/velocityalloc_shim" ]; then
  echo "experimental preload shim must never be installed" >&2
  exit 1
fi
"$PREFIX/bin/velocity" --json memory-eval status >/dev/null

# Create an unrelated user file in the prefix and ensure uninstall leaves it.
UNRELATED="$PREFIX/share/velocity-engine/user-note.txt"
echo "keep me" > "$UNRELATED"

"$ROOT/scripts/uninstall.sh" "$BUILD_DIR/install_manifest.txt" "$PREFIX" >/dev/null

for f in \
  "$PREFIX/bin/velocity" \
  "$PREFIX/bin/velocity-monitor" \
  "$PREFIX/bin/velocity-allocator-bench" \
  "$LIBDIR/libvelocity.so.0" \
  "$LIBDIR/libvelocityalloc.so.0" \
  "$PREFIX/include/velocity/runtime.h" \
  "$PREFIX/include/velocity/alloc.h"; do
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
