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
4. that image is our **mainline kernel** with its initramfs, which starts **Linux** (Alpine, on userdata).

Nothing in the boot chain on flash changes; a power-up without step 1 boots stock Fire OS (Alexa) as before. The
only flash writes are the `swdl` partition (empty on a stock Link) and a directory on userdata.

**The cost:** every cold boot needs the BROM step, i.e. the button held at power-up and a computer running the
exploit. A software reboot does not: it restarts through kexec ("Reboots" below). A hardware reset (the watchdog,
a crash) comes back as stock Fire OS.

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
| `0x41e1bea6` | SELinux mode selection | `b 0x41e1bede; nop` | the permissive branch (`androidboot.selinux=permissive`; from the Fire OS days, harmless for Linux) |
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
Later updates can be written from the running system.

Other lk facts: it verifies boot images with `amzn_image_verify` (RSA-2048, "Common Kernel Signing Production
CA0"); `oem unlock` needs Amazon's key; boot modes from idme `bootmode`: 6 → fastboot (99), 3 → recovery, 5 →
SWDL (0x61); a header-load failure waits 8 s and resets, a load failure resets at once.

## Step 4: the boot image (`kernel/`)

The image in `swdl` is an Android boot image v0 laid out as lk wants it ([`kernel/mkboot.py`](../kernel/mkboot.py)):
the header of your Link's own stock boot image (page size, addresses, command line slot), the mainline kernel
behind a MediaTek 512-byte `KERNEL` header (the gzip'd arm64 Image with the Link's DTB appended: lk loads it at
0x45000000, finds the DTB in its last 1 MiB by its compatible, and decompresses the kernel to the header's
kernel_addr, which must be 512 KiB aligned for lk and 2 MiB aligned for a modern arm64 kernel: 0x40200000), and a
gzip'd cpio initramfs. lk adds its own console, the memory node, the IDME node and its command line (with
Ethernet's MAC) to the device tree. See [kernel.md](kernel.md) and [linux.md](linux.md).

## Reboots

After a tethered boot a hardware reset goes through the stock preloader to Fire OS. A **software reboot** does not
need one: `link-down` loads the image from `swdl` with kexec and jumps into it, so the kernel restarts without the
bootloader (about 10–15 s back to Linux). Only a power cut, the watchdog or a crash needs the tether again.

The boot ROM's own way back, its download flag (at 0x10209050 on the Link, written by the preloader as
`0x444c0000 | timeout << 2 | enable`, always cleared by the stock preloader before the hand-over), was tried with
`patch_preloader.py --usbdl`, without effect: the 0x10209xxx block is secure-world only (Linux reads 0 there), and
on older MediaTek chips the flag survives a watchdog reset only after a misc-lock key and a reset-control bit whose
MT8167 addresses are not known. A persistent unlock, if an old signed preloader for the Link turns up, would make
the tether unnecessary altogether.

## Recovery

- Any boot without the BROM step: stock Fire OS. Nothing in the boot chain was changed.
- Back to stock completely: erase `swdl` (from fastboot, `fastboot erase swdl`, or zeroes from the running
  system) and remove `/data/sendspin-linux` and `/data/local/sendspin-link`.
- A kernel that does not come up: the next cold boot with the button held ~10 s stops in lk's fastboot, where a
  working image can be written to `swdl` again.
- Keep a full backup of the eMMC (boot0, the GPT, every partition but system/userdata at least) before starting.
