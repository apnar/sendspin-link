#!/bin/sh
# sign-release.sh: a release CI has built, fetched for testing, then signed offline and published.
#   tools/sign-release.sh [--repo OWNER/NAME] get TAG             the draft into ./release-TAG/, checked
#   tools/sign-release.sh [--repo OWNER/NAME] sign TAG KEY_FILE   signs what ./release-TAG/ holds, and publishes it
# CI (.github/workflows/release.yml) builds each tag into a *draft* release: no Link sees it.  `get` downloads it and
# checks it; test that folder's bundle on a Link (an upload needs no signature: docs/releasing.md); then `sign` signs
# that very folder's SHA256SUMS, and only if GitHub still serves those same files: what is signed is what was tested.
# The checks, at both steps:
#   - GitHub's TAG is the commit your clone has for it (git ls-remote: refs/tags only, so a branch of the same name
#     cannot stand in);
#   - every file is in SHA256SUMS and matches it (strictly), the bundle has its line, the bundle's version is TAG;
#   - the bundle's root carries minisign and exactly the keys in keys/ as the tag has them;
#   - who uploaded each file, shown (CI uploads as github-actions[bot]).
# The signature: the trusted comment "sendspin-link TAG" (what link-update requires), checked against keys/; then
# SHA256SUMS.minisig uploaded and the draft published (a pre-release stays one).  A signature already there is
# checked: valid, left as it is; not valid, it stops (FORCE=1 signs anew).  The release keys sign this project's
# releases only: a fork takes keys of its own.  Needs gh (logged in), git, minisign.
set -eu
REPO=apnar/sendspin-link
[ "${1:-}" != --repo ] || { REPO=${2:?--repo OWNER/NAME}; shift 2; }
CMD=${1:?get or sign}
TAG=${2:?TAG}
H=$(cd "$(dirname "$0")/.." && pwd)
die() { echo "sign-release.sh: $*" >&2; exit 1; }
case "$TAG" in *[!A-Za-z0-9._+-]* | -*) die "an odd tag" ;; esac
D=$PWD/release-$TAG

# the checks on a folder of the release's files
check_dir() {
    (cd "$1" && sha256sum -c --strict --quiet SHA256SUMS) || die "$1: the files do not match SHA256SUMS"
    for f in "$1"/*; do
        n=${f##*/}
        case "$n" in SHA256SUMS | SHA256SUMS.minisig) continue ;; esac
        awk -v n="$n" '$2 == n { found = 1 } END { exit !found }' "$1/SHA256SUMS" || die "$n is in the release but not in SHA256SUMS"
    done
    grep -q '^[0-9a-f]\{64\}  sendspin-link-system.tar$' "$1/SHA256SUMS" || die "SHA256SUMS has no line for the bundle"
    v=$(tar -xOf "$1/sendspin-link-system.tar" version)
    [ "$v" = "$TAG" ] || die "the bundle says $v, not $TAG"
    tar -xOf "$1/sendspin-link-system.tar" rootfs.tar.gz | tar -tzf - ./usr/bin/minisign > /dev/null ||
        die "the bundle's root has no minisign: its Links could not check the next release"
    want=$(git -C "$H" ls-tree --name-only "$TAG" keys/ | sed 's|^keys/||' | grep '\.pub$' | sort)
    have=$(tar -xOf "$1/sendspin-link-system.tar" rootfs.tar.gz | tar -tzf - | sed -n 's|^\./etc/sendspin-link/keys/\(.*\.pub\)$|\1|p' | sort)
    { [ -n "$want" ] && [ "$want" = "$have" ]; } || die "the bundle's root has the keys '$have', the tag has '$want'"
    for k in $want; do
        tar -xOf "$1/sendspin-link-system.tar" rootfs.tar.gz | tar -xzOf - "./etc/sendspin-link/keys/$k" > "$1/.root.pub"
        git -C "$H" show "$TAG:keys/$k" > "$1/.tag.pub"
        cmp -s "$1/.root.pub" "$1/.tag.pub" || { rm -f "$1/.root.pub" "$1/.tag.pub"; die "the bundle's root has another keys/$k than the tag"; }
        rm -f "$1/.root.pub" "$1/.tag.pub"
    done
}
# the tag on GitHub against this clone's
check_tag() {
    local_commit=$(git -C "$H" rev-parse -q --verify "refs/tags/$TAG^{commit}") || die "no tag $TAG in this clone"
    remote=$(git ls-remote "https://github.com/$REPO" "refs/tags/$TAG" "refs/tags/$TAG^{}")
    remote_commit=$(printf '%s\n' "$remote" | awk '$2 ~ /\^\{\}$/ { print $1 }' | head -n 1)
    [ -n "$remote_commit" ] || remote_commit=$(printf '%s\n' "$remote" | awk '{ print $1; exit }')
    [ -n "$remote_commit" ] || die "GitHub has no tag $TAG in $REPO"
    [ "$remote_commit" = "$local_commit" ] || die "$TAG is $remote_commit on GitHub, $local_commit here"
    echo "sign-release.sh: $TAG of $REPO at $local_commit"
}
uploaders() {
    api=$(gh release view "$TAG" -R "$REPO" --json apiUrl -q .apiUrl)
    echo "sign-release.sh: the release's files, uploaded by:"
    gh api "$api" -q '.assets[] | "  \(.name)  \(.uploader.login)  \(.updated_at)"'
}
# the trusted comment of DIR's signature by one of the tag's keys, or nothing
signed_comment() {
    for k in $(git -C "$H" ls-tree --name-only "$TAG" keys/ | grep '\.pub$'); do
        git -C "$H" show "$TAG:$k" > "$1/.key.pub"
        t=$(minisign -V -H -Q -p "$1/.key.pub" -m "$1/SHA256SUMS" -x "$1/SHA256SUMS.minisig" 2> /dev/null) &&
            { rm -f "$1/.key.pub"; echo "$t"; return 0; }
    done
    rm -f "$1/.key.pub"
    return 1
}

