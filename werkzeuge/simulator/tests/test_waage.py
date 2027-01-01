"""Funkwaage: Antworten von /api/v1/waage wie main/waage_ws.c und die nachgemachte Waage selbst."""
import base64
import json
import os
import pathlib
import re
import socket
import sys
import time
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import waage  # noqa: E402
from test_platine_api import kern, laufen  # noqa: E402

KERN = pathlib.Path(__file__).resolve().parents[3] / "firmware/n/components/n_kern/src"

QUELLE = (pathlib.Path(__file__).resolve().parents[3] / "firmware/n/main/waage_ws.c").read_text(encoding="utf-8")


QUELLE2 = (pathlib.Path(__file__).resolve().parents[3] / "firmware/n/main/waage_zwei.c").read_text(encoding="utf-8")


class Dosis(unittest.TestCase):
    """Zweite Waage: main/waage_zwei.c"""
    def test_felder_wie_am_geraet(self):
        am_geraet = set(re.findall(r'(?:Add\w+ToObject|\w+_oder_null)\(j, "(\w+)"', QUELLE2)) | {"gefunden", "akku"}   # akku: waage_akku_json()
        am_sieb = set(re.findall(r'(?:Add\w+ToObject|gramm_oder_null)\(e, "(\w+)"', QUELLE2[QUELLE2.index('"siebtraeger");'):QUELLE2.index('"ruhig"')]))
        self.assertEqual(am_sieb, set(waage.WaageDosis().post({"aktion": "siebtraeger", "name": "A", "g": 400})[1]["siebtraeger"][0]))
        self.assertEqual(am_geraet - {"stapel_frei"}, set(waage.WaageDosis().stand()))

    def test_wiegen(self):
        d = waage.WaageDosis()
        self.assertEqual("aus", d.post({"aktion": "wiegen"})[1]["zustand"])
        self.assertEqual(400, d.post({"aktion": "leer"})[0], "die gibt es nicht mehr")
        d.post({"aktion": "suchen"})
        d.suche_ab -= waage.SUCHE_S
        self.assertEqual({"waage", "hds"}, {f["art"] for f in d.stand()["gefunden"]}, "kein Direktfunk")
        self.assertEqual(200, d.post({"aktion": "einrichten", "name": "Kaffeewaage"})[0])
        self.assertEqual("ruht", d.stand()["zustand"], "ohne offenes Blatt nicht verbunden")
        d.post({"aktion": "wiegen"})
        d.seit -= 1
        d.brutto = 450.0
        self.assertEqual((450.0, 450.0, True), tuple(d.stand()[k] for k in ("brutto_g", "netto_g", "ruhig")))
        self.assertEqual((450.0, 1), (lambda a: (a["leer_g"], a["sieb"]))(d.post({"aktion": "siebtraeger", "name": "Bodenlos", "g": 450.0})[1]))
        d.brutto = 468.3
        self.assertEqual(18.3, d.stand()["netto_g"])
        d.brutto = 18.3
        self.assertEqual(18.3, d.stand()["netto_g"], "Siebträger tariert")
        d.bis = 0
        self.assertEqual(("ruht", None), tuple(d.stand()[k] for k in ("zustand", "netto_g")))
        self.assertEqual((False, 450.0), tuple(d.post({"aktion": "entfernen"})[1][k] for k in ("eingerichtet", "leer_g")))

    def test_siebtraeger(self):
        """Wie sieb() in waage_zwei.c und nbr_deuten() in n_brauen.c"""
        d = waage.WaageDosis()
        neu = lambda name, g, **k: d.post({"aktion": "siebtraeger", "name": name, "g": g, **k})
        self.assertEqual((None, None, []), tuple(d.stand()[k] for k in ("leer_g", "sieb", "siebtraeger")))
        self.assertEqual([1, 2], [e["id"] for e in (neu("Bodenlos", 410), neu("2er", 600))[1][1]["siebtraeger"]])
        for g in (49, 2001, "410", True, None):
            self.assertEqual((422, "g"), (lambda a: (a[0], a[1]["code"]))(neu("x", g)), g)
        for name in ("", "x" * 17, 7):
            self.assertEqual((422, "name"), (lambda a: (a[0], a[1]["code"]))(neu(name, 400)), name)
        self.assertEqual((422, 404), (d.post({"aktion": "siebtraeger", "name": "ohne g"})[0], neu("x", 400, id=9)[0]))
        self.assertEqual({"id": 2, "name": "2er Auslauf", "leer_g": 600}, d.post({"aktion": "siebtraeger", "id": 2, "name": "2er Auslauf"})[1]["siebtraeger"][1])
        d.ziel, d.bis = {"name": "K", "adresse": "192.0.2.9", "art": "waage"}, time.monotonic() + 99
        d.stand()
        d.seit -= 1
        for brutto, sieb, netto in ((411, 1, 1.0), (428, 1, 18.0), (603, 2, 3.0), (618, 2, 18.0), (18, 1, 18.0)):
            d.brutto = brutto
            self.assertEqual((sieb, netto), tuple(d.stand()[k] for k in ("sieb", "netto_g")), brutto)
        self.assertEqual([2], [e["id"] for e in d.post({"aktion": "siebtraeger_loeschen", "id": 1})[1]["siebtraeger"]])
        self.assertEqual(404, d.post({"aktion": "siebtraeger_loeschen", "id": 1})[0])
        for i in range(5):
            self.assertEqual(200, neu(str(i), 300 + i)[0])
        self.assertEqual((409, "voll"), (lambda a: (a[0], a[1]["code"]))(neu("zu viel", 400)))


