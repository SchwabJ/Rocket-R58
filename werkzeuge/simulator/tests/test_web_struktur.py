"""Struktur der Web-App (statisch aus app.js gelesen):
vier Reiter, jede der 31 früheren Seiten hat genau einen Ort, jede Unterseite ist von ihrer Elternseite aus verlinkt,
alte Adressen leiten weiter, und an Werten steht kein „≈“ mehr."""
import pathlib
import re
import unittest

from web_quelle import ohne_t

WEB = pathlib.Path(__file__).resolve().parents[3] / "firmware/n/web"
APP = ohne_t((WEB / "app.js").read_text(encoding="utf-8"))

# Die 31 Seiten vor dem Umbau (SEITEN.id) und ihr neuer Ort nach Konzept §3.2: [neue id, Pfad der Eltern bis zum Reiter]
ORTE = {
    "jetzt": ("maschine", ["maschine"]),
    "bezuege": ("logbuch", ["verlauf"]),
    "verlauf": ("heizung", ["verlauf"]),
    "plaene": ("zeitplan", ["maschine"]),
    "mehr": ("einstellungen", ["einstellungen"]),
    "rezepte": ("rezepte", ["kaffee"]),
    "shot": ("shot", ["rezepte"]),
    "erinnerungen": ("erinnerungen", ["einstellungen"]),
    "anzeige": ("anzeige", ["an-der-maschine", "einstellungen"]),
    "licht": ("licht", ["an-der-maschine", "einstellungen"]),
    "toene": ("toene", ["an-der-maschine", "einstellungen"]),
    "mini": ("mini", ["an-der-maschine", "einstellungen"]),
    "kessel": ("temperaturen", ["einstellungen"]),
    "wasser": ("wasser", ["einstellungen"]),
    "fuehler": ("fuehler", ["technik-service", "einstellungen"]),
    "regler": ("regler", ["technik-service", "einstellungen"]),
    "sicherheit": ("sicherheit", ["technik-service", "einstellungen"]),
    "anschluesse": ("anschluesse", ["technik-service", "einstellungen"]),
    "diagnose": ("diagnose", ["technik-service", "einstellungen"]),
    "service": ("service", ["technik-service", "einstellungen"]),
    "inbetrieb": ("inbetrieb", ["technik-service", "einstellungen"]),
    "einrichtung": ("einrichtung", ["technik-service", "einstellungen"]),
    "home": ("home", ["verbindungen", "einstellungen"]),
    "wlan": ("wlan", ["verbindungen", "einstellungen"]),
    "system": ("system", ["verbindungen", "einstellungen"]),
    "analyse": ("analyse", ["entwickler", "technik-service", "einstellungen"]),
    "technik": ("technik", ["entwickler", "technik-service", "einstellungen"]),
    "regeln": ("regeln", ["entwickler", "technik-service", "einstellungen"]),
    "admin": ("admin", ["entwickler", "technik-service", "einstellungen"]),
    "sichern": ("sichern", ["sichern-handbuch", "einstellungen"]),
    "handbuch": ("handbuch", ["sichern-handbuch", "einstellungen"]),
}
# Gruppenseiten, die der Umbau neu einführt (nur Zeilen zu Unterseiten)
GRUPPEN = {"an-der-maschine", "verbindungen", "technik-service", "entwickler", "sichern-handbuch"}
# Seiten, die nach dem Umbau neu dazukamen (keine frühere Seite): Einstellungen › Aussehen
# Vorbrühen im Reiter „Kaffee“ und die Hauptplatine mit eigener Software (Gesamtpaket), die Mühle an der Steckdose
NEU = {"aussehen", "platine-software", "platine-aufspielen", "platine-einrichtung", "fehler", "platine-diagnose", "platine-service", "muehle", "mqtt", "zugang", "strom", "vorbruehen", "region", "waage", "waage-siebtraeger", "ende", "status-led"}


def seiten():
    """SEITEN aus app.js: id → {titel, eltern, reiter, modul}."""
    block = APP[APP.index("export const SEITEN = ["):APP.index("];", APP.index("export const SEITEN = ["))]
    s = {}
    for z in re.finditer(r"\{ id: \"([^\"]+)\", titel: \"([^\"]+)\"(.*?)modul: ([^\n]+?) \},?\n", block):
        rest = z.group(3)
        el = re.search(r'eltern: "([^"]+)"', rest)
        au = re.search(r'auch: "([^"]+)"', rest)
        re_ = re.search(r'reiter: "([^"]+)"', rest)
        s[z.group(1)] = {"titel": z.group(2), "eltern": el and el.group(1), "auch": au and au.group(1),
                         "reiter": re_ and re_.group(1), "modul": z.group(4)}
    return s


def reiter():
    block = APP[APP.index("export const REITER = ["):APP.index("];", APP.index("export const REITER = ["))]
    return re.findall(r'id: "([^"]+)"', block)


