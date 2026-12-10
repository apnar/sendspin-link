#!/usr/bin/env python3
"""The ESPHome API (src/esphome_api.cpp) against aioesphomeapi, the library Home Assistant's esphome integration uses.

Runs the host build (build-host/sendspin-link) with its own state folder and ports, then as Home Assistant would:
plaintext before a key, device info and capabilities (Sendspin's client id), entities and states, commands that
change settings.conf, the key provisioned over a zero-PSK connection, plaintext and wrong keys refused afterwards,
the pairing token only over the keyed link, the key cleared.

    python3 tests/esphome_api_test.py [path to sendspin-link]   (needs aioesphomeapi)
"""
import asyncio, base64, os, shutil, signal, subprocess, sys, tempfile, time

from aioesphomeapi import (APIClient, ZERO_NOISE_PSK, RequiresEncryptionAPIError, InvalidEncryptionKeyAPIError,
                           SelectInfo, NumberInfo, SwitchInfo, ButtonInfo, BinarySensorInfo, SensorInfo)

BIN = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "build-host", "sendspin-link")
PORT, WEB, SS = 16053, 18081, 18929
fails = 0


def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what)
    if not cond:
        fails += 1


async def wait_for(pred, secs=3.0):
    end = time.monotonic() + secs
    while time.monotonic() < end:
        if pred():
            return True
        await asyncio.sleep(0.05)
    return pred()


