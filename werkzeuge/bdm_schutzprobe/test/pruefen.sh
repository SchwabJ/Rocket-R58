#!/bin/bash
# Alle Prüfungen der Schutzprobe ohne Gerät: unter einer Minute, höchstens drei Prozesse.
# „pruefen.sh lang“ rechnet zusätzlich mit ASan/UBSan und die Gegenproben an unveränderten Kopien.
set -euo pipefail
cd "$(dirname "$0")"
make -s -j2 alles
./quelltext.py
./build/probe_test
./skript_test.py
./melden_test.py
./gegenproben.py
if [ "${1:-}" = lang ]; then
  make -s build/probe_test_san
  ./build/probe_test_san | tail -n 1
  ./gegenproben.py unverändert
fi
echo "Alles grün."
