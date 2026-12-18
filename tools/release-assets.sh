#!/bin/sh
# release-assets.sh: a release's files from the built parts, as .github/workflows/release.yml publishes them (and the
# weekly system.yml makes them, so a tag is not their first run).
#   tools/release-assets.sh OUT_DIR
# From: kernel/out/boot-mainline-full.img and initramfs-packages.txt (kernel/mkfull.sh), kernel/dl/ (kernel/fetch.sh:
# the initramfs's .apk files, Linux's tarball), linux/out/rootfs.tar and packages.txt (linux/build-rootfs.sh),
# build-link/sendspin-link.stripped.  Into OUT_DIR:
#   sendspin-link-system.tar (+ .sha256)   the system bundle (tools/make-bundle.sh): the page's updates
#   sendspin-link-boot.img                 the boot image } a first install (docs/install.md), the very bytes in
#   sendspin-link-rootfs.tar.gz            the Linux root } the bundle
#   sendspin-link-armv7 (+ .sha256)        the player alone
#   sendspin-link-packages.txt             the root's Alpine packages, name and version
#   sendspin-link-initramfs-packages.txt   the initramfs's
#   sendspin-link-sources.txt              every Alpine package with its origin, license and aports commit
#   sendspin-link-sources.tar              their complete source (each recipe and its upstream files) and Linux's
#                                          tarball (tools/release-sources.py); SOURCES=0 leaves it out
#   sendspin-link-licenses.tar.gz          this project's licenses and THIRD-PARTY.md
#   SHA256SUMS                             all of the above
# VERSION=... where the root's player cannot be run here (tools/make-bundle.sh).
set -eu
OUT=${1:?OUT_DIR}
H=$(cd "$(dirname "$0")/.." && pwd)
cd "$H"
for f in kernel/out/boot-mainline-full.img kernel/out/initramfs-packages.txt linux/out/rootfs.tar \
         linux/out/packages.txt build-link/sendspin-link.stripped; do
    [ -s "$f" ] || { echo "release-assets.sh: no $f" >&2; exit 1; }
done
KVER=$(sed -n 's/^KVER=\([0-9.]*\).*/\1/p' kernel/build.sh | head -n 1)
mkdir -p "$OUT"
tools/make-bundle.sh "$OUT/sendspin-link-system.tar"
cp kernel/out/boot-mainline-full.img "$OUT/sendspin-link-boot.img"
tar -xOf "$OUT/sendspin-link-system.tar" rootfs.tar.gz > "$OUT/sendspin-link-rootfs.tar.gz"
cp build-link/sendspin-link.stripped "$OUT/sendspin-link-armv7"
cp linux/out/packages.txt "$OUT/sendspin-link-packages.txt"
cp kernel/out/initramfs-packages.txt "$OUT/sendspin-link-initramfs-packages.txt"
if [ "${SOURCES:-1}" != 0 ]; then
    T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
    python3 -I tools/release-sources.py "$T/s" linux/out/rootfs.tar kernel/dl/apk kernel/dl/apk/e2fs \
        --kernel "kernel/dl/linux-$KVER.tar.xz"
    cp "$T/s/sources.txt" "$OUT/sendspin-link-sources.txt"
    tar --owner=0 --group=0 --numeric-owner -cf "$OUT/sendspin-link-sources.tar" -C "$T/s" sources.txt sources
fi
tar --owner=0 --group=0 --numeric-owner -czf "$OUT/sendspin-link-licenses.tar.gz" \
    LICENSE THIRD-PARTY.md kernel/COPYING sendspin-cpp/LICENSE
cd "$OUT"
sha256sum sendspin-link-system.tar > sendspin-link-system.tar.sha256
sha256sum sendspin-link-armv7 > sendspin-link-armv7.sha256
set -- sendspin-link-system.tar sendspin-link-boot.img sendspin-link-rootfs.tar.gz sendspin-link-armv7 \
    sendspin-link-packages.txt sendspin-link-initramfs-packages.txt sendspin-link-licenses.tar.gz
[ ! -f sendspin-link-sources.tar ] || set -- "$@" sendspin-link-sources.txt sendspin-link-sources.tar
sha256sum "$@" > SHA256SUMS
echo "release-assets.sh: $# files and their sums in $OUT"
