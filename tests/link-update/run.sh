#!/bin/sh
# link-update (linux/overlay/usr/local/bin/link-update) on a PC: a folder stands for /, small C programs stand for
# the player (one that prints its version, one that does not run).  Staging and its checks, boot's install, the
# trial confirmed, the trial rolled back after three starts, rollback, status, check's parsing of a release (a
# local HTTP server for GitHub), fetch (its sum checked), and the states a power cut or a second update can leave.  Needs cc, wget and python3.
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
# a player that needs a newer Linux root than this one is refused; with the root at that level it is staged
mk v9 'v9.0\nneeds-root=2'
cp "$W/v9" "$W/v9.up"
check "$(run stage "$W/v9.up" | grep -q 'error=v9.0 needs a newer Linux root (level 2; this Link.s is 0)'; echo $?)" \
    "stage: a player that needs a newer root refused"
check "$(is [ ! -e "$U/sendspin-link.new" ])" "stage: nothing staged for it"
mkdir -p "$R/etc/sendspin-link" && echo 2 > "$R/etc/sendspin-link/root"
check "$(run status | grep -qx 'root=2'; echo $?)" "status: the root's level"
check "$(run stage "$W/v9.up" | grep -qx 'version=v9.0'; echo $?)" "stage: staged on a root at its level"
rm -f "$U"/sendspin-link.new*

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

# a new version that runs but never gets its parts up: it reports itself failed, the next start rolls back
cp "$W/v2" "$W/v2c.up"
run stage "$W/v2c.up" > /dev/null
run boot            # installs v2
check "$(is [ "$(ver)" = v2.0 ])" "failed: v2 on trial"
run failed
run boot            # the next start: rolled back at once
check "$(is [ "$(ver)" = v1.0 ])" "failed: v1 back at the next start"
check "$(is [ ! -e "$U/trial" ])" "failed: the trial over"
run failed          # (no trial: nothing to do)
check "$(is [ ! -e "$U/trial" ])" "failed without a trial: none started"

# an orderly stop (a restart for settings) is not a failed start; a crash is
cp "$W/v2" "$W/v2c.up"
run stage "$W/v2c.up" > /dev/null
run boot            # v2 installed, on trial (prev = v1)
run stopped
run boot
check "$(is [ "$(cat "$U/trial")" = 0 ])" "stopped: an orderly stop not counted"
check "$(is [ ! -e "$U/stopped" ])" "stopped: the mark used up"
run boot
check "$(is [ "$(cat "$U/trial")" = 1 ])" "stopped: a crash counted"
echo "x y" > "$U/trial"
run boot
check "$(is [ "$(cat "$U/trial")" = 1 ])" "trial: a garbage counter starts again from 0"

# a second update during a trial: the kept copy stays the last kept version (v1), not the one on trial
mk v3 v3.0
cp "$W/v3" "$W/v3.up"
run stage "$W/v3.up" > /dev/null
run boot
check "$(is [ "$(ver)" = v3.0 ])" "update during a trial: v3 in place"
check "$(is [ "$(cat "$U/sendspin-link.prev.version")" = v1.0 ])" "update during a trial: v1 still kept"
run boot; run boot; run boot
check "$(is [ "$(ver)" = v1.0 ])" "update during a trial: back to v1, not to the untried v2"
run confirm v1.0

# a power cut: a kept copy cut short is never put back, and the player stays
cp "$W/v2" "$W/v2d.up"
run stage "$W/v2d.up" > /dev/null
run boot
: > "$U/sendspin-link.prev"
check "$(run status | grep -qx 'prev=0'; echo $?)" "damaged copy: status says none kept"
check "$(run rollback | grep -q 'error=the previous version.s copy is damaged'; echo $?)" "damaged copy: rollback refused"
run boot; run boot; run boot
check "$(is [ "$(ver)" = v2.0 ])" "damaged copy: not rolled back to an empty file"
check "$(is [ ! -e "$U/trial" ])" "damaged copy: the trial ended"
check "$(grep -q 'could not be put back' "$U/last"; echo $?)" "damaged copy: noted"

