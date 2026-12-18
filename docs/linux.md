# Linux on the Echo Link

Alpine Linux 3.25 (armv7 userspace) on the mainline kernel ([kernel.md](kernel.md), arm64), from the userdata
partition. No Android userspace runs. Closest relatives: [TECHO5](https://github.com/HuskerMinion/techo5)'s ports for
the Echo Dot 3 and Echo Input (MT8516), and [pinna](https://github.com/elsbrock/pinna) and
[lidar-mainline](https://github.com/LeagueRaINi/lidar-mainline) for mainline kernels on the same SoC.

The boot script is done 4–5 s after the kernel starts (including the userdata check and the network), the daemon
runs at about 5 s; about 20 MB of RAM in use; the daemon takes a few percent of one core while streaming.

## Layout on the Link

Everything of ours on userdata is under `/data/sendspin-link`: the unit's own configuration in `config/` (shared by
both slots; what makes this Link this Link), the software in `system/`, and the player's log.

```
/data/sendspin-link/
  config/                 the unit's own, shared by both slots; an update never touches it
    settings.conf         the settings page's settings, with its password (settings.md)
    network.conf(.prev)   the network settings (settings.md)
    localtime             the time zone Home Assistant last gave
    ssh/                  the SSH host keys and authorized_keys (the settings page edits it)
    sendspin.state        the player's identity and the Music Assistant pairing
    pairing-token         the pairing token (0600)
    esphome-key           Home Assistant's encryption key
    bluetooth-paired      the phones paired for Bluetooth audio
    volume, been-online   the last volume; the mark that the Link has been on a network
  system/                 the software
    root-a/, root-b/      the Alpine roots of the two slots (the initramfs binds the running slot's at /, with all of
                          userdata at /data)
    update/               link-update's: its log, the last change, each slot's version, an upload
    wifi/firmware/        Amazon's MT7668 firmware, copied once from Fire OS's system partition
    modules/              the Wi-Fi and Bluetooth modules, copied there by the initramfs from the boot image at every
                          boot when they differ
    init.log              the initramfs's log of the last boot; boot-diag.txt: link-boot's 30 s check
    stay                  present: the initramfs stays put (a maintenance shell) instead of booting the root (on a
                          slot on trial the watchdog resets it after about 150 s: a try used)
    dev/                  kernel/dev/kexec-into.sh's files
  log, log.1              the player's log
  netloss-*.txt           link-net's record of a network that went silent
```

Fire OS (put back through TWRP) ignores all of these.

## The boot image's initramfs

[`kernel/initramfs/init`](../kernel/initramfs/init), busybox: a shell on the USB gadget's serial port (ttyGS0; only
in a bring-up image, below) and 10.217.46.2/30 on its network interface for the computer at the USB port (at .1);
Ethernet's MAC made from the unit's Wi-Fi MAC ([boot-chain.md](boot-chain.md#the-ethernet-mac)); userdata found by
its partition name, **checked with e2fsck** (`-p`, `-y` for what that cannot repair, bounded to 10 minutes) and
mounted; the Wi-Fi module refreshed on userdata; its log saved to `/data/sendspin-link/system/init.log`; then
`switch_root` to the Alpine root. Without a root (or with `system/stay`) it stays, with the shell
and the Alpine root's dropbear if there is one.

**Bring-up aid**: the root shell on ttyGS0 (no password: anyone with the USB cable) is the way in while the network
is not. It is in the image by default; `DEBUG=0 kernel/mkfull.sh` leaves it out, for an image to keep (a release's).
The root is installed from TWRP either way ([install.md](install.md)), and TWRP reads the logs on userdata
(`init.log`, `boot-diag.txt`).

## The root filesystem (`linux/build-rootfs.sh`)

```sh
linux/build-rootfs.sh      # -> linux/out/rootfs.tar (run as root: owners kept)
```

- Alpine's armv7 **minirootfs**, checked against its published SHA-256;
- `dropbear`, `dropbear-scp`, `alsa-utils`, `wpa_supplicant`, `iw`, `wireless-regdb`, `ssl_client` and
  `ca-certificates-bundle` (HTTPS for the update check), `dnsmasq` (DHCP and DNS on the setup access point),
  `minisign` (a release's signature, against the keys in `/etc/sendspin-link/keys/`), added
  by Alpine's own static `apk` (itself checked against Alpine's signing key), every package signature-checked;
  package scripts are skipped (they would run armv7 binaries on the build host); the one that matters, dnsmasq's
  user and group, the build makes itself. What was installed, name and version, goes to
  `linux/out/packages.txt` and `/etc/sendspin-link/packages`, and is compared with `linux/packages.lock` (a
  difference is shown; `LOCK=strict` fails on it, `LOCK=update` rewrites the lock). Alpine keeps only the latest
  version of a package in a stable branch, so the lock records what a build had rather than forcing it;
- `linux/overlay/`: busybox init's `inittab`, `/etc/init.d/link-boot` and `link-down`, the daemon's run script,
  `link-net`, `link-bt`, `link-alive`, `link-update`, `link-slot` (the A/B boot control block) and
  `/etc/sendspin-link/root` (the root's level, which a player update must not need more than);
- the static sendspin-link (`build-link/sendspin-link.stripped`);
- no SSH keys: root's `~/.ssh/authorized_keys` is a link to the unit's own file on userdata
  (`/data/sendspin-link/config/ssh/authorized_keys`, edited on the settings page or put there at install). There is no
  password login (root's is locked).

About 25 MB installed.

## Boot (`/etc/init.d/link-boot`)

1. `/proc`, `/sys`, `/dev` (devtmpfs), `/dev/pts`, `/run`, `/tmp`;
2. **the hardware watchdog**: busybox `watchdog -t 10 -T 30 /dev/watchdog`. The kernel starts it; on a good slot the
   initramfs fed it until the hand-over (it keeps running across it), on a slot on trial nothing did (the kernel's
   120 s open timeout); from here busybox does;
3. the timezone Home Assistant last gave; `link-net up`: host name, loopback, **Ethernet or Wi-Fi** (below), DHCP
   with `udhcpc` (which stays running and renews) or a static address from `network.conf`, `ntpd` unless Home
   Assistant keeps the clock ([settings.md](settings.md#time)); then `link-net watch` in the background, which
   switches between Ethernet and Wi-Fi in *automatic* mode when the cable comes or goes; `link-alive` (below);
4. `syslogd` to `/run/messages` (256 kB, one rotation), `klogd`;
5. `dropbear` on port 22, keys only, with the unit's own keys from userdata (`/data/sendspin-link/config/ssh`: the host
   keys, made at the first boot, and `authorized_keys`, which `/root/.ssh/authorized_keys` links to);
6. after 30 s a diagnostic dump (the boot log, addresses, processes, the kernel log, the daemon's log) written to
   `/data/sendspin-link/system/boot-diag.txt`, readable from TWRP even when the network never came up.

The daemon is started by init (`::respawn:/usr/local/bin/sendspin-link-run`): it counts a start of a slot on trial
first (`link-update boot`, [settings.md](settings.md#updates)), rotates its log at 1 MB, finds the line-in's PCM device by name and runs `sendspin-link -n "$NAME" -H "$HOSTNAME" -d /data/sendspin-link`.
`/run/sendspin-link.hold` makes it wait (for `sendspin-link -L`, maintenance).

**A hung daemon** is restarted: its main loop writes the uptime second to `/run/sendspin-link.alive` every 5 s, and
`link-alive` kills it (init starts it again) when that is 60 s old while it runs. The hardware watchdog stays with
busybox's `watchdog`: a reset there is a full reboot (music gone for 20 s), so a hung daemon must not stop it. Tested
(2026-12-10): a daemon frozen with `SIGSTOP` was restarted after 68 s.

**A silent network** is restarted too. Every 30 s `link-net watch` looks at the received-packet count of the
interface in use (with a carrier, outside a trial, from 2 min after boot), and asks the gateway by ARP so its answer
counts too. A live LAN always carries broadcasts (ARP, mDNS), so a router that restarts does not make a healthy Link
look dead; nothing received at all does. After 4 checks with nothing received (2 min) it saves the kernel's log and
the interface's state to `/data/sendspin-link/netloss-<date>.txt` (the newest three kept: `/run` is lost at a
power cycle), restarts the interface (Ethernet down and up, which resets the driver's rings) and sets it up again.
Still silent 5 min later (with or without a lease), the Link reboots, at most once in 6 h; otherwise the
interface is restarted again every 10 min. Why: on 2026-12-14 the Ethernet went silent with its link up and the
daemon running, and stayed so for two hours until a power cycle; nothing on the Link noticed, and the kernel's log
was lost with the power cycle.

## Shutdown and reboot

`reboot` (and the settings page's *Reboot*, Home Assistant's button) is busybox's: `link-down` stops the daemon
(which says goodbye to Music Assistant), darkens the LEDs, syncs and remounts read-only, and the hardware resets.
The bootloader boots the active slot's image again: on Ethernet the Link answers in about 15 s and Music Assistant
is connected again within 20 (2026-12-18). Until then a reboot went through kexec, which skipped the bootloader;
since the boot no longer needs a tether, a reboot is a real one.

**Recovery**: holding the action button for 10 s (the ring fills from 3 s, the button blinks amber; three green
flashes when done) resets the network to DHCP and *automatic* (`link-net reset`: no trial, and a change on trial is
dropped first, the reset starting from the settings before it; host name, time servers and the Wi-Fi network
kept) and clears the settings page's password. For a Link its network settings stranded.

## Settings

Through the settings page at `http://<link>/`, or by hand: [settings.md](settings.md). Two files on userdata, so a
new rootfs keeps them: `/data/sendspin-link/config/settings.conf` (the daemon's) and
`/data/sendspin-link/config/network.conf` (the network's, applied by `/usr/local/bin/link-net`). A network change made
through the page reverts after 90 s unless confirmed from the new address.

## Access and updates

- `ssh root@<link>`; Dropbear has no SFTP server, so `scp -O` (the legacy protocol, `dropbear-scp`).
- The USB gadget (the internal micro-USB): SSH at 10.217.46.2, and a root shell on its serial port in a bring-up
  image.
- **Updates**: the kernel image, the root and the player together, through the two slots: from the settings page
  (a release's system bundle, or an uploaded bundle or player) or `link-update stage <file>` and `reboot`
  ([settings.md](settings.md#updates), [install.md](install.md#updating)). By hand for development: copy a new build
  to `/usr/local/bin/sendspin-link`, then `killall sendspin-link` (init starts it again; no trial, no way back).
- Logs: `/data/sendspin-link/log` (the daemon), `/run/messages` (syslog), `/run/link-boot.log`,
  `/run/link-net.log` (cut to its last 64 kB by the watcher past 256 kB), `dmesg`.

## Bluetooth

`/usr/local/bin/link-bt up` loads the Bluetooth driver (`bluetooth.ko`, `btmtk.ko`, `btmtksdio.ko` from
`/data/sendspin-link/system/modules/`, copied there by the initramfs like the Wi-Fi module: `kernel/build.sh` puts all four in the
boot image) and links Fire OS's chip patch as
`/lib/firmware/mediatek/mt7668pr2h.bin`; sendspin-link runs it the first time it wants the radio (the setup from a
phone, or Bluetooth audio), and switches the radio on and off itself ([setup-from-a-phone.md](setup-from-a-phone.md),
[daemon.md](daemon.md#bluetooth-audio-bt_audiocpp)). The phones paired for audio and their link keys are in
`/data/sendspin-link/config/bluetooth-paired` (0600), which a factory reset removes. The modules stay
loaded (the kernel cannot unload them).

## Wi-Fi

The MT7668 (SDIO) runs on MediaTek's driver built with the kernel ([kernel.md](kernel.md#wi-fi)):

- Its firmware (`WIFI_RAM_CODE_MT7668.bin`, `WIFI_RAM_CODE2_SDIO_MT7668.bin`, `mt7668_patch_e2_hdr.bin`,
  `EEPROM_MT7668.bin`, `TxPwrLimit_MT76x8.dat`, `wifi.cfg`) is Amazon's: copied once from Fire OS's system
  partition (the slot lk last booted, else the other) to `/data/sendspin-link/system/wifi/firmware`, linked into
  `/lib/firmware` at load. Without a readable system partition: the same files from Amazon's update file
  (`tools/wifi-firmware.py`, [install.md](install.md#the-wi-fi-firmware-from-amazons-update-file-instead)).
- The module loads only when Wi-Fi is wanted or scanned for, never unloads. After loading, link-net sets the
  regulatory country (the firmware scans nothing until it hears one) and hands the driver the unit's own MAC
  (IDME `mac_addr`) through `wifi.cfg`.
- **Alpine's `wpa_supplicant`** (`nl80211`) joins: WPA2-PSK and WPA3-Personal (SAE, with management frame
  protection), in 3 to 6 s. `iw` scans (2.4 and 5 GHz) and reads the signal.
- `link-net` (`/usr/local/bin/link-net`) does the rest: which interface (*automatic*: Ethernet with link, else
  Wi-Fi), wpa_supplicant's config in `/run` (0600), the address on the interface in use, scans and test joins.
  **IPv6** (`IPV6=on`, the default): the router's prefixes by SLAAC beside IPv4, on the interface in use only (IPv6
  is turned off on the other, since Ethernet is always up); only IPv4 addresses are flushed when an interface is
  set up again, and a missing link-local address is restored. `IPV6=off` turns it off everywhere.
  Every change takes one lock (scans and test joins wait for it at most a minute); every daemon it starts closes
  that lock's descriptor. A Wi-Fi driver that fails to load makes the watcher fall back to Ethernet and retry
  every 5 minutes.
- A phone's setup over Bluetooth uses two more commands: `link-net online [SECS]` waits, by the clock and inside
  the trial's time, for an address on the interface in use (and stops early when wpa_supplicant sets the network
  aside: its retries starve Bluetooth, which shares the radio), and `link-net revert` ends a trial at once.
- **The setup access point** (`link-net ap start` / `ap stop`, [setup-from-a-phone.md](setup-from-a-phone.md#the-setup-access-point)):
  the chip's own AP interface `ap0` beside `wlan0`, a second `wpa_supplicant` in AP mode (open, channel 6, started
  without a scan: `ap_scan=2`) and `dnsmasq` (DHCP on 10.94.173.0/28, every name answered with 10.94.173.1; IPv6 off on `ap0` and a strict reverse-path check there), as
  its own user. `wpa_stop` stops only `wlan0`'s supplicant, so a test join leaves the access point running.
