#!/bin/sh
# link-update (linux/overlay/usr/local/bin/link-update) and link-slot on a PC: a folder stands for /, files stand for
# the misc, boot_a and boot_b partitions, small C programs for the player (one that prints its version, one that
# does not run).  A boot is played as the Link does it: lk picks the slot with the higher priority and, for one that
# has not proven itself, takes a try (when that leaves none, it boots the other slot and leaves the first named, with
# no tries: the initramfs's link-slot boot marks it not bootable), the command line names the slot, and that slot's
# root becomes / (its player runs).  Installs into the other slot (a player, a system bundle) and their refusals, the
# trial kept, the way back after three crashes, after `failed` and after lk's tries, rollback, an install during a
# trial refused, an install cut short and one done twice, the network a trial needs, a late confirm, status, check's
# parsing of a release (a local HTTP server for GitHub), fetch (signed releases with test keys: another key, another
# tag, a legacy signature, changed sums, size caps, older releases, --key, --no-verify), and link-slot's edges.
# Needs cc, wget, tar, gzip, python3 and minisign (without it the signed cases are skipped).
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
LX=$R/data/sendspin-link/system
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
CFG=$R/data/sendspin-link/config
mkdir -p "$CFG/ssh" && echo "ssh-ed25519 BBBB added on the page" > "$CFG/ssh/authorized_keys"   # (the unit's own)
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
reboots() { if [ -f "$W/reboots" ]; then wc -l < "$W/reboots" | tr -d ' '; else echo 0; fi; }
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
check "$(is [ "$(cat "$CFG/ssh/authorized_keys")" = "ssh-ed25519 BBBB added on the page" ])" \
    "player: the unit's SSH keys on userdata left as they were"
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
check "$(is [ "$(cat "$CFG/ssh/authorized_keys")" = "ssh-ed25519 BBBB added on the page" ])" \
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
check "$(run status | grep -qx 'prev=0' && run status | grep -qx 'other_state=off'; echo $?)" \
    "crashes: the version that failed is not offered to go back to"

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

# stage with a bare file name (in the current folder)
cp "$W/v3" "$W/bare.up"
check "$(cd "$W" && run stage bare.up | grep -qx 'version=v3.0'; echo $?)" "stage: a bare file name"
boot; run boot; run confirm v3.0

# An install cut short after the other slot was taken out (here: an image too large, found only when it is written):
# that slot is off, its version forgotten, nothing offers it, and nothing of the install is left
cur=$BOOTED; oth=$( [ "$cur" = a ] && echo b || echo a )
mkbundle "$W/big.tar" "$W/v2" v2.0
mkdir -p "$W/bigx" && tar -xf "$W/big.tar" -C "$W/bigx"
head -c 17000000 /dev/zero >> "$W/bigx/boot.img"
(cd "$W/bigx" && sha256sum version boot.img rootfs.tar.gz > SHA256SUMS && tar --format=ustar -cf "$W/big.tar" version SHA256SUMS boot.img rootfs.tar.gz)
check "$(run stage "$W/big.tar" | grep -q '^error=the boot image is too large'; echo $?)" "cut short: the install fails part way"
check "$(is [ "$(field "${oth}_prio")" = 0 ] && [ "$(field "${cur}_prio")" = 15 ] && [ ! -e "$U/slot-$oth.version" ])" \
    "cut short: the other slot off and its version forgotten, the running slot to boot"
check "$(run status | grep -qx 'prev=0' && run rollback | grep -q '^error=slot'; echo $?)" "cut short: not offered, rollback refused"
check "$(is [ ! -d "$U/bundle" ] && [ ! -e "$LX/root-$oth.new" ] && [ ! -e "$W/big.tar" ])" "cut short: nothing left behind"
boot
check "$(is [ "$BOOTED" = "$cur" ])" "cut short: the next boot is the running slot's"

