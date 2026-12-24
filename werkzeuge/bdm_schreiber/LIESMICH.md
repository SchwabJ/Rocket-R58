# BDM-Schreibkern: Flash und EEPROM des MC9S08PA32A

Der C-Kern, mit dem ein ESP einen **offenen** Chip sektorweise beschreibt. Kein eigenes Programm: `../bdm_loescher`, der ESP der Maschine (`firmware/n/components/n_cnp`) und der Schreiber des kleinen Displays binden ihn ein. Geschrieben wird immer nur unsere eigene Software.

| Datei | Aufgabe |
|---|---|
| `kern/schreiber_kern.c` | der einzige Schreibbefehl, Sektor löschen, schreiben, vergleichen |
| `kern/schreiber_dienst.c` | Zeilenprotokoll zwischen Mac und ESP |
| `geraet.py` | Meldungen, Stand auf der Platte, Trockenlauf; benutzt vom Löscher |
| `test/` | Prüfungen und das Chipmodell, das auch die Nachbarwerkzeuge benutzen |

Sektor FE00–FFFF (Vektoren und FF7F, offen oder gesperrt) fasst dieser Kern nie an: Zwei Schranken im Quelltext lehnen ihn ab, `test/quelltext.py` prüft beide. Das erste Aufspielen samt diesem Sektor macht der Löscher.

## Folgen am Chip

RM = MC9S08PA60 Reference Manual Rev. 3 (PDF-Seite), DS = Datenblatt Rev. 4.

| Was | Wie | Fundstelle |
|---|---|---|
| Schreibbefehl | `C1/AAAA/WD/d/SS`, Status muss C8 sein. Bitebene unverändert aus `../bdm_leser/kern/bdm_kern.c` | RM S. 611 |
| Flash-Takt | FCLKDIV (3020) aus dem mit SYNC gemessenen Takt, im Hintergrundmodus gleich dem Bustakt. Ziel 0,8–1,05 MHz, vor jedem Sektor neu | RM S. 81, 107; DS Tab. 13 |
| Befehl | CCIF = 1 abwarten, Fehlerbits mit 30 löschen, FCCOBIX/FCCOB laden, **zurücklesen**, 80 nach FSTAT, CCIF = 0 sehen, warten, CCIF = 1, Fehlerbits müssen 0 sein | RM S. 79–83, 111–116 |
| 8 Byte schreiben | 06, Adresse, 4 Wörter. Nur auf gelöschte Zellen, 122 Flash- + 2128 Bustakte | RM S. 97; DS Tab. 14 |
| Sektor löschen (512 Byte) | 0A, Adresse. 20015 + 868 Takte, rund 20 ms | RM S. 100; DS Tab. 14 |
| EEPROM löschen, schreiben | 12 je 2 Byte, 11 mit einem Wort je Byte | RM S. 105–106 |
| Vergleich | FERSTAT (3027) mit 03 löschen, Sektor lesen, dann darf kein Doppelbitfehler gemeldet sein | RM S. 112–113 |
| Schutz | FPROT (3028), EEPROT (3029) lesen, falls nötig FF schreiben und zurücklesen. Bleibt der Schutz, wird nichts gelöscht | RM S. 86, 91, 113–115 |

Beschreibbar sind nur FCLKDIV, FCCOBIX, FCCOB, FSTAT, FERSTAT, FPROT und EEPROT. Die Flash-Befehle zum Löschen des ganzen Chips und zum Entsperren kommen im Programm nicht vor, und keine Löschadresse ab FE00 kommt an beiden Schranken vorbei. `test/quelltext.py` prüft das.

## Tests

`test/pruefen.sh` (ohne Gerät; `lang` zusätzlich mit ASan/UBSan). Der nachgebildete Chip rechnet auf Bitebene mit Flash-Controller, Schutz, Sperre, Zeiten, falschem Takt, Fehlerbits und schwankend lesenden Zellen nach einem Abbruch. 39 absichtlich eingebaute Fehler müssen auffallen.
