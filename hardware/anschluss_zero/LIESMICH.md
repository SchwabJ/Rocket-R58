# Zero fest an der Originalplatine

Anschluss des Waveshare ESP32-S3-Zero (N8R8) an die Hauptplatine der Maschine.

- **CN4** ist der dauerhafte Anschluss (Kabel K1).
- **CNP** dient nur zum ersten Aufspielen und zur Rettung (Kabel K2), nie dauerhaft und nie in der laufenden Maschine.
- **Display** bleibt an CN5 und wird hier nicht angefasst.
- Der Zero bekommt 5 V an seinem 5V-Pin. Gewandelt werden nur die beiden Datenleitungen.

**Drei Dinge, bevor Strom an die Platine kommt:**

1. **Beine von R16/R17 isolieren und wegbiegen** (Abschnitt 2). Sonst kann eines blank neben der Netzseite des Netzteils liegen.
2. **K2 nur an die nackte Platine** (kein anderer Stecker, nichts an CN4) und **vor jedem USB-Einstecken die Piepser-Prüfung** (Abschnitt 5). K2 hat kein Schutzbauteil.
3. **USB-C und Netzstecker nie gleichzeitig** (Abschnitt 8).

Alle Kontrollen hier laufen stromlos mit dem Piepser, dem Ohm- oder dem Diodenbereich.

| Was | Verdrahtung von oben | Schaltplan | KiCad |
|---|---|---|---|
| Variante A, Kabel K1 | [Bild](bilder/variante_a_verdrahtung.png) | im selben Bild | `kicad/variante_a.kicad_sch` |
| Variante B, 74HCT14 | [Bild](bilder/variante_b_verdrahtung.png) | [Bild](bilder/variante_b_schaltplan.png) | `kicad/variante_b.kicad_sch` |
| Kabel K2, CNP am Zero | [Bild](bilder/kabel_cnp_verdrahtung.png) | [Bild](bilder/kabel_cnp_schaltplan.png) | `kicad/kabel_cnp.kicad_sch` |
| Kabel K2 am ESP32-C3 | [Bild](bilder/kabel_cnp_c3.png) | wie am Zero | – |
| Lötpunkte unter der Z1 | [Bild](bilder/rettung_z1_unten.png) | – | – |

Schaltpläne und Bilder entstehen aus einer Liste, `werkzeuge/netze.py`. Änderungen nur dort, danach `werkzeuge/schaltplan.py` (ERC und Netzlistenvergleich) und `werkzeuge/bilder.py` laufen lassen.

## 1. Wo welcher Anschluss liegt

Draufsicht auf die Bestückungsseite: Knopfzelle links, rotes Netzteil rechts, CN3 oben.

| Anschluss | Pin 1 | Pin 2 | Pin 3 | Pin 4 | Pin 1 liegt |
|---|---|---|---|---|---|
| **CN4** „SERIAL“, nur Lötaugen | 5 V | TX des Chips (Pin 36, über R16) | RX des Chips (Pin 37, über R17) | GND | **rechts**, am Platinenrand |
| **CNP**, Stiftleiste 1×4 | 5-V-Schiene | RESET | GND | BKGD (Pin 44) | **oben**, Seite Knopfzelle und CN3 |
| CN5 „TFT“, weiße Buchse | 5 V | TX0 | RX0 | GND | rechts |

Quelle: `docs/originalplatine/pins.md` (gemessen).

**Verwechslungsgefahr:** Links neben CN4 liegt **CN10** mit genau gleichen Lötaugen. CN10 Pin 2 und 3 führen auf andere Chip-Pins (20 und 19). Dort nichts anlöten. CN4 ist das Feld direkt am Platinenrand, darunter stehen R17 und R16.

## 2. Beim Ausbau: Beine von R16 und R17 isolieren

R16 und R17 sind passende Widerstände, nur bedrahtet statt SMD. **Sie bleiben, nichts wird getauscht oder umgelötet.** Ohne sie wären CN4 Pin 2 und 3 nicht mit dem Chip verbunden.

Zu tun ist nur etwas an den blanken Beinen: Das äußere Bein ist die Sendeleitung des Chips (Pin 36). Auf der erprobten Platine endete seine Schlaufe rechts neben dem roten Netzteil, geschätzt 5 bis 7 mm vor dem Stift 5 (Netzseite, 100–240 V).

