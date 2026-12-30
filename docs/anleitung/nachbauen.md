# Teile und Verkabelung

Was du brauchst und wo es hinkommt. Den Ablauf selbst zeigt [Flashen und einrichten](aufsetzen.md).

> **Warnung**
>
> - In der Maschine liegt **Netzspannung (230 V)**, auch bei ausgeschaltetem Schalter kann Spannung anliegen. **Netzstecker ziehen**, bevor du sie öffnest.
> - Die Kessel stehen unter **Druck** und sind heiß. Abkühlen lassen.
> - Der Umbau beendet die **Gewährleistung**. Das erste Aufspielen **löscht Rockets Software endgültig**.
> - Du handelst **in eigener Verantwortung**. Wer mit Netzspannung nicht sicher umgehen kann, lässt es.

## Welche Maschine passt

Erprobt an **genau einer** Maschine:

- Rocket R Cinquantotto (R58) mit Festwasseranschluss und USB-Display
- Hauptplatine A199907279, Chip NXP MC9S08PA32A
- großes Display DWIN T5 an CN5, kleines OLED mit Platine „REDD02A LC“ an CN9

Andere Baujahre, die Tankversion und andere Platinenstände sind **nicht geprüft**. Vergleiche Platinennummer, Chip und Stecker, bevor du etwas bestellst. Berichte dazu sind sehr willkommen.

## Was dazukommt

| Teil | Zweck |
|---|---|
| Trägerplatine Z1 mit Waveshare ESP32-S3-Zero (N8R8) | WLAN, App, Matter, Display-Ausbau |
| ESP32-C3 SuperMini | nur für das erste Aufspielen und die Rettung |
| 4 Litzen, 0,25 mm², höchstens 20 cm | CN4 zur Z1, an beiden Enden gelötet. Kein fertiges Steckkabel, die Reihenfolge ist verschieden |
| Widerstände R16, R17 auf der Hauptplatine (höchstens 1 kΩ empfohlen) | nur falls sie fehlen |
| microSD-Karte, höchstens 8 GB | großes Display, erstes Mal |
| Steckdose Shelly, Meross, Tasmota oder Matter | wahlweise für die Mühle |

## Werkzeug und Fähigkeiten

- Lötstation, Multimeter mit Durchgangsprüfer, Kapton-Band, Schraubwerkzeug.
- Feines Löten an der Hauptplatine (falls R16 und R17 fehlen). Die Beinchen liegen nah an Teilen mit 230 V und müssen isoliert werden.
- Umgang mit Terminal und Python, Bauen mit ESP-IDF.

## Trägerplatine Z1

Zweilagige Platine, 31,6 × 26,6 mm. Sie trägt den ESP32-S3-Zero, begrenzt den Strom und passt die Pegel an. Bestellunterlagen (Gerber, Stückliste, Bestückliste) liegen in [hardware/traegerplatine_zero](../../hardware/traegerplatine_zero/LIESMICH.md). Den Zero lötest du selbst auf. USB am Zero nur bei gezogenem Netzstecker.

![Trägerplatine Z1](../../hardware/traegerplatine_zero/bilder/3d_oben.png)

## Verkabelung

| Stecker | Gerät | Hinweis |
|---|---|---|
| CN4 | ESP (Trägerplatine Z1) | Kabel ist **nicht** 1:1, siehe unten |
| CN5 | großes Display | bleibt wie ab Werk |
| CN9 | kleines Display | bleibt wie ab Werk |
| CNP | nur zum ersten Aufspielen und zur Rettung | |
| CN1, CN2 | Fühler Dampf, Fühler Kaffee | nicht vertauschen |
| CN7, CN8 | Heizung Dampf, Heizung Kaffee | |

CN10 neben CN4 sieht gleich aus. Dort nie etwas anlöten oder anstecken.

**CN4:** 1 = 5 V, 2 = TX der Platine, 3 = RX der Platine, 4 = GND. Pin 1 liegt ganz am Platinenrand.

**Kabel CN4 → Z1 (J1):**

| CN4 | Z1 J1 | Farbe im Vorbild |
|---|---|---|
| 1 (5 V) | 1 | rot |
| 2 (TX) | 3 | grün |
| 3 (RX) | 4 | weiß |
| 4 (GND) | 2 | schwarz |

Vor dem ersten Einschalten jede Ader mit dem Durchgangsprüfer kontrollieren, auch dass keine zwei Kontakte verbunden sind.

**CN9 (kleines Display, ab Werk):** 1 = 5 V (rot), 2 = Daten (blau), 3 = frei, 4 = GND (schwarz).

Alles zu CN4 und CNP mit Bildern: [Anschlussanleitung](../../hardware/anschluss_zero/LIESMICH.md). Einbau mit mindestens 8 mm Abstand zu Teilen mit Netzspannung.

## Weiter

Teile da? Dann Schritt für Schritt mit Bildern: **[Flashen und einrichten](aufsetzen.md)**.
