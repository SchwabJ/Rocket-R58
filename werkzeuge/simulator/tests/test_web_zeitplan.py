"""Zeitplan in der App: von „Maschine“ und von „Einstellungen“ erreichbar. Mit WAAGE_BILDER=<Ordner> entsteht ein Bildschirmfoto."""
import os
import shutil
import unittest

from test_web_vorbruehen import CHROME
from test_web_waage import im_browser


@unittest.skipUnless(os.path.exists(CHROME) and shutil.which("node"), "ohne Chrome oder node")
class Zeitplan(unittest.TestCase):
    def test_zwei_wege(self):
        a = im_browser("zeitplan_cdp.mjs", os.environ.get("WAAGE_BILDER"))
        self.assertRegex(a["leer"], r"(?s)Zeitplan.*Kein Plan")
        self.assertRegex(a["plan"], r"(?s)Zeitplan\s+(Heute|Morgen), bereit um 8:00")
        self.assertTrue(a["breit"], "ragt hinaus")
        self.assertEqual(("#/einstellungen Einstellungen", "#/maschine Maschine"), (a["zurueckEinstellungen"], a["zurueckMaschine"]))
