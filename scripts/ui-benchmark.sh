#!/bin/sh
# Deterministic shell smoke/benchmark harness for the reference UI phases.
# Usage: scripts/ui-benchmark.sh [folio-binary] [output-dir]
set -eu

binary=${1:-./build-lite/folio}
out=${2:-/tmp/folio-ui-benchmark}
mkdir -p "$out"
workspace="$out/workspace"
mkdir -p "$workspace/src"
cat >"$workspace/src/main.c" <<'EOF'
#include <stdio.h>

int main(void) {
    puts("Folio");
    return 0;
}
EOF
cat >"$workspace/README.md" <<'EOF'
# Folio demo workspace
EOF

display=:99
Xvfb "$display" -screen 0 1440x900x24 >"$out/xvfb.log" 2>&1 &
xvfb_pid=$!
cleanup() {
    kill "$folio_pid" 2>/dev/null || true
    kill "$xvfb_pid" 2>/dev/null || true
}
trap cleanup EXIT INT TERM
sleep 1

mkdir -p "$out/home" "$out/data"
start_ms=$(date +%s%3N)
DISPLAY="$display" HOME="$out/home" XDG_DATA_HOME="$out/data" \
    "$binary" "$workspace" "$workspace/src/main.c" >"$out/folio.log" 2>&1 &
folio_pid=$!
sleep 3
end_ms=$(date +%s%3N)

if ! kill -0 "$folio_pid" 2>/dev/null; then
    echo "Folio exited during UI benchmark" >&2
    cat "$out/folio.log" >&2
    exit 1
fi

rss=$(awk '/^VmRSS:/ {print $2}' "/proc/$folio_pid/status")
pss=$(awk '/^Pss:/ {print $2}' "/proc/$folio_pid/smaps_rollup" 2>/dev/null || echo unknown)
printf 'startup_window_ms=%s\nrss_kib=%s\npss_kib=%s\n' \
    "$((end_ms - start_ms))" "$rss" "$pss" | tee "$out/report.txt"
printf '{"startup_window_ms":%s,"rss_kib":%s,"pss_kib":%s}\n' \
    "$((end_ms - start_ms))" "$rss" "${pss:-0}" > "$out/report.json"

if command -v import >/dev/null 2>&1; then
    DISPLAY="$display" import -window root "$out/editor-1440x900.png"
    echo "screenshot=$out/editor-1440x900.png"
else
    echo "screenshot=unavailable (ImageMagick import not installed)"
fi
