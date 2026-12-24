# Mach mit

![Deine R58 kann mehr](docs/readme/2026/zeig_morgen.png)

Bis jetzt läuft das auf **einer** Maschine. Mit deiner sind es zwei. Du musst dafür weder löten noch programmieren können, such dir einfach etwas aus.

## Womit du anfangen kannst

| Du hast … | Das hilft am meisten |
|---|---|
| ☕ **eine R58** | Mach ein Foto von Platine und Steckern und schreib Baujahr und Platinennummer dazu. So wissen wir, wo es noch passt. |
| 💧 **eine R58 mit Wassertank** | **Tester gesucht!** Erprobt ist bisher nur Festwasser. [Melde dich](https://github.com/SchwabJ/Rocket-R58/issues/new?title=Tester%3A%20R58%20mit%20Wassertank) mit einem Foto der Hauptplatine, dann gehen wir es zusammen durch |
| ⏱️ **zehn Minuten** | [Öffne die Demo](https://schwabj.github.io/Rocket-R58/demo/), klick dich durch App und Touchscreen und schreib, was dich stört oder was du vermisst |
| 🔧 **einen Lötkolben** | [Bau sie nach](docs/anleitung/aufsetzen.md) und erzähl, wo die Anleitung hakt |
| 🎨 **ein Auge für Gestaltung** | Seiten für das große Display, das kleine runde oder die App |
| 💻 **Lust auf Code** | C für die Regelung, C++ für den ESP32, JavaScript für App und Homebridge, Python für den Simulator |
| 💡 **eine Idee** | Was soll eine Espressomaschine noch können? Issue auf, los geht’s |

## Was als Nächstes reizt

- **Andere Baujahre und die Tankversion**: Stimmen Stecker, Chip, Display und Thermostate?
- **Mehr Reichweite**: ein ESP32 mit äußerer Antenne (XIAO) an der Maschine
- **Mehr Mühlen und Steckdosen**
- **Mehr Platz für Bilder** auf dem großen Display (`firmware/dwin/dwin_umpacken.py`)

## In fünf Minuten loslegen

Ohne Maschine, ohne Hardware. Im Projektordner:

```bash
python3 werkzeuge/simulator/sim.py --demo --stufe 3
```

Unter http://localhost:8058 läuft jetzt eine R58, mit Kesseln, die wirklich aufheizen. Änderst du etwas in `firmware/n/web`, lädst du die Seite neu und siehst es.

Danach: [So ist alles aufgebaut](docs/technik/aufbau.md) · [Bauen und testen](docs/technik/bauen_und_testen.md) · [Schutzfunktionen](docs/technik/schutzfunktionen.md)

## Damit es gut bleibt

- **Eine Sache je Pull Request**, kurz erklärt. Schreib dazu, was du an echter Hardware ausprobiert hast und was nicht.
- **Erst der Test, dann der Code.** Jede Überwachung hat einen absichtlich eingebauten Fehler, der sie auslöst.
- **Nur belegte Werte.** Gemessen, nachgelesen oder ehrlich als offen markiert.
- **Deutsch**, kurze Sätze.
- Erzeugte Dateien kommen aus den Erzeugern, nie von Hand.
- Rockets Software und andere fremde Inhalte gehören nicht hierher.
- Mit deinem Beitrag bestätigst du, dass er von dir stammt oder du ihn weitergeben darfst, und stellst ihn unter die [Lizenzen dieses Projekts](NOTICE): privat frei, nicht kommerziell.

## Sicherheit geht vor

In der Maschine liegen 230 V, die Kessel stehen unter Druck. Alles geschieht auf eigene Gefahr ([Haftungsausschluss](HAFTUNG.md)). Fass nichts an, was du nicht sicher beherrschst. Wer eine Schutzfunktion lockern will, braucht eine Begründung und einen Test.

**Etwas Gefährliches gefunden** (Heizung, Wasser, Zugriff über das Netz)? Melde es vertraulich über „Security“ › „Report a vulnerability“. Ist das nicht eingeschaltet, eröffne ein Issue ohne Einzelheiten und bitte um Kontakt.

Kennwörter, Netzwerknamen, Adressen und Seriennummern bitte nie in Issues oder Logs.
