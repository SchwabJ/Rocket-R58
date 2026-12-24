#!/bin/bash
# Leser auf den ESP32-S3-Zero spielen und die Firmware N zurückholen. NVS (WLAN-Daten) und Daten von N bleiben unberührt.
#   ./aufspielen.sh sichern   N vom Zero lesen und nach sicherung_n/ legen (ohne NVS)
#   ./aufspielen.sh leser     Leser aufspielen (vorher bauen: . ~/esp/esp-idf/export.sh && idf.py -C esp build)
#   ./aufspielen.sh n         N zurückspielen: die Sicherung, sonst firmware/n/build_traeger
#   ./aufspielen.sh pruefen   nur die Schreibbereiche prüfen, ohne Gerät
#   ./aufspielen.sh c3-sichern | c3-leser | c3-zurueck   dasselbe für den ESP32-C3 SuperMini, mit Sicherung des ganzen Flash
# Nur ohne Verbindung zur Rocket-Platine: esptool startet den Zero neu, BKGD wäre dabei nicht gehalten.
set -euo pipefail
cd "$(dirname "$0")"

NAME=ZERO
ZERO=02:00:00:00:00:53
CHIP=esp32s3
GESPERRT="02:00:00:00:00:a1 02:00:00:00:00:b1"
SICHERUNG=sicherung_n
case "${1:-}" in c3-*) NAME=C3 ZERO=02:00:00:00:00:c3 CHIP=esp32c3 SICHERUNG=sicherung_c3 ;; esac
ZERO=$(python3 ./boards.py $NAME $ZERO) || exit 1  # eigenes Board: werkzeuge/boards.eigen
N_BUILD=../../firmware/n/build_traeger
stopp() { echo "STOPP: $*" >&2; exit 1; }

# Erlaubt: 0x0–0xD000 (Bootloader, Tabelle) und 0x1D000–0x3A0000 (otadata, phy, ota_0). Dazwischen liegt das NVS.
bereiche_pruefen() { # flash_args-Datei
  local adresse datei anfang ende n=0
  while read -r adresse datei; do
    case "$adresse" in 0x*) ;; *) continue ;; esac
    [ -f "$(dirname "$1")/$datei" ] || stopp "$datei fehlt, erst bauen."
    anfang=$((adresse)); ende=$((anfang + $(stat -f %z "$(dirname "$1")/$datei"))); n=$((n + 1))
    { [ $ende -le $((0xD000)) ] || { [ $anfang -ge $((0x1D000)) ] && [ $ende -le $((0x3A0000)) ]; }; } ||
      stopp "$datei ($adresse) läge im NVS oder in den Daten von N."
  done < "$1"
  [ $n -eq 4 ] || stopp "$1: 4 Dateien erwartet, $n gefunden."
}

gleiche_tabelle() {
  cmp -s esp/build/partition_table/partition-table.bin "$N_BUILD/partition_table/partition-table.bin" ||
    stopp "Partitionstabelle weicht von firmware/n/build_traeger ab."
}

BEFEHL=${1:-}
case "$BEFEHL" in
  pruefen)
    bereiche_pruefen esp/build/flash_args; bereiche_pruefen "$N_BUILD/flash_args"; gleiche_tabelle
    echo "Leser und N schreiben nur Bootloader, Tabelle, otadata und ota_0. Partitionstabelle gleich."; exit 0 ;;
  sichern|leser|n|c3-sichern|c3-leser|c3-zurueck) ;;
  *) sed -n '2,8p' "$0"; exit 2 ;;
esac

