"""Automationen (docs/schnittstellen.md §11): Wartungs-Erinnerungen, Standby in Stufen,
sicherer Modus (früher Boot-Schutz). Reine Referenzlogik (wartung.py, leerlauf.py, bootschutz.py), §7 Schritt 3a und der Einbau
in den Kern (Werte, Meldungen, API, Persistenz)."""
from __future__ import annotations

import json
import tempfile
import unittest
from datetime import date, datetime, timedelta
from pathlib import Path

import hilfe
import absichten as ab
from bootschutz import Bootschutz
from kern import N
from leerlauf import Leerlauf
from wartung import Wartung, monate_addieren

START = int(datetime(2026, 12, 8, 10, 0).timestamp() * 1000)   # Di 10:00, Ortszeit
MIN = 60000
REGELN = {"leerlauf.absenken_nach_min": 20, "leerlauf.standby_nach_min": 60,
          "leerlauf.abgesenkt_kaffee_c": 90, "leerlauf.abgesenkt_dampf_c": 117}


def kern(stufe="3", demo=True, einstellungen=None, start=START) -> N:
    n = N(hilfe.demo() if demo else hilfe.echt(), hilfe.demo(), stufe, einstellungen, 1.0, None, start, 58)
    n.vorlauf(0)
    n.tick(0.25)
    return n


def ticken_bis(n: N, bedingung, schritte=400) -> bool:
    for _ in range(schritte):
        if bedingung():
            return True
        n.tick(0.25)
    return bedingung()


def wert(n: N, wid: str):
    return n.werte[wid]["wert"]


def bereit_machen(n: N) -> None:
    """Szenario bereit; die N-Logik meldet „bereit“ erst nach der Wartezeit der Gruppe (Zeitraffer)."""
    n.api("POST", "/api/v1/sim", {}, {"aktion": "szenario", "name": "bereit"}, "web")
    f, n.faktor = n.faktor, 20.0
    assert ticken_bis(n, lambda: wert(n, "maschine.zustand") == "bereit")
    n.faktor = f


# ===================================================================== Wartung (rein)
class WartungRein(unittest.TestCase):
    DEFS = hilfe.demo().daten["wartung"]
    R = {"wartung.rueckspuelen_bezuege": 50, "wartung.filter_monate": 6, "wartung.entkalken_monate": 12}

    def test_vertrag_drei_eintraege(self):
        self.assertEqual([d["art"] for d in self.DEFS], ["rueckspuelen", "filter", "entkalken"])
        self.assertEqual(hilfe.echt().absicht["wartung_erledigt"]["werte"], ["rueckspuelen", "filter", "entkalken"])

    def test_monate_addieren(self):
        self.assertEqual(monate_addieren(date(2026, 1, 31), 1), date(2026, 2, 28))
        self.assertEqual(monate_addieren(date(2028, 1, 31), 1), date(2028, 2, 29))
        self.assertEqual(monate_addieren(date(2026, 12, 8), 6), date(2027, 6, 8))
        self.assertEqual(monate_addieren(date(2026, 8, 31), 6), date(2027, 2, 28))

    def test_rueckspuelen_nach_bezuegen(self):
        w = Wartung(self.DEFS)
        d = w.schritt(START, self.R, 1000, lambda _: True)          # erster Start setzt den Anker
        self.assertEqual((d["wartung.rueckspuelen.seit"], d["wartung.rueckspuelen.faellig"]), (0, False))
        self.assertTrue(w.geaendert)
        d = w.schritt(START + MIN, self.R, 1049, lambda _: True)
        self.assertFalse(d["wartung.rueckspuelen.faellig"])
        d = w.schritt(START + 2 * MIN, self.R, 1050, lambda _: True)
        self.assertEqual((d["wartung.rueckspuelen.seit"], d["wartung.rueckspuelen.faellig"], d["wartung.faellig"]),
                         (50, True, True))
        self.assertEqual(w.meldung(), "Wartung fällig: Rückspülen (50 Bezüge)")
        w.erledigt("rueckspuelen", START + 3 * MIN, 1050)
        d = w.schritt(START + 3 * MIN, self.R, 1050, lambda _: True)
        self.assertEqual((d["wartung.rueckspuelen.seit"], d["wartung.faellig"]), (0, False))
        self.assertIsNone(w.meldung())

    def test_null_ist_aus_und_zaehler_ruecklauf(self):
        w = Wartung(self.DEFS)
        r = dict(self.R, **{"wartung.rueckspuelen_bezuege": 0})
        w.schritt(START, r, 1000, lambda _: True)
        d = w.schritt(START, r, 5000, lambda _: True)
        self.assertEqual((d["wartung.rueckspuelen.seit"], d["wartung.rueckspuelen.faellig"]), (4000, False))
        d = w.schritt(START, r, 10, lambda _: True)                 # Zähler verloren: neu ankern
        self.assertEqual(d["wartung.rueckspuelen.seit"], 0)

    def test_filter_nach_kalendermonaten(self):
        w = Wartung(self.DEFS)
        w.schritt(START, self.R, None, lambda _: True)
        juni = int(datetime(2027, 6, 7, 23, 0).timestamp() * 1000)
        d = w.schritt(juni, self.R, None, lambda _: True)
        self.assertFalse(d["wartung.filter.faellig"])
        juni8 = int(datetime(2027, 6, 8, 0, 30).timestamp() * 1000)
        d = w.schritt(juni8, self.R, None, lambda _: True)
        self.assertTrue(d["wartung.filter.faellig"])
        self.assertEqual(d["wartung.filter.seit_tage"], 182)
        self.assertFalse(d["wartung.entkalken.faellig"])
        self.assertIsNone(d["wartung.rueckspuelen.seit"])           # ohne bezug.gesamt kein Stand
        self.assertIn("Wasserfilter (seit 182 Tagen)", w.meldung())

    # Wasserhärte (wartung.haerte_dh): verkürzt nur den Abstand von „Entkalken“, die eingestellten Monate bleiben
    def test_haerte_verkuerzt_nur_entkalken(self):
        faelle = [(0, 12, 12), (8, 12, 12), (9, 12, 9), (14, 12, 9), (15, 12, 6), (21, 12, 6), (22, 12, 4), (40, 12, 4),
                  (14, 13, 10), (21, 13, 7), (22, 13, 4), (40, 1, 1), (40, 2, 1), (22, 0, 0)]
        for haerte, monate, wirksam in faelle:
            with self.subTest(haerte=haerte, monate=monate):
                w = Wartung(self.DEFS)
                r = dict(self.R, **{"wartung.entkalken_monate": monate, "wartung.haerte_dh": haerte})
                w.schritt(START, r, None, lambda _: True)
                x = {y["art"]: y for y in w.letzte}
                self.assertEqual(x["entkalken"]["intervall"], wirksam)
                self.assertEqual(r["wartung.entkalken_monate"], monate)          # eingestellt bleibt eingestellt
                self.assertEqual(x["filter"]["intervall"], 6)
                self.assertEqual(x["rueckspuelen"]["intervall"], 50)

    def test_haerte_nicht_gesetzt_und_aus(self):
        w = Wartung(self.DEFS)
        w.schritt(START, self.R, None, lambda _: True)
        self.assertEqual({y["art"]: y["intervall"] for y in w.letzte}["entkalken"], 12)   # Härte 0 = nicht gesetzt
        r = dict(self.R, **{"wartung.entkalken_monate": None})
        w.schritt(START, r, None, lambda _: True)
        self.assertIsNone({y["art"]: y["intervall"] for y in w.letzte}["entkalken"])

    def test_haerte_rueckt_faellig_ab_vor(self):
        w = Wartung(self.DEFS)
        r = dict(self.R, **{"wartung.entkalken_monate": 12, "wartung.haerte_dh": 22})
        w.schritt(START, r, None, lambda _: True)
        x = {y["art"]: y for y in w.letzte}["entkalken"]
        self.assertEqual(x["faellig_ab"], "2027-04-08")          # 12 Monate zu einem Drittel, ohne Härte erst 2027-12-08
        for tag, faellig in ((date(2027, 4, 7), False), (date(2027, 4, 8), True)):
            ms = int(datetime(tag.year, tag.month, tag.day, 12, 0).timestamp() * 1000)
            self.assertEqual(w.schritt(ms, r, None, lambda _: True)["wartung.entkalken.faellig"], faellig, tag)

    def test_nur_verwertbares_zaehlt_fuer_gesamt(self):
        w = Wartung(self.DEFS)
        w.schritt(START, self.R, 0, lambda _: False)
        d = w.schritt(START, self.R, 99, lambda wid: not wid.startswith("wartung.rueckspuelen"))
        self.assertTrue(d["wartung.rueckspuelen.faellig"])
        self.assertFalse(d["wartung.faellig"])                      # Rückspülen-Wert noch nicht verwertbar
        self.assertIsNone(w.meldung())

    def test_laden_und_daten(self):
        w = Wartung(self.DEFS)
        w.erledigt("filter", 123, None)
        w2 = Wartung(self.DEFS)
        w2.laden(json.loads(json.dumps(w.daten())))
        self.assertEqual(w2.stand, {"filter": {"ms": 123, "gesamt": None}})


