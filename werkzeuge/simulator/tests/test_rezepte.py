"""Rezepte und Shot-Logbuch.
Dieselben Fälle prüft firmware/n/test/rezepte_test.c am C-Kern; den Gleichstand beider prüft vergleich.py."""
import tempfile
import unittest
from pathlib import Path

import hilfe
import rezepte as rz
from kern import N
from n_logik import NLogik
from replay import Replay
from test_n_logik import eingang

SYNTH = str(hilfe.DATEN / "usb_2026-12-10_060000_synth.log")
UHR = 1765353600000           # 10.12.2025 (Uhr gestellt)


def kern(daten=None):
    return N(hilfe.echt(), hilfe.demo(), "1a", None, 1.0, Replay(SYNTH), None, 58, daten)


def api(n, methode, pfad, koerper=None, **q):
    return n.api(methode, "/api/v1/" + pfad, {k: str(v) for k, v in q.items()}, koerper, "web")


def anlegen(n, **felder):
    st, o = api(n, "POST", "rezepte", dict({"kurzname": "Huila"}, **felder))
    assert st == 201, (st, o)
    return o["id"]


def regeln(**extra):
    r = dict(hilfe.demo().regel_standard())
    r.update(extra)
    return r


def logik_mit_rezepten():
    n = NLogik(hilfe.demo().fehler)
    n.rezepte = rz.Rezepte()
    n.rezepte.geaendert = lambda: setattr(n, "bew_neu", True)
    return n


def lauf(lg, ms, dauer_s, r, soll=94):
    """Ein Bezug wie in test_n_logik, mit gemeldetem Kaffee-Soll (None = unbekannt)."""
    s = {"kessel.kaffee.soll": soll}
    for i in range(int(dauer_s)):
        lg.schritt(ms + i * 1000, eingang(laeuft=True, dauer=i + 1, **s), {}, "ok", r)
    ende = ms + int(dauer_s) * 1000
    return lg.schritt(ende, eingang(laeuft=False, dauer=0, **s), {}, "ok", r), ende


