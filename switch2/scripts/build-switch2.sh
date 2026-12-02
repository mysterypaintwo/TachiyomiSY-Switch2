#!/usr/bin/env bash
# Builds TachiyomiSY as a Nintendo Switch 2 homebrew NRO.
#
# Needs devkitPro (devkitA64, switch-dev, switch-portlibs) plus the ounce
# devkit (libounce, OunceVK): sh ../ounce-devkit/install.sh
#
# Do not source $DEVKITPRO/switch2vars.sh first: it exports -fPIC, and
# libounce's linker script cannot link PIC TLS (found by the Furnace port).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
: "${DEVKITPRO:=/opt/devkitpro}"
export DEVKITPRO
if [ ! -f "$DEVKITPRO/libounce/cmake/Switch2.cmake" ]; then
  echo "libounce is not installed in $DEVKITPRO (run ounce-devkit/install.sh)" >&2
  exit 1
fi
unset CFLAGS CXXFLAGS CPPFLAGS LDFLAGS LIBS ARCH
export PATH="$DEVKITPRO/tools/bin:$DEVKITPRO/devkitA64/bin:$PATH"
BUILD_DIR="${BUILD_DIR:-build-s2}"
cmake -S . -B "$BUILD_DIR" \
  -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/libounce/cmake/Switch2.cmake" \
  -DCMAKE_BUILD_TYPE="${BUILD_TYPE:-RelWithDebInfo}"
cmake --build "$BUILD_DIR" -j"$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"
NRO="$BUILD_DIR/tachiyomisy.nro"
[ -f "$NRO" ] || { echo "build finished but $NRO is missing" >&2; exit 1; }
echo
echo "built: $NRO ($(du -h "$NRO" | cut -f1))"
echo "ELF for crash symbolization: $BUILD_DIR/tachiyomisy.elf (keep it with each NRO you test)"
echo "Install: copy it to sdmc:/switch/TachiyomiSY/tachiyomisy.nro and launch from the homebrew menu."
