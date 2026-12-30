"""Die fest eingebaute Waage der Ersatzplatine in der App: Auf der Seite steht „Eingebaut“, es gibt weder Suche noch
Entfernen noch einen Namen, und in den Einstellungen steht „eingebaut“ statt „unbekannt“. Simulator mit eigener
Software auf der Platine, Chrome ohne Fenster. Der Ablauf steht in waage_platine_cdp.mjs."""
import os
import shutil
import unittest

from test_web_waage import CHROME, im_browser


@unittest.skipUnless(os.path.exists(CHROME) and shutil.which("node"), "ohne Chrome oder node")
class Eingebaut(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.a = im_browser("waage_platine_cdp.mjs")

    def test_seite(self):
        s = self.a["seite"]
        self.assertEqual("Eingebaut", s["titel"])
        self.assertIsNone(s["unter"], "ohne Adresse und ohne Namen steht unter dem Titel nichts")
        self.assertEqual("0,0 g", s["zahl"], "das Gewicht kommt wie von einer verbundenen Waage")
        for was in ("suchen", "entfernen", "name", "tarieren", "schalter"):
            self.assertFalse(s[was], f"die eingebaute Waage hat kein {was}")

    def test_einstellungen(self):
        self.assertIn("eingebaut", self.a["zeile"])
        self.assertNotIn("unbekannt", self.a["zeile"])
        self.assertIn("nicht eingerichtet", self.a["zeileOhne"], "vorher ist keine Waage da")
        self.assertIn("nicht eingerichtet", self.a["danach"], "nach „platine: false“ ist keine Waage da")

    def test_keine_fehler(self):
        self.assertEqual([], self.a["fehler"])


if __name__ == "__main__":
    unittest.main()
