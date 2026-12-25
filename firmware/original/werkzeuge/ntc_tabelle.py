#!/usr/bin/env python3
"""Erzeugt kern/or_ntc_tabelle.h: je Kessel Temperatur über dem ADC-Verhältnis, NTC gegen Masse mit Pull-up an VDDA = VREFH.

  python3 werkzeuge/ntc_tabelle.py --kaffee 25=50800,94.5=2190 --dampf 29=43800,119=1990 \\
          --beleg docs/originalplatine/pins.md > kern/or_ntc_tabelle.h      Messpunkte Grad=Ohm

Jeder Kessel hat seine eigene Kennlinie: Die Fühler sind kalt gleich (rund 50 kOhm) und heiß verschieden, eine gemeinsame passt nicht
(gemessen an der Maschine). Je Fühler gehören ein kalter (unter 40 °C) und ein heißer Punkt dazu. Bricht ab, wenn die Werte zu keinem
50-kOhm-Fühler passen (vertauscht, Komma verrutscht) oder ein dritter Punkt neben der Kurve liegt.
"""
import argparse
import math
import sys

STUFEN = 64            # Stützstellen über den ganzen Bereich, dazwischen rechnet der Kern linear
OBEN = 25000           # 250 °C: weit über jeder Grenze. OBEN - UNTEN bleibt so sicher unter 32767 (int = 16 Bit auf dem S08)
UNTEN = -2000
NULL = 273.15
STREUUNG = {'kalt': 1.5, 'heiss': 0.7}    # K, so genau kennen wir die Temperatur beim Messen: Raum bzw. Rockets Anzeige
ERLAUBT = {'kalt': 3.0, 'heiss': 1.5}     # K, größere Abweichung von der gemeinsamen Kennlinie = Messfehler


class Messfehler(Exception):
    pass


def temperatur(r, r25, b):
    return 1 / (1 / 298.15 + math.log(r / r25) / b) - NULL


def widerstand(t, r25, b):
    return r25 * math.exp(b * (1 / (t + NULL) - 1 / 298.15))


def art(t):
    return 'kalt' if t < 40 else 'heiss'


def punkte(text):
    aus = []
    for teil in text.split(','):
        t, r = (float(x) for x in teil.split('='))
        if not -10 <= t <= 140 or not 100 <= r <= 1e6:
            raise Messfehler('%g °C und %g Ohm liegen außerhalb des Möglichen' % (t, r))
        aus.append((t, r))
    return aus


def anpassen(name, p):
    """R25 und B eines Fühlers aus seinen Punkten (kleinste Quadrate in K, ln R ist im Beta-Modell linear in 1/T). p: [(°C, Ohm)]"""
    if {art(t) for t, _ in p} != {'kalt', 'heiss'}:
        raise Messfehler('%s: ein kalter und ein heißer Punkt gehören dazu' % name)
    # 1/T = a + c·ln R. Ein Fehler von s Kelvin in T ist s/T² in 1/T
    g = [((t + NULL) ** 2 / STREUUNG[art(t)]) ** 2 for t, _ in p]
    x, y = [math.log(r) for _, r in p], [1 / (t + NULL) for t, _ in p]
    s = sum(g)
    mx, my = sum(w * v for w, v in zip(g, x)) / s, sum(w * v for w, v in zip(g, y)) / s
    c = sum(w * (u - mx) * (v - my) for w, u, v in zip(g, x, y)) / sum(w * (u - mx) ** 2 for w, u in zip(g, x))
    if c <= 0:
        raise Messfehler('%s: Der Widerstand steigt mit der Temperatur, Werte vertauscht?' % name)
    b = 1 / c
    r25 = math.exp(mx + (1 / 298.15 - my) * b)
    if not 3000 <= b <= 5050 or not 45000 <= r25 <= 56000:
        raise Messfehler('%s: R25 = %.0f Ohm und B = %.0f K passen zu keinem 50-kOhm-Fühler' % (name, r25, b))
    r25, b = round(r25), round(b)
    rest = [(name, t, r, temperatur(r, r25, b) - t) for t, r in p]
    zu_gross = ['%s: %g Ohm ergeben %.1f °C statt %g °C' % (n, r, t + d, t) for n, t, r, d in rest if abs(d) > ERLAUBT[art(t)]]
    if zu_gross:
        raise Messfehler('Punkte neben der Kurve:\n  ' + '\n  '.join(zu_gross))
    return r25, b, rest


