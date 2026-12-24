#!/bin/bash
# Alle Host-Prüfungen des Lesers: Quelltext, Kern gegen den nachgebildeten Chip (ASan/UBSan), Mac-Skript in allen
# Szenarien, Gegenproben. Braucht kein Gerät, dauert unter einer Minute.
cd "$(dirname "$0")" || exit 1
PY=$(ls -d ~/.espressif/python_env/idf5.*_env/bin/python 2>/dev/null | tail -1)
make -s -j4 || exit 1
rot=0
./quelltext.py || rot=1
./boards_test.py || rot=1
./build/bdm_test_san > build/kern.txt 2>&1 & kern=$!
./build/bdm_test_c3 > build/kern_c3.txt 2>&1 & c3=$!
"${PY:-python3}" skript_test.py || rot=1
wait $kern || rot=1
wait $c3 || rot=1
cat build/kern.txt
echo "ESP32-C3, 160 MHz:"
cat build/kern_c3.txt
"${PY:-python3}" gegenproben.py || rot=1
[ -f ../esp/build/flash_args ] && { ../aufspielen.sh pruefen || rot=1; }
rm -rf build/trocken
[ $rot = 0 ] && echo "ALLES GRÜN" || echo "ROT"
exit $rot
