# Echo Link hardware, as found

Everything here was found on a running Echo Link (2018, codename `sapphire`) and in its firmware: Fire OS
`NS6564` (Android 7.1.2, build `0010705249156`, August 2024). Other firmware builds may differ in details.
Nothing in this document needed Amazon's framework to be running.

## SoC and boards

| Part | What | Where it shows |
|---|---|---|
| MediaTek MT8167 (hw code `0x8167`; mtkclient's "MT8167/MT8516/MT8362") | 4× Cortex-A35, 512 MB RAM | Amazon's kernel runs it 64-bit; userspace (Fire OS and ours) is 32-bit armv7 |
| Cirrus Logic **CS42526** | codec: 6 DAC channels (3 stereo pairs, AOUT1..3) and a stereo ADC | I²C `2-004c` |
| Cirrus Logic **CS8422** | S/PDIF receiver with an asynchronous sample-rate converter, and the input selector | I²C `2-0010` |
| Cirrus Logic **CS8406** | S/PDIF transmitter (optical and coax out) | I²C `2-0011` |
| Awinic **AW9120** | LED driver: the action button's RGB and the ten white LEDs around the knob | I²C `2-002d` |
| Richtek RT5738 | a regulator | I²C `1-0057` |
| `star-eth` | Ethernet, built into the kernel | `eth0` |
| MediaTek MT7668 | Wi-Fi/Bluetooth (SDIO, `037a:7668`) | Wi-Fi on Amazon's out-of-tree driver ([linux.md](linux.md#wi-fi)); Bluetooth not used |

## eMMC partitions (GPT on `mmcblk0`, A/B)

```
p1  kb         1 MiB     p9  persist    16 MiB
p2  dkb        1 MiB     p10 boot_a     16 MiB
p3  lk_a       1 MiB     p11 boot_b     16 MiB
p4  tee1       5 MiB     p12 swdl       32 MiB   empty on a stock Link; lk's "Wifi SWDL" boot reads it
p5  lk_b       1 MiB     p13 system_a   1 GiB
p6  tee2       5 MiB     p14 system_b   1 GiB
p7  expdb     10 MiB     p15 cache      32 MiB
p8  misc     0.5 MiB     p16 userdata   1.5 GiB  ext4, not encrypted
```

The preloader is on `mmcblk0boot0`. System-as-root: `system_<slot>` is mounted at `/`.

## Audio

### PCM devices (card 0, `mt-snd-card`)

| Device | Name | Use |
|---|---|---|
| 0 | `HMDI_PLayback` | **the output**: a 6-channel TDM link into the CS42526's three DAC pairs. Amazon's HAL plays the "speaker" here (S24_LE, 48 kHz, 6 ch, 32 ms buffer). It runs at 44.1, 48 and 96 kHz (and should at 88.2), S16/S24/S32, up to 8 channels |
| 1 | `TDM_Capture` | silent |
| 2 | `MultiMedia1_Capture` | **the line-in**: whatever the CS8422 selects, converted to 48 kHz by its SRC. A line-level source on the RCA input measured about −19 dBFS RMS |
| 3 | `AWB_Record` | |
| 4, 5 | BT CVSD | Bluetooth voice |
| 6 | `DL1_Playback` | not used by the HAL for the speaker |
| 7 | `DL1_AWB_Record` | |
| 8 | `MultiMedia2_PLayback` | |
| 9 | `VOIP_Call_BT_Capture` | |

### Routing (what Amazon's HAL leaves set)

The HAL sets these the first time it plays and leaves them; only `Playback State` follows playback (and it is
read-only from userspace). sendspin-link sets them once at start (`link_hw.cpp` `route_init`):

```
CS42526 RXP GPO Mode Ctrl 1, 2   GPO Drive High
O03 I05, O04 I06 Switch          On
O09 I03, O10 I04 Switch          On      (the capture interconnect)
DAIBT Mux                        MRG
I2S O03_O04 Switch               On
INT ADDA O03_O04 Switch          On
MRG BT O02 Switch                On
CS42526 ADC Gain                 23 (of 0..30)
```

### Volume

`CS42526 Volume Control AOUT1..3`: 0..255, 255 = 0 dB, 0.5 dB a step: attenuation in the codec, the samples
untouched. Amazon's HAL uses 249 (−3 dB) as its top level and mutes AOUT2.

- The RCA line outputs play, with the volume (verified). Which of AOUT1 and AOUT3 feeds them is not pinned down:
  sendspin-link writes the stream to all three pairs and sets AOUT1 and AOUT3 alike.
- AOUT2 is the headphone pair: muted until the headphone detect (`Accdet_Driver/accdet_plugged`) reports a plug,
  as the HAL does (verified to play, with the volume).
- The S/PDIF outputs (CS8406) carry the stream unattenuated. Not verified yet.

sendspin-link maps volume 0..100 to `249 − round(−2 · 40·log10(v/100))` (50 % = −12 dB, 10 % = −40 dB), 0 = 0.

### Inputs

From `AudioALSAStreamManager::applyAudioInputSettings` in Amazon's `audio.primary.mt8167.so`:

| Input | `CS8422 I2S Rxn Input Sel` | `CS8422 Rxn Input Sel` | `CS8422 SDOUT1 Mute` (HAL) |
|---|---|---|---|
| RCA (the CS42526's ADC) | `I2S Input` | – | Off |
| Optical | `Rxn Input` | `RX0` | On |
| Coax | `Rxn Input` | `RX1` | On |

The HAL mutes SDOUT1 (the SRC's output) for the digital inputs and records them at their own rate from SDOUT2, with
compressed-stream detection (`libaudiospdif`). sendspin-link keeps SDOUT1 on and records every input through the
SRC at 48 kHz on PCM 2. The digital inputs have not been tried with a source yet.

Plug detection: `/sys/bus/platform/drivers/Optical_Input_Driver/optical_input_plugged` and
`.../Coaxial_Input_Driver/coaxial_input_plugged` (0/1), plus input devices `OPTICAL_INPUT`, `COAXIAL_INPUT` and
uevents on `/devices/virtual/switch/{optical,coaxial}_input`. The RCA input has no detection.

### Latency

Measured with the line out wired to the line in (`sendspin-link -L`): **1.745 ms** of delay beyond what the ALSA
drivers report, for the DAC, the ADC and the CS8422's SRC together (six bursts within one sample). The split is
estimated: 0.3 ms for the DAC (a delta-sigma DAC's digital filter), 1.445 ms for the ADC and the SRC.

## LEDs

`/sys/class/leds/aw9120_led/echoux` takes `solid` followed by up to 13 bytes in hex (`solid ff00ff…`; fewer bytes
mean the rest are off; `solid 0` is all off; `pulsing` pulses everything):

- bytes 0..2: the action button's colours. The driver's help says "LED0 B, LED1 R, LED2 G", but its own example
  (`solid ffff00…` = "yellow") contradicts it; teal (bytes 0 and 2) shows as intended.
- bytes 3..12: the ten white volume LEDs. Their driver numbers 0..9 sit at **5, 3, 2, 1, 11, 10, 9, 8, 7, 4
  o'clock** (none at 6 and 12): number 9 is out of sequence.

The white LEDs are scaled by **`/sys/class/leds/aw9120_led/brightness`, which is 0 at boot** until Amazon's LED HAL
sets it (`libled_hal.so`, `PksLedDevice::setBrightness`; its ledcontroller leaves 100). The button's colours are not
scaled by it.

## Controls

| Input device | What | Events |
|---|---|---|
| `volumectrl@0` | the volume knob: smooth, no detents | `EV_REL REL_X` −1/+1 per step; **+1 is counter-clockwise** |
| `gpio-keys` | the action button | `KEY_HELP` |
| `ACCDET` | headphone detect | (sysfs `accdet_plugged`) |
| `OPTICAL_INPUT`, `COAXIAL_INPUT` | digital input detect | (sysfs, above) |
| `hwmdata` | a sensor (`REL_Y`, `REL_Z`) | unused |

## The action button at power-up

- Held as power comes on: the boot ROM waits on USB (`0e8d:0003`).
- Held ~5 s: the button turns blue; ~10 s: green, and the knob LEDs light: lk's late key check sends it to fastboot.
- The Link is powered over its internal micro-USB too: to reset it, pull both that and the barrel power.

## Kernel (Amazon's 4.4.22, `#1 SMP PREEMPT Sat Aug 24 2024`)

- No devtmpfs (`mdev -s` or hand-made nodes), no SysV IPC, no kexec, no `/dev/mem`.
- Loads out-of-tree modules; checks only the version string (`4.4.22+ SMP preempt mod_unload aarch64`), no symbol
  CRCs. `struct module` is 0x300 bytes, `init` at 0x158, `exit` at 0x2d8.
- The hardware watchdog (`/dev/watchdog`, TOPRGU) runs with a 30 s timeout and **must be kicked from userspace**
  (Android's `watchdogd` does it every 20 s).
- SELinux is built in; with no policy loaded (Linux) it allows everything.
- The 0x10209xxx block (BROM download flag at 0x10209050) is secure-world only: it reads 0 and ignores writes from
  the kernel.
