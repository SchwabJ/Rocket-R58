"""Prüfungen der HAL ohne Lauf im Chipmodell: Pinliste, Freigabe, Register, Flash-Einstellungen, Disassembler, ucsim, Größe.

Jede Funktion in ALLE bekommt den Prüfbau (pruefen.Bau) und liefert eine Liste von Fehlern.
"""
import copy
import json
import os
import re
import subprocess
import sys
import tempfile
import zlib

import abbild
import pins
import pruefen
from befehle import dekodiere
from laden import Abbild, LadeFehler, lade
from verfolgen import Verfolger
from werte import Werte

K = abbild.K
RM = os.path.join(pruefen.S08, 'tests', 'daten', 'register_rm.tsv')


def _wirft(f, *a, art=abbild.BauFehler):
    try:
        f(*a)
    except art as e:
        return str(e)
    return ''


# ---------------------------------------------------------------- Pinliste und Freigabe
def _alles_gemessen():
    """Erfundene Liste, in der nichts mehr fehlt. Nur im Speicher."""
    li = copy.deepcopy(pins.Liste())
    for p in li.pins:
        if p.benutzt:
            p.status = 'G'
            if p.aktiv == '?':
                p.aktiv = 'low'
            if p.richtung == '?':
                p.richtung = 'EIN'
            if not p.eindeutig:                         # Sonden: Pin 25 oder 26
                i = p.name == 'SONDE_KESSEL'
                p.pin, p.port = p.pin.split('/')[i], p.port.split('/')[i]
    li.werte = [(n, name, 'G', dict(x, ICSTRM='0x57', FTRIM='0x01'), t) for n, name, _, x, t in li.werte]
    li.code = [(n, 'fertig', t) for n, _, t in li.code]
    return li


def pinliste(b):
    """Pinliste gleicht pins.md; behauptete Messungen fallen auf"""
    aus = pins.pruefe(pins.Liste())
    li = pins.Liste()
    li.pin('PUMPE').status = 'G'
    if pins.lies_pins_md()[0][int(li.pin('PUMPE').pin)][1] != 'G' and not any('PUMPE' in z for z in pins.pruefe(li)):
        aus.append('Status G ohne Messung in pins.md fällt nicht auf')
    li = pins.Liste()
    li.pin('EV_C').port = 'PTA0'
    if not any('EV_C' in z for z in pins.pruefe(li)):
        aus.append('falscher Portpin fällt nicht auf')
    for name, wie in (('ESP_TX', 'DISPLAY_TX'), ('ESP_RX', 'DISPLAY_RX'), ('DISPLAY_TX', 'ESP_TX'), ('DISPLAY_RX', 'ESP_RX')):
        li = pins.Liste()                               # Leitungen vertauscht: Der Code bedient ESP und Display an festen Pins
        li.pin(name).pin, li.pin(name).port = (getattr(pins.Liste().pin(wie), x) for x in ('pin', 'port'))
        if not any(name in z for z in pins.pruefe(li)):
            aus.append('%s an einem Pin, an dem der Code es nicht bedient, fällt nicht auf' % name)
    li = pins.Liste()
    li.pin('NTC_KAFFEE').port = 'PTD6'
    if 'ADC' not in _wirft(pins.kopf, li, pruefen.HB, art=pins.PinFehler):
        aus.append('Fühler an einem Pin ohne ADC fällt nicht auf')
    li = pins.Liste()
    li.werte = [(n, name, 'G', {}, t) for n, name, _, _, t in li.werte]
    if len(pins.pruefe(li)) < len(li.werte):
        aus.append('Messwert ohne Beleg fällt nicht auf')
    li = pins.Liste()                                   # H4 und Tabelle einzeln umgestellt: Vermutete Werte gelten nie als gemessen
    n = li.werte.index(li.wert('H4'))
    li.werte[n] = li.werte[n][:2] + ('?' if li.werte[n][2] == 'G' else 'G',) + li.werte[n][3:]
    if not any('OR_NTC_BELEGT' in z for z in pins.pruefe(li)):
        aus.append('H4 passt nicht zur Temperaturtabelle und fällt nicht auf')
    with open(pins.PINS_DEF, encoding='utf-8') as d:
        text = d.read()
    # Sicherer Pegel, der die Last einschaltet, bricht schon beim Lesen ab
    neu = re.sub(r'(PIN\s+PUMPE\s+\S+\s+\S+\s+AUS\s+high\s+)0', r'\g<1>1', text)
    with tempfile.NamedTemporaryFile('w', suffix='.def', dir=pruefen.HB, encoding='utf-8') as d:
        d.write(neu)
        d.flush()
        if neu == text or 'ausschalten' not in _wirft(pins.Liste, d.name, art=pins.PinFehler):
            aus.append('gefährlicher Ruhepegel fällt nicht auf')
    return aus


def freigabe(b):
    """Freigabe: bricht ab und nennt jede fehlende Messung; schon eine einzige sperrt"""
    aus, li = [], pins.Liste()
    e = subprocess.run(['python3', os.path.join(pruefen.HAL, 'pins.py'), 'freigabe'], stdout=subprocess.PIPE, text=True)
    fehlt = pins.fehlende(li)
    if fehlt:
        if e.returncode != 1 or not all(z in e.stdout for z in fehlt):
            aus.append('pins.py freigabe meldet nicht alles (Ende %d)' % e.returncode)
        text = _wirft(abbild.freigabe, li, {}, b.sym, ({}, {}))      # bricht vor dem ersten Blick auf den Code ab
        if not all(z in text for z in fehlt):
            aus.append('abbild.py freigabe meldet nicht alles')
        for p in li.pins:
            if p.benutzt and p.status != 'G' and not re.search(r'^\s*%s .*Messung %s' % (p.name, ', '.join(map(str, p.messungen))), e.stdout, re.M):
                aus.append('%s ohne Messnummer gemeldet' % p.name)
    voll = _alles_gemessen()
    if pins.fehlende(voll):
        aus.append('vollständige Liste gilt als unvollständig: %s' % pins.fehlende(voll))
    if fehlt and not _wirft(abbild.freigabe, voll, {}, b.sym, ({}, {})):
        aus.append('Freigabe glaubt der Liste, obwohl pins.md widerspricht')
    for i, p in enumerate(voll.pins):
        for st in 'F?':                                 # F genügt nur der Uhr (pins.py, OHNE_MESSUNG)
            if p.benutzt:
                li = copy.deepcopy(voll)
                li.pins[i].status = st
                if [z.split()[0] for z in pins.fehlende(li)] != ([] if st == 'F' and p.name in ('UHR_SCL', 'UHR_SDA') else [p.name]):
                    aus.append('%s allein, Status %s: sperrt nicht wie verlangt' % (p.name, st))
    for i in range(len(voll.werte)):
        li = copy.deepcopy(voll)
        li.werte[i] = li.werte[i][:2] + ('?',) + li.werte[i][3:]
        if len(pins.fehlende(li)) != 1:
            aus.append('%s allein sperrt nicht' % li.werte[i][0])
    li = copy.deepcopy(voll)
    li.code = [(n, 'fehlt', t) for n, _, t in li.code]
    if li.code and not pins.fehlende(li):
        aus.append('fehlender Code sperrt nicht')
    return aus


