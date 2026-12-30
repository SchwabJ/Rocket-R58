# N-Simulator

Der Simulator verhält sich wie der ESP „N“ aus `docs/schnittstellen.md`:
- REST, SSE und Display-Leitung,
- die abgeleiteten Werte (§6),
- die Absichten (§7).

Dahinter steckt ein **fiktives** Maschinenmodell oder ein echter Mitschnitt (Replay). Er nutzt nur die Standardbibliothek von Python 3.9, ohne PyYAML und ohne Downloads.

## Start

```sh
cd ~/Projects/Rocket-R58
python3 werkzeuge/simulator/sim.py                 # echter Vertrag, Stufe 1a
python3 werkzeuge/simulator/sim.py --demo --stufe 3  # Demo-Vertrag: alles gefüllt, Bedienung frei
```

Danach im Browser `http://127.0.0.1:8058/` öffnen. Die Weboberfläche liegt unter `firmware/n/web/`.

| Option | Wirkung |
|---|---|
| `--demo` | Der Dekodierer nutzt `protokoll/erzeugt/protokoll_demo.json`. Ohne die Option nutzt er `protokoll.json` (echt). |
| `--vertrag <json>` | Dekodiert mit einem eigenen Vertrag, z. B. für den Abnahmetest. |
| `--stufe 1a` | Systemstufe 1a … 5. Sie gilt für die Verfügbarkeit der Absichten. |
| `--zeitraffer 1` | Faktor 1 … 60 für die Modellzeit. |
| `--replay <log>` | Spielt einen Mitschnitt ab, statt das Modell zu rechnen. |
| `--port 8058`, `--link-port 7658`, `--host 127.0.0.1` | HTTP-Port und TCP-Port der Display-Leitung (§5). |
| `--vorlauf 48` | So viele Stunden Vergangenheit rechnet der Simulator beim Start durch (typischer Tagesablauf). `0` = keiner. |
| `--einstellungen <json>` | Datei für Regeln und Pläne. Standard: `werkzeuge/simulator/daten/einstellungen.json`. |
| `--regel [standby\|bereit\|einrichtung\|fehler]` | Bildet die Regel-Schnittstelle der Ersatzplatine nach (`/api/v1/regel`, Block `regel` im Zustand), Start im gewählten Zustand. Ohne den Schalter antwortet `/api/v1/regel` wie bisher mit 404. Code in `regel.py`; Steuerung nur im Simulator: `POST /api/v1/regel/sim` mit `fehler` (+ `aktiv`), `zustand`, `fern_ein`, `verbunden`, `hebel`, `leck_an`. Das ROH enthält `pid` und `abstimmung`, `GET /regel` den Block `abstimmung` (Stand und alte Werte); die Selbstabstimmung läuft vereinfacht (45 s Modellzeit, neue Werte etwas anders als die alten) |
| `--platine original\|eigen\|nichts` | Bildet die Trägerplatine nach: Diese Software „spricht“ auf der Originalplatine. `/system` enthält `leitung.platine`, die Regel `platine.software` wirkt, bei eigener Software gibt es den Block `regel` mit `geraet` = `originalplatine`. Im Betrieb umschalten: `POST /api/v1/sim` mit `{"aktion": "platine", "spricht": "eigen"}`, dazu `"freigabe": false` für die Firmware ohne Sendefreigabe (Befehle 409 mit Grund, `verbindung.senden` = false; die eigene Software liefert keine Einstellungen, die Originalsoftware bleibt bei ihren Startrahmen). Nur mithören, mit Werten: `{"aktion": "senden", "an": false}` |
| `--lage NAME[:WERT]` | Originalplatine mit eigener Software in einer bestimmten Lage starten, mehrfach möglich, siehe unten |
| `--web <ordner>` | Ordner der Weboberfläche. Standard: `firmware/n/web`. |

### Originalplatine mit eigener Software

`/api/v1/platine/…` (Update, Aufspielen über CNP, Diagnose, Fehler, Service, Takt, Einrichtung) steckt in `platine_api.py`. Felder und Typen gibt `docs/plans/2026-12-22-api-platine.json` vor, `tests/test_platine_api.py` prüft sie in jeder Lage.

