#!/bin/sh
# sign-release.sh: signs a release CI has built, offline, with a release key, and publishes it.
#   tools/sign-release.sh [--repo OWNER/NAME] TAG SECRET_KEY_FILE
# CI (.github/workflows/release.yml) builds each tag into a *draft* release: no Link sees it.  Test it first (its
# bundle uploaded on a Link's settings page needs no signature: docs/releasing.md), then this:
#   - checks that GitHub's TAG is the commit your own clone has for it (a tag moved on GitHub is not signed);
#   - downloads every file, checks each strictly against SHA256SUMS (no file outside it, the bundle's line in it), the
#     bundle's version against TAG, and that the bundle's root carries minisign and exactly this repository's keys
#     (so the Links that install it can check the next one);
#   - signs SHA256SUMS with the trusted comment "sendspin-link TAG" (what link-update requires), checks the signature
#     against keys/, uploads SHA256SUMS.minisig, and publishes the draft (a pre-release stays one).
# A release signed already: its signature is checked, and a valid one is left as it is; one that no longer checks out
# means the files changed after signing: it stops (FORCE=1 signs the files as they are now).
# The release key signs this project's releases only: a test fork's take a key of their own.  Needs gh (logged in),
# git, minisign.
set -eu
REPO=apnar/sendspin-link
[ "${1:-}" != --repo ] || { REPO=${2:?--repo OWNER/NAME}; shift 2; }
TAG=${1:?TAG}
KEY=${2:?the release key (minisign secret key file)}
H=$(cd "$(dirname "$0")/.." && pwd)
case "$TAG" in *[!A-Za-z0-9._+-]*) echo "sign-release.sh: an odd tag" >&2; exit 1 ;; esac
case "$KEY" in /*) ;; *) KEY=$PWD/$KEY ;; esac
[ -f "$KEY" ] || { echo "sign-release.sh: no key file $KEY" >&2; exit 1; }
die() { echo "sign-release.sh: $*" >&2; exit 1; }

local_commit=$(git -C "$H" rev-parse -q --verify "refs/tags/$TAG^{commit}") || die "no tag $TAG in this clone"
remote_commit=$(gh api "repos/$REPO/commits/$TAG" -q .sha) || die "GitHub has no $TAG in $REPO"
[ "$remote_commit" = "$local_commit" ] || die "$TAG is $remote_commit on GitHub, $local_commit here: not signed"
echo "sign-release.sh: $TAG of $REPO at $local_commit"

W=$(mktemp -d "${TMPDIR:-/var/tmp}/sign-release.XXXXXX"); trap 'rm -rf "$W"' EXIT
gh release download "$TAG" -R "$REPO" -D "$W"
cd "$W"
sha256sum -c --strict SHA256SUMS
for f in *; do
    case "$f" in SHA256SUMS | SHA256SUMS.minisig | *.sha256) continue ;; esac
    grep -q "  $f\$" SHA256SUMS || die "$f is in the release but not in SHA256SUMS"
done
grep -q '^[0-9a-f]\{64\}  sendspin-link-system.tar$' SHA256SUMS || die "SHA256SUMS has no line for the bundle"
[ "$(tar -xOf sendspin-link-system.tar version)" = "$TAG" ] ||
    die "the bundle says $(tar -xOf sendspin-link-system.tar version), not $TAG"
tar -xOf sendspin-link-system.tar rootfs.tar.gz | tar -tzf - ./usr/bin/minisign > /dev/null ||
    die "the bundle's root has no minisign: its Links could not check the next release"
for k in "$H"/keys/*.pub; do
    tar -xOf sendspin-link-system.tar rootfs.tar.gz | tar -xzOf - "./etc/sendspin-link/keys/${k##*/}" | cmp -s - "$k" ||
        die "the bundle's root does not carry keys/${k##*/} as it is here"
done
# the trusted comment by one of keys/ over SHA256SUMS, or nothing
check() {
    for k in "$H"/keys/*.pub; do
        t=$(minisign -V -H -Q -p "$k" -m SHA256SUMS -x SHA256SUMS.minisig 2> /dev/null) && { echo "$t"; return 0; }
    done
    return 1
}
if [ -f SHA256SUMS.minisig ]; then
    if [ "$(check || true)" = "sendspin-link $TAG" ]; then
        echo "sign-release.sh: $TAG is signed already, and the signature checks out"
    elif [ "${FORCE:-}" != 1 ]; then
        die "$TAG has a signature that no longer checks out: its files changed after it was signed (FORCE=1 signs them as they are now)"
    else
        rm -f SHA256SUMS.minisig
    fi
fi
if [ ! -f SHA256SUMS.minisig ]; then
    minisign -S -s "$KEY" -m SHA256SUMS -x SHA256SUMS.minisig -t "sendspin-link $TAG"
    [ "$(check || true)" = "sendspin-link $TAG" ] || die "the signature does not check out against keys/"
    if [ "${FORCE:-}" = 1 ]; then gh release upload "$TAG" SHA256SUMS.minisig -R "$REPO" --clobber
    else gh release upload "$TAG" SHA256SUMS.minisig -R "$REPO"; fi
fi
gh release edit "$TAG" -R "$REPO" --draft=false > /dev/null
echo "sign-release.sh: $TAG signed and published"
