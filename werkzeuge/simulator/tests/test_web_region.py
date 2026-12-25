"""Einheiten nach Region: °C oder °F, bar oder psi. Gesendet und gespeichert wird immer in °C und bar/mbar,
umgerechnet wird nur die Anzeige (web/einheiten.js). Absolute Temperaturen und Unterschiede rechnen verschieden."""
import shutil
import re
import os
import json
import pathlib
import subprocess
import unittest

WURZEL = pathlib.Path(__file__).resolve().parents[3]
MODUL = WURZEL / "firmware/n/web/einheiten.js"

# Sätze, wie sie vom ESP kommen, mit der erwarteten Fassung in °F. Absolut ×9/5 + 32, Unterschied nur ×9/5.
SAETZE = {
    "Die Hauptplatine nimmt 110 bis 126 °C an": "Die Hauptplatine nimmt 230 bis 259 °F an",
    "Kaffee: Ist über Soll (97 > 93 °C)": "Kaffee: Ist über Soll (207 > 199 °F)",
    "Rückfall auf „aufheizen“ (Kessel unter Z − 5 °C)": "Rückfall auf „aufheizen“ (Kessel unter Z − 9 °F)",
    "Aufheizen Kaffee: 0,33 °C/s, Verzug 12,0 s, Halten 8,0 %, Abweichung 0,50 °C": "Aufheizen Kaffee: 0,59 °F/s, Verzug 12,0 s, Halten 8,0 %, Abweichung 0,90 °F",
    "Vorsteuerung 20 → 25 % (Bezug: 2,0 °C tief, danach 0,5 °C darüber)": "Vorsteuerung 20 → 25 % (Bezug: 3,6 °F tief, danach 0,9 °F darüber)",
    "Alles ist aus. Quittieren geht erst, wenn der Kessel 5 °C unter der Grenze liegt.": "Alles ist aus. Quittieren geht erst, wenn der Kessel 9 °F unter der Grenze liegt.",
    "Der Kaffeekessel ist heißer als 105 °C oder als die eingestellte Höchsttemperatur.": "Der Kaffeekessel ist heißer als 221 °F oder als die eingestellte Höchsttemperatur.",
    "Kaffee 6,0 °C, Dampf 0,5 °C, richtig zugeordnet": "Kaffee 10,8 °F, Dampf 0,9 °F, richtig zugeordnet",
    "Kaffee 21,5 °C, Dampf 22,0 °C": "Kaffee 71 °F, Dampf 72 °F",
    "Shot 27 s, 93,0 → 91,5 °C": "Shot 27 s, 199 → 197 °F",
    "Messfahrt beendet (Ende): 25,0 °C → höchstens 40,0 °C, 600 s": "Messfahrt beendet (Ende): 77 °F → höchstens 104 °F, 600 s",
    "Gleicht die Anzeige um wenige Zehntel °C an": "Gleicht die Anzeige um wenige Zehntel °F an",
    "bis Soll − 1 °C, K1 bleibt": "bis Soll − 1,8 °F, K1 bleibt",
    "Wärmeverlust ab 9 °C/min": "Wärmeverlust ab 16,2 °F/min",
    "Kessel ±0,5 °C": "Kessel ±0,9 °F",
    "Anstieg unter 2 °C": "Anstieg unter 3,6 °F",
    "Meldung ab 75 °C": "Meldung ab 167 °F",
    # Journal des Kerns: Dezimalpunkt statt Komma (printf)
    "Kaffee: Ist über Soll (95.3 > 94 °C)": "Kaffee: Ist über Soll (204 > 201 °F)",
    "Messfahrt beendet: 31.4 °C → höchstens 52.7 °C": "Messfahrt beendet: 89 °F → höchstens 127 °F",
    "Bezug: 7.0 °C tief, danach 2.4 °C darüber": "Bezug: 12,6 °F tief, danach 4,3 °F darüber",
    "0.33 °C/s, Verzug 12.0 s, Abweichung 0.21 °C": "0,59 °F/s, Verzug 12.0 s, Abweichung 0,38 °F",
    "Zu heiß für die Probe. Unter 90 °C abkühlen lassen": "Zu heiß für die Probe. Unter 194 °F abkühlen lassen",
}
from test_web_herkunft import CHROME, lauf


