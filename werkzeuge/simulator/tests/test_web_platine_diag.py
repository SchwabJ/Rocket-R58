"""Fehler, Diagnose und Service der Hauptplatine (firmware/n/web/platine_diag.js): Bewertung, Livewerte, Reihenfolge und Bericht als reine
Funktionen in node, dazu die Verweise im Quelltext. Felder: docs/plans/2026-12-22-api-platine.json."""
import json
import pathlib
import re
import subprocess
import unittest

WURZEL = pathlib.Path(__file__).resolve().parents[3]
WEB = WURZEL / "firmware/n/web"
API = json.loads((WURZEL / "docs/plans/2026-12-22-api-platine.json").read_text(encoding="utf-8"))
DIAG = API["GET platine/diagnose"]["antwort"]


def js(ausdruck, **daten):
    """ausdruck darf alles aus platine_diag.js als M.… und die übergebenen Daten als D.… benutzen."""
    quelle = f"const M = await import({json.dumps((WEB / 'platine_diag.js').as_uri())}); const D = {json.dumps(daten)}; console.log(JSON.stringify({ausdruck} ?? null));"
    r = subprocess.run(["node", "--input-type=module", "-e", quelle], capture_output=True, text=True, timeout=30)
    if r.returncode:
        raise AssertionError(r.stderr)
    return json.loads(r.stdout)


def diag(**anders):
    """Gesunde Platine; anders ersetzt einzelne Felder, z. B. reset={"grund": 4}."""
    d = json.loads(json.dumps(DIAG))
    d["reset"] = {"ursache": 1, "text": "Netz eingeschaltet", "grund": 0, "grund_text": None, "zahl": 0}
    d["takt"] = {"abweichung_promille": 1, "gemessen_s": 600, "korrektur": 0, "vorschlag": 0}
    for k, v in anders.items():
        d[k] = {**d[k], **v} if isinstance(v, dict) else v
    return d


def punkte(d, vorher=None):
    return {p["id"]: p for g in js("M.gruppen(D.d, D.v)", d=d, v=vorher) for p in g["punkte"]}


FEHLER = [{"nr": n, "name": f"Name {n}", "zustand": z, "zuletzt": t, "anzahl": a, "quittierbar": q}
          for n, z, t, a, q in [(1, "frei", None, 0, True), (4, "verriegelt", 200, 1, True), (5, "frei", 900, 3, True), (12, "aktiv", 100, 1, True),
                                (19, "aktiv", 300, 1, False), (101, "frei", None, 0, False), (102, "aktiv", 50, 1, False)]]


class Zusammenfassung(unittest.TestCase):
    def test_anstehender_fehler_fuehrt(self):
        f = lambda nr, name, q=True, z="aktiv": {"nr": nr, "name": name, "quittierbar": q, "zustand": z}
        g = lambda fehler, **d: js("M.gesamt(M.gruppen(D.d), D.fehler)", d=diag(**d), fehler=fehler)
        a = g([f(1, "Fühler"), f(10, "Kaffeeheizung schaltet nicht ab")], display={"verbunden": False})
        self.assertEqual({"stand": "rot", "text": "F10 Kaffeeheizung schaltet nicht ab", "ziel": "#/fehler?nr=10", "weitere": 1}, a)
        self.assertEqual({"stand": "gelb", "text": "F21 Einrichtung", "ziel": "#/fehler?nr=21", "weitere": 0}, g([f(21, "Einrichtung", False)]))
        self.assertEqual({"stand": "gut", "text": "Alles in Ordnung"}, g([f(10, "Kaffeeheizung", z="frei")]))


