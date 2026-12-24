"""Verfolgen: handgeschriebene Muster (Verteiler hinter dem Aufruf, Tabellen, offene Zeiger) und der Rundlauf
ganzer Programme: zurückübersetzen, mit sdas neu übersetzen, jedes Byte vergleichen."""
import os
import re
import shutil
import tempfile
import unittest

import hilfe
from befehle import sdas
from laden import Abbild
from verfolgen import Verfolger


def abbild(byte):
    ab = Abbild()
    for a, b in byte.items():
        ab.setze(a, bytes([b]), 'test')
    return ab


def rundlauf(ab, v, ordner):
    """Baut aus Befehlen und Restdaten eine Assemblerdatei mit Marken und übersetzt sie neu."""
    marken = {f.ziel for f in v.bef.values() if f.ziel in v.bef}
    marke = lambda a: 'L_%04X' % a if a in marken else None         # noqa: E731
    zeilen, a, letzte = [], 0, None
    while a < 0x10000:
        if not ab.belegt[a]:
            a += 1
            continue
        if a != letzte:
            zeilen.append('\t.org 0x%04x' % a)
        if a in marken:
            zeilen.append('L_%04X:' % a)
        f = v.bef.get(a)
        if f:
            zeilen.append('\t' + sdas(f, marke, hilfe.lang))
            a = letzte = f.ende
        else:
            zeilen.append('\t.db 0x%02x' % ab.daten[a])
            a = letzte = a + 1
    return hilfe.assembliere(ordner, zeilen, 'rund')


@unittest.skipUnless(hilfe.WERKZEUG, 'SDCC fehlt')
class Programme(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.t = tempfile.TemporaryDirectory()
        cls.o = cls.t.name
        q = os.path.join(hilfe.HIER, 'quellen')
        for n in ('maschine.c', 'rechnen.c', 'muster.asm'):
            shutil.copy(os.path.join(q, n), cls.o)
        cls.byte = {n: hilfe.uebersetze(cls.o, n + '.c', n) for n in ('maschine', 'rechnen')}
        hilfe.lauf([hilfe.SDAS, '-l', '-o', 'muster.rel', 'muster.asm'], cls.o)
        hilfe.lauf([hilfe.SDLD, '-n', '-s', 'muster.s19', 'muster.rel'], cls.o)
        cls.byte['muster'] = hilfe.s19_bytes(os.path.join(cls.o, 'muster.s19'))
        cls.v = {n: Verfolger(abbild(b)) for n, b in cls.byte.items()}
        cls.m = {}
        with open(os.path.join(cls.o, 'muster.lst')) as d:
            zeilen = d.readlines()
        for z in zeilen:
            t = re.match(r'\s+(?:FFFF)?([89A-F][0-9A-F]{3}) .*\s(\w+):\s', z)
            if t:
                cls.m[t.group(2)] = int(t.group(1), 16)

    @classmethod
    def tearDownClass(cls):
        cls.t.cleanup()

    def test_rundlauf(self):
        for n, v in self.v.items():
            neu = rundlauf(v.ab, v, self.o)
            self.assertEqual({a: b for a, b in neu.items() if self.byte[n].get(a) != b}, {}, n)
            self.assertEqual(len(neu), len(self.byte[n]), n)

    def test_abdeckung_c(self):
        for n in ('maschine', 'rechnen'):
            v = self.v[n]
            self.assertEqual((v.offen, v.stoerung), ({}, []), n)
            code = sum(len(f.roh) for f in v.bef.values())
            self.assertGreater(code, 0.9 * len(self.byte[n]), n)

    def test_sprungtabellen(self):
        v, m = self.v['muster'], self.m
        ziele = {t.stelle: t.ziele for t in v.tabellen}
        gefunden = sorted(map(tuple, ziele.values()))
        for namen in (('z10', 'z11', 'z12', 'z13', 'z14'), ('z20', 'z21', 'z22'), ('a0', 'a1', 'a2')):
            self.assertIn(tuple(m[x] for x in namen), gefunden)
        self.assertTrue(all(m[x] in v.bef for x in ('r0', 'r1', 'r2', 'h2', 'h3', 'h7')))
        self.assertNotIn(m['h3'] + 3, v.bef)            # zwei Parameterbyte hinter dem Aufruf sind kein Code
        self.assertIn(m['h3'] + 5, v.bef)

    def test_offen_bleibt_offen(self):
        v = self.v['muster']
        self.assertEqual(len(v.offen), 1)               # nur der Zeiger aus dem RAM
        self.assertIn('Laufzeit', list(v.offen.values())[0])
        self.assertNotIn(self.m['frei'], v.bef)         # nie gerufen: kein Code behauptet
        self.assertFalse(v.fkt[self.m['stapel']].helfer)
        self.assertTrue(v.fkt[self.m['param']].helfer)

    def test_vektoren(self):
        v = self.v['maschine']
        self.assertEqual(sorted(g.name for g in v.fkt.values() if g.vektoren), ['ISR_MTIM0', 'ISR_SCI0_Empfang', 'Start'])
        self.assertTrue(all(g.unterbrechung for g in v.fkt.values() if g.name.startswith('ISR')))
        self.assertIn('main', [g.name for g in v.fkt.values()])


if __name__ == '__main__':
    unittest.main()
