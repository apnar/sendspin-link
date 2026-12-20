#!/bin/sh
# link-net (linux/overlay/usr/local/bin/link-net) on a PC: a folder stands for /, stubs stand for ip, udhcpc,
# wpa_supplicant, wpa_cli, iw and the rest (tests/link-net/stubs, which record their calls; nothing on the host is
# touched).  The trial's logic (apply, confirm, the revert at its end, revert, reset during a trial, a second apply),
# online's answers, status and the scan's parsing.  About 40 s (the trials run with an 8 s wait).
#   tests/link-net/run.sh
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
LN=$HERE/../../linux/overlay/usr/local/bin/link-net
fails=0
check() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; fails=$((fails + 1)); fi; }
is() { [ "$1" = "$2" ]; echo $?; }

# A fresh root: the old settings in network.conf, eth0 with a carrier, wlan0 present (the driver "loaded")
ROOTS=""
# shellcheck disable=SC2317,SC2329  # (the EXIT trap calls it; 2317 is the older shellcheck's name for it)
cleanup() { for root in $ROOTS; do rm -rf "$root"; done; }
trap cleanup EXIT
fresh() {
    R=$(mktemp -d)
    ROOTS="$ROOTS $R"
    mkdir -p "$R/data/sendspin-link/system" "$R/data/sendspin-link/config" "$R/run" "$R/proc" "$R/etc" "$R/stub" "$R/sys/class/net/eth0" "$R/sys/class/net/wlan0"
    ln -s /proc/uptime "$R/proc/uptime"
    echo 1 > "$R/sys/class/net/eth0/carrier"
    echo 0 > "$R/sys/class/net/wlan0/carrier"
    printf 'HOSTNAME=old-name\nADDRESS=192.0.2.50/24\nGATEWAY=192.0.2.1\nCONNECTION=ethernet\nWIFI_SSID=6e6574\n' \
        > "$R/data/sendspin-link/config/network.conf"
    printf 'HOSTNAME=new-name\nCONNECTION=auto\n' > "$R/new.conf"
    export LINK_NET_ROOT="$R" LINK_NET_PATH="$HERE/stubs" LINK_NET_WAIT=8
}
conf() { cat "$R/data/sendspin-link/config/network.conf"; }
markers() { for m in pending confirm reverting revert; do [ -e "$R/run/link-net.$m" ] && printf 'link-net.%s ' $m; done; }
settle() { i=0; while [ $i -lt 100 ] && [ -n "$(markers)" ]; do sleep 0.1; i=$((i + 1)); done; sleep 0.3; }

# 1. apply, then confirm: the new settings stay
fresh
"$LN" apply "$R/new.conf" > /dev/null
check "$(is "$(markers)" "link-net.pending ")" "apply: a trial runs"
check "$(conf | grep -c new-name | grep -qx 1; echo $?)" "apply: the new settings in place"
cp "$R/data/sendspin-link/config/network.conf" "$R/second.conf"
"$LN" apply "$R/second.conf" 2> "$R/err"; rc=$?
[ $rc = 1 ] && grep -q "already running" "$R/err"; check $? "a second apply during a trial is refused"
"$LN" confirm
settle
check "$(conf | grep -q new-name; echo $?)" "confirm: the new settings stay"
check "$(is "$(markers)" "")" "confirm: no markers left"
if [ -e "$R/data/sendspin-link/config/network.conf.prev" ]; then gone=1; else gone=0; fi
check $gone "confirm: the previous settings removed"

# 2. apply and nothing: back to the old settings at the trial's end
fresh
"$LN" apply "$R/new.conf" > /dev/null
sleep 10
settle
check "$(conf | grep -q old-name; echo $?)" "no confirm: the old settings back after the trial"
check "$(is "$(markers)" "")" "no confirm: no markers left"
check "$(grep -q "not confirmed" "$R/run/link-net.log"; echo $?)" "no confirm: logged"

