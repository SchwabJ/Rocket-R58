# Updates

Nach dem [ersten Flashen](aufsetzen.md) geht alles über WLAN, ohne die Maschine zu öffnen. Voraussetzung ist die eigene Software auf der Hauptplatine und ein ESP im WLAN.

**Sicherheit:** Die Maschine nie ins Internet freigeben. Setz ein Kennwort, wenn alles aufgespielt ist, siehe [Bedienung](bedienung.md#kennwort).

**Vor jedem Update:**

- Die Maschine steht im **Standby**, der Hebel ist unten.
- Niemand bedient die Maschine während des Updates.
- Die Skripte brauchen die Adresse des ESP: die Shell-Skripte als `ROCKET=http://<IP-des-ESP>`, das Display-Werkzeug als `--esp <IP-des-ESP>`.
- Ist ein App-Kennwort gesetzt, lehnt der ESP die Skripte ab. Hauptplatine und ESP dann in der App aktualisieren. Für das große Display gibt es keinen Weg in der App: das Kennwort vorher entfernen und **danach sofort wieder setzen**.

## Reihenfolge bei mehreren Updates

1. Hauptplatine
2. ESP
3. großes Display
4. kleines Display

## Hauptplatine

**In der App:** Einstellungen › Technik und Service › Software der Hauptplatine. Die App bringt eine Fassung mit und nimmt auch eine eigene Datei.

**Mit Skript:**

```sh
ROCKET=http://<IP-des-ESP> werkzeuge/aufspielen/hauptplatine.sh <Version> <Ordner mit rocket.json und rocket_app.bin>
```

Während des Updates sind alle Lasten aus, das Display zeigt „Software wird aktualisiert“.

**Bei Abbruch** wartet der Chip im Lader, alle Lasten sind aus. Einfach erneut aufspielen. **Zurück** geht es, indem du die ältere Fassung genauso aufspielst. Bei den Fehlern F04, F05, F10 und F11 lehnt die Hauptplatine ein Update ab.

## ESP

**In der App:** Einstellungen › Technik und Service › Entwickler › Admin › Update.

**Mit Skript:**

```sh
ROCKET=http://<IP-des-ESP> werkzeuge/aufspielen/esp.sh <Abbild.bin>
```

Danach **mindestens 90 Sekunden eingeschaltet lassen**. Sonst kehrt der ESP zur alten Software zurück. Startet die neue Software nicht richtig, geht er selbst zur alten zurück.

Abbilder für den ESP32-S3-Zero und für das XIAO-Board sind nicht austauschbar, auch nicht beim Update über WLAN.

## Großes Display

Nötig sind Hauptplatine ab Version 1.8 und ESP ab Version 0.2.0. Das Werkzeug überträgt nur die Änderungen gegenüber dem Satz, der auf dem Display liegt. Der ältere Satz muss dir als Ordner vorliegen.

```sh
python3 werkzeuge/display_update/display_update.py lesen --esp <IP-des-ESP>
python3 werkzeuge/display_update/display_update.py abgleich <Satz auf dem Display> --esp <IP-des-ESP>
python3 werkzeuge/display_update/display_update.py probe --esp <IP-des-ESP>
python3 werkzeuge/display_update/display_update.py flashen <Satz auf dem Display> <neuer Satz> --esp <IP-des-ESP>
```

`lesen` und `abgleich` lesen nur. `probe` schreibt einen Block in unbenutzten Speicher. Ein großes Update dauert rund 22 Minuten. Auf der erprobten Maschine lief dieser Weg. Notweg bleibt die SD-Karte.

**Bei Abbruch** läuft der alte Satz weiter, bis die letzten Tabellen übertragen sind. Denselben Befehl erneut starten, er macht an der Stelle weiter.

**Speicherplatz:** Der Platz für Icons, den dieses Verfahren nutzt, ist knapp. Eine neue ICO-Datei passt nicht mehr, nur die letzte lässt sich noch verlängern. Was einmal auf dem Display liegt, bleibt. Zahlen dazu stehen in [firmware/dwin](../../firmware/dwin/LIESMICH.md).

## Kleines Display (Shot-Timer)

Erstes Mal nur über CN3, siehe [Flashen und einrichten](aufsetzen.md#12-fertig-machen). Danach in der App: Einstellungen › Geräte › Kleines Display › Software. Nur im Standby. Dauer etwa 6 Minuten. So lange nicht ausschalten und die App am besten schließen: Jede Abfrage kann ein Paket stören, zu viele davon brechen das Update ab. Dann einfach noch einmal starten. Das Display meldet nichts zurück, ob es geklappt hat, sieht man nur am Glas.
