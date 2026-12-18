#!/bin/sh
# link-update (linux/overlay/usr/local/bin/link-update) and link-slot on a PC: a folder stands for /, files stand for
# the misc, boot_a and boot_b partitions, small C programs for the player (one that prints its version, one that
# does not run).  A boot is played as the Link does it: lk picks the slot with the higher priority and, for one that
# has not proven itself, takes a try (none left: that slot marked not bootable, the other one booted), the command
# line names the slot, the initramfs runs link-slot boot, and that slot's root becomes / (its player runs).  Installs into the other slot (a
# player, a system bundle) and their refusals, the trial kept, the way back after three crashes, after `failed` and
# after the initramfs's tries, rollback, an install during a trial refused, status, check's parsing of a release (a
# local HTTP server for GitHub) and fetch (its sum checked).  Needs cc, wget, tar, gzip and python3.
#   tests/link-update/run.sh
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
LU=$HERE/../../linux/overlay/usr/local/bin/link-update
LS=$HERE/../../linux/overlay/usr/local/bin/link-slot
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
mk v3 v3.0
mk v9 'v9.0\nneeds-root=2'
printf '#include <stdlib.h>\nint main(void) { abort(); }\n' > "$W/bad.c" && "$CC" -o "$W/bad" "$W/bad.c"
MACHINE=$(od -An -tu2 -j18 -N2 "$W/v1" | tr -d ' \n')

