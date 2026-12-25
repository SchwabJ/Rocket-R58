#!/usr/bin/env python3
"""Erzeugt kern/st_schrift.c: alle Bilder der Anzeige. Gezeichnet werden sie von denselben Funktionen wie der
Entwurf (docs/plans/2026-12-23-shot-timer-oled/entwurf_live.py), der Chip zeigt also Punkt für Punkt dasselbe. Schrift: RobotoCondensed-Bold
(Apache-Lizenz). Aufruf: schrift.py <ausgabe.c>"""
import math
import os
import sys

sys.dont_write_bytecode = True
HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HIER, '..', '..', '..', 'docs', 'plans', '2026-12-23-shot-timer-oled'))
import entwurf as e  # noqa: E402
import entwurf_live as v  # noqa: E402

SYMBOLE = ['pumpe', 'fuellt', 'kaffee', 'dampf']      # Reihenfolge der Bits ST_L_*
KANTE = {1: 40, 2: 29, 3: 23}
# Je Sprache in der Reihenfolge ST_W_*, die Sprachen wie die Einstellung „sprache“ der Hauptplatine. Begriffe wie am großen
# Display, nur kürzer, wo es die runde Öffnung verlangt („Preinfonde“ statt „Preinfusione“)
WORTE = {
    'it': ['Scalda', 'Riempie', 'Pompa', 'Lavaggio', 'Decalcifica', 'Servizio', 'Errore', 'Aggiorna', 'Nessun', 'dato', 'Preinfonde', 'Riscaldo'],
    'en': ['Heating', 'Filling', 'Pump', 'Rinsing', 'Descaling', 'Service', 'Error', 'Update', 'No', 'data', 'Pre-infuse', 'Warming'],
    'de': ['Heizt', 'Füllt', 'Pumpe', 'Spült', 'Entkalkt', 'Service', 'Fehler', 'Update', 'Keine', 'Daten', 'Vorbrühen', 'Vorwärmen'],
    'fr': ['Chauffe', 'Remplit', 'Pompe', 'Rinçage', 'Détartre', 'Service', 'Erreur', 'Update', 'Pas de', 'données', 'Préinfuse', 'Préchauffe'],
    'sv': ['Värmer', 'Fyller', 'Pump', 'Sköljer', 'Avkalkar', 'Service', 'Fel', 'Update', 'Inga', 'data', 'Förbrygger', 'Förvärmer']}
NUR_MITTEN = (7, 8, 9)                                # Update, Keine, Daten
LINKS = 32                                            # Spalte 0 des Betrachters auf dem Glas


def packen(b):
    """Zeilen als [Zahl gleicher Zeilen, Bytes ...], höchstes Bit links"""
    n = (b.width + 7) // 8
    aus, alt = [], None
    for y in range(b.height):
        w = 0
        for x in range(b.width):
            w = w << 1 | (1 if b.getpixel((x, y)) else 0)
        z = (w << (n * 8 - b.width)).to_bytes(n, 'big')
        if z == alt:
            aus[-1][0] += 1
        else:
            aus.append([1, z])
        alt = z
    return b''.join(bytes([k]) + z for k, z in aus), n


felder = []


def form(name, malen, x_ab=LINKS):
    """Schneidet das Gemalte aus und merkt sich, wo es stand"""
    b = e.glas(malen)
    x0, y0, x1, y1 = b.getbbox()
    roh, n = packen(b.crop((x0, y0, x1, y1)))
    felder.append('static const uint8_t %s[] = {\n%s};\n' % (
        name, ''.join('    ' + ', '.join('0x%02X' % w for w in roh[i:i + 24]) + ',\n' for i in range(0, len(roh), 24))))
    return '{%s, %d, %d, %d, %d}' % (name, x0 - x_ab & 255, y0, n, y1 - y0)


