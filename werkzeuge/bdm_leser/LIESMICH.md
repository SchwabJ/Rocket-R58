# BDM-Leser: Verbindung zum MC9S08PA32A

Ein ESP32-S3-Zero oder ESP32-C3 spricht über CNP mit dem Chip der Hauptplatine. **Er kann nur lesen.** Die Werkzeuge für Taktabgleich, Schutzprobe und Löschen bauen darauf auf, und ein Chip mit unserer eigenen Software lässt sich damit prüfen.

**Von Rocket wurde nichts ausgelesen.** Der Originalchip ist gesperrt, das Programm meldet dann „gesperrt“ und hört auf. Unsere Software ist neu geschrieben.

## Anschluss: nur Drähte

Rocket-Platine stromlos, **Netzstecker gezogen, alle anderen Stecker ab**. Zero **ohne USB**. Vorher messen: „Kontrolle vor dem Einstecken“.

| Zero | Platine | |
|---|---|---|
| 3V3 | CNP 1 | links 3. von oben |
| GND | CNP 3 | links 2. von oben |
| GP10 | CNP 4 (BKGD) | rechts 6. von oben |
| GP10 | GND | **Brücke**, das Ende an GP10 wird im Ablauf gezogen |

An GP10 und an GND hängen je zwei Drähte. Am einfachsten steckt der Zero auf einem Steckbrett, dort hat jeder Stift mehrere Löcher. Sonst ein Y-Draht. Das Ende der Brücke an GND bleibt immer stecken, denn dort liegen 5V und 3V3 daneben. An GP10 trifft ein Fehlgriff nur GP9 oder GP11.

