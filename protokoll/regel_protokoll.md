# Protokoll Netzrechner (ESP32-S3) ↔ Regelrechner (STM32G071)

Version 1. Umsetzung: `firmware/gemeinsam/rr_protokoll.h/.c` und `firmware/gemeinsam/rr_einst.h`. Diese Dateien bauen **beide** Rechner, so kann keine Seite von der anderen abweichen. Test: `make -C firmware/gemeinsam/test`.

## Rollen

- Der **STM32** regelt und sichert. Er entscheidet über jeden Ausgang und lehnt jeden Wunsch ab, der eine Grenze verletzt. Ohne S3 läuft er sicher weiter.
- Der **S3** bedient: Er schickt Wünsche (Befehle, Einstellungen) und zeigt den Zustand. Er kann nichts erzwingen.

## Leitung und Rahmen

- UART 115200 Baud, 8N1. S3 GPIO47 (TX) → STM32 PA3 (USART2_RX), STM32 PA2 (USART2_TX) → S3 GPIO48 (RX), je 1 kΩ in Serie.
- Rahmen: `COBS(Inhalt) 0x00`. Inhalt: `Version | Typ | Folge | Nutzdaten | CRC16 (lo, hi)`.
- CRC-16/CCITT-FALSE (Polynom 0x1021, Start 0xFFFF, Prüfwert „123456789“ = 0x29B1) über Version bis Nutzdaten.
- Nutzdaten höchstens 160 Byte. Alle Zahlen Little Endian, jedes Feld einzeln gepackt.
- Ein Rahmen mit falscher CRC, falscher Länge oder falscher Version wird verworfen und gezählt. Das nächste 0x00 setzt den Empfänger zurück.

## Nachrichten

| Typ | Richtung | Nutzdaten | Zweck |
|---|---|---|---|
| 0x01 HALLO | S3 → STM32 | u16 S3-Version | Verbindungsaufbau, nach jedem S3-Start |
| 0x02 HERZ | S3 → STM32 | – | spätestens alle 200 ms, wenn sonst nichts gesendet wird |
| 0x03 BEFEHL | S3 → STM32 | u8 Befehl, i32 Argument | siehe `rr_befehl_t` |
| 0x05 EINST_LESEN | S3 → STM32 | u16 Schlüssel | eine Einstellung mit Grenzen lesen |
| 0x06 EINST_SCHREIBEN | S3 → STM32 | u16 Schlüssel, i32 Wert | eine Einstellung schreiben |
| 0x80 HALLO_ANTWORT | STM32 → S3 | u16 Firmware, u32 CRC32 des Abbilds, u8 Reset-Ursache, u16 Einstellungs-Version, u8 Protokoll, optional u8 Gerät | Antwort auf HALLO, Versionsabgleich für das Update, Gerätekennung (unten) |
| 0x81 STATUS | STM32 → S3 | 58 Byte, `rr_status_t` | alle 100 ms: Zustand, Temperaturen, Stellgrößen, Ausgänge, Eingänge, Netzseite, Sonden, Drücke, Gesamtstrom, Bezug, Waage, Fehler |
| 0x82 EREIGNIS | STM32 → S3 | u8 Art, u32 Laufzeit, i32 a, b, c | Bezug begonnen/beendet, Fehler gesetzt/quittiert, Füllen, Einrichtungsergebnis, Zustandswechsel |
| 0x83 ANTWORT | STM32 → S3 | u8 Typ, u8 Folge, u8 Ergebnis | auf jeden BEFEHL und HALLO |
| 0x84 EINST | STM32 → S3 | u16 Schlüssel, i32 Wert, i32 min, i32 max, u8 Ergebnis | auf EINST_LESEN und EINST_SCHREIBEN |

## Zeitverhalten und Fehlerfälle

