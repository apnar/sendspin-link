# Setting the Link up from a phone

A Link with no network can be put onto your Wi-Fi from the Home Assistant app, over Bluetooth. It uses
[Improv Wi-Fi](https://www.improv-wifi.com/ble/), the protocol ESPHome devices and Home Assistant's Voice Preview
Edition use. Home Assistant's own Improv integration does the same from a Bluetooth adapter or proxy near the
Link.

> **The short version.** In the Home Assistant app: **Settings › Devices & services › Add device**, pick the Link
> (it may show as its Bluetooth address rather than its name), pick your Wi-Fi and type its password. On a Link that was set
> up before and lost its network, the app then asks for the action button: press it then, and only then.

A Link with an Ethernet cable needs none of this: it is on the network the moment it has an address.

**Without the Home Assistant app**, the Link also offers a Wi-Fi network of its own (below, *The setup access
point*): join it from any phone or laptop and the setup page opens by itself.

## When the Link offers it

| The Link | Offers the setup | Needs the action button |
|---|---|---|
| **Not set up**: it has never been on a network, Home Assistant has not adopted it, and the settings page has no password | after 20 s without a network | no |
| **Set up**, lost its network (a new router, you moved, a new Wi-Fi password) | after 10 minutes without a network | yes, a press |
| **On a network** (Ethernet or Wi-Fi) | no; Bluetooth is off (unless *Bluetooth audio* is on: then the radio stays on for it, but the setup is not offered) | |

"Set up" includes a Link that has once been on a network, with or without Home Assistant: a Link used only with
Music Assistant is somebody's too, and a neighbour's phone must not move it onto their Wi-Fi after an outage. The
mark is kept in the unit's configuration folder (`config/been-online`); the 10-second hold, which clears the page's password,
leaves it. So in practice only a Link that came up without a cable, with no network ever, is open to any phone.

"No network" means no IPv4 address on Ethernet or Wi-Fi with a link up. The setting **Network › Setup without a network ›
Setup over Bluetooth** on the settings page (`improv` in `settings.conf`) turns it off altogether; Bluetooth then
never comes on.

What the ring shows meanwhile:

| Lights | Meaning |
|---|---|
| the action button breathes blue, slowly | the Link offers its setup |
| the button pulses blue and a light runs round the ring | a phone is connected and **waits for the action button** |
| two green flashes of the button | the press was taken for the phone |
| a bright light spins round the ring for 3 s | *identify*, asked for by the app |

## A new or reset Link

1. In the Home Assistant app: **Settings › Devices & services › Add device**. The Link shows up as "Improv via
   BLE"; Home Assistant also finds it by itself when one of its Bluetooth adapters or proxies is in range.
2. Pick your Wi-Fi network (the app may offer the networks the Link sees) and type its password.
3. The Link joins the network beside whatever it had, and only if that works (it gets an address by DHCP) saves
   it, as the settings page's *Test* and *Save* do. A wrong password is reported back and nothing is saved. WPA2,
   WPA3 and open networks work.
4. The app gets the settings page's address. Home Assistant then discovers the Link as an ESPHome device: add it.

## A Link that lost its network

A Link that is set up takes a new network only after a press of its action button. That way nobody passing by
can move it onto their network.

1. **Connect with the app first**, as above. The ring then shows that a phone waits for the button.
2. **Press the action button while the ring shows that**, and only when your own app has asked for it. The press
   is good for one change of network within a minute.
3. The app goes on by itself: the Link joins the network, saves it and reports its address.

On a Link whose Wi-Fi is the connection it uses (no cable), the new network cannot be tried beside the old one:
the radio holds one network at a time. The Link then switches to the new network on trial, as the settings page
does: it keeps it once it has an address there, and goes back to the old settings at once if it gets none (a
wrong password stops the trial as soon as the network refuses it). This is also how a new password for the same
network is taken. Either way the Link uses DHCP on the new network: a static address belonged to the old one, and
can be set again on the settings page.

A failed try keeps the press good for another minute, so a mistyped password can be typed again without a second
press; after three failed tries, or five minutes after the press, it takes another press.

Until the press, a connected phone gets the Link's name and device information (the software, its version, the
model) and can make it identify itself (once a minute), nothing else: not even the list of networks. A phone
never reads what an earlier phone was answered (the network list, the address).

