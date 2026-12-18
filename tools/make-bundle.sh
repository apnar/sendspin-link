#!/bin/sh
# make-bundle.sh: a release's system bundle for link-update (sendspin-link-system.tar), from a boot image and a root.
#   tools/make-bundle.sh OUT.tar [BOOT_IMG] [ROOTFS_TAR]
#     BOOT_IMG    kernel/out/boot-mainline-full.img (kernel/mkfull.sh; for a release DEBUG=0: no serial shell)
#     ROOTFS_TAR  linux/out/rootfs.tar (linux/build-rootfs.sh; for a release SSH_KEY=none: the Link's keys go along)
# Inside, in this order: version (the player's -V, which link-update reports), SHA256SUMS, boot.img, rootfs.tar.gz.
# The version comes from the root's own player, run under qemu-arm where the host is not ARM (VERSION=... in its
# place, where there is no qemu-arm: it must be what that player says, link-update reports the player's own).
set -e
OUT=${1:?OUT.tar}
IMG=${2:-kernel/out/boot-mainline-full.img}
ROOT=${3:-linux/out/rootfs.tar}
[ -f "$IMG" ] && [ -f "$ROOT" ] || { echo "make-bundle.sh: no $IMG or $ROOT" >&2; exit 1; }
[ "$(head -c 8 "$IMG")" = "ANDROID!" ] || { echo "make-bundle.sh: $IMG is not a boot image" >&2; exit 1; }
[ "$(stat -c %s "$IMG")" -le 16777216 ] || { echo "make-bundle.sh: $IMG is over 16 MiB" >&2; exit 1; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
V=${VERSION:-}
if [ -z "$V" ]; then
    tar -xf "$ROOT" -C "$T" ./usr/local/bin/sendspin-link
    case "$(uname -m)" in arm* | aarch64) run= ;; *) run=qemu-arm ;; esac
    V=$($run "$T/usr/local/bin/sendspin-link" -V | head -n 1)
fi
[ -n "$V" ] || { echo "make-bundle.sh: the root's player does not say its version" >&2; exit 1; }
rm -rf "${T:?}/usr"     # (the player, if it was taken out)
echo "$V" > "$T/version"
cp "$IMG" "$T/boot.img"
gzip -9 -n < "$ROOT" > "$T/rootfs.tar.gz"
(cd "$T" && sha256sum version boot.img rootfs.tar.gz > SHA256SUMS)
tar --format=ustar --owner=0 --group=0 --numeric-owner -cf "$OUT" -C "$T" version SHA256SUMS boot.img rootfs.tar.gz
echo "make-bundle.sh: $OUT ($V, $(($(stat -c %s "$OUT") / 1048576)) MiB)"