# ===================================================================== Leerlauf (rein)
class LeerlaufRein(unittest.TestCase):
    def test_stufen_absenken_dann_standby(self):
        L = Leerlauf()
        self.assertEqual(L.schritt(START, "bereit", 96, 124, False, None, REGELN, True), [])
        self.assertEqual((L.phase, L.ziel, L.rest_s), ("bereit", "bereit", 20 * 60))
        a = L.schritt(START + 20 * MIN, "bereit", 96, 124, False, None, REGELN, True)
        self.assertEqual(a, [("soll_kaffee", 90, "system", "Leerlauf 20 min"),
                             ("soll_dampf", 117, "system", "Leerlauf 20 min")])
        self.assertEqual(L.normal, {"kaffee": 96, "dampf": 124})
        self.assertTrue(L.geaendert)                                 # gemerkt, bevor gesendet wird
        self.assertEqual(L.phase, "bereit")                          # nie optimistisch
        self.assertEqual(L.schritt(START + 21 * MIN, "bereit", 96, 124, False, None, REGELN, True), [])  # nur einmal
        L.schritt(START + 22 * MIN, "bereit", 90, 117, False, None, REGELN, True)
        self.assertEqual((L.phase, L.rest_s), ("abgesenkt", 38 * 60))
        a = L.schritt(START + 60 * MIN, "bereit", 90, 117, False, None, REGELN, True)
        self.assertEqual(a, [("standby", None, "system", "Leerlauf 60 min")])
        self.assertEqual(L.schritt(START + 61 * MIN, "bereit", 90, 117, False, None, REGELN, True), [])

    def test_lokale_bedienung_stellt_wieder_her(self):
        L = Leerlauf()
        L.schritt(START, "bereit", 96, 124, False, None, REGELN, True)
        L.schritt(START + 20 * MIN, "bereit", 96, 124, False, None, REGELN, True)
        L.schritt(START + 21 * MIN, "bereit", 90, 117, False, None, REGELN, True)
        a = L.schritt(START + 30 * MIN, "bezug", 90, 117, True, None, REGELN, True)
        self.assertEqual(a, [("soll_kaffee", 96, "system", "lokale Bedienung"),
                             ("soll_dampf", 124, "system", "lokale Bedienung")])
        L.geaendert = False
        L.schritt(START + 31 * MIN, "bereit", 96, 124, False, None, REGELN, True)
        self.assertIsNone(L.normal)                                  # wiederhergestellt beobachtet
        self.assertTrue(L.geaendert)
        self.assertEqual(L.rest_s, 19 * 60)                          # Leerlauf zählt ab der Bedienung neu

    def test_ein_flanke_stellt_wieder_her(self):
        L = Leerlauf()
        L.laden({"normal": {"kaffee": 96, "dampf": 124}})           # z. B. nach Standby oder Neustart von N
        self.assertEqual(L.schritt(START, "standby", 90, 117, False, None, REGELN, True), [])
        a = L.schritt(START + MIN, "aufheizen", 90, 117, False, None, REGELN, True)
        self.assertEqual([x[:3] for x in a], [("soll_kaffee", 96, "system"), ("soll_dampf", 124, "system")])

    def test_nie_ueber_normal(self):
        L = Leerlauf()
        r = dict(REGELN, **{"leerlauf.abgesenkt_kaffee_c": 90})
        L.schritt(START, "bereit", 88, 124, False, None, r, True)
        a = L.schritt(START + 20 * MIN, "bereit", 88, 124, False, None, r, True)
        self.assertEqual(a, [("soll_dampf", 117, "system", "Leerlauf 20 min")])

    def test_absenken_an_die_grenze_der_platine(self):
        L = Leerlauf()
        r = dict(REGELN, **{"leerlauf.abgesenkt_kaffee_c": 45, "leerlauf.abgesenkt_dampf_c": 60})
        g = {"soll_kaffee": (85, 98), "soll_dampf": (110, 126)}      # Software 1.6
        L.schritt(START, "bereit", 100, 124, False, None, r, True, g)
        a = L.schritt(START + 20 * MIN, "bereit", 100, 124, False, None, r, True, g)
        self.assertEqual([x[:2] for x in a], [("soll_kaffee", 85), ("soll_dampf", 110)])
        L.schritt(START + 21 * MIN, "bereit", 85, 110, False, None, r, True, g)
        a = L.schritt(START + 22 * MIN, "bereit", 85, 110, True, None, r, True, g)
        self.assertEqual([x[:2] for x in a], [("soll_kaffee", 98), ("soll_dampf", 124)])   # 100 °C von früher nimmt sie nicht mehr
        L.schritt(START + 23 * MIN, "bereit", 98, 124, False, None, r, True, g)
        self.assertIsNone(L.normal)                                  # fertig, kein Dauerversuch

    def test_absenken_aus_wenn_null_oder_nicht_kleiner(self):
        for absenken in (0, 60, 85):
            L = Leerlauf()
            r = dict(REGELN, **{"leerlauf.absenken_nach_min": absenken})
            L.schritt(START, "bereit", 96, 124, False, None, r, True)
            self.assertEqual(L.schritt(START + 59 * MIN, "bereit", 96, 124, False, None, r, True), [], absenken)
            self.assertEqual(L.schritt(START + 60 * MIN, "bereit", 96, 124, False, None, r, True)[0][0], "standby")

    def test_fenster(self):
        L = Leerlauf()
        L.schritt(START, "bereit", 96, 124, False, "bereit", REGELN, True)
        self.assertEqual(L.schritt(START + 70 * MIN, "bereit", 96, 124, False, "bereit", REGELN, True), [])
        a = L.schritt(START + 71 * MIN, "bereit", 96, 124, False, "abgesenkt", REGELN, True)
        self.assertEqual([x[2] for x in a], ["zeitplan", "zeitplan"])
        self.assertEqual(a[0][3], "Zeitfenster abgesenkt")
        L.schritt(START + 72 * MIN, "bereit", 90, 117, False, "abgesenkt", REGELN, True)
        a = L.schritt(START + 73 * MIN, "bezug", 90, 117, True, "abgesenkt", REGELN, True)
        self.assertEqual([x[1] for x in a], [96, 124])               # Bedienung: normal
        self.assertEqual(L.rest_s, 20 * 60)                          # dann nach absenken_nach_min wieder abgesenkt

    def test_zaehlt_erst_nach_dem_durchwaermen(self):
        """Die Zeit läuft erst nach der Heizphase, sonst senkt sie kurz nach dem Warmwerden wieder ab"""
        L = Leerlauf()
        def s(minute, durch, lokal=False):
            return L.schritt(START + minute * MIN, "bereit" if durch else "aufheizen", 96, 124, lokal, None, REGELN, True, None, durch)
        self.assertEqual([s(m, False) for m in (0, 5, 24)], [[], [], []])
        self.assertEqual((L.ziel, L.rest_s), ("bereit", 20 * 60))    # steht, solange geheizt wird
        s(10, False, True)                                           # Bedienung beim Aufheizen verkürzt nichts
        s(25, True)
        s(30, False)                                                 # kurz unter Soll: zählt weiter
        self.assertEqual(L.rest_s, 15 * 60)
        self.assertEqual(s(44, True), [])
        self.assertEqual([x[0] for x in s(45, True)], ["soll_kaffee", "soll_dampf"])

    def test_wird_sie_nie_warm_zaehlt_es_trotzdem(self):
        L = Leerlauf()
        r = dict(REGELN, **{"leerlauf.absenken_nach_min": 0})
        def s(minute):
            return L.schritt(START + minute * MIN, "aufheizen", 96, 124, False, None, r, True, None, False)
        self.assertEqual([s(m) for m in (0, 44, 45, 104)], [[]] * 4)
        self.assertEqual(s(105), [("standby", None, "system", "Leerlauf 60 min")])

    def test_neues_einschalten_beginnt_von_vorn(self):
        L = Leerlauf()
        L.schritt(START, "bereit", 96, 124, False, None, REGELN, True, None, True)
        L.schritt(START + 10 * MIN, "standby", 96, 124, False, None, REGELN, True, None, False)
        L.schritt(START + 20 * MIN, "aufheizen", 96, 124, False, None, REGELN, True, None, False)
        self.assertEqual(L.schritt(START + 45 * MIN, "aufheizen", 96, 124, False, None, REGELN, True, None, False), [])
        self.assertEqual(L.rest_s, 20 * 60)

    def test_ohne_freigabe_inaktiv(self):
        L = Leerlauf()
        self.assertEqual(L.schritt(START + 99 * MIN, "bereit", 96, 124, False, None, REGELN, False), [])
        self.assertEqual(L.phase, "inaktiv")


