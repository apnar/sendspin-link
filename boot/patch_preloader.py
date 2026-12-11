#!/usr/bin/env python3
"""Build a patched copy of the Echo Link's own preloader for the tethered boot.

Usage:  patch_preloader.py BOOT0_DUMP LK_DUMP[,LK_DUMP...] OUT [--usbdl]

  BOOT0_DUMP  your Link's eMMC boot0 (raw, from offset 0) or the GFH image sliced from it at 0x800
  LK_DUMP     your Link's lk partitions, lk_a and lk_b, comma-separated: only read to check that their code is
              the build these addresses were found in; refused otherwise.  Give both: the preloader loads lk from
              the active slot, and a slot left on another build would get these patches in the wrong places (the
              tethered boot hangs; flash is not touched)
  OUT         the patched GFH image, to load at 0x200D00 and enter at 0x201000 (through the trampoline,
              build_tramp.py)

The patched preloader is NOT signed: it can only be started by a BROM-level exploit that loads it into SRAM and
jumps to it (not part of this project; for this SoC family see R0rt1z2's Echo Input thread,
https://xdaforums.com/t/unlock-root-twrp-unbrick-amazon-echo-input-2018-cupcake.4797603/ ).  It still loads and
RSA-verifies the stock lk and tee from eMMC as the original does; right before it hands over (both hand-off
calls are hooked), it patches lk in DRAM:

  0x41e0196c  is-unlocked check   -> movs r0,#1 ; bx lr   (kernel verification skipped, "unlocked")
  0x41e1002e  idme bootmode read  -> movs r0,#6 ; nop      (as if idme said 6 ...)
  0x41e10048  bootmode 6's mode   -> movs r3,#0x61         (... and 6 meant lk's "Wifi SWDL" boot)

SWDL boots the image in the swdl partition (32 MiB, empty on a stock Link) with its ramdisk and without
skip_initramfs or dm-verity on the command line: that is where the kernel's boot image goes (kernel/).  Held ~10 s at power-up,
the action button still sends lk to fastboot (its late key check), unlocked.  Nothing here writes to flash.

--usbdl also patches the preloader's own hand-off functions to leave BROM download mode armed (0x10209050) for
warm resets.  No effect was seen on the Link (the register is secure-world only; its retention and whether this
BROM honours it are unknown), and if it ever works, a warm reset waits in BROM until something boots it: off by
default.

Addresses: preloader build 9eb982d-20231103_070703 (Fire OS NS6564, 2024), lk 6f7225e-20230407_000633;
how they were found: docs/boot-chain.md.
"""
import sys, struct
from keystone import Ks, KS_ARCH_ARM, KS_MODE_THUMB

BASE       = 0x200D00
ENTRY      = 0x201000
JUMP_LK    = (0x20e59a, 0x20e138)   # (call site, original target)
JUMP_ATF   = (0x20e5b4, 0x20e198)
LK_BASE    = 0x41e00000
LK_UNLOCK  = 0x41e0196c
HOOK_AT    = 0x224810               # reuse the signature tail (mapped address)

def off(addr):               # mapped address -> file offset
    return addr - BASE

def asm(code, addr):
    ks = Ks(KS_ARCH_ARM, KS_MODE_THUMB)
    enc, _ = ks.asm(code, addr)
    return bytes(enc)

IMG_OFF = 0x800      # in a raw boot0 dump the GFH image (what loads to 0x200D00) starts here
IMG_LEN = 0x23C34    # GFH FILE_INFO file_len

# lk's original code at the patch sites (lk build 6f7225e-20230407_000633), as in the partition dump: the image
# follows a 512-byte MediaTek header and loads at 0x41e00000
LK_ORIG = {0x41e0196c: "10b5c0b0", 0x41e1002e: "f0f76df9", 0x41e10048: "6323"}

