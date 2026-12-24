"""N-Logik (§6): Bezugsklassen, Reinigungserkennung, Bereitschaft, Uhr, Energie-Schätzung."""
from __future__ import annotations

import unittest
from datetime import datetime

import hilfe
from n_logik import NLogik, klasse_von, noch_filter

T0 = int(datetime(2026, 12, 7, 6, 0, 0).timestamp() * 1000)


# Zielfenster und Dosis sind ab Werk nicht gesetzt (null). Für die Tests der Bewertung feste Testwerte, kein Beleg.
TEST_SHOT = {"shot.ziel_von_s": 25, "shot.ziel_bis_s": 30, "shot.warn_ab_s": 35, "shot.dosis_doppelt_g": 18}


def regeln():
    return dict(hilfe.demo().regel_standard(), **TEST_SHOT)


def eingang(tk=96.0, td=124.0, laeuft=False, dauer=0.0, fehler=0, **extra):
    e = {"kessel.kaffee.ist": tk, "kessel.dampf.ist": td, "kessel.kaffee.soll": 96, "kessel.dampf.soll": 124,
         "kessel.dampf.an": True, "bezug.laeuft": laeuft, "bezug.dauer_s": dauer, "fehler.nummer": fehler,
         "maschine.standby": False, "eco.an": False}
    e.update(extra)
    return e


class Bezugsklassen(unittest.TestCase):
    def test_klassen_an_den_grenzen(self):
        r = regeln()
        g, s, b = r["bezugsklassen.geste_bis_s"], r["bezugsklassen.spuelen_bis_s"], r["bezugsklassen.bezug_bis_s"]
        self.assertEqual(klasse_von(g - 0.1, r), "geste")
        self.assertEqual(klasse_von(g, r), "spuelen")
        self.assertEqual(klasse_von(s - 0.1, r), "spuelen")
        self.assertEqual(klasse_von(s, r), "bezug")
        self.assertEqual(klasse_von(b, r), "bezug")
        self.assertEqual(klasse_von(b + 0.1, r), "wasser")

    def test_bewertung(self):
        r = regeln()
        self.assertEqual(NLogik().bewertung(0, 20, r), "kurz")
        self.assertEqual(NLogik().bewertung(0, 27, r), "ziel")
        self.assertEqual(NLogik().bewertung(0, 32, r), "lang")
        self.assertEqual(NLogik().bewertung(0, 40, r), "warnung")

    def test_ohne_zielfenster_keine_bewertung(self):
        r = hilfe.demo().regel_standard()
        self.assertIsNone(r["shot.ziel_von_s"])
        self.assertIsNone(NLogik().bewertung(0, 27, r))


class Bezuege(unittest.TestCase):
    def lauf(self, logik, ms, dauer_s, r):
        """Ein Bezug: dauer_s lang läuft er (VP 101E zählt hoch), danach Ruhe."""
        for s in range(int(dauer_s)):
            logik.schritt(ms + s * 1000, eingang(laeuft=True, dauer=s + 1), {}, "ok", r)
        ende = ms + int(dauer_s) * 1000
        logik.schritt(ende, eingang(laeuft=False, dauer=0), {}, "ok", r)
        return ende

    def test_klassen_und_zaehler(self):
        r, n = regeln(), NLogik(hilfe.demo().fehler)
        n.schritt(T0, eingang(), {}, "ok", r)
        ms = T0 + 1000
        for d in (27, 4, 75):
            ms = self.lauf(n, ms, d, r) + 300000
        klassen = [b["klasse"] for b in n.bezuege]
        self.assertEqual(klassen, ["bezug", "spuelen", "wasser"])
        self.assertEqual(n.bezuege[0]["bewertung"], "ziel")
        tag = n.tage[datetime.fromtimestamp(T0 / 1000).date().isoformat()]
        self.assertEqual((tag["bezuege"], tag["spuelen"], tag["wasser"]), (1, 1, 1))

    def test_reinigung_drei_laeufe_in_drei_minuten(self):
        r, n = regeln(), NLogik(hilfe.demo().fehler)
        n.schritt(T0, eingang(), {}, "ok", r)
        ms = T0 + 1000
        for _ in range(3):
            ms = self.lauf(n, ms, 10, r) + 20000
        self.assertEqual([b["klasse"] for b in n.bezuege], ["reinigung"] * 3)
        tag = n.tage[datetime.fromtimestamp(T0 / 1000).date().isoformat()]
        self.assertEqual((tag["bezuege"], tag["reinigung"]), (0, 3))
        self.assertIsNone(n.bezuege[0]["bewertung"])

    def test_zwei_laeufe_bleiben_bezuege(self):
        r, n = regeln(), NLogik(hilfe.demo().fehler)
        n.schritt(T0, eingang(), {}, "ok", r)
        ms = T0 + 1000
        for _ in range(2):
            ms = self.lauf(n, ms, 10, r) + 20000
        self.assertEqual([b["klasse"] for b in n.bezuege], ["bezug", "bezug"])


