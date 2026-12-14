# sendspin-link, the daemon

One process, built on the official [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp) library (a pinned git
submodule), with three of its roles:

- **player**: [Music Assistant](https://www.music-assistant.io/) plays to the Link;
- **source** (Sendspin `source@v1`): the Link's line input goes to the server, and Music Assistant's *Sendspin
  Source* plugin turns it into a **Live Input** that plays on any player or group;
- **controller**: the action button plays and pauses.

Two builds (`SL_TARGET`): `link` (Linux on the Link: one static armv7 musl binary) and `host` (a PC, with stand-ins
for the hardware, for protocol tests against a real server).

## Source layout

| | |
|---|---|
| `main.cpp`, `options.cpp` | the command line, then `App` |
| `app.h`, `app.cpp` | `App`: owns every part; start-up, the main loop (settings applied, status, controls, LEDs, the announce cycle, the volume kept) and stop |
| `app_ha.cpp`, `ha_bridge.cpp`, `ha_keys.h` | Home Assistant: the API's handlers, the entities and their states and commands, the entity keys |
| `app_web.cpp` | the settings page's handlers and its JSON |
| `app_setup.cpp` | the setup from a phone: Improv's hooks |
| `settings.cpp`, `settings_schema.cpp`, `wpa_psk.cpp` | the settings files, each setting defined once, WPA2's key from a passphrase |
| `net_control.cpp` | the network through `link-net`: trials, the Wi-Fi scan and test, a phone's join, the connection's status |
| `updater.cpp`, `backup.cpp` | the player's updates through `link-update` (staged, on trial, rolled back), the settings backup and restore |
| `clock_sync.cpp` | the wall clock: Home Assistant's time and zone, the hand-over to NTP |
| `system_info.cpp`, `status.h` | the System panel's readings; the status the page and Home Assistant show |
| `player_glue.h` | sendspin-cpp's listeners for the player and source roles |
| `alsa_output.cpp`, `crossover.h`, `alsa_capture.cpp`, `pcm_kernel.cpp`, `alsa_ctl.cpp` | playback (with the sub out's crossover), the line-in, the PCM device they share (`pcm_io.h`), the mixer |
| `link_hw.cpp`, `dac_volume.h`, `link_leds.cpp`, `led_frames.cpp`, `link_controls.cpp` | the Link's hardware: routing, volumes and inputs; the LEDs and their animations; the knob and the button |
| `host_audio.h` | the PC build's stand-ins for the audio and the hardware |
| `esphome_api.cpp`, `web_ui.cpp` + `web_page.h`, `mdns_responder.cpp` | the ESPHome API, the settings page's server and page, mDNS |
| `improv.cpp`, `gatt_server.cpp`, `ble_peripheral.cpp` | the setup over Bluetooth: Improv's rules, the GATT server, the radio |
| `util/` | the clock, the log, files, commands (no shell), text and JSON, network facts, a thread's wake-up |
| `third_party/` | sendspin-cpp's file persistence provider (copied: THIRD-PARTY.md) |

The log: one line an event, with the time (the wall clock once it is set, else seconds since boot), the level and
the part: `12-13 15:12:38.850 I mdns: ...`; sendspin-cpp's own lines (`W sendspin.sync_task: ...`) have no time.

## Options

```
sendspin-link [options]
  -n NAME       name shown in Music Assistant (default "Echo Link")
  -d DIR        state folder: identity, pairing, volume (default /data/local/sendspin-link)
  -s URL        also dial this server (ws://host:port/sendspin)
  -p PORT       our WebSocket port (default 8928)
  -l MS         output latency below the output, ms (default 0.3: the DAC's share of the measured round trip)
  -c DEVICE     line-in capture: ALSA PCM device on card 0 (default 1, "Line In Capture"; the run script finds
                it by name); -1 = no source role
  -i INPUT      auto (default: optical or coax while plugged, else RCA), rca, optical or coax
  -t DBFS       signal-present threshold (default -50)
  -k STEP       volume points per knob step (default 2)
  -w PORT       the settings page's port (default 80; 8080 on a PC build; 0: none)
  -e PORT       the ESPHome API's port, for Home Assistant (default 6053; 0: none)
  -N FILE       the network settings, Linux on the Link (default /data/sendspin-linux/network.conf)
  -m            no mDNS announcement
  -H HOST       mDNS host name (default echo-link: echo-link.local; on the Link sendspin-link-run passes
                echo-link-<the MAC's last three bytes>)
  -L            measure the analog round trip with the line out wired to the line in, then exit
  -v            info logging (-vv debug); info shows the Pairing PSK on first boot
```

`-n`, `-i`, `-t` and `-k` are only defaults: `settings.conf` in the state folder, which the settings page writes,
wins over them. The settings, the page and its API: [settings.md](settings.md).

## Output (`alsa_output.cpp`)

Straight to card 0 PCM 0 ("Playback"), the TDM output into the CS42526's DACs and the CS8406:

- **at the stream's own rate**: the player advertises FLAC at 48 and 44.1 kHz, 24 and 16 bit (and PCM 48 kHz/16),
  and, where the kernel's codec driver takes them (the device's hw_params refined at start: kernel patch 2002),
  FLAC 96 and 88.2 kHz/24 after those. Music Assistant sends a track at its own rate when the player lists it (a
  CD-quality library arrives as 44.1 kHz, a 96 kHz master as 96 kHz) and otherwise at the first, 48 kHz;
- 16, 24 (packed) or 32-bit in, S24_LE out: the stereo pair to the RCA outputs and to the headphones and S/PDIF,
  and the sub out (AOUT3's left channel) from the bass management in `crossover.h`: L+R through a 4th-order
  Linkwitz-Riley low-pass (two cascaded Butterworth biquads, double precision), its level and polarity, and the
  matching high-pass on the RCA pair when asked; sample by sample, so no added delay;
- 10 ms periods, 40 ms in the DMA buffer; silence between streams keeps the clock
  running; a format change plays out what was taken, then reopens;
- **timed by the driver**: after each period, what ALSA still holds ahead of its last real frame
  (`SNDRV_PCM_IOCTL_DELAY`) is when that frame leaves, plus `-l` for the DAC itself. Every frame taken is reported
  played exactly once, also when it never reaches the DAC (dropped at a stream end or a format change, lost to an
  underrun, a write error or a stall): sendspin-cpp counts it as queued until then;
- **glitches**: an underrun prepares the device and writes the same period again into the fresh buffer (a second
  underrun on it loses it). The device is opened non-blocking and waited on with `poll()` in 100 ms steps, so
  stopping never hangs on it; one that takes nothing for a second is dropped and prepared again (a *stall*). A
  format the device refuses is tried again after 2 s, not with every chunk. Underruns and stalls are counted
  (settings page, Home Assistant);
- the thread runs `SCHED_FIFO` (priority 60), and the daemon's memory is locked as it is touched (`mlockall`,
  `MCL_ONFAULT`).

The PCM itself is behind a small interface (`pcm_io.h`, the kernel's in `pcm_kernel.cpp`), shared by the output
and the capture; `tests/alsa_io_test.cpp` runs both against a fake device.

The volume is the CS42526's own attenuator (`link_hw.cpp`, `dac_volume.h`), restored at start from `<state>/volume` (the library
starts every run at 0 and reports that to the server, which would otherwise take it).

## Line input (`alsa_capture.cpp`)

The card's "Line In Capture" PCM (the CS8422's SRC output, 48 kHz stereo), read with raw ALSA ioctls in 20 ms
periods (non-blocking, `SCHED_FIFO` priority 55; an overrun, or 2 s with nothing from the device, starts it again,
and both are counted). Each period is stamped with
its capture time from the driver's delay, less 1.445 ms for the ADC and the SRC. The RMS level drives the
signal-present report (100 ms above the threshold = present; below it for the silence setting, 3 s by default =
absent), which Music Assistant's plugin can use to
start the Live Input on its own.

