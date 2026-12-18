#!/bin/sh
# shellcheck disable=SC2086,SC2029  # K: ssh options (several words); the remote commands expand here on purpose
# Start a newly built kernel on the running mainline Link through kexec: no bootloader, no button.
#   kexec-into.sh [--dtb]     --dtb: the freshly built DTB instead of the running one (which lk filled in); it is
#                             loaded with kexec -c (kexec_load), since kexec_file_load on arm64 ignores a DTB.  That
#                             DTB has no IDME node (lk adds it), so the Link comes up with lk's MAC: Amazon's, the
#                             same on every Link seen (docs/boot-chain.md): another name and Home Assistant device
# Copies Image, its initramfs (out/initramfs.cpio from mkfull.sh, sent as the initrd too: an Image from build.sh
# alone has none built in) and kexec to /data/sendspin-link/system/dev on the Link, loads them with the running
# command line (lk's) and jumps.  A hang ends in a watchdog reset: the bootloader boots the installed image again.
set -e
cd "$(dirname "$0")/.."     # kernel/
# LINK: the Link's ssh target (default root@echo-link.local); SSH_KEY: the key to use, if not the default
L=${LINK:-root@echo-link.local}; K="${SSH_KEY:+-i $SSH_KEY} -o ConnectTimeout=8"
[ -s out/initramfs.cpio ] || { echo "kexec-into.sh: no out/initramfs.cpio (run mkfull.sh)" >&2; exit 1; }
gzip -9 -n < out/initramfs.cpio > out/initramfs.cpio.gz
ssh $K $L mkdir -p /data/sendspin-link/system/dev
scp -O -q $K out/kexec out/arch/arm64/boot/Image out/initramfs.cpio.gz out/arch/arm64/boot/dts/mediatek/mt8167-echo-link.dtb $L:/data/sendspin-link/system/dev/
DTB=; [ "$1" = --dtb ] && DTB="--dtb=mt8167-echo-link.dtb"
# the player first: kexec does not stop the audio controller's DMA, and a capture running into the jump wrote
# into the new kernel's memory (2026-12-10; the AFE driver now stops its DMA at shutdown too)
ssh $K $L 'touch /run/sendspin-link.hold; kill $(pidof sendspin-link) 2>/dev/null; sleep 1; true'
# load in the foreground (errors show), jump detached (a backgrounded chain died with the SSH session)
ssh $K $L "cd /data/sendspin-link/system/dev && chmod +x kexec && ./kexec -c -l Image --initrd=initramfs.cpio.gz --reuse-cmdline $DTB 2>&1 | grep -v -e kcore -e page_offset; [ \$(cat /sys/kernel/kexec_loaded) = 1 ] && sync && setsid nohup sh -c 'sleep 1; exec ./kexec -e' >/dev/null 2>&1 < /dev/null &"
echo "kexec -e sent $(date +%T)"