# a boot image: ours (its own kernel arguments start the console on the USB gadget) or another (Fire OS's)
img() {
    { printf 'ANDROID!'; head -c 56 /dev/zero; printf '%s' "$2"; head -c $((65536 - 64 - ${#2})) /dev/zero; } > "$1"
}
img "$W/ours.img" "console=ttyGS0 console=ttyS0,921600 loglevel=7 marker=$((0))"
img "$W/fireos.img" "bootopt=64S3,32N2,64N2 buildvariant=user"

# the partitions; misc with the block an unlocked Link has (slot a good, slot b off)
P=$W/parts
mkdir -p "$P"
head -c 524288 /dev/zero > "$P/misc"
printf '\000ABB\001\217\000\000' | dd of="$P/misc" bs=1 seek=864 conv=notrunc 2> /dev/null
head -c 1048576 /dev/zero > "$P/boot_a"; dd if="$W/ours.img" of="$P/boot_a" conv=notrunc 2> /dev/null
head -c 1048576 /dev/zero > "$P/boot_b"; dd if="$W/fireos.img" of="$P/boot_b" conv=notrunc 2> /dev/null

# / and slot a's root (the unit's own SSH files in it)
R=$W/root
LX=$R/data/sendspin-linux
U=$LX/update
mkroot() {   # mkroot DIR PLAYER LEVEL
    mkdir -p "$1/usr/local/bin" "$1/etc/sendspin-link" "$1/etc/dropbear" "$1/root/.ssh" "$1/tmp"
    cp "$2" "$1/usr/local/bin/sendspin-link"
    cp "$LS" "$1/usr/local/bin/link-slot"
    echo "$3" > "$1/etc/sendspin-link/root"
}
mkroot "$LX/root-a" "$W/v1" 1
echo "the unit's host key" > "$LX/root-a/etc/dropbear/dropbear_ed25519_host_key"
echo "ssh-ed25519 AAAA the owner" > "$LX/root-a/root/.ssh/authorized_keys"
echo "a temporary file" > "$LX/root-a/tmp/junk"
mkdir -p "$R/usr/local/bin" "$R/etc/sendspin-link"
cp "$LS" "$R/usr/local/bin/link-slot"
printf '#!/bin/sh\necho reboot >> "%s"\n' "$W/reboots" > "$W/reboot" && chmod 755 "$W/reboot"
export LINK_UPDATE_ROOT="$R" LINK_UPDATE_MACHINE="$MACHINE" LINK_PARTS="$P" LINK_CMDLINE="$W/cmdline"
export LINK_UPDATE_REBOOT="$W/reboot"
run() { "$LU" "$@"; }
slot() { "$LS" "$@"; }
field() { slot show | tr ' ' '\n' | sed -n "s/^$1=//p"; }
ver() { "$R/usr/local/bin/sendspin-link" -V; }
reboots() { cat "$W/reboots" 2> /dev/null | wc -l | tr -d ' '; }
# lk at power-up, as seen on the Link: the higher priority; a slot not proven takes a try, and when that leaves it
# none, the other slot boots instead (the block still names the first, with no tries).  Prints the slot
lk() {
    python3 -I - "$P/misc" << 'PY'
import sys
f = open(sys.argv[1], "r+b"); f.seek(864); b = bytearray(f.read(8))
s = 0 if (b[5] & 15) >= (b[6] & 15) else 1
x = b[5 + s]
if not x >> 7:
    t = max(((x >> 4) & 7) - 1, 0)
    b[5 + s] = (x & 0x8f) | (t << 4)
    if t == 0:
        s ^= 1
f.seek(864); f.write(b); f.close()
print("ab"[s])
PY
}
# a boot: lk's pick and try, then the initramfs (link-slot boot) and that slot's root as /
boot() {
    s=$(lk)
    echo "androidboot.slot_suffix=_$s" > "$W/cmdline"
    slot boot > /dev/null
    cp "$LX/root-$s/usr/local/bin/sendspin-link" "$R/usr/local/bin/sendspin-link"
    cp "$LX/root-$s/etc/sendspin-link/root" "$R/etc/sendspin-link/root"
    BOOTED=$s
}
boot
check "$(is [ "$BOOTED" = a ] && [ "$(ver)" = v1.0 ])" "start: slot a, v1"
run boot
check "$(run status | grep -qx 'version=v1.0'; echo $?)" "status: the running slot's version, from its player"
check "$(run status | grep -qx 'prev=0'; echo $?)" "status: nothing in slot b to go back to (Fire OS's image)"
check "$(run rollback | grep -q '^error=slot b holds no version'; echo $?)" "rollback: refused with nothing in slot b"

# refusals: nothing is written into slot b
echo "not a program" > "$W/text"
check "$(run stage "$W/text" | grep -q '^error=neither a system bundle nor a player'; echo $?)" "stage: a text file refused"
cp "$W/bad" "$W/bad.up"
check "$(run stage "$W/bad.up" 2> /dev/null | grep -q 'error=does not run here'; echo $?)" "stage: a binary that does not run refused"
cp "$W/v2" "$W/other.up"
check "$(LINK_UPDATE_MACHINE=40 run stage "$W/other.up" | grep -q 'error=built for another processor'; echo $?)" \
    "stage: another processor's binary refused"
cp "$W/v9" "$W/v9.up"
check "$(run stage "$W/v9.up" | grep -q 'error=v9.0 needs a newer Linux root (level 2; this one is 1)'; echo $?)" \
    "stage: a player that needs a newer root refused"
check "$(is [ ! -e "$LX/root-b" ] && [ "$(field b_prio)" = 0 ])" "stage: slot b untouched after refusals"

# a player: slot b becomes a copy of slot a with it, the image copied too, and boots on trial
cp "$W/v2" "$W/v2.up"
out=$(run stage "$W/v2.up")
check "$(printf '%s\n' "$out" | grep -qx 'version=v2.0' && printf '%s\n' "$out" | grep -qx 'reboot=1'; echo $?)" \
    "player: installed, a reboot asked for"
check "$(is [ "$("$LX/root-b/usr/local/bin/sendspin-link" -V)" = v2.0 ])" "player: in slot b's root"
check "$(is [ "$(cat "$LX/ssh/dropbear_ed25519_host_key")" = "the unit's host key" ] &&
          [ "$(cat "$LX/ssh/authorized_keys")" = "ssh-ed25519 AAAA the owner" ])" \
    "player: the unit's SSH keys moved to userdata (a root from before)"
echo "ssh-ed25519 BBBB added on the page" >> "$LX/ssh/authorized_keys"
check "$(is [ ! -e "$LX/root-b/tmp/junk" ])" "player: slot a's temporary files left behind"
check "$(is cmp -s "$P/boot_a" "$P/boot_b")" "player: slot a's image copied to boot_b"
check "$(is [ "$(field b_prio)" = 15 ] && [ "$(field b_ok)" = 0 ] && [ "$(field a_prio)" = 14 ] && [ "$(field a_ok)" = 1 ])" \
    "player: b to boot on trial, a bootable behind it"
check "$(is [ ! -e "$W/v2.up" ])" "player: the upload used up"
# the old player restarts before the reboot (init's respawn): nothing to report, the install still pending
run boot
check "$(is [ -f "$U/pending" ] && [ "$(field b_prio)" = 15 ])" "respawn before the reboot: the install still pending"
boot
check "$(is [ "$BOOTED" = b ] && [ "$(ver)" = v2.0 ])" "reboot: slot b runs v2"
check "$(is [ "$(field b_tries)" = 3 ])" "reboot: lk took a try"
run boot
check "$(run status | grep -qx 'trial=1'; echo $?)" "status: on trial"
cp "$W/v3" "$W/v3.up"
check "$(run stage "$W/v3.up" | grep -q '^error=this version is still on trial'; echo $?)" "on trial: another install refused"
check "$(is [ "$("$LX/root-a/usr/local/bin/sendspin-link" -V)" = v1.0 ])" "on trial: slot a untouched"
run confirm v2.0
check "$(is [ "$(field b_ok)" = 1 ])" "confirm: slot b good"
check "$(grep -q 'updated to v2.0' "$U/last"; echo $?)" "confirm: noted"
check "$(run status | grep -qx 'trial='; echo $?)" "confirm: no longer on trial"
check "$(run status | grep -qx 'other_version=v1.0'; echo $?)" "status: v1 in the other slot"
check "$(run status | grep -qx 'prev=1'; echo $?)" "status: a version to go back to"
run boot; boot; run boot
check "$(is [ "$BOOTED" = b ] && [ "$(field b_tries)" = 0 ] && [ "$(field b_ok)" = 1 ])" "a later boot: slot b, no try taken"

# rollback: slot a booted again, as a good slot
out=$(run rollback)
check "$(printf '%s\n' "$out" | grep -qx 'version=v1.0' && printf '%s\n' "$out" | grep -qx 'reboot=1'; echo $?)" \
    "rollback: v1, a reboot asked for"
boot
check "$(is [ "$BOOTED" = a ] && [ "$(ver)" = v1.0 ] && [ "$(field a_ok)" = 1 ])" "rollback: slot a runs v1, good"
run boot
check "$(run status | grep -qx 'trial='; echo $?)" "rollback: not a trial"

# a system bundle: its image and root into slot b
mkbundle() {   # mkbundle OUT PLAYER VERSION [break]
    b=$W/bundle-src
    rm -rf "$b" && mkdir -p "$b/root"
    mkroot "$b/root" "$2" 1
    rm -f "$b/root/root/.ssh/authorized_keys"
    tar -czf "$b/rootfs.tar.gz" -C "$b/root" .
    img "$b/boot.img" "console=ttyGS0 console=ttyS0,921600 loglevel=7 marker=$3"
    echo "$3" > "$b/version"
    (cd "$b" && sha256sum version boot.img rootfs.tar.gz > SHA256SUMS)
    [ "${4:-}" = sum ] && echo "tampered" >> "$b/rootfs.tar.gz"
    [ "${4:-}" = image ] && { img "$b/boot.img" "bootopt=64S3"; (cd "$b" && sha256sum version boot.img rootfs.tar.gz > SHA256SUMS); }
    tar --format=ustar -cf "$1" -C "$b" version SHA256SUMS boot.img rootfs.tar.gz
}
mkbundle "$W/bad-sum.tar" "$W/v3" v3.0 sum
check "$(run stage "$W/bad-sum.tar" | grep -q '^error=the bundle does not match its checksums'; echo $?)" "bundle: a checksum mismatch refused"
mkbundle "$W/bad-img.tar" "$W/v3" v3.0 image
check "$(run stage "$W/bad-img.tar" | grep -q '^error=the bundle.s boot image is not one of ours'; echo $?)" "bundle: another image refused"
tar --format=ustar -cf "$W/half.tar" -C "$W" ours.img
check "$(run stage "$W/half.tar" | grep -q '^error=not a system bundle (version missing)'; echo $?)" "bundle: a tar without its files refused"
check "$(is [ "$(field b_prio)" = 14 ] && [ "$(field b_ok)" = 1 ])" "bundle: slot b untouched after refusals"
mkbundle "$W/v3.tar" "$W/v3" v3.0
check "$(run stage "$W/v3.tar" | grep -qx 'version=v3.0'; echo $?)" "bundle: installed"
check "$(is [ "$("$LX/root-b/usr/local/bin/sendspin-link" -V)" = v3.0 ])" "bundle: its root in slot b"
check "$(is [ ! -e "$LX/root-b/root/.ssh/authorized_keys" ] && [ ! -e "$LX/root-b/etc/dropbear/dropbear_ed25519_host_key" ])" \
    "bundle: no SSH keys put into the new root"
check "$(grep -q 'BBBB added on the page' "$LX/ssh/authorized_keys" && grep -q 'AAAA the owner' "$LX/ssh/authorized_keys"; echo $?)" \
    "bundle: the keys on userdata left as they were"
check "$(grep -q 'marker=v3.0' "$P/boot_b"; echo $?)" "bundle: its image in boot_b"
check "$(is [ ! -d "$U/bundle" ] && [ ! -e "$W/v3.tar" ])" "bundle: nothing left behind"

# the new version keeps crashing: three starts, then back to slot a at once
boot
check "$(is [ "$BOOTED" = b ] && [ "$(ver)" = v3.0 ])" "crashes: slot b runs v3"
r0=$(reboots)
run boot; run boot; run boot
check "$(is [ "$(reboots)" = "$r0" ])" "crashes: three starts allowed"
out=$(run boot)
check "$(printf '%s\n' "$out" | grep -qx 'fallback=1' && [ "$(reboots)" = $((r0 + 1)) ]; echo $?)" "crashes: the fourth goes back, rebooting"
check "$(is [ "$(field b_prio)" = 0 ] && [ "$(field a_prio)" = 15 ])" "crashes: slot b off, slot a to boot"
check "$(grep -q 'went back to v1.0' "$U/last"; echo $?)" "crashes: noted"
boot
check "$(is [ "$BOOTED" = a ] && [ "$(ver)" = v1.0 ])" "crashes: slot a runs v1 again"
check "$(run status | grep -qx 'prev=1'; echo $?)" "crashes: v3 still there to try again (rollback)"

# an orderly stop is not a failed start; a crash is
mkbundle "$W/v3b.tar" "$W/v3" v3.0
run stage "$W/v3b.tar" > /dev/null
boot
run boot
run stopped
run boot
check "$(is [ "$(cat "$U/starts")" = 1 ] && [ ! -e "$U/stopped" ])" "stopped: an orderly stop not counted"
run boot
check "$(is [ "$(cat "$U/starts")" = 2 ])" "stopped: a crash counted"
# never gets its parts up: failed goes back at once
r0=$(reboots)
check "$(run failed | grep -qx 'fallback=1' && [ "$(reboots)" = $((r0 + 1)) ]; echo $?)" "failed: back at once"
check "$(grep -q 'did not get its parts up' "$U/last"; echo $?)" "failed: noted"
boot
check "$(is [ "$BOOTED" = a ])" "failed: slot a again"
check "$(run failed | grep -q fallback && echo 1 || echo 0)" "failed off trial: nothing done"

# a version that never reaches the player: lk uses up its tries and boots slot a
mkbundle "$W/v3c.tar" "$W/v3" v3.0
run stage "$W/v3c.tar" > /dev/null
boot; boot; boot      # three starts of slot b, nothing confirmed, the player never ran
check "$(is [ "$BOOTED" = b ] && [ "$(field b_tries)" = 1 ])" "tries: slot b's three starts"
boot                  # the fourth: lk boots a instead; the initramfs marks b not bootable
check "$(is [ "$BOOTED" = a ] && [ "$(field b_prio)" = 0 ] && [ "$(field a_prio)" = 15 ])" "tries: back on slot a, slot b off"
run boot
check "$(grep -q 'the new version v3.0 did not start' "$U/last"; echo $?)" "tries: noted at the next start"
check "$(is [ ! -e "$U/pending" ])" "tries: no install pending any more"

# the same under an older initramfs that does not mark the slot lk gave up on: link-update does, at the next start
mkbundle "$W/v3e.tar" "$W/v3" v3.0
run stage "$W/v3e.tar" > /dev/null
lk > /dev/null; lk > /dev/null; lk > /dev/null; s=$(lk)      # four power-ups, no initramfs (b never got far)
echo "androidboot.slot_suffix=_$s" > "$W/cmdline"
check "$(is [ "$s" = a ] && [ "$(field b_prio)" = 15 ] && [ "$(field b_tries)" = 0 ])" "older initramfs: lk boots a, b still first"
run boot
check "$(is [ "$(field b_prio)" = 0 ] && [ "$(field a_prio)" = 15 ])" "older initramfs: link-update marks b not bootable"
check "$(grep -q 'the new version v3.0 did not start' "$U/last"; echo $?)" "older initramfs: noted"

# an install from before the slots (one root, /data/sendspin-linux/root): the running slot's
mv "$LX/root-a" "$LX/root"
rm -rf "$LX/root-b"
cp "$W/v2" "$W/v2b.up"
check "$(run stage "$W/v2b.up" | grep -qx 'version=v2.0'; echo $?)" "one root: installed into slot b"
check "$(is [ -f "$LX/root-b/root/.ssh/authorized_keys" ] && [ -d "$LX/root" ])" "one root: copied from it, left in place"
mv "$LX/root" "$LX/root-a"
boot; run boot; run confirm v2.0
# the next install, from slot b (its own root): the one root from before, slot a's, goes with slot a's new version
cp -a "$LX/root-a" "$LX/root"
cp "$W/v3" "$W/v3d.up"
run stage "$W/v3d.up" > /dev/null
check "$(is [ ! -e "$LX/root" ] && [ -d "$LX/root-a" ] && [ -d "$LX/root-b" ])" "one root: removed once both slots have their own"
boot; run boot; run confirm v3.0

# stage with a bare file name (in the current folder)
cp "$W/v3" "$W/bare.up"
check "$(cd "$W" && run stage bare.up | grep -qx 'version=v3.0'; echo $?)" "stage: a bare file name"
boot; run boot; run confirm v3.0

# check: a release's tag and assets out of GitHub's JSON (a local HTTP server stands in for the API)
mkdir -p "$W/api/repos/o/r/releases"
cat > "$W/api/repos/o/r/releases/latest" << 'JSON'
{
  "tag_name": "v0.2.0",
  "name": "v0.2.0",
  "assets": [
    { "name": "sendspin-link-system.tar", "browser_download_url": "https://github.com/o/r/releases/download/v0.2.0/sendspin-link-system.tar" },
    { "name": "sendspin-link-system.tar.sha256", "browser_download_url": "https://github.com/o/r/releases/download/v0.2.0/sendspin-link-system.tar.sha256" }
  ]
}
JSON
PORT=$((20000 + $$ % 20000))
python3 -m http.server "$PORT" --bind 127.0.0.1 --directory "$W/api" > /dev/null 2>&1 &
SRV=$!
i=0; while [ $i -lt 50 ] && ! wget -q -O /dev/null "http://127.0.0.1:$PORT/repos/o/r/releases/latest" 2> /dev/null; do sleep 0.1; i=$((i + 1)); done
out=$(LINK_UPDATE_API="http://127.0.0.1:$PORT" LINK_UPDATE_REPO=o/r run check)
check "$(printf '%s\n' "$out" | grep -qx 'tag=v0.2.0'; echo $?)" "check: the tag"
check "$(printf '%s\n' "$out" | grep -qx 'url=https://github.com/o/r/releases/download/v0.2.0/sendspin-link-system.tar'; echo $?)" "check: the bundle"
check "$(printf '%s\n' "$out" | grep -qx 'sum=https://github.com/o/r/releases/download/v0.2.0/sendspin-link-system.tar.sha256'; echo $?)" "check: its checksum"
out=$(LINK_UPDATE_API="http://127.0.0.1:$PORT" LINK_UPDATE_REPO=o/none run check)
check "$(printf '%s\n' "$out" | grep -q '^error='; echo $?)" "check: no release"
# a clock not set yet (earlier than the root's build: here, a copy of the script dated tomorrow)
cp "$LU" "$W/link-update-new" && touch -d tomorrow "$W/link-update-new"
out=$(LINK_UPDATE_API="http://127.0.0.1:$PORT" LINK_UPDATE_REPO=o/r sh "$W/link-update-new" check)
check "$(printf '%s\n' "$out" | grep -q "^error=the Link's clock is not set yet"; echo $?)" "check: a clock not set is said so"
# fetch: the download checked against its sum (http allowed for the test only)
mkbundle "$W/api/sys.tar" "$W/v2" v2.1
(cd "$W/api" && sha256sum sys.tar > sys.tar.sha256)
echo "0000000000000000000000000000000000000000000000000000000000000000  sys.tar" > "$W/api/wrong.sha256"
echo "not a sum" > "$W/api/junk.sha256"
B=http://127.0.0.1:$PORT
check "$(run fetch "$B/sys.tar" "$B/sys.tar.sha256" | grep -q 'error=not an https address'; echo $?)" "fetch: http refused outside the tests"
check "$(LINK_UPDATE_HTTP=1 run fetch "$B/sys.tar" "$B/wrong.sha256" | grep -q 'error=the download does not match'; echo $?)" "fetch: a wrong sum refused"
check "$(LINK_UPDATE_HTTP=1 run fetch "$B/sys.tar" "$B/junk.sha256" | grep -q 'error=no checksum'; echo $?)" "fetch: no sum in the file refused"
check "$(LINK_UPDATE_HTTP=1 run fetch "$B/sys.tar" "$B/none.sha256" | grep -q 'error=the checksum could not be downloaded'; echo $?)" "fetch: a missing sum refused"
check "$(LINK_UPDATE_HTTP=1 run fetch "$B/sys.tar" "$B/sys.tar.sha256" | grep -qx 'version=v2.0'; echo $?)" \
    "fetch: a matching bundle installed (its player's version)"
boot
check "$(is [ "$(ver)" = v2.0 ] && grep -q 'marker=v2.1' "$P/boot_$BOOTED")" "fetch: its slot boots"
kill "$SRV" 2> /dev/null
check "$(run fetch "http://example.com/x" "https://example.com/x.sha256" | grep -q 'error=not an https address'; echo $?)" "fetch: http refused"
# shellcheck disable=SC2016  # (the $(x) is the test: it must reach link-update as it is)
check "$(run fetch 'https://example.com/$(x)' "https://example.com/x.sha256" | grep -q 'error=an odd address'; echo $?)" "fetch: odd characters refused"

echo
[ $fails = 0 ] && echo "all passed" || echo "$fails failed"
[ $fails = 0 ]
