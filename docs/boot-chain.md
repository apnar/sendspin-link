# The tethered boot

How a stock Echo Link boots our image without any change to its bootloaders, and what had to be found to get
there. Addresses are for preloader `9eb982d-20231103_070703` and lk `6f7225e-20230407_000633` (Fire OS `NS6564`);
the tools refuse other builds.

## Why tethered

The Link's boot ROM only starts an Amazon-signed preloader (target config `0xe5`: SBC on, SLA off, DAA on). The
persistent unlocks for its relatives (the Echo Input, the Echo Dot 3) flash an *old* signed preloader with a known
bug; for the Link no such old preloader is known (its current one is signed with a different key than the Echo
Input's, so theirs does not fit). What remains is the boot ROM itself: held in download mode (the action button at
power-up), it can be made to run code before any preloader is checked. From there:

1. a **BROM exploit** loads a **patched copy of the Link's own preloader** into SRAM and jumps to it (no signature
   check: the boot ROM is not the one starting it);
2. that preloader verifies and starts the stock, signed lk and TEE exactly as it always does, but just before the
   hand-over it **patches lk in RAM**;
3. the patched lk thinks the Link is unlocked, and boots the image in the **`swdl` partition**;
4. that image's ramdisk (**stage0**) starts our **Linux** (Alpine, on userdata), or a rooted Fire OS as a rescue.

Nothing in the boot chain on flash changes; a power-up without step 1 boots stock Fire OS (Alexa) as before. The
only flash writes are the `swdl` partition (empty on a stock Link) and a directory on userdata.

**The cost:** every boot needs the BROM step, i.e. the button held at power-up and a computer running the exploit.
Warm resets (a reboot, a crash) come back as stock Fire OS too (see "Warm resets" below).

## Step 1: entering the patched preloader (not part of this project)

