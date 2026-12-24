"""Chip-Nachbau in C. Der Rechenkern gegen kern.py (selbst gegen ucsim geprüft), die Baugruppen gegen Testprogramme."""
import ctypes
import random
import shutil
import unittest

import hilfe  # noqa: F401
import nachbau
from befehle import NUR_MIT_SEITEN, dekodiere
from kern import Kern, uebersetze

CC = shutil.which('cc')


class _Ab:
    def __init__(self):
        self.d = bytearray(0x8000)

    def lies(self, a):
        return self.d[a - 0x8000] if 0x8000 <= a < 0x10000 else None


class _Kern(Kern):
    aussen = False

    def _merke(self, a):
        if not (0x40 <= a & 0xFFFF < 0x1040 or a & 0xFFFF >= 0x8000):
            self.aussen = True

    def lese(self, a):
        self._merke(a)
        return Kern.lese(self, a)

    def schreibe(self, a, w):
        self._merke(a)
        Kern.schreibe(self, a, w)


@unittest.skipUnless(CC, 'cc fehlt')
class RechenkernTest(unittest.TestCase):
    def test_zufall_gegen_kern(self):
        """Je Befehlscode viele zufällige Zustände, ein Schritt, danach müssen Register und RAM gleich sein."""
        z = random.Random(58)
        ab = _Ab()
        codes = [(o,) for o in range(256) if o not in (0x82, 0x83, 0x8D, 0x8E, 0x8F, 0x9E)] + [(0x9E, o) for o in range(256)]
        gueltig = []
        for co in codes:
            ab.d[0:8] = bytes(co) + bytes(8 - len(co))
            f = dekodiere(ab.lies, 0x8000)
            if f is not None and f.code not in NUR_MIT_SEITEN:
                gueltig.append(co)
        self.assertGreater(len(gueltig), 250)
        ab.d[:] = z.randbytes(0x8000)
        n = nachbau.Nachbau(ab.d)
        b, geprueft = n.b, {}
        flash = ctypes.string_at                       # der Nachbau hat eine eigene Kopie des Flash, deshalb steht der Code im RAM
        k = _Kern(ab)
        for co in gueltig:
            for _ in range(600):
                rest = [z.choice((z.randrange(256), z.randrange(0x41, 0x100), z.randrange(16))) for _ in range(5)]
                code = bytes(co) + bytes(rest)
                f = dekodiere(lambda a: code[a - 0x200] if 0x200 <= a < 0x200 + len(code) else 0, 0x200)
                if f is None:
                    continue
                ram = bytearray(z.randbytes(0x1040))
                ram[0x200:0x200 + len(code)] = code
                k.ram[0:0x1040] = ram
                k.a, k.x, k.h = z.randrange(256), z.randrange(256), z.randrange(16)
                k.setze_ccr(z.randrange(256) | 8)
                k.sp = z.randrange(0x300, 0xF00)
                k.pc = f.ende
                k.aussen = False
                vor = (k.a, k.x, k.h, k.ccr(), k.sp, 0x200)
                ctypes.memmove(ctypes.addressof(n.ram.contents), bytes(ram), 0x1040)
                uebersetze(f)(k)
                if k.aussen:
                    continue
                aus = (ctypes.c_uint16 * 6)()
                b.nb_kern(n.n, (ctypes.c_uint16 * 6)(*vor), 1, aus)
                b.nb_schritt(n.n)
                b.nb_kern(n.n, (ctypes.c_uint16 * 6)(), 0, aus)
                ist, soll = tuple(aus), (k.a, k.x, k.h, k.ccr(), k.sp, k.pc)
                self.assertEqual(ist, soll, '%s vorher %s' % (code.hex(), vor))
                neu = flash(ctypes.addressof(n.ram.contents), 0x1040)
                self.assertEqual(neu[0x40:], bytes(k.ram[0x40:0x1040]), code.hex())
                geprueft[co] = geprueft.get(co, 0) + 1
        fehlt = [bytes(co).hex() for co in gueltig if geprueft.get(co, 0) < 10]
        self.assertEqual(fehlt, [], 'zu selten geprüft')


if __name__ == '__main__':
    unittest.main()