def check_lk(path):
    d = open(path, 'rb').read()
    if d[:4] != bytes.fromhex("88168858") or d[8:10] != b"LK":
        raise SystemExit(f"{path}: not an lk partition (no MediaTek 'LK' header)")
    for addr, want in LK_ORIG.items():
        o = addr - LK_BASE + 0x200
        got = d[o:o + len(want) // 2].hex()
        if got != want:
            raise SystemExit(f"{path}: lk at {addr:#x} is {got}, not {want}: another lk build, these patches do not fit")

def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    if len(args) != 3:
        raise SystemExit(__doc__)
    src, lks, dst = args
    usbdl = '--usbdl' in sys.argv
    lks = [p for p in lks.split(',') if p]
    for lk in lks:
        check_lk(lk)
    if len(lks) < 2:
        print("note: only one lk dump checked; the slot the preloader boots must hold the same build", file=sys.stderr)
    raw = open(src, 'rb').read()
    if raw[:9] == b'EMMC_BOOT':          # raw boot0 dump: skip EMMC_BOOT/BRLYT headers
        img = bytearray(raw[IMG_OFF:IMG_OFF + IMG_LEN])
    elif raw[:3] == b'MMM':              # already a sliced GFH image
        img = bytearray(raw[:IMG_LEN])
    else:
        raise SystemExit('not a boot0 dump or GFH image: ' + src)
    assert img[:3] == b'MMM' and len(img) == IMG_LEN, 'bad image slice'
    # the two hand-off calls this redirects must be the ones this was written for
    for site, target in (JUMP_LK, JUMP_ATF):
        if img[off(site):off(site) + 4] != asm(f"bl #{target}", site):
            raise SystemExit(f"{src}: no call to {target:#x} at {site:#x}: another preloader build, this does not fit")

    # lk patches, applied in DRAM by the hook before the hand-off (all Thumb):
    #   0x41e0196c  is-unlocked check  -> movs r0,#1 ; bx lr            (kernel verification skipped)
    #   0x41e1002e  idme bootmode read -> movs r0,#6 ; nop            (as if idme said 6 ...)
    #   0x41e10048  bootmode 6's mode  -> movs r3,#0x61               (... and 6 meant SWDL, not fastboot 99)
    # Boot mode 0x61 is lk's own "Wifi SWDL" boot: it loads the boot image from the swdl partition, leaves
    # skip_initramfs and the dm-verity root line off the command line, and is (with recovery) the only mode
    # that hands the kernel the image's ramdisk (linux,initrd-* in /chosen).  Our kernel image lives in swdl.
    # Written as halfwords: two sites are only 2-aligned, and with the MMU off an unaligned 32-bit
    # store faults.
    lk_patches = [
        (LK_UNLOCK, asm("movs r0, #1\nbx lr", LK_UNLOCK)),
        (0x41e1002e, asm("movs r0, #6\nnop", 0x41e1002e)),
        (0x41e10048, asm("movs r3, #0x61", 0x41e10048)),
    ]
    # The preloader's own hand-off functions (0x20e138 to lk, 0x20e198 to ATF) disarm BROM download mode right
    # before they jump: usbdl_set(0, 0) = 0x444c0000 | 0x3fff << 2 into 0x10209050 (FUN_00214eec; the Link's
    # register, mtkclient has none for MT8167).  --usbdl (experimental, no effect seen on the Link) patches that to
    # usbdl_set(1, 0): armed, no timeout, so that a warm reset (a crash, the watchdog) would come back in BROM for a
    # watcher on the host to boot again.  A cold power-up clears it; a warm reset with no watcher would wait in BROM
    # until the power goes.  These sites run after the hook (the thunks call apply first), never before it.
    usbdl_patches = []
    for fn in ((0x20e138, 0x20e198) if usbdl else ()):
        assert img[off(fn + 0x0e):off(fn + 0x0e) + 2] == b'\x00\x20', 'not movs r0,#0'   # 0x20e146 / 0x20e1a6
        assert img[off(fn + 0x14):off(fn + 0x14) + 2] == b'\x01\x46', 'not mov r1,r0'    # 0x20e14c / 0x20e1ac
        usbdl_patches += [(fn + 0x0e, asm("movs r0, #1", fn + 0x0e)), (fn + 0x14, asm("movs r1, #0", fn + 0x14))]
    table = []
    for addr, code in lk_patches + usbdl_patches:
        assert len(code) % 2 == 0
        for i in range(0, len(code), 2):
            table.append((addr + i, code[i] | code[i + 1] << 8))

    def thunk(at, orig_target, apply_at):
        return asm(f"""
            push   {{r0, r1, r2, r3, lr}}
            bl     #{apply_at}
            pop    {{r0, r1, r2, r3, lr}}
            b.w    #{orig_target}
        """, at)

    # layout: thunk_lk, thunk_atf, apply, table
    probe = thunk(HOOK_AT, JUMP_LK[1], HOOK_AT + 0x40)
    tlen = len(probe)
    hook_lk_at, hook_atf_at = HOOK_AT, HOOK_AT + tlen
    apply_at = HOOK_AT + 2 * tlen
    apply_src = """
            movw   r2, #{lo}
            movt   r2, #{hi}
        aloop:
            ldr    r0, [r2], #4
            cbz    r0, adone
            ldr    r1, [r2], #4
            strh   r1, [r0]
            b      aloop
        adone:
            dsb    sy
            mov    r0, #0
            mcr    p15, #0, r0, c7, c5, #0
            dsb    sy
            isb    sy
            bx     lr
    """
    # (ICIALLU after the writes: the USBDL sites are the preloader's own code, run right after this; with the
    # MMU off data goes straight to SRAM, but an enabled I-cache could hold the old lines)
    apply_len = len(asm(apply_src.format(lo=0, hi=0), apply_at))
    table_at = (apply_at + apply_len + 3) & ~3
    apply_code = asm(apply_src.format(lo=table_at & 0xffff, hi=table_at >> 16), apply_at)
    blob = bytearray()
    blob += thunk(hook_lk_at, JUMP_LK[1], apply_at)
    blob += thunk(hook_atf_at, JUMP_ATF[1], apply_at)
    blob += apply_code
    blob += b"\0" * (table_at - (HOOK_AT + len(blob)))
    for addr, hw in table:
        blob += struct.pack("<II", addr, hw)
    blob += struct.pack("<I", 0)
    assert HOOK_AT + len(blob) <= BASE + len(img), 'hook overruns image'
    img[off(HOOK_AT):off(HOOK_AT) + len(blob)] = blob

    for (site, _), target in ((JUMP_LK, hook_lk_at), (JUMP_ATF, hook_atf_at)):
        img[off(site):off(site) + 4] = asm(f"bl #{target}", site)

    open(dst, 'wb').write(img)
    print(f"wrote {dst} ({len(img)} bytes)")
    print(f"  hooks at {hook_lk_at:#x} / {hook_atf_at:#x}, apply {apply_at:#x}, table {table_at:#x} "
          f"({len(table)} halfwords, {len(blob)} bytes of {BASE + len(img) - HOOK_AT})")
    for addr, code in lk_patches:
        print(f"  lk {addr:#x}: {code.hex()}")
    for addr, code in usbdl_patches:
        print(f"  preloader {addr:#x}: {code.hex()} (USBDL armed)")

if __name__ == '__main__':
    main()