case "$CMD" in
get)
    check_tag
    [ ! -e "$D" ] || die "$D is there already (remove it to fetch again)"
    mkdir -p "$D"
    gh release download "$TAG" -R "$REPO" -D "$D"
    uploaders
    check_dir "$D"
    echo "sign-release.sh: $D is checked: test its sendspin-link-system.tar on a Link, then: $0 sign $TAG <key>" ;;
sign)
    KEY=${3:?the release key (minisign secret key file)}
    case "$KEY" in /*) ;; *) KEY=$PWD/$KEY ;; esac
    [ -f "$KEY" ] || die "no key file $KEY"
    [ -d "$D" ] || die "no $D: run '$0 get $TAG' and test it first"
    check_tag
    W=$(mktemp -d "${TMPDIR:-/var/tmp}/sign-release.XXXXXX"); trap 'rm -rf "$W"' EXIT
    gh release download "$TAG" -R "$REPO" -D "$W"
    uploaders
    # GitHub must still serve exactly the files that were tested (a signature already there aside)
    for f in "$W"/* "$D"/*; do
        n=${f##*/}
        [ "$n" = SHA256SUMS.minisig ] && continue
        cmp -s "$W/$n" "$D/$n" || die "$n differs between GitHub and the tested $D: not signed"
    done
    check_dir "$D"
    if [ -f "$W/SHA256SUMS.minisig" ]; then
        cp "$W/SHA256SUMS.minisig" "$D/"
        if [ "$(signed_comment "$D" || true)" = "sendspin-link $TAG" ]; then
            echo "sign-release.sh: $TAG is signed already, and the signature checks out"
        elif [ "${FORCE:-}" = 1 ]; then
            rm -f "$D/SHA256SUMS.minisig"
        else
            die "$TAG has a signature that does not check out: its files changed after it was signed (FORCE=1 signs anew)"
        fi
    fi
    if [ ! -f "$D/SHA256SUMS.minisig" ]; then
        minisign -S -s "$KEY" -m "$D/SHA256SUMS" -x "$D/SHA256SUMS.minisig" -t "sendspin-link $TAG"
        [ "$(signed_comment "$D" || true)" = "sendspin-link $TAG" ] || die "the signature does not check out against the tag's keys/"
        if [ "${FORCE:-}" = 1 ]; then gh release upload "$TAG" "$D/SHA256SUMS.minisig" -R "$REPO" --clobber
        else gh release upload "$TAG" "$D/SHA256SUMS.minisig" -R "$REPO"; fi
    fi
    case "$TAG" in
    *-*) gh release edit "$TAG" -R "$REPO" --draft=false > /dev/null ;;
    *) gh release edit "$TAG" -R "$REPO" --draft=false --latest > /dev/null   # what a Link's update check asks for
       latest=$(gh api "repos/$REPO/releases/latest" -q .tag_name)
       [ "$latest" = "$TAG" ] || die "published, but GitHub's latest release is $latest, not $TAG" ;;
    esac
    echo "sign-release.sh: $TAG signed and published" ;;
*) die "get or sign" ;;
esac
