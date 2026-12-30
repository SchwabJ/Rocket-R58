# BDM-Abgleich: Trimmwert H1 des MC9S08PA32A bestimmen

Sucht den Trimmwert (ICSTRM, FTRIM), mit dem dieser eine Chip auf 18,432 MHz läuft. Den braucht der Freigabe-Bau der eigenen Software, und den wiederum der Löscher. Geht am **gesperrten** Chip, Rockets Software bleibt unberührt.

Am echten Chip gelaufen: Trimmwert gefunden, 0,01 % neben dem Ziel. Es schreibt in zwei Register des Chips, die beim Ausschalten vergehen.

## Bedienung

```bash
./bdm_abgleich.py
```

Aufbau (`docs/anleitung/aufsetzen.md`, Schritt 7): **Netzstecker gezogen**, alle anderen Stecker ab, 3V3 → CNP 1, GND → CNP 3, GPIO10 → CNP 4, Brücke GPIO10 → GND bis nach dem Einstecken. Dauer unter einer Minute.

Am Ende stehen da: der Trimmwert, die fertige Zeile für `firmware/original/hal/pins.def` und ein Belegentwurf in `chip_protokolle/abgleich/<Chipnummer>/`. Der Beleg gehört nach `docs/originalplatine/h1-taktabgleich.md`. Eingetragen wird nichts von selbst. Nebenbei zeigt das Skript FPROT und EEPROT, die der Löscher wissen muss.

## Ablauf

1. Verbindung beweisen wie der Leser, Taktregister lesen. Sie müssen stehen wie nach dem Einschalten (C1 = 04, C2 = 20), sonst Abbruch.
2. Vom Anfangswert Stufe um Stufe bis 1 % hinter 9,216 MHz Bustakt, an jeder Stufe 32 Antworten messen. Sind sie an mehr als der Hälfte der Stufen alle gleich lang, Abbruch (siehe „Genauigkeit“). Halbieren ginge schneller, verlässt sich aber auf eine gleichmäßige Kurve.
3. Die drei besten Stufen dreimal neu anfahren und länger messen. Erst wenn die Runden auf 0,1 % übereinstimmen und die beste höchstens 0,2 % daneben liegt, gibt es ein Ergebnis.
4. Anfangswert zurück, BKGD low.

Gemessen wird die SYNC-Antwort: 128 Bustakte, im Ziel 13,889 µs oder 2222,2 CPU-Takte des ESP32-C3.

## Sicherungen

| Sicherung | Wo |
|---|---|
| Ein Schreibbefehl, zwei Register: ICS_C3 und das Feinbit in ICS_C4. Beide flüchtig | ESP |
| Der Kern bindet nur den Leser ein. Schreiber, Löscher und Flash-Controller kommen im Programm nicht vor | ESP |
| Teiler 2 bleibt stehen, höchstens 10 MHz Bustakt. Wird es mehr, kommt sofort der vorige Wert zurück | ESP |
| Kleine Schritte, nach jedem: Register zurückgelesen, FLL eingerastet | ESP |
| Trockenlauf erzeugt weder Beleg noch Zeile | Mac |

## Belege

| Was | Quelle (RM = MC9S08PA60 Reference Manual Rev. 3, DS = Datenblatt Rev. 4) |
|---|---|
| Register sind auch am gesperrten Chip über BDM zugänglich | RM S. 272 |
| Im Hintergrundmodus gilt der Werksabgleich nicht: C3 = 80, C4 = 00. Eigene Trimmwerte sind vorgesehen | RM S. 203 |
| Größerer Wert = langsamer, Feinbit = kleinste Stufe | RM S. 218 |
| Teiler 2 nach dem Reset, Verstellen löscht LOCK | RM S. 217, 219 |
| DCO 16–20 MHz, FLL rastet in 2 ms ein | DS Tab. 12 |
| Dieser Chip läuft ohne Abgleich mit 8,46 MHz Bustakt, er muss also rund 9 % schneller werden | Protokoll |

## Genauigkeit

| Anteil | Größe | Herkunft |
|---|---|---|
| Restabweichung der besten Stufe | bis 0,2 % | Schranke im Skript |
| Messung | bis 0,05 % | Modell mit zufälliger Phase. Die Schleife rastert mit 8 CPU-Takten (0,4 %), genauer ist nur das Mittel, und nur, wenn die Antworten zufällig ins Raster fallen |
| Flanken an der Leitung | bis 0,3 %, Chip dann schneller als gemeldet | Anstieg bis 45 ns auf 13,9 µs, nicht gemessen |
| Temperatur und Spannung | ±2 % | DS Tab. 12 |

Grenzen: Empfänger des Chips −4,54 % bis +3,90 %, Flash-Takt höchstens +2,54 % (1,05 MHz). Im schlechtesten Fall ergibt die Summe 2,55 %, die Grenze des Flash-Takts ist damit knapp überschritten, auch ohne den nächsten Punkt.

Streuen die Antworten nicht, bricht das Skript ab, denn dann stimmen auch die Runden überein und sagen nichts über den Fehler.

**Offen: Abgeglichen wird mit 3,3 V, die Maschine läuft mit 5 V.** Das Datenblatt sagt nicht, bei welcher Spannung der Ausgangspunkt der ±2 % liegt. Im schlechtesten Fall wären es bis zu 4 %, das überschritte beide Grenzen. Zwei Wege:

- **Vor dem Löschen:** den Abgleich mit 5 V und Pegelwandler wiederholen.
- **Nach dem Löschen:** am Tisch bei 5 V die Bitbreite der eigenen Software messen. Stimmt sie nicht, gleicht der Schritt „Takt abgleichen“ in der App den Takt ab, ohne den Chip noch einmal zu löschen ([Flashen und einrichten](../../docs/anleitung/aufsetzen.md)).

## Was offen bleibt

- Das Modell bildet das Handbuch nach, nicht den Chip. Wie groß eine Trimmstufe wirklich ist, steht in keinem der Dokumente. Ist sie zu grob für 0,2 %, sagt es das Skript.
- Der Trockenlauf prüft den USB-Weg zum ESP32-C3 nicht. Von Hand geprüft, ohne Platine: 300 Anfragen ohne Wiederholung, Leitungstest an GPIO10 gut.

## Bauen und Prüfen

```bash
cd esp && . ~/esp/esp-idf/export.sh && idf.py -D IDF_TARGET=esp32c3 build
```

```bash
./test/pruefen.sh lang
```

`./aufspielen.sh abgleich` spielt den Abgleich auf den ESP32-C3 (nur das eingetragene Board, `../boards.beispiel`), `./aufspielen.sh leser` holt den Leser zurück.

Die Prüfungen laufen am Chipmodell des Schreibers (`../bdm_schreiber/test/pa32_modell.c`, Schalter `abgleich`). Maßstab ist immer der wahre Takt des Modells: verschieden schnelle Chips, Sprünge in der Trimmkurve, träge FLL, gestörte Leitung, falsche SYNC-Antworten, gekippte Bits, wandernder Takt, starre Antworten, dazu 56 eingebaute Fehler.
