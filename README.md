# sendspin-link

**Turn an Amazon Echo Link into a hi-fi [Sendspin](https://github.com/Sendspin) player and line-in source for
[Music Assistant](https://www.music-assistant.io/), running Linux instead of Fire OS.**

The Echo Link (2018, codename `sapphire`) is a well-built little streaming preamp: a Cirrus Logic DAC with RCA
line outputs and a headphone amplifier, optical and coax outputs, RCA/optical/coax inputs, Ethernet, a nice
volume knob. Amazon discontinued it, and without Alexa it does nothing. This project makes it:

- a **Sendspin player**: Music Assistant streams to it in sync with your other speakers; it plays **at the
  stream's own sample rate, straight to the DAC, bit for bit** (a CD-quality library arrives as 44.1 kHz/24-bit
  FLAC and plays at 44.1 kHz; 48 kHz streams at 48 kHz), with the **codec's own hardware volume**;
- a **Sendspin source**: whatever is plugged into its inputs (a turntable, a radio, a TV) becomes a **Live Input**
  in Music Assistant that you can play on any speaker or group in the house;
- a proper device again: the **knob** sets the volume (shown on its ring of LEDs), the **action button** plays and
  pauses, and it announces itself on the network;
- part of **Home Assistant**: it shows up as an ESPHome device, its settings and status are entities, and Music
  Assistant **pairs with it by itself**, nothing to copy;
- configurable from a **settings page** in the browser: inputs and their priority, RCA outputs fixed or
  volume-controlled, volume limits, knob, button and lights, the network (Ethernet or Wi-Fi, WPA2 or WPA3).

It runs a small **Alpine Linux** on a **mainline Linux 6.18 kernel** with drivers for the Link's codecs, LEDs,
knob and Wi-Fi: about 20 MB of RAM in use, up in a few seconds, no Android or Fire OS code running (only the Wi-Fi
chip's firmware, copied from the Link's own system partition). Everything about
the hardware was found on a running Link, in its firmware and in Amazon's GPL source, and is written down in
[`docs/`](docs/).

> [!WARNING]
> This is a development project, brought up on one Echo Link. It needs the Link's case open, a computer attached
> to it on **every cold boot**, and a **BROM exploit that this project does not provide** (see
> [The catch](#the-catch-a-tethered-boot)). It is not affiliated with Amazon, MediaTek or the Sendspin and Music
> Assistant projects. You can lose your device; you need a full backup and the skills to recover from mistakes.

## Status

| | |
|---|---|
| Booting our image (tethered) | **works**: every power-up with the BROM step; without it the Link boots stock Fire OS, untouched |
| Kernel (mainline 6.18 LTS) | **works**: 4 cores with frequency scaling (598 MHz–1.3 GHz) and thermal throttling, eMMC, Ethernet, USB gadget, watchdog ([kernel.md](docs/kernel.md)) |
| Linux (Alpine 3.25) | **works**: Ethernet and Wi-Fi (DHCP or static), SSH, mDNS, logging, a filesystem check at boot; the clock and timezone from Home Assistant, NTP otherwise |
| Reboots | **work**: a software reboot restarts through kexec, back in Linux in about 10–15 s; only a power cut needs the tethered boot again |
| Playback from Music Assistant | **works**: FLAC 44.1/48 kHz, 16/24-bit, sync-timed by the driver |
| Analog outputs (RCA, headphones) | **work**, with the hardware volume (RCA optionally at a fixed line level) |
| Optical/coax outputs | **work** (verified by loopback), unattenuated |
| Sub out | **works** (found by test tones; AOUT3's left channel): the Link's own crossover (mono low-pass, 40-200 Hz, level, polarity) or full range, and an optional matching high-pass on the RCA outputs |
| RCA line input → Music Assistant Live Input | **works** (a radio on it played cleanly on another speaker) |
| Optical/coax inputs | **work** (verified by loopback), with plug detection for automatic selection |
| Volume knob, action button, LED ring | **work** |
| Headphone detection | **works**: the headphone output is muted while nothing is plugged in |
| Home Assistant | **works**: discovered and adopted as an ESPHome device (encrypted), settings and status as entities, Music Assistant pairs through it by itself, the Link's clock and timezone from it |
| Settings page (`http://<link>/`) | **works**: inputs, RCA fixed/variable, volume limits, knob/button/LEDs, network with automatic revert, Wi-Fi country, optional password; CPU, temperature and throttling readings |
| Latency | **measured**: 1.745 ms analog round trip, applied to output and input timestamps |
| Wi-Fi | **works**: MediaTek's MT7668 driver ported to mainline, Alpine's wpa_supplicant (WPA2, WPA3, open; 2.4 and 5 GHz); automatic Ethernet/Wi-Fi switching; scan and test from the settings page |
| Hi-res (88.2/96 kHz) | **no**: the card runs the codecs in single-speed mode; Music Assistant resamples to 48 kHz |
| Setup from a phone | **works**: a Link without a network offers Improv Wi-Fi over Bluetooth LE; the Home Assistant app (or Home Assistant through a Bluetooth proxy) puts it on your Wi-Fi ([docs/setup-from-a-phone.md](docs/setup-from-a-phone.md)) |
| Bluetooth audio | not done (Bluetooth itself works: LE, for the setup) |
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
4. that image, our **mainline kernel** with its initramfs, checks and mounts the userdata partition and starts
   **Linux** from it.

A power-up without step 2 boots stock Fire OS (Alexa) as if nothing happened. Once running, the Link reboots by
itself through kexec, without the bootloader. If an old signed preloader for the
Link ever turns up, the same image could be booted persistently, as TECHO5 does on the Dot 3. Details:
[docs/boot-chain.md](docs/boot-chain.md).

## How it fits together

```
 Music Assistant ──Sendspin (WebSocket, Noise-encrypted)──▶ sendspin-link ──ALSA PCM0──▶ CS42526 DACs ──▶ RCA out
        ▲                                                      │    ▲               └─▶ CS8406 ──▶  headphones
        │                                                      │    │                   optical/coax out
        │                                                      │    └──ALSA PCM1◀── CS8422 (SRC, input select)
        └──────── Live Input (source@v1, FLAC 48 kHz) ◀────────┘                       ▲     ▲      ▲
                                                                                    RCA in  optical coax
 knob, button, plugs ──evdev──▶ sendspin-link ──▶ volume, play/pause    LED ring ◀── sysfs (AW9120)

 Home Assistant ──ESPHome native API (Noise)──▶ sendspin-link ◀──HTTP── browser (settings page)
        └── hands the Sendspin pairing token to Music Assistant, which pairs by itself
```

- **sendspin-link** ([docs/daemon.md](docs/daemon.md)): one C++ daemon on the official
  [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp) library (player, source and controller roles), talking
  only to the kernel: raw ALSA ioctls for output, capture and the mixer, sysfs for the LEDs, evdev for the knob,
  the button and the plug switches, its own small mDNS responder (`_sendspin._tcp` and `_esphomelib._tcp`). It also serves
  the settings page and the ESPHome API itself. One static binary.
- **Settings** ([docs/settings.md](docs/settings.md)): the page, its files on userdata, the network's
  try-then-confirm changes, the password, the JSON API.
- **Home Assistant** ([docs/home-assistant.md](docs/home-assistant.md)): the ESPHome device, its entities, the
  encryption key Home Assistant sets, Music Assistant's pairing through it.
- **The kernel** ([docs/kernel.md](docs/kernel.md)): Linux 6.18 LTS with patches for the Link (device tree, audio
  front end and codecs, LEDs, Wi-Fi, thermal), its initramfs and the boot image builder.
- **Linux** ([docs/linux.md](docs/linux.md)): Alpine's minirootfs, busybox init, a boot script (the watchdog, the
  network), the kexec reboot, Dropbear for SSH.
- **The boot** ([docs/boot-chain.md](docs/boot-chain.md)): the preloader patcher and the entry trampoline, working
  from your own Link's dumps; nothing of Amazon's is in this repository.
- **The hardware** ([docs/hardware.md](docs/hardware.md)): chips, partitions, the sound card's wiring, input
  selection, LED layout, the knob.
- **Findings** ([docs/findings.md](docs/findings.md)): what was learned, including the dead ends.

## Using it

Day to day, once installed:

- **After a power cut**: both cables out, hold the action button, power up, release after about a second, run your
  BROM step. The action button pulses blue while the kernel starts, then the knob ring shows "ready" (it fills,
  flashes and fades), then two pulses when Music Assistant connects. Reboots (from SSH or the settings page) need
  none of this.
- **No Ethernet?** A Link with no network offers its setup over Bluetooth: in the Home Assistant app, Settings,
  Devices & services, Add device ([docs/setup-from-a-phone.md](docs/setup-from-a-phone.md)).
- **In Home Assistant** add the discovered "Echo Link" (Settings, Devices & services). Music Assistant then pairs
  with the player by itself, and the Link's settings and status are entities. See
  [docs/home-assistant.md](docs/home-assistant.md).
- **In Music Assistant** the Link is a player like any other (and in Home Assistant through the Music Assistant
  integration). Its line input appears as *Sendspin Source (Echo Link)*: Music Assistant starts it on the Link
  itself when it hears a signal; play it elsewhere by selecting it on another player or grouping.
- **The knob** turns the Link's volume (clockwise is up) and shows it on the ring; **the button** plays and pauses
  whatever the Link's group is playing. **Held 10 s** (the ring fills from 3 s), it resets the network to DHCP and
  automatic and clears the settings page's password: the way back for a Link its network settings stranded.
- **Settings**: `http://echo-link.local/` (or its address): status, inputs, RCA outputs fixed or volume-controlled,
  maximum and start-up volume, knob, button and lights, the network (Ethernet or Wi-Fi; changes revert unless
  confirmed), a password.
  See [docs/settings.md](docs/settings.md). Where the line input plays when it hears a signal is Music
  Assistant's setting (the Link player's *Source autostart target*).
- **SSH**: `ssh root@echo-link.local` with the key you built in. `killall sendspin-link` restarts the daemon,
  `reboot` the Link.

Installing from scratch: [docs/install.md](docs/install.md). In short: back up the eMMC; build the patched
preloader and the trampoline from your own dumps; build the kernel image, the daemon and the Alpine root; write the
image to `swdl` from the unlocked fastboot; boot it and put the root on userdata; add the Link in Home Assistant
(Music Assistant pairs through it), or pair by hand with `tools/ma-pair.py`.

## Building

```sh
git clone --recurse-submodules https://github.com/apnar/sendspin-link
cd sendspin-link

# the daemon for Linux on the Link (zig 0.13: clang + libc++ + musl, fully static)
ZIG=/path/to/zig cmake -S . -B build-link -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-link.cmake -DSL_TARGET=link \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
ZIG=/path/to/zig cmake --build build-link          # -> build-link/sendspin-link (+ .stripped, for the root)

# the Alpine root (downloads Alpine's minirootfs and packages, checks their hashes and signatures)
sudo SSH_KEY=~/.ssh/id_ed25519.pub linux/build-rootfs.sh

# the kernel and its boot image, on an x86_64 host (aarch64-linux-gnu-gcc, make, flex, bison, bc, libssl-dev;
# downloads and checks Linux, busybox, e2fsprogs and kexec-tools)
cd kernel && ./fetch.sh && ./build.sh && STOCK_BOOT=/path/to/your/boot_b.bin ./mkfull.sh && cd ..
                                                    # -> kernel/out/boot-mainline-full.img

# the boot pieces, from your Link's backup
python3 boot/patch_preloader.py boot0.bin lk_a.bin,lk_b.bin preloader-patched.bin   # needs keystone-engine
python3 boot/build_tramp.py tramp.bin
```

A PC build of the daemon, with stand-ins for the hardware, runs against a real Music Assistant, serves the settings
page (port 8080) and runs the ESPHome API test ([docs/daemon.md](docs/daemon.md#building)):

```sh
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 && cmake --build build-host
pip install aioesphomeapi && python3 tests/esphome_api_test.py build-host/sendspin-link
```

The parsers that take network input (the settings page, the ESPHome API, mDNS, the settings forms) have libFuzzer
harnesses in `fuzz/`, and the daemon has a clang-tidy configuration: [docs/daemon.md](docs/daemon.md#checks).

## Repository layout

```
src/                    sendspin-link: main.cpp, alsa_output, alsa_capture, alsa_ctl (mixer), link_hw (routing,
                        volume, inputs, LEDs, knob/button/plugs), settings (the settings files), web_ui +
                        web_page.h (the settings page), esphome_api (Home Assistant), mdns_responder,
                        crossover.h (the sub out's bass management), improv + gatt_server + ble_peripheral
                        (the setup from a phone over Bluetooth), latency_probe (-L), host_audio.h (PC stand-ins)
sendspin-cpp/           the Sendspin library (submodule, Apache-2.0)
cmake/                  zig cross toolchain for the Link
kernel/                 the mainline kernel: fetch.sh, build.sh, patches/, dts/, config/, initramfs/, mkfull.sh +
                        mkboot.py (the swdl image), kexec-into.sh (test a kernel without rebooting), tools/
linux/build-rootfs.sh   builds the Alpine root
linux/overlay/          inittab, link-boot, link-down, link-net (network, trial and revert), link-bt (the
                        Bluetooth driver), link-kexec-load, the reboot wrapper, the daemon's run script
boot/patch_preloader.py the preloader hook and lk patches
boot/build_tramp.py     the entry trampoline
tools/ma-pair.py        pairs the player in Music Assistant with its token (without Home Assistant)
tools/wifi-firmware.py  the Wi-Fi firmware from Amazon's update file, where the Link's system partition is gone
tests/                  esphome_api_test.py: the ESPHome API against aioesphomeapi
fuzz/                   libFuzzer harnesses (HTTP, ESPHome API, mDNS, settings forms), seeds, run.sh
docs/                   everything found
```

## Not affiliated, no warranty

Amazon, Echo, Echo Link, Alexa and Fire OS are trademarks of Amazon.com, Inc. or its affiliates; this project is
not endorsed by or affiliated with Amazon. It contains no Amazon software: the bootloaders come from your own
device's backup and are only modified in memory, the Wi-Fi firmware is copied on the device from its own system
partition, and the drivers ported from Amazon's GPL kernel source are GPL-2.0. Use at your own risk.

## Credits

- [Sendspin](https://github.com/Sendspin) and [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp), and
  [Music Assistant](https://github.com/music-assistant), for the protocol, the library and the server.
- xyz and k4y0z, for the MediaTek BROM exploits amonet and kamakiri; R0rt1z2, for the Echo unlocks built on them,
  his kamakiri fork and kaeru.
- [TECHO5](https://github.com/HuskerMinion/techo5) and [techo5-dot](https://github.com/HuskerMinion/techo5-dot),
  whose Alpine-on-Echo design for the Echo Dot 3 confirmed the approach and saved several dead ends.
- [lidar-mainline](https://github.com/LeagueRaINi/lidar-mainline) and [pinna](https://github.com/elsbrock/pinna),
  for the MT8516 audio front end, clock and Wi-Fi ports to mainline that the kernel builds on.
- [echo-dot-assist](https://github.com/Gamer92000/echo-dot-assist), for the Echo reverse-engineering groundwork;
  its hassmic's ESPHome API code, which `src/esphome_api.cpp` ports, and its Improv setup over Bluetooth, whose
  rules `src/improv.cpp` ports.
- [Alpine Linux](https://alpinelinux.org/), [Dropbear](https://matt.ucc.asn.au/dropbear/dropbear.html),
  [zig](https://ziglang.org/), [Ghidra](https://ghidra-sre.org/), [Capstone](https://www.capstone-engine.org/) and
  [Keystone](https://www.keystone-engine.org/).

## License

MIT for this project's own code ([LICENSE](LICENSE)); `kernel/` (patches, device tree, configuration) is GPL-2.0
([kernel/COPYING](kernel/COPYING)).
Third-party components keep their licenses: [THIRD-PARTY.md](THIRD-PARTY.md).
