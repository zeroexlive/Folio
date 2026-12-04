#!/bin/sh
set -eu
cd "$(dirname "$0")/.."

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

if [ -n "${FOLIO_CUI_DIR:-}" ]; then
  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCUI_PLATFORM=sdl2 \
    -DFOLIO_CUI_DIR="$FOLIO_CUI_DIR" -DFOLIO_OFFLINE="$offline" \
    -DFOLIO_ASSISTANT_HOST=ON -DFOLIO_COLLAB_HOST=ON \
    -DCUI_BUILD_EXAMPLES=OFF -DCUI_BUILD_TESTS=OFF
else
  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCUI_PLATFORM=sdl2 \
    -DFOLIO_OFFLINE="$offline" \
    -DFOLIO_ASSISTANT_HOST=ON -DFOLIO_COLLAB_HOST=ON \
    -DCUI_BUILD_EXAMPLES=OFF -DCUI_BUILD_TESTS=OFF
fi
cmake --build build --parallel "$jobs"
ctest --test-dir build --output-on-failure
