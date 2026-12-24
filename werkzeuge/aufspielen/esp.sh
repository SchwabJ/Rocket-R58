#!/bin/bash
# esp.sh <Abbild.bin>: ESP über WLAN bespielen, nur im Standby mit allen Ausgängen aus, danach nachsehen
H=${ROCKET:-http://rocket.local}/api/v1; B=$1
stand() { curl -4 -s -m 12 --retry 3 --retry-delay 1 $H/zustand | python3 -c "
import json,sys
j=json.load(sys.stdin); r=j['regel']; a=[k for k,v in r['ausgaenge'].items() if v]
print(j['zeit'][11:19],r['zustand']['text'],r['temperatur']['kaffee'],r['temperatur']['dampf'],a,[f['nr'] for f in r['fehler']],r['stm32']['firmware'])
sys.exit(0 if r['zustand']['text']=='Standby' and not a else 1)"; }
stand || { echo "nicht im Standby"; exit 1; }
curl -4 -s -m 12 --retry 3 --retry-delay 1 $H/platine/einrichtung | python3 -c "
import json,sys
sys.exit(any(s['stand']=='laeuft' for s in json.load(sys.stdin)['schritte']))" || { echo "Probe läuft"; exit 1; }
curl -4 -s -m 240 -X POST -H 'Content-Type: application/octet-stream' --data-binary @"$B" -w ' HTTP %{http_code} %{time_total} s\n' $H/admin/ota || { echo "Übertragung gescheitert"; exit 1; }
sleep 6
for i in $(seq 20); do s=$(curl -4 -s -m 12 $H/system) && [ -n "$s" ] && break; sleep 1.5; done
echo "$s" | python3 -c "import json,sys; j=json.load(sys.stdin)['n']; print('Version',j['fw'],'läuft seit',j['laufzeit_s'],'s, frei',j['heap_frei'],'WLAN',j['wlan']['rssi'])"
echo 'Mindestens 90 s nicht ausschalten, sonst kommt die alte Software zurück'
sleep 3; stand; curl -4 -s -m 12 --retry 3 --retry-delay 1 $H/platine/einrichtung | python3 -c "
import json,sys
print([(s['id'],s['stand']) for s in json.load(sys.stdin)['schritte']])"
