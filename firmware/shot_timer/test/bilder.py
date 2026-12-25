#!/usr/bin/env python3
"""Rendert alle Anzeigen mit dem Kern, den auch der Chip bekommt, und vergleicht sie Punkt für Punkt mit dem abgestimmten Entwurf.
Dazu alle Wörter in fünf Sprachen (<ausgabe>_sprachen.png). Aufruf: bilder.py <ausgabe.png>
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
sys.path.insert(0, os.path.join(k.HIER, '..', 'werkzeuge'))
import schrift  # noqa: E402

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
    ('Bezug mit Waage', (k.A_BEZUG, 0, P | K, 24, 0, 0, 0, k.DEUTSCH, 26), None),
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
    ('Vorwärmen', (k.A_VORWAERMEN, k.W_VORWAERMEN, 0, 338), v.vorwaermen('Vorwärmen', '5:38')),
    ('Vorwärmen, kurz vor Ende', (k.A_VORWAERMEN, k.W_VORWAERMEN, 0, 7), v.vorwaermen('Vorwärmen', '0:07')),
    ('Vorwärmen, längste Zeit', (k.A_VORWAERMEN, k.W_VORWAERMEN, 0, 3600), v.vorwaermen('Vorwärmen', '60:00')),
    ('Vorwärmen, Rest unbekannt', (k.A_VORWAERMEN, k.W_VORWAERMEN, 0, k.OHNE_REST), v.vorwaermen('Vorwärmen')),
]


def in_der_oeffnung():
    """Jedes Wort in jeder Sprache steht ganz in der runden Öffnung, auch wenn das Bild um einen Punkt wandert"""
    schlecht = n = 0
    for nr, (kurz, worte) in zip(k.SPRACHEN, schrift.WORTE.items()):
        for w, wort in enumerate(worte):
            for laeuft in (0, P):
                if w == k.W_VORWAERMEN and laeuft:
                    continue
                if w in (k.W_KEINE, k.W_DATEN) or (w in (k.W_FEHLER, k.W_UPDATE) and laeuft):
                    continue
                arten = [(k.A_FEHLER,) if w == k.W_FEHLER else (k.A_ZUSTAND, w, laeuft)]
                if w == k.W_VORWAERMEN:
                    arten = [(k.A_VORWAERMEN, w, 0, s) for s in (0, 338, 600, 3600, k.OHNE_REST)]
                bilder = [k.glas(k.zeichne(*art, sprache=nr, dx=dx, dy=dy)) for art in arten for dx, dy in ((0, 0), (1, 1), (-1, 1), (1, -1), (-1, -1))]
                n += 1
                if any(g[y // 8 * 128 + x] >> (y % 8) & 1 and (abs(x - 63.5) + .5) ** 2 + (abs(y - 31.5) + .5) ** 2 > RADIUS ** 2
                       for g in bilder for y in range(64) for x in range(128)):
                    print('  FEHLER: „%s“ (%s) ragt aus der Öffnung' % (wort, kurz))
                    schlecht += 1
        n += 1
        g = k.glas(k.zeichne(k.A_KEINE, sprache=nr))
        if any(g[y // 8 * 128 + x] >> (y % 8) & 1 and (x - 63.5) ** 2 + (y - 31.5) ** 2 > RADIUS ** 2 for y in range(64) for x in range(128)):
            print('  FEHLER: Keine Daten (%s) ragt aus der Öffnung' % kurz)
            schlecht += 1
    print('%d Wörter in %d Sprachen in der Öffnung geprüft, %d ragen heraus' % (n, len(k.SPRACHEN), schlecht))
    return schlecht


def sprachbogen(datei, f=3):
    schrift_ = ImageFont.truetype('/System/Library/Fonts/Helvetica.ttc', 17)
    symbol = {k.W_HEIZT: K | D, k.W_FUELLT: F_, k.W_UPDATE: 0, k.W_SPUELT: P | K}
    spalten = [(k.A_FEHLER,) if w == k.W_FEHLER else (k.A_ZUSTAND, w, symbol.get(w, P)) for w in range(11) if w not in (k.W_KEINE, k.W_DATEN)] + [(k.A_KEINE,), (k.A_VORWAERMEN, k.W_VORWAERMEN, 0, 338)]
    reihen = [[malen(k.glas(k.zeichne(*s, sprache=nr)), f) for s in spalten] for nr in k.SPRACHEN]
    b, h = reihen[0][0].size
    aus = Image.new('RGB', (30 + len(spalten) * b, len(reihen) * h), HAUS)
    d = ImageDraw.Draw(aus)
    for y, (kurz, reihe) in enumerate(zip(schrift.WORTE, reihen)):
        d.text((6, y * h + h // 2 - 9), kurz, font=schrift_, fill=(255, 255, 255))
        for x, bild in enumerate(reihe):
            aus.paste(bild, (30 + x * b, y * h))
    aus.save(datei)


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
    schrift_ = ImageFont.truetype('/System/Library/Fonts/Helvetica.ttc', 17)
    bilder = [(s[0], malen(k.glas(k.zeichne(*s[1])), f)) for s in SZENEN]
    b, h = bilder[0][1].size
    zeilen = -(-len(bilder) // spalten)
    aus = Image.new('RGB', (spalten * b, zeilen * (h + 30)), HAUS)
    d = ImageDraw.Draw(aus)
    for i, (name, bild) in enumerate(bilder):
        x, y = i % spalten * b, i // spalten * (h + 30)
        aus.paste(bild, (x, y))
        d.text((x + (b - d.textlength(name, font=schrift_)) / 2, y + h + 3), name, font=schrift_, fill=(255, 255, 255))
    aus.save(datei)


if __name__ == '__main__':
    bogen(sys.argv[1])
    sprachbogen(sys.argv[1].replace('.png', '_sprachen.png'))
    sys.exit(bool(vergleich()) | bool(in_der_oeffnung()))