- Der S3 wiederholt einen unbeantworteten BEFEHL nach 100 ms, höchstens 3 ×, mit **derselben Folgenummer**. Der Regler führt eine Wiederholung nicht noch einmal aus, er antwortet nur erneut. Als Wiederholung gilt nur ein BEFEHL mit gleicher Folgenummer, gleichem Befehl **und** gleichem Argument wie der zuletzt ausgeführte, höchstens 1 s nach dessen Ausführung (`RR_WIEDERHOLFENSTER_MS`). Sonst würde nach dem Überlauf der 8-Bit-Folge ein neuer Befehl, auch AUS, verworfen und trotzdem bestätigt.
- Sieht der STM32 1 s lang keinen gültigen Rahmen, gilt die Verbindung als weg (Flag `RR_FL_VERBINDUNG` aus). Er regelt mit den gespeicherten Sollwerten weiter, Hebel und Füllen bleiben wirksam. Nach 15 min ohne Verbindung geht er in Standby.
- Ein verlorener STATUS ist unkritisch, der nächste folgt nach 100 ms. Ereignisse tragen die Laufzeit, damit der S3 Lücken erkennt.

## Einstellungen

- Eine gemeinsame Liste (`rr_einst.h`, X-Makro): Schlüssel, Name, Minimum, Maximum, Werkswert, Einheit, „sicherheitsrelevant“.
- **Der STM32 setzt die Grenzen durch** und speichert die Werte im eigenen Flash. Sicherheitsrelevante Werte (Kennlinien, Grenzen, Regler, Füllzeit, Stromgrenze) lassen sich nur im Standby, in der Einrichtung oder im Service ändern.
- Neue Einstellungen kommen **nur am Ende** dazu, damit die Schlüssel stabil bleiben.
- Werte sind ganzzahlig: Temperaturen in 0,01 °C, Faktoren × 1000, Zeiten wie angegeben.

## Anschlüsse: Hebelpolarität und Lecktrockenwert

Die HAL meldet nur Rohwerte: `hebel_roh` (Pegel des Hebeleingangs) und `leck_roh` (ADC-Rohwert des Lecksensors). Beide stehen auch im ROH (`hebel_roh` u8, `leck_roh` u16, am Ende der Nutzdaten), damit die Oberfläche sie in der Einrichtung live anzeigen kann. Die Auswertung steckt im Kern und hängt an zwei neuen Einstellungen am Ende der Liste (beide sicherheitsrelevant, Werk 0):

- `hebel_oben_pegel`: 0 = unbekannt, 1 = Rohpegel low bei Hebel oben, 2 = high. **Solange 0: Der Hebel gilt als unten.** Kein Bezug, keine Pumpe über den Hebel, auch nicht im Standby; Spülen und Entkalken lehnen ab. `RR_B_EINRICHTUNG` mit `RR_ES_FERTIG` wird ohne Polarität abgelehnt.
- `leck_trocken`: ADC-Rohwert des trockenen Lecksensors, 0 = unbekannt. Der Kern bildet leck_promille = leck_roh / leck_trocken (auf 1000 begrenzt) und vergleicht mit der Schwelle (850 ‰). **Mit `leck_an` = 1 und `leck_trocken` = 0 ist die Lecküberwachung nicht scharf** (Leckzustand „unbekannt“, kein Fehler, die Maschine bleibt freigegeben). Einmalig gemeldet als Ereignis `RR_EV_ANSCHLUSS` mit a = `RR_AN_LECK_NICHT_SCHARF`, c = aktueller Rohwert.

Einrichtungsschritt `RR_ES_ANSCHLUESSE`, Eingaben mit `RR_B_EINGABE`:

| arg | Bedeutung | Wirkung |
|---|---|---|
| 1 | „Hebel ist jetzt unten“ | merkt den Rohpegel; Ereignis `RR_AN_HEBEL_UNTEN` (b = Rohpegel) |
| 2 | „Hebel ist jetzt oben“ | Rohpegel muss sich vom gemerkten unterscheiden: dann `hebel_oben_pegel` = 1 oder 2, Ereignis `RR_AN_HEBEL_OBEN` (b = Rohpegel, c = Polarität), Schritt endet OK (Ergebnis = Polarität). Gleicher Pegel: `RR_ABGELEHNT` und Ereignis `RR_AN_HEBEL_GLEICH`, Schritt läuft weiter. Ohne vorheriges arg 1: `RR_FALSCHER_ZUSTAND`. |
| 3 | „Lecksensor ist trocken“ | speichert den aktuellen Rohwert als `leck_trocken` (Ereignis `RR_AN_LECK_TROCKEN`, c = Rohwert); `RR_ABGELEHNT` bei Rohwert 0. Gehört vor arg 2, danach läuft der Schritt nicht mehr. |

