"""Die Browsertests warten auf einen Zustand, nicht auf die Uhr.

Läuft nebenher etwas auf dem Rechner, dauert eine Antwort der Seite länger. Geben die Hilfsfunktionen
früher auf, werden die Tests grundlos rot. Ohne eigene Zeitangabe wartet die Hilfsfunktion in jeder
Datei deshalb mindestens 30 s. Wer den Zustand früher sieht, geht sofort weiter.
"""
import re
import unittest
from pathlib import Path

HIER = Path(__file__).parent
MINDEST_MS = 30000

# Datei und Name der Hilfsfunktion, die auf einen Zustand wartet
DATEIEN = {
    "meross_cdp.mjs": "warte",
    "region_muehle_cdp.mjs": "warte",
    "layout_cdp.mjs": "warte",
    "pause_cdp.mjs": "bis",
    "rezepte_cdp.mjs": "bis",
    "vorbruehen_cdp.mjs": "bis",
    "waage_cdp.mjs": "bis",
    "waage_zwei_cdp.mjs": "bis",
    "zeitplan_cdp.mjs": "muss",
    "waage_texte_cdp.mjs": "muss",
}


def definition(text, name):
    """Die Zeile, in der die Hilfsfunktion steht."""
    zeilen = [z for z in text.splitlines() if re.search(rf"const {name} = async", z)]
    if not zeilen:
        raise AssertionError(f"keine Hilfsfunktion {name} gefunden")
    return zeilen[0].strip()


def wartezeit_ohne_angabe(zeile):
    """Millisekunden, die die Hilfsfunktion ohne eigene Zeitangabe insgesamt wartet."""
    standard = re.search(r"\bms = (\d+)\)", zeile)
    if standard:
        return int(standard.group(1))
    durchgaenge = re.search(r"for \(let \w+ = 0; \w+ < (\d+);", zeile)
    pause = re.search(r"schlaf\((\d+)\)", zeile)
    if not durchgaenge or not pause:
        raise AssertionError(f"Wartezeit nicht zu lesen: {zeile}")
    return int(durchgaenge.group(1)) * int(pause.group(1))


class Wartezeiten(unittest.TestCase):
    def test_hilfsfunktion_wartet_lange_genug(self):
        fuer = []
        for datei, name in DATEIEN.items():
            pfad = HIER / datei
            self.assertTrue(pfad.exists(), f"{datei} fehlt")
            ms = wartezeit_ohne_angabe(definition(pfad.read_text(encoding="utf-8"), name))
            if ms < MINDEST_MS:
                fuer.append(f"{datei}: {name} wartet nur {ms} ms")
        self.assertEqual([], fuer, "zu kurze Wartezeit: " + "; ".join(fuer))


if __name__ == "__main__":
    unittest.main()