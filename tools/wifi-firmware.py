#!/usr/bin/env python3
"""The Echo Link's Wi-Fi firmware from Amazon's own update file, for a Link whose system partition cannot be read
(or to have the files before it is set up).

On the Link, link-net copies the MT7668 firmware once from Fire OS's system partition.  The same files are in every
Fire OS update for the Link: an A/B OTA (a signed zip around payload.bin).  This reads a full OTA, rebuilds the
system partition from its payload (every hash checked: the payload's against the OTA's payload_properties.txt, each
operation's data, the partition's result) and copies the Wi-Fi files out of it with debugfs (e2fsprogs).

    wifi-firmware.py update-kindle-sapphire-<build>.bin OUTDIR

then on the Link (SSH, or the USB gadget's 10.217.46.2):

    mkdir -p /data/sendspin-link/system/wifi/firmware
    scp -O OUTDIR/* root@<link>:/data/sendspin-link/system/wifi/firmware/

Needs Python 3.8+ and debugfs; nothing else (no protobuf module: the few fields used are read by hand).  The
system image is written to a temporary file (about 1 GiB, sparse) and deleted.  Only full OTAs: an incremental one
names a source build and needs that build's partition, and is refused.
"""
import base64
import bz2
import hashlib
import lzma
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

# what link-net copies from /system/vendor/firmware (linux/overlay/usr/local/bin/link-net, wifi_files)
WANT = ("7668", "76x8")
WANT_EXACT = ("wifi.cfg",)
FW_DIR = "/system/vendor/firmware"


# ---- protobuf's wire format, as much as update_metadata.proto's few fields need
def fields(b):
    """(field number, wire type, value) of each field in b: ints for varints and fixed, bytes for lengths"""
    i, n = 0, len(b)
    while i < n:
        key, i = varint(b, i)
        f, wt = key >> 3, key & 7
        if wt == 0:
            v, i = varint(b, i)
        elif wt == 1:
            v, i = struct.unpack_from("<Q", b, i)[0], i + 8
        elif wt == 2:
            ln, i = varint(b, i)
            v, i = b[i:i + ln], i + ln
        elif wt == 5:
            v, i = struct.unpack_from("<I", b, i)[0], i + 4
        else:
            raise ValueError(f"protobuf wire type {wt}")
        yield f, wt, v


def varint(b, i):
    v = sh = 0
    while True:
        c = b[i]
        i += 1
        v |= (c & 0x7F) << sh
        if not c & 0x80:
            return v, i
        sh += 7


def one(b, num, default=None):
    for f, _, v in fields(b):
        if f == num:
            return v
    return default


def many(b, num):
    return [v for f, _, v in fields(b) if f == num]


# DeltaArchiveManifest: block_size 3, partitions 13.  PartitionUpdate: partition_name 1, old_partition_info 6,
# new_partition_info 7 (size 1, hash 2), operations 8.  InstallOperation: type 1, data_offset 2, data_length 3,
# src_extents 4, dst_extents 6 (Extent: start_block 1, num_blocks 2), data_sha256_hash 8.
REPLACE, REPLACE_BZ, ZERO, DISCARD, REPLACE_XZ = 0, 1, 6, 7, 8


def die(msg):
    sys.exit(f"wifi-firmware: {msg}")


