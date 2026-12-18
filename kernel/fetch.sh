#!/bin/sh
# fetch.sh: everything the kernel build and the boot image need that is not in this repository, into kernel/dl,
# checked; then the kernel source unpacked (linux-$KVER) and a static aarch64 kexec built (out/kexec).
#
#   - the kernel source from kernel.org, checked against the sha256 pinned below (taken from kernel.org's
#     sha256sums.asc when the version was added)
#   - Alpine's aarch64 busybox-static and e2fsprogs with its libraries (the initramfs), through Alpine's own static
#     apk, every package's signature checked against Alpine's keys (from the same pinned minirootfs that
#     linux/build-rootfs.sh uses)
#   - kexec-tools from kernel.org (its sha256 pinned below too), built static for aarch64
# An x86_64 build host (Alpine's x86_64 apk.static; kexec-tools' --build).  The apk-tools-static version is pinned,
# as in linux/build-rootfs.sh: when Alpine has replaced it (it keeps one version a branch), the branch's current one
# is taken, its signature checked all the same.
#
# Needs: curl, openssl, tar, xz, make, gcc and aarch64-linux-gnu-gcc (Debian/Ubuntu: gcc-aarch64-linux-gnu).
set -e
cd "$(dirname "$0")"
H=$PWD D=$H/dl O=$H/out
KVER=$(sed -n 's/^KVER=//p' build.sh)
KEXEC=kexec-tools-2.0.31
# The sources' sha256, pinned here (checked against kernel.org's sha256sums.asc when they were added): a download
# that does not match is refused, whatever the server says.  A new KVER (build.sh) needs its own line
case "$KVER" in
    6.18.67) KSHA=5101aecb9198c8153f6915b5f5186333b8e5f01b7f19ae465f39c14dc3a0a54c ;;
    *) echo "fetch.sh: no pinned sha256 for linux-$KVER: add it (from kernel.org's sha256sums.asc)" >&2; exit 1 ;;
esac
KEXEC_SHA=8a8f350ddc66e1c905a3ab525a7e9ba96c81e04e70ef69397b0155b67b922c31
ALPINE=3.25
MINI=alpine-minirootfs-3.25.0-armv7.tar.gz
MINI_SHA=0bfc1d72e51e9549422457c6af82d9372bf9eb843da3750a81b74af71b05cc8f
APK_STATIC=apk-tools-static-3.0.12-r0.apk
mkdir -p "$D" "$O"


# the kernel source
if [ ! -d "$H/linux-$KVER" ]; then
    [ -f "$D/linux-$KVER.tar.xz" ] ||
        curl -fsSL -o "$D/linux-$KVER.tar.xz" "https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-$KVER.tar.xz"
    echo "$KSHA  $D/linux-$KVER.tar.xz" | sha256sum -c -
    tar -xJf "$D/linux-$KVER.tar.xz" -C "$H"
fi

# Alpine's static apk and its keys
[ -f "$D/$MINI" ] || curl -fsSL -o "$D/$MINI" "https://dl-cdn.alpinelinux.org/alpine/v$ALPINE/releases/armv7/$MINI"
echo "$MINI_SHA  $D/$MINI" | sha256sum -c -
rm -rf "$D/keys" && mkdir -p "$D/keys" && tar -xzf "$D/$MINI" -C "$D/keys" ./usr/share/apk/keys
KEYS=$D/keys/usr/share/apk/keys
if [ ! -x "$D/apk-static/sbin/apk.static" ]; then
    AU="https://dl-cdn.alpinelinux.org/alpine/v$ALPINE/main/x86_64"
    if ! curl -fsSL -o "$D/$APK_STATIC" "$AU/$APK_STATIC"; then
        cur=$(curl -fsSL "$AU/" | grep -o 'apk-tools-static-[0-9][^"<>]*\.apk' | sort -uV | tail -1)
        [ -n "$cur" ] || { echo "fetch.sh: $APK_STATIC gone, and no apk-tools-static in $AU" >&2; exit 1; }
        echo "fetch.sh: $APK_STATIC gone from the mirror: $cur instead (update APK_STATIC)" >&2
        curl -fsSL -o "$D/$APK_STATIC" "$AU/$cur"
    fi
    mkdir -p "$D/apk-static" && tar -xzf "$D/$APK_STATIC" -C "$D/apk-static" 2>/dev/null
fi
openssl dgst -sha256 -verify "$KEYS/alpine-devel@lists.alpinelinux.org-6165ee59.rsa.pub" \
    -signature "$D/apk-static/sbin/apk.static.SIGN.RSA.sha256.alpine-devel@lists.alpinelinux.org-6165ee59.rsa.pub" \
    "$D/apk-static/sbin/apk.static"

# the initramfs's aarch64 packages: fetched with their dependencies, each verified, unpacked
fetch_apk() {   # fetch_apk DIR PACKAGE...
    dir=$1; shift
    rm -rf "$dir" && mkdir -p "$dir/root/etc/apk" "$dir/x"
    A="$D/apk-static/sbin/apk.static --arch aarch64 --root $dir/root --keys-dir $KEYS/aarch64"
    A="$A --repository https://dl-cdn.alpinelinux.org/alpine/v$ALPINE/main"
    (cd "$dir" && $A --update-cache fetch --recursive "$@" > /dev/null)
    (cd "$dir" && $A verify ./*.apk)
    for a in "$dir"/*.apk; do tar -xzf "$a" -C "$dir/x" 2>/dev/null; done
    rm -rf "${dir:?}/root"
}
[ -x "$D/apk/x/bin/busybox.static" ] || fetch_apk "$D/apk" busybox-static
[ -x "$D/apk/e2fs/x/sbin/e2fsck" ] || fetch_apk "$D/apk/e2fs" e2fsprogs

# kexec, static aarch64 (for kernel/dev/kexec-into.sh: a new kernel tried on a running Link without flashing it).
# NO_KEXEC=1 leaves it out (a release: the boot image does not need it)
if [ -z "${NO_KEXEC:-}" ] && [ ! -x "$O/kexec" ]; then
    [ -f "$D/$KEXEC.tar.xz" ] ||
        curl -fsSL -o "$D/$KEXEC.tar.xz" "https://mirrors.edge.kernel.org/pub/linux/utils/kernel/kexec/$KEXEC.tar.xz"
    echo "$KEXEC_SHA  $D/$KEXEC.tar.xz" | sha256sum -c -
    rm -rf "${D:?}/${KEXEC:?}" && tar -xJf "$D/$KEXEC.tar.xz" -C "$D"
    (cd "$D/$KEXEC" &&
     ./configure --host=aarch64-linux-gnu --build=x86_64-linux-gnu --without-zlib --without-lzma --without-xen \
         BUILD_CC=gcc LDFLAGS=-static > ../kexec-configure.log 2>&1 &&
     make -j"$(nproc)" > ../kexec-make.log 2>&1)
    aarch64-linux-gnu-strip -o "$O/kexec" "$D/$KEXEC/build/sbin/kexec"
fi
if [ -n "${NO_KEXEC:-}" ]; then echo "fetch.sh: linux-$KVER, busybox and e2fsck ready (no kexec)"
else echo "fetch.sh: linux-$KVER, busybox, e2fsck and out/kexec ready"; fi