def node(skript):
    r = subprocess.run(["node", "--input-type=module", "-e", f"import * as E from {str(MODUL)!r};\n{skript}"], capture_output=True, text=True, timeout=30)
    if r.returncode:
        raise AssertionError(r.stderr)
    return json.loads(r.stdout)


class Rechnen(unittest.TestCase):
    def test_werte(self):
        a = node("""E.einheitenSetzen("F", "psi");
          console.log(JSON.stringify([E.tWert(93), E.tWert(40), E.tWert(100), E.tWert(96), E.tZurueck(199), Math.round(E.tZurueck(199) * 100) / 100,
            E.tWert(Math.round(E.tZurueck(199) * 100) / 100), E.dWert(5), E.dZurueck(9), E.pWert(9), E.einheit()]))""")
        self.assertEqual([199, 104, 212, 205], a[:4])
        self.assertAlmostEqual(92.7778, a[4], 3)
        self.assertEqual([92.78, 199], a[5:7])
        self.assertAlmostEqual(9, a[7])
        self.assertAlmostEqual(5, a[8])
        self.assertAlmostEqual(130.53, a[9], 2)
        self.assertEqual("°F", a[10])

    def test_in_grad_celsius_und_bar_aendert_sich_nichts(self):
        a = node(f"console.log(JSON.stringify([E.tWert(92.78), E.dWert(5), E.pWert(9), E.einheit(), ...{json.dumps(list(SAETZE))}.map(E.gradText)]))")
        self.assertEqual([92.78, 5, 9, "°C", *SAETZE], a)

    def test_saetze_in_fahrenheit(self):
        a = node(f"""E.einheitenSetzen("F", "bar"); console.log(JSON.stringify({json.dumps(list(SAETZE))}.map(E.gradText)))""")
        self.assertEqual(list(SAETZE.values()), a)


class Eingabe(unittest.TestCase):
    """Zahlenfelder der Platine (web/regel.js): Feld, Bereich und angenommene Eingaben passen zusammen."""
    def regel(self, skript, wahl='"F", "psi"'):
        q = (MODUL.parent / "regel.js").read_text(encoding="utf-8")
        teil = q[q.index("const gleich = v => v;"):q.index("function rohAus")] + re.search(r"function rohAus.*?\n}\n", q, re.S)[0]
        feld = re.search(r"const feld = .*\n", q)[0]
        binden = re.search(r"export (function einstBinden.*?\n}\n)", q, re.S)[1]
        return node(f"""const {{ einheit, istF, istPsi, tWert, tZurueck, dWert, dZurueck, tStellen, dStellen, pWert, pZurueck }} = E;
          E.einheitenSetzen({wahl});
          const M = {{ tmax_kaffee: ["", 100, "°C", 0, 1], offset_kaffee: ["", 100, "°C", 2, .05, {{ diff: true }}], p: ["", 1, "mbar", 0, 1] }};
          const EINST = {{ map: {{ tmax_kaffee: {{ wert: 11200, min: 9000, max: 11200 }}, offset_kaffee: {{ wert: 0, min: -300, max: 300 }}, p: {{ wert: 1000, min: 500, max: 2000 }} }} }};
          const num = (v, nk) => v.toFixed(nk); let gesetzt = [];
          const tr = (s, w = {{}}) => s.replace(/\\{{(\\w+)\\}}/g, (_, k) => w[k]);   // Deutsch: der Schlüssel ist der Text
          const einstSetzen = async (n, raw) => {{ const e = EINST.map[n], ok = raw >= e.min && raw <= e.max; if (ok) e.wert = raw; gesetzt.push(ok ? raw : "nein"); return ok; }};
          {teil}{feld}{binden}{skript}""")

    def test_bereich_nennt_den_wert_der_im_feld_steht(self):
        a = self.regel("""console.log(JSON.stringify([feld("tmax_kaffee", 11200), bereichText("tmax_kaffee", EINST.map.tmax_kaffee), rohAus("tmax_kaffee", 234),
          rohAus("tmax_kaffee", 194), rohAus("tmax_kaffee", 230), rohAus("tmax_kaffee", 235) > 11200, bereichText("p", EINST.map.p), rohAus("p", 29), rohAus("p", 7.3)]))""")
        self.assertEqual(["234", "194 bis 234 °F", 11200, 9000, 11000, True, "7.3 bis 29.0 psi", 1999, 503], a)

    def test_jeder_genannte_rand_wird_angenommen(self):
        a = self.regel("""const aus = []; for (const n in M) { const e = EINST.map[n]; for (const r of grenzen(n, e)) { const x = rohAus(n, r); if (x < e.min || x > e.max) aus.push([n, r, x]); } }
          console.log(JSON.stringify(aus))""")
        self.assertEqual([], a)

    def test_abgelehnte_eingabe_bleibt_nicht_stehen(self):
        for wahl, getippt, bleibt in (('"C", "bar"', "300", "112"), ('"F", "psi"', "300", "234"), ('"C", "bar"', "", "112")):
            a = self.regel(f"""let hoerer; const el = {{ addEventListener(art, f) {{ if (art === "change") hoerer = f; }} }};
              einstBinden(el, () => {{}}); const f = {{ dataset: {{ einst: "tmax_kaffee" }}, value: {getippt!r}, blur() {{}} }};
              await hoerer({{ target: f }}); console.log(JSON.stringify(f.value))""", wahl)
            self.assertEqual(bleibt, a)