# ---------------------------------------------------------------- Abbild
def _bereiche(sym, art='[CK]S_\\w+|CSEG|CONST'):
    """Codebereiche aus der Linkkarte: [(Anfang, erstes Byte dahinter)]"""
    return sorted((sym['s' + n[1:]], sym['s' + n[1:]] + w) for n, w in sym.items() if w and re.fullmatch('l_(%s)' % art, n))


def _teile(b):
    """Programm und Lader noch einmal gebunden, wie abbild.py sie vor dem Zusammensetzen hat: (code, sym, lader)"""
    with tempfile.TemporaryDirectory(dir=pruefen.HB) as ordner:
        rel = [os.path.join(pruefen.HB, os.path.splitext(n)[0] + '.rel') for n in sorted(os.listdir(pruefen.HAL)) if n.endswith(('.c', '.s'))]
        code, sym = abbild.binde(rel + os.environ['OR_KERN'].split(), os.path.join(ordner, 'x'))
        return code, sym, abbild.binde_lader([os.path.join(pruefen.HB, 'ersatzlader.rel')], os.path.join(ordner, 'l'))


def _mit(ab, a, d):
    """Kopie mit den Bytes d ab Adresse a"""
    ab = bytearray(ab)
    ab[a - 0x8000:a - 0x8000 + len(d)] = d
    return ab


def _crc_neu(ab):
    """CRC-32 im Kopf wieder richtig: So fällt nur auf, was die Prüfung selbst ansieht"""
    return _mit(ab, 0x8004, zlib.crc32(bytes(ab[8:0x7800])).to_bytes(4, 'big'))


