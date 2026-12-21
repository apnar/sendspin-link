# Home Assistant

The Link shows up in Home Assistant as an **ESPHome device**. The daemon speaks a reduced server side of ESPHome's
native API (`src/esphome_api.cpp`), so Home Assistant's own ESPHome integration discovers it, adopts it, encrypts the
link, shows its settings and status as entities, and lets Music Assistant pair with the player by itself. Nothing
extra to install in Home Assistant.

## Why ESPHome

Music Assistant pairs Sendspin players automatically only through Home Assistant's ESPHome integration: Music
Assistant asks Home Assistant for the Sendspin client ids it can get a pairing token for
(`sendspin/subscribe_clients`), and only ESPHome devices provide them (HA's `esphome/sendspin.py`, MA's
`providers/sendspin/hass_auto_pair.py`; Home Assistant 2026.11 and Music Assistant 2.10.9 or later). MQTT discovery
or a custom integration would give entities, but no pairing. echo-dot-assist's hassmic does the same for converted
Echos; this is a reduced port of its `proto_esphome.c` (MIT).

## Adding it

1. Boot the Link. It announces `_esphomelib._tcp` beside `_sendspin._tcp` over mDNS.
2. In Home Assistant: Settings, Devices & services. It offers the discovered "Echo Link"; add it.
3. Home Assistant sets an encryption key of its own on the Link (it starts without one) and connects with it.
4. Within a minute Music Assistant pairs with the player through Home Assistant: no token to copy.

The settings page's *Home Assistant* card shows whether a key is set and how many connections there are.

Tested on the Link (2026-12-09, Home Assistant with ESPHome 2026.11, Music Assistant 2.10.15): discovered, adopted,
key set, entities created; a change from Home Assistant reached the DAC and LEDs, a change on the page reached
Home Assistant; Music Assistant logged "Paired <client id> with the token from Home Assistant".

## Identity

| | |
|---|---|
| Node name | `echo-link-` and the Ethernet MAC's last three bytes, e.g. `echo-link-5a1b2c`. Stable: it does not follow the host name or the player name, because Home Assistant matches the device by it |
| Unique id | the Ethernet MAC (each unit's own, made from its Wi-Fi MAC: both Links seen came with the same one; [boot-chain.md](boot-chain.md#the-ethernet-mac)) |
| Shown as | the player name (*Echo Link* by default), model "Echo Link", manufacturer "sendspin-link", firmware the daemon's version |
| Visit link | the settings page (the device info names its port) |

## Entities

Settings (category *config*), each the same setting as on the settings page ([settings.md](settings.md)): a change
from either side shows on the other at once.

| Entity | Kind | Setting |
|---|---|---|
| Input | select: Automatic, RCA, Optical, Coaxial | `input` |
| Digital input priority | select: Optical first, Coaxial first | `auto_priority` |
| RCA outputs | select: Volume-controlled, Fixed line level | `line_out` |
| RCA fixed level | number 0-100 % | `line_out_level` |
| Optical/coax outputs | select: As the stream is, Volume-controlled | `digital_out` |
| Maximum volume | number 10-100 % | `max_volume` |
| Sub out | select: Low-pass (Link crossover), Full range, Off | `sub_out` |
| Sub crossover | number 40-200 Hz | `sub_crossover` |
| Sub level | number -12 to 12 dB | `sub_level` |
| Sub polarity | select: Normal, Inverted | `sub_polarity` |
| RCA high-pass at the crossover | switch (acts only while the sub out is on) | `mains_highpass` |
| Sub delay | number 0-10 ms | `sub_delay` |
| Bass, Treble | number -12 to +12 dB | `bass`, `treble` |
| Balance | number -100 to 100 | `balance` |
| RCA outputs in mono | switch | `rca_mono` |
| Headphones mute the RCA outputs | switch | `hp_mutes_rca` |
| Line-in streaming | switch (restarts the player) | `line_in` |
| Signal threshold | number -90 to -10 dBFS | `signal_threshold` |
| RCA input gain | number -15 to +15 dB | `line_in_gain` |
| Play the input here | select: Off, While Music Assistant is away, Whenever nothing else plays | `monitor` |
| Bluetooth audio | switch | `bluetooth_audio` |
| Silence before stopped | number 1-600 s | `signal_hold` |
| Knob sensitivity | number 1-10 | `knob_step` |
| Knob sets | select: This player, The whole group | `knob_target` |
| Action button | select: Play / pause, Mute / unmute, Nothing | `button` |
| Ring visualizer | select: Off, The level, The beat (restarts the player) | `visualizer` |
| Light brightness | number 0-100 % | `led_brightness` |
| Show volume on the ring | switch | `led_volume` |
| Status light | switch | `status_light` |
| Button in the music's colour | switch | `button_color` |
| Restart | button | restarts the player |
| Reboot | button | reboots the Link (back in about 20 s) |
| Test tone | button | left, right, then 50 Hz for the sub, while nothing plays |
| Pair a phone over Bluetooth | button | opens Bluetooth audio's pairing for 2 minutes (while it is on) |

Status:

| Entity | Kind | |
|---|---|---|
| Input signal | binary sensor (sound) | the selected input is above the threshold |
| Line-in streaming now | binary sensor (running) | Music Assistant is taking the line input |
| Current input | text sensor | RCA, Optical, Coaxial |
| Input level | sensor, dBFS (diagnostic) | sent at most every 10 s, and only when it moved by a whole dB |
| Headphones | binary sensor (plug, diagnostic) | |
| Line-in clipping | binary sensor (problem, diagnostic) | a sample of the line-in at full scale within the last 2 s: lower the RCA input gain |
| Connection | text sensor (diagnostic) | Ethernet or Wi-Fi |
| Bluetooth | text sensor | Bluetooth audio's state: Off, Ready, Pairing, Connected or Playing (with the phone's name) |
| Wi-Fi signal | sensor, dBm (diagnostic) | while on Wi-Fi; sent when it moved by 2 dB, at most every 30 s |
| SoC temperature | sensor, °C (diagnostic) | the mainline kernel's thermal zone; sent when it moved by 1 °C, at most every 30 s |
| Output underruns | sensor, total increasing (diagnostic) | underruns and stalls of the output since the player started; at most every 30 s |
| Line-in overruns | sensor, total increasing (diagnostic) | overruns and stalls of the line-in since the player started; at most every 30 s |
| Music Assistant | binary sensor (connectivity, diagnostic) | a Music Assistant server is connected |
| Last restart | text sensor (diagnostic) | why the player last started: the Link started, new settings, an update, restarted from the page or Home Assistant, a new host name, stopped (a reboot, or by hand), or after a crash |

