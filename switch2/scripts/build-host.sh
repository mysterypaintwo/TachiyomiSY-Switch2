#!/usr/bin/env bash
# Desktop development build (macOS/Linux). Needs SDL2, SDL2_image, SDL2_ttf,
# libarchive and jansson (Homebrew: brew install sdl2 sdl2_image sdl2_ttf
# libarchive jansson).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
# Homebrew's libarchive is keg-only.
# Use the native Homebrew prefix (an old Intel /usr/local install would be the
# wrong architecture on Apple silicon).
BREW_PREFIX="$(brew --prefix 2>/dev/null || echo /usr/local)"
if [ -d "$BREW_PREFIX/opt/libarchive/lib/pkgconfig" ]; then
  export PKG_CONFIG_PATH="$BREW_PREFIX/opt/libarchive/lib/pkgconfig:${PKG_CONFIG_PATH:-}"
fi
# devkitPro's pkg-config must not be used for the desktop build.
export PATH="$(echo "$PATH" | tr ':' '\n' | grep -v devkitpro | paste -sd: -)"
BUILD_DIR="${BUILD_DIR:-build-host}"
cmake -S . -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE="${BUILD_TYPE:-Debug}"
cmake --build "$BUILD_DIR" -j"$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"
echo
echo "built: $BUILD_DIR/tachiyomisy  (run from a folder; it emulates the SD card in ./sdmc)"