# a bundle whose checksums leave a file out is refused
mkbundle "$W/part.tar" "$W/v2" v2.0
mkdir -p "$W/partx" && tar -xf "$W/part.tar" -C "$W/partx"
(cd "$W/partx" && sha256sum version boot.img > SHA256SUMS && tar --format=ustar -cf "$W/part.tar" version SHA256SUMS boot.img rootfs.tar.gz)
check "$(run stage "$W/part.tar" | grep -q '^error=the bundle.s checksums leave out rootfs.tar.gz'; echo $?)" \
    "bundle: checksums that leave a file out refused"

# a second install before the reboot: the slot taken out again and rewritten, then the one to boot on trial
cp "$W/v2" "$W/v2c.up"; cp "$W/v3" "$W/v3c.up"
run stage "$W/v2c.up" > /dev/null
check "$(LINK_UPDATE_ONLINE=1 run stage "$W/v3c.up" | grep -qx 'version=v3.0'; echo $?)" "again: a second install before the reboot"
check "$(is [ "$(field "${oth}_prio")" = 15 ] && [ "$(field "${oth}_tries")" = 4 ] && [ "$(field "${oth}_ok")" = 0 ] &&
          [ "$(cat "$U/pending")" = "$oth v3.0 net" ])" "again: the second one pending, on trial, the network noted"
boot
check "$(is [ "$BOOTED" = "$oth" ] && [ "$(ver)" = v3.0 ])" "again: it boots"
run boot
check "$(run status | grep -qx 'need_network=1' && run status | grep -qx 'trial=1'; echo $?)" \
    "trial: the network needed, as the install had it"
check "$(is [ -f "$U/pending" ])" "trial: still pending after its first start"
# "Go back" during the trial, then a late confirm: not kept, and the way back stands
run rollback > /dev/null
run confirm v3.0
check "$(is [ "$(field "${oth}_ok")" = 0 ] && [ "$(field "${cur}_prio")" = 15 ])" "trial: a confirm after a Go back does not keep it"
check "$(grep -q 'went back to' "$U/last"; echo $?)" "trial: the Go back is what is noted"
boot
check "$(is [ "$BOOTED" = "$cur" ])" "trial: back on the old slot"
run boot

# check: a release's tag and assets out of GitHub's JSON (a local HTTP server stands in for the API)
mkdir -p "$W/api/repos/o/r/releases" "$W/api/repos/o/unsigned/releases" "$W/api/repos/o/rc/releases"
rel() {   # rel TAG [unsigned]: a release's JSON
    printf '{\n  "tag_name": "%s",\n  "assets": [\n' "$1"
    for a in sendspin-link-system.tar SHA256SUMS; do
        printf '    { "name": "%s", "browser_download_url": "https://github.com/o/r/releases/download/%s/%s" },\n' "$a" "$1" "$a"
    done
    [ "${2:-}" = unsigned ] ||
        printf '    { "name": "SHA256SUMS.minisig", "browser_download_url": "https://github.com/o/r/releases/download/%s/SHA256SUMS.minisig" },\n' "$1"
    printf '    { "name": "sendspin-link-armv7", "browser_download_url": "https://github.com/o/r/releases/download/%s/sendspin-link-armv7" }\n  ]\n}\n' "$1"
}
rel v0.2.0 > "$W/api/repos/o/r/releases/latest"
rel v0.2.0 unsigned > "$W/api/repos/o/unsigned/releases/latest"
rel v0.3.0-rc1 > "$W/api/repos/o/rc/releases/latest"
PORT=$((20000 + $$ % 20000))
python3 -m http.server "$PORT" --bind 127.0.0.1 --directory "$W/api" > /dev/null 2>&1 &
SRV=$!
i=0; while [ $i -lt 50 ] && ! wget -q -O /dev/null "http://127.0.0.1:$PORT/repos/o/r/releases/latest" 2> /dev/null; do sleep 0.1; i=$((i + 1)); done
chk() { LINK_UPDATE_API="http://127.0.0.1:$PORT" run --repo "$1" check; }
out=$(chk o/r)
G=https://github.com/o/r/releases/download/v0.2.0
check "$(printf '%s\n' "$out" | grep -qx 'tag=v0.2.0'; echo $?)" "check: the tag (the repository given with --repo)"
check "$(printf '%s\n' "$out" | grep -qx "url=$G/sendspin-link-system.tar"; echo $?)" "check: the bundle"
check "$(printf '%s\n' "$out" | grep -qx "sums=$G/SHA256SUMS" && printf '%s\n' "$out" | grep -qx "sig=$G/SHA256SUMS.minisig" &&
         printf '%s\n' "$out" | grep -qx "signed=1"; echo $?)" "check: its checksums and their signature"