# ------------------------------------------------------------------ Task 1: Datenmodell, Prüfung, API
class Rezepte(unittest.TestCase):
    def test_anlegen_vergibt_id_und_laesst_leeres_null(self):
        n = kern()
        st, o = api(n, "POST", "rezepte", {"kurzname": "Huila", "bohne": "", "dosis_g": 18})
        self.assertEqual(st, 201)
        self.assertEqual(o["id"], 1)
        self.assertEqual(o["kurzname"], "Huila")
        self.assertEqual(o["dosis_g"], 18)
        for f in ("bohne", "roester", "roestdatum", "getraenk", "ausbeute_g", "ziel_von_s", "ziel_bis_s",
                  "kaffee_soll", "dampf_soll", "mahlgrad", "notiz", "bestes_nr"):
            self.assertIsNone(o[f], f)
        st, liste = api(n, "GET", "rezepte")
        self.assertEqual(st, 200)
        self.assertEqual([r["id"] for r in liste["rezepte"]], [1])
        self.assertIsNone(liste["aktiv"])
        self.assertEqual(liste["rezepte_max"], rz.REZEPTE_MAX)
        self.assertEqual(liste["eintraege_max"], 500)
        # Pflichtfeld, unbekannte und feste Felder
        st, o = api(n, "POST", "rezepte", {"bohne": "x", "farbe": 1, "id": 7})
        self.assertEqual(st, 400)
        self.assertEqual(o["felder"], {"farbe": "unbekanntes Feld", "id": "nicht änderbar", "kurzname": "Pflichtfeld"})
        self.assertEqual(api(n, "POST", "rezepte", [1])[0], 400)

    def test_grenzen_kaffee_40_100_dampf_40_126(self):
        n = kern()
        for feld, schlecht, gut in (("kaffee_soll", (39, 101, 94.5, True), (40, 100)),
                                    ("dampf_soll", (39, 127), (40, 126))):
            for w in schlecht:
                st, o = api(n, "POST", "rezepte", {"kurzname": "a", feld: w})
                self.assertEqual(st, 400, (feld, w))
                self.assertIn(feld, o["felder"])
            for w in gut:
                st, o = api(n, "POST", "rezepte", {"kurzname": "a", feld: w})
                self.assertEqual((st, o[feld]), (201, w))
        # Dosis: > 0, 0,1-g-Schritte
        self.assertEqual(api(n, "POST", "rezepte", {"kurzname": "a", "dosis_g": 0})[0], 400)
        self.assertEqual(api(n, "POST", "rezepte", {"kurzname": "a", "dosis_g": 18.25})[0], 400)
        self.assertEqual(api(n, "POST", "rezepte", {"kurzname": "a", "dosis_g": 18.3})[1]["dosis_g"], 18.3)

    def test_ziel_nur_paarweise_und_von_vor_bis(self):
        n = kern()
        st, o = api(n, "POST", "rezepte", {"kurzname": "a", "ziel_von_s": 27})
        self.assertEqual((st, o["felder"]), (400, {"ziel_bis_s": "von und bis gemeinsam angeben"}))
        for von in (31, 30):
            st, o = api(n, "POST", "rezepte", {"kurzname": "a", "ziel_von_s": von, "ziel_bis_s": 30})
            self.assertEqual((st, o["felder"]), (400, {"ziel_von_s": "„von“ muss kleiner sein als „bis“"}))
        # Grenzen wie die Regeln: ein Ziel im Rezept darf nichts, was die Regel nicht darf
        for w in (9, 61):
            self.assertEqual(api(n, "POST", "rezepte", {"kurzname": "a", "ziel_von_s": w, "ziel_bis_s": 60})[0], 400)
        self.assertEqual(list(rz.SOLL_KAFFEE), n.v.absicht["soll_kaffee"]["bereich"])
        self.assertEqual(list(rz.SOLL_DAMPF), n.v.absicht["soll_dampf"]["bereich"])
        self.assertEqual(list(rz.ZIEL_BEREICH), n.v.regel["shot.ziel_von_s"]["bereich"])
        self.assertEqual(list(rz.ZIEL_BEREICH), n.v.regel["shot.ziel_bis_s"]["bereich"])
        st, o = api(n, "POST", "rezepte", {"kurzname": "a", "ziel_von_s": 27, "ziel_bis_s": 30})
        self.assertEqual((st, o["ziel_von_s"], o["ziel_bis_s"]), (201, 27, 30))
        # Ändern: nur bis leeren geht nicht, beide leeren geht
        self.assertEqual(api(n, "PUT", f"rezepte/{o['id']}", {"ziel_bis_s": None})[0], 400)
        st, o = api(n, "PUT", f"rezepte/{o['id']}", {"ziel_von_s": None, "ziel_bis_s": None})
        self.assertEqual((st, o["ziel_von_s"]), (200, None))

    def test_umlaut_an_laengengrenze(self):
        n = kern()
        b40 = "x" * 39 + "ä"
        st, o = api(n, "POST", "rezepte", {"kurzname": "a", "bohne": b40})
        self.assertEqual((st, o["bohne"]), (201, b40))
        st, o = api(n, "POST", "rezepte", {"kurzname": "a", "bohne": b40 + "ä"})
        self.assertEqual((st, o["felder"]), (400, {"bohne": "höchstens 40 Zeichen"}))
        self.assertEqual(api(n, "POST", "rezepte", {"kurzname": "ä" * 17})[0], 400)
        self.assertEqual(api(n, "POST", "rezepte", {"kurzname": "a", "roestdatum": "2026-02-30"})[0], 400)
        self.assertEqual(api(n, "POST", "rezepte", {"kurzname": "a", "roestdatum": "2026-12-01"})[0], 201)

    def test_aktiv_geloescht_wird_null(self):
        n = kern()
        i = anlegen(n)
        self.assertEqual(api(n, "PUT", "rezepte/aktiv", {"id": i}), (200, {"aktiv": i}))
        self.assertEqual(api(n, "PUT", "rezepte/aktiv", {"id": 99})[0], 400)
        self.assertEqual(api(n, "PUT", "rezepte/aktiv", {})[1]["felder"], {"id": "Pflichtfeld"})
        self.assertEqual(api(n, "POST", f"rezepte/{i}/loeschen"), (200, {"ok": True}))
        self.assertIsNone(api(n, "GET", "rezepte")[1]["aktiv"])
        self.assertEqual(api(n, "POST", f"rezepte/{i}/loeschen")[0], 404)

    def test_id_nie_wiederverwendet(self):
        n = kern()
        a, b = anlegen(n), anlegen(n)
        api(n, "POST", f"rezepte/{b}/loeschen")
        self.assertEqual(anlegen(n), b + 1)
        self.assertEqual(a, 1)


