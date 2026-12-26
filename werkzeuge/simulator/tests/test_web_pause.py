"""„Nach dem letzten Kaffee“ (Temperaturen und Eco) auf der eigenen Software der Originalplatine: erst absenken, dann Standby. Die
Platine kennt zwei Standby-Zeiten, die App zeigt und stellt sie als eine. Mit PAUSE_BILDER=<Ordner> entstehen Bildschirmfotos."""
import os
import pathlib
import shutil
import unittest

from test_web_herkunft import CHROME, lauf
from test_web_waage import im_browser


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
        for wort in ("Nach dem letzten Kaffee", "Absenken nach", "Standby nach"):
            self.assertIn(wort, t)
        for wort in ("Eco und Standby", "Absenkung in Eco", "Zusätzlich über die App", "Auto-Standby", "Ohne Bedienung", "Wartezeit"):
            self.assertNotIn(wort, t)

    def test_eine_zeit_stellt_beide(self):
        a = im_browser("pause_cdp.mjs", os.environ.get("PAUSE_BILDER"))
        self.assertEqual([], a["fehler"])
        self.assertEqual("30 min", a["kuerzeste"], "die kürzeste gilt, so wie an der Maschine")
        self.assertEqual([1, 60, 60], a["gestellt"])
        self.assertEqual(["heiß", "30 min|90 °C", "60 min|Standby"], a["bild"])
        self.assertEqual([0, 60, 60], a["hebelAus"], "der Standby bleibt, nur der Hebel weckt nicht mehr")
        self.assertIn("Standby kommt vorher", a["zuSpaet"])
        self.assertEqual(["heiß", "60 min|Standby"], a["bildZuSpaet"], "das Bild zeigt nur, was wirklich geschieht")
        self.assertEqual([0, 0], a["aus"][::2])
        self.assertNotIn("Hebel weckt", a["ausText"])
        self.assertEqual([1, 5, 5], a["wiederAn"])
        self.assertEqual([0, 60, 60], a["nurEco"], "„Hebel weckt“ aus darf den Standby nicht mit abschalten")
        self.assertEqual(45, a["ohnePlatine"], "scheitert die Hauptplatine, bleibt die Zeit im ESP")
        self.assertEqual(["Aufwärmen", "Standby"], a["wecken"])
        self.assertEqual(["Standby"], a["geweckt"])
        self.assertGreater(a["sollGeweckt"], 90)
        self.assertEqual(0, a["esp"], "eine alte Zeit des ESP geht in der einen auf")

    def test_ersatzplatine_behaelt_ihr_eco(self):
        t = lauf("--regel")["seiten"]["temperaturen"]
        self.assertIn("Eco und Standby am Regelrechner", t)
        self.assertIn("Nach dem letzten Kaffee", t)


if __name__ == "__main__":
    unittest.main()