**Kontrolle vor dem Einstecken, an den Stiften des Zero:** 3V3 gegen CN4 Pin 1 piept, GND gegen CN4 Pin 4 piept. Damit fällt jede Vertauschung auf, die den Chip beschädigen könnte (1↔3, 1↔4, 3↔4). Gründlicher sind alle sechs Piepser aus [Schritt 7.3](../../docs/anleitung/aufsetzen.md#73-piepser-vor-jedem-usb). Das Skript merkt sie erst nach dem Einstecken. Die Brücke hat `--leitung` schon geprüft.

CNP 2 bleibt frei. Drähte unter 15 cm. Nie 5V anschließen. Ein Widerstand von 100–470 Ω in der Leitung zu CNP 4 darf sein, muss aber nicht.

**Warum GP10:** herausgeführt, in `waveshare_zero.h` und `traeger_zero.h` frei, kein Startpin (0, 3, 45, 46), kein USB (19, 20), LED (21), PSRAM (33–37) oder Antennenpin (6, 7). Die Nachbarn sind GP9 und GP11, 5V und 3V3 liegen auf der anderen Seite.

## Ablauf

1. Bauen: `. ~/esp/esp-idf/export.sh && idf.py -C esp build`
2. Aufspielen, **ohne Rocket-Platine**: `./aufspielen.sh sichern`, dann `./aufspielen.sh leser`. LED blau. Schnelles Rot ist hier auch in Ordnung: Ohne Brücke ist GP10 offen, und der Zero kann beim Start zufällig high lesen.
3. `./bdm_lesen.py --leitung`: prüft Pin und Brücke, noch ohne Rocket-Platine. Danach USB abziehen. (Mit `--trocken` meldet der Test immer „Pin frei falsch“, der nachgebildete Aufbau hat die Brücke fest.)
4. `./bdm_lesen.py`, **bei abgezogenem USB starten**: führt durch alles. Drähte und Brücke stecken → USB ein → auf Ansage Brücke ziehen → lesen (etwa 20 s) → USB ab.
5. N zurück, **ohne Rocket-Platine**: `./aufspielen.sh n`

`./bdm_lesen.py --trocken` spielt alles ohne Gerät durch, `--szenario gesperrt` usw. zeigt die Fehlerfälle.

**Neuer Versuch:** USB ab, 10 s warten, Brücke stecken, USB ein. Der Chip nimmt den Einstieg nur beim Einschalten an. Klappt er mehrmals nicht: Elko 100 µF zwischen 3V3 und GND, oder der Aufbau mit Bauteilen (`--ersatzweg`).

Das Ergebnis liegt in `chip_protokolle/<Datum_Uhrzeit>/` (nicht im Repo): `flash.bin` (ab 0x8000), `eeprom.bin` (ab 0x3100), `original.s19`, `protokoll.txt` mit allen Rohwerten, `SHA256SUMS`. Ordner mit `_UNKLAR` oder `_GESPERRT` sind **kein** gültiges Abbild.

### Von Hand statt mit `aufspielen.sh`

```bash
python -m esptool --chip esp32s3 -p $PORT --after no_reset read_mac     # muss dein Zero aus ../boards.eigen sein, sonst aufhören
cd esp/build                        # Leser; N zurück: cd ../../firmware/n/build_traeger
python -m esptool --chip esp32s3 -p $PORT -b 460800 --after watchdog_reset write_flash @flash_args
```

Nie `hard_reset`, nie `erase_flash`. Gesperrt sind 02:00:00:00:00:A1 und 02:00:00:00:00:B1. Leser und N haben dieselbe Partitionstabelle und schreiben nur 0x0–0xD000 und ab 0x1D000. Das NVS mit den WLAN-Daten (0x10000–0x1CFFF) und die Daten von N ab 0x3A0000 bleiben stehen. Der Zero hat 8 MB Flash.

### ESP32-C3 SuperMini statt Zero

Läuft auch auf dem ESP32-C3 SuperMini, gleiche Pins: 3.3 → CNP 1, G → CNP 3, 10 → CNP 4. Neben der 10 liegt die **9**: Berührt die Brücke beim Einstecken auch sie, startet der C3 im Lademodus und das Skript findet keinen Leser. Dann USB ab und neu.

```bash
cd esp && idf.py -B build_c3 -D SDKCONFIG=sdkconfig.c3 -D SDKCONFIG_DEFAULTS=sdkconfig.c3.defaults -D IDF_TARGET=esp32c3 build
```

- `./aufspielen.sh c3-sichern` sichert die ganzen 4 MB nach `sicherung_c3/` (bleibt lokal: Darin kann alles stehen, was vorher auf dem Board war, auch WLAN-Daten), `c3-leser` spielt den Leser auf, `c3-zurueck` den alten Stand.
- 160 statt 240 MHz: am Modell ohne Fehler bis 8,4 MHz Chiptakt, darüber liest er oder lehnt sauber ab. Ein CPU-Takt sind 6,25 ns, die Bitzeiten unten gelten in T genauso.
- LED blau: ruhig = wartet, schnell = liest oder Fehler, langsam = gesperrt, aus = fertig. Es gilt, was das Skript sagt.

## LED

| LED | Bedeutung |
|---|---|
| blau | wartet, BKGD wird low gehalten |
| weiß | verbunden, liest |
| grün, ruhig | fertig |
| rot, langsam (1 Hz) | gesperrt |
| rot, schnell | Fehler, neuer Versuch nötig |

## Meldungen

| Meldung | Bedeutung und Abhilfe |
|---|---|
| `LEITUNG_LOW`, „BKGD steigt nicht“ | Brücke steckt noch, oder CNP 1 bzw. CNP 4 ohne Kontakt. Ohne neuen Einstieg wiederholbar |
| `LEITUNG_HIGH` | GP10 hat Verbindung zu 3,3 V. USB sofort ab |
| `UNRUHIG`, `PEGELFEHLER` | Wackelkontakt oder zu lange Drähte |
| `KEINE_ANTWORT` | kein SYNC: CNP 4 und CNP 3 prüfen |
| `SYNC_SCHWANKT`, `TAKT_BEREICH` | Takt über 2 % unruhig oder außerhalb 4–12 MHz: Versorgung prüfen |
| „Status 00“ | Der Chip läuft normal oder antwortet nicht. Einstieg wiederholen |
| „Die Brücke fehlte“, „neu gestartet“ | BKGD war nicht durchgehend low. Einstieg wiederholen |
| „Kennung passt nicht“, „Zustand passt nicht“ | unklar, kein Abbild. Werte stehen im Protokoll |
| **„GESPERRT“** | **Schluss**, es wird nichts weiter versucht. Am Chip wurde nichts verändert |
| „Durchgänge verschieden“ | Lesefehler, kein Abbild. Drähte prüfen, wiederholen |
| Hinweis `FERSTAT 01` | Der Chip hat einen Einzelbitfehler selbst korrigiert, das Abbild gilt |
| „x Befehle wiederholt“ | Störungen, vor dem Ausführen erkannt. 0 ist normal |

Ende des Skripts: 0 gut, 2 gesperrt, 3 unklar, 4 abgebrochen.

## Warum er nur lesen kann

- Eine einzige Sendestelle (`befehl()` in `kern/bdm_kern.c`), sie lässt nur 0xE4 und 0xE1 durch und prüft die Adresse gegen eine Liste. Vom Mac kommen weder Befehlscodes noch freie Adressen.
- Jede gesendete 1 wird zurückgelesen, denn ein einzelner Bitfehler macht aus Lesen Schreiben. Kommt eine Flanke zu spät, wird sie nicht mehr gesendet. Der ganze Befehl läuft ohne Unterbrechung.
- Nach „gesperrt“, „fertig“ oder einem Fehler spricht der Leser den Chip bis zum nächsten Einschalten nicht mehr an und hält BKGD low.
- `test/pruefen.sh` (unter einer Minute, ohne Gerät) prüft das gegen einen nachgebildeten Chip auf Bitebene. Er schlägt bei jedem anderen Befehl, bei fremden Adressen, bei High ohne Versorgung und bei Gegeneinandertreiben fehl. **Ausnahme:** Nur wo der Test Störungen erzwingt (stehende CPU, gestörte Leitung, 200 pF am Rand), ist 0xE0 ohne Adresse geduldet, bei stehender CPU auch einmal kurzes Gegeneinandertreiben. 39 Gegenproben bauen Fehler ein und müssen rot werden.

**Restfall:** Bleibt die CPU trotz Sperre mitten im letzten Bit über 0,5 µs stehen, sieht der Chip 0xE0 statt 0xE1. Das ist ebenfalls ein Lesebefehl, ihm folgt keine Adresse, und der Chip verwirft ihn nach 512 Takten [RM S. 608].

## Bitzeiten

T = ein BDC-Takt (8 MHz: 125 ns = 30 CPU-Takte). Eigene Zeiten aus dem Maschinencode bei 240 MHz gezählt: Warteschleife 6 CPU-Takte, von der Zeitmarke bis zum Schalten 12. Buswartezeiten sind abgeleitet. Der Chip erkennt die Flanke bis zu 1 T später.

| Vorgang | Fenster | bei 8 MHz | bei 12 MHz | Reserve |
|---|---|---|---|---|
| 1 senden: low | bis 10 T | 3,7–3,9 T | 3,5–3,8 T | über 6 T, davon geht der Anstieg ab |
| 0 senden: low | mindestens 11 T | 13,1–13,3 T | 13,2–13,5 T | über 2 T |
| Lesen: Low-Start | unter 7 T | 2,7–2,9 T | 2,5–2,8 T | 4 T |
| Lesen: abtasten | 8–13 T | 10,0–10,5 T | 10,0–10,7 T | 2,0 T davor, 2,3 T danach |
| Pause `d`, Flanke zu Flanke | mindestens 32 T | 48 T | 48 T | 16 T |
| Ruhe vor dem Befehl | über 512 T | 640 T | 640 T | 128 T |
| High-Impuls beim Senden | zu Ende, bevor zurückgelesen wird (8 T) | 4 T | 4 T | 0 T bis 8 T, das Zurücklesen wartet um die Laufzeit länger |
| High-Impuls nach SYNC | unter 16 T | 2 T (250 ns) | 3 T | 13 T |

- Der Takt des Chips darf nach dem SYNC um −17 bis +21 % weglaufen (am Modell bei 8 MHz). Gemessen wird vor jedem Block neu, ab 5 % Abweichung bricht der Leser ab.
- SYNC wird auf etwa 10 CPU-Takte genau gemessen: 0,3 % bei 8 MHz.
- Unterbrechungen sind je Befehl gesperrt, 162 µs bei 8 MHz.
- Leitung: am Modell bis 200 pF ohne Widerstand, bis 80 pF mit 470 Ω.

## Erst am Gerät zu prüfen

- **Laufzeit** vom Schalten bis zum gelesenen Pegel. Sie steht als `laufzeit=` im Protokoll, erwartet 20–60 CPU-Takte, erlaubt 3 T (90 bei 8 MHz).
- Anstieg der 3,3 V beim Einstecken: gerechnet 28–64 µs/V, verlangt sind mehr als 20 µs/V.
- Reicht der Regler des Zero für die ganze Platine? Unter rund 2,84 V startet der Zero neu, und das Skript meldet es.
- Ob das Öffnen des USB-Anschlusses den Zero neu startet. Es schadet nicht, die Brücke steckt dann noch.
- Farben der LED (Rot und Grün könnten vertauscht sein, das Blinken bleibt eindeutig).
- Setzt sich der Chip genau mitten in einem Befehl zurück, könnte er den Rest als neuen Befehl deuten. Zum Löschen reicht ein einzelner Befehl nie.
