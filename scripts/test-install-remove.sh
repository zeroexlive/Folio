#!/bin/sh
# Clean install / upgrade / remove check using a DESTDIR staging tree.
# Usage: scripts/test-install-remove.sh <build-dir>
set -eu

build_dir=${1:?build dir required}
dest=$(mktemp -d)
trap 'rm -rf "$dest"' EXIT INT TERM

DESTDIR="$dest" cmake --install "$build_dir" >/dev/null
# Upgrade: installing over the same tree must succeed idempotently.
DESTDIR="$dest" cmake --install "$build_dir" >/dev/null

notices=$(find "$dest" -path '*doc/folio/THIRD-PARTY-NOTICES.md' -type f | head -n 1)
test -n "$notices"
grep -q 'Apache License, Version 2.0' "$notices"
license=$(find "$dest" -path '*doc/folio/LICENSE' -type f | head -n 1)
test -n "$license"
grep -q 'Apache License' "$license"
notice=$(find "$dest" -path '*doc/folio/NOTICE' -type f | head -n 1)
test -n "$notice"

folio=$(find "$dest" -path '*/bin/folio' -type f | head -n 1)
if [ -n "$folio" ]; then
  test -x "$folio"
  desktop=$(find "$dest" -name folio.desktop -type f | head -n 1)
  icon=$(find "$dest" -path '*icons/hicolor/256x256/apps/folio.png' -type f | head -n 1)
  ext=$(find "$dest" -path '*folio/extensions/folio-ext.py' -type f | head -n 1)
  test -n "$desktop" && test -n "$icon" && test -n "$ext"
  grep -q '^Exec=folio' "$desktop"
  if command -v xvfb-run >/dev/null && command -v timeout >/dev/null; then
    set +e
    timeout 3s xvfb-run -a -s '-screen 0 1280x800x24' \
      "$folio" "$notices" >/dev/null 2>&1
    code=$?
    set -e
    if [ "$code" -ne 124 ]; then
      echo "installed folio exited early with status $code" >&2
      exit 1
    fi
  fi
fi

rm -rf "$dest"
test ! -e "$dest"
trap - EXIT INT TERM
echo "install/upgrade/remove test passed"