With no phone connected, the action button does what it always does (play and pause, or what *Button* is set to).

> [!WARNING]
> **The ring does not tell whose phone waits.** Improv has no pairing: a press while the ring shows the wait lets
> whatever is connected over Bluetooth change the Wi-Fi once, within that minute. **Press only when your own app
> has asked for the button.** If your app cannot find or connect to the Link while the ring shows the wait,
> something else is connected: do not press. Only one device can be connected to the setup at a time.
>
> The password travels over Bluetooth unencrypted, as with every Improv device. The setup is offered only while
> the Link has no network, and a Link that is set up waits 10 minutes first.

## When the connection ends by itself

| What happened | What the Link does |
|---|---|
| Nothing came from the phone for 2 minutes and nobody pressed (a Link that is set up) | ends the connection and offers the setup again |
| A phone stayed connected for 10 minutes without a press, however busy (a Link that is set up) | the same: nothing can hold the only connection for long |
| The change of network worked | ends the connection a minute later; Bluetooth goes off |
| The change failed (a wrong password, no address) | goes on offering the setup; try again from the app |
| The network came back by itself | ends the connection after a minute on the network; Bluetooth goes off |
| Failed changes go on while the Link is on a network | each gives another minute, but after 5 minutes on the network the connection ends and Bluetooth goes off |
| Home Assistant adopted the Link during its first setup | ends the connection once the setup's own steps are done |

Home Assistant's Improv client ends its own connection 90 s after it last heard anything, and connects again for
its next step. Between those connections the ring stops showing the wait: a press then is the button's usual one.

If the Bluetooth connection drops while the Link changes network, Home Assistant's flow can stay on
"provisioning" (its client does not notice the drop). The Link still finishes on its own: on the new network if it
worked, back on the old settings if not. Close the flow and start again from **Add device**.

## The setup access point

Beside Bluetooth, a Link with no network offers an open Wi-Fi network named "*its player name* Setup *four hex
digits*" (the end of its Ethernet MAC, so two Links nearby differ), on channel 6. It comes when the Bluetooth setup
would: 20 s without a network for a new Link, 10 minutes for one that was set up (an outage is usually short). The
ring and the button show the same slow blue breath.

- **Join it** from a phone or a laptop. Its DNS answers every name with the Link's address there (10.94.173.1), and
  the Link's page sends any other site's request to its own page, so a phone opens it by itself as a captive portal
  ("Sign in to the network"); else open `http://10.94.173.1/`.
- **The page** shows *Set up Wi-Fi* at the top: pick your network (*Scan*), give its password, *Join*. The Link tests
  the network, switches to it and confirms it once it has an address (the same steps as the Bluetooth setup), then
  shows its new address. On a set-up Link it waits for the action button first (the purple blink), with a page
  password or without: the access point is open to anyone in range. A press stays good for 10 minutes of tries, so
  a mistyped password needs no second one.
- **Only the setup** is open there: the page, its status, the scan and the join (and the settings, read only,
  while the page has no password). Everything else answers 403 on the access point, with a page password or
  without (nothing there asks for it: it would cross an open network in clear); Home Assistant's API refuses
  connections from it, and the Link announces nothing on it. A phone counts as on the access point by its own
  address (10.94.173.0/28), whichever of the Link's addresses it opens: the USB gadget's 10.217.46.2, say, gets it
  nothing more. The access point carries IPv4 only (IPv6 off on `ap0`), and a packet on it that claims an address of
  another network is dropped (a strict reverse-path check). What
  stays reachable: the Sendspin player port (someone in range could play sound on a Link that is offline) and SSH
  (keys only).
- **The password travels unencrypted**: the access point is an open network, and the page is plain HTTP. As with the
  Bluetooth setup, use it where nobody you don't trust is in range, or set the Link up over Ethernet.
- **It goes away** a minute after the Link has a network again (Ethernet or Wi-Fi), at once when that network uses
  the access point's own 10.94.173.0/28, or when the setting *Setup Wi-Fi network* (settings page, *Setup without a
  network*) is off. The player checks that it really runs: one that failed to start (no Wi-Fi firmware, say) is tried
  again 5 minutes later, and one running without being wanted is stopped.