```sh
python3 werkzeuge/simulator/sim.py --demo --stufe 3 --lage standby                       # eigene Software läuft
python3 werkzeuge/simulator/sim.py --demo --stufe 3 --lage einrichtung:display --lage display_stumm
python3 werkzeuge/simulator/platine_api.py rocket_app.bin 1.2                            # gültige Datei zum Hochladen
```

Im Betrieb umschalten: Seite `http://127.0.0.1:8058/sim` mit einem Knopf je Lage, oder `POST /api/v1/sim` mit `{"aktion": "lage", "name": "fehler", "wert": 5}`. `GET /api/v1/sim/lagen` listet alle.

| Gruppe | Lagen |
|---|---|
| Platine | `eigen`, `original`, `lader`, `leitung_weg` |
| Update | `aktuell`, `update_gelingt`, `update_bricht_ab` (beide wirken auf das nächste Update), `update_laeuft` (bleibt bei der Hälfte stehen) |
| CNP | `cnp_strom` (Maschine liefert Strom), am Tisch: `cnp_nicht_da`, `cnp_gesperrt`, `cnp_leer`, `cnp_eigene`, `cnp_laeuft`; für das nächste Aufspielen: `cnp_gelingt`, `cnp_ausgeglichen`, `cnp_bricht_ab`, `cnp_esp_neustart` (danach sind `lauf`, `letztes` und `cnp` leer) |
| Display und Takt | `display_da`, `display_stumm`, `takt_gut`, `takt_daneben`, `takt_misst` |
| Zustand | `standby`, `bereit`, `service`, `pause_dampf`, `pause_kaffee` (Heizung pausiert zur Fühlerkontrolle), `pause_aus` |
| Fehler | `fehler:NR` (F-Nummer, die es auf dieser Platine gibt, oder 101…107 für das, was nur der ESP sieht; Texte aus `n_fehler_hilfe.c`), `fehler_weg` (Ursache behoben, noch zu quittieren), `fehler_aus` |
| Einrichtung | `einrichtung:SCHRITT` (alles davor erledigt), `eingerichtet`, `zuordnung_richtig`, `zuordnung_vertauscht`, `zuordnung_tut_nichts`, `zuordnung_kaffee_tut_nichts`, `zuordnung_zu_heiss` |

- Am Tisch (Lagen `cnp_…`) ist die Platine nicht eingebaut: `modus` = `unbekannt`, Update gesperrt. Nach dem Aufspielen bringt `eigen` sie zurück in die Maschine, die Einrichtung beginnt dann von vorn.
- Während des Aufspielens über CNP antwortet der Simulator nicht, wie der ESP mit abgeschaltetem WLAN. `cnp_laeuft` bleibt dagegen erreichbar.
- Beim Ansehen des Chips meldet `platine/cnp` nach 1,5 s für 8 s `bruecke_ziehen`.
- Dauer der Abläufe, Rohwerte und Zählerstände sind erfunden, die Regeln (wann etwas gesperrt ist und warum) nicht.

Den Simulator beendest du mit Ctrl-C oder SIGTERM.

Der **Kodierer** legt die Werte mit `--demo` nach `protokoll_demo.json` auf die VPs, sonst nach dem echten Vertrag (Seite 1 = Standby, Seite 3 = Bezug samt etwa 5 s Nachlauf, Shot-Timer bleibt stehen). Der **Dekodierer** liest nach dem geltenden Vertrag. Im echten Vertrag bleiben alle Werte `null`, deren Quelle noch unbekannt ist. Wird eine Quelle im Vertrag eingetragen, erscheint der Wert, ohne dass sich Code ändert.

## Steuerung (§9)

Die Steuerung geht über `POST /api/v1/sim` oder in der Oberfläche über „Admin → Simulator-Steuerung“.

```sh
curl -X POST 127.0.0.1:8058/api/v1/sim -H 'Content-Type: application/json' -d '{"aktion":"szenario","name":"kalt"}'
```

