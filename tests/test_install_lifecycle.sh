#!/bin/sh
# Clean install / reinstall (upgrade) / uninstall lifecycle test.
# Verifies user config and reports are preserved and only manifest files are removed.
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${1:-$ROOT/build}"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

PREFIX="$TMP/prefix"
export XDG_CONFIG_HOME="$TMP/config-home"
export XDG_STATE_HOME="$TMP/state-home"
export XDG_DATA_HOME="$TMP/data-home"
MANIFEST="$BUILD_DIR/install_manifest.txt"

# 1) Clean install into temp prefix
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
  "$PREFIX/share/velocity-engine/velocity.conf.example" \
  "$PREFIX/share/vulkan/explicit_layer.d/VkLayer_velocity.json"; do
  [ -e "$f" ] || { echo "missing installed file: $f" >&2; exit 1; }
done
"$PREFIX/bin/velocity" --version >/dev/null

# Manifest library_path must resolve relative to the manifest (relocatable prefix).
if command -v python3 >/dev/null 2>&1; then
  python3 - "$PREFIX/share/vulkan/explicit_layer.d/VkLayer_velocity.json" <<'PYCHECK'
import json, os, sys
manifest = sys.argv[1]
d = json.load(open(manifest))
p = d["layer"]["library_path"]
if not os.path.isabs(p):
    p = os.path.normpath(os.path.join(os.path.dirname(manifest), p))
assert os.path.exists(p), f"layer library_path does not resolve: {p}"
PYCHECK
fi

# Installed binaries must not contain build-tree RPATH/RUNPATH.
if command -v readelf >/dev/null 2>&1; then
  if readelf -d "$PREFIX/bin/velocity" | grep -qE 'RPATH|RUNPATH'; then
    echo "installed binary contains RPATH/RUNPATH" >&2
    exit 1
  fi
  if readelf -d "$LIBDIR/libvelocity.so" | grep -qE 'RPATH|RUNPATH'; then
    echo "installed library contains RPATH/RUNPATH" >&2
    exit 1
  fi
fi

# 2) User config and report data must live outside the prefix and be preserved.
mkdir -p "$XDG_CONFIG_HOME/velocity-engine" "$XDG_STATE_HOME/velocity-engine/runs/test-run"
CONF="$XDG_CONFIG_HOME/velocity-engine/velocity.conf"
cp "$PREFIX/share/velocity-engine/velocity.conf.example" "$CONF"
REPORT="$XDG_STATE_HOME/velocity-engine/runs/test-run/report.json"
printf '{"test":"preserve-me"}\n' > "$REPORT"
"$PREFIX/bin/velocity" config validate --config "$CONF" | grep -q "config valid"

# 3) Reinstall over an existing install (upgrade path) must succeed cleanly.
cmake --install "$BUILD_DIR" --prefix "$PREFIX" --strip >/dev/null
"$PREFIX/bin/velocity" --json status | grep -q '"profile"'

# 4) Uninstall removes only manifest-listed files.
"$ROOT/scripts/uninstall.sh" "$MANIFEST" "$PREFIX" >/dev/null

for f in \
  "$PREFIX/bin/velocity" \
  "$PREFIX/bin/velocity-monitor" \
  "$PREFIX/bin/velocity-alloc-bench" \
  "$PREFIX/bin/velocity-allocator-bench" \
  "$PREFIX/bin/velocity-launch" \
  "$LIBDIR/libvelocity.so.0" \
  "$LIBDIR/libvelocityalloc.so.0" \
  "$PREFIX/include/velocity/runtime.h" \
  "$PREFIX/include/velocity/alloc.h" \
  "$PREFIX/share/vulkan/explicit_layer.d/VkLayer_velocity.json"; do
  [ ! -e "$f" ] || { echo "not removed after uninstall: $f" >&2; exit 1; }
done

# 5) Config and report data must still exist after uninstall.
[ -f "$CONF" ] || { echo "user config removed by uninstall" >&2; exit 1; }
[ -f "$REPORT" ] || { echo "user report removed by uninstall" >&2; exit 1; }
grep -q "diagnostics" "$CONF"
grep -q "preserve-me" "$REPORT"

# 6) Every manifest entry must be under the selected prefix (no system writes).
while IFS= read -r entry; do
  [ -n "$entry" ] || continue
  case "$entry" in
    "$PREFIX"/*) ;;
    *) echo "manifest entry outside prefix: $entry" >&2; exit 1 ;;
  esac
done < "$MANIFEST"

echo "install lifecycle test passed"
