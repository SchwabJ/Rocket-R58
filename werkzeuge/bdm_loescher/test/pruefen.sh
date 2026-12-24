#!/bin/bash
# Alle Prüfungen des Löschers ohne Gerät: rund eine Minute, höchstens drei Prozesse.
# „pruefen.sh lang“ rechnet zusätzlich mit ASan/UBSan und die Gegenproben an unveränderten Kopien.
# Leser und Schreiber haben eigene Prüfungen (../../bdm_leser/test/pruefen.sh, ../../bdm_schreiber/test/pruefen.sh).
set -euo pipefail
cd "$(dirname "$0")"
make -s -j3 alles build/fw/hal/pruefbau.pruef
./quelltext.py
rot=0
teil() { # Name, Befehl …
  local name=$1; shift
  "$@" > "build/$name.txt" 2>&1 || { echo "ROT $name"; return 1; }
}
teil c1 ./build/loescher_test leitung kippen strom ablauf & p1=$!
teil c2 ./build/loescher_test neustart flashfehler ansehen nur_ansehen abbild chip vorprobe schutz doppelbit dienst offen & p2=$!
teil skript ./skript_test.py & p3=$!
for p in $p1 $p2 $p3; do wait $p || rot=1; done
cat build/c1.txt build/c2.txt build/skript.txt
[ $rot = 0 ] && ./gegenproben.py || rot=1
if [ "${1:-}" = lang ] && [ $rot = 0 ]; then
  make -s build/loescher_test_san
  teil san1 ./build/loescher_test_san leitung kippen strom ablauf & p1=$!
  teil san2 ./build/loescher_test_san neustart flashfehler ansehen nur_ansehen abbild chip vorprobe schutz doppelbit dienst offen & p2=$!
  for p in $p1 $p2; do wait $p || rot=1; done
  tail -qn 1 build/san1.txt build/san2.txt
  ./gegenproben.py unverändert || rot=1
fi
[ $rot = 0 ] || { echo "ROT"; exit 1; }
echo "Alles grün."