def system_image(ota, out):
    z = zipfile.ZipFile(ota)
    names = z.namelist()
    if "payload.bin" not in names:
        die(f"{ota}: no payload.bin: not an A/B OTA")
    meta = z.read("META-INF/com/android/metadata").decode(errors="replace") if \
        "META-INF/com/android/metadata" in names else ""
    if "pre-build=" in meta or "pre-build-incremental=" in meta:
        die(f"{ota}: an incremental OTA (it names a source build); a full one is needed")
    if "pre-device=sapphire" not in meta:
        print("wifi-firmware: warning: the OTA does not name the Echo Link (pre-device=sapphire)", file=sys.stderr)
    props = dict(l.split("=", 1) for l in z.read("payload_properties.txt").decode().split() if "=" in l)
    want_hash = base64.b64decode(props["FILE_HASH"])

    info = z.getinfo("payload.bin")
    if info.compress_type != zipfile.ZIP_STORED:
        die("payload.bin is compressed in the zip; not an OTA as Amazon makes them")
    h = hashlib.sha256()
    with z.open("payload.bin") as p:
        while True:
            c = p.read(1 << 20)
            if not c:
                break
            h.update(c)
    if h.digest() != want_hash:
        die("payload.bin's SHA-256 is not the one in payload_properties.txt: a damaged download")

    p = z.open("payload.bin")
    hdr = p.read(24)
    if hdr[:4] != b"CrAU":
        die("payload.bin: no CrAU header")
    version, msize = struct.unpack(">QQ", hdr[4:20])
    if version != 2:
        die(f"payload version {version}, only 2 is known")
    sigsize = struct.unpack(">I", hdr[20:24])[0]
    manifest = p.read(msize)
    p.read(sigsize)
    data_start = 24 + msize + sigsize
    block = one(manifest, 3, 4096)

    system = None
    for part in many(manifest, 13):
        if one(part, 1) == b"system":
            system = part
    if system is None:
        die("the payload has no system partition")
    if one(system, 6) is not None:
        die("the system partition is a delta (old_partition_info): an incremental OTA")
    npi = one(system, 7)
    size, phash = one(npi, 1), one(npi, 2)

    with open(out, "wb") as img:
        img.truncate(size)
        for op in many(system, 8):
            t = one(op, 1, 0)
            dst = [(one(e, 1, 0), one(e, 2, 0)) for e in many(op, 6)]
            if t in (ZERO, DISCARD):
                continue                    # the sparse file reads as zeros there
            if t not in (REPLACE, REPLACE_BZ, REPLACE_XZ):
                die(f"operation type {t} in a full OTA: not handled")
            off, ln = one(op, 2, 0), one(op, 3, 0)
            p.seek(data_start + off)
            blob = p.read(ln)
            dh = one(op, 8)
            if dh is not None and hashlib.sha256(blob).digest() != dh:
                die("an operation's data does not match its SHA-256")
            data = blob if t == REPLACE else bz2.decompress(blob) if t == REPLACE_BZ else lzma.decompress(blob)
            pos = 0
            for start, num in dst:
                n = num * block
                img.seek(start * block)
                img.write(data[pos:pos + n])
                pos += n
    h = hashlib.sha256()
    with open(out, "rb") as img:
        left = size
        while left:
            c = img.read(min(1 << 20, left))
            h.update(c)
            left -= len(c)
    if phash and h.digest() != phash:
        die("the rebuilt system partition does not match its SHA-256")
    return size


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    ota, outdir = sys.argv[1], sys.argv[2]
    if not shutil.which("debugfs"):
        die("needs debugfs (e2fsprogs)")
    os.makedirs(outdir, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="sl-wifi-fw-") as tmp:
        img = os.path.join(tmp, "system.img")
        size = system_image(ota, img)
        print(f"system partition rebuilt and checked ({size >> 20} MiB)")
        ls = subprocess.run(["debugfs", "-R", f"ls -p {FW_DIR}", img], capture_output=True, text=True)
        names = [l.split("/")[5] for l in ls.stdout.splitlines() if l.count("/") >= 6 and l.split("/")[5]]
        pick = sorted(n for n in names if any(w in n for w in WANT) or n in WANT_EXACT)
        if "WIFI_RAM_CODE_MT7668.bin" not in pick:
            die(f"no WIFI_RAM_CODE_MT7668.bin in {FW_DIR} of this firmware")
        for n in pick:
            r = subprocess.run(["debugfs", "-R", f"dump {FW_DIR}/{n} {os.path.join(outdir, n)}", img],
                               capture_output=True, text=True)
            if r.returncode or not os.path.exists(os.path.join(outdir, n)):
                die(f"debugfs could not copy {n}: {r.stderr.strip()}")
        with open(os.path.join(outdir, "from"), "w") as f:
            f.write(f"ota {os.path.basename(ota)}\n")
    for n in pick:
        print(f"  {n}  {os.path.getsize(os.path.join(outdir, n))} bytes")
    print("Copy them to the Link's /data/sendspin-link/system/wifi/firmware/ (see this script's head).")


if __name__ == "__main__":
    main()
