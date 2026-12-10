# sendspin-link

**Turn an Amazon Echo Link into a hi-fi [Sendspin](https://github.com/Sendspin) player and line-in source for
[Music Assistant](https://www.music-assistant.io/), running Linux instead of Fire OS.**

The Echo Link (2018, codename `sapphire`) is a well-built little streaming preamp: a Cirrus Logic DAC with RCA
line outputs and a headphone amplifier, optical and coax outputs, RCA/optical/coax inputs, Ethernet, a nice
volume knob. Amazon discontinued it, and without Alexa it does nothing. This project makes it:

- a **Sendspin player**: Music Assistant streams to it in sync with your other speakers; it plays **at the
  stream's own sample rate, straight to the DAC, bit for bit** (a CD-quality library arrives as 44.1 kHz/24-bit
  FLAC and plays at 44.1 kHz; hi-res up to 96 kHz), with the **codec's own hardware volume**;
- a **Sendspin source**: whatever is plugged into its inputs (a turntable, a radio, a TV) becomes a **Live Input**
  in Music Assistant that you can play on any speaker or group in the house;
- a proper device again: the **knob** sets the volume (shown on its ring of LEDs), the **action button** plays and
  pauses, and it announces itself on the network;
- part of **Home Assistant**: it shows up as an ESPHome device, its settings and status are entities, and Music
  Assistant **pairs with it by itself**, nothing to copy;
- configurable from a **settings page** in the browser: inputs and their priority, RCA outputs fixed or
  volume-controlled, volume limits, knob, button and lights, the network (Ethernet or Wi-Fi).

It runs a small **Alpine Linux** on **Amazon's own kernel**: 19 MB of RAM in use, up in about a second, no Android
left. Everything about the hardware was found on a running Link and in its firmware, and is written down in
[`docs/`](docs/).

> [!WARNING]
> This is a development project, brought up on one Echo Link. It needs the Link's case open, a computer attached
> to it on **every boot**, and a **BROM exploit that this project does not provide** (see
> [The catch](#the-catch-a-tethered-boot)). It is not affiliated with Amazon, MediaTek or the Sendspin and Music
> Assistant projects. You can lose your device; you need a full backup and the skills to recover from mistakes.

## Status

| | |
|---|---|
| Booting our image (tethered) | **works**: every power-up with the BROM step; without it the Link boots stock Fire OS, untouched |
| Linux (Alpine 3.25 on Amazon's 4.4.22 kernel) | **works**: watchdog, Ethernet and Wi-Fi (DHCP or static), SSH, mDNS, logging; the clock and timezone from Home Assistant, NTP otherwise |
| Playback from Music Assistant | **works**: FLAC 44.1/48 kHz (88.2/96 kHz advertised), 16/24-bit, sync-timed by the driver |
| Analog outputs (RCA, headphones) | **work**, with the hardware volume; headphones unmuted by their plug detect |
| Optical/coax outputs | should carry the stream unattenuated; **not tested yet** |
| RCA line input → Music Assistant Live Input | **works** (a radio on it played cleanly on another speaker) |
| Optical/coax inputs | selected per Amazon's own code; **not tested yet** |
| Volume knob, action button, LED ring | **work** |
| Home Assistant | **works**: discovered and adopted as an ESPHome device (encrypted), settings and status as entities, Music Assistant pairs through it by itself, the Link's clock and timezone from it |
| Settings page (`http://<link>/`) | **works**: inputs, RCA fixed/variable, volume limits, knob/button/LEDs, network with automatic revert, optional password |
| Latency | **measured**: 1.745 ms analog round trip, applied to output and input timestamps |
| Warm reboot back into our image | **no**: a reboot or crash comes back as stock Fire OS (see [boot-chain.md](docs/boot-chain.md#warm-resets)) |
| Wi-Fi | **works**: Amazon's MT7668 driver, Alpine's wpa_supplicant (WPA2 or open, 2.4 and 5 GHz); automatic Ethernet/Wi-Fi switching; scan and test from the settings page |
| Bluetooth | not done |
| A persistent (untethered) unlock | not available for the Link; see below |

## The catch: a tethered boot

The Link only boots Amazon-signed bootloaders, and unlike its relatives (the Echo Input and Echo Dot 3, unlocked
by flashing an old, buggy signed preloader) no exploitable old preloader is known for it. So this project leaves
the bootloaders on flash alone and **boots around them, from RAM, on every power-up**:

1. hold the action button at power-up: the SoC's boot ROM waits on the internal micro-USB;
2. a **BROM exploit** on an attached computer loads a **patched copy of the Link's own preloader** into SRAM and
   starts it. *This project does not ship or automate one.* For this SoC family the known exploit is
   R0rt1z2's, from his
   [Echo Input thread](https://xdaforums.com/t/unlock-root-twrp-unbrick-amazon-echo-input-2018-cupcake.4797603/);
   he asks that his tools be run by hand as described there;
3. the patched preloader verifies and starts Amazon's signed lk as always, but **patches it in RAM** first:
   "unlocked", and boot the image in the (otherwise unused) **`swdl`** partition;
4. that image, Amazon's own kernel with our ramdisk (**stage0**), starts **Linux** from the userdata partition, or a
   rooted Fire OS as a rescue if Linux is missing or keeps failing.

A power-up without step 2 boots stock Fire OS (Alexa) as if nothing happened. If an old signed preloader for the
Link ever turns up, the same image could be booted persistently, as TECHO5 does on the Dot 3. Details:
[docs/boot-chain.md](docs/boot-chain.md).

## How it fits together

```
 Music Assistant ──Sendspin (WebSocket, Noise-encrypted)──▶ sendspin-link ──ALSA PCM0──▶ CS42526 DACs ──▶ RCA out
        ▲                                                      │    ▲                                  headphones
        │                                                      │    └──ALSA PCM2◀── CS8422 (SRC, input select)
        └──────── Live Input (source@v1, FLAC 48 kHz) ◀────────┘                       ▲     ▲      ▲
                                                                                    RCA in  optical coax
 knob, button ──evdev──▶ sendspin-link ──▶ volume, play/pause      LED ring ◀── sysfs (AW9120)

 Home Assistant ──ESPHome native API (Noise)──▶ sendspin-link ◀──HTTP── browser (settings page)
        └── hands the Sendspin pairing token to Music Assistant, which pairs by itself
```

- **sendspin-link** ([docs/daemon.md](docs/daemon.md)): one C++ daemon on the official
  [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp) library (player, source and controller roles), talking
  only to the kernel: raw ALSA ioctls for output, capture and the mixer, sysfs for the LEDs and plug detects, evdev
  for the knob and button, its own small mDNS responder (`_sendspin._tcp` and `_esphomelib._tcp`). It also serves
  the settings page and the ESPHome API itself. One static binary.
- **Settings** ([docs/settings.md](docs/settings.md)): the page, its files on userdata, the network's
  try-then-confirm changes, the password, the JSON API.
- **Home Assistant** ([docs/home-assistant.md](docs/home-assistant.md)): the ESPHome device, its entities, the
  encryption key Home Assistant sets, Music Assistant's pairing through it.
- **Linux** ([docs/linux.md](docs/linux.md)): Alpine's minirootfs, busybox init, a boot script that does what
  Android's init used to (the watchdog, device nodes, the network), Dropbear for SSH.
- **The boot** ([docs/boot-chain.md](docs/boot-chain.md)): the preloader patcher, the entry trampoline, stage0 and
  the image builder, all working from your own Link's dumps; nothing of Amazon's is in this repository.
- **The hardware** ([docs/hardware.md](docs/hardware.md)): chips, partitions, PCM devices, mixer controls, input
  selection, LED layout, the knob, kernel quirks.
- **Findings** ([docs/findings.md](docs/findings.md)): what was learned, including the dead ends.

## Using it

Day to day, once installed:

- **Every boot**: both cables out, hold the action button, power up, release after about a second, run your BROM
  step. The knob ring shows a comet while Linux starts, then "ready" (the ring fills, flashes and fades), then two
  pulses when Music Assistant connects.
- **In Home Assistant** add the discovered "Echo Link" (Settings, Devices & services). Music Assistant then pairs
  with the player by itself, and the Link's settings and status are entities. See
  [docs/home-assistant.md](docs/home-assistant.md).
- **In Music Assistant** the Link is a player like any other (and in Home Assistant through the Music Assistant
  integration). Its line input appears as *Sendspin Source (Echo Link)*: Music Assistant starts it on the Link
  itself when it hears a signal; play it elsewhere by selecting it on another player or grouping.
- **The knob** turns the Link's volume (clockwise is up) and shows it on the ring; **the button** plays and pauses
  whatever the Link's group is playing.
- **Settings**: `http://echo-link.local/` (or its address): status, inputs, RCA outputs fixed or volume-controlled,
  maximum and start-up volume, knob, button and lights, the network (Ethernet or Wi-Fi; changes revert unless
  confirmed), a password.
  See [docs/settings.md](docs/settings.md). Where the line input plays when it hears a signal is Music
  Assistant's setting (the Link player's *Source autostart target*).
- **SSH**: `ssh root@echo-link.local` with the key you built in. Restart the daemon with `killall sendspin-link`
  rather than rebooting (a reboot comes back as Fire OS).

Installing from scratch: [docs/install.md](docs/install.md). In short: back up the eMMC; build the patched
preloader, the trampoline, stage0 and the `swdl` image from your own dumps; build the daemon and the Alpine root;
write `swdl` from the unlocked fastboot; put the root on userdata; boot; add it in Home Assistant (Music Assistant
pairs through it), or pair by hand with `tools/ma-pair.py`.

## Building

```sh
git clone --recurse-submodules https://github.com/apnar/sendspin-link
cd sendspin-link

# the daemon for Linux on the Link (zig 0.13: clang + libc++ + musl, fully static)
ZIG=/path/to/zig cmake -S . -B build-link -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-link.cmake -DSL_TARGET=link \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
ZIG=/path/to/zig cmake --build build-link

# the Alpine root (downloads Alpine's minirootfs and packages, checks their hashes and signatures)
sudo SSH_KEY=~/.ssh/id_ed25519.pub linux/build-rootfs.sh

# the boot pieces, from your Link's backup
python3 boot/patch_preloader.py boot0.bin lk_b.bin preloader-patched.bin      # needs keystone-engine
python3 boot/build_tramp.py tramp.bin
$NDK_R21E/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi24-clang -static -Os -o init boot/stage0/init.c
python3 boot/stage0/build_bootimg.py --stock boot_b.bin --init init --out swdl.img
```

There are also an Android build of the daemon (the Fire OS rescue mode, NDK r27c) and a PC build with stand-ins
for protocol tests against a real Music Assistant: [docs/daemon.md](docs/daemon.md#building). The PC build also runs
the settings page (port 8080) and the ESPHome API test:

```sh
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 && cmake --build build-host
pip install aioesphomeapi && python3 tests/esphome_api_test.py build-host/sendspin-link
```

## Repository layout

```
src/                    sendspin-link: main.cpp, alsa_output, alsa_capture, alsa_ctl (mixer), link_hw (routing,
                        volume, inputs, LEDs, knob/button), settings (the settings files), web_ui + web_page.h
                        (the settings page), esphome_api (Home Assistant), mdns_responder (Linux), mdns_android
                        + opensl_output (Fire OS), latency_probe (-L), host_audio.h (PC stand-ins)
sendspin-cpp/           the Sendspin library (submodule, Apache-2.0)
cmake/                  zig cross toolchain for the Link
linux/build-rootfs.sh   builds the Alpine root
linux/overlay/          inittab, link-boot, link-down, link-net (network, trial and revert), the daemon's run script
linux/regpeek/          a diagnostic kernel module (GPL-2.0): read/write one physical register
boot/patch_preloader.py the preloader hook and lk patches
boot/build_tramp.py     the entry trampoline
boot/stage0/            the ramdisk's /init and the swdl image builder
boot/sepolicy-dev.rules the Fire OS rescue mode's SELinux rules (magiskpolicy)
tools/ma-pair.py        pairs the player in Music Assistant with its token (without Home Assistant)
tests/                  esphome_api_test.py: the ESPHome API against aioesphomeapi
docs/                   everything found
```

## Not affiliated, no warranty

Amazon, Echo, Echo Link, Alexa and Fire OS are trademarks of Amazon.com, Inc. or its affiliates; this project is
not endorsed by or affiliated with Amazon. It contains no Amazon software: the kernel and bootloaders come from
your own device's backup and are only modified in memory. Use at your own risk.

## Credits

- [Sendspin](https://github.com/Sendspin) and [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp), and
  [Music Assistant](https://github.com/music-assistant), for the protocol, the library and the server.
- R0rt1z2, for the MediaTek BROM work and the Echo unlocks this builds on (kamakiri, amonet, kaeru).
- [TECHO5](https://github.com/HuskerMinion/techo5) and [techo5-dot](https://github.com/HuskerMinion/techo5-dot),
  whose Alpine-on-stock-kernel design for the Echo Dot 3 confirmed the approach and saved several dead ends.
- [echo-dot-assist](https://github.com/Gamer92000/echo-dot-assist), for the Echo reverse-engineering groundwork and
  the Fire OS root-boot conventions; its hassmic's ESPHome API code, which `src/esphome_api.cpp` ports.
- [Alpine Linux](https://alpinelinux.org/), [Dropbear](https://matt.ucc.asn.au/dropbear/dropbear.html),
  [zig](https://ziglang.org/), [Ghidra](https://ghidra-sre.org/), [Capstone](https://www.capstone-engine.org/) and
  [Keystone](https://www.keystone-engine.org/).

## License

MIT for this project's own code ([LICENSE](LICENSE)); `linux/regpeek` is GPL-2.0 (a Linux kernel module).
Third-party components keep their licenses: [THIRD-PARTY.md](THIRD-PARTY.md).