| Aktion | Felder |
|---|---|
| `ein`, `aus`, `standby` | – |
| `bezug` | `dauer_s` |
| `fehler` | `nummer` (`0` = löschen) |
| `datenabriss` | `dauer_s` |
| `n_pause` | `dauer_s` |
| `naechste_absicht_scheitert` | – |
| `zeitraffer` | `faktor` |
| `stufe` | `stufe` |
| `szenario` | `name`: `kalt`, `aufheizen`, `bereit`, `bezug`, `fehler`, `standby`, `aus` |
| `taste` | `code` (Standard 1): Taste am Original-Display, Code 1,5 s in VP 1000. Zählt als lokale Bedienung (Standby in Stufen) |
| `waage` | nur `--platine eigen`: `lage` (`verbindet`, `nicht_gefunden`, `nicht_erreichbar`, `antwortet_nicht`, `keine_waage`, `unverstaendlich`, `getrennt`, `ruht`, `kein_wlan`, `still`, `aus`, `null` = normal), `grund` (`waage_weg`, `tasse_weg`, `stoss`, `waage_neu`, `waage_aus`, `tariert`, `lief_schon`, `abgelehnt`): Störung im laufenden Bezug. Sie geht wie am Gerät mit dem Hebel an (erstes Gewicht nach 2 s) und `waage.aus_nach_min` nach dem Bezug aus. `platine` (`true`/`false`, Standard `false`): die Waage sitzt fest auf der Ersatzplatine. Ohne eingerichtete Funkwaage meldet `regel.waage` `quelle: "platine"` und liefert Gewicht wie eine verbundene Waage, ist eine Funkwaage eingerichtet, gilt „funk“ |
| `absturz` | `anzahl` 1…10: unerwartete Neustarts von N, die Maschine läuft weiter. Ab 3 in Folge greift der sichere Modus |

Standby in Stufen ansehen (Demo, Stufe 3): Regel `leerlauf.absenken_nach_min` auf 1, Szenario `bereit`, Zeitraffer 60. Nach wenigen Sekunden zeigt Live 90/117 °C, `taste` stellt 96/124 °C wieder her. Sicherer Modus: `absturz` mit `anzahl: 3`, dann „Admin → Sicheren Modus beenden“. Solange er gilt, antworten schreibende API-Aufrufe aus Web und Matter mit 423.

Eine Absicht scheitern lassen:
1. `naechste_absicht_scheitert` senden.
2. Eine Absicht senden, z. B. auf Live „ECO an“.
3. Die Oberfläche zeigt „ausstehend …“ und nach 10 s „gescheitert: keine Bestätigung von der Maschine in 10 s“.

## Matter

Der Simulator spielt das Matter-Gerät von N: Gerät und Endpunkte kommen aus `matter:` im Vertrag, die Kopplung ist simuliert (kein Matter-Stack, kein BLE). `matter.py` rechnet die Kopplungscodes selbst, ohne Bibliothek.

- **Demo-Kopplungsdaten, fest**: Discriminator 2648 (0xA58), Passcode 41957258 (bewusst nicht der Beispiel-Passcode 20202021). Daraus: manueller Code `24698625604` (lesbar `2469-862-5604`), QR `MT:Y.K9042C00LJPI3QX00` (Vendor 0xFFF1, Product 0x8000, Test-IDs, Entdeckung BLE). Das echte Gerät bekommt je Exemplar eigene Werte.
- Controller liegen nur im Speicher: nach dem Neustart des Simulators ist N nicht gekoppelt. Höchstens 5 (Fabrics).
- Zustand: Block `"matter": {"gekoppelt": …, "controller": n}` im Web und auf der Display-Leitung. Einzelheiten: `GET /api/v1/matter`.
- Befehle eines Controllers werden Absichten mit Quelle `matter` (Ein → `ein`, Aus → `standby`). Fern-Ein gilt auch für `matter`: im Modus `frei` (Standard) geht Ein durch, Sperre und Fehler halten es auf.

