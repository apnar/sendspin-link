# Installing

Read this whole page and [boot-chain.md](boot-chain.md) first. This is a development project, not a product: it
was brought up on two Echo Links, and every step assumes you can recover from a mistake on your own.

## What you need

- An Echo Link with its case open to reach the internal micro-USB, and Ethernet for the first boot (or a phone for
  the setup from a phone, once Linux runs: below).
- A Linux computer connected to that micro-USB.
- The Link's **bootloader unlock**: R0rt1z2's kamakiri for the Echo Link, from his Echo Link thread on XDA
  Developers (the link follows once it is published). It is not part of this project; the thread has the files, the
  steps, the revisions it applies to and the help.
- To build:
  - zig 0.13 and CMake (the daemon).
  - `aarch64-linux-gnu-gcc`, make, flex, bison, bc, libssl-dev (the kernel; `fetch.sh` assumes an x86_64 host).
  - `openssl`, `curl`, `xz`, Python 3.
  - `fastboot` and `adb`.
- [Music Assistant](https://www.music-assistant.io/) 2.10.9 or later with its Sendspin player provider, and its
  *Sendspin Source* plugin for the line input.

## 1. Unlock

Follow the thread, by hand, to the end: the Link ends up with an unlocked bootloader, fastboot and TWRP. Back it up
first, as the thread says.

## 2. Build

```sh
git submodule update --init

# the kernel and its boot image (docs/kernel.md)
kernel/fetch.sh
kernel/build.sh
kernel/mkfull.sh                                         # -> kernel/out/boot-mainline-full.img
#   (with the bring-up aid step 4 needs, a root shell on the USB serial port; DEBUG=0 leaves it out, for an
#    image to keep once the Link runs: docs/linux.md)

# the daemon and the Linux root (docs/linux.md)
ZIG=/path/to/zig cmake -S . -B build-link -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-link.cmake -DSL_TARGET=link \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
ZIG=/path/to/zig cmake --build build-link          # -> build-link/sendspin-link (+ .stripped)
sudo linux/build-rootfs.sh                                          # -> linux/out/rootfs.tar
```

## 3. Write the boot image

From TWRP, `adb reboot bootloader` (or fastboot as the thread describes), then:

```sh
fastboot getvar current-slot          # a, as a rule
fastboot flash boot_a kernel/out/boot-mainline-full.img
fastboot flash boot_b kernel/out/boot-mainline-full.img
```

The image goes into both slots, so it does not matter which one the bootloader picks. Fire OS's system partitions
stay as they are, unused (link-net copies the Wi-Fi firmware from one: below).

## 4. First boot and the Linux root

The Linux root goes on userdata (`/data/sendspin-linux/root`, which the next boot makes the running slot's,
`root-a`). Without one, the boot image's initramfs stays put
after mounting userdata, with a root shell on the USB gadget's serial port (`/dev/ttyACM*` on the computer) and the
USB network at 10.217.46.2.

1. `fastboot reboot`. The Link boots the kernel from its boot partition and shows up as a USB gadget (`0525:a4aa`).
2. On the computer, give the gadget's network interface (`usb0` or `enx...`) 10.217.46.1/30. Where
   NetworkManager runs, give it a profile of its own, or it keeps asking for DHCP and drops the address:
   `nmcli con add type ethernet ifname usb0 con-name echo-link-usb ipv4.method manual ipv4.addresses 10.217.46.1/30 ipv4.never-default yes`.
   (`kernel/dev/watch-mainline.sh` sets the address and captures the console instead.) Then serve the root:
   `cd linux/out && python3 -m http.server 8000 --bind 10.217.46.1`.
3. On the Link's console (e.g. `picocom -b 115200 /dev/ttyACM0`):
   ```sh
   mkdir -p /data/sendspin-linux/root
   wget -O - http://10.217.46.1:8000/rootfs.tar | tar -x -C /data/sendspin-linux/root
   sync
   ```
4. For SSH from the first boot, your public key into the Link's own key file (the only place SSH keys live; the
   settings page's *System: SSH keys* edits the same file, so this can also wait until the page is up):
   ```sh
   mkdir -p /data/sendspin-linux/ssh && chmod 700 /data/sendspin-linux/ssh
   wget -O /data/sendspin-linux/ssh/authorized_keys http://10.217.46.1:8000/id_ed25519.pub   # (copied next to rootfs.tar)
   chmod 600 /data/sendspin-linux/ssh/authorized_keys
   ```
   Optionally also `/data/sendspin-linux/network.conf` for a static address from the first boot; everything else
   can be set on the settings page afterwards ([settings.md](settings.md)).
5. `cat /sys/class/net/eth0/address` shows the MAC the Link will have on Ethernet (its last three bytes name it:
   below), then `reboot -f` on the console.

(Run end to end on a fresh, unlocked Link on 2026-12-18.)

## 5. Linux

The action button pulses blue while the kernel starts; the knob's ring shows "ready", then two pulses when Music
Assistant connects (all the lights: the README's *The lights*). Then:

```sh
ssh root@echo-link-xxxxxx.local 'tail /data/local/sendspin-link/log'
```

(`xxxxxx`: the last six hex digits of the Link's Wi-Fi MAC, which its Ethernet MAC is made from
([boot-chain.md](boot-chain.md#the-ethernet-mac)); the same name is the device's in Home Assistant. Every Link's
default differs, so two need no renaming.)

Then add it in Home Assistant (Settings, Devices & services: it is offered as a discovered ESPHome device); Music
Assistant pairs with the player through Home Assistant by itself ([home-assistant.md](home-assistant.md)). Without
Home Assistant, pair it by hand ([daemon.md](daemon.md), "Pairing").

Wi-Fi needs Amazon's MT7668 firmware: link-net copies it once from Fire OS's system partition, which stays on the
Link, the first time Wi-Fi is used. Bluetooth (the setup from a phone, Bluetooth audio) uses one of the same files
(`mt7668_patch_e2_hdr.bin`); `link-bt` has link-net copy them first if they are not there yet.

**Without Ethernet**: once Linux runs, a Link with no network offers its setup after 20 s, two ways
([setup-from-a-phone.md](setup-from-a-phone.md)): over Bluetooth, where the Home Assistant app puts it on your
Wi-Fi, and as an open Wi-Fi network, "Echo Link Setup *xxxx*", whose page (`http://10.94.173.1/`, or the phone's
"Sign in to the network") joins yours. The firmware must be reachable for either (the system partition, or the
files below).

### The Wi-Fi firmware from Amazon's update file instead

Where the system partition cannot be read (erased, damaged, or you want the files ready beforehand), take them
from Amazon's own update for the Link. Every full Fire OS update for it carries the same files; the one this
project was built against is Fire OS 6.5.6.4 (`NS6564`, build 10705249156), on Amazon's download server as
[FTVDB](https://ftvdb.com/echo/firmware/com.amazon.sapphire.android.os/) lists it:

```sh
curl -fLO https://d1s31zyz7dcc2d.cloudfront.net/2024/8/24/0b1471f8-0398-4f58-8ccc-599eccf00594/update-kindle-sapphire-NS6564_user_5411_0010705249156.bin
md5sum update-kindle-sapphire-NS6564_user_5411_0010705249156.bin    # a1c2ae55fb83fd72c34b9eb3f7fe8f26 (341 MB)
python3 tools/wifi-firmware.py update-kindle-sapphire-NS6564_user_5411_0010705249156.bin wifi-fw/   # needs debugfs
ssh root@<link> mkdir -p /data/sendspin-linux/wifi/firmware
scp -O wifi-fw/*7668* wifi-fw/*76x8* wifi-fw/wifi.cfg root@<link>:/data/sendspin-linux/wifi/firmware/
```

`tools/wifi-firmware.py` rebuilds the system partition from the update's payload, checks it against the hashes the
update carries (the payload's, each block's, the partition's), and copies out the six files link-net would have
copied (`WIFI_RAM_CODE_MT7668.bin`, `WIFI_RAM_CODE2_SDIO_MT7668.bin`, `mt7668_patch_e2_hdr.bin`,
`EEPROM_MT7668.bin`, `TxPwrLimit_MT76x8.dat`, `wifi.cfg`). They are byte for byte what a Link copies from its own
system partition. With the files in place, link-net uses them and never looks for the system partition. They are
Amazon's and MediaTek's: keep them to your own Link.

## Every boot after

The Link boots Linux by itself after a power cut, a reset or the watchdog, and after a reboot (`reboot`, the
settings page): on Ethernet it answers in about 15 s (DHCP on an unplugged cable adds 30 s).

## Updating

Everything goes through the Link's two slots ([boot-chain.md](boot-chain.md#two-slots-and-updates-through-them)):
the update is written into the slot that does not run, the Link reboots into it on trial, and goes back to the old
one by itself if it does not come up.

- From the settings page's *Updates*: the latest release from GitHub (its system bundle: the boot image, the root and
  the player), or a file: a system bundle (`tools/make-bundle.sh` makes one from your own build) or a player binary
  (the other slot then becomes a copy of this one with it) ([settings.md](settings.md#updates)).
- Over SSH: `link-update stage <file>`, then `reboot`.
- A player alone onto a root that is too old for it is refused (`sendspin-link -V`: `needs-root=N`, against the
  root's `/etc/sendspin-link/root`): install a system bundle, which brings its root.
- To try a kernel without writing it, `kernel/dev/kexec-into.sh`.

**A Link installed before the slots** (before 2026-12-18) has no `link-slot` yet and one root. Once by hand: copy the
new root's `/usr/local/bin` scripts and `/etc/sendspin-link/root` into it (each to a new name, then `mv`: a running
shell reads its script as it goes), then the new player, write the new image to the running slot's boot partition
(found by its `PARTNAME` in `/sys/class/block/*/uevent`; read it back), and `reboot`. The initramfs then makes the
root that slot's, and the Ethernet MAC changes once (a new DHCP lease, a new device in Home Assistant). From then on,
updates go through the slots.

## Undo

Fire OS goes back through TWRP with Amazon's update, as the unlock's thread describes (it writes both slots); then
remove `/data/sendspin-linux` and `/data/local/sendspin-link` (a data wipe in TWRP does it).