Left out on purpose:

- **No media player**: the Music Assistant integration already gives Home Assistant one for the Link.
- **Network and password**: page-only. An automation that changes the address can lose the device, and the page has
  the trial-and-revert safety ([settings.md](settings.md)).
- **Where the line-in plays** when a signal appears: Music Assistant's player setting (*Source autostart target*).
  The *Input signal* sensor is there for automations that want to decide themselves.

Entity keys are fixed (Home Assistant keeps an entity by its key): a new entity takes a new key, a removed one's key
is never reused (`ha_keys.h`, `HK_*`).

## Encryption

As ESPHome's `api: encryption:` without a key in the YAML:

- Without a key the Link takes plaintext connections and a Noise connection with the all-zero PSK. Home Assistant
  sets its key over the latter (`NoiseEncryptionSetKeyRequest`), so the key never crosses the network readable.
- With a key only that key gets in (`Noise_NNpsk0_25519_ChaChaPoly_SHA256`); plaintext and other keys are refused, and
  a connection that got in before the key was set is closed.
- The key is in `/data/sendspin-link/config/esphome-key` (0600).
- Deleting the device in Home Assistant sends an empty key, which starts over. The settings page's *Forget Home
  Assistant's key* does the same from the Link's side (for example when Home Assistant lost the device while the Link
  was off); while the page has no password, a press of the action button within 30 s confirms it (the button blinks
  purple while it waits: [settings.md](settings.md#security)).
- The Sendspin pairing token goes only over the connection that holds the key, as ESPHome hands it out. Before
  adoption (or after the key is forgotten) the first client to adopt the device gets it: the settings page's
  password is what keeps someone else on the LAN from forgetting the key and adopting it
  ([settings.md](settings.md#security)).

## Time

With the time source on *Automatic* (the default) the Link takes its clock and timezone from Home Assistant over
the keyed connection, and falls back to NTP when Home Assistant has been away for 10 minutes
([settings.md](settings.md#time)).

## Notes

- **Music Assistant after an unpair.** If you unpair the Link in Music Assistant, Music Assistant does not dial it again
  by itself (it blocks redialling a client after an `unpaired` goodbye, in memory), so the automatic pairing does not
  happen until Music Assistant restarts. A new Link, or one Music Assistant never unpaired, pairs at once.
- **Two Links.** The node names and the default host names both end in the MAC's last three bytes
  (`echo-link-xxxxxx`), so two Links need no renaming; a name set alike by hand shows as a conflict on the page.
  (Before 2026-12-18 a Link used Amazon's factory Ethernet MAC, the same on both seen: a Link that ran an older
  image comes back as a new device once, under its new MAC.)
- **A player removed in Music Assistant** does not pair again by itself: the Link still holds its half of the
  pairing and refuses Music Assistant, which then stops dialling it. Factory-reset the Link (or drop its pairing,
  [findings.md](findings.md#music-assistant-pairing)) and reload Music Assistant's Sendspin provider (Settings,
  Providers); it then pairs through Home Assistant again.
- **Not from the setup access point.** The API refuses connections from a client on the Link's setup Wi-Fi network
  (an open network: a Link without a key would be adopted by anyone in range), whichever of the Link's addresses it
  dials; Home Assistant reaches the Link on its own network.
- The daemon's `-e PORT` moves the API (default 6053), `-e 0` turns it off.

## Testing

`tests/esphome_api_test.py` runs the PC build against `aioesphomeapi` (the library Home Assistant's integration
uses): plaintext before a key, device info, capabilities with Sendspin's client id, entities, states, commands that
change `settings.conf`, a page change pushed to Home Assistant, the key set over the zero PSK, plaintext, the zero PSK
and other keys refused afterwards, the pairing token only over the keyed link, the key cleared.

```sh
pip install aioesphomeapi
python3 tests/esphome_api_test.py build-host/sendspin-link
```