class Reihenfolge(unittest.TestCase):
    """Zeigt Rockets Software schon °F, darf die App nicht noch einmal umrechnen, egal ob Regeln oder Zustand zuerst da sind."""
    def test_regeln_und_zustand(self):
        q = (MODUL.parent / "app.js").read_text(encoding="utf-8")
        f = re.search(r"function einheitenPruefen.*?\n}\n", q, re.S)[0]
        self.assertIn("einheitenPruefen()", q[q.index("function regelnNeu"):q.index("function einheitenPruefen")])
        self.assertIn("einheitenPruefen()", q[q.index("function zustandNeu"):q.index("export function benachrichtigen")])
        a = node(f"""let neu = 0; const einheitenSetzen = E.einheitenSetzen, einheitenNeu = () => neu++, S = {{}}; {f}
          const aus = [einheitenPruefen()]; S.regeln = {{ "anzeige.temperatur": "F", "anzeige.druck": "bar" }}; aus.push(einheitenPruefen(), E.einheit());
          S.zustand = {{ werte: {{ "maschine.einheit": {{ wert: "F" }} }} }}; aus.push(einheitenPruefen(), E.einheit(), einheitenPruefen(), neu);
          console.log(JSON.stringify(aus))""")
        self.assertEqual([False, True, "°F", True, "°C", False, 2], a)


@unittest.skipUnless(shutil.which("node") and pathlib.Path(CHROME).exists(), "braucht node und Chrome")
class AlleSeiten(unittest.TestCase):
    """Auf °F und psi umgestellt steht auf keiner Seite mehr °C oder bar. Ausnahme: das Handbuch (Fließtext der Anleitung,
    die für beide Einheiten gilt) und die Wahl „°C · °F“, „bar · psi“ selbst."""
    AUSNAHMEN = {"region", "handbuch"}
    # Fachwerte für Fortgeschrittene (Regleranteile je °C) und der Wert „bar“ der Regel „Druck in“ unter „Alle Regeln“
    BLEIBT = re.compile(r"%(·s)?/\(?°C(·s\))?|Standard bar setzen|Standard C setzen")
    VERBOTEN = re.compile(r"°C|(?<![\wäöüÄÖÜ])m?bar(?![\wäöüÄÖÜ])")

    def pruefe(self, *schalter):
        os.environ["EINHEITEN"] = json.dumps({"anzeige.temperatur": "F", "anzeige.druck": "psi"})
        try:
            a = lauf(*schalter)
        finally:
            del os.environ["EINHEITEN"]
        self.assertEqual([], a["fehler"])
        aus = [f"{s}: …{t[max(0, m.start() - 50):m.end() + 20]}…".replace("\n", " ")
               for s, t in ((s, self.BLEIBT.sub("", t)) for s, t in a["seiten"].items() if s not in self.AUSNAHMEN) for m in self.VERBOTEN.finditer(t)]
        self.assertEqual([], aus, "\n" + "\n".join(aus[:60]))
        self.assertEqual([], [s for s, t in a["seiten"].items() if "ließ sich nicht laden" in t])
        self.assertIn("°F", a["seiten"]["maschine"])

    def test_eigene_software_auf_der_originalplatine(self):
        self.pruefe("--platine", "eigen")

    def test_ersatzplatine(self):
        self.pruefe("--regel")


if __name__ == "__main__":
    unittest.main()
