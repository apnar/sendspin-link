# Echo Link hardware, as found

Found on a running Echo Link (2018, codename `sapphire`), first under its firmware (Fire OS `NS6564`, Android
7.1.2, August 2024), its audio HAL and Amazon's GPL kernel source, then confirmed under the mainline kernel
([kernel.md](kernel.md)). The interfaces below are the mainline kernel's.

## Which devices

- **Echo Link** (2018, `sapphire`): what this project is for, and the one device it installs on.
- **Echo Link Amp** (`kyanite`): unsupported and untested. It is likely very similar to the Link, with an amplifier
  added, but it has its own bootloader (lk) and TEE, so **the Link's unlock is not for it: do not run it on an Amp**
  (firebreak's notes say the same). No unit has been to hand; if you can send one, the maintainer is happy to work on
  support.
- **Echo Sub** (`pablo`): a port in progress ([below](#the-echo-sub-pablo-a-work-in-progress)). There is no public
  unlock for a retail Sub, so it cannot be installed on one.

How to open the Link and where its micro-USB is: [disassembly.md](disassembly.md).

## SoC and boards

| Part | What | Where it shows |
|---|---|---|
| MediaTek MT8167 (hw code `0x8167`; mtkclient's "MT8167/MT8516/MT8362") | 4× Cortex-A35 (598 MHz–1.3 GHz), 512 MB RAM | the kernel runs 64-bit, the userspace 32-bit armv7 |
| Cirrus Logic **CS42526** | codec: 6 DAC channels (3 stereo pairs, AOUT1..3) and a stereo ADC | I²C `2-004c` |
| Cirrus Logic **CS8422** | S/PDIF receiver with an asynchronous sample-rate converter, and the input selector | I²C `2-0010` |
| Cirrus Logic **CS8406** | S/PDIF transmitter (optical and coax out) | I²C `2-0011` |
| Awinic **AW9120** | LED driver: the action button's RGB and the ten white LEDs around the knob | I²C `2-002d` |
| Richtek RT5738 | the CPU supply (vproc) | I²C `1-0057` |
| `star-eth` (KSZ8081 PHY, RMII) | Ethernet | `eth0` |
| MediaTek MT7668 | Wi-Fi/Bluetooth (SDIO on MSDC2, `037a:7608` Wi-Fi, `037a:7668` Bluetooth) | Wi-Fi on MediaTek's driver ([linux.md](linux.md#wi-fi)), also as the setup access point (`ap0`); Bluetooth (LE and classic) on mainline's `btmtksdio`, for the setup from a phone and Bluetooth audio |

There is no MediaTek PMIC: Fire OS leaves the PMIC wrapper disabled too.

### The Echo Sub (`pablo`): a work in progress

The same SoC, boot chain and partition table as the Link, and its own kernel tree (`kernel/dts/mt8167-echo-sub.dts`,
appended after the Link's: lk takes the one whose compatible names its board; a Link boots that image on its own
tree; the daemon's side is `src/sub_hw.cpp`). From the DTB a retail Sub boots with, Amazon's GPL release (`pablo.c`,
`pablo.dtsi`, `mt8167-codec.c`, `mt8167-afe-pcm.c`) and Fire OS 8888's audio (`mixer_paths.xml`,
`libalexaaudiohal.so`). Support for the Sub is a work in progress: on a Sub unlocked for development, the LED, the
button, the CPU supply, Wi-Fi, the USB gadget and the woofer work, and it plays in a Music Assistant group with a
Link, in sync. There is no public unlock for a retail Sub, so it cannot be installed on one.

| Part | What | Where |
|---|---|---|
| the MT8167's **internal codec** | the woofer's source: DL1 → O03/O04 → the AFE's internal DAC (INT ADDA) → the left DAC → the voice amplifier → the line out (mono). Fire OS plays it so ("normal-playback speaker": `LINEOUT Mux` = `VOICE_AMP`, the I2S output off). Its analog gain stays at Fire OS's +4 dB (`Voice Amp Playback Volume` 11); the volume is in the samples | digital half: the AFE's `ABB_AFE` registers; analog half: APMIXEDSYS `0x700-0x713` (patches 2003, 3003) |
| the woofer's amplifier | enable GPIO105, mute GPIO106 (high: muted). As Fire OS runs it: enabled muted and settled 56 ms when the stream is prepared, unmuted only when it starts; muted at its stop, and before the DAC stops it has been muted 56 ms (the DAC never stops under an unmuted amplifier: Amazon's driver notes the Sub reboots then); disabled at power-down; muted and disabled at a shutdown or reboot | `mt8516-amazon-pablo.c` (patch 3002) |
| Awinic **AW9110** | one RGB LED (OUT0 blue, OUT1 red, OUT2 green): the multicolor LED `sub:rgb` | I²C `2-005b`, reset GPIO4 (patch 4002) |
| Richtek RT5738 | the CPU supply, its VSEL pin GPIO2 (the Link's: GPIO3), held low as on the Link: the driver programs NSEL0, which the low pin selects. On the Sub NSEL0 follows the frequency (598 MHz 0xaa = 1.15 V, 1.3 GHz 0xc8 = 1.30 V, Fire OS's OPP table) and NSEL1 stays at the boot loader's 1.15 V | I²C `1-0057` |
| MediaTek MT7668 | Wi-Fi and Bluetooth on MSDC2, power GPIO35, as the Link | |
| the action button | GPIO42 | |

Amazon's tree also names a TI TLV320AIC32x4 at `2-0018` (reset GPIO10): production Subs have none. Nothing answers
there, under Amazon's own kernel either (its driver never checks a write, so its card registers anyway). No
Ethernet (Amazon's tree disables the MAC), no headphone or input jacks, no knob. The board is 48 kHz only (the
machine driver's constraint): the server resamples.

Without Ethernet the Sub is on the network by Wi-Fi alone: until a network is chosen (the setup access point, Improv,
the page) it joins none, not even an open one. A Sub that stays in the initramfs (`link.stay`, no root) has no Wi-Fi
there (the driver and its tools are the root's): it is reached on the internal micro-USB's gadget alone.

## eMMC partitions (GPT on `mmcblk0`, A/B)

```
p1  kb         1 MiB     p9  persist    16 MiB
p2  dkb        1 MiB     p10 boot_a     16 MiB   our boot image (both slots)
p3  lk_a       1 MiB     p11 boot_b     16 MiB
p4  tee1       5 MiB     p12 swdl       32 MiB   empty on a stock Link; TWRP once unlocked (TWRP's "recovery")
p5  lk_b       1 MiB     p13 system_a   1 GiB
p6  tee2       5 MiB     p14 system_b   1 GiB
p7  expdb     10 MiB     p15 cache      32 MiB
p8  misc     0.5 MiB     p16 userdata   1.5 GiB  ext4, not encrypted
(misc: the A/B boot control block at 0x360, link-slot; userdata: our roots, root-a and root-b, and the state)
```

The preloader is on `mmcblk0boot0`. Under Fire OS (system-as-root) `system_<slot>` is mounted at `/`; with
sendspin-link the system partitions stay, unused but for the Wi-Fi firmware link-net copies from one.

## Audio

### The sound card (`echo-link`)

| PCM | Name | Use |
|---|---|---|
| 0 | `Playback` | **the output**: the HDMI memory interface into the TDM output, two channels on each of three data lines (below); 32–48 kHz, and 88.2/96 kHz with the CS42526 in double-speed mode (kernel patch 2002); S16/S24/S32, up to 8 channels |
| 1 | `Line In Capture` | **the line-in**: whatever the CS8422 selects, converted to 48 kHz by its SRC, also while the output runs at 96 kHz; S24_LE (the low byte carries signal: 24 bits); a line-level source on the RCA input measures about −19 dBFS RMS at the default gain |

| TDM data line | Channels | Feeds |
|---|---|---|
| DO1 | 1–2 | CS42526 AOUT1: the RCA outputs |
| DO2 | 3–4 | CS42526 AOUT2: the headphones, and the CS8406: optical and coax out |
| DO3 | 5–6 | CS42526 AOUT3: the left channel (5) is the SUB OUT jack (mono); the right channel (6) reaches no jack |

The TDM clocks run all the time: the CS42526's ADC (the RCA line input) needs them, playing or not.

### Volume

`CS42526 Volume Control AOUT1..3`: 0..255, 255 = 0 dB, 0.5 dB a step: attenuation in the codec, the samples
untouched. Amazon's HAL uses 249 (−3 dB) as its top level; sendspin-link takes it as 100 % and maps volume 0..100
to `249 − round(−2 · 40·log10(v/100))` (50 % = −12 dB, 10 % = −40 dB), 0 = 0.

- The RCA outputs (AOUT1) follow the volume, or a fixed line level ([settings.md](settings.md)).
- The headphones (AOUT2) follow the volume while the headphone switch reports a plug, and are muted otherwise.
- The sub out (AOUT3's left channel) follows the RCA outputs, with its own level; where the sub's level asks for
  more than the DAC's full scale, the rest is gain in the crossover.
- The S/PDIF outputs (CS8406) carry the stream unattenuated; the CS8406 has no volume of its own, so with
  `digital_out=variable` the volume is applied to the samples of their data line (DO2), and its mute silences them.

The RCA input's level is the CS42526 ADC's gain (`CS42526 ADC Gain`, -15 to +15 dB in 1 dB steps; Amazon's HAL sets +8 dB, the
`line_in_gain` setting).

### Inputs

From Amazon's audio HAL (`applyAudioInputSettings`):

| Input | `CS8422 I2S Rxn Input Sel` | `CS8422 Rxn Input Sel` |
|---|---|---|
| RCA (the CS42526's ADC) | `I2S Input` | – |
| Optical | `Rxn Input` | `RX0` |
| Coax | `Rxn Input` | `RX1` |

Every input goes through the CS8422's SRC (`CS8422 SDOUT1 Mute` off) at 48 kHz. Verified by loopback: a tone sent
out over optical or coax comes back at the level sent.

Plug detection: input devices `optical-input` and `coaxial-input` (switch `SW_LINEIN_INSERT`, GPIO 15 and 17, high
when plugged). The RCA input has no detection.

### Latency

Measured with the line out wired to the line in (`sendspin-link -L`): **1.745 ms** of delay beyond what the ALSA
drivers report, for the DAC, the ADC and the CS8422's SRC together (six bursts within one sample). The split is
estimated: 0.3 ms for the DAC (a delta-sigma DAC's digital filter), 1.445 ms for the ADC and the SRC.

## Bluetooth

The MT7668's Bluetooth is SDIO function 2 (`037a:7668`) beside Wi-Fi's function 1 (`037a:7608`), sharing the
antenna. Fire OS's driver (`btmtksdio.ko`, MediaTek's own; source in Amazon's GPL release) also sends calibration
from `EEPROM_MT7668.bin` (radio power, power offsets, crystal trim, BD address); none of it turned out to be needed
for LE, which receives and transmits normally on mainline once patches 7001 and 7002 are in ([kernel.md](kernel.md#bluetooth)).
Classic Bluetooth (BR/EDR, for audio from a phone) comes up the same way. The address the chip reports
is likely a placeholder shared by every unit; each unit's own is in Amazon's factory data (IDME `bt_mac_addr`),
which sendspin-link gives the controller ([kernel.md](kernel.md#bluetooth): patch 7003 keeps it across power-ups).

## LEDs

`/sys/class/leds/aw9120_led/echoux` takes `solid` followed by up to 13 bytes in hex (`solid ff00ff…`; fewer bytes
mean the rest are off; `solid 0` is all off; `pulsing` is the boot pulse; `off` resets the chip):

- bytes 0..2: the action button's blue, red and green (the bootloader's colour calibration is applied);
- bytes 3..12: the ten white volume LEDs. Their numbers 0..9 sit at **5, 3, 2, 1, 11, 10, 9, 8, 7, 4 o'clock**
  (none at 6 and 12): number 9 is out of sequence.

`/sys/class/leds/aw9120_led/brightness` (0..255) scales the white LEDs; the button's colours are not scaled.

## Controls

| Input device | What | Events |
|---|---|---|
| `volumectrl@0` | the volume knob (a rotary encoder, GPIO 50/51): smooth, no detents | `EV_REL REL_X` −1/+1 per step; **+1 is counter-clockwise** |
| `gpio-keys` | the action button (GPIO 42) | `KEY_PLAYPAUSE` |
| `headphone-jack` | headphone detect (GPIO 14, low when plugged) | `EV_SW SW_HEADPHONE_INSERT` |
| `optical-input`, `coaxial-input` | digital input detect | `EV_SW SW_LINEIN_INSERT` |

## The action button at power-up

- On an unlocked Link, the button sends the bootloader to fastboot, for recovery: pull the power, plug it in again,
  press the action button about 1 s later and hold it about 5 s (firebreak's `fastboot` command gets there from
  TWRP or Fire OS without it; [the unlock's thread](https://xdaforums.com/t/unlock-root-twrp-unbrick-amazon-echo-link-2018-sapphire.4813682/)
  has the details). Held from the very start, the Link lands in its boot ROM instead: it stays dark and shows only
  on USB; unplug the power and try again.
- The internal micro-USB carries no power: the Link runs from its barrel power alone, so pulling that resets it,
  with the USB cable left in (as the button holds at power-up above need).

## Kernel

See [kernel.md](kernel.md). Under Fire OS the Link runs Amazon's 4.4.22; the 0x10209xxx block (the boot ROM's
download flag at 0x10209050) is secure-world only under either kernel.