# ===================================================================== Sicherer Modus (rein, §7 3a)
class BootschutzRein(unittest.TestCase):
    R = {"sicherheit.bootschutz_neustarts": 3, "sicherheit.bootschutz_fenster_min": 10}

    def test_zaehlt_nur_unerwartete(self):
        b = Bootschutz()
        for i in range(5):
            self.assertFalse(b.start(START + i, False, self.R))      # Power-on und geplante Neustarts
        self.assertEqual((b.zaehler, b.aktiv), (0, False))
        self.assertFalse(b.start(START, True, self.R))
        self.assertFalse(b.start(START, True, self.R))
        self.assertTrue(b.start(START, True, self.R))
        self.assertEqual((b.zaehler, b.aktiv, b.seit_ms), (3, True, START))

    def test_stabile_laufzeit_loescht_zaehler_sperre_bleibt(self):
        b = Bootschutz()
        b.start(START, True, self.R)
        b.start(START, True, self.R)
        b.schritt(START + 9 * MIN, self.R)
        self.assertEqual(b.zaehler, 2)
        b.schritt(START + 10 * MIN, self.R)
        self.assertEqual(b.zaehler, 0)
        for _ in range(3):
            b.start(START + 11 * MIN, True, self.R)
        b.schritt(START + 30 * MIN, self.R)
        self.assertEqual((b.zaehler, b.aktiv), (0, True))
        b.zuruecksetzen()
        self.assertEqual((b.zaehler, b.aktiv, b.seit_ms), (0, False, None))

    def test_schritt_3a(self):
        v = hilfe.demo()
        r = v.regel_standard()

        def pr(art, quelle, stufe="3", zustand="bereit"):
            return ab.verfuegbarkeit(v, art, quelle, stufe, zustand, False, r, {}, sicher=True)
        # Web, HomeKit, Matter, Zeitplan und Automationen (system): nur lesend, auch interne Absichten
        for art, quelle in (("standby", "web"), ("standby", "matter"), ("standby", "zeitplan"),
                            ("standby", "system"), ("ein", "homekit"), ("sperre", "web"),
                            ("wartung_erledigt", "web"), ("abwesend_bis", "homekit"), ("zeitplan_aktiv", "web")):
            self.assertEqual(pr(art, quelle), (False, ab.SICHER_GRUND), (art, quelle))
        # Beenden geht immer
        for q in ("web", "lokal"):
            self.assertEqual(pr("bootschutz_zuruecksetzen", q), (True, None), q)
        # Tasten am Gerät laufen durch, Sollwerte nicht
        for art in ("standby", "sperre", "wartung_erledigt"):
            self.assertEqual(pr(art, "lokal"), (True, None), art)
        for art in ab.SOLLWERT_ARTEN:
            self.assertEqual(pr(art, "lokal"), (False, ab.SICHER_SOLLWERT_GRUND), art)
        # danach die normalen Schritte (Zustand)
        self.assertEqual(pr("ein", "lokal"), (False, "läuft schon"))
        # Quelle und Weg kommen vorher: fehlender Weg (echter Vertrag) gewinnt. Die Stufe sperrt nichts.
        ok, g = ab.verfuegbarkeit(hilfe.echt(), "uhr_stellen", "web", "1a", "bereit", False, r, {}, sicher=True)
        self.assertTrue(g.startswith("Weg noch unbekannt"), g)
        self.assertEqual(pr("soll_kaffee", "web", stufe="1a"), (False, ab.SICHER_GRUND))
        # ohne sicheren Modus unverändert
        self.assertEqual(ab.verfuegbarkeit(v, "standby", "web", "3", "bereit", False, r, {}), (True, None))