```sh
curl -X POST 127.0.0.1:8058/api/v1/matter -H 'Content-Type: application/json' -d '{"aktion":"koppeln_simulieren"}'
curl -X POST 127.0.0.1:8058/api/v1/matter -H 'Content-Type: application/json' -d '{"aktion":"befehl_simulieren","endpunkt":4,"an":false}'
```

| Aktion | Felder | Wirkung |
|---|---|---|
| `zuruecksetzen` | – | alle Controller entfernen, wieder kopplungsbereit (gibt es auch auf dem Gerät) |
| `koppeln_simulieren` | `name` (optional) | ein Controller koppelt (Apple Home, Google Home, Home Assistant, …) |
| `befehl_simulieren` | `endpunkt`, `an` | Ein/Aus-Befehl wie von einem Controller; 409, wenn nicht gekoppelt, der Endpunkt wartet oder die Absicht nicht geht |

Testvektoren in `tests/test_matter.py` und ihre Herkunft:

| Vektor | Herkunft | Sicherheit |
|---|---|---|
| manuell `34970112332` (Passcode 20202021, Discriminator 3840) | README der Matter-Bibliothek im ESP32-Arduino-Paket (lokal) | sicher |
| QR `MT:6FCJ142C00KA0648G00` (0xFFF1/0x8005, BLE) | Beispiele des ESP32-Arduino-Pakets (lokal, vielfach) | sicher; Product-ID aus dem Dekodieren |
| QR `MT:Y.K9042C00KA0648G00` (0xFFF1/0x8000) und `MT:-24J0AFN00KA0648G00` (0x8001, im Netzwerk) | Test eines anderen Matter-Geräts | aus zweiter Hand |
| QR `MT:M5L90MP500K64J00000` (Vendor 12, Product 1, SoftAP, 128, 2048) | Erinnerung an die SDK-Tests (`TestHelpers`) | unsicher |
| manuell lang `749701123365521327694` | Erinnerung an die SDK-Tests | unsicher |
| Verhoeff `236` → `3` | Lehrbuchbeispiel | sicher |

Feldlängen und Bitfolge der QR-Nutzlast stammen aus `SetupPayload.h` im ESP32-Arduino-Paket.

## Replay

```sh
python3 werkzeuge/simulator/sim.py --replay werkzeuge/simulator/tests/daten/usb_2026-12-10_060000_synth.log --zeitraffer 30
```

- Der Replay beginnt 2 s vor dem ersten Rahmen.
- Marken (`----- MARKE #n: … -----`) gehen ins Journal und in die Analyse.
- Bedienung, Szenarien und Bezüge sind im Replay gesperrt.

## Tests

```sh
python3 -B -m unittest discover -s werkzeuge/simulator/tests       # Unit-Tests (test_automationen.py: Wartung, Standby in Stufen, sicherer Modus)
python3 -B werkzeuge/simulator/tests/rauchtest.py                  # startet echt + demo auf 18058/17658, prüft alle Endpunkte, SSE, Display-Leitung
python3 -B werkzeuge/simulator/tests/rauchtest.py --port 18758 --link-port 17768   # andere Ports, wenn 18058/17658 belegt sind
```

## Abnahmetest: ein Wert wird belegt, ohne Codeänderung

Ziel: Im echten Vertrag bekommt `kessel.kaffee.heizt` die Quelle `{vp: 0x1016, bit: 0}` und den Status `wahrscheinlich`. Die Heiz-Anzeige soll danach ohne Codeänderung erscheinen. `protokoll/protokoll.yaml` bleibt dabei unverändert, die Änderung passiert in einer Kopie.

1. Vertrag kopieren:
   ```sh
   A=/tmp/abnahme; mkdir -p $A
   cp protokoll/protokoll.yaml protokoll/demo_annahmen.yaml $A/
   ```
2. In `$A/protokoll.yaml` die Zeile von `kessel.kaffee.heizt` ändern:
   ```yaml
   - {id: kessel.kaffee.heizt, typ: bool, quelle: {vp: 0x1016, bit: 0}, status: wahrscheinlich, label: "Kaffeekessel heizt"}
   ```
