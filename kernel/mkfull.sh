#!/bin/sh
# mkfull.sh: out/boot-mainline-full.img from the current build (kernel with its initramfs built in, and the DTBs:
# out/echo.dtbs, the Link's and the Sub's, of which lk picks its board's by compatible),
# the image the Link's boot_a and boot_b take.  The header is mkboot.py's own (every Link's stock header has the same
# fields); STOCK_BOOT=<a boot_a or boot_b dump> takes it from a dump instead.
# The initramfs carries the build's modules (out/link-modules) in /lib/modules; its init copies them to userdata.
set -e
[ -n "$STOCK_BOOT" ] && STOCK_BOOT=$(realpath "$STOCK_BOOT")     # (a relative path, before the cd)
cd "$(dirname "$0")"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cp -a initramfs "$T/initramfs"
[ -s out/link-modules/wlan_mt76x8_sdio.ko ] || { echo "mkfull.sh: no module built (run build.sh)" >&2; exit 1; }
mkdir -p "$T/initramfs/lib/modules" && cp out/link-modules/*.ko "$T/initramfs/lib/modules/"
# e2fsck for the userdata check before it is mounted: Alpine's aarch64 build (dl/apk/e2fs, signature-verified
# packages), with its libraries and musl's loader
E=dl/apk/e2fs/x
[ -x $E/sbin/e2fsck ] || { echo "mkfull.sh: no e2fsck in $E (run ./fetch.sh)" >&2; exit 1; }
mkdir -p "$T/initramfs/sbin" "$T/initramfs/lib" "$T/initramfs/usr/lib" "$T/initramfs/etc"
cp -L $E/sbin/e2fsck "$T/initramfs/sbin/"
cp -L $E/lib/ld-musl-aarch64.so.1 "$T/initramfs/lib/"
cp -L $E/lib/ld-musl-aarch64.so.1 "$T/initramfs/lib/libc.musl-aarch64.so.1"
for l in libext2fs.so.2 libcom_err.so.2 libblkid.so.1 libuuid.so.1 libe2p.so.2 libeconf.so.0; do
    cp -L $E/usr/lib/$l "$T/initramfs/usr/lib/"
done
# the A/B slots (the try a slot on trial takes at each boot): the same script as the Alpine root's
cp ../linux/overlay/usr/local/bin/link-slot "$T/initramfs/sbin/link-slot" && chmod 755 "$T/initramfs/sbin/link-slot"
# the bring-up aid (the root shell on the USB serial): DEBUG=0 leaves it out, for an image to hand out
[ "${DEBUG:-1}" = 1 ] && : > "$T/initramfs/etc/sl-debug"
# no real-time clock: the time is wrong this early, so no time-based checks (the mount count still triggers them)
printf '[options]\n\tbroken_system_clock = 1\n' > "$T/initramfs/etc/e2fsck.conf"
if [ -n "$STOCK_BOOT" ]; then
    [ -f "$STOCK_BOOT" ] || { echo "mkfull.sh: no file $STOCK_BOOT" >&2; exit 1; }
    STOCK="--stock $STOCK_BOOT"
fi
# The initramfs goes into the kernel itself (CONFIG_INITRAMFS_SOURCE): an unlocked Link boots boot_a/boot_b in lk's
# normal mode, which hands the kernel no ramdisk (docs/boot-chain.md).  The image's own ramdisk is an empty archive
# (the format wants one).  Only the initramfs and the link step are redone: build.sh's config has INITRAMFS_SOURCE
# empty, this sets it on out/.config for this one build.  The path is out/'s own (kbuild runs there), so no
# builder's directory ends up in the kernel's /proc/config.gz.
KVER=$(sed -n 's/^KVER=//p' build.sh)
K=$PWD/linux-$KVER
python3 -I mkboot.py --initramfs "$T/initramfs" --busybox dl/apk/x/bin/busybox.static --cpio-out "$PWD/out/initramfs.cpio"
# the Alpine packages fetched for the initramfs (busybox-static, e2fsprogs and what they need), name and version: what
# its busybox and e2fsck come from (a release publishes it with the root's packages.txt)
(cd dl/apk && ls ./*.apk e2fs/*.apk) | sed 's|.*/||; s/\.apk$//' | sort > out/initramfs-packages.txt
[ -s out/initramfs-packages.txt ] || { echo "mkfull.sh: no initramfs packages listed (kernel/fetch.sh first)" >&2; exit 1; }
"$K/scripts/config" --file out/.config --set-str INITRAMFS_SOURCE initramfs.cpio --enable INITRAMFS_COMPRESSION_GZIP
make -C "$K" O="$PWD/out" ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- olddefconfig >/dev/null
grep -qxF 'CONFIG_INITRAMFS_SOURCE="initramfs.cpio"' out/.config ||
    { echo "mkfull.sh: CONFIG_INITRAMFS_SOURCE did not stick" >&2; exit 1; }
nice -n 19 make -C "$K" O="$PWD/out" ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- -j"${JOBS:-4}" Image.gz \
    > out/build-embed.log 2>&1 || { tail -20 out/build-embed.log; echo "mkfull.sh: the kernel link failed" >&2; exit 1; }
# lk unpacks the kernel to 0x40200000 and itself sits at 0x41e00000: 28 MiB.  The Image header's image_size (64-bit
# at offset 16) is what the kernel takes in memory, its initramfs included
size=$(od -An -tu8 -j16 -N8 out/arch/arm64/boot/Image | tr -d ' ')
[ "$size" -le 29360128 ] || { echo "mkfull.sh: the kernel takes $size bytes, over lk's 28 MiB" >&2; exit 1; }
# shellcheck disable=SC2086  # (STOCK: two words or none)
python3 -I mkboot.py ${STOCK:-} \
    --image out/arch/arm64/boot/Image.gz --dtb out/echo.dtbs \
    --ramdisk-empty --out out/boot-mainline-full.img
echo "mkfull.sh: the kernel takes $((size / 1048576)) MiB of lk's 28"
