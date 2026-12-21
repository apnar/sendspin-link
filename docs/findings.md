# Findings and dead ends

A log of what was learned bringing the Echo Link up, including what did not work, for anyone continuing.

## Unlocking

- **The Echo Input's unlock does not port as it is.** It flashes an old Amazon-signed preloader (2019) that loads a
  modified TEE. The Link's current preloader (2023-11-03) carries a different `BL_SEC_KEY` in its GFH, so the
  Input's preloader cannot boot on a Link. No old Link preloader was in public firmware archives.
- **A factory-fresh Link had one.** A second, never-updated unit still carried a 2018 preloader (built 2018-10-19)
  signed with the Link's key. From it R0rt1z2 built kamakiri for the Echo Link ([his XDA thread](https://xdaforums.com/t/unlock-root-twrp-unbrick-amazon-echo-link-2018-sapphire.4813682/)). A stock Fire OS
  install through TWRP keeps the unlock (unlike firebreak's `stock`, which locks the Link again).
- **The preloader's fastboot shortcut** (its AT-command handler recognises `FASTBOOT`, `METAMETA`, `FACTFACT`, …
  in the brief USB window after power-up): sending `FASTBOOT` did not take on a stock Link; it booted normally.
- **The preloader's own USB download** (`usbdl`) verifies the DA (SBC on), so it is no way in by itself.

## Booting from `boot_a`

