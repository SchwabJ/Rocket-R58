#!/usr/bin/env python3
"""Zustandsanzeige: Startlogo (Tasse aus dem Standby-Bild des Hauptdisplays), was gerade läuft, und die Zeit beim Bezug. Keine Messwerte.
Aufruf: entwurf_live.py <ausgabe.png>"""
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFont

import entwurf as e

sys.path.insert(0, os.path.join(e.HIER, '../../../firmware/dwin'))
import symbole  # noqa: E402

KLEIN = {
    'kaffee': ['..##..##......', '...##..##.....', '..##..##......', '..............', '###########...', '#############.', '###########.##',
               '###########.##', '#############.', '.#########....', '..............', '############..'],
    'pumpe': ['....#####....', '..##.....##..', '.#..#......#.', '.#..###....#.', '#...#####...#', '#...#######.#', '#...#####...#',
              '.#..###....#.', '.#..#......#.', '..##.....##..', '....#####....'],
    'dampf': ['.##...##...##.', '..##...##...##', '..##...##...##', '..##...##...##', '.##...##...##.', '##...##...##..',
              '##...##...##..', '##...##...##..', '.##...##...##.', '..##...##...##', '..##...##...##', '.##...##...##.'],
}


def zeile(d, namen, mitte_y=55):
    """Kleine Symbole unter der Zeit"""
    x = 64 - (sum(len(KLEIN[n][0]) for n in namen) + 5 * (len(namen) - 1)) // 2
    for n in namen:
        k = KLEIN[n]
        for j, z in enumerate(k):
            for i, p in enumerate(z):
                if p == '#':
                    d.point((x + i, mitte_y - len(k) // 2 + j), fill=1)
        x += len(k[0]) + 5


def welle(d, x, oben, unten, ausschlag, dick=2):
    for y in range(oben, unten + 1):
        u = x + round(ausschlag * math.sin((y - oben) / (unten - oben) * 2 * math.pi))
        d.line((u, y, u + dick - 1, y), fill=1)


def logo(d):
    symbole.zeichnen(d, 'tasse', 38, 7, 60, 1, 1.4)
    for x, o in ((50, 7), (60, 2), (70, 9)):
        welle(d, x, o, 24, 2.4)


def bohne(d, mitte_y=32):
    """„Bereit“ als Kaffeebohne statt als Wort (Vorschlag C)"""
    f, m = 8, 32 * 8                       # achtfach gezeichnet, dann auf die Punkte des Glases gerechnet
    b = Image.new('L', (2 * m, 2 * m), 0)
    q = ImageDraw.Draw(b)
    q.ellipse((m - 14 * f, m - 21 * f, m + 14 * f, m + 21 * f), fill=255)
    q.line([(m + math.sin(t / 20 * math.pi) * 4.2 * f, m + (t * 1.1 - 22) * f) for t in range(41)], fill=0, width=26, joint='curve')
    b = b.rotate(-32, resample=Image.BICUBIC).resize((64, 64), Image.LANCZOS).point(lambda w: 255 if w > 127 else 0).convert('1')
    d.bitmap((32, mitte_y - 32), b, fill=1)


def gross(d, name, x, g):
    """Ein Symbol mit Mitte x, Kantenlänge g, senkrecht auf y = 23"""
    s = 3 if g > 30 else 2
    if name == 'dampf':
        for k in (-1, 0, 1):
            welle(d, round(x + k * g * .32 - s / 2), round(23 - g * .39), round(23 + g * .39), g * .075, s + (g > 30))
    elif name == 'pumpe':
        r = g * .45
        d.ellipse((x - r, 23 - r, x + r, 23 + r), outline=1, width=s)
        d.polygon(((x - r * .36, 23 - r * .52), (x - r * .36, 23 + r * .52), (x + r * .6, 23)), fill=1)
    else:
        pfad, my = {'kaffee': ('cup', 10.8), 'fuellt': ('tropfen', 11.8), 'fehler': ('warn', 11.8)}[name]
        mx = 12 if name != 'kaffee' else 12.0
        m = g * 1.12 / 24
        symbole.zeichnen(d, pfad, x - mx * m, 23 - my * m, g * 1.12, 1, 24 * s / (g * 1.12))


# Schriftgrad und Höhe der Wörter, die in Grad 16 auf Höhe 54 nicht in die runde Öffnung passen
WORT_LAGE = {'Vorbrühen': (15, 53)}


def zustand(wort, *namen):
    def m(d):
        g = {1: 40, 2: 29, 3: 23}[len(namen)]
        ab = g + (4 if len(namen) == 2 else 2)
        for i, n in enumerate(namen):
            gross(d, n, 64 + (i - (len(namen) - 1) / 2) * ab, g)
        e.text(d, wort, *WORT_LAGE.get(wort, (16, 54)))
    return m


def zeit(z, namen=()):
    return lambda d: (e.text(d, z, 56 if namen else 66, 24 if namen else 32), zeile(d, namen))


REIHEN = [
    [('Maschine an', logo), ('Beide Kessel heizen', zustand('Heizt', 'kaffee', 'dampf')), ('Nur Kaffee heizt', zustand('Heizt', 'kaffee')),
     ('Nur Dampf heizt', zustand('Heizt', 'dampf')), ('Nichts läuft', bohne)],
    [('Kessel füllt', zustand('Füllt', 'fuellt')), ('Kessel füllt und heizt', zustand('Füllt', 'fuellt', 'dampf')), ('Bezug', zeit('27', ['pumpe', 'kaffee'])),
     ('Danach', zeit('27')), ('Fehler', zustand('Fehler', 'fehler'))],
]


def blatt(datei):
    g = int(2 * e.R * e.F) + 2 * e.F
    links, ab, oben, reihe = 60, 36, 40, g + 90
    aus = Image.new('RGB', (2 * links + 5 * g + 4 * ab, oben + len(REIHEN) * reihe), e.HAUS)
    d = ImageDraw.Draw(aus)
    fuss = ImageFont.truetype(e.HELV, 30)
    for z, bilder in enumerate(REIHEN):
        y = oben + z * reihe
        for i, (titel, m) in enumerate(bilder):
            bild, maske = e.fassung(e.glas(m))
            x = links + i * (g + ab)
            aus.paste(bild, (x, y), maske)
            d.ellipse((x + 2, y + 2, x + g - 3, y + g - 3), outline=e.KARTE, width=3)
            d.text((x + (g - d.textlength(titel, font=fuss)) / 2, y + g + 12), titel, font=fuss, fill=(200, 200, 205))
    aus.save(datei)


if __name__ == '__main__':
    blatt(sys.argv[1])