def ziffern(name, grad, mitte_y, probe):
    """Alle Ziffern sind gleich breit. Lage und Höhe wie beim Text „probe“ im Entwurf, für jede Zahl gleich: So springt nichts beim Zählen"""
    f = e.ImageFont.truetype(e.TTF, grad)
    breit = round(f.getlength('0'))
    assert all(f.getlength(c * 2) == 2 * breit for c in '0123456789')
    d = e.ImageDraw.Draw(e.Image.new('1', (1, 1)))
    d.fontmode = '1'
    x0, y0, x1, y1 = d.textbbox((0, 0), probe, font=f)
    x, y = round(64 - (x0 + x1) / 2), round(mitte_y - (y0 + y1) / 2)
    formen = [form('%s_%d' % (name, z), lambda d: d.text((64, y), str(z), font=f, fill=1), 64) for z in range(10)]
    return 'const st_ziffern_t st_%s = {%d, %d, {%s}};\n' % (name, breit, x - LINKS + breit * len(probe) // 2, ', '.join(formen))


def buchstabe(c, grad):
    """({(x, y)} seiner Punkte ab dem Anfang, Vorschub)"""
    f = e.ImageFont.truetype(e.TTF, grad)
    b = e.glas(lambda d: d.text((64, 0), c, font=f, fill=1))
    return {(x - 64, y) for y in range(b.height) for x in range(b.width) if b.getpixel((x, y))}, v.breite(c, grad)


def punkte(wort, grad):
    aus, u = set(), 0
    for c in wort:
        p, breite = buchstabe(c, grad)
        aus |= {(x + u, y) for x, y in p}
        u += breite
    return aus


def anfang(wort, grad, mitte):
    """Wo das erste Zeichen beginnt, damit das Wort mittig steht. Gerechnet wie text() im Entwurf"""
    d = e.ImageDraw.Draw(e.Image.new('1', (1, 1)))
    d.fontmode = '1'
    x0, y0, x1, y1 = d.textbbox((0, 0), wort, font=e.ImageFont.truetype(e.TTF, grad))
    return round(64 - (x0 + x1) / 2) + v.enger(wort, grad) // 2, round(mitte - (y0 + y1) / 2)


def wort_lage(wort, mitten):
    """(Schriftgrad, Mitte), so groß und so tief, wie es in die runde Öffnung passt (dieselbe Grenze wie in kern_test.c). mitten: steht nie unter
    einem Symbol, dort ist Platz für jedes in voller Größe"""
    if wort in v.WORT_LAGE:
        return v.WORT_LAGE[wort]
    for grad, mitte in ((16, 54), (16, 53), (15, 53), (15, 52), (14, 53), (14, 52)):
        u, o = anfang(wort, grad, 32 if mitten else mitte)
        if max(math.hypot(x + u - 63.5, y + o - 31.5) for x, y in punkte(wort, grad)) <= 40:
            return grad, mitte
    raise SystemExit('„%s“ ist zu breit für das kleine Display' % wort)


def worte():
    """Alle Wörter aus einzelnen Buchstaben. Ein deutsches Wort steht damit Punkt für Punkt wie im Entwurf (bilder.py)"""
    lagen = {s: [(w, *wort_lage(w, i in NUR_MITTEN)) for i, w in enumerate(ws)] for s, ws in WORTE.items()}
    alle = sorted({(grad, c) for ls in lagen.values() for w, grad, _ in ls for c in w})
    assert len(alle) < 128
    formen = []
    for grad, c in alle:
        f = e.ImageFont.truetype(e.TTF, grad)
        bild = form('z%d_%d' % (grad, ord(c)), lambda d: d.text((64, 0), c, font=f, fill=1), 64) if c != ' ' else '{0, 0, 0, 0, 0}'
        formen.append('{%s, %d}' % (bild, buchstabe(c, grad)[1]))
    texte = {}
    for ls in lagen.values():
        for w, grad, mitte in ls:
            nr = [alle.index((grad, c)) for c in w]
            u, o = anfang(w, grad, mitte)
            texte[w] = [u - LINKS & 255, o & 255, *nr[:-1], nr[-1] | 128]
    namen = {w: 't_%d' % i for i, w in enumerate(texte)}
    felder.extend('static const uint8_t %s[] = {%s};   // %s\n' % (namen[w], ', '.join(map(str, t)), w) for w, t in texte.items())
    return ['static_assert(ST_GRAMM == %du, "Nummer des g unter dem Gewicht");\n' % alle.index((16, 'g')),
            'const st_zeichen_t st_buchstaben[%d] = {\n    %s};\n' % (len(formen), ',\n    '.join(formen)),
            'const uint8_t *const st_worte[ST_SPRACHEN][ST_WORTE] = {\n    %s};\n' % ',\n    '.join(
                '{%s}' % ', '.join(namen[w] for w, _, _ in ls) for ls in lagen.values())]


def alles():
    saetze = [ziffern('gross', 66, 32, '27'), ziffern('mittel', 56, 24, '27'), ziffern('klein', 42, 24, '134')]
    zeilen = []
    for s in SYMBOLE:
        # Bei zweien steht hier das linke, bei dreien das mittlere; die anderen sind nur verschoben
        # Dampf steht immer rechts und wird dort gezeichnet: Das Runden fällt sonst um einen Punkt anders aus
        ab = 33 if s == 'dampf' else 0
        zeilen.append('{%s}' % ', '.join(form('%s_%d' % (s, n), lambda d: v.gross(d, s, 47.5 + ab if n == 2 else 64, g), LINKS + (ab if n == 2 else 0))
                                         for n, g in KANTE.items()))
    saetze.append('const st_form_t st_symbole[ST_SYMBOLE][3] = {\n    %s};\n' % ',\n    '.join(zeilen))
    saetze.append('const st_form_t st_reihe[ST_SYMBOLE] = {%s};\n' % ', '.join(
        form('reihe_' + s, lambda d: v.zeile(d, [s])) if s != 'fuellt' else '{0, 0, 0, 0, 0}' for s in SYMBOLE))
    saetze.append('const uint8_t st_reihe_breite[ST_SYMBOLE] = {%s};\n' % ', '.join(str(len(v.KLEIN[s][0])) if s in v.KLEIN else '0' for s in SYMBOLE))
    saetze.append('const st_form_t st_warnung = %s;\n' % form('warnung', lambda d: v.gross(d, 'fehler', 64, 40)))
    saetze.append('const st_form_t st_logo = %s;\n' % form('logo', v.logo))
    saetze.append('const st_form_t st_bereit = %s;\n' % form('bereit', v.bohne))
    saetze.append('const st_form_t st_stoppuhr = %s;\n' % form('stoppuhr', v.stoppuhr))
    saetze.append('const st_form_t st_doppelpunkt = %s;\n' % form('doppelpunkt', lambda d: v.doppelpunkt(d, 64, 2), 64))
    saetze += worte()
    return '\n'.join(felder) + '\n' + '\n'.join(saetze)


if __name__ == '__main__':
    with open(sys.argv[1], 'w', encoding='utf-8') as d:
        d.write('// Erzeugt von werkzeuge/schrift.py nach dem abgestimmten Entwurf. Nicht von Hand ändern.\n#include "st_schrift.h"\n\n' + alles())