class EigenerName(unittest.TestCase):
    """aktion „name“ bei beiden Waagen: waage_name_neu() in main/waage_ws.c. Der Gerätename bleibt, an ihm hängt die Suche"""
    def test_setzen_und_zuruecksetzen(self):
        for w in (waage.WaageRest(), waage.WaageDosis()):
            with self.subTest(type(w).__name__):
                setzen = lambda n: w.post({"aktion": "name", "name": n})
                self.assertIsNone(w.stand()["eigener_name"])
                self.assertEqual((404, "name"), (lambda a: (a[0], a[1]["code"]))(setzen("Nano")), "ohne Waage")
                w.post({"aktion": "suchen"})
                w.suche_ab -= waage.SUCHE_S
                eins, zwei = [f["name"] for f in w.stand()["gefunden"] if f["art"] != "direkt"][:2]
                w.post({"aktion": "einrichten", "name": eins})
                self.assertEqual((eins, "Kleine Waage"), tuple(setzen("Kleine Waage")[1][k] for k in ("name", "eigener_name")))
                for n in ("x" * 17, "a\nb", 7):
                    self.assertEqual((422, "name"), (lambda a: (a[0], a[1]["code"]))(setzen(n)), n)
                self.assertEqual("Kleine Waage", w.post({"aktion": "einrichten", "name": eins})[1]["eigener_name"], "dieselbe noch einmal")
                self.assertIsNone(w.post({"aktion": "einrichten", "name": zwei})[1]["eigener_name"], "eine andere")
                setzen("Ä" * 16)
                for leer in ("", None):
                    self.assertIsNone(setzen(leer)[1]["eigener_name"])
                setzen("Nano")
                w.post({"aktion": "entfernen"})
                self.assertIsNone(w.stand()["eigener_name"])


class Rest(unittest.TestCase):
    def test_felder_wie_am_geraet(self):
        am_geraet = set(re.findall(r'(?:Add\w+ToObject|text_oder_null)\(j, "(\w+)"', QUELLE))
        self.assertEqual(am_geraet - {"stapel_frei", "direktfunk"}, set(waage.WaageRest().stand()))
        self.assertIn("waage_akku_json(j,", QUELLE2)

    def test_ab_werk_aus(self):
        s = waage.WaageRest().stand()
        self.assertFalse(s["eingerichtet"])
        self.assertEqual("aus", s["zustand"])

    def test_einrichten(self):
        w = waage.WaageRest()
        self.assertEqual(422, w.post({"aktion": "einrichten", "name": "gibt es nicht"})[0])
        self.assertEqual(422, w.post({"aktion": "einrichten", "adresse": "8.8.8.8"})[0])
        self.assertEqual(409, w.post({"aktion": "tara"})[0])
        self.assertEqual(202, w.post({"aktion": "suchen"})[0])
        self.assertTrue(w.stand()["sucht"])
        w.suche_ab -= waage.SUCHE_S
        name = w.stand()["gefunden"][0]["name"]
        self.assertEqual(200, w.post({"aktion": "einrichten", "name": name})[0])
        w.seit -= 2
        self.assertTrue(w.stand()["verbunden"])
        self.assertEqual(202, w.post({"aktion": "tara"})[0])
        self.assertEqual(422, w.post({"aktion": "einrichten", "adresse": "192.0.2.70", "art": "x"})[0])
        self.assertEqual("hds", w.post({"aktion": "einrichten", "adresse": "192.0.2.70", "art": "hds"})[1]["art"])
        w.post({"aktion": "einrichten", "adresse": "192.0.2.99"})
        w.seit -= 2
        self.assertEqual("nicht_erreichbar", w.stand()["zustand"])
        self.assertFalse(w.post({"aktion": "entfernen"})[1]["eingerichtet"])

    def test_direktfunk(self):
        """Dieselbe Waage kann im WLAN und im Direktfunk gefunden werden: art und adresse entscheiden"""
        w = waage.WaageRest()
        fund = next(f for f in waage.FUNDE if f["art"] == "direkt")
        falsch = {"aktion": "einrichten", "name": fund["name"], "art": "waage"}
        self.assertEqual(422, w.post(falsch)[0])
        self.assertEqual(422, w.post({**falsch, "art": "direkt", "adresse": "02:00:00:00:00:11"})[0])
        s = w.post({**falsch, "art": "direkt", "adresse": fund["adresse"]})[1]
        self.assertEqual(("direkt", None, fund["adresse"]), (s["art"], s["port"], s["adresse"]))
        self.assertEqual(set(re.findall(r'cJSON_Add\w+\(d, "(\w+)"', QUELLE)), set(s["direktfunk"]))


