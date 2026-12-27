"""Waage in der App: suchen, verbinden, tarieren, Ende des Bezugs, Bezug live mit Kurve, Rezept und Logbuch. Simulator mit
nachgemachter Waage und eigener Software auf der Originalplatine, Chrome ohne Fenster. Ohne Waage bleibt der laufende Shot, wie er war,
„Zeit“ geht trotzdem. Mit WAAGE_BILDER=<Ordner> entstehen Bildschirmfotos."""
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
import urllib.request

HIER = pathlib.Path(__file__).resolve().parent
SIM = HIER.parent
sys.path.insert(0, str(SIM))
import waage  # noqa: E402
from test_web_vorbruehen import CHROME, frei  # noqa: E402
from web_quelle import ohne_t  # noqa: E402

WURZEL = SIM.parents[1]
WEB = WURZEL / "firmware/n/web"


class Woerter(unittest.TestCase):
    """Jeder Zustand der Verbindung und jeder Grund, den der ESP melden kann, hat in der App einen Text"""

    def tabelle(self, name):
        q = ohne_t((WEB / "waage.js").read_text(encoding="utf-8"))
        q = q[q.index(f"export const {name} = {{"):]
        return set(re.findall(r'(\w+): "', q[:q.index("};")]))

    def test_zustaende(self):
        q = "".join((WURZEL / "firmware/n" / d).read_text(encoding="utf-8") for d in ("main/waage_ws.c", "components/n_kern/src/n_waage_ws.c"))
        gemeldet = set(re.findall(r'scheitern\(w, "(\w+)"\)', q)) | set(re.findall(r'zustand\("(\w+)"\)', q)) | {"kein_wlan", "nicht_erreichbar", "nicht_gefunden"}
        self.assertGreater(len(gemeldet), 7)
        self.assertLessEqual(gemeldet, self.tabelle("STAND"))

    def test_gruende(self):
        self.assertEqual(set(waage.GRUENDE), self.tabelle("GRUND"))


def im_browser(skript, ordner=None):
    """Startet Simulator und Chrome und gibt zurück, was das Skript gemessen hat"""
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
            befehl = ["node", str(HIER / skript), str(port), CHROME, t]
            if ordner:
                os.makedirs(ordner, exist_ok=True)
                befehl.append(ordner)
            r = subprocess.run(befehl, capture_output=True, text=True, timeout=500)
        finally:
            sim.terminate()
            sim.wait(10)
    if r.returncode:
        raise AssertionError(r.stderr)
    return json.loads(r.stdout.replace("\\u00a0", " ").replace("\u00a0", " "))


@unittest.skipUnless(os.path.exists(CHROME) and shutil.which("node"), "ohne Chrome oder node")
class Texte(unittest.TestCase):
    def test_kein_text_ragt_hinaus(self):
        a = im_browser("waage_texte_cdp.mjs", os.environ.get("WAAGE_TEXTE_BILDER"))
        self.assertEqual(5 * 3 * 6, len(a))
        self.assertEqual({}, {k: v for k, v in a.items() if v})


