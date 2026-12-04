#!/bin/sh
# Build a native Debian package from the existing UltraLite Release build.
set -eu
cd "$(dirname "$0")/.."
root=$PWD
build=${FOLIO_BUILD_DIR:-build-lite}
case "$build" in /*) ;; *) build="$root/$build";; esac
version=2.5.4-1
for cmd in dpkg dpkg-deb dpkg-shlibdeps readelf strip ldd; do
 command -v "$cmd" >/dev/null || { echo "Missing $cmd (install dpkg-dev binutils)" >&2; exit 1; }
done
if [ ! -f "$root/THIRD-PARTY-NOTICES.md" ]; then
 echo 'Missing THIRD-PARTY-NOTICES.md' >&2; exit 1
fi
if [ ! -x "$build/folio" ]; then
 echo 'Build UltraLite first: JOBS=$(nproc) ./scripts/build-ultralite.sh' >&2; exit 1
fi
grep -qx 'FOLIO_ULTRALITE:BOOL=ON' "$build/CMakeCache.txt" || { echo 'Not an UltraLite build' >&2; exit 1; }
# Refuse stale binaries: any source newer than the binary requires a rebuild.
stale=$(find "$root" -path "$root/.git" -prune -o -path "$root/.deps" -prune -o -path "$root/build-lite" -prune -o -path "$root/dist" -prune -o -type f \( -name '*.c' -o -name '*.h' -o -name 'CMakeLists.txt' \) -newer "$build/folio" -print | head -n 1)
if [ -n "$stale" ]; then
 echo "Stale UltraLite binary; source is newer: $stale" >&2
 echo 'Rebuild before packaging.' >&2; exit 1
fi
arch=$(dpkg --print-architecture)
machine=$(LC_ALL=C readelf -h "$build/folio" | sed -n 's/^ *Machine: *//p')
case "$arch:$machine" in amd64:*X86-64*|arm64:AArch64|armhf:ARM|armel:ARM|i386:*80386*) ;; *) echo "Unsupported or mismatched native architecture: $arch / $machine" >&2; exit 1;; esac
if [ "$arch" = armhf ]; then
 LC_ALL=C readelf -A "$build/folio" | grep -q 'Tag_ABI_VFP_args: VFP registers' || { echo 'ARM hard-float ABI not confirmed' >&2; exit 1; }
fi
links=$(ldd "$build/folio")
if printf '%s\n' "$links" | grep -Eq 'not found|libSDL2|libLLVM|libgallium|libGL(X|dispatch)?\.so|libEGL\.so'; then
 echo 'Unexpected or missing shared libraries in UltraLite binary:' >&2; printf '%s\n' "$links" >&2; exit 1
fi
if ! printf '%s\n' "$links" | grep -q 'libvterm'; then
 echo 'Interactive terminal library missing. Install libvterm-dev and rebuild.' >&2; exit 1
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
stage="$work/stage"
mkdir -p "$stage/DEBIAN" "$stage/usr/bin" "$stage/usr/share/applications" "$stage/usr/share/icons/hicolor/256x256/apps" "$stage/usr/share/doc/folio" "$stage/usr/share/folio/themes" "$work/debian"
install -m 755 "$build/folio" "$stage/usr/bin/folio"
strip --strip-unneeded "$stage/usr/bin/folio"
install -m 644 packaging/folio.desktop "$stage/usr/share/applications/folio.desktop"
for size in 32 48 64 128 256 512; do
 install -Dm644 "packaging/folio-$size.png" "$stage/usr/share/icons/hicolor/${size}x${size}/apps/folio.png"
done
mkdir -p "$stage/usr/share/folio/extensions"
for ext in extensions/*; do [ -f "$ext" ] && install -m 644 "$ext" "$stage/usr/share/folio/extensions/"; done
install -m 644 EXTENSIONS.md "$stage/usr/share/doc/folio/"
for theme in themes/*; do [ -f "$theme" ] && install -m 644 "$theme" "$stage/usr/share/folio/themes/"; done
install -m 644 README.md ULTRALITE.md LICENSE NOTICE THIRD-PARTY-NOTICES.md "$stage/usr/share/doc/folio/"
# Keep third-party license notices from the exact dependency checkouts.
for dep in "$root/.deps/SDL" "$root/.deps/cui-lite"; do
 found=0
 for license in "$dep"/LICENSE* "$dep"/COPYING*; do
  [ -f "$license" ] || continue
  found=1
  install -m 644 "$license" "$stage/usr/share/doc/folio/$(basename "$dep")-$(basename "$license")"
 done
 if [ "$found" -ne 1 ]; then
  echo "Missing license text in dependency checkout: $dep" >&2; exit 1
 fi
done
cat > "$work/debian/control" <<EOF
Source: folio
Section: editors
Priority: optional
Maintainer: Lucas (zeroexlive) <84627588+zeroexlive@users.noreply.github.com>

Package: folio
Architecture: any
Description: Lightweight native code editor
EOF
# Compute the actual Debian library dependencies on the build host.
deps=$(cd "$work" && dpkg-shlibdeps -O -e"$stage/usr/bin/folio" | sed -n 's/^shlibs:Depends=//p')
[ -n "$deps" ] || { echo 'Could not resolve runtime dependencies' >&2; exit 1; }
size=$(du -sk "$stage/usr" | cut -f1)
cat > "$stage/DEBIAN/control" <<EOF
Package: folio
Version: $version
Section: editors
Priority: optional
Architecture: $arch
Maintainer: Lucas (zeroexlive) <84627588+zeroexlive@users.noreply.github.com>
Installed-Size: $size
Depends: $deps, python3 (>= 3.9)
Recommends: git
Suggests: clangd, build-essential, nodejs
Description: Lightweight native code editor (UltraLite)
 Native C code editor with CPU rendering and private static SDL2.
 Includes workspace tools, syntax highlighting, Git integration,
 language server client and interactive terminal.
EOF
(cd "$stage" && find usr -type f -print0 | sort -z | xargs -0 md5sum > DEBIAN/md5sums)
mkdir -p "$root/dist"
out="$root/dist/folio_${version}_${arch}.deb"
# dpkg-deb rejects control/data dirs outside 0755-0775 (restrictive umask).
find "$stage" -type d -exec chmod 755 {} +
dpkg-deb --root-owner-group --build "$stage" "$out"
dpkg-deb --info "$out"
printf '\nPackage: %s\nInstall: sudo apt install %s\n' "$out" "$out"
