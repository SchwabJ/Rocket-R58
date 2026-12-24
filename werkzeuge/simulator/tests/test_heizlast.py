"""Beide Heizungen zugleich (Hauptplatine ab 1.11, Einstellung heiz_summe_prozent): Umrechnung zwischen Watt und der Summe
beider Stellgrößen (firmware/n/web/heizlast.js), die Leistungen je Kessel (Regeln heizung.*) und was eine Platine ohne die
Einstellung meldet."""
import json
import pathlib
import subprocess
import unittest

import hilfe
from test_automationen import kern

WEB = pathlib.Path(__file__).resolve().parents[3] / "firmware/n/web"
NAME = "heiz_summe_prozent"


def node(code):
    quelle = "const M = await import(%s);\n" % json.dumps((WEB / "heizlast.js").as_uri()) + code
    r = subprocess.run(["node", "--input-type=module", "-e", quelle], capture_output=True, text=True, timeout=30)
    if r.returncode:
        raise AssertionError(r.stderr)
    return json.loads(r.stdout)


class Umrechnung(unittest.TestCase):
    def test_gleiche_leistungen(self):
        r = node("""console.log(JSON.stringify([[100, 150, 178, 200].map(s => M.summeZuWatt(s, 1400, 1400)),
          [1400, 2100, 2800, 2000].map(w => M.wattZuSumme(w, 1400, 1400)), M.ampere(2800)]));""")
        self.assertEqual([1400, 2100, 2492, 2800], r[0])
        self.assertEqual([100, 150, 200, 142], r[1])
        self.assertAlmostEqual(12.17, r[2], 2)

    def test_ungleiche_leistungen_bleiben_unter_der_wahl(self):
        """Kaffee geht vor, doch jede Heizung darf allein bis 100 %: Die Zahl ist die Obergrenze jeder Aufteilung."""
        r = node("""const aus = [];
          for (const [k, d] of [[1400, 1400], [1000, 1800], [1800, 1000], [500, 3000], [3000, 500], [3000, 3000], [1350, 1450]])
            for (const w of M.stufen(k, d)) {
              const s = M.wattZuSumme(w, k, d);
              let hoch = 0;
              for (let a = 0; a <= 100; a++) hoch = Math.max(hoch, (k * a + d * Math.min(100, s - a)) / 100);
              aus.push([k, d, w, s, hoch, M.summeZuWatt(s, k, d), M.stufen(k, d)[M.stufeVon(s, k, d)]]);
            }
          console.log(JSON.stringify(aus));""")
        for k, d, w, s, hoch, gerechnet, stufe in r:
            fall = (k, d, w, s)
            self.assertTrue(100 <= s <= 200, fall)
            self.assertLessEqual(hoch, w, fall)                          # nie mehr als gewählt
            self.assertGreater(hoch, w - min(k, d) / 100 - 1e-9, fall)   # höchstens ein Prozent darunter
            self.assertLessEqual(abs(hoch - gerechnet), 0.5 + 1e-9, fall)
            self.assertEqual(w, stufe, fall)                             # der Regler steht wieder auf der Wahl

    def test_stufen_von_einer_heizung_bis_zur_summe(self):
        r = node("console.log(JSON.stringify([M.stufen(1400, 1400), M.stufen(1000, 1840)]));")
        self.assertEqual([1400, 1450, 2800], [r[0][0], r[0][1], r[0][-1]])
        self.assertEqual(29, len(r[0]))
        self.assertEqual([1840, 1890, 2790, 2840], [r[1][0], r[1][1], r[1][-2], r[1][-1]])


def platine(mit: bool):
    """Simulator mit eigener Software auf der Originalplatine; mit=True: ihre Software kennt die Einstellung (ab 1.11). Fehlt
    sie noch in rr_einst.h, wird sie hier so nachgetragen, wie die Liste sie führt."""
    n = kern("demo")
    n._platine_setzen("eigen")
    n._platine_quelle()
    sim = n.regel_sim
    sim.info = [e for e in sim.info if e["name"] != NAME] + [{"name": NAME, "min": 100, "max": 200, "werk": 100, "einheit": "%", "sicher": True}]
    sim.einst[NAME] = 100
    sim.kennt = sim.kennt | {NAME} if mit else sim.kennt - {NAME}
    return n


class Platine(unittest.TestCase):
    def wert(self, n):
        return n.api("GET", "/api/v1/regel/einstellungen", {}, None, "web")[1]["einstellungen"]

    def test_bis_1_9_unbekannt(self):
        e = [x for x in self.wert(platine(False)) if x["name"] == NAME]
        self.assertEqual([None], [x["wert"] for x in e])

    def test_ab_1_10_nur_im_standby_zu_stellen(self):
        n = platine(True)
        self.assertEqual([100], [x["wert"] for x in self.wert(n) if x["name"] == NAME])
        n.regel_sim.zustand, n.regel_sim.schritt = 3, 0
        n.api("PUT", "/api/v1/regel/einstellungen/" + NAME, {}, {"wert": 178}, "web")
        self.assertEqual(178, n.regel_sim.einst[NAME])


class Vertrag(unittest.TestCase):
    def test_leistungen_als_regeln_ab_werk_1400(self):
        for v in (hilfe.echt(), hilfe.demo()):
            for rid in ("heizung.kaffee_w", "heizung.dampf_w"):
                r = v.regel[rid]
                self.assertEqual((r["standard"], r["bereich"], r["einheit"]), (1400, [500, 3000], "W"), rid)

    def test_seite_zeigt_den_abschnitt_nur_mit_bekanntem_wert(self):
        seite = (WEB / "seiten/temperaturen.js").read_text(encoding="utf-8")
        self.assertIn(f'EINST.map.{NAME}', seite)
        self.assertIn("Die Heizungen schalten ganz ein oder ganz aus, die Zahl ist der Mittelwert, die Spitze ist immer die Summe.", seite)
        self.assertIn(NAME, (WEB / "regel.js").read_text(encoding="utf-8"))
        regeln = (WEB / "seiten/regeln.js").read_text(encoding="utf-8")
        self.assertIn("heizung\\.", regeln, "die Leistungen stehen nur im Abschnitt, nicht unter „Regeln“")


if __name__ == "__main__":
    unittest.main()
