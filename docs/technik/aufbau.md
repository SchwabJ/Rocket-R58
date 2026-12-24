# Aufbau

## Geräte und Leitungen

```mermaid
flowchart LR
    B["Großes Display<br/>DWIN T5"] <-- "CN5, UART" --> H["Hauptplatine<br/>MC9S08PA32A"]
    E["ESP32-S3<br/>Trägerplatine Z1"] <-- "CN4, UART" --> H
    H -- "CN9, Daten" --> K["Kleines Display<br/>MC9S08PA16A"]
    A["App im Browser<br/>Apple Home, MQTT, Homebridge"] <-- WLAN --> E
    M["Mühle an smarter Steckdose"] <-- WLAN --> E
    H --> L["SSR, Pumpe, Ventile"]
    F["Fühler, Hebel, Sonde"] --> H
    C["ESP32-C3"] -. "CNP: nur erstes Aufspielen und Rettung" .-> H
```

## Wer was entscheidet

- **Die Hauptplatine** regelt, schützt und schaltet. Sie ist die einzige Stelle, die Lasten einschaltet. Sie läuft auch ohne ESP und, bei Bedienung über die App, ohne Display.
- **Der ESP** zeigt an und bittet: WLAN, App, Matter, Kalender, Mühle, Wartung, Stromschätzung, Updates. Er sendet nur, wenn seine Firmware dafür freigegeben gebaut ist und er die eigene Software sicher erkannt hat.
- **Die Displays** zeigen an. Das große Display meldet Tasten, die Hauptplatine wertet sie aus. Seiten, die nur der ESP kennt, gibt sie an ihn weiter.

## Software der Hauptplatine

```mermaid
flowchart TB
    subgraph chip["Chip, 32 KB Flash"]
      L["Lader (ab 0xF800)<br/>Update über CN4"]
      subgraph app["Programm"]
        K["Kern<br/>Regler, Wächter, Anzeige,<br/>Protokoll, Einstellungen, Service, Uhr"]
        HAL["HAL<br/>Takt, UART, ADC, Flash, Ausgänge, Watchdog"]
      end
    end
    K --> HAL --> P["Pins"]
    L -.-> app
```

Der Kern ist reines C und läuft auch am Rechner. Der Speicher ist fast voll. Neue Funktionen auf der Platine sind deshalb kaum noch möglich.

## Software des ESP

```mermaid
flowchart TB
    W["Weboberfläche (firmware/n/web)"] --> M["main: Netz, Web, Matter, MQTT"]
    M --> N["n_kern: Absichten, Automatik, Verlauf, Rezepte,<br/>Mühle, Anzeige, Update der Platine"]
    N --> V["Protokoll zur Hauptplatine"]
```

`n_kern` ist von der Hardware getrennt und wird am Rechner getestet.

## Weg einer Taste vom Display bis zum Relais

```mermaid
sequenceDiagram
    participant D as Großes Display
    participant H as Hauptplatine
    participant E as ESP
    participant L as SSR, Pumpe, Ventile
    D->>H: Tastencode und Seitennummer
    alt Taste der Hauptplatine
        H->>H: prüft Zustand und Grenzen
    else Taste einer ESP-Seite
        H->>E: Taste weitergeben
        E->>H: Seite anzeigen oder Wert schreiben
    end
    H->>L: schaltet nur, wenn die Wächter es erlauben
```

Eine Anfrage aus App oder Apple Home nimmt den Weg ESP → CN4 → Hauptplatine und wird dort genauso geprüft.

## Eine Quelle für Werte

`protokoll/protokoll.yaml` beschreibt Werte, Absichten, Regeln und Matter-Endpunkte. `werkzeuge/protokoll_gen.py` erzeugt daraus die Dateien in `protokoll/erzeugt/` für Firmware, Simulator, Web und Display. Die Display-Beschreibung steht in `protokoll/dwin_rocket_eigen.yaml`, die Nachrichten zwischen ESP und Hauptplatine in [regel_protokoll.md](../../protokoll/regel_protokoll.md).

## Ordner

| Ordner | Inhalt |
|---|---|
| `firmware/original` | Software der Hauptplatine: Kern, HAL, Lader, Tests |
| `firmware/n` | Software des ESP und Weboberfläche |
| `firmware/dwin` | Seiten des großen Displays und Werkzeuge |
| `firmware/shot_timer` | Software des kleinen Displays |
| `hardware/traegerplatine_zero`, `hardware/anschluss_zero` | Platine Z1 und Verkabelung |
| `protokoll` | Werte und Nachrichten |
| `werkzeuge` | Simulator, Aufspielen, Tests |
| `integration` | Homebridge-Plugin |
| `docs/originalplatine` | Pinbelegung der Hauptplatine |

## Weiterlesen

[Schutzfunktionen](schutzfunktionen.md), [Bauen und testen](bauen_und_testen.md), [Firmware der Hauptplatine](../../firmware/original/LIESMICH.md), [Firmware des ESP](../../firmware/n/LIESMICH.md), [Schnittstellen](../schnittstellen.md), [Pins](../originalplatine/pins.md).
