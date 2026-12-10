# Installing

Read this whole page and [boot-chain.md](boot-chain.md) first. This is a development project, not a product: it
was brought up on one Echo Link, and every step assumes you can recover from a mistake on your own.

## What you need

- An Echo Link on Fire OS `NS6564` (the August 2024 build; the tools check the preloader and lk they patch), with
  its case open to reach the internal micro-USB, and Ethernet for the first boot.
- A Linux computer next to it (the *tether host*), connected to that micro-USB, that runs a BROM exploit **on every
  cold boot** (this project does not provide one; see boot-chain.md, step 1).
- A full backup of the Link's eMMC before you write anything.
- To build:
  - Python 3 with `keystone-engine` (and `capstone` to look at the result).
  - zig 0.13 and CMake (the daemon).
  - `aarch64-linux-gnu-gcc`, make, flex, bison, bc, libssl-dev (the kernel).
  - `openssl`, `curl`, `xz`.
- [Music Assistant](https://www.music-assistant.io/) 2.10 or later with its Sendspin player provider, and its
  *Sendspin Source* plugin for the line input.

## 1. Back up

Through BROM, read the `boot0` hardware partition (at least its first 2 MiB), the GPT, and every partition except
`system_a/b` and `userdata`. Keep `boot0`, `lk_a`/`lk_b` and the `boot` partition of the slot your Link runs: the
next steps take their inputs from them.

## 2. Build

```sh
git submodule update --init

# the boot chain's RAM patches (applied by the BROM step at every boot)
python3 boot/patch_preloader.py backup/boot0.bin backup/lk_b.bin out/preloader-patched.bin
python3 boot/build_tramp.py out/tramp.bin

# the kernel and its boot image (docs/kernel.md)
kernel/fetch.sh
kernel/build.sh
STOCK_BOOT=backup/boot_b.bin kernel/mkfull.sh            # -> kernel/out/boot-mainline-full.img

# the daemon and the Linux root (docs/linux.md)
ZIG=/path/to/zig cmake -S . -B build-link -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-link.cmake -DSL_TARGET=link \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
ZIG=/path/to/zig cmake --build build-link
$ZIG objcopy --strip-all build-link/sendspin-link build-link/sendspin-link.stripped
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
the USB network at 192.168.7.2.

1. BROM again, a short button hold (~1 s), the same load and jump. The Link boots the kernel from `swdl`.
2. On the tether host, give the USB network interface (`enx...`, the Link's gadget) 192.168.7.1/24
   (`kernel/watch-mainline.sh` does this and captures the console), and serve the root:
   `cd linux/out && python3 -m http.server 8000`.
3. On the Link's console (e.g. `picocom -b 115200 /dev/ttyACM0`):
   ```sh
   mkdir -p /data/sendspin-linux/root
   wget -O - http://192.168.7.1:8000/rootfs.tar | tar -x -C /data/sendspin-linux/root
   sync
   ```
4. Optionally put `/data/sendspin-linux/network.conf` in place for a static address from the first boot;
   everything else can be set on the settings page afterwards ([settings.md](settings.md)).

(This path was used for the first kernel boots, with the root already present; the download step itself has not
been run end to end on a fresh unit.)

## 5. Boot Linux

A cold boot again (BROM, short hold). The action button pulses blue while the kernel starts; the knob's ring shows
"ready", then two pulses when Music Assistant connects. Then:

```sh
ssh root@echo-link.local 'tail /data/local/sendspin-link/log'
```

Then add it in Home Assistant (Settings, Devices & services: it is offered as a discovered ESPHome device); Music
Assistant pairs with the player through Home Assistant by itself ([home-assistant.md](home-assistant.md)). Without
Home Assistant, pair it by hand ([daemon.md](daemon.md), "Pairing").

Wi-Fi needs Amazon's MT7668 firmware: link-net copies it once from Fire OS's system partition, which stays on the
Link, the first time Wi-Fi is used.

## Every boot after

A software reboot (`reboot`, the settings page) restarts through kexec, straight back into Linux. After a power
cut: both cables out, hold the button, power up, release after ~1 s, run your BROM step. A boot without it is
stock Fire OS, untouched.

## Updating

- The daemon or the root's scripts: copy them over SSH (the daemon is `/usr/local/bin/sendspin-link`; init
  restarts it), or rebuild `rootfs.tar`.
- The kernel: write a new boot image to `swdl` from the running system
  (`dd if=boot-mainline-full.img of=/dev/mmcblk0p<swdl> conv=fsync`, swdl found by its `PARTNAME` in
  `/sys/class/block/*/uevent`), then `reboot`. To try a kernel without writing it, `kernel/kexec-into.sh`.

## Undo

Erase `swdl` (`fastboot erase swdl`, or zeroes from the running system) and remove `/data/sendspin-linux` and
`/data/local/sendspin-link`. The bootloaders and the system partitions are never changed.
