#!/bin/bash
# hauptplatine.sh <Version> <Ordner mit rocket.json und rocket_app.bin>: prüft Standby und Datei, lädt hoch, spielt auf, sieht nach
F=$(cd "$2" && pwd); H=${ROCKET:-http://rocket.local}/api/v1; V=$1; CRC=$(python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["crc"] if d["version"]==sys.argv[2] else "")' "$F/rocket.json" "$V")
[[ "$CRC" =~ ^[0-9A-F]{8}$ ]] || { echo "keine Freigabe $V"; exit 1; }
zst() { curl -4 -s -m 12 --retry 3 --retry-delay 1 $H/zustand | python3 -c "
import json,sys
j=json.load(sys.stdin); g=j['regel']; a=[k for k,v in g['ausgaenge'].items() if v]
print(j['zeit'][11:19],[f['nr'] for f in g['fehler']],g['zustand']['text'],g['temperatur']['kaffee'],g['temperatur']['dampf'],a,'Hebel',g['eingaenge']['hebel'],g['stm32']['firmware'])
sys.exit(0 if g['zustand']['nr']==3 and not a and not g['eingaenge']['hebel'] else 1)"; }
sw() { curl -4 -s -m 12 --retry 3 --retry-delay 1 $H/platine/software; }
zst || { echo "nicht in Standby"; exit 1; }
curl -4 -s -m 40 -X POST -H 'X-Dateiname: rocket_app.bin' -H 'Content-Type: application/octet-stream' --data-binary @"$F/rocket_app.bin" $H/platine/software/datei; echo
sw | python3 -c "
import json,sys
d=json.load(sys.stdin); sys.exit(0 if d['datei'] and [d['datei']['version'],d['datei']['crc']]==sys.argv[1:] and d['update']['moeglich'] else 1)" "$V" "$CRC" || { echo "Datei passt nicht"; exit 1; }
zst || { echo "nicht mehr in Standby"; exit 1; }
curl -4 -s -m 15 -X POST -H 'Content-Type: application/json' -d '{"quelle":"datei"}' $H/platine/software/aktualisieren; echo
for i in $(seq 40); do sleep 1; sw | python3 -c "
import json,sys
d=json.load(sys.stdin); l=d['lauf']; print(d['modus'],l and (l['schritt'],l['prozent']),d['laeuft']); sys.exit(0 if l and l['schritt'] in ('fertig','fehler') else 1)" && break; done
sleep 2; zst; sw | grep -q "\"laeuft\":{\"version\":\"$V\",\"crc\":\"$CRC\"" && echo "OK $V läuft"
