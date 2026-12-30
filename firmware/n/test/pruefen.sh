#!/bin/bash
# Host-Tests von N am Mac (clang, strenge Warnungen, ASan/UBSan, Wegwerf-Ordner):
#   1. Kern gegen den Python-Simulator an einem Mitschnitt (pruefstand.c, vergleich.py)
#   2. Display-Emulation der Brücke gegen die Antworten des echten Displays (emul_test.c)
#   3. Eigenes DWIN der Brücke (n_dwin.c) gegen protokoll/dwin.yaml (dwin_test.c, dwin_pruefen.py), je Satz: T5L und T5
#   4. Durchreichen mit Original-Display (n_durch.c): Byte-Treue und Einschleusen (durch_test.c)
#   5. Tastenfolgen der Absichten (weg_test.c)
#   6. Daten über Neustarts (n_speicher.c): Ring im Flash, Stromausfall, Müll, Versionen (speicher_test.c);
#      Neustart mit gespeicherten Daten gegen den Simulator läuft in vergleich.py (geplant und Stromausfall)
#   7. Rezepte und Logbuch (n_rezepte.c, rezepte_test.c), Standard und C3
#   8. Regel-Verbindung zum STM32 (regel_test.c), 9. Kern mit Quelle Regelrechner und REST (regel_kern_test.c),
#   10. STM32-Flasher gegen einen simulierten Bootloader (flash_test.c)
#   11. Handbuch, Einstellungstabelle und board.h gegen ihre Quellen
#   12. Geräte der Ersatzplatine: Unterbodenlicht, Summer, Mini-Display-Mitschnitt (geraete_test.c)
#   13. Diagnose, Bezug mit Waage, Energie, Pflege nach Litern, Leck, Messfahrt (diag_test.c)
#   14. Tastenfolgen im Betrieb „Eigenes DWIN“ (n_tasten.c) gegen eine nachgebaute Maschine, mit Kern (tasten_test.c)
#   15. Trägerplatine: Originalsoftware oder eigene Software erkennen, umschalten, Sendetor (n_platine.c, platine_test.c),
#      mit dem DWIN als T5L und als T5
#   16. Shot-Ziel (n_logik.c, n_api.c): Reihenfolge, Laden, Zustand „shot_ziel“, laufender Bezug, Schritt ± (ziel_test.c)
#   17. Gesamttest: Maschine ↔ Kern ↔ DWIN über einen ganzen Tagesablauf, je Weg (Originalsoftware nachgebaut, eigene Software als
#      echter Regelkern aus firmware/original am Zwei-Kessel-Modell) und je DWIN-Satz (gesamt_test.c)
#   19. Fehlerhilfe: Texte zu jedem Fehler, jedem Grund hinter F20 und den Fehlern, die nur der ESP sieht (fehler_hilfe_test.c)
#   18. Takt des Chips gegen den Quarz von N (n_takt.c, takt_test.c)
#   20. Seiten des ESP am Display der Originalplatine: Kalender, WLAN, Zustand (n_anzeige.c, n_anzeige_kern.c, anzeige_test.c)
#   21. Update der Originalplatine über den Lader (n_lader.c, lader_test.c)
#   22. REST und Ablage für die Software der Originalplatine (n_api_flash.c, software_test.c)
#   21. Erstes Aufspielen über CNP (n_cnp.c, components/n_cnp) am nachgebildeten Chip, mit Gegenproben (cnp_test.c)
#   22. Gesamttest der Originalplatine (gesamt_platine.c): Tag, Fehler, Leitungen, Einrichtung, Kalender, Zufall, Gegenproben, Update
#   25. Mühle an der smarten Steckdose (n_muehle.c, n_muehle_dose.c, muehle_test.c)
#   33. Meross verschlüsselt (n_muehle_krypt.c, meross_test.c)
#   35. Meross ohne Konto anlernen und toleranter HTTP-Leser (n_muehle_anlernen.c, n_muehle_http.c, main/muehle_http.c, anlernen_test.c)
#   26. Großes Display über den ESP bespielen (n_display_roh.c, display_roh_test.c)
#   34. Sprache am großen Display: feste Seiten in fünf Sprachen (n_sprache.c, n_seitenbild.c, sprache_test.c)
#   29. Eigenes WLAN zum Einrichten: wann es offen ist (n_hotspot.c, hotspot_test.c)
#   31. Zeitplan mit Aus-Zeit nach Mitternacht (n_api.c, plan_test.c)
#   36. Uhr: Zeitzonen, Quelle internet/manuell, von Hand stellen (n_uhr.c, uhr_test.c)
#   32. Matter: Namen für Apple Home, UniqueID, Name der Steuerungen (n_matter.c, matter_test.c)
#   30. Eingriffe der Hauptplatine im Journal: Kontrollpause, Puls, Startprobe, Pumpenpause (n_eingriff.c, eingriff_test.c)
#   39. Funk: WLAN ohne Stromsparen, Bluetooth, Verzug der Waage (n_funk.c, funk_test.c)
#   40. Funkwaage im Direktfunk (n_waage_now.c, waage_now_test.c)
#   37. Waage: Bezug nach Gewicht und Zeit beenden, Lernen (n_waage.c, waage_test.c)
#
# Ablauf: Kernobjekte einmal übersetzen, dann laufen die Teile gleichzeitig (Zahl: GLEICHZEITIG, sonst die halben Kerne).
# Jeder Teil schreibt in seine eigene Datei. Am Ende stehen alle Ausgaben in fester Reihenfolge, darunter je Teil ok oder
# FEHLER mit der Dauer. Exit 0 nur, wenn jeder Teil gelaufen und fehlerfrei ist.
# Mitschnitte werden vorher kopiert (laufende Logs nie direkt lesen lassen). Räumt selbst auf.
#
#   firmware/n/test/pruefen.sh [mitschnitt …]     ohne Angabe: künstlicher Mitschnitt mit Aufheizen und Bezügen (synth_mitschnitt.py)
#   NUR="software lader" firmware/n/test/pruefen.sh   nur diese Teile, ohne Vergleiche. Ersetzt den vollen Lauf nicht
set -euo pipefail
HIER="$(cd "$(dirname "$0")" && pwd)"
WURZEL="$(cd "$HIER/../../.." && pwd)"
KERN="$HIER/../components/n_kern"
GEM="$WURZEL/firmware/gemeinsam"   # Protokoll zum Regelrechner (rr_protokoll.c), vom Kern mitgebaut
MINI="$WURZEL/firmware/shot_timer/gemeinsam"   # Protokoll des kleinen Displays, ebenso
ERZEUGT="$WURZEL/protokoll/erzeugt"
ORIGINAL="${ORIGINAL:-$WURZEL/firmware/original}"   # eigene Software der Originalplatine, für den Gesamttest
REGEL="$WURZEL/firmware/regel"
CJSON="${IDF_PATH:-$HOME/esp/esp-idf}/components/json/cJSON"
export ASAN_OPTIONS=detect_leaks=0