def abbild_pruefen(b):
    """Prüfbau: Kopf, Sprungtabelle, Reserve, Vektoren, Flash-Einstellungen; startet nicht; jede Abweichung bricht den Bau ab"""
    aus, ab, s = [], b.ab, b.sym
    wort = lambda a: ab[a - 0x8000] << 8 | ab[a - 0x7FFF]                            # noqa: E731
    # Die Grenzen stehen hier noch einmal als Zahl: Wer eine Konstante ändert, soll es merken
    if (abbild.KOPF, abbild.CODE, abbild.GRENZE, abbild.LADER, abbild.LETZTER, abbild.TAFEL) != (0x8000, 0x8028, 0xF700, 0xF800, 0xF800, 0xFFAC):
        aus.append('Aufteilung des Flash geändert')
    if bytes(ab[:4]) != b'R58H' or int.from_bytes(ab[4:8], 'big') != zlib.crc32(bytes(ab[8:0x7800])) or wort(0x8008) != 0x7800 \
            or wort(0x800A) != abbild.VERSION or wort(0x800C) != s['_hal_start'] or wort(0x800E) != 1:
        aus.append('Kopf falsch: %s' % ab[:16].hex())
    ziele = {0xFFD8: 0x8010, 0xFFD0: 0x8013, 0xFFCE: 0x8016, 0xFFCC: 0x8019, 0xFFCA: 0x801C, 0xFFC8: 0x801F, 0xFFC6: 0x8022}
    for v in range(0xFFB0, 0xFFFE, 2):                  # Vektor -> Sprungtabelle -> Verteiler oder Auffangroutine
        z = wort(v)
        if z != ziele.get(v, 0x8025) or ab[z - 0x8000] != 0xCC or wort(z + 1) != s['_hal_isr' if v in ziele else '_hal_falle']:
            aus.append('Vektor 0x%04X führt über 0x%04X nicht ans Ziel' % (v, z))
    soll = {0xFF7F: 0xFE, 0xFFFE: 0xFF, 0xFFFF: 0xFF, 0xFFAC: 0xFF, 0xFFAD: 0xFF}
    soll.update({a: 0xFF for a in range(0xFF6E, 0xFF7F)})
    soll.update({a: K['HAL_FUELL'] for a in range(0xF700, 0xF800)})
    aus += ['0x%04X = %02X statt %02X' % (a, ab[a - 0x8000], w) for a, w in soll.items() if ab[a - 0x8000] != w]
    if len(ab) != 0x8000 or abbild.summe(ab, b.bl) != K['HAL_CRC_SOLL']:
        aus.append('CRC-16 oder Länge falsch')
    eigen = {x for x, y in b.bl for x in range(x, y)}
    if {ab[a - 0x8000] for a in range(0x8028, 0xF800) if a not in eigen} - {K['HAL_FUELL']}:
        aus.append('leerer Flash nicht mit STOP gefüllt')
    bereiche = {x for x, y in _bereiche(s) for x in range(x, y)}
    if eigen != bereiche | set(range(0x8008, 0x8028)) or max(eigen) >= 0xF700:
        aus.append('Codeblöcke und Linkkarte verschieden, oder Code in der Reserve')
    if not _wirft(abbild.pruefe_voll, ab):
        aus.append('Prüfbau gilt als aufspielbar')
    # Freigabeweg nur im Speicher: Trimmwert an beiden Stellen und Startadresse, sonst ändern sich nur die Prüfsummen
    code, sym, lader = _teile(b)
    lcode, lsym = lader
    tafel = s['_hal_tafel']
    if sym != s or abbild.baue(code, s, lader) != ab:
        aus.append('Prüfbau lässt sich nicht nachbauen')
    frei = abbild.baue(code, s, lader, (0x57, 1))
    anders = {0x8000 + i for i in range(0x8000) if frei[i] != ab[i]}
    if [bytes(frei[a - 0x8000:a - 0x7FFE]) for a in (tafel, 0xFFAC)] != [b'\x57\x01'] * 2 or frei[-2] << 8 | frei[-1] != lsym['_lader_start'] \
            or not anders <= set(range(0x8004, 0x8008)) | {0xFFAC, 0xFFAD, 0xFFFE, 0xFFFF} | set(range(tafel, tafel + 4)) \
            or abbild.summe(frei, b.bl) != K['HAL_CRC_SOLL'] or frei != b.mit_trimm((0x57, 1)):
        aus.append('Freigabeabbild verändert mehr als Start, Trimmwert und Prüfsummen')
    # Programm: was nicht zusammenpasst, bricht den Bau ab
    for a, w, text in ((0x8000, 0x12, 'falsche Kennung'), (0x800C, 0x12, 'falscher Start'), (0x800F, 2, 'falscher Aufbau'), (0x8010, 0x20, 'Sprungtabelle ohne JMP'),
                       (0x8012, code[0x8012] ^ 1, 'Sprung am Verteiler vorbei'), (0x8027, code[0x8027] ^ 1, 'Sprung an der Auffangroutine vorbei'),
                       (0xF700, 0x12, 'Code in der Reserve'), (0xF800, 0x12, 'Code im Lader'), (0xFFFE, 0x80, 'Resetvektor im Programm'), (tafel, 0x12, 'Trimmwert im Quelltext')):
        if not _wirft(abbild.baue, code | {a: w}, s, lader):
            aus.append('%s fällt nicht auf' % text)
    # Lader: Flash-Einstellungen, Vektoren, Grenzen
    for a, w, text in ((0xFF7F, 0xFF, 'gesperrter Chip'), (0xFF7F, 0xFC, 'gesperrter Chip'), (0xFF7F, 0xBE, 'veränderter Zugang'), (0xFF7C, 0x7F, 'Schreibschutz'),
                       (0xFF7D, 0x7F, 'EEPROM-Schutz'), (0xFF70, 0x00, 'Zugangsschlüssel'), (0xFFD9, 0x13, 'Vektor am Verteiler vorbei'), (0xFFB1, 0x10, 'unbenutzter Vektor am Verteiler'),
                       (0xFFFF, lcode[0xFFFF] ^ 1, 'falscher Resetvektor'), (0xFFAC, 0x57, 'Trimmwert im Lader'), (0xF7FF, 0x12, 'Lader im Programm'), (0xFF80, 0x12, 'Lader hinter den Einstellungen')):
        if not _wirft(abbild.baue, code, s, (lcode | {a: w}, lsym)):
            aus.append('Lader: %s fällt nicht auf' % text)
    for a in (0xF800, 0xF810, 0xFF6E, 0xFF7F, 0xFFAC, 0xFFAF, 0xFFB0, 0xFFFF):
        if not _wirft(abbild.baue, code, s, ({x: w for x, w in lcode.items() if x != a}, lsym)):
            aus.append('Lader: fehlendes Byte 0x%04X fällt nicht auf' % a)
    if not _wirft(abbild.pruefe_lader, lcode, dict(lsym, _main=0xF900)):
        aus.append('Lader: main() fällt nicht auf')
    # Das fertige Abbild noch einmal für sich, auch wenn jemand es nach dem Bau verändert
    if _wirft(abbild.pruefe_voll, frei, tafel):
        aus.append('gutes Abbild abgelehnt: %s' % _wirft(abbild.pruefe_voll, frei, tafel))
    for text, neu in (('32767 Byte', frei[:-1]), ('gesperrter Chip', _mit(frei, 0xFF7F, b'\xff')), ('Schreibschutz', _mit(frei, 0xFF7C, b'\x7f')),
                      ('Vektor', _mit(frei, 0xFFCF, b'\x17')), ('Resetvektor leer', _mit(frei, 0xFFFE, b'\xff\xff')), ('Resetvektor ins Programm', _mit(frei, 0xFFFE, frei[12:14])),
                      ('Resetvektor in den leeren Lader', _mit(frei, 0xFFFE, b'\xff\x00')), ('Trimmwert fehlt', _mit(frei, 0xFFAC, b'\xff\xff')), ('Trimmwerte verschieden', _mit(frei, 0xFFAC, b'\x58')),
                      ('gekipptes Bit im Code', _mit(frei, 0x9000, bytes([frei[0x1000] ^ 1]))), ('Kennung', _mit(frei, 0x8000, b'\xff')), ('Länge', _crc_neu(_mit(frei, 0x8008, b'\x77\xfc'))),
                      ('Reserve belegt', _crc_neu(_mit(frei, 0xF700, b'\x12'))), ('Start im Kopf', _crc_neu(_mit(frei, 0x800C, b'\x80\x10'))), ('Aufbau', _crc_neu(_mit(frei, 0x800E, b'\0\2')))):
        if not _wirft(abbild.pruefe_voll, neu, tafel):
            aus.append('fertiges Abbild: %s fällt nicht auf' % text)
    # Lage und Speicherplan
    if abbild.lege({'a': 0x1000, 'b': 0x800, 'c': 0x1000}) != {'a': 0x8028, 'c': 0x9028, 'b': 0xA028} or abbild.lege({'a': 0x76D8}) != {'a': 0x8028} \
            or 'fehlen 1 Byte' not in _wirft(abbild.lege, {'a': 0x76D9}) or not _wirft(abbild.lege, {'a': 0x76F}, 0xF800, 0xFF6E):
        aus.append('Lage falsch oder zu großer Code fällt nicht auf')
    echt = {x[2:]: s[x] for x in s if x.startswith('s_CS_')}
    gross = {x[2:]: w for x, w in s.items() if w and re.fullmatch(r'l_([CK]S_\w+|CSEG|CONST)', x)}
    echt = {x: s['s_' + x] for x in gross}
    if _wirft(abbild.pruefe_lage, s, code, echt, gross) or not _wirft(abbild.pruefe_lage, s, code, echt | {min(echt): 0xD001}, gross) \
            or not _wirft(abbild.pruefe_lage, s, code | {abbild.GRENZE - 1: 1}, echt, gross):
        aus.append('Lage neben dem Plan fällt nicht auf')
    for name, wert, text in (('_main', 0x9000, 'main()'), ('l_XINIT', 4, 'Anfangswerte'), ('l_DSEG', 0xD0, 'Zero Page'), ('l_XSEG', 0xE00, 'RAM im Stapel')):
        if not _wirft(abbild.pruefe_map, dict(s, **{name: wert})):
            aus.append('%s fällt nicht auf' % text)
    if not _wirft(abbild.lies_ihx, ':0180000001FE'[:-2] + '7E\n:01800000027D\n:00000001FF\n'):
        aus.append('doppelt belegte Adresse fällt nicht auf')
    # Nichts Aufspielbares liegt herum, und unsere eigenen Lader nehmen den Prüfbau nicht an
    liegt = [n for n in os.listdir(pruefen.HB) if n.lower().endswith(('.s19', '.bin', '.ihx', '.hex', '.srec', '.elf'))]
    if liegt:
        aus.append('aufspielbare Datei im Prüfbau: %s' % liegt)
    if not _wirft(lade, os.path.join(pruefen.HB, 'pruefbau.pruef'), art=LadeFehler):
        aus.append('werkzeuge/s08 liest den Prüfbau wie ein fertiges Abbild')
    return aus


