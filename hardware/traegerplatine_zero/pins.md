# Trägerplatine Z1 – Pinbelegung für die Firmware

**Quelle:** `hardware/traegerplatine_zero/werkzeuge/entwurf.py`, Listen `GPIO` und `ZERO_PINS`.
**Modul:** Waveshare ESP32-S3-Zero, Variante **N8R8-M** (SKU 33549): ESP32-S3-PICO-1-N8R8, 8 MB Flash, 8 MB
**Octal**-PSRAM, Stiftleisten ab Werk. Firmware: Board „Trägerplatine Z1“ in `firmware/n`
(`main/boards/traeger_zero.h`, Build mit `sdkconfig.defaults.oktal` und `sdkconfig.defaults.traeger`).

Pinbild und Stecker P15 nach Waveshare: https://www.waveshare.com/wiki/ESP32-S3-Zero

## Belegung

| Funktion | GPIO | Stift (P15) | Richtung | Logik | Weg auf der Platine |
|---|---|---|---|---|---|
| UART Maschine TX | **2** | 14 (links, 5. von oben) | Ausgang | **invertiert** (TXD_INV), Ruhe am Pin = low | GPIO2 → Gate Q1 AO3400A (N-MOSFET, 5,1 kΩ Pull-down am Gate) → Drain mit 2,2 kΩ nach 5 V der Maschine → 470 Ω → J1 „RX“ = RX0 der Maschine (weiß) |
| UART Maschine RX | **1** | 15 (links, 4. von oben) | Eingang | **invertiert** (RXD_INV), Ruhe am Pin = low | J1 „TX“ = TX0 der Maschine (grün) → 1 kΩ → Gate Q2 2N7002 (100 kΩ Pull-down) → Drain an GPIO1, 10 kΩ nach 3,3 V |
| UART Display TX | **12** | 4 (rechts, 4. von oben) | Ausgang | **invertiert** (TXD_INV) | GPIO12 → Q3 AO3400A → 2,2 kΩ nach 5 V → 470 Ω → J2 „RX“ = RX des Displays (grün) |
| UART Display RX | **11** | 5 (rechts, 5. von oben) | Eingang | **invertiert** (RXD_INV) | J2 „TX“ = TX des Displays (weiß) → 1 kΩ → Q4 2N7002 → GPIO11, 10 kΩ nach 3,3 V |
| Maschine hat 5 V | **13** | 3 (rechts, 3. von oben) | Eingang | 1 = 5 V der Maschine liegen an | Teiler 100 kΩ / 200 kΩ aus V5_MASCH (3,33 V bei 5,0 V), keine internen Pulls |
| Sensor J3 | **4** | 12 (links, 7. von oben) | Eingang (ADC1 Kanal 3) bzw. 1-Wire | je nach Lötbrücke | J3 „SIG“ → 22 kΩ (R30) → GPIO4; Varianten unten |
| Lecksensor J4 | **5** | 11 (links, 8. von oben) | Eingang (ADC1 Kanal 4) | trocken ≈ 3,3 V, nass darunter | J4 „SIG“ → 10 kΩ (R40) → GPIO5; 100 kΩ (R41) von GPIO8 an GPIO5 |
| Erreger Lecksensor | **8** | 8 (rechts, 8. von oben) | Ausgang | high nur zum Messen, sonst low | GPIO8 → 100 kΩ (R41) → GPIO5 → 10 kΩ (R40) → J4 „SIG“ |
| RGB-LED | **21** | – (auf dem Zero) | Ausgang | WS2812 | auf dem Zero |
| BOOT | **0** | – (Taster auf dem Zero) | Strapping | 1 = normaler Start | Taster BOOT auf dem Zero |
| Reset | EN | – | – | – | Taster RESET auf dem Zero |
| USB D− / D+ | **19 / 20** | – | USB | – | USB-C des Zero (USB-Serial-JTAG: Flashen und Konsole) |

Baudrate auf beiden Seiten 115200 8N1. UART1 Maschine, UART2 Display.

Stiftreihen, Draufsicht mit USB-C oben:

| links (von oben) | 5V | GND | 3V3 | GP1 | GP2 | GP3 | GP4 | GP5 | GP6 |
|---|---|---|---|---|---|---|---|---|---|
| P15 | 18 | 17 | 16 | 15 | 14 | 13 | 12 | 11 | 10 |
| Netz | V5_ZERO | GND | +3V3 | RX_M | TX_M | – | SENSOR | LECK | – (Pad ohne Netz, an der Antenne) |

| rechts (von oben) | TX (GP43) | RX (GP44) | GP13 | GP12 | GP11 | GP10 | GP9 | GP8 | GP7 |
|---|---|---|---|---|---|---|---|---|---|
| P15 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 |
| Netz | – | – | PWR_MASCH | TX_D | RX_D | – | – | LECK_ERR | – (Pad ohne Netz) |

Alle 18 Stifte gehen durch die Platine und werden verlötet (durchkontaktierte Pads 1,5 mm, Bohrung 1,0 mm). P15-10
(GP6) und P15-9 (GP7) haben Pads ohne Netz; das Pad von GP6 liegt 0,85 mm neben der Antenne, um ihn herum ist auf
beiden Lagen kein Kupfer (Sperrfläche).

## Anschlüsse J1–J4

Unbestückte Footprints **JST XH, Raster 2,50 mm**, stehend, Bohrung 1,2 mm: J1–J3 4-polig (B4B-XH-A), J4 2-polig
(B2B-XH-A). Du lötest
wahlweise eine XH-Buchse oder die Litzen (bis 0,5 mm², verzinnt, ohne Aderendhülse) direkt ein. Die Footprints sind
gedrehte, nicht gespiegelte XH-Buchsen: Das Gehäuse liegt immer außen. Deshalb ist **Pin 1 bei J1 und J4 oben, bei
J2 und J3 unten** (eckiges Pad, Dreieck im Bestückungsdruck). Die Belegung steht neben den Pins auf beiden Seiten der
Platine (unter einer eingelöteten Buchse ist die Oberseite verdeckt).

| Stecker | Lage | von oben nach unten (Pin-Nummer) |
|---|---|---|
| **J1 Maschine** | links | 5V rot (1) · GND schwarz (2) · TX = TX0 der Maschine, grün (3) · RX = RX0 der Maschine, weiß (4) |
| **J2 Display** | rechts oben | 5V rot (4) · GND schwarz (3) · RX = RX des Displays, grün (2) · TX = TX des Displays, weiß (1) |
| **J3 Sensor** | rechts unten | 3V3 (4) · SIG an GPIO4 (3) · GND (2) · 5V hinter U2 (1) |
| **J4 Leck** | links unter J1 | GND (1) · SIG an GPIO5 (2) |

- Maschinenende der aufgetrennten TFT-Leitung an J1, Displayende an J2; die Farben liegen auf gleicher Höhe.
- Wer für J2 einen XH-Stecker crimpt: Kontakt 1 = TX des Displays (weiß), Kontakt 4 = 5V (rot).
- J3: 5V liegt nur neben GND (eine Zinnbrücke legt dann keine 5 V auf 3V3). Drucksensor an Pin 1–3 (5V, GND, SIG),
  DS18B20 an Pin 2–4 (GND, DQ, 3V3), NTC an Pin 2 und 3.
- Raster 2,50 mm statt 2,54 mm: das echte XH-Raster. Eine Stiftleiste 2,54 mm passt bei 4 Pins trotzdem (Versatz
  zusammen 0,12 mm, Bohrung 1,2 mm).

## Sensor an J3 (Lötbrücken, ab Werk alle offen)

Genau eine Variante schließen. Die Widerstände sind bestückt. Die Lötbrücken JP1–JP4 liegen auf der
**Unterseite** zwischen den Stiftreihen, also hinter dem Zero, und sind mit dem Lötkolben von hinten erreichbar.
Darunter steht die Kurzanleitung (Kürzel im Druck: P, NTC, 1W, 1W; von hinten gesehen oben P links, NTC rechts).

