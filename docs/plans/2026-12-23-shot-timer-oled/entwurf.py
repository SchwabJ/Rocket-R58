#!/usr/bin/env python3
"""Anzeigeentwürfe für das OLED des Shot-Timers im echten Raster: 128 x 64 Punkte, an oder aus, hinter der runden Öffnung (14,4 mm).
Aufruf: entwurf.py <ausgabe.png>"""
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFont

HIER = os.path.dirname(os.path.abspath(__file__))
TTF = os.path.join(HIER, '../../../firmware/dwin/schriften/RobotoCondensed-Bold.ttf')
HELV = '/System/Library/Fonts/HelveticaNeue.ttc'
B, H, R = 128, 64, 14.4 / 2 / (21.74 / 128)      # Glas und Halbmesser der Öffnung in Punkten
F = 4                                            # Bildpunkte je OLED-Punkt
LEUCHT, GLAS, RAND, HAUS, KARTE = (236, 244, 255), (9, 10, 13), (22, 23, 27), (28, 28, 30), (99, 102, 107)


def text(d, s, grad, mitte_y, mitte_x=64):
    """Nach den sichtbaren Punkten zentriert, ohne Kantenglättung"""
    f = ImageFont.truetype(TTF, grad)
    x0, y0, x1, y1 = d.textbbox((0, 0), s, font=f)
    d.text((round(mitte_x - (x0 + x1) / 2), round(mitte_y - (y0 + y1) / 2)), s, font=f, fill=1)


def waerme(d, x, y):
    """Heizsymbol: drei Wellen, 23 x 13 Punkte"""
    for k in (-9, 0, 9):
        for i in range(13):
            u = x + k + round(1.7 * math.sin(i / 12 * 2 * math.pi))
            d.line((u - 1, y - 6 + i, u + 1, y - 6 + i), fill=1)


def boegen(d, anteil):
    """Bögen links und rechts am Rand der Öffnung, füllen sich von unten. Punkte = noch offen"""
    r, w = 38.0, 50
    for s in (-1, 1):
        for i in range(-w * 4, w * 4 + 1):
            a = math.radians(i / 4)
            voll = (i / 4 + w) / (2 * w) >= 1 - anteil
            if not voll and i % 28:
                continue
            for q in (0, 1, 2, 3) if voll else (1, 2):
                d.point((round(63.5 + s * (r - q) * math.cos(a)), round(31.5 + (r - q) * math.sin(a))), fill=1)


def glas(malen):
    b = Image.new('1', (B, H), 0)
    d = ImageDraw.Draw(b)
    d.fontmode = '1'
    malen(d)
    return b


def fassung(b):
    """Glas hinter der Öffnung, vierfach überabgetastet nur für den Rand des Gehäuses"""
    g = int(2 * R * F) + 2 * F
    bild = Image.new('RGB', (g, g), RAND)
    d = ImageDraw.Draw(bild)
    x0, y0 = g / 2 - B * F / 2, g / 2 - H * F / 2
    d.rectangle((0, y0, g, y0 + H * F - 1), fill=GLAS)
    for y in range(H):
        for x in range(B):
            if b.getpixel((x, y)):
                d.rectangle((x0 + x * F, y0 + y * F, x0 + x * F + F - 2, y0 + y * F + F - 2), fill=LEUCHT)
    m = Image.new('L', (g * 4, g * 4), 0)
    ImageDraw.Draw(m).ellipse((4 * F, 4 * F, 4 * (g - F), 4 * (g - F)), fill=255)
    return bild, m.resize((g, g), Image.LANCZOS)


SPALTEN = ['Heizt auf', 'Bereit', 'Bezug läuft', 'Bezug läuft', 'Danach']


def wort(z, w):
    return lambda d: (text(d, z, 42 if '°' in z else 51, 23), text(d, w, 15, 54))


def ohne(z, heizt=False):
    def m(d):
        if '°' in z:
            text(d, z, 46, 25 if heizt else 32)
        else:
            text(d, z, 66, 32)
        if heizt:
            waerme(d, 64, 54)
    return m


def bogen(z, anteil):
    return lambda d: (text(d, z, 40 if '°' in z else 54, 32), boegen(d, anteil) if anteil is not None else None)


REIHEN = [
    ('A', 'Zahl und Wort', [wort('61°', 'Heizt'), wort('92°', 'Bereit'), wort('7', 'Sek.'), wort('27', 'Sek.'), wort('27', 'Fertig')]),
    ('B', 'Nur Zahl, Heizsymbol', [ohne('61°', True), ohne('92°'), ohne('7'), ohne('27'), ohne('27')]),
    ('C', 'Zahl und Füllbogen', [bogen('61°', .6), bogen('92°', None), bogen('7', .25), bogen('27', .95), bogen('27', None)]),
]


def blatt(datei):
    g = int(2 * R * F) + 2 * F
    links, ab, oben = 60, 36, 90
    reihe = g + 96
    aus = Image.new('RGB', (2 * links + 5 * g + 4 * ab, oben + 3 * reihe + 10), HAUS)
    d = ImageDraw.Draw(aus)
    kopf, klein = ImageFont.truetype(HELV, 44, index=1), ImageFont.truetype(HELV, 30)
    for i, s in enumerate(SPALTEN):
        x = links + i * (g + ab)
        d.text((x + (g - d.textlength(s, font=klein)) / 2, 34), s, font=klein, fill=(170, 170, 176))
    for z, (kurz, name, bilder) in enumerate(REIHEN):
        y = oben + z * reihe
        d.text((links, y), kurz, font=kopf, fill=(255, 214, 10))
        d.text((links + 50, y + 11), name, font=klein, fill=(255, 255, 255))
        for i, m in enumerate(bilder):
            b, maske = fassung(glas(m))
            aus.paste(b, (links + i * (g + ab), y + 66), maske)
            x = links + i * (g + ab)
            d.ellipse((x + 2, y + 68, x + g - 3, y + 66 + g - 3), outline=KARTE, width=3)
    aus.save(datei)


if __name__ == '__main__':
    blatt(sys.argv[1])
