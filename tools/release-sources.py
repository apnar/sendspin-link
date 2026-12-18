#!/usr/bin/env python3
"""release-sources.py: the complete corresponding source of the third-party binaries a release carries.

    tools/release-sources.py OUT_DIR ROOTFS_TAR INITRAMFS_APK_DIR... [--kernel LINUX_TARBALL]

Every Alpine package in the Linux root (its apk database: name, version, origin, license and the aports commit it was
built from) and in the boot image's initramfs (the .apk files kernel/fetch.sh fetched: their .PKGINFO), and for each
origin at its commit:
  - its build recipe from Alpine's aports (the APKBUILD and its patches and files), as GitLab serves that folder at
    that commit;
  - every upstream source the recipe names, downloaded and checked against the recipe's own sha512sums (Alpine's
    distfiles mirror where the upstream address no longer answers).
Written to OUT_DIR: sources.txt (one line a package: where, name, version, origin, license, commit) and sources/
(one folder an origin and commit), and the kernel's tarball when given; the release job tars the folder.  Python's
standard library only; the APKBUILD is read by sh (it is a shell file).
"""
import gzip
import hashlib
import io
import os
import subprocess
import sys
import tarfile
import urllib.request

AL = "https://gitlab.alpinelinux.org/alpine/aports/-/archive/{c}/aports-{c}.tar.gz?path={repo}/{o}"
DISTFILES = "https://distfiles.alpinelinux.org/distfiles/v{v}/{f}"
UA = {"User-Agent": "sendspin-link-release-sources"}


def get(url, timeout=120):
    req = urllib.request.Request(url, headers=UA)
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()


def root_packages(rootfs_tar):
    """(name, version, origin, license, commit) of every package in a root's apk database"""
    with tarfile.open(rootfs_tar) as t:
        db = t.extractfile("./lib/apk/db/installed").read().decode()
    out = []
    for block in db.strip().split("\n\n"):
        f = {line[0]: line[2:] for line in block.splitlines() if len(line) > 2 and line[1] == ":"}
        out.append((f.get("P"), f.get("V"), f.get("o", f.get("P")), f.get("L", ""), f.get("c", "")))
    return out


def apk_info(path):
    """an .apk's .PKGINFO as a dict (an apk is gzip members one after another: signature, control, data)"""
    with gzip.open(path) as g:
        t = tarfile.open(fileobj=io.BytesIO(g.read()), mode="r:", ignore_zeros=True)
        for m in t:
            if m.name == ".PKGINFO":
                info = {}
                for line in t.extractfile(m).read().decode().splitlines():
                    if " = " in line and not line.startswith("#"):
                        k, v = line.split(" = ", 1)
                        info.setdefault(k, v)
                return info
    raise SystemExit("%s: no .PKGINFO" % path)


def recipe(origin, commit, dest):
    """the origin's aports folder at the commit into dest; its repository (main or community)"""
    for repo in ("main", "community"):
        try:
            data = get(AL.format(c=commit, repo=repo, o=origin))
        except OSError:
            continue
        with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as t:
            prefix = "aports-%s-%s-%s/%s/%s/" % (commit, repo, origin, repo, origin)
            members = [m for m in t.getmembers() if m.name.startswith(prefix) and m.isfile()]
            if not any(m.name == prefix + "APKBUILD" for m in members):
                continue
            os.makedirs(dest, exist_ok=True)
            for m in members:
                name = m.name[len(prefix):]
                if "/" in name or name in ("", ".", ".."):
                    continue
                with open(os.path.join(dest, name), "wb") as f:
                    f.write(t.extractfile(m).read())
            return repo
    raise SystemExit("%s at %s: not found in aports main or community" % (origin, commit))


def recipe_sources(folder, carch):
    """the recipe's source list and sha512sums, as abuild reads them (sh sources the APKBUILD)"""
    script = ('. ./APKBUILD > /dev/null 2>&1; printf "%s\\n" "$pkgver"; printf "%s\\n" "$source" | tr -s " \\t" "\\n\\n"; '
              'echo "@@"; printf "%s\\n" "$sha512sums"')
    env = dict(os.environ, CARCH=carch, CHOST=carch + "-alpine-linux-musl", CBUILD="x86_64-alpine-linux-musl",
               CTARGET_ARCH=carch, srcdir="/nonexistent", builddir="/nonexistent")
    out = subprocess.run(["sh", "-c", script], cwd=folder, env=env, capture_output=True, text=True, timeout=60).stdout
    head, _, sums = out.partition("@@\n")
    lines = head.splitlines()
    sources = [s for s in lines[1:] if s.strip()]
    sha = {}
    for line in sums.splitlines():
        parts = line.split()
        if len(parts) == 2:
            sha[parts[1]] = parts[0]
    return sources, sha


def fetch_sources(folder, carch, alpine):
    sources, sha = recipe_sources(folder, carch)
    for s in sources:
        if "::" in s:
            name, url = s.split("::", 1)
        else:
            name, url = os.path.basename(s), s
        if "://" not in url:
            continue                      # a file of the recipe's own, in the folder already
        path = os.path.join(folder, name)
        if os.path.exists(path):
            continue
        data = None
        for u in (url, DISTFILES.format(v=alpine, f=name)):
            try:
                data = get(u, timeout=300)
                break
            except OSError as e:
                print("  %s: %s" % (u, e), file=sys.stderr)
        if data is None:
            raise SystemExit("%s: %s could not be downloaded" % (folder, name))
        want = sha.get(name)
        if want and hashlib.sha512(data).hexdigest() != want:
            raise SystemExit("%s: %s does not match the recipe's sha512" % (folder, name))
        with open(path, "wb") as f:
            f.write(data)


def main():
    args = sys.argv[1:]
    kernel = None
    if "--kernel" in args:
        i = args.index("--kernel")
        kernel = args[i + 1]
        del args[i:i + 2]
    if len(args) < 3:
        raise SystemExit(__doc__)
    out, rootfs, apk_dirs = args[0], args[1], args[2:]
    alpine = os.environ.get("ALPINE", "3.25")
    rows = [("root",) + p for p in root_packages(rootfs)]
    for d in apk_dirs:
        for f in sorted(os.listdir(d)):
            if f.endswith(".apk"):
                i = apk_info(os.path.join(d, f))
                rows.append(("initramfs", i["pkgname"], i["pkgver"], i.get("origin", i["pkgname"]), i.get("license", ""),
                             i.get("commit", "")))
    os.makedirs(os.path.join(out, "sources"), exist_ok=True)
    with open(os.path.join(out, "sources.txt"), "w") as f:
        f.write("# where\tpackage\tversion\torigin\tlicense\taports commit\n")
        for r in sorted(rows):
            f.write("\t".join(r) + "\n")
    done = set()
    for where, name, ver, origin, _lic, commit in sorted(rows):
        if not commit:
            raise SystemExit("%s %s: no aports commit recorded" % (name, ver))
        key = (origin, commit)
        if key in done:
            continue
        done.add(key)
        folder = os.path.join(out, "sources", "%s-%s" % (origin, commit[:12]))
        repo = recipe(origin, commit, folder)
        print("%s (%s/%s at %s)" % (origin, repo, origin, commit[:12]), flush=True)
        fetch_sources(folder, "armv7" if where == "root" else "aarch64", alpine)
    if kernel:
        dst = os.path.join(out, "sources", os.path.basename(kernel))
        with open(kernel, "rb") as a, open(dst, "wb") as b:
            b.write(a.read())
    print("release-sources: %d packages, %d origins%s" % (len(rows), len(done), ", the kernel" if kernel else ""))


if __name__ == "__main__":
    main()
