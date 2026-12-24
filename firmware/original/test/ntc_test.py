#!/usr/bin/env python3
"""Prüft werkzeuge/ntc_tabelle.py: Kennlinie aus Messpunkten, Abbruch bei Messfehlern, Tabelle wie im Kern."""
import contextlib
import glob
import io
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor

HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HIER, '..', 'werkzeuge'))
import ntc_tabelle as n  # noqa: E402

KERN = os.path.join(HIER, '..', 'kern', 'or_ntc_tabelle.h')
FW = os.path.join(HIER, '..', '..')


GEMESSEN = {'Kaffee': [(25, 50800), (94.5, 2190), (93.5, 2320)], 'Dampf': [(29, 43800), (119, 1990)]}     # 22.12.2026


class Kennlinie(unittest.TestCase):
    def test_findet_die_wahre_kennlinie(self):
        for r25, b in ((50000, 3435), (50000, 3950), (52000, 4300), (48000, 4960)):
            p = [(t, round(n.widerstand(t, r25, b), -1)) for t in (25, 95)]
            g25, gb, _ = n.anpassen('Probe', p)
            for t in range(20, 126, 5):
                self.assertLess(abs(n.temperatur(n.widerstand(t, r25, b), g25, gb) - t), 0.5, (r25, b, t))

    def test_trifft_rockets_anzeige(self):
        for name, p in GEMESSEN.items():
            for _, t, r, d in n.anpassen(name, p)[2]:
                self.assertLess(abs(d), 1.0, (name, t, r))

    def test_messfehler_brechen_ab(self):
        k, d = GEMESSEN['Kaffee'], GEMESSEN['Dampf']
        faelle = [k[:1], k[1:],                                 # heiß fehlt, kalt fehlt
                  [(25, 2190), (94.5, 50800)],                  # kalt und heiß vertauscht
                  [(25, 5080), (94.5, 219)],                    # Komma verrutscht
                  [(25, 50800), (94.5, 1700)],                  # steiler als jeder 50-kOhm-Fühler
                  [(29, 43800), (119, 6000)],                   # flacher
                  k + [(94.5, 2900)],                           # dritter Punkt neben der Kurve
                  [(29, 12640), d[1]]]                          # an der Platine statt am Kabel gemessen
        for f in faelle:
            with self.assertRaises(n.Messfehler, msg=str(f)):
                n.anpassen('Probe', f)
        with self.assertRaises(n.Messfehler):
            n.punkte('20=5')

    def test_tabelle_im_kern(self):
        """Die Datei im Kern ist genau das, was das Werkzeug aus ihren eigenen Angaben macht, und fällt streng"""
        with open(KERN, encoding='utf-8') as d:
            text = d.read()
        w = [int(v) for v in re.findall(r'-?\d+(?=,)', text[text.index('or_ntc_tabelle[2][65]') + 21:].replace('// ', ''))]
        self.assertEqual(len(w), 130)
        pu, belegt = (int(re.search(r'#define OR_NTC_%s (\d+)' % k, text).group(1)) for k in ('PULLUP', 'BELEGT'))
        for i, name in enumerate(('KAFFEE', 'DAMPF')):
            r25, b = (int(re.search(r'#define OR_NTC_%s_%s (\d+)' % (k, name), text).group(1)) for k in ('R25', 'B'))
            t = w[65 * i:65 * i + 65]
            self.assertEqual(t, n.stuetzstellen(r25, b, pu))
            self.assertTrue(all(x >= y for x, y in zip(t, t[1:])))
        self.assertEqual(belegt, int('GEMESSEN' in text))
        self.assertEqual(pu, 3300)

    def test_kern_mit_gemessener_tabelle(self):
        """Der ganze Hosttest läuft auch mit anderen Fühlern; ab Werk heizt der Kern nur mit belegter Tabelle"""
        tabellen = []
        for bk, bd, beleg in ((4959, 4030, 'erfunden'), (3435, 4300, 'erfunden'), (4300, 3435, 'erfunden'), (3950, 3950, None)):
            aus = io.StringIO()
            punkte = [','.join('%g=%.0f' % (t, n.widerstand(t, 50000, b)) for t in (25, h)) for b, h in ((bk, 95), (bd, 120))]
            with contextlib.redirect_stdout(aus), contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(n.main(['--kaffee', punkte[0], '--dampf', punkte[1]] + (['--beleg', beleg] if beleg else [])), 0)
            self.assertIn('#define OR_NTC_BELEGT %d' % bool(beleg), aus.getvalue())
            tabellen.append((bk, bd, aus.getvalue()))
        with ThreadPoolExecutor(4) as e:             # gleichzeitig: 1 statt 2 Minuten
            for bk, bd, code, text in e.map(self._hosttest, tabellen):
                self.assertEqual(code, 0, 'B %d und %d:\n%s' % (bk, bd, '\n'.join(z for z in text.split('\n') if 'FEHLER' in z or 'NICHT' in z or 'geprüft' in z)))

    @staticmethod
    def _hosttest(x):
        bk, bd, tabelle = x
        with tempfile.TemporaryDirectory() as t:
            for d in glob.glob(os.path.join(HIER, '..', 'kern', '*.[ch]')):
                shutil.copy(d, t)
            with open(os.path.join(t, 'or_ntc_tabelle.h'), 'w', encoding='utf-8') as d:
                d.write(tabelle)
            wo = [t, HIER] + [os.path.join(FW, x) for x in ('gemeinsam', 'regel/kern', 'regel/test', 'n/components/n_kern/include')]
            fremd = [os.path.join(FW, x) for x in ('regel/test/modell.c', 'gemeinsam/rr_protokoll.c', 'n/components/n_kern/src/n_platine.c',
                                                   'n/components/n_kern/src/n_dgus.c')]
            subprocess.run(['cc', '-std=gnu23', '-O2', '-DOR_PRUEFSTAND', '-DOR_FREMDE_FUEHLER', '-Wno-sign-compare', *('-I' + x for x in wo), '-o', os.path.join(t, 'or_test'),
                            *glob.glob(os.path.join(t, '*.c')), os.path.join(HIER, 'or_test.c'), os.path.join(HIER, 'sim.c'), *fremd, '-lm'], check=True)
            e = subprocess.run([os.path.join(t, 'or_test')], stdout=subprocess.PIPE, text=True)
            return bk, bd, e.returncode, e.stdout


if __name__ == '__main__':
    unittest.main()
