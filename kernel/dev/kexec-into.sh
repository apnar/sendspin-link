#!/bin/sh
# shellcheck disable=SC2086,SC2029  # K: ssh options (several words); the remote commands expand here on purpose
# Start a newly built kernel on the running mainline Link through kexec: no bootloader, no button.
#   kexec-into.sh [--dtb]     --dtb: the freshly built DTB instead of the running one (which lk filled in); it is
#                             loaded with kexec -c (kexec_load), since kexec_file_load on arm64 ignores a DTB
# Copies Image (the initramfs is built into it; the image's own ramdisk, from out/boot-mainline-full.img, is empty)
# and kexec to /data/sendspin-linux/mainline on the Link, loads them with the running command line (lk's) and jumps.
# A hang ends in a watchdog reset: the bootloader boots the installed image (boot_a/boot_b) again.
set -e
cd "$(dirname "$0")/.."     # kernel/
# LINK: the Link's ssh target (default root@echo-link.local); SSH_KEY: the key to use, if not the default
L=${LINK:-root@echo-link.local}; K="${SSH_KEY:+-i $SSH_KEY} -o ConnectTimeout=8"
python3 -I - <<'PY'
import struct
d=open('out/boot-mainline-full.img','rb').read()
ksz,ka,rsz,ra,ssz,sa,tags,page=struct.unpack('<8I',d[8:40]); P=lambda n:(n+page-1)//page*page
open('out/initramfs.cpio.gz','wb').write(d[page+P(ksz):page+P(ksz)+rsz])
PY
ssh $K $L mkdir -p /data/sendspin-linux/mainline
scp -O -q $K out/kexec out/arch/arm64/boot/Image out/initramfs.cpio.gz out/arch/arm64/boot/dts/mediatek/mt8167-echo-link.dtb $L:/data/sendspin-linux/mainline/
DTB=; [ "$1" = --dtb ] && DTB="--dtb=mt8167-echo-link.dtb"
# the player first: kexec does not stop the audio controller's DMA, and a capture running into the jump wrote
# into the new kernel's memory (2026-12-10; the AFE driver now stops its DMA at shutdown too)
ssh $K $L 'touch /run/sendspin-link.hold; kill $(pidof sendspin-link) 2>/dev/null; sleep 1; true'
# load in the foreground (errors show), jump detached (a backgrounded chain died with the SSH session)
ssh $K $L "cd /data/sendspin-linux/mainline && chmod +x kexec && ./kexec -c -l Image --initrd=initramfs.cpio.gz --reuse-cmdline $DTB 2>&1 | grep -v -e kcore -e page_offset; [ \$(cat /sys/kernel/kexec_loaded) = 1 ] && sync && setsid nohup sh -c 'sleep 1; exec ./kexec -e' >/dev/null 2>&1 < /dev/null &"
echo "kexec -e sent $(date +%T)"