def stuetzstellen(r25, b, pullup):
    aus = []
    for i in range(STUFEN + 1):
        x = i / STUFEN * 65536 / 65520       # Vollausschlag des Kerns: 16 × 4095 = 65520
        if x <= 0 or x >= 1:
            aus.append(OBEN if x <= 0 else UNTEN)
        else:
            aus.append(max(UNTEN, min(OBEN, round(temperatur(pullup * x / (1 - x), r25, b) * 100))))
    return aus


def kopf(kurven, pullup, beleg=None):
    """kurven: [(Name, R25, B, Punkte)] für Kaffee und Dampf. Ohne Beleg gelten sie als vermutet, und der Kern heizt nicht."""
    z = ['// Erzeugt von werkzeuge/ntc_tabelle.py, nicht von Hand ändern.',
         '// Kennlinien der Kesselfühler: ' + ('GEMESSEN gegen Rockets Temperaturanzeige.' if beleg else 'VERMUTET, der Kern heizt damit nicht (F21).'),
         f'// Beta-Modell, Pull-up {pullup:g} Ohm gegen VDDA = VREFH (Verhältnismessung; docs/originalplatine/pins.md, R3 Kaffee, R2 Dampf).']
    for name, r25, b, rest in kurven:
        z.append(f'//  - {name}: R25 = {r25:g} Ohm, B = {b:g} K')
        z += [f'//    {t:g} °C = {r:g} Ohm, Abweichung {d:+.1f} K'.replace('.', ',') for _, t, r, d in rest]
    if beleg:
        z.append(f'// Messpunkte: {beleg}')
    z += ['// Index = ADC-Summe >> 10 (0..64), Wert = 0,01 °C.', '#pragma once', '#include <stdint.h>']
    for name, r25, b, _ in kurven:
        z += [f'#define OR_NTC_R25_{name.upper()} {r25:.0f}L', f'#define OR_NTC_B_{name.upper()} {b:.0f}L']
    z += [f'#define OR_NTC_PULLUP {pullup:.0f}L',
          f'#define OR_NTC_BELEGT {int(bool(beleg))}         // 1 = aus Messpunkten; pins.py vergleicht mit H4 in hal/pins.def',
          '#ifndef OR_NTC_NUR_WERTE', 'static const int16_t or_ntc_tabelle[2][65] = {']
    for name, r25, b, _ in kurven:
        w = stuetzstellen(r25, b, pullup)
        z += ['    {   // ' + name] + ['        ' + ', '.join(str(v) for v in w[i:i + 8]) + ',' for i in range(0, STUFEN + 1, 8)] + ['    },']
    return '\n'.join(z + ['};', '#endif']) + '\n'


def main(argv):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--pullup', type=float, default=3300)
    p.add_argument('--kaffee', required=True)
    p.add_argument('--dampf', required=True)
    p.add_argument('--beleg', help='Datei mit den Messungen; ohne sie heizt der Kern nicht')
    a = p.parse_args(argv)
    try:
        kurven = [(n, *anpassen(n, punkte(t))) for n, t in (('Kaffee', a.kaffee), ('Dampf', a.dampf))]
    except (Messfehler, ValueError) as e:
        print('Keine Tabelle: %s' % e, file=sys.stderr)
        return 1
    for n, r25, b, rest in kurven:
        print(f'{n}: R25 = {r25} Ohm, B = {b} K', file=sys.stderr)
        for _, t, r, d in rest:
            print(f'  {t:6.1f} °C  {r:8.0f} Ohm  Abweichung {d:+.2f} K', file=sys.stderr)
    print(kopf(kurven, a.pullup, a.beleg), end='')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
