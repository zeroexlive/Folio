#!/bin/sh
# Clean install/remove check for the relay component.
# Usage: scripts/test-relay-install.sh <build-dir>
set -eu

build_dir=${1:?build dir required}
dest=$(mktemp -d)
trap 'rm -rf "$dest"' EXIT INT TERM

DESTDIR="$dest" cmake --install "$build_dir" --component relay >/dev/null

test -x "$dest/usr/bin/folio-collab-relay" || \
  test -x "$dest/usr/local/bin/folio-collab-relay"
relay=$(find "$dest" -name folio-collab-relay -type f | head -n 1)
host=$(find "$dest" -name folio-collab-host -type f | head -n 1)
unit=$(find "$dest" -name folio-collab-relay.service -type f | head -n 1)
sysusers=$(find "$dest" -path '*sysusers.d/folio-collab.conf' -type f | head -n 1)
doc=$(find "$dest" -path '*doc/folio/RELAY.md' -type f | head -n 1)
test -n "$relay" && test -n "$host" && test -n "$unit" && \
  test -n "$sysusers" && test -n "$doc"
"$relay" --help >/dev/null 2>&1
grep -q 'folio-collab-relay --bind' "$unit"
grep -q 'Backup and restore' "$doc"

rm -rf "$dest"
test ! -e "$dest"
trap - EXIT INT TERM
echo "relay install/remove test passed"
