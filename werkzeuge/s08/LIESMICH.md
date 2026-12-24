# Nachbau des MC9S08PA32A am Rechner

Führt **unsere eigene Software** aus, bevor sie auf einen Chip kommt: Rechenwerk, Register, Zeitgeber, ADC und serielle Schnittstellen nachgebildet. Benutzt von den Prüfungen in `firmware/original` und `firmware/shot_timer`. Python 3, keine weiteren Pakete.

```
make -C firmware/original probelauf                        # eigene Software im Nachbau, ein Eingang nach dem anderen
cd werkzeuge/s08/tests && python3 -m unittest              # Tests des Nachbaus, braucht SDCC, rund 30 s
```

## Aufbau

| Datei | Aufgabe |
|---|---|
| `befehle.py` | Codetabelle und Rückübersetzer: Die Freigabe prüft damit jedes Byte des eigenen Abbilds |
| `kern.py` | Rechenwerk |
| `nachbau.py`, `nachbau/nachbau.c` | schneller Nachbau des ganzen Chips |
| `register.py` | Register, Vektoren, Pin-Zuordnung (RM = MC9S08PA60RM, Seiten im Quelltext) |
| `laden.py` | Abbild im Speicher, liest `.bin` und `.s19` |
| `verfolgen.py`, `werte.py` | welcher Code ist erreichbar, welche Register beschreibt er |
| `probelauf.py` | verstellt einen Eingang nach dem anderen und hält fest, welche Ausgänge schalten |

## Geprüft

- Codetabelle: alle 300 Codes (253 + 47 auf Seite 0x9E) gleich in HCS08RMv1 Tab. 6-12 und MC9S08PA60RM Tab. 10-3. Jede Zeile einmal zurückübersetzt und mit `sdas6808` neu übersetzt: Byte für Byte gleich.
- Drei selbst geschriebene Programme zurückübersetzt, neu übersetzt, gleich.
- Rechenwerk: 4 KB RAM nach einem Rechenprogramm gleich mit `ucsim_m68hc08`.

## Grenzen

- Der Nachbau ersetzt keinen echten Chip: Analoge Vorgänge, Störungen und Bauteilstreuung fehlen.
- CALL und RTC gibt es im PA32 nicht (Quelle MC9S08QE128RM). Trifft die Verfolgung darauf, gelten die Bytes als Daten.
- Das RM nennt auf S. 273 254 Ein-Byte-Codes, seine Tabelle listet 253. Maßgeblich ist hier die Tabelle.