1. Netzstecker ziehen, 5 Minuten warten, Platine ausbauen.
2. Jedes Bein einzeln mit hitzefestem Klebeband (Polyimid, „Kapton“) umwickeln, zwei Lagen, dann beide Widerstandskörper. Schrumpfschlauch geht nicht mehr darüber, weil beide Enden verlötet sind. Kein PVC-Isolierband, im Kasten sind es bis etwa 70 °C.
3. Beide Widerstände **nach links** biegen, in die freie Fläche unter CN10. Dabei das Bein dicht am Pad mit der Pinzette festhalten, damit kein Zug auf das Pad kommt.
4. Mit einem Streifen desselben Bandes auf der Platine festlegen. Kein Teil liegt näher als 8 mm an der rechten Kante des Netzteils.

**Nach dem Festkleben**, stromlos. Gemessen wird bis zum Chip, damit auch ein abgerissenes Pad auffällt. Chip-Pins 36 und 37 liegen an der oberen Kante des Chips (CN3 oben), von rechts gezählt der dritte und vierte (`pins.md`, „Lage“; [Bild](../../docs/originalplatine/aufspielen/34_chip.jpg)). Spitze nur aufsetzen, nicht schieben.

| Messung | Soll | Wozu |
|---|---|---|
| Ohm: CN4 Pin 2 ↔ Chip-Pin 36 | Wert von R16 | Sendeleitung vom Chip bis CN4 heil |
| Ohm: CN4 Pin 3 ↔ Chip-Pin 37 | Wert von R17 | Empfangsleitung heil |
| CN4 Pin 2 ↔ Pin 3 | piept nicht | Beine berühren sich nicht |

Der Wert ist unkritisch, alles bis 1 kΩ passt ohne Einschränkung (Abschnitt 7.2).

## 3. Variante A: Kabel K1 zur Trägerplatine Z1

Vier isolierte Litzen, 0,25 mm², höchstens 20 cm, temperaturfest (Silikon oder PTFE). **Beide Enden angelötet.** An J1 keine Buchse einlöten.

| Ader | von CN4 | nach Z1, J1 | Farbe | Zweck |
|---|---|---|---|---|
| 1 | **Pin 1** (rechts, Rand) | **Pin 1** „5V“ | rot | 5 V der Maschine |
| 2 | **Pin 2** | **Pin 3** „TX“ | grün | Chip sendet |
| 3 | **Pin 3** | **Pin 4** „RX“ | weiß | Chip empfängt |
| 4 | **Pin 4** (links) | **Pin 2** „GND“ | schwarz | Masse |

**Die Reihenfolge ist an beiden Enden verschieden.** Ein gerade durchverbundenes Kabel legt den Sendeausgang des Chips auf GND und die Masse auf den falschen Pin. Deshalb fest gelötete Litzen statt eines Steckers, in den ein fertiges Kabel passt.

![Kabel K1 von oben](bilder/variante_a_verdrahtung.png)

**Wann anlöten?** Erst nach dem Aufspielen über CNP, wenn Z1 (oder Variante B) da ist und die Platine ohnehin auf dem Tisch liegt. Beim letzten Lauf mit Rockets Software am Netz hängt an CN4 also **nichts**: keine Litze, kein freies Ende, nichts zu isolieren.

| Kontrolle nach dem Löten (alles stromlos) | Soll | Wozu |
|---|---|---|
| CN4 Pin 1 ↔ J1 Pin 1 „5V“ | piept | rote Ader richtig |
| CN4 Pin 2 ↔ J1 Pin 3 „TX“ | piept | grüne Ader richtig |
| CN4 Pin 3 ↔ J1 Pin 4 „RX“ | piept | weiße Ader richtig |
| CN4 Pin 4 ↔ J1 Pin 2 „GND“ | piept | schwarze Ader richtig |
| CN4 Pin 1 ↔ 2, 1 ↔ 3, 2 ↔ 3, 3 ↔ 4 | viermal **still** | keine Zinnbrücke |
| CN4 Pin 1 ↔ 4, 2 ↔ 4 | **kein Dauerton** (1 ↔ 4 darf wegen der Kondensatoren kurz anpiepen) | an J1 liegen diese Adern nebeneinander |