PY=${PY:-$(ls -d ~/.espressif/python_env/idf5.*_env/bin/python 2>/dev/null | tail -1)}
[ -x "$PY" ] || stopp "Python der ESP-IDF nicht gefunden (PY=… angeben)."
PORT=${PORT:-$("$PY" -c "
from serial.tools import list_ports
print(next((p.device for p in list_ports.comports() if (p.serial_number or '').lower() == '$ZERO'), ''))")}
[ -n "$PORT" ] || stopp "Kein Zero mit der MAC $ZERO am USB."
if [ "${CNP_AB:-}" != 1 ]; then
  read -r -p "Ist die Rocket-Platine ganz abgezogen (CNP frei)? [ja] " antwort
  [ "$antwort" = ja ] || stopp "Erst die Drähte zur Rocket-Platine lösen."
fi

ESPTOOL=("$PY" -m esptool --chip $CHIP -p "$PORT")
ausgabe=$("${ESPTOOL[@]}" --after no_reset read_mac 2>&1) || { echo "$ausgabe" >&2; stopp "MAC nicht lesbar."; }
MAC=$(grep -ioE 'MAC: *([0-9a-f]{2}:){5}[0-9a-f]{2}' <<<"$ausgabe" | head -1 | grep -ioE '([0-9a-f]{2}:){5}[0-9a-f]{2}' | tr A-F a-f)
for g in $GESPERRT; do [ "$MAC" != "$g" ] || stopp "MAC $MAC ist gesperrt."; done
[ "$MAC" = "$ZERO" ] || stopp "Angesteckt ist ${MAC:-unbekannt}, erlaubt nur $ZERO."
echo "Zero an $PORT, MAC $MAC"

case "$BEFEHL" in
  sichern)
    [ ! -e $SICHERUNG ] || stopp "$SICHERUNG gibt es schon. Der Zero könnte inzwischen den Leser tragen, nicht überschreiben."
    rm -rf $SICHERUNG.neu  # Rest einer abgebrochenen Sicherung
    mkdir $SICHERUNG.neu
    "${ESPTOOL[@]}" -b 460800 --after no_reset read_flash 0x0 0xD000 $SICHERUNG.neu/anfang.bin
    "${ESPTOOL[@]}" -b 460800 --after watchdog_reset read_flash 0x1D000 0x383000 $SICHERUNG.neu/programm.bin
    grep -qa rocket_n $SICHERUNG.neu/programm.bin || stopp "Auf dem Zero läuft nicht N. Prüfen: $SICHERUNG.neu"
    (cd $SICHERUNG.neu && shasum -a 256 anfang.bin programm.bin > SHA256SUMS)
    mv $SICHERUNG.neu $SICHERUNG
    echo "Gesichert in $SICHERUNG." ;;
  leser)
    [ -d $SICHERUNG ] || [ "${OHNE_SICHERUNG:-}" = 1 ] || stopp "Erst ./aufspielen.sh sichern (oder OHNE_SICHERUNG=1)."
    bereiche_pruefen esp/build/flash_args; gleiche_tabelle
    (cd esp/build && "${ESPTOOL[@]}" -b 460800 --after watchdog_reset write_flash @flash_args)
    echo "Leser aufgespielt. LED blau, ohne Brücke auch schnell rot: beides in Ordnung." ;;
  n)
    if [ -d $SICHERUNG ]; then
      (cd $SICHERUNG && shasum -c SHA256SUMS) || stopp "Sicherung beschädigt."
      "${ESPTOOL[@]}" -b 460800 --after watchdog_reset write_flash 0x0 $SICHERUNG/anfang.bin 0x1D000 $SICHERUNG/programm.bin
    else
      bereiche_pruefen "$N_BUILD/flash_args"
      (cd "$N_BUILD" && "${ESPTOOL[@]}" -b 460800 --after watchdog_reset write_flash @flash_args)
    fi
    echo "N ist wieder drauf." ;;
  c3-sichern)
    [ ! -e $SICHERUNG ] || stopp "$SICHERUNG gibt es schon, nicht überschreiben."
    rm -rf $SICHERUNG.neu
    mkdir $SICHERUNG.neu
    "${ESPTOOL[@]}" --after no_reset get_security_info > $SICHERUNG.neu/sicherheit.txt 2>&1 || true
    ! grep -qiE "(secure boot|flash encryption): *enabled" $SICHERUNG.neu/sicherheit.txt || stopp "Das Board ist gesichert, nichts aufspielen."
    "${ESPTOOL[@]}" -b 460800 --after no_reset read_flash 0x0 0x400000 $SICHERUNG.neu/alles.bin
    "${ESPTOOL[@]}" -b 460800 --after watchdog_reset verify_flash 0x0 $SICHERUNG.neu/alles.bin
    (cd $SICHERUNG.neu && shasum -a 256 alles.bin > SHA256SUMS)
    mv $SICHERUNG.neu $SICHERUNG
    echo "Ganzer Flash gesichert in $SICHERUNG." ;;
  c3-leser)
    [ -f $SICHERUNG/alles.bin ] || stopp "Erst ./aufspielen.sh c3-sichern."
    (cd $SICHERUNG && shasum -c SHA256SUMS) || stopp "Sicherung beschädigt."
    (cd esp/build_c3 && "${ESPTOOL[@]}" -b 460800 --after watchdog_reset write_flash @flash_args)
    echo "Leser aufgespielt, die blaue LED leuchtet." ;;
  c3-zurueck)
    (cd $SICHERUNG && shasum -c SHA256SUMS) || stopp "Sicherung fehlt oder ist beschädigt."
    "${ESPTOOL[@]}" -b 460800 --after watchdog_reset write_flash 0x0 $SICHERUNG/alles.bin
    echo "Der alte Stand ist wieder drauf." ;;
esac
