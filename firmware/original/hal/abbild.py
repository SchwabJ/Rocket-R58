#!/usr/bin/env python3
"""Bindet Programm (Kern und HAL) und Lader und macht daraus das ganze Abbild 0x8000..0xFFFF.

  abbild.py pruefbau <x.pruef> --lader <x.rel> <x.rel ...>   zum Messen und Testen. Resetvektor leer, kein Trimmwert, eigenes
                                       Textformat, das kein Programmiergerät und werkzeuge/bdm_loescher nicht liest
  abbild.py freigabe <ordner>  --lader <x.rel> <x.rel ...>   nur, wenn pins.py keine fehlende Messung mehr findet:
      rocket_voll.s19   alles, 0x8000..0xFFFF ohne Lücke, nur für das Aufspielen am Tisch über CNP
      rocket_app.bin    das Programm ab 0x8000 samt Kopf, für das Update über CN4
      rocket.json       Version, Prüfsummen, Längen und Git-Stand zu beiden

Aufteilung (hal_konst.h): Kopf 0x8000, Code ab 0x8028, HAL_RESERVE Byte frei, ab 0xF800 Lader, Flash-Einstellungen und Vektoren.
Das Abbild des Programms ist immer 0x7800 Byte lang: Der leere Rest trägt HAL_FUELL und zählt zur CRC-32. Nach einem Update stünde dort
sonst 0xFF. Das ist ein gültiger Befehl (STX ,X), ein Irrläufer liefe damit schreibend bis in den Lader statt in den Reset.
Neben dem Prüfbau entstehen die Karte (.map) und die Lage (.lage, JSON).
"""
import hashlib
import json
import os
import re
import subprocess
import sys
import zlib

HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HIER)
import pins  # noqa: E402

PRUEFTEXT = 'PRUEFBAU, NICHT AUFSPIELBAR: Resetvektor leer, Pins und Takt nicht gemessen'
FLASH, ENDE = 0x8000, 0x10000
NV = (0xFF6E, 0xFF80)
VEKTOREN = 0xFFB0
RESET = 0xFFFE
# Vektoren, ohne die nichts läuft: Reset, dann in der Reihenfolge der Sprungtabelle MTIM0, SCI0 (Display), SCI1 (ESP)
NOETIG = (0xFFFE, 0xFFD8, 0xFFD0, 0xFFCE, 0xFFCC, 0xFFCA, 0xFFC8, 0xFFC6)
# RAM 0x0040..0x103F: Zero Page für DSEG, darüber die übrigen Daten. Den Stapel setzt hal_start.s.
SCHALTER = ['-ms08', '--data-loc', '0x40', '--xram-loc', '0x100', '--code-loc', '0x8000', '--out-fmt-ihx']
DATEIEN = 'rocket_voll.s19', 'rocket_app.bin', 'rocket.json'


class BauFehler(Exception):
    pass


def konstanten(datei=os.path.join(HIER, 'hal_konst.h')):
    with open(datei, encoding='utf-8') as d:
        return {n: int(w, 0) for n, w in re.findall(r'^#define (\w+) (0x[0-9A-Fa-f]+|\d+)\b', d.read(), re.M)}


K = konstanten()
FUELL, LETZTER, KOPF, LADER, TAFEL = K['HAL_FUELL'], K['HAL_CODE_ENDE'], K['HAL_KOPF'], K['HAL_LADER'], K['HAL_LADER_TAFEL']
CODE = KOPF + K['HAL_K_CODE']
GRENZE = LETZTER - K['HAL_RESERVE']                     # erstes Byte, das der Code nicht mehr belegen darf
LAENGE = LETZTER - KOPF
SPRUNG = KOPF + K['HAL_K_SPRUNG']
SUMME_AB = KOPF + K['HAL_K_LAENGE']                     # Kennung und CRC-32 zählen zu keiner der beiden Prüfsummen
VERSION = konstanten(os.path.join(HIER, '..', 'kern', 'or_kern.h'))['OR_FW_VERSION']


