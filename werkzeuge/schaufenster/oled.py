#!/usr/bin/env python3
"""Übersicht des kleinen Displays (docs/readme/2026/oled_kontaktbogen.png) und das Rund „Vorbrühen“ für die Startseite.
Gezeichnet mit dem Kern, der auch auf dem Chip läuft: erst make -C firmware/shot_timer bilder, dann python3 werkzeuge/schaufenster/oled.py"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

sys.dont_write_bytecode = True
REPO = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
os.environ.setdefault('ST_BAU', os.path.join(REPO, 'firmware/shot_timer/bau'))
sys.path.insert(0, os.path.join(REPO, 'firmware/shot_timer/test'))
import anzeige as k  # noqa: E402
import bilder  # noqa: E402

ZIEL = os.path.join(REPO, 'docs/readme/2026')
GRUND, RING, TEXT = (15, 12, 10), (92, 74, 60), (203, 190, 172)
NAMEN = {'Nichts läuft': 'Bereit', 'Kessel füllt und heizt': 'Füllt und heizt', 'Bereit, Kaffee heizt nach': 'Bereit, Kaffee heizt',
         'Bereit, beide heizen nach': 'Bereit, beide heizen', 'Leitung ab': 'Leitung getrennt', 'Vorwärmen, Rest unbekannt': 'Vorwärmen, ohne Restzeit'}
SPALTEN, B, H, D = 5, 296, 348, 256


def rund(szene, d, ring=4):
    """Eine Anzeige als Scheibe mit Durchmesser d, außen durchsichtig"""
    f = 6
    glas = bilder.malen(k.glas(k.zeichne(*szene)), f)
    r, m = bilder.RADIUS * f, (glas.width // 2, glas.height // 2)
    bild = glas.crop((int(m[0] - r), int(m[1] - r), int(m[0] + r), int(m[1] + r))).resize((d * 2, d * 2), Image.LANCZOS).convert('RGBA')
    maske = Image.new('L', bild.size, 0)
    ImageDraw.Draw(maske).ellipse((2, 2, d * 2 - 3, d * 2 - 3), fill=255)
    bild.putalpha(maske)
    ImageDraw.Draw(bild).ellipse((2, 2, d * 2 - 3, d * 2 - 3), outline=RING, width=ring * 2)
    return bild.resize((d, d), Image.LANCZOS)


szenen = {n: s for n, s, _ in bilder.SZENEN if n != 'Vorwärmen, längste Zeit'}
zeilen = -(-len(szenen) // SPALTEN)
bogen = Image.new('RGB', (SPALTEN * B + 56, zeilen * H + 46), GRUND)
d = ImageDraw.Draw(bogen)
schrift = ImageFont.truetype('/System/Library/Fonts/SFNS.ttf', 20)
for i, (n, s) in enumerate(szenen.items()):
    x, y = 48 + i % SPALTEN * B, 48 + i // SPALTEN * H
    r = rund(s, D)
    bogen.paste(r, (x, y), r)
    d.text((x + D // 2, y + D + 30), NAMEN.get(n, n), font=schrift, fill=TEXT, anchor='mm')
bogen.save(os.path.join(ZIEL, 'oled_kontaktbogen.png'), optimize=True)
rund(szenen['Vorbrühen, Pumpe an'], 420).save(os.path.join(ZIEL, 'oled_vorbruehen.png'), optimize=True)
print(len(szenen), 'Anzeigen')
