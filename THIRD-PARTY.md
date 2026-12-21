# Third-party components

sendspin-link's own code is MIT ([LICENSE](LICENSE)), except `kernel/`, whose patches, device tree and kernel
configuration are GPL-2.0 (they are changes to Linux; [kernel/COPYING](kernel/COPYING)). It builds on the following; each keeps its own license.

| Component | How it is used | License |
|---|---|---|
| [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp) | git submodule, linked into the daemon; pinned to commit 58c3662 (v0.10.0 and 22 fixes after it, the newest release being v0.10.0): move it to the next release tag when there is one | Apache-2.0 |
| [noise-c](https://github.com/esphome-libs/noise-c), [ArduinoJson](https://github.com/bblanchon/ArduinoJson), [IXWebSocket](https://github.com/machinezone/IXWebSocket), [micro-flac](https://github.com/esphome-libs/micro-flac), [micro-opus](https://github.com/esphome-libs/micro-opus) (with Opus) | fetched at build time at commits pinned in this repository's `CMakeLists.txt`, linked into the daemon | their own (MIT, BSD-3-Clause, …; see each project) |
| sendspin-cpp's `examples/common/file_persistence_provider` | copied unchanged into `src/third_party/` (the library's examples are not exported by its build) | Apache-2.0 |
| [echo-dot-assist](https://github.com/Gamer92000/echo-dot-assist)'s hassmic | `src/esphome_api.cpp` is a reduced port of its `proto_esphome.c` (the ESPHome API's framing, Noise and key provisioning, the Sendspin capability and token); `src/improv.cpp` a port of its `improv.c` (Improv's rules for when a phone may set the network up). Both as of its commit db6fb23; each file's header says so | MIT |
| [ESPHome](https://esphome.io/)'s `api.proto` | message numbers and fields, followed (not copied) | MIT / GPL-3.0 |
| [musl](https://musl.libc.org/), [libc++](https://libcxx.llvm.org/) (through zig) | statically linked into the daemon | MIT; Apache-2.0 with LLVM exception |
| [Linux](https://kernel.org/) | downloaded by `kernel/fetch.sh`, patched and built; the patches are here | GPL-2.0 |
| [lidar-mainline](https://github.com/LeagueRaINi/lidar-mainline) | the MT8516 audio front end driver and the MT7668 Wi-Fi driver's port to mainline, through pinna (patches 3001, 5001, 5002) | GPL-2.0 (the Wi-Fi driver GPL-2.0 or BSD-3-Clause) |
| [pinna](https://github.com/elsbrock/pinna) | MT8516 clock and device tree patches, the RT5738 regulator, the Wi-Fi driver's build (1001, 1002, 6001, 5001, 5002) | GPL-2.0 |
| Amazon's GPL source for the Echo Link | the codec drivers (CS42526, CS8422, CS8406), the AW9120 LED driver and the thermal calibration, ported (2001, 4001, 6002) | GPL-2.0 |
| [kexec-tools](https://kernel.org/pub/linux/utils/kernel/kexec/) | downloaded and built by `kernel/fetch.sh` for the development tool `kernel/dev/kexec-into.sh`; not in the boot image | GPL-2.0 |
| [Alpine Linux](https://alpinelinux.org/) minirootfs and packages (busybox, musl, dropbear, alsa-utils, wpa_supplicant, iw, wireless-regdb, e2fsprogs, …) | downloaded by `linux/build-rootfs.sh` and `kernel/fetch.sh` at build time, not stored here | each package's own (GPL-2.0, MIT, …) |
| Amazon's stock boot image header | `kernel/mkboot.py` builds a header with the same fields (page size, addresses); a dump of your own Link's boot partition can stand in (`STOCK_BOOT`), never in this repository | Amazon's |
| Amazon's MT7668 Wi-Fi and Bluetooth firmware | copied on the Link from its own Fire OS system partition, or extracted from Amazon's update file by `tools/wifi-firmware.py`; never in this repository or a release | Amazon's / MediaTek's |

## Releases: the binaries and their source

A release ([docs/install.md](docs/install.md)) carries binaries built from this repository at its tag by
`.github/workflows/release.yml`. Where the source of each is:

- **The player** (`sendspin-link-armv7`, and the same binary in the root): this repository at the tag (GitHub
  attaches its source archive to every release), with sendspin-cpp at the submodule commit it names; the libraries
  sendspin-cpp's build fetches are pinned there.
- **The kernel** (in `sendspin-link-boot.img`): Linux's tarball from kernel.org at the version and sha256 pinned in
  `kernel/fetch.sh`, with this repository's `kernel/patches/`,
  `kernel/dts/`, `kernel/config/`, `kernel/initramfs/` and the scripts that build the image (`kernel/fetch.sh`,
  `kernel/build.sh`, `kernel/mkfull.sh`, `kernel/mkboot.py`).
- **Alpine's packages**, in the Linux root (`sendspin-link-rootfs.tar.gz`, and in the bundle: the armv7 minirootfs
  and the packages `linux/build-rootfs.sh` installs) and in the initramfs (busybox-static, e2fsprogs and what they
  need, aarch64): the release's `sendspin-link-sources.txt` lists every one with its version and license and a link
  to its build recipe in [aports](https://gitlab.alpinelinux.org/alpine/aports) at the commit it was built from
  (`tools/release-sources.py`): the APKBUILD, its patches, and the upstream source it names (Alpine's distfiles
  mirror keeps the upstream archives).
- **Our own scripts and configuration** in the root: `linux/overlay/` at the tag.

The licenses travel with the binaries too: the root holds this project's (`LICENSE`, `THIRD-PARTY.md`, the kernel's
`COPYING`, sendspin-cpp's) in `/usr/share/licenses/sendspin-link/`, beside each Alpine package's own, and the release
has them as `sendspin-link-licenses.tar.gz`.

No proprietary file of Amazon's or MediaTek's (firmware, Fire OS) is in a release: the Wi-Fi and Bluetooth firmware
stays on each Link, copied from its own Fire OS partition. (The kernel's codec, LED and thermal drivers ported from
Amazon's GPL source are in it, as their source is here.)

The Link's bootloader unlock (R0rt1z2's kamakiri for the Echo Link, from [his XDA thread](https://xdaforums.com/t/unlock-root-twrp-unbrick-amazon-echo-link-2018-sapphire.4813682/)) is not part of this project, in any form: [bboe's firebreak](https://github.com/bboe/firebreak) downloads and runs it, or it is run by hand, as
his thread says.
