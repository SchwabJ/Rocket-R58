# Software des Shot-Timers

Eigenes Programm für das kleine OLED der R58 (Platine „REDD02A LC“, Chip MC9S08PA16A). Die Daten schickt der ESP über die Hauptplatine.
Einbau und erstes Beschreiben: [Flashen und einrichten](../../docs/anleitung/aufsetzen.md).

```
make test      alles: Rechner, ucsim, fertiges Abbild im Nachbau, Bilder
make abbild    bau/shot_timer.bin, .s19, .json (0xC000..0xFFFF) und shot_timer_update.bin für den ESP. VERSION steht im Makefile
make bilder    bau/anzeigen.png
make schrift   kern/st_schrift.c neu erzeugen
```

| Ordner | Inhalt |
|---|---|
| `gemeinsam/` | Leitung (`st_protokoll`), Updates (`st_update.h`), Sender für den ESP (`st_sender`, mit Antworten oder blind über die Hauptplatine). Benutzen OLED-Chip und ESP |
| `kern/` | Ablauf (`st_logik`), Zeichnen (`st_bild`), OLED-Treiber (`st_oled`), Schriften. Ohne Hardware |
| `hal/` | Register, serieller Empfang, I²C, Start, Hauptschleife |
| `lader/` | nimmt Updates an, 0xF800–0xFFFF, schreibgeschützt |
| `schreiber/` | Erstes Beschreiben über CN3 mit dem ESP32-C3 SuperMini, `schreiben.sh` |
| `werkzeuge/` | Abbild binden und prüfen, Schriften, Messbilder |
| `test/` | Rechner, ucsim, Nachbau von Chip und Glas |

## Leitung

9600 Baud, 8N1, Ruhe high. Zurück kommen nur Antworten auf Befehle, auf derselben Ader (Open Drain). Höchstens alle 200 ms ein Rahmen von 12 Byte, über die Hauptplatine geht es nicht schneller. Aufbau und CRC stehen in `gemeinsam/st_protokoll.h`.

- Der Rahmen trägt immer den ganzen Stand samt Bezugsdauer. Der Timer zählt nicht selbst, ein verlorener Rahmen verfälscht nichts.
- Er trägt auch Drehung, Controller (SSD1306 oder SH1106), Bildmitte und Helligkeit. Nach dem Einbau muss dafür niemand neu flashen.
- Der Sender schickt nur, solange seine eigenen Daten frisch sind. Schweigt die Hauptplatine, schweigt auch er.

## Anzeige

Entwurf: `docs/plans/2026-12-23-shot-timer-oled/anzeige_live.png`. Keine Temperaturen.

| Lage | Glas |
|---|---|
| Einschalten, Wechsel von dunkel auf ein | Tasse mit zwei kurzen Strichen, 2 s (ab Version 5; dieselbe Form wie bei „Heizt“ und auf dem Startbild des großen Displays) |
| Vorbrühen (ab Version 4) | „Vorbrühen“ mit Pumpe, in der Pause mit Tropfen; keine alte Zeit |
| Vorwärmen (ab Version 6): Die Kessel haben ihr Soll, die Durchwärmzeit läuft noch | Stoppuhr wie am großen Display, Restzeit M:SS und „Vorwärmen“; ohne bekannte Restzeit keine Zahl. „Heizt“ steht nur beim Aufheizen |
| Bezug | Sekunden groß, beim Vorbrühen erst ab dem Ende der Pause. Darunter klein, was läuft, oder mit Waage das Gewicht in ganzen Gramm (ab Version 7) |
| danach (`halten_s`, Vorschlag 20 s) | letzte Zeit |
| sonst | Symbol und Wort des höchsten Zustands, dazu kleine Symbole für alles, was läuft |
| Maschine aus, Eco, abgeschaltet | dunkel |
| 2 s kein gültiger Rahmen | „Keine Daten“, auch mitten im Bezug; nach 10 min dunkel |

Die Wörter gibt es ab Version 5 in Deutsch, Englisch, Italienisch, Französisch und Schwedisch. Welche Sprache gilt, sagt ein eigener Rahmen (`ST_SPRACHE`), beim Start, bei einer Änderung und alle 5 s, nie im Bezug. Ältere Versionen verwerfen ihn und bleiben deutsch. Neue Wörter: `WORTE` in `werkzeuge/schrift.py`, dann `make schrift` und `make test`. Aus Platzgründen setzt der Chip sie aus einzelnen Buchstaben zusammen; alle Wörter in allen Sprachen zeigt `docs/shot_timer/anzeigen_sprachen.png` (neu mit `make bilder` nach `bau/`).

„Vorwärmen“ ist keine eigene Lage, sondern `ST_HEIZT` mit `ST_REST` in der Dauer (`gemeinsam/st_protokoll.h`): Ältere Versionen zeigen dabei weiter „Heizt“, und Version 6 zeigt mit einem älteren ESP ebenfalls „Heizt“. Der ESP muss die Version des Displays also nicht kennen, über die Hauptplatine erfährt er sie nicht. Ob vorgewärmt wird, entscheidet allein der Kern des ESP (Phase „gruppe“), kurzes Nachheizen ändert nichts. Die Ziffern sind die der laufenden Zeit in halber Größe, für eigene fehlt im Flash der Platz.

Das Gewicht steht im Bezug an der Stelle der Haltezeit: `halten_s` trägt dann `ST_GEWICHT` + Gramm, 0 bis 194 g. Der ESP schickt es nur, solange die Waage misst. Ältere Versionen lesen das Feld im Bezug nicht und zeigen weiter die Symbole, und Version 7 zeigt sie mit einem älteren ESP ebenfalls. Die Hauptplatine reicht den Rahmen unverändert durch.

Version 3 kennt die Lage „Vorbrühen“ nicht und verwirft diese Rahmen: Dauert das Vorbrühen länger als 2 s, zeigt sie so lange „Keine Daten“ und fängt sich mit dem nächsten Rahmen von selbst.

Ohne Bezug wandert das Bild jede Minute um ein Pixel, damit sich nichts einbrennt.

Welche Symbole stehen, entscheidet der ESP mit `gemeinsam/st_symbole.h`: Warmhalten zählt nicht, im Bezug steht die Tasse immer und der Dampf nur, wenn wirklich gezogen wird.
Dampf erkennt er am schnellen Abfall der Kesseltemperatur. Heißwasser sieht genauso aus. Die Schwelle (0,4 K in 4 s) ist vorläufig, eine Dampfentnahme ist noch nicht gemessen.

## Was man wissen muss

- Keine Interrupts. `st_atem()` holt Zeichen ab und zählt die Zeit; alles, was länger als 0,6 ms rechnet, muss es zwischendurch rufen. Der Test
  „dauerstrom“ schickt Rahmen ohne Pause und verlangt, dass kein Zeichen fehlt.
- Jede Warteschleife am I²C gibt nach etwa 1 ms auf. Fehlt das OLED, sucht der Chip es jede Sekunde wieder.
- Alle 10 s werden die Einstellungen des OLED und das ganze Bild neu gesendet. So heilt, was eine Störung verstellt hat.
- Der Bustakt hängt am Werksabgleich (16 MHz). Bis 2 % Abweichung sind im Nachbau geprüft, am echten Chip ist er
  nicht gemessen. Läuft er weiter daneben, wird die Baudrate am ESP angepasst.
- Der Linker meldet einen Überlauf von RAM oder Zero Page nicht, das prüft `werkzeuge/abbild.py`.
