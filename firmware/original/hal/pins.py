#!/usr/bin/env python3
"""Pinliste der HAL (pins.def): prüfen, übersetzen, freigeben.

  pins.py kopf <Ausgabeordner> [--def Datei] [--gegenprobe NAME]   hal_pins.h, hal_pins.inc, hal_reg.inc, hal_konst.inc
  pins.py freigabe [--def Datei]                                   Ende 1 und Liste, solange eine Messung fehlt

Setzt nie selbst einen Status. Steht in pins.def mehr als in docs/originalplatine/pins.md, bricht jeder Bau ab.
"""
import os
import re
import sys

HIER = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HIER, '..', '..', '..'))
PINS_DEF = os.path.join(HIER, 'pins.def')
PINS_MD = os.path.join(REPO, 'docs', 'originalplatine', 'pins.md')
NTC_TABELLE = os.path.join(HIER, '..', 'kern', 'or_ntc_tabelle.h')
PORTS = 'ABCDEFGH'
RANG = {'?': 0, 'F': 1, 'G': 2}
RICHTUNGEN = {'AUS', 'EIN', 'EIN_PU', 'ADC', 'UART', 'UART_PU', 'I2C', 'FEST', 'FTM', '?'}
# Ausgänge, die der Kern schaltet (or_kern.h). LAMPE ist die Status-LED, alle anderen sind Lasten.
KERN_AUSGANG = {'PUMPE': 'OR_A_PUMPE', 'EV_C': 'OR_A_EV_C', 'EV_R': 'OR_A_EV_R', 'EV_TAN': 'OR_A_EV_TAN',
                'SSR_KAFFEE': 'OR_A_SSR_KAFFEE', 'SSR_DAMPF': 'OR_A_SSR_DAMPF', 'LAMPE': 'OR_A_LAMPE'}
# ADC-Kanal je Portpin (Spalte „Funktionen“ in pins.md; pruefe() vergleicht beides)
ADP = {'PTA0': 0, 'PTA1': 1, 'PTA6': 2, 'PTA7': 3, 'PTB0': 4, 'PTB1': 5, 'PTB2': 6, 'PTB3': 7,
       'PTC0': 8, 'PTC1': 9, 'PTC2': 10, 'PTC3': 11}
# Hier gibt der Chip oder der Code den Pin vor. Zeigt eine Messung etwas anderes, muss der Code geändert werden, nicht nur die Liste.
FEST = {'DISPLAY_TX': 'PTB1', 'DISPLAY_RX': 'PTB0', 'ESP_TX': 'PTC7', 'ESP_RX': 'PTC6', 'RESET': 'PTA5', 'BKGD': 'PTA4', 'UHR_SCL': 'PTA3', 'UHR_SDA': 'PTA2',
        'SONDE_SPEISUNG': 'PTB4'}
# Was benutzt werden darf, obwohl es nur auf dem Foto verfolgt ist (F). Nur die Uhr, aus drei Gründen: Ihre Pins sind echte Open-Drain-
# Ausgänge und werden nie nach high getrieben, arbeiten also gegen nichts. Alle Lasten hängen an anderen, gemessenen Pins. Und antwortet
# dort keine Uhr, läuft die Maschine ohne sie. Ein Pin mit „?“ bleibt auch hier gesperrt.
OHNE_MESSUNG = {'I2C'}


class PinFehler(Exception):
    pass


class Pin:
    def __init__(self, f, zeile):
        if len(f) < 9:
            raise PinFehler('Zeile %d: PIN braucht 8 Angaben und eine Bemerkung' % zeile)
        (self.name, self.pin, self.port, self.richtung, self.aktiv, self.sicher, self.einsatz, self.status,
         mess), self.text = f[:9], ' '.join(f[9:])
        self.messungen = [] if mess == '-' else [int(n) for n in mess.split(',')]
        wo = 'Zeile %d (%s)' % (zeile, self.name)
        if self.richtung not in RICHTUNGEN or self.aktiv not in ('high', 'low', '-', '?') \
                or self.einsatz not in ('benutzt', 'gesperrt') or self.status not in RANG:
            raise PinFehler('%s: unbekannte Angabe' % wo)
        if self.benutzt and self.richtung == 'AUS':
            if self.aktiv not in ('high', 'low') or self.sicher != ('0' if self.aktiv == 'high' else '1'):
                raise PinFehler('%s: Der sichere Pegel muss die Last ausschalten' % wo)
        if self.status != 'G' and not self.messungen:
            raise PinFehler('%s: ohne Messnummer' % wo)

    benutzt = property(lambda s: s.einsatz == 'benutzt')
    belegt = property(lambda s: s.status == 'G' or s.status == 'F' and s.richtung in OHNE_MESSUNG)
    eindeutig = property(lambda s: '/' not in s.port)
    p = property(lambda s: s.port[2])
    maske = property(lambda s: 1 << int(s.port[3]))


