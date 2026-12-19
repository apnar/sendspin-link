#!/bin/sh
# Builds the Linux rootfs for the Echo Link: Alpine's armv7 minirootfs (sha256-checked), its packages through Alpine's
# own static apk (signature-checked against the minirootfs's keys), our overlay (overlay/), the static sendspin-link
# (build-link/, cmake/toolchain-link.cmake).  Output: linux/out/rootfs.tar (owners kept: build as root).
# Installed on the Link into /data/sendspin-link/system/root-a (a slot's root); the boot image's initramfs (kernel/) switches
# to it.
#
#   linux/build-rootfs.sh
#
# Package versions: every build writes what it installed to linux/out/packages.txt and /etc/sendspin-link/packages in
# the root, and compares it with linux/packages.lock (the versions last released): a difference is printed (Alpine
# keeps only the latest version of each package in a stable branch, so a build cannot always get the locked one).
# LOCK=update writes the lock from this build; LOCK=strict fails on a difference.
#
# No SSH keys in a root: the Link's own (the host keys and authorized_keys) live on userdata, /data/sendspin-link/config/ssh,
# and root's authorized_keys is a link to them there.  Keys are added and removed on the settings page (System: SSH
# keys), or put into that file during the install (docs/install.md).
set -e
H=$(cd "$(dirname "$0")" && pwd)
ALPINE=3.25
MINI=alpine-minirootfs-3.25.0-armv7.tar.gz
MINI_SHA=0bfc1d72e51e9549422457c6af82d9372bf9eb843da3750a81b74af71b05cc8f
APK_STATIC=apk-tools-static-3.0.12-r0.apk
# ssl_client and ca-certificates-bundle: busybox wget's HTTPS with the certificate checked (link-update's downloads)
PACKAGES="dropbear dropbear-scp alsa-utils wpa_supplicant iw wireless-regdb ssl_client ca-certificates-bundle dnsmasq minisign"
D="$H"/dl R="$H"/rootfs O="$H"/out
mkdir -p "$D" "$O"
[ -f "$D"/"$MINI" ] || curl -fsSL -o "$D"/"$MINI" https://dl-cdn.alpinelinux.org/alpine/v$ALPINE/releases/armv7/"$MINI"
echo "$MINI_SHA  $D/$MINI" | sha256sum -c -
if [ ! -x "$D"/apk-static/sbin/apk.static ]; then
    U=https://dl-cdn.alpinelinux.org/alpine/v$ALPINE/main/x86_64
    # Alpine replaces a package file when it rebuilds it (-r1, -r2...), so the pinned name can vanish: then the
    # branch's current apk-tools-static is taken.  Either way its signature is checked against Alpine's key below
    if ! curl -fsSL -o "$D"/"$APK_STATIC" "$U"/"$APK_STATIC"; then
        cur=$(curl -fsSL "$U"/ | grep -o 'apk-tools-static-[0-9][^"<>]*\.apk' | sort -uV | tail -1)
        [ -n "$cur" ] || { echo "build-rootfs: $APK_STATIC gone, and no apk-tools-static in $U" >&2; exit 1; }
        echo "build-rootfs: $APK_STATIC gone from the mirror: $cur instead (update APK_STATIC)" >&2
        curl -fsSL -o "$D"/"$APK_STATIC" "$U"/"$cur"
    fi
    mkdir -p "$D"/apk-static && tar -xzf "$D"/"$APK_STATIC" -C "$D"/apk-static 2>/dev/null
fi
rm -rf "$R" && mkdir -p "$R" && tar -xzf "$D"/"$MINI" -C "$R"
K="$R"/usr/share/apk/keys/alpine-devel@lists.alpinelinux.org-6165ee59.rsa.pub
openssl dgst -sha256 -verify "$K" -signature "$D"/apk-static/sbin/apk.static.SIGN.RSA.sha256.alpine-devel@lists.alpinelinux.org-6165ee59.rsa.pub \
    "$D"/apk-static/sbin/apk.static
