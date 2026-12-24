# Bauen und testen

Alle Befehle vom Wurzelordner des Repositorys. Erprobt unter macOS. Andere Systeme sind nicht erprobt, einige Skripte setzen zsh und macOS-Werkzeuge voraus.

## Voraussetzungen

| Werkzeug | Fassung im Projekt | Wofür |
|---|---|---|
| clang (Xcode Command Line Tools) | Apple clang 21 | Tests am Rechner |
| SDCC mit ucsim | 4.6.0 | Hauptplatine und kleines Display |
| Python | 3.9 | Werkzeuge, Tests, Simulator |
| Python-Pakete Pillow und PyYAML | | Display-Seiten und Erzeuger |
| Node | 22 (Plugin: auch 24, 26) | Homebridge-Plugin |
| ESP-IDF | 5.5.6 unter `~/esp/esp-idf` | Firmware des ESP |
| esp-matter | Zweig `release/v1.6` unter `~/esp/esp-matter` | Matter |

Installieren: [Werkzeuge](../anleitung/aufsetzen.md#31-werkzeuge) in der Anleitung.

## Kurze Prüfungen ohne Hardware

```sh
# Homebridge-Plugin (rund 15 s)
(cd integration/homebridge-rocket-r58 && npm test)

# Display-Satz prüfen (wenige Sekunden)
python3 firmware/dwin/dwin_pruef.py firmware/dwin/rocket/B_T5_eigen/DWIN_SET --yaml protokoll/dwin_rocket_eigen.yaml

# Oberfläche ohne Maschine ansehen: http://127.0.0.1:8058/
python3 werkzeuge/simulator/sim.py --demo --stufe 3
```

## Längere Tests

Dauern nach den Angaben im Projekt, je nach Rechner verschieden.

| Befehl | Prüft | Dauer |
|---|---|---|
| `make -C firmware/original host` | Kern am Rechner | über 10 Minuten |
| `make -C firmware/original test` | Kern, Chip-Simulator, Größe, HAL, Lader | deutlich länger, mit `OR_PROZESSE=6` allein die HAL rund 7 Minuten |
| `make -C firmware/shot_timer test` | Kleines Display | einige Minuten |
| `bash firmware/n/test/pruefen.sh` | ESP-Kern, Protokolle, Gesamttest | rund 4 Minuten |
| `python3 -m unittest` in `firmware/dwin/tests` | Display-Werkzeuge. Vorher einmal `dwin_bau.py --chip t5` und `dwin_bau.py --quelle protokoll/dwin_rocket.yaml --chip t5` laufen lassen, die Tests lesen diese Sätze | einige Minuten je Datei |
| `werkzeuge/gesamttest/gesamttest.sh alle` | Maschine, ESP und Display zusammen | lange |

`make … BAU=<Ordner>` legt die Zwischendateien woanders ab.

## Bauen

```sh
# Hauptplatine: prüft alles und baut die Freigabe nach firmware/original/bau/freigabe
# Achtung: löscht vorher die alte Freigabe
make -C firmware/original freigabe

# Kleines Display
make -C firmware/shot_timer abbild

# Großes Display (nur T5, etwa 1 Minute)
python3 firmware/dwin/dwin_bau.py --quelle protokoll/dwin_rocket_eigen.yaml --chip t5

# ESP für die Maschine (etwa 2 Minuten)
werkzeuge/aufspielen/esp_bauen.sh
```

`esp_bauen.sh` baut für den Zero an CN4 **mit Sendefreigabe** und bettet die Abbilder von Hauptplatine und kleinem Display so ein, wie sie gerade daliegen. Ohne Sendefreigabe (nur mitlesen) lässt du `sdkconfig.defaults.senden` weg, siehe [firmware/n](../../firmware/n/LIESMICH.md). Das XIAO-Board braucht eine eigene Konfiguration, seine Abbilder sind nicht mit dem Zero austauschbar.

Der eigene Taktabgleich muss vor `freigabe` eingetragen sein, siehe [Taktabgleich](../anleitung/aufsetzen.md#74-taktabgleich).

## Werte ändern

Werte, Regeln und Endpunkte stehen in `protokoll/protokoll.yaml`. Danach `python3 werkzeuge/protokoll_gen.py` ausführen und die Tests laufen lassen.

## Nie ohne Absicht

Skripte in `werkzeuge/aufspielen`, `werkzeuge/bdm_*` und `werkzeuge/display_update` sprechen echte Hardware an. `bdm_loescher` löscht den Chip.
