"""Regel-Simulator (Ersatzplatine): Netzschalter, Hauptrelais und Gesamtstrom wie im Regelkern (rk_kern.c).

Aus: Standby, Lasten aus, Ein und Schritte mit Last abgelehnt (Ergebnis 9). Ein: Start wie das Original.
Gesamtstrom nur mit geschlossenem Hauptrelais; Stromgrenze aus dem Nennstrom der Hauptsicherung F3.
"""
from __future__ import annotations

import unittest

import hilfe  # noqa: F401  (Pfade)
from regel import ERG, Regel, Z


class Netz(unittest.TestCase):
    def test_schalter_aus_und_ein(self):
        r = Regel("bereit")
        r.tick(0.5)
        self.assertTrue(r.json()["netz"]["hauptrelais_ist"])
        self.assertGreater(r.json()["strom_ma"]["maschine"], 0)
        r._sim({"schalter": False})
        r.tick(0.5)
        j = r.json()
        self.assertEqual(r.zustand, Z["standby"])
        self.assertEqual(j["netz"], {"schalter": False, "hauptrelais_soll": False, "hauptrelais_ist": False, "lasten_frei": False})
        self.assertEqual(j["strom_ma"]["maschine"], 0)
        self.assertEqual(r._befehl("ein", {}), 9)
        self.assertEqual(ERG[9], "Netzschalter der Maschine ist aus")
        self.assertEqual(r._einr_start(5), 9)
        r._sim({"schalter": True})
        self.assertEqual(r.zustand, Z["aufheizen"])   # Einschalten startet wie das Original
        self.assertTrue(r.json()["netz"]["lasten_frei"])

    def test_standby_relais_offen(self):
        r = Regel("bereit")
        self.assertEqual(r._befehl("standby", {}), 0)
        r.tick(0.5)
        self.assertFalse(r.json()["netz"]["hauptrelais_soll"])
        self.assertEqual(r.json()["strom_ma"]["maschine"], 0)
        self.assertTrue(r.json()["netz"]["schalter"])

    def test_roh_und_eingaenge(self):
        r = Regel("bereit")
        x = r.roh()
        self.assertIn("strom_ma", x)
        self.assertIn("strom_mitte_mv", x)
        self.assertNotIn("wandler_ma", x)
        self.assertIn("strom", r.json()["eingaenge"])

    def test_stromgrenze_aus_f3(self):
        e = {i["name"]: i for i in Regel("bereit").info}["strom_max_ma"]
        self.assertEqual((e["max"], e["werk"]), (8600, 8600))   # 12 A × 0,75 × 0,955, auf 100 mA gerundet

    def test_bezug_stop_und_pumpe_pwm(self):
        r = Regel("bereit")
        self.assertEqual(r._befehl("bezug_stop", {}), 3)   # nur im Zustand Bezug
        self.assertIsNone(r.json()["pumpe_pwm"])           # PWM-Modus aus (0xFF im STATUS)
        r.einst["pumpe_pwm_modus"] = 2
        self.assertEqual(r.json()["pumpe_pwm"], 0)         # Pumpe aus: 0 %
        r._zustand_setzen(Z["bezug"])
        self.assertEqual(r._befehl("bezug_stop", {}), 0)
        self.assertEqual(r.json()["pumpe_pwm"], 0)
        self.assertEqual({e["name"]: e["max"] for e in r.info}["pumpe_pwm_modus"], 2)


if __name__ == "__main__":
    unittest.main()
