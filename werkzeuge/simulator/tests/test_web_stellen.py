"""Sollwert gedrückt halten (firmware/n/web/stellen.js) und was die App sagt, wenn die Maschine einen Wert nicht nimmt."""
import json
import pathlib
import re
import subprocess
import unittest

WEB = pathlib.Path(__file__).resolve().parents[3] / "firmware/n/web"


def node(code):
    quelle = "const M = await import(%s);\n" % json.dumps((WEB / "stellen.js").as_uri()) + code
    r = subprocess.run(["node", "--input-type=module", "-e", quelle], capture_output=True, text=True, timeout=30)
    if r.returncode:
        raise AssertionError(r.stderr)
    return json.loads(r.stdout)


class Stellen(unittest.TestCase):
    def test_schritte(self):
        r = node("""const lauf = (v, r, bis) => { const x = [v]; for (let n = 0; v !== bis && n < 60; n++) { v = r > 0 ? Math.min(bis, M.haltSchritt(n, v, r)) : Math.max(bis, M.haltSchritt(n, v, r)); x.push(v); } return x; };
          console.log(JSON.stringify([lauf(96, -1, 40), lauf(122, -1, 60), lauf(43, 1, 98)]));""")
        self.assertEqual([96, 95, 94, 93, 92, 91, 90, 85, 80, 75, 70, 65, 60, 55, 50, 45, 40], r[0])
        self.assertLess(len(r[1]), 20)      # 122 → 60 °C in unter 3 s
        self.assertEqual([98, 95], r[2][:-3:-1])

    def test_lauf(self):
        r = node("""let t = 0, w = []; const uhr = { stellen: (f, ms) => { const x = { f, um: t + ms }; w.push(x); return x; }, weg: x => { w = w.filter(y => y !== x); } };
          const vor = ms => { const z = t + ms; for (;;) { const x = w.filter(y => y.um <= z).sort((a, b) => a.um - b.um)[0]; if (!x) break; uhr.weg(x); t = x.um; x.f(); } t = z; };
          const s = []; const kurz = M.halteLauf(n => { s.push(n); }, uhr); vor(400); kurz.aus(); vor(2000);
          const nach_kurz = s.length; const lang = M.halteLauf(n => { s.push(n); }, uhr); vor(1000); lang.aus(); const nach_lang = s.length; vor(2000);
          const ende = s.length; let k = 0; M.halteLauf(() => ++k < 3, uhr); vor(5000);
          console.log(JSON.stringify({ kurz: [nach_kurz, kurz.gelaufen()], lang: [nach_lang, lang.gelaufen()], ende, k, offen: w.length }));""")
        self.assertEqual([0, False], r["kurz"])          # ein Tipp bleibt ein Tipp
        self.assertEqual([5, True], r["lang"])
        self.assertEqual(5, r["ende"])                   # losgelassen: steht
        self.assertEqual((3, 0), (r["k"], r["offen"]))   # an der Grenze ist Schluss

    def test_grenzen_nur_aus_vertrag_und_maschine(self):
        """Keine festen Sollgrenzen in der Oberfläche; das Blatt nimmt den Bereich, den die Maschine gerade annimmt."""
        for d in ("app.js", "seiten/maschine.js", "seiten/temperaturen.js", "stellen.js"):
            t = re.sub(r"//.*|/\*.*?\*/", "", (WEB / d).read_text(encoding="utf-8"))
            self.assertNotRegex(t, r"\b(117|126)\b", d)
        for d in ("seiten/maschine.js", "seiten/temperaturen.js"):
            self.assertNotIn("adef[art]?.bereich, v", (WEB / d).read_text(encoding="utf-8"))
        app = (WEB / "app.js").read_text(encoding="utf-8")
        self.assertIn('=== "grenze") return `${g}.`', app)
        self.assertIn('"außerhalb der Grenzen"', app)

    def test_erklaerung_der_rezepte_wie_der_vertrag(self):
        v = json.loads((WEB.parents[2] / "protokoll/erzeugt/protokoll.json").read_text(encoding="utf-8"))
        b = {a["art"]: a["bereich"] for a in v["absichten"] if a.get("bereich")}
        self.assertIn("Kaffee %d bis %d °C, Dampf %d bis %d °C." % (*b["soll_kaffee"], *b["soll_dampf"]), (WEB / "seiten/rezepte.js").read_text(encoding="utf-8"))


class Durchwaermen(unittest.TestCase):
    def test_uhr_laeuft_zwischen_zwei_meldungen_weiter(self):
        quelle = "const M = await import(%s);\n" % json.dumps((WEB / "durch.js").as_uri()) + """const u = M.durchUhr();
          console.log(JSON.stringify([u(600, 0), u(600, 1000), u(600, 19500), u(580, 20000), u(580, 620000), u(null, 1), u(580, 700000)]));"""
        r = subprocess.run(["node", "--input-type=module", "-e", quelle], capture_output=True, text=True, timeout=30)
        self.assertEqual(0, r.returncode, r.stderr)
        # Angehalten (null) und neu: Die Uhr beginnt wieder beim gemeldeten Rest
        self.assertEqual(["10:00", "09:59", "09:41", "09:40", "00:00", None, "09:40"], json.loads(r.stdout))


if __name__ == "__main__":
    unittest.main()
