"""Glas und Bewegung, statisch aus firmware/n/web gelesen.

Glas nur in der Navigationsebene (Reiterleiste, Segmente, Blätter), Tönung je Aussehen aus Variablen. Barrierefreiheit:
prefers-reduced-motion blendet über statt zu gleiten, prefers-reduced-transparency und fehlendes backdrop-filter geben
deckende Flächen. Animiert werden nur transform und opacity. Beschriftungen auf Glas erreichen 4,5:1 auch über hellem Inhalt.
"""
import pathlib
import re
import unittest

WEB = pathlib.Path(__file__).resolve().parents[3] / "firmware/n/web"
CSS = (WEB / "app.css").read_text(encoding="utf-8")
JS = (WEB / "bewegung.js").read_text(encoding="utf-8")


def ohne_kommentare(s: str) -> str:
    return re.sub(r"/\*.*?\*/", "", s, flags=re.S)


def glasteil() -> str:
    """Der gemeinsame Abschnitt „Glas und Bewegung“ (vor den Regeln von B)."""
    a = CSS.index("Glas und Bewegung (P14")
    e = CSS.index("Aussehen B „Crema“ (Konzept")
    return ohne_kommentare(CSS[a:e].split("*/", 1)[1])


def block(css: str, kopf: str) -> str:
    """Rumpf einer @-Regel mit verschachtelten Klammern."""
    i = css.index(kopf)
    j = css.index("{", i) + 1
    tiefe = 1
    k = j
    while tiefe:
        tiefe += {"{": 1, "}": -1}.get(css[k], 0)
        k += 1
    return css[j:k - 1]


def token(a: str) -> dict:
    rumpf = re.search(rf"\[data-aussehen={a}\][^{{]*\{{([^}}]*)\}}", CSS).group(1)
    return dict(re.findall(r"(--[\w-]+)\s*:\s*([^;]+);", rumpf))


def farbe(wert: str):
    """#RRGGBB oder rgba(r, g, b, a) → ((r, g, b), a)."""
    wert = wert.strip()
    if wert.startswith("#"):
        return tuple(int(wert[i:i + 2], 16) for i in (1, 3, 5)), 1.0
    z = [float(x) for x in re.findall(r"[\d.]+", wert)]
    return tuple(z[:3]), z[3]


def lum(rgb) -> float:
    k = [c / 255 for c in rgb]
    k = [x / 12.92 if x <= 0.03928 else ((x + 0.055) / 1.055) ** 2.4 for x in k]
    return 0.2126 * k[0] + 0.7152 * k[1] + 0.0722 * k[2]


def kontrast(a, b) -> float:
    la, lb = sorted((lum(a), lum(b)), reverse=True)
    return (la + 0.05) / (lb + 0.05)


def ueber(oben, alpha, unten):
    return tuple(o * alpha + u * (1 - alpha) for o, u in zip(oben, unten))


class GlasFlaechen(unittest.TestCase):
    def test_glas_variablen_in_jedem_aussehen(self):
        for a in "ABC":
            t = token(a)
            for name in ("--nav-toenung", "--nav-deckend", "--blatt-toenung", "--nav-filter", "--nav-licht", "--nav-rand",
                         "--nav-schrift", "--nav-aktiv", "--linse-grund", "--linse-rand", "--linse-glimmen"):
                self.assertIn(name, t, f"{a} {name}")
            self.assertRegex(t["--nav-filter"], r"blur\(\d+px\)")
        self.assertEqual(token("C")["--grund"].strip(), "#000000", "in C bleibt der Grund echtes Schwarz")

    def test_jedes_backdrop_filter_mit_webkit(self):
        css = re.sub(r"@supports[^{]*", "", ohne_kommentare(CSS))   # die Bedingung von @supports ist keine Deklaration
        for m in re.finditer(r"(?<![-\w])backdrop-filter\s*:\s*([^;}]+)", css):
            vorher = css[max(0, m.start() - 200):m.start()]
            self.assertIn(f"-webkit-backdrop-filter: {m.group(1).strip()}", vorher, m.group(0))

    def test_hoechstens_drei_flaechen_mit_unschaerfe(self):
        """Mit Unschärfe: Leiste, Blatt, Blattkopf (erst wenn Inhalt unter ihn scrollt). Bei offenem Blatt verliert die
        Leiste ihre Unschärfe, so sind es nie mehr als drei zugleich."""
        teil = glasteil()
        flaechen = set()
        for m in re.finditer(r"([^{}]+)\{([^{}]*)\}", teil):
            if re.search(r"(?<![-\w])backdrop-filter\s*:\s*var\(--nav-filter\)", m.group(2)):
                flaechen |= {s.strip() for s in re.split(r",(?![^()]*\))", m.group(1))}
        self.assertEqual(flaechen, {"nav#reiter", ".blatt", ".blatt.gescrollt > .blatt-kopf"})
        aus = re.search(r"body:has\(\.blatt-grund\) nav#reiter\s*\{([^}]*)\}", teil)
        self.assertIsNotNone(aus, "bei offenem Blatt: Leiste ohne Unschärfe")
        self.assertRegex(aus.group(1), r"(?<![-\w])backdrop-filter:\s*none")

    def test_ruecksicht_auf_transparenz(self):
        """Ohne backdrop-filter (@supports) und bei „Transparenz reduzieren“ werden alle Glasflächen deckend."""
        teil = glasteil()
        ohne = block(teil, "@supports not ((-webkit-backdrop-filter: blur(1px)) or (backdrop-filter: blur(1px)))")
        weniger = block(teil, "@media (prefers-reduced-transparency: reduce)")
        for rumpf in (ohne, weniger):
            for sel in ("nav#reiter", ".blatt", ".blatt-kopf"):
                self.assertIn(sel, rumpf)
            self.assertIn("background: var(--nav-deckend)", rumpf)
        self.assertRegex(weniger, r"-webkit-backdrop-filter:\s*none;\s*backdrop-filter:\s*none")

    def test_ruecksicht_auf_bewegung(self):
        """Weniger Bewegung: Blätter blenden über, die Linse blendet über statt zu gleiten."""
        weniger = block(glasteil(), "@media (prefers-reduced-motion: reduce)")
        self.assertRegex(weniger, r"\.blatt \{ animation: blende-auf")
        self.assertRegex(weniger, r"\.blatt-grund\.geht \.blatt \{ animation: blende-zu")
        self.assertIn('matchMedia("(prefers-reduced-motion: reduce)")', JS)
        ruhig = JS[JS.index("if (ruhig.matches)"):JS.index("return;", JS.index("if (ruhig.matches)"))]
        self.assertIn("opacity", ruhig)
        self.assertNotIn("transform", ruhig)


