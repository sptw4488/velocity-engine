#!/bin/sh
# Remove only files recorded in the CMake install manifest.
# Usage: scripts/uninstall.sh [manifest] [prefix]
set -eu

MANIFEST="${1:-build/install_manifest.txt}"
PREFIX="${2:-${PREFIX:-$HOME/.local}}"

if [ ! -f "$MANIFEST" ]; then
  echo "install manifest not found: $MANIFEST" >&2
  exit 1
fi

while IFS= read -r file; do
  [ -n "$file" ] || continue
  case "$file" in
    "$PREFIX"/*)
      if [ -e "$file" ] || [ -L "$file" ]; then
        rm -f -- "$file"
        echo "removed $file"
      fi
      ;;
    *)
      echo "skipped (outside prefix): $file"
      ;;
  esac
done < "$MANIFEST"

# Remove now-empty directories that belong to Velocity Engine only.
for d in \
  "$PREFIX/include/velocity" \
  "$PREFIX/share/velocity-engine"; do
  if [ -d "$d" ]; then rmdir "$d" 2>/dev/null || true; fi
done
echo "Uninstall complete (only manifest-listed files were removed)."