def dateien(b):
    """Freigabe im Speicher und auf der Platte: beide Dateien und Beschreibung, jede Veränderung fällt beim Zurücklesen auf"""
    aus = []
    code, sym, lader = _teile(b)
    voll = _alles_gemessen()
    if 'Ersatz-Lader' not in _wirft(_freigabe_ohne_pinliste, voll, code, sym, lader):
        aus.append('Freigabe nimmt den Ersatz-Lader der Tests')
    lader = lader[0] | {0xFFAE: 1}, lader[1]            # so tun, als wäre es ein echter
    ab = _freigabe_ohne_pinliste(voll, code, sym, lader)
    text = abbild.s19_text(ab)
    if abbild.lies_s19(text) != bytes(ab) or not _wirft(abbild.lies_s19, text.replace('S9', 'S5')) or not _wirft(abbild.lies_s19, text.replace('\nS1', '\nS2', 1)) \
            or not _wirft(abbild.lies_s19, text[:60] + ('0' if text[60] != '0' else '1') + text[61:]):
        aus.append('.s19 liest sich nicht zurück, oder ein Fehler darin fällt nicht auf')
    saetze = text.split()
    for z in saetze[1:-1]:                              # Loch an jeder Stelle, auch im Lader und in der Tafel ab FFAC (Löschprüfung, W3)
        if not _wirft(abbild.lies_s19, text.replace(z + '\n', '')):
            aus.append('.s19: fehlender Satz ab 0x%s fällt nicht auf' % z[4:8])
            break
    phrase = [z for z in saetze if z[:2] == 'S1' and int(z[4:8], 16) <= 0xFF78 < int(z[4:8], 16) + 32]
    if len(saetze) != 1026 or saetze[-1][:8] != 'S903%04X' % lader[1]['_lader_start'] or len(phrase) != 1 or 'FF' * 7 + 'FE' not in phrase[0]:
        aus.append('.s19: Sätze, Startadresse oder die Phrase FF78..FF7F falsch')
    chip = abbild.trimm_chip(pins.Liste())              # steht im Beleg, bei jedem Nachbau eine andere
    if not re.fullmatch('[0-9A-F]{4}', chip):
        aus.append('Chip des Trimmwerts falsch')
    ohne = copy.deepcopy(voll)
    ohne.werte = [(n, name, st, {k: w for k, w in x.items() if k != 'beleg'}, t) for n, name, st, x, t in ohne.werte]
    if not _wirft(abbild.trimm_chip, ohne):
        aus.append('Trimmwert ohne Chipnummer im Beleg fällt nicht auf')

    def schreibe(ordner):
        j = abbild.beschreibung(ab, code, sym, lader, chip)
        for n, roh in zip(abbild.DATEIEN, (text.encode(), bytes(ab[:0x7800]), json.dumps(j).encode())):
            with open(os.path.join(ordner, n), 'wb') as d:
                d.write(roh)
        return j
    with tempfile.TemporaryDirectory(dir=pruefen.HB) as ordner:
        j = schreibe(ordner)
        gelesen, _ = abbild.lies_freigabe(ordner)
        if gelesen != bytes(ab) or j['app']['laenge'] != 30720 or j['crc'] != '%08X' % zlib.crc32(bytes(ab[8:0x7800])) or j['lader'] != 1 or j['trimm_chip'] != chip:
            aus.append('Beschreibung falsch: %s' % j)
        for n in abbild.DATEIEN[:2]:                    # ein Byte in jeder Datei, dann beide zusammen aus einem anderen Bau
            schreibe(ordner)
            pfad = os.path.join(ordner, n)
            with open(pfad, 'rb') as d:
                roh = bytearray(d.read())
            roh[5000] ^= 1
            with open(pfad, 'wb') as d:
                d.write(roh)
            if not _wirft(abbild.lies_freigabe, ordner):
                aus.append('verändertes %s fällt nicht auf' % n)
        aus += _unlesbar(ordner, schreibe)
        for a in (0xF800, 0xF900, 0xFF80, 0xFFAC, 0xFFAF):   # Lader verändert, .s19 in sich richtig: Nur die Summen in der Beschreibung merken es
            schreibe(ordner)
            with open(os.path.join(ordner, abbild.DATEIEN[0]), 'w') as d:
                d.write(abbild.s19_text(_mit(ab, a, bytes([ab[a - 0x8000] ^ 1]))))
            if not _wirft(abbild.lies_freigabe, ordner):
                aus.append('veränderter Lader bei 0x%04X fällt nicht auf' % a)
        j = schreibe(ordner)
        for teil, name in ((j['lader_teil'], 'crc'), (j['lader_teil'], 'sha256'), (j['lader_teil'], 'laenge'), (j['trimm'], 'icstrm'), (j, 'trimm_chip'), (j, 'version'), (j, 'lader'), (j['app'], 'sha256'), (j['voll'], 'sha256'), (j['voll'], 'flash_sha256'), (j, 'crc'), (j, 'version_zahl')):
            alt, teil[name] = teil[name], 0
            with open(os.path.join(ordner, abbild.DATEIEN[2]), 'w') as d:
                json.dump(j, d)
            teil[name] = alt
            if not _wirft(abbild.lies_freigabe, ordner):
                aus.append('falsches %s in der Beschreibung fällt nicht auf' % name)
    return aus


