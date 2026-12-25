"""Shots: „Als Rezept speichern“ aus dem Logbuch (POST /api/v1/logbuch/{nr}/rezept), das Vorbrühen vom Bezugsstart im
Logbuch und die Regel für die Taste „Shots“ – wie n_rezepte.c (rezept_aus_eintrag in firmware/n/test/rezepte_test.c)."""
import unittest

import hilfe  # noqa: F401 (Pfad zum Simulator)
import rezepte as rz
from n_logik import lokal
from test_platine_api import kern as kern_eigen, laufen
from test_rezepte import UHR, api, kern

OHNE_UHR = 1000000
FELDER = ("vorbruehen_an", "vorbruehen_ms", "vorbruehen_pause_ms")


def bezug(r, nr, dauer, soll=93, rezept=0, start=UHR, vorbr=None):
    r.bezug_fertig({"nr": nr, "start_ms": start, "dauer_s": dauer}, rezept, soll, vorbr)


def post(r, nr):
    return r.api("POST", f"logbuch/{nr}/rezept", {}, None)


def aktiv(r, **felder):
    st, o = r.anlegen(dict({"kurzname": "akt"}, **felder))
    assert st == 201, o
    r.aktiv_setzen({"id": o["id"]})
    return o["id"]


def eintrag(r, nr):
    return next(e for e in r.eintraege({})[1]["eintraege"] if e["nr"] == nr)


class AusEintrag(unittest.TestCase):
    def test_neu_mit_allen_feldern_und_zweimal_nur_eins(self):
        r = rz.Rezepte()
        bezug(r, 7, 27.4)
        r.eintrag_aendern(7, {"dosis_g": 18, "ausbeute_g": 38, "mahlgrad": "11"})
        st, o = post(r, 7)
        t = lokal(UHR)
        self.assertEqual(201, st, o)
        self.assertEqual((f"Shot {t:%d.%m %H:%M}", 93, 25, 29, 18.0, 38.0, "11", 7, None, None),
                         (o["kurzname"], o["kaffee_soll"], o["ziel_von_s"], o["ziel_bis_s"], o["dosis_g"], o["ausbeute_g"],
                          o["mahlgrad"], o["bestes_nr"], o["dampf_soll"], o["vorbruehen_an"]))
        st2, o2 = post(r, 7)
        self.assertEqual((200, o["id"]), (st2, o2["id"]))
        l = r.liste_json()
        self.assertEqual((1, None), (len(l["rezepte"]), l["aktiv"]))
        self.assertIsNone(eintrag(r, 7)["rezept_id"])

    def test_schon_gespeichert_gilt_auch_ohne_eintrag(self):
        r = rz.Rezepte()
        bezug(r, 7, 27)
        post(r, 7)
        del r.logbuch[7]
        self.assertEqual(200, post(r, 7)[0])

    def test_fenster_und_menge_des_aktiven_rezepts(self):
        r = rz.Rezepte()
        a = aktiv(r, ziel_von_s=22, ziel_bis_s=35, dosis_g=17, ausbeute_g=34)
        bezug(r, 8, 30, soll=None, rezept=a)
        st, o = post(r, 8)
        self.assertEqual((201, 22, 35, 17.0, 34.0, None),
                         (st, o["ziel_von_s"], o["ziel_bis_s"], o["dosis_g"], o["ausbeute_g"], o["kaffee_soll"]))
        bezug(r, 9, 35.4)   # die Displays zeigen 35: noch im Fenster
        o = post(r, 9)[1]
        self.assertEqual((22, 35), (o["ziel_von_s"], o["ziel_bis_s"]))
        bezug(r, 10, 36.4)  # außerhalb: Dauer ± 2
        o = post(r, 10)[1]
        self.assertEqual((34, 38), (o["ziel_von_s"], o["ziel_bis_s"]))

    def test_ohne_ziel_im_aktiven_rezept_dauer_abgeschnitten_und_begrenzt(self):
        r = rz.Rezepte()
        aktiv(r)
        for nr, dauer, erwartet in ((1, 26.5, (24, 28)),   # die Displays zeigen 26, nicht 27
                                      (2, 5, (10, 11)), (3, 11, (10, 13)), (4, 61, (59, 60))):
            bezug(r, nr, dauer)
            o = post(r, nr)[1]
            self.assertEqual(erwartet, (o["ziel_von_s"], o["ziel_bis_s"]), dauer)

    def test_ohne_uhr_fehlt_und_voll(self):
        r = rz.Rezepte()
        bezug(r, 4, 28, start=OHNE_UHR)
        self.assertEqual("Shot 4", post(r, 4)[1]["kurzname"])
        st, o = post(r, 99)
        self.assertEqual((404, "nicht_gefunden"), (st, o["code"]))
        for _ in range(rz.REZEPTE_MAX - 1):
            r.anlegen({"kurzname": "x"})
        bezug(r, 5, 28)
        st, o = post(r, 5)
        self.assertEqual((409, "voll", "Höchstens 20 Rezepte"), (st, o["code"], o["fehler"]))
        self.assertEqual(404, r.api("GET", "logbuch/5/rezept", {}, None)[0])


