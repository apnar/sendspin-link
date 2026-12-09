#!/bin/sh
# zig (0.13 tested) as the cross toolchain for Linux on the Echo Link: armv7 hard-float, musl, Cortex-A35.
# $ZIG, else zig from PATH
exec "${ZIG:-zig}" c++ -target arm-linux-musleabihf -mcpu=cortex_a35 "$@"
