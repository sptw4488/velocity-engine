#!/bin/sh
# User-local install for Velocity Engine (default prefix: $HOME/.local).
# Only installs Velocity Engine build outputs; does not modify system config.
set -eu

PREFIX="${PREFIX:-$HOME/.local}"
BUILD_DIR="${BUILD_DIR:-build}"
GENERATOR="${GENERATOR:-Ninja}"

cd "$(dirname "$0")/.."

cmake -S . -B "$BUILD_DIR" -G "$GENERATOR" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PREFIX"
cmake --build "$BUILD_DIR"
cmake --install "$BUILD_DIR" --prefix "$PREFIX"

echo "Installed Velocity Engine to $PREFIX"
echo "Add $PREFIX/bin to PATH if needed."
echo "Config example: $PREFIX/share/velocity-engine/velocity.conf.example"