| Variante | Lötbrücken | Schaltung | Pegel an GPIO4 |
|---|---|---|---|
| **Drucksensor** 0,5–4,5 V ratiometrisch an 5 V | **JP1** | J3 SIG → 22 kΩ (R30) → GPIO4, 33 kΩ (R31) nach GND | 0,5 V → 0,30 V, 4,5 V → 2,70 V; Sensorfehler 5,0 V → 3,00 V. Last am Sensorausgang 55 kΩ |
| **NTC** gegen GND | **JP2** | 10 kΩ (R32) von 3,3 V an J3 SIG, NTC zwischen SIG und GND; 22 kΩ zum GPIO | 10-kΩ-NTC bei 25 °C → 1,65 V |
| **DS18B20 / 1-Wire** | **JP3 + JP4** | 4,7 kΩ (R33) von 3,3 V an J3 SIG; JP4 überbrückt R30, GPIO4 treibt die Leitung direkt | 3,3-V-Logik |
| kein Sensor | keine | GPIO4 über 22 kΩ an J3 SIG | – |

- **ADC:** ADC1 mit 12 dB Dämpfung misst 0–2,9 V (ESP32-S3-Datenblatt v2.2, Tabelle 5-6, „ATTEN3“). Der Teiler
  22k/33k hält 4,5 V bei 2,70 V und auch 5,25 V Versorgung (4,725 V Sensorausgang) bei 2,84 V im Messbereich.
  Quellwiderstand 13,2 kΩ (Druck) bzw. 22 kΩ plus Teiler (NTC): langsam abtasten und mitteln, kein Kondensator auf
  der Platine (er würde 1-Wire stören).
- **Schutz:** R30 (22 kΩ) begrenzt den Strom in die Schutzdiode, wenn an J3 SIG mehr als 3,3 V anliegen (5 V →
  etwa 64 µA). Bei 1-Wire ist R30 überbrückt: GPIO4 hängt dann ohne Widerstand am Kabel, an SIG darf nichts über
  3,3 V liegen, und gegen ESD am Kabel schützt nur die Diode im ESP.
- **DS18B20 nur mit 3V3 an Pin 4** betreiben, nicht parasitär (parasitär an 3,3 V mit 4,7 kΩ ist unzuverlässig).
- **NTC:** 10 kΩ Pull-up passt für Raumtemperatur. Mit einem 10-kΩ-NTC bei 120 °C liegen nur noch etwa 0,13 V an;
  für Brühtemperaturen wäre ein kleinerer Pull-up oder ein NTC mit höherem Nennwert besser (offen, je nach Sensor).
- **5V an J3** ist V5_LIM hinter dem Strombegrenzer U2: Ein Kurzschluss im Sensorkabel löst U2 aus, nicht die 5 V der
  Maschine. Der Sensorstrom zählt zur Grenze von 505–616 mA. Mit nur USB (Maschine aus) hat J3 Pin 1 keine
  Spannung (D1 sperrt), J3 Pin 4 (3V3) schon.
- **Ratiometrisch:** Der Drucksensor bezieht sich auf V5_LIM, der ADC auf seine interne Referenz. Schwankt die 5-V-
  Versorgung der Maschine, wandert der Messwert mit. Eine Gegenmessung der 5 V gibt es auf der Platine nicht (GPIO13
  meldet die 5 V nur digital).
- JP1 und JP4 nie zusammen schließen (der Teiler läge dann direkt an der 1-Wire-Leitung).

```yaml
# maschinenlesbar, gleiche Werte wie die Tabellen
platine: rocket_r58_traeger_zero_rev_z1
modul: Waveshare ESP32-S3-Zero-N8R8-M (ESP32-S3-PICO-1-N8R8, Octal-PSRAM)
uart_maschine: {tx: 2, rx: 1, baud: 115200, format: 8N1, tx_invertiert: true, rx_invertiert: true}
uart_display:  {tx: 12, rx: 11, baud: 115200, format: 8N1, tx_invertiert: true, rx_invertiert: true}
pwr_maschine:  {gpio: 13, aktiv: high, pull: extern_teiler_100k_200k}
sensor:        {gpio: 4, adc1_kanal: 3, varianten: {druck: JP1, ntc: JP2, onewire: [JP3, JP4]}}
leck:          {gpio: 5, adc1_kanal: 4, erreger_gpio: 8, pullup: 100k_von_erreger, reihe: 10k, schwelle_mv: 2800}
stecker:
  j1: {1: 5V, 2: GND, 3: TX_maschine, 4: RX_maschine, pin1: oben}
  j2: {1: TX_display, 2: RX_display, 3: GND, 4: 5V, pin1: unten}
  j3: {1: 5V_lim, 2: GND, 3: SIG, 4: 3V3, pin1: unten}
  j4: {1: GND, 2: SIG_leck, pin1: oben}
led:           {gpio: 21, art: ws2812}
boot:          {gpio: 0, taster_auf_dem_zero: true}
usb:           {dm: 19, dp: 20}
nicht_benutzen: [0, 3, 6, 7, 19, 20, 21, 43, 44, 45, 46, 33, 34, 35, 36, 37]
frei_auf_stiften: [9, 10]
```

