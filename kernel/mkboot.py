#!/usr/bin/env python3
"""Echo Link mainline boot image for the boot_a/boot_b partitions.

  mkboot.py --image Image.gz --dtb link.dtb --ramdisk-empty --out OUT.img [--stock BOOT.img] [--cmdline "..."]
  mkboot.py --image Image.gz --dtb link.dtb --initramfs DIR --busybox BUSYBOX --out OUT.img   (the initramfs as the
                                                                    image's ramdisk, as before the kernel carried it)
  mkboot.py --initramfs DIR --busybox BUSYBOX --cpio-out OUT.cpio   (the initramfs alone, for the kernel to embed)

The header: every Link's stock boot image has the same fields (page size 2048; ramdisk, second stage and tags at
0x44000000, 0x40f00000, 0x4e000000; no name, no extra command line; a MediaTek 512-byte "KERNEL" header that is its
size and 0xff after the name), so mkboot.py makes it itself; --stock takes it from a dump of boot_a or boot_b
instead.  The OS version field is the August 2024 build's (lk does not check it on an unlocked Link).

The layout lk wants (from its code, docs/boot-chain.md): an Android boot image v0 with the stock page size; the
kernel is a MediaTek 512-byte header ("KERNEL") in front of the gzip'd Image with the DTB appended (lk loads it at
0x45000000, looks for the DTB in its last 1 MiB, picks it by compatible); a 64-bit kernel is decompressed to the
header's kernel_addr, which lk wants 512 KiB aligned and which a modern arm64 kernel wants 2 MiB aligned:
0x40200000 (at most 28 MiB, lk itself sits at 0x41e00000).  The ramdisk is a gzip'd newc cpio of DIR (plus
/dev/console, /dev/null and busybox at /bin/busybox), with a MediaTek "ROOTFS" header only if the stock image has one
(the Link's does not).

The kernel carries the initramfs itself (kernel/mkfull.sh: --cpio-out, CONFIG_INITRAMFS_SOURCE) and the image's
ramdisk is empty (--ramdisk-empty): lk boots boot_a/boot_b in its normal mode, which hands the kernel no ramdisk
(docs/boot-chain.md).

lk copies the header's command line through a 200-byte buffer and puts its own console= and earlycon= in front:
the last console= here is the preferred one (/dev/console), the others replay the log buffer."""
import argparse, hashlib, os, stat, struct, zlib

MTK_MAGIC = bytes.fromhex("88168858")
PAGE, RADDR, SADDR, TAGS, OS_VERSION = 2048, 0x44000000, 0x40f00000, 0x4e000000, 0x0E041185


def stock_header():
    """A stock image's first two pages as every Link's has them: the boot header and an empty MediaTek kernel."""
    hdr = bytearray(PAGE)
    hdr[0:8] = b"ANDROID!"
    struct.pack_into("<8I", hdr, 8, 512, 0x40080000, 0, RADDR, 0, SADDR, TAGS, PAGE)
    struct.pack_into("<2I", hdr, 40, 0, OS_VERSION)
    kern = bytearray(b"\xff" * PAGE)
    kern[0:4] = MTK_MAGIC
    kern[4:8] = struct.pack("<I", 0)
    kern[8:40] = b"KERNEL".ljust(32, b"\0")
    return bytes(hdr) + bytes(kern)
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


KADDR = 0x40200000


def mtk_header(name, payload, template=None):
    h = bytearray(template[:512]) if template else bytearray(b"\xff" * 512)
    h[0:4] = MTK_MAGIC
    h[4:8] = struct.pack("<I", len(payload))
    h[8:40] = name.encode().ljust(32, b"\0")
    return bytes(h) + payload


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stock")
    ap.add_argument("--image")
    ap.add_argument("--dtb")
    ap.add_argument("--initramfs")
    ap.add_argument("--busybox")
    ap.add_argument("--out")
    ap.add_argument("--cpio-out", help="write the initramfs as an uncompressed newc cpio and stop")
    ap.add_argument("--ramdisk-empty", action="store_true", help="the image's ramdisk an empty archive")
    ap.add_argument("--cmdline", default="console=ttyGS0 console=ttyS0,921600 clk_ignore_unused pd_ignore_unused "
                    "loglevel=7")
    a = ap.parse_args()
    if (a.cpio_out or not a.ramdisk_empty) and not (a.initramfs and a.busybox):
        ap.error("--initramfs and --busybox are needed for a ramdisk or --cpio-out")
    if not a.cpio_out and not (a.image and a.dtb and a.out):
        ap.error("--image, --dtb and --out are needed for an image")
    if a.cpio_out:
        ramdisk = cpio_newc(initramfs_entries(a.initramfs, a.busybox))
        open(a.cpio_out, "wb").write(ramdisk)
        print(f"wrote {a.cpio_out}: {len(ramdisk)} bytes")
        return

    boot = BootImage(open(a.stock, "rb").read() if a.stock else stock_header())
    stock_kernel = boot.kernel
    if stock_kernel[:4] != MTK_MAGIC:
        raise SystemExit("stock kernel has no MediaTek header")
    payload = open(a.image, "rb").read() + open(a.dtb, "rb").read()
    if len(payload) > 0x1000000 - 512:
        raise SystemExit("kernel + dtb over lk's 16 MiB")
    boot.kernel = mtk_header("KERNEL", payload, stock_kernel)
    boot.ksz = len(boot.kernel)
    struct.pack_into("<I", boot.hdr, 8, boot.ksz)
    struct.pack_into("<I", boot.hdr, 12, KADDR)
    cmd = a.cmdline.encode()
    if len(cmd) >= 200:
        raise SystemExit(f"cmdline {len(cmd)} chars: lk keeps 199")
    boot.hdr[0x40:0x240] = cmd.ljust(512, b"\0")

    ramdisk = cpio_newc([] if a.ramdisk_empty else initramfs_entries(a.initramfs, a.busybox))
    img = boot.assemble(gzip_mem(ramdisk))
    if len(img) > 16 * 1024 * 1024:
        raise SystemExit(f"{len(img)} bytes: over 16 MiB (boot_a and boot_b hold 16 MiB)")
    open(a.out, "wb").write(img)
    print(f"wrote {a.out}: {len(img)} bytes; kernel {boot.ksz} at {KADDR:#x}, ramdisk cpio {len(ramdisk)}")
    print("  cmdline:", cmd.decode())


def initramfs_entries(initramfs, busybox):
    entries = [("dev", 0o040755, None), ("dev/console", 0o020600, None, (5, 1)), ("dev/null", 0o020666, None, (1, 3)),
               ("bin", 0o040755, None), ("bin/busybox", 0o100755, open(busybox, "rb").read())]
    root = initramfs.rstrip("/")
    for d, dirs, files in sorted(os.walk(root)):
        rel = os.path.relpath(d, root)
        for n in sorted(dirs):
            p = os.path.normpath(os.path.join(rel, n))
            if p not in ("dev", "bin"):
                entries.append((p, 0o040755, None))
        for n in sorted(files):
            p = os.path.normpath(os.path.join(rel, n))
            mode = os.stat(os.path.join(d, n)).st_mode
            entries.append((p, 0o100000 | (0o755 if mode & stat.S_IXUSR else 0o644), open(os.path.join(d, n), "rb").read()))
    return entries


if __name__ == "__main__":
    main()
