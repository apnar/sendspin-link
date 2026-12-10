# Installing

Read this whole page and [boot-chain.md](boot-chain.md) first. This is a development project, not a product: it
was brought up on one Echo Link, and every step assumes you can recover from a mistake on your own.

## What you need

- An Echo Link on Fire OS `NS6564` (the August 2024 build; the tools check the preloader and lk they patch), with
  its case open to reach the internal micro-USB, and Ethernet.
- A Linux computer next to it, connected to that micro-USB, that will run a BROM exploit **on every boot** (this
  project does not provide one; see boot-chain.md, step 1).
- A full backup of the Link's eMMC before you write anything.
- To build: Python 3 with `keystone-engine` (and `capstone` to look at the result), the Android NDK r21e (stage0)
  and r27c (the Fire OS build of the daemon, optional), zig 0.13 (the Linux build), CMake, `openssl`, `curl`.
- [Music Assistant](https://www.music-assistant.io/) 2.10 or later with its Sendspin player provider, and its
  *Sendspin Source* plugin for the line input.

## 1. Back up

Through BROM, read the `boot0` hardware partition (at least its first 2 MiB), the GPT, and every partition except
`system_a/b` and `userdata`. Keep `boot0`, `lk_a`/`lk_b` and the `boot` partition of the slot your Link runs
(`boot_b` on the unit this was developed on): the next steps take their inputs from them.

## 2. Build the boot pieces

```sh
python3 boot/patch_preloader.py backup/boot0.bin backup/lk_b.bin out/preloader-patched.bin
python3 boot/build_tramp.py out/tramp.bin

# stage0, static, NDK r21e (r27c's bionic aborts a static PID 1)
$NDK_R21E/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi24-clang -static -Os -Wall \
    -o out/init boot/stage0/init.c
llvm-strip out/init

python3 boot/stage0/build_bootimg.py --stock backup/boot_b.bin --init out/init --out out/swdl.img
#   for a useful Fire OS rescue mode also: --adbd <userdebug adbd> --sepolicy <patched /sepolicy>
#   --android-daemon build-android/sendspin-link.stripped --marker
```

The two rescue-mode extras, if you want root adb in Fire OS:

- **adbd**: a userdebug `adbd` for Android 7.1 (32-bit), e.g. `sbin/adbd` from the ramdisk of Google's Android 7.1.1
  (API 25) armeabi-v7a emulator system image.
- **sepolicy**: your system's `/sepolicy` with every domain permissive, made with magiskpolicy (from Magisk's APK,
  `lib/armeabi-v7a/libmagiskpolicy.so`, run under `qemu-arm` or on an Android device):
  `magiskpolicy --load sepolicy --apply boot/sepolicy-dev.rules --save sepolicy.dev`

## 3. Build the daemon and the Linux root

```sh
git submodule update --init
ZIG=/path/to/zig cmake -S . -B build-link -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-link.cmake -DSL_TARGET=link \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
ZIG=/path/to/zig cmake --build build-link
$ZIG objcopy --strip-all build-link/sendspin-link build-link/sendspin-link.stripped
sudo SSH_KEY=~/.ssh/id_ed25519.pub linux/build-rootfs.sh            # -> linux/out/rootfs.tar
```

## 4. First boot: write `swdl`

Put the Link into BROM (both cables out, hold the action button, power up) and keep holding the button about
10 s. With your BROM tool, load `preloader-patched.bin` to 0x200D00 and `tramp.bin` to 0x100D00 and jump to
0x100D00. lk stops in fastboot, unlocked:

```sh
fastboot getvar unlock_status        # unlock_status: true
fastboot flash swdl out/swdl.img
```

## 5. Install the Linux root

The Linux root goes on userdata, which only a running system can write. Without one yet, boot the Fire OS rescue
mode once (an image built with `--adbd`, `--sepolicy` and `--marker`, no Linux root present): BROM again, a short
button hold (~1 s), the same load and jump. Then over adb:

```sh
adb push linux/out/rootfs.tar /data/local/tmp/
adb shell 'mkdir -p /data/sendspin-linux/root && cd /data/sendspin-linux/root && tar -xf /data/local/tmp/rootfs.tar \
           && rm /data/local/tmp/rootfs.tar && echo 0 > /data/sendspin-linux/boots'
```

Optionally `/data/sendspin-linux/network.conf` for a static address from the first boot; everything else can be
set on the settings page afterwards ([settings.md](settings.md)).

## 6. Boot Linux

BROM, short hold, load, jump. The knob LEDs show a comet, then "ready", then two pulses when Music Assistant
connects. Then:

```sh
ssh root@echo-link.local 'tail /data/local/sendspin-link/log'
```

Then add it in Home Assistant (Settings, Devices & services: it is offered as a discovered ESPHome device); Music
Assistant pairs with the player through Home Assistant by itself ([home-assistant.md](home-assistant.md)). Without
Home Assistant, pair it by hand ([daemon.md](daemon.md), "Pairing").

## Every boot after

Both cables out, hold the button, power up, release after ~1 s, run your BROM step. A boot without it is stock
Fire OS, untouched.

## Undo

`dd if=/dev/zero of=/dev/mmcblk0p12` (or `fastboot erase swdl`), `rm -rf /data/sendspin-linux
/data/local/sendspin-link`. The bootloaders and system partitions were never changed.