# ===================================================================== Kern
class KernWartung(unittest.TestCase):
    def test_werte_api_und_erledigt(self):
        n = kern("1a")
        st, d = n.api("GET", "/api/v1/wartung", {}, None, "web")
        self.assertEqual(st, 200)
        self.assertEqual([x["art"] for x in d["wartungen"]], ["rueckspuelen", "filter", "entkalken"])
        self.assertFalse(d["faellig"])
        self.assertEqual(wert(n, "wartung.filter.seit_tage"), 0)
        # Rückspülen nach 1 Bezug
        n.api("PUT", "/api/v1/regeln", {}, {"wartung.rueckspuelen_bezuege": 1}, "web")
        bereit_machen(n)
        n.api("POST", "/api/v1/sim", {}, {"aktion": "bezug", "dauer_s": 25}, "web")   # kurze zählen als Spülen
        self.assertTrue(ticken_bis(n, lambda: wert(n, "wartung.rueckspuelen.faellig") is True))
        self.assertTrue(wert(n, "wartung.faellig"))
        self.assertTrue(any(m["id"] == "wartung" and m["stufe"] == "hinweis" for m in n.zustand_web["meldungen"]))
        # Kein Matter-Gerät mehr: Die Meldung steht in App und Displays, nicht in Apple Home
        n.tick(0.25)
        self.assertNotIn(7, [e["id"] for e in n.matter_info()["endpunkte"]])
        # erledigt (lokal und web erlaubt, intern → sofort erledigt, auch unter Stufe 3)
        st, r = n.api("POST", "/api/v1/absicht", {}, {"art": "wartung_erledigt", "wert": "rueckspuelen"}, "web")
        self.assertEqual((st, r["zustand"]), (202, "erledigt"))
        self.assertEqual((wert(n, "wartung.rueckspuelen.seit"), wert(n, "wartung.faellig")), (0, False))
        n.tick(0.25)
        self.assertFalse(any(m["id"] == "wartung" for m in n.zustand_web["meldungen"]))
        self.assertTrue(any("Wartung erledigt: Rückspülen" in j["text"] for j in n.journal_liste))
        self.assertEqual(n.api("POST", "/api/v1/absicht", {}, {"art": "wartung_erledigt", "wert": "kaffee"}, "web")[0], 400)

    def test_echt_rueckspuelen_wie_bezug_gesamt_filter_belegt(self):
        # gemessen ist bezug.laeuft belegt (Seite 3), der Zähler läuft
        n = kern("1a", demo=False)
        self.assertEqual(n.werte["wartung.rueckspuelen.seit"]["status"], n.werte["bezug.gesamt"]["status"])
        self.assertEqual(n.werte["wartung.rueckspuelen.seit"]["status"], "wahrscheinlich")
        self.assertEqual(wert(n, "wartung.filter.seit_tage"), 0)
        self.assertFalse(wert(n, "wartung.faellig"))


