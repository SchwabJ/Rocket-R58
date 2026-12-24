"""Nachbau des Rechenkerns gegen ucsim_m68hc08 (SDCC): dasselbe Programm, danach derselbe Speicher."""
import os
import re
import shutil
import subprocess
import tempfile
import unittest

import hilfe
import laden
from kern import Kern

UCSIM = shutil.which('ucsim_m68hc08')


def ucsim(ordner, datei, schritte, von, bis):
    """Lässt das Programm so viele Befehle weit laufen und liefert den Speicher von..bis."""
    bef = 'file "%s"\nreset\nstep %d\ndump /h rom 0x%x 0x%x 16\ninfo reg\nquit\n' % (datei, schritte, von, bis - 1)
    p = subprocess.run([UCSIM, '-t', 'hcs08', '-b', '-q', '-P'], cwd=ordner, input=bef, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, universal_newlines=True, timeout=60)
    aus = {}
    for z in p.stdout.replace('\0', '').splitlines():
        m = re.match(r'^(0x[0-9a-f]+)((?: [0-9a-f]{2}){1,16}) ', z)
        if m:
            a = int(m.group(1), 16)
            for i, w in enumerate(m.group(2).split()):
                aus[a + i] = int(w, 16)
    return aus, p.stdout


@unittest.skipUnless(hilfe.WERKZEUG and UCSIM, 'SDCC oder ucsim nicht installiert')
class GegenUcsim(unittest.TestCase):
    def test_rechnen(self):
        with tempfile.TemporaryDirectory() as o:
            hilfe.uebersetze(o, os.path.join(hilfe.HIER, 'quellen', 'rechnen.c'), 'rechnen')
            ab = laden.lade(os.path.join(o, 'rechnen.s19'))
            k = Kern(ab)
            k.pc = ab.wort(0xFFFE)
            n = 0
            while n < 2000000:
                alt = k.pc
                k.schritt()
                n += 1
                if k.pc == alt:            # for (;;);
                    break
            self.assertLess(n, 2000000, 'Programm endet nicht')
            soll, text = ucsim(o, 'rechnen.s19', n + 10, 0x40, 0x1040)
        self.assertEqual(len(soll), 0x1000, text[-500:])
        ab = ['%04X: %02X statt %02X' % (a, k.ram[a], w) for a, w in soll.items() if k.ram[a] != w]
        self.assertEqual(ab, [])
        self.assertGreater(n, 50000)


if __name__ == '__main__':
    unittest.main()