# a staged file cut short is not installed
cp "$W/v3" "$W/v3b.up"
run stage "$W/v3b.up" > /dev/null
head -c 100 "$W/v3" > "$U/sendspin-link.new"
run boot
check "$(is [ "$(ver)" = v2.0 ])" "damaged staged file: not installed"
check "$(is [ ! -e "$U/sendspin-link.new" ])" "damaged staged file: removed"
check "$(is [ ! -e "$U/trial" ])" "damaged staged file: no trial"

# an install cut short after the rename and run again: the kept copy is not overwritten with the new binary
cp "$W/v3" "$W/v3c.up"
run stage "$W/v3c.up" > /dev/null
run boot            # v3 in, prev = v2
run confirm v3.0
# (the cut-short boot would have kept v3 first; here the copy is left as it was, v2, which must stay)
cp "$W/v1" "$W/v1.up"
run stage "$W/v1.up" > /dev/null
cp "$U/sendspin-link.new" "$R/usr/local/bin/sendspin-link"    # renamed into place, then the power went
run boot
check "$(is [ "$(cat "$U/sendspin-link.prev.version")" = v2.0 ])" "install run again: the kept copy not replaced by the new binary"
run confirm v1.0

# a missing player: the kept copy put back
rm "$R/usr/local/bin/sendspin-link"
run boot
check "$(is [ "$(ver)" = v2.0 ])" "missing player: the kept copy put back"

# a copy kept by the older link-update (no sum): given one
rm "$U/sendspin-link.prev.sha256"
run boot
check "$(run status | grep -qx 'prev=1'; echo $?)" "older kept copy: a sum made"

# stage with a bare file name (in the current folder)
cp "$W/v2" "$W/bare.up"
check "$(cd "$W" && run stage bare.up | grep -qx 'version=v2.0'; echo $?)" "stage: a bare file name"
run boot
run confirm v2.0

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
# a clock not set yet (earlier than the root's build: here, a copy of the script dated tomorrow)
cp "$LU" "$W/link-update-new" && touch -d '+1 day' "$W/link-update-new"
out=$(LINK_UPDATE_API="http://127.0.0.1:$PORT" LINK_UPDATE_REPO=o/r sh "$W/link-update-new" check)
check "$(printf '%s\n' "$out" | grep -q "^error=the Link's clock is not set yet"; echo $?)" "check: a clock not set is said so"
# fetch: the download checked against its sum (http allowed for the test only)
cp "$W/v3" "$W/api/bin"
sha256sum "$W/api/bin" | sed 's|  .*|  sendspin-link-armv7|' > "$W/api/bin.sha256"
echo 0000000000000000000000000000000000000000000000000000000000000000 > "$W/api/wrong.sha256"
echo "<html>not found</html>" > "$W/api/junk.sha256"
B=http://127.0.0.1:$PORT
check "$(run fetch "$B/bin" "$B/bin.sha256" | grep -q 'error=not an https address'; echo $?)" "fetch: http refused outside the tests"
check "$(LINK_UPDATE_HTTP=1 run fetch "$B/bin" "$B/wrong.sha256" | grep -q 'error=the download does not match'; echo $?)" "fetch: a wrong sum refused"
check "$(LINK_UPDATE_HTTP=1 run fetch "$B/bin" "$B/junk.sha256" | grep -q 'error=no checksum'; echo $?)" "fetch: no sum in the file refused"
check "$(LINK_UPDATE_HTTP=1 run fetch "$B/bin" "$B/none.sha256" | grep -q 'error=the checksum could not be downloaded'; echo $?)" "fetch: a missing sum refused"
check "$(is [ ! -e "$U/sendspin-link.new" ])" "fetch: nothing staged after refusals"
check "$(LINK_UPDATE_HTTP=1 run fetch "$B/bin" "$B/bin.sha256" | grep -qx 'version=v3.0'; echo $?)" "fetch: a matching download staged"
run boot
check "$(is [ "$(ver)" = v3.0 ])" "fetch: installed"
kill "$SRV" 2> /dev/null
check "$(run fetch "http://example.com/x" "https://example.com/x.sha256" | grep -q 'error=not an https address'; echo $?)" "fetch: http refused"
# shellcheck disable=SC2016  # (the $(x) is the test: it must reach link-update as it is)
check "$(run fetch 'https://example.com/$(x)' "https://example.com/x.sha256" | grep -q 'error=an odd address'; echo $?)" "fetch: odd characters refused"

[ "$fails" = 0 ] && echo "link-update: all passed"
exit "$fails"