Die Einstellungen werden wie alle internen Änderungen gesammelt gespeichert (frühestens 5 s später, nur bei Pumpe und Ventilen aus).

## Netzschalter und Hauptrelais

Netz L liegt dauerhaft auf der Platine (N bis zum Originalschalter), das Hauptrelais K6 schaltet L der ganzen Maschine; der Originalschalter schaltet nur noch N und ist für L ein Signal. Änderungen am Protokoll (Version bleibt 1, beide Seiten bauen dieselben Dateien):

- **STATUS** trägt nach `eingaenge` das Byte `netz` (Bits `RR_N_*` in `rr_protokoll.h`): Bit 0 `RR_N_SCHALTER` Netzschalter ein, Bit 1 `RR_N_HR_SOLL` Hauptrelais angesteuert, Bit 2 `RR_N_HR_IST` Rücklesen meldet Spannung hinter K6, Bit 3 `RR_N_LASTEN_FREI` Lasten freigegeben (Relais zu und zurückgelesen). `strom_platine_ma` entfällt, `strom_maschine_ma` ist der Gesamtstrom (U14, ohne Netzteil). STATUS 57 Byte.
- **Eingang Bit 4** heißt jetzt `RR_I_STROM`: Gesamtstromsensor plausibel (vorher „Wandler gesteckt“).
- **ROH**: `wandler_ma` und `acs_ma` werden zu `strom_ma` (u16, Gesamtstrom auch bei unplausiblem Sensor) und `strom_mitte_mv` (u16, Nullpunkt am ADC-Pin, Soll ≈ 1500 mV).
- **Ergebnis 9 `RR_SCHALTER_AUS`**: Ein, Entkalken, Einrichtungsschritte mit Last und Ausgang ein werden bei ausgeschaltetem Netzschalter abgelehnt. REST: 409, Text „Netzschalter der Maschine ist aus“.
- **Fehler**: F17 heißt „Gesamtstrom unplausibel“, neu F26 „Hauptrelais zieht nicht an oder Hauptsicherung F3 ausgelöst“ und F27 „Hauptrelais klebt (L-Kontakt)“ (`RR_F_ANZAHL` 28).
- **Einstellungen**: `wandler_ma_pro_v` entfällt; die Schlüssel dahinter rücken auf, `RK_EINST_LAYOUT` 2 (altes Flash-Abbild: Werkseinstellungen und F22). `strom_max_ma` höchstens 8.600 mA aus `RR_F3_NENN_MA` (`rr_einst.h`).
- Ausgänge: `RR_A_FESTWASSER` und `RR_A_TANKVENTIL` bleiben getrennte Bits und schalten dasselbe Relais K3; das Hauptrelais hat kein Ausgangsbit (es folgt aus `netz`).

## Steuerausgang Pumpe und BEZUG_STOP

Ausgang PC8 (Pumpe PWM, J11 Pol 3, 5 V über 74AHCT1G125, 100 k Pull-down). Er wirkt nur zusammen mit dem Pumpenrelais K1: Der Steuerwert ist nur dann größer als 0, wenn der Kern K1 gerade einschaltet. Alle Schutzfunktionen (Pumpenschonung F25, Bezug-Höchstdauer, Wassermangel, Lastenfreigabe, Fehler mit Gesamtabschaltung) gelten unverändert vorrangig, weil der Wert erst aus dem endgültigen K1-Bit berechnet wird.

