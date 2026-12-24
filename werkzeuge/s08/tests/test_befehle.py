"""Befehlstabelle gegen das Handbuch und jede Zeile einmal durch sdas6808 hin und zurück."""
import os
import tempfile
import unittest

import hilfe
import befehle as b

# Adressart im Handbuch -> eigene, feinere Adressarten
ART = {'INH': {'INH', 'INHREL'}, 'IMM': {'IMM', 'IMM16', 'IMMREL'}, 'REL': {'REL'}, 'EXT': {'EXT'},
       'DIR': {'DIR', 'BIT', 'BITREL', 'DIRREL'}, 'IX': {'IX', 'IXREL'}, 'IX1': {'IX1', 'IX1REL'},
       'IX2': {'IX2'}, 'SP1': {'SP1', 'SP1REL'}, 'SP2': {'SP2'}, 'IX1+': {'IX1PREL'}, 'IX+': {'IXPREL'},
       'DIR/DIR': {'DD'}, 'DIR/IX+': {'DIXP'}, 'IMM/DIR': {'IMD'}, 'IX+/DIR': {'IXPD'}}


def handbuch():
    aus = {}
    with open(os.path.join(hilfe.HIER, 'daten', 'befehle_rm.tsv')) as d:
        zeilen = d.readlines()
    for z in zeilen:
        if z.startswith('#'):
            continue
        c, namen, art, bit, n = z.rstrip('\n').split('\t')
        code = int(c, 16)
        aus[code] = (set(namen.split('/')), art, int(bit) if bit else None, int(n))
    return aus


def muster(code):
    """Operandenbytes für einen Code: Randwerte, kurze Werte in langer Form, Sprünge in beide Richtungen."""
    n = b.LAENGE[b.TABELLE[code][1]]
    if n == 0:
        return [()]
    if n == 1:
        return [(x,) for x in (0x00, 0x12, 0x7F, 0x80, 0xFE, 0xFF)]
    if n == 2:
        return [(0x12, 0x34), (0x00, 0x12), (0x00, 0x00), (0x80, 0x00), (0xFF, 0xFF), (0x30, 0xB0), (0x7F, 0x80)]
    return [(1, 0x12, 0x34)]


def abweichungen(tabelle, soll):
    fehler = []
    for code, (namen, art, bit, n) in soll.items():
        e = tabelle.get(code)
        if e is None:
            fehler.append('%X fehlt' % code)
        elif e[0] not in namen or e[1] not in ART[art] or b.LAENGE[e[1]] != n or \
                (bit is not None and e[2] != bit):
            fehler.append('%X: %s statt %s %s' % (code, e, namen, art))
    fehler += ['%X zu viel' % c for c in tabelle if c not in soll and c not in b.NUR_MIT_SEITEN]
    return fehler


class Tabelle(unittest.TestCase):
    def test_gegen_handbuch(self):
        soll = handbuch()
        self.assertEqual(len(soll), 300)
        self.assertEqual(abweichungen(b.TABELLE, soll), [])
        self.assertEqual(len(b.TABELLE), 302)          # 300 und CALL/RTC

    def test_gegenprobe_falscher_eintrag(self):
        t = dict(b.TABELLE)
        t[0xB6], t[0xBE] = t[0xBE], t[0xB6]
        self.assertEqual(len(abweichungen(t, handbuch())), 2)

    def test_call_rtc(self):                            # MC9S08QE128RM: CALL AC pg hh ll, RTC 8D
        f = b.dekodiere(bytes([0xAC, 2, 0x81, 0x23]), 0)
        self.assertEqual((f.name, f.imm, f.ziel, len(f.roh)), ('CALL', 2, 0x8123, 4))
        self.assertEqual(b.dekodiere(bytes([0x8D]), 0).name, 'RTC')

    def test_ungueltig_und_abgeschnitten(self):
        gueltig = {c & 0xFF for c in b.TABELLE if c > 0xFF}
        for x in range(256):
            f = b.dekodiere(bytes([0x9E, x, 1, 2]), 0)
            self.assertEqual(f is not None, x in gueltig, hex(x))
        self.assertIsNone(b.dekodiere(bytes([0xCC, 0x80]), 0))
        self.assertIsNone(b.dekodiere(bytes([0x9E]), 0))

    def test_kurz_und_lang_im_listing(self):
        def t(*x):
            return b.text(b.dekodiere(bytes(x), 0))
        self.assertEqual(t(0xB6, 0x12), 'LDA   $12')
        self.assertEqual(t(0xC6, 0x00, 0x12), 'LDA   $0012')
        self.assertEqual(t(0xE6, 0x04), 'LDA   $04,X')
        self.assertEqual(t(0xD6, 0x00, 0x04), 'LDA   $0004,X')
        self.assertEqual(t(0x9E, 0xE6, 0x04), 'LDA   $04,SP')
        self.assertEqual(t(0x06, 0x03, 0xFD), 'BRSET #3,$03,$0000')


@unittest.skipUnless(hilfe.WERKZEUG, 'SDCC nicht installiert')
class HinUndZurueck(unittest.TestCase):
    def test_jede_zeile(self):
        # Beginn 0x9000: über die Grenze 0x7FFF/0x8000 hinweg meldet sdas bei Sprüngen einen Bereichsfehler
        zeilen, soll, adr, zahl, ausweich = ['\t.org 0x9000'], {}, 0x9000, 0, 0
        for code in sorted(b.TABELLE):
            for o in muster(code):
                roh = (bytes([0x9E, code & 0xFF]) if code > 0xFF else bytes([code])) + bytes(o)
                f = b.dekodiere(lambda a, r=roh, s=adr: r[a - s] if 0 <= a - s < len(r) else None, adr)
                self.assertIsNotNone(f, hex(code))
                self.assertEqual(f.roh, roh)
                z = b.sdas(f, lang=hilfe.lang)
                ausweich += z.startswith('.db')
                zeilen.append('\t' + z)
                for i, x in enumerate(roh):
                    soll[adr + i] = x
                adr += len(roh)
                zahl += 1
        with tempfile.TemporaryDirectory() as o:
            ist = hilfe.assembliere(o, zeilen)
        self.assertEqual(ist, soll)
        self.assertEqual(ausweich, 2)                   # nur CALL und RTC gehen als .db hinaus
        self.assertGreater(zahl, 1100)


if __name__ == '__main__':
    unittest.main()
