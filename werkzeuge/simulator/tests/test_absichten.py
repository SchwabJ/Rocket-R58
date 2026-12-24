"""Verfügbarkeit in der Reihenfolge aus §7 und Lebenslauf einer Absicht (nie optimistisch)."""
from __future__ import annotations

import unittest

import hilfe
from absichten import Absichten, verfuegbarkeit, wert_pruefen


def verf(v, art, quelle="web", stufe="5", zustand="bereit", sperre=False, regeln=None, werte=None):
    r = v.regel_standard()
    r.update(regeln or {})
    return verfuegbarkeit(v, art, quelle, stufe, zustand, sperre, r, werte or {})


class Reihenfolge(unittest.TestCase):
    def setUp(self):
        self.demo = hilfe.demo()
        self.echt = hilfe.echt()

    def test_unbekannte_absicht(self):
        self.assertEqual(verf(self.demo, "kaffee_kochen"), (False, "unbekannte Absicht"))

    def test_1_quelle(self):
        self.assertEqual(verf(self.demo, "freigabe", quelle="web"), (False, "nur am Gerät"))
        self.assertEqual(verf(self.demo, "eco", quelle="homekit"), (False, "nicht für diese Quelle"))

    def test_2_stufe_sperrt_nicht(self):
        # Keine Stufen-Sperre mehr: vollständiger Weg reicht, auch in Stufe 1a.
        self.assertEqual(verf(self.demo, "eco", stufe="1a"), (True, None))
        self.assertEqual(verf(self.demo, "soll_kaffee", stufe="1a", werte={}), (True, None))
        self.assertEqual(verf(self.echt, "standby", quelle="lokal", stufe="1a"), (True, None))
        # Fehlt der Weg, bleibt die Absicht gesperrt, mit dem Weg als Grund (nie „Stufe“).
        ok, grund = verf(self.echt, "uhr_stellen", quelle="web", stufe="1a")
        self.assertFalse(ok)
        self.assertTrue(grund.startswith("Weg noch unbekannt: "), grund)

    def test_3_weg(self):
        ok, grund = verf(self.echt, "uhr_stellen", quelle="web")
        self.assertFalse(ok)
        self.assertTrue(grund.startswith("Weg noch unbekannt: "), grund)
        self.assertEqual(verf(self.echt, "freigabe", quelle="lokal"), (False, "kommt mit der Box"))

    def test_4_sperre(self):
        self.assertEqual(verf(self.demo, "eco", sperre=True), (False, "gesperrt"))
        self.assertEqual(verf(self.demo, "sperre", sperre=True), (True, None))

    def test_5_zustand(self):
        self.assertEqual(verf(self.demo, "eco", zustand="aus"), (False, "Maschine aus"))
        self.assertEqual(verf(self.demo, "eco", zustand="fehler"), (False, "Fehler aktiv"))
        self.assertEqual(verf(self.demo, "ein", quelle="lokal", zustand="bereit"), (False, "läuft schon"))
        self.assertEqual(verf(self.demo, "ein", quelle="lokal", zustand="aus"), (True, None))

    def test_5_gilt_nicht_fuer_interne(self):
        self.assertEqual(verf(self.demo, "abwesend_bis", zustand="aus"), (True, None))
        self.assertEqual(verf(self.demo, "zeitplan_aktiv", zustand="fehler"), (True, None))

    def test_6_fern_ein(self):
        # Standard „frei“: Ein aus der Ferne ohne Freigabe am Gerät
        self.assertEqual(verf(self.demo, "ein", zustand="standby"), (True, None))
        self.assertEqual(verf(self.demo, "ein", zustand="standby", regeln={"fern_ein.modus": "frei"}), (True, None))
        # Sperre und Fehler halten Fern-Ein weiter auf
        self.assertEqual(verf(self.demo, "ein", zustand="standby", sperre=True), (False, "gesperrt"))
        self.assertEqual(verf(self.demo, "ein", zustand="fehler"), (False, "Fehler aktiv"))
        # Unbekannter Modus sperrt (Tippfehler im Vertrag schaltet nie frei)
        self.assertEqual(verf(self.demo, "ein", zustand="standby", regeln={"fern_ein.modus": "offen"}),
                         (False, "Fern-Ein abgeschaltet"))
        ok, grund = verf(self.demo, "ein", zustand="standby", regeln={"fern_ein.modus": "A"})
        self.assertEqual(grund, "Fern-Ein nicht freigegeben (am Gerät freigeben)")
        ok, grund = verf(self.demo, "ein", zustand="standby", regeln={"fern_ein.modus": "A"},
                         werte={"box.freigabe": {"wert": "scharf"}})
        self.assertTrue(ok)
        self.assertEqual(verf(self.demo, "ein", zustand="standby", regeln={"fern_ein.modus": "C"}),
                         (False, "Fern-Ein abgeschaltet"))
        self.assertEqual(verf(self.demo, "ein", quelle="lokal", zustand="standby"), (True, None))
        # Die Freigabe am Gerät braucht es nur im Modus A
        self.assertEqual(verf(self.demo, "freigabe", quelle="lokal"), (False, "nicht nötig: Fern-Ein ist frei"))
        self.assertEqual(verf(self.demo, "freigabe", quelle="lokal", regeln={"fern_ein.modus": "A"}), (True, None))

    def test_fern_ein_ueber_matter(self):
        # Matter gilt wie jede Quelle außer „lokal“ als Fern-Ein und kann die Sperre nicht umgehen.
        self.assertEqual(verf(self.demo, "ein", quelle="matter", zustand="standby"), (True, None))
        self.assertEqual(verf(self.demo, "ein", quelle="matter", zustand="standby", sperre=True), (False, "gesperrt"))
        self.assertEqual(verf(self.demo, "ein", quelle="matter", zustand="standby", regeln={"fern_ein.modus": "A"}),
                         (False, "Fern-Ein nicht freigegeben (am Gerät freigeben)"))
        # „system“ ist für Einschalten keine erlaubte Quelle: schon Schritt 1 (Quelle) lehnt ab.
        self.assertEqual(verf(self.demo, "ein", quelle="system", zustand="standby"),
                         (False, "nicht für diese Quelle"))
        # Unter Modus A und am Gerät freigegeben („scharf“) geht Matter-Ein durch.
        self.assertEqual(verf(self.demo, "ein", quelle="matter", zustand="standby", regeln={"fern_ein.modus": "A"},
                              werte={"box.freigabe": {"wert": "scharf"}}), (True, None))

    def test_frueherer_schritt_gewinnt(self):
        # Weg fehlt UND gesperrt UND Maschine aus → der Weg-Grund kommt zuerst
        ok, grund = verf(self.echt, "uhr_stellen", quelle="web", sperre=True, zustand="aus")
        self.assertTrue(grund.startswith("Weg noch unbekannt: "), grund)
        # Gesperrt UND Maschine aus → Sperre vor Zustand (Stufe spielt keine Rolle)
        self.assertEqual(verf(self.demo, "eco", stufe="1a", sperre=True, zustand="aus"), (False, "gesperrt"))
        # Quelle falsch UND Weg fehlt → Quelle zuerst
        self.assertEqual(verf(self.echt, "uhr_stellen", quelle="homekit", stufe="1a"), (False, "nicht für diese Quelle"))

    def test_wert_pruefen(self):
        a = self.demo.absicht["soll_kaffee"]
        self.assertIsNone(wert_pruefen(a, 95))
        self.assertIsNotNone(wert_pruefen(a, 300))
        self.assertIsNotNone(wert_pruefen(self.demo.absicht["eco"], "ja"))


