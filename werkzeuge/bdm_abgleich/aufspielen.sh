#!/bin/bash
# Taktabgleich auf den ESP32-C3 SuperMini spielen (MAC 02:00:00:00:00:c3) und den alten Stand zurückholen.
#   ./aufspielen.sh abgleich   vorher bauen, siehe LIESMICH.md. Was auf dem C3 ist, wird ersetzt
#   ./aufspielen.sh leser      den Leser wieder aufspielen (../bdm_leser/aufspielen.sh c3-leser)
# Nur ohne Verbindung zur Rocket-Platine: esptool startet den ESP neu, BKGD wäre dabei nicht gehalten.
set -euo pipefail
cd "$(dirname "$0")"
C3=02:00:00:00:00:c3
C3=$(python3 ../bdm_leser/boards.py C3 $C3) || exit 1  # eigenes Board: werkzeuge/boards.eigen
stopp() { echo "STOPP: $*" >&2; exit 1; }

case "${1:-}" in
  leser) exec ../bdm_leser/aufspielen.sh c3-leser ;;
  abgleich) ;;
  *) sed -n '2,5p' "$0"; exit 2 ;;
esac

[ -f esp/build/flash_args ] || stopp "Erst bauen."
[ -f ../bdm_leser/sicherung_c3/alles.bin ] || stopp "Erst ../bdm_leser/aufspielen.sh c3-sichern."
(cd ../bdm_leser/sicherung_c3 && shasum -c SHA256SUMS) || stopp "Sicherung des C3 beschädigt."
PY=$(ls -d ~/.espressif/python_env/idf5.*_env/bin/python 2>/dev/null | tail -1)
[ -x "$PY" ] || stopp "Python der ESP-IDF nicht gefunden."
PORT=$("$PY" -c "
from serial.tools import list_ports
print(next((p.device for p in list_ports.comports() if (p.serial_number or '').lower() == '$C3'), ''))")
[ -n "$PORT" ] || stopp "Kein ESP32-C3 mit der MAC $C3 am USB."
read -r -p "Ist die Rocket-Platine ganz abgezogen (CNP frei)? [ja] " antwort
[ "$antwort" = ja ] || stopp "Erst die Drähte zur Rocket-Platine lösen."
ESPTOOL=("$PY" -m esptool --chip esp32c3 -p "$PORT")
MAC=$("${ESPTOOL[@]}" --after no_reset read_mac 2>&1 | grep -ioE 'MAC: *([0-9a-f]{2}:){5}[0-9a-f]{2}' | head -1 | grep -ioE '([0-9a-f]{2}:){5}[0-9a-f]{2}' | tr A-F a-f)
[ "$MAC" = "$C3" ] || stopp "Angesteckt ist ${MAC:-unbekannt}, erlaubt nur $C3."
(cd esp/build && "${ESPTOOL[@]}" -b 460800 --after watchdog_reset write_flash @flash_args)
echo "Abgleich aufgespielt, die blaue LED leuchtet."
