"""Lader: gute Abbilder als .bin und .s19, und Gegenproben, die klar gemeldet werden müssen."""
import os
import tempfile
import unittest

import hilfe  # noqa: F401
from laden import LadeFehler, lade


def s19(basis, daten, je=32):
    z = []
    for i in range(0, len(daten), je):
        b = daten[i:i + je]
        r = bytes([len(b) + 3, (basis + i) >> 8, (basis + i) & 0xFF]) + b
        z.append('S1' + (r + bytes([~sum(r) & 0xFF])).hex().upper())
    return z + ['S9030000FC']


def flash():
    """Kleinstes gültiges Programm (BRA auf sich selbst) in 32 KB, Rest unregelmäßig, FSEC offen."""
    d = bytearray((i * 7 + i // 256) & 0xFF for i in range(32768))
    d[0:2] = b'\x20\xFE'
    d[0x7FFE:] = b'\x80\x00'
    d[0x7F7F] = 0xFE
    return bytes(d)


class Laden(unittest.TestCase):
    def setUp(self):
        self.t = tempfile.TemporaryDirectory()
        self.o = self.t.name

    def tearDown(self):
        self.t.cleanup()

    def schreib(self, name, inhalt):
        p = os.path.join(self.o, name)
        with open(p, 'wb') as d:
            d.write(inhalt if isinstance(inhalt, bytes) else inhalt.encode())
        return p

    def fehler(self, muster, pfad, basis=None):
        with self.assertRaisesRegex(LadeFehler, muster):
            lade(pfad, basis)

    def test_gute_abbilder(self):
        f = flash()
        for p in (self.schreib('a.bin', f), self.schreib('a.s19', '\n'.join(s19(0x8000, f)))):
            ab = lade(p)
            self.assertEqual(ab.bereich(0x8000, 0x10000), f)
        self.assertFalse(ab.hat_eeprom)

    def test_kaputte_pruefsumme(self):
        z = s19(0x8000, flash())
        z[5] = z[5][:-1] + ('0' if z[5][-1] != '0' else '1')
        self.fehler('Zeile 6: Prüfsumme falsch', self.schreib('a.s19', '\n'.join(z)))
        z = s19(0x8000, flash())                        # ein Datenbit gekippt, Prüfsumme unverändert
        z[9] = z[9][:12] + '%X' % (int(z[9][12], 16) ^ 1) + z[9][13:]
        self.fehler('Zeile 10: Prüfsumme falsch', self.schreib('a.s19', '\n'.join(z)))

    def test_abgeschnitten(self):
        z = s19(0x8000, flash())
        self.fehler('S7/S8/S9 fehlt', self.schreib('a.s19', '\n'.join(z[:500])))
        self.fehler('Länge passt nicht|keine gültige', self.schreib('b.s19', '\n'.join(z)[:4000]))
        self.fehler('30000 Byte passen weder', self.schreib('a.bin', flash()[:30000]))
        self.fehler('leer \\(0 Byte\\)', self.schreib('n.bin', b''))
        self.fehler('Zählsatz', self.schreib('d.s19', '\n'.join(z[:3] + ['S5030009F3'] + z[-1:])))

    def test_fehlt(self):
        self.fehler('gibt es nicht', os.path.join(self.o, 'fehlt'))


if __name__ == '__main__':
    unittest.main()
