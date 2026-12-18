#!/bin/sh
# A Link's Home Assistant entities and page shapes against tests/snapshots (update: rewrite them).
#   tests/link-snapshots.sh ADDRESS KEYFILE [update]     KEYFILE: a copy of the Link's
#   /data/sendspin-link/config/esphome-key (when Home Assistant has set one; "" otherwise); needs aioesphomeapi
set -eu
cd "$(dirname "$0")/.."
PY=${PY:-python3}
A=$1 K=${2:-} D=$(mktemp -d)
trap 'rm -rf "$D"' EXIT
# shellcheck disable=SC2086  # (no key file: no argument)
"$PY" tests/snapshot.py entities "$A" 6053 $K >"$D/ent.json"
"$PY" tests/snapshot.py page "http://$A" >"$D/page.json"
if [ "${3:-}" = update ]; then
    cp "$D/ent.json" tests/snapshots/ha-entities-link.json; cp "$D/page.json" tests/snapshots/page-link.json
    echo "Link snapshots updated"
else
    "$PY" tests/snapshot.py check ha-entities-link <"$D/ent.json"
    "$PY" tests/snapshot.py check page-link <"$D/page.json"
fi
