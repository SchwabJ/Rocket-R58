#!/usr/bin/env python3
"""Zeichnet die Messbilder auf eine gezeichnete OLED-Platine (kein Foto im Repo). Aufruf: messbild.py <ordner>"""
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFont

HIER = os.path.dirname(os.path.abspath(__file__))
FETT, NORMAL = ('/System/Library/Fonts/HelveticaNeue.ttc', 1), ('/System/Library/Fonts/HelveticaNeue.ttc', 0)
A, B, C, W = (255, 214, 10), (255, 69, 58), (100, 210, 255), (255, 255, 255)
DUNKEL, GRAU = (28, 28, 30), (174, 174, 178)
# Punkte in den Koordinaten der gezeichneten Platine (2016 × 1512)
LOCH = {1: (680, 1472), 2: (813, 1472), 3: (946, 1472), 4: (1080, 1472)}
PIN32, RESET, R2_STECKER = (1228, 1095), (1186, 1335), (366, 832)
STECKER_UNTEN = (131, 1112)      # weißer Stecker, Pin neben CF1
ADERN = [('rot', (255, 69, 58)), ('blau', (64, 156, 255)), (None, (72, 72, 74)), ('schwarz', (10, 10, 12))]


def schrift(art, g):
    return ImageFont.truetype(art[0], g, index=art[1])


def platine():
    """Schematische OLED-Platine von der Bauteilseite: Lage und Zahl der Stifte stimmen, Maße nur ungefähr"""
    platte, druck, zinn, teil = (30, 86, 132), (232, 241, 248), (196, 201, 206), (40, 40, 44)
    bild = Image.new('RGB', (2016, 1512), (233, 228, 218))
    d = ImageDraw.Draw(bild)
    d.rounded_rectangle((-20, 205, 1950, 1530), 14, fill=platte)
    for x, y in ((166, 335), (455, 292), (1520, 272), (1808, 298), (165, 1465), (470, 1465), (1545, 1465), (1850, 1440)):
        d.ellipse((x - 62, y - 62, x + 62, y + 62), fill=(233, 228, 218), outline=druck, width=8)
    for kasten, locher, y in (((722, 206, 1245, 345), (790, 918, 1048, 1180), 268), ((612, 1408, 1150, 1540), tuple(LOCH[n][0] for n in LOCH), 1472)):
        d.rectangle(kasten, outline=druck, width=7)
        for x in locher:
            d.ellipse((x - 42, y - 42, x + 42, y + 42), fill=zinn)
            d.ellipse((x - 22, y - 22, x + 22, y + 22), fill=(30, 30, 32))
    d.text((1325, 272), 'CN1', font=schrift(FETT, 64), fill=druck, anchor='mm')
    d.text((585, 1472), '1', font=schrift(FETT, 64), fill=druck, anchor='mm')
    for i in range(8):
        x, y = 930 + i * 41, 702 + i * 41
        for r in ((x - 13, 575, x + 13, 670), (x - 13, 1020, x + 13, 1112), (805, y - 13, 907, y + 13), (1260, y - 13, 1350, y + 13)):
            d.rectangle(r, fill=zinn)
    d.rounded_rectangle((905, 668, 1262, 1022), 20, fill=teil)
    for name, (x0, y0, x1, y1), tx, ty in (('R4', (325, 652, 528, 768), 590, 710), ('R2', (325, 782, 528, 897), 590, 838),
                                           ('R5', (325, 910, 528, 1027), 590, 968), ('CF1', (325, 1040, 528, 1160), 622, 1100),
                                           ('C1', (1140, 1137, 1348, 1255), 1070, 1196), ('R1', (1145, 1265, 1352, 1388), 1075, 1326),
                                           ('CF2', (1420, 745, 1545, 950), 1482, 1005), ('JP1', (1625, 565, 1890, 712), 1758, 530),
                                           ('JP2', (1635, 842, 1900, 995), 1768, 1042)):
        d.rectangle((x0, y0, x1, y1), outline=druck, width=7)
        d.rounded_rectangle((x0 + 20, y0 + 22, x1 - 20, y1 - 22), 8, fill=zinn)
        hoch = y1 - y0 > x1 - x0
        d.rectangle((x0 + 24, y0 + 60, x1 - 24, y1 - 60) if hoch else (x0 + 55, y0 + 24, x1 - 55, y1 - 24), fill=(150, 120, 90))
        d.text((tx, ty), name, font=schrift(FETT, 56), fill=druck, anchor='mm')
    d.rounded_rectangle((-30, 540, 305, 1255), 18, fill=(236, 232, 214))
    for y in (697, 832, 971, 1112):
        d.rectangle((95, y - 18, 175, y + 18), fill=zinn)
    return bild