class Lebenslauf(unittest.TestCase):
    def setUp(self):
        self.journal, self.meldungen, self.ausgefuehrt = [], [], []
        self.abs = Absichten(hilfe.demo(), lambda art, text, daten=None: self.journal.append(text),
                             lambda e: self.meldungen.append((e["id"], e["zustand"], e["grund"])))

    def test_erledigt_nur_durch_beobachtung(self):
        e = self.abs.neu(0, "eco", True, "web", self.ausgefuehrt.append)
        self.assertEqual(e["zustand"], "ausstehend")
        self.abs.pruefen(1000, {"eco.einstellung": {"wert": False}})
        self.assertEqual(e["zustand"], "ausstehend")
        self.abs.pruefen(1500, {"eco.einstellung": {"wert": True}})
        self.assertEqual(e["zustand"], "erledigt")
        self.assertEqual(len(self.ausgefuehrt), 1)

    def test_frist_10_s_und_30_s_fuer_ein(self):
        e = self.abs.neu(0, "dampfkessel", False, "web", self.ausgefuehrt.append)
        self.abs.pruefen(10000, {})
        self.assertEqual(e["zustand"], "ausstehend")
        self.abs.pruefen(10001, {})
        self.assertEqual((e["zustand"], e["grund"]), ("gescheitert", "keine Bestätigung von der Maschine in 10 s"))
        e = self.abs.neu(0, "ein", None, "lokal", self.ausgefuehrt.append)
        self.assertEqual(e["frist_ms"], 30000)

    def test_ersetzt(self):
        a = self.abs.neu(0, "soll_kaffee", 95, "web", self.ausgefuehrt.append)
        b = self.abs.neu(500, "soll_kaffee", 94, "web", self.ausgefuehrt.append)
        self.assertEqual((a["zustand"], a["grund"]), ("gescheitert", "ersetzt"))
        self.assertEqual(b["zustand"], "ausstehend")

    def test_intern_sofort_erledigt(self):
        e = self.abs.neu(0, "zeitplan_aktiv", False, "web", self.ausgefuehrt.append)
        self.assertEqual(e["zustand"], "erledigt")

    def test_laufend_60_s_sichtbar(self):
        e = self.abs.neu(0, "eco", True, "web", self.ausgefuehrt.append)
        self.abs.pruefen(11000, {})
        self.assertEqual([x["zustand"] for x in self.abs.laufend(30000)], ["gescheitert"])
        self.abs.pruefen(80000, {})
        self.assertEqual(self.abs.laufend(80000), [])
        self.assertEqual(self.abs.finden(e["id"])["zustand"], "gescheitert")


if __name__ == "__main__":
    unittest.main()
