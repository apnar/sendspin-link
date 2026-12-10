# Findings and dead ends

A log of what was learned bringing the Echo Link up, including what did not work, for anyone continuing.

## Unlocking

- **The Echo Input's persistent unlock does not port.** It flashes an old Amazon-signed preloader (2019) that
  loads a modified TEE. The Link's preloader (2023-11-03) carries a different `BL_SEC_KEY` in its GFH; every other
  entry matches. No old Link preloader was found (not on the unit, not in public firmware archives). A factory-fresh
  unit might still carry one.
- **The preloader's fastboot shortcut** (its AT-command handler recognises `FASTBOOT`, `METAMETA`, `FACTFACT`, …
  in the brief USB window after power-up): sending `FASTBOOT` did not take; the Link booted normally.
- **The preloader's own USB download** (`usbdl`) verifies the DA (SBC on), so it is no way in by itself.
- **The boot ROM** accepts a code-execution exploit with the button held at power-up; that is what the tether uses.

## Bringing the patched preloader up

- **Offset 0x800.** In a raw `boot0` dump the loadable image starts after the `EMMC_BOOT` and `BRLYT` headers.
  Everything was 0x800 off at first, and a long "bisection" of a hang in the CPU setup was really jumping into
  header bytes.
- **The entry state.** Even at the right offset, jumping to 0x201000 from the exploit hung, stock image or patched.
  A trampoline that cleans the D-cache, invalidates the I-cache, branch predictor and TLB and turns the MMU and
  caches off fixed it.
- **No `fastboot boot`** in Amazon's lk; its **SWDL** boot mode (0x61) does what is needed instead (the ramdisk
  passed, no `skip_initramfs`, no dm-verity), from the empty `swdl` partition.
- **The late key check.** Holding the button for ~10 s at power-up sends lk to fastboot even with SWDL forced; a
  ~1 s hold boots SWDL. Useful: one patched preloader does both.
- **lk's idle fastboot timeout** is about 10 minutes.

## Booting the Fire OS mode

- A static PID 1 built with **NDK r27c** aborts at once (bionic: "TLS segment underaligned"); r21e works.
- Without **`/dev/console` and `/dev/null` in the ramdisk**, bionic's stdio setup crashes PID 1: kernel panic,
  reboot.
- **This user build ignores `androidboot.selinux=permissive`**: adbd's switch to the su domain was refused, so it
  exited and the USB gadget never enumerated. A policy with every domain permissive (magiskpolicy) fixed it.
- **Leaked descriptors**: stage0's open `swdl` (a block device) reached zygote through init; zygote aborted
  ("Unsupported st_mode 24960") and restarted audioserver with it, over and over. Everything is `O_CLOEXEC` now.
- **Ethernet**: Fire OS keeps it down (`device.ethernet.enabled`) and runs no DHCP on it without the framework.
- **mDNS**: Android's policy routing has no route for multicast (`ip route get 224.0.0.251`: unreachable), so
  every send failed silently, Android's mdnsd's included. `IP_MULTICAST_IF` fixes it (link-local multicast with an
  outgoing interface needs no route).
- **Music Assistant after a network drop**: with no goodbye and no playback, aiosendspin counts a dropped
  connection as a finished session and blocks redialling until the mDNS service is removed and added again, which a
  steady device never does. The Linux build now withdraws and re-announces its service while disconnected
  (`docs/daemon.md`, *Discovery*). Found 2026-12-10 by cutting the Link off from Music Assistant for 15 minutes.
- **Recording**: the audio policy declares Line In as attached, but maps no recording source to it
  (`getDeviceForInputSource() no default device`); Amazon reaches it through its Java framework.
- **noise-c and FORTIFY**: bionic aborts `memchr` with a length longer than the object, even when the match comes
  first.
- **Amazon's `ledcontroller`**'s boot animation never ends without the framework; init parses
  `/system/etc/init` only ~6 s into the boot, after `on init` has run, so a service started there never starts.

## Audio

- The HAL's input logic (`applyAudioInputSettings`, `muteSRC`) and output path (PCM 0, 6-channel TDM) were read from
  `audio.primary.mt8167.so` with Ghidra, and the routing it leaves behind diffed from the mixer state before and
  after its first playback.
- PCM 0 runs at 44.1, 48 and 96 kHz: both clock families work, so the output follows the stream's rate.
- TECHO5 found on the Dot 3 that a playback ring of 36 KB or less lands in the audio block's SRAM and ALSA's clearing
  of it crashes the kernel. sendspin-link's ring is 42 KB at 44.1 kHz and 46 KB at 48 kHz (6 channels × 4 bytes ×
  4 periods of 10 ms); keep it above that if the period or channel count changes.
- **Latency**: 1.745 ms round trip beyond the drivers' figures, line out to line in, consistent to a sample.

## Linux

- The **watchdog** must be kicked from userspace; nothing in Amazon's kernel does it.
- **No SysV IPC**, **no devtmpfs**, **no kexec**, **no `/dev/mem`**.
- Out-of-tree **modules** load with the right version string; Amazon's modules have no `__versions`.
- The **LED brightness** (the AW9120's global scaling of the white LEDs) is 0 at boot until Amazon's LED HAL sets
  it: set it, or the ring stays dark.
- **Wi-Fi** works on Amazon's own MT7668 driver and firmware, copied from the system partition, with Alpine's
  unpatched wpa_supplicant 2.12 (WPA2, 2.4 and 5 GHz). The signal in `/proc/net/wireless` is an unsigned byte.
- A router may hand the Wi-Fi MAC the same reserved address as the Ethernet MAC: never bring both up with an address.
  The Link uses one interface at a time, and announces a moved static address with a gratuitous ARP.
- A shell lock (`flock` on a descriptor) is held by every daemon started while it is held, unless the descriptor is
  closed for it (`9>&-`): link-net's first version deadlocked on its own ntpd.

## Warm resets

Not solved. The boot ROM's download flag (0x10209050) is in a secure-world-only block (reads 0, ignores writes from
the kernel); whether the flag the patched preloader sets survives a watchdog reset, and whether this boot ROM
honours it, could not be seen from the normal world. See boot-chain.md, "Warm resets".

## Tools used

Ghidra 12.2 (headless, with small scripts to decompile the functions that reference given strings or names),
capstone and keystone, the Android NDK, zig, Alpine's static apk, python-zeroconf (to check the mDNS responder).
