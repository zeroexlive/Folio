#!/bin/sh
# Run Folio's coverage-guided libFuzzer parser targets.
# Usage: scripts/run-fuzzers.sh [build-dir] [seconds-per-target]
set -eu

build=${1:-build-fuzz}
seconds=${2:-60}
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)

case "$seconds" in
  ''|*[!0-9]*)
    echo "seconds-per-target must be a positive integer" >&2
    exit 2
    ;;
esac
if [ "$seconds" -lt 1 ]; then
  echo "seconds-per-target must be a positive integer" >&2
  exit 2
fi

run_target() {
  name=$1
  corpus=$2
  binary="$build/folio-fuzz-$name"
  work="$build/fuzz-corpus/$name"
  artifacts="$build/fuzz-artifacts/$name-"
  if [ ! -x "$binary" ]; then
    echo "missing fuzzer binary: $binary" >&2
    echo "configure with -DFOLIO_FUZZERS=ON and build the fuzz targets" >&2
    exit 1
  fi
  mkdir -p "$work" "$build/fuzz-artifacts"
  echo "== folio-fuzz-$name (${seconds}s) =="
  "$binary" "$work" "$root/tests/fuzz/corpus/$corpus" \
    -max_total_time="$seconds" \
    -timeout=10 \
    -rss_limit_mb=1024 \
    -artifact_prefix="$artifacts" \
    -print_final_stats=1
}

run_target helper helper
run_target collab-batch collab-batch
run_target collab-presence collab-presence
run_target assistant-proposal assistant-proposal
run_target assistant-sse assistant-sse
