# Roadmap and review log

Open work, and the findings of the independent reviews (2026-12-10, 2026-12-13, 2026-12-15, 2026-12-19, and the review
rounds between them), kept here so they can be worked through over time. The newest: [Maturity and completeness
review (2026-12-19)](#maturity-and-completeness-review-2026-12-19). Each item has a status: **open**, **fixed** (with the commit
that fixed it), **declined** (with the reason), or **check** (needs a look on the hardware first).

Items already known and documented elsewhere are not repeated: optical/coax untested with real gear, a WPA2-only
saved network needs its
password re-entered for WPA3 (`settings.md`), Music Assistant not redialling after an unclean close
(`findings.md`).

## Unlocked boot (2026-12-18)

Both Links unlocked with R0rt1z2's kamakiri for the Echo Link and booting our image from their boot partitions
([boot-chain.md](boot-chain.md)): power cuts, resets, the watchdog, reboots, fastboot and TWRP through the button, a
stock Fire OS install through TWRP keeping the unlock, a fresh install end to end, and updates through the two slots
with their way back (tried on the Link: an install and its keep, a rollback, `failed`, and lk's tries running out).

| Item | Why | Size | Status |
|---|---|---|---|
| Link R0rt1z2's Echo Link thread | The docs name it but cannot link it before it is published. | small | done 2026-12-19: linked (`f41e9c0`); install through firebreak since 2026-12-20 |
| A numbered release | Was held back until the boot was settled. | small | done 2026-12-18: v0.1.0, signed, GitHub's latest |
| Image updates to both slots from the page | `install.md` had them by hand; part of N2. | medium | done 2026-12-18: system bundles through the two slots (link-update, link-slot, the release workflow's `sendspin-link-system.tar`) |
| The release workflow's bundle | Built and published by the next tag; the kernel and root steps have run in the weekly system build and here, not yet in the release job. | small | done 2026-12-18: v0.1.0's release job built and published it |
| `fastboot set_active` by hand | lk has the command; the way back for a slot that neither lk nor link-update can tell is bad (it boots, but wrongly) is *Go back*, or that. Not tried. | small | check |

## Code findings (review 2026-12-10)

| # | Sev. | Finding | Where | Status |
|---|---|---|---|---|
| 1 | high | mDNS and the status page use the first interface with an IPv4 address. On Wi-Fi that is `usb0` (192.168.7.2), so Music Assistant and Home Assistant are given an unreachable address. | `src/mdns_responder.cpp` `first_ipv4`, `src/main.cpp` `ipv4_address` | fixed a259a09 (checked on Ethernet; Wi-Fi run pending) |
| 2 | med | A timezone rule from Home Assistant containing `/` (most of Europe: `CET-1CEST,M3.5.0,M10.5.0/3`) is rejected. | `src/main.cpp` `tz_rule_ok` | fixed a259a09 |
| 3 | med | Kernel sound card: the `sapphire_put_codecs` devres action is registered before the codec arrays are allocated, so on probe failure or unbind it writes into freed memory. | patch 3001, `mt8516-amazon-sapphire.c` | fixed a259a09 |
| 4 | med | An unconfirmed network trial survives a power cycle: the bad settings stay for good. | `link-net` trial/revert | fixed a259a09 |
| 5 | med | A player name containing a dot breaks the Sendspin mDNS instance name. | `src/mdns_responder.cpp` `put_name` | fixed a259a09 |
| 6 | med | Settings page: no `Host` check (DNS rebinding can change settings); `GET /api/wifi/scan` changes state without the header. | `src/web_ui.cpp` | fixed a259a09 |
| 7 | low-med | "Keep these settings" can report success while the revert is already running. | `link-net` confirm vs revert | fixed a259a09 |
| 8 | low-med | Kernel: audio DMA buffers are allocated at every open (order-4) with no compaction; could fail after long uptime. | patch 3001, `link.config` | fixed a259a09 |
| 9 | low-med | Scanned Wi-Fi names with non-ASCII bytes (`\xNN` from `iw`) can't be picked. | `link-net` `scan_parse` | fixed a259a09 |
| 10 | low | A host name change points the user at the new name before it is announced. | `src/main.cpp` network apply | fixed a259a09 |
| 11 | low | Two quick network saves can copy the first trial's file to `.prev` and lose the original settings. | `src/main.cpp`, `link-net` | fixed a259a09 |
| 12 | low | The 30 s boot health check always passes (`usb0`'s address counts). | `etc/init.d/link-boot` | fixed a259a09 |
| 13 | low | Capture thread ends on any non-EPIPE error (line-in dead until restart); output logs every 10 ms on a persistent write error. | `src/alsa_capture.cpp`, `src/alsa_output.cpp` | fixed a259a09 |
| 14 | low | Web server timeout is per `recv`, so a slow client can hold the only connection for hours. | `src/web_ui.cpp` | fixed a259a09 (scan/test still hold the server by design) |
| 15 | low | Kernel: small unlocked window between the `dead` check in trigger and `stop_all` at shutdown. | patch 3001 | fixed a259a09 |
| 16 | low | The preloader patcher checks the lk patch sites against one dump only. | `boot/patch_preloader.py` | fixed a259a09; the patcher is gone since the unlock (2026-12-18) |
| 17 | low | Docs don't say the web password is what protects the Sendspin pairing token (forget + zero-PSK adoption). | `docs/home-assistant.md`, `docs/settings.md` | fixed a259a09 |
| n1 | nit | `parse` accepts odd addresses (`+1.-0.3.4/+24`) and `-q` as an NTP server. | `src/settings.cpp` | fixed a259a09 |
| n2 | nit | `docs/settings.md` says Wi-Fi runs on Amazon's own driver. | docs | fixed a259a09 |
| n3 | nit | `docs/install.md` copies the `from` marker into `firmware/`. | docs | fixed a259a09 |
| n4 | nit | `on_key_changed` assigned after the API thread starts. | `src/main.cpp` | fixed a259a09 |
| n5 | nit | Kernel: maximum period size can overflow the 18-bit IRQ counter. | patch 3001 | fixed a259a09 |
| n6 | nit | Kernel: the mute around rate changes assumes codec index 0 is the CS42526. | patch 3001 | fixed a259a09 |
| n7 | nit | The fuzz corpus' time zone has no `/`; add one that does (covers #2). | `fuzz/corpus/esphome/time` | fixed a259a09 |

## Feature gaps (review 2026-12-10)

### Must-have

| Item | Why | Size | Status |
|---|---|---|---|
| Crash kernel (`kexec -p`) at boot | A kernel panic or a hung kernel used to reboot into stock Alexa. | medium | not needed since the unlock (2026-12-18): a panic, a hang the watchdog resets, or a power cut comes back into Linux through the bootloader. The work stays on the local branch `crash-kernel-wip` |
| Daemon liveness tied to the watchdog | init only respawns on exit; a hung player is never noticed. | small | done: `link-alive` restarts a daemon whose heartbeat is 60 s old (not via the hardware watchdog, whose reset would boot Fire OS); tested with `SIGSTOP` |
| Update path | No releases, version check or rollback; updates are `scp` and `dd`. | medium | done: the whole system (boot image, root, player) installs into the other slot, on trial, with *Go back*; releases built by CI and signed offline ([releasing.md](releasing.md)); first pre-release `v0.1.0-rc3` (2026-12-18) |
| Fresh install tested end to end | `install.md` step 4 never run start to finish. | small–medium | done 2026-12-18 on the spare unit from the release files of `v0.1.0-rc2` (fastboot, TWRP and adb, its data folder wiped first), then updated to `v0.1.0-rc3` through the slots and back. It found the root's files owned by the build machine's user (fixed before rc3) |

### Should-have

| Item | Why | Size | Status |
|---|---|---|---|
| Recovery gesture (long button hold) | Reset network to Ethernet DHCP and clear the web password without SSH. | small | built: 10 s hold → `link-net reset` (DHCP, automatic) + password cleared; checked on the Link 2026-12-11 |
| Pairing without Home Assistant | Today it needs SSH and a script; show a code or token on the page, or confirm with the button. | small | done 2026-12-14: a dynamic pairing code shown on the page, the action button opens the window; the token on the page with a password. Hand test done 2026-12-21: Music Assistant 2.10.9's setup flow on a Link never paired, the press, then the page's code: paired |
| Controls | Button uses a 1.5 s audio heuristic for play/pause; use real playback state, add next/previous presses, knob as group volume. | small | done 2026-12-14: the group's state from the server, two presses next, three previous, `knob_target` player/group |
| Mute and state feedback | Mute doesn't silence fixed-level RCA or S/PDIF; LEDs show nothing for muted or no network; "no server" is covered by the optional status light (2026-12-13: the button dim green while Music Assistant is connected). | small | done: mute silences every output 5087348; the ring breathes when muted and ticks (alternate lights) with no network, 2026-12-14 |
| Observability in Home Assistant | MA-connected sensor, version, uptime, underrun/overrun counts; optional remote syslog. | small | done: underrun/overrun counts 7dade94; Music Assistant connected, last restart, a reboot button, remote syslog (`syslog`) 2026-12-14 (the version is the device's) |
| 24-bit line-in capture | Source fixed at 16-bit/48 kHz. | small | done 2026-12-14: 24-bit by default (`line_in_bits`), the low byte checked to carry signal; Music Assistant takes it as FLAC 24-bit |
| Non-PCM / unlocked S/PDIF input | A TV sending Dolby could be streamed to the house as noise. | medium | done 5087348 (review M5); check with a real signal |
| 88.2/96 kHz output | Codecs can do it; card is single-speed. | medium–large | done 2026-12-14: kernel patch 2002 (double-speed mode, the master clock range), the player offers them where the device takes them; on the Link: the registers switch, the line-in unchanged, S/PDIF at 96 kHz through a coax loopback (the receiver locks; a 1 kHz tone back at -15.5 dBFS RMS, its level), a 96 kHz tone and chord heard clean on the headphones |
| Low-latency local monitor | Line-in reaches the Link's outputs only through MA, with buffer latency. | medium | done 2026-12-14 (`monitor`: off, while Music Assistant is away, whenever nothing else plays); on the Link: the radio on the RCA input played here, then a 44.1 kHz stream took the output cleanly |
| Pause while the line-in plays | Hand test 2026-12-13: while Music Assistant plays the Link's own line-in source back on the Link, the button's "pause" (and Home Assistant's) is refused by Music Assistant: the source has no queue. The button could stop instead, or mute, in that case. | small | done 2026-12-14: Music Assistant lists pause for a live input too, so the Link mutes when the group still plays 1.5 s after a pause; the next press unmutes (tested on the line-in and on an album) |
| Subwoofer output | The Link has a SUB OUT jack after all (AOUT3's left channel, found by test tones 2026-12-11). Bass management: mono low-pass crossover, level, polarity, optional RCA high-pass, on the page and in Home Assistant. Second review (2026-12-12): the filtered paths padded 3 dB and made up on the DAC, the sub level on AOUT3's volume, glides instead of filter resets (tests/crossover_test.cpp). | medium | done (checked by ear 2026-12-13) |
| Wi-Fi setup without Ethernet | Improv over Bluetooth LE from the Home Assistant app (echo-dot-assist's design and rules); Bluetooth on mainline needed kernel patch 7001. End-to-end tested through Home Assistant's improv_ble flow and a Bluetooth proxy (2026-12-12), from Ethernet and from Wi-Fi, a good and a wrong password. Review findings (Fable, 2026-12-12) fixed: Wi-Fi-to-Wi-Fi changes on trial, "set up" includes having been on a network, phone changes confirmed only with an address and DHCP, prepare-queue cap, time caps on a phone's link, radio off after a crash, controller loss handled, kernel quirk limited to the MT7668. Second review (Fable and Claude, 2026-12-12) fixed, and tested on the Link through Home Assistant: a slow switch while online ended the link before the phone heard the result; a wrong password on the test join starved Bluetooth for up to 25 s; a press renewed by failed switches without end (now three within 5 minutes); the 10 s reset confirmed a phone's change on trial (now drops it); a new phone could read the last one's address; controller loss noticed only on an advertising change (now asked every 30 s); drop() by descriptor number; log lines a peer could repeat; kexec reboots kept arguments a new image dropped. Left: password copies stay in a few buffers until overwritten; a late answer to a timed-out management command could pass for the next one of the same kind; a unit upgraded from an older build without Home Assistant or a password is open to any phone in its first outage, until it has been online once. Hand test 2026-12-13: the Home Assistant phone app (it showed the Link by name) and a real press of the button worked. Open: the improv-wifi.com web client (Web Bluetooth in Chrome or Edge; not iOS Safari) untested; the device info and address do not fit a 23-byte MTU; patch 7001 not in upstream form. | large | done; also the setup access point (2026-12-14, checked on the Link). Hand tests open: a phone's captive-portal sign-in on the access point, the improv-wifi.com web client |
| Bluetooth audio | A phone as a source without Music Assistant: an A2DP sink, as a Bluetooth speaker. BlueZ would need the controller the setup already drives, so our own on the kernel's sockets: SDP, AVDTP (SBC, delay reporting), AVRCP (absolute volume, the button's keys), our own SBC decoder, a drift-corrected buffer, the radio shared with the setup (`bt_radio`). Pairing only in a 2-minute window from the page or Home Assistant; only paired phones let in. The newest wins between the phone and Music Assistant. | large | built 2026-12-15, off by default: unit tests (the decoder against BlueZ's in five modes, the protocols byte for byte, the resampler), `fuzz_bt` (it found a media packet whose padding ran past its end: fixed), and on the Link the radio's classic side (connectable, SSP, class, name), the pairing window and its light, and the setup's LE beside it. Hand test 2026-12-16 with an iPhone: paired from the page, played, the volume followed both ways (also before the phone had the output). Both hand-overs took ~10 s: the stream held the output's lock nearly all the time, and Music Assistant's new stream was refused as the old live one (a live input has no pause); fixed in 34bf7fa (the stream lets go while a phone takes it; a stream/start is newer than the phone), to hear again. Also the page's *Pair a phone* looked live while Bluetooth was off: greyed now. A video on the iPhone: lip sync good (the delay report). Hand tests open: the button's play, pause, next, previous; an Android phone; 2.4 GHz Wi-Fi beside it; a soak for the drift correction. Later perhaps: AAC (iPhones' preferred codec), the phone's audio as a Sendspin source for other rooms |
| Home Assistant keeps an old address | After the Link moved from Wi-Fi back to Ethernet (2026-12-12), Home Assistant kept retrying the Wi-Fi address for ~10 minutes although the Link re-announced; a player restart (a fresh announcement) fixed it. Look at what Home Assistant's ESPHome discovery ignores. | small | open |
| Close frame on stop | Music Assistant logs `close_code=1006` at every stop of the player (seen since 2026-12-13 at least): the goodbye arrives (it re-registers the Link within ~1.5 s), but sendspin-cpp closes the socket without a WebSocket close frame. Once (2026-12-14 09:12) Music Assistant then never registered the new connection, until the next restart. Report upstream with the log. | small | open |
| Silent Ethernet | 2026-12-14 09:32: the Link stopped answering on Ethernet with the link up and the daemon running (the switch aged it out at 09:44; the daemon logged Home Assistant and Music Assistant gone, nothing else) until a power cycle two hours later; the kernel log was lost. Cause unknown (a stalled MAC is the guess). | small | watchdog in `link-net watch` 2026-12-14 (reworked in B2: judged by packets received, the gateway asked by ARP so its answer counts); nothing received for 2 min: state and kernel log saved to userdata, the interface restarted; then a reboot (once in 6 h). Next time: read `netloss-*.txt` |
| Player stuck while stopping | Once (2026-12-12), stopping the player hung: the output thread in a blocking PCM write, the main thread waiting in the client's stop. Not reproduced since; link-alive kills it after ~75 s and it restarts. | small | likely fixed 7dade94 (non-blocking PCM, review F2); watch for it |

### Nice-to-have

Bluetooth sink (large); a setup access point for phones without the Home Assistant app (done 2026-12-14: `setup_ap`, an open network on `ap0` with a captive portal); IPv6 for mDNS, HTTP
and the ESPHome API (done 2026-12-14: SLAAC kept, AAAA records, dual-stack page and API, an `ipv6` setting); Sendspin visualizer role on the LED ring (done 2026-12-14: `visualizer`, level or beat) and color role on the button LED (done 2026-12-14: `button_color`);
balance/EQ (done 2026-12-14, M12); muting line out while headphones are plugged (done 2026-12-14, `hp_mutes_rca`). The rest **open**. (Settings export/import: done 145523c.)

### Suggested cuts

| Item | Reviewer's view | Status |
|---|---|---|
| Clock hand-over (three modes, 10-min fallback, TZif writer) | Over-built for a log clock. | declined: asked for by the owner |
| System panel | A bring-up dashboard; hide behind a diagnostics toggle. | declined: asked for by the owner |
| Wi-Fi test join | Duplicates what trial-and-revert protects. | kept: the page's "Test Wi-Fi" button, which checks a network without leaving Ethernet |
| In-daemon SHA-1/PBKDF2 | wpa_supplicant could derive the WPA2 key from the stored passphrase. | kept: a WPA2-only network then works from the stored key alone; tested against the standard vectors; dropping it would change the saved settings' format for little gain |
| Bring-up leftovers | Raw log writes into `swdl`, `CONFIG_DEVMEM` + `kernel/tools`, unauthenticated root shell on the USB serial port: gate or drop for a release. | done: `/dev/mem` out of the config and the tools in `kernel/dev/` (refactoring phase 5); the USB root shell behind `DEBUG` (`DEBUG=0` for a release image), 2026-12-14; the logs moved from `swdl` (TWRP's, once unlocked) to userdata, 2026-12-18 |

## Maturity and completeness review (2026-12-13)

An independent review (Fable) of 7727a04 for code maturity, feature completeness and suggestions; a persistent boot
was out of scope. Verdict: maturity late alpha / early beta (structure, parser fuzzing, network trial and
revert, secret handling and CI above what the project's age suggests; limited by one unit, no soak data, the
audio path being the least tested module, everything as root, no releases, and the Music Assistant reconnect
workaround). Completeness about 7/10 as a Music Assistant endpoint, 5/10 against a WiiM-class streamer: the gaps
are in the appliance layer (update, backup, digital-out volume and mute, input intelligence, diagnostics, factory
reset). All items **open** unless marked.

### Findings

| # | Sev. | Finding | Where | Status |
|---|---|---|---|---|
| F1 | med | An underrun drops the period without reporting it played, so sendspin-cpp's queue estimate grows by up to 10 ms per underrun until the next stream clear. Retry the buffer after PREPARE, or report the dropped frames as played. | `src/alsa_output.cpp` write loop | fixed 7dade94 |
| F2 | med | Blocking PCM read/write with no timeout: a stalled device hangs stop and capture shutdown; the likely cause of "Player stuck while stopping". `O_NONBLOCK` + `poll()` with a timeout, then drop and reopen. | `alsa_output.cpp`, `alsa_capture.cpp` | fixed 7dade94 |
| F3 | med | No real-time scheduling or `mlockall` for the audio threads (10 ms periods, 40 ms buffer, scripts forked every few seconds). Impact unverified. | `src/`, kernel config | fixed 7dade94 |
| F4 | low | A failed output open is retried and logged on every chunk. | `src/player_glue.h` | fixed 7dade94 |
| F5 | low | `frame_bytes_`, `rate_`, `period_` read across threads without the lock. | `alsa_output.cpp` | fixed 7dade94 |
| F6 | low | The main loop forks and waits for `link-net status` every 5 s on Wi-Fi; knob and LEDs stall meanwhile (audio does not). | `src/net_control.cpp` | fixed 2026-12-14 (a thread of its own) |
| F7 | low-med | The daemon log on userdata is rotated only at daemon start, so it grows unbounded in a long run. | `sendspin-link-run` | fixed 8e5a7de |
| F8 | low | `startup_volume` is applied on every daemon start, including restarts the daemon triggers itself. | `src/app.cpp` | fixed 2026-12-14 (only the first start after a boot) |
| F9 | low | `fork()` in a multithreaded process, then allocation in the child. | process runner | fixed 2026-12-14 (the argument vector made before the fork; the child async-signal-safe) |
| F10 | low-med | Everything runs as root in one process; no privilege drop for the parsers. | whole daemon | won't do (2026-12-14): nearly everything the daemon touches needs root (ALSA controls, LEDs, input devices, the network scripts, kexec, the update); a split into privileged helpers would be a redesign for little gain on a one-purpose appliance. The parsers are fuzzed instead |
| F11 | med | mDNS has no probing or conflict handling, and every unit defaults to `echo-link.local` and "Echo Link". Default the host name to `echo-link-xxxxxx` (or probe). Needed before the second unit. | `src/mdns_responder.cpp`, `src/settings.h` | fixed 3b5ca10 (unique default host name; conflicts shown, no probing) |
| F12 | low | mDNS gaps: unicast replies omit the question section; an ANY query returns SRV but not TXT; no NSEC for AAAA; no re-announce after a carrier flap with the same address (may explain "Home Assistant keeps an old address"); old interface's group never left. | `src/mdns_responder.cpp` | fixed 2026-12-14 (ANY answers SRV and TXT; NSEC for AAAA; legacy replies repeat the question with a 10 s TTL; re-announced after a carrier flap; the old interface's group left; `tests/mdns_test.cpp`) |
| F13 | low-med | The DHCP lease is not renewed when the Ethernet carrier returns; the old address stays until T1. | `link-net` | fixed 3b5ca10 |
| F14 | low | Fire OS's system partition is mounted `ro` without `noload`; a journal replay would write to it. Unverified whether it has a journal. | `link-net` firmware copy | fixed 2026-12-14: it has a journal (checked on the Link: feature_compat 0x1c); mounted `ro,noload` |
| F15 | low | Wi-Fi power save and roaming left at driver defaults. Unverified impact. | `link-net` | checked 2026-12-14: power save is off in the driver; roaming: wpa_supplicant's simple background scan added (every 30 s under -70 dBm, else hourly) |
| F16 | low-med | No password by default on the page or the ESPHome API, with no prominent nudge. A banner, and a button press to forget the Home Assistant key while no password is set. | `src/web_page.h` | fixed 8e5a7de (banner; a button press to forget the key without a password) |
| F17 | low | No throttle on password attempts. | `src/web_ui.cpp` | fixed 2026-12-14 (five wrong passwords in 5 minutes lock the page for a minute) |
| F18 | nit | HTTP 421 is sent with the reason phrase "Error". | `src/web_ui.cpp` | fixed 145523c |
| F19 | low | The entity list is rebuilt and the thermal zone read on every state publish. | `src/ha_bridge.cpp` | fixed 2026-12-14 (built once) |
| F20 | med | Music Assistant reconnection rests on the withdraw/re-announce cycle; the upstream reports are drafted, not filed. File them, and send a close frame on stop in the pinned sendspin-cpp; keep the cycle as a fallback. | `src/app.cpp`, `docs/upstream.md` | mostly b74fa34: clean stops and reboots need no cycle (checked), cycle logged as a fallback; the aiosendspin report (draft 3) waits for the owner's OK to file |
| F21 | med | The ALSA modules are Link-only and untested. A small PCM interface with a fake for ctest. | `CMakeLists.txt` | fixed 7dade94 |
| F22 | low-med | No ThreadSanitizer job for a daemon with about ten threads. | `.github/workflows/ci.yml` | fixed 7dade94 |
| F23 | low | Tests (partly fixed 2026-12-14: `tests/web_api_test.py` asserts the Host check, the header, the password and its lockout, the limits, in CI): Basic auth, Host check and the CSRF header are only fuzzed, not asserted; the TZif writer and `tz_rule_ok` untested; mDNS never checked against a real resolver (python-zeroconf). | `tests/` | fixed 2026-12-14: route tests (web_api_test.py), the time zone file read back by the C library (clock_test), mDNS replies read by python-zeroconf (mdns_interop_test.py), and the whole player under ThreadSanitizer driven by the route and API tests (CI tsan job) |
| F24 | low | Reproducibility: Alpine packages unpinned, the apk-tools-static URL will vanish, FetchContent pinned by tag not hash, kernel PGP signature unchecked, no tags so versions are bare hashes, kernel and rootfs not built in CI. Tag releases, record package versions in the rootfs, a weekly kernel/rootfs CI job. | build scripts, CI | fixed 2026-12-14: dependencies by commit, the kernel by a sha256 taken from kernel.org's signed sums (a pinned hash is stronger than a signature check for a fixed version), a package lock, a weekly system build; apk-tools-static's pinned file had already gone from the mirror: the branch's current one is taken then (its signature still checked), pin updated to 3.0.12 |
| F25 | nit | Doc drift: SoC temperature missing from `home-assistant.md`; `settings.md` says a test holds the server 60 s (code: 120 s); stale comments in `alsa_output.h` (DAC latency) and `link_hw.h` (AOUT3); nothing says the RCA input is line level (a turntable needs a phono preamp). | docs, headers | fixed 7dade94, 8e5a7de |

### Missing or weak features

| # | Feature | Value | Size | Suggested approach | Status |
|---|---|---|---|---|---|
| M1 | Update path (already a must-have) | high | medium | Stage it: daemon self-update from a release URL or upload, with fallback to the rootfs copy after three quick exits; then an A/B rootfs chosen by the initramfs; kernel last. Signed artifacts from CI on tags. Before any new audio feature. | stage one done 145523c (the player: release or upload, trial, rollback; release workflow); the A/B root and the kernel done 2026-12-18 (N2) |
| M2 | Settings backup/restore (was nice-to-have) | high | small | `GET /api/backup` (Wi-Fi secrets only with a password), `POST /api/restore` through the normal apply and network trial. Should-have. | done 145523c |
| M3 | Full factory reset | med | small | A page button and a longer hold (30 s, own LED pattern) that clears the state folder and `network.conf`. | done 3b5ca10 (page button; the 10 s hold stays the way back to the page) |
| M4 | S/PDIF out mute and optional volume | high | medium | Mute through the driver's unused "CS8406 Mute Switch"; a "digital out: fixed / volume-controlled" setting scaling AOUT2 in software (dithered) with the headphone DAC held so headphones aren't attenuated twice. | done 5087348 (mute everywhere; volume-controlled optical/coax as a setting) |
| M5 | Non-PCM / unlocked S/PDIF input (was medium) | med | small | The CS8422 driver already exposes a sysfs `pcm` detect bit; read it in the input poll and mute plus report no signal while it is 0. Unverified: whether it clears on loss of lock. | done 5087348; loopback 2026-12-14 (optical out to optical in, coax to coax): both inputs lock and read PCM, the test tone comes back bit-exact (-12.2 dBFS fixed) and at -33.2 dBFS volume-controlled at volume 30. Loss of lock with a source present untested (a loopback always carries PCM) |
| M6 | Signal-aware auto input | med | medium | With M5, fall back to RCA when the digital input has no valid stream for N seconds. | done 5087348; check: the fallback and its return with a real signal |
| M7 | Input gain and clip indication | med | small | A setting for "CS42526 ADC Gain" (fixed at 23 today), a peak meter on the page, a clipping binary sensor. Pair with 24-bit capture. | done 2026-12-14 (`line_in_gain`, the peak on the page, Line-in clipping in Home Assistant) |
| M8 | Observability (already should-have) | med | small | Add playing/format, mute, a reboot button, last-restart reason, sync delay, xrun counters; a diagnostics download (log, link-net log, dmesg tail, status JSON). | done 2026-12-14 (the page had playing/format, mute and the sync delay already) |
| M9 | Volume, mute and input on the page | low-med | small | Through the existing listener paths. | done 2026-12-14: a Control section (volume, mute, previous/play-pause/next; the input was a setting already), `POST /api/control` |
| M10 | Button and knob (already should-have) | med | small | Also: turning the knob while muted unmutes; button pause falls back to mute while the line-in plays. | done 2026-12-14 |
| M11 | LED for muted and no network (already should-have) | med | small | Dim amber button for muted; slow blink for no network outside setup. | done 2026-12-14 on the ring instead (it faces the room; the button is on the back): muted breathes, no network ticks; the page's wait for a press blinks the ring too |
| M12 | Balance/mono/tone/EQ (already nice-to-have) | med | small–medium | Shelves on the RCA pair with the existing biquads, bit-exact bypass when flat. | done 2026-12-14 (bass, treble, balance, mono; no parametric EQ) |
| M13 | 24-bit capture; 88.2/96 kHz (already listed) | low-med | small; medium–large | As listed. | 24-bit and 88.2/96 kHz done 2026-12-14 |
| M14 | Low-latency local monitor (already should-have) | med | medium | Reviewer weights it up: it makes the Link a preamp when Music Assistant or the network is down. | done 2026-12-14; tested on the Link |
| M15 | Pairing without Home Assistant (already should-have) | med | small | Token as text/QR on the page only with a password set, or behind a button press. | done 2026-12-14 (see the should-have row) |
| M16 | Sub delay and test tone | low | small | 0–10 ms delay for placement; a test-tone button. | done 2026-12-14 (`sub_delay`; the tone on the page and in Home Assistant, only while nothing plays) |
| M17 | Bluetooth sink, setup AP, IPv6, visualizer (already nice-to-have) | low-med | large/medium | None before M1–M5. | setup AP, IPv6 and the visualizer done 2026-12-14; the Bluetooth sink open |

Complete enough for now: first-run setup, network recovery, Home Assistant settings entities, sub crossover,
volume taper and limits, headphone detection.

### Reviewer's order

1. Harden the audio thread: F1–F4, F21, xrun counters.
2. Update and backup: M1 stage one, M2, tagged releases.
3. Prepare for the second unit: F11, F13, M3 (done 3b5ca10); then the documented install end to end and a multi-day
   soak (waiting for the second unit).
4. Music Assistant reconnection without the workaround: F20.
5. Digital I/O: M4, M5, M6.

Batch with any of these: F7, F16, F22, F25.

### Review of the review's work (2026-12-13)

An independent review (Fable) of 1d030b9..e4a7304 before they were pushed. No critical findings; fit to push, but
fix R1 and R2 (and decide R7, R8) before tagging a first release people update from. Status (2026-12-14) below the
table: all fixed but signing (R9), the other digital input (R18) and the route-level tests (R19).

| # | Sev. | Finding | Where |
|---|---|---|---|
| R1 | med | `boot` never syncs or re-checks a binary before putting it in place: after a power cut soon after an install, `sendspin-link.prev` can be empty, and a rollback then installs a 0-byte player and reports success. Sync after each copy, keep a sha256 from staging and verify it before every install, keep a fallback no path overwrites. | `link-update` |
| R2 | med | Staging a second update during an unconfirmed trial overwrites the good `prev` (A good, B on trial, C staged and failing: back to B, which crash-loops). Keep `prev` while a trial runs. | `link-update` |
| R3 | low | A `boot` re-run after an interrupted install copies the new binary over `prev`. `cmp` first. | `link-update` |
| R4 | low | The trial counts every start (three reboots in the first minute roll back a good build); a garbage `trial` file aborts the script on every start. | `link-update`, `updater.cpp` |
| R5 | low | The factory reset leaves `/etc/localtime`, though the docs say the time zone is reset. | `sendspin-link-run` |
| R6 | nit | `link-update stage FILE` with a bare file name fails ("does not run here"). | `link-update` |
| R7 | med | With no page password (the default), an upload runs any ARM binary as root and a factory reset drops Home Assistant's key, no button press, unlike forgetting the key. Gate upload, install, rollback, restore and factory reset the same way, or require a password. | `web_ui.cpp`, `app_web.cpp` |
| R8 | med | The button confirmation takes any press within 30 s, can be re-armed without limit, and shows no light: someone on the LAN re-arming it turns the next play/pause into a forget. An LED pattern while armed, a distinct gesture, a re-arm limit. | `app.cpp` |
| R9 | low | The release sha256 only catches corruption (no signature); TLS relies on `ssl_client` and the CA bundle, which `build-rootfs.sh` does not name; `wget \| cut \|\| fail` never fires (the length check catches it). | `link-update`, `build-rootfs.sh` |
| R10 | nit | `GET /api/backup?secrets=1` needs no CSRF header (another site can trigger a download, not read it). | `web_ui.cpp` |
| R11 | low | Switching optical/coax to volume-controlled with headphones plugged raises AOUT2 while ~40 ms of unattenuated audio is still queued: a short full-level burst. AOUT2 to 0, attenuation, then up. | `link_hw.cpp` |
| R12 | low | A `prepare()` that keeps failing after an underrun, or a failing `poll()`, spins the SCHED_FIFO thread without sleeping; the output's stall warning is unthrottled. | `alsa_output.cpp`, `alsa_capture.cpp` |
| R13 | low | `write()` checks `frame_bytes_` before its wait; `close()` can zero it during the wait (not reachable today). | `alsa_output.cpp` |
| R14 | low | Fixed optical/coax is muted at volume 0; fixed RCA is not. | `dac_volume.h` |
| R15 | low | An open Wi-Fi network is lost in a backup without passwords (its empty `WIFI_PSK` marker is dropped as a secret). | `backup.cpp` |
| R16 | low | Restoring with the network onto a second Link copies the host name and any static address (duplicate names again). | `app_web.cpp` |
| R17 | low | `git describe` without `--tags`: a lightweight-tag release fails the workflow's version check; `compare()` calls `v0.2.0-rc1` "ahead" of `v0.2.0`. | `CMakeLists.txt`, `updater.cpp` |
| R18 | nit | Redirection order in `link-net` and `sendspin-link-run` (errors when eth0 is missing); cable moves under 3 s missed; `rotate_log` never truncates if `log.1` cannot be written; automatic input does not try the other digital input before RCA. | various |
| R19 | note | Test gaps: the checksum compare and the R1-R4 states untested; the fake PCM never gives a partial transfer or a failing `prepare()`; no route-level tests of auth, the CSRF header, upload limits or the factory-reset confirm. The TSan job covers the unit tests, not the daemon (F22 "fixed" is generous); M1's rootfs fallback and signed artifacts do not exist yet. | tests, roadmap |


Status of R1-R19 (2026-12-14, tested on the Link where it needs no cable):

- **R1, R3, R6: fixed.** Every binary goes into place as a copy checked against a sha256 kept beside it, flushed and
  renamed; a staged or kept file that does not match is never installed (the log and `last` say so); a missing
  player is put back from the kept copy; the copy is skipped when the binary already is the staged one; `stage`
  takes a bare file name. A copy kept by the older script gets its sum at the next start. Tests for each state.
- **R2: fixed.** The kept copy is replaced only when no trial runs.
- **R4: fixed.** An orderly stop during a trial (`link-update stopped`, sent after the daemon's clean stop) is not
  counted, only crashes are; a garbage counter starts again from 0; the confirm also needs the settings page up.
  On the Link: a restart for settings during the trial left the count at 0, and the build was kept 60 s later.
- **R5: fixed.** The factory reset removes `/etc/localtime` too.
- **R7, R8: fixed.** Without a page password, forget, install, rollback, upload and factory reset wait for a press
  (`App::with_press`): the button blinks purple, one action at a time, a second request cancels both, at most three
  asks in ten minutes, an upload waits under its own name. With a password they run at once. A restore is left
  open: it changes no more than the open settings and network forms. On the Link: the wait, its expiry after 30 s,
  the double request and the limit; the password path. Not yet seen: the purple light, a real press.
  **Reopened 2026-12-15 as G1**: the first password itself is set without a press, and then vouches for all of it.
  Fixed again the same day (G1).
- **R9: partly.** `ssl_client` and `ca-certificates-bundle` named in the root's packages; the sum downloaded to a
  file and checked as 64 hex digits; fetch tested end to end (match, mismatch, junk, missing) through a test-only
  `LINK_UPDATE_HTTP=1`. Signed releases done (N1).
- **R10: fixed.** `GET /api/backup` needs the header; the page fetches it and saves the file.
- **R11: fixed.** From no attenuation to some with AOUT2 going up, the buffer plays out at the old AOUT2 level
  (60 ms) before it rises. Not yet heard with headphones.
- **R12, R13: fixed.** A period's sleep when a poll fails or a prepare does not recover (tests: 27742 and 327793
  tries in 300 ms before, under 100 after); the output's stall warning throttled; `write()` checks again after its
  wait.
- **R14: fixed.** Fixed optical/coax is muted only by mute, as fixed RCA.
- **R15: fixed.** An empty Wi-Fi key is always in a backup (an open network).
- **R16: fixed.** The backup names its unit; a restore from another unit (or an older backup) keeps this Link's
  player name, host name and address, and says so. On the Link: both cases.
- **R17: fixed.** `git describe --tags`; `compare()` calls only `<tag>-N-g<hash>[-dirty]` and `<tag>-dirty` ahead.
- **R18: fixed but one.** Redirection order; the watcher also reads the kernel's carrier-change count (a cable moved
  within 3 s); the log is emptied even when `log.1` cannot be written; the restore page limit lowered to 5000 bytes.
  The other digital input is tried first since 2026-12-14 (the fallback itself needs a source that stops sending
  PCM; a loopback never does, so only the selection is tried with real signals).
- **R19: partly.** Tests added: link-update's states and fetch, the backup round trip through `settings_apply`, the
  unit header, the open network, no spin, report-once after `close()`. **Open:** route-level tests of the web server
  (auth, header, upload limit, factory-reset confirm, the press wait), TSan over the daemon itself. (2026-12-15: TSan
  over the daemon done, CI's `tsan` job; the press path's route tests are G5.)

## Review of the 2026-12-14 batch (19 commits, 07ef303..afd1937)

A second reviewer read the backlog work of 2026-12-14 (controls and lights through the network watchdog). Verdict:
not fit to push until B1-B3 were fixed. All fixed the same day; tested on the Link where it needs the hardware.

| # | Severity | Finding | Status |
|---|---|---|---|
| B1 | high | The output configured and closed from three threads (the stream, the local monitor, the test tone) with no lock: the monitor's hand-over to a 44.1 kHz stream could run two `configure()`s at once | fixed: one owner at a time (`App::owner_` under `out_mu_`; the main loop only try_locks), `playing()` set before the hand-over, and `configure()`/`close()` serialized inside the output too. On the Link: monitor to a 44.1 kHz stream and the tone to a stream, both clean, no underruns |
| B2 | high | The network watchdog took "the gateway does not answer" for "the interface is dead": a router restart would restart a healthy Link's network (and with a static address reboot it) | fixed: the measure is the interface's received-packet count (a live LAN always carries broadcasts; the gateway is still asked by ARP so its answer counts); a test with the gateway silent and the LAN heard |
| B3 | medium | On DHCP the reboot stage was unreachable (no lease after the restart, so no gateway, so the check returned early); the test's `ip` stub hid it | fixed with B2 (no gateway needed); the stub now drops the route on a flush |
| B4 | medium | A stream taking over from the test tone played behind its leftover half second and stayed that far out of sync | fixed with B1: a new owner closes the output first, the old frames are dropped and not reported as played |
| B5 | medium/low | The tone's write loop could spin when the output was closed under it | fixed: the tone writes only while it owns the output, and gives up after a second with nothing taken |
| B6 | low | Two test tones could start at once (page and Home Assistant); `group_state()` read off the main loop; a tone could start during stop | fixed: `tone_mu_`, the group's play state kept by the main loop in an atomic, no tone once stopping |
| B7 | medium/low | Remote syslog resolved and connected once: dead if the network was not up at start, or after an address change | fixed: an unconnected socket (`sendto`, routed per datagram) and the name looked up again every minute; the stamp made once a second. On the Link: received on a listener |
| B8 | low | The password lockout refused everyone, the right password included: anyone on the LAN, or a stale tab, could lock the owner out | fixed: per client address, and the same wrong password repeated counts once; tests for both |
| B9 | low | Any press admitted whichever server asked to pair; the code readable without a password | fixed: the wait ends after a minute, at most three asks in 10 minutes, no pairing press while music plays here, the code hidden in diagnostics; documented that without a page password the press is the whole protection |
| B10 | low | mDNS legacy replies kept the cache-flush bit (F12 only partly fixed); a forward pointer in an echoed question | fixed: plain class IN in legacy replies, such questions not answered; tests |
| B11 | low | The oversized-upload test passed on the lockout's 429 | fixed: run before the password section, 404 or 413 only |
| B12 | low | Docs: the watchdog's reboot claim, the README's purple row without pairing, diagnostics "nothing secret", a stale threading comment | fixed |
| B13 | nit | `netcheck` clobbered the watch loop's `last`; `boot-release` without its folder; `DEBUG=0` recovery not documented; `/api/backup` 403 without a handler; tone shelves vs pad glide; sub delay steps; auto input never noticed coax starting again while on RCA; FetchContent submodule lists dropped | fixed: renamed; `mkdir -p`; documented; 404 again; a deeper pad applies at once; delay changes crossfade over 10 ms (test); the receiver alternates between both plugged digital inputs every 3 s while on RCA; lists restored. Kept: the `/run/sendspin-link.press` test hook (root only, used by the hand tests) |

## Review of the features of 2026-12-14 (5 commits, 875637a..dded120)

A second reviewer read IPv6, the colour role, the setup access point and 88.2/96 kHz. Verdict: not fit to push until
the two access point blockers (C1, C2) were fixed. All fixed the same day; on the Link where it needs the hardware.

| # | Severity | Finding | Status |
|---|---|---|---|
| C1 | high | dnsmasq drops to a `dnsmasq` user that its package's install script makes; the root is built with `--no-scripts`, so the access point could not start on a freshly built root | fixed: `build-rootfs.sh` makes the user and group; `link-net` falls back to root where the user is missing (tested) |
| C2 | high | The open access point served the whole page: an anonymous client could change the network, set a page password and then run updates or read the Wi-Fi key from a backup; the ESPHome API was adoptable there | fixed: on the access point's address only the setup routes (page, status, scan, join; settings read-only without a password), 403 or the password for the rest; the API refuses connections there; mDNS never announces on `ap0`. Route tests (a stand-in address); on the Link: 200 for the status and settings, 403 for the log, diagnostics, settings and network changes, the API closed **Reopened 2026-12-15 as G2**: held only for connections to the access point's own address; fixed again the same day (G2) |
| C3 | medium | The player never learned whether the access point started; a slow start could finish after a stop | fixed: `link-net ap` start and stop serialised (their own lock); the player checks the access point's wpa_supplicant every second: not running 90 s after the start, given up and retried in 5 minutes; running without being wanted, stopped (both seen on the Link) |
| C4 | medium | Patch 2002 switched the DACs' mode in hw_params, before the card's mute and the clock change | fixed: written in the codec's prepare (after the mute, with the clock change); on the Link: 0x40/0x22 at 96 kHz, 0x00/0x02 at 48 kHz |
| C5 | low-med | IPv6 stayed on the interface not in use (Ethernet is always up) | fixed: off there; test |
| C6 | medium | The access point's threaded paths and a real join beside it were untested; link-net tests checked the stub's arguments, not the pattern | fixed: the kill pattern tested against real command lines, the link-local repair and a failing dnsmasq tested; on the Link: a real test join of the home network (5 GHz) beside the access point, which kept running. That test found the access point never starting once the driver had answered its scan "busy": `ap_scan=2` |
| C7 | low | The password lockout was per exact address: IPv6 clients bypassed it | fixed: IPv6 by its /64, and one shared count once 64 addresses are remembered |
| C8 | low | AAAA records not withdrawn when the last IPv6 address went | fixed: the announcement carries the NSEC (A only) then; announcements tested |
| C9 | low | `ap start` loaded the driver without the configured Wi-Fi country | fixed: the settings loaded first |
| C10 | low | bgscan every 30 s below -70 dBm could cost audio | fixed: every 2 minutes |
| C11 | low | Smaller access point items: a home LAN on 192.168.73.0/24, the press budget on join retries, a password and the captive browser, stale pid files | fixed: stopped at once on such a network; a join's press good for 10 minutes; the setup routes need no password on the access point (the join still needs the press); a pid file believed only while its process is the program; DHCP option 114 (the captive portal URL) |
| C12 | low | The rate probe failed silently; no way back to 48 kHz; the README called hi-res "works" | fixed: logged; setting `hires` (96 or 48, restarts); README: built, not yet heard (since heard clean on the headphones, 2026-12-14: README "works") |
| C13 | nit | Comments (patch 2002's ADC_SP_SELX, settings.h, link-net); no new jobs while stopping | fixed. Kept: the colour role shows the last palette until the server sends the next (it does at each track) |

## Maturity and completeness review (2026-12-15)

An independent review (Fable) of a945ccc, 47 commits after the review of 2026-12-13, for code maturity, feature
completeness and suggestions; read-only (no build, no device). A persistent boot and the Bluetooth sink were out of
scope. Verdict: **beta** (was late alpha / early beta): every item of the last review's order is done or decided,
the test net is broad (11 unit suites, 5 fuzzers, the daemon under ThreadSanitizer, route and interop tests, shell
harnesses), `link-update` is power-cut safe, and the output's ownership and non-blocking PCM read cleanly. Held at
beta by two security gates that do not hold (G1, G2: together, anyone in range of the setup access point gets root
and the home Wi-Fi key), 47 commits of features in two days with hand tests still open, one unit and no soak,
updates of the player binary only (unsigned, not tied to the root it lands on), and the Music Assistant reconnect
still resting on the mDNS cycle. Completeness **8.5/10** as a Music Assistant endpoint (was 7), **6.5/10** against a
WiiM-class streamer (was 5): the largest gap there is any source without Music Assistant (AirPlay, Spotify
Connect), a design decision rather than a defect. G1 and G2 were checked against the code before being recorded
here. All items **open** unless marked.

### Findings

| # | Sev. | Finding | Where | Status |
|---|---|---|---|---|
| G1 | high | **Setting the first page password needs no press, and the password then vouches for everything.** With no password (the default), any LAN client can `POST /api/settings` with `web_password=x` (an ordinary setting), then send `Authorization: Basic` with `x`: `with_press` sees a password and runs install, upload (an ARM binary as root), rollback, factory reset and forget-key at once. `GET /api/backup?secrets=1` then also returns the Wi-Fi key and passphrase. A restore of a backup that holds `web_password` does the same. R7/R8's fix is incomplete. **Fix:** on the Link, a change of `web_password` from empty (page or restore) goes through `with_press(..., always=true)`; drop `web_password` from a restore unless a password is already set. Add a route test (needs G5). Correct `docs/settings.md` "Without a password". | `src/web_ui.cpp:324`, `src/app.cpp:811` (`change_settings`), `src/app_web.cpp:356` (`with_press`), `:313` (restore), `:249` (backup secrets) | fixed 2026-12-15: a first password waits for the button (a route test: none set without the press); a restore takes a password only onto a page that has one |
| G2 | high | **The setup access point's restriction is keyed on the local address, and other local addresses are reachable from it.** `on_ap` is `local == "192.168.73.1"`. Linux accepts a packet for any of its addresses on any interface, so a phone on the access point that opens `http://192.168.7.2/` (usb0's address, set by the initramfs in every image, DEBUG or not) reaches the server with `local = 192.168.7.2`: not "on the access point", so the whole page is served. The same holds for a static address left on an unplugged eth0, and for ap0's IPv6 link-local address (`link-net ap start` never turns IPv6 off on ap0; the listeners are dual-stack; `host_ok` takes any bracketed literal). The ESPHome API's check has the same hole (zero-PSK adoption from the access point). The kernel config has no netfilter, so nothing else stops it. With G1: radio range → root and the home Wi-Fi key. C2's fix is incomplete. **Fix:** decide by where the connection came from, not where it went: a second listener bound to ap0 (`SO_BINDTODEVICE`), or treat a peer in 192.168.73.0/24, or an IPv6 peer whose scope is ap0, as on the access point; turn IPv6 off on ap0 in `ap start`. Add a route test with a stand-in peer address. *Verified by reading; not tried on a Link.* | `src/web_ui.cpp:233`, `src/esphome_api.cpp:293`, `src/util/netinfo.cpp` `listen_tcp`, `link-net:704-705`, `kernel/initramfs/init:39` | fixed 2026-12-15: by the client's address (`from_setup_ap`: 10.94.173.0/28, or ap0's scope), web page and ESPHome API alike; IPv6 off on `ap0`, strict reverse-path check; route test from a stand-in network to two local addresses. The access point moved to 10.94.173.0/28 and the USB gadget to 10.217.46.0/30 (away from home LANs' 192.168.x.x). On the Link 2026-12-16, from an iPhone on the setup network: the captive portal opened on the Link's page, and `http://10.217.46.2/api/log` and the LAN address's both answered only with the setup's refusal |
| G3 | med | **An update that runs but does not work is never rolled back.** The trial ends on "ran 60 s and the web server started". (a) A build whose web server fails to start is never confirmed and never rolled back: it does not crash, so `link-update boot` never counts it, and the page that offers the rollback is the part that is down. (b) A build that cannot open the sound card or never serves Home Assistant is kept after a minute. **Fix:** confirm on more (API listening, the output device opened once, a status request answered); when a trial is still unconfirmed after about 5 minutes, exit so the counter runs, or roll back directly. Give the rollback a way that needs no page (N12). | `src/updater.cpp:114-120`, `src/app.cpp:299`, `link-update` `cmd_boot` | fixed 2026-12-15: kept only with the page, Home Assistant's API and the sound card up; not up after 5 minutes: `link-update failed`, the previous version back at the next start (tested). On the Link 2026-12-15 and 16: each install kept after its minute |
| G4 | med | **A release is the binary alone, and nothing ties it to the root it lands on.** The daemon depends on the root's scripts (`link-net ap`, `status`, `online`, `link-update stopped`, `sendspin-link-run`'s factory reset) and on kernel patches (2002, 5005). `release.yml` ships only `sendspin-link-armv7`; `install.md` updates scripts "by SSH". The first release that needs a newer script will install from the page onto an old root and fail in ways the trial does not see (G3). **Fix:** an interface number in the overlay (`/etc/sendspin-link/overlay`) and the minimum the binary needs, checked by `link-update` before staging and shown on the page; better, release a bundle (binary and scripts) that `link-update` installs together. | `.github/workflows/release.yml`, `linux/build-rootfs.sh`, `link-update` `check_bin`, `docs/install.md:138-147` | fixed 2026-12-15: `/etc/sendspin-link/root` (level 1) and `needs-root=` in `-V`; `link-update` refuses a player that needs more, the page shows both, the player logs a mismatch (tested). Bundle releases not done: the check is enough for now |
| G5 | med | **The paths that guard the Link have no automated test.** On the PC build `with_press` returns `run()` at once (`!ON_LINK`), the updater and factory reset are off, and the access point is a stand-in local address. So the press gate, its limits, the upload wait and the access-point rules are covered only by hand tests on the one unit. G1 and G2 are both the kind of thing a route test catches. R19's open part, now more pressing. **Fix:** a test switch that makes the PC build behave as the Link for the press path (the press injected through a test file, as `/run/sendspin-link.press` does), and assertions for: no install, upload, reset or first password without a press; nothing but the setup routes for an access-point peer. | `src/app_web.cpp:356`, `tests/web_api_test.py`, roadmap R19 | fixed 2026-12-15: `SL_TEST_GATES=1` gives the PC build the Link's press gate (its press: `<state>/test-press`); route tests for the first password, the restore, and the access point's rules |
| G6 | low | **With a page password, the access point serves everything to whoever sends it**, though `docs/settings.md:316` says "only the setup is served, whatever the password". The password then crosses an open Wi-Fi network in clear (HTTP Basic). **Fix:** on the access point answer 403 for every non-setup route, password or not (the owner has the 10 s hold and the LAN), or correct the doc. | `src/web_ui.cpp:237-241`, `docs/settings.md:316` | fixed 2026-12-15: 403 for everything but the setup on the access point, password or not; doc corrected |
| G7 | low | **Long handlers run on the one web thread, and `stop()` waits for them.** A Wi-Fi scan (90 s), a test join (120 s) and an update check (40 s) hold the server, so the page is dead for everyone meanwhile. `stop()` joins that thread, and `press_join()` waits for a join of up to 3 minutes. `link-down` waits only 5 s: a reboot in that window kills the daemon without its goodbye to Music Assistant (back to the mDNS cycle), and a restart for settings hangs until `link-alive` kills it at 60 s. **Fix:** run scan, test and check through `start_job` (the page already polls `press_done`), and make the jobs abandonable at stop. | `src/web_ui.cpp:332-337`, `src/app.cpp:831-845`, `linux/overlay/etc/init.d/link-down:7-8` | fixed 2026-12-15: scan, test and check on threads of their own (two at most, else 503); a password-vouched action is a background job; the stop kills their scripts (`sl::proc::Cancel`) instead of waiting |
| G8 | low | **The real-time audio threads log synchronously.** A line takes `zone_mutex` and a blocking `write()` to the log file on eMMC, from the `SCHED_FIFO` output and capture threads (underrun, stall, overrun). A slow flash write at the moment of an underrun can cause the next one. Throttled (first 5, then every 100th), so impact is small. **Fix:** count in the audio thread, log from the main loop. *Impact unverified.* | `src/alsa_output.cpp:108-129`, `src/alsa_capture.cpp:111-125`, `src/util/log.cpp` `vwrite` | fixed 2026-12-15: the audio threads' lines deferred to a fixed buffer, written by the main loop (`tests/log_test.cpp`) |
| G9 | low | **CI and release gaps.** The armv7 binary is built but never run (`qemu-arm -V` would catch a release that does not start, the trial's own failure case). `release.yml` does not wait for `ci`. Actions are pinned by tag, not commit, in a workflow with `contents: write`. Fuzzing is a minute a push with no corpus kept between runs and no longer scheduled run. `backup_parse` (network input through `/api/restore`) has no fuzzer. | `.github/workflows/*.yml`, `fuzz/` | fixed 2026-12-15: the armv7 binary run once under qemu-arm; `release.yml` runs all of `ci.yml` first; actions pinned by commit; the fuzz corpora cached between runs, a weekly 15-minute run of each fuzzer (both dropped 2026-12-18: fuzzing is run locally after major changes, CI only builds the fuzzers); `fuzz_backup` (which found control characters in backups at once: refused now) |
| G10 | low | **`/run/link-net.log` only grows** (tmpfs): the watcher, each trial, each access-point start and stop and each watchdog restart append; nothing trims it. Slow, but a Link that is offline for weeks retries the access point every 5 minutes. **Fix:** trim in the watch loop past 256 kB. | `linux/overlay/etc/init.d/link-boot:31`, `link-net:533`, `src/net_control.cpp:226` | fixed 2026-12-15: the watcher cuts `/run/link-net.log` to its last 64 kB past 256 kB (tested) |
| G11 | low | **The update check needs a correct clock, and the Link has no RTC.** Before NTP or Home Assistant has set the time, TLS certificate checks fail and the page says "GitHub could not be reached". **Fix:** say "the Link's clock is not set yet" when the year is before the build's. *Unverified on a device.* | `link-update:191` | fixed 2026-12-15: a clock earlier than the root's build says so (tested) |
| G12 | nit | Doc drift: `alsa_output.h:5` still says the card is single-speed (44.1 or 48 kHz); `daemon.md` says the button pauses "while audio arrived in the last 1.5 s" (the code uses the group's state first); `daemon.md`'s options omit `-V`; `mdns_responder.h` "IPv4 only" wants "IPv4 transport". | as named | fixed 2026-12-15 |
| G13 | nit | `ah.entities` returns a copy of the whole entity list on every state publish (F19 built it once, but it is still copied each time). Return a reference or a `shared_ptr`. | `src/app_ha.cpp:37`, `src/esphome_api.cpp:473` | fixed 2026-12-15: the table shared (`shared_ptr`), never copied |
| G14 | nit | Hardening: `CONFIG_RANDOMIZE_BASE=n`; no `Content-Security-Policy` on the page; whether the static binary is PIE with stack protection is *unverified*. Worth a look since the daemon stays root (F10, declined). | `kernel/config/link.config:13`, `src/web_ui.cpp` `respond`, `cmake/toolchain-link.cmake` | fixed 2026-12-15: KASLR on (seeded by kexec_file_load at a software reboot; lk gives none at a cold boot), the player with stack canaries (no static PIE from zig 0.13), a Content-Security-Policy and no-referrer on the page. KASLR without effect since 2026-12-18: reboots no longer go through kexec and lk gives no seed. The rest of the kernel's hardening: P7 of 2026-12-19 |

### Missing or weak features

| # | Feature | Value | Effort | Notes | Status |
|---|---|---|---|---|---|
| N1 | Signed releases | high | small | R9's open part. An ed25519 signature checked by `link-update` against a key in the root; the sha256 beside the binary only catches corruption. One-click install as root from GitHub wants this before the first tag | done 2026-12-18: minisign, two keys (one cold), the tag in the trusted comment, offline signing of a draft (docs/releasing.md); a setting to turn checking off and a repository and key of one's own |
| N2 | Whole-system update from the page (scripts, root, kernel) | high | medium-large | M1's open stages. Start with a script bundle (G4), then an A/B root chosen by the initramfs, the kernel last. The kernel part can come now: the image lives in `boot_a`/`boot_b` (2026-12-18), so an A/B kernel update is possible | done 2026-12-18 for the whole system: A/B slots, each an image and a root, a system bundle per release (`settings.md#updates`) |
| N3 | Sources without Music Assistant: AirPlay 2, Spotify Connect, perhaps a UPnP renderer | high for WiiM parity | medium each | The largest gap as a standalone streamer: with Music Assistant down the Link is only a preamp. shairport-sync and librespot as optional helpers feeding a fourth output owner. A design decision: the project may prefer to stay a pure endpoint | open |
| N4 | Parametric EQ on the RCA pair (5-10 bands, REW import) | med | small-medium | The biquads, glides and headroom rule exist; bass and treble only today | open |
| N5 | Sync and lip-sync controls on the page | med | small | The output delay is shown but set only from the server; `-l` is command-line only. An AVR on optical adds tens of ms. Also a lower-latency monitor mode for a TV (60 ms today) | open |
| N6 | Headphone behaviour | med | small | One volume for everything: plugging in headphones keeps the speaker volume. A remembered headphone volume and a headphone limit | open |
| N7 | Crash evidence | med | small | "after a crash, or killed" is all a crash leaves. A backtrace from a signal handler into the log; pstore/ramoops for kernel panics (replaces the parked crash kernel); the last crash in diagnostics. First check on the hardware that lk leaves a reserved RAM region alone across a warm reboot (see [System ideas](#system-ideas-from-harmony-ng-v4-2026-12-19)) | open |
| N8 | Soak telemetry | med | small | Counters that survive restarts (restarts by reason, underruns, mDNS cycles used, watchdog actions), a daily line in the log. Makes the beta exit a measurement | open |
| N9 | Now playing on the page | low-med | small | Title, artist and artwork through the metadata role; the Control section has transport but no state beyond the format | open |
| N10 | A reset for passing the unit on | low-med | small | The factory reset keeps the logs (Wi-Fi names, addresses), `netloss-*.txt`, the update folder, the SSH host keys and `authorized_keys` | partly done (fa491bb: the reset can remove the SSH keys); the logs, `netloss-*.txt` and the update folder stay |
| N11 | More than one saved Wi-Fi network | low | small | One network; a second (a phone hotspot, a new router) needs a re-entry | open |
| N12 | Rollback without the page | low-med | small | A button gesture at start (held during the "ready" animation) that puts the kept player back. Pairs with G3 | open |
| N13 | 192 kHz; Opus for weak Wi-Fi | low | medium; small | The CS42526 has a quad-speed mode; Opus is built for the PC target only | open |
| N14 | Idle behaviour | low | small | No auto-standby, no LED night schedule (Home Assistant can automate brightness). *What the DACs and CPU draw idle was not checked* | open |
| N15 | mDNS probing and IPv6 transport | low | small-medium | Conflicts are shown, not avoided; an IPv6-only LAN cannot discover the Link | open |
| N16 | Split outputs: two players | med | medium | Idea (2026-12-19), off by default: the RCA pair and the headphone pair as two Sendspin players in Music Assistant ("Echo Link" and "Echo Link (headphones)"), to group or play apart. Possible as is: the pairs are separate TDM channels (1–2 RCA and the sub on 5, 3–4 headphones) with their own DAC volume; sendspin-cpp has no global state and takes its own port, and the mDNS responder announces several services. Needs: a mixer in the output (each player writes its own channels, in place of one owner for the whole output); one rate for both while split (the bus has one clock: both ask for 48 kHz, so no 96 kHz split); sync per player against the same server clock; player B is the headphones *and* optical/coax out (they share 3–4), so an amplifier on optical makes it a second zone; the headphone mute (no plug) a setting, so the jack can be a line out and S/PDIF works without headphones; per zone choices for the knob, the button and the ring, Bluetooth and the monitor, volume and startup volume, fixed or variable; a second pairing and media player for Home Assistant. Crossover and tone stay with player A; the line-in stays one source | open |

### Reviewer's order

1. **G1 and G2, with G6 and the tests of G5.** Before the access point or the press gate is described as protecting
   anything. Small changes; the tests are the larger part and are what keeps them fixed.
2. **G3, G4 and N1** before the first tag anyone updates from: a trial that notices a build that does not work, a
   binary that knows which root it needs, a signature.
3. **The open hand tests, then a soak** (with N8 so it yields numbers): the purple light and a real press, the
   headphone burst, the access point from a real phone (done 2026-12-16), the S/PDIF fallback with a real source, a pairing by code (done 2026-12-21).
   Then the second unit and `install.md` end to end.
4. **File the upstream reports** (drafts 1 and 3) once the owner agrees; the mDNS cycle stays as the fallback.
5. **G7 and N7**: the web thread never blocked, and a crash that leaves a reason.
6. **N2** is done (2026-12-18: updates through the two slots); then the appliance items by taste: N5, N6, N4, N9; N3 only if the Link should
   stand without Music Assistant.

Batch with any of these: G8-G14, N10, N12.

### Earlier items to close, cut or re-rank

| Item | Suggestion |
|---|---|
| R7, R8 (press gate) | Reopen as G1: fixed for the named actions, bypassed by the first password |
| C2 (access point serves only the setup) | Reopen as G2: holds only for connections to 192.168.73.1 |
| R9 (signed releases) | Re-rank up: a release blocker (N1) |
| R19 (route tests, TSan over the daemon) | TSan part: close (CI's `tsan` job drives the daemon). Route part: the press path is what is left (G5) |
| F22 (ThreadSanitizer) | Close |
| F10 (everything as root) | Keep declined, but note the consequence: the settings page is the root boundary, so G1 and G2 are root findings |
| Crash kernel (parked) | Cut; pstore/ramoops and a daemon backtrace (N7) give the evidence for less |
| "Home Assistant keeps an old address" | F12's re-announce after a carrier flap likely fixed it: try the Wi-Fi to Ethernet move once, then close |
| "Player stuck while stopping" | Close after the soak if not seen; the remaining ways to hang a stop are G7's |
| Fresh install end to end; OTA warning | Keep as a release blocker |
| M1 (update path) | Split: scripts with the player (G4) now, A/B root and kernel later (N2) |

### Review of the fixes (2026-12-15)

An independent review (Fable) of 5af525d, the fixes for G1-G14. Verdict: fit to push once H1 is fixed; no high
findings, no way round the first-password gate or the access point's limits. G3 and G5 partly fixed (H4, H6), G7
with rough edges (H2, H3, H5), G8 introduced H1. All fixed below; on the Link (2026-12-15): the new root and player
(a player refused on the older root, then kept after a minute with its parts up), the kernel with KASLR (a new
address at each software reboot), the USB gadget at 10.217.46.2, the access point at 10.94.173.1/28 with IPv6 off
and the strict reverse-path check.

| # | Sev. | Finding | Where | Status |
|---|---|---|---|---|
| H1 | med | **The deferred log keeps the tag as a pointer, and one caller's tag dies before the flush.** `Deferred::tag` is stored as `const char*` on the assumption that every call passes a literal. `KernelPcm::open` logs with `tag_.c_str()`, a member string. When the capture thread (marked deferred by `set_realtime`) reopens a failed device, `AlsaCapture::open_pcm` makes a `KernelPcm`, the open fails and logs, and the object is destroyed on return. `flush_deferred` then reads the freed tag. Reproduced with ASan using the real `pcm_kernel.cpp` and `log.cpp` (heap-use-after-free in `emit`, freed by `~KernelPcm`); the test is in `review2-build/uaf/t.cpp`. It fires once per failed reopen (1 s, 2 s, … 30 s apart) while the line-in device is in trouble, in a root daemon. **Fix:** copy the tag into the entry (`char tag[16]`), or make `KernelPcm` hold a `const char*` literal. Add a `log_test` case with a heap tag. | `src/util/log.cpp:165`, `:219`, `:196`; `src/pcm_kernel.cpp:55`, `:69`, `:84`; `src/alsa_capture.cpp:28-39`, `:73-85` | fixed: the tag copied into the entry; `log_test` with a tag freed before the flush |
| H2 | low | **The stop's cancel can kill `link-net apply` half way, and the trial then never ends.** `press_join` now SIGKILLs the scripts of the running action. The access point's join runs `link-net apply` (waited, so noted) on that worker. `apply` makes `/run/link-net.pending`, moves the new settings in, runs `locked_up` (seconds), and only then starts the timer that reverts. Killed inside `locked_up`: the marker and `network.conf.prev` stay, no timer runs, the phone's unconfirmed network stays in force, `up` may be half done, and every later network save answers "a change is already on trial" until a reboot or the 10 s hold. The comment "a network on trial goes back by itself" is wrong for this window. Smaller cases of the same kind: a killed `wifi-test` leaves its daemonised `wpa_supplicant` associated on `wlan0` until the next `up` or test; a killed `scan` leaves `wlan0` up. Needs a stop (restart, reboot, update) within the few seconds of `apply` during a phone's join, so rare. *By reading; not reproduced.* **Fix:** do not cancel short commands that change state (`apply`, `confirm`, `revert`): a shield scope, or note only the long waits (`online`, `wifi-test`, `scan`, `check`, `fetch`). | `src/app_web.cpp:496-500`; `src/net_control.cpp:200-209`; `link-net:516-546`; `src/util/proc.cpp:60-64` | fixed: link-net's apply, confirm and revert run shielded from the cancel (`Cancel::Shield`); a stop during the join's wait reverts its trial. A killed Wi-Fi test may still leave its wpa_supplicant until the next change (noted) |
| H3 | low | **With a page password, a refused upload is never deleted.** `with_press` hands only `run` to `start_job` and drops `dropped`. When `start_job` refuses (another job running, or stopping), the upload's `<upload>.waiting` file (up to 32 MB on `/data`) stays until the next upload renames over it. Before this commit the password path ran inline and `stage_json` consumed the file. **Fix:** pass `dropped` to `start_job` and call it on refusal. | `src/app_web.cpp:400`, `:455-458`, `:157-167` | fixed: `start_job` takes the upload's cleanup and calls it on a refusal |
| H4 | low | **The trial's "sound card" check is weaker than G3 asked, and can blame the build for the Link's state.** `parts_up` counts only `capture_up_`. (a) With line-in off there is no `cap_`, so nothing of the sound card is checked; the playback device is never checked, so a build that cannot open the output is still kept after a minute. (b) `capture_up_` is set once at start and never retried. If the capture cannot open for a reason the previous build shares (a kernel whose capture device moved, a hardware fault), every update is rolled back after 5 minutes as "did not work", until line-in is turned off. All three parts are fixed at start, so the 5-minute wait cannot change the outcome. `settings.md` describes the check accurately. **Fix:** probe the playback PCM at start for the sound card part; count the capture only if the previous version had it up (a marker written at confirm), or leave it out. | `src/app.h:219-221`; `src/app.cpp:269`, `:305`; `src/updater.cpp:117-136` | fixed: the sound card part is the output device (it opens, or is busy), not the line-in |
| H5 | low | **A cancel can miss a child that has not yet called `setsid`.** `Cancel::cancel` and `Cancel::add` send `kill(-pid)`. The child becomes a group leader only in `exec_child`, after the fork; before that the group does not exist and the kill fails with ESRCH. `run()` also ignores `note()`'s result. The child then runs to its end and the stop waits it out, as before the commit (`link-alive` kills at 60 s). The window is the fork-to-`setsid` time, under a millisecond. *By reading; not reproduced.* **Fix:** `kill(pid, SIGKILL)` as well as `kill(-pid, …)`, or `setpgid(pid, pid)` in the parent too. | `src/util/proc.cpp:31`, `:60-72`, `:91`, `:116` | fixed: the child itself is killed too, not only its session |
| H6 | low | **G5 is marked fixed, but the gates on the actions themselves still have no test.** The route test covers the first password, the restore and the access point. Install, rollback, upload and factory reset have no handler on the PC build (`Updater` is enabled only `ON_LINK`; `factory_reset` is set only `ON_LINK`), and the test runs with `-e 0`, so forget-key has no API. The new password-vouched job path (`start_job`, `press_done`) is untested too. **Fix:** under `SL_TEST_GATES`, register stand-in handlers for these routes and assert "no press, not done", "press, done" and "password, job". Or reword the roadmap's G5 status. | `tests/web_api_test.py:144-173`; `src/app_web.cpp:114`, `:127` | fixed: stand-in rollback and factory-reset handlers on the PC build under test; route tests for the press, a second request cancelling both, and the password's job |
| H7 | nit | `SL_TEST_SETUP_AP_NET` is read by the Link build too (the string is in the armv7 binary), unlike `SL_TEST_GATES`. Only root's environment can set it, but it can move or widen the network that counts as the access point. Compile it out on the Link (`SL_LINK_HW`). | `src/util/netinfo.cpp:192` | fixed: compiled out of the Link build (neither test variable is in the armv7 binary) |
| H8 | nit | A peer in 10.94.173.0/28 counts as "on the access point" even while the access point is off, and the clash check looks only at the Link's own address. On a LAN that contains that range with the Link outside the /28 (a 10.94.173.0/24, say), clients at .1-.14 get 403 for all but the setup, and Home Assistant there is refused. Unlikely. Compare network overlap in the clash check. | `src/util/netinfo.cpp:188-224`; `src/app_setup.cpp:118` | fixed: a client counts as on the access point only while ap0 is up; the clash check compares the LAN's whole network with the /28 |
| H9 | nit | **Docs and comments behind the code.** `settings.md`'s API section does not say that with a password forget, install, rollback, upload and factory reset now answer `{"ok", "job"}` (rows `:353`, `:360-362` and the paragraph at `:364`); that paragraph omits the first password's press; the restore row omits `password_skipped`. The `-V` help text still says "print the version and exit" (`src/options.cpp:45`). `README.md:92` says "tested on the Link" for a row that now includes the untested parts rule. `src/app.cpp:845` says the action "finishes first"; it is now cancelled. | as named | fixed |
| H10 | nit | **CI.** `apt-get install qemu-user` runs without `apt-get update` (`ci.yml:35`; `system.yml` does update first). The release job builds the binary again, so the one released is not the one qemu ran; download the `link` job's artifact or repeat the `-V` check in `release.yml`. A tag push runs `ci.yml` twice (its own `push` trigger and the call from `release.yml`). The action SHAs could not be checked offline: **unverified**. | `.github/workflows/ci.yml:35`; `release.yml:13-36` | fixed: apt-get update first; the released binary itself run under qemu; tags no longer run ci.yml twice; the pinned SHAs checked to exist |
| H11 | nit | **G8's remainder.** The audio threads still allocate while building arguments (`sl::log::err(...)` returns a `std::string`), and they take `g_defer_mu`, a plain mutex the flusher holds while it copies 32 entries. `log.h` says "no allocation". Small next to the eMMC write that is gone. Use `try_lock` on the real-time side and count a miss as a drop. | `src/alsa_output.cpp:129`; `src/alsa_capture.cpp:44`, `:125`; `src/util/log.cpp:217`; `src/util/log.h:28` | fixed: the real-time side never waits for the lock (a busy lock counts as a dropped line); `log.h` says what still allocates |
| H12 | nit | While a Wi-Fi test runs on its own thread (up to 120 s), a network save or a second test is refused with "a phone is setting the network up", which is not what is happening. Before the commit the single web thread made this unreachable. Give the test its own message. | `src/net_control.cpp:84`, `:129-130` | fixed: the refusal names who holds the network change (a phone, a Wi-Fi test, the page) |

## Refactoring pass (plan of 2026-12-13)

A step back once the feature set settled: code quality, duplicate code and the debt left by code borrowed
from several projects. Each phase keeps behaviour identical and is tested before the next.

| Phase | Work | Status |
|---|---|---|
| 0 | Safety net: CI (host and Link builds, tests, fuzz smoke, clang-tidy, shellcheck, Python lint); snapshot tests of the Home Assistant entities and the status JSON; the DAC volume math as a tested pure function; clang-tidy clean again | done (be5b00b; clang-tidy with phase 1) |
| 1 | Shared helpers: one clock, one process runner (no shell), file helpers, text helpers (hex, base64, lower), a small JSON writer, network info (interface, MAC), a log helper with time, level and tag | done |
| 5 | Borrowed code: THIRD-PARTY rows (Improv port, persistence provider, Bluetooth firmware), origin headers on ported files, the persistence provider out of sendspin-cpp's examples, sendspin-cpp pinned, upstream reports for the bugs worked around, kernel patch 7001 split, dev-only kernel tools apart | done; the upstream reports are drafts in `upstream.md`, not filed |
| 2 | Settings defined once: one table drives apply, save, the Home Assistant entities, state and commands; a test ties it to the settings page | done |
| 3 | `main()` broken up: an `App` with `ha_bridge`, `web_handlers`, `net_control`, `system_info`, `setup_hooks`; the main loop's statics become members; a platform interface for most `SL_LINK_HW` blocks | done (main.cpp 1647 lines to 24; `SL_LINK_HW` blocks from 29 to 5) |
| 4 | Module hygiene: `LinkHw` split (mixer, inputs, LEDs, controls), WPA key derivation in its own file with test vectors, ESPHome clients joinable, sends that never wait (a client that stops reading is closed, instead of per-client queues), one stop signal for the poll loops, one error-string convention | done; Bluetooth management commands cannot be tagged (the protocol has no request id): the drain before each command stays |
| 6 | Scripts: `link-net`'s failure-reason mapping and `wpa_cli` calls factored, a `status` command, a host test harness, shellcheck | done |
| 7 | Comments and docs: dated history out of code comments into `findings.md`, `daemon.md` for the new layout | done |
| 8 | Hardware retest on the Link (boot, playback, line-in, knob, button, lights, entities against the snapshot, settings page, network trial, phone setup, 10-second reset) | done 2026-12-13 for what needs no hands: the new kernel (no `/dev/mem`) through a software reboot, playback and line-in, both snapshots, settings saved from the page and Home Assistant, a Wi-Fi trial (WPA3, the signal through `link-net status`) reverted unconfirmed; open: the knob, the button and the lights, the 10-second hold, a phone's setup |

### Review of the refactoring (2026-12-13)

An independent review of be5b00b..4e482a2 before they were pushed. No critical findings; all fixed in the next
commit except where noted.

| Severity | Finding | Status |
|---|---|---|
| high | The host snapshots described the build machine (its thermal zone and cpufreq): CI would have failed | fixed: the PC build shows neither; the host snapshot holds the default settings' values too |
| medium | The link-net test relied on the PATH: under busybox ash (which runs its applets first) it changed the host | fixed: with a test root, link-net refuses to run unless every tool that changes the system is a stub |
| medium | The timezone change still raced the log's localtime_r (musl's tzset reads the string setenv frees) | fixed: one lock around every localtime_r and the change |
| medium | Home Assistant's time was asked again only on its pings, which a busy link does not get | fixed: the main loop asks each connection every 6 h |
| low | link-net test timing margins; "at once" not timed; one dropped client logged once a message; a shutdown race on the API pointer; a capture could outlast its time; base64 not strict; two scripts outside shellcheck; snapshots without `disabled_by_default` | fixed |
| nit | Stale `main.cpp` references, a dead status field, two dates, a misplaced comment, an ambiguous JSON overload, the waker's eventfd failure, warnings for successful Wi-Fi tests, an unpinned zig and ruff in CI | fixed |
| note | `link-net`'s security: `*SAE*` (FT-SAE now WPA3) instead of `SAE*` | kept (intended) |

## Settings page usability (review 2026-12-16)

A review of the page found it crowded: 18 sections of equal weight in one column, 12 forms, about 1,800 words of
help, diagnostics ahead of the settings, rare tuning beside everyday choices, and nothing to show unsaved changes.

| Step | What | Status |
|---|---|---|
| 1 | Bugs: a restart-save reloaded every form and wiped unsaved edits elsewhere; the setup network's join error was unstyled; the 2 s status refresh rewrote the Bluetooth list and took the focus off its *Forget* buttons. The setup network's phone now sees only *Set up Wi-Fi* | done |
| 2 | Six tabs (Home, Sound, Inputs, Device, Network, System) with links by `#`; the pairing banner above them; Outputs split into Outputs, Tone and Subwoofer, Knob/button/lights into two; status split between Home (day to day) and System's Diagnostics; unsaved changes marked (a dot on the tab, the button, a warning on leaving) | done |
| 3 | *Advanced* folds for ten rarely needed fields; every help text cut to about a line (the detail is in [settings.md](settings.md)) | done |
| 4 | Tone, sub, input and brightness apply as they change; *restarts* marks and *Save and restart*; one rule for button styles; *Restart the player* and *Restore* ask first; no `alert()`; the log button toggles; 44 px buttons on touch screens; `role="status"`/`"alert"`, `<output>`; inline styles to classes; rows hidden that do nothing (the Wi-Fi rows on Ethernet only, the line-in's while it is off, the gain on a digital input) | done |
| 5 | The tabs as a menu on the left from 1,000 px | done |
| — | Hand check on a real phone: each tab, a deep link from the banner, a restart-save with another form unsaved, the captive portal | open (rendered and driven in headless Chromium against the Link's live data, on a phone's and a desktop's width) |

## System ideas from harmony-ng v4 (2026-12-19)

harmony-ng (the Harmony Hub firmware that moved to a mainline 6.18 LTS kernel first) shipped v4 with a few
system-level changes. Each was weighed for the Link:

| # | Idea | Status |
|---|---|---|
| S1 | **Persistent panic log** (pstore/ramoops): the kernel's last log kept in RAM across a reboot | open, as N7's kernel part. Needs a `reserved-memory` ramoops node in the DTS and `CONFIG_PSTORE_RAM`; first check that lk leaves that region alone on a warm reboot (a watchdog reset), or it gives nothing |
| S2 | **Read-only SquashFS root per slot**: each slot's root one image file on userdata (`root-a.sqfs`, `root-b.sqfs`), loop-mounted by the initramfs, with `/var`, `/tmp` and `/run` on tmpfs. All writable state is already in `/data/sendspin-link/config` and `system/`, so no writable overlay is needed | open, to consider. For: a root that cannot drift or be changed by accident; an install writes and hashes one file instead of unpacking a tar; the initramfs could check the root against the release's signed checksums at boot. Against: build, initramfs and `link-update` changes; no editing a file in the root over SSH to try something (a tmpfs overlay as a debug option would cover that); the A/B system bundles already keep the root unchanged. lz4 or zstd rather than XZ (unpacking XZ is slow on the A35); space is no reason (1.5 GiB userdata) |
| — | Own GPL drivers in place of vendor code | already so: every driver is a patch in `kernel/patches/`. The exception is the MT7668 Wi-Fi driver (MediaTek's vendor driver, about 217k lines); a clean rewrite is out of scope while it works. Upstreaming the small drivers: [upstream.md](upstream.md) |
| — | Kernel futexes | already so: `CONFIG_FUTEX=y`, and musl uses them (harmony-ng's 2.6.31 kernel and old C library spun on the CPU instead) |
| — | ZRAM swap | declined: their Hubs have 32 or 64 MB; the Link has 512 MB with the daemon at about 20 MB, and the daemon locks its memory for the audio thread, so swap would not be used |

## Maturity and completeness review (2026-12-19)

An independent review (Fable) of `f754ae9` (v0.1.0 plus one roadmap commit), read-only. The update path, the web
server, the settings, the scripts and the initramfs were read in full; Bluetooth, the audio path and core, the
kernel, build, CI and release tooling, and the docs each by a sub-review whose stronger findings were checked
against the code. Run: `link-update`'s suite with the scripts under busybox ash (122 of 122 pass), and `link-update
check`'s parsing against GitHub's real `releases/latest`. Each finding says how far it was checked: **verified**,
**reproduced** (a scratch test), **by reading** (a sub-review's reading), or ***unverified***. This review's ids are
P (findings), D (docs) and E (features), so they don't collide with earlier sections. Nothing implemented yet.

### Verdict

**Maturity: beta. The engineering is at release-candidate level; the field exposure is at alpha level.**

No high finding. Nothing found gets round the press gate, the setup network's limits, the signature check or the
slot logic. Three medium findings are real bugs or gaps in behaviour (P1, P2, P5), two are about how little the
newest and least-tested parts have run (P3, P4).

The reason it is not more than beta is time, not code. The repository is ten days old (135 commits, 2026-12-09 to
12-19, one author). The A/B update system, the signing, the userdata layout and the SSH key handling were all
committed on 2026-12-18 between 12:29 and 22:18, and `v0.1.0` was tagged at 23:02 the same day. That updater is
the one every v0.1.0 Link carries, and it is what has to deliver every later fix. It has good scripted tests and
was tried by hand on two units, but it has no soak, and "Check for an update, Install" has never run against a
published release (v0.1.0 is the first one there is).

**Completeness: 9/10 as a Music Assistant endpoint** (was 8.5), **7/10 against a WiiM-class streamer** (was 6.5).
Since the last review it gained signed whole-system updates with a way back, a Bluetooth sink, SSH key management
and a fresh-install path from release files. What is left is the appliance layer around Home Assistant (no update
entity or background update check, no "amplifier on" signal, no volume entity when Music Assistant is away), the
TV case (N5), and sources without Music Assistant, which the owner has ruled out.

#### Where it is solid

- **The update path.** The running slot is never written; the other slot is taken out of service before its first
  write; every way back (lk's tries, three crashes, parts not up in 5 minutes, no player in 10 minutes) has a
  scripted test with a model of lk. Signatures bind the release to its tag, older releases are refused, the release
  is a draft until signed offline. `link-update`'s 122 checks pass under busybox as well as dash.
- **The page as the root boundary.** Host check, the header, per-address lockout, the first password and the update
  source behind the button, the setup network judged by the client's address. The route tests assert each of them.
  The page's script builds its HTML through `esc()` or `textContent` everywhere checked.
- **Parsers.** No memory-safety bug found in SDP, AVDTP, AVRCP, RTP/SBC, GATT, Improv, the ESPHome API, HTTP or
  the settings files. Everything written to a shell-sourced file is validated field by field.
- **The output's state machine.** Non-blocking PCM, exactly-once "played" accounting inside `AlsaOutput`, no spin
  paths, deferred logging, one owner at a time.
- **Supply chain.** Every download hash-pinned or signature-checked, actions pinned by commit, a package lock, a
  weekly build of the whole system through the release's own script.
- **The docs.** All 43 settings, every command-line option, the lights table, the update rules and every internal
  link match the code. That is rare.
- **The review habit itself.** Each batch reviewed before it was pushed, each finding recorded with its outcome.

#### Where it is weakest

- **Hours run.** Two units, one phone, no multi-day soak, hand tests still open (an Android phone, the button's
  Bluetooth keys, the S/PDIF fallback with a real source, a pairing by code (done 2026-12-21)).
- **The layers without tests are where this review's bugs are**: the glue between sendspin-cpp and the output (P1),
  Bluetooth's policy and persistence layer (P2), the initramfs (P8).
- **Nothing notices an output that has stopped working** (P6), a kernel that has oopsed (P7), or a confirmed slot
  whose root is damaged (P8). Each leaves a Link that looks alive.
- **One maintainer.** The upstream reports are still drafts, the unlock cannot be linked yet (done 2026-12-19/20: linked, install through firebreak), and there is no
  security contact, changelog or troubleshooting page for the people the release now invites.

### Findings

Counts: **high 0, med 5, low 28, nit 4** (P34 to P37 are groups of nits).

| # | Sev | Finding | Where | Fix | Status |
|---|---|---|---|---|---|
| P1 | med | **Chunks the stream drops are counted as written but never as played.** When the output cannot be configured (a phone is taking it, a phone newer than the stream holds it, or an open failed and the 2 s retry runs), `on_audio_output` returns `pcm.size()`. sendspin-cpp adds those frames to its queue estimate; only frames the output took are ever reported played, and the estimate is cleared only between streams. The library's guide says a discarded frame must be reported played. Scenario: a group plays a live input (pause refused) and a phone takes the output for ten minutes; when the phone stops, the stream comes back with a ten-minute phantom queue, so its chunks are judged late and the Link stays silent or out of sync until the stream restarts. A failed open that later succeeds leaves 2 s of the same. Same family as the roadmap's F1 (2026-12-13) and B4. *The contract breach is verified against both sides; the audible effect is derived, not heard.* | `src/player_glue.h:54`, `:61`; `src/app.cpp:108-110`, `:122-135`; `sendspin-cpp/docs/integration-guide.md:288`; `sendspin-cpp/src/sync_task.cpp:466-470`, `:1054-1062` | In both drop paths report the frames as played now. A glue test with a fake `OutputFns` that asserts written equals played over a refused configure, a retry window and a hand-over | open |
| P2 | med | **A phone forgotten while Bluetooth audio is off comes back after a restart.** `forget()` removes the key in memory and sets `save_pending_`, which only the control thread's `look_after` writes, and only while the radio runs. With Bluetooth audio off the control thread may not exist at all. The page shows *Forget* while off and answers "Forgotten"; the file keeps the phone and its link key. After any restart the phone is paired again. A save pending at `stop()` is lost the same way. *Verified; reproduced in a scratch test.* | `src/bt_audio.cpp:403-420`, `:197`, `:222`, `:247-250`; `src/app_bluetooth.cpp:131-134`; `src/web_page.h:790-792` | Write the file in `forget()` itself when not running; flush a pending save in `stop()` and the destructor. A test (needs P4) | open |
| P3 | med | **The updater in v0.1.0 was written, reviewed and released within one day, and its GitHub path has never run against a published release.** The A/B scheme (c389a9b, 12:29), signing (788292e, 14:45) and the userdata layout (0754083, 13:48) are all from 2026-12-18; the tag is from 23:02. `releasing.md` step 3 tests a draft by upload, so check, fetch, signature and install from GitHub are first exercised for real when v0.1.1 is offered to users. A fault there cannot be fixed by an update; owners would need an upload or SSH. Checked here: the check's parsing works on GitHub's real answer, and the scripted fetch tests pass. *Verified (history, procedure).* | `docs/releasing.md:44-59`; `link-update` `cmd_check`, `cmd_fetch`; git history of 2026-12-18 | Before each release, run the real path once: publish the candidate as a full release in a scratch repository signed with a test key, point a Link at it with `update_repo` and `update_key`, and install from the page. Make v0.1.1 an early, small release to prove the path on both units. Add a rule: a release candidate runs N days on both units first | open |
| P4 | med | **The layers that decide who gets in, and who has the output, have no automated test.** `BtAudio` (the pairing window, `allowed()`, guest eviction, the 16-phone limit, persistence, five threads), `BtRadio` and `BlePeripheral` are referenced by no test or fuzzer; `fuzz_bt` re-implements the media loop instead of calling `BtAudio::media`; the TSan run uses the PC build, where `start_bluetooth()` returns at once. `Player::on_audio_output` and the owner hand-overs in `app.cpp` have no test either. P1, P2, B1 and B4 all sit in exactly these places. *Verified.* | `fuzz/fuzz_bt.cpp:50-66`; `src/app_bluetooth.cpp:9`; `tests/` (none for `bt_audio`, `bt_radio`, `ble_peripheral`, `player_glue`) | Give `BtRadio` an interface as `BleIface` has; feed connections through `socketpair(AF_UNIX, SOCK_SEQPACKET)`; assert the gate matrix (window, known phone, key), forget, and a second phone displacing the first, under ASan and TSan. Point the fuzzer at `media()`. The glue test of P1 | open |
| P5 | med | **The licence texts of the libraries linked into the player are not shipped.** The licence archive and the root hold only this project's LICENSE, THIRD-PARTY.md, the kernel's COPYING and sendspin-cpp's licence. The static binary also contains IXWebSocket, noise-c, ArduinoJson, micro-flac, musl and libc++, whose MIT, BSD and Apache licences ask for their notice with binary copies. `THIRD-PARTY.md:43-45` says the root holds them "beside each Alpine package's own": the root is built without the packages' licence files. *Verified in the scripts; the legal weight is the owner's to judge.* | `tools/release-assets.sh:36-37`; `linux/build-rootfs.sh:77-81`; `THIRD-PARTY.md:9`, `:43-45` | Collect `_deps/*-src/LICENSE*` and musl's and libc++'s texts into the archive and the root; correct the sentence | open |
| P6 | low | **A lasting output error is never recovered, and nothing shows it.** An errno other than EAGAIN, EPIPE or EINTR is logged, the period dropped, and the loop goes on for ever reporting the stream's frames as played; the stall path ignores `prepare()`'s result; `configure()` returns early for the same format, so nothing reopens. The error count is local to the thread, Home Assistant's sensor counts only underruns and stalls, and `link-alive` watches the main loop. Music Assistant shows "playing", the Link is silent until someone restarts it. The capture has a reopen path already. *Verified.* | `src/alsa_output.cpp:108-112`, `:126-131`, `:34`; `src/alsa_capture.cpp:73-87` | After N failed periods close and reopen with a back-off; export the count; still failing after a minute: exit, so init restarts the player and the reason is in *Last restart* | open |
| P7 | low | **A kernel oops does not reboot the Link, and the kernel has none of the default hardening.** `PANIC_ON_OOPS` is not set. The hardware watchdog is fed by a bare busybox timer, so it sees a hung kernel but not a damaged one. Scenario: an oops in the vendor Wi-Fi driver while it holds rtnl; every later `ip` call hangs, including the network watchdog's own restart and reboot; the Link stays up, fed and silent. Also: the config starts from `allnoconfig`, which drops default-on options: no stack protector, FORTIFY_SOURCE, hardened usercopy or slab freelist hardening, on a kernel that runs a 218k-line vendor driver parsing frames from anyone in range of the setup network. SysRq and kexec stay in release images. *Config verified in a resolved build `.config`; the scenario unverified.* | `kernel/config/link.config:47-53`; `kernel/build.sh:29-31`; `link-boot:19` | `CONFIG_PANIC_ON_OOPS=y` now (one line; with S1's ramoops it also gives the evidence). Then `STACKPROTECTOR_STRONG`, `FORTIFY_SOURCE`, `HARDENED_USERCOPY`, `SLAB_FREELIST_RANDOM` and `_HARDENED`; no SysRq or kexec with `DEBUG=0` | open |
| P8 | low | **A confirmed slot whose root is damaged has no way out, and the initramfs has no test.** With `root-X/bin/busybox` gone, a good slot stays in the initramfs for ever, fed, even when the other slot is bootable with a root; a `DEBUG=0` image has no shell there and no SSH. With busybox there but the root otherwise broken, init dies, the kernel panics, and lk boots the same slot again, since it takes no tries from a good slot. Either way the fix is TWRP, with the case open. The root is not read-only: every boot writes into it (`/etc/localtime`, `resolv.conf`, firmware links), on the file system an `e2fsck -y` may have just repaired. The script also turns slots off and is only ever run on hardware. *By reading; not tried on a Link.* | `kernel/initramfs/init:97-104`, `:155-158`, `:167-193`, `:198-206`; `link-slot:127`; `link-boot:28`; `link-net:153`, `:299` | A count of boots that did not reach the player, kept on userdata or in misc, cleared by `link-boot`; a good slot that fails N times, or has no usable root, with the other slot bootable: `link-slot activate <other> good` and reboot. A stub harness as `tests/link-net` has. This is a concrete argument for S2 (a read-only root that can be checked at boot) | open |
| P9 | low | **`build.sh` only prints kernel options that did not stick.** A kernel version bump that renames `WATCHDOG_OPEN_TIMEOUT` or `LEDS_AW9120` builds, stages and is offered, without the trial's reset or the lights. A latent trap in the same loop: when the fragment's last `CONFIG_` line is a correctly-off `=n`, the loop's status is 1 and `set -e` ends the build without a word (reproduced in scratch; today the last line is `=y`). *Verified.* | `kernel/build.sh:33-37` | Collect the misses and fail (in CI at least); end the loop body with `:` | open |
| P10 | low | **CI's snapshot covers 10 of the Link's 49 Home Assistant entities.** The 39 hardware entities are Link-only; their snapshot is compared by hand against a unit. `ha_entities(hw, net, soc_temp)` is a pure function. *Verified.* | `tests/snapshots/ha-entities-host.json`; `tests/host-snapshots.sh`; `src/ha_bridge.h:16` | A unit test that dumps `ha_entities(true, true, true)` against the Link snapshot | open |
| P11 | low | **After a disturbance the Bluetooth buffer can sit far above its mark for a long time.** Prebuffering ends at any fill of 120 ms or more with no trim, the FIFO holds 1 s, and the correction is clamped to 0.3 % (3 ms a second). A 300 ms radio stall followed by the phone's backlog restarts about 180 ms high: some 40 s until a video is in sync again; after a configure retry it can be near 1 s, which takes minutes. The delay is reported once. Music is unaffected. *Verified by reading.* | `src/bt_audio.cpp:841-844`, `:853-855`, `:760` | Leaving the prebuffer, or when the smoothed error passes about 60 ms, drop the excess down to the mark (as the not-granted path does) | open |
| P12 | low | **One damaged SBC frame empties the buffer and reconfigures the output twice.** The rate filter applies only to frames that decoded (`r > 0`); a frame whose CRC fails carries its damaged header's rate into the "new rate" branch. Only a faulty or hostile paired phone can send one. *Verified; reproduced in a scratch test (44100, 16000, 44100).* | `src/bt_audio.cpp:756-763` | Drop the `r > 0 &&` | open |
| P13 | low | **SBC decoding runs under `fifo_mu_` on a normal-priority thread while the SCHED_FIFO feeder waits for the same mutex.** No priority inheritance, and that thread also serves SDP for strangers. The output's 80 ms of buffer makes it rarely audible. *Verified.* | `src/bt_audio.cpp:748-775`, `:860` | Decode into a local buffer; lock only for the copy | open |
| P14 | low | **Unpaired devices can hold every SDP channel and write to the log at will.** Idle is counted from the last packet, so two addresses sending a request every 9 s keep all four channels and a new phone's service query is refused. Each classic connection logs at INFO with a name the peer chose; the LE side was limited to once a link, this side was not. *By reading; the limits verified.* | `src/bt_audio.cpp:35-36`, `:557-568`, `:163-171` | Evict the oldest channel when full and cap a channel's whole life; once per device per minute in the log | open |
| P15 | low | **Without a page password, opening a Bluetooth pairing window needs no press.** Any LAN client can turn Bluetooth audio on and open the 2-minute "just works" window; whoever is in radio range then holds a pairing for good and can take the output at any time. In line with how the open page treats settings, but below the bar set for the first password and SSH keys, since the result outlives the window. *Verified.* | `src/web_ui.cpp:382`; `src/app_bluetooth.cpp:124-140` | `pair` through `with_press` while the page has no password | open |
| P16 | low | **A hung Bluetooth controller holds up more than its own thread.** `BtRadio::want()` keeps `cfg_mu_` through `link-bt`, the 15 s wait and ten configure tries; `set_pairable` takes the same mutex, so the page's *Pair a phone* (on the one web thread) and Home Assistant's button wait with it, and `App::stop()` waits in `bt_.reset()`. *By reading; the lock verified.* | `src/bt_radio.cpp:354-400`, `:416` | No waits under `cfg_mu_`; the loops look at the quit flag | open |
| P17 | low | **mDNS: a peer can forge log lines, make the Link multicast without limit, and read its LAN address from the setup network.** A conflicting SRV target is logged raw, and two alternating targets give a WARN a packet (each a flash write, sent to remote syslog and shown on the page): reproduced with a newline in a label. Any sender is answered, with no per-record rate limit, including unicast queries that arrive on `ap0` or `usb0`. `packet()` is called without `mu_` while `set_txt()` may reassign a service's text from the API thread. *Verified by reading; the log line reproduced.* | `src/mdns_responder.cpp:472-477`, `:350-358`, `:328` | The target through `clean_utf8`, the line once a minute; answer only senders on the announcing interface (`IP_PKTINFO`), one answer a second per record; take the lock | open |
| P18 | low | **Tone cuts have no headroom and clip.** The pad covers only the largest boost. A bass cut changes phase, so peaks rise although no frequency does: bass -12 dB raises a 30 Hz square's peak by 4.8 dB, -6 dB by 3.5 dB, and padded boosts still pass the input's peak by 0.3 to 0.7 dB; all of it is hard-clamped. Flat stays bit-exact. *Measured in a scratch test by the sub-review; the pad verified.* | `src/crossover.h:133`, `:217-220` | About 3 dB of pad whenever the tone is not flat, made up on AOUT1 as the crossover's is; or a soft clip | open |
| P19 | low | **A format change cuts up to about 40 ms off the end of the old track.** `configure()` waits for the ring to empty, then closes, and the close drops the four DMA periods already reported played. Heard, if at all, between tracks of different rates. *By reading.* | `src/alsa_output.cpp:39-41`; `src/pcm_kernel.cpp:93` | Wait until the device's delay is a period or less (or drain) before closing | open |
| P20 | low | **Starvation is invisible.** When the ring runs dry mid-stream the thread pads with silence, so the device never underruns and *Output underruns* stays 0 through the Wi-Fi dropouts it would be read for. *Verified.* | `src/alsa_output.cpp:155-173` | Count periods padded while the stream owns the output and audio arrived in the last 1.5 s; show it beside the underruns | open |
| P21 | low | **An upload's body is taken before any gate.** Without a page password, any LAN client can post 64 MB to `/api/update/upload` again and again: each is written to eMMC, holds the one web thread for up to 2 minutes, and is deleted only when the press is refused or times out. No code runs, but it is flash wear and a dead page on demand. *Verified.* | `src/web_ui.cpp:361-364`, `:398-429`; `src/app_web.cpp:216-228`, `:549-554` | Refuse before reading the body when the press budget is used up or something already waits; cap unconfirmed uploads per hour | open |
| P22 | low | **CI runs the Link's scripts under dash and GNU tools, not the busybox they run under.** Tried here: with only the scripts under test moved to busybox ash and applets, `link-update`'s suite passes 122 of 122. `link-net`'s cannot run under Ubuntu's busybox at all (its ash runs applets before the PATH, and link-net's own guard rightly refuses). Nothing would catch a GNU-only option in a later change. *Run in scratch.* | `.github/workflows/ci.yml` (lint job); `tests/link-update/run.sh`; `tests/link-net/run.sh` | A job in an `alpine:3.25` container (the root's own busybox) that runs both suites | open |
| P23 | low | **Only the player is supervised.** `link-net watch` (cable switching, lease renewal, the network watchdog, log trimming), `link-alive` (the only thing that sees a hung player), dropbear and syslogd are started once by `link-boot`. One that dies is gone until the next reboot, silently. *Verified.* | `linux/overlay/etc/inittab`; `link-boot:33-35`, `:48` | `::respawn:` lines for the watcher, `link-alive` and dropbear (`-F`) | open |
| P24 | low | **The player forks every 5 s on Wi-Fi from a process with locked memory and real-time threads.** `link-net status` is run through `fork()` (not `posix_spawn` or `vfork`), so each call copies the page tables and write-protects every private page; the audio thread then takes a fault per page it next writes. Each call also starts about ten processes. Small against a 40 ms buffer. ***Impact unverified***: compare underruns and padded periods (P20) on Wi-Fi against Ethernet in the soak. | `src/util/proc.cpp:93`, `:111`; `src/net_control.cpp:251-270`; `src/app.cpp:114` | `posix_spawn` (musl's uses `CLONE_VM`); ask for the signal every 30 s | open |
| P25 | low | **Both slots share one configuration and nothing versions it.** After a rollback the older player logs newer keys as unknown and drops them at its next save, so going back and then forward again loses settings; a choice value the older version does not know falls to its default. The same holds, unseen, for sendspin-cpp's identity blobs and the Bluetooth key file. *Verified for `settings.conf`.* | `src/settings.cpp:158-166`, `:176-178`, `:258-266` | A `version=` line; unknown keys kept and written back as they were; a note in the changelog whenever a file's format changes | open |
| P26 | low | **The initramfs's packages are not locked.** `packages.lock` and `LOCK=strict` cover the root only; `fetch.sh` takes whatever busybox-static and e2fsprogs are current. The e2fsck that runs `-y` on userdata can change between a release candidate and the release. *Verified.* | `kernel/fetch.sh:63-74`; `kernel/mkfull.sh:44` | A second lock, compared in `mkfull.sh` | open |
| P27 | low | **The release job builds everything with the write token in reach.** `contents: write` for the whole job, the checkout keeps its credentials, and the same job then runs the kernel build and `sudo build-rootfs.sh`. `pip install aioesphomeapi` and `zeroconf` are unpinned in jobs that gate every release. The signature step limits the damage (a changed draft is not signed unless it passes the maintainer's test). *Verified.* | `.github/workflows/release.yml:23-24`, `:36-37`; `ci.yml:54`, `:74`, `:94` | Build under `contents: read` with `persist-credentials: false`; a small job that only publishes the artifacts; pin the pip versions | open |
| P28 | low | **Nobody can confirm that a release was built from its tag.** No fixed build timestamp, user or host for the kernel, and the root's tar carries build-time dates; `releasing.md` says as much. *Verified.* | `kernel/build.sh:39`; `linux/build-rootfs.sh:93`; `docs/releasing.md:18-20` | `SOURCE_DATE_EPOCH`, `KBUILD_BUILD_*`, `tar --sort=name --mtime`; or a build attestation that `sign-release.sh` checks | open |
| P29 | low | **GPL sources are given by reference only.** The kernel tarball and the GPL packages (busybox, e2fsprogs, alsa-utils, dnsmasq) are pointed to at kernel.org and Alpine's aports and mirror, with no archive and no written offer. The owner chose this (d9f0eaf), and the links are by commit; what stays outside the project's hands is Alpine's mirror keeping the upstream archives. `system.yml` already gathers the tarball and the initramfs packages as an artifact. *Verified; legal weight is the owner's call.* | `THIRD-PARTY.md:31-40`; `tools/release-assets.sh` | Either attach one `sendspin-link-sources.tar` per release, or add a written offer to THIRD-PARTY.md | open |
| P30 | low | **Nothing tracks upstream fixes.** The kernel version is fixed at 6.18.67; the weekly job rebuilds the same version and shows only Alpine's drift; nothing watches the pinned actions or sendspin-cpp (22 commits past its last release). *Verified.* | `kernel/build.sh:7`; `.github/workflows/system.yml` | A weekly step that compares with kernel.org's latest 6.18.y and says so in the summary; Dependabot for the actions | open |
| P31 | low | **No compiler warnings beyond the default, and no coverage figure.** Only `-fstack-protector-strong` is added; clang-tidy is strict, but `-Wall -Wextra` would be free. Without coverage, "test coverage against risk" is judged by reading, as P4 was. *Verified.* | `CMakeLists.txt:36-40` | Warnings on the project's own targets; one `llvm-cov` report from the existing clang job | open |
| P32 | low | **Doc drift where features landed last** (the table below). The one that misleads: someone without Home Assistant is sent to SSH, an API token and `tools/ma-pair.py`, though pairing by code on the page has worked since 2026-12-14. *Verified for D1 to D5.* | [Docs against the code](#docs-against-the-code) | As listed | open |
| P33 | low | **The roadmap's own status was wrong in four places.** G14 says KASLR fixed: void since reboots stopped going through kexec (the kernel has no seed; `kernel.md` says so). "A numbered release: open" and "check at the first tag": v0.1.0 is out. P1's row says the A/B root and kernel are open; N2 says done. N10 is partly done (the reset can remove the SSH keys since fa491bb; the logs, `netloss-*.txt` and the update folder stay). *Verified.* | `docs/roadmap.md:23`, `:25`, `:150`, G14, N10 | Correct them | fixed 2026-12-19 (with this section) |
| P34 | nit | **Player and Home Assistant side.** `client_` is declared before its listeners and `persist_`, so they are destroyed first, against sendspin-cpp's rule (safe only because `stop()` runs first). Every Home Assistant command rewrites and fsyncs `settings.conf`. The pairing token is rewritten at each start, not atomically, and an existing file's mode is not tightened. The copied persistence provider replaces the whole identity file with one key after one unreadable read. The crossover's delay line is never cleared across owners or rates. `LinkControls::run` spins on `POLLERR` without `POLLIN`. The local monitor's backlog has no upper bound short of 500 ms (*unverified on hardware*). | `src/app.h:258-276`; `src/app_ha.cpp:135`; `src/app.cpp:211-217`; `src/third_party/file_persistence_provider.cpp:172-186`; `src/crossover.h:264`; `src/link_controls.cpp:69` | As named | open |
| P35 | nit | **Bluetooth.** `~BtAudio` leaves hooks that capture `this` in `BtRadio`, destroyed two statements later (*unverified* whether an event can arrive in between). The result of Load Link Keys is ignored. `BtRadio::reconfigure()` is unused. A new key for a listed address outside the window is stored without a log line. | `src/app.cpp:926-928`; `src/bt_radio.cpp:331`; `src/bt_audio.cpp:119-146` | As named | open |
| P36 | nit | **Scripts.** `link-update confirm`, `failed` and `boot` change the boot block without the lock that `rollback` and `stage` take: a *Go back* in the same instant as the trial's confirm can be lost while the page says it worked. The lock's take-over of a dead holder is not atomic. `link-alive` reads `pidof`'s answer as one pid, so a `sendspin-link -V` running at that moment (an install's check) costs it a round. `write_atomic` does not sync the folder. An install does not look at the free space first. | `link-update:247-255`, `:331-341`; `link-slot:70-75`; `link-alive:12-20`; `src/util/fs.cpp:77-86` | `flock` in `link-slot` around load and save; `pidof -s`; as named | open |
| P37 | nit | **Build and image.** dropbear listens on every interface, the open setup network included (keys only, but pre-auth SSH in radio range). CI never asserts that a `DEBUG=0` image has no `/etc/sl-debug`. `.gitignore` has no rule for secret-key files. The DTS's `volumectrl@0` has a unit address without `reg`. Comments in `link.config` still say "everything built in but the Wi-Fi driver" and Bluetooth "low energy only". | `link-boot:48`; `.gitignore`; `kernel/dts/mt8167-echo-link.dts`; `kernel/config/link.config:2`, `:180-181` | As named | open |

#### Test coverage against risk

| Module or script | Tests and fuzzers | Gap |
|---|---|---|
| `link-update`, `link-slot` | `tests/link-update/run.sh` (122 checks), `stage-bundle.sh` on the real bundle | good; not under busybox in CI (P22) |
| `link-net` | `tests/link-net/run.sh` (63 checks, stubs) | the Wi-Fi driver's paths by hand; P22 |
| initramfs `init` | shellcheck only | P8 |
| `sendspin-link-run`, `link-alive`, `link-bt`, `link-boot`, `link-down` | none | the factory reset's `rm -rf` loop is untested (only the route's press gate is) |
| `web_ui`, `app_web` | `fuzz_http`, `web_api_test.py`, the player under TSan | update, upload and reset are stand-ins on the PC |
| the page's script | `settings_page_test` (fields against the schema) | no browser test in CI |
| `esphome_api` | `fuzz_esphome`, `esphome_api_test.py` (no key, key, wrong key) | good |
| `ha_bridge`, `app_ha` | the host snapshot | P10 |
| `mdns_responder` | unit, zeroconf interop, fuzzer | no hostile responses (P17) |
| `settings`, `backup`, `wpa_psk`, `clock_sync`, `ssh_keys`, `util` | unit tests; fuzzers for settings and backup | no `ssh_keys` fuzzer |
| `updater.cpp` | only `compare()` | check, install and the trial's confirm |
| `alsa_output`, `alsa_capture`, `pcm_kernel` | `alsa_io_test` (fake PCM) | no rate change, no lasting error (P6, P19) |
| `player_glue.h`, output ownership in `app.cpp` | indirectly, through the TSan run | P1, P4 |
| `avdtp`, `avrcp`, `bt_sdp`, `sbc_decoder`, `improv`, `gatt_server` | unit tests, `fuzz_bt`, `fuzz_gatt` | good |
| `bt_audio`, `bt_radio`, `ble_peripheral` | none | P4 |
| `link_hw`, `link_leds`, `link_controls`, `alsa_ctl` | the maths only (`dac_volume`, `led_frames`, `crossover`) | hardware by hand |
| sendspin-cpp | upstream's own tests, not run here | the largest network parser in the root daemon, pinned 22 commits past a release |
| `mkboot.py`, `make-bundle`, `release-assets`, `release-sources` | the weekly `system.yml` | no unit tests |
| `sign-release.sh`, `wifi-firmware.py` | none | used for real only |

#### Docs against the code

Checked and right: all 43 settings (names, defaults, ranges, restart flags, the three guarded keys), every
command-line option, the lights and button table, the update, rollback and signature rules, the factory reset and
SSH keys, every internal link and anchor.

| # | Sev | Doc | Code | What is wrong | Status |
|---|---|---|---|---|---|
| D1 | low | `install.md:98-99`, `daemon.md:176-191`, `README.md:253-254` | `src/app.cpp:239-241`, `:528-535`; `src/web_page.h:334-337` | Without Home Assistant, pairing is described only as SSH, an API token and `tools/ma-pair.py`. Pairing by code is only in `settings.md:124-131`. Lead with the code | done 2026-12-21: pairing by code documented first, and hand-tested |
| D2 | low | `settings.md:445`, `README.md:232` | `src/app_setup.cpp:158` | `/api/setup/join` is said to wait for a press on a set-up Link "without a password"; the code asks with or without one (as `setup-from-a-phone.md` says) | done 2026-12-21 |
| D3 | low | `home-assistant.md:83-97` | `src/ha_bridge.cpp:69`; snapshot key 49 | The **Bluetooth** text sensor is missing from the status table (49 entities, 48 listed) | done 2026-12-21 |
| D4 | low | `README.md:194-195`, `settings.md:16`, `home-assistant.md:99-105` | `src/settings_schema.cpp` (no `.ha`) | "The same settings are entities" overstates it: also page-only are `name`, `startup_volume`, `hires`, `line_in_bits`, `syslog`, `time_source`, `improv`, `setup_ap`, `update_*` | done 2026-12-21 (README, settings.md) |
| D5 | low | `settings.md:429` | `src/updater.cpp:128` | "A download (up to 3 minutes)": 6 minutes | done 2026-12-21 |
| D6 | low | `daemon.md:357` | `release.yml:1-17` | Says the workflow builds the player for a tag, "the release the update check finds": it builds the whole system into a draft, seen only once signed | done 2026-12-21 |
| D7 | nit | `settings.md:326` | `link-net:73-76` | The example's "default echo-link": the default is `echo-link-<MAC>` | done 2026-12-21 |
| D8 | nit | `settings.md:439-462` | `src/settings.cpp:307`; `src/app_web.cpp:80`, `:350-365`, `:486` | API table: `wifi_country`, `update_skipped`, `caps.kernel`/`factory_reset`/`ssh`, `pairing_token` unlisted; the press paragraph omits the guarded update settings | part 2026-12-21: `wifi_country` listed |
| D9 | nit | `README.md:233`, `:243-244`; `daemon.md:233-234` | `src/led_frames.cpp:90-104` | The ring's priority list omits Bluetooth pairing; the purple row omits the first password, SSH keys and the update source | done 2026-12-21 |
| D10 | nit | `settings.md:398` | `src/web_ui.cpp:215`, `:270-273` | "Anything else gets 421": no `Host` header is accepted, and the setup network answers 302 | open |
| D11 | nit | `daemon.md:19-41`, `:373-389`; `README.md:318-326` | `CMakeLists.txt:46` | `ssh_keys.cpp`, `latency_probe.cpp` and `ssh_keys_test` missing from the layout and test lists | part 2026-12-21: the README layout |
| D12 | nit | `THIRD-PARTY.md:9` | `CMakeLists.txt:14-26` | noise-c is fetched from `esphome-libs/noise-c`, not the linked `rweather/noise-c`, and the pins are in this repository's `CMakeLists.txt` | done 2026-12-21 |
| D13 | nit | `linux.md` (Bluetooth), `kernel.md` (Building) | `kernel/mkfull.sh` | It is `mkfull.sh`, not `build.sh`, that puts the modules in the image; the initramfs also holds the three Bluetooth modules and `link-slot` | done 2026-12-21 |

### Feature completeness

What the Link should be: a solid, light, networked streamer and preamp for Music Assistant, at home in Home
Assistant. Against that:

| | Echo Link (sendspin-link) | WiiM Pro / Ultra | Sonos Port | ESPHome Sendspin players |
|---|---|---|---|---|
| Synced multiroom through Music Assistant | yes, at the stream's own rate | through AirPlay or DLNA, not Sendspin | through Sonos or AirPlay | yes |
| Inputs as a house-wide source | RCA, optical, coax; 24-bit; signal-aware | line and optical in, within WiiM's own groups | line-in with autoplay | none as a rule |
| Sub out with a crossover | yes (LR4, level, polarity, delay, high-pass) | Ultra and Amp only | no | no |
| Tone, balance, mono | yes | 10-band and parametric EQ, room correction | bass, treble, loudness | no |
| Fixed or variable outputs, volume limit | yes, analog and digital separately | yes | yes | varies |
| Hi-res | 96 kHz | 192 kHz | 48 kHz | 48 kHz as a rule |
| Bluetooth in | SBC sink (off by default) | yes, with AAC and LDAC, and out | no | no |
| Sources without a server (AirPlay, Cast, Spotify) | no, by choice | all of them | AirPlay 2 | no |
| Amplifier trigger | no jack; nothing in Home Assistant either (E2) | 12 V on the Ultra | 12 V | no |
| TV use (low latency, lip sync) | a 60 ms monitor; no control (N5) | HDMI ARC on the Ultra, sync setting | audio delay setting | no |
| Updates | signed, two slots, trial and way back, by hand from the page | automatic | automatic | OTA with an update entity in Home Assistant |
| Home Assistant | 49 entities, pairing handed over, clock from it | an integration, cloud-free | an integration | native |
| Local control with the server away | knob, button, page; no Home Assistant volume (E3) | app | app | Home Assistant media player |
| Setup without Ethernet | Improv over BLE, setup network with a captive portal | app | app | Improv |

As a Music Assistant endpoint it is ahead of an ESPHome player in everything but update handling, and ahead of both
commercial units in what it gives Music Assistant (a synced player at the native rate, three inputs as sources, a
real sub out). Against a WiiM it lacks what an appliance does by itself: it never looks for an update, it cannot
tell an amplifier to switch on, and with Music Assistant down Home Assistant cannot set its volume.

Items already open in the roadmap (N3 to N15, S1, S2) are not repeated. Two of them move: **N5** (sync and lip-sync
controls, a lower-latency monitor) goes up, since optical in plus a sub out makes the TV the Link's most likely
second use; **N4** (parametric EQ) goes down, since Music Assistant's own per-player DSP covers it for everything
that comes through Music Assistant.

| # | Feature | Value | Effort | Notes | Status |
|---|---|---|---|---|---|
| E1 | An update entity in Home Assistant and a background check | high | small-medium | Today a release is found only when someone opens the page and presses *Check*. A daily check (when the clock is set), "an update is waiting" on the Home tab, and ESPHome's update entity so Home Assistant shows it with the release notes and an Install button. The install stays `link-update`'s signed path. Optional later: install by itself at night while idle. Every ESPHome player has this; it is also what gets fixes onto units once people other than the owner run them | open |
| E2 | An "amplifier wanted" sensor | high | small | A binary sensor that is on while anything plays on the Link's outputs (Music Assistant, Bluetooth, the monitor, the tone) and for N minutes after, with N a setting. It is the Port's and the Ultra's 12 V trigger through a smart plug or relay. Music Assistant's media player state does not cover Bluetooth or the monitor, and has no hold time | open |
| E3 | Volume and mute entities in Home Assistant | med | small | With Music Assistant down or away (the preamp case the monitor and Bluetooth serve), Home Assistant cannot set the Link's volume; `ha_keys.h` has none. A number and a switch through the paths the page's Control section already uses | open |
| E4 | The output idle after N minutes of silence | med | small | After a stream the output stays open playing silence, so the S/PDIF carrier never drops and a receiver with auto-sense or auto-standby never sleeps; the output thread also runs for ever. Close it after a settable time. Sharpens N14 | open |
| E5 | Health in Home Assistant | med | small | An "audio output problem" sensor (P6), padded periods (P20), write errors, and the format, playing and clock-synced states that only the page has. Counters that survive a restart. Extends N8, and makes the soak a measurement | open |
| E6 | Button presses as Home Assistant events | med | small | An ESPHome event entity (one, two, three presses, a hold) so a press can start a favourite or a scene; today the button is play/pause, mute or nothing. Gives the Link the presets a WiiM has, through Home Assistant | open |
| E7 | Bluetooth: pairing from the Link itself, and reconnecting | med | small; medium | A button gesture that opens the pairing window (today only the page or Home Assistant can, and P15 argues for the press anyway). Reconnect to the last phone after a reboot (the Link never initiates). Later: the phone's track title for the page; a cap on the volume a phone may set when it connects | open |
| E8 | A pre-release channel | med | small | A setting that lets *Check* offer release candidates. It is how P3's soak gets more than two units, and costs one more `case` in `cmd_check` | open |
| E9 | What a first release owes its readers | med | small each | `SECURITY.md` (a private contact, supported versions; the daemon is root behind plain HTTP). A troubleshooting page by symptom (the pieces are scattered over five docs). `CHANGELOG.md` with upgrade notes (root level bumps, changed settings; v0.1.0's release notes are 86 characters). Issue templates that ask for the diagnostics download. A supported-hardware statement (Echo Link only, two units, which preloaders the unlock covers). `CONTRIBUTING.md` (the MIT and GPL-2.0 split, how to add a setting). And one plain line that nobody else can install it until the unlock thread is public | open |
| E10 | An install script | med | small-medium | `install.md` step 4 is a dozen `adb shell` lines to run one at a time. `tools/install.sh` doing fastboot's and TWRP's steps with the sums checked and a stop at the first failure would remove the likeliest way to strand a first install. Also a return-to-stock walkthrough (the stock file's address and md5 are already in `install.md`) | open |
| E11 | Safe mode | low-med | small | A player that crashes at start on a good slot (a settings file it cannot survive) loops for ever, and the 10 s hold that would help runs inside it. After N quick crashes `sendspin-link-run` starts it with the settings set aside. Pairs with P8's slot fallback | open |
| E12 | The clock kept across reboots | low | small | No RTC: every boot starts at lk's time until NTP or Home Assistant answers, so the first log lines are misdated and an update check right after a power cut fails. Save the time to userdata hourly and at shutdown, restore it in `link-boot` | open |
| E13 | Settings versioned across the slots | low | small | P25's fix, as a feature: a rollback that loses nothing | open |
| E14 | Smaller Home Assistant and network items | low | small each | The ESPHome log subscription, so Home Assistant's device log view works (ignored at `esphome_api.cpp:711`); `_http._tcp` announced for the page; release notes on the Updates card | open |
| E15 | Level trims and a measured volume taper | low | small | A trim per output, and the taper `dac_volume.h:15-16` itself says to refine with a measurement; loudness compensation if wanted | open |
| E16 | The Echo Link Amp | ? | unknown | The docs never mention it. If it shares the board, it is a much larger audience (it replaces an amplifier, not only a streamer); it needs a unit, the amplifier's control and thermal limits, and its own unlock. At least say in E9's hardware statement that it is not supported | open; 2026-12-21: the docs say unsupported and untested, likely very similar, and that the maintainer would work on support given a unit |

Complete enough for now: first-run setup, network recovery, the inputs and their selection, the sub and tone, the
update path and its way back, backup and restore, the settings page.

### Reviewer's order

1. **v0.1.1, soon and small, as the release that proves the updater** (P3). In it: P1 and P2 (the two behaviour
   bugs), P6 (an output that recovers or says so), `PANIC_ON_OOPS` from P7, P5 (the licence texts), P12 (one
   line), D1. Before publishing it, run *Check* and *Install* once from a scratch repository with a test key; after
   it, on both units from GitHub. If the path has a fault, it is far better found with two units in the field than
   with twenty.
2. **Tests where the bugs were** (P4, P10, P22, P8's harness): the glue test, the Bluetooth harness on socket
   pairs, the Link's entity snapshot in CI, an Alpine container job, an initramfs stub harness. These are what
   keep P1 and P2 fixed, and what the next feature in those files will lean on.
3. **A soak that yields numbers**: E5 and N8 first (padded periods, write errors, restarts by reason), then a week
   on both units, Wi-Fi and Ethernet, with the open hand tests done in it (an Android phone, the button's keys, the
   S/PDIF fallback with a real source, a pairing by code (done 2026-12-21)). P24 is answered by the same numbers. A release-candidate
   rule from here on, with E8 so others can join.
4. **A Link that cannot look alive while broken**: P8 (a good slot's way out; decide S2 with it), P23 (supervised
   helpers), the rest of P7, N7 with S1 (a panic and a crash that leave a reason), E11.
5. **The appliance layer**: E1 (updates found and shown in Home Assistant), E2 (the amplifier signal), E3, E4; then
   N5 for the TV. These four small items move the Link further toward "set it up and forget it" than any audio
   feature left on the list.
6. **The project around the code**: E9, the upstream reports filed (the roadmap's F20 of 2026-12-13; still drafts), the unlock linked when it
   is public (done 2026-12-19), P27 to P30.

Batch with any of these: P9, P11, P13 to P21, P25, P26, P31 to P37, the docs table.

### Earlier items to close, cut or re-rank

| Item | Suggestion | Status |
|---|---|---|
| G14 (KASLR) | Reword: built in, without effect since real reboots; the rest of the hardening is P7 | done 2026-12-19 (the rows above corrected) |
| "A numbered release", "The release workflow's bundle" | Close: v0.1.0 | done 2026-12-19 (the rows above corrected) |
| M1 of 2026-12-13 (update path) | Close: N2 says done | done 2026-12-19 (the rows above corrected) |
| N10 (a reset for passing the unit on) | Partly done (SSH keys); what stays is the logs, `netloss-*.txt` and the update folder | done 2026-12-19 (the rows above corrected) |
| N5 (sync and lip-sync, a faster monitor) | Re-rank up: the TV case | open |
| N4 (parametric EQ) | Re-rank down: Music Assistant's DSP covers streams; only the monitor and Bluetooth would gain | open |
| N7, S1 (crash evidence, panic log) | Keep, with P7's `PANIC_ON_OOPS` first: without it an oops leaves nothing to log and no reboot | open |
| N8 (soak telemetry) | Re-rank up, with E5: needed before the soak, not after | open |
| S2 (read-only root per slot) | P8 gives it a reason: the root is written at every boot and shares userdata's fate | open |
| F10 of 2026-12-13 (everything as root), the suggested cuts | Leave as decided | open |
| F20 of 2026-12-13 (upstream reports) | Still drafts; with a public release, others will meet the same Music Assistant redial problem | open |
