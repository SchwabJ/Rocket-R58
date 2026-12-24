"""Aussehen der App, statisch aus firmware/n/web gelesen.

<html data-aussehen> kommt aus der Regel web.aussehen, bis zum Laden aus localStorage. Farben, Flächen, Radien,
Schrift und Abstände stehen je Aussehen als CSS-Variablen in app.css; Bausteine verwenden nur Variablen.
"""
import pathlib
import re
import unittest

WEB = pathlib.Path(__file__).resolve().parents[3] / "firmware/n/web"


def lesen(name: str) -> str:
    return (WEB / name).read_text(encoding="utf-8")


def tokenbloecke(css: str) -> dict:
    """Die drei Kopfblöcke [data-aussehen=A|B|C] mit ihren Variablennamen."""
    bloecke = {}
    for m in re.finditer(r"([^{}]*)\{([^{}]*)\}", css):
        kopf, rumpf = m.group(1), m.group(2)
        for a in "ABC":
            if re.search(rf"\[data-aussehen={a}\]\s*$", kopf.strip().split("\n")[-1]) or re.search(rf"\[data-aussehen={a}\]\s*$", kopf.strip()):
                bloecke[a] = (m.start(), m.end(), set(re.findall(r"(--[\w-]+)\s*:", rumpf)))
    return bloecke


class AussehenMechanik(unittest.TestCase):
    def test_kopfskript_setzt_nur_abc_vor_dem_stylesheet(self):
        html = lesen("index.html")
        self.assertIn('data-aussehen="B"', html)
        skript = html.index("r58.aussehen2")
        self.assertLess(skript, html.index("app.css"), "Aussehen muss vor dem Stylesheet gesetzt werden, sonst flackert es")
        self.assertIn("^[ABC]$", html)

    def test_app_liest_regel_und_hoert_auf_journal_regeln(self):
        app = lesen("app.js")
        self.assertIn('"web.aussehen"', app)
        self.assertRegex(app, r'art\s*===\s*"regeln"')
        self.assertIn("localStorage", app)
        self.assertIn("visibilitychange", app)

    def test_umschalter_fuer_app_und_display(self):
        einst = lesen("seiten/einst.js")
        for regel in ("web.aussehen", "anzeige.aussehen"):
            self.assertIn(f'"{regel}"', einst)
        for name in ("Klar", "Crema", "Glimmlicht"):
            self.assertIn(name, lesen("app.js"))