- **Firmware:** Board „Trägerplatine Z1“, unverändert. Beide Datenleitungen sind invertiert (`firmware/n/main/boards/traeger_zero.h`).
- **J2 (Display), J3, J4** bleiben für diesen Anschluss leer.
- Z1 hat eigene Bauteile namens R16 und R17. Gemeint sind hier immer die der Originalplatine.

## 4. Variante B: ohne Z1, mit einem 74HCT14

Gleiche Aufgabe, gleiche Pins am Zero, **gleiche Firmware** wie Variante A (Belege unten). Der 74HCT14 ist ein Inverter mit Schmitt-Trigger, er hebt 3,3 V auf 5 V und dreht beide Signale genau wie Z1.

### Teile

| Bez. | Teil | Zweck |
|---|---|---|
| U1 | **CD74HCT14E** (DIP-14, −55…125 °C). **Nicht 74HC14**, der erkennt 3,3 V nicht sicher | Pegel in beide Richtungen |
| D1 | 1N5819 (oder 1N5817), Ring zum Zero | sperrt USB → Maschine |
| C1 | 100 nF, keramisch, direkt an U1 Pin 14 und 7 | Abblockung |
| R1 | 1 kΩ | schützt den Eingang, wenn nur USB da ist |
| R2 | 100 kΩ | hält „Ruhe“, solange der ESP startet |
| R3 | 470 Ω | begrenzt den Strom bei vertauschten Adern auf 10 mA |
| R4 | 100 kΩ | hält „Ruhe“ bei offener Ader |
| R5, R7 | 2,2 kΩ | Teiler 5 V → 3 V, oben |
| R6, R8 | 3,3 kΩ | Teiler 5 V → 3 V, unten |

### Verdrahtung

| Nr. | von | nach | Farbe | Zweck |
|---|---|---|---|---|
| 1 | CN4 Pin 1 | U1 Pin 14, C1, D1 ohne Ring, R4, R7 | rot | 5 V der Maschine |
| 2 | D1 **mit Ring** | Zero **5V** | rot | Versorgung Zero |
| 3 | CN4 Pin 4 | U1 Pin 7, C1, Zero **GND** | schwarz | Masse |
| 4 | CN4 Pin 2 | U1 Pin 3, R4 (anderes Ende an 5 V) | grün | Chip sendet |
| 5 | U1 Pin 4 | R5 → Knoten → R6 → GND; **Knoten an Zero GP1** | – | Empfang am ESP |
| 6 | Zero **GP2** | R1 → U1 Pin 1; R2 von U1 Pin 1 nach GND | – | ESP sendet |
| 7 | U1 Pin 2 | R3 → CN4 Pin 3 | weiß | Chip empfängt |
| 8 | 5 V der Maschine | R7 → Knoten → R8 → GND; **Knoten an Zero GP13** | – | „Maschine hat Strom“ |
| 9 | U1 Pin 5, 9, 11, 13 | GND | – | unbenutzte Eingänge |
| – | U1 Pin 6, 8, 10, 12 | **offen lassen** | – | unbenutzte Ausgänge |

| Kontrolle vor dem Anlöten an CN4 | Soll | Wozu |
|---|---|---|
| Rot ↔ Schwarz | piept nicht, mehrere kΩ | kein Kurzschluss |
| Grün ↔ Schwarz, Weiß ↔ Schwarz, Grün ↔ Weiß, Rot ↔ Grün, Rot ↔ Weiß | alle fünf piepen nicht | Datenleitungen frei |
| Diodentest: rote Spitze an CN4-Rot, schwarze an Zero 5V | 0,15 bis 0,35 V | D1 richtig herum |
| Ohm: Zero GP1 ↔ GND, Zero GP13 ↔ GND | beide 1 bis 3,3 kΩ | Teiler da, kein Schluss |

Danach gelten dieselben Kontrollen am CN4-Ende wie bei Variante A.

![Variante B, Schaltplan](bilder/variante_b_schaltplan.png)

![Variante B, Verdrahtung von oben](bilder/variante_b_verdrahtung.png)

