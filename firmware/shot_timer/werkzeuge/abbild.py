#!/usr/bin/env python3
"""Bindet Programm und Lader des Shot-Timers.

  abbild.py <ordner> <version> <programm.rel ...> -- <lader.rel ...>

schreibt in den Ordner
  shot_timer.s19, .bin       ganzer Flash 0xC000..0xFFFF, kommt einmal über CN3 in den Chip
  shot_timer_update.bin      nur das Programm 0xC000..0xF7FF, schickt der ESP über die blaue Ader (Kopf: gemeinsam/st_update.h)
  shot_timer.json, .map, lader.map

Leerer Flash trägt 0x8E (STOP): Bei STOPE = 0 ist das ein sofortiger Reset (RM S. 138), ein Irrläufer kommt also nicht weit. Deshalb füllt auch die
Update-Datei den Bereich immer ganz. Flash-Einstellungen: alles 0xFF, nur 0xFF7F = 0xFE, damit der Chip offen und über BDM lesbar bleibt. Der
Trimmwert des Werks steht nicht im Flash, sondern wird vom Chip bei jedem Reset selbst geladen (RM S. 67 und 196), ein Löschen nimmt ihn nicht mit.
"""
import hashlib
import json
import os
import re
import subprocess
import sys

FLASH, LADER, ENDE = 0xC000, 0xF800, 0x10000
KOPF = 16                                # davor: Kennung, Länge, Prüfsumme, Version, Platz für „bestätigt“
CODE_ENDE = 0xFF6E                       # ab hier Trimm-, Schlüssel- und Schutzbytes
VEKTOREN, RESET = 0xFFB0, 0xFFFE
RAM, RAM_ENDE, ZERO_PAGE_ENDE = 0x0040, 0x0838, 0x0100   # darüber die Merker, hal/st_fest.h
STAPEL_MINDESTENS = 128
FUELL = 0x8E


def fehler(text):
    sys.exit('abbild.py: ' + text)


def lies_ihx(text):
    aus = {}
    for z in text.split():
        roh = bytes.fromhex(z[1:])
        if sum(roh) & 0xFF:
            fehler('Hex-Zeile beschädigt')
        if roh[3] == 0:
            for i, b in enumerate(roh[4:-1]):
                a = (roh[1] << 8 | roh[2]) + i
                if a in aus:
                    fehler('Adresse 0x%04X ist zweimal belegt' % a)
                aus[a] = b
    return aus


def bereich(karte, name):
    """Länge eines Bereichs"""
    m = re.search(r'^%s\s+[0-9A-F]{8}\s+([0-9A-F]{8}) =' % name, karte, re.M)
    return int(m[1], 16) if m else 0


def symbol(karte, name):
    m = re.search(r'^\s*(?:C:\s*)?([0-9A-F]{8})\s+%s\s' % name, karte, re.M)
    if not m:
        fehler('Symbol %s fehlt' % name)
    return int(m[1], 16)


def s19(ab):
    def satz(art, adr, daten):
        roh = bytes([len(daten) + 3]) + adr.to_bytes(2, 'big') + daten
        return 'S%d%s%02X\n' % (art, roh.hex().upper(), ~sum(roh) & 0xFF)
    return satz(0, 0, b'SHOTTIMER') + ''.join(satz(1, FLASH + i, ab[i:i + 32]) for i in range(0, len(ab), 32)) + satz(9, ab[-2] << 8 | ab[-1], b'')


