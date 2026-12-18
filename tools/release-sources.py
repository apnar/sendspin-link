#!/usr/bin/env python3
"""release-sources.py: where the source of each third-party binary a release carries is.

    tools/release-sources.py OUT_FILE ROOTFS_TAR INITRAMFS_APK_DIR...

Every Alpine package in the Linux root (its apk database: name, version, origin, license and the aports commit it was
built from) and in the boot image's initramfs (the .apk files kernel/fetch.sh fetched: their .PKGINFO), one line
each, with a link to its build recipe in Alpine's aports at that very commit (the APKBUILD names the upstream source
and the patches; Alpine's distfiles mirror keeps the upstream archives).  Main or community comes from Alpine's
package indexes on its CDN (ALPINE=, the branch: tools/release-assets.sh takes it from linux/build-rootfs.sh); GitLab
itself is only linked to, never fetched (it answers build servers with a bot check).  Python's standard library only.
"""
import gzip
import io
import os
import sys
import tarfile
import urllib.request

TREE = "https://gitlab.alpinelinux.org/alpine/aports/-/tree/{c}/{repo}/{o}"
INDEX = "https://dl-cdn.alpinelinux.org/alpine/v{v}/{repo}/{arch}/APKINDEX.tar.gz"
ORIGINS = {}


def origins(alpine, repo, arch):
    """the origins Alpine's index lists in a repository (main or community) for an architecture"""
    key = (repo, arch)
    if key not in ORIGINS:
        req = urllib.request.Request(INDEX.format(v=alpine, repo=repo, arch=arch),
                                     headers={"User-Agent": "sendspin-link-release-sources"})
        with urllib.request.urlopen(req, timeout=120) as r:
            t = tarfile.open(fileobj=io.BytesIO(r.read()), mode="r:gz")
            idx = t.extractfile("APKINDEX").read().decode()
        ORIGINS[key] = {line[2:] for line in idx.splitlines() if line.startswith("o:")}
    return ORIGINS[key]


def repo_of(origin, arch, alpine):
    """main or community: where Alpine's index has the origin (the aports folder is named the same)"""
    for repo in ("main", "community"):
        if origin in origins(alpine, repo, arch):
            return repo
    raise SystemExit("%s: in neither main nor community of Alpine %s (%s)" % (origin, alpine, arch))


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


def main():
    args = sys.argv[1:]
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
    with open(out, "w") as f:
        f.write("# Alpine packages in this release: where, package, version, license, origin, and its build recipe\n"
                "# (APKBUILD, patches; it names the upstream source) in aports at the commit it was built from\n")
        for where, name, ver, origin, lic, commit in sorted(rows):
            if not commit:
                raise SystemExit("%s %s: no aports commit recorded" % (name, ver))
            repo = repo_of(origin, "armv7" if where == "root" else "aarch64", alpine)
            f.write("\t".join((where, name, ver, lic, origin, TREE.format(c=commit, repo=repo, o=origin))) + "\n")
    print("release-sources: %d packages" % len(rows))


if __name__ == "__main__":
    main()