- **lk's normal boot hands the kernel no ramdisk** (no `linux,initrd-*` in `/chosen`) and adds `skip_initramfs`,
  `root=/dev/dm-0` and `init=/init`: the first image written to `boot_a` brought up the USB gadget (the kernel's own)
  and nothing else. The initramfs is now built into the kernel ([boot-chain.md](boot-chain.md)).
- **No `fastboot boot`**, in Amazon's lk or in the unlock's fastboot: a kernel is tried by flashing it to the boot
  partition (the bootloader comes before it, so a bad one is always replaceable), or with kexec from a running Link.
- **Both Links seen have the same factory Ethernet MAC** (IDME `eth_mac_addr`): a second Link on the network took the
  first one's DHCP reservation, host name, ESPHome node and Home Assistant identity, and Home Assistant offered to
  re-authenticate the first one's entry without encryption (not to be confirmed). The initramfs makes each unit's
  own from its Wi-Fi MAC ([boot-chain.md](boot-chain.md#the-ethernet-mac)).
- **lk counts a slot's tries after all.** Its code, read on its own, calls the A/B logic with every flag off on the
  normal boot. On an unlocked Link one boot of a slot on trial took one of its tries, before the
  initramfs's own count took another. When a boot's try would leave none, lk boots the other slot instead, and does
  not mark the first: the block still names it first, with no tries (a slot with 3 tries started twice, then the
  other came up). So the initramfs does not count, a trial gets 4 tries for 3 starts, and the initramfs marks a
  slot lk gave up on. A new version that never reaches Linux falls back.
- **lk's idle fastboot timeout** is about 10 minutes.

## The Fire OS days (the first boots)

The first boots ran Amazon's kernel, first with a rooted Fire OS, then with Alpine on it. What still matters:

- **Music Assistant after a network drop**: with no goodbye and no playback, aiosendspin counts a dropped
  connection as a finished session and blocks redialling until the mDNS service is removed and added again, which a
  steady device never does. The daemon withdraws and re-announces its service while disconnected
  (`docs/daemon.md`, *Discovery*). Found by cutting the Link off from Music Assistant for 15 minutes.
- **The hardware's behaviour** (the TDM output's data lines, the input selector, the knob, the LED driver's sysfs)
  was read from Amazon's audio HAL (`audio.primary.mt8167.so`, with Ghidra) and the mixer state it leaves, then
  from Amazon's GPL kernel source, before the mainline drivers were written.
- **Latency**: 1.745 ms round trip beyond the drivers' figures, line out to line in, consistent to a sample.

## The mainline kernel

Details in [kernel.md](kernel.md). What cost time:

- **kexec does not stop DMA.** A line-in capture running into a kexec jump wrote into the new kernel's memory
  (a hang, then the watchdog). The AFE now stops its DMA at probe and at shutdown, and the player is stopped first.
- **The AFE's sine generators survive kexec.** One left on from a test made later loopback tests look clean.
- **Loopback tests need a loop.** Captures that looked "garbled" were a radio on the line input.
- **The S/PDIF transmitter sits on the TDM output's second data line**, not the first: a stereo stream on two
  channels reaches the RCA outputs only.
- **The SDIO host never probed**: `clk-mt8167` registered no reset controller for the reset its node asks for.
- **The Wi-Fi firmware scans no channel** until the driver hears a regulatory change after it is ready.
- **The Wi-Fi driver's MAC** is a placeholder every unit shares unless `wifi.cfg` overrides it.
- **WPA3** needed two vendor-driver fixes: `NL80211_WPA_VERSION_3` unknown, and the association request's RSN
  element rebuilt with different bytes from wpa_supplicant's (hostapd compares them).
- **Fire OS's device tree names GPIO24 as the Wi-Fi chip's power pin**; it is the CS8406's reset. The power pin is
  GPIO35.
- **No MediaTek PMIC** on the Link: headphone detection is a GPIO, the CPU supply an RT5738 on I2C.
- **A test join must not take an address** the Ethernet side holds (a router may reserve one address for both MACs):
  a second `.x` on Wi-Fi and a second default route took the Link off the network once.

## Linux

- The **watchdog** is armed by the bootloader; the kernel feeds it until `/dev/watchdog` is opened
  (for 120 s at most).
- Amazon's kernel had **no SysV IPC** (busybox `syslogd -C` failed): the logs go to a file in `/run`.
- The **LED brightness** (the AW9120's global scaling of the white LEDs) must be set, or the ring stays dark.
- A router may hand the Wi-Fi MAC the same reserved address as the Ethernet MAC: never bring both up with an address.
  The Link uses one interface at a time, and announces a moved static address with a gratuitous ARP.
- A shell lock (`flock` on a descriptor) is held by every daemon started while it is held, unless the descriptor is
  closed for it (`9>&-`): link-net's first version deadlocked on its own ntpd.
- busybox `flock` has no `-w`: `timeout 60 flock 9` bounds the wait (the lock belongs to the descriptor and stays
  after the `flock` process ends).
- userdata had never been checked (Fire OS never had to): the first e2fsck forced a full check after 29 mounts and
  fixed inode-bitmap padding.
- **GNU awk vs busybox awk**: `printf "%c", 195` is the byte 0xC3 in busybox awk, but in GNU awk with a UTF-8
  locale it is the character U+00C3, two bytes. link-net's scan parser runs its awk in the C locale, so a PC (its
  tests) and the Link agree.

## Found in the refactoring (2026-12-13)

- **Home Assistant reconnected every 90 s.** Its ESPHome client sends nothing on a quiet connection and counts on
  the device to ping it (ESPHome devices do); the daemon only waited, and closed a link silent for 90 s. Home
  Assistant dialled again at once, so nothing looked wrong apart from the log: 2900 reconnects. The API now pings
  after 60 s of silence and closes only after 30 s more without a byte.
- **The headphone output unmuted for a moment at every start.** The jack's switch was read before its input device
  was opened, and a missing switch counts as plugged. The plug switches now open with the mixer's routing.
- **Home Assistant's timezone was applied on the API's thread** (`setenv`, which is not thread-safe, while the log
  reads the zone from every thread). It now waits for the main loop, and one lock covers every `localtime_r` of the
  daemon's and the change of `TZ` (musl's `tzset` reads the string `setenv` frees).

## Found on 2026-12-14

- **The Ethernet went silent with its link up**, the daemon running and logging only that Home Assistant and Music
  Assistant were gone, for two hours until a power cycle (which also lost the kernel's log). Not a crash. Hence
  the network watchdog ([linux.md](linux.md#boot-etcinitdlink-boot)), which judges by packets received, not by
  the gateway answering: a router that restarts must not make a healthy Link restart its network.
- **A pulled cable keeps its address**: the kernel leaves it on the interface, so "has an address" said the Link
  was online with the cable out. "Online" is now an address on a link with a carrier.
- **link-net flushed the IPv6 link-local address** with the IPv4 ones when it set an interface up again: on the Link
  `eth0` had its SLAAC addresses but no link-local one. Only IPv4 is flushed now, and a missing link-local address
  is restored.
- **The MT7668 driver answers a scan on its AP interface with "busy", and then for good**: an access point whose
  `wpa_supplicant` waited for a scan never came up. `ap_scan=2` starts it without one. While it runs, the driver
  logged a warning for every action frame a neighbour sent (about 15 a second): kernel patch 5005.
- **88.2/96 kHz**: the CS42526 needs double-speed mode and its master-clock range set from the rate (patch 2002);
  the ADC is clocked from the same port and follows it, but the CS8422's rate converter still hands the capture
  48 kHz, so the line-in is unaffected while the output runs at 96 kHz.
- **The line-in's low byte carries signal**: the capture is a real 24-bit one, not 16 bits padded.
- **Music Assistant has beats only for tracks it has analysed**: on a live input or a radio stream the visualizer's
  beat mode stayed dark. It now pulses on onsets where no beat came for 4 s.
- **Music Assistant cannot pause a live input**, though it says it can: the Link mutes instead when the group still
  plays 1.5 s after a pause ([settings.md](settings.md#the-page)).

## Bluetooth

- Mainline's `btmtksdio` binds the MT7668's function 2 as is, but two things stood between it and a working LE
  radio. Fire OS's chip patch has a second, Bluetooth-only part (sysram3) that MediaTek's driver always loads, also
  after the Wi-Fi driver has loaded the first; mainline sent the file as one, and the firmware answered with core
  dumps (packet type 0x80) only. And the firmware lists no LE command in Read Local Supported Commands, so the
  kernel never enabled the advertising report event: scans ran and found nothing, while classic inquiry, LE
  advertising and every command worked. Both are patches 7001 and 7002.
- linux-firmware's `mt7668pr2h.bin` (2018) loads cleanly but showed the same deafness; the calibration Fire OS's
  driver sends from the EEPROM file (radio power, crystal trim) made no difference.
- The Wi-Fi driver had been running on the placeholder MAC every unit shares: link-net read the unit's own from
  the device tree as a file, but lk puts each IDME field there as a node (`idme/mac_addr/value`). Found while
  testing Bluetooth beside Wi-Fi (the test join got a different address than the one reserved); fixed.
- Bluetooth and Wi-Fi share the MT7668's radio, and Wi-Fi wins: while wpa_supplicant keeps retrying a wrong
  password (SAE attempts, scans), a phone's Bluetooth link times out after a minute or so. A good password switches
  in seconds and the link stays. So a phone's network change on trial stops as soon as wpa_supplicant sets the
  network aside (`TEMP-DISABLED`), which it does after a few failed attempts.
- 2026-12-15, Bluetooth audio: the controller is dual mode (BR/EDR, Secure Simple Pairing, Secure Connections,
  LE; HCI 4.2), and classic Bluetooth works with `CONFIG_BT_BREDR` off: in 6.18 that option only builds SCO (voice
  links); A2DP and AVRCP need nothing but L2CAP. Its Bluetooth address looks like a placeholder; each unit's own
  is in Amazon's factory data (IDME `bt_mac_addr`). MediaTek's `0xfc1a` sets it at once and it survives HCI Reset,
  but `btmtksdio` reloads the chip at every power-up and the kernel programmed a set address only once (patch 7003
  now programs it again after each power-up).
- 2026-12-15, the kernel's "auto off": for 2 s after a controller's setup the kernel keeps it up to switch it off by
  itself, and counts it as off. Set Powered off does nothing in that window, and a Set Public Address sent in it
  takes the controller away for good: the power-up it triggers takes the auto-off shortcut, which never lists the
  controller again (every command answered "invalid index" until a reboot). The player, which loads the driver and
  sets the address at once, hit it at every start. It now waits for the controller to be listed, and switches it
  on and off before setting the address, which ends the window.
- 2026-12-15, SBC: printed tables of the prototype filter lose their signs, and the synthesis window is not just
  the prototype times -M: its sign also changes every 2M coefficients ((-1)^i for the i-th stretch of 2M). With
  that, and `Proto_8_80[13]` negative (the zero crossing is between 12 and 13), our floating-point decoder agrees with
  BlueZ's fixed-point one to 70-78 dB in every mode, and with the original signal exactly as well as BlueZ's.
- A shell loop on the Link takes much longer per pass than its `sleep` suggests (forks of `cat`, `ip`, `wpa_cli`):
  a 60 s wait counted in half-second passes ran for nearly two minutes, past the trial it was meant to fit in.
  Waits in link-net now go by `/proc/uptime`.

## Music Assistant pairing

- **A paired player removed in Music Assistant** loses only Music Assistant's half of the pairing: the Link keeps
  its own, refuses Music Assistant's unpaired connection, and Music Assistant then does not dial it again (it keeps
  the refusal until its Sendspin provider reloads), so Home Assistant's token is never asked for. Found re-adopting
  a Link. Way out: drop the Link's pairing (a factory reset, or the `rec_*` entries of
  `/data/sendspin-link/config/sendspin.state` with the player stopped) and reload Music Assistant's Sendspin
  provider; it then pairs again through Home Assistant. Noted in [upstream.md](upstream.md).

## Tools used

Ghidra 12.2 (headless, with small scripts to decompile the functions that reference given strings or names),
capstone and keystone, zig, an aarch64 GCC, Alpine's static apk, python-zeroconf (to check the mDNS responder),
aioesphomeapi (the ESPHome API test), numpy (loopback analysis).
