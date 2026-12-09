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
3. host name, loopback, **Ethernet**: DHCP (`udhcpc`, which stays running and renews) or a static address from
   `network.conf`;
4. `ntpd` (the RTC's time is arbitrary; Sendspin keeps its own clock, this is for the logs), `syslogd` to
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

## Settings: `/data/sendspin-linux/network.conf`

A shell fragment, all optional:

```sh
NAME="Living Room Link"       # the name Music Assistant shows (default "Echo Link")
HOSTNAME=living-room-link     # host name and mDNS name, <HOSTNAME>.local (default echo-link)
ADDRESS=192.0.2.50/24         # a static address; without it: DHCP
GATEWAY=192.0.2.1
DNS=192.0.2.1                 # default: the gateway
NTP="pool.ntp.org"            # time servers
```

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

Wi-Fi and Bluetooth (MT7668) would need Amazon's out-of-tree modules from the system partition, as TECHO5 does on
the Dot 3; not done, the Link has Ethernet.

## `linux/regpeek`

A diagnostic kernel module (GPL-2.0) that reads, and with `write=1 val=…` writes, one 32-bit physical register,
prints it to the kernel log and refuses to stay loaded:

```sh
insmod regpeek.ko addr=0x10007000          # dmesg: "regpeek: 0x10007000: 0x5d -> 0x5d"
```

Built against a 4.4.22 tree configured for this kernel's version string (`SMP`, `PREEMPT`, `MODULE_UNLOAD`,
`LOCALVERSION="+"`), with the Android NDK's old aarch64 GCC 4.9 and `KCFLAGS=-fno-pic`. That tree's `struct
module` matches Amazon's in size and up to `init`, not at `exit`, so the module has no exit function.