# 3. apply, then revert: back at once
fresh
"$LN" apply "$R/new.conf" > /dev/null
"$LN" revert
check "$(conf | grep -q old-name; echo $?)" "revert: the old settings back when it returns"
check "$(is "$(markers)" "")" "revert: no markers left"
"$LN" confirm 2> /dev/null; rc=$?
check "$(is $rc 1)" "confirm after a revert: refused"

# 4. apply, then reset: the trial dropped, the old settings reset to DHCP and automatic
fresh
"$LN" apply "$R/new.conf" > /dev/null
"$LN" reset > /dev/null
check "$(conf | grep -q old-name && ! conf | grep -q ADDRESS= && conf | grep -qx CONNECTION=auto && conf | grep -q WIFI_SSID=6e6574; echo $?)" \
      "reset during a trial: the old settings, DHCP, automatic, Wi-Fi kept"
sleep 9
settle
check "$(conf | grep -q old-name && ! conf | grep -q ADDRESS=; echo $?)" "reset: the trial's end changes nothing more"
check "$(is "$(markers)" "")" "reset: no markers left"

# 5. online
fresh
echo wlan0 > "$R/run/link-net.iface"
echo 1 > "$R/sys/class/net/wlan0/carrier"
echo 192.0.2.9 > "$R/stub/addr-wlan0"
check "$(is "$("$LN" online 5)" "ok wlan0 192.0.2.9")" "online: the address"
rm "$R/stub/addr-wlan0"
echo 0 > "$R/sys/class/net/wlan0/carrier"
printf 'wpa_state=4WAY_HANDSHAKE\n' > "$R/stub/wpa-status"
printf 'network id / ssid / bssid / flags\n0\tnet\tany\t[CURRENT][TEMP-DISABLED]\n' > "$R/stub/wpa-networks"
t0=$(date +%s)
out=$("$LN" online 10)
check "$(is "$out" "fail the password was not accepted")" "online: a wrong password"
took=$(( $(date +%s) - t0 ))
check "$( [ "$took" -le 3 ] && echo 0 || echo 1)" "... said at once, not at the deadline (${took} s)"
printf 'wpa_state=SCANNING\n' > "$R/stub/wpa-status"
: > "$R/stub/wpa-networks"
check "$(is "$("$LN" online 2)" "fail the network was not found")" "online: no network"
echo eth0 > "$R/run/link-net.iface"
check "$(is "$("$LN" online 1)" "fail the cable is in: the Link stays on Ethernet, and it has no address there")" \
      "online: on Ethernet without an address"

# 6. status
echo wlan0 > "$R/run/link-net.iface"
printf 'wpa_state=COMPLETED\nkey_mgmt=SAE\n' > "$R/stub/wpa-status"
echo -61 > "$R/stub/signal"
check "$(is "$("$LN" status | tr '\n' ' ')" "iface=wlan0 wpa_state=COMPLETED security=WPA3 signal=-61 ")" "status on WPA3"
printf 'wpa_state=COMPLETED\nkey_mgmt=WPA2-PSK\n' > "$R/stub/wpa-status"
check "$("$LN" status | grep -qx security=WPA2; echo $?)" "status on WPA2"
echo eth0 > "$R/run/link-net.iface"
check "$(is "$("$LN" status)" "iface=eth0")" "status on Ethernet"

# 7. scan: the strongest of each name, its security, escaped bytes back to UTF-8 and control bytes left escaped
cat > "$R/stub/scan" <<'SCAN'
BSS 00:00:00:00:00:01(on wlan0)
	freq: 2412
	signal: -70.00 dBm
	capability: ESS Privacy (0x0411)
	SSID: home
	RSN:	 * Version: 1
		 * Authentication suites: PSK
BSS 00:00:00:00:00:02(on wlan0)
	freq: 5180
	signal: -40.00 dBm
	capability: ESS Privacy (0x0411)
	SSID: home
	RSN:	 * Version: 1
		 * Authentication suites: SAE
BSS 00:00:00:00:00:03(on wlan0)
	freq: 2437
	signal: -55.00 dBm
	capability: ESS (0x0401)
	SSID: caf\xc3\xa9\x09