def spitze(d, p, name, farbe, zu, r=26):
    """Kreis um den Punkt und Schild mit Linie dahin"""
    d.ellipse((p[0] - r, p[1] - r, p[0] + r, p[1] + r), outline=(0, 0, 0), width=11)
    d.ellipse((p[0] - r + 2, p[1] - r + 2, p[0] + r - 2, p[1] + r - 2), outline=farbe, width=7)
    n = ((zu[0] - p[0]) ** 2 + (zu[1] - p[1]) ** 2) ** .5
    ab = (p[0] + (zu[0] - p[0]) * r / n, p[1] + (zu[1] - p[1]) * r / n)
    d.line((*ab, *zu), fill=(0, 0, 0), width=14)
    d.line((*ab, *zu), fill=farbe, width=8)
    d.ellipse((zu[0] - 40, zu[1] - 40, zu[0] + 40, zu[1] + 40), fill=farbe, outline=(0, 0, 0), width=4)
    f = schrift(FETT, 52)
    d.text(zu, name, font=f, fill=(0, 0, 0), anchor='mm')


def stecker(d, x, y, ader):
    """Freies Ende des Kabels, das sonst in CN9 steckt; angetippt wird das Metall der genannten Ader"""
    d.text((x, y + 400), 'Freies Kabelende,', font=schrift(NORMAL, 38), fill=GRAU)
    d.text((x, y + 446), 'steckte an der Hauptplatine in CN9', font=schrift(NORMAL, 34), fill=GRAU)
    d.rounded_rectangle((x, y, x + 520, y + 150), 16, fill=(236, 234, 226))
    ziel = None
    for i, (name, farbe) in enumerate(ADERN):
        m = x + 80 + i * 120
        d.rounded_rectangle((m - 26, y + 40, m + 26, y + 110), 6, fill=(120, 120, 124) if name else (200, 198, 190))
        if name:
            d.line((m, y + 150, m, y + 300), fill=(90, 90, 94), width=34)
            d.line((m, y + 150, m, y + 300), fill=farbe, width=26)
            d.text((m, y + 330), name, font=schrift(FETT if name == ader else NORMAL, 38), fill=W if name == ader else GRAU, anchor='mm')
        if name == ader:
            ziel = (m, y + 75)
    return ziel


def bild(datei, titel, antwort, punkt_a, zu_a, punkt_b=None, zu_b=None, ader=None, punkt_c=None, zu_c=None, ausschnitt=(300, 560, 1500, 1512)):
    foto = platine().crop(ausschnitt)
    b, h, kopf, fuss = foto.width, foto.height, 170, 130
    rechts = 660 if ader else 0
    aus = Image.new('RGB', (b + rechts, h + kopf + fuss), DUNKEL)
    aus.paste(foto, (0, kopf))
    d = ImageDraw.Draw(aus)
    t = lambda p: (p[0] - ausschnitt[0], p[1] - ausschnitt[1] + kopf)
    d.text((40, 38), titel, font=schrift(FETT, 56), fill=W)
    d.text((40, 108), 'Display ganz abgesteckt, Messgerät auf Piepser', font=schrift(NORMAL, 38), fill=GRAU)
    spitze(d, t(punkt_a), 'A', A, t(zu_a))
    if ader:
        z = stecker(d, b + 70, kopf + 330, ader)
        spitze(d, z, 'B', B, (z[0], kopf + 170), 34)
    else:
        spitze(d, t(punkt_b), 'B', B, t(zu_b))
    if punkt_c:
        spitze(d, t(punkt_c), 'C', C, t(zu_c))
    d.text((40, h + kopf + 65), antwort, font=schrift(FETT, 44), fill=W, anchor='lm')
    aus.save(datei, quality=90)


def loecher(datei, ausschnitt=(560, 860, 1460, 1512)):
    """B bleibt am Chip, A geht der Reihe nach in alle vier Löcher"""
    foto = platine().crop(ausschnitt)
    f, kopf, fuss = 4 / 3, 170, 170
    foto = foto.resize((round(foto.width * f), round(foto.height * f)), Image.LANCZOS)
    aus = Image.new('RGB', (foto.width, foto.height + kopf + fuss), DUNKEL)
    aus.paste(foto, (0, kopf))
    d = ImageDraw.Draw(aus)
    t = lambda p: ((p[0] - ausschnitt[0]) * f, (p[1] - ausschnitt[1]) * f + kopf)
    d.text((40, 38), 'Welches Loch gehört zum Programmierpin?', font=schrift(FETT, 52), fill=W)
    d.text((40, 108), 'Display ganz abgesteckt, Messgerät auf Piepser', font=schrift(NORMAL, 38), fill=GRAU)
    for n, p in LOCH.items():
        spitze(d, t(p), str(n), A, t((p[0] - 40, 1350)), 34)
    spitze(d, t((1228, 1106)), 'B', B, t((1400, 1040)), 24)
    d.text((40, aus.height - 115), 'Eine Spitze bleibt auf B, unten am Lötfuß.', font=schrift(FETT, 42), fill=W, anchor='lm')
    d.text((40, aus.height - 55), 'Die andere nacheinander in 1, 2, 3, 4. Wo piept es?', font=schrift(FETT, 42), fill=W, anchor='lm')
    aus.save(datei, quality=90)


