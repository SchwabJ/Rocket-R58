"""Regeln für die Anzeigen (Displays und Status-LED) und die Übernahme der alten Helligkeits-Werkswerte (wie n_kern.c, Schema 3)."""
import json
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

import hilfe
from kern import N

TAG, NACHT, STANDBY = "anzeige.helligkeit_tag", "anzeige.helligkeit_nacht", "anzeige.helligkeit_standby"


def kern(einst):
    return N(hilfe.echt(), hilfe.demo(), "1a", einst)


class Anzeigen(unittest.TestCase):
    def test_werkswerte(self):
        n = kern(None)
        self.assertEqual([n.regeln[r] for r in (TAG, NACHT, STANDBY)], [100, 40, 15])
        self.assertEqual([n.regeln[f"led.{x}"] for x in ("an", "standby", "aufheizen", "fehler")], ["aus", "aus", "an", "an"])
        for r in (TAG, NACHT, STANDBY):
            self.assertEqual(n.v.regel[r]["bereich"], [5, 100])

    def laden(self, schema, regeln):
        with tempfile.TemporaryDirectory() as d:
            pfad = Path(d) / "e.json"
            pfad.write_text(json.dumps({"schema": schema, "regeln": regeln}))
            n = kern(pfad)
            return n.regeln[TAG], n.regeln[NACHT], json.loads(pfad.read_text())

    def test_alte_werkswerte_werden_zu_den_neuen(self):
        tag, nacht, datei = self.laden(2, {TAG: 80, NACHT: 15})
        self.assertEqual((tag, nacht), (100, 40))
        self.assertEqual((datei["schema"], datei["regeln"][TAG]), (3, 100))

    def test_eigene_werte_bleiben(self):
        self.assertEqual(self.laden(2, {TAG: 60, NACHT: 20})[:2], (60, 20))
        self.assertEqual(self.laden(3, {TAG: 80, NACHT: 15})[:2], (80, 15))

    @unittest.skipUnless(shutil.which("node"), "ohne node")
    def test_licht_erst_ab_software_1_9(self):
        q = (Path(__file__).resolve().parents[3] / "firmware/n/web/regel.js").read_text(encoding="utf-8")
        i = q.index("const originalAb")
        fn = q[i:q.index("\n", q.index("export const schonerDa")) + 1].replace("export ", "")
        code = ("let f, o = true; const originalDa = () => o, regel = () => ({ stm32: { firmware: f } });\n" + fn +
                "const r = ['1.8', '1.9', '1.10', '2.0', '0.9', undefined].map(v => (f = v, lichtDa()));\n"
                "o = false; f = '1.9'; r.push(lichtDa()); o = true;\n"
                "for (f of ['1.19', '1.20', '1.21', '2.0']) r.push(schonerDa());\n"
                "o = false; r.push(schonerDa()); console.log(JSON.stringify(r));")
        aus = subprocess.run(["node", "-e", code], capture_output=True, text=True, check=True).stdout
        self.assertEqual(json.loads(aus), [False, True, True, True, False, False, False] + [False, False, True, True, False])


if __name__ == "__main__":
    unittest.main()
