#!/bin/sh
set -eu
pid=${1:-$(pgrep -n -x folio || true)}
[ -n "$pid" ] && [ -r "/proc/$pid/status" ] || { echo 'Usage: memory-report.sh FOLIO_PID' >&2; exit 1; }
report(){
 p=$1
 [ -r "/proc/$p/status" ] || return 0
 echo "--- PID $p ---"
 awk '/^(Name|VmRSS|VmHWM|RssAnon|RssFile|RssShmem):/{print}' "/proc/$p/status"
 if [ -r "/proc/$p/smaps_rollup" ]; then awk '/^(Pss|Private_Clean|Private_Dirty|Swap):/{print}' "/proc/$p/smaps_rollup"; fi
 for child in $(pgrep -P "$p" || true); do report "$child"; done
}
report "$pid"