class KernSperre(unittest.TestCase):
    def test_meldung_behaelt_ihren_beginn(self):
        n = kern()
        seit = lambda: [m["seit_ms"] for m in n._meldungen() if m["id"] == "sperre"]
        n.sperre = True
        beginn = seit()
        for _ in range(20):
            n.tick(0.25)
        self.assertEqual(seit(), beginn)
        n.sperre = False
        self.assertEqual(seit(), [])
        n.sperre = True
        self.assertEqual(seit(), [n.ms])


class KernPlaeneStandard(unittest.TestCase):
    def test_keine_voreingestellten_plaene(self):
        # Ohne eigene Pläne gibt es keine Pläne und nichts Geplantes.
        # Vorher schickten „Werktag“/„Wochenende“ auf dem C3 um 09:00 ungefragt Standby.
        for demo_v in (True, False):
            n = kern("1a", demo=demo_v)
            st, d = n.api("GET", "/api/v1/plaene", {}, None, "web")
            self.assertEqual(st, 200)
            self.assertEqual(d["plaene"], [], demo_v)
            self.assertIsNone(d["naechste"], demo_v)


class KernLeerlauf(unittest.TestCase):
    def test_stufe_sperrt_nicht_weg_schon(self):
        # Keine Stufen-Sperre mehr: Mit vollständigem Weg (Demo) ist Standby in Stufen in jeder Stufe verfügbar
        for stufe in ("1a", "1b", "2"):
            n = kern(stufe)
            st, d = n.api("GET", "/api/v1/plaene", {}, None, "web")
            ll = d["leerlauf"]
            self.assertTrue(ll["verfuegbar"], stufe)
            self.assertIsNone(ll["grund"], stufe)
        # echtes Protokoll: Hier sind die Wege beider Sollwerte belegt (wahrscheinlich), also auch hier verfügbar
        for stufe in ("1a", "3"):
            n = kern(stufe, demo=False)
            st, d = n.api("GET", "/api/v1/plaene", {}, None, "web")
            self.assertTrue(d["leerlauf"]["verfuegbar"], stufe)
            self.assertIsNone(d["leerlauf"]["grund"], stufe)

    def test_ein_nie_fuer_system(self):
        self.assertNotIn("system", hilfe.echt().absicht["ein"]["quellen"])
        self.assertIn("system", hilfe.echt().absicht["standby"]["quellen"])

    def _abgesenkt(self) -> N:
        n = kern("3")
        n.api("PUT", "/api/v1/regeln", {}, {"leerlauf.absenken_nach_min": 1}, "web")
        bereit_machen(n)
        n.faktor = 60.0
        self.assertTrue(ticken_bis(n, lambda: wert(n, "kessel.kaffee.soll") == 90 and wert(n, "kessel.dampf.soll") == 117))
        self.assertTrue(ticken_bis(n, lambda: wert(n, "leerlauf.phase") == "abgesenkt"))
        self.assertEqual(n.leerlauf.normal, {"kaffee": 96, "dampf": 124})
        quellen = {e["quelle"] for e in n.abs.archiv if e["art"] in ("soll_kaffee", "soll_dampf")}
        self.assertEqual(quellen, {"system"})
        return n

    def test_absenken_und_wiederherstellen_bei_taste(self):
        n = self._abgesenkt()
        self.assertEqual(n.api("POST", "/api/v1/sim", {}, {"aktion": "taste", "code": 7}, "web")[0], 200)
        self.assertTrue(ticken_bis(n, lambda: wert(n, "kessel.kaffee.soll") == 96 and wert(n, "kessel.dampf.soll") == 124))
        self.assertTrue(ticken_bis(n, lambda: n.leerlauf.normal is None))
        self.assertTrue(any("lokale Bedienung" in j["text"] for j in n.journal_liste if j["art"] == "leerlauf"))

    def test_wiederherstellen_bei_bezug(self):
        n = self._abgesenkt()
        n.api("POST", "/api/v1/sim", {}, {"aktion": "bezug", "dauer_s": 25}, "web")
        self.assertTrue(ticken_bis(n, lambda: wert(n, "kessel.kaffee.soll") == 96))

    def test_app_weckt_aus_der_absenkung(self):
        n = self._abgesenkt()
        self.assertEqual(n.api("POST", "/api/v1/absicht", {}, {"art": "ein"}, "web")[0], 202)
        self.assertTrue(ticken_bis(n, lambda: wert(n, "kessel.kaffee.soll") == 96 and wert(n, "kessel.dampf.soll") == 124))
        self.assertTrue(ticken_bis(n, lambda: wert(n, "leerlauf.phase") == "bereit"))
        s, d = n.api("POST", "/api/v1/absicht", {}, {"art": "ein"}, "web")[:2]      # sonst weiter wie bisher
        self.assertEqual(s, 409, d)

    def test_wiederherstellen_bei_lokaler_absicht(self):
        n = self._abgesenkt()
        n.api("POST", "/api/v1/absicht", {}, {"art": "sperre", "wert": False}, "lokal")
        self.assertTrue(ticken_bis(n, lambda: wert(n, "kessel.kaffee.soll") == 96))

    def test_standby_nach_leerlauf(self):
        n = kern("3")
        n.api("PUT", "/api/v1/regeln", {}, {"leerlauf.absenken_nach_min": 20, "leerlauf.standby_nach_min": 60}, "web")
        bereit_machen(n)
        n.faktor = 60.0
        self.assertTrue(ticken_bis(n, lambda: wert(n, "maschine.zustand") == "standby", 600))
        self.assertTrue(any(e["art"] == "standby" and e["quelle"] == "system" for e in n.abs.archiv))
        self.assertEqual(wert(n, "kessel.kaffee.soll"), 90)          # vorher abgesenkt (nach 20 min)

    def _system_absichten(self, n: N) -> list:
        return [(e["art"], e.get("wert")) for e in n.abs.archiv if e["quelle"] == "system"]

    def test_standard_aus_keine_absicht(self):
        # Standard: Absenken 0 und Standby 0 = aus, auch nach 3 h Leerlauf keine Absicht
        n = kern("3")
        self.assertEqual((n.regeln["leerlauf.absenken_nach_min"], n.regeln["leerlauf.standby_nach_min"]), (0, 0))
        bereit_machen(n)
        n.faktor = 60.0
        for _ in range(720):
            n.tick(0.25)
        self.assertEqual(self._system_absichten(n), [])
        self.assertFalse([j for j in n.journal_liste if j["art"] == "leerlauf"])
        self.assertEqual(wert(n, "maschine.zustand"), "bereit")

    def test_absenken_0_keine_soll_absicht(self):
        # Absenken 0, Standby 30 min: nur Standby, nie ein Sollwert
        n = kern("3")
        n.api("PUT", "/api/v1/regeln", {}, {"leerlauf.absenken_nach_min": 0, "leerlauf.standby_nach_min": 30}, "web")
        bereit_machen(n)
        n.faktor = 60.0
        self.assertTrue(ticken_bis(n, lambda: wert(n, "maschine.zustand") == "standby", 600))
        self.assertEqual(self._system_absichten(n), [("standby", None)])
        self.assertIsNone(n.leerlauf.normal)

    def test_standby_0_keine_standby_absicht(self):
        # Standby 0, Absenken 10 min: abgesenkt, aber auch nach 3 h kein Standby
        n = kern("3")
        n.api("PUT", "/api/v1/regeln", {}, {"leerlauf.absenken_nach_min": 10, "leerlauf.standby_nach_min": 0}, "web")
        bereit_machen(n)
        n.faktor = 60.0
        for _ in range(720):
            n.tick(0.25)
        arten = [a for a, _ in self._system_absichten(n)]
        self.assertNotIn("standby", arten)
        self.assertEqual(sorted(arten), ["soll_dampf", "soll_kaffee"])
        self.assertNotEqual(wert(n, "maschine.zustand"), "standby")

    def test_gemerkte_sollwerte_bei_absenken_0_vergessen(self):
        # Nach einem gescheiterten Absenken (normal gemerkt, Soll unverändert) und Absenken 0 schickt eine
        # spätere lokale Bedienung nichts nach, auch wenn das Soll danach am Gerät sinkt
        # (Zweig „wiederherstellen“: beobachtetes Soll unter dem gemerkten). Mit Absenken 20 schickt derselbe Ablauf 96.
        for ab, erwartet in ((0, []), (20, [("soll_kaffee", 96)])):
            n = kern("3")
            n.api("PUT", "/api/v1/regeln", {}, {"leerlauf.absenken_nach_min": ab}, "web")
            bereit_machen(n)
            n.leerlauf.normal = {"kaffee": 96, "dampf": 124}
            n.modell.soll_k = 94
            for _ in range(40):
                n.tick(0.25)
            self.assertEqual(self._system_absichten(n), erwartet, ab)

    def test_zeitfenster_abgesenkt_mit_quelle_zeitplan(self):
        n = kern("3")
        st, d = n.api("PUT", "/api/v1/plaene", {}, {"plaene": [
            {"name": "Büro", "tage": [1, 2, 3, 4, 5, 6, 7], "art": "ein_um", "zeit": "09:00", "aus": "12:00",
             "modus": "abgesenkt"}]}, "web")
        self.assertEqual(st, 200)
        bereit_machen(n)
        self.assertEqual(n._fenster_jetzt(n.ms), "abgesenkt")
        self.assertTrue(ticken_bis(n, lambda: wert(n, "kessel.kaffee.soll") == 90))
        self.assertIn("zeitplan", {e["quelle"] for e in n.abs.archiv if e["art"] == "soll_kaffee"})
        self.assertEqual(d["leerlauf"]["fenster"], "abgesenkt")


