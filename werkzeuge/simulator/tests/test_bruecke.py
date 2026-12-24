"""Brücke in /api/v1/system (leitung.bruecke): Felder wie n_api.c, nur vorhanden, wenn N in der Brücke läuft.

Die Web-App (Technik › Leitung) zeigt den Block an.
"""
import re
import unittest

import hilfe
from kern import N, BRUECKE_LEER, ApiFehler

START = 1796805720000
N_API = hilfe.SIM.parent.parent / "firmware" / "n" / "components" / "n_kern" / "src" / "n_api.c"


def kern() -> N:
    return N(hilfe.demo(), hilfe.demo(), "3", None, 1.0, None, START, 58)


class Bruecke(unittest.TestCase):
    def test_felder_wie_firmware(self):
        q = N_API.read_text(encoding="utf-8")
        block = q[q.index('nj_key(j, "bruecke");'):]
        block = block[:block.index("nj_obj_ende(j);")]
        felder = re.findall(r'nj_k[sbi]\(j, "([a-z_]+)"', block)
        self.assertEqual(felder, list(BRUECKE_LEER))

    def test_ohne_bruecke_kein_block(self):
        self.assertNotIn("bruecke", kern().system()["leitung"])

    def test_sim_aktion_setzt_und_nimmt_weg(self):
        k = kern()
        k._sim({"aktion": "bruecke", "felder": {"senden": True, "rahmen": 12, "folge_grund": "leere Tastenfolge"}})
        b = k.system()["leitung"]["bruecke"]
        self.assertEqual((b["betrieb"], b["senden"], b["rahmen"], b["folge_grund"]),
                         ("eigenes_dwin", True, 12, "leere Tastenfolge"))
        self.assertEqual(list(b), list(BRUECKE_LEER))
        with self.assertRaises(ApiFehler):
            k._sim({"aktion": "bruecke", "felder": {"gibts_nicht": 1}})
        k._sim({"aktion": "bruecke", "aus": True})
        self.assertNotIn("bruecke", k.system()["leitung"])


if __name__ == "__main__":
    unittest.main()
