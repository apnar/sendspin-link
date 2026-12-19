#!/bin/sh
# A real system bundle (tools/make-bundle.sh, or a release's) staged through link-update against stand-in partitions,
# as on a Link running slot a: its format, sums and image checked, its root unpacked, its player run for its version
# (an ARM binary: on another machine through qemu-user's binfmt), the image written to boot_b and read back, slot b
# made the one to boot on trial.  As root (the root's owners are kept).
#   tests/link-update/stage-bundle.sh sendspin-link-system.tar
set -eu
B=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
H=$(cd "$(dirname "$0")" && pwd)
LU=$H/../../linux/overlay/usr/local/bin/link-update
LS=$H/../../linux/overlay/usr/local/bin/link-slot
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT
P=$W/parts R=$W/root
LX=$R/data/sendspin-link/system
mkdir -p "$P" "$LX/root-a/usr/local/bin" "$R/usr/local/bin" "$R/etc/sendspin-link"
head -c 524288 /dev/zero > "$P/misc"
printf '\000ABB\001\217\000\000' | dd of="$P/misc" bs=1 seek=864 conv=notrunc 2> /dev/null   # a good, b off
tar -xOf "$B" boot.img > "$P/boot_a"                     # (slot a runs this same image)
head -c 16777216 /dev/zero > "$P/boot_b"
cp "$LS" "$R/usr/local/bin/link-slot"
echo 3 > "$R/etc/sendspin-link/root"
echo "androidboot.slot_suffix=_a" > "$W/cmdline"
cp "$B" "$W/bundle.tar"
out=$(LINK_UPDATE_ROOT=$R LINK_PARTS=$P LINK_CMDLINE=$W/cmdline LINK_UPDATE_REBOOT=true LINK_UPDATE_ONLINE=0 \
      "$LU" stage "$W/bundle.tar") || { echo "$out"; cat "$LX/update/log" 2> /dev/null; exit 1; }
v=$(tar -xOf "$B" version)
fail() { echo "stage-bundle: $*" >&2; echo "$out" >&2; exit 1; }
printf '%s\n' "$out" | grep -qx "version=$v" || fail "not installed as $v"
printf '%s\n' "$out" | grep -qx 'reboot=1' || fail "no reboot asked for"
{ [ -x "$LX/root-b/bin/busybox" ] && [ -x "$LX/root-b/usr/local/bin/sendspin-link" ]; } || fail "slot b's root incomplete"
[ -L "$LX/root-b/root/.ssh/authorized_keys" ] || fail "root's authorized_keys is not the link to userdata"
# its Links must be able to check the next release: minisign and exactly this repository's keys
[ -x "$LX/root-b/usr/bin/minisign" ] || fail "the root has no minisign"
for k in "$H"/../../keys/*.pub; do
    cmp -s "$k" "$LX/root-b/etc/sendspin-link/keys/${k##*/}" || fail "the root does not carry keys/${k##*/}"
done
# the release's own root, as a Link unpacks it: every file root's, shadow's group apart
bad=$(find "$LX/root-b" ! \( -uid 0 -gid 0 \) ! \( -path "$LX/root-b/etc/shadow" -uid 0 -gid 42 \) -print | head -5)
[ -z "$bad" ] || fail "files in the root are not root's: $bad"
n=$(tar -xOf "$B" boot.img | wc -c)
[ "$(tar -xOf "$B" boot.img | sha256sum)" = "$(head -c "$n" "$P/boot_b" | sha256sum)" ] || fail "boot_b is not the image"
LINK_PARTS=$P LINK_CMDLINE=$W/cmdline "$LS" show | grep -qx 'b_prio=15 b_tries=4 b_ok=0' || fail "slot b not on trial"
echo "stage-bundle: $v staged into slot b ($(du -sh "$LX/root-b" | cut -f1) root)"
