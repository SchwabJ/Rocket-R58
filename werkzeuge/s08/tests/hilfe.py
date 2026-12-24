"""Gemeinsames für die Tests: Werkzeuge finden, SDCC und sdas aufrufen, S19 lesen, Testabbild bauen."""
import os
import shutil
import subprocess
import sys

HIER = os.path.dirname(os.path.abspath(__file__))
WURZEL = os.path.dirname(HIER)
sys.path.insert(0, WURZEL)

SDCC = shutil.which('sdcc')
SDAS = shutil.which('sdas6808')
SDLD = shutil.which('sdld6808')
WERKZEUG = bool(SDCC and SDAS and SDLD)


def lauf(befehl, ordner):
    p = subprocess.run(befehl, cwd=ordner, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       universal_newlines=True)
    if p.returncode:
        raise RuntimeError('%s\n%s' % (' '.join(befehl), p.stdout[-3000:]))
    return p.stdout


def s19_bytes(pfad):
    """Einfacher, vom Prüfling unabhängiger S19-Leser: Adresse -> Byte."""
    aus = {}
    with open(pfad) as d:
        zeilen = d.read().split()
    for z in zeilen:
        if z[:2] == 'S1':
            n = int(z[2:4], 16)
            a = int(z[4:8], 16)
            for i in range(n - 3):
                aus[a + i] = int(z[8 + 2 * i:10 + 2 * i], 16)
    return aus


def assembliere(ordner, zeilen, name='prog'):
    """Assembliert und bindet Zeilen mit .org-Blöcken. Externe Symbole X00xx bekommen ihren Zahlenwert."""
    aussen = sorted({w for z in zeilen for w in _symbole(z)})
    with open(os.path.join(ordner, name + '.asm'), 'w') as d:
        d.write('\t.hcs08\n')
        for s in aussen:
            d.write('\t.globl %s\n' % s)
        d.write('\t.area CODE (ABS)\n')
        d.write('\n'.join(zeilen) + '\n')
    lauf([SDAS, '-o', name + '.rel', name + '.asm'], ordner)
    bef = [SDLD, '-n', '-s']
    for s in aussen:
        bef += ['-g', '%s=0x%s' % (s, s[1:])]
    lauf(bef + [name + '.s19', name + '.rel'], ordner)
    return s19_bytes(os.path.join(ordner, name + '.s19'))


def _symbole(z):
    import re
    return re.findall(r'\bX00[0-9A-F]{2}\b', z)


def lang(a):
    return 'X%04X' % a


def uebersetze(ordner, quelle, name, schalter=()):
    lauf([SDCC, '-ms08', '--out-fmt-s19', '--code-loc', '0x8000', '--data-loc', '0x0040',
          '--xram-loc', '0x0100', '--stack-loc', '0x103f', *schalter, '-o', name + '.s19', quelle], ordner)
    return s19_bytes(os.path.join(ordner, name + '.s19'))


def voll(byte):
    """32-KB-Flash mit leerem Rest wie im echten Chip."""
    d = bytearray(b'\xFF' * 32768)
    for a, b in byte.items():
        d[a - 0x8000] = b
    d[0x7F7F] = 0xFE
    return bytes(d)
