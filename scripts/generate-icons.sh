#!/bin/sh
# Regenerate the hicolor app icons from the official F-06 SVG source.
# The PNGs are checked in because CMake installs them (see CMakeLists.txt)
# and scripts/package-deb.sh copies them into the .deb; the SVG remains
# the single source of truth. Requires rsvg-convert (librsvg2-bin).
# Usage: scripts/generate-icons.sh
set -eu
cd "$(dirname "$0")/.."
command -v rsvg-convert >/dev/null || { echo "Missing rsvg-convert (install librsvg2-bin)" >&2; exit 1; }
for size in 32 48 64 128 256 512; do
  rsvg-convert -w "$size" -h "$size" packaging/folio.svg -o "packaging/folio-$size.png"
done
echo "Generated packaging/folio-{32,48,64,128,256,512}.png from packaging/folio.svg"
