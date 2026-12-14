#!/bin/sh
# mkfull.sh: out/boot-mainline-full.img from the current build (kernel + DTB + initramfs, behind the header of the
# unit's own stock boot image: STOCK_BOOT=<boot_a or boot_b dump>).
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
# kexec (static aarch64, from kexec-tools: out/kexec)
[ -x out/kexec ] || { echo "mkfull.sh: no out/kexec (run ./fetch.sh)" >&2; exit 1; }
cp out/kexec "$T/initramfs/sbin/kexec"
cp -L $E/lib/ld-musl-aarch64.so.1 "$T/initramfs/lib/"
cp -L $E/lib/ld-musl-aarch64.so.1 "$T/initramfs/lib/libc.musl-aarch64.so.1"
for l in libext2fs.so.2 libcom_err.so.2 libblkid.so.1 libuuid.so.1 libe2p.so.2 libeconf.so.0; do
    cp -L $E/usr/lib/$l "$T/initramfs/usr/lib/"
done
# bring-up aids (the root shell on the USB serial, logs into swdl): DEBUG=0 leaves them out, for an image to hand out
[ "${DEBUG:-1}" = 1 ] && : > "$T/initramfs/etc/sl-debug"
# no real-time clock: the time is wrong this early, so no time-based checks (the mount count still triggers them)
printf '[options]\n\tbroken_system_clock = 1\n' > "$T/initramfs/etc/e2fsck.conf"
# STOCK_BOOT: the unit's own stock boot image (boot_a or boot_b as dumped), the template of the image header lk
# checks; nothing of its kernel or ramdisk is used
[ -f "$STOCK_BOOT" ] || { echo "mkfull.sh: STOCK_BOOT=<the Link's stock boot image> is required" >&2; exit 1; }
python3 -I mkboot.py --stock "$STOCK_BOOT" \
    --image out/arch/arm64/boot/Image.gz --dtb out/arch/arm64/boot/dts/mediatek/mt8167-echo-link.dtb \
    --initramfs "$T/initramfs" --busybox dl/apk/x/bin/busybox.static --out out/boot-mainline-full.img