### Passt die Firmware von Z1 wirklich?

Verglichen mit `firmware/n/main/boards/traeger_zero.h` und dem Code:

| Pin | Auf Z1 | In Variante B | Folge |
|---|---|---|---|
| GP1, GP2 | invertiert | U1 invertiert ebenso; GP1 hat den Teiler R5/R6, GP2 R2 nach GND | gleich |
| GP13 | 1 = Maschine hat 5 V | Teiler R7/R8 gibt bei 5 V rund 3,0 V | gleiche Polung |
| GP11, GP12 (Display) | Pegelstufen, GP11 mit 10 kΩ nach 3,3 V | offen | an CN4 (`N_AN_CN4`) startet `leitung.c` keinen Display-UART |
| GP4, GP5, GP8 (Sensor, Leck) | extern beschaltet | offen | die Pins stehen nur in `board.h`, kein Code liest sie aus |

Kommt später eine Auswertung für Leck oder Sensor dazu, muss sie bei Variante B abgeschaltet sein.

### Warum nicht das BSS138-Modul?

Es braucht weniger Lötstellen, invertiert aber nicht. Die Firmware bräuchte ein eigenes Board, und es liefe ein anderer Stand als der geprüfte. Außerdem muss der Chip dort zwei 10-kΩ-Widerstände durch R16 herunterziehen, R16 darf dann höchstens rund 500 Ω haben (Abschnitt 7.2). Liegt nur dieses Modul da, geht es, aber erst mit dieser Firmware-Änderung.

## 5. Kabel K2: Aufspielen über CNP

Drei direkte Drähte und eine Brücke, am echten Chip erprobt. **Ohne Diode und ohne Widerstand:** Mit einer Diode blieben dem Chip rund 2,8 V, der Löscher verlangt aber mindestens die Warnstufe 2,72 bis 2,88 V. Den Schutz übernimmt allein der Ablauf unten.

| Ader | von CNP | nach ESP | Farbe | Zweck |
|---|---|---|---|---|
| 1 | **Pin 1** (oben) | **3V3** | orange | 3,3 V für den Chip |
| – | Pin 2 | – | – | RESET, **frei lassen** |
| 2 | **Pin 3** | **GND** | schwarz | Masse |
| 3 | **Pin 4** (unten) | **GPIO 10** | blau | BKGD |
| 4 | – | **Brücke** GPIO 10 ↔ GND, steckbar | gelb | hält den Chip beim USB-Einstecken an |

- Am CNP-Ende **ein** Buchsengehäuse 1×4 (2,54 mm), Kontakt 2 leer, Pin-1-Seite farbig markiert. Kürzer als 15 cm.
- Der 5V-Pin liegt neben GND und 3V3: am Steckbrett die Löcher zukleben.
- **Dasselbe Kabel am ESP32-C3** macht Schutzprobe, erstes Löschen und Rettung (Ablauf: `docs/anleitung/aufsetzen.md`, Schritte 7 und 8). Der Zero kann das auch, ist aber nur der Ersatzweg: Am C3 lief der Taktabgleich schon an diesem Chip.

| Signal | Zero (S3) | ESP32-C3 SuperMini | Beleg für den C3 |
|---|---|---|---|
| Versorgung | 3V3 | Aufdruck **3.3** | `werkzeuge/bdm_schutzprobe/bdm_schutzprobe.py:128`, `werkzeuge/bdm_abgleich/bdm_abgleich.py:120` |
| Masse | GND | Aufdruck **G** | wie oben |
| BKGD | GP10 | Aufdruck **10** (GPIO10) | wie oben; `bdm_kern/port/bdm_port.h:25` `BDM_PIN 10` |
| frei lassen | 5V | Aufdruck **5V** | – |

Neben der 10 liegt am C3 die **9**. Berührt die Brücke sie beim Einstecken, startet der C3 im Lademodus (`werkzeuge/bdm_leser/LIESMICH.md`).

![Kabel K2 am Zero](bilder/kabel_cnp_verdrahtung.png)

![Kabel K2 am ESP32-C3](bilder/kabel_cnp_c3.png)

![Kabel K2, Schaltplan](bilder/kabel_cnp_schaltplan.png)