class Liste:
    def __init__(self, pfad=PINS_DEF):
        self.pins, self.werte, self.code = [], [], []
        with open(pfad, encoding='utf-8') as d:
            for nr, z in enumerate(d, 1):
                f = z.split('#', 1)[0].split()
                if not f:
                    continue
                if f[0] == 'PIN':
                    self.pins.append(Pin(f[1:], nr))
                elif f[0] == 'WERT' and len(f) > 3 and f[3] in RANG:
                    self.werte.append((f[1], f[2], f[3], dict(re.findall(r'(\w+)=(\S+)', z)), ' '.join(f[4:])))
                elif f[0] == 'CODE' and len(f) > 2 and f[2] in ('fehlt', 'fertig'):
                    self.code.append((f[1], f[2], ' '.join(f[3:])))
                else:
                    raise PinFehler('Zeile %d: %s' % (nr, z.strip()))
        doppelt = set()
        for p in self.pins:
            if p.eindeutig and p.port in doppelt:
                raise PinFehler('%s kommt zweimal vor' % p.port)
            doppelt.add(p.port)

    def pin(self, name):
        return next(p for p in self.pins if p.name == name)

    def wert(self, nr):
        return next(w for w in self.werte if w[0] == nr)


def lies_pins_md(pfad=PINS_MD):
    """Tabelle „Alle 44 Pins“ und die Nummern der Messliste."""
    pins, nummern = {}, set()
    with open(pfad, encoding='utf-8') as d:
        for z in d:
            m = re.match(r'^\|\s*(\d+)\s*\|\s*(PT[A-H]\d)[^|]*\|[^|]*\|[^|]*\|\s*\**([GF?])\**', z)
            if m:
                pins[int(m.group(1))] = (m.group(2), m.group(3))
                continue
            m = re.match(r'^\|\s*\**(\d+)\**\s*\|[^|]*\|[^|]*\|[^|]*\|\s*$', z)
            if m:
                nummern.add(int(m.group(1)))
    if len(pins) < 30 or len(nummern) < 25:
        raise PinFehler('pins.md nicht lesbar: %d Pins, %d Messungen' % (len(pins), len(nummern)))
    return pins, nummern


def pruefe(liste, md=PINS_MD):
    """Fehler der Liste selbst. Jeder davon stoppt auch den Prüfbau."""
    pins, nummern = lies_pins_md(md)
    aus = []
    for p in liste.pins:
        nrn, ports = [int(n) for n in p.pin.split('/')], p.port.split('/')
        for n, port in zip(nrn, ports):
            if n not in pins or pins[n][0] != port:
                aus.append('%s: Pin %d ist laut pins.md nicht %s' % (p.name, n, port))
                continue
            if RANG[p.status] > RANG[pins[n][1]]:
                aus.append('%s: Status %s behauptet, pins.md sagt für Pin %d nur %s' % (p.name, p.status, n, pins[n][1]))
        aus += ['%s: Messung %d steht nicht in pins.md' % (p.name, n) for n in p.messungen if n not in nummern]
        if p.name in FEST and p.port != FEST[p.name]:
            aus.append('%s: Der Code kann diese Aufgabe nur an %s' % (p.name, FEST[p.name]))
    with open(md, encoding='utf-8') as d:
        adp = {a: int(n) for a, n in re.findall(r'^\|\s*\d+\s*\|\s*(PT[A-H]\d)[^|]*\|[^|\n]*\bADP(\d+)', d.read(), re.M)}
    if adp != ADP:
        aus.append('ADC-Kanäle in pins.py und pins.md verschieden: %s' % sorted(set(adp.items()) ^ set(ADP.items())))
    for nr, name, status, extra, _ in liste.werte:
        if status != 'G':
            continue
        beleg = os.path.join(REPO, extra.get('beleg', '-'))
        if not os.path.isfile(beleg) or not re.search(r'\b%s\b' % nr, open(beleg, encoding='utf-8').read()):
            aus.append('%s %s: Status G ohne Beleg (beleg=<Datei im Repo>, die %s nennt)' % (nr, name, nr))
        if nr == 'H1' and trimm(liste) is None:
            aus.append('H1: ICSTRM=0x.. und FTRIM=0x00 oder 0x01 fehlen')
    if (liste.wert('H4')[2] == 'G') != ntc_belegt():
        aus.append('H4: Status G und OR_NTC_BELEGT = 1 in kern/or_ntc_tabelle.h gehören zusammen')
    return aus