printf 'https://dl-cdn.alpinelinux.org/alpine/v%s/main\nhttps://dl-cdn.alpinelinux.org/alpine/v%s/community\n' "$ALPINE" "$ALPINE" > "$R"/etc/apk/repositories
# --no-scripts: they would run armv7 binaries here.  The one script that matters is dnsmasq's pre-install, which
# makes the user it drops to (the setup access point's DNS): made below as it would (system user and group, no home,
# no shell)
# shellcheck disable=SC2086  # PACKAGES: a list
"$D"/apk-static/sbin/apk.static --root "$R" --arch armv7 --keys-dir "$R"/etc/apk/keys --no-scripts --update-cache add $PACKAGES
grep -q '^dnsmasq:' "$R"/etc/group || echo 'dnsmasq:x:102:dnsmasq' >> "$R"/etc/group
grep -q '^dnsmasq:' "$R"/etc/passwd || echo 'dnsmasq:x:101:102:dnsmasq:/dev/null:/sbin/nologin' >> "$R"/etc/passwd
grep -q '^dnsmasq:' "$R"/etc/shadow || echo 'dnsmasq:!::0:::::' >> "$R"/etc/shadow
# what was installed, name-version a line, sorted
awk '/^P:/{p=substr($0,3)} /^V:/{print p"-"substr($0,3)}' "$R"/lib/apk/db/installed | LC_ALL=C sort > "$O"/packages.txt
if [ "${LOCK:-}" = update ]; then
    cp "$O"/packages.txt "$H"/packages.lock
    echo "linux/packages.lock written"
elif [ -f "$H"/packages.lock ] && ! diff -u "$H"/packages.lock "$O"/packages.txt; then
    echo "the packages differ from linux/packages.lock (above)" >&2
    [ "${LOCK:-}" = strict ] && exit 1
fi
# --remove-destination: replaces busybox symlinks (a file of ours in their place) instead of writing through them;
# --no-preserve=ownership: root's, not the checkout's owner (a CI runner's uid 1001 otherwise, the root folder too)
cp -a --no-preserve=ownership --remove-destination "$H"/overlay/. "$R"/
# and the modes its own, not the checkout's (a clone made under umask 077 would give / and /etc 0700, which dnsmasq's
# own user could not enter): folders 755, files 755 if git has them executable, 644 otherwise
(cd "$H"/overlay && find . -type d -print0) | (cd "$R" && xargs -0 -r chmod 755)
(cd "$H"/overlay && find . -type f -perm -u+x -print0) | (cd "$R" && xargs -0 -r chmod 755)
(cd "$H"/overlay && find . -type f ! -perm -u+x -print0) | (cd "$R" && xargs -0 -r chmod 644)
install -D -m 644 "$O"/packages.txt "$R"/etc/sendspin-link/packages
# the project's release keys (keys/: one in use, one kept cold): link-update checks a downloaded release's signature
# with them
install -d -m 755 "$R"/etc/sendspin-link/keys
install -m 644 "$H"/../keys/*.pub "$R"/etc/sendspin-link/keys/
# this project's licenses and its list of third-party components with them, beside Alpine's packages' own
install -d -m 755 "$R"/usr/share/licenses/sendspin-link
install -m 644 "$H"/../LICENSE "$H"/../THIRD-PARTY.md "$R"/usr/share/licenses/sendspin-link/
install -m 644 "$H"/../kernel/COPYING "$R"/usr/share/licenses/sendspin-link/COPYING.kernel
install -m 644 "$H"/../sendspin-cpp/LICENSE "$R"/usr/share/licenses/sendspin-link/LICENSE.sendspin-cpp
install -d -m 700 "$R"/root/.ssh
ln -sfn /data/sendspin-link/config/ssh/authorized_keys "$R"/root/.ssh/authorized_keys
install -m 755 "$H"/../build-link/sendspin-link.stripped "$R"/usr/local/bin/sendspin-link
mkdir -p "$R"/data "$R"/run "$R"/tmp
# everything in the root is root's (a build machine's user would otherwise come along), shadow's group apart
bad=$(find "$R" ! \( -uid 0 -gid 0 \) ! \( -path "$R"/etc/shadow -uid 0 -gid 42 \) -print)
if [ -n "$bad" ]; then
    printf '%s\n' "$bad" | head | while IFS= read -r f; do ls -lnd "$f" >&2 || true; done
    echo "files above are not root's ($(printf '%s\n' "$bad" | wc -l) in all)" >&2
    exit 1
fi
tar --numeric-owner -C "$R" -cf "$O"/rootfs.tar .
ls -la "$O"/rootfs.tar
