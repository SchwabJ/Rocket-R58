# BDM-Schutzprobe: Lässt sich der Schutz des MC9S08PA32A über BDM aufheben?

Bricht das Löschen durch einen Stromausfall ab, kann der Chip ganz geschützt hochkommen. Ob er dann noch zu löschen ist, sagt das Handbuch widersprüchlich. Die Probe klärt das vorab am **gesperrten** Chip, Rockets Software bleibt unberührt. Ohne Ergebnis „aufhebbar“ wird nicht gelöscht.

Stand 23.12.2026: am echten Chip gelaufen, Ergebnis „aufhebbar“. Ablauf: [Anleitung](../../docs/anleitung/aufsetzen.md#75-schutzprobe), Schritt 7.5.

## Bedienung

Im Hauptordner des Projekts:

```bash
./bdm_schutzprobe.py
```

Das Skript spielt die Firmware selbst auf, prüft das Board (nur der eingetragene ESP32-C3, `../boards.beispiel`) und sagt jeden Schritt an. Aufbau wie beim Taktabgleich: **Netzstecker gezogen**, alle anderen Stecker ab. Bilder: [Anschluss](../../docs/originalplatine/cnp_anschluss.png), [zwei Piepser](../../docs/originalplatine/cnp_messen.png). Sie zeigen den Zero, am C3 heißen die Stifte 3V3, GND und 10. Eingeschaltet wird zweimal, beide Male mit gesteckter Brücke.

| Ergebnis | Heißt |
|---|---|
| aufhebbar | Ein abgebrochenes Löschen ist sehr wahrscheinlich zu retten |
| nicht aufhebbar | Löschen wäre ein Versuch ohne Netz. Nicht löschen, melden |
| kein Ergebnis | Nichts bewiesen. Noch einmal, Löschen bleibt gesperrt |

Ergebnis und Protokoll: `chip_protokolle/schutzprobe/<Chipnummer>/`, `schutzprobe.json` liest der Löscher. Beides kommt nicht ins Repo.

Der Zero löscht nur, wenn er das gute Ergebnis kennt. Sobald er im WLAN ist, meldet es ihm der Mac. **Nach jeder Probe**, auch nach einer schlechten: Nur so nimmt der Zero ein früheres gutes Ergebnis zurück.

```bash
./melden.py
```

## Ablauf

1. Vorprüfung: Status C8, gesperrt, FPROT FF, EEPROT 87, FCLKDIV 00, FSTAT 80, Chipnummer aus dem Abgleich.
2. FPROT 7F und EEPROT 07 schreiben, zurücklesen (alles geschützt).
3. FF in FPROT, dann in EEPROT schreiben, zurücklesen.
4. 10 s stromlos, neu einsteigen: wieder FF, 87, 00.

Gelockert wird einzeln, FPROT dazwischen noch einmal verschärft. Das andere Register bleibt so immer zu und beweist, dass kein Reset dazwischenkam. Ein Reset lädt FF und 87 neu und sähe sonst aus wie „aufhebbar“.

Nebenbei gelesen: SPMSC1, SPMSC2, SOPT1. Das belegt nur ihre Werte. Ob sie sich über BDM **schreiben** lassen, bleibt offen.

## Warum die Probe folgenlos ist

RM = MC9S08PA60 Reference Manual Rev. 3.

| Fall | Folge | Beleg |
|---|---|---|
| Strom weg mittendrin | FPROT und EEPROT kommen beim Einschalten aus dem Flash. Es läuft nie ein Flash-Befehl, der abbrechen könnte | RM S. 79, 113, 115 |
| Wert verfälscht | anderer Schutz bis zum Ausschalten | RM S. 113, 115 |
| Adresse verfälscht, RAM, Flash oder EEPROM | Schreiben ist am gesperrten Chip blockiert | RM S. 272 |
| Adresse um ein Bit verfälscht: FCLKDIV (3020), Befehlspuffer (302A, 302B), FOPT, ICS_C1/C2, CRC, SPI1 | flüchtig. FCLKDIV, FSTAT und Takt prüft der Kern nach jedem Schreiben und hört dann auf | RM S. 66 ff., 107 |
| Start eines Flash-Befehls | bräuchte FSTAT (3 oder 4 falsche Adressbits) **und** FCLKDIV **und** einen gültigen Befehl im Puffer. Ohne FCLKDIV führt der Chip nichts aus | RM S. 82 |
| Reset bei anliegender Spannung | Rockets Software startet wie beim normalen Einschalten. Deshalb müssen alle Stecker ab sein | RM S. 605 |

## Bauen und Prüfen

```bash
cd esp && . ~/esp/esp-idf/export.sh && idf.py -D IDF_TARGET=esp32c3 build
```

```bash
./test/pruefen.sh lang
```

`./aufspielen.sh leser` holt den Leser auf den ESP32-C3 zurück. Das Chipmodell (`test/probe_modell.c`) ist eine gekürzte Kopie aus `../bdm_schreiber/test`: FPROT und EEPROT je lösbar, fest oder taub, dazu Stromausfall, Reset und Wackler an jedem Befehl.
