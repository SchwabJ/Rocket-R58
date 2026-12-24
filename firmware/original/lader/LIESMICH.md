# Lader der Originalplatine

Liegt fest in 0xF800..0xFFFF des MC9S08PA32A, wird genau einmal am Tisch über CNP geschrieben und nimmt danach neue Software über CN4
(SCI1, 115200 8N1) an. Rahmen und Befehle: `firmware/gemeinsam/rr_protokoll.h`.

| Datei | Zweck |
|---|---|
| `lader.s` | der Lader, ein Modul, Bereich `CS_lader` ab 0xF800, höchstens bis 0xFF6D, dazu Flash-Einstellungen, Tafel, Vektoren |
| `lader_reg.inc` | Register, die in `hal/hal_reg.h` fehlen |
| `lader_gegenprobe.inc` | Schalter der Gegenproben, im echten Bau alle 0 |
| `bauen.py` | baut ihn allein und zeigt die Größe. Das Abbild für den Chip macht `hal/abbild.py`, das auch den Trimmwert einträgt |
| `../test/hal/pruefen_lader.py` | Tests im Chipmodell samt Gegenproben, Rückgabe 0 = grün |
| `../test/hal/lader_modell.py` | der echte Lader über Standardein- und -ausgabe, für ESP und Gesamttest |

## Nach jedem Reset

1. Steht ICS_C2 nicht auf 0x20, war es kein Reset, sondern ein Irrläufer: Lasten aus, Neustart über den Watchdog, Grund `HAL_G_EINTRITT`.
2. Binnen 128 Bustakten Watchdog (32..60 ms), SOPT1, alle Pins sicher. Danach Takt aus der Tafel (9,216 MHz Bustakt).
3. Er bleibt stehen, wenn
   - nach dem Einschalten oder einer Unterspannung (SRS genau 0x02) binnen 5 s ein gültiger RR_LADER-Rahmen kommt. Gesendet wird in
     dieser Zeit nichts. So lange, weil der ESP an denselben 5 V hängt und selbst erst nach gut 1 s sendet: Nur so holt er einen Chip zurück,
     dessen Programm nicht mehr antwortet,
   - das Programm mit `hal_sicher(HAL_G_LADER)` neu gestartet hat (Merker mit Kehrwert, SRS genau 0x20),
   - nach WDOG, ILOP, ILAD oder LOC `HAL_M_ZAHL` ≥ 10 ist oder das Programm zehnmal in Folge starb, bevor es zählen konnte (0x103F),
   - kein gültiges Programm da ist: Kennung, Aufbau 1, Länge (44..0x7800, durch 4 teilbar), Startadresse im Code, CRC-32.
4. Sonst startet das Programm: rund 5,1 s nach dem Einschalten oder einer Unterspannung, 75 ms nach anderen Resets.

Die CRC-32 rechnet der Baustein. Stimmt sein Ergebnis nicht, rechnet der Lader von Hand nach (1,4 s bei 30 KB) und glaubt nur dieser
Rechnung. Arbeitet die Spiegelung im Baustein anders als im Handbuch, startet alles 1,4 s später, es sperrt aber kein gültiges Programm aus.

## Übergabe ans Programm

Es gibt genau einen Ausgang, für alle Wege gleich. Sprung auf die Adresse in `HAL_K_START`.

| Was | Zustand |
|---|---|
| Interrupts | gesperrt (I = 1) |
| Watchdog | TOVAL, CS2, CS1 wie `hal_konst.h`, bis zum Reset gesperrt, unmittelbar vor dem Sprung bedient |
| SOPT1 | `HAL_SOPT1`, verbraucht (nur einmal schreibbar) |
| Pins | alle auf dem sicheren Pegel, Richtungen gesetzt, Pull-ups und Eingänge aus |
| ICS | C3/C4 = Trimmwert der Tafel, eingerastet, C2 = 0x20 |
| SPMSC1/2, FCLKDIV, FPROT, EEPROT | unberührt |
| SCI1, MTIM0, CRC-Baustein | Resetwerte, stehende Merker gelöscht |
| SRS | wie nach dem Reset |
| RAM 0x0040..0x102F | beliebig |
| Merker 0x1030..0x1035 | unberührt (auch nach Unterspannung), außer `HAL_M_ZAHL` = 0 nach Netz-Ein und `HAL_M_SRS` = 1. Diese 1 ersetzt `hal_ursache()` durch SRS: Steht sie beim nächsten Reset noch da, starb das Programm vorher |
| 0x103F | Zähler des Laders, nach dem Start setzt ihn das Programm auf 1 (`HAL_M_LIEF`). 0x1036..0x103E frei |

## Im Lader

Lasten aus, Pins jede ms aufgefrischt, LVD mit Reset bei 4,2..4,4 V, eigener Bereich und EEPROM geschützt. Zurück geht es nur über einen
Reset. **Unter rund 4,4 V bleibt der Chip im Lader deshalb im Reset**: Am Tisch CN4 nur mit 5 V benutzen.

- Er meldet sich sofort und dann alle 500 ms (`op` 0, Folge 0). `ergebnis` trägt dabei den Grund, warum er steht: 0 verlangt oder
  Startfenster, 1 kein gültiges Programm, 2 zehn Störungen in Folge. Er gilt bis zum nächsten Reset. Antworten tragen die Folge der Anfrage.
- BEGINN löscht alle 60 Sektoren, Sektor 0 zuerst, und antwortet erst danach (1,3 s). Dieselbe Anfrage noch einmal löscht nur, wenn seither
  geschrieben wurde. Unsinnige Werte: `RR_GRENZE`, nichts gelöscht.
- SCHREIBEN erwartet `naechste`. Frühere Blöcke mit gleichem Inhalt: OK, mit anderem: `RR_ABGELEHNT`. Kennung und CRC (die ersten 8 Byte)
  bleiben im RAM.
- ABSCHLUSS vergleicht Kopf und BEGINN, prüft die CRC-32 aus dem Flash und schreibt erst dann die ersten 8 Byte in einem Befehl. Bis dahin
  startet nach einem Stromausfall nur der Lader.
- START: Antwort, dann Neustart über den Watchdog. `HAL_M_ZAHL` und der eigene Zähler stehen danach auf 0.
- Fehler beim Löschen, Schreiben oder Rücklesen: `RR_FLASH`, Zustand LEER, also wieder bei BEGINN anfangen.

Flash-Befehle gibt es nur zwei, 0x06 (Phrase) und 0x0A (Sektor löschen), als Direktwert im Code. Unmittelbar vor dem Start liest der Lader
aus dem Controller zurück, was dieser ausführen würde: Code, Adresse in 0x8000..0xF7FF, Teiler, Schutz, LVD und eingerasteter Takt.

## Am Chip nicht einzeln geprüft

Stand 24.12.2026: Der Lader sitzt im Chip, die Updates bis 1.9 liefen darüber. Nicht einzeln nachgemessen sind:

Spiegelung des CRC-Bausteins (Rückfall siehe oben), Reihenfolge der Datenworte beim Programmieren (fiele beim Rücklesen auf), Takt bei 5 V.
