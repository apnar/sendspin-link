#!/bin/sh
# Build the Echo Link's kernel: Image.gz, the Link's DTB and the Wi-Fi module (out/link-modules), from the
# kernel source (./fetch.sh) with patches/ applied, dts/ and config/link.config.  Needs aarch64-linux-gnu-gcc.
set -e
cd "$(dirname "$0")"
TOP=$PWD
KVER=6.18.67
K=$TOP/linux-$KVER
[ -d "$K" ] || { echo "build.sh: no $K (run ./fetch.sh)" >&2; exit 1; }
O=$TOP/out
mkdir -p "$O"
# local patches (patches/*.patch) on a fresh tree, each once: a stamp per patch in the tree records it.  The
# patches are regenerated from the tree (mkpatch.sh) as work goes on, so a stamped patch is never applied again
# (patch -N on a changed file appends a new file's contents: 2026-12-10)
for p in patches/*.patch; do
    st="$K/.applied-$(basename "$p")"
    [ -e "$st" ] && continue
    if patch -d "$K" -p1 -R --dry-run -s -f < "$p" >/dev/null 2>&1; then :      # already in the tree
    elif ! { patch -d "$K" -p1 -s -N --dry-run < "$p" >/dev/null && patch -d "$K" -p1 -s -N < "$p"; }; then
        echo "patch $p does not apply" >&2; exit 1
    fi
    touch "$st"
done
# the boards' trees: the Link's and the Sub's (lk picks the one whose compatible names its board from those appended
# to the kernel: out/echo.dtbs, both)
BOARDS="link sub"
for b in $BOARDS; do
    cp "dts/mt8167-echo-$b.dts" "$K/arch/arm64/boot/dts/mediatek/"
    grep -q "mt8167-echo-$b.dtb" "$K/arch/arm64/boot/dts/mediatek/Makefile" ||
        echo "dtb-\$(CONFIG_ARCH_MEDIATEK) += mt8167-echo-$b.dtb" >> "$K/arch/arm64/boot/dts/mediatek/Makefile"
done
export ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
make -C "$K" O="$O" allnoconfig >/dev/null
"$K/scripts/kconfig/merge_config.sh" -n -m -O "$O" "$O/.config" config/link.config >/dev/null
make -C "$K" O="$O" olddefconfig >/dev/null
# what did not stick
grep -E '^CONFIG_[A-Z0-9_]+=' config/link.config | while IFS= read -r l; do
    s=${l%%=*}; v=${l#*=}
    if [ "$v" = n ]; then grep -q "^$s=" "$O/.config" && echo "  set but wanted off: $s"
    else grep -qx "$l" "$O/.config" || echo "  did not stick: $l ($(grep "^$s=" "$O/.config" || echo unset))"; fi
done
# a failed build stops here (the grep only filters what is shown; make's own status decides)
make -C "$K" O="$O" -j"${JOBS:-$(nproc)}" Image.gz mediatek/mt8167-echo-link.dtb mediatek/mt8167-echo-sub.dtb \
    > "$O/build-image.log" 2>&1 ||
    { grep -E "error|Error" "$O/build-image.log" | head -30; echo "build.sh: the kernel build failed" >&2; exit 1; }
grep -E "error|warning:" "$O/build-image.log" || true
# modules: the MT7668 Wi-Fi driver (its ~400 vendor warnings are not shown).  The old module goes first, so a
# failed build can never leave it to be carried into the boot image with a kernel it was not built for.
M="$O/drivers/net/wireless/mediatek/mt7668/wlan_mt76x8_sdio.ko"
# and Bluetooth's (the core, MediaTek's helpers, the SDIO driver: link-bt loads them in this order)
BT="$O/net/bluetooth/bluetooth.ko $O/drivers/bluetooth/btmtk.ko $O/drivers/bluetooth/btmtksdio.ko"
# shellcheck disable=SC2086  # BT: three files
rm -f "$M" $BT "$O/link-modules/"*.ko
make -C "$K" O="$O" -j"${JOBS:-$(nproc)}" modules > "$O/build-modules.log" 2>&1 ||
    { grep -E "error:|Error " "$O/build-modules.log" | head -30; echo "build.sh: the module build failed" >&2; exit 1; }
for m in "$M" $BT; do [ -s "$m" ] || { echo "build.sh: no $m" >&2; exit 1; }; done
# shellcheck disable=SC2086
mkdir -p "$O/link-modules" && cp "$M" $BT "$O/link-modules/"
D="$O/arch/arm64/boot/dts/mediatek"
cat "$D/mt8167-echo-link.dtb" "$D/mt8167-echo-sub.dtb" > "$O/echo.dtbs"
ls -la "$O/arch/arm64/boot/Image" "$O/arch/arm64/boot/Image.gz" "$D/mt8167-echo-link.dtb" "$D/mt8167-echo-sub.dtb" "$O/echo.dtbs"