def lies_ihx(text):
    """Intel-Hex -> {Adresse: Byte}. Doppelt belegte Adressen sind ein Fehler: Der Linker meldet sie bei festen Bereichen nicht."""
    aus = {}
    for nr, z in enumerate(text.split(), 1):
        roh = bytes.fromhex(z[1:])
        if z[0] != ':' or roh[0] != len(roh) - 5 or sum(roh) & 0xFF:
            raise BauFehler('Hex-Zeile %d ist beschädigt' % nr)
        if roh[3] == 1:
            return aus
        if roh[3] != 0:
            raise BauFehler('Hex-Zeile %d: Satzart %d erwartet hier niemand' % (nr, roh[3]))
        for i, b in enumerate(roh[4:-1]):
            a = (roh[1] << 8 | roh[2]) + i
            if a in aus:
                raise BauFehler('Adresse 0x%04X ist zweimal belegt' % a)
            aus[a] = b
    raise BauFehler('Hex-Datei ohne Ende')


def lies_map(text):
    """Symbole und Bereiche des Linkers."""
    return {n: int(a, 16) for a, n in re.findall(r'^\s*(?:C:\s*)?([0-9A-F]{8})\s+(\S+)', text, re.M)}


# ---------------------------------------------------------------- Lage
def lege(groessen, ab=CODE, ende=GRENZE):
    """Legt die Bereiche lückenlos hintereinander, große zuerst: {Name: Adresse}."""
    lage = {}
    for name, n in sorted(groessen.items(), key=lambda z: (-z[1], z[0])):
        lage[name] = ab
        ab += n
    if ab > ende:
        raise BauFehler('Kein Platz: Code bis 0x%04X, erlaubt sind 0x%04X. Es fehlen %d Byte' % (ab - 1, ende - 1, ab - ende))
    return lage


