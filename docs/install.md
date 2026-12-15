# Installing

Read this whole page and [boot-chain.md](boot-chain.md) first. This is a development project, not a product: it
was brought up on one Echo Link, and every step assumes you can recover from a mistake on your own.

## What you need

- An Echo Link on Fire OS `NS6564` (the August 2024 build; the tools check the preloader and lk they patch), with
  its case open to reach the internal micro-USB, and Ethernet for the first boot (or a phone for the setup from a
  phone, once Linux runs: below).
- A Linux computer next to it (the *tether host*), connected to that micro-USB, that runs a BROM exploit **on every
  cold boot** (this project does not provide one; see boot-chain.md, step 1).
- A full backup of the Link's eMMC before you write anything.
- To build:
  - Python 3 with `keystone-engine` (and `capstone` to look at the result).
  - zig 0.13 and CMake (the daemon).
  - `aarch64-linux-gnu-gcc`, make, flex, bison, bc, libssl-dev (the kernel; `fetch.sh` assumes an x86_64 host).
  - `openssl`, `curl`, `xz`.
- [Music Assistant](https://www.music-assistant.io/) 2.10.9 or later with its Sendspin player provider, and its
  *Sendspin Source* plugin for the line input.

## 1. Back up

Through BROM, read the `boot0` hardware partition (at least its first 2 MiB), the GPT, and every partition except
`system_a/b` and `userdata`. Keep `boot0`, `lk_a`/`lk_b` and the `boot` partition of the slot your Link runs: the
next steps take their inputs from them.

## 2. Build

```sh
git submodule update --init

# the boot chain's RAM patches (applied by the BROM step at every boot)
python3 boot/patch_preloader.py backup/boot0.bin backup/lk_a.bin,backup/lk_b.bin preloader-patched.bin
python3 boot/build_tramp.py tramp.bin

# the kernel and its boot image (docs/kernel.md)
kernel/fetch.sh
kernel/build.sh
STOCK_BOOT=backup/boot_b.bin kernel/mkfull.sh            # -> kernel/out/boot-mainline-full.img
#   (with the bring-up aids, which step 4 needs: a root shell on the USB serial port, logs into swdl;
#    DEBUG=0 leaves them out, for an image to keep once the Link runs: docs/linux.md)

# the daemon and the Linux root (docs/linux.md)
ZIG=/path/to/zig cmake -S . -B build-link -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-link.cmake -DSL_TARGET=link \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
ZIG=/path/to/zig cmake --build build-link          # -> build-link/sendspin-link (+ .stripped)
sudo SSH_KEY=~/.ssh/id_ed25519.pub linux/build-rootfs.sh            # -> linux/out/rootfs.tar
```

## 3. Write the boot image to `swdl`

Put the Link into BROM (both cables out, hold the action button, power up) and keep holding the button about
10 s. With your BROM tool, load `preloader-patched.bin` to 0x200D00 and `tramp.bin` to 0x100D00 and jump to
0x100D00. lk stops in fastboot, unlocked:

```sh
fastboot getvar unlock_status        # unlock_status: true
fastboot flash swdl kernel/out/boot-mainline-full.img
```

## 4. First boot and the Linux root

The Linux root goes on userdata (`/data/sendspin-linux/root`). Without one, the boot image's initramfs stays put
after mounting userdata, with a root shell on the USB gadget's serial port (the tether host's `/dev/ttyACM*`) and
the USB network at 10.217.46.2.

1. BROM again, a short button hold (~1 s), the same load and jump. The Link boots the kernel from `swdl`.
2. On the tether host, give the USB network interface (`enx...`, the Link's gadget) 10.217.46.1/30
   (`kernel/dev/watch-mainline.sh` does this and captures the console), and serve the root:
   `cd linux/out && python3 -m http.server 8000`.
3. On the Link's console (e.g. `picocom -b 115200 /dev/ttyACM0`):
   ```sh
   mkdir -p /data/sendspin-linux/root
   wget -O - http://10.217.46.1:8000/rootfs.tar | tar -x -C /data/sendspin-linux/root
   sync
   ```
4. Optionally put `/data/sendspin-linux/network.conf` in place for a static address from the first boot;
   everything else can be set on the settings page afterwards ([settings.md](settings.md)).

(This path was used for the first kernel boots, with the root already present; the download step itself has not
been run end to end on a fresh unit.)

## 5. Boot Linux

A cold boot again (BROM, short hold). The action button pulses blue while the kernel starts; the knob's ring shows
"ready", then two pulses when Music Assistant connects (all the lights: the README's *The lights*). Then:

```sh
ssh root@echo-link-xxxxxx.local 'tail /data/local/sendspin-link/log'
```

(`xxxxxx`: the last six hex digits of the Link's Ethernet MAC, as the router's client list shows it; the same name is
the device's in Home Assistant. Every Link's default differs, so two need no renaming.)

Then add it in Home Assistant (Settings, Devices & services: it is offered as a discovered ESPHome device); Music
Assistant pairs with the player through Home Assistant by itself ([home-assistant.md](home-assistant.md)). Without
Home Assistant, pair it by hand ([daemon.md](daemon.md), "Pairing").

Wi-Fi needs Amazon's MT7668 firmware: link-net copies it once from Fire OS's system partition, which stays on the
Link, the first time Wi-Fi is used. Bluetooth (only for the setup from a phone) uses one of the same files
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

A software reboot (`reboot`, the settings page) restarts through kexec, straight back into Linux. After a power
cut: both cables out, hold the button, power up, release after ~1 s, run your BROM step. A boot without it is
stock Fire OS, untouched.

## Updating

- The player: the settings page's *Updates* (a release from GitHub, or a binary file), on trial with the previous
  version kept ([settings.md](settings.md#updates)). Over SSH: `link-update stage <file>`, then `killall
  sendspin-link` (the same trial), or copy it to `/usr/local/bin/sendspin-link` by hand (no trial).
- The root's scripts: copy them over SSH (each to a new name, then `mv` into place: a running shell reads its
  script as it goes, and a file overwritten in place under it misbehaves), or rebuild `rootfs.tar`. Update the root
  **before** a player that needs it: a player says which root level it needs (`sendspin-link -V`: `needs-root=N`),
  the root its own in `/etc/sendspin-link/root`, and `link-update` refuses a player that needs more (the page's
  *Updates* show both).
- The kernel: write a new boot image to `swdl` from the running system (a `DEBUG=0` image once you no longer need
  the USB serial shell)
  (`dd if=boot-mainline-full.img of=/dev/mmcblk0p<swdl> conv=fsync`, swdl found by its `PARTNAME` in
  `/sys/class/block/*/uevent`), then `reboot`. To try a kernel without writing it, `kernel/dev/kexec-into.sh`.

## Undo

Erase `swdl` (`fastboot erase swdl`, or zeroes from the running system) and remove `/data/sendspin-linux` and
`/data/local/sendspin-link`. The bootloaders and the system partitions are never changed.