out=$(chk o/unsigned)
check "$(printf '%s\n' "$out" | grep -qx 'tag=v0.2.0' && printf '%s\n' "$out" | grep -qx 'signed=0'; echo $?)" \
    "check: an unsigned release said so (signed=0), the player decides"
check "$(chk o/rc | grep -q '^error=the latest release (v0.3.0-rc1) is a pre-release'; echo $?)" "check: a pre-release refused"
check "$(chk o/none | grep -q '^error='; echo $?)" "check: no release"
check "$(LINK_UPDATE_API="http://127.0.0.1:$PORT" run --repo 'o/r/../x' check | grep -q '^error=an odd repository'; echo $?)" \
    "check: an odd repository refused"
# a clock not set yet (earlier than the root's build: here, a copy of the script dated tomorrow)
cp "$LU" "$W/link-update-new" && touch -d tomorrow "$W/link-update-new"
out=$(LINK_UPDATE_API="http://127.0.0.1:$PORT" sh "$W/link-update-new" --repo o/r check)
check "$(printf '%s\n' "$out" | grep -q "^error=the Link's clock is not set yet"; echo $?)" "check: a clock not set is said so"

# fetch: the release's SHA256SUMS signed with a release key (here test keys; minisign), its trusted comment naming the
# tag; then the bundle checked against its line (http allowed for the test only)
if command -v minisign > /dev/null; then
    K=$W/keys; mkdir -p "$K/root" "$K/mine"
    minisign -G -W -s "$K/one.key" -p "$K/root/release-1.pub" > /dev/null
    minisign -G -W -s "$K/two.key" -p "$K/root/release-2.pub" > /dev/null
    minisign -G -W -s "$K/other.key" -p "$K/other.pub" > /dev/null
    minisign -G -W -s "$K/mine.key" -p "$K/mine/mine.pub" > /dev/null
    export LINK_UPDATE_KEYS="$K/root"
    A=$W/api
    mkbundle "$A/sendspin-link-system.tar" "$W/v2" v2.1                 # its player says v2.0
    mkbundle "$A/v9tag.tar" "$W/v2" v2.9                               # its player says v2.0, not v2.9
    sum1() { (cd "$A" && sha256sum "$1" | sed "s|$1|sendspin-link-system.tar|"); }
    sign() { minisign -S -s "$2" -m "$A/$1/SHA256SUMS" -x "$A/$1/SHA256SUMS.minisig" -t "$3" > /dev/null; }
    rel_dir() {   # rel_dir NAME SUMS_LINES...: a release's folder with these SHA256SUMS lines
        d=$1; shift; mkdir -p "$A/$d"; printf '%s\n' "$@" > "$A/$d/SHA256SUMS"
    }
    S1=$(sum1 sendspin-link-system.tar)
    rel_dir good "$S1"; sign good "$K/one.key" "sendspin-link v2.0"
    rel_dir cold "$S1"; sign cold "$K/two.key" "sendspin-link v2.0"
    rel_dir oldtag "$S1"; sign oldtag "$K/one.key" "sendspin-link v0.1.0"
    rel_dir otherkey "$S1"; sign otherkey "$K/other.key" "sendspin-link v2.0"
    rel_dir mine "$S1"; sign mine "$K/mine.key" "sendspin-link v2.0"
    rel_dir nosig "$S1"
    rel_dir wrongsum "0000000000000000000000000000000000000000000000000000000000000000  sendspin-link-system.tar"
    sign wrongsum "$K/one.key" "sendspin-link v2.0"
    rel_dir decoy "1111111111111111111111111111111111111111111111111111111111111111  sendspin-link-system.tar.sha256" \
        "$(printf '%s' "$S1" | sed 's|  |  *|')"
    sign decoy "$K/one.key" "sendspin-link v2.0"
    rel_dir changed "$S1"; sign changed "$K/one.key" "sendspin-link v2.0"
    echo "2222222222222222222222222222222222222222222222222222222222222222  extra" >> "$A/changed/SHA256SUMS"
    rel_dir legacy "$S1"; minisign -S -l -s "$K/one.key" -m "$A/legacy/SHA256SUMS" -x "$A/legacy/SHA256SUMS.minisig" -t "sendspin-link v2.0" > /dev/null 2>&1
    rel_dir v9 "$(sum1 v9tag.tar)"; sign v9 "$K/one.key" "sendspin-link v2.9"
    mkdir -p "$A/huge"; head -c 70000 /dev/zero | tr "\\0" a > "$A/huge/SHA256SUMS"
    B=http://127.0.0.1:$PORT
    f() {   # f TAG DIR [options]: fetch of that release folder
        t=$1 d=$2; shift 2
        LINK_UPDATE_HTTP=1 run "$@" fetch "$t" "$B/sendspin-link-system.tar" "$B/$d/SHA256SUMS" "$B/$d/SHA256SUMS.minisig"
    }
    check "$(run fetch v2.0 "$B/sendspin-link-system.tar" "$B/good/SHA256SUMS" "$B/good/SHA256SUMS.minisig" |
             grep -q 'error=not an https address'; echo $?)" "fetch: http refused outside the tests"
    check "$(f v2.0 nosig | grep -q 'error=the release.s signature could not be downloaded'; echo $?)" "fetch: no signature refused"
    check "$(f v2.0 otherkey | grep -q 'error=the release.s signature does not check out'; echo $?)" "fetch: a signature by another key refused"
    check "$(f v2.0 oldtag | grep -q 'error=the release.s signature is for another release (sendspin-link v0.1.0)'; echo $?)" \
        "fetch: a signature for another tag refused"
    check "$(f v2.0 legacy | grep -q 'error=the release.s signature does not check out'; echo $?)" "fetch: a legacy signature refused (-H)"
    check "$(f v2.0 changed | grep -q 'error=the release.s signature does not check out'; echo $?)" "fetch: sums changed after signing refused"
    check "$(f v2.0 wrongsum | grep -q 'error=the download does not match'; echo $?)" "fetch: signed sums the bundle does not match refused"
    check "$(f v2.0 huge | grep -q 'error=the release.s checksums could not be downloaded'; echo $?)" "fetch: checksums over the size cap refused"
    check "$(LINK_UPDATE_KEYS=$W/nokeys f v2.0 good | grep -q 'error=this root has no release key'; echo $?)" "fetch: no release key, refused"
    check "$(f v2.0 mine | grep -q 'error=the release.s signature does not check out'; echo $?)" "fetch: one's own key not taken without --key"
    check "$(f v2.0 good --key "$K/mine/mine.pub" | grep -q 'error=the release.s signature does not check out'; echo $?)" \
        "fetch: --key alone: the project's keys not taken"
    check "$(LINK_UPDATE_HTTP=1 run --no-verify fetch v2.0 "$B/sendspin-link-system.tar" "$B/wrongsum/SHA256SUMS" | grep -q 'error=the download does not match'; echo $?)" \
        "fetch --no-verify: the checksums still checked"
    check "$(LINK_UPDATE_HTTP=1 run fetch v2.0 "$B/sendspin-link-system.tar" "$B/good/SHA256SUMS" | grep -q 'error=v2.0 is not signed'; echo $?)" \
        "fetch: no signature address while checking: refused"
    check "$(LINK_UPDATE_HTTP=1 run fetch v2.9 "$B/v9tag.tar" "$B/v9/SHA256SUMS" "$B/v9/SHA256SUMS.minisig" | grep -q 'error=the bundle holds v2.0, not v2.9'; echo $?)" \
        "fetch: a bundle whose version is not its tag refused"
    left=0; for x in "$U"/download*; do [ -e "$x" ] && left=1; done
    check "$left" "fetch: nothing left after refusals"
    check "$(f v2.0 decoy | grep -qx 'version=v2.0'; echo $?)" "fetch: the bundle's own line found among decoys, a * name"
    boot; run boot; run confirm v2.0
    check "$(f v2.0 cold | grep -qx 'version=v2.0'; echo $?)" "fetch: the cold key's signature taken"
    boot; run boot; run confirm v2.0
    check "$(f v2.0 mine --key "$K/mine/mine.pub" | grep -qx 'version=v2.0'; echo $?)" "fetch --key: one's own signed release installed"
    check "$(grep -q 'v2.0 from apnar/sendspin-link: its signed checksums check out (.*mine.pub)' "$U/log"; echo $?)" "fetch: the signature noted in the log"
    boot
    check "$(is [ "$(ver)" = v2.0 ] && grep -q 'marker=v2.1' "$P/boot_$BOOTED")" "fetch: its slot boots"
    run boot; run confirm v2.0
    # older than the running version: refused from GitHub, unless asked for by hand
    echo "v2.5.0" > "$U/slot-$(slot current).version"
    check "$(f v1.0.0 good | grep -q 'error=v1.0.0 is older than the running v2.5.0'; echo $?)" "fetch: an older release refused"
    check "$(is [ "$(f v1.0.0 good --allow-older | grep -c 'older than')" = 0 ])" "fetch --allow-older: the age not held against it"
    echo v2.0 > "$U/slot-$(slot current).version"
    check "$(f v2.0 good --no-verify | grep -qx 'version=v2.0' && grep -q 'not signed, checked by its checksums alone' "$U/log"; echo $?)" \
        "fetch --no-verify: installed on its checksums, said in the log"
    boot; run boot; run confirm v2.0
    unset LINK_UPDATE_KEYS
