#!/usr/bin/env python3
"""Baut den Lader für sich allein: für seine Tests und zum Nachmessen. Das Abbild für den Chip macht hal/abbild.py.

  bauen.py            übersetzt, prüft die Grenzen und zeigt die Größe

Als Modul: baue(gegenprobe=None) liefert (Bytes ab 0xF800, Symbole). Eine Gegenprobe setzt genau einen Schalter aus lader_gegenprobe.inc.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HIER = os.path.dirname(os.path.abspath(__file__))
HAL = os.path.join(HIER, '..', 'hal')
ANFANG, CODE_ENDE = 0xF800, 0xFF6E          # hal_konst.h HAL_LADER; ab FF6E stehen die Flash-Einstellungen
FEST = set(range(0xFF6E, 0xFF80)) | set(range(0xFFAC, 0x10000))
FUELL = 0x8E                                # STOP wie HAL_FUELL: für einen Irrläufer ein unzulässiger Befehl, also Reset


def _rufe(befehl, ordner):
    e = subprocess.run(befehl, cwd=ordner, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if e.returncode or 'rror' in e.stdout or 'arning' in e.stdout:
        raise RuntimeError('%s:\n%s' % (' '.join(befehl), e.stdout))


def schalter():
    with open(os.path.join(HIER, 'lader_gegenprobe.inc'), encoding='utf-8') as d:
        return re.findall(r'^GEGENPROBE_L_(\w+) = 0$', d.read(), re.M)


def baue(gegenprobe=None):
    """(Bytes 0xF800..0xFFFF, {Symbol: Adresse}). Nur Trimmwert und Füllung kommen hier dazu, der Trimmwert bleibt 0xFF."""
    ordner = tempfile.mkdtemp(prefix='lader_', dir=os.environ.get('OR_HB'))
    try:
        _rufe([sys.executable, os.path.join(HAL, 'pins.py'), 'kopf', ordner], ordner)
        for n in ('lader.s', 'lader_reg.inc', 'lader_gegenprobe.inc'):
            shutil.copy(os.path.join(HIER, n), ordner)
        if gegenprobe:
            n = os.path.join(ordner, 'lader_gegenprobe.inc')
            with open(n, encoding='utf-8') as d:
                t = d.read()
            neu = t.replace('GEGENPROBE_L_%s = 0\n' % gegenprobe, 'GEGENPROBE_L_%s = 1\n' % gegenprobe)
            if neu == t:
                raise RuntimeError('Gegenprobe %s gibt es nicht' % gegenprobe)
            with open(n, 'w', encoding='utf-8') as d:
                d.write(neu)
        _rufe(['sdas6808', '-plosgffw', 'lader.rel', 'lader.s'], ordner)
        _rufe(['sdld6808', '-n', '-m', '-w', '-i', '-b', 'CS_lader=0x%04X' % ANFANG, 'lader.ihx', 'lader.rel'], ordner)
        code = {}
        with open(os.path.join(ordner, 'lader.ihx')) as d:
            for z in d:
                b = bytes.fromhex(z.strip()[1:])
                if b[3] == 0:
                    for i in range(b[0]):
                        a = (b[1] << 8 | b[2]) + i
                        if a in code:
                            raise RuntimeError('0x%04X doppelt belegt' % a)
                        code[a] = b[4 + i]
        # Symbole aus der Liste des Assemblers: Dort stehen auch die nicht globalen, die die Tests brauchen
        with open(os.path.join(ordner, 'lader.sym')) as d:
            sym = {}
            for n, w, r in re.findall(r'^\s+(?:\d+ )?(\w+)\s+(?:=\s+)?([0-9A-F]{4}) ([A-Z]*)', d.read(), re.M):
                sym[n] = int(w, 16) + (ANFANG if 'R' in r else 0)
    finally:
        shutil.rmtree(ordner)
    ende = max(a for a in code if a not in FEST) + 1
    if min(code) != ANFANG or ende > CODE_ENDE or FEST - set(code):
        raise RuntimeError('Lader belegt 0x%04X..0x%04X, erlaubt ist 0xF800..0xFF6D, dazu lückenlos Einstellungen, Tafel und Vektoren'
                           % (min(code), ende - 1))
    sym['ende'] = ende
    return bytes(code.get(a, FUELL) for a in range(ANFANG, 0x10000)), sym


if __name__ == '__main__':
    s = baue()[1]
    print('Lader 0xF800..0x%04X: %d Byte, %d frei' % (s['ende'] - 1, s['ende'] - ANFANG, CODE_ENDE - s['ende']))
