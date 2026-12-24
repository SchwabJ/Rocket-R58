"""„Standby bei Pause“ ist auf der eigenen Software der Originalplatine ein Kasten: beide Zeiten der Platine und das Absenken
von N. Die „Absenkung in Eco“ fehlt dort (wirkt nur nach einem Befehl, den niemand sendet)."""
import os
import pathlib
import shutil
import unittest

from test_web_herkunft import CHROME, lauf


@unittest.skipUnless(shutil.which("node") and pathlib.Path(CHROME).exists(), "braucht node und Chrome")
class Pause(unittest.TestCase):
    def test_ein_kasten(self):
        # Ohne eigene Zeit von N (der Simulator hat eine gesetzt) steht die doppelte Zeile nicht da
        os.environ["EINHEITEN"] = '{"leerlauf.standby_nach_min": 0}'
        try:
            a = lauf("--platine", "eigen")
        finally:
            del os.environ["EINHEITEN"]
        self.assertEqual([], a["fehler"])
        t = a["seiten"]["temperaturen"]
        for wort in ("Ohne Bedienung", "Nach letztem Bezug", "Absenken nach"):
            self.assertIn(wort, t)
        for wort in ("Eco und Standby", "Absenkung in Eco", "Zusätzlich über die App", "Auto-Standby"):
            self.assertNotIn(wort, t)

    def test_ersatzplatine_behaelt_ihr_eco(self):
        t = lauf("--regel")["seiten"]["temperaturen"]
        self.assertIn("Eco und Standby am Regelrechner", t)
        self.assertIn("Standby bei Pause", t)


if __name__ == "__main__":
    unittest.main()
