# Installing

Read this whole page and [boot-chain.md](boot-chain.md) first. This is a development project, not a product: it
was brought up on two Echo Links, and every step assumes you can recover from a mistake on your own.

## What you need

- An **Echo Link** (2018, `sapphire`): not the Echo Link Amp (the unlock is not for it) and not the Echo Sub
  ([hardware.md](hardware.md#which-devices)).
- **Its case open**, to reach the micro-USB inside: [disassembly.md](disassembly.md) shows how: T8 and
  T10 Torx drivers and a few minutes. It can be closed again once Linux runs: updates go over the network.
- **Its own power adapter**, plugged in throughout: the micro-USB carries no power, only data.
- **A micro-USB cable that carries data** (not a charge-only one) to a **Linux computer** with `adb`, `fastboot`
  and [uv](https://docs.astral.sh/uv/), for [firebreak](https://github.com/bboe/firebreak) 1.14.0 or later
  ([its install section](https://github.com/bboe/firebreak#install) has them for each system; this project's
  steps were run from Linux).
- **Ethernet** for the first boot, or a phone for the setup without a network once Linux runs (below).
- The Link's **bootloader unlock**: R0rt1z2's kamakiri for the Echo Link, which bboe's firebreak downloads and runs
  (the one installer R0rt1z2 has approved for it). Neither is part of this project. [R0rt1z2's Echo Link thread on
  XDA Developers](https://xdaforums.com/t/unlock-root-twrp-unbrick-amazon-echo-link-2018-sapphire.4813682/) has the unlock itself, the steps by hand, the revisions it
  applies to and the help.
- This project's files for the Link, from a [release](https://github.com/apnar/sendspin-link/releases):
  `sendspin-link-boot.img` (the boot image) and `sendspin-link-rootfs.tar.gz` (the Linux root with the player),
  checked against the release's `SHA256SUMS`. Or your own build: [Building it yourself](#building-it-yourself).
- [Music Assistant](https://www.music-assistant.io/) 2.10.9 or later with its Sendspin player provider, and its
  *Sendspin Source* plugin for the line input.
- Optionally [Home Assistant](https://www.home-assistant.io/) 2026.11 or later: with it, the Link is a device
  with its settings as entities, and Music Assistant pairs with it by itself.

## 1. Unlock and back up

Keep a stock Link off the network (no Wi-Fi set up, no Ethernet cable) until it is unlocked: Amazon can update it to
a build the unlock does not know. Then:

```sh
uvx firebreak@latest backup
```

firebreak finds the Link on USB and, since it is locked, asks before it unlocks it. It says when to hold the action
button as the power goes in (that reaches the Link's boot ROM), runs kamakiri for the Echo Link, starts TWRP and
copies the Link's whole eMMC into a new folder (keep it: `uvx firebreak@latest restore <folder>` puts every byte
back, as unlocked). About 10 minutes in all, most of it the backup. The Link ends up unlocked and in TWRP (a
recovery system), with fastboot (the bootloader's flashing mode) a command away, and with Fire OS still on its
system partitions, which is all this project needs from it. **Keep the backup private**: it holds the Link's
serial number, its unique keys and, for a Link that was set up, its Amazon registration and Wi-Fi password.
[firebreak's README](https://github.com/bboe/firebreak) has its other commands; the thread has the unlock itself.

## 2. Get the files

```sh
U=https://github.com/apnar/sendspin-link/releases/latest/download
#  (one particular release instead: U=https://github.com/apnar/sendspin-link/releases/download/<tag>, the tag from
#   the releases page)
for f in sendspin-link-boot.img sendspin-link-rootfs.tar.gz SHA256SUMS; do curl -fLO "$U/$f"; done
sha256sum -c --ignore-missing SHA256SUMS          # both files: OK
```

Optionally check the release's signature first: [Checking a release's signature](#checking-a-releases-signature).

## 3. Write the boot image

Put the Link into fastboot. Step 1 left it in TWRP, so:

```sh
uvx firebreak@latest fastboot         # from TWRP (or Fire OS); "adb reboot bootloader" from TWRP works too
fastboot devices                      # the Link is listed
fastboot getvar current-slot          # a, as a rule: the slot whose root step 4 fills
fastboot flash boot_a sendspin-link-boot.img
fastboot flash boot_b sendspin-link-boot.img
```

By hand instead: pull the power, plug it in again, press the action button (the round button on the back panel,
beside the jacks) about 1 s later and hold it about 5 s.
Held from the very start, the Link lands in its boot ROM instead (dark, on USB only): pull the power and try again.

The image goes into both slots. At its first good boot the initramfs turns the other slot off while that slot has
no root of its own, so lk never falls back into it; the first update fills it. Fire OS's system partitions stay as
they are, unused (link-net copies the Wi-Fi firmware from one: below).

## 4. The Linux root, from TWRP

The root goes on userdata, into the folder of the slot that boots: `/data/sendspin-link/system/root-<slot>`, with
`<slot>` the `current-slot` above. TWRP writes it. Run the lines one at a time and **stop at the first that fails**
(a Link rebooted without a working root can only be put right from TWRP again):

```sh
S=$(fastboot getvar current-slot 2>&1 | sed -n 's/^current-slot: *//p'); echo "slot $S"   # a or b
fastboot reboot recovery && adb wait-for-recovery
D=/data/sendspin-link
adb shell "grep -q ' /data ' /proc/mounts || mount /data; grep -q ' /data ' /proc/mounts" && echo "userdata mounted"
                                                      # must print "userdata mounted": stop if it does not
adb shell "mkdir -p $D/system $D/config/ssh"
adb push sendspin-link-rootfs.tar.gz $D/system/
[ "$(adb shell sha256sum $D/system/sendspin-link-rootfs.tar.gz | cut -d' ' -f1)" = \
  "$(grep rootfs.tar.gz SHA256SUMS | cut -d' ' -f1)" ] && echo "copied intact"   # must print "copied intact"
                                    # (your own build has no SHA256SUMS: compare with sha256sum of your file)
adb shell "cd $D/system && rm -rf root-$S root-$S.new && mkdir root-$S.new && cd root-$S.new &&
           gzip -dc ../sendspin-link-rootfs.tar.gz | tar -xf - && cd .. && mv root-$S.new root-$S &&
           rm sendspin-link-rootfs.tar.gz && sync"
adb shell "ls -l $D/system/root-$S/bin/busybox $D/system/root-$S/usr/local/bin/sendspin-link"   # both there
# optional, SSH from the first boot: your public key into the Link's own key file (ssh-keygen -t ed25519 makes one;
# the settings page's System: SSH keys edits the same file, so this can also wait until the page is up)
adb push ~/.ssh/id_ed25519.pub $D/config/ssh/authorized_keys
adb shell "chmod 700 $D/config/ssh; chmod 600 $D/config/ssh/authorized_keys; sync"
adb reboot
```

Optionally also `/data/sendspin-link/config/network.conf` for a static address from the first boot
([settings.md](settings.md)); everything else can be set on the settings page afterwards.

Without a working root the boot image's initramfs stays put after mounting userdata (fed by the watchdog, asking
for DHCP on Ethernet, nothing else running): fastboot (the button, as in step 3), `fastboot reboot recovery` and
step 4 again. Its log, `/data/sendspin-link/system/init.log`, is
readable from TWRP (`adb shell cat ...`); its `eth0 up` line has the Ethernet MAC, whose last three bytes name the
Link (below).

## 5. Linux

The action button pulses blue while the kernel starts; the knob's ring shows "ready", then two pulses when Music
Assistant connects (all the lights: the README's *The lights*). Then open its settings page:

```
http://echo-link-xxxxxx.local/
```

`xxxxxx` is the last six hex digits of the Link's Ethernet MAC ([boot-chain.md](boot-chain.md#the-ethernet-mac)),
so every Link has its own name, also its device name in Home Assistant. Or use the address your router gave it:
it is in the router's list of DHCP clients and among Home Assistant's discovered devices, or from TWRP in
`init.log` (above). The banner at the top of the page says it has no password yet: set one under *System* if the
network is not yours alone. With the key from step 4, SSH works too:
`ssh root@echo-link-xxxxxx.local 'tail /data/sendspin-link/log'`.

Then add it in Home Assistant (Settings, Devices & services: it is offered as a discovered ESPHome device); Music
Assistant pairs with the player through Home Assistant by itself ([home-assistant.md](home-assistant.md)). Without
Home Assistant, pair it by hand ([daemon.md](daemon.md#pairing-with-music-assistant)).

If it does not show up:

- The lights say how far it got (the README's *The lights*): no blue pulse at all means the boot image did not
  start (step 3 again).
- From TWRP (fastboot with the button, as in step 3, then `fastboot reboot recovery`), `adb shell cat /data/sendspin-link/system/init.log` and `boot-diag.txt`
  in the same folder say what the boot did.
- Over the USB cable, network or not: the Link appears as a USB network interface on the computer; give that
  interface `10.217.46.1/30` (`sudo ip addr add 10.217.46.1/30 dev <it>; sudo ip link set <it> up`, the name
  from `ip link`). Then the settings page answers at `http://10.217.46.2/`, and `ssh root@10.217.46.2` works with
  the key from step 4.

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
# <link>: its address, or 10.217.46.2 over the USB cable (above) when it has no network yet
ssh root@<link> mkdir -p /data/sendspin-link/system/wifi/firmware
scp -O wifi-fw/*7668* wifi-fw/*76x8* wifi-fw/wifi.cfg root@<link>:/data/sendspin-link/system/wifi/firmware/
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
  the player), or a file: a system bundle (`tools/make-bundle.sh` makes one from your own
  build) or a player binary (the other slot then becomes a copy of this one with it)
  ([settings.md](settings.md#updates)).
- Over SSH: `link-update stage <file>`, then `reboot`.
- A player alone onto a root that is too old for it is refused (`sendspin-link -V`: `needs-root=N`, against the
  root's `/etc/sendspin-link/root`): install a system bundle, which brings its root.
- To try a kernel without writing it, `kernel/dev/kexec-into.sh`.

## Checking a release's signature

Each release's `SHA256SUMS` lists all of its files, and `SHA256SUMS.minisig` is its signature with the project's
release key (key ID `207B12FE452256F8`; the cold one is `A9EDB0A3E54BEEA9`), made offline once the release is built
([releasing.md](releasing.md)); a Link checks the same before it installs an update. With
[minisign](https://jedisct1.github.io/minisign/) and `keys/release-1.pub` from this repository:

```sh
curl -fLO "$U/SHA256SUMS.minisig"
minisign -V -H -p keys/release-1.pub -m SHA256SUMS   # "Trusted comment: sendspin-link <the release's tag>"
sha256sum -c --ignore-missing SHA256SUMS
```

## Building it yourself

The same files, from source ([kernel.md](kernel.md), [linux.md](linux.md)):

```sh
git submodule update --init

# the kernel and its boot image -> kernel/out/boot-mainline-full.img (DEBUG=0: no root shell on the USB serial
# port, as a release's; without it the image has that bring-up aid: docs/linux.md)
kernel/fetch.sh && kernel/build.sh && DEBUG=0 kernel/mkfull.sh

# the daemon and the Linux root -> linux/out/rootfs.tar
ZIG=/path/to/zig cmake -S . -B build-link -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-link.cmake -DSL_TARGET=link \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
ZIG=/path/to/zig cmake --build build-link
sudo linux/build-rootfs.sh
gzip -9 -n < linux/out/rootfs.tar > sendspin-link-rootfs.tar.gz
cp kernel/out/boot-mainline-full.img sendspin-link-boot.img
```

Needs: zig 0.13 and CMake (the daemon); `aarch64-linux-gnu-gcc`, a host `gcc`, make, flex, bison, bc, `patch`,
libssl-dev (the kernel; `fetch.sh` assumes an x86_64 host); `openssl`, `curl`, `xz`, Python 3.
`tools/make-bundle.sh` makes a system bundle from the two, for the settings page's update (it runs the root's ARM
player to read its version: `qemu-arm` on an x86 host, or give it `VERSION=`).

## Undo

Fire OS goes back with firebreak, from fastboot (the action button at power-up, as in step 3), since a Link
running Linux has no adb for it to find:

- `uvx firebreak@latest restore <folder>` puts back exactly what step 1 copied: Fire OS as it was, still unlocked.
- `uvx firebreak@latest stock` installs Amazon's Fire OS 5411 in both slots and erases the Link, `/data/sendspin-link`
  with it, and locks it again (firebreak unlocks it again from its boot ROM).
