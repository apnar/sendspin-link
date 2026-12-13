# Upstream: bugs worked around here, and reports to make

What this project works around in other projects' code, so each workaround can go once the project fixes it. The
reports below are drafts: **none has been filed yet**. Each workaround's code names this file.

| Project | Problem | Workaround here | Report |
|---|---|---|---|
| [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp) | `SendspinClient::stop()` closes the server's sockets without a WebSocket close frame, so the server sees code 1006 (abnormal) on every restart | the mDNS withdraw-and-announce cycle after a start with no server ([daemon.md](daemon.md#discovery)) | draft 1 |
| sendspin-cpp | the file persistence provider is only an example (`examples/common`), which the build does not export | a copy in `src/third_party/` | draft 2 |
| Music Assistant ([aiosendspin](https://github.com/Sendspin/aiosendspin)) | a connection that ends with no goodbye and no playback counts as a finished session: no redial, and mDNS updates of the same service are ignored until it is removed and added | the same mDNS cycle after a lost connection | draft 3 |
| Home Assistant ([`improv_ble`](https://github.com/home-assistant/core/tree/dev/homeassistant/components/improv_ble)) | when the Bluetooth link drops during provisioning, the config flow stays on "provisioning" | none possible on the device: it finishes on its own; close the flow and retry ([setup-from-a-phone.md](setup-from-a-phone.md)) | draft 4 |
| Linux (Bluetooth) | the MT7668's firmware lists none of its LE commands; its two-part ROM patch | kernel patches 7001 and 7002 ([kernel.md](kernel.md#bluetooth)) | to be put in kernel style and sent to linux-bluetooth |

## Draft 1: sendspin-cpp, a close frame on stop

> **stop() ends server connections without a WebSocket close frame**
>
> When a player built on sendspin-cpp stops (`SendspinClient::stop()`, e.g. a restart for new settings), the
> server's WebSocket sees the connection end with code 1006 instead of a normal close (1000/1001). aiosendspin then
> treats the player as gone without a goodbye and does not dial it again when it comes back (see the aiosendspin
> report). Expected: a close frame (1001 "going away") on each open connection before the sockets close, ideally
> after a `client/goodbye`.

## Draft 2: sendspin-cpp, the persistence provider as part of the library

> **Export `FilePersistenceProvider` (examples/common) from the library**
>
> Hosts outside ESP-IDF need a persistence provider, and the example's is exactly what a Linux player needs. It is
> under `examples/common/` and not part of any target, so a consumer has to copy it or compile it from the
> submodule's examples. Could it move into the library (or an optional `sendspin_host` target)?

## Draft 3: Music Assistant / aiosendspin, redialling a player that came back

> **A player that drops without a goodbye is never dialled again**
>
> Seen with a Sendspin player that announces `_sendspin._tcp` over mDNS (server-initiated connections). When its
> connection drops without a `client/goodbye` (a network cut, a reboot, a power cut, or a 1006 close) while nothing
> is playing, Music Assistant does not dial it again, and ignores the player's mDNS announcements for the same
> service until the service is removed and added again. A Link cut off for 15 minutes was never dialled again;
> withdrawing the service (a goodbye) and announcing it again brings Music Assistant back within a minute.
> Expected: a player that re-announces (or answers a fresh query) after a dropped connection is dialled again,
> perhaps with a back-off; only an explicit `unpaired` goodbye should block it.

## Draft 4: Home Assistant improv_ble, a dropped link during provisioning

> **Improv BLE config flow hangs on "provisioning" when the Bluetooth link drops**
>
> If the BLE connection to the device drops after the Wi-Fi credentials are sent (the device's radio is busy
> joining the network: Wi-Fi and Bluetooth share it on combo chips), the flow stays on "provisioning" indefinitely.
> The device finishes on its own (it joins the network and is then discovered over mDNS), but the flow never ends.
> Expected: the flow notices the disconnect (or times out) and offers to retry, or ends with a message that the
> device may have joined anyway.
