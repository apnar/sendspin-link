# The boot chain

How an Echo Link boots sendspin-link: its bootloader unlocked, our kernel in its boot partition, Linux on userdata.

## The unlock (not part of this project)

The Link's boot ROM only starts an Amazon-signed preloader, and Amazon's lk only boots Amazon-signed boot images.
The unlock is R0rt1z2's **kamakiri for the Echo Link** (the BROM exploit by xyzz and chaosmaster, his TEE payload
with Ben Grisdale, and his kaeru), with its procedure in [his Echo Link thread on XDA Developers](https://xdaforums.com/t/unlock-root-twrp-unbrick-amazon-echo-link-2018-sapphire.4813682/).
[bboe's firebreak](https://github.com/bboe/firebreak), the installer R0rt1z2 has approved for it, downloads and runs it, and backs the
Link up and puts Fire OS back too ([install.md](install.md)); the thread is where the steps by hand, the revisions it
applies to and the help are. This project does not ship, wrap, repeat or automate any of it.

What an unlocked Link has, as far as this project is concerned:

- **lk boots unsigned images** from the active slot's boot partition (`boot_a`, or `boot_b`), with
  `androidboot.unlocked_kernel=true` on the command line. Fire OS's system partitions stay where they are, unused.
- **TWRP** is the recovery, and lives in the **`swdl`** partition (TWRP's `recovery`).
- **Fastboot** (kaeru's, unlocked): the action button at power-up ([hardware.md](hardware.md#the-action-button-at-power-up);
  firebreak's `fastboot` command from TWRP or Fire OS). From fastboot, `fastboot reboot recovery` starts TWRP. It has `flash`, `erase`, `getvar`, `reboot` and kaeru's `oem` commands
  (`fastboot oem help`), but **no `fastboot boot`**: a kernel is tried by flashing it (or with kexec from a running
  Link, [kernel.md](kernel.md)).
- Stock Fire OS can be put back: firebreak's `restore` (the backup, still unlocked) or `stock` (Fire OS 5411, locked
  again) ([install.md](install.md#undo)).

`fastboot getvar all` prints the unit's unlock and TU codes among the rest: device-unique values, best left out of
anything posted.

## The image in `boot_a`/`boot_b` (`kernel/`)

An Android boot image v0 laid out as lk wants it ([`kernel/mkboot.py`](../kernel/mkboot.py)): a header like the
stock boot image's (page size, addresses, command line slot), and the mainline kernel behind a MediaTek
512-byte `KERNEL` header (the gzip'd arm64 Image with the Link's DTB appended: lk loads it at 0x45000000, finds the
DTB in its last 1 MiB by its compatible, and decompresses the kernel to the header's kernel_addr, which must be
512 KiB aligned for lk and 2 MiB aligned for a modern arm64 kernel: 0x40200000, with at most 28 MiB before lk
itself at 0x41e00000). lk adds its own console, the memory node, the IDME node and its command line to the device
tree. Each slot holds 16 MiB; the image is about 8 MiB. The header's fields are the same on every Link's stock
image, so `mkboot.py` makes it itself (a dump of your own can stand in: `STOCK_BOOT`).

**The initramfs is built into the kernel** (`CONFIG_INITRAMFS_SOURCE`, [`kernel/mkfull.sh`](../kernel/mkfull.sh)):
lk's normal boot, the one that boots `boot_a`/`boot_b`, hands the kernel **no ramdisk** (no `linux,initrd-*` in
`/chosen`) and adds Android's `skip_initramfs`, `root=/dev/dm-0`, `init=/init` and a quoted `dm="..."` verity line. A mainline kernel ignores the
first, and with an initramfs of its own never looks at the root. The image's own ramdisk is an empty archive. The
kernel takes 16.4 MiB in memory with it, well within lk's 28 MiB.

The initramfs brings up the USB gadget (a root shell on its serial port in a debug image, and 10.217.46.2/30 on
its network), Ethernet, checks and mounts userdata, and switches to the running slot's Alpine root,
`/data/sendspin-link/system/root-a` or `root-b` ([linux.md](linux.md)). Its log goes to `/data/sendspin-link/system/init.log`,
and the Alpine root's 30-second health check to `/data/sendspin-link/system/boot-diag.txt`: both readable from TWRP when
nothing else answers (both hold the kernel command line, with the unit's serial number: keep them out of public
reports). When userdata does not mount there is no log on it: the kernel log then reaches only the USB serial shell
of a debug image.

## Two slots, and updates through them

The Link is an A/B device: two boot partitions (`boot_a`, `boot_b`) and, for each, a root of our own on userdata
(`/data/sendspin-link/system/root-a`, `root-b`).
Which slot boots is kept in the misc partition's boot control block (at 0x360: the magic `\0ABB`, then one byte a
slot: priority, tries left, "successful"). lk boots the slot with the higher priority; for a slot not marked
successful it takes a try at each boot, and when that try would leave none it boots the other slot instead (the
block still names the first, with no tries left: the initramfs then marks it not bootable). So 4 tries give 3
starts. (As seen on an unlocked Link: lk's own code reads as though its normal boot leaves the block alone.) The
initramfs of a good slot whose root is there also turns the other slot off while that slot has no root of its own
(a fresh install writes the image into both boot partitions and the root into one), so lk never falls back into a
slot that could only stay in the initramfs.

An update never writes the running slot ([settings.md](settings.md#updates), `link-update`, `link-slot`):

1. a release's system bundle (the boot image and a root with the player) goes into the other slot: its image into the
   other boot partition, read back, its root into the other root folder. Nothing of the unit's own is in a root:
   settings, identity, network settings and SSH keys (`/data/sendspin-link/config/ssh`) are on userdata and shared by
   both slots. An uploaded player instead makes the other slot a copy of the running one with
   that player in it;
2. that slot gets priority 15, 4 tries (3 starts) and not successful (the running slot keeps 14, still bootable), and
   the Link reboots into it;
3. the new version proves itself: the player marks the slot successful once it has run a minute with its parts up
   (the settings page, Home Assistant's API, the sound card, and the network when the install had it).

The slot being written is taken out of service first (not bootable, its version forgotten), so an install cut short
anywhere leaves the running slot the one to boot and offers nothing half-written.

Until then the way back is automatic: three crashes of the player, its parts still not up after 5 minutes, or a
player that never starts (link-boot's 10-minute deadline), and link-update marks the slot not bootable and reboots
into the other one; a start that never gets that far is caught
by lk, whose tries run out: a kernel that hangs, a root that does not come up. For that the initramfs leaves the
watchdog alone on a slot on trial, and the kernel stops feeding it 120 s after boot unless the root has opened it
(`CONFIG_WATCHDOG_OPEN_TIMEOUT`), so a stuck start resets and spends its next try. The old slot stays as it was:
*Go back* boots it whenever it is wanted.

Settings, the player's state and the network settings are on userdata outside both roots, and shared.

## The Ethernet MAC

lk passes Amazon's factory Ethernet MAC (IDME `eth_mac_addr`) on the command line, and it is **the same on every
Link** seen (two): two Links on one network took one DHCP reservation, one name and one Home Assistant device. The
initramfs therefore gives `eth0` the unit's own Wi-Fi MAC (IDME `mac_addr`, which differs per unit) with the
locally administered bit set and 0x40 flipped: unique, stable, and neither the Wi-Fi interface's address nor the
setup access point's (the Wi-Fi driver gives `ap0` the Wi-Fi MAC with the locally administered bit alone). The default host name
(`echo-link-` and the last three bytes) then matches the Wi-Fi MAC's. Bluetooth has the same story: the chip's
address is a placeholder, and the daemon sets the unit's own from IDME `bt_mac_addr` ([findings.md](findings.md)).

## Reboots

A reboot (`reboot`, the settings page, Home Assistant), a power cut, a hardware reset and the watchdog all go
through the bootloader, which boots the active slot's image: on Ethernet the Link answers again in about 15 s.

## Recovery

- A new version that does not come up goes back to the old slot by itself (above). Otherwise: fastboot (the button
  at power-up, above), then `fastboot flash boot_a` (and `boot_b`) with a working image. The bootloader comes before
  `boot_a`, so this always works.
- What happened on a boot that did not reach the network: `fastboot reboot recovery`, then from TWRP
  `adb shell cat /data/sendspin-link/system/init.log` (and `boot-diag.txt`).
- Back to Fire OS: firebreak's `restore` or `stock`, from fastboot ([install.md](install.md#undo)). Both write
  both slots and mark them as Fire OS wants.
- Keep a backup of the unit's own partitions (`firebreak backup`, install.md's step 1) before changing anything.
