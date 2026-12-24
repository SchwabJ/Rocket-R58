# Probe der Trägerplatine Z1

Zeigt vor dem Löschen des Originalchips, dass die Z1 in beide Richtungen überträgt (Schritt 4.5 in `docs/anleitung/aufsetzen.md`). Eine defekte Z1 fiele sonst erst auf, wenn Rockets Software schon weg ist.

**Prinzip:** Der ESP sendet über Q1 auf J1 „RX“. Eine Drahtbrücke führt das auf J1 „TX“ und über Q2 zurück. Geprüft werden die Ruhepegel und alle 256 Bytewerte bei 9.600, 115.200 (Betrieb) und 230.400 Baud (Reserve). Pins und Polarität kommen aus `firmware/n/main/boards/traeger_zero.h`.

| Befehl | Aufbau | Bestanden heißt |
|---|---|---|
| `z1_probe.py aufspielen` | Zero am Mac, nichts an der Maschine | – |
| `z1_probe.py ruhe` | Zero am Mac, darf an CN4 hängen: Netzstecker gezogen, nichts an CNP | Ruheprogramm läuft, an CN4 liegt keine Spannung |
| `z1_probe.py ohne` | 5-V-Litze Zero 5V – J1 5V | 5 V kommen an, Senden und Empfangen sind getrennt |
| `z1_probe.py mit` | dazu Brücke J1 TX – J1 RX | jedes Byte kommt richtig zurück |

**Ruheprogramm** (`ruhe/`): Hängt die Z1 schon an CN4, versorgt der ESP32-C3 beim Arbeiten über CNP den Zero mit. Ohne Mac am USB geht der Zero deshalb nach 3 s in den Tiefschlaf. `ohne` und `mit` gehen nur, wenn die Z1 nicht an CN4 hängt.

`ohne` ist die Gegenprobe: Eine Zinnbrücke zwischen GP1 und GP2 sähe bei `mit` sonst wie eine heile Z1 aus.

- Bauen: `. ~/esp/esp-idf/export.sh`, dann `idf.py build` in `esp/` und `ruhe/`. Auswertung testen: `python3 -m unittest test_z1_probe`.
- Danach die eigentliche Software zurück: `firmware/n/flashen_platine.sh`. WLAN und Daten bleiben erhalten, die Probe ersetzt nur die App.
- **Nicht geprüft:** Pegel in Volt, Anstiegszeit an der echten Leitung (Abschnitt „Prüfliste nach Lieferung“ in `hardware/traegerplatine_zero/LIESMICH.md`), Display-Seite J2 (bleibt an CN4 leer).
