# Third-party components

sendspin-link's own code is MIT ([LICENSE](LICENSE)), except `linux/regpeek/`, which is GPL-2.0 (a Linux kernel
module). It builds on the following; each keeps its own license.

| Component | How it is used | License |
|---|---|---|
| [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp) | git submodule, linked into the daemon | Apache-2.0 |
| [noise-c](https://github.com/rweather/noise-c), [ArduinoJson](https://github.com/bblanchon/ArduinoJson), [IXWebSocket](https://github.com/machinezone/IXWebSocket), micro-flac, micro-opus | fetched by sendspin-cpp's build, linked into the daemon | their own (MIT, BSD-3-Clause, …; see each project) |
| [echo-dot-assist](https://github.com/Gamer92000/echo-dot-assist)'s hassmic | `src/esphome_api.cpp` is a reduced port of its `proto_esphome.c` (the ESPHome API's framing, Noise and key provisioning, the Sendspin capability and token) | MIT |
| [ESPHome](https://esphome.io/)'s `api.proto` | message numbers and fields, followed (not copied) | MIT / GPL-3.0 |
| [musl](https://musl.libc.org/), [libc++](https://libcxx.llvm.org/) (through zig) | statically linked into the Linux build | MIT; Apache-2.0 with LLVM exception |
| [Alpine Linux](https://alpinelinux.org/) minirootfs and packages (busybox, musl, dropbear, alsa-utils, …) | downloaded by `linux/build-rootfs.sh` at build time, not stored here | each package's own (GPL-2.0, MIT, …) |
| Amazon's kernel, preloader, lk, sepolicy | read from your own Link's backup by the build tools, modified only in memory or in images you build; never in this repository | Amazon's (the kernel GPL-2.0) |
| Magisk's magiskpolicy, a userdebug adbd | optional, for the Fire OS rescue mode, obtained by you | GPL-3.0; Apache-2.0 |

The BROM exploit the tethered boot needs is not part of this project, in any form.