class KernPlaene(unittest.TestCase):
    def test_modus_pruefen_und_rundlauf(self):
        n = kern("2")
        put = lambda pl: n.api("PUT", "/api/v1/plaene", {}, {"plaene": pl}, "web")
        self.assertEqual(put([{"tage": [1], "art": "ein_um", "zeit": "07:00", "modus": "abgesenkt"}])[0], 400)
        self.assertEqual(put([{"tage": [1], "art": "ein_um", "zeit": "07:00", "aus": "09:00", "modus": "aus"}])[0], 400)
        self.assertEqual(put([{"tage": [1], "art": "ein_um", "zeit": "07:00", "modus": "warm"}])[0], 400)
        st, d = put([{"tage": [1, 2, 3, 4, 5, 6, 7], "zeit": "22:00", "modus": "aus"},
                     {"tage": [1], "art": "bereit_um", "zeit": "07:00", "aus": "09:00"}])
        self.assertEqual(st, 200)
        self.assertEqual([p["modus"] for p in d["plaene"]], ["aus", "bereit"])
        self.assertEqual(d["plaene"][0]["art"], "ein_um")
        nx = d["naechste"]
        self.assertEqual((nx["art"], nx["modus"]), ("standby", "aus"))
        self.assertIn("22:00 Standby", nx["text"])

    def test_naechste_abgesenkt_mit_hinweis(self):
        # echter Vertrag: Sollwert-Wege belegt → Absenken aktiv, kein Hinweis
        n = kern("2", demo=False)
        st, d = n.api("PUT", "/api/v1/plaene", {}, {"plaene": [
            {"tage": [1, 2, 3, 4, 5, 6, 7], "art": "ein_um", "zeit": "11:00", "aus": "13:00", "modus": "abgesenkt"}]}, "web")
        nx = d["naechste"]
        self.assertEqual(nx["art"], "ein")
        self.assertIn(", abgesenkt", nx["text"])
        self.assertIsNone(nx["hinweis"])
        # Demo-Vertrag mit Weg: kein Hinweis, auch in Stufe 1a
        n = kern("1a")
        st, d = n.api("PUT", "/api/v1/plaene", {}, {"plaene": [
            {"tage": [1, 2, 3, 4, 5, 6, 7], "art": "ein_um", "zeit": "11:00", "aus": "13:00", "modus": "abgesenkt"}]}, "web")
        self.assertIsNone(d["naechste"]["hinweis"])


