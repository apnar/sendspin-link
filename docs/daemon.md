# sendspin-link, the daemon

One process, built on the official [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp) library (a pinned git
submodule), with three of its roles:

- **player**: [Music Assistant](https://www.music-assistant.io/) plays to the Link;
- **source** (Sendspin `source@v1`): the Link's line input goes to the server, and Music Assistant's *Sendspin
  Source* plugin turns it into a **Live Input** that plays on any player or group;
- **controller**: the action button plays and pauses.

Three builds (`SL_TARGET`): `link` (Linux on the Link: one static armv7 musl binary), `android` (the Fire OS rescue
mode), `host` (a PC, with stand-ins for the hardware, for protocol tests against a real server).

## Options

```
sendspin-link [options]
  -n NAME       name shown in Music Assistant (default "Echo Link")
  -d DIR        state folder: identity, pairing, volume (default /data/local/sendspin-link)
  -s URL        also dial this server (ws://host:port/sendspin)
  -p PORT       our WebSocket port (default 8928)
  -o OUTPUT     alsa (default: straight to the DACs, the stream's own rate) or opensl (Android's AudioFlinger)
  -l MS         output latency below the output, ms (default 0.3 for alsa: the DAC's share of the measured round
                trip; 80 for opensl)
  -c DEVICE     line-in capture: ALSA PCM device on card 0 (default 2); -1 = no source role
  -i INPUT      auto (default: optical or coax while plugged, else RCA), rca, optical or coax
  -t DBFS       signal-present threshold (default -50)
  -k STEP       volume points per knob step (default 2)
  -w PORT       the settings page's port (default 80; 8080 on a PC build; 0: none)
  -e PORT       the ESPHome API's port, for Home Assistant (default 6053; 0: none)
  -N FILE       the network settings, Linux on the Link (default /data/sendspin-linux/network.conf)
  -m            no mDNS announcement
  -H HOST       mDNS host name, Linux build (default echo-link: echo-link.local)
  -L            measure the analog round trip with the line out wired to the line in, then exit
  -v            info logging (-vv debug); info shows the Pairing PSK on first boot
```

`-n`, `-i`, `-t` and `-k` are only defaults: `settings.conf` in the state folder, which the settings page writes,
wins over them. The settings, the page and its API: [settings.md](settings.md).

## Output (`alsa_output.cpp`)

Straight to card 0 PCM 0, the TDM link into the CS42526's DACs, where Amazon's HAL plays too:

- **at the stream's own rate**: the player advertises FLAC at 48, 44.1, 96 and 88.2 kHz, 24 and 16 bit (and PCM
  48 kHz/16). Music Assistant sends the source's own format when it can (a CD-quality library arrives as 44.1 kHz,
  and plays at 44.1 kHz): nothing is resampled;
- 16, 24 (packed) or 32-bit in, S24_LE out, the stereo pair on all three DAC pairs;
- 10 ms periods, 40 ms in the DMA buffer (the HAL's own buffer was 32 ms); silence between streams keeps the clock
  running; a format change plays out what was taken, then reopens;
- **timed by the driver**: after each period, what ALSA still holds ahead of its last real frame
  (`SNDRV_PCM_IOCTL_DELAY`) is when that frame leaves, plus `-l` for the DAC itself. Frames dropped at a stream
  end or a format change are reported as played (sendspin-cpp counts them as queued until they are).

The volume is the CS42526's own attenuator (`link_hw.cpp`), restored at start from `<state>/volume` (the library
starts every run at 0 and reports that to the server, which would otherwise take it).

## Line input (`alsa_capture.cpp`)

Card 0 PCM 2 (the CS8422's SRC output, 48 kHz stereo), read with raw ALSA ioctls in 20 ms periods. Android's
audio policy maps no recording source to the Link's line input (stock Fire OS reaches it through Amazon's own
routing in Java), so capture never went through Android, even in the Fire OS mode. Each period is stamped with
its capture time from the driver's delay, less 1.445 ms for the ADC and the SRC. The RMS level drives the
signal-present report (100 ms above the threshold = present; below it for the silence setting, 3 s by default =
absent), which Music Assistant's plugin can use to
start the Live Input on its own.

The input is chosen by the CS8422 (`-i`; `auto` follows the plug detects every second).

## Discovery

- Linux: a small mDNS responder (`mdns_responder.cpp`): `_sendspin._tcp` with PTR, SRV, TXT (`path=/sendspin`) and
  the host's A record, announced at start and when the address changes, answers to queries (multicast, or unicast
  for QU questions and one-shot resolvers), goodbye at exit. Multicast is sent by interface (`IP_MULTICAST_IF`).
