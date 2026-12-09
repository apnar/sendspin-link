#!/usr/bin/env python3
"""Build the Echo Link's tethered boot image for the swdl partition: the kernel, command line and addresses of
YOUR Link's stock boot image, with a ramdisk of our own (stage0's /init and what it lays over the system).

Usage:
  build_bootimg.py --stock BOOT_B.img --init STAGE0_INIT --out OUT.img
                   [--adbd ADBD] [--sepolicy SEPOLICY] [--android-daemon SENDSPIN_LINK_ANDROID] [--marker]

  --stock           your Link's boot partition (the slot it runs, boot_a or boot_b), as dumped
  --init            stage0 built for the Link (see docs/boot-chain.md: NDK r21e, static)
  --adbd, --sepolicy, --android-daemon
                    only for the Fire OS rescue mode (stage0 boots the rooted Fire OS when Linux is missing or
                    failed three times): a userdebug adbd (e.g. from Google's Android 7.1.1 emulator image), your
                    system's /sepolicy patched with boot/sepolicy-dev.rules (magiskpolicy), and the Android build
                    of sendspin-link.  Without them the rescue boots Fire OS without root adb.
  --marker          append androidboot.serialno=SAPPHIREROOT: the USB serial then says the Fire OS mode runs
                    from this image, not the stock boot

Nothing of Amazon's is in this repository: the kernel comes from --stock.  The trailing Amazon kernel-signing
certificate is left out (it names the stock image's hash; the tether-unlocked lk does not check it).

The image format: an Android boot image v0 (page size from the stock header), a MediaTek 512-byte header in front
of the gzip'd cpio ramdisk ("ROOTFS"), the header's ID the SHA-1 AOSP's mkbootimg writes.
"""
import argparse
import hashlib
import struct
import zlib

MTK_MAGIC = bytes.fromhex("88168858")
ID_OFF, ID_LEN = 0x240, 0x20


class BootImage:
    def __init__(self, raw):
        if raw[:8] != b"ANDROID!":
            raise SystemExit("--stock: not an Android boot image")
        (self.ksz, _kaddr, self.rsz, _raddr, ssz, _saddr, _tags, self.page) = struct.unpack("<8I", raw[8:40])
        if ssz:
            raise SystemExit("--stock: a second stage is not handled")
        self.hdr = bytearray(raw[:self.page])
        self.kernel = raw[self.page:self.page + self.ksz]
        ro = self.page + self.pages(self.ksz) * self.page
        self.ramdisk_mtk = raw[ro:ro + 4] == MTK_MAGIC

    def pages(self, n):
        return (n + self.page - 1) // self.page

    def assemble(self, ramdisk_gz):
        blob = (MTK_MAGIC + struct.pack("<I", len(ramdisk_gz)) + b"ROOTFS".ljust(8, b"\0") + bytes(512 - 16)
                + ramdisk_gz) if self.ramdisk_mtk else ramdisk_gz
        h = hashlib.sha1()
        h.update(struct.pack("<3I", self.ksz, len(blob), 0))
        h.update(self.kernel + blob)
        hdr = bytearray(self.hdr)
        struct.pack_into("<I", hdr, 0x10, len(blob))
        hdr[ID_OFF:ID_OFF + ID_LEN] = h.digest() + bytes(ID_LEN - 20)

        def pad(b):
            return b + bytes(self.pages(len(b)) * self.page - len(b))
        return bytes(hdr) + pad(self.kernel) + pad(blob)


def gzip_mem(data):   # as stock: mtime 0, XFL 0, OS 3, deflate level 9
    co = zlib.compressobj(9, zlib.DEFLATED, -15)
    return (b"\x1f\x8b\x08\x00\x00\x00\x00\x00\x00\x03" + co.compress(data) + co.flush()
            + struct.pack("<II", zlib.crc32(data) & 0xFFFFFFFF, len(data) & 0xFFFFFFFF))


def cpio_newc(entries):
    """entries: (name, mode, data or None[, (rdev major, minor)]); a newc archive with its trailer."""
    out, ino = bytearray(), 300000

    def add(name, mode, data, rdev=(0, 0)):
        nonlocal ino
        ino += 1
        nb = name.encode() + b"\0"
        hdr = "070701" + "".join(f"{v:08X}" for v in (ino, mode, 0, 0, 1 if mode & 0o170000 != 0o040000 else 2, 0,
                                                       len(data), 0, 0, rdev[0], rdev[1], len(nb), 0))
        out.extend(hdr.encode() + nb)
        out.extend(b"\0" * (-len(out) % 4))
        out.extend(data)
        out.extend(b"\0" * (-len(out) % 4))

    for e in entries:
        add(e[0], e[1], b"" if e[2] is None else e[2], *e[3:])
    add("TRAILER!!!", 0, b"")
    return bytes(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--stock", required=True)
    ap.add_argument("--init", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--adbd")
    ap.add_argument("--sepolicy")
    ap.add_argument("--android-daemon")
    ap.add_argument("--marker", action="store_true")
    a = ap.parse_args()

    boot = BootImage(open(a.stock, "rb").read())
    entries = [
        ("dev", 0o040755, None),
        # the kernel opens /dev/console as PID 1's stdio only when the ramdisk has it, and bionic's startup reopens
        # closed stdio on /dev/null and crashes when it cannot: without both, stage0 died and the kernel panicked
        ("dev/console", 0o020600, None, (5, 1)), ("dev/null", 0o020666, None, (1, 3)),
        ("proc", 0o040755, None), ("sys", 0o040755, None),
        ("sysroot", 0o040755, None), ("ovl", 0o040755, None),
        ("init", 0o100750, open(a.init, "rb").read()),
    ]
    for name, path, mode in (("adbd", a.adbd, 0o100750), ("sepolicy.dev", a.sepolicy, 0o100644),
                             ("sendspin-link", a.android_daemon, 0o100755)):
        if path:
            entries.append((name, mode, open(path, "rb").read()))
        else:
            print(f"note: no {name}: the Fire OS rescue mode boots without it")
    ramdisk = cpio_newc(entries)
    if a.marker:
        cmd = bytes(boot.hdr[0x40:0x240]).split(b"\0")[0] + b" androidboot.serialno=SAPPHIREROOT"
        if len(cmd) >= 512:
            raise SystemExit("command line too long for the marker")
        boot.hdr[0x40:0x240] = cmd.ljust(512, b"\0")
    img = boot.assemble(gzip_mem(ramdisk))
    if len(img) > 32 * 1024 * 1024 - 4 * 1024 * 1024:
        raise SystemExit(f"{len(img)} bytes: too big for swdl (32 MiB, its last 4 MiB hold stage0's logs)")
    open(a.out, "wb").write(img)
    print(f"wrote {a.out}: {len(img)} bytes, kernel {boot.ksz}, ramdisk {len(ramdisk)} (cpio), page {boot.page}")
    print("  cmdline (from the stock header):", bytes(boot.hdr[0x40:0x240]).split(b"\0")[0].decode())


if __name__ == "__main__":
    main()