## Lecksensor an J4

Zwei blanke Kontakte oder ein Kammstreifen am Boden der Maschine an J4 (SIG und GND). Wasser zwischen den Kontakten
leitet mit einigen kΩ bis einigen 100 kΩ.

- **Schaltung:** 100 kΩ (R41) vom Erregerpin GPIO8 an GPIO5, von dort 10 kΩ (R40) an J4 SIG; Wasser zieht SIG nach
  GND.
- **Messen:** GPIO8 als Ausgang kurz high, einige ms warten, ADC1 Kanal 4 an GPIO5 lesen, GPIO8 wieder low. Sonst
  bleibt GPIO8 low: An den Kontakten liegt dann keine Gleichspannung (keine Elektrolyse, die Kontakte rosten nicht).
  GPIO5 ist nur Eingang. Seltener messen (z. B. alle 10 s) reicht.
- **Pegel** (U = 3,3 V · (Rw + 10 kΩ) / (Rw + 110 kΩ), ADC1 mit 12 dB Dämpfung, 0–2,9 V): trocken 3,3 V (ADC am
  Anschlag), Wasser 300 kΩ → 2,47 V, 100 kΩ → 1,73 V, 10 kΩ → 0,55 V, Kurzschluss → 0,30 V.
  **Schwelle 2,8 V (`N_LECK_SCHWELLE_MV`): darunter nass**, das entspricht etwa Rw < 550 kΩ. Trocken liegt auch mit
  Toleranz der ADC-Kennlinie weit darüber (Anschlag).
- **Schutz:** R40 begrenzt den Strom in die Schutzdiode, wenn an J4 SIG Fremdspannung liegt (5 V → 0,17 mA).
  Bei GPIO8 low liegen an SIG über 110 kΩ 0 V; offen (Kabel ab) liest GPIO5 bei GPIO8 high 3,3 V wie trocken.
  Ein abgerissener Sensor ist also von „trocken“ nicht zu unterscheiden.
- J4 Pin 1 ist GND und liegt oben (eckiges Pad), wie bei J1.

## Was die Firmware wissen muss

1. **TX ist invertiert.** Die Firmware schaltet `UART_SIGNAL_TXD_INV` für beide Sendekanäle ein, **vor**
   `uart_set_pin` (`leitung.c` und `dwin.c` über `N_UART_TX_INVERTIERT`).
   - Grund: Alle GPIOs auf den Stiftleisten (GPIO1–13) treiben beim Einschalten etwa 60 µs Low
     (ESP32-S3-Datenblatt v2.2, Tabelle 2-2). Am Gate von Q1/Q3 heißt Low „FET aus, Leitung in Ruhe (5 V)“; ohne
     Inversion wäre es ein Low von 60 µs auf der Leitung, bei 115200 Baud fast ein ganzes Zeichen (86,8 µs).
   - „FET aus, Leitung in Ruhe“ gilt auch bei GPIO hochohmig (Boot, TX nicht angeschlossen, Absturz: 5,1 kΩ
     Pull-down am Gate) und ohne +3V3.
   - Ohne Inversion in der Firmware wäre die Leitung im Leerlauf dauerhaft Low (Break). Ein Board-Wechsel ohne
     passende Firmware ist also sofort sichtbar, aber nicht schädlich.
   - `uart_set_pin` setzt in ESP-IDF 5.5 im Normalbetrieb keinen Pull-up am TX-Pin (nur in der Sleep-Konfiguration).
     Der 5,1-kΩ-Pull-down hält das Gate also sicher unten.
   - Solange `N_SENDEFREIGABE_MASCHINE` aus ist, wird TX zur Maschine nicht angeschlossen: GPIO2 bleibt hochohmig,
     der Pull-down hält Q1 aus.
   - Flanke nach oben: Der Drain zieht über 2,2 kΩ hoch. Die Ausgangskapazität des AO3400A liegt bei kleiner U_DS bei
     etwa 130–440 pF (AOS-Datenblatt, Bild 8), dazu Kabel und Empfänger. Mit etwa 300 pF zusammen: τ ≈ 0,7 µs,
     10–90 % ≈ 1,5 µs bei 8,7 µs je Bit. Am echten Kabel nicht gemessen.