SCAN
out=$("$LN" scan)
T=$(printf '\t')
check "$(is "$(echo "$out" | sed -n 1p)" "-40${T}5180${T}wpa3${T}home")" "scan: the strongest first, WPA3"
check "$(is "$(echo "$out" | sed -n 2p)" "-55${T}2437${T}open${T}café\\x09")" "scan: open, UTF-8 back, a tab kept escaped"
check "$(is "$(echo "$out" | wc -l | tr -d ' ')" 2)" "scan: one line a name"

# The watcher: the cable back on Ethernet with DHCP renews the lease (udhcpc's SIGUSR1); with a static address not
fresh
printf 'HOSTNAME=h\nCONNECTION=ethernet\n' > "$R/data/sendspin-link/config/network.conf"
echo eth0 > "$R/run/link-net.iface"
"$LN" watch > /dev/null 2>&1 &
W=$!
sleep 4; echo 0 > "$R/sys/class/net/eth0/carrier"; sleep 3.5; echo 1 > "$R/sys/class/net/eth0/carrier"; sleep 3.5
kill $W 2> /dev/null
check "$(grep -q 'pkill -USR1 -x udhcpc' "$R/calls"; echo $?)" "watch: the cable back renews the DHCP lease"
fresh
printf 'HOSTNAME=h\nADDRESS=192.0.2.50/24\nGATEWAY=192.0.2.1\nCONNECTION=ethernet\n' > "$R/data/sendspin-link/config/network.conf"
echo eth0 > "$R/run/link-net.iface"
"$LN" watch > /dev/null 2>&1 &
W=$!
sleep 4; echo 0 > "$R/sys/class/net/eth0/carrier"; sleep 3.5; echo 1 > "$R/sys/class/net/eth0/carrier"; sleep 3.5
kill $W 2> /dev/null
if grep -q 'pkill -USR1' "$R/calls" 2> /dev/null; then r=1; else r=0; fi
check $r "watch: a static address has no lease to renew"
# a cable moved within the 3 s between two looks: only the kernel's count of carrier changes shows it
fresh
printf 'HOSTNAME=h\nCONNECTION=ethernet\n' > "$R/data/sendspin-link/config/network.conf"
echo eth0 > "$R/run/link-net.iface"
echo 4 > "$R/sys/class/net/eth0/carrier_changes"
"$LN" watch > /dev/null 2>&1 &
W=$!
sleep 4; echo 6 > "$R/sys/class/net/eth0/carrier_changes"; sleep 3.5
kill $W 2> /dev/null
check "$(grep -q 'pkill -USR1 -x udhcpc' "$R/calls"; echo $?)" "watch: a quick cable move renews the lease too"
# The network check: the interface in use hears nothing (its received-packet count stands still)
netwatch() {   # SECONDS: the watcher with a check every 0.2 s tick
    echo eth0 > "$R/run/link-net.iface"
    echo 192.0.2.1 > "$R/stub/gw"
    mkdir -p "$R/sys/class/net/eth0/statistics"
    echo 1000 > "$R/sys/class/net/eth0/statistics/rx_packets"
    LINK_NET_TICK=0.2 LINK_NET_CHECK_TICKS=1 "$LN" watch > "$R/watch.log" 2>&1 &
    W=$!
    sleep "$1"
    kill $W 2> /dev/null; wait $W 2> /dev/null
}
netroot() {   # a fresh root on Ethernet by DHCP
    fresh
    printf 'HOSTNAME=h\nCONNECTION=ethernet\n' > "$R/data/sendspin-link/config/network.conf"
}
saved() { ls "$R"/data/sendspin-link/netloss-*.txt > /dev/null 2>&1; }
netroot
netwatch 2
if saved; then r=1; else r=0; fi
check $r "netcheck: a live network: nothing saved"
check "$(grep -q 'arping -q -c 1 -w 1 -I eth0 192.0.2.1' "$R/calls"; echo $?)" "netcheck: the gateway asked by ARP"
if grep -q 'ip link set eth0 down' "$R/calls"; then r=1; else r=0; fi
check $r "netcheck: a live network: no restart"
# the router away, the LAN alive (others' broadcasts still come): a healthy Link, left alone
netroot
touch "$R/stub/arping-fail"
( while :; do f="$R/sys/class/net/eth0/statistics/rx_packets"; [ -f "$f" ] && echo $(($(cat "$f") + 3)) > "$f"; sleep 0.1; done ) &
N=$!
netwatch 3
kill $N 2> /dev/null; wait $N 2> /dev/null
if saved || grep -q 'ip link set eth0 down' "$R/calls"; then r=1; else r=0; fi
check $r "netcheck: the gateway silent but the LAN heard: no restart"
# nothing heard at all, on DHCP (the restart flushes the lease's default route)
netroot
touch "$R/stub/arping-fail"
netwatch 6
check "$(saved; echo $?)" "netcheck: nothing heard for 4 checks: the state saved"
check "$(grep -q 'kernel log stand-in' "$R"/data/sendspin-link/netloss-*.txt; echo $?)" "netcheck: the kernel log in it"
check "$(grep -q 'ip link set eth0 down' "$R/calls"; echo $?)" "netcheck: Ethernet restarted"
check "$(grep -q 'udhcpc' "$R/calls"; echo $?)" "netcheck: set up again"
if [ -e "$R/stub/gw" ]; then r=1; else r=0; fi
check $r "netcheck: (the default route gone with the flush)"
check "$(grep -q '^reboot' "$R/calls"; echo $?)" "netcheck: still silent with no route: a reboot"
if [ -e "$R/data/sendspin-link/netloss-reboot" ]; then r=0; else r=1; fi
check $r "netcheck: the reboot marked"
check "$(grep -q 'received nothing for 2 min (state saved: /data/sendspin-link/netloss-' "$R/watch.log"; echo $?)" "netcheck: logged"
# a second episode within 6 h: restarted again, not rebooted
netroot
touch "$R/stub/arping-fail"
mkdir -p "$R/data/sendspin-link"; touch "$R/data/sendspin-link/netloss-reboot"
netwatch 6
if grep -q '^reboot' "$R/calls"; then r=1; else r=0; fi
check $r "netcheck: rebooted within 6 h: no second reboot"
check "$(grep -c 'ip link set eth0 down' "$R/calls" | grep -qx 2; echo $?)" "netcheck: restarted again instead"
# no carrier: the watcher's own business
netroot
touch "$R/stub/arping-fail"; echo 0 > "$R/sys/class/net/eth0/carrier"
netwatch 2
if grep -q arping "$R/calls" 2> /dev/null || saved; then r=1; else r=0; fi
check $r "netcheck: no carrier: no check"

