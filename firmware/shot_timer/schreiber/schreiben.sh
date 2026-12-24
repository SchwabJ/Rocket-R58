#!/bin/bash
# Shot-Timer über den ESP32-C3 SuperMini an CN3 beschreiben. Verdrahtung: docs/shot_timer/anschluss.jpg
#   ./schreiben.sh c3         Schreibprogramm bauen und auf den SuperMini spielen (alter Stand: werkzeuge/bdm_leser/sicherung_c3)
#   ./schreiben.sh ansehen    Chip erkennen, ändert nichts
#   ./schreiben.sh schreiben  alles löschen, eigene Software schreiben, vergleichen, starten
#   ./schreiben.sh vergleichen | starten | leitung
# Brücke 10–G dran, USB einstecken, „c3“, Brücke ab, „ansehen“, „schreiben“. USB dazwischen nicht ziehen.
# Kabel zur Maschine immer ab: USB und Maschine nie gleichzeitig.
set -euo pipefail
cd "$(dirname "$0")"
MAC=02:00:00:00:00:c3
MAC=$(python3 ../../../werkzeuge/bdm_leser/boards.py C3 $MAC) || exit 1  # eigenes Board: werkzeuge/boards.eigen
stopp() { echo "STOPP: $*" >&2; exit 1; }
case "${1:-}" in c3) ;; ansehen) B=a ;; schreiben) B=L ;; vergleichen) B=v ;; starten) B=s ;; leitung) B=p ;; *) sed -n '2,8p' "$0"; exit 2 ;; esac
PY=${PY:-$(ls -d ~/.espressif/python_env/idf5.*_env/bin/python 2>/dev/null | tail -1)}
[ -x "$PY" ] || stopp "Python der ESP-IDF nicht gefunden (PY=… angeben)."
PORT=$("$PY" -c "
from serial.tools import list_ports
print(next((p.device for p in list_ports.comports() if (p.serial_number or '').lower() == '$MAC'), ''))")
[ -n "$PORT" ] || stopp "Kein SuperMini mit der MAC $MAC am USB."

if [ "$1" = c3 ]; then
  make -C .. BAU="$PWD/../bau" abbild
  # shellcheck disable=SC1090
  (. ~/esp/esp-idf/export.sh >/dev/null 2>&1 && idf.py build >/dev/null) || stopp "Bauen gescheitert."
  cd build
  "$PY" -m esptool --chip esp32c3 -p "$PORT" -b 460800 --after watchdog_reset write_flash @flash_args
  exit
fi

"$PY" - "$PORT" "$B" <<'P'
import sys, time, serial
s = serial.Serial()
s.port, s.baudrate, s.timeout, s.dtr, s.rts = sys.argv[1], 115200, 0.2, False, False   # die Leitungen nicht wackeln lassen, sonst startet der C3 neu
s.open()
s.reset_input_buffer()
s.write(sys.argv[2].encode())
ende = time.time() + (240 if sys.argv[2] == 'L' else 60)
rest = b''
while time.time() < ende:
    rest += s.read(256)
    *zeilen, rest = rest.split(b'\n')
    for z in zeilen:
        z = z.decode(errors='replace')
        print(z, flush=True)
        if z.startswith('GUT'):
            sys.exit(0)
        if z.startswith('FEHLER') and (sys.argv[2] != 'L' or 'nach drei' in z or z.startswith(('FEHLER Verbinden', 'FEHLER Kennung', 'FEHLER Register'))):
            sys.exit(1)
print('Keine Antwort')
sys.exit(1)
P