def funktion(datei, kopf):
    """Rumpf einer C-Funktion: bis zur schließenden Klammer am Zeilenanfang"""
    q = (KERN / datei).read_text(encoding="utf-8")
    q = q[q.index("\n" + kopf):]
    return q[:q.index("\n}\n")]


FELD = r'(?:nj_k\w*|gramm|dosis_json)\(j, "(\w+)"'


class Live(unittest.TestCase):
    """regel.waage und das Logbuch im Simulator wie n_waage_kern.c"""

    def setUp(self):
        self.k = kern("bereit", platine="eigen")
        laufen(self.k, 1)

    def api(self, methode, pfad, k=None, status=200):
        try:
            st, o = self.k.api(methode, "/api/v1/" + pfad, {}, k)
        except Exception as e:  # noqa: BLE001 - der Server macht daraus die Antwort
            st, o = getattr(e, "status", repr(e)), {}
        self.assertEqual(status, st, o)
        return o

    def einrichten(self):
        self.api("POST", "waage", {"aktion": "einrichten", "name": "Kaffeewaage"})
        self.k.waage.seit -= 2

    def waage(self):
        return self.api("GET", "zustand")["regel"]["waage"]

    def eintrag(self):
        return self.api("GET", "logbuch")["eintraege"][0]

    def test_felder_wie_im_kern(self):
        soll = set(re.findall(FELD, funktion("n_waage_kern.c", "void nwk_json(") + funktion("n_diag.c", "void ndg_waage_json(")))
        ist = self.waage()
        self.assertEqual(soll, set(ist) | set(ist["ende"]))
        self.assertEqual(set(ist), set(self.api("GET", "regel/waage")))

    def test_ohne_waage_bleibt_alles(self):
        self.api("POST", "sim", {"aktion": "bezug", "dauer_s": 25})
        laufen(self.k, 10)
        w = self.waage()
        self.assertEqual((None, None, False, "aus"), (w["quelle"], w["netto_g"], w["beenden"], w["ende"]["art"]))
        laufen(self.k, 25)
        self.assertNotIn("waage", self.eintrag())

    def test_ohne_waage_nach_zeit(self):
        self.api("PUT", "regeln", {"shot.ende_art": "zeit", "shot.ende_s": 20})
        laufen(self.k, 1)
        self.api("POST", "sim", {"aktion": "bezug", "dauer_s": 60})
        laufen(self.k, 32)
        e = self.eintrag()
        self.assertEqual("zeit", e["waage"]["beendet"])
        self.assertIsNone(e["waage"]["gewicht_g"])
        self.assertAlmostEqual(20, e["dauer_s"], delta=1.5)

    def test_eingebaute_waage_der_platine(self):
        """POST /sim {"aktion": "waage", "platine": true}: die Waage sitzt fest auf der Ersatzplatine. Ohne
        eingerichtete Funkwaage meldet sie „platine“ und liefert Gewicht wie eine verbundene Waage."""
        self.api("POST", "sim", {"aktion": "waage", "platine": True})
        laufen(self.k, 1)
        w = self.waage()
        self.assertEqual(("platine", True, "an"), (w["quelle"], w["da"], w["stand"]))
        self.api("POST", "sim", {"aktion": "bezug", "dauer_s": 60})
        laufen(self.k, 20)
        w = self.waage()
        self.assertTrue(w["bezug"] and w["netto_g"] > 10 and w["fluss_gs"] > 1, w)
        # Eine eingerichtete Funkwaage gewinnt
        self.einrichten()
        laufen(self.k, 1)
        self.assertEqual("funk", self.waage()["quelle"])
        self.api("POST", "waage", {"aktion": "entfernen"})
        laufen(self.k, 1)
        self.assertEqual("platine", self.waage()["quelle"])
        # Ohne das Feld bleibt jede Antwort wie vorher
        self.api("POST", "sim", {"aktion": "waage", "platine": False})
        laufen(self.k, 1)
        w = self.waage()
        self.assertEqual((None, False, None), (w["quelle"], w["da"], w["stand"]))
        self.api("POST", "sim", {"aktion": "waage", "platine": 1}, 400)

    def test_nach_gewicht(self):
        self.einrichten()
        self.api("PUT", "regeln", {"shot.ende_art": "gewicht", "shot.ausbeute_g": 30, "shot.dosis_doppelt_g": 15})
        laufen(self.k, 1)
        self.api("POST", "sim", {"aktion": "bezug", "dauer_s": 60})
        laufen(self.k, 20)
        w = self.waage()
        self.assertTrue(w["bezug"] and w["netto_g"] > 10 and w["fluss_gs"] > 1 and w["stopp_in_s"] > 0, w)
        for _ in range(40):
            laufen(self.k, 0.5)
            if not self.waage()["bezug"]:
                break
        laufen(self.k, 1)
        self.assertNotIn("waage", self.eintrag(), "das Gewicht kommt erst nach dem Nachtropfen")
        self.assertIsNotNone(self.waage()["netto_g"])
        laufen(self.k, 8)
        self.assertIsNone(self.waage()["netto_g"])
        e = self.eintrag()
        self.assertEqual(set(re.findall(FELD, funktion("n_rezepte.c", "static void eintrag_waage_json("))) - {"waage"}, set(e["waage"]))
        self.assertEqual("gewicht", e["waage"]["beendet"])
        self.assertAlmostEqual(30, e["waage"]["gewicht_g"], delta=0.8)
        k = self.api("GET", f"logbuch/{e['nr']}/kurve")
        self.assertEqual(0.5, k["abstand_s"])
        self.assertAlmostEqual(e["waage"]["gewicht_g"], k["gewicht_g"][-1], delta=0.5)
        self.api("GET", "logbuch/999/kurve", status=404)

    def test_von_hand_weit_vor_dem_ziel(self):
        """Wie in rezepte_test.c und diag_test.c: Ein Ristretto ist nicht „im Ziel“, nur weil die Zeit passt"""
        self.einrichten()
        for ziel_g, bis, soll in ((60, 30, None), (18, 30, "ziel"), (60, 14, "lang")):
            self.api("PUT", "regeln", {"shot.ende_art": "aus", "shot.ausbeute_g": ziel_g, "shot.ziel_von_s": 10, "shot.ziel_bis_s": bis})
            laufen(self.k, 1)
            nr = self.k.logik.nr
            self.api("POST", "sim", {"aktion": "bezug", "dauer_s": 20})
            for _ in range(80):
                laufen(self.k, 0.5)
                if self.k.logik.nr > nr:
                    break
            for s in (0.5, 10):       # gleich nach dem Hebel und mit der Wiegung im Logbuch
                laufen(self.k, s)
                self.assertEqual(soll, self.k.logik.bezuege[-1]["bewertung"], (ziel_g, bis, s, self.eintrag().get("waage")))

    def test_nur_dieser_bezug(self):
        self.einrichten()
        self.api("PUT", "regeln", {"shot.ende_art": "gewicht", "shot.ausbeute_g": 30})
        self.api("POST", "regel/waage", {"aktion": "ziel", "ziel_g": 20})
        self.assertEqual((20, "bezug"), (self.waage()["ziel_g"], self.waage()["ziel_quelle"]))
        self.api("POST", "regel/waage", {"aktion": "von_hand", "an": True})
        laufen(self.k, 1)
        self.api("POST", "sim", {"aktion": "bezug", "dauer_s": 30})
        laufen(self.k, 26)
        self.assertTrue(self.waage()["ziel_erreicht"])
        self.assertTrue(self.waage()["bezug"], "von Hand: niemand sonst beendet ihn")
        laufen(self.k, 12)
        w = self.waage()
        self.assertEqual((30, "regel", False, True), (w["ziel_g"], w["ziel_quelle"], w["von_hand"], w["beenden"]))
        self.api("POST", "regel/waage", {"aktion": "ziel", "ziel_g": 1}, 400)

    def test_brew_ratio(self):
        """Wie test_brew_ratio in firmware/n/test/diag_test.c: gewogene Dosis × Verhältnis, nur für den nächsten Kaffee"""
        self.einrichten()
        self.api("PUT", "regeln", {"shot.ende_art": "gewicht", "shot.ausbeute_g": 36, "shot.dosis_doppelt_g": 18})
        laufen(self.k, 1)
        steht = lambda: tuple(self.waage()[x] for x in ("ziel_g", "ziel_quelle", "dosis_g", "dosis_gemessen"))   # noqa: E731
        dosis = lambda g, status=200: self.api("POST", "regel/waage", {"aktion": "dosis", "g": g}, status)      # noqa: E731
        self.assertEqual((36, "regel", 18, False), steht())
        dosis(18.6)
        self.assertEqual((36, "regel", 18.6, True), steht(), "„Gewicht“ ist ein festes Ziel")
        self.api("PUT", "regeln", {"shot.ende_art": "verhaeltnis"})
        laufen(self.k, 1)
        self.assertEqual((37.2, "dosis", 18.6, True), steht())
        self.assertTrue(self.waage()["beim_bezug"], "der Hebel schaltet die Waage ein")
        for falsch in (9, 26, 0, "18"):
            dosis(falsch, 400)
        self.api("POST", "sim", {"aktion": "bezug", "dauer_s": 5})
        laufen(self.k, 25)
        self.assertEqual((37.2, "dosis", 18.6, True), steht(), "Spülen verbraucht sie nicht")
        self.api("POST", "sim", {"aktion": "bezug", "dauer_s": 60})
        laufen(self.k, 5)
        dosis(17.5, 400)
        laufen(self.k, 60)
        self.assertEqual((37.2, 18.6, True), tuple(self.eintrag()["waage"][x] for x in ("ziel_g", "dosis_g", "dosis_gewogen")))
        self.assertEqual((36, "regel", 18, False), steht())
        dosis(18.3)
        dosis(None)
        self.assertEqual((36, "regel", 18, False), steht())

    def test_gewicht_zaehlt_nicht(self):
        self.einrichten()
        self.api("PUT", "regeln", {"shot.ende_art": "gewicht", "shot.ausbeute_g": 30})
        laufen(self.k, 1)
        self.api("POST", "sim", {"aktion": "bezug", "dauer_s": 32})
        laufen(self.k, 12)
        self.api("POST", "sim", {"aktion": "waage", "grund": "tasse_weg"})
        laufen(self.k, 1)
        self.assertEqual("tasse_weg", self.waage()["gewicht_zaehlt_nicht"])
        laufen(self.k, 26)
        e = self.eintrag()
        self.assertEqual((None, "tasse_weg"), (e["waage"]["beendet"], e["waage"]["gewicht_zaehlt_nicht"]))
        self.assertAlmostEqual(32, e["dauer_s"], delta=1.5)

    def test_geht_mit_dem_bezug_an_und_danach_aus(self):
        self.einrichten()
        self.api("PUT", "regeln", {"shot.ende_art": "gewicht", "shot.ausbeute_g": 30})
        laufen(self.k, 1)
        self.assertEqual("an", self.waage()["stand"])
        self.api("POST", "sim", {"aktion": "bezug", "dauer_s": 20})
        laufen(self.k, 125)
        self.assertEqual("an", self.waage()["stand"])
        laufen(self.k, 20)
        w = self.waage()
        self.assertEqual(("aus", False, None), (w["stand"], w["da"], w["gewicht_g"]))
        journal = len(self.api("GET", "journal")["eintraege"])
        # Der Hebel schaltet sie ein, das erste Gewicht kommt etwas später. Bis dahin ist nichts verloren
        self.api("POST", "sim", {"aktion": "bezug", "dauer_s": 60})
        laufen(self.k, 1)
        w = self.waage()
        self.assertEqual((True, "aus", None, None), (w["bezug"], w["stand"], w["netto_g"], w["gewicht_zaehlt_nicht"]))
        laufen(self.k, 3)
        w = self.waage()
        self.assertEqual(("an", 0, None), (w["stand"], w["netto_g"], w["gewicht_zaehlt_nicht"]))
        laufen(self.k, 40)
        e = self.eintrag()
        self.assertEqual("gewicht", e["waage"]["beendet"])
        self.assertAlmostEqual(30, e["waage"]["gewicht_g"], delta=0.8)
        self.assertFalse([x for x in self.api("GET", "journal")["eintraege"][:-journal] if "Waage" in x["text"]])
        # In der Frist über die App eingeschaltet oder tariert: Sie beginnt neu
        laufen(self.k, 60)
        self.api("POST", "waage", {"aktion": "tara"}, 202)
        laufen(self.k, 100)
        self.assertEqual("an", self.waage()["stand"])
        laufen(self.k, 25)
        self.assertEqual("aus", self.waage()["stand"])
        self.api("POST", "waage", {"aktion": "an"}, 202)
        laufen(self.k, 115)
        self.assertEqual("an", self.waage()["stand"])
        laufen(self.k, 10)
        self.assertEqual("aus", self.waage()["stand"], "von Hand eingeschaltet: dieselbe Frist")
        # Endet der Bezug nach Zeit, lässt der Hebel sie aus
        self.api("PUT", "regeln", {"shot.ende_art": "zeit"})
        self.api("POST", "sim", {"aktion": "bezug", "dauer_s": 20})
        laufen(self.k, 10)
        self.assertEqual("aus", self.waage()["stand"])
        laufen(self.k, 60)
        self.api("PUT", "regeln", {"shot.ende_art": "gewicht"})
        self.api("PUT", "regeln", {"waage.aus_nach_min": 0})
        self.api("POST", "sim", {"aktion": "bezug", "dauer_s": 20})
        laufen(self.k, 400)
        self.assertEqual("an", self.waage()["stand"])
        self.api("POST", "sim", {"aktion": "standby"})
        laufen(self.k, 1)
        self.assertEqual("aus", self.waage()["stand"])

    def test_kein_gewicht_in_den_ersten_6_s(self):
        self.einrichten()
        self.api("PUT", "regeln", {"shot.ende_art": "gewicht", "shot.ausbeute_g": 30})
        self.api("POST", "sim", {"aktion": "waage", "lage": "aus"})
        laufen(self.k, 1)
        self.api("POST", "sim", {"aktion": "bezug", "dauer_s": 32})
        laufen(self.k, 5)
        self.assertIsNone(self.waage()["gewicht_zaehlt_nicht"])
        laufen(self.k, 3)
        self.assertEqual("waage_weg", self.waage()["gewicht_zaehlt_nicht"])
        self.api("POST", "sim", {"aktion": "waage", "lage": None})
        laufen(self.k, 3)
        w = self.waage()
        self.assertEqual(("an", "waage_weg", None), (w["stand"], w["gewicht_zaehlt_nicht"], w["netto_g"]), "zu spät für diesen Bezug")
        laufen(self.k, 40)
        self.assertIsNone(self.eintrag()["waage"]["beendet"])

    def test_gruende_wie_im_kern(self):
        self.assertEqual(set(re.findall(r'"(\w+)"', funktion("n_waage_kern.c", "const char *nwk_grund_text("))), set(waage.GRUENDE))


