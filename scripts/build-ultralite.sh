#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
root=$PWD
prefix="$root/.deps/sdl-lite"
src=${FOLIO_SDL_DIR:-$root/.deps/SDL}
sdl_commit=ba2f78a0069118a6c583f1fbf1420144ffa35bad
cui_commit=f9597a30d3bba4f7ef3e0f918e31c28bdcd4d2a3

jobs=${JOBS:-2}
case "$jobs" in
  ''|*[!0-9]*|0)
    echo "JOBS must be a positive integer" >&2
    exit 2
    ;;
esac

offline=${FOLIO_OFFLINE:-OFF}
case "$offline" in
  1|ON|on|true|TRUE) offline=ON ;;
  0|OFF|off|false|FALSE) offline=OFF ;;
  *)
    echo "FOLIO_OFFLINE must be ON or OFF" >&2
    exit 2
    ;;
esac

verify_checkout() {
  checkout=$1
  expected=$2
  label=$3
  if [ -d "$checkout/.git" ]; then
    actual=$(git -C "$checkout" rev-parse HEAD)
    if [ "$actual" != "$expected" ]; then
      echo "ERROR: $label checkout is $actual, expected $expected" >&2
      exit 1
    fi
  fi
}

mkdir -p .deps
if [ ! -f "$src/CMakeLists.txt" ]; then
  if [ "$offline" = ON ]; then
    echo "ERROR: FOLIO_OFFLINE=ON and SDL source is missing at $src" >&2
    echo "Set FOLIO_SDL_DIR to a local SDL release-2.30.6 checkout." >&2
    exit 1
  fi
  git clone --depth 1 --branch release-2.30.6 \
    https://github.com/libsdl-org/SDL.git "$src"
fi
verify_checkout "$src" "$sdl_commit" SDL

cmake -S "$src" -B .deps/sdl-build -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib \
  -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_STATIC_PIC=ON \
  -DSDL2_DISABLE_INSTALL=OFF -DSDL_TEST=OFF -DSDL_TESTS=OFF \
  -DSDL_AUDIO=OFF -DSDL_JOYSTICK=OFF -DSDL_HAPTIC=OFF -DSDL_SENSOR=OFF \
  -DSDL_HIDAPI=OFF -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF -DSDL_VULKAN=OFF \
  -DSDL_X11=ON -DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF -DSDL_RPI=OFF \
  -DSDL_VIVANTE=OFF -DSDL_OFFSCREEN=OFF -DSDL_ALSA=OFF \
  -DSDL_PULSEAUDIO=OFF -DSDL_PIPEWIRE=OFF -DSDL_JACK=OFF \
  -DSDL_LIBSAMPLERATE=OFF
cmake --build .deps/sdl-build --parallel "$jobs"
cmake --install .deps/sdl-build

# Explicit config location avoids accidentally selecting system SDL.
config=$(find "$prefix" -name SDL2Config.cmake -o -name sdl2-config.cmake | head -n 1)
[ -n "$config" ] || { echo 'Private SDL2 config missing' >&2; exit 1; }

# Keep the CUI patch in a private checkout, never edit a user's original.
cui="$root/.deps/cui-lite"
if [ ! -f "$cui/CMakeLists.txt" ]; then
  if [ -n "${FOLIO_CUI_DIR:-}" ]; then
    cp -a "$FOLIO_CUI_DIR" "$cui"
  elif [ "$offline" = ON ]; then
    echo "ERROR: FOLIO_OFFLINE=ON and CUI source is missing at $cui" >&2
    echo "Set FOLIO_CUI_DIR to a local CUI v1.5.0 checkout." >&2
    exit 1
  else
    git clone --depth 1 --branch v1.5.0 \
      https://github.com/yappologistic/CUI.git "$cui"
  fi
fi
verify_checkout "$cui" "$cui_commit" CUI
python3 scripts/patch-cui-lite.py "$cui"

cmake -S . -B build-lite -DCMAKE_BUILD_TYPE=Release -DCUI_PLATFORM=sdl2 \
  -DFOLIO_ULTRALITE=ON -DFOLIO_ULTRALITE_PRIVATE_SDL=ON \
  -DSDL2_DIR="$(dirname "$config")" -DCMAKE_FIND_PACKAGE_PREFER_CONFIG=ON \
  -DFOLIO_CUI_DIR="$cui" -DFOLIO_OFFLINE="$offline" \
  -DCUI_BUILD_EXAMPLES=OFF -DCUI_BUILD_TESTS=OFF -DCUI_VULKAN=OFF
cmake --build build-lite --parallel "$jobs"
ctest --test-dir build-lite --output-on-failure

if ldd build-lite/folio | grep -Eiq \
  'libSDL2|libGL\.|libEGL|libOpenGL|mesa|gallium|llvm'; then
  echo 'ERROR: unexpected shared SDL/OpenGL/Mesa/LLVM dependency' >&2
  ldd build-lite/folio >&2
  exit 1
fi
