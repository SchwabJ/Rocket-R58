# BDM-Löscher: gesperrten MC9S08PA32A löschen und eigene Software schreiben

**Löscht Rockets Software endgültig. Eine Sicherung gibt es nicht, denn der Chip ist gesperrt.**

Stand: **Am 23.12.2026 am echten Chip gelaufen.** Der Chip wurde gelöscht und mit eigener Software 1.0 beschrieben, der Vergleich war Byte für Byte gut. Es löscht erst nach bestandener Schutzprobe für genau diesen Chip (`../bdm_schutzprobe`), Chipnummer und getipptem Satz.

**Das erste Löschen läuft hierüber**: gleicher ESP, gleicher Stift, gleiche Bitebene und gleiche Versorgung wie `../bdm_abgleich`, das am echten Chip schon lief.

Derselbe Kern läuft als Ersatzweg auch auf dem ESP32-S3-Zero am Webinterface (`firmware/n/components/n_cnp`, `firmware/n/main/cnp.c`).

Getrennt von `../bdm_leser` (liest nur) und `../bdm_schreiber` (nur offener Chip, löscht nie alles). Deren Quelltext wird unverändert eingebunden.

## Bedienung

```bash
./bdm_loeschen.py ansehen
```

Nur lesen: Sperre, Chipnummer, Schutz (FPROT, EEPROT). Verändert nichts.

```bash
./bdm_loeschen.py pruefen
```

Baut und prüft das Freigabe-Abbild, ohne Gerät.

```bash
./bdm_loeschen.py aufspielen CHIPNUMMER
```

Löscht und schreibt. Verlangt ein Terminal, die Chipnummer aus `ansehen` und einen getippten Satz. Dauer rund 75 s am Chip, dazu die Übertragung.

```bash
./bdm_loeschen.py kontrolle CHIPNUMMER
```

Nach 10 s ohne Strom: Ist der Chip offen und trägt er das Programm? Nur lesen.

Aufbau (`docs/anleitung/aufsetzen.md`, Schritt 7): **Netzstecker gezogen**, alle anderen Stecker ab, 3V3 → CNP 1, GND → CNP 3, GPIO10 → CNP 4, Brücke GPIO10 → GND bis nach dem Einstecken.

**Solange das Skript nicht „stimmen Byte für Byte“ gemeldet hat, kommt die Platine nicht ans Netz.** Bricht es ab: alles stecken lassen, denselben Aufruf wiederholen. War der Strom weg: mit Brücke neu einsteigen.

## Ablauf

1. Das ganze Abbild (32 KB Flash, 256 Byte EEPROM) geht in den RAM des ESP32-C3. Erst wenn es vollständig ist und der ESP es geprüft hat, ist Löschen möglich.
2. Alles löschen und sofort, ohne den Mac dazwischen, die Phrase FF78–FF7F schreiben: FSEC = FE (offen), kein Schutz.
3. Flash, dann EEPROM mit der Füllmarke „voll“.
4. Alles vergleichen, danach die letzte Phrase mit dem Resetvektor.
5. Der Mac liest alles noch einmal zurück.

Nach jedem Fehler beginnt es wieder bei 2, bis zu fünf Durchgänge. Fortgesetzt wird nie.

**Füllmarke:** Das Löschen leert auch das EEPROM. Unsere Software hielte die Maschine dann für neu und erlaubte die lange Erstfüllung, obwohl der Kessel voll ist. Alle 32 Plätze des Rings (31C0–31FF) tragen deshalb „voll“, die Kopien der Einstellungen bleiben leer, es gelten die Werkswerte. Geprüft mit dem echten `firmware/original/kern/or_einst.c`.

## Sicherungen

| Sicherung | Wo |
|---|---|
| Am echten Chip nur der Freigabe-Bau, frisch gebaut, nur ohne fehlende Messung. Blieb ein Schreiben unfertig, geht es mit demselben abgelegten Abbild weiter (SHA-256 in `stand.json`). Kein Schalter daran vorbei | Mac |
| Terminal, Chipnummer und getippter Satz | Mac |
| Gutes Ergebnis der Schutzprobe für genau diese Chipnummer (`chip_protokolle/schutzprobe/<Chipnummer>/schutzprobe.json`), Taktabgleich für diesen Chip | Mac |
| Abbild lückenlos, auch der Lader mit seiner Prüfsumme (`lies_freigabe` in `firmware/original/hal/abbild.py`). Aufgefüllt wird nichts | Mac |
| Offener Chip, den nicht dieses Werkzeug geöffnet hat, wird abgelehnt: Der ließe sich auslesen. Ausnahme: Er trägt unseren Kopf `R58H`, oder der Resetvektor fehlt (dort abgebrochen) | Mac |
| Kein Löschen ohne vollständiges Abbild: Prüfsumme, FF78–FF7F, Resetvektor, Füllmarke | ESP |
| Unmittelbar vor dem ersten Löschen: RESET-Pin abgeschaltet (SOPT1), der Chip meldet mehr als 2,72–2,88 V (SPMSC1/2). Sonst wird nicht gelöscht. Nach dem Löschen noch einmal gelesen | ESP |
| Kein Löschen, wenn die Chipnummer nicht passt oder Flash/EEPROM geschützt bleiben | ESP |
| Nur drei Flash-Befehle (08, 06, 11), eine Startstelle, alle Felder vor dem Start zurückgelesen | ESP |
| Schreiben nur nach eigenem Löschen in derselben Sitzung, Resetvektor nur nach dem Vergleich von allem | ESP |
| „Gelöscht“ gilt erst, wenn FF78–FF7F und FFF8–FFFF leer (FF) lesen, nicht nach der Meldung des Chips oder dem Register | ESP |