### 5.1 Bedingungen, sonst nicht stecken

1. Netzstecker gezogen, 5 Minuten gewartet.
2. Platine ausgebaut, **jeder** Stecker ab: Z3, CN1, CN2, CN3, CN5, CN7, CN8, CN9.
3. An CN4 hängt **nichts**: kein K1, keine 5-V-Litze.
4. Am ESP steckt kein USB.

### 5.2 Kontrollen

Am fertigen Kabel, einmal, Brücke ab, nirgends gesteckt:

| Messung | Soll |
|---|---|
| Kontakt 1 ↔ 3, 3 ↔ 4, 1 ↔ 4 | dreimal still |
| Kontakt 1 ↔ 3V3-Ende, 3 ↔ GND-Ende, 4 ↔ GPIO-10-Ende | dreimal piept |
| am ESP allein: Stift 5V ↔ Stift 3V3 | kein Dauerton |

**Bei jedem Aufstecken, vor dem USB (Pflicht).** Brücke noch ab. Gemessen wird immer an den **beschrifteten Stiften des ESP**, nicht am Kabelende, damit auch ein am ESP falsch gestecktes Ende auffällt. „Dauerton“ heißt: piept, solange die Spitzen anliegen; ein kurzes Anpiepen zählt nicht.

| Nr. | Messung | Soll |
|---|---|---|
| 1 | Stift 3V3 ↔ CN4 Pin 1 | **Dauerton** |
| 2 | Stift GND ↔ CN4 Pin 4 | **Dauerton** |
| 3 | Stift 10 ↔ Chip-Pin 44 (obere Kante des Chips, ganz links) | **Dauerton** |
| 4 | Stift 3V3 ↔ CN4 Pin 4 | kein Dauerton |
| 5 | Stift 5V ↔ CN4 Pin 1 | kein Dauerton |
| 6 | **jetzt Brücke stecken:** Stift 10 ↔ Stift GND | Dauerton |

**Stimmt eine Zeile nicht: kein USB.** Dann USB einstecken, Brücke ziehen, wenn das Programm es sagt, aufspielen, USB ziehen, K2 abziehen.

**Reihenfolge:** stecken → Piepser 1 bis 5 → Brücke → Piepser 6 → USB.

### 5.3 Rettung mit dem Zero auf der Z1, falls kein ESP32-C3 da ist

Die Z1 führt GPIO 10, 3V3 und GND nicht auf einen Stecker. Alle 18 Stifte des Zero sind aber durch die Platine gelötet (`hardware/traegerplatine_zero/werkzeuge/entwurf.py`, `ZERO_PINS`), die Punkte liegen auf der Unterseite.

![Lötpunkte unter der Z1](bilder/rettung_z1_unten.png)

1. Netzstecker gezogen, 5 Minuten warten, alle Stecker an der Platine ab (5.1).
2. **Den Zero von CN4 trennen:** alle vier Adern von K1 an CN4 ablöten und einzeln isolieren. Sonst liegen zwei Quellen auf der 5-V-Schiene, und die Kontrollen 1 und 2 wären immer bestanden, egal wie K2 steckt.
3. USB ab. Je eine kurze Litze an die Punkte 3V3, GND und GPIO 10 löten, die anderen Enden ins Steckbrett.
4. K2 und Brücke dort stecken, Kontrollen 5.2 (an den drei Lötpunkten), dann USB.
5. Danach die drei Litzen ablöten, K1 wieder anlöten, Kontrollen aus Abschnitt 3.

## 6. 5 V am Tisch ohne Netz (K3)

K1 speist die Platine **nicht** aus dem USB des Zero, die Diode D1 auf Z1 sperrt. Für die Tischprobe überbrückt **eine Litze** unter der Z1 den 5V-Lötpunkt des Zero mit J1 „5V“ (Bild in 5.3, die beiden Punkte liegen nebeneinander). Der Weg ist erprobt: Mac → USB-C → 5V-Stift → Hauptplatine, Platine und Display liefen so stundenlang. Die Polung kann nicht verwechselt werden, Masse ist über K1 schon verbunden.

