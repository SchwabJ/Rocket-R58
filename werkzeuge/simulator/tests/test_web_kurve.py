"""Die Temperaturkurve der Seite „Heizung“ zeigt Abschnitte „am Soll“ als blasses Band. Geprüft ist amSollReihen aus
firmware/n/web/diagramm.js in node: die ganzen Reihen, nicht der Quelltext. Ein Fehler dort ließe ein Loch in der Kurve
oder gäbe den Sollwert als Messung aus."""
import json
import pathlib
import shutil
import subprocess
import unittest

import hilfe  # noqa: F401 (Suchpfad zum Simulator)
from web_quelle import ohne_t

WURZEL = pathlib.Path(__file__).resolve().parents[3]
WEB = WURZEL / "firmware/n/web"


def ausschnitt(quelle, ab, bis="\n}\n"):
    """Eine Funktion aus einer Webdatei (die Module selbst brauchen einen Browser)."""
    i = quelle.index(ab)
    return quelle[i:quelle.index(bis, i) + len(bis)]


def node(code):
    r = subprocess.run(["node", "-e", code], capture_output=True, text=True)
    if r.returncode:
        raise AssertionError(r.stderr)
    return json.loads(r.stdout)


def geteilt(faelle):
    """amSollReihen(punkte, am, farbe, breite) für jede Zeile [punkte, am]; die ganzen Ergebnisse."""
    q = ohne_t((WEB / "diagramm.js").read_text(encoding="utf-8"))
    code = (ausschnitt(q, "function amSollReihen(")
            + f"console.log(JSON.stringify({json.dumps(faelle)}.map(f => amSollReihen(f[0], f[1], \"kupfer\", 2.2))))")
    return node(code)


@unittest.skipUnless(shutil.which("node"), "node fehlt")
class AmSoll(unittest.TestCase):
    def test_alles_gemessen(self):
        """Ohne Abschnitt am Soll gibt es nur die Messreihe, kein leeres Band."""
        ergebnis = geteilt([[[[0, 90], [1, 91], [2, 92]], [False, False, False]]])[0]
        self.assertEqual({"hat": False, "reihen": [{"punkte": [[0, 90], [1, 91], [2, 92]], "farbe": "kupfer", "breite": 2.2}]}, ergebnis)

    def test_alles_am_soll(self):
        """Misst die Maschine nirgends, steht in der Messreihe nichts; das Band trägt alle Werte."""
        ergebnis = geteilt([[[[0, 90], [1, 91], [2, 92]], [True, True, True]]])[0]
        self.assertEqual({"hat": True, "reihen": [
            {"punkte": [[0, None], [1, None], [2, None]], "farbe": "kupfer", "breite": 2.2},
            {"punkte": [[0, 90], [1, 91], [2, 92]], "farbe": "kupfer", "breite": 8, "deckkraft": .35}]}, ergebnis)

    def test_wechsel_in_der_mitte(self):
        """Der Punkt am Soll fehlt in der Messreihe; das Band beginnt und endet am gemessenen Nachbarpunkt."""
        ergebnis = geteilt([[[[0, 90], [1, 91], [2, 92], [3, 93]], [False, True, True, False]]])[0]
        self.assertEqual({"hat": True, "reihen": [
            {"punkte": [[0, 90], [1, None], [2, None], [3, 93]], "farbe": "kupfer", "breite": 2.2},
            {"punkte": [[0, 90], [1, 91], [2, 92], [3, 93]], "farbe": "kupfer", "breite": 8, "deckkraft": .35}]}, ergebnis)
        messung, band = ergebnis["reihen"]
        self.assertEqual((messung["punkte"][0], messung["punkte"][-1]), (band["punkte"][0], band["punkte"][-1]))

    def test_minutenwerte(self):
        """Eine Minute zählt nur mit Anteil 0 als Messung: 0 ist Messung, 0,2 und 0,5 sind „am Soll“."""
        ergebnis = geteilt([[[[0, 90], [1, 91], [2, 92], [3, 93]], [0, .2, .5, 1]]])[0]
        self.assertEqual({"hat": True, "reihen": [
            {"punkte": [[0, 90], [1, None], [2, None], [3, None]], "farbe": "kupfer", "breite": 2.2},
            {"punkte": [[0, 90], [1, 91], [2, 92], [3, 93]], "farbe": "kupfer", "breite": 8, "deckkraft": .35}]}, ergebnis)

    def test_am_fehlt_oder_ist_kuerzer(self):
        """Fehlt die Reihe am_soll oder endet sie früher, gilt der Rest als Messung: keine Kurve ohne Grund leer."""
        punkte = [[0, 90], [1, 91], [2, 92]]
        messung = {"punkte": punkte, "farbe": "kupfer", "breite": 2.2}
        for am in (None, [], [False], [False, False]):
            self.assertEqual({"hat": False, "reihen": [messung]}, geteilt([[punkte, am]])[0], am)
        # Was in am nicht steht, ist Messung: der letzte Punkt bleibt in der Messreihe, das Band endet davor
        self.assertEqual({"hat": True, "reihen": [
            {"punkte": [[0, None], [1, 91], [2, 92]], "farbe": "kupfer", "breite": 2.2},
            {"punkte": [[0, 90], [1, 91], [2, None]], "farbe": "kupfer", "breite": 8, "deckkraft": .35}]},
            geteilt([[punkte, [True]]])[0])

    def test_am_soll_ohne_wert(self):
        """Fehlt der Wert (null), zählt der Punkt nicht als „am Soll“: keine Messreihe mit Loch, kein Band."""
        teils, ganz = geteilt([[[[0, 90], [1, None], [2, 92]], [False, True, False]],
                               [[[0, None], [1, None]], [True, True]]])
        self.assertEqual({"hat": False, "reihen": [{"punkte": [[0, 90], [1, None], [2, 92]], "farbe": "kupfer",
                                                    "breite": 2.2}]}, teils)
        self.assertEqual({"hat": False, "reihen": [{"punkte": [[0, None], [1, None]], "farbe": "kupfer",
                                                    "breite": 2.2}]}, ganz)


if __name__ == "__main__":
    unittest.main()
