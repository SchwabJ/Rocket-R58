"""Shot-Ziel (von, bis, „zu lang ab“): eine Quelle im Kern für Web, Displays und Bewertung.

Dieselben Regeln prüft firmware/n/test/ziel_test.c am C-Kern, den Gleichstand vergleich.py. Hier dazu: sofort im Zustand, auch
im laufenden Bezug, über den Neustart, und dass Web und Display D nur den Block „shot_ziel“ lesen."""
import json
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

import hilfe
from kern import N

START = 1796805720000
WURZEL = hilfe.SIM.parent.parent
WEB = WURZEL / "firmware" / "n" / "web"
VON, BIS, WARN = "shot.ziel_von_s", "shot.ziel_bis_s", "shot.warn_ab_s"


def kern(einstellungen=None) -> N:
    k = N(hilfe.demo(), hilfe.demo(), "3", einstellungen, 1.0, None, START, 58)
    k._zustand_bauen()
    return k


def setzen(k: N, **werte):
    """PUT regeln mit von, bis, warn. Rückgabe (Status, Fehler je Feld)."""
    namen = {"von": VON, "bis": BIS, "warn": WARN}
    st, o = k.api("PUT", "/api/v1/regeln", {}, {namen[a]: b for a, b in werte.items()})
    k._zustand_bauen()
    return st, o.get("felder", {}) if st != 200 else {}


def jetzt(k: N):
    return k.zustand_web["shot_ziel"]["jetzt"]


class Reihenfolge(unittest.TestCase):
    def test_ab_werk_nicht_gesetzt(self):
        self.assertEqual(kern().zustand_web["shot_ziel"], {"jetzt": None, "letzter": None})

    def test_gueltig_und_grenzfaelle(self):
        k = kern()
        self.assertEqual(setzen(k, von=25, bis=30, warn=35), (200, {}))
        self.assertEqual(jetzt(k), {"von_s": 25, "bis_s": 30, "zu_lang_ab_s": 35, "rezept_id": None})
        self.assertEqual(setzen(k, von=29), (200, {}))   # direkt darunter geht
        self.assertEqual(setzen(k, von=30), (400, {VON: "muss kleiner sein als „Ziel bis“ (30 s)"}))   # gleich geht nicht
        self.assertEqual(setzen(k, bis=35), (400, {BIS: "muss kleiner sein als „Zu lang ab“ (35 s)"}))
        self.assertEqual(setzen(k, warn=30), (400, {WARN: "muss größer sein als „Ziel bis“ (30 s)"}))
        self.assertEqual(setzen(k, bis=20), (400, {BIS: "muss größer sein als „Ziel von“ (29 s)"}))
        self.assertEqual(jetzt(k)["von_s"], 29)   # ein abgelehnter Aufruf ändert nichts

    def test_alle_zusammen_verschieben(self):
        """Was einzeln an der Reihenfolge scheitert, geht in einem Aufruf (so zieht das ± im Web den Nachbarn mit)."""
        k = kern()
        setzen(k, von=25, bis=26, warn=27)
        self.assertEqual(setzen(k, von=26)[0], 400)
        self.assertEqual(setzen(k, von=26, bis=27, warn=28), (200, {}))

    def test_nur_gesetzte_werte(self):
        k = kern()
        self.assertEqual(setzen(k, bis=30), (200, {}))   # erster Wert allein
        self.assertIsNone(jetzt(k))                      # noch kein Ziel
        self.assertEqual(setzen(k, warn=20)[0], 400)
        self.assertEqual(setzen(k, bis=None, warn=20), (200, {}))
        self.assertEqual(setzen(k, von=20), (400, {VON: "muss kleiner sein als „Zu lang ab“ (20 s)"}))   # auch ohne bis
        self.assertEqual(setzen(k, von=12), (200, {}))

    def test_bereich_vor_reihenfolge(self):
        k = kern()
        setzen(k, von=25, bis=30, warn=35)
        for feld, w in (("von", 9), ("bis", 61), ("warn", 91), ("warn", 14)):
            st, f = setzen(k, **{feld: w})
            self.assertEqual(st, 400)
            self.assertTrue(list(f.values())[0].startswith("erlaubt "), f)

    def test_andere_regel_bleibt_frei(self):
        """Ein unstimmiger alter Stand sperrt keine andere Regel (sonst ließe sich das Aussehen nicht mehr wechseln)."""
        k = kern()
        k.regeln.update({VON: 40, BIS: 30})
        self.assertEqual(k.api("PUT", "/api/v1/regeln", {}, {"web.aussehen": "B"})[0], 200)
        self.assertEqual(setzen(k, von=41)[0], 400)

    def test_sicherung_prueft_und_meldet(self):
        k = kern()
        self.assertEqual(k.api("POST", "/api/v1/admin/sicherung", {}, {"regeln": {VON: 30, BIS: 25}})[0], 400)
        self.assertEqual(k.api("POST", "/api/v1/admin/sicherung", {}, {"regeln": {VON: 25, BIS: 30}})[0], 200)
        self.assertEqual(k.journal_liste[-1]["art"], "regeln")   # Oberflächen lesen darauf die Regeln neu
        self.assertIn(VON, k.journal_liste[-1]["text"])


