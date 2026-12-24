#!/bin/bash
# Den ESP32-S3-Zero für die Originalplatine flashen (Schritt 4.2 in docs/anleitung/aufsetzen.md). Baut nicht selbst.
#   ./flashen_platine.sh pruefen   nur die Dateien prüfen, ohne Gerät
#   ./flashen_platine.sh           prüfen und flashen. Hängt die Z1 an CN4: Netzstecker gezogen, nichts an CNP
# Anders als flashen.sh nimmt es genau den Bau mit Sendefreigabe und der Partition „platine“,
# spielt nur auf den Zero mit dieser MAC und startet ihn ohne Hard-Reset neu.
set -euo pipefail
cd "$(dirname "$0")"
ZERO=02:00:00:00:00:53
ZERO=$(python3 ../../werkzeuge/bdm_leser/boards.py ZERO $ZERO) || exit 1
BAU=build_cn4_senden
KONFIG=$BAU/config/sdkconfig.h   # womit wirklich gebaut wurde
FREIGABE=../original/bau/freigabe
stopp() { echo "STOPP: $*" >&2; exit 1; }

for d in "$BAU/rocket_n.bin" "$BAU/flash_args" "$KONFIG" "$FREIGABE/rocket.json" "$FREIGABE/rocket_app.bin"; do
  [ -f "$d" ] || stopp "$d fehlt. Erst „make freigabe“ in firmware/original, dann den ESP bauen."
done
for z in "N_BOARD_TRAEGER_ZERO 1" "N_SENDEFREIGABE_MASCHINE 1" "N_BRUECKE_DISPLAY_KEINS 1" "ESP_PHY_MAX_WIFI_TX_POWER 11" \
  "BOOTLOADER_WDT_DISABLE_IN_USER_CODE 1" "ESP_TASK_WDT_PANIC 1" "ESP_TASK_WDT_TIMEOUT_S 30"; do
  grep -qx "#define CONFIG_$z" "$KONFIG" || stopp "Falsch gebaut, es fehlt CONFIG_$z (sdkconfig.defaults.traeger_cn4 und .senden, mit set-target)."
done
! grep -q '^N_PROBE_HAENGER:[^=]*=1' "$BAU/CMakeCache.txt" || stopp "Das ist das Probe-Abbild, das absichtlich hängt. Mit -D N_PROBE_HAENGER=0 neu bauen."
W=../../werkzeuge
neuer=$(find main components web CMakeLists.txt dependencies.lock partitions_cn4.csv ../gemeinsam/*.[ch] ../../protokoll/erzeugt $W/bdm_loescher/kern \
  $W/bdm_schreiber/kern $W/bdm_leser/kern $W/bdm_leser/esp/components/bdm_kern/port sdkconfig.defaults{,.oktal,.traeger,.traeger_cn4,.senden} "$KONFIG" \
  -type f ! -name '*.md' ! -name '.*' ! -path '*/__pycache__/*' -newer "$BAU/rocket_n.bin" | head -3)
[ -z "$neuer" ] || stopp "Der ESP-Bau ist älter als sein Quelltext, neu bauen: $neuer"
cnp=$(mktemp)
trap 'rm -f "$cnp"' EXIT
python3 ../../werkzeuge/bdm_loescher/abbild_esp.py "$cnp" || stopp "Der Freigabe-Bau ist unvollständig."
python3 -I - "$BAU" "$FREIGABE" "$cnp" <<'P' || stopp "Der ESP-Bau passt nicht zum Freigabe-Bau der Hauptplatine."
import json, pathlib, sys
bau, frei, cnp = map(pathlib.Path, sys.argv[1:])
app, j = (frei / "rocket_app.bin").read_bytes(), json.loads((frei / "rocket.json").read_text())
esp, erstes = (bau / "rocket_n.bin").read_bytes(), cnp.read_bytes()
# Zweimal enthalten: fürs Update über CN4 und im Paket fürs erste Aufspielen. Beide müssen stimmen
if erstes not in esp or app not in esp.replace(erstes, b""):
    sys.exit("Im ESP-Abbild steckt eine andere Software für die Hauptplatine. ESP neu bauen.")
if b"platine\0" not in (bau / "partition_table/partition-table.bin").read_bytes():
    sys.exit("Die Partition „platine“ fehlt.")
print(f"Dateien in Ordnung. Hauptplatine: Version {j['version']}, Prüfsumme {j['crc']}")
P
[ "${1:-}" != pruefen ] || exit 0
[ $# = 0 ] || stopp "Unbekannter Befehl: $1"

command -v idf.py > /dev/null || { set +u; . ~/esp/esp-idf/export.sh > /dev/null; set -u; }
ports=$(ls /dev/cu.usbmodem* 2> /dev/null || true)
[ "$(printf '%s' "$ports" | grep -c .)" = 1 ] || stopp "Genau ein ESP darf am Mac hängen."
mac=$(python -m esptool --chip esp32s3 -p "$ports" --after no_reset read_mac 2>&1 | grep -ioE '([0-9a-f]{2}:){5}[0-9a-f]{2}' | head -1 | tr 'A-F' 'a-f' || true)
[ "$mac" = "$ZERO" ] || stopp "Angesteckt ist ${mac:-kein ESP32-S3}, erlaubt ist nur $ZERO."
cd "$BAU"
python -m esptool --chip esp32s3 -p "$ports" -b 460800 --after watchdog_reset write_flash @flash_args
