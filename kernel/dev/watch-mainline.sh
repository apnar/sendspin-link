#!/bin/bash
# On the computer at the Link's USB port: watch for the Echo Link's mainline kernel and capture what it says.
#  - the USB gadget (Linux Foundation CDC composite, 0525:a4aa): its ACM port (the kernel console, console=ttyGS0)
#    into $OUT/console.log, its ECM interface gets 10.217.46.1/30 (the Link is .2)
#  - the Link's address (LINK_IP, if given): pings into $OUT/events.log
# Runs until stopped.  Nothing on the Link is touched.
OUT=${1:-$(dirname "$0")/../logs/$(date +%Y%m%d-%H%M%S)}
export LINK_IP
mkdir -p "$OUT"
ev() { echo "$(date +%T) $*" | tee -a "$OUT/events.log"; }
ev "watching (logs in $OUT)"
seen_usb="" seen_eth="" cap_pid=""
while :; do
    if lsusb -d 0525:a4aa >/dev/null 2>&1; then
        if [ -z "$seen_usb" ]; then seen_usb=1; ev "USB gadget up: $(lsusb -d 0525:a4aa)"; fi
        # the ECM interface (driver cdc_ether on this device)
        for n in /sys/class/net/*; do
            [ "$(basename "$(readlink -f "$n/device/driver" 2>/dev/null)")" = cdc_ether ] || continue
            i=${n##*/}
            [ "$(cat "$n/device/../idVendor" 2>/dev/null)" = 0525 ] || continue
            if ! ip -4 addr show dev "$i" | grep -q 10.217.46.1; then
                ip addr add 10.217.46.1/30 dev "$i" 2>/dev/null; ip link set "$i" up; ev "usb net: $i = 10.217.46.1"
            fi
        done
        # the ACM port: the ttyACM whose USB device is 0525:a4aa (by-id names it after the kernel version)
        if [ -z "$cap_pid" ] || ! kill -0 "$cap_pid" 2>/dev/null; then
            for t in /sys/class/tty/ttyACM*; do
                [ -e "$t" ] || continue
                d=$(readlink -f "$t/device/..")
                [ "$(cat "$d/idVendor" 2>/dev/null):$(cat "$d/idProduct" 2>/dev/null)" = 0525:a4aa ] || continue
                dev=/dev/${t##*/}
                stty -F "$dev" raw -echo -echoe -echok 115200 2>/dev/null   # before reading: no echo back into its shell
                cat "$dev" >> "$OUT/console.log" & cap_pid=$!
                ev "console: $dev -> console.log"
                break
            done
        fi
    elif [ -n "$seen_usb" ]; then
        seen_usb=; ev "USB gadget gone"; kill "$cap_pid" 2>/dev/null; cap_pid=
    fi
    if [ -n "$LINK_IP" ] && ping -c1 -W1 "$LINK_IP" >/dev/null 2>&1; then
        # which system: the MAC that answered and the SSH banner (a watchdog reset may have booted something else)
        # shellcheck disable=SC2016  # (bash -c reads the exported LINK_IP itself)
        [ -z "$seen_eth" ] && { seen_eth=1; ev "$LINK_IP answers: $(ip neigh show "$LINK_IP" | awk '{print $5}'), ssh: $(timeout 3 bash -c 'exec 3<>/dev/tcp/$LINK_IP/22; head -n1 <&3' 2>/dev/null | tr -d '\r\n')"; }
    elif [ -n "$seen_eth" ]; then
        seen_eth=; ev "$LINK_IP stopped answering"
    fi
    sleep 1
done