3. JSON in den Kopie-Ordner erzeugen. Der Generator braucht dafür PyYAML, der Simulator nicht:
   ```sh
   cd werkzeuge && python3 -B -c "
   import sys; from pathlib import Path; A = Path('/tmp/abnahme')
   sys.argv = ['g', '--quelle', str(A/'protokoll.yaml'), '--ziel', str(A/'erzeugt')]
   import protokoll_gen as g; g.QUELLE, g.DEMO, g.ZIEL = A/'protokoll.yaml', A/'demo_annahmen.yaml', A/'erzeugt'
   sys.exit(g.main())"; cd ..
   ```
4. Simulator mit dem geänderten Vertrag starten:
   ```sh
   python3 werkzeuge/simulator/sim.py --vertrag /tmp/abnahme/erzeugt/protokoll.json
   ```
5. Ergebnis prüfen:
   - Live: Die Kaffee-Kachel zeigt den Chip „heizt“ bzw. „heizt nicht“. Bei der Dampf-Kachel bleibt „heizt –“.
   - Verlauf: Der Schalter „Heizphasen“ ist frei, die Legende zeigt „Kaffeekessel heizt“.
   - Energie: Der Wert wird als „geschätzt“ aus Heizdauer × 1200 W berechnet.
   - `GET /api/v1/zustand`: `werte["kessel.kaffee.heizt"]` hat `wert` true oder false mit Status `wahrscheinlich`.
   - `GET /api/v1/verlauf?bereich=1h&werte=kessel.kaffee.heizt`: Die Reihe hat Daten.
6. Aufräumen: `trash /tmp/abnahme`.

## Dateien

| Datei | Inhalt |
|---|---|
| `sim.py` | Start, Optionen, Schleife (0,1 s) |
| `kern.py` | Klasse `N`: Datenfluss, API, Absichten, Pläne, Vorlauf, Simulator-Aktionen |
| `vertrag.py`, `kodec.py` | Vertrag laden; Rohabbild, Dekodierer (generisch über `vp/bit/gleich/ungleich/abbildung`), Kodierer |
| `n_logik.py` | **Referenzlogik §6** für die spätere C++-Firmware (Zustandsautomat, Bereitschaft, Bezüge, Aufheizungen, Energie, Uhr) |
| `absichten.py` | §7: Verfügbarkeit in fester Reihenfolge, Frist 10 s/30 s, Bestätigung nur durch Beobachtung |
| `wartung.py` | **Referenzlogik §11.1**: Wartungs-Erinnerungen (Bezüge bzw. Kalendermonate, Anker, fällig) |
| `leerlauf.py` | **Referenzlogik §11.2**: Standby in Stufen (abgesenkt, Standby, Zeitfenster, Wiederherstellen bei lokaler Bedienung) |
| `bootschutz.py` | **Referenzlogik §11.3**: Zähler unerwarteter Neustarts, sicherer Modus, Löschen nach stabiler Laufzeit |
| `matter.py` | Matter: Kopplungscodes (Verhoeff, Base38, QR-Nutzlast), simulierte Controller, Endpunkte mit aktiv/wartet |
| `modell.py` | fiktives Maschinenmodell (1200 W/1400 W, Newton-Abkühlung, Zweipunktregler, Uhr 55 min vor); meldet das eigene Überschwingen bis Soll + 1 K als Soll, wie die Maschine im Band um das Soll |
| `verlauf.py` | Ringpuffer 1 s × 1 h und 1 min × 48 h |
| `replay.py` | Mitschnitt-Replay (§10) |
| `regel.py` | Nachbildung des Regelrechners der Ersatzplatine (nur mit `--regel`) |
| `platine_api.py`, `lagen.html` | Originalplatine mit eigener Software: `/api/v1/platine/…`, Lagen, Beispielabbild; Bedienseite `/sim` |
| `server.py`, `displayleitung.py` | HTTP/SSE und Display-Leitung (COBS + CRC32 über `werkzeuge/displaylink.py`) |
| `firmware/n/web/qr.js` | QR-Erzeuger der Web-Oberfläche (ohne Bibliothek) für den Matter-Kopplungscode |
