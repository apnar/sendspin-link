#!/bin/sh
# zig's objcopy (the post-build strip of the Link's binary): $ZIG, else zig from PATH
exec "${ZIG:-zig}" objcopy "$@"
