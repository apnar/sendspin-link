# Releasing

How a release is made. CI builds it as a draft; the maintainer tests it, signs it offline and publishes it; only then
does a Link's *Check for an update* offer it.

## The release keys

Releases are signed with [minisign](https://jedisct1.github.io/minisign/). The public halves are in `keys/`, and
`linux/build-rootfs.sh` puts them into every root as `/etc/sendspin-link/keys/`; `link-update` accepts a signature by
any of them:

| File | Key ID | Use |
|---|---|---|
| `keys/release-1.pub` | `207B12FE452256F8` | signs every release |
| `keys/release-2.pub` | `A9EDB0A3E54BEEA9` | kept cold, offline: signs only when the first is lost or exposed |

The secret halves never go into this repository, CI or GitHub. What that buys: someone who has only the GitHub
account (or a way into GitHub's delivery) can publish a release, but no Link installs it, since the signature is
checked on the Link against keys it already has. What a signature says is "the maintainer signed the files GitHub's
draft held when they were tested", not "built from the tag": the files are checked against the tag's commit and
against what was tested, but someone who could change the draft before that test would not be caught. It does not
cover the maintainer's own machine: keep the secret keys off the machine that holds the GitHub login where you can,
and protect them with a password (minisign's default; `-W`, no password, is for test keys).

- **One key lost:** sign the next releases with the other. Then publish a release whose `keys/` holds the remaining
  key and a new second one (signed with the remaining key; `tools/sign-release.sh` checks against the tree as it is at
  that tag, so the new file must already be in it), so Links keep two.
- **One key exposed:** the same, at once: the exposed key alone cannot get code onto a Link (it also needs GitHub or
  the delivery path), but every Link trusts it until it has installed a root without it.
- **Both lost:** Links can no longer take a signed update from GitHub. Owners can still install a new release by
  uploading its bundle on the settings page (an upload needs no signature), or switch signature checking off for that
  update and back on after it ([settings.md](settings.md#updates); the card says so while it is off).

A fork that publishes its own releases signs them with keys of its own, never these; its owners set the repository
and their public key on the settings page (*Updates*, *Advanced*). For *Check for an update* to install them, a
fork's releases must be what the project's are: a tag `vX.Y.Z` (one with a `-` is a pre-release, never offered),
published (not a draft), with the project's file names (`sendspin-link-system.tar`, `SHA256SUMS`,
`SHA256SUMS.minisig`), the bundle's player reporting exactly the tag, and the signature made with minisign 0.10 or
later (prehashed) with the trusted comment `sendspin-link vX.Y.Z`. A release older than what a Link runs is never
offered, whichever repository it is from: a fork that numbers below the project's version installs by upload.

## Steps

1. **The package lock.** A release's root is built with `LOCK=strict`: an Alpine package that moved since
   `linux/packages.lock` stops it. Refresh the lock first and commit it:
   `sudo env LOCK=update sh linux/build-rootfs.sh`. (A release candidate builds without it and shows any drift in
   its job summary.)
2. **Tag and push**: `vX.Y.Z-rc1` for a release candidate, `vX.Y.Z` for a release. `.github/workflows/release.yml`
   runs the whole CI, builds the boot image, the root and the player, makes every file with
   `tools/release-assets.sh` (the bundle, the first-install files, the package lists with links to their sources,
   the licenses, `SHA256SUMS`), stages the bundle through `link-update` as a Link would
   (`tests/link-update/stage-bundle.sh`), and creates a **draft** release: no Link sees it.
3. **Fetch and test the draft**: `tools/sign-release.sh get vX.Y.Z` downloads it into `release-vX.Y.Z/` and runs
   every check below. Install that folder's `sendspin-link-system.tar` on a Link, on the settings page (*Install this
   file*: an upload needs no signature) or over SSH (`link-update stage <file>`, then `reboot`). Let the trial keep
   it, try *Go back*. For a release candidate, also a fresh install from its files ([install.md](install.md)).
4. **Sign and publish**: `tools/sign-release.sh sign vX.Y.Z <secret key file>`. It downloads the draft again and
   refuses unless GitHub still serves exactly the files that were tested, then checks: GitHub's tag is the commit your
   clone has for it (refs/tags only), every file matches `SHA256SUMS` strictly and none is outside it, the bundle's
   version is the tag, and the bundle's root carries minisign and exactly the keys in `keys/` at the tag; it shows
   who uploaded each file. Then it signs the tested `SHA256SUMS` with the trusted comment `sendspin-link vX.Y.Z`,
   checks the signature, uploads `SHA256SUMS.minisig` and publishes the release. A release candidate is published as
   a pre-release, which *Check for an update* never offers; a release becomes the latest, offered to every Link.

A Link installs a release from GitHub only when it is the latest, not a pre-release, not older than what it runs,
and (with signature checking on, the default) signed by one of its keys for that very tag.

The weekly `system.yml` runs the same `tools/release-assets.sh` and the bundle staging, so a tag is never their
first run.