WARN="-Wall -Wextra -Werror -Wshadow -Wformat=2 -Wno-format-nonliteral -Wstrict-prototypes"
SAN="-std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
# Werte des kleinen Baus (ESP32-C3) für Teil 7
C3_WERTE="-DGROESSE=0x20000u -DNL_BEZUEGE=6 -DNL_TAGE=8 -DNL_WARM_EIMER=60 -DNSP_S_BEZUEGE=4 -DNSP_S_AUFHEIZUNGEN=4
    -DNSP_S_TAGE=6 -DNSP_S_VERLAUF=6 -DNSP_S_REZEPTE=4 -DNSP_S_LOGBUCH=8 -DNRZ_EINTRAEGE_MAX=341"

# clang mit den Flags einer Gruppe: standard (DWIN T5L), c3 (andere Größen), t5 (Satz für den DWIN T5, dwin_satz.h; auf
# dem ESP der Kconfig-Punkt N_DWIN_T5)
uebersetzer() {
    local werte=""
    case "$1" in
        c3) werte="$C3_WERTE" ;;
        t5) werte="-DCONFIG_N_DWIN_T5=1" ;;
        tafel) werte="-DNE_TABELLE=4096" ;;   # Das nachgebaute Display der Originalplatine fasst alle Zeichen, die der ESP setzt
        led) werte="-DN_LED_FREI=0" ;;   # Status-LED gesperrt, ab Werk frei (n_anzeige_kern.c)
    esac
    shift
    # shellcheck disable=SC2086
    clang $SAN $WARN $werte -I"$KERN/include" -I"$KERN/src" -I"$ERZEUGT" -I"$GEM" -I"$MINI" -I"$MINI/../kern" -I"$CJSON" "$@"
}