class Vorbruehen(unittest.TestCase):
    AN = {"an": True, "ms": 2500, "pause_ms": 3000}

    def test_im_logbuch_nur_wenn_gemerkt(self):
        r = rz.Rezepte()
        bezug(r, 1, 27, vorbr=self.AN)
        bezug(r, 2, 27)
        self.assertEqual((True, 2500, 3000), tuple(eintrag(r, 1)[k] for k in FELDER))
        for k in FELDER:
            self.assertNotIn(k, eintrag(r, 2))
        self.assertNotIn("vorbruehen_an", r.stand()["logbuch"][0], "nur im RAM")

    def test_ins_rezept_vom_bezugsstart(self):
        r = rz.Rezepte()
        bezug(r, 1, 27, vorbr=self.AN)
        bezug(r, 2, 27, vorbr={"an": False, "ms": 2500, "pause_ms": 3000})
        self.assertEqual((True, 2500, 3000), tuple(post(r, 1)[1][k] for k in FELDER))
        self.assertEqual((False, None, None), tuple(post(r, 2)[1][k] for k in FELDER))

    def test_nur_die_letzten_32(self):
        r = rz.Rezepte()
        for nr in range(1, 34):
            bezug(r, nr, 27, vorbr=self.AN)
        self.assertNotIn("vorbruehen_an", eintrag(r, 1))
        self.assertIn("vorbruehen_an", eintrag(r, 2))

    def test_maschine_merkt_beim_bezugsstart(self):
        k = kern_eigen("bereit", platine="eigen")
        k.platine_regel.einst.update(vorbruehen_an=1, vorbruehen_ms=2000, vorbruehen_pause_ms=3000)
        laufen(k, 1)
        self.assertEqual(200, k.api("POST", "/api/v1/sim", {}, {"aktion": "bezug", "dauer_s": 30})[0])
        laufen(k, 2)
        k.platine_regel.einst.update(vorbruehen_ms=4000)   # Wechsel während des Bezugs zählt nicht
        laufen(k, 40)
        e = k.api("GET", "/api/v1/logbuch", {}, None)[1]["eintraege"][0]
        self.assertEqual((True, 2000, 3000), tuple(e.get(f) for f in FELDER))
        st, o = k.api("POST", f"/api/v1/logbuch/{e['nr']}/rezept", {}, None)
        self.assertEqual((201, True, 2000), (st, o["vorbruehen_an"], o["vorbruehen_ms"]))

    def test_nach_neustart_das_aktuelle(self):
        k = kern_eigen("bereit", platine="eigen")
        k.platine_regel.einst.update(vorbruehen_an=1, vorbruehen_ms=3500, vorbruehen_pause_ms=1500)
        laufen(k, 1)
        k.rezepte.bezug_fertig({"nr": 1, "start_ms": UHR, "dauer_s": 27}, 0, 93)
        st, o = k.api("POST", "/api/v1/logbuch/1/rezept", {}, None)
        self.assertEqual((201, True, 3500, 1500), (st,) + tuple(o[f] for f in FELDER))


class TasteShots(unittest.TestCase):
    def test_regel_ab_werk_an_und_abschaltbar(self):
        n = kern()
        self.assertEqual("an", api(n, "GET", "regeln")[1]["anzeige.shots_taste"])
        self.assertEqual(200, api(n, "PUT", "regeln", {"anzeige.shots_taste": "aus"})[0])
        self.assertEqual("aus", api(n, "GET", "regeln")[1]["anzeige.shots_taste"])


if __name__ == "__main__":
    unittest.main()
