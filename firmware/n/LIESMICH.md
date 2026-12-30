# Software des ESP (ESP32-S3)

Der ESP bringt App, WLAN, Apple Home (Matter), MQTT, Kalender, Verlauf, Mühle, Diagnose und Updates. Er sitzt auf der Trägerplatine Z1 an CN4 der Hauptplatine. Sie entscheidet, ob sie einen Befehl ausführt.

**Aufspielen und einrichten:** [Flashen und einrichten](../../docs/anleitung/aufsetzen.md). **Bedienen:** [Handbuch](../../docs/handbuch.md).

## Aufbau

| Teil | Ort |
|---|---|
| Kern: Zustand, Regeln, REST, Matter-Werte, Mühle, MQTT, Verlauf. Läuft auch am Rechner | `components/n_kern/` |
| Start, WLAN, Web, Matter, Leitungen, Speicher | `main/` |
| Boards mit Pins, LED und Taste | `main/boards/*.h`, Auswahl in `main/board.h` |
| App (wird beim Bauen eingepackt) | `web/` |
| Tests am Rechner | `test/pruefen.sh` |

## Bauen

```bash
werkzeuge/aufspielen/esp_bauen.sh
```

Baut für den Waveshare ESP32-S3-Zero auf Z1 an CN4, mit Sendefreigabe. Die Software der Hauptplatine und des kleinen Displays wird dabei mit eingepackt.

Andere Zusammenstellungen entstehen aus den Vorgaben `sdkconfig.defaults*`, später genannte gelten vor früheren:

| Datei | Wofür |
|---|---|
| `sdkconfig.defaults` | Grundlage |
| `sdkconfig.defaults.oktal` | ESP mit 8 MB Octal-PSRAM |
| `sdkconfig.defaults.traeger` | Trägerplatine Z1 mit Zero |
| `sdkconfig.defaults.traeger_xiao` | Trägerplatine Z1 mit Seeed XIAO ESP32-S3, am Tisch erprobt, noch nicht in der Maschine |
| `sdkconfig.defaults.traeger_cn4` | Z1 an CN4, Display direkt an der Hauptplatine |
| `sdkconfig.defaults.senden` | darf Befehle an die Maschine senden, immer als letzte Datei |

Ohne `sdkconfig.defaults.senden` liest der ESP nur mit. `set-target` legt die sdkconfig neu an, eigene Einstellungen aus `menuconfig` sind danach weg.

## Aufspielen

`flashen_platine.sh` spielt über USB auf, nur auf das eingetragene Board. **USB und Netzstecker nie gleichzeitig.** Danach gehen Updates über das WLAN: `werkzeuge/aufspielen/esp.sh`.

## LED auf dem Zero

| Farbe | Bedeutung |
|---|---|
| grün | alles in Ordnung |
| blau blinkend | bereit zum Koppeln |
| violett blinkend | Kopplungsfenster gerade geöffnet |
| gelb | kein WLAN |
| orange | von der Hauptplatine kommt nichts |
| rot blinkend | sicherer Modus nach mehreren Abstürzen, beenden in der App unter Admin oder Taste 5 s halten |

## Sicherheit

- Ab Werk gibt es kein Kennwort. Wie du eines setzt und was es schützt: [Handbuch](../../docs/handbuch.md).
- Zugangsdaten liegen nur im Speicher des ESP. Sie stehen in keiner Antwort, keinem Protokoll und keiner Sicherung.
- Die Verbindung im Heimnetz ist unverschlüsselt. Die Maschine nie ins Internet freigeben.

## Prüfen

```bash
bash firmware/n/test/pruefen.sh
```

Alle Endpunkte und Felder: [Schnittstellen](../../docs/schnittstellen.md). Die App ohne Maschine ansehen: [Simulator](../../werkzeuge/simulator/LIESMICH.md).