async def main(state):
    # 1. plaintext, no key yet
    cli = APIClient("127.0.0.1", PORT, None)
    await asyncio.wait_for(cli.connect(login=True), 5)
    info = await cli.device_info()
    check(info.name.startswith("echo-link-") and len(info.name) == len("echo-link-") + 6, f"node name {info.name}")
    check(info.friendly_name == "Echo Link", "friendly name")
    check(info.project_name == "sendspin-link.Echo Link", f"project name {info.project_name}")
    check(info.webserver_port == WEB, "web server port")
    check(info.api_encryption_supported and info.api_encryption_provisionable, "encryption provisionable")
    caps = await cli.device_capabilities() if hasattr(cli, "device_capabilities") else None
    if caps is not None:
        ss = getattr(caps, "sendspin", None)
        check(ss is not None and ss.client_id and ss.feature_flags & 1, "capabilities: Sendspin client id, PAIRING_TOKEN")
    ents, _ = await cli.list_entities_services()
    by = {e.object_id: e for e in ents}
    check(isinstance(by.get("maximum_volume"), NumberInfo) and by["maximum_volume"].max_value == 100, "number: maximum volume")
    check(isinstance(by.get("line_in_streaming"), SwitchInfo), "switch: line-in streaming")
    check(isinstance(by.get("input_signal"), BinarySensorInfo), "binary sensor: input signal")
    check(isinstance(by.get("input_level"), SensorInfo) and by["input_level"].unit_of_measurement == "dBFS", "sensor: input level")
    check(isinstance(by.get("restart"), ButtonInfo), "button: restart")
    states = {}
    cli.subscribe_states(lambda s: states.__setitem__(s.key, s))
    check(await wait_for(lambda: by["maximum_volume"].key in states), "states arrive")
    check(abs(states[by["maximum_volume"].key].state - 100) < 0.01, "maximum volume 100")
    cli.number_command(by["maximum_volume"].key, 70)
    check(await wait_for(lambda: abs(states[by["maximum_volume"].key].state - 70) < 0.01), "number command: state follows")
    check(await wait_for(lambda: "max_volume=70" in open(os.path.join(state, "settings.conf")).read()), "number command saved")
    cli.number_command(by["maximum_volume"].key, 5)       # out of range: refused, the old state sent back
    await asyncio.sleep(0.5)
    check(abs(states[by["maximum_volume"].key].state - 70) < 0.01, "out-of-range number refused")
    tok = await cli.sendspin_pairing_token() if hasattr(cli, "sendspin_pairing_token") else None
    if tok is not None:
        check(not getattr(tok, "token", ""), "no pairing token over plaintext")
    # the page's change reaches Home Assistant
    import urllib.request
    req = urllib.request.Request(f"http://127.0.0.1:{WEB}/api/settings", data=b"signal_hold=42",
                                 headers={"X-Sendspin-Link": "1"})
    urllib.request.urlopen(req, timeout=5).read()
    check(await wait_for(lambda: abs(states[by["silence_before_stopped"].key].state - 42) < 0.01), "page change pushed to HA")
    key = base64.b64encode(os.urandom(32))
    check(await asyncio.wait_for(cli.noise_encryption_set_key(key), 5) is False, "key refused over plaintext")
    await cli.disconnect()

    # 2. adoption: zero PSK sets the key
    prov = APIClient("127.0.0.1", PORT, None, noise_psk=ZERO_NOISE_PSK)
    await asyncio.wait_for(prov.connect(login=True), 5)
    check(await asyncio.wait_for(prov.noise_encryption_set_key(key), 5) is True, "key accepted over the zero-PSK link")
    await prov.disconnect()
    check(os.path.exists(os.path.join(state, "esphome-key")) and oct(os.stat(os.path.join(state, "esphome-key")).st_mode & 0o777) == "0o600",
          "key stored 0600")

    # 3. only the key gets in now
    for psk, err, what in ((None, RequiresEncryptionAPIError, "plaintext"), (ZERO_NOISE_PSK, InvalidEncryptionKeyAPIError, "zero PSK"),
                           (base64.b64encode(os.urandom(32)).decode(), InvalidEncryptionKeyAPIError, "another key")):
        try:
            c = APIClient("127.0.0.1", PORT, None, noise_psk=psk)
            await asyncio.wait_for(c.connect(login=True), 5)
            ok = False
            await c.disconnect()
        except err:
            ok = True
        except Exception as e:  # noqa
            print("   ", type(e).__name__, e)
            ok = False
        check(ok, f"{what} refused once keyed")
    enc = APIClient("127.0.0.1", PORT, None, noise_psk=key.decode())
    await asyncio.wait_for(enc.connect(login=True), 5)
    info = await enc.device_info()
    check(not info.api_encryption_provisionable, "keyed: no longer provisionable")
    if hasattr(enc, "sendspin_pairing_token"):
        tok = await enc.sendspin_pairing_token()
        want = open(os.path.join(state, "pairing-token")).read().strip()
        check(getattr(tok, "token", "") == want, "pairing token over the keyed link")
    ents, _ = await enc.list_entities_services()
    by = {e.object_id: e for e in ents}
    states = {}
    enc.subscribe_states(lambda s: states.__setitem__(s.key, s))
    check(await wait_for(lambda: by["line_in_streaming"].key in states), "keyed: states arrive")
    # 3b. connections left silent mid-handshake (anyone on the LAN can open them) neither hold up nor lock out
    #     Home Assistant: four of them fill every slot, a keyed client still gets in, the established one stays
    stalled = []
    for _ in range(4):
        r, w = await asyncio.open_connection("127.0.0.1", PORT)
        w.write(b"\x01")                    # the start of a Noise frame, then nothing
        await w.drain()
        stalled.append(w)
    await asyncio.sleep(0.3)
    late = APIClient("127.0.0.1", PORT, None, noise_psk=key.decode())
    try:
        await asyncio.wait_for(late.connect(login=True), 5)
        check((await late.device_info()).name != "", "keyed client gets in past four stalled connections")
        await late.disconnect()
    except Exception as e:
        print("   ", type(e).__name__, e)
        check(False, "keyed client gets in past four stalled connections")
    check((await enc.device_info()).name != "", "the established connection was not dropped")
    for w in stalled:
        w.close()
    # 4. Home Assistant deletes the device: an empty key
    check(await asyncio.wait_for(enc.noise_encryption_set_key(b""), 5) is True, "empty key accepted from the keyed link")
    await enc.disconnect()
    check(await wait_for(lambda: not os.path.exists(os.path.join(state, "esphome-key"))), "key file removed")
    c = APIClient("127.0.0.1", PORT, None)
    await asyncio.wait_for(c.connect(login=True), 5)
    check((await c.device_info()).api_encryption_provisionable, "plaintext again, provisionable")
    await c.disconnect()


def run():
    state = tempfile.mkdtemp(prefix="ssl-esphome-")
    log = open(os.path.join(state, "log"), "w")
    p = subprocess.Popen([BIN, "-m", "-p", str(SS), "-w", str(WEB), "-e", str(PORT), "-d", state], stdout=log, stderr=log)
    try:
        time.sleep(1.0)
        asyncio.run(asyncio.wait_for(main(state), 60))
    finally:
        p.send_signal(signal.SIGTERM)
        try:
            p.wait(5)
        except subprocess.TimeoutExpired:
            p.kill()
        log.close()
        if fails:
            print(open(os.path.join(state, "log")).read()[-3000:])
        shutil.rmtree(state, ignore_errors=True)
    print("all passed" if not fails else f"{fails} failed")
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    run()
