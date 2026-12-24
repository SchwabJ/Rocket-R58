"""Vorbrühen: eine Kaffee-Funktion im Reiter „Kaffee“, ab Hauptplatine 1.11 auch auf der Originalplatine."""
import unittest

import hilfe  # noqa: F401  (Pfade)
import regel as regel_mod

GRENZEN = {"vorbruehen_an": (0, 1, 0), "vorbruehen_ms": (500, 8000, 2000), "vorbruehen_pause_ms": (500, 10000, 3000)}


class Originalplatine(unittest.TestCase):
    def test_kennt_die_drei_werte_mit_grenzen(self):
        r = regel_mod.Regel(geraet="originalplatine")
        e = {x["name"]: x for x in (r._einst_json(i) for i in range(len(r.info)))}
        for name, (mi, ma, werk) in GRENZEN.items():
            with self.subTest(name=name):
                self.assertTrue(e[name]["gelesen"])
                self.assertEqual((mi, ma, werk, werk), (e[name]["min"], e[name]["max"], e[name]["werk"], e[name]["wert"]))
                self.assertFalse(e[name]["sicher"], "jederzeit änderbar")

    def test_auch_beim_heizen_aenderbar(self):
        r = regel_mod.Regel(geraet="originalplatine")
        r.zustand = regel_mod.Z["aufheizen"]
        for name, wert in (("vorbruehen_an", 1), ("vorbruehen_ms", 2500), ("vorbruehen_pause_ms", 4000)):
            r._put(name, {"wert": wert})
            self.assertEqual(wert, r.einst[name], name)


if __name__ == "__main__":
    unittest.main()
