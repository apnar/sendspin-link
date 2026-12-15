#!/bin/sh
# fuzz/run.sh TARGET [SECONDS [JOBS]]: run one harness (http, esphome, mdns, settings, gatt, backup, bt) from build-fuzz.  The working
# corpus grows in build-fuzz/corpus-TARGET (seeded from fuzz/corpus/TARGET), crashes land in build-fuzz/crash-TARGET/.
set -e
T=$1 S=${2:-300} J=${3:-1}
[ -n "$T" ] || { echo "usage: $0 http|esphome|mdns|settings|gatt|backup|bt [seconds [jobs]]" >&2; exit 2; }
B=$(cd "$(dirname "$0")/../build-fuzz" && pwd)
mkdir -p "$B"/corpus-"$T" "$B"/crash-"$T" "$B"/work-"$T"
cp -n "$(dirname "$0")"/corpus/"$T"/* "$B"/corpus-"$T"/ 2>/dev/null || true
cd "$B"/work-"$T"          # (with -jobs each worker logs to fuzz-N.log here)
exec "$B"/fuzz/fuzz_"$T" "$B"/corpus-"$T" -max_total_time="$S" -jobs="$J" -workers="$J" -max_len=4096 -timeout=10 \
    -rss_limit_mb=2048 -artifact_prefix="$B"/crash-"$T"/ -print_final_stats=1