def alt():
    m = re.search(r"export const ALT = \{([^}]*)\}", APP)
    return dict(re.findall(r'(\w+): "([^"]+)"', m.group(1)))


def moduldatei(modul):
    """Datei der Seite aus dem Eintrag „modul“ (direkter Import oder einst/regelEinst/gruppe)."""
    m = re.search(r'import\("\./(seiten/[a-z_]+\.js)"\)', modul)
    if m:
        return m.group(1)
    m = re.match(r"(einst|regelEinst|gruppe)\(", modul)
    return {"einst": "seiten/einst.js", "regelEinst": "seiten/regel_einst.js", "gruppe": "seiten/gruppe.js"}[m.group(1)]


def gruppenAbschnitte(text):
    """INHALT in seiten/gruppe.js nach Gruppe aufteilen: name → Quelltext ihres Abschnitts."""
    block = text[text.index("const INHALT = {"):text.index("\n};", text.index("const INHALT = {"))]
    marken = [(m.group(1) or m.group(2), m.start()) for m in re.finditer(r'^  (?:"([a-z-]+)"|([a-z]+)): ', block, re.M)]
    return {n: block[a:(marken[i + 1][1] if i + 1 < len(marken) else len(block))] for i, (n, a) in enumerate(marken)}


class Struktur(unittest.TestCase):
    def setUp(self):
        self.s = seiten()

    def test_vier_reiter(self):
        self.assertEqual(reiter(), ["maschine", "kaffee", "verlauf", "einstellungen"])

    def test_jede_fruehere_seite_hat_genau_einen_ort(self):
        self.assertEqual(len(ORTE), 31)
        neu = [n for n, _ in ORTE.values()]
        self.assertEqual(len(set(neu)), 31, "zwei alte Seiten auf demselben Ort")
        # SEITEN enthält genau die 31 Orte und die Gruppenseiten, keine Seite doppelt
        self.assertEqual(set(self.s), set(neu) | GRUPPEN | NEU)
        ids = re.findall(r'\{ id: "([^"]+)"', APP[APP.index("export const SEITEN = ["):])
        self.assertEqual(len(ids), len(set(ids)), "id doppelt in SEITEN")

    def test_eltern_bis_zum_reiter(self):
        r = set(reiter())
        for alt_id, (id_, pfad) in ORTE.items():
            with self.subTest(alt=alt_id):
                kette, d, n = [], self.s[id_], 0
                while d["eltern"] and n < 8:
                    kette.append(d["eltern"])
                    d = self.s.get(d["eltern"]) or {"eltern": None, "reiter": d["eltern"]}
                    n += 1
                ende = d["reiter"] or id_
                self.assertIn(ende, r)
                self.assertEqual(kette or [ende], pfad, f"{id_}: {kette} statt {pfad}")
        for g in GRUPPEN:
            self.assertEqual(self.s[g]["modul"], f'gruppe("{g}")')

    def test_unterseite_ist_von_der_elternseite_verlinkt(self):
        for id_, d in self.s.items():
            if not d["eltern"]:
                continue
            with self.subTest(seite=id_):
                datei = moduldatei(self.s[d["eltern"]]["modul"])
                text = ohne_t((WEB / datei).read_text(encoding="utf-8"))
                if datei == "seiten/gruppe.js":   # nur im Abschnitt der eigenen Gruppe
                    text = gruppenAbschnitte(text)[d["eltern"]]
                self.assertIn(f'zeile("{id_}"' if d["eltern"] == "rezepte" else f'"#/{id_}"', text, f"{id_} fehlt in {datei} ({d['eltern']})")

    def test_geraete_liegen_zusammen(self):
        """Displays, Mühle und beide Waagen stehen unter einem Punkt „Geräte“, wie am großen Display"""
        self.assertEqual("Geräte", self.s["an-der-maschine"]["titel"])
        self.assertEqual({"anzeige", "licht", "toene", "mini", "status-led", "muehle", "waage", "waage-siebtraeger"},
                         {i for i, d in self.s.items() if d["eltern"] == "an-der-maschine"})
        self.assertEqual(["Großes Display", "Kleines Display", "Status-LED", "Waage unter der Tasse", "Waage für den Siebträger"],
                         [self.s[i]["titel"] for i in ("anzeige", "mini", "status-led", "waage", "waage-siebtraeger")])
        haupt = ohne_t((WEB / "seiten/einstellungen.js").read_text(encoding="utf-8"))
        for weg in ("#/muehle", "#/waage", "#/anzeige"):
            self.assertNotIn(weg, haupt)

    def test_wege_im_handbuch_passen(self):
        """Wege wie „Einstellungen › Geräte › Mühle“ in Handbuch und Anleitung müssen in der App genau so zu finden sein.
        Ein Weg endet, sobald nach dem Seitennamen kein „›“ folgt; tiefere Glieder werden nicht geprüft."""
        ober = {d["titel"]: i for i, d in self.s.items() if d["eltern"] == "einstellungen" or d.get("auch") == "einstellungen"}
        # Schalter und Zeilen auf einer Seite selbst, die hinter dem Seitennamen stehen dürfen
        seitenzeilen = ("Handbuch", "Einstellungen sichern")
        root = pathlib.Path(__file__).resolve().parents[3]
        fehler = []
        for rel in ("docs/handbuch.md", "docs/anleitung/bedienung.md", "docs/anleitung/updates.md", "docs/anleitung/aufsetzen.md"):
            for nr, zeile in enumerate((root / rel).read_text(encoding="utf-8").splitlines(), 1):
                text = zeile.replace("**", "")
                for m in re.finditer(r"Einstellungen › ", text):
                    rest = text[m.end():]
                    seite = max((t for t in ober if rest.startswith(t)), key=len, default=None)
                    if seite is None:
                        el1 = re.split(r"[.›]", rest)[0].strip()[:60]
                        fehler.append(f"{rel}:{nr}: Weg „Einstellungen › {el1}“ – „{el1}“ ist keine Seite unter Einstellungen")
                        continue
                    rest = rest[len(seite):].lstrip()
                    if not rest.startswith("›"):
                        continue
                    rest = rest[1:].lstrip()
                    unter = [d["titel"] for d in self.s.values() if d["eltern"] == ober[seite]]
                    if not unter:
                        continue
                    zweite = max((t for t in unter + list(seitenzeilen) if rest.startswith(t)), key=len, default=None)
                    if zweite is None:
                        el2 = re.split(r"[.›]", rest)[0].strip()[:60]
                        fehler.append(f"{rel}:{nr}: Weg „Einstellungen › {seite} › {el2}“ – „{el2}“ steht nicht unter „{seite}“")
        self.maxDiff = None
        self.assertEqual([], fehler, "Wege, die in der App so nicht zu finden sind")

    def test_reiter_und_segmente(self):
        self.assertEqual({i for i, d in self.s.items() if d["reiter"]}, {"maschine", "rezepte", "logbuch", "heizung", "einstellungen"})
        self.assertEqual(self.s["rezepte"]["reiter"], "kaffee")
        self.assertEqual({self.s["logbuch"]["reiter"], self.s["heizung"]["reiter"]}, {"verlauf"})
        ui = ohne_t((WEB / "ui.js").read_text(encoding="utf-8"))
        self.assertIn('seg("logbuch", "Bezüge")', ui)
        self.assertIn('seg("heizung", "Heizung")', ui)

    def test_alte_adressen_leiten_weiter(self):
        a = alt()
        for alt_id, (id_, _) in ORTE.items():
            if alt_id != id_ and alt_id != "verlauf":   # „verlauf“ ist der Reiter selbst und führt auf seine linke Hälfte
                self.assertEqual(a.get(alt_id), id_, alt_id)
        for ziel in a.values():
            self.assertIn(ziel, self.s)
        # Der Teil nach „?“ bleibt erhalten (z. B. #/kessel?e=… aus dem Handbuch)
        self.assertIn('location.replace("#/" + ALT[id] + rest)', APP)

    def test_einstellungs_verweise_zeigen_auf_vorhandene_seiten(self):
        r = ohne_t((WEB / "regel.js").read_text(encoding="utf-8"))
        block = r[r.index("const SEITE_LISTE = {"):r.index("};", r.index("const SEITE_LISTE = {"))]
        seiten_ = re.findall(r"^\s+(\w+): \"", block, re.M)
        for s in seiten_:
            self.assertIn(s, self.s)
        self.assertNotIn("kessel", seiten_)
        # Reglerwerte auf „Regler“, Abschaltgrenzen auf „Sicherheitsgrenzen“
        self.assertRegex(block, r'regler: "[^"]*kaffee_kp')
        self.assertRegex(block, r'sicherheit: "[^"]*tmax_kaffee')

    def test_keine_alten_adressen_in_verweisen(self):
        for p in WEB.rglob("*.js"):
            t = ohne_t(p.read_text(encoding="utf-8"))
            for alt_id in ("jetzt", "bezuege", "plaene", "mehr", "kessel"):
                self.assertNotIn(f'href="#/{alt_id}', t, f"{p.name}: #/{alt_id}")

    def test_kein_naeherungszeichen_in_der_oberflaeche(self):
        for p in list(WEB.rglob("*.js")) + list(WEB.rglob("*.html")):
            if p.name == "qr.js":
                continue
            q = p.read_text(encoding="utf-8")
            self.assertNotIn("≈", ohne_t(q) if p.suffix == ".js" else q, p.name)

    def test_verlauf_diagramm_nur_im_reiter_verlauf(self):
        m = ohne_t((WEB / "seiten/maschine.js").read_text(encoding="utf-8"))
        self.assertNotIn("/api/v1/verlauf", m)
        self.assertNotIn("linien(", m)
        self.assertIn("/api/v1/verlauf", ohne_t((WEB / "seiten/heizung.js").read_text(encoding="utf-8")))


if __name__ == "__main__":
    unittest.main()