It runs on the Wi-Fi chip's own access-point interface (`ap0`, beside `wlan0`), with `wpa_supplicant` in AP mode and
`dnsmasq` for DHCP and DNS (`link-net ap start` / `ap stop`, one at a time, in order; the driver loads with the Wi-Fi
country of the settings). `dnsmasq` runs as its own user, which the root build makes (its package's install script
would). The access point starts without a scan (`ap_scan=2`): the driver answers a scan on its AP interface with
"busy", and once it has, for good, so a start that waited for one never came up (seen on the Link). A test join of
another network beside it (*Test Wi-Fi*, the join itself) leaves it running: checked on the Link, with the home network
on 5 GHz and the access point on channel 6. The MT7668 driver logged a warning for each action
frame a neighbour sent while it was on (about 15 a second); kernel patch 5005 puts that at TRACE.

## How it works

- **Bluetooth**: the MT7668's Bluetooth half (SDIO function 2) on mainline's `btmtksdio`, with two fixes in
  kernel patches [7001](../kernel/patches/7001-bluetooth-quirk-broken-local-LE-commands.patch) and [7002](../kernel/patches/7002-bluetooth-btmtksdio-mt7668.patch) ([kernel.md](kernel.md)). It uses the
  chip patch Fire OS's Wi-Fi firmware carries (the Wi-Fi firmware: [install.md](install.md#5-linux)), not
  linux-firmware's. `link-bt up` loads the modules the first time the setup is offered; the radio is powered
  only while it is.
- **The Link's side** ([daemon.md](daemon.md)): no BlueZ. `ble_peripheral.cpp` drives the controller through the
  kernel's management socket (LE only, not bondable, a static random address made from the Ethernet MAC: the
  EEPROM's public address may be the same on every unit), and serves the phone on an L2CAP socket on the ATT
  channel. `gatt_server.cpp` is a small GATT server (Generic Access and the Improv service); `improv.cpp` is the
  protocol and the rules above, a port of [echo-dot-assist](https://github.com/Gamer92000/echo-dot-assist)'s
  `hassmic/improv.c`, whose header explains each rule and the review behind it. The network change goes through
  `link-net` as the settings page's does: a test join beside the active interface (skipped when that is Wi-Fi),
  then a trial (`link-net apply`), confirmed only once `link-net online` sees an address on the interface in use,
  else taken back at once (`link-net revert`). One network change runs at a time: the page's save, confirm and
  test are refused while a phone's setup changes the network ("try again in a few minutes"), and the other way
  round.
- **A Link that stops**: the daemon switches the radio off at its start if one before it left it on (a crash), and
  brings the controller up again if it goes away or stops answering while the setup is offered (it asks the
  controller every 30 s).
- **Advertising**: flags, the Improv service UUID and its service data (state, capabilities) fill the 31 bytes;
  the name is in the scan response, which passive scanners (most Bluetooth proxies) do not ask for, hence the
  address in Home Assistant's list.
- **Capabilities**: identify, device info (`sendspin-link`, its version, `Echo Link`, the name) and the Wi-Fi scan
  (the strongest networks that fit one notification). No host name: the settings page sets that.
- **The MTU**: every phone and Bluetooth proxy tried so far asks for a large one (517). At the default 23 bytes the
  device info and the address would not fit in one notification; the stand-alone Improv apps on phones and the
  improv-wifi.com web client have not been tried yet (the Home Assistant app has).

Tests use two files on the Link, which only root can make: `/run/sendspin-link.improv-offline` makes the Link look
offline to the setup alone, and `/run/sendspin-link.improv-press` stands for a press of the button;
`/run/sendspin-link.improv-times` (read at the daemon's start) shortens the times: `"<oobe> <lost> <auth>
<provisioned> <online> <wait> <identify> [<link> <held>]"` seconds, by default `20 600 60 60 60 120 60 600 300`.
To try the open setup on a Link that has been on a network, also remove `/data/sendspin-link/config/been-online`.

`tests/improv_test.cpp` runs the rules with a stand-in radio (built with the fuzzers: `build-fuzz/tests/improv_test`,
about 25 s): the open and button-gated setups, the press, the time limits, a failed switch, and the GATT
server's limits.
