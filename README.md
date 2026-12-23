# sendspin-link

**Turn an Amazon Echo Link into a hi-fi [Sendspin](https://github.com/Sendspin) player and line-in source for
[Music Assistant](https://www.music-assistant.io/), running Linux instead of Fire OS.**

<p align="center">
  <img src="docs/images/link-front.jpg" width="420" alt="The Echo Link from the front: a black box with a large volume knob">
  <img src="docs/images/link-back.jpg" width="420" alt="The Echo Link's back panel: Ethernet, coaxial in and out, RCA line in and out, subwoofer out, optical in and out, and the power jack">
</p>

The Echo Link (2018, codename `sapphire`) is a well-built little streaming preamp: a Cirrus Logic DAC with RCA
line outputs and a headphone amplifier, optical and coax outputs, RCA/optical/coax inputs, Ethernet, a nice
volume knob. Amazon discontinued it, and without Alexa it does nothing. [Sendspin](https://github.com/Sendspin)
is the open protocol Music Assistant uses to play in sync on many speakers at once. This project makes the Link:

- a **Sendspin player**: Music Assistant streams to it in sync with your other speakers; it plays **at the
  stream's own sample rate, straight to the DAC, bit for bit** (a CD-quality library arrives as 44.1 kHz/24-bit
  FLAC and plays at 44.1 kHz; 48 kHz streams at 48 kHz, hi-res tracks at 88.2 or 96 kHz), with the **codec's own
  hardware volume**;
- a **Sendspin source**: whatever is plugged into its inputs (a turntable, a radio, a TV) becomes a **Live Input**
  in Music Assistant that you can play on any speaker or group in the house (24-bit, with an input gain), and, as a
  plain preamp, the Link can play its own input straight to its outputs while Music Assistant is away;
- a proper device again: the **knob** sets the volume (shown on its ring of LEDs), the **action button** plays and
  pauses, the **lights** say what it is doing ([The lights](#the-lights)), and it announces itself on the network;
- a **sub out** that works: the Link's own crossover feeds its SUB OUT jack (mono, low-passed, with level, polarity
  and a delay), with an optional matching high-pass on the RCA outputs; and **tone** on the RCA pair (bass, treble,
  balance, mono);
- part of **Home Assistant**: it shows up as an ESPHome device, its settings and status are entities, and Music
  Assistant **pairs with it by itself**, nothing to copy;
- configurable from a **settings page** in the browser: inputs and their priority, RCA outputs fixed or
  volume-controlled, the sub out and tone, volume limits, knob, button and lights, the network (Ethernet or Wi-Fi,
  WPA2 or WPA3, IPv4 and IPv6), updates of the player and a settings backup;
- set up **from a phone** when it has no network: it offers Improv Wi-Fi over Bluetooth, and the Home Assistant
  app puts it on your Wi-Fi; or, from any phone or laptop, an open setup Wi-Fi network of its own whose page
  (a captive portal) joins yours;
- optionally a **Bluetooth speaker** for a phone (off by default): paired from the settings page or Home Assistant,
  the phone's volume is the Link's, the action button plays and skips on the phone, and whichever starts last,
  the phone or Music Assistant, has the outputs.

It runs a small **Alpine Linux** on a **mainline Linux 6.18 kernel** with drivers for the Link's codecs, LEDs,
knob, Wi-Fi and Bluetooth: about 20 MB of RAM in use, up in a few seconds, no Android or Fire OS code running (only
the Wi-Fi and Bluetooth chip's firmware, copied from the Link's own system partition or Amazon's update file).
Everything about the hardware was found on a running Link, in its firmware and in Amazon's GPL source, and is
written down in [`docs/`](docs/).

> [!WARNING]
> This is a development project, brought up on two Echo Links. It needs the Link's case open (its USB port is
> inside) and the Link's **bootloader unlocked** with R0rt1z2's kamakiri for the Echo Link, which bboe's firebreak
> runs and this project does not provide ([Unlocking](#unlocking)). It is not affiliated with Amazon, MediaTek or the
> Sendspin and Music Assistant projects. You can lose your device; you need a full backup and the skills to recover from mistakes.

**Which devices.** The Echo Link (2018, `sapphire`) only. The Echo Link Amp (`kyanite`) is unsupported and
untested: likely similar hardware, but with its own bootloader and TEE, so **the Link's unlock is not for it: do not
run it on an Amp**. No unit has been to hand; if you can send one, the maintainer is happy to work on support. The tree also holds a port to the Echo Sub (`pablo`), a work in progress: there is no public unlock
for a retail Sub, so it cannot be installed on one ([docs/hardware.md](docs/hardware.md#which-devices)).

**Getting started.** You need an Echo Link with its case open ([docs/disassembly.md](docs/disassembly.md): T8 and T10
Torx drivers and a few minutes), a micro-USB data cable to a Linux computer, Ethernet for the first boot (or a phone),
and Music Assistant 2.10.9 or later; Home Assistant is optional. [bboe's firebreak](https://github.com/bboe/firebreak)
unlocks the Link and backs it up in one command, then fastboot and TWRP install this project's release: about half an
hour in all, following [docs/install.md](docs/install.md). After that the case can be closed: updates come from the
settings page.

## Why yet another replacement Echo firmware?

There are already several good projects that take Echo devices away from Amazon's cloud, and this one leans on
some of them (see [Credits](#credits)). TECHO5 keeps a careful, sourced
[comparison of them](https://github.com/HuskerMinion/techo5/blob/main/docs/comparison.md)
([interactive version](https://huskerminion.github.io/techo5/comparison/)). In alphabetical order:

| Project | What it is |
|---|---|
| [echo-dot-assist](https://github.com/Gamer92000/echo-dot-assist) | Keeps Fire OS with Amazon's audio front end and wake word engine; its hassmic daemon replaces Alexa with Home Assistant Assist, and matches stock Echo behaviour locally (timers, Drop In, multiroom music). Echo Dots, Echo 2, Echo Input, Echo Shows |
| [EchoLocal](https://github.com/ygelfand/echolocal) ([echolocal-ha](https://github.com/ygelfand/echolocal-ha)) | Keeps Fire OS with Amazon's services off; a Go daemon makes an Echo Dot or Echo Show a local Home Assistant voice satellite, speaker and display |
| [EchoMuse](https://github.com/wilbowes/EchoMuse) | Go firmware on its own emOS (busybox on Amazon's kernel) or a rooted Fire OS, run from a controller dashboard: Echo Dot 2, Echo 2 and Echo Dot 3 as Home Assistant voice satellites with an on-device wake word |
| [Kiosk Satellite](https://github.com/jxlarrea/kiosk-satellite) ([Echo images](https://github.com/jxlarrea/lineageos-echo-kiosk-satellite)) | A Home Assistant kiosk app for Android (voice satellite, synced music, photo screensaver), with its own LineageOS images for the Echo Dots and Echo Shows |
| [LibreEcho](https://github.com/aslater3/LibreEcho) | A Linux 6.1 image with C daemons, a local voice assistant and a web control center, for the Echo 2 and Echo Dot 2 |
| [TECHO5](https://github.com/HuskerMinion/techo5) ([techo5-dot](https://github.com/HuskerMinion/techo5-dot)) | Alpine Linux and one Go daemon in place of Fire OS: private Home Assistant voice satellites with a useful touch screen (clock, calendar, dashboards, photos, cameras) and alarms |
| [View Assist](https://github.com/dinki/View-Assist) ([VACA](https://github.com/msp1974/ViewAssist_Companion_App)) | A Home Assistant integration and dashboards that give Assist visual feedback on Android tablets and voice satellites; VACA is its Android companion app |

Every one of them is built around a **microphone, a screen, or both**: a voice satellite first, often a display,
with music as one feature among many (most of them already play Sendspin). The Echo Link has **neither**: no
microphones, no speaker, no screen. What it has is a good DAC, analog and digital outputs, three inputs, a sub out
and a knob, and none of these projects supports it. A voice stack would be dead weight on it: wake word engines,
speech pipelines, screen UIs, an Android to run them on.

So sendspin-link does one thing and tries to do it well: be a **solid Sendspin player and sender**. A small Alpine
Linux on a mainline kernel, one static daemon in about 20 MB of RAM, nothing running that doesn't serve the audio:
the stream played at its own rate, bit for bit, at the codec's hardware volume and in sync with the house; the
Link's inputs sent to Music Assistant as sources for any speaker. The settings page, the Home Assistant entities,
the knob and the lights are there to support that, not to grow into an assistant. If you have an Echo Dot or an
Echo Show to talk to, use one of the projects above; if you have an Echo Link, this is for it.

## Status

| | |
|---|---|
| Booting our image | **works**: from the boot partition of an unlocked Link, by itself at every power-up; power cuts, hardware resets and the watchdog come back into Linux (checked on two Links, 2026-12-18), and fastboot and TWRP stay a button press away |
| Kernel (mainline 6.18 LTS) | **works**: 4 cores with frequency scaling (598 MHz–1.3 GHz) and thermal throttling, eMMC, Ethernet, Wi-Fi, Bluetooth LE, USB gadget, watchdog ([kernel.md](docs/kernel.md)) |
| Linux (Alpine 3.25) | **works**: Ethernet and Wi-Fi (DHCP or static; IPv6 by SLAAC beside IPv4, a setting), SSH, mDNS (A and AAAA records), logging (optionally also to a syslog server), a filesystem check at boot; the clock and timezone from Home Assistant, NTP otherwise; a network watchdog: an interface that has received nothing for 2 min with its link up is restarted (the kernel's log saved first), and the Link reboots if that did not help (at most once in 6 h); a hung player is restarted |
| Reboots | **work**: a real reboot through the bootloader (`reboot`, the settings page, Home Assistant), answering again in about 15 s on Ethernet and with Music Assistant connected within 20 |
| Playback from Music Assistant | **works**: FLAC 44.1, 48, 88.2 and 96 kHz, 16/24-bit, sync-timed by the driver |
| Analog outputs (RCA, headphones) | **work**, with the hardware volume (RCA optionally at a fixed line level); bass and treble shelves, balance and mono on the RCA pair (flat is an exact bypass); headphones plugged in can silence the RCA outputs and the sub (a setting) |
| Optical/coax outputs | **work** (verified by loopback): as the stream is, or volume-controlled (a setting); muted with the player |
| Sub out | **works** (found by test tones; AOUT3's left channel): the Link's own crossover (mono 4th-order Linkwitz-Riley low-pass, 40-200 Hz, level, polarity, a 0-10 ms delay) or full range, and an optional matching high-pass on the RCA outputs; a test tone (left, right, sub) from the page or Home Assistant; 3 dB of headroom for the filters, made up on the DAC. Checked by ear on the Link (2026-12-13): low-pass, full range, crossover, level, polarity and the RCA high-pass; at a positive sub level near full volume, loud bass clips (as the settings help says) |
| RCA line input → Music Assistant Live Input | **works** (a radio on it played cleanly on another speaker): 24-bit, an input gain setting, its peak on the page and a clipping sensor in Home Assistant |
| Local monitor | **works** (a setting, off by default; checked on the Link with a radio): the input plays on the Link's own outputs, about 60 ms behind, while no Music Assistant is connected or whenever nothing else plays |
| Optical/coax inputs | **work** (verified by loopback), with plug detection for automatic selection; a digital input with no PCM (off, or Dolby/DTS) is muted, and automatic tries the other digital input, then falls back to RCA meanwhile |
| Volume knob, action button, LED ring | **work**: volume (this player's or the group's), play/pause (or mute), two presses for the next track and three for the previous, a 10 s hold to reset the network, lights for start-up, volume, muted, no network, the reset and the phone setup ([The lights](#the-lights)) |
| Headphone detection | **works**: the headphone output is muted while nothing is plugged in |
| Home Assistant | **works**: discovered and adopted as an ESPHome device (encrypted), settings and status as entities, Music Assistant pairs through it by itself, the Link's clock and timezone from it |
| Settings page (`http://<link>/`) | **works**, in six tabs (Home, Sound, Inputs, Device, Network, System; a menu on the left on a wide screen), with rarely needed fields folded under *Advanced*, unsaved changes marked, and tone and sub changes applied as you move them: volume, mute and playback controls, pairing with Music Assistant by a code (no Home Assistant needed; paired with Music Assistant 2.10.9 on 2026-12-21), inputs (gain, local monitor), Bluetooth audio (on or off, pairing, forgetting a phone), RCA fixed/variable, optical/coax fixed/variable, sub out, tone, a test tone, volume limits, the maximum sample rate, knob/button/LEDs (visualizer, status light, button colour), network with automatic revert (IPv6 on or off), Wi-Fi scan, test and country, the phone setup (Bluetooth and the setup Wi-Fi network) on or off, remote syslog, optional password; CPU, temperature and throttling readings; the line-in's level; audio glitch counts; why the player last restarted; a diagnostics download |
| Updates and backup | **work** (tested on the Link, 2026-12-18): the whole system (the kernel image, the Alpine root and the player) through the Link's two slots: a release's system bundle, or an uploaded bundle or player, goes into the slot that does not run (the unit's own configuration, SSH keys included, stays on userdata, shared by both slots); the Link reboots into it on trial and keeps it once it has run a minute with its parts up (the page, Home Assistant's API, the sound card, and the network when it had one). It goes back to the old slot by itself when the player keeps crashing, when its parts never come up (checked: back in one reboot), or when it never gets that far, since the bootloader boots a slot on trial three times at most (checked: a root that never started, reset by the watchdog, back after three tries). *Go back* boots the other slot at any time; without a page password, an install, a rollback, a factory reset or a first page password waits for a press of the action button; the settings as a file and back, the passwords only when asked |
| Latency | **measured**: 1.745 ms analog round trip, applied to output and input timestamps |
| Wi-Fi | **works**: MediaTek's MT7668 driver ported to mainline, Alpine's wpa_supplicant (WPA2, WPA3, open; 2.4 and 5 GHz); automatic Ethernet/Wi-Fi switching; scan and test from the settings page |
| Hi-res (88.2/96 kHz) | **works**: the DACs switch to double-speed mode for a 88.2 or 96 kHz track (kernel patch 2002; checked on the Link: the registers, the line-in unaffected, S/PDIF at 96 kHz through a coax loopback, a 96 kHz tone and chord heard clean on the headphones). Higher rates are resampled to 48 kHz by Music Assistant; *Maximum sample rate* can keep everything at 48 kHz |
| Setup from a phone | **works** (tested through Home Assistant and a Bluetooth proxy): a Link without a network offers Improv Wi-Fi over Bluetooth LE, open to any phone until it has been set up, then only after a press of its action button; the new network is tried and kept only once the Link has an address on it ([docs/setup-from-a-phone.md](docs/setup-from-a-phone.md)). Also set up with the Home Assistant phone app and a real press of the button (2026-12-13), the app showing the Link by name. The improv-wifi.com web client (Chrome or Edge with Web Bluetooth) is not yet tried. Beside Bluetooth, an open **setup Wi-Fi network** ("Echo Link Setup *xxxx*", a captive portal at 10.94.173.1) whose page joins your network the same way, the button first on a Link that was set up: **works** on the Link (started, scanned, joined a 5 GHz network beside it); from an iPhone (2026-12-16): the captive portal opened by itself on the Link's page, and the Link's other addresses (LAN, USB) answered only with the setup's refusal |
| Bluetooth audio | **works with an iPhone** (2026-12-16: paired from the page, played, the volume followed both ways; the hand-overs between the phone and Music Assistant made quick the same day; a video's lip sync good; the button's keys and an Android phone not yet tried): an A2DP sink on the kernel's own Bluetooth stack, no BlueZ: SBC at 44.1 or 48 kHz (our own decoder, within a few LSB of BlueZ's in every mode), AVRCP absolute volume both ways and the action button's play, pause, next and previous, delay reporting so a phone's video waits for the sound, a drift-corrected buffer, pairing ("just works") only in a 2-minute window opened from the page or Home Assistant, only paired phones let in. Off by default. Checked on the Link: classic Bluetooth on beside the phone setup's LE (each keeps the radio while the other lets go), the device class and name, the pairing window (discoverable, bondable, its light), the unit's own Bluetooth address from Amazon's factory data (the chip's is a placeholder) kept across power-ups and reboots (kernel patch 7003). The protocols are unit-tested and fuzzed ([docs/daemon.md](docs/daemon.md#bluetooth-audio-bt_audiocpp)) |

## Unlocking

The Link only boots Amazon-signed bootloaders and images. The unlock is **R0rt1z2's kamakiri for the Echo Link**,
with its procedure in [his Echo Link thread on XDA Developers](https://xdaforums.com/t/unlock-root-twrp-unbrick-amazon-echo-link-2018-sapphire.4813682/). Built
on the MediaTek boot ROM exploit (xyzz and chaosmaster), it leaves the Link with an unlocked bootloader (lk), its
flashing mode (fastboot) and a recovery system (TWRP). [bboe's firebreak](https://github.com/bboe/firebreak), the installer R0rt1z2 has approved for it, downloads and runs it
in one command, `uvx firebreak@latest backup`, which also backs the Link up first ([docs/install.md](docs/install.md)).
*This project does not ship, wrap or repeat the unlock*: ask in the thread if it goes wrong, and about firebreak in
its own repository.

On an unlocked Link our image goes into the boot partition (`boot_a`, and `boot_b`) from fastboot, and the Link
boots it by itself from then on; Fire OS stays on its system partitions, unused, and firebreak can put it back.
How the boot works and what had to be found for it (the bootloader hands the kernel no ramdisk; every Link seen has the
same factory Ethernet MAC; updates go through the Link's two slots, with a way back by itself):
[docs/boot-chain.md](docs/boot-chain.md).

## How it fits together

```
 Music Assistant ──Sendspin (WebSocket, Noise-encrypted)──▶ sendspin-link ──ALSA PCM0──▶ CS42526 DACs ──▶ RCA out,
        ▲                                                      │  (crossover)        │                 SUB OUT,
        │                                                      │    ▲               └─▶ CS8406       headphones
        │                                                      │    │                   optical/coax out
        │                                                      │    └──ALSA PCM1◀── CS8422 (SRC, input select)
        └──────── Live Input (source@v1, FLAC 48 kHz) ◀────────┘                       ▲     ▲      ▲
                                                                                    RCA in  optical coax
 knob, button, plugs ──evdev──▶ sendspin-link ──▶ volume, play/pause    LED ring ◀── sysfs (AW9120)

 Home Assistant ──ESPHome native API (Noise)──▶ sendspin-link ◀──HTTP── browser (settings page)
        └── hands the Sendspin pairing token to Music Assistant, which pairs by itself
 phone app / Bluetooth proxy ──Improv over BLE (no network only)──▶ sendspin-link ──▶ link-net (Wi-Fi, on trial)
 phone ──A2DP (SBC) + AVRCP over Bluetooth (optional, paired)──▶ sendspin-link ──▶ the outputs
```

- **sendspin-link** ([docs/daemon.md](docs/daemon.md)): one C++ daemon on the official
  [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp) library (player, source and controller roles), talking
  only to the kernel: raw ALSA ioctls for output, capture and the mixer, sysfs for the LEDs, evdev for the knob,
  the button and the plug switches, its own small mDNS responder (`_sendspin._tcp` and `_esphomelib._tcp`). It also serves
  the settings page and the ESPHome API itself, runs the sub out's crossover, and serves the Improv setup and,
  optionally, Bluetooth audio from a phone through the kernel's Bluetooth sockets and management interface (no
  BlueZ). One static binary.
- **Settings** ([docs/settings.md](docs/settings.md)): the page, its files on userdata, the network's
  try-then-confirm changes, the password, the JSON API.
- **Home Assistant** ([docs/home-assistant.md](docs/home-assistant.md)): the ESPHome device, its entities, the
  encryption key Home Assistant sets, Music Assistant's pairing through it.
- **Setup from a phone** ([docs/setup-from-a-phone.md](docs/setup-from-a-phone.md)): when the setup is offered,
  who may use it, the button, the time limits, and how a new network is tried before it is kept.
- **The kernel** ([docs/kernel.md](docs/kernel.md)): Linux 6.18 LTS with patches for the Link (device tree, audio
  front end and codecs, LEDs, Wi-Fi, Bluetooth, thermal), its initramfs and the boot image builder.
- **Linux** ([docs/linux.md](docs/linux.md)): Alpine's minirootfs, busybox init, a boot script (the watchdog, the
  network, the filesystem check), the network reset, Dropbear for SSH.
- **The boot** ([docs/boot-chain.md](docs/boot-chain.md)): what the unlock leaves, our image in `boot_a`/`boot_b`
  with its initramfs built into the kernel, the two slots and how updates use them, the factory Ethernet MAC every
  Link seen shares and the one we give it instead, reboots and recovery; nothing of Amazon's is in this repository.
- **The hardware** ([docs/hardware.md](docs/hardware.md)): chips, partitions, the sound card's wiring, input
  selection, LED layout, the knob.
- **Findings** ([docs/findings.md](docs/findings.md)): what was learned, including the dead ends.
- **Upstream** ([docs/upstream.md](docs/upstream.md)): the other projects' bugs worked around here, and the reports
  drafted for them.
- **Roadmap** ([docs/roadmap.md](docs/roadmap.md)): what is open, and the findings of the code reviews and how
  each was handled.

## Using it

Day to day, once installed:

- **After a power cut** it comes back by itself: the action button pulses blue while the kernel starts, then the
  knob ring shows "ready" (it fills, flashes and fades), then two pulses when Music Assistant connects
  ([The lights](#the-lights)).
- **No Ethernet?** A Link with no network offers its setup two ways
  ([docs/setup-from-a-phone.md](docs/setup-from-a-phone.md)): over Bluetooth, in the Home Assistant app (Settings,
  Devices & services, Add device); and as an open Wi-Fi network, "Echo Link Setup *xxxx*": join it from any phone
  or laptop, and its page (the phone's "Sign in to the network", or `http://10.94.173.1/`) scans for your network
  and joins it. A new Link offers both after 20 s without a network; one that has been set up (adopted by Home
  Assistant, given a password, or ever on a network) waits 10 minutes, then takes a new network only after a press
  of its action button while the ring shows that it waits. Both are off at all other times; the setup network sends
  your Wi-Fi password unencrypted, so use it where nobody you don't trust is in range.
- **In Home Assistant** add the discovered "Echo Link" (Settings, Devices & services). Music Assistant then pairs
  with the player by itself, and the Link's settings and status are entities. See
  [docs/home-assistant.md](docs/home-assistant.md).
- **In Music Assistant** the Link is a player like any other (and in Home Assistant through the Music Assistant
  integration). Its line input appears as *Sendspin Source (Echo Link)*: Music Assistant starts it on the Link
  itself when it hears a signal; play it elsewhere by selecting it on another player or grouping.
- **The knob** turns the Link's volume (clockwise is up) and shows it on the ring; **the button** plays and pauses
  whatever the Link's group is playing (or mutes, or nothing: a setting). While a phone setting the Link up waits
  for it, a press goes to the phone instead. **Held 10 s** (the ring fills from 3 s), it resets the network to DHCP
  and automatic and clears the settings page's password: the way back for a Link its network settings stranded (a
  network change on trial at that moment is dropped).
- **Settings**: `http://echo-link-xxxxxx.local/` (`xxxxxx`: the last six digits of the Link's Ethernet MAC; your
  router's client list shows the name too), or its address. Six tabs: **Home** (volume, playback, status, the
  input, Bluetooth pairing), **Sound**, **Inputs**, **Device**, **Network** and **System**. In them: inputs (input gain, local monitor), RCA
  outputs fixed or volume-controlled, the sub out (crossover, level, polarity, delay, RCA high-pass), tone and
  balance, a test tone, maximum and start-up volume, knob, button and lights, the network (Ethernet or Wi-Fi, with a
  scan and a test join, IPv6; changes revert unless confirmed), the phone setup on or off, remote syslog, a
  password; updates of the player, a settings backup, a factory reset. Most of them are also entities in Home
  Assistant ([the list](docs/home-assistant.md#entities)).
  See [docs/settings.md](docs/settings.md). Where the line input plays when it hears a signal is Music
  Assistant's setting (the Link player's *Source autostart target*).
- **SSH**: `ssh root@echo-link-xxxxxx.local` with a key added on the settings page (*System*: *SSH keys*) or put
  there at install; the keys are kept with the unit's settings, so updates leave them. `killall sendspin-link` restarts the daemon,
  `reboot` the Link.

## The lights

The action button has a colour LED; ten white LEDs sit round the knob, from 7 o'clock clockwise to 5 o'clock (none
at 6 and 12). Most of the time all of them are dark: the Link lights up to answer something you did, or to ask for
something.

| What you see | What it means |
|---|---|
| **Starting up** | |
| The button pulses blue, with a short cyan blink each second | the kernel is starting (the LED driver's own pulse, as Amazon's); also during a software reboot |
| The ring fills round clockwise, the button teal; a bright flash, then everything fades | "ready": the player has started; the volume follows |
| Two quick pulses of the ring and the button | Music Assistant connected (and its clock is synced); once each time it connects. If it connects during "ready", the pulses come straight after it, before the volume |
| **In use** | |
| The ring lit from 7 o'clock clockwise, for 2 s | the volume, 10 % a light (the last one dimmer for part of it); a faint light at 7 o'clock alone is volume 0. Shown when the knob turns and when Music Assistant changes the volume; *Show the volume* (settings page) turns it off, *Brightness* (*Light brightness* in Home Assistant) dims the white lights |
| Everything dark | the normal state, playing or not |
| A soft bar on the ring moving with the music, or the ring pulsing on the beat | the *Ring visualizer* (settings page, off by default), while the Link plays |
| The whole ring breathes together, slowly (every 3 s) | muted (the button, Home Assistant or Music Assistant); a press of the button or a turn of the knob unmutes |
| Alternate lights of the ring on, swapping every second (a tick-tock) | no network: for 5 s the Link has had no address on a live link (the cable out with no Wi-Fi to move to, Wi-Fi lost). It stops when the network comes back |
| The button dim green, the ring dark | the same, with *Status light* on (settings page or Home Assistant, off by default): all is well, Music Assistant connected and its clock synced. It goes dark when the connection is lost; the other lights show over it, and *Brightness* dims it |
| The button dimly in a colour, the ring dark | *Button colour* on (off by default): the dominant colour of what plays, from its cover art (Music Assistant's colour role), while it plays; then the status light again |
| **The action button held** | |
| From 3 s: the button blinks amber, the ring fills round | keep holding for the network reset at 10 s; let go before then and nothing happens |
| Three green flashes of the button and the ring | done: the network is DHCP and automatic again, the settings page has no password; they show even if you're still holding, then the button stays dark until you let go |
| **Bluetooth audio** | |
| Two lights opposite each other circle the ring anticlockwise, the button blinks blue twice a second | pairing is open (2 minutes, from *Pair a phone* on the settings page or Home Assistant): pick the Link in the phone's Bluetooth settings. It closes once a phone has paired |
| **Setup from a phone** (only while the Link has no network) | |
| The button breathes blue, slowly (every 3 s) | the setup is offered: over Bluetooth, and (with *Setup Wi-Fi network* on) as its own Wi-Fi network |
| The button pulses blue once a second, a light runs round the ring | a phone is connected and the Link waits for a press of its action button: press only if **your** app asks for it |
| Two green flashes of the button | the press was taken for the phone |
| A bright light spins round the ring for 3 s, the button white | "identify": the phone or Home Assistant asked which device this is |
| **The Link waits for the button** | |
| The whole ring and the button (purple) blink together, twice a second | something asks to take the Link over, and a press confirms it: press only if **you** asked for it. Without a page password: an update, going back, a factory reset, forgetting Home Assistant's key, a first password, an SSH key, the update source (up to 30 s). Password or not: joining a network from the setup access point on a Link that was set up (up to 30 s), and a Sendspin server pairing by code (up to a minute). Two green flashes take the press |

Not from this project:

- **The button at power-up** sends the bootloader to fastboot, for recovery
  ([docs/hardware.md](docs/hardware.md#the-action-button-at-power-up)). Unplug the power to leave it.
- **Amazon's own patterns** (for example the button blinking orange, Alexa waiting to be set up): the Link runs
  stock Fire OS, put back through TWRP.

The ring faces the room and the button is on the back, so the ring carries everything that matters; the button
repeats what it can. Several states at once: the ring shows the wait for the button first, then a phone waiting,
then Bluetooth pairing, then no network, then muted. With the status light off, nothing shows that Music Assistant isn't connected: the settings
page and Home Assistant show that. The patterns are drawn in `src/led_frames.cpp` (and tested
against this table); the LED layout is in [docs/hardware.md](docs/hardware.md#leds).

## Installing

Installing from scratch: [docs/install.md](docs/install.md). In short: unlock the Link and back it up with
[firebreak](https://github.com/bboe/firebreak) (`uvx firebreak@latest backup`); take the boot image and the Linux root from a
[release](https://github.com/apnar/sendspin-link/releases) (or build them); write the image to `boot_a` and
`boot_b` from fastboot; put the root on userdata from TWRP; reboot; add the Link in Home Assistant (Music Assistant
pairs through it), or pair by hand ([docs/daemon.md](docs/daemon.md#pairing-with-music-assistant)). After that, updates come from the settings page.
Releases are built by CI from the tagged source and signed offline with the project's release key
(`keys/`), which a Link checks before it installs one ([docs/releasing.md](docs/releasing.md)); where
each binary's source is: [THIRD-PARTY.md](THIRD-PARTY.md).

## Building

```sh
git clone --recurse-submodules https://github.com/apnar/sendspin-link
cd sendspin-link

# the daemon for Linux on the Link (zig 0.13: clang + libc++ + musl, fully static)
ZIG=/path/to/zig cmake -S . -B build-link -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-link.cmake -DSL_TARGET=link \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
ZIG=/path/to/zig cmake --build build-link          # -> build-link/sendspin-link (+ .stripped, for the root)

# the Alpine root (downloads Alpine's minirootfs and packages, checks their hashes and signatures)
sudo linux/build-rootfs.sh

# the kernel and its boot image, on an x86_64 host (aarch64-linux-gnu-gcc, a host gcc, make, flex, bison, bc, patch, libssl-dev;
# downloads and checks Linux, busybox, e2fsprogs and kexec-tools)
cd kernel && ./fetch.sh && ./build.sh && ./mkfull.sh && cd ..
                                                    # -> kernel/out/boot-mainline-full.img
# (DEBUG=0 ./mkfull.sh leaves out the bring-up aid: the root shell on the USB serial port)

# a system bundle for the settings page's update (what a release publishes: DEBUG=0 above; it runs the root's ARM
# player for its version, so on an x86 host it needs qemu-arm, or VERSION=...)
tools/make-bundle.sh sendspin-link-system.tar
```

A PC build of the daemon, with stand-ins for the hardware, runs against a real Music Assistant, serves the settings
page (port 8080) and runs the ESPHome API test ([docs/daemon.md](docs/daemon.md#building)):

```sh
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 && cmake --build build-host
pip install aioesphomeapi && python3 tests/esphome_api_test.py build-host/sendspin-link

# the fuzzers and the C++ tests, with clang's sanitizers
cmake -S . -B build-fuzz -DSL_FUZZ=ON -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_POLICY_VERSION_MINIMUM=3.5 && cmake --build build-fuzz
ctest --test-dir build-fuzz && fuzz/run.sh gatt 300 4
tests/host-snapshots.sh && python3 -I tests/web_api_test.py build-host/sendspin-link
tests/link-net/run.sh && tests/link-update/run.sh
```

The parsers that take network or radio input (the settings page, the ESPHome API, mDNS, the settings forms, a
backup to restore, the Bluetooth GATT server and Improv's packets, and Bluetooth audio's SDP, AVDTP, AVRCP, media
packets and SBC frames) have libFuzzer harnesses in `fuzz/`. Unit tests with sanitizers cover the SBC decoder
against BlueZ's (stored streams in every mode), Bluetooth audio's protocols and its drift resampler, Improv's rules, the sub out's crossover and the tone controls, the DAC's volumes, the LED animations, the WPA2 key
derivation, mDNS, the clock and timezone, backups, the audio threads' deferred log and the settings page against the
settings' table. Snapshot tests
hold what Home Assistant and the settings page see; a route test drives the page's API (the Host check, the
password and its lockout, the limits, the action button's gate, the setup access point's rules), and
python-zeroconf reads the mDNS replies. `link-net` (the network's trial
logic, the setup access point, the watchdog) and `link-update` (updates and rollback) run against stub tools.
clang-tidy, shellcheck and ruff are clean, and CI runs all of it on every push, the player and its tests also under
ThreadSanitizer, and the Link's binary once under qemu; a release is made only when all of it passes:
[docs/daemon.md](docs/daemon.md#checks). The sources are pinned (dependencies by commit, the kernel and tools by
sha256, Alpine's packages against `linux/packages.lock`, the workflows' actions by commit), and a weekly workflow
builds the kernel and the root from scratch to show any drift. CI builds the fuzzers; they are run locally after a
major change.

## Repository layout

```
src/                    sendspin-link: app (the parts and the main loop), settings + settings_schema (each
                        setting once), ha_bridge (Home Assistant's entities), net_control (link-net),
                        clock_sync, alsa_output + crossover.h (the sub out, tone), alsa_capture, updater + backup,
                        link_hw + link_leds +
                        led_frames + link_controls (the Link's hardware), web_ui + web_page.h (the settings
                        page), esphome_api, mdns_responder, improv + gatt_server + ble_peripheral (the setup
                        from a phone), bt_radio (the Bluetooth controller, shared), bt_audio + bt_sdp + avdtp +
                        avrcp + sbc_decoder + drift_resampler.h (Bluetooth audio), board + sub_hw (which Echo
                        it runs on; the Sub's hardware), ssh_keys, options, util/ (shared helpers),
                        host_audio.h (PC stand-ins):
                        docs/daemon.md#source-layout
sendspin-cpp/           the Sendspin library (submodule, Apache-2.0)
cmake/                  zig cross toolchain for the Link
kernel/                 the mainline kernel: fetch.sh, build.sh, patches/ (+ mkpatch.sh), dts/, config/, initramfs/, mkfull.sh +
                        mkboot.py (the boot_a/boot_b image), dev/ (porting tools: kexec-into.sh, register tools)
linux/build-rootfs.sh   builds the Alpine root (linux/packages.lock: the packages it should install)
linux/overlay/          inittab, link-boot, link-down, link-net (network, trial and revert, the setup access
                        point, the watchdog), link-bt (the Bluetooth driver), link-alive (restarts a hung daemon),
                        link-update + link-slot (updates through the two slots), the
                        daemon's run script
tools/ma-pair.py        pairs the player in Music Assistant with its token (without Home Assistant)
tools/make-bundle.sh    a system bundle (the boot image and the root) for the settings page's updates
tools/release-assets.sh a release's files (the bundle, the first-install files, package lists, licenses)
tools/release-sources.py  where each Alpine package a release carries has its source (aports at its commit)
tools/sign-release.sh   fetches a draft release for testing, then signs it offline and publishes it
keys/                   the release keys' public halves (one in use, one cold), built into every root
tools/wifi-firmware.py  the Wi-Fi firmware from Amazon's update file, where the Link's system partition is gone
tools/shellcheck.sh     shellcheck over every script (CI)
tests/                  esphome_api_test.py (the ESPHome API against aioesphomeapi), web_api_test.py (the
                        page's routes), mdns_interop_test.py (python-zeroconf), the C++ unit tests (ctest;
                        data/sbc: SBC streams and BlueZ's decoding of them),
                        snapshots/ + snapshot.py (what Home Assistant and the page see), link-net/ and
                        link-update/ (the scripts against stub tools)
fuzz/                   libFuzzer harnesses (HTTP, ESPHome API, mDNS, settings forms, backups, Bluetooth GATT,
                        Bluetooth audio), seeds,
                        run.sh
.github/workflows/      ci (the Link and PC builds, the tests, ThreadSanitizer, the fuzzers built,
                        clang-tidy, shellcheck, ruff), release (for a tag: tools/release-assets.sh's files,
                        the bundle staged as a Link would; a pre-release for an -rc tag),
                        system (weekly: the kernel, the root and a release's files from scratch)
docs/                   everything found
```

## Not affiliated, no warranty

Amazon, Echo, Echo Link, Alexa and Fire OS are trademarks of Amazon.com, Inc. or its affiliates; this project is
not endorsed by or affiliated with Amazon. It contains no Amazon software: the boot image builds a header with the stock boot
image's fields, the Wi-Fi and Bluetooth firmware is copied on the device from its
own system partition (or extracted by `tools/wifi-firmware.py` from Amazon's update file, which you download), and the drivers ported from Amazon's GPL kernel source are GPL-2.0. Use at your own risk.

## Credits

- [Sendspin](https://github.com/Sendspin) and [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp), and
  [Music Assistant](https://github.com/music-assistant), for the protocol, the library and the server.
- [R0rt1z2](https://github.com/R0rt1z2), for the Echo Link's unlock (kamakiri for the Echo Link, kaeru, and the TEE payload with Ben Grisdale),
  and xyzz and chaosmaster, for the MediaTek boot ROM exploit it is built on (amonet, kamakiri).
- [bboe's firebreak](https://github.com/bboe/firebreak), which runs that unlock, backs a Link up and puts Fire OS
  back.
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