# Ein Objekt nach $TMP/obj/<gruppe>/; cJSON (fremder Code) ohne Warnungen
objekt() {
    local gruppe="${1%%:*}" quelle="${1#*:}"
    local ziel="$TMP/obj/$gruppe/$(basename "$quelle" .c).o"
    if [ "$gruppe" = fremd ]; then
        # shellcheck disable=SC2086
        clang $SAN -w -c "$quelle" -o "$ziel"
    elif [ "$gruppe" = original ]; then
        # Flags wie in firmware/original/Makefile (host). sim.c gibt die Bytes des Kerns an gesamt_regler.c weiter
        local umleiten=""
        [ "$(basename "$quelle")" = sim.c ] && umleiten="-Dor_senden=regler_senden -Dmodell_schritt=regler_modell_schritt -Dmodell_eingang=regler_modell_eingang"
        # shellcheck disable=SC2086
        clang -std=gnu23 -O2 -g -Wall -Wextra -Werror -Wno-sign-compare -fsanitize=address,undefined \
            -fno-sanitize-recover=undefined -DOR_PRUEFSTAND $umleiten -I"$HIER" -I"$ORIGINAL/kern" -I"$ORIGINAL/test" -I"$GEM" \
            -I"$REGEL/kern" -I"$REGEL/test" -c "$quelle" -o "$ziel"
    else
        uebersetzer "$gruppe" -c "$quelle" -o "$ziel"
    fi
}