class Empfehlung(unittest.TestCase):
    """empfehlung() in n_waage.c, nachgerechnet in WaageLive._hinweis() (Paket 02).
    Reine Funktionen, kein Bezug: schnell und ohne Waage-Rauschen."""

    def setUp(self):
        self.k = kern("bereit", platine="eigen")
        self.l = waage.WaageLive(self.k)

    def pruefe(self, end=38.0, gewogen=True, beendet="gewicht", shot=27.0, von_hand=False, von=25, **dosis):
        w = {"dosis_ist": None, "dosis_soll": None, "ziel": 38.0, "zeit": 28.0, "von": von}
        w.update(dosis)
        self.l.wahl, self.l.beendet, self.l.shot, self.l.von_hand = w, beendet, shot, von_hand
        self.l.grund = None
        return self.l._hinweis(end, gewogen)

    def test_dosis_vor_mahlgrad(self):
        self.assertEqual("weniger_kaffee", self.pruefe(dosis_ist=19.5, dosis_soll=18.0), "zu viel Kaffee")
        self.assertEqual("mehr_kaffee", self.pruefe(dosis_ist=16.0, dosis_soll=18.0), "zu wenig Kaffee")
        # 2 g unter dem Rezept und dabei zu langsam: Die Dosis hat Vorrang
        self.assertEqual("mehr_kaffee", self.pruefe(dosis_ist=16.0, dosis_soll=18.0, shot=36.0), "erst die Dosis")

    def test_kleine_abweichung_nichts(self):
        """Erst ab 0,3 g und 3 %, gerechnet in 0,1 g wie im Kern"""
        for ist, soll, erwartet in ((18.2, 18.0, None), (18.4, 18.0, None), (18.5, 18.0, None), (18.6, 18.0, "weniger_kaffee"),
                                    (17.4, 18.0, "mehr_kaffee"), (6.2, 6.0, None), (6.3, 6.0, "weniger_kaffee")):
            with self.subTest(ist=ist, soll=soll):
                self.assertEqual(erwartet, self.pruefe(dosis_ist=ist, dosis_soll=soll))

    def test_nur_zeit(self):
        self.assertIsNone(self.pruefe(dosis_ist=18.0, dosis_soll=18.0), "Zeit im Fenster")
        self.assertEqual("groeber", self.pruefe(dosis_ist=18.0, dosis_soll=18.0, shot=36.0), "28 s + 15 % = 32,2 s")
        self.assertIsNone(self.pruefe(dosis_ist=18.0, dosis_soll=18.0, shot=32.0), "32,0 s sind noch im Fenster")

    def test_bestandsregel(self):
        self.assertEqual("groeber", self.pruefe(beendet="zeit", end=30.0), "nach Zeit und mehr als 10 % fehlen")
        self.assertIsNone(self.pruefe(beendet="zeit", end=36.0), "nach Zeit, Ziel fast getroffen")
        self.assertEqual("feiner", self.pruefe(beendet="gewicht", shot=18.0, von=20), "Zielgewicht vor der kürzesten Zeit")

    def test_abgeschaltet(self):
        """shot.empfehlung = aus: weder Kaffeemehl noch Mahlgrad, auch nicht nach Zeit"""
        self.k.regeln["shot.empfehlung"] = "aus"
        self.assertIsNone(self.pruefe(dosis_ist=16.0, dosis_soll=18.0), "2 g fehlen")
        self.assertIsNone(self.pruefe(shot=36.0), "zu langsam")
        self.assertIsNone(self.pruefe(beendet="zeit", end=30.0), "nach Zeit, zu wenig in der Tasse")

    def test_eigene_schwellen(self):
        """Dieselben Grenzfälle wie in waage_test.c"""
        for prozent, ist, erwartet in ((10, 16.3, None), (10, 16.2, "mehr_kaffee"), (10, 19.7, None), (10, 19.8, "weniger_kaffee"),
                                       (2, 18.3, None), (2, 18.4, "weniger_kaffee")):
            with self.subTest(prozent=prozent, ist=ist):
                self.k.regeln["shot.empfehlung_dosis_prozent"] = prozent
                self.assertEqual(erwartet, self.pruefe(dosis_ist=ist, dosis_soll=18.0))
        self.k.regeln["shot.empfehlung_zeit_prozent"] = 30
        self.assertIsNone(self.pruefe(shot=36.0), "28 s + 30 % = 36,4 s")
        self.assertEqual("groeber", self.pruefe(shot=37.0))

    def test_zaehlt_nicht(self):
        self.assertIsNone(self.pruefe(gewogen=False, dosis_ist=16.0, dosis_soll=18.0), "ohne gültiges Gewicht")
        self.assertIsNone(self.pruefe(beendet=None, shot=36.0), "kein Stopp: der Bezug lief von Hand weiter")
        self.assertIsNone(self.pruefe(von_hand=True, shot=36.0, dosis_ist=18.0, dosis_soll=18.0), "von Hand beendet")
        self.assertIsNone(self.pruefe(dosis_ist=16.0, dosis_soll=None), "keine Menge im Rezept")
        self.assertEqual("groeber", self.pruefe(dosis_ist=None, dosis_soll=18.0, shot=36.0), "nichts vorgemerkt: bleibt der Mahlgrad")
        self.l.grund = "abgelehnt"
        self.assertIsNone(self.l._hinweis(38.0, True), "Stopp abgelehnt")

    def test_ohne_stopp_keine_dosis(self):
        """M1: In n_waage.c steht der Stopp-Guard vor der Dosis. Ohne Stopp gibt es nichts, auch keine Dosis."""
        self.assertIsNone(self.pruefe(beendet=None, dosis_ist=16.0, dosis_soll=18.0), "kein Stopp, 2 g fehlend")
        self.assertIsNone(self.pruefe(beendet=None, dosis_ist=16.0, dosis_soll=18.0, shot=36.0), "weder Dosis noch Mahlgrad")

    def test_ab_tropfen_rechnet_ab_erstem_tropfen(self):
        """H1: _beenden() stoppt bei „tropfen“ ab dem ersten Tropfen, der Hinweis nimmt denselben Maßstab."""
        self.assertIsNone(self.pruefe(dosis_ist=18.0, dosis_soll=18.0, zeit=28.0, shot=35.0, tropfen=True),
                          "35 s Hebelzeit = 28 s ab dem ersten Tropfen: im Fenster")
        self.assertEqual("groeber", self.pruefe(dosis_ist=18.0, dosis_soll=18.0, zeit=28.0, shot=40.0, tropfen=True),
                          "40 − 7 = 33 s ab Tropfen, über 32,2 s")
        self.assertEqual("groeber", self.pruefe(dosis_ist=18.0, dosis_soll=18.0, zeit=28.0, shot=35.0),
                          "ohne „ab Tropfen“ zählt weiter die Hebelzeit")

    def wahl_mit_rezept(self, ziel=None, von_regel=25, tropfen=False):
        """Wahl wie beim Bezugsbeginn: die kürzeste Zeit kommt aus dem aktiven Rezept, sonst aus der Regel.
        Nicht anwenden: Anwenden schreibt das Rezept in die Regeln und hätte damit alles im Griff."""
        r, g = self.k.rezepte, self.k.regeln
        g["shot.ziel_von_s"] = von_regel
        g["shot.ende_ab"] = "tropfen" if tropfen else "hebel"
        g["shot.ende_notgrenze_s"] = 10 if tropfen else 0
        if ziel:
            st, o = r.anlegen({"kurzname": "a", "ziel_von_s": ziel[0], "ziel_bis_s": ziel[1]})
            self.assertEqual(201, st, o)
            r.aktiv_id = o["id"]
        self.l.wahl = self.l._wahl()

    def empfehle(self, shot, **wahl):
        """Bezug nach Gewicht beendet, ohne Dosis: es bleibt der Mahlgrad"""
        self.wahl_mit_rezept(**wahl)
        self.l.beendet, self.l.shot, self.l.grund, self.l.von_hand = "gewicht", shot, None, False
        return self.l._hinweis(38.0, True)

    def test_rezept_geht_vor_der_regel(self):
        """Empfehlung wie im Kern: rz->von geht vor shot.ziel_von_s"""
        self.assertEqual("feiner", self.empfehle(27.0, ziel=(30, 35)), "27 s sind vor dem Rezept-von 30 s")
        self.assertIsNone(self.empfehle(22.0, ziel=(20, 35)), "22 s nach dem Rezept-von 20 s sind nicht zu schnell")

    def test_ohne_von_im_rezept_gilt_die_regel(self):
        self.assertIsNone(self.empfehle(27.0), "weder noch")
        self.assertEqual("feiner", self.empfehle(18.0), "18 s vor der Regel 25 s")

    def test_ab_tropfen_rechnet_auch_feiner_ab_erstem_tropfen(self):
        self.assertIsNone(self.empfehle(25.0, ziel=(20, 35), von_regel=15), "25 s Hebelzeit, die Regel sagt 15 s")
        self.assertEqual("feiner", self.empfehle(25.0, ziel=(20, 35), tropfen=True), "18 s ab dem ersten Tropfen")

    def test_rezeptwechsel_im_bezug_aendert_nichts(self):
        """Die Wahl wird zum Bezugsbeginn gemerkt, wie in n_waage_kern.c: dort liest wahl_lesen() nur ausserhalb
        eines Bezugs. Ein Rezeptwechsel mitten im Bezug lässt die Empfehlung dieses Bezugs unverändert."""
        self.wahl_mit_rezept(ziel=(30, 35))
        self.k.rezepte.aktiv_id = 0
        self.l.beendet, self.l.shot, self.l.grund, self.l.von_hand = "gewicht", 27.0, None, False
        self.assertEqual("feiner", self.l._hinweis(38.0, True), "es gilt weiter das Rezept von diesem Bezug")

    def test_spuelen_bekommt_keine_dosis(self):
        """M5: n_waage_kern.c:259 setzt beim Spülen dosis_ist = 0. Ohne Dosis bleibt der Mahlgrad."""
        self.assertEqual("groeber", self.pruefe(dosis_ist=0, dosis_soll=18.0, shot=36.0),
                         "0 g vorgemerkt: keine Dosis-Empfehlung, der Mahlgrad bleibt")

    def test_wortlaut_wie_im_kern(self):
        """Jeder Hinweis, den nwk_hinweis_text() melden kann, hat hier einen Schlüssel"""
        q = (KERN / "n_waage_kern.c").read_text(encoding="utf-8")
        q = q[q.index("const char *nwk_hinweis_text("):]
        self.assertEqual({"feiner", "groeber", "mehr_kaffee", "weniger_kaffee"}, set(re.findall(r'"(\w+)"', q[:q.index("};")])) - {"NULL"})


