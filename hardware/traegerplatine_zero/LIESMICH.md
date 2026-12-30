# Trägerplatine Z1

Kleine Platine für den ESP. Sie nimmt einen fertigen **Waveshare ESP32-S3-Zero N8R8-M** auf, begrenzt den Strom, passt die Pegel an und steckt über ein vieradriges Kabel an CN4 der Hauptplatine.

![Oberseite mit Zero](bilder/3d_oben.png)

**Schritt für Schritt:** [Flashen und einrichten](../../docs/anleitung/aufsetzen.md). **Kabel:** [Anschlüsse](../anschluss_zero/LIESMICH.md). **Pins:** [pins.md](pins.md).

## Auf einen Blick

| | |
|---|---|
| Größe | 31,6 × 26,6 mm, 2 Lagen, 1,6 mm, eingelötet etwa 9 mm hoch |
| Teile | 30 SMD-Teile, alle oben, bestückt der Fertiger |
| Selbst löten | den Zero (alle 18 Stifte) und das Kabel an J1 |
| Versorgung | 5 V aus der Maschine über Strombegrenzer (505–616 mA) und Diode zum Zero |
| Anschlüsse | J1 Maschine, J2 Display, J3 Sensor (je JST XH 4-polig), J4 Lecksensor (JST XH 2-polig) |

An CN4 wird nur **J1** gebraucht. J2 bleibt frei, das große Display hängt direkt an der Hauptplatine. J3 und J4 sind vorbereitet, die Software wertet sie noch nicht aus. **Ein Sensor an J4 löst also keinen Alarm aus.** Der Lecksensor kommt an CN3 der Hauptplatine ([Bedienung](../../docs/anleitung/bedienung.md)).

## Bestellen

Bei JLCPCB `fertigung/traegerplatine_zero_gerber.zip` hochladen, dazu `fertigung/BOM.csv` und `fertigung/CPL.csv`.

- FR-4, 2 Lagen, 1,6 mm, 1 oz, Oberfläche **LeadFree HASL**
- Bestückung **Economic**, Oberseite, Tooling holes „Added by JLCPCB“
- **Confirm Parts Placement: Yes.** Dort prüfen: Pin 1 von U2 oben links, Lage von Q1 bis Q4, Polung von D1. Kein Werkzeugloch darf ein Pad oder Teil treffen
- 5 bestückte Platinen kosteten im Dezember 2026 rund 22 € ohne Versand und Steuer

Vorher am Zero prüfen: Reihenabstand 15,24 mm, 5V, GND und 3V3 oben links, Antenne unten links (USB-C oben).

## Schaltung

```
J1 Maschine                                                             J2 Display
 5V  ─────────────────────────────── V5_MASCH ──────────────────────────────── 5V (Pin 4)
 GND ─────────────────────────────────── GND ───────────────────────────────── GND
 TX  ── 1k ─► Gate Q2 2N7002 (100k nach GND)              GPIO12 ─► Gate Q3 AO3400A (5k1 nach GND)
              Drain ─┬─► GPIO1                                     Drain ─┬─ 470 ─► RX
                     └─ 10k ─ +3V3                                        └─ 2k2 ─ V5_MASCH
 RX  ◄─ 470 ─┬─ Drain Q1 AO3400A ◄─ Gate ◄─ GPIO2          GPIO11 ◄─┬─ Drain Q4 2N7002 ◄─ Gate ◄─ 1k ◄─ TX
             └─ 2k2 ─ V5_MASCH   (Gate: 5k1 nach GND)       +3V3 ─ 10k ┘          (Gate: 100k nach GND)

V5_MASCH ─► U2 TPS2553-1 ─► V5_LIM ─┬─► D1 B5819W ─► 5V-Pin des Zero ─► 3,3-V-Regler
                                    └─► J3 Pin 1 (5V für den Sensor)
V5_MASCH ─ 100k ─┬─ 200k ─ GND
                 └─► GPIO13 (1 = Maschine hat 5 V)
```

- **Die Pegelwandler drehen das Signal um.** Die Firmware gleicht das aus. Beim Einschalten und bei einem Absturz bleibt die Leitung in Ruhe.
- **Der Strombegrenzer** schaltet bei einem Kurzschluss ab, bis die Maschine aus- und wieder eingeschaltet wird. So bleibt die Hauptplatine heil.
- **USB-C nur bei gezogenem Netzstecker.** Der 5V-Pin des Zero ist direkt mit USB verbunden, sonst fließt Strom aus der Maschine in den Rechner.

Schaltplan: `fertigung/schaltplan_traegerplatine_zero.pdf`, KiCad-Projekt: `kicad/`.

## Prüfen nach Lieferung

1. Sichtprüfung: Pin 1 von U2, Lage von Q1 bis Q4, Polung von D1.
2. Ohne Zero und stromlos: kein Kurzschluss zwischen 5V und GND, 3V3 und GND, C2 und GND.
3. Zero einsetzen, noch nicht löten: Die USB-Buchse darf D1 nicht berühren.
4. Zero einlöten, Stiftenden kürzen, 5V gegen GND noch einmal messen.
5. Mit [`werkzeuge/z1_probe`](../../werkzeuge/z1_probe/LIESMICH.md) am USB prüfen, siehe [Anleitung](../../docs/anleitung/aufsetzen.md#44-z1-prüfen-und-löten).

## Nicht geprüft

- Anstiegszeit der Leitung am echten Kabel, sie ist nur gerechnet.
- WLAN: Die Keramikantenne des Zero sitzt nah am Metall der Maschine. Den Empfang am Einbauplatz prüfen.
- Statt des Zero einen **Seeed XIAO ESP32-S3** mit Antennenkabel (Rückseite, [Bild](../../docs/originalplatine/aufspielen/28_xiao_auf_z1.jpg)): Die Firmware lässt sich dafür bauen, am Gerät ist es noch nicht erprobt.

## Ändern

`werkzeuge/entwurf.py` beschreibt Teile und Netze, `schaltplan.py` und `platine.py` erzeugen daraus das KiCad-Projekt, `fertigung.py` die Fertigungsdaten.