else
    echo "skip fetch: no minisign here"
fi
kill "$SRV" 2> /dev/null
check "$(run fetch v1 "http://example.com/x" "https://example.com/S" "https://example.com/S.minisig" | grep -q 'error=not an https address'; echo $?)" "fetch: http refused"
# shellcheck disable=SC2016  # (the $(x) is the test: it must reach link-update as it is)
check "$(run fetch v1 'https://example.com/$(x)' "https://example.com/S" "https://example.com/S.minisig" | grep -q 'error=an odd address'; echo $?)" "fetch: odd characters refused"
check "$(run fetch 'v1;x' "https://example.com/x" "https://example.com/S" "https://example.com/S.minisig" | grep -q 'error=an odd tag'; echo $?)" "fetch: an odd tag refused"
check "$(run fetch v1 x | grep -q "error=fetch TAG URL SUMS_URL .*this player and this root do not match"; echo $?)" "fetch: wrong arguments said as a mismatch"

# A bundle staged from a folder that holds files named like its members: none of them is removed
cur=$(slot current); oth=$(slot other)
mkbundle "$W/cwd.tar" "$W/v2" v2.0
mkdir -p "$W/cwd" && for m in version SHA256SUMS boot.img rootfs.tar.gz; do echo mine > "$W/cwd/$m"; done
cp "$W/cwd.tar" "$W/cwd/cwd.tar"
(cd "$W/cwd" && run stage cwd.tar > /dev/null)
check "$(is [ "$(cat "$W/cwd/rootfs.tar.gz" "$W/cwd/boot.img" "$W/cwd/version" "$W/cwd/SHA256SUMS" | grep -c mine)" = 4 ])" \
    "stage: the files beside the bundle are left alone"