def _unlesbar(ordner, schreibe):
    """Fehlende, leere und verstümmelte Dateien: F2 fängt nur BauFehler"""
    aus = []
    for n in abbild.DATEIEN:
        for roh in (None, b'', b'\xff\xfe\x00', b'{}', b'S1\n'):
            schreibe(ordner)
            pfad = os.path.join(ordner, n)
            os.remove(pfad)
            if roh is not None:
                with open(pfad, 'wb') as d:
                    d.write(roh)
            if not _wirft(abbild.lies_freigabe, ordner):
                aus.append('%s mit Inhalt %s fällt nicht auf' % (n, roh))
    return aus


def _freigabe_ohne_pinliste(liste, code, sym, lader):
    """abbild.freigabe() mit einer erfundenen Liste: Nur der Abgleich mit pins.md entfällt, die Fehlliste gilt weiter"""
    alt, pins.pruefe = pins.pruefe, lambda li: []
    try:
        return abbild.freigabe(liste, code, sym, lader)
    finally:
        pins.pruefe = alt


# ---------------------------------------------------------------- Register und Konstanten
def register(b):
    """Jede Registeradresse gleicht dem Handbuch; Takt, Baudrate, Frist und Zeitgeber rechnerisch richtig"""
    aus = []
    with open(RM, encoding='utf-8') as d:
        rm = dict(reversed(z.split()[:2]) for z in d if not z.startswith('#') and z.strip())
    eigen = pruefen.register()
    aus += ['%s = 0x%04X, Handbuch: %s' % (n, a, rm.get(n)) for n, a in eigen.items() if int(rm.get(n, '0'), 16) != a or n not in rm]
    if len(eigen) < 70:
        aus.append('hal_reg.h nicht lesbar')
    bus = 18_432_000
    if bus / 16 / K['HAL_SCI_SBR'] != 115200:
        aus.append('Baudrate')
    if (K['HAL_MTIM_MOD'] + 1) * 128 * 1000 != bus:
        aus.append('Zeitgeber nicht 1 ms')
    fclk = bus / 1e6 / ((K['HAL_FCLKDIV'] & 0x3F) + 1)
    if not (0.8 <= fclk * 0.98 and fclk * 1.02 <= 1.05):                            # DS Tab. 13, Takt ±2 %
        aus.append('NVM-Takt %.3f MHz' % fclk)
    kurz, lang = K['HAL_WDOG_FRIST'] / 1.25, K['HAL_WDOG_FRIST'] / 0.67             # LPO nach DS Tab. 7
    if kurz < 30 or lang > 60:
        aus.append('Watchdogfrist %.0f..%.0f ms' % (kurz, lang))
    return aus


# ---------------------------------------------------------------- Disassembler werkzeuge/s08
def _abbild(ab, start, einspruenge=()):
    ab = bytearray(ab)
    ab[0x7FFE:] = start.to_bytes(2, 'big')
    frei = [v for v in range(0xFFB0, 0xFFFE, 2) if v not in abbild.NOETIG]           # unbenutzte Vektoren, nur hier im Speicher
    if len(einspruenge) > len(frei):
        raise RuntimeError('mehr Ziele (%d) als unbenutzte Vektoren (%d)' % (len(einspruenge), len(frei)))
    for v, z in zip(frei, einspruenge):
        ab[v - 0x8000:v - 0x7FFE] = z.to_bytes(2, 'big')
    a = Abbild()
    a.setze(0x8000, bytes(ab), 'Prüfbau')
    return a


def rts_verteiler(v, ab):
    """SDCC springt bei großen switch über RTS: zwei Tabellen (low, high), der Disassembler kennt diese Form nicht."""
    ziele, tabellen = set(), set()
    for f in v.bef.values():
        if f.name != 'RTS' or ab.lies(f.adr - 1) != 0x88 or ab.lies(f.adr - 2) != 0x8A:    # PULH, PULX, RTS
            continue
        t = [g.offs for a in range(f.adr - 16, f.adr) if (g := v.bef.get(a)) and g.name == 'LDA' and g.modus == 'IX2']
        if len(t) != 2:
            continue
        unten, oben = t if t[0] < t[1] else t[::-1]
        n = oben - unten
        paare = [(ab.lies(t[0] + i), ab.lies(t[1] + i)) for i in range(n)]
        # Welche Tabelle das hohe Byte hält, zeigt sich daran, dass alle Ziele hinter den Tabellen in derselben Funktion liegen
        for hi, lo in ((0, 1), (1, 0)):
            z = {p[hi] << 8 | p[lo] for p in paare}
            if all(oben + n <= x < oben + n + 0x400 for x in z):
                ziele |= z
                tabellen |= set(range(unten, oben + n))
    return sorted(ziele), tabellen


def verfolge(b):
    start = b.sym['_hal_start']
    ab = _abbild(b.ab, start)
    v = Verfolger(ab)
    ziele, tabellen = rts_verteiler(v, ab)
    v = Verfolger(_abbild(b.ab, start, ziele))
    for t in v.tabellen:
        tabellen |= set(range(t.von, t.bis))
    return ab, v, tabellen, ziele


def _wo(b, a):
    return max(((v, n) for n, v in b.sym.items() if n.startswith('_') and 0x8000 <= v <= a), default=(0, 'vor dem ersten Namen'))[1]


def _modul(b, a):
    """Modul, in dessen Bereich a liegt. Statische Funktionen und Funktionen ohne Aufrufer lassen sich nur so finden"""
    return next((n[4:] for n, w in b.sym.items() if n.startswith('l_CS_') and w and b.sym['s' + n[1:]] <= a < b.sym['s' + n[1:]] + w), 'Bibliothek').lstrip('_')