def ntc_belegt(pfad=None):
    """Stammt die Temperaturtabelle des Kerns aus Messpunkten? Nur damit heizt er ab Werk."""
    with open(pfad or NTC_TABELLE, encoding='utf-8') as d:
        return re.search(r'^#define OR_NTC_BELEGT 1\b', d.read(), re.M) is not None


def trimm(liste):
    """(NV_ICSTRM, NV_FTRIM) oder None, solange der Chip nicht abgeglichen ist."""
    _, _, status, extra, _ = liste.wert('H1')
    try:
        c, f = int(extra['ICSTRM'], 16), int(extra['FTRIM'], 16)
    except (KeyError, ValueError):
        return None
    return (c, f) if status == 'G' and 0 <= c <= 255 and f in (0, 1) else None


def fehlende(liste):
    """Was die Freigabe noch sperrt."""
    aus = []
    for p in liste.pins:
        if not p.benutzt:
            continue
        if not p.belegt:
            aus.append('%-15s Pin %-6s Status %s, Messung %s in pins.md' % (p.name, p.pin, p.status,
                                                                         ', '.join(map(str, p.messungen))))
        elif not p.eindeutig or p.richtung == '?' or p.aktiv == '?':
            aus.append('%-15s Pin %-6s gemessen, aber Pin, Richtung oder Pegel in pins.def noch offen' % (p.name, p.pin))
    aus += ['%-15s %-10s Status %s: %s' % (name, nr, st, text) for nr, name, st, _, text in liste.werte if st != 'G']
    aus += ['%-15s %-10s %s' % (name, 'Code fehlt', text) for name, st, text in liste.code if st != 'fertig']
    return aus


