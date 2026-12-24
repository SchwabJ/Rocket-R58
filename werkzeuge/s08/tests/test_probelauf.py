"""Probelauf im Chip-Nachbau: dasselbe Testprogramm, je Fall an einer Stelle verändert. Das Ergebnis steht vorher fest.

Unsere eigene Software als Prüfling: firmware/original/test/hal/probelauf_eigen.py (make probelauf).
"""
import os
import shutil
import tempfile
import unittest

import hilfe
import probelauf
from nachbau import Nachbau
from probelauf import GEGEN, OFFEN, PASST

with open(os.path.join(hilfe.HIER, 'quellen', 'maschine.c'), encoding='utf-8') as _d:
    QUELLE = _d.read()

KURZ = (400, 150, 250)
HEBEL = 'if (!(R(0x01) & 0x40)) { R(0x03) |= 0x01; R(0x01) &= ~0x20; }'
STUR = 'if (empf_n >= 9) { taste = empf[8];'                # das Testprogramm liest stur Byte 9 als Taste und verrutscht dabei


@unittest.skipUnless(hilfe.WERKZEUG and shutil.which('cc'), 'SDCC oder cc fehlt')
class ProbelaufTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.t = tempfile.TemporaryDirectory()
        cls.nr = 0
        cls.ohne_taste = (STUR, STUR.replace('empf[8]', '0'))
        cls.flash = cls.baue(cls.ohne_taste)
        cls.g = probelauf.Probelauf(cls.flash, zeiten=KURZ, grundzustaende=60).laufe()

    @classmethod
    def tearDownClass(cls):
        cls.t.cleanup()

    @classmethod
    def baue(cls, *tausch):
        q = QUELLE
        for alt, neu in tausch:
            assert q.count(alt) == 1, alt
            q = q.replace(alt, neu)
        cls.nr += 1
        o = os.path.join(cls.t.name, 'p%d' % cls.nr)
        os.mkdir(o)
        with open(os.path.join(o, 'm.c'), 'w', encoding='utf-8') as d:
            d.write(q)
        return hilfe.voll(hilfe.uebersetze(o, 'm.c', 'm'))

    def lauf(self, *tausch, **k):
        return probelauf.Probelauf(self.baue(self.ohne_taste, *tausch), zeiten=KURZ, grundzustaende=60, **k).laufe()

    @staticmethod
    def urteile(g):
        return {n: (u, t) for n, _, u, t in g.abgleich()}

    def test_ein_und_ausgaenge(self):
        self.assertEqual(self.g.digital, ['PTB6', 'PTB7', 'PTE0'])
        self.assertEqual(self.g.kanaele, [0, 1])
        self.assertEqual(self.g.ausgaenge, ['PTB5', 'PTC2'] + ['PTD%d' % i for i in range(6)])
        self.assertIn('PTB5', self.g.frei)
        self.assertNotIn('PTD0', self.g.frei)
        self.assertIsNone(self.g.haengt)
        self.assertEqual(self.g.erster.zahlen()['kaputt'], 0)
        self.assertGreater(self.g.erster.zahlen()['rahmen'], 100)

    def test_urteile(self):
        u = self.urteile(self.g)
        for n in ('PUMPE', 'SSR_KAFFEE', 'SSR_DAMPF', 'NTC_KAFFEE', 'NTC_DAMPF', 'HEBEL'):
            self.assertEqual(u[n][0], PASST, (n, u[n]))
        self.assertEqual(u['EV_R'][0], GEGEN)               # das Testprogramm schaltet mit dem Hebel nur Pumpe und Triac
        self.assertEqual(u['EV_C'][0], OFFEN)
        self.assertIn('aktiv=low', u['HEBEL_PEGEL'][1])

    def test_hebel_umgekehrt_und_netzventil_dabei(self):
        g = self.lauf((HEBEL, HEBEL.replace('!(R(0x01) & 0x40)', 'R(0x01) & 0x40').replace('|= 0x01;', '|= 0x09;')),
                      ('else { R(0x03) &= ~0x01;', 'else { R(0x03) &= ~0x09;'))
        u = self.urteile(g)
        self.assertIn('aktiv=high', u['HEBEL_PEGEL'][1])
        self.assertEqual((u['PUMPE'][0], u['EV_R'][0]), (PASST, PASST))

    def test_fuehler_vertauscht(self):
        g = self.lauf(('grad(adc(0))', 'grad(adc(9))'), ('grad(adc(1))', 'grad(adc(0))'), ('grad(adc(9))', 'grad(adc(1))'))
        u = self.urteile(g)
        self.assertEqual((u['NTC_KAFFEE'][0], u['NTC_DAMPF'][0]), (GEGEN, GEGEN))
        self.assertEqual((u['SSR_KAFFEE'][0], u['SSR_DAMPF'][0]), (PASST, PASST))      # gemessen am belegten Fühler, nicht an der Liste

    def test_heizungen_vertauscht(self):
        g = self.lauf(('R(0x03) |= 0x20; else R(0x03) &= ~0x20;', 'R(0x03) |= 0x80; else R(0x03) &= ~0x80;'),
                      ('R(0x03) |= 0x10; else R(0x03) &= ~0x10;', 'R(0x03) |= 0x20; else R(0x03) &= ~0x20;'),
                      ('R(0x03) |= 0x80; else R(0x03) &= ~0x80;', 'R(0x03) |= 0x10; else R(0x03) &= ~0x10;'))
        u = self.urteile(g)
        self.assertEqual((u['SSR_KAFFEE'][0], u['SSR_DAMPF'][0]), (GEGEN, GEGEN))
        self.assertEqual((u['NTC_KAFFEE'][0], u['NTC_DAMPF'][0]), (PASST, PASST))

    def test_fuehlerkurve(self):
        self.assertEqual({k: list(v) for k, v in self.g.kurve.items()}, {0: [0x1012], 1: [0x1011]})     # der Soll (1103) bleibt stehen
        w = self.g.kurve[1][0x1011]
        self.assertEqual(w, sorted(w, reverse=True))

    def test_haengt_an_einem_register(self):
        l = probelauf.Probelauf(self.baue(('    uhr_zeiger(0);', '    while (!(R(0x306A) & 0x80)) hund();\n    uhr_zeiger(0);')), zeiten=KURZ)
        self.assertEqual(l.haengt[0], 'RTC_SC1')

    def test_startet_immer_neu(self):
        l = probelauf.Probelauf(self.baue(('    uhr_zeiger(0);', '    for (;;) ;\n    uhr_zeiger(0);')), zeiten=(6000, 150, 250))
        self.assertIn('Watchdog', l.haengt[0])

    def test_wartet_auf_netztakt(self):
        warte = ('    uhr_zeiger(0);', '    R(0x307C) = 0x20; R(0x3C) = 0x04;\n    while (!(R(0x3C) & 0x08)) hund();\n    uhr_zeiger(0);')
        flash = self.baue(self.ohne_taste, warte)
        l = probelauf.Probelauf(flash, zeiten=KURZ)
        self.assertEqual(l.flanken, {'PTB1': 'KBI0'})
        self.assertEqual(l.haengt[0], 'KBI0_SC')
        self.assertIsNone(probelauf.Probelauf(flash, zeiten=KURZ, netz=('PTB1', 5000)).haengt)

    def test_rahmen(self):
        n = Nachbau(self.flash)
        n.anzeige()
        n.lauf(300)
        arten = probelauf.rahmen(n.gesendet(0))
        self.assertIn((0x82, 0x1011, 1), arten)
        self.assertIn((0x83, 0x1000, 3), arten)
        self.assertEqual(probelauf.rahmen(b'\x00\x5a\xa5\x05\x82\x10'), [])


if __name__ == '__main__':
    unittest.main()
