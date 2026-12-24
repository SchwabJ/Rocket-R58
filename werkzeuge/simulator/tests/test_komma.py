"""Regeln mit Nachkommastellen (Vertrag „nachkomma“, z. B. 18,3 g Kaffee je Bezug): wie n_api.c (speicher_test.c, komma)."""
import unittest

import hilfe
from kern import N
from replay import Replay

SYNTH = str(hilfe.HIER / "daten" / "usb_2026-12-10_060000_synth.log")


def put(n, **regeln):
    return n.api("PUT", "/api/v1/regeln", {}, {k.replace("__", "."): v for k, v in regeln.items()}, "web")[:2]


class Komma(unittest.TestCase):
    def setUp(self):
        self.n = N(hilfe.echt(), hilfe.demo(), "1a", None, 1.0, Replay(SYNTH), None, 58, None)

    def test_vertrag_nennt_die_stellen(self):
        stellen = {r: d["nachkomma"] for r, d in hilfe.echt().regel.items() if d.get("nachkomma")}
        self.assertEqual({"shot.dosis_doppelt_g": 1, "shot.ausbeute_g": 1, "shot.vorlauf_g": 1, "energie.preis_ct_kwh": 2}, stellen)

    def test_kommawert_bleibt_mehr_stellen_nicht(self):
        st, r = put(self.n, shot__dosis_doppelt_g=18.3, energie__preis_ct_kwh=29.95)
        self.assertEqual(200, st, r)
        self.assertEqual(18.3, r["shot.dosis_doppelt_g"])
        st, r = put(self.n, shot__dosis_doppelt_g=18.34)
        self.assertEqual(400, st)
        self.assertIn("Nachkommastelle", r["felder"]["shot.dosis_doppelt_g"])
        st, r = put(self.n, bereitschaft__n_min=10.5)
        self.assertEqual("ganze Zahl erwartet", r["felder"]["bereitschaft.n_min"])


if __name__ == "__main__":
    unittest.main()
