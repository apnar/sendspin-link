#!/usr/bin/env python3
"""Pair a sendspin-link player in Music Assistant with its pairing token.

sendspin-link writes the token to <state>/config/pairing-token (0600; /data/sendspin-link/config/pairing-token on the
Link) and never logs it.  This runs Music Assistant's own player setup flow over its WebSocket API and gives it the
token; nothing is printed of it.

  ssh root@<link> cat /data/sendspin-link/config/pairing-token | \\
      MA_TOKEN=<Music Assistant API token> python3 tools/ma-pair.py --url ws://<ma-host>:8095/ws <player id>

  <player id>  the client id sendspin-link logs at start ("client id ..."), which Music Assistant also uses as the
               player id
  MA_TOKEN     a Music Assistant API token (with Home Assistant's add-on/integration: the token of its
               music_assistant config entry)

Needs: pip install websockets
"""
import argparse
import asyncio
import json
import os
import sys

import websockets


def show(step):
    s = {k: step.get(k) for k in ("step_id", "type", "errors", "reason")}
    print(json.dumps(s))


async def pair(url, token, player_id, pairing):
    async with websockets.connect(url, max_size=None) as ws:
        await ws.recv()   # the server's hello
        n = 0

        async def cmd(c, **args):
            nonlocal n
            n += 1
            mid = str(n)
            await ws.send(json.dumps({"message_id": mid, "command": c, "args": args}))
            while True:
                m = json.loads(await ws.recv())
                if m.get("message_id") == mid:
                    if "error_code" in m:
                        raise SystemExit(f"error {m.get('error_code')}: {m.get('details')}")
                    return m.get("result")

        await cmd("auth", token=token)
        step = await cmd("config/players/setup", player_id=player_id)
        show(step)
        for _ in range(8):
            t, sid = step.get("type"), step.get("step_id")
            if t in ("finish", "abort", "done") or step.get("reason"):
                break
            if t == "form" and sid == "select_method":
                opts = [o.get("value") for e in step.get("entries", []) for o in (e.get("options") or [])]
                key = step["entries"][0]["key"]
                val = next((o for o in opts if "token" in str(o) or "psk" in str(o).lower()), opts[0] if opts else None)
                step = await cmd("config/flows/submit", flow_id=step["flow_id"], values={key: val})
            elif t == "form" and sid == "enter_token":
                if step.get("errors"):
                    await cmd("config/flows/abort", flow_id=step["flow_id"])
                    raise SystemExit("token rejected")
                step = await cmd("config/flows/submit", flow_id=step["flow_id"], values={"pairing_token": pairing})
            elif t == "progress":
                await asyncio.sleep(3)
                step = await cmd("config/flows/get", flow_id=step["flow_id"])
            else:
                await cmd("config/flows/abort", flow_id=step["flow_id"])
                raise SystemExit(f"unexpected step {sid!r} ({t}): aborted")
            show(step)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--url", required=True, help="Music Assistant's WebSocket API, e.g. ws://music-assistant:8095/ws")
    ap.add_argument("player_id")
    a = ap.parse_args()
    token = os.environ.get("MA_TOKEN")
    if not token:
        raise SystemExit("MA_TOKEN (a Music Assistant API token) is required")
    pairing = sys.stdin.read().strip()
    if not pairing:
        raise SystemExit("the pairing token goes on stdin")
    asyncio.run(pair(a.url, token, a.player_id, pairing))


if __name__ == "__main__":
    main()