# a lock: a second change while one runs is refused; one left by a process that is gone is taken over
mkdir -p "$U/lock" && echo $$ > "$U/lock/pid"
check "$(run rollback | grep -q '^error=another install or rollback is running'; echo $?)" "lock: a second change refused"
echo 999999 > "$U/lock/pid"
out=$(run rollback)
check "$(printf '%s\n' "$out" | grep -q '^version=' && [ ! -e "$U/lock" ]; echo $?)" "lock: a dead one taken over, and let go"
boot; run boot; run confirm "$(ver)"     # (the version gone back to, kept as the player would)
# the way back does not need the other slot's version file
cur=$(slot current); oth=$(slot other)
cp "$W/v3" "$W/v3w.up"; run stage "$W/v3w.up" > /dev/null; boot; run boot
check "$(is [ "$BOOTED" = "$oth" ])" "no version file: the new version on trial"
rm -f "$U/slot-$cur.version"
out=$(run failed)
check "$(printf '%s\n' "$out" | grep -qx 'fallback=1'; echo $?)" "no version file: the way back still taken"
boot; run boot

# link-slot current answers from the command line even when misc cannot be read
M2=$W/badmisc; mkdir -p "$M2"; head -c 100 /dev/zero > "$M2/misc"
echo "androidboot.slot_suffix=_b" > "$W/cmdline"
check "$(is [ "$(LINK_PARTS=$M2 "$LS" current)" = b ] && [ "$(LINK_PARTS=$M2 "$LS" other)" = a ])" \
    "link-slot current/other: from the command line, misc unreadable"