@unittest.skipUnless(os.path.exists(CHROME) and shutil.which("node"), "ohne Chrome oder node")
class Zweite(unittest.TestCase):
    """Zweite Waage für das Kaffeemehl: einrichten, wiegen, übernehmen"""
    @classmethod
    def setUpClass(cls):
        cls.a = im_browser("waage_zwei_cdp.mjs", os.environ.get("WAAGE_BILDER"))

    def test_einrichten(self):
        self.assertEqual("", self.a["ohneErste"])
        self.assertEqual(2, len(self.a["gefunden"]), self.a["gefunden"])
        self.assertIn("Kaffeewaage", self.a["eingerichtet"])

    def test_wiegen(self):
        self.assertEqual(True, self.a["leer"][1], "nichts darauf")
        self.assertRegex(self.a["vollText"], r"Auf der Waage\s+Bodenlos · Ziel 36,6\sg\s+18,3\sg")
        self.assertIn("Von Hand", self.a["vollText"])
        self.assertEqual([False, "17"], self.a["voll"], "das Feld von Hand bleibt, wie es getippt wurde")
        offen, zeile, ziel = self.a["zeile"]
        self.assertFalse(offen)
        self.assertRegex(zeile, r"gewogen · Ziel 36,6\sg\s+18,3\sg")
        self.assertEqual(36.6, ziel)
        self.assertRegex(self.a["ohneDosis"], r"^Dosis\s+Festlegen$")

    def test_siebtraeger(self):
        text, wiegen, sichern = self.a["siebLeer"]
        self.assertRegex(text, r"(?s)Siebträger.*Name.*Leer.*Auf der Waage")
        self.assertEqual((True, True, True), (wiegen, sichern, self.a["unruhig"]))
        self.assertEqual("450,2", self.a["gewogen"])
        self.assertEqual([True, 1], self.a["siebUnsinn"], "3 g wiegt kein Siebträger")
        self.assertRegex(self.a["siebe"], r"(?s)Bodenlos\s+450,2\sg.*1er Auslauf\s+500,0\sg.*2er Auslauf\s+600,5\sg.*hinzufügen")
        self.assertEqual({"id": 2, "name": "Einer", "leer_g": 500}, self.a["umbenannt"][1])
        self.assertEqual([1, 3], [s["id"] for s in self.a["siebDanach"]])

    def test_nur_mit_offenem_blatt_verbunden(self):
        self.assertEqual(["verbunden", "ruht"], [self.a["verbunden"], self.a["danach"]])

    def test_ausgeschaltet(self):
        self.assertIn("Einschalten", self.a["aus"])

    def test_entfernen(self):
        self.assertEqual([False, True], self.a["weg"])
        self.assertEqual(["", ["Ohne", "Bodenlos", "2er Auslauf"]], self.a["ohneZweite"], "die Siebträger bleiben")

    def test_siebtraeger_von_hand(self):
        text = self.a["rechnung"].replace("\u00a0", " ")
        self.assertRegex(text, r"Kaffee\s+619,0 g − 600,5 g\s+18,5 g")
        self.assertRegex(text, r"Ziel\s+1 : 2,0\s+37,0 g")
        self.assertEqual([2, 37], self.a["vonHand"])

    def test_gewicht_bleibt_fest(self):
        text = self.a["fest"].replace("\u00a0", " ")
        self.assertRegex(text, r"Verhältnis\s+Ziel 36 g\s+1 : 1,8")
        self.assertNotIn("−", text, "20 g sind der Kaffee allein")
        self.assertEqual([36, 20], self.a["festDanach"])

    def test_ende_ohne_rezept(self):
        self.assertEqual(["Aus", "Gewicht", "Brew Ratio", "Zeit", "Was zuerst eintritt"], self.a["arten"])
        self.assertEqual(["verhaeltnis", 18, 36], self.a["endeVorgabe"])
        self.assertEqual(["verhaeltnis", 18.5, 37], self.a["endeDosis"])

    def test_rezept(self):
        glatt = lambda l: [x and x.replace("\u00a0", " ") for x in l]
        self.assertEqual(["18,5", "37", "2", "1 : 2,0 · 37 g"], glatt(self.a["rezeptVorgabe"]))
        self.assertEqual(["46,3", "2,5", "1 : 2,5 · 46,3 g"], glatt(self.a["rezeptRatio"]))
        self.assertEqual(["50", "2,5", "1 : 2,5 · 50 g"], glatt(self.a["rezeptDosis"]), "ohne Rundungsrest")
        self.assertEqual(["20", "3"], self.a["rezeptAusbeute"])
        self.assertEqual([None, None], self.a["ohneRatio"])
        self.assertEqual(["Automatisch", "Bodenlos", "2er Auslauf"], self.a["rezeptSiebe"])
        self.assertEqual("3", self.a["siebBleibt"], "umgeschaltet und zurück")
        self.assertEqual(["", None], [self.a["siebWeg"], self.a["siebWegDanach"]])
        self.assertEqual("60", self.a["gewichtFest"])
        self.assertEqual(("verhaeltnis", 15, 60, 3), tuple(self.a["rezept"][k] for k in ("ende_art", "dosis_g", "ausbeute_g", "siebtraeger")))

    def test_keine_fehler(self):
        self.assertEqual([], self.a["fehler"])


