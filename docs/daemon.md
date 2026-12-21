# sendspin-link, the daemon

One process, built on the official [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp) library (a pinned git
submodule), with these of its roles:

- **player**: [Music Assistant](https://www.music-assistant.io/) plays to the Link;
- **source** (Sendspin `source@v1`): the Link's line input goes to the server, and Music Assistant's *Sendspin
  Source* plugin turns it into a **Live Input** that plays on any player or group;
- **controller**: the action button plays and pauses, skips, and the knob can set the group's volume;
- **color**: the dominant colour of what plays (from its artwork), for the button when *Button colour* is on;
- **visualizer** (only while the *Ring visualizer* is on): loudness, beats and peaks in time with the music, for
  the ring.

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
| `app_bluetooth.cpp` | Bluetooth audio in the App: its start, its turn at the output, the phone's volume, the page's and Home Assistant's actions |
| `settings.cpp`, `settings_schema.cpp`, `wpa_psk.cpp` | the settings files, each setting defined once, WPA2's key from a passphrase |
| `net_control.cpp` | the network through `link-net`: trials, the Wi-Fi scan and test, a phone's join (Bluetooth or the setup access point), the access point itself, the connection's status |
| `updater.cpp`, `backup.cpp` | updates through `link-update` (into the other slot, on trial, kept or gone back from), the settings backup and restore |
| `clock_sync.cpp` | the wall clock: Home Assistant's time and zone, the hand-over to NTP |
| `system_info.cpp`, `status.h` | the System panel's readings; the status the page and Home Assistant show |
| `player_glue.h` | sendspin-cpp's listeners for the player, controller, source, color and visualizer roles |
| `alsa_output.cpp`, `crossover.h`, `alsa_capture.cpp`, `pcm_kernel.cpp`, `alsa_ctl.cpp` | playback (with the sub out's crossover and the RCA pair's tone), the line-in, the PCM device they share (`pcm_io.h`), the mixer |
| `board.cpp` | the board: one interface for an Echo's hardware (`Board`), what each board has (`BoardCaps`: the settings, entities and page sections that go with it), and which board the device tree names (the bootloader picks that tree by the same strings), so one image can serve more than one Echo |
| `link_hw.cpp`, `dac_volume.h`, `link_leds.cpp`, `led_frames.cpp`, `link_controls.cpp`, `button_logic.h` | the Link's board: routing, volumes and inputs; the LEDs and their animations; the knob and the button, and what a press does |
| `sub_hw.cpp`, `echo_board.h` | the Echo Sub's board: the woofer's volume in the samples (`dac_volume.h` `woofer`, the internal codec's line out at Fire OS's gain), its one RGB LED (the Link's animations folded into it, `link_leds.cpp`), the button; its output is `alsa_output.cpp`'s woofer layout (2 channels of the crossover's low-pass, 48 kHz only: Music Assistant is offered 48 kHz alone, Bluetooth's 44.1 kHz is resampled, `drift_resampler.h`). `echo_board.h`: the LEDs and controls both boards share |
| `host_audio.h` | the PC build's stand-ins for the audio and the board (with `-b`, another board's settings and page) |
| `esphome_api.cpp`, `web_ui.cpp` + `web_page.h`, `mdns_responder.cpp` | the ESPHome API, the settings page's server and page, mDNS |
| `improv.cpp`, `gatt_server.cpp`, `ble_peripheral.cpp` | the setup over Bluetooth: Improv's rules, the GATT server, the LE peripheral |
| `bt_radio.cpp` | the Bluetooth controller through the kernel's management socket, shared by the setup and Bluetooth audio |
| `bt_audio.cpp`, `bt_sdp.cpp`, `avdtp.cpp`, `avrcp.cpp`, `sbc_decoder.cpp`, `drift_resampler.h` | Bluetooth audio from a phone: the sockets, pairing and the feed to the output; SDP, AVDTP, AVRCP; the SBC decoder; the clock-drift resampler |
| `util/` | the clock, the log (and remote syslog), files, commands (no shell), text and JSON, network facts (IPv4 and IPv6), a thread's wake-up |
| `third_party/` | sendspin-cpp's file persistence provider (copied: THIRD-PARTY.md) |

The log: one line an event, with the time (the wall clock once it is set, else seconds since boot), the level and
the part: `12-13 15:12:38.850 I mdns: ...`; sendspin-cpp's own lines (`W sendspin.sync_task: ...`) have no time.
The two real-time audio threads never write the log themselves: their lines go into a small fixed buffer, with
their time, and the main loop (or the next ordinary line) writes them (`sl::log::defer_this_thread`; a full buffer
drops lines and says how many). With the `syslog` setting each line also goes to a syslog server (UDP, RFC 3164, facility user, tagged
`sendspin-link`; the name looked up again every minute, so a server that comes later or moves is still reached).

## Options

```
sendspin-link [options]
  -n NAME       name shown in Music Assistant (default: the board's, "Echo Link" on the Link)
  -d DIR        its folder: the configuration (settings, identity, pairing, volume) in DIR/config, the log in
                DIR/log (default /data/sendspin-link)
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
  -N FILE       the network settings, Linux on the Link (default /data/sendspin-link/config/network.conf)
  -m            no mDNS announcement
  -H HOST       mDNS host name (default: the board's, echo-link: echo-link.local; on the Link sendspin-link-run
                passes echo-link-<the MAC's last three bytes>)
  -b BOARD      link, sub, host or none instead of the board the device tree names (on a PC: the stand-ins
                with that board's settings and page)
  -L            measure the analog round trip with the line out wired to the line in, then exit (the Link only)
  -v            info logging (-vv debug); info shows the Pairing PSK on first boot
  -V            print the version and the Linux root level it needs (needs-root=N: options.h ROOT_NEEDED), then exit
```

`-n`, `-i`, `-t` and `-k` are only defaults: `settings.conf` in the configuration folder (`config/`), which the settings page writes,
wins over them. The settings, the page and its API: [settings.md](settings.md).

## Output (`alsa_output.cpp`)

Straight to card 0 PCM 0 ("Playback"), the TDM output into the CS42526's DACs and the CS8406:

- **at the stream's own rate**: the player advertises FLAC at 48 and 44.1 kHz, 24 and 16 bit (and PCM 48 kHz/16),
  and, where the kernel's codec driver takes them (the device's hw_params refined at start: kernel patch 2002) and
  the `hires` setting allows, FLAC 96 and 88.2 kHz/24 after those. Music Assistant sends a track at its own rate
  when the player lists it (a CD-quality library arrives as 44.1 kHz, a 96 kHz master as 96 kHz) and otherwise at
  the first, 48 kHz;