- **STATUS** 58 Byte: neues letztes Feld `pumpe_pwm` (u8) = aktueller Steuerwert in %, `0xFF` = PWM-Modus aus (`pumpe_pwm_modus` = 0). Ohne Signal (Pin low) steht 0. `rr_unpack_status` verlangt die Länge genau: Ein STM32 mit älterem Abbild (57 Byte) wird nicht verstanden, bis der S3 sein eingebettetes `regel.bin` aufgespielt hat (Vergleich über `bild_crc` in HALLO_ANTWORT). `RR_VERSION` bleibt 1, weil noch keine Platine mit dem alten Stand existiert.
- **`bezug_ds` mit Vorbrühen** (Hauptplatine, ab 1.12): Im STATUS und im EREIGNIS „Bezug beendet“ steht die Shot-Zeit. Sie bleibt 0, solange das Vorbrühen läuft (Pumpe an und Pause), und zählt ab dem Ende der Pause. Geht der Hebel vorher herunter, bleibt sie 0. Ohne Vorbrühen zählt sie ab dem Hebel, bis 1.9 immer. Die Höchstdauer `bezug_max_s` rechnet weiter ab dem Hebel, mit Vorbrühen endet der Bezug also bei einer kleineren `bezug_ds`.
- **Befehl 18 `RR_B_BEZUG_STOP`** (arg 0): vom S3 gesendet, wenn das Zielgewicht der Waage erreicht ist. Nur im Zustand BEZUG gültig, sonst `RR_FALSCHER_ZUSTAND`. Die Pumpe geht aus und bleibt aus, bis der Hebel wieder unten ist (wie bei der Bezug-Höchstdauer). Der Bezug endet danach wie sonst mit dem Hebel: Ereignis `BEZUG_ENDE`, Dauer (`a`, 0,1 s) = **Zeit vom Hebel oben bis zum Stopp** (die Dauer steht ab dem Stopp, auch `bezug_ds` im STATUS), Volumen und Waagewert werden wie bisher beim Hebel unten gelesen (Nachtropfen zählt mit). Ein beendeter Bezug (BEZUG_STOP oder Höchstdauer) mit weiter gehobenem Hebel hält weder den Auto-Standby noch den Standby nach 15 Minuten ohne S3 auf; die Ruhezeit zählt ab dem Ende des Bezugs.
- **Einstellungen** (am Ende der Liste, Layout unverändert, ältere Abbilder bekommen Werkswerte): `pumpe_pwm_modus` 0 aus / 1 PWM / 2 Servo 50 Hz (nur im Standby änderbar), `pumpe_pwm_hz` 1000…25000 (Modus 1), `pumpe_vorbr_prozent`, `pumpe_bezug_prozent` (0…100, Werk 100), `pumpe_rampe_ms`, `pumpe_servo_min_us` / `pumpe_servo_max_us` (500…2500, Werk 1000 / 2000), `pumpe_druck_soll_mbar` (0 = gesteuert), `pumpe_druck_sensor` (1…3).
- **Modus 1**: Rechteck mit `pumpe_pwm_hz`, Tastgrad = Steuerwert. **Modus 2**: 50 Hz, Pulsbreite linear von `servo_min_us` (0 %) bis `servo_max_us` (100 %). Auflösung 0,1 % (intern ‰).
- **Steuerwert**: Pumpe aus = 0 %. Vorbrühphase = `pumpe_vorbr_prozent`, danach im Bezug `pumpe_bezug_prozent`. Die Rampe begrenzt nur den Anstieg auf 100 % je `pumpe_rampe_ms` (Abfall sofort) und beginnt bei jedem Pumpenstart neu bei 0 %. Läuft die Pumpe ohne Bezug (Füllen, Spülen, Entkalken, Service), gilt 100 %.
- **Druckregelung** bei `pumpe_druck_soll_mbar` > 0 und gültigem Sensor `pumpe_druck_sensor` (Bereich eingestellt, Spannung plausibel): PI auf den Solldruck, nur in der Hauptphase des Bezugs (nicht beim Vorbrühen), Abtastung 100 ms, Ausgang 0…100 %, Start stoßfrei bei `pumpe_bezug_prozent`, Anti-Windup durch bedingte Integration, nach Bezugsende zurückgesetzt. Ist der Sensor ungültig, läuft der Bezug gesteuert mit `pumpe_bezug_prozent`. **Offen: Kp und Ki sind Platzhalter** (0,01 %/mbar, 0,005 %/(mbar·s) in `rk_kern.c`, ohne Quelle); vor dem Einsatz an der Maschine bestimmen.
- **Sicherer Zustand des Pins**: kein Signal (Pin low, Timer steht) bei Modus 0, im Standby und jedem Zustand ohne bestätigte Lastenfreigabe (Hauptrelais), bei Fehlern mit Gesamtabschaltung (u. a. Leck F14), bei Selbsttest, Reset, Stillstand der Firmware und im Modus 2 bei `servo_min_us` ≥ `servo_max_us`. Nur im Modus 2 bei freigegebenen Lasten und Pumpe aus geht der 0-%-Puls (`servo_min_us`) hinaus, damit ein Servo-Regler sein Signal behält.
- **Leck F14** (unverändert, mit Test belegt): Pumpe, alle Ventile (auch Einlassventil K3) und beide SSR aus, Hauptrelais K6 sofort aus (ohne Nachlauf), Lebenszeichen aus, Zustand FEHLER, verriegelt bis `quittieren` (bei bestehender Ursache `RR_URSACHE_BESTEHT`). Ein neuer Hebel-hoch startet ohne Quittung keine Pumpe.