The input is chosen by the CS8422 (`-i`; `auto` follows the plug switches every second).

## Discovery

- A small mDNS responder (`mdns_responder.cpp`): `_sendspin._tcp` with PTR, SRV, TXT (`path=/sendspin`) and
  the host's A record, announced at start and when the address changes, answers to queries (multicast, or unicast
  for QU questions and one-shot resolvers), goodbye at exit. Multicast is sent by interface (`IP_MULTICAST_IF`).
  The address is the one on the interface link-net reports in use (`/run/link-net.iface`), else the default
  route's (`util/netinfo.cpp`); never the USB gadget's 192.168.7.2, which on Wi-Fi would otherwise come first. The
  instance name is one DNS label whatever it holds ("Dr. X's Link" keeps its dot), cut at 63 bytes.
- **After a lost connection** the daemon withdraws `_sendspin._tcp` (a goodbye, then 15 s of silence about it)
  and announces it again: 5 s after the drop, then 1, 2 and 5 minutes apart, and every 5 minutes until a server is
  back. Music Assistant (aiosendspin) treats a connection that dropped with no goodbye and no playback as a finished
  session: it does not redial, and ignores mDNS updates for the same service until the service is removed and added
  again. Cut off from Music Assistant for 15 minutes, the Link was never dialled again; with the cycle, Music
  Assistant was back 46 s after the network was. An unpair in Music Assistant still holds (that block outlives a
  removal).
