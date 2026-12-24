"""Dekodierer (vertragsgetrieben, generisch) und Rundreise Kodierer → Dekodierer."""
from __future__ import annotations

import random
import unittest

import hilfe
from kodec import Dekodierer, Kodierer, Rohabbild, typ_wert, umrechnen, zurueckrechnen
from modell import Modell
from vertrag import VERWERTBAR

MS = 1_796_000_000_000
# Ein Normaltakt (VP 1010–101E)
ECHT_1010 = [0x0000, 0x03FD, 0x03FD, 0xC8E1, 0x007C, 0x0000, 0x0000, 0x0001, 0x0002,
             0x007D, 0x0074, 0x006B, 0x0070, 0x001A, 0x03E8]


def dekodieren(v, roh, extern=None, logik=None, ms=MS):
    dek = Dekodierer(v)
    mess = dek.messwerte(roh, extern or {})
    return dek.zusammensetzen(mess, logik or {}, ms), dek.eingang(mess)


class DekodiererEcht(unittest.TestCase):
    def setUp(self):
        self.v = hilfe.echt()
        self.roh = Rohabbild()
        self.roh.schreiben(0x1010, ECHT_1010, MS)
        self.werte, self.eingang = dekodieren(self.v, self.roh)

    def test_reihenfolge_wie_im_vertrag(self):
        self.assertEqual(list(self.werte), [w["id"] for w in self.v.werte])

    def test_temperaturen_minus1000(self):
        self.assertEqual(self.werte["kessel.kaffee.ist"]["wert"], 21.0)
        self.assertEqual(self.werte["kessel.dampf.ist"]["wert"], 21.0)
        self.assertEqual(self.werte["kessel.kaffee.ist"]["ms"], MS)

    def test_direkte_werte(self):
        self.assertEqual(self.werte["fehler.nummer"]["wert"], 0)
        self.assertEqual(self.werte["maschine.wochentag"]["wert"], 2)

    def test_nie_empfangen_ist_null(self):
        e = self.werte["kessel.kaffee.soll"]          # VP 1103 kam nicht
        self.assertIsNone(e["wert"])
        self.assertIsNone(e["ms"])

    def test_statusregeln(self):
        for w in self.v.werte:
            e = self.werte[w["id"]]
            if w["status"] in ("offen", "geplant", "ignorieren"):
                self.assertIsNone(e["wert"], w["id"])
                self.assertIsNone(e["ms"], w["id"])
            if w["status"] == "hypothese":
                self.assertIsNone(e["wert"], w["id"])
                self.assertIn("roh", e, w["id"])

    def test_shot_timer_belegt(self):
        # VP 101E = 1000 + s, vorher Hypothese
        e = self.werte["bezug.dauer_s"]
        self.assertEqual(e["status"], "belegt")
        self.assertEqual(e["wert"], 0)                 # 0x03E8 − 1000

    def test_eingang_der_logik_nur_verwertbar(self):
        for wid, wert in self.eingang.items():
            if self.v.status_von(wid) not in VERWERTBAR:
                self.assertIsNone(wert, wid)

    def test_heizt_ohne_quelle_bleibt_null(self):
        self.assertIsNone(self.werte["kessel.dampf.heizt"]["wert"])