def anschluss(datei):
    """ESP32-C3 SuperMini an CN3. Lage der Stifte nach fotos/esp32c3_prototyp.jpg, USB unten"""
    foto = platine().crop((560, 1130, 1200, 1512)).resize((960, 573), Image.LANCZOS)
    aus = Image.new('RGB', (1840, 1240), DUNKEL)
    d = ImageDraw.Draw(aus)
    d.text((50, 36), 'Super Mini an CN3', font=schrift(FETT, 60), fill=W)
    d.text((50, 112), 'Kabel zur Maschine ab, Brücke 10–G beim Einstecken dran', font=schrift(NORMAL, 40), fill=GRAU)
    aus.paste(foto, (50, 540))
    lx, rx, oben, schritt = 1290, 1690, 300, 92
    d.rounded_rectangle((lx - 50, oben - 75, rx + 50, oben + 7 * schritt + 90), 26, fill=(12, 12, 14), outline=(90, 90, 94), width=4)
    d.rounded_rectangle((1395, oben + 7 * schritt - 20, 1585, oben + 7 * schritt + 135), 14, fill=(168, 168, 172))
    d.text((1490, oben + 7 * schritt + 58), 'USB', font=schrift(FETT, 40), fill=(20, 20, 22), anchor='mm')
    d.text((1480, oben - 45), 'Super Mini', font=schrift(FETT, 38), fill=GRAU, anchor='mm')
    ort = {}
    for x, namen, seite in ((lx, ['0', '1', '2', '3', '4', '3.3', 'G', '5V'], 1), (rx, ['21', '20', '10', '9', '8', '7', '6', '5'], -1)):
        for i, n in enumerate(namen):
            y = oben + i * schritt
            ort[n] = (x, y)
            d.ellipse((x - 22, y - 22, x + 22, y + 22), fill=(212, 175, 90))
            d.ellipse((x - 10, y - 10, x + 10, y + 10), fill=(12, 12, 14))
            d.text((x + seite * 42, y), n, font=schrift(FETT if n in ('3.3', '10', 'G') else NORMAL, 40), fill=W if n in ('3.3', '10', 'G') else GRAU,
                   anchor='lm' if seite > 0 else 'rm')
    t = lambda p: (50 + (p[0] - 560) * 1.5, 540 + (p[1] - 1130) * 1.5)
    gelb, grau, rot = (255, 214, 10), (200, 200, 206), (255, 69, 58)
    for loch, stift, farbe, weg in ((1, '10', gelb, [(None, 215), (1800, 215), (1800, None)]), (2, 'G', grau, [(None, 470), (1130, 470), (1130, None)]),
                                    (4, '3.3', rot, [(None, 380), (1190, 380), (1190, None)])):
        a, b = t(LOCH[loch]), ort[stift]
        punkte = [a] + [(a[0] if x is None else x, b[1] if y is None else y) for x, y in weg] + [b]
        d.line(punkte, fill=(0, 0, 0), width=20, joint='curve')
        d.line(punkte, fill=farbe, width=12, joint='curve')
        for p in (a, b):
            d.ellipse((p[0] - 17, p[1] - 17, p[0] + 17, p[1] + 17), fill=farbe, outline=(0, 0, 0), width=4)
        d.text((a[0], a[1] + 40), str(loch), font=schrift(FETT, 44), fill=farbe, anchor='mm', stroke_width=5, stroke_fill=(0, 0, 0))
    # Brücke gestrichelt, sie kommt nach dem Einstecken ab
    weg = [ort['G'], (1325, 806), (1560, 806), (1560, 535), ort['10']]
    for a, b in zip(weg, weg[1:]):
        n = max(1, round(math.dist(a, b) / 30))
        for i in range(n):
            d.line([(a[0] + (b[0] - a[0]) * k / n, a[1] + (b[1] - a[1]) * k / n) for k in (i + 0.2, i + 0.8)], fill=W, width=8)
    d.text((1540, 670), 'Brücke', font=schrift(FETT, 38), fill=W, anchor='rm')
    d.text((50, 1185), 'Loch 1 an 10     Loch 2 an G     Loch 4 an 3.3     Loch 3 bleibt frei', font=schrift(FETT, 44), fill=W, anchor='lm')
    aus.save(datei, quality=92)


if __name__ == '__main__':
    o = sys.argv[1]
    os.makedirs(o, exist_ok=True)
    bild(os.path.join(o, 'messen_4.jpg'), 'Schritt 4: R2 links an die blaue Ader', 'Piept es?', R2_STECKER, (560, 1000), ader='blau')
    loecher(os.path.join(o, 'messen_1b.jpg'))
    bild(os.path.join(o, 'messen_2.jpg'), 'CN3 Loch 2 an den weißen Stecker', 'Piept es?', LOCH[2], (720, 1300), STECKER_UNTEN, (330, 1240),
         ausschnitt=(0, 560, 1200, 1512))
    anschluss(os.path.join(o, 'anschluss.jpg'))