- **The same after a restart**: a start with no server after 20 s runs the same cycle. It is a fallback now: the
  daemon's stop says goodbye (sendspin-cpp sends `client/goodbye` with reason `shutdown` and a WebSocket close) and
  `link-down` waits for it before a reboot, so after a restart or a kexec reboot Music Assistant dials within seconds
  with no cycle (2026-12-13: 0.4 s after a restart, 6.6 s into a kexec reboot). Music Assistant also redials a
  player it was playing to however it dropped (a `kill -9` while playing: back in 2 s). What still needs the cycle
  is a drop with no goodbye while nothing plays: a crash, a power cut or a network cut when idle. The log says
  `Music Assistant connected`, `... connection lost` and each cycle (`not dialled for N s`), so how often the
  workaround is used shows there. A workaround for aiosendspin ([upstream.md](upstream.md)).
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

## Settings (`settings_schema.cpp`)

Each setting of `settings.conf` is defined once, in `settings_schema.cpp`: its key, type (text, on/off, a number
with limits, a choice, "last or a number"), whether a change restarts the daemon, and its Home Assistant entity if it
has one (`ha_keys.h` holds the entity keys, which never change meaning). Reading and checking the file and the
page's forms (`settings_apply`), writing it (`settings_pairs`), Home Assistant's entities, their states and their
commands (`ha_bridge.cpp`) all go by that table. To add a setting: a field in `Settings` (`settings.h`), a row in
the table, its form field on the page (`web_page.h`), and what it does (`App::apply_settings` in `app.cpp`).
`tests/settings_page_test` fails when the page and the table disagree (a missing field, other choices, other
limits).

## LEDs and controls (`link_leds.cpp`, `led_frames.cpp`, `link_controls.cpp`)

- While the kernel starts, the LED driver pulses the action button blue (it does so at probe).
- "ready" at start: the ring fills clockwise, flashes, fades, then shows the volume.
- "connected": two pulses once a server session is up and its clock synced (after "ready" if it comes during it).
- The volume: a bar filling clockwise from 7 o'clock to 5 o'clock, the last LED dimmed by the remainder, for 2 s
  after each change (the knob's at once; a server's after a running flourish).
- The knob: clockwise is up, `-k` points per step, reported to the server as this player's volume.
- The button: play/pause (pause while audio arrived in the last 1.5 s, else play), through the controller role.

## Setting up from a phone (`improv.cpp`, `gatt_server.cpp`, `ble_peripheral.cpp`)

Improv Wi-Fi over Bluetooth LE while the Link has no network: [setup-from-a-phone.md](setup-from-a-phone.md). The
radio is on only while the setup is offered; the action button's press goes to a phone that waits for it before
anything else; the ring shows the setup under everything else (`leds_setup`).

