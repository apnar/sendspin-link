#!/usr/bin/env python3
"""Snapshots of the daemon's outward faces, so a refactor can prove it changed none of them.

    snapshot.py entities HOST PORT [KEYFILE]   Home Assistant's view: every entity (key, object id, name, kind,
                                              options, limits, unit, class, category, icon), sorted by key
    snapshot.py page URL [--values]            the settings page's JSON: /api/status and /api/settings as shapes
                                              (key and type); --values: the settings' values too (a fresh state
                                              folder's: the defaults)
    snapshot.py check NAME JSON-FILE ...       compare a fresh dump (stdin) with tests/snapshots/NAME.json

Values that differ between units or over time (addresses, levels, clocks, names) are never stored: only shapes.
Entities need aioesphomeapi (Home Assistant's library).
"""
import asyncio, json, os, sys, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))


def entities(host, port, keyfile=None):
    from aioesphomeapi import APIClient
    psk = open(keyfile).read().strip() if keyfile else None

    async def go():
        c = APIClient(host, int(port), None, noise_psk=psk)
        await asyncio.wait_for(c.connect(login=True), 10)
        ents, _ = await c.list_entities_services()
        await c.disconnect()
        out = []
        for e in sorted(ents, key=lambda e: e.key):
            d = {"kind": type(e).__name__, "key": e.key, "object_id": e.object_id, "name": e.name,
                 "icon": e.icon, "category": int(e.entity_category)}
            for f in ("options", "min_value", "max_value", "step", "unit_of_measurement", "device_class", "mode",
                      "accuracy_decimals", "state_class", "disabled_by_default"):
                v = getattr(e, f, None)
                if v is None or v == "" or v == []:
                    continue
                d[f] = v if isinstance(v, (int, float, str, list, bool)) else int(v)
            out.append(d)
        return out
    return asyncio.run(go())


def shape(v):
    if isinstance(v, dict):
        return {k: shape(x) for k, x in sorted(v.items())}
    if isinstance(v, bool):
        return "bool"
    if isinstance(v, (int, float)):
        return "number"
    if isinstance(v, str):
        return "string"
    if isinstance(v, list):
        return [shape(v[0])] if v else []
    return "null"


def page(url, values=False):
    get = lambda p: json.load(urllib.request.urlopen(url.rstrip("/") + p, timeout=10))
    st, se = get("/api/status"), get("/api/settings")
    # the settings' keys and the build's capabilities are fixed; their values are the owner's, except on a fresh
    # state folder (values: the defaults, which a refactor must not change either)
    return {"status": shape(st), "settings": {"caps": shape(se["caps"]),
                                              "settings": se["settings"] if values else sorted(se["settings"]),
                                              "network": sorted(se.get("network", {}))}}


def main():
    if sys.argv[1] == "entities":
        print(json.dumps(entities(*sys.argv[2:]), indent=1, ensure_ascii=False))
    elif sys.argv[1] == "page":
        print(json.dumps(page(sys.argv[2], values="--values" in sys.argv), indent=1))
    elif sys.argv[1] == "check":
        want = json.load(open(os.path.join(HERE, "snapshots", sys.argv[2] + ".json")))
        got = json.load(sys.stdin)
        if got == want:
            print(f"snapshot {sys.argv[2]}: unchanged")
            return
        a = json.dumps(want, indent=1, ensure_ascii=False).splitlines()
        b = json.dumps(got, indent=1, ensure_ascii=False).splitlines()
        import difflib
        print("\n".join(difflib.unified_diff(a, b, "snapshot", "now", lineterm="")))
        sys.exit(1)


if __name__ == "__main__":
    main()