class NurTransformUndOpacity(unittest.TestCase):
    def test_css_animiert_nur_transform_und_opacity(self):
        teil = glasteil()
        for m in re.finditer(r"transition\s*:\s*([^;}]+)", teil):
            for teilwert in m.group(1).split(","):
                self.assertIn(teilwert.split()[0], ("transform", "opacity"), m.group(0))
        for m in re.finditer(r"@keyframes\s+([\w-]+)\s*\{((?:[^{}]*\{[^{}]*\})*)\s*\}", teil):
            for eig in re.findall(r"([\w-]+)\s*:", m.group(2)):
                self.assertIn(eig, ("transform", "opacity"), f"@keyframes {m.group(1)}")

    def test_js_animiert_nur_transform_und_opacity(self):
        aufrufe = re.findall(r"\.animate\(\[(.*?)\]", JS, flags=re.S)
        self.assertGreaterEqual(len(aufrufe), 2)
        for a in aufrufe:
            for eig in re.findall(r"\{\s*(\w+)\s*:", a):
                self.assertIn(eig, ("transform", "opacity"), a)


class Navigation(unittest.TestCase):
    def test_eingebunden(self):
        self.assertIn('import { bewegungStarten } from "./bewegung.js"', (WEB / "app.js").read_text(encoding="utf-8"))

    def test_zurueckhaltend(self):
        """19.12.: nicht übertreiben. Kein Tastlicht, keine Glas-Kopfzeile, Überschwingen der Linse höchstens etwa 3 %."""
        alles = CSS + JS + (WEB / "index.html").read_text(encoding="utf-8")
        for weg in ("kopfleiste", "tastlicht", "gedrueckt"):
            self.assertNotIn(weg, alles)
        y1 = float(re.search(r'const FEDER = "cubic-bezier\([\d.]+, ([\d.]+), [\d.]+, [\d.]+\)"', JS).group(1))
        self.assertLessEqual(y1, 1.15)

    def test_schwebende_leiste_mit_safe_area_und_luft(self):
        css = ohne_kommentare(CSS)
        self.assertIn("--unten-sicher: env(safe-area-inset-bottom, 0px)", css)
        self.assertIn("--pille-abstand: max(14px, var(--unten-sicher))", css)
        hoehe = int(re.search(r"--pille-hoehe:\s*(\d+)px", css).group(1))
        polster = int(re.search(r"nav#reiter \{[^}]*padding: (\d+)px;", css).group(1))
        self.assertGreaterEqual(hoehe - 2 * polster, 44, "Tastfläche der Reiter ≥ 44 px")
        self.assertRegex(css, r"main#inhalt \{[^}]*calc\(var\(--pille-abstand\) \+ var\(--pille-hoehe\) \+ \d+px\)",
                         "unten genug Luft, damit nichts unter der Leiste verschwindet")

    def test_beschriftung_auf_glas_kontrast(self):
        """Ungünstigster Fall: das Glas liegt ganz über dem hellsten Inhalt des Aussehens (Text, Crema, Dampf).
        Reiternamen erreichen 4,5:1, der aktive auch auf der Linse."""
        for a in "ABC":
            t = token(a)
            tint, alpha = farbe(t["--nav-toenung"])
            hell = max((farbe(t[n])[0] for n in ("--text", "--crema", "--dampf")), key=lum)
            grund = ueber(tint, alpha, hell)
            linse, la = farbe(t["--linse-grund"])
            auf_linse = ueber(linse, la, grund)
            schrift, aktiv = farbe(t["--nav-schrift"])[0], farbe(t["--nav-aktiv"])[0]
            self.assertGreaterEqual(kontrast(schrift, grund), 4.5, f"{a} Reitername")
            self.assertGreaterEqual(kontrast(aktiv, auf_linse), 4.5, f"{a} aktiver Reiter")
            self.assertGreaterEqual(kontrast(farbe(t["--text"])[0], ueber(*farbe(t["--blatt-toenung"]), hell)), 4.5, f"{a} Blatt")


if __name__ == "__main__":
    unittest.main()
