# Linux on the Echo Link

Alpine Linux 3.25 (armv7) on **Amazon's own kernel** (4.4.22, from your Link's boot partition), started by stage0
from the userdata partition. No Android userspace runs. The same approach as
[TECHO5](https://github.com/HuskerMinion/techo5)'s ports for the Echo Dot 3 and Echo Input (the Link's closest
relatives, MT8516), arrived at independently and checked against theirs.

First boot: the boot script done 1.2 s after the kernel started, sendspin-link running at 1.3 s (3 s since the boot
animation is given two turns), healthy at 31 s, **19 MB of RAM in use** (Fire OS with its framework off: ~220 MB),
the daemon ~4 % of a core while streaming.

## Layout on the Link

```
/data/sendspin-linux/root/       the Alpine root (stage0 binds it at /, with all of userdata at /data)
/data/sendspin-linux/boots       failed-boot count (stage0 raises it, link-boot sets 0 when healthy; 3 -> Fire OS)
/data/sendspin-linux/android     present: stage0 boots the Fire OS rescue instead
/data/sendspin-linux/network.conf   optional settings (below)
/data/local/sendspin-link/       the daemon's state: identity, pairing, volume, log (shared with the Fire OS mode)
```

Fire OS ignores all of these; a stock boot is unaffected.

## The root filesystem (`linux/build-rootfs.sh`)

```sh
SSH_KEY=~/.ssh/id_ed25519.pub linux/build-rootfs.sh      # -> linux/out/rootfs.tar (run as root: owners kept)
```

- Alpine's armv7 **minirootfs**, checked against its published SHA-256;
- `dropbear`, `dropbear-scp` and `alsa-utils`, added by Alpine's own static `apk` (itself checked against Alpine's
  signing key), every package signature-checked against the minirootfs's keys; package scripts are skipped (they
  would have to run armv7 binaries on the build host; these packages need none);
- `linux/overlay/`: busybox init's `inittab`, `/etc/init.d/link-boot` and `link-down`, the daemon's run script;
- the static sendspin-link (`build-link/sendspin-link.stripped`);
- your SSH public key as root's `authorized_keys` (there is no password: root's is locked).

About 20 MB installed.

## Boot (`/etc/init.d/link-boot`)

What Android's init and daemons did that this device needs, in this order:

1. `/proc`, `/sys`, a tmpfs `/dev` populated by **mdev** (no devtmpfs), `/dev/pts`, `/run`, `/tmp`; mdev as the
   hotplug helper;
2. **the hardware watchdog**: busybox `watchdog -t 10 -T 30 /dev/watchdog`. The bootloader arms it with a 30 s
   timeout and the MediaTek driver needs userspace kicks (the kernel logs `[WDK]: kick Ex WDT`); without this the
   Link resets half a minute after boot;