class Speichern(unittest.TestCase):
    def test_neustart(self):
        with tempfile.TemporaryDirectory() as d:
            pfad = Path(d) / "e.json"
            setzen(kern(pfad), von=24, bis=31, warn=38)
            self.assertEqual(jetzt(kern(pfad)), {"von_s": 24, "bis_s": 31, "zu_lang_ab_s": 38, "rezept_id": None})

    def test_unstimmiger_stand_gilt_nicht(self):
        with tempfile.TemporaryDirectory() as d:
            pfad = Path(d) / "e.json"
            pfad.write_text(json.dumps({"schema": 2, "regeln": {VON: 30, BIS: 25, WARN: 40, "shot.dosis_doppelt_g": 17}}))
            k = kern(pfad)
            self.assertEqual([k.regeln[r] for r in (VON, BIS, WARN)], [None, None, None])
            self.assertEqual(k.regeln["shot.dosis_doppelt_g"], 17)   # nur das Ziel fällt weg
            self.assertTrue(any("Shot-Ziel passt nicht zusammen" in e["text"] for e in k.journal_liste))
            self.assertIsNone(json.loads(pfad.read_text())["regeln"][VON])   # und steht nicht länger im Speicher
            pfad.write_text(json.dumps({"schema": 2, "regeln": {VON: 30, BIS: 30, WARN: 40}}))   # gleich ist auch keine Reihenfolge
            self.assertIsNone(kern(pfad).regeln[VON])


class Wirkung(unittest.TestCase):
    def test_im_laufenden_bezug_sofort(self):
        k = kern()
        k.logik.bezug_aktiv = True
        k.push_faellig()
        self.assertFalse(k.push_faellig())   # nichts Neues
        setzen(k, von=25, bis=30)
        self.assertEqual(jetzt(k)["von_s"], 25)
        self.assertTrue(k.push_faellig())    # geht sofort hinaus, nicht erst im nächsten Takt

    def test_zu_lang_ab_ist_freiwillig(self):
        k = kern()
        setzen(k, von=25, bis=30)
        self.assertEqual([k.logik.bewertung(0, d, k.regeln) for d in (24, 25, 30, 31, 80)],
                         ["kurz", "ziel", "ziel", "lang", "lang"])
        setzen(k, warn=35)
        self.assertEqual([k.logik.bewertung(0, d, k.regeln) for d in (34, 35)], ["lang", "warnung"])

    def test_rezept_vor_regel(self):
        k = kern()
        setzen(k, von=25, bis=30, warn=35)
        st, r = k.api("POST", "/api/v1/rezepte", {}, {"kurzname": "Kurz", "ziel_von_s": 18, "ziel_bis_s": 22})
        k.api("PUT", "/api/v1/rezepte/aktiv", {}, {"id": r["id"]})
        k._zustand_bauen()
        self.assertEqual(jetzt(k), {"von_s": 18, "bis_s": 22, "zu_lang_ab_s": 35, "rezept_id": r["id"]})
        # Rezept hinter „zu lang ab“: die Schwelle der Regel gilt nicht
        k.api("PUT", f"/api/v1/rezepte/{r['id']}", {}, {"ziel_von_s": 40, "ziel_bis_s": 45})
        k._zustand_bauen()
        self.assertIsNone(jetzt(k)["zu_lang_ab_s"])

    def test_rezeptwechsel_im_bezug_gilt_erst_danach(self):
        k = kern()
        setzen(k, von=25, bis=30, warn=35)
        r = k.api("POST", "/api/v1/rezepte", {}, {"kurzname": "Kurz", "ziel_von_s": 18, "ziel_bis_s": 22})[1]
        k.logik.lauf_rezept, k.logik.bezug_aktiv = 0, True   # Bezug ohne Rezept begonnen
        k.api("PUT", "/api/v1/rezepte/aktiv", {}, {"id": r["id"]})
        k._zustand_bauen()
        self.assertEqual(jetzt(k)["von_s"], 25)
        k.logik.bezug_aktiv = False
        k._zustand_bauen()
        self.assertEqual(jetzt(k)["von_s"], 18)


