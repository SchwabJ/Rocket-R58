# Homebridge Rocket R58

Apple Home für die Rocket R58 mit ESP32-Umbau. Das Plugin spricht nur im eigenen Netz über die REST-API
(`/api/v1`). Keine Abhängigkeiten. Für Homebridge 1.8 und 2 mit Node 22 oder neuer.

## Installation

```sh
cd integration/homebridge-rocket-r58
npm pack                                        # erzeugt homebridge-rocket-r58-0.1.0.tgz
npm install -g ./homebridge-rocket-r58-0.1.0.tgz
```

Die `.tgz` dorthin installieren, wo Homebridge seine Plugins sucht (je nach Installation ohne `-g` im
Homebridge-Ordner). Danach im Homebridge-UI die Einstellungen öffnen und Homebridge neu starten.

## Einstellungen

| Feld | Bedeutung |
|---|---|
| Name | Name in Home, Vorgabe „Rocket R58“ |
| Adresse (`host`) | IP oder Name im Heimnetz (`.local`, `.fritz.box` …), bei Bedarf mit `:Port`. Nur `http`, nur eigenes Netz |
| Abfrageabstand (`pollSeconds`) | Vorgabe 10 s, 5 bis 60 |
| Zeitlimit (`timeoutSeconds`) | Vorgabe und Minimum 12 s |
| Was in Home erscheint (`teile`) | jedes Teil einzeln abschaltbar |
| „Bereit“ als (`bereitAls`) | `kontakt` (Vorgabe) oder `belegung` |

Von Hand in `config.json`:

```json
{ "platforms": [{ "platform": "RocketR58", "name": "Rocket R58", "host": "192.168.1.50" }] }
```

## Was in Home erscheint

| Teil | In Home | Verhalten |
|---|---|---|
| Maschine | Schalter | Ein bzw. Standby. Der Netzschalter bleibt an |
| Kaffeekessel | Thermostat | Ist und Soll; Grenzen so, wie die Maschine sie gerade meldet. Schaltet die Maschine nie ein |
| Dampfkessel | Thermostat | wie oben; „Aus“ schaltet den Dampfkessel ab |
| Dampf | Schalter | Dampfkessel ein/aus |
| Bereit | Kontakt oder Belegung | geschlossen bzw. belegt = bereit |
| Störung | Kontakt | offen = Fehlernummer liegt an |
| Gefahr | Kontakt | offen = Netzstecker ziehen. Erst da, wenn die Platine das meldet (eigene Software) |
| Wartung | Kontakt | offen = Wartung fällig |
| Mühle | Schalter | nur wenn in der Maschine eine Steckdose für die Mühle eingerichtet ist |

Kennt die Firmware einen Wert nicht, fehlt das Teil.

- **Keine Antwort:** Maschine stromlos oder weg (nach zwei Fehlversuchen), oder der ESP läuft und hört die Maschine
  nicht. Es werden keine alten Werte gezeigt. Die Abfrage wird dann seltener, höchstens 60 s Abstand.
- **Abgelehnte Befehle** (gesperrt, Fehler, nicht freigegeben) meldet Home, der echte Stand kommt zurück. Der Grund
  steht im Homebridge-Protokoll. Meldet die Maschine das Scheitern erst später, springt nur der Wert zurück.
- Kein Befehl wird wiederholt oder nachgeholt. Nach einem Neustart von Homebridge wird nichts geschaltet.
- „Heizt“ in den Thermostaten: Meldet die Maschine das nicht (Rockets Software), gilt „heizt“, solange sie an ist.
- Steht die Maschine auf °F, zeigen die Thermostate „Keine Antwort“. Bitte auf °C stellen.

**Matter:** Ist die Maschine schon über Matter in Home, erscheinen Maschine, Kessel und Sensoren doppelt. Dann einen
der beiden Wege nehmen oder hier unter „Was in Home erscheint“ die doppelten Teile abschalten.

## Home Assistant

Dafür braucht es kein Plugin: Ab der Firmware mit MQTT meldet sich die Maschine per MQTT-Discovery an. MQTT ist
ab Werk aus. Einrichten über `POST /api/v1/mqtt` mit dem eigenen Broker:

```sh
curl -X POST http://192.168.1.50/api/v1/mqtt \
  -d '{"aktion":"einrichten","server":"homeassistant.local","benutzer":"…","passwort":"…","discovery":true}'
```

Ohne TLS (`"tls": true`) nimmt die Maschine nur Broker im eigenen Netz an. Weitere Felder: `port`, `basis`,
`praefix`, `name` (`firmware/n/main/mqtt_n.c`).

## Entwicklung

`npm test` prüft gegen eine Attrappe und, wenn das Projekt daneben liegt, gegen `werkzeuge/simulator` (Python 3).
