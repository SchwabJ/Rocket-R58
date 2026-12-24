"""Tastenfolgen der Absichten (weg, wiederholen, kippen): gleiche Tabelle wie der C-Kern (firmware/n/test/weg_test.c)."""
import json
import unittest

import hilfe
from absichten import weg_planen

TABELLE = hilfe.HIER.parents[2] / "firmware" / "n" / "test" / "weg_faelle.json"


class Weg(unittest.TestCase):
    def test_tabelle_wie_der_kern(self):
        faelle = json.loads(TABELLE.read_text())["faelle"]
        self.assertGreater(len(faelle), 10)
        for f in faelle:
            with self.subTest(art=f["art"], wert=f["wert"], ist=f["ist"]):
                folge = weg_planen(hilfe.echt().absicht[f["art"]], f["wert"], f["ist"], f.get("seite"),
                                  hilfe.echt().daten.get("seitenwechsel_lokal", []))
                if f["erwartet"] is None:
                    self.assertIsNone(folge)
                else:
                    self.assertEqual(folge, [(t, s) for t, s, mal in f["erwartet"] for _ in range(mal)])


if __name__ == "__main__":
    unittest.main()