def crc(daten):
    c = 0xFFFF
    for b in daten:
        c ^= b << 8
        for _ in range(8):
            c = (c << 1 ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF
    return c


def binde(ziel, rel, ab, bis):
    """Rückgabe: {Adresse: Byte}, Karte, RAM belegt, Platz für den Stapel. Die erste Datei muss aus C kommen: Sie gibt dem Linker die
    Reihenfolge der Bereiche vor"""
    lauf = subprocess.run(['sdcc', '-ms08', '--data-loc', '0x40', '--xram-loc', '0x100', '--code-loc', '0x%X' % ab, '--out-fmt-ihx'] + rel +
                          ['-o', ziel + '.ihx'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if lauf.returncode or 'Warning' in lauf.stdout or 'Error' in lauf.stdout:
        fehler(lauf.stdout)
    karte = open(ziel + '.map', encoding='utf-8').read()
    teile = lies_ihx(open(ziel + '.ihx').read())
    daneben = [a for a in teile if not ab <= a < bis]
    if daneben:
        fehler('%s: Code außerhalb von 0x%04X..0x%04X, zuerst bei 0x%04X, zuletzt bei 0x%04X' % (ziel, ab, bis - 1, min(daneben), max(daneben)))
    # Der Linker meldet einen Überlauf der Zero Page oder des RAM nicht
    dlang, olang, xlang = (bereich(karte, n) for n in ('DSEG', 'OSEG', 'XSEG'))
    zp = RAM + dlang + olang
    if zp > ZERO_PAGE_ENDE or bereich(karte, 'XISEG') or bereich(karte, 'XINIT'):
        fehler('%s: Zero Page bis 0x%04X; vorbelegte Variablen gibt es hier nicht' % (ziel, zp))
    # Gegenprobe an den Symbolen: Alles, was der Linker ins RAM legte, liegt auch dort, wo die Rechnung es erwartet
    for a, name in re.findall(r'^\s+0000([0-9A-F]{4})\s+(_\w+)\s', karte, re.M):
        if int(a, 16) < FLASH and not (RAM <= int(a, 16) < zp or ZERO_PAGE_ENDE <= int(a, 16) < ZERO_PAGE_ENDE + xlang):
            fehler('%s liegt bei 0x%s' % (name, a))
    frei = RAM_ENDE - (ZERO_PAGE_ENDE + xlang)
    if frei < STAPEL_MINDESTENS:
        fehler('%s: Für den Stapel bleiben nur %d Byte' % (ziel, frei))
    return teile, karte, dlang + olang + xlang, frei


def main(ordner, version, rel, lader_rel):
    os.makedirs(ordner, exist_ok=True)
    ziel = os.path.join(ordner, 'shot_timer')
    teile, karte, ram, stapel = binde(ziel, rel, FLASH + KOPF + 2, LADER)
    lader, lkarte, lram, lstapel = binde(os.path.join(ordner, 'lader'), lader_rel, LADER, CODE_ENDE)

    ab = bytearray([FUELL]) * (ENDE - FLASH)
    for a, b in list(teile.items()) + list(lader.items()):
        ab[a - FLASH] = b
    laenge = LADER - FLASH
    ab[KOPF:KOPF + 2] = symbol(karte, '_st_start').to_bytes(2, 'big')
    ab[:KOPF] = b'ST' + laenge.to_bytes(2, 'big') + crc(ab[KOPF:laenge]).to_bytes(2, 'big') + version.to_bytes(2, 'big') + b'\xff' * 8
    ab[CODE_ENDE - FLASH:0xFF80 - FLASH] = b'\xff' * (0xFF80 - CODE_ENDE)
    ab[0xFF7F - FLASH] = 0xFE
    for v in range(VEKTOREN, ENDE, 2):
        ab[v - FLASH:v - FLASH + 2] = symbol(lkarte, '_lader_start' if v == RESET else '_lader_falle').to_bytes(2, 'big')
    ab = bytes(ab)
    open(ziel + '.bin', 'wb').write(ab)
    open(ziel + '_update.bin', 'wb').write(ab[:laenge])
    open(ziel + '.s19', 'w').write(s19(ab))
    info = {'chip': 'MC9S08PA16A', 'sdid': '0042', 'von': 'C000', 'bis': 'FFFF', 'version': version, 'sha256': hashlib.sha256(ab).hexdigest(),
            'pruefsumme': ab[4:6].hex(), 'code_und_konstanten': len(teile), 'frei': LADER - FLASH - KOPF - 2 - len(teile), 'ram': ram,
            'stapel_platz': stapel, 'lader': len(lader), 'lader_frei': CODE_ENDE - LADER - len(lader), 'lader_stapel_platz': lstapel}
    json.dump(info, open(ziel + '.json', 'w'), indent=1)
    print('Programm: %d Byte, %d frei. RAM: %d Byte, für den Stapel bleiben %d. Lader: %d Byte, %d frei' % (
        info['code_und_konstanten'], info['frei'], ram, stapel, info['lader'], info['lader_frei']))


if __name__ == '__main__':
    n = sys.argv.index('--')
    main(sys.argv[1], int(sys.argv[2]), sys.argv[3:n], sys.argv[n + 1:])