class AussehenVariablen(unittest.TestCase):
    css = lesen("app.css")

    def test_drei_bloecke_mit_gleichen_variablen(self):
        b = tokenbloecke(self.css)
        self.assertEqual(set(b), {"A", "B", "C"})
        self.assertGreater(len(b["A"][2]), 20)
        self.assertEqual(b["A"][2], b["B"][2], "B fehlt oder hat zusätzliche Variablen")
        self.assertEqual(b["A"][2], b["C"][2], "C fehlt oder hat zusätzliche Variablen")

    def test_palette_klar(self):
        a = re.search(r"\[data-aussehen=A\][^{]*\{([^}]*)\}", self.css).group(1)
        for name, wert in (("--grund", "#000000"), ("--flaeche", "#1C1C1F"), ("--kupfer", "#E0A868"), ("--dampf", "#8FBCE0"),
                           ("--bereit", "#6CC58A"), ("--heizt", "#F5C242"), ("--rot", "#F0736A")):
            self.assertRegex(a, rf"{name}\s*:\s*{wert}\b", name)

    def test_palette_crema(self):
        """B „Crema“ nach Konzept §4 B: Röstung, Fläche, Bernstein (Kaffee), Milchschaum (Dampf), Im Ziel, Fehler; Crema eigens."""
        b = re.search(r"\[data-aussehen=B\][^{]*\{([^}]*)\}", self.css).group(1)
        for name, wert in (("--grund", "#150D09"), ("--flaeche", "#231710"), ("--kupfer", "#EBA64F"), ("--dampf", "#FFF0DA"),
                           ("--bereit", "#B5D98F"), ("--ziel", "#B5D98F"), ("--rot", "#F27B63"), ("--crema", "#F2D5A6")):
            self.assertRegex(b, rf"{name}\s*:\s*{wert}\b", name)
        self.assertIn('"Avenir Next"', b, "Ziffern und Titel in Avenir Next (auf iOS vorhanden)")

    def regeln_nur_unter(self, marke, ende, praefix):
        """Jede Regel zwischen marke und ende beginnt in jedem Selektor mit praefix (auch innerhalb von @media)."""
        a = self.css.rindex("/*", 0, self.css.index(marke))          # ab dem Kommentar, in dem die Marke steht
        e = self.css.rindex("/*", 0, self.css.index(ende)) if ende else len(self.css)
        teil = self.css[a:e]
        teil = re.sub(r"/\*.*?\*/", "", teil, flags=re.S)
        teil = re.sub(r"@media[^{]*\{", "", teil)
        koepfe = [m.group(1).strip() for m in re.finditer(r"([^{}]+)\{[^{}]*\}", teil)]
        self.assertGreater(len(koepfe), 20)
        for kopf in koepfe:
            for t in re.split(r",(?![^()]*\))", kopf):
                if t.strip():
                    self.assertTrue(t.strip().startswith(praefix), kopf)

    def test_crema_regeln_nur_unter_b(self):
        """Eigene Regeln von B stehen alle unter [data-aussehen=B]; so bleibt A unverändert."""
        self.regeln_nur_unter("Aussehen B „Crema“ (Konzept", "Aussehen C „Glimmlicht“ (Konzept", "[data-aussehen=B]")

    def test_glimmlicht_regeln_nur_unter_c(self):
        """Eigene Regeln von C stehen alle unter [data-aussehen=C] und am Dateiende; so bleiben A und B unverändert."""
        self.assertLess(self.css.index("Aussehen B „Crema“ (Konzept"), self.css.index("Aussehen C „Glimmlicht“ (Konzept"))
        self.regeln_nur_unter("Aussehen C „Glimmlicht“ (Konzept", None, "[data-aussehen=C]")

    def test_palette_glimmlicht(self):
        """C „Glimmlicht“ nach Konzept §4 C: echtes Schwarz, Bernstein (Kaffee), Weißglut (Dampf), Glut (heizt), Bereit/Ziel,
        Fehler, Beschriftung; schmale Ziffern ohne Download, Versalien."""
        c = re.search(r"\[data-aussehen=C\][^{]*\{([^}]*)\}", self.css).group(1)
        for name, wert in (("--grund", "#000000"), ("--kupfer", "#FFB347"), ("--dampf", "#FFE7C2"), ("--heizt", "#FF6A2B"),
                           ("--bereit", "#8EE08C"), ("--ziel", "#8EE08C"), ("--rot", "#FF5A4A"), ("--beschriftung", "#B07A32")):
            self.assertRegex(c, rf"{name}\s*:\s*{wert}\b", name)
        self.assertIn('"Avenir Next Condensed"', c, "schmale Ziffern (auf iOS vorhanden)")
        self.assertRegex(c, r"--versal\s*:\s*uppercase")

    def test_glimmlicht_kontrast_fuer_text(self):
        """Textfarben in C erreichen auf Schwarz mindestens 4,5:1 (WCAG AA)."""
        c = re.search(r"\[data-aussehen=C\][^{]*\{([^}]*)\}", self.css).group(1)

        def lum(h):
            k = [int(h[i:i + 2], 16) / 255 for i in (1, 3, 5)]
            k = [x / 12.92 if x <= 0.03928 else ((x + 0.055) / 1.055) ** 2.4 for x in k]
            return 0.2126 * k[0] + 0.7152 * k[1] + 0.0722 * k[2]
        for name in ("--text", "--leise", "--beschriftung", "--kupfer", "--dampf", "--heizt", "--bereit", "--rot"):
            wert = re.search(rf"{name}\s*:\s*(#[0-9A-Fa-f]{{6}})", c).group(1)
            self.assertGreaterEqual((lum(wert) + 0.05) / 0.05, 4.5, f"{name} {wert}")

    def test_keine_farbwerte_ausserhalb_der_bloecke(self):
        b = tokenbloecke(self.css)
        ende = max(e for _, e, _ in b.values())
        rest = self.css[ende:]
        funde = []
        for nr, zeile in enumerate(rest.splitlines()):
            if ".mini" in zeile:      # Vorschau der drei Aussehen im Umschalter: zeigt bewusst deren eigene Farben
                continue
            if re.search(r"#[0-9a-fA-F]{3,8}\b|rgba?\(", zeile):
                funde.append(zeile.strip())
        self.assertEqual(funde, [])

    def test_seiten_ohne_feste_farben(self):
        funde = []
        dateien = [WEB / "app.js", WEB / "ui.js", WEB / "regel.js", WEB / "geraete.js"] + sorted((WEB / "seiten").glob("*.js"))
        for p in dateien:
            for zeile in p.read_text(encoding="utf-8").splitlines():
                if re.search(r"""["'`(:\s]#[0-9a-fA-F]{6}\b|rgba?\(\d""", zeile):
                    funde.append(f"{p.name}: {zeile.strip()[:90]}")
        self.assertEqual(funde, [])

    def test_andockstellen_fuer_b_und_c(self):
        ui = lesen("ui.js")
        self.assertRegex(ui, r"BAUSTEIN\s*=\s*\{")
        for name in ("zustandPunkt", "fortschritt", "kesselBlock", "shotSaeulen", "shotLeiste", "sollGross", "rezeptMarke", "zeitplanZeile"):
            self.assertRegex(ui, rf"export (function|const) {name}\b")
        for name in ("kesselBlock", "shotLeiste", "sollGross", "rezeptMarke", "zeitplanZeile"):   # Crema liefert eigenes HTML
            self.assertRegex(ui[ui.index("  B: {"):ui.index("  C: {")], rf"\b{name}:", name)
        teil_c = ui[ui.index("  C: {"):ui.index("function leuchtbalken")]
        for name in ("fortschritt", "kesselBlock", "shotSaeulen", "shotLeiste", "sollGross", "zeitplanZeile", "gruppenKopf"):   # Glimmlicht
            self.assertRegex(teil_c, rf"\b{name}:", name)
        self.assertRegex(ui, r"export const gruppenKopf\b")


if __name__ == "__main__":
    unittest.main()
