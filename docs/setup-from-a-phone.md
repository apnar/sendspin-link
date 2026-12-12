# Setting the Link up from a phone

A Link with no network can be put onto your Wi-Fi from the Home Assistant app, over Bluetooth. It uses
[Improv Wi-Fi](https://www.improv-wifi.com/ble/), the protocol ESPHome devices and Home Assistant's Voice Preview
Edition use. Home Assistant's own Improv integration does the same from a Bluetooth adapter or proxy near the
Link.

> **The short version.** In the Home Assistant app: **Settings › Devices & services › Add device**, pick the Link
> (it may show as its Bluetooth address, `F0:…`), pick your Wi-Fi and type its password. On a Link that was set
> up before and lost its network, the app then asks for the action button: press it then, and only then.

A Link with an Ethernet cable needs none of this: it is on the network the moment it has an address.

## When the Link offers it

| The Link | Offers the setup | Needs the action button |
|---|---|---|
| **Not set up** (Home Assistant has not adopted it, and the settings page has no password), no network | after 20 s without a network | no |
| **Set up**, lost its network (a new router, you moved) | after 10 minutes without a network | yes, a press |
| **On a network** (Ethernet or Wi-Fi) | no; Bluetooth is off | |

"No network" means no IPv4 address on Ethernet or Wi-Fi with a link up. The setting **Setup from a phone ›
Offer the setup** on the settings page (`improv` in `settings.conf`) turns it off altogether; Bluetooth then
never comes on.

What the ring shows meanwhile:

| Ring | Meaning |
|---|---|
| the action button breathes blue, slowly | the Link offers its setup |
| the button pulses blue and a light runs round the ring | a phone is connected and **waits for the action button** |
| two green flashes of the button | the press was taken for the phone |
| a bright light spins round the ring for 3 s | *identify*, asked for by the app |

## A new or reset Link

1. In the Home Assistant app: **Settings › Devices & services › Add device**. The Link shows up as "Improv via
   BLE"; Home Assistant also finds it by itself when one of its Bluetooth adapters or proxies is in range.
2. Pick your Wi-Fi network (the app may offer the networks the Link sees) and type its password.
3. The Link joins the network beside whatever it had, and only if that works (an address, the router answering)
   saves it, as the settings page's *Test* and *Save* do. A wrong password is reported back and nothing is
   saved. WPA2, WPA3 and open networks work.
4. The app gets the settings page's address. Home Assistant then discovers the Link as an ESPHome device: add it.

## A Link that lost its network

A Link that is set up takes a new network only after a press of its action button. That way nobody passing by
can move it onto their network.

1. **Connect with the app first**, as above. The ring then shows that a phone waits for the button.
2. **Press the action button while the ring shows that**, and only when your own app has asked for it. The press
   is good for one change of network within a minute.
3. The app goes on by itself: the Link joins the network, saves it and reports its address.

Until the press, a connected phone gets the Link's name and can make it identify itself (once a minute), nothing
else: not even the list of networks.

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
| The change of network worked | ends the connection a minute later; Bluetooth goes off |
| The change failed (a wrong password, no address) | goes on offering the setup; try again from the app |
| The network came back by itself | ends the connection after a minute on the network; Bluetooth goes off |
| Home Assistant adopted the Link during its first setup | ends the connection once the setup's own steps are done |

Home Assistant's Improv client ends its own connection 90 s after it last heard anything, and connects again for
its next step. Between those connections the ring stops showing the wait: a press then is the button's usual one.

## How it works

- **Bluetooth**: the MT7668's Bluetooth half (SDIO function 2) on mainline's `btmtksdio`, with two fixes in
  [kernel patch 7001](../kernel/patches/7001-bluetooth-mt7668.patch) ([kernel.md](kernel.md)). It uses the
  chip patch Fire OS's Wi-Fi firmware carries (the [Wi-Fi firmware](install.md#wi-fi-firmware) step), not
  linux-firmware's. `link-bt up` loads the modules the first time the setup is offered; the radio is powered
  only while it is.
- **The Link's side** ([daemon.md](daemon.md)): no BlueZ. `ble_peripheral.cpp` drives the controller through the
  kernel's management socket (LE only, not bondable, a static random address made from the Ethernet MAC: the
  EEPROM's public address may be the same on every unit), and serves the phone on an L2CAP socket on the ATT
  channel. `gatt_server.cpp` is a small GATT server (Generic Access and the Improv service); `improv.cpp` is the
  protocol and the rules above, a port of [echo-dot-assist](https://github.com/Gamer92000/echo-dot-assist)'s
  `hassmic/improv.c`, whose header explains each rule and the review behind it. The network change goes through
  `link-net` as the settings page's does: a test join, then a trial that is confirmed at once.
- **Advertising**: flags, the Improv service UUID and its service data (state, capabilities) fill the 31 bytes;
  the name is in the scan response, which passive scanners (most Bluetooth proxies) do not ask for, hence the
  address in Home Assistant's list.
- **Capabilities**: identify, device info (`sendspin-link`, its version, `Echo Link`, the name) and the Wi-Fi scan
  (the strongest networks that fit one notification). No host name: the settings page sets that.

Tests use two files on the Link, which only root can make: `/run/sendspin-link.improv-offline` makes the Link look
offline to the setup alone, and `/run/sendspin-link.improv-press` stands for a press of the button;
`/run/sendspin-link.improv-times` (read at the daemon's start) shortens the times: `"<oobe> <lost> <auth>
<provisioned> <online> <wait> <identify>"` seconds, by default `20 600 60 60 60 120 60`.
