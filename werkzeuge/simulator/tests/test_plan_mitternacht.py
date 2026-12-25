"""Zeitplan mit Aus-Zeit nach Mitternacht (kern.py wie n_api.c, C-Seite: firmware/n/test/plan_test.c): Ist „aus“ <=
„zeit“, gehört das Aus zum Folgetag, beim Schalten, beim nächsten Eintrag und beim Zeitfenster gleich."""
from __future__ import annotations

import os
import time
import unittest
from datetime import datetime

import hilfe
from kern import N

ALLE = [1, 2, 3, 4, 5, 6, 7]


def ms(tag, h, m=0, monat=12, jahr=2026):   # der 24.12.2026 ist ein Donnerstag
    return int(datetime(jahr, monat, tag, h, m).timestamp() * 1000)


def plan(tage, zeit, aus=None, modus="bereit", art="ein_um"):
    return {"tage": tage, "art": art, "zeit": zeit, "aus": aus, "modus": modus}


def kern(*plaene) -> N:
    n = N(hilfe.demo(), hilfe.demo(), "3", None, 1.0, None, ms(24, 0), 58)
    n.plaene = {"aktiv": True, "abwesend_bis": None,
                "plaene": [dict(p, id=f"p{i + 1}", aktiv=True, name=f"Plan {i + 1}") for i, p in enumerate(plaene)]}
    return n


class PlanUeberMitternacht(unittest.TestCase):
    def setUp(self):
        alt = os.environ.get("TZ")
        os.environ["TZ"] = "Europe/Berlin"
        time.tzset()

        def zurueck():
            os.environ.pop("TZ", None) if alt is None else os.environ.update(TZ=alt)
            time.tzset()
        self.addCleanup(zurueck)

    def schaltet(self, n, zeitpunkt, pid, art) -> bool:
        n.plan_erledigt = set()
        n._plaene_ausfuehren(zeitpunkt)
        return any(s[0] == pid and s[1] == art for s in n.plan_erledigt)

    def naechster(self, n, zeitpunkt, soll, art):
        for a in (n.naechster_eintrag(zeitpunkt),):
            self.assertEqual((a["ms"], a["art"]), (soll, art))
        n.ms = zeitpunkt
        a = n.naechste()
        self.assertEqual((a["ms"], a["art"]), (soll, art))

    def test_ungestellte_uhr(self):
        n = kern(plan(ALLE, "07:00", "10:00"))
        t = ms(2, 7, monat=1, jahr=1970)
        self.assertFalse(self.schaltet(n, t, "p1", "ein"))
        self.assertIsNone(n.naechster_eintrag(t))
        self.assertIsNone(n._fenster_jetzt(t + 3600000))
        n.ms = t
        self.assertIsNone(n.naechste())

    def test_donnerstag_bis_freitag(self):
        n = kern(plan([4], "18:00", "01:00"))
        self.assertFalse(self.schaltet(n, ms(24, 1), "p1", "standby"))
        self.assertTrue(self.schaltet(n, ms(24, 18), "p1", "ein"))
        self.assertTrue(self.schaltet(n, ms(25, 1), "p1", "standby"))
        self.naechster(n, ms(24, 20), ms(25, 1), "standby")
        self.naechster(n, ms(25, 0, 30), ms(25, 1), "standby")
        self.naechster(n, ms(24, 0, 30), ms(24, 18), "ein")
        for zeitpunkt, soll in ((ms(24, 0, 30), None), (ms(24, 23), "bereit"), (ms(25, 0, 59), "bereit"), (ms(25, 1), None)):
            self.assertEqual(n._fenster_jetzt(zeitpunkt), soll, zeitpunkt)

    def test_sonntag_montag_und_ganzer_tag(self):
        n = kern(plan([7], "22:00", "02:00", "abgesenkt"))
        self.assertTrue(self.schaltet(n, ms(28, 2), "p1", "standby"))
        self.assertFalse(self.schaltet(n, ms(27, 2), "p1", "standby"))
        self.assertEqual(n._fenster_jetzt(ms(28, 1)), "abgesenkt")
        n = kern(plan([4], "07:00", "07:00"))
        self.assertFalse(self.schaltet(n, ms(24, 7), "p1", "standby"))
        self.assertTrue(self.schaltet(n, ms(25, 7), "p1", "standby"))
        self.assertEqual(n._fenster_jetzt(ms(24, 19)), "bereit")

    def test_bereit_um(self):
        n = kern(plan([5], "00:10", "06:00", art="bereit_um"))
        self.assertTrue(self.schaltet(n, ms(24, 23, 32), "p1", "ein"))
        self.assertEqual(n._fenster_jetzt(ms(24, 23, 50)), "bereit")
        n = kern(plan([4], "18:00", "17:30", art="bereit_um"))
        self.assertTrue(self.schaltet(n, ms(25, 17, 30), "p1", "standby"))
        self.assertFalse(self.schaltet(n, ms(24, 17, 30), "p1", "standby"))

    def test_sommerzeit(self):
        for jahr, monat, sa, stunden in ((2027, 3, 27, 5), (2026, 10, 24, 7)):
            n = kern(plan([6], "22:00", "04:00"))
            ein = ms(sa, 22, monat=monat, jahr=jahr)
            aus = ein + stunden * 3600000
            self.assertEqual(aus, ms(sa + 1, 4, monat=monat, jahr=jahr))
            self.naechster(n, ein + 60000, aus, "standby")
            self.assertTrue(self.schaltet(n, aus, "p1", "standby"))
            self.assertEqual((n._fenster_jetzt(aus - 60000), n._fenster_jetzt(aus)), ("bereit", None))

    def test_beruehrende_plaene(self):
        n = kern(plan([4], "18:00", "01:00"), plan([5], "00:30", "08:00"))
        self.assertTrue(self.schaltet(n, ms(25, 0, 30), "p2", "ein"))
        self.assertFalse(self.schaltet(n, ms(25, 1), "p1", "standby"))
        self.naechster(n, ms(25, 0, 45), ms(25, 8), "standby")
        self.assertEqual(n._fenster_jetzt(ms(25, 1)), "bereit")
        self.assertTrue(self.schaltet(n, ms(25, 8), "p2", "standby"))
        n.plaene["plaene"].append(dict(plan([5], "01:00", modus="aus"), id="p3", aktiv=True))
        self.assertTrue(self.schaltet(n, ms(25, 1), "p3", "standby"))
        n = kern(plan([4], "07:00", "10:00"), plan([4], "09:00", "12:00"))   # am selben Tag wie bisher
        self.assertTrue(self.schaltet(n, ms(24, 10), "p1", "standby"))

    def test_volle_liste(self):
        n = kern(*[plan(ALLE, "12:00", "13:00") for _ in range(15)], plan(ALLE, "00:10", "00:05", art="bereit_um"))
        self.assertTrue(self.schaltet(n, ms(24, 23, 32), "p16", "ein"))
        n = kern(*[plan(ALLE, "12:00", "13:00") for _ in range(15)], plan(ALLE, "06:00", "05:00"))
        n.plaene["abwesend_bis"] = "2026-12-31T05:30:00+01:00"
        self.naechster(n, ms(24, 0), ms(31, 6), "ein")


if __name__ == "__main__":
    unittest.main()
