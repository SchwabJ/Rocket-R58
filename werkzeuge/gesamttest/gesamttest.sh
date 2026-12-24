#!/bin/bash
# Gesamttest der neuen Verdrahtung (Display am Mainboard, ESP an CN4) einzeln starten, ohne die übrigen Host-Tests von N.
# Übersetzt nur, was sich geändert hat, nach $GESAMT_BAU (sonst ein Wegwerf-Ordner, der am Ende verschwindet).
#
#   werkzeuge/gesamttest/gesamttest.sh tag                     ein Teil: tag, fehler, leitung, start, kalender, zufall, gegen, update, wasser
#   werkzeuge/gesamttest/gesamttest.sh zufall 4711 24          Zufallslauf mit Saat 4711 über 24 simulierte Stunden
#   werkzeuge/gesamttest/gesamttest.sh dauer 1 40 24           Saaten 1 bis 40, je 24 h, ohne Sanitizer, höchstens $GLEICHZEITIG (2)
#   werkzeuge/gesamttest/gesamttest.sh alle                    alle Teile nacheinander
# Umgebung: SATZ=<Ordner> anderer Displaysatz, SCHNELL=1 ohne Sanitizer
set -euo pipefail
HIER="$(cd "$(dirname "$0")" && pwd)"
WURZEL="$(cd "$HIER/../.." && pwd)"
N="$WURZEL/firmware/n"
KERN="$N/components/n_kern"
GEM="$WURZEL/firmware/gemeinsam"
ORIGINAL="$WURZEL/firmware/original"
REGEL="$WURZEL/firmware/regel"
ERZEUGT="$WURZEL/protokoll/erzeugt"
CJSON="${IDF_PATH:-$HOME/esp/esp-idf}/components/json/cJSON"
SATZ="${SATZ:-$WURZEL/firmware/dwin/rocket/B_T5_eigen}"
GLEICHZEITIG="${GLEICHZEITIG:-2}"
export ASAN_OPTIONS=detect_leaks=0

[ $# -ge 1 ] || { sed -n 2,12p "$0"; exit 2; }
[ "$1" = dauer ] && SCHNELL=1
if [ -z "${GESAMT_BAU:-}" ]; then
    GESAMT_BAU="$(mktemp -d "${TMPDIR:-/tmp}/gesamttest.XXXXXX")"
    trap 'rm -rf "$GESAMT_BAU"' EXIT
fi
SAN="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
ART=san
[ "${SCHNELL:-0}" = 1 ] && { SAN="-O2 -g"; ART=schnell; }
BAU="$GESAMT_BAU/$ART"
mkdir -p "$BAU"
WARN="-Wall -Wextra -Werror -Wshadow -Wformat=2 -Wno-format-nonliteral -Wstrict-prototypes ${WARN_ZUSATZ:-}"

# bau <Ziel> <Quelle> <Flags …>: neu, wenn die Quelle oder eine Kopfdatei jünger ist als das Objekt
KOPF="$(find "$KERN" "$GEM" "$ORIGINAL/kern" "$ORIGINAL/test" "$REGEL/kern" "$REGEL/test" "$ERZEUGT" "$N/test" -name '*.h' -print0 | xargs -0 stat -f %m | sort -n | tail -1)"
OBJEKTE=()
bau() {
    local ziel="$BAU/$1.o" quelle="$2"
    shift 2
    OBJEKTE+=("$ziel")
    if [ -f "$ziel" ] && [ "$(stat -f %m "$ziel")" -ge "$(stat -f %m "$quelle")" ] && [ "$(stat -f %m "$ziel")" -ge "$KOPF" ]; then return; fi
    # shellcheck disable=SC2086
    clang $SAN "$@" -c "$quelle" -o "$ziel"
}
NF=(-std=gnu11 $WARN -I"$KERN/include" -I"$KERN/src" -I"$ERZEUGT" -I"$GEM" -I"$CJSON")
OF=(-std=gnu23 -Wall -Wextra -Werror -Wno-sign-compare -DOR_PRUEFSTAND -I"$N/test" -I"$ORIGINAL/kern" -I"$ORIGINAL/test" -I"$GEM" -I"$REGEL/kern" -I"$REGEL/test")
bau cJSON "$CJSON/cJSON.c" -std=gnu11 -w
for q in "$KERN"/src/*.c "$ERZEUGT/protokoll.c" "$GEM/rr_protokoll.c"; do bau "n_$(basename "$q" .c)" "$q" "${NF[@]}"; done
for q in "$ORIGINAL"/kern/*.c "$REGEL/test/modell.c" "$N/test/gesamt_regler.c"; do bau "o_$(basename "$q" .c)" "$q" "${OF[@]}"; done
bau o_sim "$ORIGINAL/test/sim.c" "${OF[@]}" -Dor_senden=regler_senden -Dmodell_schritt=regler_modell_schritt -Dmodell_eingang=regler_modell_eingang
bau gesamt_platine "$N/test/gesamt_platine.c" "${NF[@]}"
bau gesamt_chip "$N/test/gesamt_chip.c" "${NF[@]}" -Wno-unused-function   # lader_chip.h bringt mehr mit, als hier läuft
PROG="$BAU/gesamt_platine"
# shellcheck disable=SC2086
clang $SAN "${OBJEKTE[@]}" -lm -o "$PROG"

lauf() { "$PROG" "$ERZEUGT/protokoll.json" "$SATZ" "$@"; }
case "$1" in
    dauer)
        von="${2:-1}" bis="${3:-20}" stunden="${4:-24}" schlecht=0
        for s in $(seq "$von" "$bis"); do
            while [ "$(jobs -rp | wc -l)" -ge "$GLEICHZEITIG" ]; do sleep 1; done
            (rc=0; lauf zufall "$s" "$stunden" > "$BAU/saat_$s.txt" 2>&1 || rc=$?; echo $rc > "$BAU/saat_$s.rc") &
        done
        wait
        for s in $(seq "$von" "$bis"); do
            if [ "$(cat "$BAU/saat_$s.rc")" = 0 ]; then echo "ok      Saat $s: $(tail -1 "$BAU/saat_$s.txt")"
            else echo "FEHLER  Saat $s"; cat "$BAU/saat_$s.txt"; schlecht=1; fi
        done
        exit $schlecht ;;
    alle)
        schlecht=0
        for t in tag fehler leitung start kalender zufall gegen update wasser; do
            if [ $t = zufall ]; then lauf zufall "${2:-1}" "${3:-1}" || schlecht=1; else lauf $t || schlecht=1; fi
        done
        exit $schlecht ;;
    *) lauf "$@" ;;
esac