1. Netzstecker gezogen, K2 ab, CNP leer, USB ab.
2. Litze anlöten.
3. Vor dem USB: Zero-5V-Punkt ↔ CN4 Pin 1 piept, CN4 Pin 1 ↔ Pin 4 kein Dauerton.
4. USB an den Mac oder an ein Netzteil ab 1 A.
5. Danach USB ab, **Litze wieder ablöten.** Kontrolle: rote Spitze am Zero-5V-Punkt, schwarze an CN4 Pin 1, **kein Dauerton**. Bleibt die Litze drin, fehlt D1, und bei USB und Netz zugleich speist die Maschine den Rechner und umgekehrt.

Dass der Spannungsregler der Platine (RECOM) rückwärts gespeist werden darf, steht **nicht** in seinem Datenblatt. Es ist nur aus der Praxis belegt.

## 7. Rechnungen

Quellen: [DS] MC9S08PA60 Datenblatt, [S3] ESP32-S3 Datenblatt v2.2, [HCT] TI SCHS402 (CD74HCT14), [R] RECOM R-78E-0.5 (9/2025), [Z1] `hardware/traegerplatine_zero/LIESMICH.md`.

### 7.1 Pegel

| Strecke | geliefert | verlangt | Reserve |
|---|---|---|---|
| ESP direkt an CN4 Pin 3 | 3,3 V | ≥ 0,70 × 5 V = 3,5 V [DS Tab. 3] | **negativ, nicht zulässig** |
| B: GP2 high → U1 | 0,8 × 3,23 V × 100/101 = 2,56 V [S3 Tab. 5-4] | V_T+ ≤ 2,1 V [HCT 6.4] | 0,46 V |
| B: GP2 low → U1 | ≤ 0,33 V | V_T− ≥ 0,5 V | 0,17 V |
| B: U1 high → Chip | ≥ VCC − 0,1 V | ≥ 0,70 × VCC | 1,4 V |
| B: U1 low → Chip, mit 517 Ω und Pull-up 30 kΩ | ≤ 0,19 V | ≤ 0,30 × 5 V = 1,5 V | 1,3 V |
| B: Teiler → GP1 bei 4,8…5,15 V, 5-%-Widerstände | 2,71…3,21 V | ≥ 2,48 V und ≤ 3,6 V | 0,23 V / 0,39 V |
| A: Pegel auf Z1 | – | – | gerechnet in [Z1], „Pegel“ |

### 7.2 Grenzwerte für R16 und R17

Eine Bitzeit bei 115200 Baud dauert 8,7 µs.

| Schaltung | R16 höchstens | R17 höchstens | begrenzt durch |
|---|---|---|---|
| A (Z1) | rund 11 kΩ | rund 11 kΩ | R16: Gate-Kapazität; R17: Pull-up 30 kΩ des Chips gegen V_IL 1,5 V |
| B (74HCT14) | rund 11 kΩ | rund 11 kΩ | R16: Pull-up 100 kΩ gegen V_T− 0,5 V; R17 wie oben |
| BSS138-Modul | rund 500 Ω | rund 6 kΩ | R16: zwei Pull-ups 10 kΩ (0,83 mA) gegen V_IL des ESP 0,825 V, dazu 330 Ω Schutz |

Empfehlung mit Abstand für Störungen: **höchstens 1 kΩ**. Welcher Wert genau aufgelötet ist, steht nirgends im Repo, geplant waren 47 Ω. Nach unten gibt es keine Grenze, der Strom bei vertauschten Adern ist schon durch 470 Ω in A und B auf 10 mA begrenzt (erlaubt 25 mA je Pin [DS S. 9]).

### 7.3 Kabel K2

**Spannung am Chip:** Löschen und Schreiben brauchen ≥ 2,7 V [DS Tab. 13]. Vor dem Löschen fragt der Löscher den Chip selbst: Warnstufe 2, sie schlägt zwischen 2,72 und 2,88 V an [DS Tab. 4; `werkzeuge/bdm_loescher/kern/loescher_kern.c`, `STUFE_NOETIG`].

| 3,3 V am ESP | am Chip (ohne Bauteil) | Abstand zu 2,7 V | Abstand zu 2,88 V |
|---|---|---|---|
| 3,23 V (−2 %) | 3,23 V | 0,53 V | 0,35 V |
| 3,14 V (−5 %) | 3,14 V | 0,44 V | 0,26 V |

