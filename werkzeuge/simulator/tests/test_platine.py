"""Trägerplatine (leitung.platine): Originalsoftware oder eigene Software auf der Originalplatine, Felder und Regeln wie in N.

Die Erkennung selbst prüft firmware/n/test/platine_test.c am echten Kern; hier geht es um das, was die Web-App sieht:
Felder wie n_api.c, Quelle nach Wahl und Gehörtem, und dass auf der Originalplatine nichts von der Ersatzplatine erscheint.
"""
import re
import unittest

import hilfe
from kern import N, NUR_ORIGINALSOFTWARE, PLATINE_LEER
from regel import Regel, Z

START = 1796805720000
WURZEL = hilfe.SIM.parent.parent
N_API = WURZEL / "firmware" / "n" / "components" / "n_kern" / "src" / "n_api.c"
WEB = WURZEL / "firmware" / "n" / "web"


def kern(platine=None, regel=None) -> N:
    k = N(hilfe.demo(), hilfe.demo(), "3", None, 1.0, None, START, 58, None, regel, platine)
    k._zustand_bauen()   # im Betrieb jeder Takt
    return k


def laufen(k: N, sekunden: float):
    for _ in range(int(sekunden * 10)):
        k.tick(0.1)


def spricht(k: N, was: str):
    k._sim({"aktion": "platine", "spricht": was})


