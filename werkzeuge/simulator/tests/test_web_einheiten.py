"""Temperaturunterschiede stehen in °C, nicht in K („Keiner kann K-Werte als Mensch ausrechnen“).

Geprüft wird alles, was ein Nutzer sieht: die Texte der App, das eingebaute Handbuch, die Anleitung und die Sätze, die der ESP
selbst schreibt. Die API (Feldnamen, „einheit“) bleibt, wie sie ist: Was von dort kommt, setzt app.js an einer Stelle um.
K1 (Relais), Kp, kWh und kΩ sind keine Temperatureinheit."""
import json
import pathlib
import re
import subprocess
import unittest

WURZEL = pathlib.Path(__file__).resolve().parents[3]
WEB = WURZEL / "firmware/n/web"
EINHEIT = re.compile(r"(?<![A-Za-z_$.])m?K(?![A-Za-z0-9_$äöüÄÖÜ])|Kelvin")
C_TEXT = re.compile(r'"(?:[^"\\\n]|\\.)*"')


def ohne_kommentare(src):
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    return "\n".join(re.sub(r"(^|\s)//\s.*$", "", z) for z in src.split("\n"))


def funde(name, text):
    return [f"{name}: …{text[max(0, m.start() - 40):m.end() + 20]}…".replace("\n", " ") for m in EINHEIT.finditer(text)]


def alle_texte(x):
    if isinstance(x, dict):
        for v in x.values():
            yield from alle_texte(v)
    elif isinstance(x, list):
        for v in x:
            yield from alle_texte(v)
    elif isinstance(x, str):
        yield x


class GradStattKelvin(unittest.TestCase):
    def pruefe(self, liste):
        self.assertEqual([], liste, "\n" + "\n".join(liste[:40]))

    def test_app(self):
        aus = []
        for p in sorted(WEB.glob("*.js")) + sorted(WEB.glob("seiten/*.js")):
            if p.name == "qr.js":
                continue
            # Die eine Stelle, die die Einheit der API umsetzt, nennt sie zwangsläufig
            src = "\n".join(z for z in ohne_kommentare(p.read_text(encoding="utf-8")).split("\n") if "const KELVIN" not in z)
            aus += funde(p.name, src)
        self.pruefe(aus)

    def test_eingebautes_handbuch(self):
        d = json.loads((WEB / "daten/handbuch.json").read_text(encoding="utf-8"))
        self.pruefe([f for t in alle_texte(d) for f in funde("handbuch.json", t)])

    def test_anleitung(self):
        dateien = [WURZEL / "docs/handbuch.md", *sorted((WURZEL / "docs/anleitung").glob("*.md"))]
        self.pruefe([f for p in dateien for f in funde(p.name, p.read_text(encoding="utf-8"))])

    def test_saetze_des_esp(self):
        aus = []
        for p in sorted((WURZEL / "firmware/n/components").rglob("*.[ch]")):
            if p.name == "n_dwin.c":
                continue
            for m in C_TEXT.finditer(ohne_kommentare(p.read_text(encoding="utf-8"))):
                if m.group() != '"K"':       # ein Wert der API, keine Anzeige
                    aus += funde(p.name, m.group())
        self.pruefe(aus)

    def test_einheit_aus_der_api_wird_umgesetzt(self):
        app = (WEB / "app.js").read_text(encoding="utf-8")
        ab = app.index("const KELVIN")
        quelle = "const tr = s => s;\n" + app[ab:app.index("\n}\n", ab) + 3].replace("export ", "") + """
const v = { werte: [{ einheit: "K", text: "bis Soll − 1 K, K1 bleibt" }], absichten: [], regeln: [{ einheit: "K/min", label: "x" }] };
gradVertrag(v); console.log(JSON.stringify(v));"""
        r = subprocess.run(["node", "--input-type=module", "-e", quelle], capture_output=True, text=True, timeout=30)
        self.assertEqual(0, r.returncode, r.stderr)
        v = json.loads(r.stdout)
        self.assertEqual({"einheit": "°C", "text": "bis Soll − 1 °C, K1 bleibt", "diff": True}, v["werte"][0])
        self.assertEqual("°C/min", v["regeln"][0]["einheit"])
        self.assertIn("gradVertrag(S.vertrag)", app)


if __name__ == "__main__":
    unittest.main()
