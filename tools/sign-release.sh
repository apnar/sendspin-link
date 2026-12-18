#!/bin/sh
# sign-release.sh: signs a published release, offline, with the project's release key (minisign).
#   tools/sign-release.sh TAG SECRET_KEY_FILE
# CI builds and publishes a release (.github/workflows/release.yml) but cannot sign it: the key never leaves the
# maintainer's machine, so someone holding the GitHub account alone cannot ship an update a Link would install.  This
# downloads the release's files, checks every one against its SHA256SUMS and the bundle's version against the tag,
# signs SHA256SUMS with the trusted comment "sendspin-link TAG" (link-update checks both the signature and that
# comment: keys/release.pub), checks the signature, and uploads SHA256SUMS.minisig to the release.
# Needs gh (logged in), minisign.  REPO=owner/name for another repository; FORCE=1 replaces a signature already there.
set -eu
TAG=${1:?TAG}
KEY=${2:?the release key (minisign secret key file)}
REPO=${REPO:-apnar/sendspin-link}
H=$(cd "$(dirname "$0")/.." && pwd)
case "$TAG" in *[!A-Za-z0-9._+-]*) echo "sign-release.sh: an odd tag" >&2; exit 1 ;; esac
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
if gh release view "$TAG" -R "$REPO" --json assets -q '.assets[].name' | grep -qx SHA256SUMS.minisig && [ "${FORCE:-}" != 1 ]; then
    echo "sign-release.sh: $TAG is signed already (FORCE=1 to sign it again)" >&2; exit 1
fi
gh release download "$TAG" -R "$REPO" -D "$W"
cd "$W"
sha256sum -c SHA256SUMS
[ "$(tar -xOf sendspin-link-system.tar version)" = "$TAG" ] ||
    { echo "sign-release.sh: the bundle says $(tar -xOf sendspin-link-system.tar version), not $TAG" >&2; exit 1; }
rm -f SHA256SUMS.minisig
minisign -S -s "$KEY" -m SHA256SUMS -x SHA256SUMS.minisig -t "sendspin-link $TAG"
[ "$(minisign -V -Q -p "$H/keys/release.pub" -m SHA256SUMS -x SHA256SUMS.minisig)" = "sendspin-link $TAG" ] ||
    { echo "sign-release.sh: the signature does not check out against keys/release.pub" >&2; exit 1; }
gh release upload "$TAG" SHA256SUMS.minisig -R "$REPO" ${FORCE:+--clobber}
echo "sign-release.sh: $TAG signed"