Threads: the link's own (`BlePeripheral`: accepts one phone, answers it through the `GattServer`, sends the
notifications), Improv's worker (the rules, and the blocking hooks: a scan, a network change, run with Improv's
lock released), and the main loop (the button's press, the ring). A network change from a phone and the settings
page's network handlers share one lock (`net_change_mu`): one change at a time. At shutdown the web server goes
first (its status reads Improv), then Improv (the radio off), then the link.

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
ZIG=/path/to/zig cmake --build build-link          # -> build-link/sendspin-link, and .stripped beside it

# A PC (stand-ins: a simulated output clock, a 440 Hz tone as the line in)
cmake -S . -B build-host -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 && cmake --build build-host
```


## Checks

Everything that reads from the network is fuzzed, the whole daemon goes through clang-tidy (clang 18 or later, with
its sanitizer runtimes; zig's clang has neither), and the scripts through shellcheck. CI
(`.github/workflows/ci.yml`) runs all of it on every push, with the Link and PC builds.

```sh
# the ESPHome API as Home Assistant drives it (aioesphomeapi), against the PC build
pip install aioesphomeapi && python3 tests/esphome_api_test.py build-host/sendspin-link
python3 tests/web_api_test.py build-host/sendspin-link   # the settings page's routes (standard library only)

# libFuzzer with AddressSanitizer and UndefinedBehaviorSanitizer
cmake -S . -B build-fuzz -DSL_FUZZ=ON -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_POLICY_VERSION_MINIMUM=3.5
cmake --build build-fuzz
fuzz/run.sh esphome 600 2          # TARGET [seconds [workers]]; crashes land in build-fuzz/crash-TARGET/

# the unit tests (built with the fuzzers, or alone with -DSL_TESTS=ON and any compiler)
ctest --test-dir build-fuzz --output-on-failure
#   improv_test         Improv's rules with a stand-in radio (about 25 s)
#   crossover_test      the sub out's crossover: flat sum, silence when off, headroom, glides
#   dac_volume_test     the DAC's volumes, the sub's level and trim (values measured on the Link)
#   settings_page_test  the settings page's forms against the settings' table
#   led_frames_test     the LED animations against the README's table of the lights
#   wpa_psk_test        SHA-1 and WPA2's key derivation against the published vectors

# what Home Assistant and the settings page see, against tests/snapshots (a refactor must not change them)
tests/host-snapshots.sh                       # the PC build
tests/link-snapshots.sh ADDRESS KEYFILE       # a Link (KEYFILE: a copy of its esphome-key)

# link-net's trial logic, online, status and scan, with stub tools and a folder for /
tests/link-net/run.sh

# shellcheck and ruff
tools/shellcheck.sh && ruff check .

# clang-tidy (.clang-tidy), from a native build of the Link target for its compile database
cmake -S . -B build-tidy -DSL_TARGET=link -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DCMAKE_POLICY_VERSION_MINIMUM=3.5 && cmake --build build-tidy
clang-tidy -p build-tidy --warnings-as-errors='*' src/*.cpp src/util/*.cpp
```

| Harness | Input | Checked beyond the sanitizers |
|---|---|---|
| `fuzz_http` | raw HTTP requests to the settings page's server, with and without a password | |
| `fuzz_esphome` | raw connections to the ESPHome API: plaintext frames and every message handler (no key yet), or the Noise handshake (with a key) | |
| `fuzz_mdns` | received mDNS packets | every answer is a well-formed response |
| `fuzz_settings` | settings and network forms, every byte | each saved file reads back to the same settings; nothing bound for `network.conf` (sourced by shell) holds a shell metacharacter |
| `fuzz_gatt` | a run of ATT PDUs from a phone in Bluetooth range (up to and past the 517-byte MTU) through the GATT server into Improv, then every notification; the input as an Improv packet's strings | no response or notification exceeds the MTU; notifications are well formed |

Seeds are in `fuzz/corpus/`; the working corpus grows in `build-fuzz/`. What they found (2026-12-10):

- **`parse_int` accepted a value without digits** (`"\0" "29"`: strtol stopped at the NUL, which looked like the
  end), so the settings page could store a value the file loader then rejected. It now needs the whole string,
  and a digit.
- clang-tidy: **the ESPHome handshake held one lock across its socket reads**, so a client that stalled after its
  first byte held up every other handshake for up to 90 s, and four such connections locked Home Assistant out.
  A connection now has 10 s to finish its handshake (90 s after), handshakes share nothing, and when all four
  slots are taken the oldest connection that never finished its handshake makes room
  (`tests/esphome_api_test.py` 3b).
- By reading: a request with no header lines made the HTTP server's header loop start at a wrapped index
  (`npos + 2`) and read the request line as a header. Harmless, fixed.

Left as they are: `cert-err33-c` (unchecked `fprintf`), musl's `strerror` (thread-safe there), `atoi` on the command
line, `setenv("TZ")` from the time handler (a theoretical race with another thread reading the time zone).
