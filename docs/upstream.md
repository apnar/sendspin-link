# Upstream: bugs worked around here, and reports to make

What this project works around in other projects' code, so each workaround can go once the project fixes it. The
reports below are drafts: **none has been filed yet**. Each workaround's code names this file.

| Project | Problem | Workaround here | Report |
|---|---|---|---|
| [sendspin-cpp](https://github.com/Sendspin/sendspin-cpp) | `SendspinClient::stop()` sends `client/goodbye` (shutdown) but then closes the socket without a WebSocket close frame: Music Assistant logs `close_code=1006` at every stop of the player (seen 2026-12-13 and 14). Usually harmless (the goodbye arrives and it dials back within seconds), but once (2026-12-14) it never registered the new connection until the next restart | the mDNS cycle after a lost connection, as a fallback ([daemon.md](daemon.md#discovery)) | draft 1, to file with the log |
| sendspin-cpp | the file persistence provider is only an example (`examples/common`), which the build does not export | a copy in `src/third_party/` | draft 2 |
| Music Assistant ([aiosendspin](https://github.com/Sendspin/aiosendspin)) | a connection that ends with no goodbye and no playback counts as a finished session: no redial, and mDNS updates of the same service are ignored until it is removed and added (`_ended_without_redial` in `server/server.py`, still so on 2026-12-13) | the mDNS cycle after a lost connection, logged on each use ([daemon.md](daemon.md#discovery)) | draft 3 |
| Home Assistant ([`improv_ble`](https://github.com/home-assistant/core/tree/dev/homeassistant/components/improv_ble)) | when the Bluetooth link drops during provisioning, the config flow stays on "provisioning" | none possible on the device: it finishes on its own; close the flow and retry ([setup-from-a-phone.md](setup-from-a-phone.md)) | draft 4 |
| Linux (Bluetooth) | the MT7668's firmware lists none of its LE commands; its two-part ROM patch | kernel patches 7001 and 7002 ([kernel.md](kernel.md#bluetooth)) | to be put in kernel style and sent to linux-bluetooth |

## Draft 1: sendspin-cpp, a close frame on stop

The pinned version (58c3662) sends a goodbye with reason `shutdown` before it closes, which fixed the missing
redial after a restart; the close frame itself is still missing (Music Assistant's log, 2026-12-13 and 14).

> **stop() ends server connections without a WebSocket close frame**
>
> When a player built on sendspin-cpp stops (`SendspinClient::stop()`, e.g. a restart for new settings), it sends
> `client/goodbye` (reason `shutdown`), but the server's WebSocket then sees the connection end with code 1006
> instead of a normal close (1000/1001). The goodbye usually makes this harmless, but once the server did not
> register the player's next connection until it restarted again. Expected: a close frame (1001 "going away") on
> each open connection after the goodbye and before the socket closes.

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
> connection drops without a `client/goodbye` (a network cut, a crash, a power cut) while nothing is playing, the
> server does not dial it again, and ignores the player's mDNS announcements for the same service until the
> service is removed and added again: `_ended_without_redial()` in `aiosendspin/server/server.py` treats
> `goodbye_reason is None and not conn._closing` like an explicit no-redial goodbye, and `_block_mdns_redial`
> keeps the block until a removal. A player cut off for 15 minutes was never dialled again; withdrawing the service
> (a goodbye) and announcing it again brings the server back within a minute. (A clean stop with a `shutdown`
> goodbye, and any drop while playing, are redialled as expected.)
> Expected: a dropped connection is not a decision by either side, so a player that re-announces (or answers a
> fresh query) after one is dialled again, perhaps with a back-off; only the explicit no-redial goodbyes
> (`another_server`, `user_request`, `unauthorized`, `pairing_required`, `unpaired`) should block it.

## Draft 4: Home Assistant improv_ble, a dropped link during provisioning

> **Improv BLE config flow hangs on "provisioning" when the Bluetooth link drops**
>
> If the BLE connection to the device drops after the Wi-Fi credentials are sent (the device's radio is busy
> joining the network: Wi-Fi and Bluetooth share it on combo chips), the flow stays on "provisioning" indefinitely.
> The device finishes on its own (it joins the network and is then discovered over mDNS), but the flow never ends.
> Expected: the flow notices the disconnect (or times out) and offers to retry, or ends with a message that the
> device may have joined anyway.

## Draft 5: Music Assistant, a removed player's device is never paired again

> **Re-pairing a Sendspin device after its player was removed needs a provider reload**
>
> Removing a paired Sendspin player drops the server's pairing record (`on_protocol_removed`), but the device
> still holds its own record of that server. When the device next connects, it refuses the now-unpaired server,
> the provider files it under `_refused_here`, and nothing dials it again: Home Assistant's auto-pairing
> (`HassAutoPairer`) waits for a client that is "announced and connected here unpaired", which this one never is.
> Only a reload of the Sendspin provider clears the refusal. Seen with an encrypted player adopted again in Home
> Assistant after its Music Assistant player had been removed.
> Expected: a removed player's device can be paired again without a reload, for example by dialling a device that
> refused a server whose pairing was just removed, or by offering the pairing flow for a refused device.