def _rufe(befehl, ordner):
    e = subprocess.run(befehl, cwd=ordner, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if e.returncode or re.search(r'\?ASlink-(Error|Warning)', e.stdout):
        raise BauFehler('%s:\n%s' % (befehl[0], e.stdout))


def _linke(rel, stamm, lage=None, lader=False):
    """Bindet, mit lage an festen Stellen: ({Adresse: Byte}, Symbole). Es bleibt nur die Karte. Der Lader geht direkt an den Linker,
    sdcc verlangte Bereiche, die reiner Assembler nicht hat."""
    ordner, name = os.path.split(os.path.abspath(stamm))
    folge = sorted(lage or (), key=(lage or {}).get)
    try:
        dazu = []
        if lage:
            # Der Linker überliest eine Adresse unter dem Ende des vorigen Bereichs ohne Meldung. Der Vorspann nennt die Bereiche
            # deshalb zuerst und aufsteigend.
            with open(stamm + '_lage.s', 'w') as d:
                d.write('\t.module lage\n\t.cs08\n' + ''.join('\t.area %s (CODE)\n' % n for n in folge))
            _rufe(['sdas6808', '-plosgffw', name + '_lage.rel', name + '_lage.s'], ordner)
            dazu = [name + '_lage.rel']
        stellen = ['%s = 0x%04X' % (n, lage[n]) for n in folge]
        if lader:
            _rufe(['sdld6808', '-n', '-m', '-w', '-i'] + [w for z in stellen for w in ('-b', z.replace(' ', ''))] + [name + '.ihx'] + dazu + list(rel), ordner)
        else:
            _rufe(['sdcc'] + SCHALTER + ['-Wl-b ' + z for z in stellen] + dazu + list(rel) + ['-o', name + '.ihx'], ordner)
        with open(stamm + '.map') as d:
            sym = lies_map(d.read())
        with open(stamm + '.ihx') as d:
            return lies_ihx(d.read()), sym
    finally:
        for n in os.listdir(ordner):                    # die .ihx soll niemand für ein Abbild halten
            if n == name + '.ihx' or n.startswith(name + '_lage.'):
                os.remove(os.path.join(ordner, n))


def _groessen(sym):
    return {n[2:]: w for n, w in sym.items() if w and re.fullmatch(r'l_([CK]S_\w+|CSEG|CONST)', n)}


def binde(rel, stamm):
    """Das Programm. Bindet zweimal: zuerst für die Größen, dann an den berechneten Stellen. Ergebnis (code, sym), Karte: <stamm>.map"""
    groessen = _groessen(_linke(rel, stamm)[1])
    lage = lege(groessen)
    code, sym = _linke(rel, stamm, lage)
    pruefe_map(sym)
    pruefe_lage(sym, code, lage, groessen)
    return code, sym


def pruefe_lage(sym, code, lage, groessen):
    """Glaubt dem Linker nichts: Liegt alles dort, wo es soll, und sonst nirgends etwas?"""
    for n, a in lage.items():
        if sym.get('s_' + n) != a or sym.get('l_' + n) != groessen[n]:
            raise BauFehler('Bereich %s liegt bei 0x%04X statt 0x%04X' % (n, sym.get('s_' + n, 0), a))
    soll = {x for n, a in lage.items() for x in range(a, a + groessen[n])} | set(range(KOPF, CODE))
    if set(code) != soll:
        raise BauFehler('Code an unerwarteter Adresse 0x%04X' % min(set(code) ^ soll))
    if max(code) >= GRENZE:
        raise BauFehler('Code in der Reserve oder im Lader')


def binde_lader(rel, stamm):
    """Der Lader, für sich gebunden: eigenes RAM, keine gemeinsamen Symbole. Ergebnis (code, sym)."""
    groessen = _groessen(_linke(rel, stamm, lader=True)[1])
    code, sym = _linke(rel, stamm, lege(groessen, LADER, NV[0]), lader=True)
    pruefe_lader(code, sym)
    return code, sym


def pruefe_lader(code, sym):
    """Grenzen, Flash-Einstellungen, Tafel und Vektoren des Laders, wie sie im Quelltext stehen."""
    fest = set(range(*NV)) | set(range(TAFEL, ENDE))
    fremd = [a for a in code if not (LADER <= a < NV[0] or a in fest)]
    if fremd:
        raise BauFehler('Lader an unerwarteter Adresse 0x%04X' % min(fremd))
    if fest - set(code):
        raise BauFehler('Lader: 0x%04X fehlt (Flash-Einstellungen, Tafel oder Vektoren)' % min(fest - set(code)))
    vorn = [a for a in code if a < NV[0]]
    if not vorn or sorted(vorn) != list(range(LADER, max(vorn) + 1)):
        raise BauFehler('Lader: Lücke im Code')
    if '_main' in sym:
        raise BauFehler('Lader: main() vorhanden, SDCC setzt damit selbst einen Resetvektor')
    if [code[TAFEL + i] for i in (0, 1, 3)] != [0xFF] * 3:
        raise BauFehler('Lader: Trimmwert gehört nicht in den Quelltext')
    pruefe_ende(code)
    if code[RESET] << 8 | code[RESET + 1] != sym.get('_lader_start'):
        raise BauFehler('Lader: Resetvektor führt nicht zu _lader_start')


def pruefe_ende(ab):
    """Was über Leben und Tod des Chips entscheidet, an jedem Abbild {Adresse: Byte}: Der Chip bleibt offen und beschreibbar (RM S. 86 f.,
    108 f.), und jeder Vektor führt zum Lader oder an seine Stelle der Sprungtabelle."""
    nv = bytes(ab[a] for a in range(*NV))
    if nv[-1] & 3 != 2:
        raise BauFehler('Flash-Einstellungen würden den Chip sperren (FF7F = %02X)' % nv[-1])
    if nv != b'\xff' * 17 + b'\xfe':
        raise BauFehler('Flash-Einstellungen würden den Chip schützen oder weichen ab: %s' % nv.hex())
    for v in range(VEKTOREN, RESET, 2):
        if ab[v] << 8 | ab[v + 1] != sprungstelle(v):
            raise BauFehler('Vektor 0x%04X führt nicht an seine Stelle der Sprungtabelle' % v)


def sprungstelle(vektor):
    return SPRUNG + 3 * (NOETIG.index(vektor) - 1 if vektor in NOETIG else len(NOETIG) - 1)


def pruefe_map(sym):
    """Speicherplan. SDCC selbst meldet weder einen Überlauf der Zero Page noch einen Zusammenstoß mit dem Stapel."""
    if '_main' in sym:
        raise BauFehler('main() vorhanden: SDCC setzt damit selbst einen Resetvektor')
    for b in ('XINIT', 'XISEG', 'GSINIT', 'GSFINAL', 'GSINIT0', 'CODEIVT', 'CODEIVT0'):
        if sym.get('l_' + b, 0):
            raise BauFehler('Bereich %s ist nicht leer: Der Start der HAL löscht das RAM, er setzt keine Anfangswerte' % b)
    zp = max(sym['s_%s' % b] + sym['l_%s' % b] for b in ('DSEG', 'OSEG') if 's_%s' % b in sym)
    if min(sym['s_DSEG'], sym.get('s_OSEG', 0x40)) < K['HAL_RAM_ANFANG'] or zp > 0x100:
        raise BauFehler('Zero Page läuft über: Ende 0x%04X' % zp)
    x = sym['s_XSEG'] + sym['l_XSEG']
    if sym['s_XSEG'] < 0x100 or x > K['HAL_WAECHTER']:
        raise BauFehler('RAM läuft in den Stapel: Ende 0x%04X' % x)
    return zp, x


# ---------------------------------------------------------------- Prüfsummen
def crc(daten, c=0xFFFF):
    """CRC-16/CCITT wie der Baustein im Chip (RM S. 588)."""
    for b in daten:
        c ^= b << 8
        for _ in range(8):
            c = (c << 1 ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF
    return c


def _zurueck(c, bits):
    for _ in range(bits):
        c = ((c ^ 0x1021) >> 1 | 0x8000) if c & 1 else c >> 1
    return c


def bloecke(code):
    """Was die CRC-16 des laufenden Programms deckt: Kopf ab der Länge samt Sprungtabelle, dann der Code. [(Anfang, erstes Byte dahinter)]"""
    aus = []
    for a in sorted(x for x in code if SUMME_AB <= x < LETZTER):
        if aus and aus[-1][1] == a:
            aus[-1][1] = a + 1
        else:
            aus.append([a, a + 1])
    return [tuple(z) for z in aus]


def summe(ab, bl):
    return crc(b''.join(bytes(ab[a - FLASH:b - FLASH]) for a, b in bl))


def ausgleichen(ab, bl, tafel):
    """Wählt die zwei Ausgleichsbyte so, dass die CRC-16 über die eigenen Blöcke den festen Sollwert ergibt."""
    stellen = [x - FLASH for a, b in bl for x in range(a, b)]
    p = stellen.index(tafel + K['HAL_T_AUSGLEICH'] - FLASH)
    c = K['HAL_CRC_SOLL']
    for x in reversed(stellen[p + 2:]):
        c = _zurueck(c, 8) ^ ab[x] << 8
    wert = _zurueck(c, 16) ^ crc(ab[x] for x in stellen[:p])
    ab[stellen[p]], ab[stellen[p + 1]] = wert >> 8, wert & 0xFF
    if summe(ab, bl) != K['HAL_CRC_SOLL']:
        raise BauFehler('Ausgleich der Prüfsumme misslungen')


def crc32(ab):
    """Prüfsumme im Kopf, wie sie der Lader rechnet: ab der Länge bis zum Ende des Programms, samt Füllung."""
    return zlib.crc32(bytes(ab[SUMME_AB - FLASH:LETZTER - FLASH]))


def setze(ab, bl, tafel, trimm):
    """Trägt den Trimmwert (ICSTRM, FTRIM) in Programm und Lader ein und rechnet beide Prüfsummen neu: erst die CRC-16, sie liegt im
    Bereich der CRC-32."""
    ab[tafel + K['HAL_T_ICSTRM'] - FLASH], ab[tafel + K['HAL_T_FTRIM'] - FLASH] = trimm
    ab[TAFEL - FLASH:TAFEL - FLASH + 2] = bytes(trimm)
    ausgleichen(ab, bl, tafel)
    ab[KOPF - FLASH + K['HAL_K_CRC']:SUMME_AB - FLASH] = crc32(ab).to_bytes(4, 'big')
    return ab


# ---------------------------------------------------------------- Abbild
def lies_kopf(app):
    """Kopf eines Programms (Bytes ab 0x8000) als dict."""
    wort = lambda n: int.from_bytes(app[n:n + 2], 'big')                              # noqa: E731
    return {'kennung': bytes(app[:4]), 'crc': int.from_bytes(app[K['HAL_K_CRC']:SUMME_AB - KOPF], 'big'), 'laenge': wort(K['HAL_K_LAENGE']),
            'version': wort(K['HAL_K_VERSION']), 'start': wort(K['HAL_K_START']), 'aufbau': wort(K['HAL_K_AUFBAU']),
            'sprung': [(app[n], wort(n + 1)) for n in range(SPRUNG - KOPF, CODE - KOPF, 3)]}


def pruefe_app(app):
    """Ein Programm, wie es über CN4 geht: Würde der Lader es starten, und bleibt die Reserve leer?"""
    k = lies_kopf(app)
    if len(app) != LAENGE or k['laenge'] != LAENGE:
        raise BauFehler('Programm hat %d Byte, im Kopf stehen %d, verlangt sind %d' % (len(app), k['laenge'], LAENGE))
    if k['kennung'] != b'R58H' or k['aufbau'] != 1:
        raise BauFehler('Kennung oder Aufbau im Kopf falsch')
    if k['crc'] != zlib.crc32(bytes(app[SUMME_AB - KOPF:])):
        raise BauFehler('CRC-32 im Kopf falsch')
    if any(not CODE <= z < GRENZE for z in [k['start']] + [z for _, z in k['sprung']]) or any(b != K['HAL_JMP'] for b, _ in k['sprung']):
        raise BauFehler('Start oder Sprungtabelle führt aus dem Programm')
    if set(app[GRENZE - KOPF:]) != {FUELL}:
        raise BauFehler('Code in der Reserve')
    return k


def pruefe_voll(ab, tafel=None):
    """Das ganze Abbild (32 KB ab 0x8000), so wie es auf den Chip geht: Programm, Einstellungen, Vektoren, Resetvektor, Trimmwert.
    Mit tafel (Adresse von hal_tafel, „tafel“ in rocket.json) auch, ob Programm und Lader denselben Trimmwert tragen."""
    if len(ab) != ENDE - FLASH:
        raise BauFehler('Abbild hat %d Byte' % len(ab))
    k = pruefe_app(ab[:LAENGE])
    pruefe_ende({FLASH + i: b for i, b in enumerate(ab)})
    start = ab[RESET - FLASH] << 8 | ab[RESET + 1 - FLASH]
    if not LADER <= start < NV[0] or ab[start - FLASH] in (0xFF, FUELL):
        raise BauFehler('Resetvektor führt nicht in den Lader')
    if ab[TAFEL + 1 - FLASH] > 1:
        raise BauFehler('Trimmwert im Lader fehlt')
    if tafel is not None and ab[tafel - FLASH:tafel - FLASH + 2] != ab[TAFEL - FLASH:TAFEL - FLASH + 2]:
        raise BauFehler('Programm und Lader tragen verschiedene Trimmwerte')
    return k


def baue(code, sym, lader, trimm=None):
    """32-KB-Abbild aus Programm und Lader. Ohne trimm bleiben Resetvektor und Trimmwert leer (Prüfbau)."""
    lcode, lsym = lader
    pruefe_lader(lcode, lsym)
    ab = bytearray([FUELL]) * (ENDE - FLASH)
    for a, b in code.items():
        if not KOPF <= a < GRENZE:
            raise BauFehler('Code an unerwarteter Adresse 0x%04X' % a)
        ab[a - FLASH] = b
    for a, b in lcode.items():
        ab[a - FLASH] = b
    k = lies_kopf(ab)
    if k['kennung'] != b'R58H' or k['aufbau'] != 1 or k['start'] != sym['_hal_start']:
        raise BauFehler('Kennung, Aufbau oder Start im Kopf falsch')
    if k['sprung'] != [(K['HAL_JMP'], sym['_hal_isr'])] * (len(NOETIG) - 1) + [(K['HAL_JMP'], sym['_hal_falle'])]:
        raise BauFehler('Sprungtabelle führt nicht zum Verteiler oder in die Auffangroutine')
    bl, t = bloecke(code), sym['_hal_tafel']
    if [code.get(t + i) for i in range(4)] != [0xFF, 0xFF, 0, 0]:
        raise BauFehler('Trimmwert gehört nicht in den Quelltext')
    if len(bl) > K['HAL_BLOECKE'] or sum(-((a - b) // K['HAL_CRC_STUECK']) for a, b in bl) > 254:
        raise BauFehler('Zu viele Codeblöcke für die Tafel')
    for n, w in (('HAL_K_LAENGE', LAENGE), ('HAL_K_VERSION', VERSION)):
        ab[KOPF - FLASH + K[n]:KOPF - FLASH + K[n] + 2] = w.to_bytes(2, 'big')
    p = t + K['HAL_T_BLOCK'] - FLASH
    for i, (a, b) in enumerate(bl):
        ab[p + 4 * i:p + 4 * i + 4] = a.to_bytes(2, 'big') + b.to_bytes(2, 'big')
    setze(ab, bl, t, trimm or (0xFF, 0xFF))
    pruefe_app(ab[:LAENGE])
    if trimm is None:
        ab[RESET - FLASH:] = b'\xff\xff'
    else:
        pruefe_voll(ab, t)
    return ab


def freigabe(liste, code, sym, lader):
    """Abbild für den Chip oder ein Fehler mit der Liste der fehlenden Messungen."""
    f = pins.pruefe(liste) + pins.fehlende(liste)
    if f:
        raise BauFehler('Keine Freigabe:\n  ' + '\n  '.join(f))
    if not 1 <= lader[0][TAFEL + 2] <= 0xFE:
        raise BauFehler('Keine Freigabe mit dem Ersatz-Lader der Tests')
    return baue(code, sym, lader, pins.trimm(liste))


# ---------------------------------------------------------------- Dateien
def _h(a):
    return '0x%04X' % a


def _json(d):
    return json.dumps(d, indent=1, ensure_ascii=False) + '\n'


def lage(code, sym, lader):
    """Stellen im Abbild. Kein Programm: Die Datei .lage ist auch neben dem Prüfbau unbedenklich."""
    return {'bloecke': [[_h(a), _h(b - 1)] for a, b in bloecke(code)], 'tafel': _h(sym['_hal_tafel']), 'programm_start': _h(sym['_hal_start']),
            'verteiler': _h(sym['_hal_isr']), 'auffang': _h(sym['_hal_falle']), 'start': _h(lader[1]['_lader_start']), 'fuellbyte': '0x%02X' % FUELL}


def pruef_text(ab):
    return PRUEFTEXT + '\n' + ''.join('%04X %s\n' % (FLASH + i, ab[i:i + 32].hex()) for i in range(0, len(ab), 32))


def lies_pruef(text):
    z = text.split('\n')
    if z[0] != PRUEFTEXT:
        raise BauFehler('kein Prüfbau')
    return bytearray(bytes.fromhex(''.join(w.split()[1] for w in z[1:] if w)))


def s19_text(ab):
    """S19 über alle 32 KB, ohne Lücke, 32 Byte je Satz."""
    def satz(art, adr, daten):
        roh = bytes([len(daten) + 3]) + adr.to_bytes(2, 'big') + daten
        return 'S%d%s%02X\n' % (art, roh.hex().upper(), ~sum(roh) & 0xFF)
    return satz(0, 0, b'ROCKET') + ''.join(satz(1, FLASH + i, bytes(ab[i:i + 32])) for i in range(0, len(ab), 32)) + satz(9, ab[-2] << 8 | ab[-1], b'')


def lies_s19(text):
    """Die Gegenrichtung: 32 KB oder ein Fehler."""
    ab, z = {}, text.split()
    for w in z:
        roh = bytes.fromhex(w[2:])
        if w[0] != 'S' or roh[0] != len(roh) - 1 or sum(roh) & 0xFF != 0xFF:
            raise BauFehler('S19: Satz beschädigt')
        if w[1] == '1':
            ab.update({(roh[1] << 8 | roh[2]) + i: b for i, b in enumerate(roh[3:-1])})
    if not z or z[-1][:2] != 'S9' or sorted(ab) != list(range(FLASH, ENDE)):
        raise BauFehler('S19: Ende fehlt oder nicht genau 0x%04X..0x%04X' % (FLASH, ENDE - 1))
    return bytes(ab[a] for a in range(FLASH, ENDE))


def git_stand():
    """Commit und ob daran etwas geändert war. Steht nur in der Beschreibung: Die beiden Abbilder hängen allein vom Quelltext ab."""
    def git(*a):
        e = subprocess.run(['git', '-C', HIER] + list(a), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        return e.stdout if e.returncode == 0 else None
    stand, offen = git('rev-parse', 'HEAD'), git('status', '--porcelain', '--', os.path.join(HIER, '..'), os.path.join(HIER, '..', '..', 'gemeinsam'))
    return {'stand': stand.strip() if stand else None, 'sauber': offen == '' if stand else None}


def trimm_chip(liste, repo=pins.REPO):
    """Endung der Chipnummer, für die der Trimmwert gemessen ist. Steht im Beleg zu H1, jeder andere Chip liefe mit falschem Takt."""
    beleg = os.path.join(repo, liste.wert('H1')[3].get('beleg', '-'))
    if os.path.isfile(beleg):
        with open(beleg, encoding='utf-8') as d:
            e = re.findall(r'Gilt nur für den Chip mit der Endung ([0-9A-F]{4})\b', d.read())
        if len(e) == 1:
            return e[0]
    raise BauFehler('Beleg zu H1 nennt nicht, für welchen Chip der Trimmwert gilt')


def lader_teil(ab):
    """Prüfsummen über 0xF800..0xFFFF samt Trimmwert, Flash-Einstellungen und Vektoren. Die CRC-32 im Kopf deckt nur das Programm."""
    teil = bytes(ab[LADER - FLASH:])
    return {'anfang': _h(LADER), 'laenge': len(teil), 'crc': '%08X' % zlib.crc32(teil), 'sha256': hashlib.sha256(teil).hexdigest()}


def beschreibung(ab, code, sym, lader, chip):
    app, s19 = bytes(ab[:LAENGE]), s19_text(ab).encode()
    k = pruefe_voll(ab, sym['_hal_tafel'])
    sha = lambda d: hashlib.sha256(d).hexdigest()                                    # noqa: E731
    return dict({'chip': 'MC9S08PA32A', 'trimm_chip': chip, 'version': '%d.%d' % (k['version'] >> 8, k['version'] & 0xFF), 'version_zahl': k['version'], 'crc': '%08X' % k['crc'],
                 'app': {'datei': DATEIEN[1], 'anfang': _h(KOPF), 'laenge': len(app), 'sha256': sha(app)},
                 'voll': {'datei': DATEIEN[0], 'anfang': _h(FLASH), 'laenge': len(ab), 'sha256': sha(s19), 'flash_sha256': sha(bytes(ab))},
                 'lader_teil': lader_teil(ab), 'lader': ab[TAFEL + 2 - FLASH], 'trimm': {'icstrm': '0x%02X' % ab[TAFEL - FLASH], 'ftrim': '0x%02X' % ab[TAFEL + 1 - FLASH]},
                 'code_bytes': len(code), 'code_frei': GRENZE - 1 - max(code)}, **lage(code, sym, lader), git=git_stand())


def lies_freigabe(ordner):
    """Liest die drei Dateien zurück und prüft sie gegeneinander: (32 KB, Beschreibung). Alles, was nicht stimmt, ist ein BauFehler."""
    try:
        return _lies_freigabe(ordner)
    except (OSError, ValueError, KeyError, TypeError, IndexError) as e:
        raise BauFehler('Freigabe in %s unvollständig oder beschädigt: %r' % (ordner, e)) from e


def _lies_freigabe(ordner):
    inhalt = []
    for n in DATEIEN:
        with open(os.path.join(ordner, n), 'rb') as d:
            inhalt.append(d.read())
    s19, app, j = inhalt[0], inhalt[1], json.loads(inhalt[2].decode())
    ab = lies_s19(s19.decode())
    k = pruefe_voll(ab, int(j['tafel'], 16))
    if app != ab[:LAENGE]:
        raise BauFehler('%s und %s tragen verschiedene Programme' % DATEIEN[:2])
    sha = [hashlib.sha256(x).hexdigest() for x in (app, s19, ab)]
    if sha != [j['app']['sha256'], j['voll']['sha256'], j['voll']['flash_sha256']] or j['crc'] != '%08X' % k['crc'] or j['version_zahl'] != k['version'] \
            or (j['app']['laenge'], j['voll']['laenge']) != (len(app), len(ab)) or j['lader_teil'] != lader_teil(ab) or j['trimm_chip'] != trimm_chip(pins.Liste()) \
            or j['version'] != '%d.%d' % (k['version'] >> 8, k['version'] & 0xFF) or j['lader'] != ab[TAFEL + 2 - FLASH] \
            or (j['trimm']['icstrm'], j['trimm']['ftrim']) != tuple('0x%02X' % ab[TAFEL + i - FLASH] for i in (0, 1)):
        raise BauFehler('%s passt nicht zu den Abbildern' % DATEIEN[2])
    return ab, j


def main(a):
    lrel = []
    while '--lader' in a:
        i = a.index('--lader')
        lrel += a[i + 1:i + 2]
        del a[i:i + 2]
    if len(a) < 3 or a[0] not in ('pruefbau', 'freigabe') or not lrel or any(not n.endswith('.rel') for n in a[2:] + lrel):
        print(__doc__, file=sys.stderr)
        return 2
    art, ziel, rel = a[0], a[1], [os.path.abspath(n) for n in a[2:]]
    stamm = os.path.splitext(ziel)[0] if art == 'pruefbau' else os.path.join(ziel, 'rocket')
    ziele = [ziel, stamm + '.lage'] if art == 'pruefbau' else [os.path.join(ziel, n) for n in DATEIEN]
    for datei in ziele:                                 # Bricht ein Schritt ab, liegt kein altes Abbild da
        if os.path.exists(datei):
            os.remove(datei)
    try:
        code, sym = binde(rel, stamm)
        lader = binde_lader([os.path.abspath(n) for n in lrel], stamm + '_lader')
        if art == 'pruefbau':
            inhalt = [pruef_text(baue(code, sym, lader)).encode(), _json(lage(code, sym, lader)).encode()]
        else:
            liste = pins.Liste()
            ab = freigabe(liste, code, sym, lader)
            inhalt = [s19_text(ab).encode(), bytes(ab[:LAENGE]), _json(beschreibung(ab, code, sym, lader, trimm_chip(liste))).encode()]
        for datei, roh in zip(ziele, inhalt):
            with open(datei, 'wb') as d:
                d.write(roh)
        if art == 'freigabe':
            j = lies_freigabe(ziel)[1]
            print('Version %s, CRC-32 %s, Lader %d, noch %d Byte frei bis zur Reserve' % (j['version'], j['crc'], j['lader'], j['code_frei']))
    except (BauFehler, pins.PinFehler, ValueError) as e:
        for datei in ziele:
            if os.path.exists(datei):
                os.remove(datei)
        print('abbild.py: %s' % e, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
