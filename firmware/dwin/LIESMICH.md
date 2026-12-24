# Großes Display (DWIN T5)

Eigene Oberfläche für das Touch-Display der Rocket R58, 320 × 480 Pixel, an CN5 der Hauptplatine.

**Aufspielen:** beim ersten Mal per SD-Karte, danach über den ESP: [Flashen und einrichten](../../docs/anleitung/aufsetzen.md), [Updates](../../docs/anleitung/updates.md). Zum Durchklicken: [Demo](https://schwabj.github.io/Rocket-R58/demo/display/).

## Was wo liegt

| Pfad | Inhalt |
|---|---|
| `rocket/B_T5_eigen/DWIN_SET/` | **der fertige Satz**, kommt auf die SD-Karte oder über den ESP aufs Display |
| `rocket/B_T5_eigen/vorschau/` | Bild jeder Seite |
| `../../protokoll/dwin_rocket_eigen.yaml` | Seiten, Texte, Tasten und Farben dieses Satzes, baut auf `dwin_rocket.yaml` auf |
| `dwin_bau.py`, `dwin_rocket_bau.py`, `dwin_t5.py` | bauen den Satz aus den YAML-Dateien |
| `dwin_pruef.py` | liest den fertigen Satz zurück und prüft ihn |
| `tests/` | Tests der Werkzeuge |

Die übrigen Werkzeuge und `protokoll/dwin.yaml` gehören zu einem zweiten Satz für ein Display, das direkt am ESP hängt. An der Maschine wird er nicht gebraucht.

## Bauen und prüfen

```bash
python3 firmware/dwin/dwin_bau.py --quelle protokoll/dwin_rocket_eigen.yaml --chip t5
```

```bash
python3 firmware/dwin/dwin_pruef.py firmware/dwin/rocket/B_T5_eigen/DWIN_SET --yaml protokoll/dwin_rocket_eigen.yaml
```

Bauen dauert rund eine Minute. Danach die Bilder in `vorschau/` ansehen.

## Gut zu wissen

- Displaysatz und Software des ESP gehören zusammen. Kommen neue Seiten dazu, beide aufspielen.
- Der Satz passt nur auf ein DWIN T5 mit 320 × 480 Pixeln. Vor dem ersten Aufspielen den Aufdruck auf der Rückseite vergleichen.
- Das alte Bild lässt sich nicht sichern und nicht zurückholen.
- Schrift: Montserrat, Lizenz SIL OFL.