This project does **not** ship, wrap or automate a BROM exploit. For this SoC family the known one is R0rt1z2's,
from his [Echo Input thread](https://xdaforums.com/t/unlock-root-twrp-unbrick-amazon-echo-input-2018-cupcake.4797603/);
he asks that his tools be run by hand as the thread describes. What the boot needs from whatever runs in BROM:

- write the patched preloader (`boot/patch_preloader.py` output, 0x23c34 bytes) to SRAM at **0x200D00**;
- write the trampoline (`boot/build_tramp.py` output) to free SRAM at **0x100D00**;
- jump to **0x100D00**.

Two things that cost days, for anyone redoing this:

- In a raw `boot0` dump the image that loads to 0x200D00 starts at **offset 0x800** (after the `EMMC_BOOT` and
  `BRLYT` headers). Read from offset 0 and you jump into header bytes; every early "hang" here was that.
- Jumping straight to the preloader's entry (0x201000) from the exploit's context hangs, the stock preloader as
  much as the patched one. The **trampoline** fixes it: interrupts off, SVC mode, the D-cache cleaned and
  invalidated by set/way, I-cache, branch predictor and TLB invalidated, MMU and caches off, then 0x201000.

## Step 2: the preloader hook (`boot/patch_preloader.py`)

The preloader (`EMMC_BOOT`, loads at 0x200D00, entry 0x201000) checks RPMB anti-rollback, loads tee1/tee2, loads
and RSA-verifies lk to **0x41e00000**, and then hands over through one of two calls in its main routine:

```
0x20e59a  bl 0x20e138   "jump to LK"
0x20e5b4  bl 0x20e198   "jump to ATF"   <- the Link takes this one (tee1 begins with "atf")
```

Both calls are redirected to thunks in the image's trailing RSA signature block (0x224810; unused, since nothing
checks this copy's signature). Each thunk saves r0–r3, runs a small table-driven patcher, restores, and branches
on to the original target. The table writes halfwords (two sites are only 2-byte aligned, and with the MMU off an
unaligned 32-bit store faults), then the routine invalidates the I-cache. The patches, in lk in DRAM:

| lk address | stock | becomes | effect |
|---|---|---|---|
| `0x41e0196c` | is-unlocked check (reads idme `unlock_code`, `amzn_verify_unlock`) | `movs r0,#1; bx lr` | "Device is unlocked kernel verification skipped!", `androidboot.unlocked_kernel=true` |
| `0x41e1bea6` | SELinux mode selection | `b 0x41e1bede; nop` | the permissive branch (`androidboot.selinux=permissive`; see Fire OS below) |
| `0x41e1002e` | idme `bootmode` read | `movs r0,#6; nop` | as if idme said 6 … |
| `0x41e10048` | the mode for bootmode 6 (fastboot, 0x63) | `movs r3,#0x61` | … and 6 meant "Wifi SWDL" |

The patcher checks the original bytes at these sites in your lk dump first.

## Step 3: lk's SWDL boot

This lk has **no `fastboot boot`** (Amazon registers `getvar`, `flash`, `erase`, `continue`, `reboot`,
`download`, `set_active` and a few `oem` commands only). It does have a "Wifi SWDL" boot mode (0x61) that:

- loads the boot image from the **`swdl` partition** (32 MiB, empty on a stock Link),
- leaves `skip_initramfs` and the dm-verity root line off the kernel command line, and
- is (with recovery) the only mode that hands the kernel the image's ramdisk (`linux,initrd-*` in `/chosen`).

So the patched lk boots our image from `swdl`. Held ~10 s at power-up, the action button still sends lk to
**fastboot** (its late key check), now unlocked: `fastboot flash swdl image.img` writes the image the first time.
Later updates can be written from the running system (`dd` to `/dev/mmcblk0p12`).

Other lk facts: it verifies boot images with `amzn_image_verify` (RSA-2048, "Common Kernel Signing Production
CA0"); `oem unlock` needs Amazon's key; boot modes from idme `bootmode`: 6 → fastboot (99), 3 → recovery, 5 →
SWDL (0x61); a header-load failure waits 8 s and resets, a load failure resets at once.

## Step 4: stage0 (`boot/stage0/`)

The image in `swdl` is your Link's **stock kernel** (taken from your own `boot_b` dump by
`boot/stage0/build_bootimg.py`) with our ramdisk. Its `/init` (`init.c`, static, built with NDK r21e) runs as PID 1:

1. a tmpfs `/dev` with hand-made nodes (no devtmpfs in this kernel), `/proc`, `/sys`;
2. opens `swdl` to keep a log of its own in the partition's spare space (31 MiB) and copies the kernel log there
   for four minutes (30 MiB): readable afterwards even when nothing else came up;
3. **Linux** if `/data/sendspin-linux/root` exists on userdata, `/data/sendspin-linux/android` does not, and Linux
   has not failed three boots in a row (`/data/sendspin-linux/boots`, raised here, set back to 0 by Linux once it is
   healthy): userdata mounted, the root bound at `/newroot`, `/data` moved under it, switch root, `exec
   /sbin/init` (busybox). See [linux.md](linux.md).
4. otherwise **Fire OS (rescue)**: `system_<slot>` mounted read-only at `/sysroot`, files laid over it with bind
   mounts, switch root, `exec /init` (Amazon's). See below.

Before either hand-over it forks the **boot animation** (a comet round the knob LEDs, the button breathing; it
sets the AW9120's global brightness first) and closes every descriptor it opened: Android's zygote aborts on an
inherited block device ("Unsupported st_mode"), so everything is `O_CLOEXEC`.

Lessons: a static PID 1 built with NDK r27c aborts in bionic's startup (TLS segment alignment), r21e works; the
ramdisk must contain `/dev/console` and `/dev/null`, or bionic's stdio setup crashes PID 1 and the kernel panics.

### The Fire OS rescue mode

Used when Linux is missing or keeps failing, and the way the project got started. stage0 lays over the stock
system: a `default.prop` with `ro.secure=0`, `ro.adb.secure=0`, `ro.debuggable=1`, `persist.sys.usb.config=mtp,adb`;
an `init.fosflags.sh` that turns adb on without authentication, brings Ethernet up and runs `dhcpcd`; a userdebug
`adbd`; a `/sepolicy` with every domain permissive (this user build's init ignores `androidboot.selinux`;
`boot/sepolicy-dev.rules` through magiskpolicy); `init.zygote32.rc` with zygote disabled (no Alexa, nothing else
using the audio); a tmpfs on `/oem` with the Android build of sendspin-link and a `fosflags.rc` that starts it.
Root adb then works over USB (serial `SAPPHIREROOT` with `--marker`) and TCP 5555.

Fire OS lessons: Android's policy routing has no route for multicast, so mDNS must send by interface
(`IP_MULTICAST_IF`); the audio policy maps no recording source to the Link's line input, so capture goes straight
to ALSA; Amazon's `ledcontroller` must be stopped (its boot animation never ends without the framework).

## Warm resets

After a tethered boot a warm reset (`reboot`, a panic, the watchdog) goes through the stock preloader to Fire OS.
MediaTek's boot ROM has a download flag for exactly this (the Link's at 0x10209050, written by the preloader as
`0x444c0000 | timeout << 2 | enable`; the stock preloader always clears it before the hand-over).
`patch_preloader.py --usbdl` patches that call to leave the flag set. No effect was seen:

- the 0x10209xxx block is secure-world only (reads 0, ignores writes from the kernel), so it cannot be checked or
  set from Linux;
- on older MediaTek chips the flag survives a watchdog reset only after a misc-lock key (0xAD98) and a reset-control
  bit are written; their addresses for MT8167 are not known, and the Link's preloader writes neither;
- the kernel has no kexec, so a reboot cannot stay in software.

Finding out needs a BROM session right after a warm reset (the button held through it) to read the flag. A
persistent unlock, if an old signed preloader for the Link turns up, would make this moot.

## Recovery

- Any boot without the BROM step: stock Fire OS. Nothing in the boot chain was changed.
- Back to stock completely: erase `swdl` (from fastboot, `fastboot erase swdl`, or `dd if=/dev/zero` from the
  running system) and remove `/data/sendspin-linux` and `/data/local/sendspin-link`.
- Keep a full backup of the eMMC (boot0, the GPT, every partition but system/userdata at least) before starting.