- 16, 24 (packed) or 32-bit in, S24_LE out: the stereo pair to the RCA outputs and to the headphones and S/PDIF,
  and the sub out (AOUT3's left channel) from the bass management in `crossover.h`: L+R through a 4th-order
  Linkwitz-Riley low-pass (two cascaded Butterworth biquads, double precision), its level, polarity and delay
  (0-10 ms, the sub alone), and the matching high-pass on the RCA pair when asked; sample by sample, so no added
  delay for the mains;
- **tone on the RCA pair**, after the high-pass: bass and treble shelves (100 Hz and 8 kHz, ±12 dB, RBJ biquads),
  balance and mono. A boost lowers the pair by as much first, so a loud master cannot clip; flat is an exact bypass
  (tested sample for sample), and changes glide. The headphones and S/PDIF stay as the stream is;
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

The volume is the CS42526's own attenuator (`link_hw.cpp`, `dac_volume.h`), restored at start from `<state>/config/volume` (the library
starts every run at 0 and reports that to the server, which would otherwise take it). The level rules there also
hold the RCA pair at a fixed level (`line_out`), the sub's level and the filters' 3 dB of headroom, the optical and
coax outputs fixed or following the volume (`digital_out`: the CS8406 has no attenuator, so in the samples), mute on
every output, and the RCA pair and sub silenced while headphones are plugged in (`hp_mutes_rca`).