@unittest.skipUnless(os.path.exists(CHROME) and shutil.which("node"), "ohne Chrome oder node")
class Oberflaeche(unittest.TestCase):
    maxDiff = None

    @classmethod
    def setUpClass(cls):
        cls.a = im_browser("waage_cdp.mjs", os.environ.get("WAAGE_BILDER"))

    def test_ohne_waage_wie_bisher(self):
        self.assertEqual({"alt": True, "werte": [], "kurve": None, "wahl": ""}, self.a["ohne"])
        self.assertIn("nicht eingerichtet", self.a["zeileOhne"])
        self.assertEqual(["aus*", "zeit"], self.a["wahlOhne"], "nach Gewicht geht nur mit Waage")
        self.assertFalse(self.a["zeitZeile"])

    def test_bluetooth(self):
        """Verbindungen: Der Schalter stellt die Regel, darunter steht, ob es gerade läuft"""
        zeile_an, zeile_aus, aus, an = self.a["bluetooth"]
        self.assertRegex(zeile_an, r"(?s)^Bluetooth\s+bei Bedarf, gerade (an|aus)\s*true$")
        self.assertRegex(zeile_aus, r"(?s)^Bluetooth\s+aus\s*false$")
        self.assertEqual(["aus", "bedarf"], [aus, an])

    def test_zeit_ohne_waage(self):
        z = self.a["zeitLive"]
        self.assertTrue(z["alt"])
        self.assertIn("Automatik", z["wahl"])
        self.assertIn("nach 12 s", z["wahl"])
        self.assertNotIn("Ziel", z["wahl"])
        self.assertEqual("zeit", self.a["nachZeit"]["waage"]["beendet"])

    def test_suchen_und_verbinden(self):
        self.assertIn("Sucht", self.a["sucht"])
        self.assertEqual(3, len(self.a["funde"]))
        self.assertIn("Kaffeewaage", self.a["funde"][0])
        self.assertRegex(self.a["funde"][2], r"(?s)Nano.*Direktfunk")
        self.assertNotIn("02:00", self.a["funde"][2], "die Funkadresse sagt niemandem etwas")
        self.assertIn("Tariert", self.a["tara"])
        self.assertEqual("Festlegen", self.a["ohneZiel"])
        for t in ("Verbunden", "Kaffeewaage", "0,0 g", "Tarieren", "Automatisch ausschalten", "Waage entfernen"):
            self.assertIn(t, self.a["verbunden"])
        self.assertEqual([], self.a["wahlAufWaage"], "das Ende des Bezugs steht unter Kaffee")
        for t in ("30 g", "39 s"):
            self.assertIn(t, self.a["endeSeite"])
        self.assertEqual(["aus", "gewicht", "verhaeltnis", "zeit", "zuerst*"], self.a["wahlMit"])
        self.assertIn("verbunden", self.a["zeileMit"])

    def test_feineinstellung(self):
        for t in ("Notgrenze", "Nachtropfen", "Hebel"):
            self.assertIn(t, self.a["fein"])
        self.assertIn("Braucht eine Notgrenze", self.a["feinTropfen"])

    def test_zustaende(self):
        self.assertIn("Antwortet nicht", self.a["stumm"])
        self.assertNotIn(" g", self.a["stumm"])
        self.assertIn("Sucht", self.a["verbindet"])
        self.assertNotIn("Tarieren", self.a["schlaeft"], "aus: nur der Schalter")

    def test_aus_zwischen_den_bezuegen(self):
        self.assertRegex(self.a["ausSeite"], r"^Aus\n")
        self.assertEqual(0, self.a["ausRot"])
        self.assertRegex(self.a["ausZeile"].strip(), r"^Waage\s+Aus$")

    def test_karte_springt_nicht_um(self):
        self.assertEqual(["waage –", "waage g"], self.a["vonAus"], "ab dem Hebel die Fassung mit Waage, erst ohne Zahl")
        self.assertEqual(["waage –", "ohne Grund"], [x for x in self.a["bleibtAus"] if x != "ohne"], "nach 6 s ohne Wert einmal umschalten und dabei bleiben")

    def test_ausschalten_nach_dem_bezug(self):
        self.assertFalse(self.a["ausOhne"], "ohne Waage gibt es die Zeile nicht")
        self.assertEqual(3, self.a["ausNach"][1])
        for t in ("Automatisch ausschalten", "3 min"):
            self.assertIn(t, self.a["ausNach"][0].replace("\n", " "))
        self.assertIn("Standby", self.a["ausNachInfo"], "die Erklärung steht nur hinter dem Info-Symbol")
        self.assertNotIn("Standby", self.a["ausNach"][0])

    def test_live(self):
        w = self.a["zielLive"]
        self.assertEqual((29, "bezug"), (w["ziel_g"], w["ziel_quelle"]))
        self.assertEqual((True, False), (self.a["vonHand"], self.a["wieder"]))
        x = self.a["live"]
        self.assertFalse(x["alt"])
        self.assertRegex(x["werte"][0], r"^\d+$")
        self.assertRegex(x["werte"][1], r"^2\d,\d$")
        self.assertGreater(x["kurve"].count("L"), 10)
        self.assertNotIn("NaN", x["kurve"])
        self.assertIn("30 g", x["wahl"])

    def test_danach(self):
        self.assertEqual("", self.a["sofort"]["wahl"])
        self.assertRegex(self.a["fertig"]["werte"][1], r"^(29|30),\d$")
        self.assertGreater(self.a["fertig"]["kurve"].count("L"), 30, "die Kurve bleibt stehen")

    def test_logbuch(self):
        b = self.a["logbuch"]
        self.assertRegex(b["zeile"], r"(29|30),\d von 30 g")
        self.assertEqual(2, b["wege"])
        self.assertEqual(["Gewicht", "Verhältnis", "Durchfluss"], [w.split("\n")[-1] for w in b["werte"]])
        self.assertIn("1 : 2,0", b["werte"][1])
        for t in ("Gewicht in g", "Durchfluss in g/s", "Bewerten und Notiz"):
            self.assertIn(t, b["auf"])

    def test_gewicht_zaehlt_nicht(self):
        self.assertIn("Gewicht zählt nicht mehr", self.a["tasse"]["wahl"])
        self.assertIn("Tasse weg", self.a["tasse"]["wahl"])
        self.assertEqual("–", self.a["tasse"]["werte"][1])
        self.assertIn("Gewicht zählte nicht: Tasse weg", self.a["tasseLogbuch"], "der Grund steht auch im Logbuch")

    def test_rezept(self):
        self.assertEqual(["Aus|Von Hand", "Gewicht|32 g", "Brew Ratio|1 : 2,1 · 32 g", "Zeit|30 s", "Was zuerst eintritt|32 g oder 30 s"], [re.sub(r"\s*\n\s*", "|", t).replace("\u00a0", " ").removesuffix("|✓") for t in self.a["rezeptWahl"]])
        self.assertEqual(("zuerst", None), (self.a["rezept"]["ende_art"], self.a["rezept"]["ende_s"]))
        self.assertIn("Haus-Espresso", self.a["vorrang"])
        self.assertIn("32 g oder 30 s", self.a["vorrang"].replace("\u00a0", " "), "die Zeitgrenze ist das „bis“ des Rezepts")
        self.assertEqual(0, self.a["nurRezept"], "mit Rezept gibt es Ende und Ziel nur dort")

    def test_gewogene_dosis(self):
        """Brew Ratio: Rezept 15 g zu 32 g, gewogen 15,6 g gibt 33,3 g. 30 g passen nicht, das Blatt bleibt offen"""
        vorher, ziel, neu, zeile, wert, nachher = self.a["dosis"]
        self.assertRegex(vorher, r"eingestellt · Ziel 32\sg\s+15,0\sg")
        self.assertEqual(["32,0 g", "33,3 g"], [x.replace("\xa0", " ") for x in (ziel, neu)])
        self.assertRegex(zeile, r"gewogen · Ziel 33,3\sg\s+15,6\sg")
        self.assertEqual(33.3, wert)
        self.assertEqual([True, 15.6], self.a["dosisFalsch"])
        self.assertRegex(nachher, r"eingestellt · Ziel 32\sg\s+15,0\sg")

    def test_kaffee_ziele(self):
        ohne, mit = self.a["kaffeeOhneRezept"], self.a["kaffeeMitRezept"]
        for t in ("Shot-Ziel", "Vorbrühen", "Ende des Bezugs", "30 g oder 39 s"):
            self.assertIn(t, ohne)
        self.assertEqual(0, mit["ziele"], "ein aktives Rezept bestimmt die Ziele allein")
        self.assertNotIn("Waage", ohne + mit["alles"], "das Rezept entscheidet, ein zweiter Schalter daneben wäre doppelt")

    def test_schalter_schaltet_nur_die_waage(self):
        """Startseite: zusätzliches An und Aus. Gramm und Sekunden stehen im Rezept, nicht hier; das Ende des Bezugs bleibt, wie es ist"""
        aus, sofort, an, wieder = self.a["schalter"]
        self.assertEqual(["Waage", "false", "aus"], aus)
        self.assertEqual("true", sofort, "steht gleich um, auch wenn das erste Gewicht noch fehlt")
        self.assertEqual(["Waage", "true", "an"], an)
        self.assertEqual(["Waage", "false", "aus"], wieder)
        self.assertEqual(["zuerst", 30], self.a["schalterEnde"])
        self.assertEqual("true", self.a["schalterFest"], "im Bezug geht sie nicht aus")

    def test_rezept_entscheidet(self):
        self.assertEqual(["aus", "an"], self.a["hebel"], "Zeit: Der Hebel lässt sie aus. Was zuerst eintritt: Er schaltet sie ein")

    def test_entfernen(self):
        self.assertFalse(self.a["entfernt"])
        self.assertEqual(["aus", "zeit", "zuerst*"], self.a["wahlNachher"], "eine gespeicherte Wahl bleibt sichtbar")
        self.assertLessEqual(self.a["breite"], 390)
        self.assertEqual([], self.a["fehler"])


if __name__ == "__main__":
    unittest.main()