# Testprogramm mit dem ganzen Kern: kern_test <test> [gruppe [name]] → $TMP/<test>_<gruppe> oder $TMP/<name>
kern_test() {
    local gruppe="${2:-standard}"
    local objekte=("$TMP/obj/fremd/cJSON.o") o
    for o in "$TMP/obj/standard"/*.o; do
        # Was die Gruppe selbst übersetzt hat, ersetzt das Objekt des Standards
        [ -f "$TMP/obj/$gruppe/$(basename "$o")" ] && o="$TMP/obj/$gruppe/$(basename "$o")"
        objekte+=("$o")
    done
    [ "$1" = gesamt_test ] || [ "$1" = api_platine_test ] || [ "$1" = gesamt_platine ] && objekte+=("$TMP/obj/original"/*.o)
    if [ "$1" = gesamt_platine ]; then   # dazu der nachgebaute Lader; lader_chip.h bringt mehr mit, als dort läuft
        uebersetzer "$gruppe" -Wno-unused-function -c "$HIER/gesamt_chip.c" -o "$TMP/gesamt_chip.o"
        objekte+=("$TMP/gesamt_chip.o")
    fi
    uebersetzer "$gruppe" "$HIER/$1.c" "${objekte[@]}" -lm -o "$TMP/${3:-$1_$gruppe}"
}

# Testprogramm, das mit einzelnen Kernobjekten auskommen muss: teil_test <test> <objekt …>
teil_test() {
    local test="$1" objekte=() o
    shift
    for o in "$@"; do objekte+=("$TMP/obj/standard/$o.o"); done
    uebersetzer standard "$HIER/$test.c" "${objekte[@]}" -lm -o "$TMP/$test"
}

TEILE="emul dwin dwin_t5 durch speicher rezepte_standard rezepte_c3 weg regel regel_kern geraete diag tasten platine platine_t5 flash
    ziel takt gesamt_original gesamt_eigen gesamt_original_t5 gesamt_eigen_t5 fehler_hilfe lernen api_platine anzeige anzeige_led shots mini display_roh sprache wache lader software cnp
    gesamt_platine_tag gesamt_platine_fehler gesamt_platine_leitung gesamt_platine_start gesamt_platine_kalender
    gesamt_platine_zufall gesamt_platine_gegen gesamt_platine_update gesamt_platine_wasser gesamt_platine_wartung waage waage_ws waage_name waage_now waage_zwei brauen muehle meross anlernen mqtt zugang hotspot funk eingriff plan matter uhr"

teil() {
    local vertrag="$ERZEUGT/protokoll.json" kopien=() m
    while IFS= read -r m; do kopien+=("$m"); done < "$TMP/mitschnitte.txt"
    case "$1" in
        # 1. Kern gegen den Simulator, je Vergleich ein Teil (Liste aus vergleich.py --aufgaben)
        vergleich:*) python3 -B "$HIER/vergleich.py" "$TMP/pruefstand_standard" "${kopien[@]}" --aufgabe "${1#*:}" ;;
        # 2. Display-Emulation (Brücke): Antworten an die Maschine gegen die des Original-Displays
        emul) teil_test emul_test n_emul n_dgus; "$TMP/emul_test" "${kopien[@]}" ;;
        # 3. Eigenes DWIN (Brücke): jede Ausgabe von N gegen dwin.yaml, Szenarien mit echtem und Demo-Vertrag
        dwin) kern_test dwin_test
            python3 -B "$HIER/dwin_pruefen.py" "$TMP/dwin_test_standard" "$WURZEL/protokoll/dwin.yaml" "$vertrag" \
                "$ERZEUGT/protokoll_demo.json" ;;
        #    Dasselbe mit dem Satz für den T5: Seite „Shot-Ziel“, ganze Zahlen, Skala
        dwin_t5) kern_test dwin_test t5
            python3 -B "$HIER/dwin_pruefen.py" --chip t5 "$TMP/dwin_test_t5" "$WURZEL/protokoll/dwin.yaml" "$vertrag" \
                "$ERZEUGT/protokoll_demo.json" ;;
        # 4. Durchreichen (Brücke mit Original-Display): Byte-Treue an einem Mitschnitt und Zufallsströmen, Einschleusen
        durch) teil_test durch_test n_durch n_dgus; "$TMP/durch_test" "${kopien[@]}" ;;
        # 5. Tastenfolgen der Absichten (Wiederholen bis zum Zielwert, Kippen): C-Kern gegen weg_faelle.json
        weg) kern_test weg_test; "$TMP/weg_test_standard" "$vertrag" "$HIER/weg_faelle.json" ;;
        # 6. Daten über Neustarts: Flash-Ring (NOR-Verhalten) mit Umlauf, Abbruch an jeder Stelle eines Satzes, Müll, Versionen
        speicher) kern_test speicher_test; "$TMP/speicher_test_standard" "$vertrag" ;;
        # 7. Rezepte und Logbuch (n_rezepte.c): API, Bänke im Flash, Neustart, kaputte Sätze, Stromausfall beim Umkopieren,
        #    volles Logbuch; einmal mit den Standardwerten, einmal mit denen des C3
        rezepte_*) kern_test rezepte_test "${1#rezepte_}"; "$TMP/rezepte_test_${1#rezepte_}" "$vertrag" ;;
        # 8. Regel-Verbindung zum STM32 (n_regel.c): HALLO, HERZ, Wiederholung, Zuordnung der Antworten, Verbindungsverlust
        regel) teil_test regel_test n_regel n_takt rr_protokoll; "$TMP/regel_test" ;;
        # 9. Quelle „Regelrechner“ im Kern (n_regel_kern.c, n_regel_api.c): Werte im Zustand-JSON, Absichten als BEFEHL und
        #    EINST_SCHREIBEN, Fehler mit Regel-Texten, REST gegen einen simulierten STM32
        # 30. Eingriffe der Hauptplatine in Journal und Zustand (n_eingriff.c), mit dem echten Verlauf vom Dampftest
        eingriff) kern_test eingriff_test; "$TMP/eingriff_test_standard" "$vertrag" ;;
        regel_kern) kern_test regel_kern_test; "$TMP/regel_kern_test_standard" "$vertrag" ;;
        # 10. STM32-Flasher (n_stm_flash.c, AN3155) gegen einen simulierten Bootloader: Ablauf, Erstflash ohne NRST,
        #     BEFEHL-Start, 2-s-Sperre, verbotene Befehle, NACK und Schweigen an jeder Stelle, Prüffehler, falsche IDs
        flash) teil_test flash_test n_stm_flash rr_protokoll; "$TMP/flash_test" ;;
        # 19. Fehlerhilfe (n_fehler_hilfe.c): vollständig, Längen, Namen und Gründe wie im Kern, Livewerte wie in der API-Datei
        fehler_hilfe) teil_test fehler_hilfe_test n_fehler_hilfe rr_protokoll ../fremd/cJSON
            "$TMP/fehler_hilfe_test" "$ORIGINAL/hal/hal_konst.h" "$WURZEL/docs/plans/2026-12-22-api-platine.json" ;;
        # 20. REST der Originalplatine (n_api_platine.c) gegen eine nachgebaute Platine: Felder wie in der API-Datei, jeder Fehler,
        #     Service, Assistent mit Zuordnungsprobe, Freigabe; der Werkswert der Freigabe aus dem echten Regelkern
        # 10b. Rechenteil des selbstlernenden Reglers an echten Messungen
        lernen) teil_test lernen_test n_lernen; "$TMP/lernen_test" ;;
        api_platine) kern_test api_platine_test
            "$TMP/api_platine_test_standard" "$vertrag" "$WURZEL/docs/plans/2026-12-22-api-platine.json" ;;
        # 11. Handbuch der Weboberfläche: Einstellungstabelle, board.h und handbuch.json/platine.svg gegen ihre Quellen
        #     (jede Einstellung, jeder Stecker, STM32-Pin, Fehler, Einrichtungsschritt und jedes Ereignis braucht einen Eintrag)
        handbuch) python3 -I "$GEM/werkzeuge/einst_tabelle.py" --pruefen
            python3 -I "$WURZEL/firmware/regel/werkzeuge/board_erzeugen.py" --pruefen
            python3 -I "$GEM/werkzeuge/handbuch_bauen.py" --pruefen ;;
        # 12. Geräte der Ersatzplatine (n_geraete.c): Stromgrenze nach Netzteilkurve, Farbe nach
        #     Zustand, Tonfolgen, Mitschnitt-Ringpuffer des Mini-Displays, Ausgabeschicht ohne Protokoll, neue Regeln
        geraete) kern_test geraete_test; "$TMP/geraete_test_standard" "$vertrag" ;;
        # 13. Diagnose, Bezug mit Waage, Energie je Bezug, Pflege nach Litern, Leck und Messfahrt (n_diag.c) gegen einen
        #     simulierten STM32
        diag) kern_test diag_test; "$TMP/diag_test_standard" "$vertrag" ;;
        # 14. Tastenfolgen der Absichten im Betrieb „Eigenes DWIN“ (n_tasten.c über n_emul.c): nachgebaute Maschine wie im
        #     Mitschnitt (Quittung, Seitenwechsel, neuer Wert), Fehlerfälle, Kern mit Absichten aus Web, lokal und Matter
        tasten) kern_test tasten_test; "$TMP/tasten_test_standard" "$vertrag" ;;
        # 15. Trägerplatine: Software der Originalplatine nur durch Zuhören erkennen (DGUS oder rr_protokoll), Wechsel in
        #     beide Richtungen, Rauschen, halbe Rahmen, falsche CRC, Echo; nichts gesendet vor der Erkennung und ohne Freigabe
        platine) kern_test platine_test; "$TMP/platine_test_standard" "$vertrag" ;;
        platine_t5) kern_test platine_test t5; "$TMP/platine_test_t5" "$vertrag" ;;
        # 16. Shot-Ziel: von < bis < „zu lang ab“ am gesendeten Feld, unstimmiger Stand beim Laden, Block „shot_ziel“, neues
        #     Ziel im laufenden Bezug, Rezept vor Regel, Mitziehen beim Schritt ± (dieselben Fälle wie web/ziel.js)
        ziel) kern_test ziel_test; "$TMP/ziel_test_standard" "$vertrag" "$HIER/ziel_faelle.json" ;;
        # 18. Taktmessung (n_takt.c) an einem Chip mit falscher Uhr und verspäteten Rahmen
        takt) teil_test takt_test n_takt rr_protokoll; "$TMP/takt_test" ;;
        # 19. Seiten des ESP am Display (Originalplatine): Automat gegen ein nachgebautes Mainboard, Zeitplan ↔ Kalender
        shots) teil_test shots_test n_shots; "$TMP/shots_test" ;;
        anzeige) kern_test anzeige_test; "$TMP/anzeige_test_standard" "$vertrag" ;;
        anzeige_led) kern_test anzeige_test led; "$TMP/anzeige_test_led" "$vertrag" ;;
        # 23. Sender für das kleine Display an CN9 (n_mini.c), gelesen mit dem Protokoll des Shot-Timers
        mini) kern_test mini_test; "$TMP/mini_test_standard" "$vertrag" ;;
        # 26. Großes Display über den ESP bespielen (n_display_roh.c)
        display_roh) kern_test display_roh_test; "$TMP/display_roh_test_standard" "$vertrag" ;;
        # 34. Sprache am großen Display: Seitenbilder je Sprache, Abbruch, Strom weg, Werkzeug dazwischen
        sprache) kern_test sprache_test; "$TMP/sprache_test_standard" "$vertrag" "$ERZEUGT/seitenbilder.bin" ;;
        # 24. Selbstüberwachung: Der ESP befreit sich aus jedem Hänger, auch beim Start
        wache) teil_test wache_test n_wache; "$TMP/wache_test"; python3 -B "$HIER/wache_quelle.py" ;;
        # 21. Erstes Aufspielen über CNP: Freigabe, Schutzprobe, Ausfälle an jeder Stelle. Dauert je nach Last 1 bis 10 min
        cnp) python3 -B "$HIER/cnp_gegenproben.py" "$TMP/cnp" "$CJSON" "$ERZEUGT" ;;
        # 22. Gesamttest der Originalplatine: echter Regelkern, echter ESP-Kern, Display und Kessel (gesamt_platine.c). Längere
        # Zufallsläufe: werkzeuge/gesamttest/gesamttest.sh dauer
        gesamt_platine_*) local satz="${SATZ:-$WURZEL/firmware/dwin/rocket/B_T5_eigen}" t="${1#gesamt_platine_}"
            if [ "$t" = zufall ]; then "$TMP/gesamt_platine" "$vertrag" "$satz" zufall 1 4
            else "$TMP/gesamt_platine" "$vertrag" "$satz" "$t"; fi ;;
        # 37. Waage: Bezug nach Gewicht und Zeit an einer nachgerechneten Maschine, dazu jede Lage aus dem Plan
        waage) teil_test waage_test n_waage; "$TMP/waage_test" ;;
        # 38. Verbindung zur Funkwaage über echte Sockets gegen die nachgemachte Waage: geteilte und riesige Nachrichten, Unsinn, Neustart,
        #     Stille, Abbruch (n_waage_ws.c, main/waage_tcp.c)
        waage_ws)
            uebersetzer standard "$HIER/waage_ws_test.c" "$HIER/../main/waage_tcp.c" "$TMP/obj/standard/n_waage_ws.o" "$TMP/obj/standard/n_waage.o" "$TMP/obj/standard/n_waage_zwei.o" -lm -o "$TMP/waage_ws_test"
            "$TMP/waage_ws_test" "$WURZEL/werkzeuge/simulator/waage.py" ;;
        #     Der Name geht an die Waage selbst: wann, Abbruch mitten in der Suche, verlorene Antwort (main/waage_name.c mit nachgestelltem ESP)
        waage_name)
            local d="$TMP/waage_name" h
            mkdir -p "$d"; cp "$HIER/../main/waage_name.c" "$HIER/../main/waage_tcp.h" "$HIER/waage_name_test.c" "$d/"
            for h in esp_heap_caps esp_log esp_timer mdns cnp muehle_anlernen plattform; do echo "#include \"$HIER/waage_name_nachbau.h\"" > "$d/$h.h"; done
            { echo '#include "mdns.h"'; echo 'bool waage_adresse_ok(const char *text, uint8_t ip[4]);'; echo 'bool waage_v4(const mdns_result_t *r, char ip[16]);'
              sed -n '/^\/\/ Den Namen an die Waage selbst/,/^bool waage_fuer_siebtraeger/p' "$HIER/../main/waage_netz.h"; } > "$d/waage_netz.h"
            uebersetzer standard "$d/waage_name_test.c" "$d/waage_name.c" "$TMP/obj/standard/n_waage_ws.o" "$TMP/obj/standard/n_waage.o" -lm -o "$TMP/waage_name_test"
            "$TMP/waage_name_test" ;;
        # 40. Funkwaage im Direktfunk: Kopplung, Lücken, Neustart, Befehle, Unsinn (n_waage_now.c)
        # 41. Zweite Waage: wann verbunden, ruhiges Gewicht, Siebträger abziehen, der Hebel schaltet sie nie (n_waage_zwei.c)
        waage_zwei) teil_test waage_zwei_test n_waage_zwei n_waage_ws n_waage; "$TMP/waage_zwei_test" ;;
        # 42. Geführter Kaffee nach Brew Ratio: Siebträger erkennen, Schritt für Schritt, Waage weg oder falsch genullt (n_brauen.c)
        brauen) teil_test brauen_test n_brauen; "$TMP/brauen_test" ;;
        waage_now) teil_test waage_now_test n_waage_now n_waage_ws n_waage n_funk; "$TMP/waage_now_test" ;;
        # 25. Mühle an der smarten Steckdose: Automat (Regeln muehle.*), Adressprüfung, Meross, Shelly und Tasmota gegen eine
        #     nachgebaute Steckdose mit den Beispielantworten der Hersteller (n_muehle.c, n_muehle_dose.c)
        muehle) teil_test muehle_test n_muehle n_muehle_dose n_muehle_krypt ../fremd/cJSON; "$TMP/muehle_test" ;;
        # 33. Meross: verschlüsselte Steckdose, Suche ohne sie zu sperren (n_muehle_krypt.c)
        meross) teil_test meross_test n_muehle n_muehle_dose n_muehle_krypt n_json ../fremd/cJSON; "$TMP/meross_test" ;;
        # 35. Meross ohne Konto anlernen gegen ein nachgebautes Einrichtungsnetz, HTTP-Leser gegen einen echten Socket
        anlernen) teil_test anlernen_test n_muehle n_muehle_dose n_muehle_krypt n_muehle_http n_muehle_anlernen n_json ../fremd/cJSON; "$TMP/anlernen_test" ;;
        # 27. MQTT für Home Assistant und Homebridge (n_mqtt.c, n_mqtt_kern.c)
        mqtt) kern_test mqtt_test; "$TMP/mqtt_test_standard" "$vertrag" ;;
        # 28. Freiwilliges Kennwort der App (n_zugang.c)
        zugang) teil_test zugang_test n_zugang; "$TMP/zugang_test" ;;
        # 29. Eigenes WLAN zum Einrichten: wann es offen ist (n_hotspot.c), Wunsch über den Kern
        hotspot) kern_test hotspot_test; "$TMP/hotspot_test_standard" "$vertrag" ;;
        # 39. Stromsparen, Bluetooth und Verzug der Waage (n_funk.c)
        funk) kern_test funk_test; "$TMP/funk_test_standard" "$vertrag" ;;
        # 31. Zeitplan über Mitternacht, Sommerzeit, volle Planliste (n_api.c)
        plan) kern_test plan_test; "$TMP/plan_test_standard" "$vertrag" ;;
        # 36. Uhr: Zeitzonen, Quelle internet/manuell, Stellen von Hand (n_uhr.c)
        uhr) kern_test uhr_test; "$TMP/uhr_test_standard" "$vertrag" ;;
        # 32. Matter: Namen für Apple Home, UniqueID, Name der Steuerungen (n_matter.c)
        matter) kern_test matter_test; "$TMP/matter_test_standard" "$vertrag" ;;
        # 17. Gesamttest, je Weg und Satz
        gesamt_*) local gruppe=standard weg="${1#gesamt_}"
            [ "${weg%_t5}" = "$weg" ] || gruppe=t5
            weg="${weg%_t5}"
            kern_test gesamt_test "$gruppe" "gesamt_${weg}_$gruppe"
            "$TMP/gesamt_${weg}_$gruppe" "$vertrag" "$weg" ;;
        # 20. Update der Originalplatine über den Lader (n_lader.c) gegen einen nachgebauten Chip mit dem echten Sendeweg
        lader) teil_test lader_test n_lader n_cn4 n_regel n_takt n_platine n_dgus rr_protokoll; "$TMP/lader_test" ;;
        # 21. REST und Ablage dazu (n_api_flash.c): Zugriff, Abbruch, Stromausfall an jeder Schreibstelle
        software) kern_test software_test; "$TMP/software_test_standard" "$vertrag" ;;
        *) echo "Teil „$1“ gibt es nicht"; return 2 ;;
    esac
}

# Aufruf aus gleichzeitig(): eine Aufgabe, Ausgabe und Ergebnis nach $TMP/aus/<name>.txt und .rc
if [ "${1:-}" = --intern ]; then
    TMP="$2" art="$3" name="$4"
    datei="$TMP/aus/$art-$(basename "${name//:/-}")"
    [ "$art" = objekt ] && datei="$TMP/aus/objekt-${name%%:*}-$(basename "$name")"
    beginn=$SECONDS
    set +e
    (set -e; "$art" "$name") > "$datei.txt" 2>&1
    rc=$?
    echo "$rc $((SECONDS - beginn))" > "$datei.rc"
    [ "$art" = teil ] && echo "  fertig: $name ($((SECONDS - beginn)) s)"
    exit 0
fi

[ -f "$CJSON/cJSON.c" ] || { echo "cJSON fehlt: ESP-IDF unter \$IDF_PATH oder ~/esp/esp-idf nötig"; exit 2; }
GLEICHZEITIG="${GLEICHZEITIG:-$(( ($(sysctl -n hw.ncpu) + 1) / 2 ))}"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/n_pruefstand.XXXXXX")"
trap 'rm -rf "$TMP"' EXIT
export TMPDIR="$TMP"               # auch die Wegwerf-Ordner von vergleich.py verschwinden mit
mkdir -p "$TMP/aus" "$TMP/mitschnitte" "$TMP/obj/standard" "$TMP/obj/c3" "$TMP/obj/t5" "$TMP/obj/led" "$TMP/obj/tafel" "$TMP/obj/fremd" "$TMP/obj/original"

if [ $# -eq 0 ]; then
    set -- "$WURZEL/werkzeuge/simulator/tests/daten/usb_2026-12-10_060000_synth.log"
fi
KOPIEN=()
for m in "$@"; do
    KOPIE="$TMP/mitschnitte/$(basename "$m")"
    [ ! -e "$KOPIE" ] || { echo "Zwei Mitschnitte heißen $(basename "$m")"; exit 2; }
    cp "$m" "$KOPIE"
    KOPIEN+=("$KOPIE")
done
printf '%s\n' "${KOPIEN[@]}" > "$TMP/mitschnitte.txt"

# gleichzeitig <objekt|teil> <name …>: höchstens $GLEICHZEITIG auf einmal; 1, wenn einer fehlschlug oder nicht gelaufen ist
gleichzeitig() {
    local art="$1" name datei rc dauer schlecht=0 bericht=""
    shift
    printf '%s\0' "$@" | xargs -0 -n 1 -P "$GLEICHZEITIG" "$HIER/pruefen.sh" --intern "$TMP" "$art" || schlecht=1
    for name in "$@"; do
        datei="$TMP/aus/$art-$(basename "${name//:/-}")"
        [ "$art" = objekt ] && datei="$TMP/aus/objekt-${name%%:*}-$(basename "$name")"
        rc=fehlt dauer=0
        [ -f "$datei.rc" ] && read -r rc dauer < "$datei.rc"
        if [ "$art" = teil ] || [ "$rc" != 0 ]; then
            printf '\n── %s\n' "$name"
            [ -f "$datei.txt" ] && cat "$datei.txt"
        fi
        if [ "$rc" = 0 ]; then
            bericht+="$(printf '  ok      %-55s %4s s' "$name" "$dauer")"$'\n'
        else
            bericht+="$(printf '  FEHLER  %-55s %4s s  (Ergebnis %s)' "$name" "$dauer" "$rc")"$'\n'
            schlecht=1
        fi
    done
    [ "$art" = teil ] && printf '\n%s' "$bericht"
    return $schlecht
}

beginn=$SECONDS
OBJEKTE=("fremd:$CJSON/cJSON.c" "t5:$KERN/src/n_dwin.c" "led:$KERN/src/n_anzeige_kern.c" "tafel:$KERN/src/n_emul.c" "tafel:$KERN/src/n_tasten.c")
for q in "$KERN"/src/*.c "$ERZEUGT/protokoll.c" "$GEM/rr_protokoll.c" "$MINI/st_protokoll.c" "$MINI/st_crc.c" "$MINI/st_symbole.c" "$MINI/st_sender.c"; do OBJEKTE+=("standard:$q" "c3:$q"); done
for q in "$ORIGINAL"/kern/*.c "$ORIGINAL/test/sim.c" "$REGEL/test/modell.c" "$HIER/gesamt_regler.c"; do OBJEKTE+=("original:$q"); done
OBJEKTE+=("standard:$MINI/../kern/st_logik.c")   # Software des kleinen Displays, für mini_test.c
gleichzeitig objekt "${OBJEKTE[@]}" || { echo "Kern übersetzt nicht"; exit 1; }
kern_test pruefstand
kern_test gesamt_platine tafel gesamt_platine
echo "Kern übersetzt in $((SECONDS - beginn)) s, Teile laufen (höchstens $GLEICHZEITIG gleichzeitig):"

LISTE=()
python3 -B "$HIER/vergleich.py" "$TMP/pruefstand_standard" "${KOPIEN[@]}" --aufgaben > "$TMP/vergleiche.txt"
while IFS= read -r a; do LISTE+=("vergleich:$a"); done < "$TMP/vergleiche.txt"
for t in $TEILE; do LISTE+=("$t"); done
if [ -n "${NUR:-}" ]; then
    LISTE=()
    for t in $NUR; do
        case " $(echo $TEILE) " in *" $t "*) LISTE+=("$t") ;; *) echo "Teil „$t“ gibt es nicht"; exit 2 ;; esac
    done
fi
if gleichzeitig teil "${LISTE[@]}"; then
    printf '\n%s %d Teile ok, %d s\n' "$([ -n "${NUR:-}" ] && echo "Nur Auswahl:" || echo Alle)" "${#LISTE[@]}" "$((SECONDS - beginn))"
else
    printf '\nFEHLGESCHLAGEN (siehe oben), %d Teile, %d s\n' "${#LISTE[@]}" "$((SECONDS - beginn))"
    exit 1
fi