class DekodiererGenerisch(unittest.TestCase):
    """bit / gleich / ungleich / abbildung / Umrechnung ohne Sonderfälle je ID."""

    def setUp(self):
        werte = [
            {"id": "t.bit0", "typ": "bool", "status": "belegt", "quelle": {"vp": 0x2000, "bit": 0}},
            {"id": "t.bit3", "typ": "bool", "status": "belegt", "quelle": {"vp": 0x2000, "bit": 3}},
            {"id": "t.gleich", "typ": "bool", "status": "wahrscheinlich", "quelle": {"vp": 0x2001, "gleich": 7}},
            {"id": "t.ungleich", "typ": "bool", "status": "wahrscheinlich", "quelle": {"vp": 0x2002, "ungleich": 1000}},
            {"id": "t.abb", "typ": "enum", "status": "belegt", "quelle": {"vp": 0x2003, "abbildung": {"1": "C", "2": "F"}}},
            {"id": "t.temp", "typ": "float", "status": "belegt", "quelle": {"vp": 0x2004}},
            {"id": "t.jahr", "typ": "int", "status": "belegt", "quelle": {"vp": 0x2005}},
            {"id": "t.offen", "typ": "int", "status": "offen", "quelle": {"vp": 0x2006}},
            {"id": "t.geplant", "typ": "bool", "status": "geplant", "quelle": {"vp": 0x2006, "bit": 0}},
        ]
        vps = [{"adr": 0x2000 + i, "wort": 1, "umrechnung": u} for i, u in
               enumerate(["direkt", "direkt", "minus1000", "direkt", "minus1000", "jahr2000", "direkt"])]
        self.v = hilfe.mini_vertrag(werte, vps)

    def wert(self, adr_worte):
        roh = Rohabbild()
        for adr, w in adr_worte.items():
            roh.schreiben(adr, [w], MS)
        w, _ = dekodieren(self.v, roh)
        return {k: e["wert"] for k, e in w.items()}

    def test_bits_auf_dem_rohwort(self):
        w = self.wert({0x2000: 0b1001})
        self.assertIs(w["t.bit0"], True)
        self.assertIs(w["t.bit3"], True)
        w = self.wert({0x2000: 0b0110})
        self.assertIs(w["t.bit0"], False)
        self.assertIs(w["t.bit3"], False)

    def test_gleich_und_ungleich_auf_dem_rohwort(self):
        w = self.wert({0x2001: 7, 0x2002: 1000})
        self.assertIs(w["t.gleich"], True)
        self.assertIs(w["t.ungleich"], False)       # 1000 ist Ruhe, trotz Umrechnung minus1000
        w = self.wert({0x2001: 8, 0x2002: 1027})
        self.assertIs(w["t.gleich"], False)
        self.assertIs(w["t.ungleich"], True)

    def test_abbildung_mit_text_schluesseln(self):
        self.assertEqual(self.wert({0x2003: 2})["t.abb"], "F")
        self.assertIsNone(self.wert({0x2003: 9})["t.abb"])

    def test_umrechnungen(self):
        w = self.wert({0x2004: 1093, 0x2005: 26})
        self.assertEqual(w["t.temp"], 93.0)
        self.assertEqual(w["t.jahr"], 2026)

    def test_offen_und_geplant_null(self):
        w = self.wert({0x2006: 1})
        self.assertIsNone(w["t.offen"])
        self.assertIsNone(w["t.geplant"])

    def test_umrechnen_hin_und_zurueck(self):
        for um, v in (("minus1000", 96.0), ("minus100", 19), ("jahr2000", 2026), ("direkt", 5)):
            self.assertEqual(umrechnen(um, zurueckrechnen(um, v)), v, um)
        self.assertIsNone(umrechnen("ignorieren", 0x1234))


class Rundreise(unittest.TestCase):
    """Modell-Wahrheit → Kodierer (Demo-Vertrag) → Rohabbild → Dekodierer (Demo-Vertrag) = Wahrheit."""

    def pruefen(self, m: Modell, ms: int):
        v = hilfe.demo()
        kod = Kodierer(v)
        wahr = m.wahrheit(ms)
        bild = kod.kodieren(wahr, m.basis_vps(ms, "ok"))
        roh = Rohabbild()
        for adr, w in bild.items():
            roh.schreiben(adr, [w], ms)
        mess = Dekodierer(v).messwerte(roh, m.extern(ms))
        geprueft = 0
        for w in v.werte:
            q = w.get("quelle") or {}
            if "vp" not in q or w["status"] not in VERWERTBAR:
                continue
            soll = typ_wert(w["typ"], wahr[w["id"]])
            ist = mess[w["id"]][0]
            if isinstance(soll, float):
                self.assertAlmostEqual(ist, soll, places=3, msg=w["id"])
            else:
                self.assertEqual(ist, soll, w["id"])
            geprueft += 1
        self.assertGreaterEqual(geprueft, 15)

    def test_alle_szenarien(self):
        for name in ("aufheizen", "bereit", "bezug", "fehler", "standby"):
            with self.subTest(szenario=name):
                m = Modell(MS, random.Random(1))
                m.szenario(name, MS)
                self.pruefen(m, MS + 4200)          # bei „bezug“ läuft der Shot seit 4,2 s

    def test_eco_und_dampfkessel_aus(self):
        m = Modell(MS, random.Random(2))
        m.szenario("bereit", MS)
        m.eco = True
        self.pruefen(m, MS)
        m.eco = False
        m.dampf_schalter = False
        m.heiz_k = True
        self.pruefen(m, MS)

    def test_kodierer_schreibt_flags_auf_das_wort(self):
        v = hilfe.demo()
        bild = Kodierer(v).kodieren({"maschine.standby": True, "eco.an": True, "kessel.dampf.an": False},
                                    {0x1010: 0})
        self.assertEqual(bild[0x1010] & 0b111, 0b011)
        bild = Kodierer(v).kodieren({"bezug.laeuft": True, "bezug.dauer_s": None}, {0x101E: 1000})
        self.assertNotEqual(bild[0x101E], 1000)     # ungleich 1000 → muss ≠ 1000 werden


if __name__ == "__main__":
    unittest.main()
