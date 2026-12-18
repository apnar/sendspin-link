# Development tools (not part of a build)

Used while porting the kernel to the Echo Link; nothing in the boot image or the root needs them.

| | |
|---|---|
| `kexec-into.sh [--dtb]` | starts a freshly built kernel on a running Link through kexec: no bootloader, no button (`LINK=root@<address>`, `SSH_KEY=...`) |
| `watch-mainline.sh [DIR]` | on the computer at the Link's USB port: captures the USB gadget's console and gives its network 10.217.46.1/30 (logs in `kernel/logs/`) |
| `tools/` | register, I2C and switch tools (each says its use in its first line). Build static for aarch64, e.g. `aarch64-linux-gnu-gcc -static -O2 -o memr memr.c` |

`memr`, `memw`, `afereg`, `afepoke` and `pinmodes` read and write registers through `/dev/mem`, which the
release kernel config leaves out: for bring-up work add `CONFIG_DEVMEM=y` and `CONFIG_STRICT_DEVMEM=y` (MMIO
only: RAM stays out) to `kernel/config/link.config` and rebuild.