2. **RX ist ebenfalls invertiert:** `UART_SIGNAL_RXD_INV` über `N_UART_RX_INVERTIERT`, im selben Aufruf wie TX.
   Leitung in Ruhe (5 V) = Q2/Q4 an = GPIO low.
   - Die Stufe speist nichts in einen stromlosen ESP ein: Der Pull-up am GPIO hängt an +3V3 des Zero.
   - Leitung offen oder Gegenstelle aus: 100 kΩ am Gate halten den FET aus, der GPIO liest high, invertiert also
     Dauer-Low (Break).
   - Die Leitung sieht 1 kΩ + 100 kΩ nach GND (etwa 50 µA bei 5 V).
3. **GPIO13 = 1 heißt: An J1 liegen die 5 V der Maschine.** Gemessen wird vor dem Strombegrenzer U2, also auch dann 1,
   wenn U2 ausgelöst hat (dann läuft das Zero nur, wenn USB steckt). GPIO13 = 0: Maschine aus (oder nicht
   angeschlossen); die Pull-ups der Sendeleitungen sind dann stromlos, beide Leitungen liegen auf 0 V, Senden bewirkt
   nichts. Ist das Zero stromlos und die Maschine an, fließen höchstens etwa 40 µA über die Schutzdiode von GPIO13.
4. **Strombegrenzer mit Selbsthaltung**: Ziehen Zero und Sensor über J1 mehr als 505–616 mA, schaltet U2
   (TPS2553-1) ab, bis die Maschine aus- und wieder eingeschaltet wird. Sendeleistung nicht über den Standard
   anheben.
5. **Sensor:** nur Pin und Art. `traeger_zero.h` setzt `N_PIN_SENSOR 4` und `N_SENSOR_ADC1_KANAL 3` (in der IDF
   `ADC_UNIT_1`, `ADC_CHANNEL_3`; Achtung, `ADC_UNIT_1` hat den Wert 0). Die Art kommt aus Kconfig „Sensor an J3“
   (`N_SENSOR_ART`, Standard „kein Sensor“). Eine Auswertung gibt es noch nicht. Bei 1-Wire GPIO4 als Open Drain
   betreiben (der Pull-up ist R33).
   - **Lecksensor:** `traeger_zero.h` setzt `N_PIN_LECK 5`, `N_LECK_ADC1_KANAL 4`, `N_PIN_LECK_ERREGER 8` und
     `N_LECK_SCHWELLE_MV 2800`. `board.h` bricht den Build ab, wenn Leck-, Erreger- und Sensor-Pin nicht
     verschieden sind. Eine Auswertung gibt es noch nicht (Ablauf oben unter „Lecksensor an J4“).
6. **Flashen und Konsole** über die USB-C-Buchse des Zero (USB-Serial-JTAG). Hängt die Firmware: BOOT halten, RESET
   drücken (beide Taster auf dem Zero). **USB-C nur bei gezogenem Netzstecker der Maschine** (LIESMICH,
   „Schaltung“).
7. **Nicht benutzen:** GPIO0 (BOOT), GPIO3, GPIO45, GPIO46 (Strapping), GPIO19/20 (USB), GPIO21 (RGB-LED),
   GPIO43/44 (UART0 mit ROM-Log; TX hat auf dem Zero 499 Ω in Reihe), GPIO33–37 (Octal-PSRAM, laut Waveshare nicht
   herausgeführt), GPIO6/GPIO7 (an der Antenne, Pads ohne Netz). Frei auf den Stiften und
   unbeschaltet: GPIO9, 10.
