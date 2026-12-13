#!/bin/sh
# shellcheck over every shell script in the repo (CI runs this).  The Link's scripts run under busybox ash: checked
# as POSIX sh.
cd "$(dirname "$0")/.." || exit 1
exec shellcheck -s sh linux/overlay/usr/local/bin/* linux/overlay/usr/local/sbin/* linux/overlay/etc/init.d/* \
    kernel/initramfs/init kernel/*.sh kernel/dev/*.sh linux/build-rootfs.sh fuzz/run.sh tests/host-snapshots.sh tests/link-snapshots.sh tools/shellcheck.sh \
    cmake/*.sh
