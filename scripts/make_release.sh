#!/bin/sh
# Build reproducible source and user-local binary release packages.
# Usage: scripts/make_release.sh [build-dir]
set -eu

ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
BUILD_DIR="${1:-$ROOT/build}"
cd "$ROOT"

VERSION="$(sed -n 's/^#define VELOCITY_VERSION_STRING "\(.*\)"/\1/p' include/velocity/version.h)"
if [ -z "$VERSION" ]; then
  echo "cannot determine version" >&2
  exit 1
fi
NAME="velocity-engine-$VERSION"

DIST="$ROOT/dist"
rm -rf "$DIST"
mkdir -p "$DIST/pkgroot/$NAME"

# Source archive (exclude build trees, prior artifacts, VCS metadata).
tar -czf "$DIST/$NAME-source.tar.gz" \
  --exclude='./build' --exclude='./build-*' --exclude='./dist' --exclude='./.git' \
  --exclude='./*.tar.gz' --exclude='./*.swp' --exclude='./RELEASE_CHECKLIST.md' \
  --transform "s,^\\.,$NAME," \
  "."

# User-local binary package layout (extract into prefix, e.g. ~/.local).
cmake --install "$BUILD_DIR" --prefix "$DIST/pkgroot/$NAME" --strip >/dev/null

# Record the exact files contained in the binary package for safe removal.
(
  cd "$DIST/pkgroot/$NAME"
  find . -type f -o -type l | sed 's,^\./,,' | LC_ALL=C sort > share/velocity-engine/package-files.txt
)

cat > "$DIST/pkgroot/$NAME/share/velocity-engine/PACKAGE_README.txt" <<'PKG'
Velocity Engine user-local binary package.

Install by extracting into a prefix such as ~/.local:
  mkdir -p ~/.local
  tar -C ~/.local --strip-components=1 -xzf velocity-engine-<version>-linux-x86_64.tar.gz

Vulkan layer (opt-in per process):
  export VK_LAYER_PATH="$HOME/.local/share/vulkan/explicit_layer.d"
  export VK_INSTANCE_LAYERS=VK_LAYER_VELOCITY_diagnostics

OpenGL instrumentation (opt-in per process):
  export LD_PRELOAD="$HOME/.local/lib/libvelocity.so"
  export VELOCITY_GL_INSTRUMENT=1

Alternatively use the installed `velocity-launch` wrapper.

Uninstall: remove only the files listed in share/velocity-engine/package-files.txt
(relative to the install prefix). User config under ~/.config/velocity-engine and
state/reports under ~/.local/state/velocity-engine are not part of the package.
PKG

# Recompute manifest after adding package README.
(
  cd "$DIST/pkgroot/$NAME"
  find . -type f -o -type l | sed 's,^\./,,' | LC_ALL=C sort > share/velocity-engine/package-files.txt
)

tar -C "$DIST/pkgroot" -czf "$DIST/$NAME-linux-x86_64.tar.gz" "$NAME"
rm -rf "$DIST/pkgroot"

(
  cd "$DIST"
  sha256sum "$NAME-source.tar.gz" "$NAME-linux-x86_64.tar.gz" > SHA256SUMS
)
echo "created packages in $DIST:"
ls -lh "$DIST"