class Nachgemacht(unittest.TestCase):
    """Mit einem eigenen kleinen WebSocket, unabhängig vom Code des ESP"""

    def verbinden(self, **k):
        s = socket.create_connection(("127.0.0.1", waage.starten(waage.Waage(**k))), 3)
        self.addCleanup(s.close)
        s.sendall(b"GET /snapshot HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: "
                  + base64.b64encode(os.urandom(16)) + b"\r\nSec-WebSocket-Version: 13\r\n\r\n")
        f = s.makefile("rb")
        self.assertIn(b" 101 ", f.readline())
        while f.readline() != b"\r\n":
            pass
        return s, f

    def lies(self, f):
        a, n = f.read(2)
        self.assertEqual(0x81, a)
        return json.loads(f.read(n if n < 126 else int.from_bytes(f.read(2), "big")))

    def sende(self, s, t):
        s.sendall(bytes([0x81, 0x80 | len(t)]) + b"\0\0\0\0" + t.encode())

    def test_fassung_1(self):
        s, f = self.verbinden(takt=0.02)
        a, b = self.lies(f), self.lies(f)
        self.assertEqual({"grams", "ms", "nr", "ok"}, set(a))
        self.assertEqual(a["nr"] + 1, b["nr"])
        self.sende(s, "tare")
        self.sende(s, "an")
        antworten = [x for x in (self.lies(f) for _ in range(20)) if "type" in x]
        self.assertEqual(["tare", "an"], [x["cmd"] for x in antworten])
        self.assertFalse(antworten[1]["neustart"])
        self.assertEqual(0, self.lies(f)["grams"])

    def test_aus_und_an(self):
        s, f = self.verbinden(stoerung="aus", takt=0.02)
        self.assertEqual((None, "aus"), (lambda x: (x["grams"], x["grund"]))(self.lies(f)))
        self.sende(s, "an")
        ab = time.monotonic()
        while time.monotonic() - ab < 5:
            x = self.lies(f)
            if x.get("cmd") == "an":
                self.assertTrue(x["neustart"])
                return
        self.fail("keine Antwort auf „an“")

    def test_hds(self):
        _, f = self.verbinden(art="hds", takt=0.02)
        self.assertEqual({"grams", "ms"}, set(self.lies(f)))


if __name__ == "__main__":
    unittest.main()
