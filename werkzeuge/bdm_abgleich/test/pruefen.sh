#!/bin/bash
# Alle Prüfungen des Abgleichs ohne Gerät: unter einer Minute, höchstens drei Prozesse.
# „pruefen.sh lang“ rechnet zusätzlich mit ASan/UBSan und die Gegenproben an unveränderten Kopien.
set -euo pipefail
cd "$(dirname "$0")"
make -s -j2 alles
./quelltext.py
./build/abgleich_test
./skript_test.py
./gegenproben.py
if [ "${1:-}" = lang ]; then
  make -s build/abgleich_test_san
  ./build/abgleich_test_san | tail -n 1
  ./gegenproben.py unverändert
fi
echo "Alles grün."