# ------------------------------------------------------------------ Task 2: Speichern über Neustarts, Grenzen
class Speicher(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.pfad = Path(self.tmp.name) / "daten.json"

    def tearDown(self):
        self.tmp.cleanup()

    def test_rezepte_und_aktiv_ueberstehen_neustart(self):
        n = kern(self.pfad)
        a = anlegen(n, bohne="Huila", ziel_von_s=27, ziel_bis_s=30)
        b = anlegen(n, kurzname="Zweites")
        api(n, "PUT", f"rezepte/{a}", {"notiz": "feiner"})          # geändert: letzte Fassung gilt
        api(n, "POST", f"rezepte/{b}/loeschen")                     # gelöscht bleibt gelöscht
        api(n, "PUT", "rezepte/aktiv", {"id": a})
        n.rezepte.bezug_fertig({"nr": 7, "start_ms": UHR, "dauer_s": 28.0}, a, 94)
        api(n, "PUT", "logbuch/7", {"bewertung": 5})
        api(n, "POST", "logbuch/7/bestes")
        vorher = (api(n, "GET", "rezepte"), api(n, "GET", "logbuch"))
        m = kern(self.pfad)
        self.assertEqual((api(m, "GET", "rezepte"), api(m, "GET", "logbuch")), vorher)
        o = api(m, "GET", "rezepte")[1]
        self.assertEqual((o["aktiv"], o["rezepte"][0]["notiz"], o["rezepte"][0]["bestes_nr"]), (a, "feiner", 7))
        self.assertEqual(anlegen(m), b + 1)

    def test_logbuch_voll_verdraengung(self):
        r = rz.Rezepte(sektoren_logbuch=2)                          # 4080 Byte: 85 Einträge zu 48 Byte
        voll = r.nutzbar_e // rz.E_MIN_GROESSE
        self.assertEqual(r.eintraege_max(), voll)
        i = r.anlegen({"kurzname": "a"})[1]["id"]
        for nr in range(1, voll + 1):
            r.bezug_fertig({"nr": nr, "start_ms": UHR, "dauer_s": 25.0}, i, 94)
        r.eintrag_aendern(1, {"bewertung": 5})
        r.bestes(1)
        r.eintrag_aendern(2, {"bewertung": 3})
        r.eintrag_aendern(4, {"bewertung": 1})
        self.assertEqual(len(r.logbuch), voll)
        r.bezug_fertig({"nr": voll + 1, "start_ms": UHR, "dauer_s": 25.0}, i, 94)
        self.assertNotIn(3, r.logbuch)                               # ältester unbewerteter
        self.assertTrue({1, 2, 4} <= set(r.logbuch))
        # nur noch bewertete: der älteste bewertete fällt, nie „bestes“, Speichern nie abgelehnt
        for nr in range(5, voll + 2):
            r.eintrag_aendern(nr, {"bewertung": 2})
        r.bezug_fertig({"nr": voll + 2, "start_ms": UHR, "dauer_s": 25.0}, i, 94)
        self.assertIn(1, r.logbuch)
        self.assertNotIn(2, r.logbuch)
        self.assertIn(voll + 2, r.logbuch)
        self.assertLessEqual(r.e_bytes(), r.nutzbar_e)


# ------------------------------------------------------------------ Task 3: Logbuch
class Logbuch(unittest.TestCase):
    def test_bezug_mit_aktivem_rezept_erzeugt_eintrag(self):
        lg, r = logik_mit_rezepten(), regeln()
        i = lg.rezepte.anlegen({"kurzname": "a"})[1]["id"]
        lg.rezepte.aktiv_setzen({"id": i})
        lg.schritt(UHR, eingang(), {}, "ok", r)
        lauf(lg, UHR + 1000, 27, r, soll=94)
        e = lg.rezepte.eintraege({})[1]["eintraege"]
        self.assertEqual(len(e), 1)
        self.assertEqual((e[0]["rezept_id"], e[0]["dauer_s"], e[0]["kaffee_soll"], e[0]["start_ms"]),
                         (i, 27.0, 94, UHR + 1000))

    def test_bezug_ohne_aktives_rezept_rezept_id_null(self):
        lg, r = logik_mit_rezepten(), regeln()
        lg.schritt(UHR, eingang(), {}, "ok", r)
        lauf(lg, UHR + 1000, 27, r)
        self.assertIsNone(lg.rezepte.eintraege({})[1]["eintraege"][0]["rezept_id"])

    def test_soll_unbekannt_bleibt_null(self):
        lg, r = logik_mit_rezepten(), regeln()
        lg.schritt(UHR, eingang(), {}, "ok", r)
        lauf(lg, UHR + 1000, 27, r, soll=None)
        self.assertIsNone(lg.rezepte.eintraege({})[1]["eintraege"][0]["kaffee_soll"])

    def test_uhr_ungestellt_start_ms_null_und_gespeichert(self):
        lg, r = logik_mit_rezepten(), regeln()
        ohne_uhr = 36000000                    # 1.1.1970 10:00: Uhr nicht gestellt
        lg.schritt(ohne_uhr, eingang(), {}, "ok", r)
        lauf(lg, ohne_uhr + 1000, 27, r)
        e = lg.rezepte.eintraege({})[1]["eintraege"]
        self.assertEqual((len(e), e[0]["start_ms"]), (1, None))

    def test_nur_klasse_bezug(self):
        lg, r = logik_mit_rezepten(), regeln()
        lg.schritt(UHR, eingang(), {}, "ok", r)
        ms = UHR + 1000
        for d in (4, 75, 27):                 # Spülen, Wasser, Bezug
            ms = lauf(lg, ms, d, r)[1] + 300000
        e = lg.rezepte.eintraege({})[1]["eintraege"]
        self.assertEqual([x["dauer_s"] for x in e], [27.0])

    def test_ergaenzen_aendert_nur_gesendete_felder(self):
        r = rz.Rezepte()
        i = r.anlegen({"kurzname": "a"})[1]["id"]
        r.bezug_fertig({"nr": 3, "start_ms": UHR, "dauer_s": 28.0}, i, 94)
        st, o = r.eintrag_aendern(3, {"dosis_g": 18.5, "notiz": "sauer"})
        self.assertEqual((st, o["dosis_g"], o["notiz"], o["ausbeute_g"], o["mahlgrad"], o["rezept_id"]),
                         (200, 18.5, "sauer", None, None, i))
        st, o = r.eintrag_aendern(3, {"bewertung": 4, "rezept_id": None})
        self.assertEqual((o["dosis_g"], o["bewertung"], o["rezept_id"]), (18.5, 4, None))
        st, o = r.eintrag_aendern(3, {"bewertung": 6, "dauer_s": 1, "rezept_id": 99})
        self.assertEqual(o["felder"], {"bewertung": "1 bis 5", "dauer_s": "nicht änderbar",
                                       "rezept_id": "Rezept gibt es nicht"})
        self.assertEqual(r.eintrag_aendern(4, {})[0], 404)

    def test_bestes_uebernimmt_nur_gesetzte_felder_ziel_bleibt(self):
        r = rz.Rezepte()
        i = r.anlegen({"kurzname": "a", "dosis_g": 18, "mahlgrad": "12", "ziel_von_s": 27, "ziel_bis_s": 30,
                       "kaffee_soll": 93})[1]["id"]
        r.bezug_fertig({"nr": 5, "start_ms": UHR, "dauer_s": 33.0}, i, 95)
        r.eintrag_aendern(5, {"ausbeute_g": 40})
        st, o = r.bestes(5)
        self.assertEqual((st, o["bestes_nr"], o["dosis_g"], o["ausbeute_g"], o["mahlgrad"], o["kaffee_soll"],
                          o["ziel_von_s"], o["ziel_bis_s"]), (200, 5, 18, 40, "12", 95, 27, 30))
        r.bezug_fertig({"nr": 6, "start_ms": UHR, "dauer_s": 33.0}, 0, None)
        self.assertEqual(r.bestes(6)[0], 409)          # gehört zu keinem Rezept

    def test_geloeschtes_rezept_eintrag_bleibt(self):
        r = rz.Rezepte()
        i = r.anlegen({"kurzname": "a"})[1]["id"]
        r.bezug_fertig({"nr": 2, "start_ms": UHR, "dauer_s": 28.0}, i, 94)
        r.loeschen(i)
        e = r.eintraege({})[1]["eintraege"]
        self.assertEqual((len(e), e[0]["rezept_id"]), (1, i))   # die Web zeigt „Rezept gelöscht“


# ------------------------------------------------------------------ Task 4: Bewertung und Gramm
class Bewertung(unittest.TestCase):
    def test_bewertung_aus_rezeptfenster(self):
        lg, r = logik_mit_rezepten(), regeln()
        i = lg.rezepte.anlegen({"kurzname": "a", "ziel_von_s": 20, "ziel_bis_s": 24})[1]["id"]
        lg.rezepte.aktiv_setzen({"id": i})
        lg.schritt(UHR, eingang(), {}, "ok", r)
        o, ms = lauf(lg, UHR + 1000, 22, r)
        self.assertEqual(lg.bezuege[-1]["bewertung"], "ziel")
        o, ms = lauf(lg, ms + 300000, 27, r)
        self.assertEqual(lg.bezuege[-1]["bewertung"], "lang")    # Rezept ohne „Warnung ab“, Regel nicht gesetzt

    def test_ohne_rezept_und_ohne_regel_keine_bewertung(self):
        lg, r = logik_mit_rezepten(), regeln()
        lg.schritt(UHR, eingang(), {}, "ok", r)
        lauf(lg, UHR + 1000, 27, r)
        self.assertIsNone(lg.bezuege[-1]["bewertung"])

    def test_regel_gilt_wenn_kein_rezept_aktiv(self):
        lg, r = logik_mit_rezepten(), regeln(**{"shot.ziel_von_s": 25, "shot.ziel_bis_s": 30, "shot.warn_ab_s": 35})
        lg.schritt(UHR, eingang(), {}, "ok", r)
        lauf(lg, UHR + 1000, 27, r)
        self.assertEqual(lg.bezuege[-1]["bewertung"], "ziel")
        # Rezept mit Fenster: es gilt, Warnung der Regel dahinter bleibt
        i = lg.rezepte.anlegen({"kurzname": "a", "ziel_von_s": 20, "ziel_bis_s": 22})[1]["id"]
        lg.rezepte.aktiv_setzen({"id": i})
        o, ms = lauf(lg, UHR + 400000, 36, r)
        self.assertEqual(lg.bezuege[-1]["bewertung"], "warnung")

    def test_gramm_summe_aus_eintrag_dann_rezept_sonst_keine(self):
        lg, r = logik_mit_rezepten(), regeln()
        i = lg.rezepte.anlegen({"kurzname": "a", "dosis_g": 18})[1]["id"]
        lg.rezepte.aktiv_setzen({"id": i})
        lg.schritt(UHR, eingang(), {}, "ok", r)
        o, ms = lauf(lg, UHR + 1000, 27, r)
        self.assertEqual(o["bezug.kaffee_g_heute"], 18)                 # Dosis des Rezepts
        lg.rezepte.eintrag_aendern(lg.bezuege[-1]["nr"], {"dosis_g": 19.5})
        o = lg.schritt(ms + 1000, eingang(), {}, "ok", r)
        self.assertEqual(o["bezug.kaffee_g_heute"], 20)                 # Dosis des Eintrags (19,5 → 20)
        lg.rezepte.aktiv_setzen({"id": None})
        o, ms = lauf(lg, ms + 300000, 27, r)
        self.assertIsNone(o["bezug.kaffee_g_heute"])                    # ohne Rezept und ohne Regel: keine
        o = lg.schritt(ms + 1000, eingang(), {}, "ok", dict(r, **{"shot.dosis_doppelt_g": 17}))
        self.assertEqual(o["bezug.kaffee_g_heute"], 36)                 # 19,5 + 17 (Regel)


if __name__ == "__main__":
    unittest.main()