class EspSpeicher(unittest.TestCase):
    N = {"heap_frei": 78848, "heap_min": 16948}

    def test_werte_und_kopplung(self):
        p = js("M.espPunkt(D.n)", n=self.N)
        self.assertEqual(("neutral", 2), (p["stand"], len(p["zeilen"])))
        self.assertIn("KB", p["text"])
        m = {"frei_vorher": 78848, "block_vorher": 31744, "frei_tiefstwert": 51200, "stapel_frei": 3200}
        z = dict(js("M.espPunkt(D.n, D.m)", n=self.N, m=m)["zeilen"])
        self.assertTrue(z["Größter Block vor dem Koppeln"].startswith("31"))
        self.assertTrue(z["Kleinster Wert beim Koppeln"].startswith("50"))
        self.assertIn("3.200", z["Freier Stapel von Matter"].replace("3200", "3.200"))

    def test_ohne_werte_kein_eintrag(self):
        self.assertNotIn("esp_speicher", punkte(diag()))
        self.assertEqual("–", js("M.espPunkt(D.n)", n={"heap_frei": None, "heap_min": None})["text"])


class Quittieren(unittest.TestCase):
    def test_antwort_nennt_grund_und_naechsten_schritt(self):
        a = lambda noch: js("M.quittAntwort(D.noch)", noch=noch)
        for noch in ([10], [11], [1, 11]):
            self.assertIn("Netzstecker ziehen", a(noch))
        for noch in ([6], [7], [6, 7]):
            self.assertEqual(a(noch), "Die Maschine erst 30 Minuten am Strom abkühlen lassen, dann quittieren")
        self.assertEqual(a([4]), "Noch zu heiß. Erst abkühlen lassen, dann quittieren")
        self.assertEqual(a([1]), "Ursache besteht noch, erst beheben")
        self.assertEqual(a([1, 2]), "Bei 2 Fehlern besteht die Ursache noch")