Der Abfall auf den Drähten ist vernachlässigt. Der Strom der Platine an CNP 1 ist nicht gemessen (der Chip allein zieht ≤ 14,8 mA [DS Tab. 5]). Wie weit der 3V3-Pin beim WLAN-Senden einbricht, ist nicht belegt: beim Löschen und Schreiben nicht oder nur gedrosselt senden.

**BKGD ohne Reihenwiderstand:** Treiben ESP und Chip gegeneinander, fließen höchstens 7,3 mA für unter 1 µs, erlaubt sind 25 mA.

**Jede falsche Lage des Steckers.** Kontakt 1 = 3V3, 3 = GND, 4 = GPIO 10. Alle digitalen Pins außer PTA2/PTA3 haben Schutzdioden nach VDD und VSS [DS, Fußnoten zu den Grenzwerten].

| Lage | 3V3 liegt an | GND liegt an | GPIO 10 liegt an | fällt auf durch | würde USB trotzdem eingesteckt |
|---|---|---|---|---|---|
| richtig | CNP 1 | CNP 3 | CNP 4 | – (alle bestanden) | – |
| 180° verdreht | BKGD | RESET | 5-V-Schiene | 1, 2, 3 | 3,3 V ohne Begrenzung in den Pin eines unversorgten Chips: **kann ihn zerstören** (erlaubt 2 mA, absolut 25 mA [DS Tab. 3]) |
| um 1 nach unten | RESET | BKGD | – | 1, 2, 3 | wie oben, über RESET |
| um 1 nach oben | – | RESET | GND | 1, 2, 3 | Chip ohne Strom, GPIO 10 arbeitet gegen Masse |
| verdreht und um 1 versetzt | – | CNP 3 (**richtig!**) | RESET | **1** und 3 | Chip ohne Strom |
| verdreht, andere Seite | GND | 5-V-Schiene | – | 1, 2, 3, 4 | Kurzschluss am 3V3 des ESP |
| weiter versetzt | höchstens ein Draht zufällig richtig | | | 1 oder 2 | nicht ausprobieren |
| 3V3-Ader auf dem 5V-Pin des ESP | CNP 1 führt 5 V | | | 1 | der Chip läuft an 5 V und treibt BKGD bis 5 V in GPIO 10 (erlaubt 3,6 V): **ESP in Gefahr** |

Zeile „verdreht und um 1 versetzt“ zeigt, warum GND allein nicht reicht. Auch bei einzeln gesteckten Drähten bestehen die Kontrollen 1 bis 3 nur, wenn jeder an seinem Stift sitzt: CNP 1 ist die Schiene an CN4 Pin 1, CNP 3 die Masse an CN4 Pin 4, CNP 4 der Chip-Pin 44 (`pins.md`). An RESET hängt nur R1 (3,3 kΩ) zur Schiene, das piept nicht.

| Weiterer Fehler | Folge | Schutz |
|---|---|---|
| 5 V auf der Schiene, während K2 steckt | 5 V am 3V3-Pin des ESP: ESP und Chip-Eingänge in Gefahr | Bedingungen 5.1: kein Netz, nichts an CN4 |
| Draht löst sich beim Löschen | Löschen oder Schreiben bricht ab, Chip eventuell verloren | Stecker festkleben, nichts anfassen |

### 7.4 Reicht der 5-V-Regler?

Der RECOM R-78E5.0-0.5 liefert 0,5 A bis 70 °C Umgebung, bei 85 °C noch 60 % [R S. 2]. Der Chip löst zwischen 4,2 und 4,4 V einen Reset aus [DS Tab. 4]. Mit den Toleranzen aus [R S. 2] liegt die Schiene bei mindestens 4,8 V, es bleiben 0,4 V.