class Bereitschaft(unittest.TestCase):
    def rampe(self, n, r, von, bis, start_ms, sekunden, td_von=None, td_bis=None):
        ergebnis = []
        for s in range(sekunden + 1):
            f = s / sekunden
            tk = von + (bis - von) * f
            td = (td_von if td_von is not None else von) + ((td_bis if td_bis is not None else bis) - (td_von if td_von is not None else von)) * f
            ergebnis.append(n.schritt(start_ms + s * 1000, eingang(tk=tk, td=td), {}, "ok", r))
        return ergebnis

    def test_kaltstart_mit_gruppenwartezeit(self):
        r, n = regeln(), NLogik()
        n.schritt(T0, eingang(), {}, "still", r)
        aus = self.rampe(n, r, 21.0, 96.0, T0 + 1000, 1200, 21.0, 124.0)
        self.assertEqual(aus[10]["maschine.zustand"], "aufheizen")
        self.assertEqual(aus[10]["bereitschaft.phase"], "aufheizen")
        self.assertEqual(aus[-1]["bereitschaft.phase"], "gruppe")
        self.assertEqual(aus[-1]["maschine.zustand"], "aufheizen")
        self.assertIsNotNone(aus[-1]["bereitschaft.rest_s"])
        ms = T0 + 1000 + [x["bereitschaft.phase"] for x in aus].index("gruppe") * 1000   # beide Kessel über Z
        warte = int(r["bereitschaft.n_min"]) * 60
        o = n.schritt(ms + (warte - 5) * 1000, eingang(), {}, "ok", r)
        self.assertEqual(o["bereitschaft.phase"], "gruppe")
        o = n.schritt(ms + warte * 1000, eingang(), {}, "ok", r)
        self.assertEqual(o["maschine.zustand"], "bereit")
        self.assertIsNotNone(o["bereitschaft.bereit_seit"])
        self.assertEqual(n.aufheizungen[-1]["art"], "kalt")

    def test_restzeit_folgt_der_temperatur(self):
        """Ohne brauchbare Steigung rechnet die Restzeit mit der üblichen Dauer. Liegt das lange Einschalten zurück, darf
        sie trotzdem nicht auf „gleich bereit“ fallen, solange der Kessel weit unter dem Ziel liegt."""
        r, n = regeln(), NLogik()
        n.schritt(T0, eingang(), {}, "still", r)
        self.rampe(n, r, 21.0, 96.0, T0 + 1000, 1200, 21.0, 124.0)   # erster Kaltstart: übliche Dauer bekannt
        warte = int(r["bereitschaft.n_min"]) * 60
        for s in range(0, warte + 60, 10):
            n.schritt(T0 + 1202000 + s * 1000, eingang(), {}, "ok", r)
        ms = T0 + 4 * 3600 * 1000
        n.schritt(ms, eingang(tk=21.0, td=21.0), {}, "still", r)
        erw = n.erwartet_s("kalt")
        self.assertIsNotNone(erw)
        o = None
        for s in range(0, 3600, 10):   # eine Stunde lang steht der Kaffeekessel bei 45 °C (keine Steigung, unter der Warmstart-Schwelle)
            o = n.schritt(ms + 1000 + s * 1000, eingang(tk=45.0, td=45.0), {}, "ok", r)
        self.assertEqual(o["bereitschaft.phase"], "aufheizen")
        z = 124.0 + float(r["bereitschaft.z_offset_k"])   # der Dampfkessel liegt am weitesten zurück
        anteil = (z - 45.0) / (z - 20.0)
        self.assertGreaterEqual(o["bereitschaft.rest_s"], int(erw * anteil) - 1)
        self.assertGreater(o["bereitschaft.rest_s"], 600)
        self.assertLessEqual(o["bereitschaft.fortschritt"], round(1.0 - anteil, 3))

    def test_restminuten_zappeln_nicht(self):
        """Fallend sofort, steigend erst ab 2 min Abstand, der 30 s lang anliegt; 1 bis 99, aufgerundet."""
        lauf = [(0, 1200, 20), (1000, 1080, 18), (2000, 1021, 18), (3000, 1020, 17), (4000, 1081, 17),   # +2: erst einmal warten
                (33000, 1090, 17), (34000, 1090, 19), (35000, 1150, 19), (90000, 1200, 19),            # +1 bleibt für immer weg
                (100000, 1500, 19), (110000, 1140, 19), (131000, 1500, 19), (160000, 1500, 19), (161000, 1500, 25),
                (170000, 5, 1), (171000, 0, 1), (172000, 99999, 1), (202000, 99999, 99)]
        m = hoch = None
        for ms, rest, soll in lauf:
            m, hoch = noch_filter(m, hoch, rest, ms)
            self.assertEqual(soll, m, (ms, rest))

    def test_restminuten_nur_beim_aufheizen(self):
        r = regeln()
        n = NLogik()
        n.schritt(T0, eingang(), {}, "still", r)
        aus = self.rampe(n, r, 21.0, 96.0, T0 + 1000, 1200, 21.0, 124.0)
        for o in aus:
            noch, rest = o["bereitschaft.noch_min"], o["bereitschaft.rest_s"]
            if o["bereitschaft.phase"] != "aufheizen" or rest is None:
                self.assertIsNone(noch)
            else:
                self.assertTrue(1 <= noch <= 99)
        self.assertTrue(any(o["bereitschaft.noch_min"] for o in aus))

    def bis_gruppe(self, r):
        """Kalt aufheizen bis „gruppe“; gibt Logik und den Beginn des Durchwärmens zurück."""
        n = NLogik()
        n.schritt(T0, eingang(), {}, "still", r)
        aus = self.rampe(n, r, 21.0, 96.0, T0 + 1000, 1200, 21.0, 124.0)
        return n, T0 + 1000 + [x["bereitschaft.phase"] for x in aus].index("gruppe") * 1000

    def test_durchwaermen_haelt_beim_rueckfall_an(self):
        r = regeln()
        n, ab = self.bis_gruppe(r)
        o = n.schritt(ab + 240000, eingang(), {}, "ok", r)
        self.assertEqual((o["bereitschaft.phase"], o["bereitschaft.rest_s"]), ("gruppe", 360))
        o = n.schritt(ab + 241000, eingang(tk=60.0), {}, "ok", r)
        self.assertEqual(o["bereitschaft.phase"], "aufheizen")
        o = n.schritt(ab + 420000, eingang(tk=60.0), {}, "ok", r)   # die kalte Zeit zählt nicht
        o = n.schritt(ab + 421000, eingang(), {}, "ok", r)
        self.assertEqual((o["bereitschaft.phase"], o["bereitschaft.rest_s"]), ("gruppe", 359))
        o = n.schritt(ab + 421000 + 358000, eingang(), {}, "ok", r)
        self.assertEqual(o["bereitschaft.phase"], "gruppe")
        o = n.schritt(ab + 421000 + 359000, eingang(), {}, "ok", r)
        self.assertEqual(o["bereitschaft.phase"], "bereit")

    def test_durchwaermen_neuer_wert_gilt_sofort(self):
        r = regeln()
        n, ab = self.bis_gruppe(r)
        r["bereitschaft.n_min"] = 20
        o = n.schritt(ab + 240000, eingang(), {}, "ok", r)
        self.assertEqual((o["bereitschaft.phase"], o["bereitschaft.rest_s"]), ("gruppe", 960))
        bis = datetime.fromisoformat(o["bereitschaft.bereit_um"]).timestamp() * 1000
        self.assertLessEqual(abs(bis - (ab + 240000 + 960000)), 30000)
        r["bereitschaft.n_min"] = 3
        o = n.schritt(ab + 241000, eingang(), {}, "ok", r)
        self.assertEqual((o["bereitschaft.phase"], o["bereitschaft.rest_s"]), ("bereit", 0))

    def test_ohne_durchwaermen_sofort_bereit(self):
        r = regeln()
        r["bereitschaft.n_min"] = 0
        n = NLogik()
        n.schritt(T0, eingang(), {}, "still", r)
        aus = self.rampe(n, r, 21.0, 96.0, T0 + 1000, 1200, 21.0, 124.0)
        self.assertNotIn("gruppe", [x["bereitschaft.phase"] for x in aus])
        self.assertEqual(aus[-1]["bereitschaft.phase"], "bereit")

    def test_warmstart_ohne_wartezeit(self):
        r, n = regeln(), NLogik()
        n.schritt(T0, eingang(tk=70, td=80), {}, "still", r)
        aus = self.rampe(n, r, 70.0, 96.0, T0 + 1000, 300, 80.0, 124.0)
        self.assertEqual(aus[-1]["maschine.zustand"], "bereit")
        self.assertEqual(n.aufheizungen[-1]["art"], "warm")

    def test_rueckfall_und_schutz_nach_bezug(self):
        r, n = regeln(), NLogik()
        n.schritt(T0, eingang(tk=70, td=80), {}, "still", r)
        self.rampe(n, r, 70.0, 96.0, T0 + 1000, 300, 80.0, 124.0)
        ms = T0 + 400000
        # 2 K unter Z: bleibt bereit
        self.assertEqual(n.schritt(ms, eingang(tk=93.0), {}, "ok", r)["maschine.zustand"], "bereit")
        # mehr als Z − 3 K ohne Bezug: Rückfall
        o = n.schritt(ms + 1000, eingang(tk=91.0), {}, "ok", r)
        self.assertEqual(o["bereitschaft.phase"], "aufheizen")
        # zurück über Z: sofort bereit (nach Rückfall keine Gruppenwartezeit)
        o = n.schritt(ms + 60000, eingang(tk=96.0), {}, "ok", r)
        self.assertEqual(o["maschine.zustand"], "bereit")
        # Während und bis 2 min nach einem Bezug zählt der Temperatureinbruch nicht
        n.schritt(ms + 61000, eingang(tk=93.0, laeuft=True, dauer=1), {}, "ok", r)
        o = n.schritt(ms + 90000, eingang(tk=88.0, laeuft=False, dauer=0), {}, "ok", r)
        self.assertEqual(o["bereitschaft.phase"], "bereit")

    def test_grundzustaende(self):
        r, n = regeln(), NLogik(hilfe.demo().fehler)
        self.assertEqual(n.schritt(T0, eingang(), {}, "still", r)["maschine.zustand"], "aus")
        self.assertEqual(n.schritt(T0 + 1000, eingang(), {}, "start", r)["maschine.zustand"], "start")
        o = n.schritt(T0 + 2000, eingang(fehler=1), {}, "ok", r)
        self.assertEqual(o["maschine.zustand"], "fehler")
        self.assertEqual(o["fehler.text"], "Kessel füllt nicht")
        self.assertEqual(n.schritt(T0 + 3000, eingang(**{"maschine.standby": True}), {}, "ok", r)["maschine.zustand"], "standby")
        self.assertEqual(n.schritt(T0 + 4000, eingang(**{"eco.an": True}), {}, "ok", r)["maschine.zustand"], "eco")