def _nvm(stellen, text):
    """Der Flash-Baustein im Programm: Befehle gibt nur hal_eeprom.c, und zwar nur Löschen (12) und Programmieren (11) im EEPROM (RM S. 95 f.).
    stellen: {Register: schreibende Module}, text: Quelltext von hal_eeprom.c. Den Flash selbst schützt dazu FPROT (soll, Wächter in hal_wacht.c)."""
    aus = ['NVM-Register 0x%04X schreibt %s' % (a, sorted(m)) for a, m in sorted(stellen.items()) if 0x3020 <= a <= 0x302F and m != {'hal_eeprom'}]
    aus += ['NVM-Register 0x%04X wird beschrieben' % a for a in stellen if 0x3020 <= a <= 0x302F and a not in (0x3020, 0x3022, 0x3026, 0x3028, 0x302A, 0x302B)]
    text = re.sub(r'//.*', '', text)
    codes = {n: int(w, 0) for n, w in re.findall(r'#define (BEFEHL_\w+) (\w+)', text)}
    rufe = re.findall(r'(?<!static void )\bbefehl\((.*?)\)', text)
    felder = re.findall(r'(?<!static void )\bfeld\((\d), (.*?)\);', text)
    if set(codes.values()) != {0x11, 0x12} or not rufe or set(rufe) != set(codes):
        aus.append('andere NVM-Befehle als EEPROM löschen und programmieren: %s, %s' % (codes, rufe))
    if '#define EEPROM 0x3100u' not in text or [w for n, w in felder if n == '0'] != ['b, 0'] or [w for n, w in felder if n == '1'] != ['(uint8_t)(EEPROM >> 8), adr']:
        aus.append('NVM-Befehl mit einer Adresse außerhalb des EEPROM: %s' % felder)
    if text.count('NVM_FCCOB') != 3:
        aus.append('NVM-Befehl an feld() vorbei')
    return aus


def lader_gleich(b):
    """Der Lader im Abbild ist Byte für Byte der, den pruefen_lader.py prüft (lader/bauen.py), alle Gegenproben aus"""
    code, sym, _ = _teile(b)
    with tempfile.TemporaryDirectory(dir=pruefen.HB) as ordner:
        lader = abbild.binde_lader([os.path.join(pruefen.HB, 'lader.rel')], os.path.join(ordner, 'l'))
    sys.path.insert(0, os.path.join(pruefen.R, 'lader'))
    import bauen
    ab = abbild.baue(code, sym, lader, (0x57, 1))
    aus = []
    for text, soll in [('', bauen.baue()[0])] + [('Gegenprobe ' + n, bauen.baue(n)[0]) for n in bauen.schalter()[:2]]:
        gleich = _mit(ab, 0xFFAC, b'\xff\xff')[0x7800:] == soll
        if gleich != (not text):
            aus.append('%s fällt nicht auf' % text if text else 'Lader im Abbild und geprüfter Lader sind verschieden')
    return aus


def disassembler(b):
    """Disassembler werkzeuge/s08: jedes Byte erklärt, keine unbekannten Befehle, Schreibzugriffe nur auf erwartete Register und Stellen"""
    aus = []
    ab, v, tabellen, _ = verfolge(b)
    aus += ['kein Befehl bei 0x%04X (%s)' % (a, _wo(b, a)) for a, _, _ in v.stoerung]
    aus += ['offener Sprung bei 0x%04X (%s)' % (a, _wo(b, a)) for a in v.offen]
    if v.ausserhalb:
        aus.append('Aufruf außerhalb des Flash')
    da = {a for f in v.bef.values() for a in range(f.adr, f.ende)} | tabellen
    # Nicht erreicht: nur was hinter einem Aufruf ohne Rückkehr steht. Auch das muss gültiger Code ohne Registerzugriff sein.
    rest, bloecke = [], 0
    bereiche = _bereiche(b.sym, r'CS_\w+|CSEG')
    if len(bereiche) < 17:                                                           # je Modul einer, dazu die Bibliothek
        aus.append('nur %d Codebereiche gefunden' % len(bereiche))
    for a, bis in bereiche:
        while a < bis:
            if a in da:
                a += 1
                continue
            f = dekodiere(ab.lies, a)
            if f is None or any(x[1] != 'r' and not 0x40 <= x[0] < 0x1040 for x in f.zugriffe()):
                aus.append('0x%04X (Modul %s): Code ohne Aufrufer, der Register schreibt, oder kein Code' % (a, _modul(b, a)))
                break
            rest.append(f)
            bloecke += len(f.roh)
            a = f.ende
    if bloecke > 32:
        aus.append('%d Byte Code nie erreicht, zuletzt 0x%04X (Modul %s)' % (bloecke, rest[-1].adr, _modul(b, rest[-1].adr)))
    if any(f.name in ('STOP', 'WAIT', 'BGND') for f in v.bef.values()):
        aus.append('STOP, WAIT oder BGND im Programm')
    # Schreibzugriffe über feste Adressen und über Zeiger mit bekanntem Wert
    w = Werte(v)
    erlaubt = pruefen.ERLAUBT | {0x3033, 0x3035}                                    # zweite Hälfte der 16-Bit-Register
    stellen = {}
    for z in w.zugriffe:
        if z.art == 'w' and not 0x40 <= z.ziel < 0x1040:
            stellen.setdefault(z.ziel, set()).add('Modul hal_uhr' if _modul(b, z.adr) == 'hal_uhr' else _wo(b, z.adr))
            if z.ziel not in erlaubt:
                aus.append('0x%04X (%s) schreibt auf 0x%04X' % (z.adr, _wo(b, z.adr), z.ziel))
    module = {}
    for z in w.zugriffe:
        if z.art == 'w':
            module.setdefault(z.ziel, set()).add(_modul(b, z.adr))
    with open(os.path.join(pruefen.HAL, 'hal_eeprom.c'), encoding='utf-8') as d:
        text = d.read()
    aus += _nvm(module, text)
    for name, m, t in (('Befehl aus fremdem Modul', {**module, 0x3026: {'hal_eeprom', 'or_kern'}}, text),
                       ('EEPROM-Schutz', {**module, 0x3029: {'hal_eeprom'}}, text), ('Flash-Sektor löschen', module, text.replace('LOESCHEN 0x12', 'LOESCHEN 0x0A')),
                       ('Flash-Adresse', module, text.replace('EEPROM 0x3100u', 'EEPROM 0x8000u')), ('alles löschen', module, text + 'x = befehl(0x08);')):
        if not _nvm(m, t):
            aus.append('%s fällt nicht auf' % name)
    if w.vielleicht:
        aus.append('Zeiger in den Registerbereich: %s' % ['0x%04X' % x[0] for x in w.vielleicht])
    start, sicher, ausgang, fuettern = '_hal_start', '_hal_sicher', '_hal_ausgang', '_hal_wdog_fuettern'
    soll = {0x3032: {fuettern}, 0x3033: {fuettern}, 
            0x3040: {'_hal_takt_start'}, 0x3041: {'_hal_takt_start'}, 0x3039: {'_hal_takt_start'}, 0x3028: {'_hal_nvm_start'},
            0x3020: {'_hal_nvm_start'}, 0x300E: {'_hal_uart_start'}}
    # Jede SCI richtet nur ihre eigene Funktion ein, C2 schalten dazu Hauptprogramm und Verteiler, D schreibt nur der Verteiler
    for basis, eigen in ((0x3080, '_hal_anz_start'), (0x3088, '_hal_esp_start')):
        soll.update({basis + i: {eigen} for i in (0, 1, 2, 5, 6)})
        soll.update({basis + 3: {eigen, '_hal_uart_takt', '_hal_isr'}, basis + 7: {'_hal_isr'}})
    soll.update({a: {'_or_mini_senden'} for a in (0x3091, 0x3093, 0x3097)})          # SCI2, Shot-Timer: nur ein Byte, im Leerlauf wieder aus
    soll[0x3093] = {'_or_mini_senden', '_hal_warte_takt'}
    soll.update({a: set() for a in (0x3090, 0x3092, 0x3095, 0x3096)})
    soll.update({a: {start, sicher, ausgang} for a in list(range(8)) + list(range(0x30B0, 0x30B8))})
    soll[0x30B0] = soll[0x30B0] | {'Modul hal_uhr'}                                  # Port A, Pins 2 und 3 über die Richtung (Open Drain), v_uhr prüft es
    soll.update({a: set() for a in (0x3004, 0x3030, 0x3031, 0x3034, 0x3035)})         # Watchdog und SOPT1 stellt nur der Lader
    for a, namen in soll.items():
        if stellen.get(a, set()) != namen:
            aus.append('0x%04X wird geschrieben in %s, erwartet %s' % (a, sorted(stellen.get(a, ())), sorted(namen)))
    # Füttern: genau zwei Rufer (Hauptschleife und Prüfsumme beim Start)
    rufer = {_wo(b, f.adr) for f in v.bef.values() if f.name in ('JSR', 'BSR') and f.ziel == b.sym[fuettern]}
    if rufer != {'_haupt', '_hal_wacht_start'}:
        aus.append('Watchdog bedient von %s' % sorted(rufer))
    return aus


