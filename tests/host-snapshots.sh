#!/bin/sh
# The host build's Home Assistant entities and page shapes against tests/snapshots (update: rewrite them).
#   tests/host-snapshots.sh [update]          needs build-host/sendspin-link and aioesphomeapi (PY=python)
set -eu
cd "$(dirname "$0")/.."
PY=${PY:-python3}
BIN=${BIN:-build-host/sendspin-link}
D=$(mktemp -d)
"$BIN" -m -p 18939 -w 18091 -e 16063 -d "$D" >"$D/log" 2>&1 &
P=$!
trap 'kill $P 2>/dev/null; wait $P 2>/dev/null; rm -rf "$D"' EXIT
i=0; until "$PY" -c "import socket; socket.create_connection(('127.0.0.1', 16063), 1)" 2>/dev/null; do
    i=$((i + 1)); [ $i -lt 50 ] || { echo "daemon did not start"; cat "$D/log"; exit 1; }; sleep 0.1
done
"$PY" tests/snapshot.py entities 127.0.0.1 16063 >"$D/ent.json"
"$PY" tests/snapshot.py page http://127.0.0.1:18091 --values >"$D/page.json"
if [ "${1:-}" = update ]; then
    cp "$D/ent.json" tests/snapshots/ha-entities-host.json; cp "$D/page.json" tests/snapshots/page-host.json
    echo "host snapshots updated"
else
    "$PY" tests/snapshot.py check ha-entities-host <"$D/ent.json"
    "$PY" tests/snapshot.py check page-host <"$D/page.json"
fi