**Who has the output**: a stream from Music Assistant, the **local monitor** or the **test tone**, one at a time
(`App::owner_`). A stream takes it from either of the others at once (their buffered frames dropped, the device
configured again); the monitor's and the tone's frames are never reported to the library as played. The monitor
(`monitor`: `no_server` while no Music Assistant is connected, `idle` whenever nothing else plays, after 5 s so
that Music Assistant's own start of the input comes first) hands each captured period to the output while it has
it, never waiting: about 60 ms behind the input. The test tone (the page or Home Assistant, only while nothing
plays): 1.5 s of 440 Hz on the left, then the right, then 2 s of 50 Hz for the sub, at the player's volume.

## Line input (`alsa_capture.cpp`)

The card's "Line In Capture" PCM (the CS8422's SRC output, 48 kHz stereo, S24_LE: the low byte carries signal),
handed to the source as 24-bit samples (`line_in_bits=16` keeps 16), read with raw ALSA ioctls in 20 ms
periods (non-blocking, `SCHED_FIFO` priority 55; an overrun, or 2 s with nothing from the device, starts it again,
and both are counted). Each period is stamped with
its capture time from the driver's delay, less 1.445 ms for the ADC and the SRC. The RMS level drives the
signal-present report (100 ms above the threshold = present; below it for the silence setting, 3 s by default =
absent), which Music Assistant's plugin can use to
start the Live Input on its own. The peak (held a second) and clipping (a sample at full scale in the last 2 s)
go to the page and to Home Assistant's *Line-in clipping* sensor. The RCA input's gain is the CS42526 ADC's
(`line_in_gain`, -15 to +15 dB; +8, Amazon's, by default).

The input is chosen by the CS8422 (`-i`, the `input` setting; `auto` follows the plug switches every second: the
digital input plugged in, `auto_priority` first when both are, and the other one or RCA while the chosen one
carries no PCM, such as Dolby or DTS, which is muted: the rules in [settings.md](settings.md#the-page)).

## Discovery

- A small mDNS responder (`mdns_responder.cpp`): `_sendspin._tcp` with PTR, SRV, TXT (`path=/sendspin`), and
  `_esphomelib._tcp` for Home Assistant, with the host's A record and AAAA records for its global IPv6 addresses
  (not temporary or deprecated ones; an NSEC names which of the two it has, and withdraws the AAAAs when the last
  goes), announced at start, when the address changes and after a carrier flap, answers to queries (multicast, or unicast
  for QU questions and one-shot resolvers), goodbye at exit. Multicast is sent by interface (`IP_MULTICAST_IF`).
  The address is the one on the interface link-net reports in use (`/run/link-net.iface`), else the default
  route's (`util/netinfo.cpp`); never the USB gadget's 10.217.46.2, which on Wi-Fi would otherwise come first. The
  instance name is one DNS label whatever it holds ("Dr. X's Link" keeps its dot), cut at 63 bytes. Nothing is
  announced on the setup access point. Checked against python-zeroconf, the library Home Assistant and Music
  Assistant browse with (`tests/mdns_interop_test.py`).
- The page and Home Assistant's API listen on one dual-stack socket (the player already did); IPv4 clients'
  addresses read as plain IPv4.
- **After a lost connection** the daemon withdraws `_sendspin._tcp` (a goodbye, then 15 s of silence about it)
  and announces it again: 5 s after the drop, then 1, 2 and 5 minutes apart, and every 5 minutes until a server is
  back. Music Assistant (aiosendspin) treats a connection that dropped with no goodbye and no playback as a finished
  session: it does not redial, and ignores mDNS updates for the same service until the service is removed and added
  again. Cut off from Music Assistant for 15 minutes, the Link was never dialled again; with the cycle, Music
  Assistant was back 46 s after the network was. An unpair in Music Assistant still holds (that block outlives a
  removal).
- **The same after a restart**: a start with no server after 20 s runs the same cycle. It is a fallback now: the
  daemon's stop says goodbye (sendspin-cpp sends `client/goodbye` with reason `shutdown` and a WebSocket close) and
  `link-down` waits for it before a reboot, so after a restart or a reboot Music Assistant dials within seconds
  with no cycle (2026-12-13: 0.4 s after a restart, 6.6 s into an earlier kexec reboot; 2026-12-18 a real reboot:
  connected 18 s after the command, about 2 s after the Link was back on the network). Music Assistant also redials a
  player it was playing to however it dropped (a `kill -9` while playing: back in 2 s). What still needs the cycle
  is a drop with no goodbye while nothing plays: a crash, a power cut or a network cut when idle. The log says
  `Music Assistant connected`, `... connection lost` and each cycle (`not dialled for N s`), so how often the
  workaround is used shows there. A workaround for aiosendspin ([upstream.md](upstream.md)).
- `-s` dials a known server as well. sendspin-cpp also dials back the last server it played for.

## Pairing with Music Assistant

With Home Assistant (2026.11 or later) and Music Assistant (2.10.9 or later), adding the Link in Home Assistant is
enough: Music Assistant pairs through it by itself ([home-assistant.md](home-assistant.md)).

Without Home Assistant, add the player in Music Assistant: it pairs by code. The Link's ring and button blink purple:
press the action button; the Link's settings page then shows a six-digit code, which goes into Music Assistant
([settings.md](settings.md#device), *Music Assistant*; paired this way on 2026-12-21).

By hand, with the token:

Sendspin players pair with a token. sendspin-link writes it to `<state>/config/pairing-token` (mode 0600) on first start
and never logs it (sendspin-cpp logs the Pairing PSK at info level, so the default log level is warnings).
`tools/ma-pair.py` runs Music Assistant's player setup flow with it (it needs `pip install websockets`):

```sh
ssh root@<link> cat /data/sendspin-link/config/pairing-token | \
    MA_TOKEN=<Music Assistant API token> python3 tools/ma-pair.py --url ws://<ma-host>:8095/ws <client id>
```

The client id is in the daemon's log (`client id …`). Once paired, the player appears in Music Assistant (and in
Home Assistant through its Music Assistant integration).

Notes on Music Assistant 2.10's Sendspin Source plugin, as seen:

- the Live Input is listed as "Sendspin Source (<name>)" on the Link's own player only; to play it elsewhere, select
  it on that player through the API (`players/cmd/select_source` with the source id
  `sendspin_source://audio_source/<client id>`), or group the players;
- it auto-starts the Live Input on the Link's own player when the signal appears.

## The settings page's server (`web_ui.cpp`)

One thread takes the connections, one request each. The slow requests (a Wi-Fi scan or test join, an update check:
a script of up to two minutes) are answered on threads of their own, two at most (a third gets 503), so the page is
served to everyone meanwhile. Their scripts run under a `sl::proc::Cancel`: the stop kills them and joins the
threads at once, so a stop (and with it a reboot's goodbye to Music Assistant) never waits out a scan. Actions that
hand the Link over (an update, a factory reset, forgetting Home Assistant's key, a first page password) wait for a
press of the action button while the page has no password; with one, they run at once, as a background job whose
answer the page reads from the status (`App::with_press`, `start_job`), and the stop cancels their scripts the same
way. Who is on the setup access point is decided by the client's own address (`sl::net::from_setup_ap`), never by
which of the Link's addresses it reached. Rules and routes: [settings.md](settings.md#security).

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

What each pattern looks like and means is the README's table, [The lights](../README.md#the-lights);
`tests/led_frames_test` holds the animations to it. In short:

- While the kernel starts, the LED driver pulses the action button blue (it does so at probe).
- "ready" at start: the ring fills clockwise, flashes, fades, then shows the volume.
- "connected": two pulses once a server session is up and its clock synced (after "ready" if it comes during it).
- The volume: a bar filling clockwise from 7 o'clock to 5 o'clock, the last LED dimmed by the remainder, for 2 s
  after each change (the knob's at once; a server's after a running flourish).
- States held on the ring, most important first: the Link waiting for the button (ring and button purple,
  blinking), a phone waiting for it, Bluetooth pairing open (two lights circling), no network (a tick-tock), muted (the ring breathes). Optional: the *Ring
  visualizer* (level or beat) while playing, the *Status light* (button dim green while Music Assistant is
  connected), *Button colour* (the colour role's colour while playing).
- The knob: clockwise is up, `-k` points per step, reported to the server as this player's volume, or the group's
  through the controller role (`knob_target`); a turn also unmutes.
- The button (`button_logic.h`, counted at release): one press plays or pauses (pause while the group plays: the
  server's state, else audio in the last 1.5 s; muted, it unmutes, and plays a stopped group) through the controller
  role, or mutes (`button` setting); two presses skip to the next
  track, three to the previous. Held 10 s: the network reset ([linux.md](linux.md#shutdown-and-reboot)). While a
  phone or the settings page waits for a press, a press goes there instead.

## Setting up from a phone (`improv.cpp`, `gatt_server.cpp`, `ble_peripheral.cpp`)

Improv Wi-Fi over Bluetooth LE, and the setup access point (an open Wi-Fi network whose page joins yours, run by
`link-net ap`), while the Link has no network: [setup-from-a-phone.md](setup-from-a-phone.md). The
radio (`bt_radio.cpp`, shared with Bluetooth audio) is on only while the setup is offered or Bluetooth audio is on;
the action button's press goes to a phone that waits for it before
anything else; the ring shows the setup under everything else (`leds_setup`).

Threads: the link's own (`BlePeripheral`: accepts one phone, answers it through the `GattServer`, sends the
notifications), Improv's worker (the rules, and the blocking hooks: a scan, a network change, run with Improv's
lock released), and the main loop (the button's press, the ring). A network change from a phone and the settings
page's network handlers share one lock (`net_change_mu`): one change at a time. At shutdown the web server goes
first (its status reads Improv), then Improv (the radio off), then the link.

## Bluetooth audio (`bt_audio.cpp`)

A phone, tablet or computer plays to the Link as to a Bluetooth speaker: an A2DP sink with AVRCP, off by default
(the `bluetooth_audio` setting). It is our own, on Linux's Bluetooth sockets: BlueZ would need the controller to
itself, and the setup over Bluetooth LE already drives it through the kernel's management socket. So both go
through one `BtRadio` (`bt_radio.cpp`), whose two users each keep the radio on: the setup (LE only) and audio
(classic Bluetooth too). Before its first power-up the radio gets the unit's own Bluetooth address from Amazon's
factory data (the chip's own is a placeholder; kernel patch 7003 keeps it across power-ups). While audio is on the
controller is connectable, with Secure Simple Pairing and no input
or output ("just works": no code), the class of a loudspeaker (`0x240414`), the Link's name, and the paired phones'
link keys loaded; LE stays on for the setup. The kernel's `CONFIG_BT_BREDR` is not needed for any of it: it only
adds SCO (voice calls).

| PSM | | |
|---|---|---|
| 1 | SDP (`bt_sdp.cpp`) | three records: an A2DP 1.3 sink (a speaker and an amplifier), an AVRCP 1.5 target (category 2: absolute volume), an AVRCP controller (category 1: the keys); search, attribute and search-attribute requests, with continuation |
| 25 | AVDTP (`avdtp.cpp`) | one stream endpoint: SBC at 44.1 or 48 kHz (the rates a sink must take; the output is not tried at 16 or 32), any channel mode, block length, subbands and allocation, bitpool 2 to 53, and delay reporting; discover, get (all) capabilities, set, get and re-configuration, open, start, suspend, close, abort. Its second channel is the media: RTP carrying SBC |
| 23 | AVCTP for AVRCP (`avrcp.cpp`) | as a target: the events it notifies (volume changed), the volume notification, the phone's absolute volume, the volume up and down keys (a step of 5, for a source without absolute volume; other keys not implemented), unit and subunit info; as a controller: play, pause, next and previous as pass-through keys |

**Who gets in.** The gate is the Link's own list: a phone not on it is turned away at the PSM 23 and 25 sockets
(only in the pairing window is a new phone let through, to pair). Those sockets also ask the kernel for an
encrypted link (`BT_SECURITY_MEDIUM`). The kernel is no gate by itself: the controller is bondable only in the
window (`Pair a phone` on the page or in Home Assistant: 2 minutes, discoverable too, closed by the first phone to
pair; a failed opening leaves it closed), but with no input or output the kernel answers a "just works" pairing
that asks for no bonding by itself, at any time. Such a key is never kept, and a key that arrives outside the
window for a phone not on the list is removed again. A phone paired "for this connection only" in the window is
let go when the window closes. A phone's name is taken only once it is past the gate (a connection's name is not
authenticated). SDP answers anyone, as on every Bluetooth device: at most 4 channels (2 a device), each closed
after 10 s idle. The list, with each phone's link key and name: `<state>/config/bluetooth-paired` (0600, at most 16
phones: the oldest goes); a factory reset removes it, a backup never holds it, and *Forget* removes a phone from
it and from the kernel. One phone at a time: a paired phone that connects takes the place of one that only sits
connected (after its first 10 s), not of one that streams.

**Threads.** The radio's bring-up (the driver, the controller's setup, the factory address, the configuration),
its shutdown, the pairing window's end and the radio's health check run on a control thread of their own: the main
loop only says whether Bluetooth audio is wanted, so a slow or hung Bluetooth chip never holds up the player, the
knob or the lights. The radio's event hooks only note things (a new key, a name) for that thread.

**The audio.** Each media packet's SBC frames are decoded (`sbc_decoder.cpp`: our own, floating point, from the
A2DP specification's appendix; within 3 to 16 LSB of BlueZ's fixed-point decoder in every mode, `tests/sbc_test`)
into a buffer that holds back 120 ms, for the phone's uneven delivery. A thread (SCHED_FIFO, below the output's)
feeds the output from it 10 ms at a time while the output's own buffer is under 40 ms (between packets it waits for
the next one, never spins), through `DriftResampler`: a
windowed sinc (32 taps, Kaiser) whose ratio, within +-0.3 %, keeps the buffer at its mark against the difference
between the phone's clock and the DAC's (at a ratio of exactly 1 it passes the samples through unchanged). The
phone is told the whole delay (the buffer, the output's buffer, the DMA and the DAC: about 200 ms) by AVDTP's delay
report, so its video waits for the sound. Stereo, 16 bits, at the stream's rate: never resampled otherwise.

**Whose the output is** (`app_bluetooth.cpp`, `bt_tick`): the newest wins. A phone that starts playing takes the
output; if Music Assistant plays here it is paused (stopped, for a source without pause), and its chunks are
dropped until it has stopped. The pause goes to the server's controller, which acts on this Link's whole group: in a
multi-room group a phone on one Link pauses the group (open: drop only this Link's stream when it shares a
group). A stream from Music Assistant that starts while the phone plays takes the output back,
and the phone gets a pause. The local monitor and the test tone give way to the phone. When the phone stops
(suspended, or nothing for 1.5 s) the output is let go.

**The volume and the button.** The phone's absolute volume is this player's volume (Music Assistant sees it change,
as with the knob), and this player's volume, from the knob, Music Assistant or the page, goes back to the phone's
slider. While the phone's music has the output, or the phone is connected and played last (in the last 30 minutes)
with nothing else playing here, the action button (when it is set to play/pause) goes to the phone: one press plays
or pauses, two skip, three go back.

Threads: one reads every socket and decodes; one feeds the output; the radio's own reads the management socket
(command answers, and events: a new link key, a connection, a pairing's question, which the kernel answers itself
for "just works"). The status and actions are safe from any thread.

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
(`.github/workflows/ci.yml`) runs all of it on every push, with the Link and PC builds, apart from the fuzzing itself: it
builds the fuzzers, and they are run locally after a major change (below), at least a few minutes each for the
parsers it touched; the unit tests, and the
whole PC daemon driven by the route and API tests, also run under ThreadSanitizer. `system.yml` builds the kernel
and the Alpine root from scratch weekly (pinned sources; package drift against `linux/packages.lock` shown), and
`release.yml` builds a `v*` tag's boot image, root, system bundle and player into a draft release, which no Link
sees until it is signed and published ([releasing.md](releasing.md)).

```sh
# the ESPHome API as Home Assistant drives it (aioesphomeapi), against the PC build
pip install aioesphomeapi && python3 tests/esphome_api_test.py build-host/sendspin-link
python3 tests/web_api_test.py build-host/sendspin-link   # the settings page's routes (standard library only)

# libFuzzer with AddressSanitizer and UndefinedBehaviorSanitizer
cmake -S . -B build-fuzz -DSL_FUZZ=ON -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_POLICY_VERSION_MINIMUM=3.5
cmake --build build-fuzz
fuzz/run.sh esphome 600 2          # TARGET [seconds [workers]]; crashes land in build-fuzz/crash-TARGET/
#                                    (http, esphome, mdns, settings, gatt, backup, bt)

# the unit tests (built with the fuzzers, or alone with -DSL_TESTS=ON and any compiler)
ctest --test-dir build-fuzz --output-on-failure
#   improv_test         Improv's rules with a stand-in radio (about 25 s)
#   crossover_test      the sub out's crossover and the tone: flat sum, silence when off, headroom, glides, the
#                       sub delay, flat tone an exact bypass
#   dac_volume_test     the DAC's volumes, the sub's level and trim, the level rules (values measured on the Link)
#   settings_page_test  the settings page's forms against the settings' table
#   led_frames_test     the LED animations against the README's table of the lights
#   wpa_psk_test        SHA-1 and WPA2's key derivation against the published vectors
#   text_test           the text and JSON helpers
#   clock_test          the time zone files made from Home Assistant's zones, read back by the C library
#   mdns_test           the responder's answers to crafted queries (A, AAAA, NSEC, ANY)
#   alsa_io_test        the output and the capture against a fake PCM device
#   backup_test         the settings backup and restore, the updater's version comparison
#   log_test            the audio threads' deferred log lines: order, their own time, a full buffer
#   sbc_test            the SBC decoder against BlueZ's (tests/data/sbc: streams from sbcenc in five modes and
#                       sbcdec's decoding of them), a bad CRC, a short frame, garbage
#   bt_proto_test       SDP, AVDTP and AVRCP: a phone's messages byte for byte and the answers; the drift
#                       resampler (unchanged at 1, the pitch moved by just the ratio)

# the mDNS replies read by python-zeroconf
pip install zeroconf && python3 tests/mdns_interop_test.py build-fuzz/tests/mdns_tool

# what Home Assistant and the settings page see, against tests/snapshots (a refactor must not change them)
tests/host-snapshots.sh                       # the PC build
tests/link-snapshots.sh ADDRESS KEYFILE       # a Link (KEYFILE: a copy of its esphome-key)

# link-net's trial logic, online, status and scan, the setup access point, IPv6 and the watchdog, with stub tools
# and a folder for /
tests/link-net/run.sh
# link-update: staging, the trial and its rollback, a power cut's leftovers (small C programs for the player)
tests/link-update/run.sh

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
| `fuzz_backup` | a backup file for `/api/restore` | a parsed file's keys and values are single lines (the Wi-Fi name and password aside, stored hex-encoded); a control character anywhere is refused |
| `fuzz_bt` | a run of packets through one SDP server, AVDTP sink or AVRCP target (state carried across), or as media packets whose SBC frames are decoded | SDP answers within the MTU; a media packet's frames lie inside it; a decoded frame's length is inside what was given |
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
- 2026-12-15, `fuzz_backup` within seconds: **a backup's lines kept control characters** (a lone carriage return
  inside a key or value, NULs in the header). The settings' own checks refuse most such values downstream, but a
  backup is plain text: a control character anywhere now refuses the file.
- 2026-12-15, `fuzz_bt` within minutes: **an RTP media packet with padding larger than itself** (and CSRCs past its
  end) made the media parser read past the packet. Only a paired phone could send one; the padding is now checked
  against what is left after the header.

Left as they are: `cert-err33-c` (unchecked `fprintf`), musl's `strerror` (thread-safe there), `atoi` on the command
line, `setenv("TZ")` from the time handler (a theoretical race with another thread reading the time zone).