## Belege

| Was | Quelle (RM = MC9S08PA60 Reference Manual Rev. 3, DS = Datenblatt Rev. 4) |
|---|---|
| 08 löscht Flash und EEPROM, prüft selbst und hebt die Sperre auf. Index 0, sonst ACCERR | RM S. 83–84, 99 |
| 08 scheitert mit FPVIOL, sobald irgendein Bereich von Flash oder EEPROM geschützt ist | RM S. 91, 99 |
| 0B (Unsecure) ginge am offenen Chip nicht, also nicht nach einem Neustart des ESP mittendrin. Deshalb 08 | RM S. 84, 101 |
| FF78–FF7F nur in einem Zug, keine Phrase zweimal programmieren | RM S. 86, 97 |
| Dauer 08: 100066 Flash- und 17743 Bustakte, rund 110 ms | DS Tab. 14 |
| Fehler beim Lesen der Einstellungen im Reset: Chip ganz geschützt und gesperrt | RM S. 78 |

## Was offen bleibt

**Vor dem Ja zu klären. Nur `ansehen` am Chip (oder `../bdm_abgleich`) klärt die ersten beiden Punkte, und auch das nur teilweise.**

- **Schutz:** FPROT FF und EEPROT 87, gelesen am 22.12.2026: nichts ist geschützt. Wären sie gesetzt, muss sich der Schutz über BDM aufheben lassen. RM S. 91 verlangt genau das, S. 113 und 115 sagen, er lasse sich nur verschärfen. Geht es nicht, lehnt der Chip das Löschen ab, und Rockets Software bleibt unverändert.
- **Strom weg in den ersten rund 0,2 s** (während 08 oder der Phrase FF78–FF7F): Liest der Chip dieses Feld beim nächsten Einschalten mit Doppelbitfehler, kommt er ganz geschützt hoch. Ließe sich der Schutz dann nicht aufheben, wäre der **Chip verloren** (am Modell 2 von 366 Ausfallstellen). Ob er sich aufheben lässt, klärt nur `../bdm_schutzprobe`. Dieses Fenster gibt es bei **jedem** Löschbeginn, deshalb löscht der Kern nicht noch einmal, wenn der Chip schon leer ist. Kommt der Chip doch ganz geschützt hoch: stromlos machen und neu einsteigen, mindestens zehnmal. Außerhalb davon schadet ein Stromausfall nicht: neu einsteigen, neu löschen.
- **Strom weg mitten im Löschen:** Reste von Rockets Programm samt Resetvektor können stehen bleiben. Auch deshalb nie ans Netz, bevor das Skript fertig ist.
- **Der Taktabgleich (H1) muss vorher gemessen sein**, sonst gibt es keinen Freigabe-Bau. Werkzeug: `../bdm_abgleich`, es zeigt auch FPROT und EEPROT.
- Der Trockenlauf prüft den USB-Weg zum ESP32-C3 nicht. Das Öffnen des Ports kann den C3 neu starten. Vor dem Löschen steckt dann noch die Brücke, danach überträgt das Skript alles neu; den Neustart selbst prüft das Modell.
- Das Modell bildet das Handbuch nach, nicht den Chip. Ob das FSEC-Register nach dem Löschen „offen“ zeigt, sagt das RM nicht, beide Fälle sind geprüft.
- Die 3,3 V des ESP32-C3 beim Löschen sind nicht gemessen. Der Chip braucht 2,7–5,5 V [DS Tab. 13] und prüft das jetzt selbst.
- **Reset bei anliegender Spannung:** Danach läuft der Chip, statt im Hintergrundmodus zu stehen. Das Skript hört dann auf und verlangt: USB ab, 10 s warten, mit Brücke neu einsteigen.

## Bauen und Prüfen

```bash
cd esp && . ~/esp/esp-idf/export.sh && idf.py -D IDF_TARGET=esp32c3 build
```

```bash
./test/pruefen.sh lang
```

`./aufspielen.sh loescher` spielt den Löscher auf den ESP32-C3 (nur das eingetragene Board, `../boards.beispiel`, ersetzt dort den Leser), `./aufspielen.sh leser` holt den Leser zurück.

Die Prüfungen laufen mit den 160 MHz des ESP32-C3 am Chipmodell des Schreibers (`../bdm_schreiber/test/pa32_modell.c`, Schalter `loeschbar`): Ablauf bei 4,1–11,9 MHz Chiptakt, Stromausfall bei jedem Flash-Befehl, Neustart des ESP, gestörte Leitung, gekippte Bits, Fehler im Flash, Schutz, dazu das Skript mit der echten eigenen Software als Abbild (Trimmwert erfunden) und 64 eingebaute Fehler. „Nicht mehr löschbar“ zählt der Stromausfall-Test getrennt, nie als bestanden.
