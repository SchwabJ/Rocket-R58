"""Registeradressen, Vektoren und Pins gegen Handbuch und pins.md."""
import os
import re
import unittest

import hilfe
import register as r

DOCS = os.path.join(hilfe.WURZEL, '..', '..', 'docs', 'originalplatine')


class Register(unittest.TestCase):
    def test_gegen_handbuch(self):
        soll = {}
        with open(os.path.join(hilfe.HIER, 'daten', 'register_rm.tsv')) as d:
            for z in d:
                if not z.startswith('#'):
                    a, n = z.split()
                    soll[int(a, 16)] = n
        self.assertGreater(len(soll), 250)
        ist = dict(r.REGISTER)
        ist.update(r.NV)
        self.assertEqual(ist, soll)

    def test_bereiche(self):                       # Tab. 4-2 S. 64: Module liegen in ihrem Bereich
        for von, bis, modul in ((0x00, 0x07, 'PORT'), (0x10, 0x17, 'ADC'), (0x20, 0x2A, 'FTM0'), (0x30, 0x3A, 'FTM1'),
                                (0x3020, 0x302C, 'NVM'), (0x3030, 0x3037, 'WDOG'), (0x3070, 0x307B, 'I2C'),
                                (0x3080, 0x3087, 'SCI0'), (0x3088, 0x308F, 'SCI1'), (0x3090, 0x3097, 'SCI2'),
                                (0x30B0, 0x30BF, 'PORT'), (0x30C0, 0x30E9, 'FTM2'), (0x30F0, 0x30F7, 'PORT')):
            for a in range(von, bis + 1):
                if a in r.REGISTER:
                    self.assertTrue(r.REGISTER[a].startswith(modul + '_'), hex(a))
            self.assertEqual(r.REGISTER[von].split('_')[0], modul)
            self.assertEqual(r.REGISTER[bis].split('_')[0], modul)

    def test_vektoren(self):
        self.assertEqual(len(r.VEKTOREN), 40)

    def test_pins(self):
        p = r.pins()
        self.assertEqual(len(p), 37)               # 44 Pins ohne 7 Versorgungspins
        ports = {x[1]: x for x in p}
        self.assertEqual(ports['PTB5'][0], 12)
        self.assertEqual(ports['PTA0'][0], 35)
        for port in r.ERWARTET:
            self.assertIn(port, ports)
        offen = [x[1] for x in p if x[3].startswith('?')]
        for port in offen:
            self.assertNotIn(port, r.ERWARTET, port)
        # Alternativfunktionen aus pins.md
        with open(r.PINS_MD, encoding='utf-8') as d:
            t = d.read()
        for k, port in list(r.ADC_PIN.items())[:12]:
            self.assertRegex(t, r'\| %s\S* \|[^|]*ADP%d\b' % (port, k))
        for n, port in enumerate(r.KBI_PIN['KBI0']):
            self.assertRegex(t, r'\| %s\S* \|[^|]*KBI0P%d\b' % (port, n))
        for n, port in enumerate(r.KBI_PIN['KBI1']):
            self.assertRegex(t, r'\| %s\S* \|[^|]*KBI1P%d\b' % (port, n))
        for lage in (0, 1):
            for n, port in enumerate(r.FTM2_PIN[lage]):
                if port in ports:
                    self.assertRegex(t, r'\| %s\S* \|[^|]*FTM2CH%d\b' % (port, n))


if __name__ == '__main__':
    unittest.main()
