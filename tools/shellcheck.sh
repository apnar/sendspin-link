#!/bin/sh
# Runs shellcheck over every shell script in the repo (CI runs this).  The Link's scripts run under busybox ash: checked
# as POSIX sh (their shebang says sh).
cd "$(dirname "$0")/.." || exit 1
exec shellcheck "$@" linux/overlay/usr/local/bin/* linux/overlay/etc/init.d/* \
    kernel/initramfs/usr/share/udhcpc/default.script kernel/initramfs/init kernel/*.sh kernel/dev/*.sh linux/build-rootfs.sh fuzz/run.sh tests/host-snapshots.sh tests/link-snapshots.sh tests/link-net/run.sh tests/link-net/stubs/* tests/link-update/run.sh tests/link-update/stage-bundle.sh tools/shellcheck.sh tools/make-bundle.sh tools/release-assets.sh tools/sign-release.sh \
    cmake/*.sh