class KernBootschutz(unittest.TestCase):
    def test_absturz_schleife_sperrt_und_zuruecksetzen(self):
        n = kern("3")
        bereit_machen(n)
        n.api("POST", "/api/v1/sim", {}, {"aktion": "absturz", "anzahl": 2}, "web")
        self.assertFalse(n.bootschutz.aktiv)
        n.api("POST", "/api/v1/admin/neustart", {}, {}, "web")        # geplant: zählt nicht
        self.assertEqual(n.bootschutz.zaehler, 2)
        st, r = n.api("POST", "/api/v1/sim", {}, {"aktion": "absturz"}, "web")
        self.assertEqual(st, 200)
        self.assertIn("sicherer Modus aktiv", r["text"])
        n.tick(0.25)
        self.assertEqual((wert(n, "bootschutz.aktiv"), wert(n, "bootschutz.neustarts")), (True, 3))
        self.assertEqual(n.modell.box["modus"], "PASSIV")
        m = [x for x in n.zustand_web["meldungen"] if x["id"] == "bootschutz"]
        self.assertEqual(m[0]["stufe"], "warnung")
        self.assertIn("3-mal", m[0]["text"])
        # §7 3a: Web, Matter, Zeitplan und Automationen aus; Tasten am Gerät laufen durch, Sollwerte nicht
        st, r = n.api("POST", "/api/v1/absicht", {}, {"art": "standby"}, "web")
        self.assertEqual((st, r["fehler"]), (409, ab.SICHER_GRUND))
        self.assertFalse(n.zustand_web["absichten"]["standby"]["verfuegbar"])
        self.assertTrue(n.zustand_lokal["absichten"]["standby"]["verfuegbar"])
        self.assertEqual(n.zustand_lokal["absichten"]["soll_kaffee"]["grund"], ab.SICHER_SOLLWERT_GRUND)
        st, r = n.api("POST", "/api/v1/absicht", {}, {"art": "soll_kaffee", "wert": 94}, "lokal")
        self.assertEqual((st, r["fehler"]), (409, ab.SICHER_SOLLWERT_GRUND))
        self.assertFalse(n._matter_befehl_pruefen("ein")[0])
        self.assertEqual(n._plan_grund("ein"), ab.SICHER_GRUND)
        # Web nur lesend: jedes Schreiben außer absicht antwortet 423, Lesen geht
        st, r = n.api("PUT", "/api/v1/regeln", {}, {"leerlauf.absenken_nach_min": 20}, "web")
        self.assertEqual((st, r["code"], r["fehler"]), (423, "sicherer_modus", ab.SICHER_GRUND))
        for m, p, k in (("PUT", "/api/v1/plaene", {"plaene": []}), ("POST", "/api/v1/marke", {"text": "x"}),
                        ("POST", "/api/v1/admin/neustart", {}), ("POST", "/api/v1/admin/sicherung", {}),
                        ("POST", "/api/v1/matter", {"aktion": "zuruecksetzen"})):
            self.assertEqual(n.api(m, p, {}, k, "web")[0], 423, p)
        self.assertEqual(n.api("GET", "/api/v1/regeln", {}, None, "web")[0], 200)
        self.assertEqual(n.bootschutz.zaehler, 3)          # Neustart wurde nicht ausgeführt
        self.assertFalse(n.leerlauf_sicht()["verfuegbar"])
        self.assertTrue(n.zustand_web["absichten"]["bootschutz_zuruecksetzen"]["verfuegbar"])
        sy = n.system()["bootschutz"]
        self.assertEqual((sy["aktiv"], sy["neustarts"], sy["grenze"], sy["fenster_min"]), (True, 3, 3, 10))
        # zurücksetzen über die Display-Leitung (Quelle lokal) wie über web
        st, r = n.api("POST", "/api/v1/absicht", {}, {"art": "bootschutz_zuruecksetzen"}, "lokal")
        self.assertEqual((st, r["zustand"]), (202, "erledigt"))
        self.assertFalse(wert(n, "bootschutz.aktiv"))
        self.assertEqual(n.api("POST", "/api/v1/absicht", {}, {"art": "standby"}, "web")[0], 202)

    def test_stabile_laufzeit(self):
        n = kern("1a")
        n.api("POST", "/api/v1/sim", {}, {"aktion": "absturz", "anzahl": 2}, "web")
        n.faktor = 60.0
        self.assertTrue(ticken_bis(n, lambda: n.bootschutz.zaehler == 0, 100))
        self.assertEqual(n.api("POST", "/api/v1/sim", {}, {"aktion": "absturz", "anzahl": 11}, "web")[0], 400)