# IPv6 on the interface not in use: off (Ethernet is always up, and would answer on IPv6 for a Wi-Fi-only Link);
# a link-local address present: left alone, missing: IPv6 set up again (and said)
fresh
mkdir -p "$R/proc/sys/net/ipv6/conf/eth0" "$R/proc/sys/net/ipv6/conf/wlan0"
echo 0 > "$R/proc/sys/net/ipv6/conf/eth0/disable_ipv6"; echo 0 > "$R/proc/sys/net/ipv6/conf/wlan0/disable_ipv6"
touch "$R/stub/ll-eth0"
printf 'HOSTNAME=h\nCONNECTION=ethernet\n' > "$R/data/sendspin-link/config/network.conf"
"$LN" up > "$R/out" 2>&1
check "$(is "$(cat "$R/proc/sys/net/ipv6/conf/wlan0/disable_ipv6")" 1)" "IPv6: off on the interface not in use"
if grep -q "no IPv6 link-local" "$R/out"; then r=1; else r=0; fi
check $r "IPv6: a link-local address present: left alone"
rm "$R/stub/ll-eth0"
"$LN" up > "$R/out" 2>&1
check "$(grep -q "eth0 had no IPv6 link-local address" "$R/out"; echo $?)" "IPv6: no link-local: set up again"
# wlan0's pattern against real command lines (pkill -f and pgrep -f take a regular expression; grep -E as they do)
WPA_WLAN=$(sed -n "s/^WPA_WLAN='\(.*\)'$/\1/p" "$LN")
m() { printf '%s\n' "$1" | grep -Eq "$WPA_WLAN"; }
check "$(m "wpa_supplicant -B -s -i wlan0 -D nl80211 -c /run/wpa_supplicant.conf -P /run/wpa_supplicant.pid"; echo $?)" "pattern: the connection's wpa_supplicant"
check "$(m "wpa_supplicant -B -i wlan0 -D nl80211 -c /run/wpa-test.conf -P /run/wpa-test.pid"; echo $?)" "pattern: a test's wpa_supplicant"
if m "wpa_supplicant -B -i ap0 -D nl80211 -c /run/wpa_ap.conf -P /run/wpa_ap.pid"; then r=1; else r=0; fi
check $r "pattern: not the access point's"
# ap start with dnsmasq failing: an error, and nothing left behind
fresh
mkdir -p "$R/sys/class/net/ap0"; touch "$R/stub/dnsmasq-fail"
"$LN" ap start "Echo Link Setup a1b2" > /dev/null 2>&1; rc=$?
if [ $rc = 1 ] && [ ! -e "$R/run/wpa_ap.conf" ]; then r=0; else r=1; fi
check $r "ap start: dnsmasq failing: an error, the access point taken down"
check "$(grep -q -- '--user=root' "$R/calls"; echo $?)" "ap start: no dnsmasq user in this root: dnsmasq as root"