3. the timezone Home Assistant last gave (`/data/sendspin-linux/localtime` to `/etc/localtime`); `link-net up`:
   host name, loopback, **Ethernet or Wi-Fi** (below), DHCP with `udhcpc` (which stays running and
   renews) or a static address from `network.conf`, `ntpd` unless Home Assistant keeps the clock (`/run/time-ha`,
   [settings.md](settings.md#time)); then `link-net watch` in the background, which switches between Ethernet and Wi-Fi
   in *automatic* mode when the cable comes or goes;
4. `syslogd` to
   `/run/messages` (this kernel has no SysV IPC, so busybox's ring-buffer mode fails), `klogd`;
5. `dropbear` on port 22, keys only;
6. after 30 s, if `eth0` has an address and the daemon runs: the failed-boot count back to 0, and a diagnostic dump
   (the boot log, addresses, processes, the kernel log, the daemon's log) written into `swdl`'s spare space at
   28 MiB, readable even when the network never came up.

The daemon is started by init (`::respawn:/usr/local/bin/sendspin-link-run`): it waits until 3 s after the kernel
started (so the boot animation is seen), ends the animation, rotates its log at 1 MB and runs
`sendspin-link -n "$NAME" -H "$HOSTNAME" -d /data/local/sendspin-link`. `/run/sendspin-link.hold` makes it wait
(for `sendspin-link -L`, maintenance).

At shutdown `link-down` stops the daemon, darkens the LEDs and syncs.

## Settings

Through the settings page at `http://<link>/`, or by hand: [settings.md](settings.md). Two files on userdata, so a
new rootfs keeps them: `/data/local/sendspin-link/settings.conf` (the daemon's) and
`/data/sendspin-linux/network.conf` (the network's, applied by `/usr/local/bin/link-net`). A network change made
through the page reverts after 90 s unless confirmed from the new address.

## Access and updates

- `ssh root@<link>`; Dropbear has no SFTP server, so `scp -O` (the legacy protocol, `dropbear-scp`).
- **The daemon**: copy a new build to `/usr/local/bin/sendspin-link`, then `killall sendspin-link` (init starts it
  again). Restart the daemon rather than the Link: a reboot comes back as stock Fire OS (see boot-chain.md).
- **The rootfs**: rebuild, copy `rootfs.tar` over, extract into `/data/sendspin-linux/root` (from Linux itself for
  most files, or from the Fire OS rescue for a full replacement).
- **The boot image**: `dd if=image.img of=/dev/mmcblk0p12 bs=1M` from Linux, then check it by reading it back.
- Logs: `/data/local/sendspin-link/log` (the daemon), `/run/messages` (syslog), `/run/link-boot.log`, `dmesg`.

## Kernel facts that mattered

| Fact | Consequence |
|---|---|
| no devtmpfs | mdev |
| watchdog armed by the bootloader, kicked from userspace | busybox `watchdog` first thing |
| no SysV IPC | `syslogd -O` instead of `-C` |
| Ethernet built in, no modules needed | — |
| SELinux built in, no policy loaded | nothing is denied |
| no USB gadget configured | no adb under Linux: SSH, or the Fire OS rescue's adb |
| no kexec, no `/dev/mem` | diagnostics need a module (`linux/regpeek`) |
| modules: version string checked only | out-of-tree modules load if `struct module` matches (0x300 bytes, `init` at 0x158) |

## Wi-Fi

The MT7668 (SDIO, `037a:7668`) runs on Amazon's own out-of-tree driver, as TECHO5 runs it on the Dot 3:

- `wlan_mt76x8_sdio_prealloc.ko` and `wlan_mt76x8_sdio.ko` (built for this kernel, vermagic `4.4.22+`) and the
  firmware (`WIFI_RAM_CODE_MT7668.bin`, `WIFI_RAM_CODE2_SDIO_MT7668.bin`, `mt7668_patch_e2_hdr.bin`,
  `EEPROM_MT7668.bin`, `TxPwrLimit_MT76x8.dat`, `wifi.cfg`) are copied once from the booted slot's system partition
  (`androidboot.slot_suffix`: `system_b` is p14, `system_a` p13) to `/data/sendspin-linux/wifi`. Later Fire OS
  updates rewrite the other slot, and that slot's modules would be for another kernel build.
- The firmware is linked into `/lib/firmware`, where the kernel's loader looks. The modules load no earlier than 15 s
  after boot (TECHO5 waits that long on the same chip). Only when Wi-Fi is wanted or scanned for, and never unloaded.
- `wlan0` appears about a second later, with the Link's factory MAC (the same as idme's `mac_addr`). The driver also
  makes `p2p0` and `ap0`, unused. Its log has "load manufacture data fail" and a P2P index error: harmless.
- **Alpine's own `wpa_supplicant` 2.12** (`nl80211`) joins with it, WPA2-PSK/CCMP, in 3 to 6 s (2026-12-09). TECHO5
  needed a patched 2.11 on the Dot 3, whose driver writes an RSN element with different replay-counter bits; the
  Link's driver build does not show that. `iw` scans (2.4 and 5 GHz).
- `/proc/net/wireless` gives the level as an unsigned byte (216 = -40 dBm).
- `link-net` (`/usr/local/bin/link-net`) does the rest: which interface (*automatic*: Ethernet with link, else
  Wi-Fi), wpa_supplicant's config in `/run` (0600), the address on the interface in use, scans and test joins.
  Every change takes one lock, and every daemon it starts closes that lock's descriptor (one that kept it held the
  lock for as long as it ran, and every later change waited for ever: found on the Link, 2026-12-09).
- Bluetooth (`btmtksdio.ko`) is not done.

## `linux/regpeek`

A diagnostic kernel module (GPL-2.0) that reads, and with `write=1 val=…` writes, one 32-bit physical register,
prints it to the kernel log and refuses to stay loaded:

```sh
insmod regpeek.ko addr=0x10007000          # dmesg: "regpeek: 0x10007000: 0x5d -> 0x5d"
```

Built against a 4.4.22 tree configured for this kernel's version string (`SMP`, `PREEMPT`, `MODULE_UNLOAD`,
`LOCALVERSION="+"`), with the Android NDK's old aarch64 GCC 4.9 and `KCFLAGS=-fno-pic`. That tree's `struct
module` matches Amazon's in size and up to `init`, not at `exit`, so the module has no exit function.