def stapel(b):
    """Tiefster Stapel aus dem Aufrufgraphen, als obere Grenze: (Hauptprogramm, tiefste Interruptroutine samt 5 Byte Rettung)"""
    _, v, _, ziele = verfolge(b)
    verteiler = {f.adr: ziele for f in v.bef.values() if f.name == 'RTS' and ziele and f.adr < min(ziele)
                 and _wo(b, f.adr) == _wo(b, min(ziele)) and v.ab.lies(f.adr - 1) == 0x88 and v.ab.lies(f.adr - 2) == 0x8A}
    fertig = {}

    def tiefe(start, weg=()):
        if start in fertig:
            return fertig[start]
        if start in weg:
            raise RuntimeError('Rekursion über %s' % _wo(b, start))
        best, offen, gesehen = 0, [(start, 0)], {}
        while offen:
            a, t = offen.pop()
            if gesehen.get(a, -1) >= t:
                continue
            if t > 300:
                raise RuntimeError('Stapel wächst in %s' % _wo(b, a))
            gesehen[a] = t
            f = v.bef[a]
            n = f.name
            t += {'PSHA': 1, 'PSHX': 1, 'PSHH': 1, 'PULA': -1, 'PULX': -1, 'PULH': -1}.get(n, 0)
            if n == 'AIS':
                t -= f.imm - 256 if f.imm & 0x80 else f.imm
            if n == 'TXS':
                t = 0                                                                 # nur im Start
            best = max(best, t)
            if n in ('JSR', 'BSR'):
                best = max(best, t + 2 + tiefe(f.ziel, weg + (start,)))
            if a in verteiler:
                offen += [(z, t - 2) for z in verteiler[a]]
                continue
            offen += [(z, t) for z in v.folge(f)]
        fertig[start] = best
        return best
    return tiefe(b.sym['_hal_start']), tiefe(b.sym['_hal_isr']) + 5


