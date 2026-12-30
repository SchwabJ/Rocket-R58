"""Prüft das gebaute Wiki: python3 -B -m unittest discover -s werkzeuge/wiki

Gebaut wird aus dem öffentlichen Export. Gibt es export.py nicht (im öffentlichen Repo), ist das Repo selbst die Quelle.
"""
import json
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from urllib.parse import unquote

HIER = Path(__file__).resolve().parent
REPO = HIER.parent.parent
EXPORT = REPO / "werkzeuge/oeffentlich/export.py"
sys.path.insert(0, str(HIER))


def ohne_code(text):
    text = re.sub(r"(?ms)^[ \t]*(```|~~~).*?^[ \t]*\1[ \t]*$", "", text)
    return re.sub(r"`[^`\n]*`", "", text)


def verweise(text):
    text = ohne_code(text)
    aus = [(bool(m[1]), m[2]) for m in re.finditer(r"(!?)\[(?:[^\[\]]|\[[^\]]*\])*\]\(([^)\s]+)\)", text)]
    aus += [(True, m[1]) for m in re.finditer(r"\b(?:src|srcset)=\"([^\"]+)\"", text)]
    aus += [(False, m[1]) for m in re.finditer(r"<a\b[^>]*?\bhref=\"([^\"]+)\"", text)]
    return aus