# IPv6: only IPv4 addresses are flushed; IPV6=off turns it off on the interfaces, on (the default) turns it on
fresh
mkdir -p "$R/proc/sys/net/ipv6/conf/eth0" "$R/proc/sys/net/ipv6/conf/wlan0"
echo 0 > "$R/proc/sys/net/ipv6/conf/eth0/disable_ipv6"; echo 0 > "$R/proc/sys/net/ipv6/conf/wlan0/disable_ipv6"
printf 'HOSTNAME=h\nCONNECTION=ethernet\nIPV6=off\n' > "$R/data/sendspin-link/config/network.conf"
"$LN" up > /dev/null 2>&1
check "$(grep -q 'ip -4 addr flush dev eth0' "$R/calls" && ! grep -q 'ip addr flush' "$R/calls"; echo $?)" "IPv6: only IPv4 flushed"
check "$(is "$(cat "$R/proc/sys/net/ipv6/conf/eth0/disable_ipv6")" 1)" "IPv6 off: disabled on eth0"
printf 'HOSTNAME=h\nCONNECTION=ethernet\n' > "$R/data/sendspin-link/config/network.conf"
"$LN" up > /dev/null 2>&1
check "$(is "$(cat "$R/proc/sys/net/ipv6/conf/eth0/disable_ipv6")" 0)" "IPv6 on (the default): enabled again"

# The setup access point: wpa_supplicant in AP mode on ap0 and dnsmasq; stopped again; a bad name refused; and
# wlan0's wpa_supplicant is stopped by its own pattern, not every wpa_supplicant (the access point's survives a change)
fresh
mkdir -p "$R/sys/class/net/ap0" "$R/proc/sys/net/ipv6/conf/ap0" "$R/proc/sys/net/ipv4/conf/ap0"
echo 0 > "$R/proc/sys/net/ipv6/conf/ap0/disable_ipv6"; echo 0 > "$R/proc/sys/net/ipv4/conf/ap0/rp_filter"
"$LN" ap start "Echo Link Setup a1b2c3" > "$R/out" 2>&1
check "$(grep -q 'ip addr add 10.94.173.1/28 dev ap0' "$R/calls" && grep -q 'wpa_supplicant -B -i ap0' "$R/calls" &&
    grep -q 'dnsmasq .*--interface=ap0' "$R/calls" && grep -q 'address=/#/10.94.173.1' "$R/calls" &&
    grep -q 'dhcp-range=10.94.173.2,10.94.173.14,255.255.255.240' "$R/calls"; echo $?)" "ap start: AP mode on ap0, 10.94.173.0/28, DHCP and DNS"
check "$(is "$(cat "$R/proc/sys/net/ipv6/conf/ap0/disable_ipv6")$(cat "$R/proc/sys/net/ipv4/conf/ap0/rp_filter")" 11)" \
    "ap start: no IPv6 on ap0, strict reverse-path check"
