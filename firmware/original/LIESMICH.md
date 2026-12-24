# Software der Hauptplatine (MC9S08PA32A)

Eigene Software für den Chip auf der Hauptplatine der Rocket R58. Sie regelt beide Kessel, füllt, führt den Bezug, überwacht alles und bedient das große Display. Über CN4 spricht sie mit dem ESP. Ohne ESP und ohne Display läuft die Maschine sicher weiter.

**Aufspielen:** [Flashen und einrichten](../../docs/anleitung/aufsetzen.md). Spätere Versionen kommen über die App, siehe [Updates](../../docs/anleitung/updates.md).

## Aufbau

| Ordner | Inhalt |
|---|---|
| `kern/` | Zustände, Regler, Wächter, Service, Einstellungen, Display, Protokoll zum ESP. Ohne Hardwarezugriff, läuft auch am Rechner |
| `hal/` | Hardware: Takt, Zeit, serielle Leitungen, Messwerte, Ausgänge, Uhr, Watchdog. `pins.def` ist die einzige Quelle für Pins und Pegel |
| `lader/` | Lader: Start und Update über CN4 |
| `test/` | Tests am Rechner, im Chip-Simulator und am Chipmodell |

## Prüfen und bauen

```bash
make -C firmware/original host
```

```bash
make -C firmware/original test
```

```bash
make -C firmware/original freigabe
```

`host` prüft den Kern am Rechner, `test` alles, `freigabe` prüft und baut das Abbild nach `bau/freigabe`. Die alte Freigabe wird dabei gelöscht. Voraussetzungen und Dauer: [Bauen und testen](../../docs/technik/bauen_und_testen.md).

**Vor dem ersten Bau** den eigenen Taktabgleich eintragen. Er gilt nur für den Chip, an dem er gemessen wurde: [Taktabgleich](../../docs/anleitung/aufsetzen.md#74-taktabgleich).

## Regeln beim Ändern

- Die Hauptplatine entscheidet allein über Heizung, Pumpe und Ventile. App und Displays bitten nur.
- Schutzfunktionen nie lockern: [Schutzfunktionen](../../docs/technik/schutzfunktionen.md).
- `make freigabe` baut nur, wenn jeder benutzte Pin in `hal/pins.def` als gemessen eingetragen ist und zu [pins.md](../../docs/originalplatine/pins.md) passt.
- Der Flash ist fast voll. Neue Funktionen brauchen zuerst Platz, `make -C firmware/original groesse` zeigt den Stand.
- Nachrichten zwischen ESP und Hauptplatine: [regel_protokoll.md](../../protokoll/regel_protokoll.md).
