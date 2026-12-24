#!/bin/bash
# N (ESP32-S3) flashen, nur nach MAC-Prüfung. Baut vorher, falls nötig.
#   MAC=<mac> ./flashen.sh            – erstes Mal: die MAC des S3-DevKits ausdrücklich angeben (steht dann in geraet.mac)
#   ./flashen.sh                      – danach: nur auf das Gerät aus geraet.mac
#   ./flashen.sh monitor              – serielle Ausgabe mitlesen (Strg+C beendet), ebenfalls nach MAC-Prüfung
#   PORT=/dev/cu.usbmodemXXXX ./flashen.sh   – wenn mehrere USB-Geräte am Mac hängen
#
# Boards in GESPERRT werden nie bespielt, egal was angegeben wird.
# Achtung: Das Lesen der MAC startet den ESP kurz neu. Läuft am Mac ein Mitschreiber auf einem Port, diesen Port
# nie angeben.
set -e
cd "$(dirname "$0")"

GESPERRT="02:00:00:00:00:a1 02:00:00:00:00:b1"
MAC_DATEI=geraet.mac
BEFEHL=${1:-flash}

stopp() { echo "STOPP: $*" >&2; exit 1; }

[ -n "$IDF_PATH" ] || { . ~/esp/esp-idf/export.sh >/dev/null; . ~/esp/esp-matter/export.sh >/dev/null; }

if [ -z "$PORT" ]; then
  ports=$(ls /dev/cu.usbmodem* 2>/dev/null || true)
  anzahl=$(printf '%s' "$ports" | grep -c . || true)
  [ "$anzahl" -eq 1 ] || stopp "Genau ein ESP darf am Mac hängen (gefunden: $anzahl). Sonst PORT=/dev/cu.usbmodemXXXX angeben."
  PORT=$ports
fi
[ -e "$PORT" ] || stopp "Port $PORT gibt es nicht."

ausgabe=$(python -m esptool --chip esp32s3 -p "$PORT" read-mac 2>&1) || { echo "$ausgabe" >&2; stopp "MAC ließ sich nicht lesen (kein ESP32-S3?)."; }
MAC_JETZT=$(printf '%s' "$ausgabe" | grep -ioE "MAC: *([0-9a-f]{2}:){5}[0-9a-f]{2}" | head -1 | grep -ioE "([0-9a-f]{2}:){5}[0-9a-f]{2}" | tr 'A-F' 'a-f')
[ -n "$MAC_JETZT" ] || { echo "$ausgabe" >&2; stopp "MAC nicht in der esptool-Ausgabe gefunden."; }
echo "ESP32-S3 an $PORT, MAC $MAC_JETZT"

for g in $GESPERRT; do
  [ "$MAC_JETZT" != "$g" ] || stopp "MAC $MAC_JETZT ist gesperrt."
done

if [ -f "$MAC_DATEI" ]; then
  ERLAUBT=$(tr 'A-F' 'a-f' < "$MAC_DATEI" | tr -d ' \n')
  [ "$MAC_JETZT" = "$ERLAUBT" ] || stopp "Angesteckt ist $MAC_JETZT, freigegeben ist $ERLAUBT ($MAC_DATEI)."
else
  [ -n "$MAC" ] || stopp "Neues Gerät: MAC=$MAC_JETZT ./flashen.sh  (nur wenn das wirklich das S3-DevKit für N ist)"
  [ "$(printf '%s' "$MAC" | tr 'A-F' 'a-f')" = "$MAC_JETZT" ] || stopp "MAC=$MAC passt nicht zum angesteckten Gerät ($MAC_JETZT)."
  echo "$MAC_JETZT" > "$MAC_DATEI"
  echo "Freigegeben und gemerkt: $MAC_JETZT ($MAC_DATEI)"
fi

case "$BEFEHL" in
  flash)   idf.py -p "$PORT" flash ;;
  monitor) idf.py -p "$PORT" monitor ;;
  *)       stopp "Unbekannter Befehl: $BEFEHL (flash oder monitor)" ;;
esac