| Verbraucher | Strom | Beleg |
|---|---|---|
| Chip | 15 mA | [DS Tab. 5] |
| Pumpen-Optokoppler (470 Ω) | 8 mA | gerechnet |
| Pegelwandler, Teiler | 5 mA | gerechnet |
| LED auf dem Zero | 10 mA | Annahme |
| ESP rechnet | 60 mA | [S3 Tab. 5-9], Unterschied Leerlauf/Volllast |
| ESP sendet, 802.11b, 21 dBm | 340 mA | [S3 Tab. 5-7] |
| ESP sendet, 802.11g, 19 dBm | 291 mA | [S3 Tab. 5-7] |
| ESP empfängt | 91 mA | [S3 Tab. 5-7] |
| Original-Display | **nicht belegt**, Annahme im Repo 200 bis 300 mA | – |

| Betriebsfall | ohne Display | bleibt fürs Display |
|---|---|---|
| Senden mit 802.11b, volle Leistung | 438 mA | **62 mA** |
| Senden ohne 802.11b, 19 dBm | 389 mA | 111 mA |
| Senden bei rund 9 dBm (Richtwert aus Bluetooth, 193 mA [S3 Tab. 5-8]) | 291 mA | 209 mA |
| Empfang, Dauerzustand | 189 mA | **311 mA** |

**Ergebnis:** Im Dauerzustand reicht es. Beim Senden mit voller Leistung liegt die Spitze über den 0,5 A, für die der Regler gebaut ist. Was er dann tut, steht nicht im Datenblatt.

**Maßnahme ist die Firmware, kein Bauteil:** Die Sendeleistung ist im Bau für CN4 auf 11 dBm begrenzt (`CONFIG_ESP_PHY_MAX_WIFI_TX_POWER` in `sdkconfig.defaults.traeger_cn4`). Die Grenze gilt auch für 802.11b, das bleibt deshalb an. Die Reichweite am Aufstellort ist damit nicht gemessen. Ein Kondensator hilft nicht: Ein langes 802.11b-Paket dauert rund 12 ms, 0,1 A Fehlstrom würden 200 µF um 6 V entladen, und mehr als 220 µF darf der Regler nicht sehen [R S. 1].

**Beleg aus der Praxis:** Ein ESP32-C3 lief neben dem Original-Display an den 5 V der Maschine. Sein Datenblatt nennt mit 335 mA fast denselben Spitzenstrom wie der S3. Das spricht dafür, ersetzt aber keinen Nachweis.

Fällt die Schiene doch ein, geht der Chip in den Reset. Im Reset sind seine Ausgänge aus, die Heizungen fallen ab.

## 8. USB und Maschine gleichzeitig

Der 5V-Pin des Zero ist ohne Diode mit der USB-C-Buchse verbunden (Schaltplan Waveshare, Netz VBUS).

| Lage | was passiert |
|---|---|
| nur USB | D1 sperrt. Die Hauptplatine bekommt keinen Strom, der ESP läuft allein |
| nur Maschine | Normalbetrieb |
| beide | Die Maschine ist geschützt (D1). **Der Rechner nicht:** Die 5 V der Maschine liegen an seiner USB-Buchse. Außerdem verbindet das Kabel seine Masse mit dem Schutzleiter der Maschine |

**Regel:** USB-C nur bei gezogenem Netzstecker. Muss es doch einmal gleichzeitig sein, dann nur mit einem Kabel oder Adapter ohne 5-V-Ader. Ein Bauteil auf unserer Seite kann das nicht verhindern, weil die Verbindung auf dem Zero selbst liegt.

## 9. Einbau

- **Abstand:** Litzen, Zero und Platine mindestens 8 mm weg von allem, was Netzspannung führt: rotes Netzteil (Stifte 1 und 5), grüne Klemme Z3, Sicherung, Relais. Kabel von CN4 nach oben Richtung CN9 führen, nicht über das Netzteil.
- **Zugentlastung:** Litzen kurz hinter CN4 festlegen, damit nichts an den Lötaugen zieht.
- **Isolieren:** Zero und Platine einzeln in Schrumpfschlauch oder ein kleines Kunststoffgehäuse. Die Antenne liegt am Ende gegenüber der USB-Buchse und darf nicht an Metall liegen.
- **Platz in der Maschine:** nicht festgelegt.

## 10. Offen

- K2 hat kein Schutzbauteil: Schutz nur durch 5.1 und 5.2.
- Der Strom des Original-Displays ist nicht belegt. Das stört nicht, solange die Sendeleistung begrenzt ist.