class Persistenz(unittest.TestCase):
    def test_alte_standards_ohne_beleg_nicht_gesetzt(self):
        # Schema 1 mit den alten Standards: nicht gesetzt, einmal ins Journal, danach Schema 2
        with tempfile.TemporaryDirectory() as tmp:
            pfad = Path(tmp) / "einstellungen.json"
            pfad.write_text(json.dumps({"schema": 1, "regeln": {"shot.ziel_von_s": 25, "shot.ziel_bis_s": 30,
                                        "shot.warn_ab_s": 35, "shot.dosis_doppelt_g": 19, "energie.preis_ct_kwh": 35,
                                        "wartung.rueckspuelen_bezuege": 50, "wartung.filter_monate": 6,
                                        "wartung.entkalken_monate": 12}}), encoding="utf-8")
            n = kern("3", einstellungen=pfad)
            self.assertIsNone(n.regeln["shot.ziel_von_s"])
            self.assertEqual(n.regeln["shot.dosis_doppelt_g"], 19)   # abweichend vom alten Standard: bleibt
            self.assertIn("7 alte Standardregeln jetzt nicht gesetzt", [j["text"] for j in n.journal_liste])
            d = json.loads(pfad.read_text(encoding="utf-8"))
            self.assertEqual(d["schema"], 3)
            # Schema 2: ein bewusst gesetzter gleicher Wert bleibt
            n.api("PUT", "/api/v1/regeln", {}, {"shot.dosis_doppelt_g": 18, "shot.ziel_von_s": 25}, "web")
            n2 = kern("3", einstellungen=pfad, start=START + 3600000)
            self.assertEqual(n2.regeln["shot.dosis_doppelt_g"], 18)
            self.assertEqual(n2.regeln["shot.ziel_von_s"], 25)
            # wieder „nicht gesetzt“ per null
            n2.api("PUT", "/api/v1/regeln", {}, {"shot.ziel_von_s": None}, "web")
            self.assertIsNone(n2.regeln["shot.ziel_von_s"])

    def test_ueber_neustart_erhalten(self):
        with tempfile.TemporaryDirectory() as tmp:
            pfad = Path(tmp) / "einstellungen.json"
            n = kern("3", einstellungen=pfad)
            n.api("PUT", "/api/v1/regeln", {}, {"leerlauf.absenken_nach_min": 20}, "web")   # bei 0 vergisst N „normal“
            n.api("POST", "/api/v1/absicht", {}, {"art": "wartung_erledigt", "wert": "filter"}, "web")
            filter_ms = n.wartung.stand["filter"]["ms"]
            n.leerlauf.normal = {"kaffee": 95, "dampf": 123}
            n.api("POST", "/api/v1/sim", {}, {"aktion": "absturz", "anzahl": 3}, "web")
            d = json.loads(pfad.read_text(encoding="utf-8"))
            self.assertEqual(d["schema"], 3)
            self.assertEqual(set(d) >= {"wartung", "leerlauf", "bootschutz"}, True)
            # neuer N mit derselben Datei (Power-on zählt nicht)
            n2 = kern("3", einstellungen=pfad, start=START + 3600000)
            self.assertEqual(n2.wartung.stand["filter"]["ms"], filter_ms)
            self.assertEqual(n2.leerlauf.normal, {"kaffee": 95, "dampf": 123})
            self.assertEqual((n2.bootschutz.aktiv, n2.bootschutz.zaehler), (True, 3))
            self.assertEqual(n2.api("POST", "/api/v1/absicht", {}, {"art": "standby"}, "web")[0], 409)
            n2.api("POST", "/api/v1/absicht", {}, {"art": "bootschutz_zuruecksetzen"}, "web")
            n3 = kern("3", einstellungen=pfad)
            self.assertFalse(n3.bootschutz.aktiv)
            self.assertEqual(n3.wartung.stand["filter"]["ms"], filter_ms)

    def test_sollgrenzen_der_maschine(self):
        """Rockets Software nimmt Sollwerte nur in ihren Grenzen, die eigene so weit, wie die Hauptplatine meldet (na_bereich)."""
        from kern import ApiFehler
        def lehnt_ab(n, art, wert, text):
            with self.assertRaises(ApiFehler) as f:
                n.absicht(art, wert, "web")
            self.assertEqual((f.exception.text, f.exception.code), (text, "grenze"))
        def grenzen(n, dampf, kaffee, kaffee_max=9800):
            for e in n.regel_sim.info:
                if e["name"] in ("soll_dampf", "soll_kaffee"):
                    e["min"] = dampf if e["name"] == "soll_dampf" else kaffee
                if e["name"] == "soll_kaffee":
                    e["max"] = kaffee_max
        n = kern("demo")
        lehnt_ab(n, "soll_dampf", 60, "Rockets Software nimmt 117 bis 126 °C an")
        self.assertEqual(n._absichten_sicht("web")["soll_kaffee"]["bereich"], [90, 98])
        n._platine_setzen("eigen")
        n._platine_quelle()
        grenzen(n, 11000, 8500)                                      # Software 1.6
        lehnt_ab(n, "soll_dampf", 60, "Die Hauptplatine nimmt 110 bis 126 °C an")
        self.assertEqual(n._absichten_sicht("web")["soll_dampf"]["bereich"], [110, 126])
        grenzen(n, 4000, 4000)
        self.assertEqual(n._absichten_sicht("web")["soll_dampf"]["bereich"], [40, 126])
        self.assertEqual(n._absichten_sicht("web")["soll_kaffee"]["bereich"], [40, 98])
        for wert in (99, 100):                                       # Software 1.7 bis 1.9 meldet 98
            lehnt_ab(n, "soll_kaffee", wert, "Die Hauptplatine nimmt 40 bis 98 °C an")
        grenzen(n, 4000, 4000, 10000)                                # Software, die 100 °C meldet
        self.assertEqual(n._absichten_sicht("web")["soll_kaffee"]["bereich"], [40, 100])
        for wert in (99, 100):
            n.absicht("soll_kaffee", wert, "web")
        with self.assertRaises(ApiFehler) as f:
            n.absicht("soll_kaffee", 101, "web")
        self.assertEqual(f.exception.code, "wert_ungueltig")

    def test_gespeicherte_regel_ausserhalb_des_bereichs(self):
        # Sollgrenzen geändert: ein gespeichertes 39 °C gilt nicht mehr, der Standard schon
        with tempfile.TemporaryDirectory() as tmp:
            pfad = Path(tmp) / "einstellungen.json"
            pfad.write_text(json.dumps({"schema": 1, "regeln": {"leerlauf.abgesenkt_kaffee_c": 39,
                                                                "leerlauf.abgesenkt_dampf_c": 120}}), encoding="utf-8")
            n = kern("3", einstellungen=pfad)
            self.assertEqual(n.regeln["leerlauf.abgesenkt_kaffee_c"], 90)
            self.assertEqual(n.regeln["leerlauf.abgesenkt_dampf_c"], 120)
            texte = [e["text"] for e in n.journal_liste]
            self.assertIn("Gespeicherte Regel leerlauf.abgesenkt_kaffee_c = 39 außerhalb 40…100, Standard 90", texte)


if __name__ == "__main__":
    unittest.main()