check "$(grep -q 'ssid="Echo Link Setup a1b2c3"' "$R/run/wpa_ap.conf" && grep -q 'mode=2' "$R/run/wpa_ap.conf" &&
    grep -q 'ap_scan=2' "$R/run/wpa_ap.conf"; echo $?)" "ap start: the network open, named, started without a scan"
"$LN" ap stop > /dev/null 2>&1
if [ -e "$R/run/wpa_ap.conf" ]; then r=1; else r=0; fi
check $r "ap stop: its files gone"
"$LN" ap start 'bad"name' > /dev/null 2>&1; rc=$?
check "$(is $rc 2)" "ap start: a name with a quote refused"
fresh
"$LN" up > /dev/null 2>&1
check "$(grep -q "pkill -f wpa_supplicant .\*-i wlan0 " "$R/calls" && ! grep -q 'pkill -x wpa_supplicant' "$R/calls"; echo $?)" "up: only wlan0's wpa_supplicant stopped"

# /run/link-net.log trimmed by the watcher past its limit, to its last 64 kB
fresh
head -c 300000 /dev/zero | tr '\0' 'x' > "$R/run/link-net.log"
LINK_NET_TICK=0.2 LINK_NET_TRIM_TICKS=1 "$LN" watch > /dev/null 2>&1 &
W=$!
sleep 1.5; kill $W 2> /dev/null; wait $W 2> /dev/null
check "$(is "$(wc -c < "$R/run/link-net.log" | tr -d ' ')" 65536)" "watch: link-net.log cut to its last 64 kB past 256 kB"

# The default host name: echo-link- and the MAC's last three bytes
fresh
rm "$R/data/sendspin-link/config/network.conf"
printf '02:11:22:a1:b2:c3\n' > "$R/sys/class/net/eth0/address"
"$LN" up > /dev/null 2>&1
check "$(grep -q 'hostname echo-link-a1b2c3' "$R/calls"; echo $?)" "default host name: echo-link-a1b2c3"

# An Echo Sub: no Ethernet at all, so Wi-Fi, and echo-sub- with the unit's own Wi-Fi MAC from its IDME record.
# SETTINGS: network.conf's lines ("" for none)
subroot() {
    fresh
    rm -r "$R/sys/class/net/eth0"
    if [ -n "$1" ]; then printf '%b' "$1" > "$R/data/sendspin-link/config/network.conf"
    else rm "$R/data/sendspin-link/config/network.conf"; fi
    mkdir -p "$R/proc/device-tree/idme/mac_addr"
    printf 'amzn,pablo-pvt\0amzn,pablo\0mediatek,mt8167\0' > "$R/proc/device-tree/compatible"
    printf '689A87D4E5F6\0' > "$R/proc/device-tree/idme/mac_addr/value"
}
calls() { grep -c "^$1" "$R/calls" 2>/dev/null; }
subroot ""
"$LN" up > /dev/null 2>&1
check "$(grep -q 'hostname echo-sub-d4e5f6' "$R/calls"; echo $?)" "a Sub's default host name: echo-sub- and its IDME Wi-Fi MAC"
check "$(is "$(cat "$R/run/link-net.iface" 2>/dev/null)" wlan0)" "a Sub (no eth0): Wi-Fi"
# not set up: no wpa_supplicant (an empty SSID with no key joins any open network) and no DHCP, but wlan0 up for the
# scan and the setup access point
check "$(is "$(calls wpa_supplicant)" 0)" "a Sub without Wi-Fi settings: no wpa_supplicant"
check "$(is "$(calls udhcpc)" 0)" "a Sub without Wi-Fi settings: no DHCP"
check "$(grep -q 'ip link set wlan0 up' "$R/calls"; echo $?)" "a Sub without Wi-Fi settings: wlan0 up (scan, access point)"
check "$(grep -q 'eth0' "$R/calls"; is $? 1)" "a Sub: nothing done to an eth0 it does not have"