echo "androidboot.slot_suffix=_$BOOTED" > "$W/cmdline"

# link-slot on its own, on a copy of misc: its edges
M=$W/slotparts; mkdir -p "$M"; cp "$P/misc" "$M/misc"
ls_() { LINK_PARTS=$M "$LS" "$@"; }
blk() { dd if="$M/misc" bs=1 skip=864 count=8 2> /dev/null | od -An -tu1 | tr -s ' ' | sed 's/^ //;s/ $//'; }
echo "androidboot.slot_suffix=_a" > "$W/cmdline"
printf '\000ABB\002\217\216\000' | dd of="$M/misc" bs=1 seek=864 conv=notrunc 2> /dev/null
ls_ activate b trial
check "$(is [ "$(blk)" = "0 65 66 66 2 142 79 0" ])" "link-slot: the block's version byte kept (2), a 14, b on trial"
ls_ boot > /dev/null; rc=$?
check "$(is [ $rc = 0 ])" "link-slot boot: 0 on a good slot"
echo "androidboot.slot_suffix=_b" > "$W/cmdline"
ls_ boot > /dev/null; rc=$?
check "$(is [ $rc = 3 ])" "link-slot boot: 3 on a slot on trial"
printf '\000ABB\001\000\217\000' | dd of="$M/misc" bs=1 seek=864 conv=notrunc 2> /dev/null
echo "androidboot.slot_suffix=_a" > "$W/cmdline"
ls_ good
check "$(is [ "$(LINK_PARTS=$M "$LS" show | tr ' ' '\n' | sed -n 's/^a_prio=//p')" = 15 ] &&
          [ "$(LINK_PARTS=$M "$LS" show | tr ' ' '\n' | sed -n 's/^b_prio=//p')" = 14 ])" \
    "link-slot good: back from off at 15, the other lowered to 14 (never two alike)"
head -c 800 /dev/zero > "$M/misc"
check "$(is [ "$(ls_ show > /dev/null 2>&1; echo $?)" = 1 ])" "link-slot: a short read exits 1"

echo
[ $fails = 0 ] && echo "all passed" || echo "$fails failed"
[ $fails = 0 ]