## Gerätekennung in HALLO_ANTWORT

Als „Regelrechner“ kann an der Leitung der STM32 der Ersatzplatine hängen oder unsere eigene Software auf der Originalplatine (nächster Abschnitt). Byte 11 der HALLO_ANTWORT (`geraet`, u8) sagt, wer spricht:

| Wert | Konstante | Bedeutung |
|---|---|---|
| fehlt (10 Byte) oder 0 | `RR_G_NICHT_GENANNT` | nicht genannt: Der S3 nimmt an, was zu seinem Board gehört (Ersatzplatine: STM32, Trägerplatine: eigene Software auf der Originalplatine) |
| 1 | `RR_G_ERSATZPLATINE` | STM32 der Ersatzplatine |
| 2 | `RR_G_ORIGINALPLATINE` | eigene Software auf der Originalplatine |

- **Abwärtskompatibel, `RR_VERSION` bleibt 1:** `rr_unpack_hallo_antwort` nimmt 10 und 11 Byte an, `rr_pack_hallo_antwort` lässt das Byte bei 0 weg. Der STM32 der Ersatzplatine sendet unverändert 10 Byte. Umgekehrt verwirft ein S3 mit älterem Stand die 11 Byte (falsche Länge); den gibt es an der Trägerplatine nicht, weil erst dieser Stand dort `rr_protokoll` spricht.
- An der Trägerplatine zählt die Kennung 1 nicht: Dort kann kein STM32 der Ersatzplatine hängen, und der S3 böte sonst dessen Update an.
- Der S3 zeigt den Flasher des STM32, Licht, Töne, Mini-Display, Waage, Strom, Drücke, Lecksensor, Netzseite, Anschlüsse, Einrichtung, Inbetriebnahme und Handbuch nur bei der Ersatzplatine. REST: `regel.geraet` = `ersatzplatine` oder `originalplatine`.

## Eigene Software auf der Originalplatine

**Verdrahtung mit eigener Software:** Display an CN5 (SCI0), S3 an CN4 (SCI1), beide direkt am Mainboard. CNP dient nur zum ersten Aufspielen am Tisch.

Solange Rockets Software läuft, hängt der S3 der Trägerplatine Z1 am TFT-Stecker (UART 0 des Rocket-Chips, 115200 8N1, dieselben Rahmen wie oben). Dort läuft zuerst die Originalsoftware (DGUS) und später unsere eigene. Der S3 erkennt, welche spricht, **nur durch Zuhören** (`firmware/n/components/n_kern/src/n_platine.c`) und sendet vorher nichts, auch kein HALLO. Daraus folgen Pflichten der eigenen Software:

1. **Sie sendet zuerst.** STATUS kommt ab dem Start alle 100 ms unaufgefordert, auch ohne je ein HALLO oder HERZ gesehen zu haben, und auch dann weiter, wenn die Verbindung als weg gilt. Bliebe sie stumm, warteten beide Seiten für immer.
2. **HALLO_ANTWORT mit `geraet = 2`.** `bild_crc` darf 0 sein, der S3 vergleicht ihn dort nicht.
3. **STATUS behält seine 58 Byte.** Was die Originalplatine nicht misst, meldet sie als ungültig: Gesamtstrom `0xFFFF`, Drücke, Fühler 3 und Platinentemperatur `RR_T_UNGUELTIG`, Lecksensor `RR_S_AUS`, Waage `INT32_MIN`, `pumpe_pwm` `0xFF`. Die Bits der Netzseite (`netz`) wertet der S3 dort nicht aus.
4. **Ohne S3 läuft sie sicher weiter**, wie der STM32: Der S3 darf ohne Sendefreigabe dauerhaft stumm bleiben.
5. Eine Einrichtung zeigt der S3 dort nicht, seine Seiten beschreiben die Stecker der Ersatzplatine. Braucht die eigene Software einen Einrichtungszustand, gehört die passende Seite zu dieser Aufgabe.

**Regel der Erkennung.** Gezählt werden nur gültige Rahmen in Richtung Maschine → S3: DGUS `5A A5` mit richtiger CRC-16/Modbus und einer Form, die die Maschine sendet, oder `COBS … 0x00` mit richtiger CRC-16/CCITT, Version 1 und einem Typ ab 0x80.

| Lage | Regel |
|---|---|
| noch nichts erkannt | 3 gültige Rahmen derselben Sprache in Folge, je höchstens 2 s auseinander, keiner der anderen dazwischen |
| Wechsel im Betrieb | 5 gültige Rahmen der anderen Sprache in Folge **und** seit 2 s kein gültiger der bisherigen |
| Leitung nur still oder gestört | nichts ändert sich, die Quelle bleibt |
| Strom der Maschine weg | Erkennung vergessen (die Software kann getauscht worden sein), die Quelle bleibt bis zur nächsten Erkennung |
| Einstellung fest (Original, Eigene) | nur diese Sprache zählt; die Quelle gilt sofort, gesendet wird trotzdem erst, wenn sie erkannt ist |

**Senden.** Beide Sprachen gehen durch genau eine Stelle (`nsw_senden`). Sie lässt etwas hinaus, wenn die Sendefreigabe der Firmware gesetzt ist (`CONFIG_N_SENDEFREIGABE_MASCHINE`, ab Werk aus), Strom von der Maschine da ist und genau diese Sprache erkannt und in den letzten 2 s gültig zu hören war. Ohne Freigabe ist der TX-Pin nicht belegt, es wird nur gerechnet und gezählt. HALLO entfällt dann, deshalb kennt der S3 weder Kennung noch Einstellungen und zeigt nur, was STATUS und EREIGNIS von selbst liefern.

### Nachrichten nur für `geraet = 2`

Aufbau der Nutzdaten und Grenzen: `firmware/gemeinsam/rr_protokoll.h`.

| Typ | Richtung | Inhalt |
|---|---|---|
| `RR_ANZ_SCHREIBEN` 0x07 | S3 → Platine | Werte für das Display: u16 VP, danach 1 bis 32 Worte. Erlaubt sind nur 0x1107–0x1123 (Kalender) und 0x3000–0x3FFF (Seiten des S3), alles andere lehnt die Platine ab |
| `RR_ANZEIGE` 0x86 | Platine → S3 | Taste, die dem S3 gehört (26–46 und ab 100), oder Seitenwechsel |
| `RR_DIAG_LESEN` 0x08, `RR_DIAG` 0x87 | hin und zurück | Resetursache, Grund des sicheren Zustands, Zähler beider Leitungen, längster Takt, Stapel, Taktabgleich, Schutz, Chipnummer |
| `RR_MINI` 0x09 | S3 → Platine | ein Byte für den Shot-Timer an CN9, die Platine reicht es mit 9600 Baud durch. Das nächste nach `RR_ANTWORT` oder nach 11,5 ms |
| `RR_LADER` 0x10, `RR_LADER_ANTWORT` 0x90 | hin und zurück | nur mit dem Lader im Chip: INFO, BEGINN, SCHREIBEN, ABSCHLUSS, START, LESEN |
| `RR_B_ORTSZEIT`, `RR_B_ANZEIGE_SEITE`, `RR_B_ANZEIGE_KALENDER` | S3 → Platine | Uhr am Display, Seitenwechsel auf eine Seite des S3, Kalenderzeichen |
| `RR_B_ANZEIGE_LICHT` (ab 1.9) | S3 → Platine | Helligkeit des Displays in Betrieb und Standby, Status-LED samt Blinken. `arg` = Betrieb \| Standby << 8 \| LED << 16 \| Einheit << 24, Helligkeit 1–63, LED als `RR_LED_*`, Einheit ab 1.12 als `RR_EINHEIT_*` (0 = lassen, ältere Software übergeht sie). Tippt jemand am Display auf „°C °F“, schaltet die Platine sofort um und meldet Taste 7, der S3 speichert die Wahl. Nur im RAM, der S3 schickt sie bei jeder Änderung und nach jedem Verbinden neu |
| `RR_B_ANZEIGE_SCHONER` 24 (ab 1.21, 23 gehört dem Zweig `bruehgruppe`) | S3 → Platine | Abdunkeln ohne Bedienung. `arg` = Sekunden \| Stufe << 16, Sekunden 60–3600, Stufe 1–63 (63 = aus). Die Platine zählt selbst, geht nur auf der Hauptseite und ohne Fehler um eine Stufe je Sekunde herunter und ist bei Berührung, Hebel, Bezug, Seitenwechsel oder Fehler sofort hell. Ganz dunkel weckt die erste Berührung nur. Nur im RAM, der S3 schickt es bei jeder Änderung, nach jedem Verbinden und nach einem Neustart des Displays neu |

