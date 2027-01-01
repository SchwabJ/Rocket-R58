"""Rezepte als Speicherplatz und zum Tauschen: Vorbrühen im Rezept, „aktiv setzen“ stellt um, Standardrezept, Rezept aus den
aktuellen Einstellungen oder aus einem Bezug, Ausgeben und Einlesen. Simulator mit eigener Software auf der Originalplatine in
einem Chrome ohne Fenster, aufgerufen über http unter einem fremden Namen wie auf der Maschine (kein „sicherer Kontext“).
Ohne Chrome nur das Tauschformat (node). Mit REZEPTE_BILDER=<Ordner> entstehen Bildschirmfotos."""
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
import urllib.request

from test_web_vorbruehen import CHROME, frei

HIER = pathlib.Path(__file__).resolve().parent
SIM = HIER.parent
WEB = SIM.parents[1] / "firmware/n/web"


@unittest.skipUnless(shutil.which("node"), "ohne node")
class Tauschformat(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        r = subprocess.run(["node", str(HIER / "rezept_datei_test.mjs"), str(WEB / "rezept_datei.js")],
                           capture_output=True, text=True, timeout=60)
        if r.returncode:
            raise AssertionError(r.stderr)
        cls.a = json.loads(r.stdout)

    def test_ausgabe_ohne_nummern_und_leeres(self):
        d = json.loads(self.a["ausgabe"])
        self.assertEqual(("espresso-rezepte", 1), (d["format"], d["version"]))
        r = d["rezepte"][0]
        for weg in ("id", "bestes_nr", "roester", "fremd"):
            self.assertNotIn(weg, r)
        self.assertEqual((3000, True, 36.5), (r["vorbruehen_ms"], r["vorbruehen_an"], r["ausbeute_g"]))
        self.assertEqual([r], self.a["rund"]["rezepte"])
        self.assertEqual(0, self.a["rund"]["ausgelassen"])
        z = self.a["zehntel"]   # die Maschine nimmt auch Zehntelsekunden
        self.assertEqual((2300, 3700, 0), (z["rezepte"][0]["vorbruehen_ms"], z["rezepte"][0]["vorbruehen_pause_ms"], z["ausgelassen"]))

    def test_ende_des_bezugs(self):
        gut, schlecht = self.a["ende"]
        self.assertEqual(("zuerst", 38, 0), (gut["rezepte"][0]["ende_art"], gut["rezepte"][0]["ende_s"], gut["ausgelassen"]))
        self.assertEqual(2, schlecht["ausgelassen"], "unbekannte Art und eine Zeit unter 3 s fallen weg")
        self.assertNotIn("ende_art", schlecht["rezepte"][0])

    def test_dateiname(self):
        self.assertEqual(["Kaffee-Crema.rezept.json", "x.rezept.json", "rezepte.json"], self.a["namen"])

    def test_fremde_dateien(self):
        self.assertEqual(8, len([f for f in self.a["fehler"] if f]), self.a["fehler"])
        self.assertIn("neueren", self.a["fehler"][4])
        self.assertIn("groß", self.a["fehler"][7])

    def test_schadtext_und_falsche_typen(self):
        b = self.a["boese"]
        self.assertEqual([{"kurzname": "<img onerror>", "bohne": "<script>x()</script>"}], b["rezepte"])
        self.assertEqual(6, b["uebersprungen"])
        self.assertGreaterEqual(b["ausgelassen"], 9)

    def test_vierzig_rezepte(self):
        p = self.a["vierzig"]
        self.assertEqual((31, 9), (len(p["neu"]), p["zuviel"]))

    def test_gleiches_wird_uebersprungen_anderes_bekommt_zusatz(self):
        self.assertEqual((0, ["Huila"]), (len(self.a["gleich"]["neu"]), self.a["gleich"]["gleich"]))
        namen = [r["kurzname"] for r in self.a["anders"]["neu"]]
        self.assertEqual(["Huila (2)", "Sechzehnzeic (2)", "Neu", "Neu (2)"], namen)
        self.assertEqual([], self.a["nochmal"]["neu"], "zweimal einlesen legt nichts doppelt an")


@unittest.skipUnless(shutil.which("node"), "ohne node")
class Vorausfuellen(unittest.TestCase):
    """Vorausfüllen im Blatt „Bezug ergänzen“ (Version A): gespeichert > gemessen > Rezept.
    Was aus dem Rezept kommt, darf nie als gemessen gelten."""
    def test_rangfolge_und_kennzeichnung(self):
        quelle = (WEB / "seiten/rezepte.js").read_text(encoding="utf-8")
        ab = quelle.index("function vorausfuellen(")
        funktion = quelle[ab:quelle.index("\n}\n", ab) + 3]
        r1 = {"id": 1, "dosis_g": 18, "ausbeute_g": 36.5}
        # (Eintrag, Rezeptliste) → [Dosis, Ausbeute, Quelle Dosis, Quelle Ausbeute]
        faelle = [
            [{"dosis_g": None, "ausbeute_g": None}, []],
            [{"dosis_g": 20, "ausbeute_g": None, "waage": {"dosis_g": 18.5, "gewicht_g": 37}}, []],
            [{"dosis_g": None, "ausbeute_g": None, "waage": {"dosis_g": 18.5, "gewicht_g": 37}}, []],
            [{"dosis_g": None, "ausbeute_g": None, "rezept_id": 1}, [r1]],
            [{"dosis_g": None, "ausbeute_g": None, "rezept_id": 9}, [r1]],                      # gelöschtes Rezept: nichts
            [{"dosis_g": 20, "ausbeute_g": None, "rezept_id": 1}, [r1]],                        # Mischnutzung
            [{"dosis_g": None, "ausbeute_g": 30, "waage": {"dosis_g": 18.5, "gewicht_g": 37}, "rezept_id": 1}, [r1]],
            [{"dosis_g": None, "ausbeute_g": None, "waage": {"dosis_g": 18, "dosis_gewogen": False, "gewicht_g": 37}, "rezept_id": 1}, [r1]],   # nur die Tasse gewogen
            [{"dosis_g": None, "ausbeute_g": None, "waage": {"dosis_g": 18.5, "dosis_gewogen": True, "gewicht_g": 37}, "rezept_id": 1}, [r1]],
            [{"dosis_g": None, "ausbeute_g": None, "waage": {"dosis_g": 18, "dosis_gewogen": False, "gewicht_g": 37}}, []],
        ]
        skript = funktion + "\nconst faelle = " + json.dumps(faelle) + ";\n" \
            + "console.log(JSON.stringify(faelle.map(([e, r]) => { const v = vorausfuellen(e, r); return [v.feld.dosis_g, v.feld.ausbeute_g, v.qDosis, v.qAusbeute]; })));"
        rr = subprocess.run(["node", "-e", skript], capture_output=True, text=True, timeout=60)
        self.assertEqual(0, rr.returncode, rr.stderr)
        erwartet = [[None, None, None, None],
                    [20, 37, "eigen", "gewogen"],
                    [18.5, 37, "gewogen", "gewogen"],
                    [18, 36.5, "rezept", "rezept"],
                    [None, None, None, None],
                    [20, 36.5, "eigen", "rezept"],
                    [18.5, 30, "gewogen", "eigen"],
                    [18, 37, "rezept", "gewogen"],
                    [18.5, 37, "gewogen", "gewogen"],
                    [None, 37, None, "gewogen"]]
        self.assertEqual(erwartet, json.loads(rr.stdout))


@unittest.skipUnless(shutil.which("node"), "ohne node")
class ZielAusBezug(unittest.TestCase):
    def test_wie_der_kern(self):
        quelle = (WEB / "seiten/rezepte.js").read_text(encoding="utf-8")
        ab = quelle.index("function zielBezug(")
        funktion = quelle[ab:quelle.index("\n}\n", ab) + 3]
        fenster = {"ziel_von_s": 22, "ziel_bis_s": 35}
        faelle = [(26.5, None), (35.4, fenster), (30, fenster), (5, None), (11, {}), (61, None)]
        skript = funktion + f"console.log(JSON.stringify({json.dumps(faelle)}.map(([d, a]) => Object.values(zielBezug(d, a)))));"
        r = subprocess.run(["node", "-e", skript], capture_output=True, text=True, timeout=60)
        self.assertEqual(0, r.returncode, r.stderr)
        # wie die Displays abgeschnitten: 26,5 → 26, und 35,4 → 35 liegt noch im Fenster
        self.assertEqual([[24, 28], [22, 35], [22, 35], [10, 11], [10, 13], [59, 60]], json.loads(r.stdout))


@unittest.skipUnless(os.path.exists(CHROME) and shutil.which("node"), "ohne Chrome oder node")
class Oberflaeche(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as t:
            shutil.copy(SIM / "daten/einstellungen.json", t)
            port = frei()
            sim = subprocess.Popen([sys.executable, "-B", str(SIM / "sim.py"), "--platine", "eigen", "--stufe", "3", "--an", "--port", str(port),
                                    "--link-port", "0", "--einstellungen", t + "/einstellungen.json"],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                for _ in range(150):
                    try:
                        urllib.request.urlopen(f"http://127.0.0.1:{port}/", timeout=1).close()
                        break
                    except OSError:
                        time.sleep(0.2)
                befehl = ["node", str(HIER / "rezepte_cdp.mjs"), str(port), CHROME, t]
                if os.environ.get("REZEPTE_BILDER"):
                    befehl.append(os.environ["REZEPTE_BILDER"])
                r = subprocess.run(befehl, capture_output=True, text=True, timeout=400)
            finally:
                sim.terminate()
                sim.wait(10)
        if r.returncode:
            raise AssertionError(r.stderr)
        cls.a = json.loads(r.stdout.replace("\\u00a0", " ").replace("\u00a0", " "))

    def test_vorbruehen_im_blatt(self):
        self.assertEqual(["Unverändert", "Aus", "An"], self.a["wahl"])
        self.assertEqual("Aus", self.a["vorbelegt"], "ein neues Rezept beginnt mit dem Stand der Maschine, nicht mit „Unverändert“")
        self.assertEqual(2, self.a["stepper"])
        r = self.a["gesichert"]
        self.assertEqual((True, 2500, 3000), (r["vorbruehen_an"], r["vorbruehen_ms"], r["vorbruehen_pause_ms"]))

    def test_aktiv_setzen_stellt_um(self):
        e = self.a["maschine"]
        self.assertEqual((9400, 1, 2500, 23, 28), (e["soll_kaffee"], e["vorbruehen_an"], e["vorbruehen_ms"], e["von"], e["bis"]))
        self.assertIn("gestellt", self.a["meldung"])

    def test_standard_und_aus_aktuellen_einstellungen(self):
        self.assertIn("Standard", self.a["zeile"])
        v = self.a["vorlage"]
        self.assertEqual(("94", "23", "28", "An"), (v["kaffee"], v["von"], v["bis"], v["vorbr"]))

    def test_ausgeben_ueber_http(self):
        self.assertFalse(self.a["sicher"], "der Test muss wie auf der Maschine über http laufen")
        self.assertIn("Datei sichern", self.a["ausgabeBlatt"])
        self.assertEqual("espresso-rezepte", json.loads(self.a["kopiert"])["format"])
        self.assertEqual("Huila.rezept.json", self.a["dateiname"])
        self.assertIn("Kopiert", self.a["kopierMeldung"])

    def test_einlesen_zeigt_erst_und_maskiert(self):
        self.assertIn("<img onerror>", self.a["vorschau"])
        self.assertEqual(self.a["vorher"], self.a["vorBestaetigung"], "vor dem Bestätigen ändert sich nichts")
        self.assertEqual(self.a["vorher"] + 1, self.a["nachher"])
        self.assertEqual(0, self.a["bilderImBaum"])
        self.assertEqual(self.a["aktivVorher"], self.a["aktivNachher"], "Eingelesenes wird nicht aktiv")

    def test_einlesen_aus_datei(self):
        self.assertIn("Aus Datei", self.a["vorschauDatei"])

    def test_volle_ablage(self):
        self.assertIn("Es passen nur noch 2", self.a["voll"])
        self.assertIn("1 von 2", self.a["teilweise"])

    def test_rezeptname_nicht_abgeschnitten(self):
        """Im Blatt „Bezug bewerten“ füllt die Rezeptauswahl die volle Zeile; der Name wird nicht mehr an
        max-width 62 % abgeschnitten („Kaffee-Crema · Doppe“)."""
        b = self.a["rezeptWahlBreite"]
        self.assertGreaterEqual(b["feld"], b["zeile"] - 40, "Auswahl bleibt zu schmal: %r" % b)

    def test_blatt_vorausfuellung(self):
        """Das Blatt „Bezug ergänzen“ zeigt Rezeptwerte im Feld und kennzeichnet sie als Rezeptwerte."""
        v = self.a["voraus"]
        self.assertEqual(("18,2", "36,4"), (v["dosis"], v["ausbeute"]))
        self.assertEqual(2, v["hinweis"].count("nicht gewogen"), "beide Werte kommen aus dem Rezept")
        self.assertNotIn("· Dosis: gewogen", v["hinweis"])

    def test_bezug_als_rezept(self):
        d = int(self.a["bezugDauer"] + 0.5)
        fenster = self.a["aktivFenster"]
        self.assertEqual([12, 52], fenster)
        if fenster and fenster[0] <= self.a["bezugDauer"] <= fenster[1]:   # passt: Shot-Ziel des aktiven Rezepts
            von, bis = fenster
        else:
            von = min(59, max(10, d - 2))
            bis = min(60, max(von + 1, d + 2))
        self.assertEqual({"dosis_g": "18", "ausbeute_g": "36,5", "mahlgrad": "11", "ziel_von_s": str(von),
                          "ziel_bis_s": str(bis)}, self.a["ausBezug"])

    def test_bezug_als_rezept_mit_seinem_vorbruehen(self):
        an, ms, pause = self.a["bezugVorbr"]
        self.assertEqual((True, 202), (an, self.a["verstellt"]))
        sek = lambda x: f"{x / 1000:.1f} s".replace(".", ",")
        self.assertEqual(["An", sek(ms), sek(pause)], self.a["ausBezugVorbr"])

    def test_seitenwechsel_waehrend_gewartet_wird(self):
        self.assertIn("nach dem Bezug", self.a["wartet"])
        self.assertFalse(self.a["fremdeSeite"], "die Rezeptseite zeichnet über die andere")

    def test_ohne_vorbruehen_nichts_davon(self):
        self.assertNotIn("Vorbrüh", self.a["altOffen"])
        self.assertEqual(0, self.a["altWahl"])
        an, ms, an2, ms2 = self.a["altBehalten"]
        self.assertTrue(an)
        self.assertEqual((an, ms), (an2, ms2))

    def test_taste_shots_abschaltbar(self):
        self.assertEqual(["Taste „Shots“", "aus", False], self.a["shotsVorher"])   # Tipp stellt „aus“, kein Erklärtext
        self.assertEqual("aus", self.a["shotsRegel"])
        self.assertEqual("an", self.a["shotsNachher"][1])

    def test_keine_fehler(self):
        self.assertEqual([], self.a["fehler"])


if __name__ == "__main__":
    unittest.main()
