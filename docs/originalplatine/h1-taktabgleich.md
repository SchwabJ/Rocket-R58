# H1 Taktabgleich

Beleg für die Zeile `WERT H1` in `firmware/original/hal/pins.def`. **Gilt nur für den Chip mit der Endung 0000.** Deinen misst du mit `werkzeuge/bdm_abgleich`, das Programm schreibt dir diese Datei neu: [Anleitung](../anleitung/aufsetzen.md#74-taktabgleich).

| Größe | Wert (Beispiel) |
|---|---|
| Trimmwert | `ICSTRM=0x66 FTRIM=0x00` |
| Takt damit | 18,434 MHz, Ziel 18,432 MHz |