**Vorrang.** Das Display gehört dem Regelkern. Fehlerseiten, Bezug und die Seiten der Bedienung gehen immer vor, der S3 kann sie weder verdecken noch ihre Werte überschreiben. Ohne S3 zeigt der Kern bei seinen Tasten Seite 39.

**Software der Platine aktualisieren.** `BEFEHL BOOTLOADER` mit der Magie 0x424F4F54 im Standby oder im Zustand FEHLER: Die Platine schaltet alle Lasten ab, zeigt Seite 88, antwortet und startet in den Lader. Dort meldet sie sich alle 500 ms mit `RR_LADER_ANTWORT`, STATUS kommt nicht mehr. Der Lader nimmt ein Abbild ab 0x8000 an, prüft es und startet es erst, wenn die CRC-32 stimmt. Bricht das Update ab, bleibt er stehen, und der S3 beginnt neu.

**Takt.** Der Chip läuft an seinem internen Takt. Der S3 misst dessen Abweichung an `laufzeit_ms` im STATUS und schreibt auf Wunsch `takt_korrektur` (0,1 %, wirkt ab dem Neustart).

## Update des STM32

Das Update läuft nicht über dieses Protokoll, sondern über den Systemspeicher-Bootloader des STM32 (AN3155) auf derselben Leitung. Der S3 setzt BOOT0 (GPIO21 → PA14), pulst NRST (GPIO38) und spricht dann 8E1 mit Baudraten-Erkennung (0x7F). Als Rückfall springt der STM32 auf `BEFEHL BOOTLOADER` mit der Magie 0x424F4F54 („BOOT“) selbst in den Bootloader, aber nur im Standby. Während des Updates steht das Lebenszeichen, alle Ausgänge sind hardwareseitig aus.

### Abbild und `bild_crc`

- `regel.bin` besteht aus dem Abbild ab 0x08000000 und dahinter 4 Byte CRC32 (IEEE, `rr_crc32`, Little Endian) über das Abbild. Das Anhängen erledigt der Build des Regelrechners.
- Der STM32 rechnet beim Start den CRC32 über sein Abbild (Länge aus dem Linkerskript) und vergleicht ihn mit den 4 Byte dahinter. Gleich: `bild_ok` (Selbsttest), sonst F24 Selbsttest (alles aus, nur durch Neustart zu löschen). `HALLO_ANTWORT.bild_crc` meldet den gespeicherten Wert.
- Der S3 vergleicht `bild_crc` mit den letzten 4 Byte seines eingebetteten `regel.bin`. Ungleich heißt: anderes Abbild, Update anbieten.

## Phase des Einrichtungsschritts (`es_phase` im ROH)