# ---------------------------------------------------------------- ucsim
def ucsim(b):
    """ucsim: Start und Watchdogbedienung in der Frist, Ausgänge und sicherer Zustand wie im eigenen Modell"""
    aus = []
    ab = b.mit_trimm()
    # Kleines Treiberprogramm im RAM: ruft hal_ausgang() mit allen Kombinationen auf, die der Kern erlaubt
    werte = [0, 1 | 4, 1 | 8, 1 | 4 | 2, 16, 32, 1 | 4 | 16, 1 | 8 | 32, 0x40]
    prog = b''
    for w in werte:
        prog += bytes((0xA6, w, 0xCD)) + b.sym['_hal_ausgang'].to_bytes(2, 'big') + b'\xC7\x20\x00'          # LDA #w, JSR, STA 0x2000
    prog += b'\xCD' + b.sym['_hal_wdog_fuettern'].to_bytes(2, 'big') + b'\xC7\x20\x00' + b'\xA6\x07\xCC' + b.sym['_hal_sicher'].to_bytes(2, 'big')
    setzen = lambda a, d: ['set mem rom 0x%04x %s' % (a + i, ' '.join('0x%02x' % x for x in d[i:i + 16])) for i in range(0, len(d), 16)]   # noqa: E731
    z = [s for i in range(0, 0x8000, 16) if ab[i:i + 16] != bytes([K['HAL_FUELL']]) * 16 for s in setzen(0x8000 + i, ab[i:i + 16])]
    z += ['reset', 'set mem rom 0x3039 0x20', 'break rom w 0x3030', 'break rom w 0x3004', 'break 0x%04x' % b.sym['_haupt']] + ['run', 'state'] * 3
    z += ['dump /h rom 0x0000 0x0007', 'dump /h rom 0x30b0 0x30b7'] + setzen(0x600, prog) + ['break rom w 0x2000', 'pc 0x600']
    z += ['run', 'dump /h rom 0x0000 0x0007', 'dump /h rom 0x30b0 0x30b7'] * len(werte)
    z += ['break rom w 0x3033', 'run', 'state', 'run', 'state', 'run', 'break rom w 0x%04x' % K['HAL_M_ZAHL'], 'run',
          'dump /h rom 0x0000 0x0007', 'dump /h rom 0x30b0 0x30b7', 'dump /h rom 0x%04x 0x%04x' % (K['HAL_M_GRUND'], K['HAL_M_GRUND'] + 1), 'quit']
    e = subprocess.run(['ucsim_m68hc08', '-t', 'HCS08', '-q', '-b'], input='\n'.join(z) + '\n', stdout=subprocess.PIPE,
                       stderr=subprocess.DEVNULL, text=True, timeout=20).stdout
    ucsim.text = e
    takte = [int(x) for x in re.findall(r'Total time since last reset=.*\((\d+) clks\)', e)]
    zeilen = re.findall(r'0x([0-9a-f]{4})((?: [0-9a-f]{2}){1,8}) ', e)                 # das Echo der Eingabe kann davor stehen
    bild = [(int(a, 16), bytes.fromhex(d.replace(' ', ''))) for a, d in zeilen]
    if len(takte) != 5:
        return ['ucsim: %d von 5 Zeitmarken' % len(takte)]
    if takte[0] >= 128 or takte[1] >= 128:
        aus.append('Watchdog oder SOPT1 erst nach %s Takten' % takte[:2])
    if not 0 < takte[4] - takte[3] <= 16:
        aus.append('zwischen den Auffrischworten %d Takte' % (takte[4] - takte[3]))
    # Dieselben Schritte im eigenen Modell
    c = b.chip()
    start = []
    c.hake(b.sym['_haupt'], lambda k: start.append((k.t, bytes(k.port), bytes(k.oe))))
    c.laufe(30)
    soll = [start[0][1:]]
    for w in werte:
        c.i = 1
        c.rufe(b.sym['_hal_ausgang'], w)
        soll.append((bytes(c.port), bytes(c.oe)))
    ist = [(bild[i][1], bild[i + 1][1]) for i in range(0, 2 * len(soll), 2)]
    aus += ['Ausgang %s: ucsim %s, Modell %s' % ('Start' if not i else hex(werte[i - 1]), x, y) for i, (x, y) in enumerate(zip(ist, soll)) if x != y]
    if bild[-3][1] != soll[0][0] or bild[-2][1] != soll[0][1] or bild[-1][1] != b'\x07\xf8':
        aus.append('sicherer Zustand in ucsim: %s' % (bild[-3:],))
    if abs(takte[2] / start[0][0] - 1) > 0.25:                                        # ucsim zählt einzelne Befehle anders als das Handbuch
        aus.append('Dauer bis haupt(): ucsim %d, Modell %d Takte' % (takte[2], start[0][0]))
    return aus


def kennlinie(b):
    """Kennlinie: Tabelle passt zu den Messpunkten, falsche Punkte brechen ab, ganzer Hosttest auch mit anderen Fühlern grün"""
    e = subprocess.run(['python3', os.path.join(pruefen.HAL, '..', 'test', 'ntc_test.py')], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return [] if e.returncode == 0 else [e.stdout[-600:]]


ALLE = ['pinliste', 'freigabe', 'abbild_pruefen', 'dateien', 'lader_gleich', 'register', 'disassembler', 'ucsim', 'kennlinie']


# ---------------------------------------------------------------- Größe
def groesse(b, masse):
    """Druckt die Größe und liefert Fehler, wenn etwas nicht passt."""
    s = b.sym
    aus = []
    zp, x = abbild.pruefe_map(s)
    flash = sum(y - x for x, y in b.bl)
    haupt, isr = stapel(b)
    platz = K['HAL_STAPEL_OBEN'] + 1 - (K['HAL_WAECHTER'] + 16)
    ram = (zp - 0x40) + (x - 0x100) + haupt + isr + 21
    platz_flash = abbild.GRENZE - abbild.KOPF
    flash += abbild.SUMME_AB - abbild.KOPF              # Kennung und CRC-32 stehen in keinem Block
    print('Flash     %5d von %5d Byte (%d %%), noch %d frei; dahinter %d Reserve und 2048 Lader' % (
        flash, platz_flash, flash * 100 // platz_flash, abbild.GRENZE - b.bl[-1][1], K['HAL_RESERVE']))
    print('RAM       %5d von  4096 Byte: Daten %d, Stapel %d, Wächter und Merker 21' % (ram, zp - 0x40 + x - 0x100, haupt + isr))
    print('Zero Page %5d von   192 Byte' % (zp - 0x40))
    print('Stapel    %5d von %5d Byte: Hauptprogramm höchstens %d (gemessen %d), Interrupt %d' % (haupt + isr, platz, haupt, masse['stapel'], isr))
    print('Interrupts höchstens %d Bustakte (%.0f us) gesperrt, ein UART-Byte dauert 1600; Watchdog spätestens nach %.1f ms bedient, Frist 32' % (
        masse['max_i'], masse['max_i'] / 18.432, masse['fuettern']))
    print('Leitungen beide voll: längste Interruptkette %d Bustakte, %.0f %% der Rechenzeit; ein Zeichen wartet höchstens %d. Alle Quellen zugleich: %d' % (
        masse['kette'], 100 * masse['isr_last'], masse['warten'], masse['alle']))
    print('Längster Takt %.1f von 10 ms' % masse['takt'])
    if b.bl[-1][1] > abbild.GRENZE or masse['stapel'] > haupt or haupt + isr > platz // 2:
        aus.append('Speicher reicht nicht oder Stapelrechnung falsch')
    return aus