def kopf(liste, ordner, gegenprobe=None):
    os.makedirs(ordner, exist_ok=True)
    wert, aus_m, ein_m, pull_m = ({p: 0 for p in PORTS} for _ in range(4))
    terme = {p: [] for p in PORTS}
    for p in liste.pins:
        if not p.benutzt or not p.eindeutig:
            continue
        if p.richtung == 'AUS':
            aus_m[p.p] |= p.maske
            if p.sicher == '1':
                wert[p.p] |= p.maske
            if p.name in KERN_AUSGANG:
                terme[p.p].append('((a) & %s ? 0x%02Xu : 0u)' % (KERN_AUSGANG[p.name], p.maske))
        elif p.richtung in ('EIN', 'EIN_PU') and p.aktiv in ('high', 'low'):
            ein_m[p.p] |= p.maske
            if p.richtung == 'EIN_PU':
                pull_m[p.p] |= p.maske
        elif p.richtung == 'UART_PU':
            # Der Pull-up wirkt auch, wenn ein Baustein den Pin als Eingang benutzt (RM S. 49, 158), aber nicht an einem hochohmigen Pin
            # (RM S. 189 f.). Deshalb ist der Eingang mit freigegeben; das ändert sonst nur, was ein Lesen des Ports liefert (S. 157)
            ein_m[p.p] |= p.maske
            pull_m[p.p] |= p.maske
    if sorted(KERN_AUSGANG) != sorted(p.name for p in liste.pins if p.benutzt and p.richtung == 'AUS'):
        raise PinFehler('Die Ausgänge in pins.def passen nicht zu or_kern.h')
    zahlen = []
    for p in PORTS:
        zahlen += [('HAL_PT%s_SICHER' % p, wert[p]), ('HAL_PT%s_AUS' % p, aus_m[p]), ('HAL_PT%s_EIN' % p, ein_m[p]),
                   ('HAL_PT%s_PULL' % p, pull_m[p])]
    kanaele = 0
    for signal, name in (('NTC_KAFFEE', 'KAFFEE'), ('NTC_DAMPF', 'DAMPF'), ('SONDE_KESSEL', 'SONDE'), ('SONDE_TANK', 'TANK')):
        p = liste.pin(signal)
        if p.richtung != 'ADC' or not p.benutzt or p.port not in ADP:
            raise PinFehler('%s: %s hat keinen ADC-Eingang' % (p.name, p.port))
        zahlen.append(('HAL_ADC_' + name, ADP[p.port]))
        kanaele |= 1 << ADP[p.port]
    zahlen += [('HAL_ADC_PINS1', kanaele & 0xFF), ('HAL_ADC_PINS2', kanaele >> 8)]
    h = liste.pin('HEBEL')
    hebel = h.aktiv in ('high', 'low') and h.eindeutig
    zahlen += [('HAL_HEBEL_FREI', int(hebel)), ('HAL_HEBEL_ADR', PORTS.index(h.p)), ('HAL_HEBEL_MASKE', h.maske),
               ('HAL_HEBEL_AKTIV', h.maske if h.aktiv == 'high' else 0)]
    scl, sda = liste.pin('UHR_SCL'), liste.pin('UHR_SDA')
    zahlen += [('HAL_UHR_FREI', int(scl.belegt and sda.belegt and scl.benutzt and sda.benutzt)),
               ('HAL_UHR_SCL', scl.maske), ('HAL_UHR_SDA', sda.maske)]
    c = ['// Erzeugt von pins.py aus pins.def, nicht ändern.', '#pragma once']
    c += ['#define %s 0x%02X' % z for z in zahlen]
    c += ['#define HAL_PT%s_WERT(a) ((uint8_t)(0x%02Xu ^ (%s)))' % (p, wert[p], ' | '.join(terme[p]) or '0u') for p in PORTS]
    if gegenprobe:
        c.append('#define GEGENPROBE_%s 1' % gegenprobe)
    schreibe(ordner, 'hal_pins.h', c)
    s = ['; Erzeugt von pins.py aus pins.def, nicht ändern.'] + ['%s = 0x%02X' % z for z in zahlen]
    # Der Assembler kennt kein „nicht definiert“: jede Gegenprobe des Assemblerteils bekommt hier 0 oder 1
    s += ['GEGENPROBE_%s = %d' % (n, n == gegenprobe) for n in gegenproben_s()]
    schreibe(ordner, 'hal_pins.inc', s)
    for datei in ('hal_reg', 'hal_konst'):
        with open(os.path.join(HIER, datei + '.h'), encoding='utf-8') as d:
            z = re.findall(r'^#define (\w+) (0x[0-9A-Fa-f]+|\d+)\b', d.read(), re.M)
        schreibe(ordner, datei + '.inc', ['; Erzeugt von pins.py aus %s.h, nicht ändern.' % datei] + ['%s = %s' % w for w in z])


def gegenproben_s():
    namen = set()
    for n in sorted(os.listdir(HIER)):
        if n.endswith('.s'):
            with open(os.path.join(HIER, n), encoding='utf-8') as d:
                namen |= set(re.findall(r'GEGENPROBE_(\w+)', d.read()))
    return sorted(namen)


def schreibe(ordner, name, zeilen):
    pfad, neu = os.path.join(ordner, name), '\n'.join(zeilen) + '\n'
    if not os.path.exists(pfad) or open(pfad, encoding='utf-8').read() != neu:   # Zeitstempel nur bei Änderung
        with open(pfad, 'w', encoding='utf-8') as d:
            d.write(neu)


def main(a):
    pfad, gegen = PINS_DEF, None
    if '--def' in a:
        i = a.index('--def')
        pfad = a[i + 1]
        del a[i:i + 2]
    if '--gegenprobe' in a:
        i = a.index('--gegenprobe')
        gegen = a[i + 1]
        del a[i:i + 2]
    try:
        liste = Liste(pfad)
        fehler = pruefe(liste)
        if fehler:
            raise PinFehler('\n  '.join(fehler))
        if a[:1] == ['kopf'] and len(a) == 2:
            kopf(liste, a[1], gegen)
            return 0
        if a == ['freigabe']:
            f = fehlende(liste)
            if f:
                print('KEINE FREIGABE. Es wird kein Abbild gebaut. Es fehlen %d Punkte:' % len(f))
                print('\n'.join('  ' + z for z in f))
                print('Erst messen und in docs/originalplatine/pins.md eintragen, dann hal/pins.def nachziehen.')
                return 1
            print('Alle Messungen liegen vor.')
            return 0
    except PinFehler as e:
        print('pins.def: ' + str(e), file=sys.stderr)
        return 2
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