ROH trägt am Ende (nach `leck_roh`) das Feld `es_phase` (u8): die Phase im laufenden Einrichtungsschritt. Außerhalb eines laufenden Schritts ist es 0, die Oberfläche wertet es deshalb nur mit `schritt` ≠ 0 aus. Die Phasen stehen in `firmware/regel/kern/rk_einricht.c`:

| Schritt | Phase 0 | Phase 1 | Phase 2 | Phase 3 |
|---|---|---|---|---|
| Siedepunkt messen | wartet auf „Dampfhahn ist offen“ (Eingabe 1) | misst, bis das Siedeplateau steht | – | – |
| Gegenprobe Manometer | wartet auf „Dampfhahn ist zu“ (Eingabe 1) | heizt den Dampfkessel auf 120 °C | im Band ±0,5 K, läuft 30 s stabil | Manometerwert in mbar eingeben (Eingabe), dazu Ereignis mit c = −1 |
| Heizströme messen | Ruhestrom 2 s | Kaffeekessel 10 s allein | Pause 2 s (wartet auf Sonde nass) | Dampfkessel 10 s allein |
| Erstes Aufheizen | prüft, ob beide Kessel kalt sind | beide Kessel heizen, Raten werden gemessen | – | – |
| Regler abstimmen | startet die Abstimmung des Kaffeekessels | Kaffeekessel stimmt ab, danach Start des Dampfkessels | Dampfkessel stimmt ab | – |

Die übrigen Schritte haben keine Phasen (immer 0): Anschlüsse prüfen, Fühler kalt erkennen, Dampfkessel füllen, Kaffeekessel entlüften.

## PID-Anteile und Fortschritt der Selbstabstimmung (ROH)

`rr_roh_t` trägt nach `leck_roh` und vor `es_phase` zusätzlich (ROH jetzt etwa 70 Byte, weit unter `RR_NUTZ_MAX` 160):

| Feld | Typ | Bedeutung |
|---|---|---|
| `pid_p[2]`, `pid_i[2]`, `pid_d[2]`, `pid_vor[2]` | int16 | Anteile je Kessel (0 Kaffee, 1 Dampf) in 0,1 %. Summe, auf 0 bis 100 % begrenzt, ergibt die Stellgröße. P = Kp × (Soll − Ist), I der Integrator, D der gefilterte Anteil auf der Messung, Vorsteuerung nur beim Bezug am Kaffeekessel |
| `at_kessel` | u8 | 0 = keine Abstimmung, 1 = Kaffeekessel, 2 = Dampfkessel |
| `at_zyklus` | u8 | gemessene volle Schwingungen (Ziel `RR_AT_ZYKLEN` = 3) |
| `at_amplitude` | u16 | 0,01 K: Mittel der gemessenen Schwingungen, vorher die laufende Halbschwingung |
| `at_periode` | u16 | 0,1 s: Mittel der gemessenen Perioden, 0 = noch keine |
| `at_rest_s` | u16 | Sekunden bis zur Zeitgrenze `RR_AT_MAX_S` (40 min); Obergrenze der Restzeit, nicht Prognose |

Das ROH kommt jetzt auch im Betrieb 2 × je s (bisher nur in Einrichtung und Service), sonst alle 5 s (Standby, Fehler, Start). REST: `GET /api/v1/regel/roh` liefert zusätzlich `pid.<kessel>.{p,i,d,vor}` in % und `abstimmung.{kessel,zyklus,zyklen,amplitude_k,periode_s,rest_s}`.

**Alte Werte im Netzrechner:** Beim Befehl `abstimmen` (und beim Einrichtungsschritt Regler abstimmen, beide Kessel) merkt der Netzrechner Kp, Ki und Kd ×1000 aus seinem Einstellungsspeicher, bevor er den Befehl sendet. `GET /api/v1/regel` enthält `abstimmung.<kessel>.{stand, alt}`: `stand` ist `keine`, `laeuft`, `fertig` (Ereignis 7 mit Ergebnis) oder `abgebrochen`, `alt` ist `[kp, ki, kd]` ×1000 oder `null`. Die Werte überleben keinen Neustart des Netzrechners. „Alte Werte zurück“ schreibt `alt` über die gewöhnlichen Einstellungen zurück (nur im Standby, wie jede Reglereinstellung).