class Ampel(unittest.TestCase):
    def test_gesund(self):
        p = punkte(diag())
        self.assertEqual({"gut"}, {p[i]["stand"] for i in ("esp", "display", "takt", "kaffee", "dampf", "sonde", "tank", "reset", "speicher")})
        self.assertEqual({"neutral"}, {p[i]["stand"] for i in ("hebel", "ausgaenge")})
        self.assertEqual({"stand": "gut", "text": "Alles in Ordnung"}, js("M.gesamt(M.gruppen(D.d))", d=diag()))

    def test_verbindungen(self):
        p = punkte(diag(display={"verbunden": False}))
        self.assertEqual(["gelb", "getrennt"], [p["display"]["stand"], p["display"]["text"]])
        self.assertEqual({"stand": "gelb", "text": "1 Hinweis"}, js("M.gesamt(M.gruppen(D.d))", d=diag(display={"verbunden": False})))

    def test_zaehler_nur_wenn_sie_steigen(self):
        """Für Leitungsfehler gibt es keine belegte Grenze: Ein Stand sagt nichts, ein Anstieg beim Zusehen schon."""
        d = diag(esp={"fehler": 200, "crc": 3})
        self.assertEqual("gut", punkte(d)["esp"]["stand"])
        self.assertEqual("gut", punkte(d, d)["esp"]["stand"])
        self.assertEqual("gelb", punkte(d, diag(esp={"fehler": 199, "crc": 3}))["esp"]["stand"])
        self.assertEqual("gut", punkte(d, diag(esp={"fehler": 9000, "crc": 3}))["esp"]["stand"])   # nach einem Neustart zählt es von vorn

    def test_takt(self):
        for vorschlag, stand in ((None, "gut"), (0, "gut"), (-4, "gelb")):   # vorschlag = korrektur: nichts nötig (n_takt.h)
            self.assertEqual(stand, punkte(diag(takt={"vorschlag": vorschlag}))["takt"]["stand"], vorschlag)
        self.assertEqual("neutral", punkte(diag(takt={"abweichung_promille": None, "vorschlag": None}))["takt"]["stand"])
        self.assertTrue(js("M.taktOffen(D.d)", d=diag(takt={"vorschlag": -4})))
        self.assertFalse(js("M.taktOffen(D.d)", d=diag(takt={"korrektur": -4, "vorschlag": -4})))

    def test_neustart_nach_grund(self):
        """Neustart auf Befehl (Grund 1) und Update (15) laufen auch über den Watchdog: keine Störung (hal_konst.h)."""
        for ursache, grund, stand in ((1, 0, "gut"), (2, 0, "gut"), (4, 0, "gut"), (3, 1, "gut"), (3, 15, "gut"), (3, 4, "gelb"), (3, 0, "gelb"), (5, 0, "gelb")):
            self.assertEqual(stand, punkte(diag(reset={"ursache": ursache, "grund": grund, "grund_text": "X"}))["reset"]["stand"], (ursache, grund))

    def test_speicher(self):
        self.assertEqual("gut", punkte(diag(speicher={"takt_max_us": 10000}))["speicher"]["stand"])   # OR_TAKT_MS = 10
        self.assertEqual("gelb", punkte(diag(speicher={"takt_max_us": 10001}))["speicher"]["stand"])
        self.assertEqual("gelb", punkte(diag(speicher={"stapel_frei": 0}))["speicher"]["stand"])

    def test_fuehler_und_wasser(self):
        d = diag(tank="leer", sonde={"zustand": "trocken", "roh": [1, 2]})
        d["fuehler"][0].update(grad=None, text="offen oder Kurzschluss")
        p = punkte(d)
        self.assertEqual(["rot", "gut", "gelb", "gelb"], [p[i]["stand"] for i in ("kaffee", "dampf", "sonde", "tank")])
        self.assertEqual("offen oder Kurzschluss", p["kaffee"]["text"])
        self.assertEqual("rot", punkte(diag(sonde={"zustand": "unbekannt", "roh": None}))["sonde"]["stand"])

    def test_lecksensor(self):
        """Eine Zeile gibt es nur mit eingeschaltetem Lecksensor. Nass ist rot, ohne Messwert gelb."""
        for leck in ("aus", None):
            self.assertNotIn("leck", punkte(diag(leck=leck)))
        for leck, stand in (("trocken", "gut"), ("nass", "rot"), ("kein Wert", "gelb")):
            p = punkte(diag(leck=leck))["leck"]
            self.assertEqual([stand, leck], [p["stand"], p["text"]])

    def test_null_in_jedem_feld(self):
        """Fehlt die Verbindung, steht überall null. Nichts darf umfallen, nichts darf grün oder rot werden."""
        ganz = {k: None for k in DIAG} | {"esp": {"verbunden": False, "rahmen": 5, "fehler": 0, "crc": 0}}
        p = punkte(ganz)
        self.assertEqual("rot", p.pop("esp")["stand"])
        self.assertEqual({"neutral"}, {x["stand"] for x in p.values()})
        for k, v in DIAG.items():
            teile = [k] if not isinstance(v, dict) else [f"{k}.{u}" for u in v]
            for t in teile:
                d = diag()
                if "." in t:
                    d[k][t.split(".")[1]] = None
                else:
                    d[k] = None
                for x in punkte(d).values():
                    self.assertNotRegex(json.dumps(x, ensure_ascii=False), r"null|undefined|NaN", t)
        self.assertEqual("neutral", punkte(diag(esp={"verbunden": None}))["esp"]["stand"])

    def test_ausgaenge(self):
        self.assertEqual("alle aus", punkte(diag(ausgaenge={"pumpe": False, "ssr_kaffee": False, "ssr_dampf": False, "ventil_kessel": False, "ventil_netz": False}))["ausgaenge"]["text"])
        self.assertEqual("Pumpe, Kesselventil", punkte(diag(ausgaenge={"pumpe": True, "ssr_kaffee": False, "ssr_dampf": False, "ventil_kessel": True, "ventil_netz": False}))["ausgaenge"]["text"])


