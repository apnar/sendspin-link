# Settings and the settings page

The Link serves a settings page at **`http://<link>/`** (`http://echo-link-xxxxxx.local/` by default, `xxxxxx` the last six digits of the Ethernet MAC). The daemon serves it
itself (`src/web_ui.cpp`, page in `src/web_page.h`): one HTML file with its script inline, nothing loaded from
anywhere else, no extra process or package in the rootfs.

## Who decides what

Sendspin has no general settings channel. Its player commands are volume, mute and the output (sync) delay, and
its *management* role only handles pairing. So settings fall in two places:

| Where | What |
|---|---|
| **Music Assistant**, the Link player's settings | where the line input plays when a signal appears (*Source autostart target*: off, the Link itself, another player or a group); the sync delay (Sendspin's `set_output_delay`, which the library stores on the Link) |
| **The Link's page** | everything about the device itself: below |
| **Home Assistant** | most of the device settings as entities, both ways ([home-assistant.md](home-assistant.md#entities)); the network, the password, the updates and a few more stay page-only |

The page shows the sync delay and points to Music Assistant for both. It does not duplicate them.

## The page

Six tabs: **Home**, **Sound**, **Inputs**, **Device**, **Network** and **System**. The address's `#` names a tab
(`/#sound`) or a field (`/#sub_delay` opens Sound, the folded *Advanced* part around it, and scrolls to it). On a
phone the tabs wrap onto two lines; on a wide screen they are a menu on the left. A tab whose parts the build does
not have (the PC build: no hardware, no network) is left out. Above the tabs, on any of them: the warning while the
page has no password, the countdown while new network settings are on trial, and a pairing code or a server's
request to pair while one waits. Rarely needed fields sit under *Advanced* at the end of their form and save with
it.

How the forms save:

- Most forms have a **Save** button. A form with unsaved changes says so beside it, its tab gets a dot, and leaving
  the page asks first. Settings that restart the player are marked *restarts* (the name, line-in streaming, its bit
  depth, the maximum sample rate, the ring visualizer), and the button then reads *Save and restart*. Saving one
  form reloads the others' values, but leaves a form with unsaved changes as it is.
- Some fields **apply at once**, with no button: the input and the digital-input priority, everything in *Tone* and
  *Subwoofer* (a slider when it is let go), and the light brightness. Each sends only that setting.
- Everything except the settings marked *restarts* applies without interrupting playback.

On the setup Wi-Fi network (the page at `http://10.94.173.1/`) only *Set up Wi-Fi* shows; the Link refuses
everything else there anyway ([setup-from-a-phone.md](setup-from-a-phone.md)).

### Home

- **Now**: the volume (a slider), mute, and previous / play-pause / next, as the knob and the button do them. The status, refreshed every 2 s: Music Assistant's connection and clock sync, what is playing
  (rate and bit depth), muted or not, the selected input and its signal level (with a warning when the RCA input
  clips, or a digital input carries no PCM), whether the input is streaming, headphones, and the connection (on
  Wi-Fi: network, WPA2 or WPA3, signal).
- **Input**: the input (automatic, RCA, optical, coaxial), and which digital input wins in automatic mode when both
  are plugged. Shown while line-in streaming is on.
- **Bluetooth** (while Bluetooth audio is on): what it is doing and the stream, and *Pair a phone* / *Stop pairing*.
  While Bluetooth audio is off it links to the setting instead.
- **Name conflicts**: another device answering for the Link's host name or player name (two Links named alike, by
  hand) shows in the status, and in the log; rename one of them.

### Sound

- **Volume**: the volume at start (the last one, or a fixed level), and a **maximum volume**: the player's 100 % plays
  at this level on the variable outputs. The start-up volume applies at the first start after a boot, not when the
  player restarts for new settings or an update.
- **Outputs**: under *Advanced*, the **maximum sample rate** the player offers (up to 96 kHz: a hi-res track plays at its own 88.2 or
  96 kHz; or up to 48 kHz, for an S/PDIF receiver that cannot take more). The RCA outputs **volume-controlled** or at
  a **fixed line level** (for an amplifier with its own volume control: Music Assistant's volume then changes only
  the headphones), and that fixed level; optionally, **headphones plugged in silence the RCA outputs and the sub**
  (fixed level too), which come back when they are unplugged. The headphones
  always follow the volume and are silent while nothing is plugged in. **Optical and coax** carry the stream as it is
  (bit-exact, for a receiver with its own volume), or **volume-controlled** (for powered speakers or a soundbar:
  the volume in the samples, 24-bit with dither, the headphones' DAC held at its calibrated level so they are
  attenuated once). Muting the player silences every output, fixed ones and optical/coax too.
- **Subwoofer** and **Tone**: the **sub out**: the Link's own crossover (a mono low-pass at the crossover frequency, 40-200 Hz,
  4th-order Linkwitz-Riley, Amazon's choice too), full range (mono), or off; its level (±12 dB against the RCA
  outputs), polarity and delay (0-10 ms, about 1 ms for each 34 cm the sub is nearer the listener than the main
  speakers); and optionally a matching high-pass on the RCA outputs, for small speakers with a sub (only while the
  sub out is on). *Play a test tone* (while nothing plays) sends 1.5 s of 440 Hz to the left, then the right, then
  2 s of 50 Hz that the sub should play: a quick check of the wiring. **Tone** on the RCA outputs: bass and treble
  (shelves at 100 Hz and 8 kHz, ±12 dB; a boost lowers the RCA level by the same amount first, so a loud recording
  cannot clip), balance, and mono. The headphones and optical/coax stay as the stream is; flat, the samples pass
  untouched. The sub follows the RCA outputs' volume (fixed or variable); headphones and
  S/PDIF stay full range. The filtered paths are 3 dB down in the samples, made up on the DAC (a filter raises
  some peaks, and the samples clip before the DAC's volume), and the sub level is the DAC's too; only a level
  above 0 dB near full volume is partly digital and can clip on loud bass.

### Inputs

- **Line-in**: line-in streaming on or off (off: the source role is not offered at all, and the input's other
  settings are hidden; restarts the player). The signal threshold, shown next to the live level; how long the input must stay quiet before the signal counts as
  gone (raise it for records: the gap between tracks, turning the record over). A digital input that carries no
  linear PCM (its source off, or sending Dolby/DTS, which would be noise) is muted after 2 s, and the status says
  so; in automatic mode, after 5 s of it, the other digital input (when it is plugged too) is tried for 5 s, then the
  RCA jacks are used until the receiver hears PCM on the first again (the receiver hears one input at a time, so the
  other is not watched meanwhile). The RCA
  input is line level: a turntable needs a phono preamp (or one built into it) before it. Its **gain** (the ADC's,
  -15 to +15 dB; +8, Amazon's, by default), with the line-in's peak beside it and a warning when it clips (a sample
  at full scale in the last 2 s; Home Assistant has a *Line-in clipping* sensor); and the samples Music Assistant
  gets, 24-bit (the default) or 16-bit (restarts the player). The signal threshold, the quiet time and the bit
  depth are under *Advanced*; the gain is hidden while the input is optical or coaxial.
- **Play the input here** (the local monitor): the Link plays its own input straight to its outputs, about 60 ms
  behind, as a preamp would, while the input has signal: only while no Music Assistant is connected (the network or
  the server down), or whenever nothing else plays here (after 5 s of signal, so that Music Assistant starting the
  input on the house comes first). A stream from Music Assistant takes the outputs over at once; the line-in still
  streams to Music Assistant meanwhile.
- **Bluetooth audio** (off by default): a phone, tablet or computer plays to the Link as to a Bluetooth speaker.
  On, the radio stays on (sharing its antenna with Wi-Fi: on 2.4 GHz Wi-Fi the music may stutter). *Pair a phone*
  opens pairing for 2 minutes (no code; the first phone to pair closes it), each paired phone is listed with a
  *Forget* button, and *Now* says what it is doing (ready, pairing, connected, playing, with the phone's name) and
  the stream (`SBC 44.1 kHz joint stereo, bitpool 2-53`). The phone's volume is the Link's; whichever starts last,
  the phone or Music Assistant, has the outputs ([daemon.md](daemon.md#bluetooth-audio-bt_audiocpp)).

### Device

- **Name**: the name Music Assistant and Home Assistant show (saving restarts the player).
- **Knob and button**, **Lights**: volume points per knob step, and whether the knob sets this player's volume or its
  whole group's (Music Assistant then sets each member's; turning it while muted unmutes); the action button
  (play/pause, mute, nothing); LED brightness; whether a volume change shows on the ring; the **ring visualizer**
  (off, the music's level as a bar, or a pulse on each beat: from Music Assistant, in time with what plays); the
  **status light** (the button dim green while Music Assistant is connected and synced); **button colour** (the
  button in the dominant colour of what plays, from its cover art, while it plays). What every light means: the
  README's [The lights](../README.md#the-lights). Two presses in a row skip
  to the next track and three go back (when the server offers them), so a single press acts after 0.4 s. Play/pause
  while muted unmutes (and plays if the group is stopped). Music Assistant cannot pause a live input (the Link's own
  line-in, for one) though it says it can: when the group still plays 1.5 s after a pause, the Link mutes instead,
  and the next press unmutes it. Whatever the button does, holding it 10 s is the
  recovery: the network back to DHCP and automatic, the password cleared ([linux.md](linux.md#shutdown-and-reboot)).
- **Music Assistant**: whether the session is a paired one, and how the last attempt ended. Without Home
  Assistant (which hands Music Assistant the pairing token by itself), add the player in Music Assistant: it pairs by
  code. The ring and the button blink purple while the server waits: a press of the action button opens the pairing
  window, and the Link then offers a six-digit code (Sendspin's dynamic pairing code), which this page shows while
  the attempt runs, for Music Assistant (hand-tested 2026-12-21). The press admits whichever server asks: the wait ends after a minute, at most three
  asks in 10 minutes are offered to the button, and while music plays here a press stays play/pause. Without a page
  password the code is on the open page too, so there the press is the whole protection. With a page password, the
  page also shows the pairing token, for Music Assistant's token pairing.
- **Home Assistant**: whether Home Assistant has set its key, its connections, and *Forget Home Assistant's key*
  ([home-assistant.md](home-assistant.md)).

### Network

- **Network** (Linux only): the connection (automatic, Ethernet only, Wi-Fi only), the Wi-Fi network (with a
  scan of what is in range, the password, *Test Wi-Fi*, and the Wi-Fi country), host name (also the mDNS name), DHCP
  or a static address, gateway, DNS, time servers, and IPv6 (on by default: the router's prefixes by SLAAC beside
  IPv4, announced over mDNS as AAAA records; the page, Home Assistant's API and the player answer on both; off: IPv4
  only; Diagnostics lists the IPv6 addresses). See *Wi-Fi* below. Changes are tried first; see below. The Wi-Fi rows are hidden while the connection is Ethernet only; the Wi-Fi
  country, IPv6 and the time servers are under *Advanced*.
- **Time**: the Link's clock, what set it, and the time source; see *Time* below.
- **Setup without a network** (Linux only): what the Bluetooth setup is doing, whether the Link offers it at all, and
  whether it also offers its setup access point (*Setup Wi-Fi network*); a phone on that network gets only the *Set up
  Wi-Fi* form ([setup-from-a-phone.md](setup-from-a-phone.md)).

### System

- **Password**: optional, see *Security*.
- **SSH keys** (Linux only): the public keys that may log in over SSH as root (there is no password login), each
  shown with its type, comment and last characters; *Add* one (the `.pub` file's line, as it is) or *Remove* one.
  Plain public keys only: a known type (`ssh-ed25519`, `ssh-rsa`, `ecdsa-sha2-*`, the `sk-` security-key types), a
  key whose first field names that type, and a comment of plain ASCII; no options such as `command=`, 16 keys at
  most. A line written into the file by hand is listed as such and can be removed. A change is a hand-over like an
  update: with a page password it is done at once, without one it waits for a press of the action button. The keys,
  with the SSH host keys, are the unit's own (`/data/sendspin-link/config/ssh`): every slot uses them, an update leaves them, a
  factory reset leaves them unless asked to remove them too; they are not in a backup.
- **Updates** (Linux only): this version and the last update; *Check for an update* (asks GitHub for the project's
  latest release, only when pressed), *Install* it, *Go back* to the version before, or install a file (a
  release's system bundle, or a player binary such as a release's `sendspin-link-armv7`). See *Updates* below.
- **Backup**: the settings as a file, and a restore from one (asked first). See *Backup* below.
- **Maintenance**: the daemon's log (shown and hidden again with the same button), a diagnostics file for a bug report (version, status with a pairing code hidden, the settings without
  passwords, the update and network state, the kernel's last messages and the player's log), restart the daemon (asked first), reboot the Link (through the bootloader,
  back in about 20 s), and a **factory
  reset**: all settings, this page's password, the time zone, the network settings (back to Ethernet or automatic
  with DHCP, the Wi-Fi forgotten) and the host name back to the defaults, and the device's identity new (Music
  Assistant sees a new player, Home Assistant adds the Link again). The software, its update folder and the log
  stay. The SSH keys stay too, unless *with it, remove the SSH keys* is ticked (for a Link that changes hands): then
  the authorized keys and the host keys go, nobody can log in over SSH until a key is added again here (which,
  with no page password after the reset, takes a press of the action button), and the Link answers SSH with a new
  host key from its next boot.
  `sendspin-link-run` does it at the next start, with the player stopped. The 10 s button hold is the hardware's
  way back to this page (network and password); the page does the rest. Under *Advanced*: a syslog server the player's log also goes to (optional).
- **Diagnostics** (read-only, nothing to set): the CPU speed now with its range and governor, the CPU
  supply voltage (the RT5738) with the range it may use, the SoC temperature with the point where the CPUs slow down
  (85 °C) and where the kernel switches the Link off (115 °C), whether thermal throttling is active and the speed
  it allows, and the load average. Read from sysfs only when the page asks (every 2 s). Also the sync delay, the audio glitches since the player started, uptime and
  why the player last started, the kernel, and the IPv6 addresses.

## Updates

`link-update` (in the Linux root) does the work; the page only asks it. An update is never written over the
running system: it goes into the Link's other slot (its boot partition and its root folder), which the Link then
boots on trial ([boot-chain.md](boot-chain.md#two-slots-and-updates-through-them)). What goes in:

- **The latest release** (*Check for an update*, then *Install*): its system bundle, `sendspin-link-system.tar`
  (the boot image, the Alpine root and the player), over HTTPS with the certificate checked. With **release
  signatures checked** (the default) only a **signed** release installs: its `SHA256SUMS` must carry a signature by
  one of the project's release keys (built into the root: `/etc/sendspin-link/keys/`, from the repository's
  `keys/`; [releasing.md](releasing.md)) whose trusted comment names that very release (`sendspin-link <tag>`), and
  the bundle must match its line there and be that version. The signature is made offline after the release is
  built, so someone holding only the GitHub account cannot get code onto a Link this way. A release not signed yet
  is said so, and installs once it is. Never offered: a pre-release (`v0.2.0-rc1`), or a release older than the
  running version (going back is *Go back*, or an upload). Install takes the release the page showed: if a newer
  one appeared meanwhile, it asks to check again.
- **Release signatures** (a setting on the card): *checked*, or *not checked*, where a release installs on its
  `SHA256SUMS` alone (still over HTTPS, still checked against them); the page says so while it is off. Under
  *Advanced*: **Releases from** (the GitHub repository, `owner/name`, default `apnar/sendspin-link`: a fork's, for
  your own builds) and **Signing key** (a minisign public key, the `RW...` line of its `.pub` file, in place of the
  project's keys: for releases you sign yourself). They decide what *Install* may put on the Link, so without a page
  password a change of any of them waits for a press of the action button, like an update.
- **A file** (*Install this file*, up to 64 MB; no signature needed: it is yours, and the page's password or the
  action button guards it): a system bundle, or a player binary (an ELF for 32-bit ARM, under 32
  MB, that runs here and prints its version; the other slot becomes a copy of this one with it, the boot image
  too). A player that needs a newer Linux root than this one (`sendspin-link -V`: `needs-root=`, against
  `/etc/sendspin-link/root`) is refused: install a system bundle, which brings its root. The page shows the root's
  level.

The bundle's files are checked against the sums inside it, its image must be one of ours, and its player must run
and say its version. Nothing of the unit's own goes into the new root: the settings, the player's identity, the
network settings and the SSH keys are on userdata, and every slot uses the same copy. A bundle's root replaces the
other slot's root whole: anything added to a root by hand (packages, files in `/root`) is not carried over. Then the
other slot is made the one to boot, on trial, and the Link reboots into it (music gone for about 20 s).

**The trial**: the new version is kept (its slot marked good) once it has run for a minute with its parts up: this
page, Home Assistant's API, the sound card's output (not the line-in, which may be off) and, if the Link was on a
network at the install, an IPv4 address again on Ethernet or Wi-Fi. Until then the Link goes back to the old slot by
itself when:

- the player crashes three times within its first minute (an orderly stop, for new settings or a reboot, does not
  count);
- its parts are still not up after 5 minutes;
- the player never starts at all (10 minutes);
- the system never gets that far: the bootloader boots a slot on trial three times at most.

The old slot stays as it was: *Go back to …* boots it again (the page shows its version
and state as *The other slot*), and the next update replaces it. A version that failed its trial is not offered to go
back to. Nothing is installed while the running version is still on trial. The update folder's `log` has what
happened.

An install takes the other slot out of service before it writes anything (not bootable, its version forgotten),
and makes it the one to boot only once everything is in place and read back. So a power cut, or an install stopped
at any point, leaves the running slot whole and the one to boot, and the half-written slot is neither booted nor
offered: the install is simply done again.

Downloads go over HTTPS (busybox `wget` with `ssl_client` and the CA bundle, both named in the root's package list),
each with a size limit. A release's authenticity is its signature (above); with signature checking off, it rests on
GitHub and HTTPS alone. The check needs the Link's clock (HTTPS certificates have dates; the
Link has no clock of its own): before Home Assistant or the time servers have set it, the check says so.

## Backup

*Download a backup* gives one text file: `[settings]` (as in `settings.conf`) and `[network]` (as in
`network.conf`), with a header naming the version, the player, the date and the unit (`echo-link-xxxxxx`). The
passwords (the page's, the Wi-Fi key and passphrase) go in only when *with the passwords* is ticked, which the page
offers only while it has a password itself; an open Wi-Fi network (no key) is always in it as such. Not in a backup:
the device's identity (the Sendspin pairing, Home Assistant's key), so restoring onto a second Link does not make
it a twin. For the same reason a backup from another unit (or one whose header names none) restores everything but
the player name, the host name and the address, which stay this Link's own (the answer says so).

*Restore* applies `[settings]` as if saved on the page (a page password in the file is taken only when the page
has one already: a first password is given on the page, with the action button): checked as a whole, nothing changed if any value is refused;
settings this version does not know (a newer version's backup) are left out and named. `[network]` only when asked
(*also the network settings*), as a network change on trial like the network form's. Without a Wi-Fi password in the
backup, the Link keeps the key it has when the backup names the same network, and otherwise leaves the Wi-Fi as it is.

## Network changes are tried, then confirmed

A typo in an address must not strand a device with no screen and no serial console. So `link-net apply` installs
the new `network.conf`, applies it, and puts the previous one back after **90 seconds** unless it is confirmed.
The page then shows the new address (for DHCP, the `.local` name announced now, since the router picks the
address; a new host name is announced only once confirmed). Opening the page there shows a banner with *Keep these
settings*, which sends the confirmation. Without it, the old settings come back by themselves, and also if the Link
restarts during the trial (a power cut): `link-net up` at boot finds the unconfirmed trial's saved settings and puts
them back first. One trial at a time: a second change is refused until the first is confirmed or reverted, and a
confirmation that comes as the revert starts is refused (confirm and revert each take the trial's marker
atomically, and only one can). A host name change restarts the daemon once confirmed (or reverted), so its mDNS
announcements carry the new name.

Tested on the Link (2026-12-09): an unconfirmed change reverted after 90 s with the daemon left running; confirmed
host name changes restarted the daemon, which re-announced and reconnected to Music Assistant.

## Files

Both are `KEY=value` lines (values with spaces double-quoted), safe to edit by hand over SSH. Restart the daemon
after a hand edit (`killall sendspin-link`).

**`/data/sendspin-link/config/settings.conf`** (the unit's configuration folder, 0600). Missing keys keep their defaults;
the command line's `-n`, `-i`, `-t`, `-k` are defaults too, and the file wins over them.

| Key | Default | Values |
|---|---|---|
| `name` | `Echo Link` | 1-63 characters, no `"` `\` `` ` `` `$` |
| `input` | `auto` | `auto`, `rca`, `optical`, `coax` |
| `auto_priority` | `optical` | `optical`, `coax` |
| `line_in` | `on` | `on`, `off` |
| `line_in_bits` | `24` | `24`, `16` (the line-in's samples to Music Assistant, FLAC either way; restarts the player) |
| `line_in_gain` | `8` | -15 to 15 (dB: the ADC's gain on the RCA input; +8 is Amazon's) |
| `monitor` | `off` | `off`, `no_server` (the input plays on this Link while no Music Assistant is connected), `idle` (whenever nothing else plays here, after 5 s of signal) |
| `bluetooth_audio` | `off` | `on`, `off`: a phone may play to the Link over Bluetooth (A2DP) |
| `signal_threshold` | `-50` | -90 to -10 (dBFS) |
| `signal_hold` | `3` | 1 to 600 (seconds) |
| `line_out` | `variable` | `variable`, `fixed` |
| `line_out_level` | `100` | 0 to 100 (%; 100 = Amazon's level, 3 dB below the DAC's full scale) |
| `digital_out` | `fixed` | `fixed` (optical and coax as the stream is), `variable` (they follow the volume) |
| `max_volume` | `100` | 10 to 100 (%) |
| `startup_volume` | `last` | `last`, or 0 to 100 |
| `knob_step` | `2` | 1 to 10 |
| `knob_target` | `player` | `player` (this player's volume), `group` (the group's) |
| `button` | `play_pause` | `play_pause`, `mute`, `none` (whatever it is, two presses: next, three: previous; `none`: nothing) |
| `visualizer` | `off` | `off`, `level` (the loudness as a bar on the ring), `beat` (a pulse of the ring on each beat: Music Assistant has beats for the tracks it has analysed; elsewhere, a live input or radio, each onset); from Music Assistant, in time with the music (restarts the player) |
| `led_brightness` | `40` | 0 to 100 (% of the AW9120's 255; 40 ≈ what Amazon's LED service sets) |
| `led_volume` | `on` | `on`, `off` |
| `status_light` | `off` | `on` (the button dim green while Music Assistant is connected and synced), `off` |
| `button_color` | `off` | `on`: the button in the music's colour while it plays (the dominant colour of its cover art, from Music Assistant's colour role; as dim as the status light), `off` |
| `hires` | `96` | `96`: 88.2 and 96 kHz offered where the kernel has them (a hi-res track at its own rate), `48`: up to 48 kHz (for an S/PDIF receiver that cannot take 96 kHz); restarts the player |
| `setup_ap` | `on` | `on`: the setup access point while the Link has no network ([setup-from-a-phone.md](setup-from-a-phone.md)); `off` |
| `sub_out` | `lowpass` | `lowpass` (the Link's crossover), `full` (full range, mono), `off` |
| `sub_crossover` | `80` | 40 to 200 (Hz) |
| `sub_level` | `0` | -12 to 12 (dB, against the RCA outputs) |
| `sub_polarity` | `normal` | `normal`, `inverted` |
| `mains_highpass` | `off` | `on` (the RCA outputs high-passed at the crossover), `off` |
| `sub_delay` | `0` | 0 to 10 (ms: the sub alone, for a sub nearer the listener than the mains) |
| `bass`, `treble` | `0` | -12 to 12 (dB: shelves at 100 Hz and 8 kHz on the RCA outputs; a boost lowers the RCA level by as much first) |
| `balance` | `0` | -100 (left only) to 100 (right only), the RCA outputs |
| `rca_mono` | `off` | `on` (the RCA outputs both carry the mono mix), `off` |
| `syslog` | empty | a host name or address, `:port` optional (514): the player's log also goes there (UDP, RFC 3164, facility user; the name looked up again every minute, so a server or network that comes later is found); empty: off |
| `hp_mutes_rca` | `off` | `on` (headphones plugged in silence the RCA outputs and the sub, fixed level or not), `off` |
| `improv` | `on` | `on` (offer the setup over Bluetooth while there is no network), `off` |
| `time_source` | `auto` | `auto`, `ntp`, `ha` (see *Time*) |
| `web_password` | empty | up to 64 characters; empty = no password |
| `update_verify` | `on` | `on`: a release from GitHub installs only signed by a release key ([releasing.md](releasing.md)); `off`: by its checksums alone. Guarded |
| `update_repo` | empty | the GitHub repository releases come from, `owner/name`; empty = the project's (`apnar/sendspin-link`). Guarded |
| `update_key` | empty | a minisign public key (`RW...`, 56 characters) in place of the project's release keys; written to `config/update-key.pub`. Guarded |

**`/data/sendspin-link/config/network.conf`** (Linux only, mode 0600: it holds the Wi-Fi key and passphrase), read by
`link-net up` at boot:

```sh
HOSTNAME=living-room-link     # host name and mDNS name, <HOSTNAME>.local (default echo-link-xxxxxx: the MAC's end)
ADDRESS=192.0.2.50/24         # a static address; without it: DHCP. The interface in use gets it
GATEWAY=192.0.2.1
DNS=192.0.2.1                 # default: the gateway
NTP="pool.ntp.org"            # time servers
CONNECTION=auto               # auto (default): Ethernet while its cable has link, else Wi-Fi; or ethernet, wifi
IPV6=off                      # IPv4 only (default on: SLAAC addresses from the router's prefixes)
WIFI_SSID=6d792d6e6574        # the Wi-Fi network's name, hex (any bytes, nothing to quote)
WIFI_PSK=<64 hex digits>      # WPA2's key derived from the passphrase; empty: an open network
WIFI_PASS=<hex>               # the passphrase, hex (WPA3/SAE needs it); without it WPA2 only
WIFI_COUNTRY=US               # regulatory country (ISO 3166): channels and power allowed
```

## Wi-Fi

The Link's Wi-Fi is a MediaTek MT7668 on SDIO. It runs on MediaTek's gen4 driver, built with the kernel
([kernel.md](kernel.md)), and Amazon's firmware, copied once from the system partition of the slot the Link booted
(or extracted from Amazon's update file, [install.md](install.md)) to `/data/sendspin-link/system/wifi`
([linux.md](linux.md#wi-fi)).

- **One connection at a time.** *Automatic* uses Ethernet while its cable has link and Wi-Fi otherwise, and switches
  within a few seconds when the cable comes or goes. *Ethernet only* and *Wi-Fi only* stay put. The address settings
  (DHCP, or the static address) belong to whichever is in use, so the Link never holds the same address twice; with a
  static address, a gratuitous ARP tells the network about the move at once.
- **Scan** lists the networks in range (each name once, at its strongest; 2.4 and 5 GHz).
- **Test Wi-Fi** joins the network beside the connection in use, asks for an address without keeping it, and says
  what happened: it works (signal, channel, the address offered, WPA2 or WPA3), the password was not accepted, the
  network did not let the Link join, or it was not found. Nothing switches over.
- **WPA2-Personal, WPA3-Personal (SAE) and open networks.** With a passphrase the network is offered both ways and
  wpa_supplicant takes the strongest the access point allows: WPA3 on a WPA3 or WPA2/WPA3 transition network, with
  management frame protection (the kernel's MediaTek driver has SAE, [kernel.md](kernel.md#wi-fi)).
- **What is stored:** WPA2's derived key (PBKDF2-HMAC-SHA1 of passphrase and network name, as `wpa_passphrase` makes
  it) and, because SAE cannot work from that key, the passphrase itself (hex, `WIFI_PASS`), both only in
  `network.conf` on userdata (mode 0600). A 64-digit hex key instead of a passphrase gives WPA2 only. Leave the field
  empty to keep what is saved for the same network; a network saved before WPA3 support stays WPA2 until its
  password is entered again.
- Like every network change, a new Wi-Fi setting is tried for 90 s and goes back unless confirmed from the address
  it ends up on.
- **Wi-Fi country**: two letters (ISO 3166), default US. The Wi-Fi driver scans no channel until it is
  set (it hears the regulatory domain only when it changes after the driver loads), so link-net sets it after
  loading the driver, and again when it changes.
- The status panel and Home Assistant show the connection in use and, on Wi-Fi, the signal (the page also WPA2 or
  WPA3).

## Time

The Link's wall clock is only for its logs and the time of day. Playback does not use it: Sendspin keeps its own
clock against Music Assistant, to well under a millisecond, whatever the system time says.

- **Automatic** (default): once Home Assistant has adopted the Link, the Link asks it for the time over the keyed
  connection (ESPHome's `GetTimeRequest`), when it connects and then every 6 h, and stops `ntpd`. When no keyed
  connection has been there for 10 minutes, `ntpd` takes over again with the network settings' time servers.
  (Tested by cutting the Link off from Home Assistant: the keyed link dropped after 90 s of silence, `ntpd` took
  over at the 10-minute mark, and Home Assistant had the clock again seconds after it reconnected.)
- **Time servers (NTP) only**: never asks Home Assistant.
- **Home Assistant only**: never runs `ntpd`; the clock keeps time between Home Assistant's answers.
- Home Assistant gives **whole seconds** (time servers are more precise); the clock is stepped only when it is more
  than 1.5 s off. Only Home Assistant itself, over the connection with the device key, can set it.
- Home Assistant also gives its **timezone** as a POSIX rule (`CET-1CEST,M3.5.0,M10.5.0/3`). The daemon writes it as a
  minimal `/etc/localtime` (TZif with the rule in its footer, which musl reads) and keeps a copy on userdata for the
  next boot, so `date`, the logs and the page show local time.
- The page's *Time* card shows the Link's time and which source set it.
- The Link has no usable RTC (the kernel registers none): at boot the clock starts where the bootloader left it
  until Home Assistant or `ntpd` corrects it.

## Security

- **Plain HTTP on the LAN.** Fine for a speaker; the password keeps out casual hands, not someone reading the
  network.
- **Every change needs the header `X-Sendspin-Link: 1`.** A page on another site cannot add that header without a
  CORS preflight, which this server never grants, so a website open in a browser on your LAN cannot change the
  Link's settings or reboot it.
- **The `Host` header must name the Link:** an IP address, `localhost`, its host name or `<host name>.local`
  (anything else gets `421`). A website that points its own DNS name at the Link's address (DNS rebinding) is
  same-origin and could send the header above, but its requests still carry its own name.
- **With a password set**, every request needs HTTP Basic authentication (any user name). Five different wrong passwords within 5 minutes from one address lock the page for that address for a minute (429); a request with none at all (a browser asking) does not count, and the same wrong one again (a tab still on an old password) counts once. Another address is not locked out. The password is never
  sent back by the page's API; it is stored in `settings.conf` (0600, root only).
- **Without a password**, the actions that hand the Link over need a press of its action button within 30 s:
  giving the page its first password (it then vouches for everything below), forgetting Home Assistant's key (the forgotten key leaves the ESPHome API open to adoption, and the adopting client
  gets the Music Assistant pairing token, as with any unkeyed ESPHome device), installing an update or an uploaded
  binary (it runs as root), going back to the previous version, adding or removing an SSH key, changing where updates
  come from or whether their signatures are checked (the *guarded* settings: `update_verify`, `update_repo`,
  `update_key`; refused everywhere else, a backup's restore included), and the factory reset. While it waits the
  button blinks purple and the page says what the press will do; the action then runs and the page shows its answer.
  While music plays, the first press is play/pause as always and the second confirms.
  One action waits at a time: a second one asked for meanwhile cancels both (a press must never confirm something
  other than what you asked for), and the button can be asked for at most three times in ten minutes. An uploaded
  binary waits under a name of its own, so another upload cannot take its place. With a password set, the password
  vouches for the request and they run at once. The page shows a banner while it has no password (it can be hidden in
  that browser). Settings, network changes and a restore stay open to anyone on the LAN until a password is set (a
  restore changes no more than the settings and network forms can, never sets the first password and, without a
  password, leaves the guarded update settings as they are and says so): set one if
  the LAN is not yours alone.
- **The setup access point** (an open network) serves only the setup, password or not: the page, its status, the
  scan and the join (and the settings, read-only, while there is no password); everything else answers 403, and
  nothing there asks for the page's password (it would cross an open network in clear). A client counts as on the
  access point by its own address (10.94.173.0/28, or an IPv6 address of `ap0`), whichever of the Link's addresses it
  opens: a phone there that opens the USB gadget's address, or a static one left on an unplugged cable, is held to
  the same rules. Home Assistant's API refuses such clients altogether ([setup-from-a-phone.md](setup-from-a-phone.md)).
- **The backup** is fetched by the page with the header above, so another site cannot have a browser download it.
- The server handles one connection at a time; a request has 5 s in all to arrive, with size limits (8 kB of
  headers, 16 kB of body). The slow requests, a Wi-Fi scan or test (up to 90 s and 120 s) and a release check (up to
  40 s), run on threads of their own, two at most (a third gets 503), so the page stays served meanwhile; a stop
  ends them at once (their scripts killed). A download (up to 6 minutes) runs in the background like a confirmed
  action; an upload holds the server for up to 2 minutes.

## API

The page uses a small JSON API, usable from scripts too (`curl -H 'X-Sendspin-Link: 1' ...` for POSTs):

| Request | |
|---|---|
| `GET /api/status` | live state |
| `GET /api/settings` | the settings (password only as `password_set`), the network's, what this build supports (`caps.hw`, `caps.network`, `caps.update`, `caps.version`), the update state (`update`) |
| `GET /api/log` | the daemon's log, last 64 kB |
| `POST /api/settings` | form-encoded `key=value` pairs from the table above; checked, applied, saved; `{"ok", "errors", "restart"}`. A first `web_password` (the page has none) waits for the button, as below |
| `POST /api/network` | `hostname`, `mode` (`dhcp`/`static`), `address`, `gateway`, `dns`, `ntp`, `connection` (`auto`/`ethernet`/`wifi`), `ipv6` (`on`/`off`), `wifi_ssid`, `wifi_password` (empty: the saved key), `wifi_open` (`on`: no password), `wifi_country`; starts a trial; `{"ok", "url", "confirm_within"}` |
| `POST /api/wifi/scan` | networks in range: `{"networks": [{"ssid", "signal", "freq", "security"}]}` |
| `POST /api/wifi/test` | `wifi_ssid`, `wifi_password`, `wifi_open`: a test join beside the connection in use; `{"ok", "text"}` |
| `POST /api/setup/join` | `wifi_ssid`, `wifi_password`: the setup access point's join (only while it is on); `{"ok", "job"}` (its answer later in the status' `press_done`), or `{"press": true, ...}` first on a Link that was set up (with or without a page password) |
| `POST /api/network/confirm` | keeps the settings on trial |
| `POST /api/restart`, `POST /api/reboot` | |
| `POST /api/esphome/forget` | forgets Home Assistant's key: it adopts the Link again |
| `GET /api/backup` | the backup file (with the header `X-Sendspin-Link: 1`); `?secrets=1` with the passwords (only while the page has one) |
| `GET /api/diagnostics` | the diagnostics file (with the header `X-Sendspin-Link: 1`); no passwords in it |
| `POST /api/test-tone` | while nothing plays: 1.5 s of 440 Hz on the left, then the right, then 2 s of 50 Hz for the sub, at the player's volume; `{"ok", "seconds"}` or why not |
| `POST /api/bluetooth` | `action`: `pair` (opens pairing for 2 minutes: `{"ok", "seconds"}`), `stop_pairing`, or `forget` with `addr` (`AA:BB:CC:DD:EE:FF`, a paired phone); `pair` only while Bluetooth audio is on. The status' `bluetooth` says `on`, `state` (`off`, `ready`, `pairing`, `connected`, `playing`), `device`, `codec`, `pairing_left` (s), `underruns`, `paired` (`addr`, `name`) |
| `POST /api/control` | `action`: `volume` (with `volume` 0-100), `mute`, `unmute`, `play`, `pause`, `next`, `previous`; done by the main loop as the knob and the button would |
| `POST /api/restore` | `backup` (the file's text), `network` (`on`: also the network, on trial); `{"ok", "errors", "restart", "skipped", "kept", "password_skipped", "network", "note"}` (`password_skipped`: the file's page password, not taken onto a page without one) |
| `POST /api/update/check` | the latest release (from `update_repo`): `{"ok", "current", "latest", "compare", "signed", "verify", "repo"}` (`compare`: `same`, `ahead`: a later build, `older`: the release is older than this version, `other`). A pre-release is refused. Like the scan and the test, on a thread of its own: two such at once, a third gets 503 |
| `POST /api/update/install` | `tag` (the release the page showed; refused when the latest is another by now): downloads and checks the latest release's system bundle (its signature, with `update_verify` on) and installs it into the other slot; the Link then reboots into it, on trial: `{"ok", "version"}`. Refused for the running version, an older one, and an unsigned one while signatures are checked |
| `POST /api/update/rollback` | makes the other slot (the version before) the one to boot; the Link reboots into it: `{"ok", "version"}` |
| `POST /api/update/upload` | the body is a system bundle or a player binary (`Content-Type: application/octet-stream`, up to 64 MB; a player under 32 MB): checked, installed into the other slot, rebooted into |
| `POST /api/factory-reset` | `confirm=erase`, and `ssh=remove` to remove the SSH keys too (anything else keeps them); the player restarts into the reset: `{"ok", "url"}` |
| `POST /api/ssh-keys` | `action=add` with `key` (one public key line), or `action=remove` with `index` and `id` (as `GET /api/settings`'s `ssh_keys` lists them: a key whose place now holds another is refused); `{"ok"}` or why not. The list is left out of `GET /api/settings` for a client on the setup network; a key file over 48 KiB (hand-written) is not edited |

Without a page password, a first password, forget, install, rollback, upload, SSH keys and factory reset answer `{"ok": true,
"press": true, "within": 30, "id", "what"}` and wait for the button. `GET /api/status` then has `"press": {"id",
"what", "left"}` while it waits, `"press_busy": id` while the confirmed action runs, and `"press_done": {"id",
"result"}` with the action's own answer once it is done; a refusal (another request, the limit, busy) is `{"ok":
false, "errors"}`. With a password, forget, install, rollback, upload, SSH keys and factory reset need no press but still run in
the background: they answer `{"ok": true, "job": id}`, and the answer comes as `"press_done"` with that id.

The daemon's `-w PORT` moves the page (default 80; 8080 on a PC build), `-w 0` turns it off.
