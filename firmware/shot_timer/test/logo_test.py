#!/usr/bin/env python3
"""Ein Logo für beide Displays: Startlogo, „Heizt“ und das Startbild des großen Displays sind dieselbe Tasse mit zwei kurzen Strichen.
Aufruf: logo_test.py"""
import os
import re
import subprocess
import sys
import tempfile

HIER = os.path.dirname(os.path.abspath(__file__))
WURZEL = os.path.join(HIER, '..', '..', '..')
SCHRIFT = os.path.join(HIER, '..', 'kern', 'st_schrift.c')
lies = lambda *p: open(os.path.join(*p), encoding='utf-8').read()


def punkte(c, name):
    """Die gesetzten Punkte eines Bildes aus st_schrift.c"""
    roh = [int(w, 16) for w in re.findall(r'0x(\w\w)', re.search(r'uint8_t %s\[\] = \{(.*?)\};' % name, c, re.S)[1])]
    breit, hoch = map(int, re.search(r'\{%s, \d+, \d+, (\d+), (\d+)\}' % name, c).groups())
    aus, y, i = set(), 0, 0
    while i < len(roh):
        mal, zeile = roh[i], int.from_bytes(bytes(roh[i + 1:i + 1 + breit]), 'big')
        aus |= {(x, y + j) for j in range(mal) for x in range(breit * 8) if zeile >> (breit * 8 - 1 - x) & 1}
        y, i = y + mal, i + 1 + breit
    assert y == hoch, name
    return aus


def teile(p):
    """Zusammenhängende Flächen als (links, oben, rechts, unten), von oben nach unten"""
    rest, aus = set(p), []
    while rest:
        rand = [rest.pop()]
        alle = list(rand)
        while rand:
            x, y = rand.pop()
            neu = rest & {(x + a, y + b) for a in (-1, 0, 1) for b in (-1, 0, 1)}
            rest -= neu
            rand += neu
            alle += neu
        xs, ys = zip(*alle)
        aus.append((min(xs), min(ys), max(xs), max(ys)))
    return sorted(aus, key=lambda t: (t[1], t[0]))


c = lies(SCHRIFT)
for name in ('logo', 'kaffee_1', 'kaffee_2', 'kaffee_3'):
    t = teile(punkte(c, name))
    assert len(t) == 3, '%s: %d Flächen statt zwei Strichen und Tasse' % (name, len(t))
    a, b, tasse = t
    assert a[1] == b[1] and a[3] == b[3] and a[3] < tasse[1], '%s: Striche nicht gleich hoch über der Tasse' % name
    assert all(s[2] - s[0] < s[3] - s[1] for s in (a, b)), '%s: Striche nicht senkrecht' % name

# Dieselbe Quelle: der Erzeuger liefert genau diese Datei, und das Startbild des großen Displays nimmt dasselbe Symbol
assert "TASSE = 'cup'" in lies(WURZEL, 'docs', 'plans', '2026-12-23-shot-timer-oled', 'entwurf_live.py')
assert re.search(r'name: start, elemente: \[\s*\{symbol: cup,', lies(WURZEL, 'protokoll', 'dwin_rocket.yaml')), 'Startbild großes Display'
with tempfile.TemporaryDirectory() as d:
    neu = os.path.join(d, 'st_schrift.c')
    subprocess.run([sys.executable, os.path.join(HIER, '..', 'werkzeuge', 'schrift.py'), neu], check=True)
    assert lies(neu) == c, 'kern/st_schrift.c ist nicht der Stand des Erzeugers: make schrift'
print('Logo: Start und „Heizt“ sind die Tasse mit zwei Strichen, wie auf dem großen Display')