class Oberflaechen(unittest.TestCase):
    """Keine Oberfläche rechnet das Ziel selbst: sonst laufen Web, Display und Bewertung wieder auseinander."""

    def test_web_liest_nur_den_block(self):
        for f in sorted(WEB.rglob("*.js")):
            q = f.read_text(encoding="utf-8")
            for m in re.finditer(r'["\']shot\.(?:ziel_von_s|ziel_bis_s|warn_ab_s)["\']', q):
                self.assertIn(f.name, ("einst.js", "ziel.js"), f"{f.name}: {q[max(0, m.start() - 40):m.end()]}")

    def test_displays_lesen_nur_den_block(self):
        dwin = (WURZEL / "firmware/n/components/n_kern/src/n_dwin.c").read_text(encoding="utf-8")
        self.assertNotIn("shot.ziel_von_s", dwin)

    @unittest.skipUnless(shutil.which("node"), "node fehlt")
    def test_bilanz_ohne_von_hand_beendete(self):
        """„3 von 4 im Ziel“: Shots ohne Bewertung (von Hand weit vor dem Ziel beendet) zählen nicht mit und nehmen das Band nicht weg"""
        s = lambda d, b: {"dauer_s": d, "bewertung": b}
        z = {"von_s": 25, "bis_s": 30, "zu_lang_ab_s": None}
        faelle = [[s(27, "ziel"), s(20, "kurz"), s(26, None)], [s(27, "ziel"), s(27, "kurz")], [s(26, None)], []]
        prog = "import(process.argv[1]).then(m => console.log(JSON.stringify(JSON.parse(process.argv[2]).map(l => m.zielBilanz(l, JSON.parse(process.argv[3]))))))"
        aus = subprocess.run(["node", "-e", prog, str(WEB / "ziel.js"), json.dumps(faelle), json.dumps(z)], capture_output=True, text=True, timeout=30)
        self.assertEqual(0, aus.returncode, aus.stderr[-600:])
        self.assertEqual([{"im": 1, "gewertet": 2, "gilt": True}, {"im": 1, "gewertet": 2, "gilt": False}, {"im": 0, "gewertet": 0, "gilt": True},
                          {"im": 0, "gewertet": 0, "gilt": True}], json.loads(aus.stdout))

    @unittest.skipUnless(shutil.which("node"), "node fehlt")
    def test_schritt_zieht_nachbarn_mit(self):
        """web/ziel.js (± auf der Zielseite) an denselben Fällen wie nl_ziel_schritt in ziel_test.c."""
        faelle = json.loads((WURZEL / "firmware/n/test/ziel_faelle.json").read_text(encoding="utf-8"))
        prog = ("import(process.argv[1]).then(m=>{const f=JSON.parse(process.argv[2]);"
                "console.log(JSON.stringify(f.map(x=>m.zielSchritt(x.ist,x.feld,x.richtung,x.bereich))))})")
        aus = subprocess.run(["node", "-e", prog, str(WEB / "ziel.js"), json.dumps(faelle["faelle"])],
                             capture_output=True, text=True, check=True).stdout
        for f, r in zip(faelle["faelle"], json.loads(aus)):
            with self.subTest(f["name"]):
                self.assertEqual(r["neu"], f["neu"])
                self.assertEqual(r["mit"], f["mit"])
                if f["neu"] is None:   # gesperrt: das Blatt an der Zeile nennt den Grund
                    self.assertTrue(r["grund"])


if __name__ == "__main__":
    unittest.main()
