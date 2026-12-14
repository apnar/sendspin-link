#!/bin/sh
# link-update (linux/overlay/usr/local/bin/link-update) on a PC: a folder stands for /, small C programs stand for
# the player (one that prints its version, one that does not run).  Staging and its checks, boot's install, the
# trial confirmed, the trial rolled back after three starts, rollback, status, check's parsing of a release (a
# local HTTP server for GitHub), and fetch's refusals.  Needs cc, wget and python3.
#   tests/link-update/run.sh
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
LU=$HERE/../../linux/overlay/usr/local/bin/link-update
fails=0
check() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; fails=$((fails + 1)); fi; }
is() { "$@"; echo $?; }

W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
CC=${CC:-cc}
mk() { printf '#include <stdio.h>\nint main(int c, char **v) { (void)v; if (c > 1) puts("%s"); return 0; }\n' "$2" > "$W/$1.c"
       "$CC" -o "$W/$1" "$W/$1.c"; }
mk v1 v1.0
mk v2 v2.0
printf '#include <stdlib.h>\nint main(void) { abort(); }\n' > "$W/bad.c" && "$CC" -o "$W/bad" "$W/bad.c"
MACHINE=$(od -An -tu2 -j18 -N2 "$W/v1" | tr -d ' \n')

R=$W/root
mkdir -p "$R/usr/local/bin"
cp "$W/v1" "$R/usr/local/bin/sendspin-link"
export LINK_UPDATE_ROOT="$R" LINK_UPDATE_MACHINE="$MACHINE"
U=$R/data/sendspin-linux/update
run() { "$LU" "$@"; }
ver() { "$R/usr/local/bin/sendspin-link" -V; }

# staging: refused unless a runnable ELF for this machine
echo "not a program" > "$W/text"
check "$(run stage "$W/text" | grep -q 'error=not a Linux program'; echo $?)" "stage: a text file refused"
cp "$W/bad" "$W/bad.up"
check "$(run stage "$W/bad.up" 2> /dev/null | grep -q 'error=does not run here'; echo $?)" "stage: a binary that does not run refused"
cp "$W/v2" "$W/other.up"
check "$(LINK_UPDATE_MACHINE=40 run stage "$W/other.up" | grep -q 'error=built for another processor'; echo $?)" \
    "stage: another processor's binary refused"
check "$(is [ ! -e "$U/sendspin-link.new" ])" "stage: nothing staged after refusals"

# stage v2, boot installs it on trial, confirm keeps it
cp "$W/v2" "$W/v2.up"
check "$(run stage "$W/v2.up" | grep -qx 'version=v2.0'; echo $?)" "stage: v2 staged"
run boot
check "$(is [ "$(ver)" = v2.0 ])" "boot: v2 in place"
check "$(is [ "$(cat "$U/trial")" = 0 ])" "boot: on trial"
check "$(is [ "$(cat "$U/sendspin-link.prev.version")" = v1.0 ])" "boot: v1 kept as the previous version"
run boot
check "$(is [ "$(cat "$U/trial")" = 1 ])" "boot again: one start counted"
run confirm v2.0
check "$(is [ ! -e "$U/trial" ])" "confirm: the trial over"
check "$(grep -q 'updated to v2.0' "$U/last"; echo $?)" "confirm: noted"
run boot
check "$(is [ "$(ver)" = v2.0 ])" "boot after confirm: v2 stays"

# rollback: v1 staged again, boot swaps them
check "$(run rollback | grep -qx 'version=v1.0'; echo $?)" "rollback: v1 staged"
run boot
check "$(is [ "$(ver)" = v1.0 ])" "rollback: v1 back in place"
run confirm v1.0

# a new version that never lasts a minute: back to the previous after three starts
cp "$W/v2" "$W/v2b.up"
run stage "$W/v2b.up" > /dev/null
run boot            # installs v2: its first start
run boot            # its second
run boot            # its third
check "$(is [ "$(ver)" = v2.0 ])" "trial: v2 still there for its third start"
run boot            # the fourth start: rolled back
check "$(is [ "$(ver)" = v1.0 ])" "trial: v1 back after three starts without a confirm"
check "$(is [ ! -e "$U/trial" ])" "trial: over after the rollback"
check "$(grep -q 'rolled back to v1.0' "$U/last"; echo $?)" "trial: the rollback noted"
check "$(run status | grep -qx 'prev=1'; echo $?)" "status: a previous version kept"

# check: a release's tag and assets out of GitHub's JSON (a local HTTP server stands in for the API)
mkdir -p "$W/api/repos/o/r/releases"
cat > "$W/api/repos/o/r/releases/latest" << 'JSON'
{
  "tag_name": "v0.2.0",
  "name": "v0.2.0",
  "assets": [
    { "name": "sendspin-link-armv7", "browser_download_url": "https://github.com/o/r/releases/download/v0.2.0/sendspin-link-armv7" },
    { "name": "sendspin-link-armv7.sha256", "browser_download_url": "https://github.com/o/r/releases/download/v0.2.0/sendspin-link-armv7.sha256" }
  ]
}
JSON
PORT=$((20000 + $$ % 20000))
python3 -m http.server "$PORT" --bind 127.0.0.1 --directory "$W/api" > /dev/null 2>&1 &
SRV=$!
i=0; while [ $i -lt 50 ] && ! wget -q -O /dev/null "http://127.0.0.1:$PORT/repos/o/r/releases/latest" 2> /dev/null; do sleep 0.1; i=$((i + 1)); done
out=$(LINK_UPDATE_API="http://127.0.0.1:$PORT" LINK_UPDATE_REPO=o/r run check)
check "$(printf '%s\n' "$out" | grep -qx 'tag=v0.2.0'; echo $?)" "check: the tag"
check "$(printf '%s\n' "$out" | grep -qx 'url=https://github.com/o/r/releases/download/v0.2.0/sendspin-link-armv7'; echo $?)" "check: the binary"
check "$(printf '%s\n' "$out" | grep -qx 'sum=https://github.com/o/r/releases/download/v0.2.0/sendspin-link-armv7.sha256'; echo $?)" "check: the checksum"
out=$(LINK_UPDATE_API="http://127.0.0.1:$PORT" LINK_UPDATE_REPO=o/none run check)
check "$(printf '%s\n' "$out" | grep -q '^error='; echo $?)" "check: no release"
kill "$SRV" 2> /dev/null
check "$(run fetch "http://example.com/x" "https://example.com/x.sha256" | grep -q 'error=not an https address'; echo $?)" "fetch: http refused"
# shellcheck disable=SC2016  # (the $(x) is the test: it must reach link-update as it is)
check "$(run fetch 'https://example.com/$(x)' "https://example.com/x.sha256" | grep -q 'error=an odd address'; echo $?)" "fetch: odd characters refused"

[ "$fails" = 0 ] && echo "link-update: all passed"
exit "$fails"
