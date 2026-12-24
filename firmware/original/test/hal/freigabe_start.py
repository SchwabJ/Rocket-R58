#!/usr/bin/env python3
"""Letzte Prüfung der fertigen Dateien: liest sie zurück und lässt genau diese 32 KB im Chipmodell anlaufen. Aufruf nur über „make freigabe“.

Kennt nur die Dateien und rocket.json, keine Symbole und keine Zwischenstände des Baus: Netz ein, der Lader rechnet nach und startet,
das Programm antwortet mit Version und Prüfsumme aus rocket.json und schaltet nichts ein.
"""
import sys

import pruefen as pr
import abbild


def main(ordner):
    ab, j = abbild.lies_freigabe(ordner)
    trimm = tuple(int(j['trimm'][n], 16) for n in ('icstrm', 'ftrim'))
    fehler = []
    # Einmal am Stück: 5,4 s (davon hört der Lader 5 s lang zu), dann HALLO und STANDBY
    c = pr.Chip(ab, pr.ERLAUBT | pr.lader_register(), trimm=trimm)
    start = []
    c.hake(int(j['programm_start'], 16), lambda k: start.append(k.us() / 1000))
    c.laufe(5400)
    c.sende(pr.rahmen(1, 5, b'\0\1') + pr.befehl(pr.STANDBY, 0, 6))
    c.laufe(400)
    antwort = [n for t, f, n in pr.antworten(c)[0] if (t, f) == (0x80, 5)]
    if len(start) != 1:
        fehler.append('Programm %d-mal gestartet' % len(start))
    elif not 5000 < start[0] < 5200:
        fehler.append('Programm startet nach %.0f ms statt rund 5,1 s' % start[0])
    if not antwort or (int.from_bytes(antwort[0][:2], 'little'), int.from_bytes(antwort[0][2:6], 'little')) != (j['version_zahl'], int(j['crc'], 16)):
        fehler.append('HALLO_ANTWORT nennt nicht Version und Prüfsumme aus rocket.json: %s' % [n.hex() for n in antwort])
    if c.resets or c.verstoesse:
        fehler.append('Resets %s, Verstöße %s' % (c.resets[:2], c.verstoesse[:2]))
    if abs(c.f - 18.432) > 0.001:
        fehler.append('Bustakt %.3f MHz' % c.f)
    b = pr.Bau.__new__(pr.Bau)
    b.liste = pr.pins.Liste()
    an = [b.lasten(z) for _, z in c.pinlog if b.lasten(z)]
    if an:
        fehler.append('Last eingeschaltet: %s' % an[:2])
    for f in fehler:
        print('FEHLER ' + f)
    if not fehler:
        print('Fertige Dateien im Chipmodell: Programm läuft %.0f ms nach Netz-Ein, antwortet mit Version %s und CRC-32 %s, alle Lasten aus' % (start[0], j['version'], j['crc']))
    return 1 if fehler else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1]))
