#!/bin/bash
# Alle Prüfungen des Schreibkerns ohne Gerät. „pruefen.sh lang“ rechnet zusätzlich den C-Test mit ASan/UBSan und alle
# Gegenproben an unveränderten Kopien.
set -euo pipefail
cd "$(dirname "$0")"
make -s build/schreiber_test
./quelltext.py
./build/schreiber_test
./gegenproben.py
if [ "${1:-}" = lang ]; then
  make -s build/schreiber_test_san
  ./build/schreiber_test_san | tail -1
  ./gegenproben.py unverändert
fi
echo "Alles grün."