# a Link on Wi-Fi by choice with no network chosen: the same (no wildcard join)
fresh
printf 'CONNECTION=wifi\n' > "$R/data/sendspin-link/config/network.conf"
"$LN" up > /dev/null 2>&1
check "$(is "$(calls wpa_supplicant)" 0)" "a Link on Wi-Fi with no network chosen: no wpa_supplicant"

# set up: joins, without the 5 s wait for a cable it cannot have
subroot 'WIFI_SSID=6e6574\nWIFI_PSK=-\n'
t0=$(date +%s)
"$LN" up > /dev/null 2>&1
took=$(( $(date +%s) - t0 ))
check "$(is "$(calls wpa_supplicant)" 1)" "a Sub with Wi-Fi settings: wpa_supplicant"
check "$(grep -q 'udhcpc -i wlan0' "$R/calls"; echo $?)" "a Sub with Wi-Fi settings: DHCP on wlan0"
check "$( [ "$took" -le 3 ] && echo 0 || echo 1)" "a Sub: no wait for an Ethernet carrier (${took} s)"
check "$(grep -q 'eth0' "$R/calls"; is $? 1)" "a Sub with Wi-Fi settings: nothing done to eth0"

# Ethernet asked for (an old setting, a mistake): still Wi-Fi
subroot 'CONNECTION=ethernet\nWIFI_SSID=6e6574\nWIFI_PSK=-\n'
"$LN" up > /dev/null 2>&1
check "$(is "$(cat "$R/run/link-net.iface" 2>/dev/null)" wlan0)" "a Sub asked for Ethernet: Wi-Fi"

# the Wi-Fi driver does not load (no firmware here): no Ethernet stand-in, the failure marked for the watcher's retry
subroot 'WIFI_SSID=6e6574\nWIFI_PSK=-\n'
rm -r "$R/sys/class/net/wlan0"
"$LN" up > /dev/null 2>&1
check "$(is "$(cat "$R/run/link-net.iface" 2>/dev/null)" wlan0)" "a Sub whose Wi-Fi fails: still wlan0, not Ethernet"
check "$(is "$(calls udhcpc)" 0)" "a Sub whose Wi-Fi fails: no DHCP"
check "$( [ -f "$R/run/link-net.wifi-failed" ]; echo $?)" "a Sub whose Wi-Fi fails: marked for the retry"

# the watcher on a Sub whose Wi-Fi failed to load at boot, and whose wlan0 came up since (a scan, the access point):
# the next retry brings its network up (no Ethernet: the interface in use was already wlan0)
subroot 'WIFI_SSID=6e6574\nWIFI_PSK=-\n'
echo wlan0 > "$R/run/link-net.iface"
echo 0 > "$R/run/link-net.wifi-failed"   # (failed at uptime 0: long enough ago)
LINK_NET_TICK=0.2 "$LN" watch > "$R/watch.log" 2>&1 &
W=$!
sleep 3
kill $W 2> /dev/null; wait $W 2> /dev/null
check "$(is "$(calls wpa_supplicant)" 1)" "watch: a Sub's Wi-Fi retried once wlan0 is there: it joins"
check "$( [ ! -f "$R/run/link-net.wifi-failed" ]; echo $?)" "watch: ... and the failure mark is gone"

# a wifi-test on a Sub not set up yet: refused, and says so
subroot ""
echo wlan0 > "$R/run/link-net.iface"
check "$(is "$("$LN" wifi-test 6e6574 - 2>/dev/null)" "fail Wi-Fi is not set up yet: apply the network instead (it goes back if it fails)")" \
    "wifi-test on a Sub not set up: refused, not \"in use for another network\""

# an erased IDME record: no suffix of zeros (echo-sub, as the player's own name check)
subroot ""
printf '000000000000\0' > "$R/proc/device-tree/idme/mac_addr/value"
"$LN" up > /dev/null 2>&1
check "$(grep -qx 'hostname echo-sub' "$R/calls"; echo $?)" "an erased IDME MAC: no echo-sub-000000"

echo
[ $fails = 0 ] && echo "all passed" || echo "$fails failed"
exit $((fails > 0))
