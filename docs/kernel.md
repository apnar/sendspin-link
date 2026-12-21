# The kernel

The Link runs mainline Linux **6.18 (LTS)**, built from kernel.org's source with the patches in
[`kernel/patches/`](../kernel/patches), the Link's device tree [`kernel/dts/mt8167-echo-link.dts`](../kernel/dts) and
the configuration fragment [`kernel/config/link.config`](../kernel/config). The boot image it goes into, and how lk
starts it, is in [boot-chain.md](boot-chain.md).

## What works

| Area | State |
|---|---|
| Boot (an unlocked lk → 6.18 from `boot_a`/`boot_b`, initramfs built in), eMMC, Ethernet, USB gadget console, watchdog, 4 CPUs, 32-bit Alpine root | works |
| Analog out: RCA (CS42526 AOUT1), headphones (AOUT2), SUB OUT (AOUT3's left channel) | works, 44.1, 48, 88.2 and 96 kHz (2002), 16/24 bit; 96 kHz heard clean on the headphones |
| Analog line in (CS42526 ADC → CS8422 SDIN → sample rate converter → I2S input) | works, 24-bit at 48 kHz (also while the output runs at 96 kHz), noise floor about −93 dBFS |
| S/PDIF out (CS8406: optical and coax) | works, up to 96 kHz (through a coax loopback at 96 kHz: the receiver locks, a test tone comes back at its level) |
| S/PDIF in (CS8422 RX0 optical, RX1 coax) | works: a tone comes back at the level sent, THD+N −117 dB after the SRC |
| Plug switches: optical and coax inputs, headphone jack | work (gpio-keys switches) |
| LEDs (AW9120), knob (rotary encoder), action button | work |
| CPU supply (RT5738), frequency scaling 598 MHz–1.3 GHz, thermal sensors and throttling | work |
| Wi-Fi (MT7668 on SDIO): scan 2.4 + 5 GHz, WPA2-PSK, WPA3-Personal (SAE with PMF); an access point on `ap0` beside `wlan0` (the setup network) | works |
| Bluetooth (MT7668 SDIO function 2, `btmtksdio`) | LE works: advertising and one connection (the setup from a phone). Classic (BR/EDR) is on as configured (connectable, Secure Simple Pairing, discoverable in a pairing window) for Bluetooth audio: an iPhone's stream played (2026-12-16) |
| Reboot (a hardware reset through the bootloader) | works, about 15 s to the network |
| userdata checked with e2fsck at every boot | works |

## The patches

| Patch | What |
|---|---|
| 0001 | `mtk_star_emac`: the Link's RMII TX timing |
| 0002 | `clk-mt8167`: keep the PLLs lk left running |
| 0003 | `u_serial`: a larger console buffer for the USB gadget console |
| 1001, 1002 | from [pinna](https://github.com/elsbrock/pinna): every MT8516 clock reachable, the AFE node and infracfg resets in the dtsi |
| 2001 | the codecs: CS42526 (DACs, ADC), CS8422 (S/PDIF receiver and sample rate converter), CS8406 (S/PDIF transmitter), from Amazon's GPL source for the Link |
| 2002 | 88.2 and 96 kHz playback: the CS42526 in double-speed mode (FUNC_MODE CODEC_FMX) with its master clock range (CLK_CTL OMCK FREQX) set from the rate, the CS8406's rates widened |
| 2003 | the Echo Sub: the MT8167's internal codec, its line out (the woofer's amplifier input) |
| 3001 | the MT8516 audio front end (lidar-mainline via pinna) with the Link's TDM output on the HDMI memory interface, and the Link's sound card |
| 3002, 3003 | the Echo Sub: its machine driver, and the internal DAC back end of the audio front end |
| 4001 | the AW9120 LED driver, with the sysfs interface of Amazon's (`echoux`, `brightness`) and the bootloader's colour calibration |
| 4002 | the Echo Sub: the AW9110 LED driver, its one RGB LED |
| 5001, 5002 | MediaTek's gen4 MT7668 Wi-Fi driver as [lidar-mainline](https://github.com/LeagueRaINi/lidar-mainline) ported it, built here (from pinna) |
| 5003 | `clk-mt8167`: the infracfg reset controller (the SDIO host's probe waited for it forever) |
| 5004 | the Wi-Fi driver's WPA3 (SAE) path, switched on and ported to 6.18 |
| 5005 | the Wi-Fi driver: no warning for each action frame a neighbour sends while in AP mode (about 15 a second; the setup access point) |
| 6001 | the RT5738 CPU regulator as an RT5739 (from pinna) |
| 6002 | thermal: MT8516/MT8167 data for `auxadc_thermal` |
| 7001 | Bluetooth core: a quirk, `HCI_QUIRK_BROKEN_LOCAL_LE_COMMANDS`, for an LE controller that lists none of its LE commands (taken to have the LE 4.0 set, so the LE events are enabled) |
| 7002 | Bluetooth (`btmtksdio`) on the MT7668 with Fire OS's chip patch: its Bluetooth-only second part (sysram3) loaded as MediaTek's driver does, and the 7001 quirk set for the MT7668 alone |
| 7003 | Bluetooth core: a public address set through the management interface is programmed again after every power-up of a controller whose setup runs each time (`HCI_QUIRK_NON_PERSISTENT_SETUP`: `btmtksdio`), once the init sequence is done ("public address set again") |

## Building

```sh
kernel/fetch.sh     # kernel source, Alpine's aarch64 busybox and e2fsck, kexec-tools: downloaded and checked
kernel/build.sh     # Image.gz, the DTB, the Wi-Fi and Bluetooth modules (needs aarch64-linux-gnu-gcc)
kernel/mkfull.sh    # the boot image: out/boot-mainline-full.img (the initramfs built in; lk's 28 MiB checked)
```

The image's header is `mkboot.py`'s own: every Link's stock boot image has the same fields. `STOCK_BOOT=<a dump of
boot_a or boot_b>` takes them from your own instead; nothing of its kernel or ramdisk goes into the new image.
`JOBS=` sets `build.sh`'s and `mkfull.sh`'s parallel jobs.

`DEBUG=0` makes an image without the bring-up aid: no root shell on the USB serial port (`ttyGS0`, the internal
micro-USB). The default (`DEBUG=1`) keeps it: the way in when the network is not (the root is installed from TWRP either way). A
`DEBUG=0` unit whose userdata does not mount, or that stays in the initramfs (`link.stay`, no Alpine root), has no
shell and no SSH (dropbear comes with the root): fastboot and TWRP bring it back ([boot-chain.md](boot-chain.md#recovery)).

The kernel carries an initramfs of its own ([`kernel/initramfs/init`](../kernel/initramfs/init), built in with
`CONFIG_INITRAMFS_SOURCE`: lk boots `boot_a`/`boot_b` without handing over a ramdisk; [boot-chain.md](boot-chain.md))
with busybox, e2fsck, the Wi-Fi module, the three Bluetooth modules and `link-slot` (`kernel/mkfull.sh` puts them
in). The init checks userdata with e2fsck, mounts it, copies the module to
`/data/sendspin-link/system/modules/` when it differs (so it always matches the kernel that booted), and
switches to the running slot's Alpine root, `/data/sendspin-link/system/root-a` or `root-b` ([linux.md](linux.md)).

Development: [`kernel/dev/`](../kernel/dev/README.md) has the tools used while porting: `kexec-into.sh` starts a
freshly built kernel on a running Link through kexec, `watch-mainline.sh` captures the USB gadget's console on the
computer at the USB port, and register and I2C tools (which need `/dev/mem`, left out of the release config).
`kernel/mkpatch.sh` regenerates a patch from the tree (`BASE=` for files an earlier patch creates).

## Hardware notes

### Audio

The AFE's HDMI memory interface feeds a TDM output in I2S mode, two channels on each of three data lines:

| Line | TDM channels | Feeds |
|---|---|---|
| DO1 | 1–2 | CS42526 AOUT1: the RCA outputs |
| DO2 | 3–4 | CS42526 AOUT2 (headphones) and the CS8406 (optical and coax outputs) |
| DO3 | 5–6 | CS42526 AOUT3: its left channel is the SUB OUT jack, the right unused |

A stereo stream therefore goes out as six channels: the pair on DO1 and DO2, and on DO3 the sub out's signal from
sendspin-link's crossover.

- The TDM clocks run all the time (`mediatek,tdm-out-clk-always-on`): the CS42526's converters, and with them the
  line-in, need MCLK, bit and frame clock whether anything plays or not, as on Fire OS. They change only when a
  stream comes at another rate or slot width; the card mutes the CS42526 around that change. The line-in's sample
  rate converter re-locks then: a rate-family change costs the line-in about 60 ms (to 44.1 kHz) or 0.4 s (to
  48 kHz).
- Rates: 32–48 kHz with the CS42526 in single-speed mode, 88.2/96 kHz in double-speed mode (2002); the master
  clock is 256 fs throughout (24.576 MHz at 96 kHz). The ADC is clocked from the same codec port (FUNC_MODE
  ADC_SP_SELX 00 on this board), so it follows: in double speed at 96 kHz, and the CS8422's rate converter still
  gives the line-in capture its 48 kHz (checked: the radio on the RCA input unchanged during 96 kHz playback). The
  mode stays with the clocks, which keep the last stream's rate until the next one.
- The CS42526's serial audio interface must stay clock master for the ADC data to come out.
- The AFE stops all its DMA at probe and at shutdown: kexec does not, and a capture running into the jump writes
  into the new kernel's memory.

### Power

- The Link has no MediaTek PMIC: its device tree leaves the PMIC wrapper disabled. The CPU supply is a Richtek
  RT5738 on I2C1 (0x57), the rest fixed rails. Its VSEL pin (GPIO3) is driven low; the driver works on VSEL0.
- Headphone detection is a plain GPIO (14, low when plugged), not the PMIC's ACCDET.
- Thermal: three sensors on AUXADC channel 11, calibrated from eFuse 0x180–0x188 with the conversion of Amazon's
  driver. The CPUs slow down from 85 °C; the kernel switches the Link off at 115 °C.
- I2C buses are numbered as the hardware: the CPU supply on i2c-1, the codecs and the LED driver on i2c-2.

### Wi-Fi

- The MT7668 sits on MSDC2, powered by GPIO35 (a fixed regulator, 500 ms start-up). Fire OS's device tree also
  names GPIO24 as its power pin, but GPIO24 is the CS8406's reset.
- The driver is a module (`wlan_mt76x8_sdio.ko`), loaded by link-net when Wi-Fi is wanted, never unloaded.
- Its firmware is Amazon's (copied once from Fire OS's system partition, [linux.md](linux.md)).
- The firmware scans no channel until the driver hears a regulatory change after it is ready (its notifier fires
  once at load and is dropped then): link-net reloads `regulatory.db` and sets the configured country after loading.
- The driver cannot change its MAC once up and otherwise uses a placeholder every unit shares: link-net hands it
  the unit's own address (IDME `mac_addr`) through `wifi.cfg`.
- WPA3: MediaTek's SAE path (cfg80211 auth/assoc with wpa_supplicant's SME) was in the driver but never enabled by
  Amazon. Two vendor bugs were fixed on the way: `NL80211_WPA_VERSION_3` was unknown (an association request
  without an AKM), and the station rebuilt the RSN element differently from wpa_supplicant's, which hostapd-based
  access points reject after EAPOL-Key 2/4. The station now sends wpa_supplicant's element as it is.

### Bluetooth

- SDIO function 2 of the MT7668 (`037a:7668`), mainline's `btmtksdio`, as modules loaded by `link-bt` the first
  time the radio is wanted (the setup from a phone, or Bluetooth audio). The controller is dual mode (BR/EDR, SSP,
  Secure Connections, LE: HCI 4.2). `CONFIG_BT_BREDR` is off and classic Bluetooth works anyway: in 6.18 that
  option only adds SCO (voice links), and A2DP and AVRCP run on L2CAP, which is always there.
- The chip's own Bluetooth address looks like a placeholder, likely every unit's. Each unit's real one is in
  Amazon's factory data (IDME `bt_mac_addr`, in the device tree lk passes: `/proc/device-tree/idme/bt_mac_addr`,
  an Amazon prefix), and sendspin-link sets it (Set Public Address) before the radio's first power-up. MediaTek's
  `0xfc1a` command (`btmtk_set_bdaddr`) takes effect at once and survives HCI Reset, but `btmtksdio` reloads the chip
  at every power-up and the kernel programmed a set address only once: patch 7003 programs it again after each
  power-up. Without 7003 the address holds only until the radio's first power-down.
- The chip patch is shared with Wi-Fi: whichever driver comes first loads it. Fire OS's (`mt7668_patch_e2_hdr.bin`,
  2023) has a second part only Bluetooth loads (sysram3, 8 KB); without it the firmware sends nothing but core
  dumps (packet type 0x80). linux-firmware's `mt7668pr2h.bin` (2018) has no such part but leaves LE deaf, so
  `link-bt` links Fire OS's file under that name. A file counts as two-part only when its second header starts
  with the first one's build time; anything else takes mainline's one-part path.
- sysram3 is loaded once per power-up of the chip: setup runs at every power-on of the controller, and sending it
  again then times out. A reset of the chip by the Wi-Fi driver (which reloads only the first part) would leave it
  out until the next power-up; the Link has not been seen to do that.
- The firmware's supported-commands table lists no LE command at all, so the kernel never enabled the LE
  advertising report and connection events: scans found nothing. Patch 7001 adds a quirk,
  `HCI_QUIRK_BROKEN_LOCAL_LE_COMMANDS`, which `btmtksdio` sets for the MT7668 (7002): with it, an LE controller that lists
  no LE command is taken to have the LE 4.0 set (`hci_event.c`). Other controllers are unchanged (some fake-LE
  dongles list none and refuse those commands). Patch 7002 is the driver's part: the firmware loading and the quirk set.
  Neither is in kernel style for submission yet (comments, a sign-off, a cover letter).
- The controller's public address comes from the EEPROM file, which may be the same on every unit: the daemon uses
  a static random address made from the Ethernet MAC instead.

## Hardening

- KASLR (`CONFIG_RANDOMIZE_BASE`) is built in, but lk gives the kernel no seed and the Cortex-A35 has no hardware
  random number instruction, so the kernel runs at its fixed address. (While reboots went through kexec,
  kexec_file_load gave each next kernel a seed; a real reboot has none.)
- The player (the one process that parses network input, as root) is built with stack canaries
  (`-fstack-protector-strong`, for its libraries too); it is a static binary, not PIE (zig 0.13 makes no static PIE
  for this target). The settings page sends a Content-Security-Policy (nothing loaded from elsewhere, no framing).

## Known limitations

- No suspend support worth the name (the codecs lose their state); nothing on the Link suspends. `CONFIG_SUSPEND`
  stays on because arm64 kexec needs CPU hotplug.
- No real-time clock: the time comes from Home Assistant or NTP after boot.