class Platine(unittest.TestCase):
    def test_felder_wie_firmware(self):
        q = N_API.read_text(encoding="utf-8")
        block = q[q.index('nj_key(j, "platine");'):]
        block = block[:block.index("nj_obj_ende(j);")]
        self.assertEqual(re.findall(r'nj_k[sbi]\(j, "([a-z_]+)"', block), list(PLATINE_LEER))
        self.assertEqual(list(kern("original").system()["leitung"]["platine"]), list(PLATINE_LEER))

    def test_nur_auf_der_traegerplatine(self):
        self.assertNotIn("platine", kern().system()["leitung"])
        k = kern(regel="bereit")
        self.assertNotIn("platine", k.system()["leitung"])
        self.assertEqual(k.zustand_web["regel"]["geraet"], "ersatzplatine")

    def test_wechsel_in_beide_richtungen(self):
        k = kern("original")
        self.assertNotIn("regel", k.zustand_web)
        spricht(k, "eigen")
        self.assertEqual(k.zustand_web["regel"]["geraet"], "originalplatine")
        self.assertEqual(k.system()["leitung"]["platine"]["quelle"], "eigen")
        spricht(k, "nichts")   # Quelle bleibt, bis eine andere Software zu hören ist
        self.assertIn("regel", k.zustand_web)
        self.assertFalse(k.zustand_web["regel"]["verbunden"])
        self.assertIsNone(k.system()["leitung"]["platine"]["erkannt"])
        spricht(k, "original")
        self.assertNotIn("regel", k.zustand_web)
        self.assertEqual(k.system()["leitung"]["platine"]["quelle"], "original")

    def test_feste_wahl(self):
        k = kern("original")
        self.assertEqual(k.api("PUT", "/api/v1/regeln", {}, {"platine.software": "eigen"})[0], 200)
        k._zustand_bauen()
        p = k.system()["leitung"]["platine"]
        self.assertEqual((p["wahl"], p["quelle"], p["erkannt"]), ("eigen", "eigen", None))
        self.assertEqual(k.api("PUT", "/api/v1/regeln", {}, {"platine.software": "irgendwas"})[0], 400)

    def test_an_cn4(self):
        """Trägerplatine an CN4: nur die eigene Software, die Einstellung platine.software zählt dort nicht (main/leitung.c)."""
        k = kern("cn4")
        s = k.system()["leitung"]
        self.assertEqual((s["bruecke"]["betrieb"], s["platine"]["wahl"], s["platine"]["quelle"]), ("cn4", "eigen", "eigen"))
        self.assertEqual(k.zustand_web["regel"]["geraet"], "originalplatine")
        self.assertEqual(k.api("PUT", "/api/v1/regeln", {}, {"platine.software": "original"})[0], 200)
        k._zustand_bauen()
        self.assertEqual(k.system()["leitung"]["platine"]["quelle"], "eigen")
        spricht(k, "original")   # falsch gesteckt: nichts davon kommt an
        self.assertFalse(k.zustand_web["regel"]["verbunden"])
        self.assertIsNone(k.system()["leitung"]["platine"]["erkannt"])
        self.assertIsNone(k.werte["kessel.kaffee.ist"]["wert"])

    def test_betrieb_wie_firmware(self):
        c = (WURZEL / "firmware/n/main/leitung.c").read_text(encoding="utf-8")
        self.assertEqual({"cn4", "durchreichen", "eigenes_dwin"}, set(re.findall(r'"(\w+)"', re.search(r"i->betrieb = (.*?);", c).group(1))))

    def test_nichts_von_der_ersatzplatine(self):
        k = kern("eigen")
        for methode, pfad in (("GET", "regel/stm32"), ("POST", "regel/stm32/update")):
            status, o = k.api(methode, "/api/v1/" + pfad, {}, {})
            self.assertEqual((status, o["code"]), (404, "kein_stm32"), pfad)
        self.assertEqual(k.api("GET", "/api/v1/mini/status", {}, None)[0], 404)
        r = k.zustand_web["regel"]
        self.assertIsNone(r["strom_ma"]["maschine"])
        self.assertEqual(r["druck_mbar"], [None, None, None])
        self.assertEqual(r["sonden"]["leck"], "aus")
        ids = {w["id"] for w in k.api("GET", "/api/v1/regel/diagnose", {}, None)[1]["warnungen"]}
        self.assertLessEqual(ids, {"diag_neustarts", "diag_fehler", "diag_fuellventil", "diag_nachfuellen", "diag_zulauf"})
        e = kern(regel="bereit")   # Gegenprobe: auf der Ersatzplatine ist alles da
        self.assertEqual(e.api("GET", "/api/v1/regel/stm32", {}, None)[0], 200)
        self.assertEqual(e.api("GET", "/api/v1/mini/status", {}, None)[0], 200)

    def test_uhr_nur_von_der_originalsoftware(self):
        """Der Regelrechner meldet weder Uhr noch Seite oder Wochentag (ABGEBILDET in n_regel_kern.c): dort kein Wert."""
        c = (WURZEL / "firmware/n/components/n_kern/src/n_regel_kern.c").read_text(encoding="utf-8")
        abgebildet = {x.lower() for x in re.findall(r"RP_W_(\w+)", re.search(r"ABGEBILDET\[\] = \{(.*?)\};", c, re.S).group(1))}
        self.assertGreater(len(abgebildet), 10)
        self.assertFalse(abgebildet & {i.replace(".", "_") for i in NUR_ORIGINALSOFTWARE})
        o, e = kern("original"), kern("eigen")
        for k in (o, e):
            laufen(k, 3)
        for i in ("maschine.uhr", "maschine.wochentag"):
            self.assertIsNotNone(o.werte[i]["wert"], i)
        for i in NUR_ORIGINALSOFTWARE:
            self.assertIn(i, o.werte)
            self.assertIsNone(e.werte[i]["wert"], i)

    def test_lecksensor_ab_1_21(self):
        """Die Tanksonde als Lecksensor: nur bei Festwasser und eingeschaltet (or_kern.c, sonden_100ms)."""
        for quelle, an, aktiv, leck in ((0, 0, False, "aus"), (0, 1, False, "trocken"), (0, 1, True, "nass"), (1, 1, False, "aus")):
            r = Regel("bereit", 1.0, geraet="originalplatine")
            self.assertIn("leck_an", r.kennt)
            self.assertNotIn("leck_trocken", r.kennt)
            r.einst.update(wasserquelle=quelle, leck_an=an)
            if aktiv:
                r._sim({"fehler": 14})
                self.assertEqual(r.zustand, Z["fehler"])
            self.assertEqual(r.json()["sonden"]["leck"], leck, (quelle, an, aktiv))
            self.assertEqual(r.json()["sonden"]["tank"], "nass" if quelle else "aus")

    def test_fehlerzaehler_ohne_lecksensor(self):
        for art, an, da in (("originalplatine", 0, False), ("originalplatine", 1, True), ("ersatzplatine", 0, True)):
            r = Regel("bereit", 1.0, geraet=art)
            r.einst["leck_an"] = an
            d = r.api("GET", "regel/diagnose", {}, None, "web", None)[1]
            self.assertEqual(da, 14 in [f["nr"] for f in d["fehler"]], art)
            self.assertIn(5, [f["nr"] for f in d["fehler"]])

    def test_ohne_sendefreigabe(self):
        k = kern("eigen")
        k._sim({"aktion": "platine", "spricht": "eigen", "freigabe": False})
        self.assertFalse(k.zustand_web["regel"]["senden"])
        self.assertIsNone(k.api("GET", "/api/v1/regel/einstellungen/soll_kaffee", {}, None)[1]["wert"])
        for methode, pfad, koerper in (("POST", "regel/befehl", {"befehl": "standby"}), ("PUT", "regel/einstellungen/soll_kaffee", {"wert": 9300})):
            status, o = k.api(methode, "/api/v1/" + pfad, {}, koerper)
            self.assertEqual((status, o["code"]), (409, "sendefreigabe"), pfad)

    def test_nur_mithoeren(self):
        """Ohne Sendefreigabe: Befehle an die Maschine sofort mit Grund ablehnen, Internes geht weiter, Zustand sagt es."""
        grund = "Senden an die Maschine ist nicht freigegeben"
        for spricht in ("original", "eigen"):
            k = kern(spricht)
            self.assertTrue(k.zustand_web["verbindung"]["senden"])
            k._sim({"aktion": "platine", "spricht": spricht, "freigabe": False})
            laufen(k, 1)
            z = k.zustand_web
            self.assertIs(z["verbindung"]["senden"], False, spricht)
            for art in ("standby", "soll_kaffee", "soll_dampf", "eco"):
                self.assertEqual((z["absichten"][art]["verfuegbar"], z["absichten"][art]["grund"]), (False, grund), art)
            status, o = k.api("POST", "/api/v1/absicht", {}, {"art": "standby"})
            self.assertEqual((status, o["fehler"]), (409, grund))
            self.assertEqual(k.abs.laufend(k.ms), [])
            self.assertEqual(k._automatik_frei(), (False, grund))
            self.assertTrue(z["absichten"]["sperre"]["verfuegbar"])
            self.assertEqual(k.api("POST", "/api/v1/absicht", {}, {"art": "sperre", "wert": True})[0], 202)
            k._sim({"aktion": "platine", "spricht": spricht})   # wieder freigegeben
            laufen(k, 1)
            self.assertTrue(k.zustand_web["verbindung"]["senden"])
            self.assertNotEqual(k.zustand_web["absichten"]["standby"]["grund"], grund)

    def test_ohne_antwort_nur_startrahmen(self):
        """Ohne Sendefreigabe antwortet N nicht: Die Originalsoftware bleibt bei ihren Startrahmen, es kommen keine Werte.
        Hängt das Originaldisplay weiter dran (nur mithören), kommen sie."""
        k = kern("original")
        k._sim({"aktion": "platine", "spricht": "original", "freigabe": False})
        laufen(k, 15)
        self.assertEqual(k.modell.sendet(k.ms), "start")
        k = kern("original")
        k._sim({"aktion": "senden", "an": False})
        laufen(k, 15)
        self.assertEqual(k.modell.sendet(k.ms), "ok")
        self.assertIs(k.zustand_web["verbindung"]["senden"], False)
        self.assertEqual(k.verbindung, "ok")

    def test_seiten_nur_ersatzplatine(self):
        """Seiten, die nur die Ersatzplatine beschreiben, fragen ersatzDa und nicht nur regelDa."""
        for name in ("inbetrieb", "anschluesse", "einrichtung"):
            q = (WEB / "seiten" / f"{name}.js").read_text(encoding="utf-8")
            self.assertIn("regelSeite(innen, ersatzDa)", q, name)
        q = (WEB / "seiten" / "regel_einst.js").read_text(encoding="utf-8")
        self.assertIn('art === "fuehler" ? ersatzDa : undefined', q)
        q = (WEB / "seiten" / "einst.js").read_text(encoding="utf-8")
        self.assertIn('const GERAETE = ["licht", "toene", "mini"];', q)
        self.assertIn('regelSeite(() => innen(art), art === "mini" ? regelDa : ersatzDa)', q)


if __name__ == "__main__":
    unittest.main()
