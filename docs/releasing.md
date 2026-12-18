# Releasing

How a release is made. CI builds and publishes it; the maintainer signs it offline; only then do Links install it.

## The release key

The project's release key is a [minisign](https://jedisct1.github.io/minisign/) key. Its public half is
`keys/release.pub` (key ID `207B12FE452256F8`): `linux/build-rootfs.sh` puts it into every root as
`/etc/sendspin-link/release.pub`, and `link-update` checks a downloaded release against it. Its secret half stays on
the maintainer's machine, never in this repository, CI or GitHub: someone who took over the GitHub account could
publish a release, but no Link would install it unsigned.

A new key (if the old one is lost or exposed) means a new `keys/release.pub`, and Links only learn it through an
update signed with the old one, or a fresh install: keep the secret key backed up.

## Steps

1. **The package lock.** A release's root is built with `LOCK=strict`: an Alpine package that moved since
   `linux/packages.lock` stops it. Refresh the lock first (`LOCK=update sudo linux/build-rootfs.sh`, commit it),
   or let a release candidate show the drift in its job summary.
2. **A release candidate.** Tag `vX.Y.Z-rc1` and push the tag. `.github/workflows/release.yml` runs the whole CI,
   builds the boot image, the root and the player, makes every file with `tools/release-assets.sh` (the bundle, the
   first-install files, the package lists with links to their sources, the licenses, `SHA256SUMS`), stages the bundle through
   `link-update` as a Link would (`tests/link-update/stage-bundle.sh`), and publishes it as a **pre-release**, which
   *Check for an update* never offers.
3. **Sign it**: `tools/sign-release.sh vX.Y.Z-rc1 <secret key file>`. It downloads the release, checks every file
   against `SHA256SUMS` and the bundle's version against the tag, signs `SHA256SUMS` with the trusted comment
   `sendspin-link vX.Y.Z-rc1`, checks the signature against `keys/release.pub`, and uploads `SHA256SUMS.minisig`.
4. **Test it on a Link**: a fresh install from its files ([install.md](install.md)), and an update into the other
   slot over SSH, as the page would do it for a release:
   `link-update fetch vX.Y.Z-rc1 <bundle URL> <SHA256SUMS URL> <SHA256SUMS.minisig URL>`, then `reboot`; then *Go
   back* on the page.
5. **The release**: tag `vX.Y.Z` on the same commit, push the tag, and sign it the same way once it is published.
   From then *Check for an update* offers it to every Link.

The weekly `system.yml` runs the same `tools/release-assets.sh` and the bundle staging, so a tag is never their
first run.