class UhrUndEnergie(unittest.TestCase):
    def test_uhr_55_min_vor(self):
        r, n = regeln(), NLogik()
        jetzt = datetime(2026, 12, 7, 15, 31, 1)
        roh = {0x1019: 26 + 100, 0x101A: 16 + 100, 0x101B: 107, 0x101C: 112, 0x101D: 26}
        o = n.schritt(int(jetzt.timestamp() * 1000), eingang(), roh, "ok", r)
        self.assertEqual(o["maschine.uhr"], "2026-12-07T16:26:00")
        self.assertEqual(o["maschine.uhr_abweichung_s"], 3300)
        self.assertIn("uhr", n.meldungen)

    def test_energie_aus_heizt_geschaetzt(self):
        r, n = regeln(), NLogik()
        n.schritt(T0, eingang(**{"kessel.kaffee.heizt": True, "kessel.dampf.heizt": False}), {}, "ok", r)
        n.schritt(T0 + 3600 * 1000 // 10, eingang(**{"kessel.kaffee.heizt": True, "kessel.dampf.heizt": False}), {}, "ok", r)
        self.assertEqual(n.leistung_herkunft, "geschaetzt")
        self.assertEqual(n.leistung_w, 1200.0)

    def test_ohne_heizt_keine_leistung(self):
        r, n = regeln(), NLogik()
        n.schritt(T0, eingang(), {}, "ok", r)
        self.assertIsNone(n.leistung_w)


if __name__ == "__main__":
    unittest.main()
