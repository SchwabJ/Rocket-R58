"""Aussehen der Oberflächen: anzeige.aussehen für DWIN und Display D, web.aussehen für die App.

Beide sind Regeln wie die anderen: lesen und schreiben über /api/v1/regeln, ungültige Werte mit 400 und felder,
in N gespeichert (über einen Neustart erhalten) und als Journal-Ereignis „regeln“ gemeldet, damit Display D sofort
nachlädt.
"""
import json
import tempfile
import unittest
from pathlib import Path

import hilfe
from kern import N

START = 1796805720000
REGELN = ("anzeige.aussehen", "web.aussehen")
STANDARD = {"anzeige.aussehen": "A", "web.aussehen": "B"}   # Werkswerte: Display Klar, App Crema


def kern(einstellungen=None) -> N:
    return N(hilfe.demo(), hilfe.demo(), "3", einstellungen, 1.0, None, START, 58)


class Aussehen(unittest.TestCase):
    def test_protokoll(self):
        for v in (hilfe.echt(), hilfe.demo()):
            for rid in REGELN:
                r = v.regel[rid]
                self.assertEqual((r["standard"], r["werte"]), (STANDARD[rid], ["A", "B", "C"]), rid)
                self.assertFalse(r.get("nur_lesen"), rid)
        self.assertEqual(hilfe.echt().regel["anzeige.aussehen"]["label"], "Aussehen am Display")
        self.assertEqual(hilfe.echt().regel["web.aussehen"]["label"], "Aussehen der App")

    def test_lesen_standard(self):
        st, r = kern().api("GET", "/api/v1/regeln", {}, None, "web")
        self.assertEqual(st, 200)
        self.assertEqual((r["anzeige.aussehen"], r["web.aussehen"]), ("A", "B"))

    def test_schreiben_getrennt(self):
        n = kern()
        st, r = n.api("PUT", "/api/v1/regeln", {}, {"anzeige.aussehen": "C"}, "web")
        self.assertEqual((st, r["anzeige.aussehen"], r["web.aussehen"]), (200, "C", "B"))
        st, r = n.api("PUT", "/api/v1/regeln", {}, {"web.aussehen": "A"}, "web")
        self.assertEqual((st, r["anzeige.aussehen"], r["web.aussehen"]), (200, "C", "A"))
        # über die Display-Leitung (Quelle lokal) liest Display D dieselben Werte
        st, r = n.api("GET", "/api/v1/regeln", {}, None, "lokal")
        self.assertEqual((st, r["anzeige.aussehen"], r["web.aussehen"]), (200, "C", "A"))
        self.assertIn("Regeln geändert: web.aussehen", [j["text"] for j in n.journal_liste if j["art"] == "regeln"])

    def test_ungueltig_400_mit_feldern(self):
        n = kern()
        for rid in REGELN:
            for falsch in ("D", "b", "", 1, None, True, ["A"]):
                st, r = n.api("PUT", "/api/v1/regeln", {}, {rid: falsch}, "web")
                self.assertEqual((st, r["code"]), (400, "ungueltig"), (rid, falsch))
                self.assertIn(rid, r["felder"], (rid, falsch))
                self.assertEqual(r["felder"][rid], "erlaubt: A, B, C")
        # ein ungültiger Wert verwirft die ganze Anfrage, auch den gültigen daneben
        st, r = n.api("PUT", "/api/v1/regeln", {}, {"anzeige.aussehen": "C", "web.aussehen": "X"}, "web")
        self.assertEqual((st, list(r["felder"])), (400, ["web.aussehen"]))
        self.assertEqual((n.regeln["anzeige.aussehen"], n.regeln["web.aussehen"]), ("A", "B"))

    def test_ueber_neustart_erhalten(self):
        with tempfile.TemporaryDirectory() as tmp:
            pfad = Path(tmp) / "einstellungen.json"
            n = kern(pfad)
            n.api("PUT", "/api/v1/regeln", {}, {"anzeige.aussehen": "C", "web.aussehen": "A"}, "web")
            self.assertEqual(json.loads(pfad.read_text(encoding="utf-8"))["regeln"]["web.aussehen"], "A")
            n2 = kern(pfad)
            self.assertEqual((n2.regeln["anzeige.aussehen"], n2.regeln["web.aussehen"]), ("C", "A"))


if __name__ == "__main__":
    unittest.main()


class DisplayLeitungRegeln(unittest.TestCase):
    """Display D schreibt anzeige.aussehen mit der Nachricht „regeln“ (docs/schnittstellen.md §5)."""

    def verbindung(self, n):
        import threading
        from displayleitung import Verbindung
        v = Verbindung(n, None, threading.Event())
        v.hallo_ok = True
        v.gesendet = []
        v.senden = v.gesendet.append
        return v

    def test_aussehen_schreiben(self):
        n = kern()
        v = self.verbindung(n)
        v._nachricht({"typ": "regeln", "id": 5, "regeln": {"anzeige.aussehen": "C"}})
        a = v.gesendet[-1]
        self.assertEqual((a["typ"], a["id"], a["status"], a["daten"]["anzeige.aussehen"]), ("antwort", 5, 200, "C"))
        self.assertEqual(n.regeln["anzeige.aussehen"], "C")
        self.assertIn("Regeln geändert: anzeige.aussehen", [j["text"] for j in n.journal_liste if j["art"] == "regeln"])

    def test_nur_eigenes_aussehen(self):
        n = kern()
        v = self.verbindung(n)
        v._nachricht({"typ": "regeln", "id": 6, "regeln": {"web.aussehen": "C"}})
        self.assertEqual(v.gesendet[-1]["status"], 403)
        v._nachricht({"typ": "regeln", "id": 7, "regeln": {"anzeige.aussehen": "B", "shot.ziel_von_s": 20}})
        self.assertEqual(v.gesendet[-1]["status"], 403)
        v._nachricht({"typ": "regeln", "id": 8, "regeln": "B"})
        self.assertEqual(v.gesendet[-1]["status"], 400)
        v._nachricht({"typ": "regeln", "id": 9, "regeln": {"anzeige.aussehen": "X"}})
        self.assertEqual(v.gesendet[-1]["status"], 400)
        self.assertEqual((n.regeln["anzeige.aussehen"], n.regeln["web.aussehen"]), ("A", "B"))
