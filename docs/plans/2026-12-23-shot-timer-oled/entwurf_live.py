#!/usr/bin/env python3
"""Zustandsanzeige: Startlogo (Tasse vom Startbild des Hauptdisplays), was gerade läuft, und die Zeit beim Bezug. Keine Messwerte.
Aufruf: entwurf_live.py <ausgabe.png>"""
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFont

import entwurf as e

sys.path.insert(0, os.path.join(e.HIER, '../../../firmware/dwin'))
import symbole  # noqa: E402

TASSE = 'cup'   # Tasse mit zwei kurzen Strichen: Startlogo, „Heizt“ und das Startbild des Hauptdisplays (protokoll/dwin_rocket.yaml)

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
    """Die Tasse groß: ein Raster-Schritt des Symbols ist 3,5 Punkte, der Strich 6 Punkte (1,7 Schritte, so kräftig wie auf dem großen
    Display). Achtfach gezeichnet und auf die Punkte des Glases gerechnet, sonst franst der Rand aus. Die Lage legt die geraden Kanten
    auf ganze Punkte"""
    f, m, strich = 8, 3.5, 6
    b = Image.new('L', (e.B * f, e.H * f), 0)
    symbole.zeichnen(ImageDraw.Draw(b), TASSE, 22 * f, -5.5 * f, 24 * m * f, 255, strich / m)
    d.bitmap((0, 0), b.resize((e.B, e.H), Image.LANCZOS).point(lambda w: 255 if w > 127 else 0).convert('1'), fill=1)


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
        pfad, my = {'kaffee': (TASSE, 10.8), 'fuellt': ('tropfen', 11.8), 'fehler': ('warn', 11.8)}[name]
        mx = 12 if name != 'kaffee' else 12.0
        m = g * 1.12 / 24
        symbole.zeichnen(d, pfad, x - mx * m, 23 - my * m, g * 1.12, 1, 24 * s / (g * 1.12))


# Schriftgrad und Höhe der Wörter, die in Grad 16 auf Höhe 54 nicht in die runde Öffnung passen
WORT_LAGE = {'Vorbrühen': (15, 53), 'Vorwärmen': (14, 52)}


def zustand(wort, *namen):
    def m(d):
        g = {1: 40, 2: 29, 3: 23}[len(namen)]
        ab = g + (4 if len(namen) == 2 else 2)
        for i, n in enumerate(namen):
            gross(d, n, 64 + (i - (len(namen) - 1) / 2) * ab, g)
        e.text(d, wort, *WORT_LAGE.get(wort, (16, 54)))
    return m


def stoppuhr(d, tiefer=0):
    """Vorwärmen: dieselbe Stoppuhr wie am großen Display neben der Durchwärmzeit"""
    m = 23 / 24
    symbole.zeichnen(d, 'stoppuhr', 64 - 12 * m, 11 + tiefer - 12 * m, 23, 1, 2 / m)


def doppelpunkt(d, x, mal=1):
    """mal = 2: in der Größe, in der er im Chip liegt (wie die Ziffern doppelt so groß und um 20 Punkte höher)"""
    for y in (27, 35) if mal == 1 else (14, 30):
        d.rectangle((x + mal, y, x + 4 * mal - 1, y + 3 * mal - 1), fill=1)


def restzeit(d, z):
    """M:SS aus den Ziffern der laufenden Zeit, halb so groß: Je vier Punkte werden einer"""
    f = ImageFont.truetype(e.TTF, 56)
    x0, y0, x1, y1 = d.textbbox((0, 0), '27', font=f)
    oben = round(24 - (y0 + y1) / 2)
    x = 64 - (14 * (len(z) - 1) + 6) // 2
    for c in z:
        if c == ':':
            doppelpunkt(d, x)
            x += 6
            continue
        b = e.glas(lambda q: q.text((64, oben), c, font=f, fill=1))
        for v in range(e.H):
            for u in range(e.B):
                if b.getpixel((u, v)):
                    d.point((x + (u - 64) // 2, v // 2 + 20), fill=1)
        x += 14


# „Vorwärmen“ wäre so breit wie das Glas hoch ist (es sitzt gedreht) und verlöre beim Wandern eine Spalte: zwei Zeichen einen Punkt enger
ENGER = {(14, 'ä'): 1, (14, 'm'): 1}


def breite(c, grad):
    """Vorschub eines Zeichens"""
    return round(ImageFont.truetype(e.TTF, grad).getlength(c)) - ENGER.get((grad, c), 0)


def enger(wort, grad):
    return sum(ENGER.get((grad, c), 0) for c in wort)


def eng(d, wort, grad, mitte_y):
    """Wie e.text, Zeichen für Zeichen mit dem Vorschub oben"""
    f = ImageFont.truetype(e.TTF, grad)
    x0, y0, x1, y1 = d.textbbox((0, 0), wort, font=f)
    x, y = round(64 - (x0 + x1) / 2) + enger(wort, grad) // 2, round(mitte_y - (y0 + y1) / 2)
    for c in wort:
        d.text((x, y), c, font=f, fill=1)
        x += breite(c, grad)


def vorwaermen(wort, z=None):
    def m(d):
        stoppuhr(d, 0 if z else 12)
        if z:
            restzeit(d, z)
        eng(d, wort, *WORT_LAGE.get(wort, (16, 54)))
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
