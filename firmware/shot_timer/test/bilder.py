#!/usr/bin/env python3
"""Rendert alle Anzeigen mit dem Kern, den auch der Chip bekommt, und vergleicht sie Punkt für Punkt mit dem abgestimmten Entwurf.
Aufruf: bilder.py <ausgabe.png>
Grau ist das Gehäuse mit der runden Öffnung (14,4 mm, aus dem Foto gemessen), schwarz das Glas. Dessen aktive Fläche von
21,74 x 10,86 mm ist angenommen: üblich für 0,96 Zoll, ein Datenblatt dieses Moduls fehlt."""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

import anzeige as k

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(k.HIER, '..', '..', '..', 'docs', 'plans', '2026-12-23-shot-timer-oled'))
import entwurf as e  # noqa: E402
import entwurf_live as v  # noqa: E402

F = 6
RADIUS = 14.4 / 2 / (21.74 / 128)
LEUCHT, GLAS, RAND, HAUS = (236, 244, 255), (9, 10, 13), (24, 25, 29), (96, 99, 104)


def malen(glas, f=F, radius=RADIUS):
    """Glas (8 x 128 Byte) hinter der Öffnung"""
    b, h = 128 * f, int(2 * radius * f) + 6 * f
    y0 = (h - 64 * f) // 2
    bild = Image.new('RGB', (b, h), RAND)
    d = ImageDraw.Draw(bild)
    d.rectangle((0, y0, b, y0 + 64 * f - 1), fill=GLAS)
    for y in range(64):
        for x in range(128):
            if glas[y // 8 * 128 + x] >> (y % 8) & 1:
                d.rectangle((x * f, y0 + y * f, x * f + f - 2, y0 + y * f + f - 2), fill=LEUCHT)
    maske = Image.new('L', (b, h), 0)
    r = radius * f
    ImageDraw.Draw(maske).ellipse((b / 2 - r, h / 2 - r, b / 2 + r, h / 2 + r), fill=255)
    aus = Image.new('RGB', (b, h), HAUS)
    aus.paste(bild, (0, 0), maske)
    rand = int(r) + 3 * f
    return aus.crop((b // 2 - rand, 0, b // 2 + rand, h))


P, F_, K, D = k.PUMPE, k.FUELLT, k.KAFFEE, k.DAMPF
# Name, Bild im Kern, Zeichnung im Entwurf (None: dort nicht gezeigt)
SZENEN = [
    ('Maschine an', (k.A_LOGO,), v.logo),
    ('Beide Kessel heizen', (k.A_ZUSTAND, k.W_HEIZT, K | D), v.zustand('Heizt', 'kaffee', 'dampf')),
    ('Nur Kaffee heizt', (k.A_ZUSTAND, k.W_HEIZT, K), v.zustand('Heizt', 'kaffee')),
    ('Nur Dampf heizt', (k.A_ZUSTAND, k.W_HEIZT, D), v.zustand('Heizt', 'dampf')),
    ('Nichts läuft', (k.A_BEREIT,), v.bohne),
    ('Kessel füllt', (k.A_ZUSTAND, k.W_FUELLT, F_), v.zustand('Füllt', 'fuellt')),
    ('Kessel füllt und heizt', (k.A_ZUSTAND, k.W_FUELLT, F_ | D), v.zustand('Füllt', 'fuellt', 'dampf')),
    ('Vorbrühen, Pumpe an', (k.A_ZUSTAND, k.W_VORBRUEHEN, P), v.zustand('Vorbrühen', 'pumpe')),
    ('Vorbrühen, Pause', (k.A_ZUSTAND, k.W_VORBRUEHEN, F_), v.zustand('Vorbrühen', 'fuellt')),
    ('Bezug', (k.A_BEZUG, 0, P | K, 27), v.zeit('27', ['pumpe', 'kaffee'])),
    ('Danach', (k.A_ENDE, 0, 0, 27), v.zeit('27')),
    ('Fehler', (k.A_FEHLER,), v.zustand('Fehler', 'fehler')),
    ('Füllt, beide heizen', (k.A_ZUSTAND, k.W_FUELLT, F_ | K | D), v.zustand('Füllt', 'fuellt', 'kaffee', 'dampf')),
    ('Bereit, Kaffee heizt nach', (k.A_BEREIT, 0, K), lambda d: (v.bohne(d, 24), v.zeile(d, ['kaffee']))),
    ('Bereit, beide heizen nach', (k.A_BEREIT, 0, K | D), lambda d: (v.bohne(d, 24), v.zeile(d, ['kaffee', 'dampf']))),
    ('Bezug, alles läuft', (k.A_BEZUG, 0, P | K | D, 8), None),
    ('Bezug ab 100 s', (k.A_BEZUG, 0, P | K, 134), None),
    ('Pumpe läuft', (k.A_ZUSTAND, k.W_PUMPE, P), v.zustand('Pumpe', 'pumpe')),
    ('Spülen', (k.A_ZUSTAND, k.W_SPUELT, P | K), v.zustand('Spült', 'pumpe', 'kaffee')),
    ('Entkalken', (k.A_ZUSTAND, k.W_ENTKALKT, P), v.zustand('Entkalkt', 'pumpe')),
    ('Update', (k.A_ZUSTAND, k.W_UPDATE, 0), lambda d: e.text(d, 'Update', 16, 32)),
    ('Leitung ab', (k.A_KEINE,), None),
]


def vergleich():
    schlecht = 0
    for name, bild, soll in SZENEN:
        if soll:
            b, ist = e.glas(soll), k.glas(k.zeichne(*bild))
            falsch = sum((ist[y // 8 * 128 + x] >> (y % 8) & 1) != bool(b.getpixel((x, y))) for y in range(64) for x in range(128))
            if falsch:
                print('  FEHLER: „%s“ weicht in %d Punkten vom Entwurf ab' % (name, falsch))
                schlecht += 1
    print('%d Bilder mit dem Entwurf verglichen, %d weichen ab' % (sum(s[2] is not None for s in SZENEN), schlecht))
    return schlecht


def bogen(datei, f=3, spalten=5):
    schrift = ImageFont.truetype('/System/Library/Fonts/Helvetica.ttc', 17)
    bilder = [(s[0], malen(k.glas(k.zeichne(*s[1])), f)) for s in SZENEN]
    b, h = bilder[0][1].size
    zeilen = -(-len(bilder) // spalten)
    aus = Image.new('RGB', (spalten * b, zeilen * (h + 30)), HAUS)
    d = ImageDraw.Draw(aus)
    for i, (name, bild) in enumerate(bilder):
        x, y = i % spalten * b, i // spalten * (h + 30)
        aus.paste(bild, (x, y))
        d.text((x + (b - d.textlength(name, font=schrift)) / 2, y + h + 3), name, font=schrift, fill=(255, 255, 255))
    aus.save(datei)


if __name__ == '__main__':
    bogen(sys.argv[1])
    sys.exit(bool(vergleich()))