- **After a lost connection** the Linux build withdraws `_sendspin._tcp` (a goodbye, then 15 s of silence about it)
  and announces it again: 5 s after the drop, then 1, 2 and 5 minutes apart, and every 5 minutes until a server is
  back. Music Assistant (aiosendspin) treats a connection that dropped with no goodbye and no playback as a finished
  session: it does not redial, and ignores mDNS updates for the same service until the service is removed and added
  again. Cut off from Music Assistant for 15 minutes, the Link was never dialled again; with the cycle, Music
  Assistant was back 46 s after the network was. An unpair in Music Assistant still holds (that block outlives a
  removal).
- Fire OS: Android's `mdnsd` through `libmdnssd.so` (`mdns_android.cpp`).
- `-s` dials a known server as well. sendspin-cpp also dials back the last server it played for.

## Pairing with Music Assistant

With Home Assistant (2026.11 or later) and Music Assistant (2.10.9 or later), adding the Link in Home Assistant is
enough: Music Assistant pairs through it by itself ([home-assistant.md](home-assistant.md)). By hand:

Sendspin players pair with a token. sendspin-link writes it to `<state>/pairing-token` (mode 0600) on first start
and never logs it (sendspin-cpp logs the Pairing PSK at info level, so the default log level is warnings).
`tools/ma-pair.py` runs Music Assistant's player setup flow with it:

```sh
ssh root@<link> cat /data/local/sendspin-link/pairing-token | \
    MA_TOKEN=<Music Assistant API token> python3 tools/ma-pair.py --url ws://<ma-host>:8095/ws <client id>
```

The client id is in the daemon's log (`client id …`). Once paired, the player appears in Music Assistant (and in
Home Assistant through its Music Assistant integration).

Notes on Music Assistant 2.10's Sendspin Source plugin, as seen:

- the Live Input is listed as "Sendspin Source (<name>)" on the Link's own player only; to play it elsewhere, select
  it on that player through the API (`players/cmd/select_source` with the source id
  `sendspin_source://audio_source/<client id>`), or group the players;
- it auto-starts the Live Input on the Link's own player when the signal appears.

## LEDs and controls (`link_hw.cpp`)

- The boot animation (a comet round the ring, the button breathing teal) is stage0's; the daemon ends it.
- "ready" at start: the ring fills clockwise, flashes, fades, then shows the volume.
- "connected": two pulses once a server session is up and its clock synced (after "ready" if it comes during it).
- The volume: a bar filling clockwise from 7 o'clock to 5 o'clock, the last LED dimmed by the remainder, for 2 s
  after each change (the knob's at once; a server's after a running flourish).
- The knob: clockwise is up, `-k` points per step, reported to the server as this player's volume.
- The button: play/pause (pause while audio arrived in the last 1.5 s, else play), through the controller role.

## Latency: `sendspin-link -L`

With the Link's RCA output wired to its RCA input, and the daemon not running (`touch /run/sendspin-link.hold;
killall sendspin-link`): white-noise bursts go out through the output, come back through the capture, and are found
by cross-correlation. It prints what is left between "leaves at" (the output's model, `-l` 0) and "captured at"
(the capture's model, with its 1.445 ms): the output's share. The first run, before the capture had its share,
gave 1.745 ms for the whole round trip.

## Building

```sh
git submodule update --init

# Linux on the Link (zig 0.13 as the cross compiler: clang, libc++ and musl in one)
ZIG=/path/to/zig cmake -S . -B build-link -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-link.cmake -DSL_TARGET=link \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
ZIG=/path/to/zig cmake --build build-link
$ZIG objcopy --strip-all build-link/sendspin-link build-link/sendspin-link.stripped

# Fire OS (rescue mode): Android NDK r27c (C++20), armv7, API 24
cmake -S . -B build-android -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
    -DANDROID_ABI=armeabi-v7a -DANDROID_PLATFORM=android-24 -DANDROID_STL=c++_static \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 && cmake --build build-android

# A PC (stand-ins: a simulated output clock, a 440 Hz tone as the line in)
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 && cmake --build build-host
```

On Android, noise-c is built without `_FORTIFY_SOURCE`: its `noise_pattern_expand()` passes `memchr` a length
longer than the pattern table (it stops at the end token first), and bionic's FORTIFY aborts on the length alone.