class Livewerte(unittest.TestCase):
    def test_alle_pfade_der_fehlerhilfe(self):
        """Jeder Pfad, den die Fehlerhilfe nennt, hat hier einen Namen. Sonst stünde beim Fehler nichts."""
        q = WURZEL / "firmware/n/components/n_kern/src/n_fehler_hilfe.c"
        if not q.exists():
            self.skipTest("n_fehler_hilfe.c liegt noch nicht in diesem Zweig")
        pfade = {p for block in re.findall(r"\.werte = \{([^}]*)\}", q.read_text(encoding="utf-8")) for p in re.findall(r'"([^"]+)"', block)}
        self.assertGreater(len(pfade), 15)
        self.assertEqual([], [p for p in sorted(pfade) if not js("M.livewert(D.p, null, null)", p=p)])

    def test_werte(self):
        d, sw = diag(), API["GET platine/software"]["antwort"]
        for pfad, soll in {"fuehler.kaffee.grad": ["Kaffeekessel", "93,4 °C"], "ausgaenge.pumpe": ["Pumpe", "aus"], "sonde.zustand": ["Kesselsonde", "nass"],
                           "takt.abweichung_promille": ["Abweichung", "0,1 % zu schnell"], "software.laeuft.version": ["Version", "1.0"], "hebel": ["Hebel", "unten"],
                           "esp.verbunden": ["Verbindung zum ESP", "ja"], "reset.grund_text": ["Grund", "–"]}.items():
            self.assertEqual(soll, js("M.livewert(D.p, D.d, D.s)", p=pfad, d=d, s=sw), pfad)
        self.assertEqual(["Kaffeekessel", "–"], js("M.livewert('fuehler.kaffee.grad', null, null)"))
        self.assertIsNone(js("M.livewert('gibt.es.nicht', D.d, null)", d=d))


class Fehlerliste(unittest.TestCase):
    def test_reihenfolge(self):
        """Aktive zuerst, davon die, bei denen die Maschine steht; dann schon aufgetretene, dann der Rest."""
        r = js("(g => [g.aktiv, g.frueher, g.nie].map(l => l.map(f => f.nr)))(M.fehlerGruppen(D.f))", f=FEHLER)
        self.assertEqual([[4, 12, 102, 19], [5], [1, 101]], r)

    def test_farbe(self):
        """Rot: die Maschine steht. Gelb: sie läuft weiter (Hinweise und was nur der ESP sieht, außer 102, dem Lader)."""
        self.assertEqual(["rot", "rot", "gelb", "rot", "rot"], js("[4, 12, 19, 101, 102].map(n => M.fehlerFarbe(D.f.find(f => f.nr === n)))", f=FEHLER))

    def test_kuerzel(self):
        self.assertEqual(["F01", "F27", "", ""], js("[1, 27, 101, 107].map(M.kuerzel)"))   # ESP-Fehler nur mit Namen

    def test_quittieren(self):
        self.assertEqual([True, True, False, False, False], js("[4, 12, 19, 102, 1].map(n => M.quittierbar(D.f.find(f => f.nr === n)))", f=FEHLER))

    def test_haekchen_je_auftreten(self):
        """Tritt der Fehler neu auf, beginnt die Prüfung von vorn."""
        a = {"nr": 1, "zuletzt": 100, "anzahl": 1}
        self.assertNotEqual(js("M.auftreten(D.a)", a=a), js("M.auftreten(D.a)", a={**a, "zuletzt": 200, "anzahl": 2}))
        self.assertNotEqual(js("M.auftreten(D.a)", a={**a, "zuletzt": None}), js("M.auftreten(D.a)", a={**a, "zuletzt": None, "anzahl": 2}))


class Bericht(unittest.TestCase):
    def test_bericht(self):
        t = js("M.bericht({ d: D.d, sw: D.s, fehler: D.f, verlauf: [{ zeit: 1798040000, nr: 4, art: 'gekommen' }, { zeit: null, nr: 101, art: 'gegangen' }], esp: '1.4.2', jetzt: 1798040100000 })",
               d=diag(), s=API["GET platine/software"]["antwort"], f=FEHLER)
        for teil in ("F04 Name 4", "Name 102", "93,4 °C", "Version", "1.4.2", "gekommen", "Rohdaten"):
            self.assertIn(teil, t)
        self.assertNotRegex(t.split("Rohdaten")[0], r"null|undefined|NaN|F10[1-7]")

    def test_bericht_ohne_alles(self):
        t = js("M.bericht({ d: null, sw: null, fehler: null, verlauf: null, esp: null, jetzt: 1798040100000 })")
        self.assertNotRegex(t.split("Rohdaten")[0], r"null|undefined|NaN")


if __name__ == "__main__":
    unittest.main()
