"""Unsere eigene Software im Chip-Nachbau (werkzeuge/s08/probelauf.py): einmal wie in pins.def, einmal mit erfundenem Hebelpegel und
vertauschten Pins. Das Ergebnis muss mitgehen, sonst taugt der Probelauf nichts. Aufruf: make probelauf"""
import os
import sys
from concurrent.futures import ThreadPoolExecutor

import pruefen as pr

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', '..', 'werkzeuge', 's08'))
import probelauf as pl  # noqa: E402

SOLL = {'low': {'PUMPE': pl.PASST, 'EV_R': pl.PASST, 'SSR_KAFFEE': pl.PASST, 'NTC_KAFFEE': pl.PASST, 'HEBEL_PEGEL': 'aktiv=low'},
        'high': {'PUMPE': pl.PASST, 'EV_R': pl.GEGEN, 'SSR_KAFFEE': pl.GEGEN, 'NTC_KAFFEE': pl.GEGEN, 'HEBEL_PEGEL': 'aktiv=high'}}


def einschalten(n):
    """Wie der ESP: Standby, Uhr nicht vorhanden, Ein"""
    n.lauf(200)
    n.sende(0, pr.befehl(pr.STANDBY, 0, 1))
    n.lauf(300)
    n.sende(0, pr.einst(39, 1, 14))
    n.lauf(700)
    n.sende(0, pr.befehl(1, 0, 50))


def pruefe(hebel):
    b = pr.erfunden('probelauf_' + hebel, hebel)
    l = pl.Probelauf(b.mit_trimm(), vorher=einschalten, zeiten=(300, 300, 600), grundzustaende=98, faeden=4).laufe()
    ist = {n: (u, t) for n, _, u, t in l.abgleich()}
    falsch = [(n, ist[n]) for n, w in SOLL[hebel].items() if w not in ist[n] and w not in ist[n][1]]
    if l.erster.zahlen()['resets'] or l.haengt:
        falsch.append(('Start', l.erster.resets(), l.haengt))
    return falsch


def main():
    with ThreadPoolExecutor(2) as t:
        erg = dict(zip(SOLL, t.map(pruefe, SOLL)))
    for hebel, falsch in erg.items():
        print('Hebel aktiv %-5s %s' % (hebel, falsch or 'ok'))
    return 1 if any(erg.values()) else 0


if __name__ == '__main__':
    sys.exit(main())