class Wiki(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        t = Path(cls.tmp.name)
        cls.quelle = REPO
        import wiki_bauen
        if EXPORT.is_file():                  # gleiche Regeln wie export.py, ohne PDFs und Texterkennung (die dauern Minuten)
            cls.quelle = t / "export"
            wiki_bauen.oeffentlicher_text(cls.quelle)
        cls.ziel = t / "wiki"
        lauf = subprocess.run([sys.executable, "-B", str(HIER / "wiki_bauen.py"), str(cls.ziel), "--quelle", str(cls.quelle)],
                              capture_output=True, text=True)
        if lauf.returncode:
            raise AssertionError("wiki_bauen.py fehlgeschlagen:\n" + lauf.stderr[-3000:])
        cls.bauer = wiki_bauen
        cls.plan = json.loads((cls.quelle / "docs/wiki/seiten.json").read_text(encoding="utf-8"))
        cls.seiten = {p.stem: p.read_text(encoding="utf-8") for p in cls.ziel.glob("*.md")}

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    @unittest.skipUnless(EXPORT.is_file(), "ohne export.py gibt es keine Fundprüfung")
    def test_fund_hinterlaesst_keinen_ordner(self):
        # Erst zur Laufzeit zusammengesetzt, sonst schlüge die Fundprüfung des Exports schon bei dieser Datei an
        erfunden = {"MAC": ":".join(["3c", "5a", "b4", "12", "9f", "e7"]), "Zugangsdaten": "kennwort" + ': "' + "Erfunden" + 'Wert7"'}
        for art, wert in erfunden.items():
            for datei in ("docs/wiki/start.md", "docs/anleitung/updates.md"):
                with self.subTest(art=art, datei=datei), tempfile.TemporaryDirectory() as t:
                    quelle, ziel = Path(t) / "quelle", Path(t) / "wiki"
                    shutil.copytree(self.quelle, quelle)
                    with (quelle / datei).open("a", encoding="utf-8") as f:
                        f.write("\n" + wert + "\n")
                    lauf = subprocess.run([sys.executable, "-B", str(HIER / "wiki_bauen.py"), str(ziel), "--quelle", str(quelle)],
                                          capture_output=True, text=True)
                    self.assertNotEqual(lauf.returncode, 0)
                    self.assertIn("Fundprüfung", lauf.stderr)
                    self.assertFalse(ziel.exists())

    def inhalt(self):
        return {n: t for n, t in self.seiten.items() if not n.startswith("_")}

    def test_seiten_vollstaendig_und_in_der_seitenleiste(self):
        self.assertEqual(set(self.inhalt()), set(self.plan["seiten"]))
        self.assertIn("Home", self.seiten)
        self.assertIn("_Footer", self.seiten)
        leiste = [z.split("#")[0] for _, z in verweise(self.seiten["_Sidebar"])]
        self.assertEqual(sorted(leiste), sorted(self.inhalt()), "jede Seite genau einmal in der Seitenleiste")

    def test_interne_verweise_und_anker(self):
        anker = {n: self.bauer.anker_einer_seite(t) for n, t in self.seiten.items()}
        tot = []
        for name, text in self.seiten.items():
            for _, ziel in verweise(text):
                if re.match(r"[a-z][a-z0-9+.-]*:", ziel, re.I):
                    continue
                seite, _, a = unquote(ziel).partition("#")
                seite = seite or name
                if seite not in self.inhalt() or (a and a not in anker[seite]):
                    tot.append(f"{name}: {ziel}")
        self.assertEqual(tot, [])

    def test_repo_verweise_und_bilder(self):
        fehlt = []
        for name, text in self.seiten.items():
            for bild, ziel in verweise(text):
                m = re.match(r"https://github\.com/SchwabJ/Rocket-R58/(?:blob|tree)/main/([^#?]*)", ziel)
                r = re.match(r"https://raw\.githubusercontent\.com/SchwabJ/Rocket-R58/main/([^#?]*)", ziel)
                if m or r:
                    if not (self.quelle / unquote((m or r)[1])).exists():
                        fehlt.append(f"{name}: {ziel}")
                elif bild and not ziel.startswith("https://"):
                    fehlt.append(f"{name}: Bild ohne absolute Adresse {ziel}")
        self.assertEqual(fehlt, [])

    def test_jeder_abschnitt_zugeordnet_oder_begruendet(self):
        self.assertEqual(self.bauer.Bau(self.quelle).pruefe_abdeckung(), [])
        for e in self.plan["nicht"] + self.plan["zeilen_weg"]:
            self.assertTrue(e.get("grund", "").strip(), e)

    def test_fehlercodes(self):
        handbuch = (self.quelle / "docs/handbuch.md").read_text(encoding="utf-8")
        codes = re.findall(r"(?m)^\| (F\d\d) \| [^|]+ \| ([^|]+) \|", handbuch)
        self.assertGreaterEqual(len(codes), 27)
        uebersicht, einzeln = self.seiten["Fehler-und-Hilfe"], self.seiten["Fehlercodes"]
        for code, hilfe in codes:
            self.assertIn(f"| {code} |", uebersicht)
            if hilfe.strip() == "kommt hier nicht vor":
                self.assertIn(code, einzeln)
                continue
            m = re.search(rf"(?ms)^## {code} .*?(?=^## |\Z)", einzeln)
            self.assertTrue(m, code)
            self.assertIn("**Mögliche Ursachen**", m[0], code)
            self.assertIn("**Abhilfe**", m[0], code)

    def test_keine_leeren_seiten_und_aufbau(self):
        for name, text in self.inhalt().items():
            rumpf = text.split("\n---\n**Weiter mit")[0]
            self.assertIn("**Weiter mit", text, name)
            self.assertGreater(len(rumpf.split()), 60, name)
            self.assertFalse(text.lstrip().startswith("#"), f"{name}: erst ein Satz, worum es geht")
            for m in re.finditer(r"(?m)^(#{2,6}) .*\n+(?=(#{2,6}) |\Z)", rumpf):
                self.assertGreater(len(m[2]), len(m[1]), f"{name}: leere Überschrift {m[0].strip()}")

    def test_fundpruefung_und_schreibweise(self):
        funde = []
        if EXPORT.is_file():
            sys.path.insert(0, str(EXPORT.parent))
            import export
            for n, t in self.seiten.items():
                funde += export.pruefen(n + ".md", t) + export.pruefen(n + ".md (Dateiname)", n)
            for p in (self.quelle / "werkzeuge/wiki").glob("*.py"):      # auch diese Dateien gehen nach draußen
                funde += export.pruefen("werkzeuge/wiki/" + p.name, p.read_text(encoding="utf-8"))
        for n, t in self.seiten.items():
            klar = ohne_code(t)
            for muster in (r"(?<=[\w“).,]) [–—] (?=[\w„(])", r"\d[  ]K\b", r"(?i)vertrag(?!en\b|e[ns]? )", r"(?i)matter-zertifiziert", r"(?i)druckprofil"):
                funde += [f"{n}: {m[0]!r}: …{klar[max(0, m.start() - 40):m.end() + 20]}…" for m in re.finditer(muster, klar)]
        self.assertEqual(funde, [])


if __name__ == "__main__":
    unittest.main()
