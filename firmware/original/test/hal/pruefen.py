#!/usr/bin/env python3
"""Tests der HAL am fertigen Prüfbau-Abbild. Aufruf nur über „make hal“ (setzt Pfade und Übersetzerschalter).

Drei Teile, verteilt auf OR_PROZESSE Prozesse (sonst zwei):
  1. Läufe im Chipmodell (modell.py): Reset, Ersatz-Lader (ersatzlader.s), Programm. Jeder Registerzugriff wird geprüft.
  2. Gegenproben: dieselben Läufe mit je einer ausgebauten Sicherung (-DGEGENPROBE_x) müssen rot werden.
  3. Prüfungen ohne Lauf: Pinliste und Freigabe, Registeradressen, Flash-Einstellungen, Größe, Disassembler, ucsim.
Abbilder der Gegenproben entstehen nur im Speicher und im Ordner bau/hal/gp_*, der sofort wieder verschwindet.
"""
import datetime
import json
import math
import multiprocessing
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
import time

HIER = os.path.dirname(os.path.abspath(__file__))
R = os.path.normpath(os.path.join(HIER, '..', '..'))
HAL = os.path.join(R, 'hal')
HB = os.environ.get('OR_HB', os.path.join(R, 'bau', 'hal'))
S08 = os.path.normpath(os.path.join(R, '..', '..', 'werkzeuge', 's08'))
sys.dont_write_bytecode = True
sys.path[:0] = [HAL, HIER, S08]
import abbild  # noqa: E402
import modell  # noqa: E402
import pins  # noqa: E402
from sonde import Kreis  # noqa: E402

K = abbild.K
KERN = {'PUMPE': 1, 'EV_C': 2, 'EV_R': 4, 'EV_TAN': 8, 'SSR_KAFFEE': 16, 'SSR_DAMPF': 32}
TRIMM = (0x57, 1)
LPO_SCHNELL, LPO_LANGSAM = 1250.0, 670.0       # DS Tab. 7
ADC_SCHLEIFE = bytes.fromhex('BE102B084A4D26F8')
CRC_SCHLEIFE = bytes.fromhex('F6C73063AF01C3')     # LDA ,X  STA CRC_D3  AIX #1  CPHX hal_crc_bis
G = {n[6:]: w for n, w in K.items() if n.startswith('HAL_G_')}


def register():
    with open(os.path.join(HAL, 'hal_reg.h'), encoding='utf-8') as d:
        return {n: int(a, 16) for n, a in re.findall(r'^#define (\w+) (0x[0-9A-F]{4})$', d.read(), re.M)}


def lader_register():
    """Was nur der Lader anfasst"""
    with open(os.path.join(R, 'lader', 'lader_reg.inc'), encoding='utf-8') as d:
        return {int(a, 16) for a in re.findall(r'^\w+ = (0x[0-9A-F]{4})\b', d.read(), re.M)}


ERLAUBT = {a for a in register().values() if a < 0x8000}

# Trimmkurve am Chip der Maschine (docs/originalplatine/h1-taktabgleich.md): Dauer von 32 SYNC-Antworten in Takten des Messgeräts bei
# ICSTRM * 2 + FTRIM = 198, 199, .. 256. Länger = langsamer. 204 ist der Abgleich (0x66, 0).
TRIMMKURVE = (
    70400, 70520, 70536, 70712, 70840, 70984, 71112, 71224, 71376, 71512, 71616, 71752, 71880, 72072, 72144, 72256, 72376, 72512, 72616, 72752,
    72864, 73048, 73088, 73280, 73400, 73528, 73560, 73680, 73880, 73984, 74112, 74224, 74352, 74472, 74552, 74696, 74840, 74992, 75072, 75208,
    75328, 75504, 75504, 75704, 75856, 76024, 76080, 76256, 76336, 76504, 76536, 76656, 76792, 76936, 77008, 77160, 77296, 77440, 77432,
)


def trimmkurve(versatz):
    """Takt im Verhältnis zum abgeglichenen, wenn der Trimmwert um so viele halbe Stufen daneben liegt"""
    n = 204 - 198 + versatz
    drin = min(max(n, 0), len(TRIMMKURVE) - 1)
    return TRIMMKURVE[6] / TRIMMKURVE[drin] * (1 - 0.00174 * (n - drin))              # außerhalb der Messung mit der mittleren Stufe weiter


class Chip(modell.Chip):
    """Chipmodell mit der gemessenen Trimmkurve und beiden Lesarten von WDOG_TOVALL."""
    tovall_null = False                                # RM S. 595: „All the bits reset to 0 in read“, könnte heißen: liest sich immer als 0

    def _dco(self):
        if not self.abgeglichen:
            return super()._dco()
        soll, ist = self.trimm_soll[0] * 2 + self.trimm_soll[1], self.c3 * 2 + (self.c4 & 1)
        return 18.432 * trimmkurve(ist - soll) * (1 + self.fehltakt)

    def _reg_schreiben(self, a, w):
        if a in (0x303A, 0x303B) and not self.c2 >> 5:
            self.verstoss('Trimmwert ohne den Teiler 2 verstellt')   # Was die FLL beim Suchen ausgibt, sagt niemand
        super()._reg_schreiben(a, w)

    def warteschleife(self):
        """Haken am Anfang von hal_warte_takt(), er ist zugleich der Kopf der Schleife. Zweimal hier ohne Ereignis dazwischen: Runden überspringen"""
        t, zahl = self.leer
        dauer = self.t - t
        if not self.i and not self.irq and zahl == self.ereignis_zahl and 0 < dauer < 1000:
            self.t += dauer * self._runden(dauer)
        self.leer = self.t, self.ereignis_zahl

    def _reg_lesen(self, a):
        return 0 if a == 0x3035 and self.tovall_null else super()._reg_lesen(a)


# ---------------------------------------------------------------- Bauen
class Bau:
    """Abbild im Speicher samt Symbolen des Programms. start: Resetziel im Lader"""

    def __init__(self, ab, sym, liste, code, start):
        self.ab, self.sym, self.liste, self.bl, self.start = ab, sym, liste, abbild.bloecke(code), start
        self.namen = sorted(v for n, v in sym.items() if n.startswith('_') and abbild.CODE <= v < abbild.LETZTER)

    def ende(self, name):
        return min([a for a in self.namen if a > self.sym[name]] + [b for a, b in self.bl if b > self.sym[name]])

    def mit_trimm(self, trimm=TRIMM):
        """Was die Freigabe daraus machte: Trimmwert, beide Prüfsummen und Resetvektor. Nur im Speicher."""
        ab = abbild.setze(bytearray(self.ab), self.bl, self.sym['_hal_tafel'], trimm)
        ab[0x7FFE:] = self.start.to_bytes(2, 'big')
        return ab

    def leer(self, n, platz=8):
        """n Adressen im leeren Flash mit Platz für Sprünge, über alle Lücken verteilt"""
        frei = [a for a in range(abbild.CODE, abbild.LETZTER - platz) if all(b <= a or a + platz <= von for von, b in self.bl)]
        return [frei[len(frei) * (2 * i + 1) // (2 * n)] for i in range(n)]

    def _abkuerzungen(self, c):
        """Haken für die Warteschleifen (modell.py). Findet sich eine Schleife nicht wieder, läuft sie einfach ganz."""
        s = self.sym
        zeiger, stopp = s['_hal_crc_adr'], s['_hal_crc_bis']
        c.hake(s['_hal_warte_takt'], lambda k: k.warteschleife())
        if c.flash.count(ADC_SCHLEIFE) == 1:
            c.hake(0x8000 + c.flash.index(ADC_SCHLEIFE), lambda k: k.warte_adc())
        a = s['_hal_crc_stueck'] - 0x8000
        if c.flash[a + 3:a + 10] == CRC_SCHLEIFE:
            c.hake(0x8000 + a, lambda k: k.crc_stueck(zeiger, stopp))
        # hal_sicher(): letzter Befehl ist BRA auf den Kopf der Schleife
        a, dauer = s['_hal_sicher'], 0
        while (f := modell.dekodiere(c.ab.lies, a)).name != 'BRA':
            a = f.ende
        kopf, a = f.ziel, f.ziel
        while a <= f.adr:
            g = modell.dekodiere(c.ab.lies, a)
            if g.name not in ('LDA', 'STA', 'BRA'):
                return
            dauer, a = dauer + modell.TAKTE[g.code], g.ende
        c.hake(kopf, lambda k: k.sicher_schleife(dauer))

    def chip(self, trimm=TRIMM, flash=None, genau=False, **k):
        c = Chip(flash or self.mit_trimm(trimm), ERLAUBT, **k)
        if not genau:
            self._abkuerzungen(c)
        c.kern_lief = False

        def lief(k):
            k.kern_lief = True
        c.hake(self.sym['_or_init'], lief)
        return c

    def ram(self, c, name, n=1):
        a = self.sym[name]
        return int.from_bytes(c.ram[a:a + n], 'big')

    def lasten(self, pegel):
        """Eingeschaltete Lasten bei diesen Pinpegeln, laut pins.def."""
        return {p.name for p in self.liste.pins if p.benutzt and p.richtung == 'AUS'
                and pegel.get((pins.PORTS.index(p.p), int(p.port[3]))) == (1 if p.aktiv == 'high' else 0)}


def basis():
    with open(os.path.join(HB, 'pruefbau.pruef'), encoding='utf-8') as d:
        ab = abbild.lies_pruef(d.read())
    with open(os.path.join(HB, 'pruefbau.map')) as d:
        sym = abbild.lies_map(d.read())
    with open(os.path.join(HB, 'pruefbau.lage')) as d:
        j = json.load(d)
    return Bau(ab, sym, pins.Liste(), {x for a, b in j['bloecke'] for x in range(int(a, 16), int(b, 16) + 1)}, int(j['start'], 16))


def baue(name, gegenprobe=None, pins_def=None):
    """Baut eine Abwandlung: nur die Module neu, die der Schalter oder die Pinliste betrifft."""
    ordner = os.path.join(HB, 'gp_' + name)
    shutil.rmtree(ordner, ignore_errors=True)
    os.makedirs(ordner)
    try:
        liste = pins.Liste(pins_def) if pins_def else pins.Liste()
        pins.kopf(liste, ordner, gegenprobe)
        rel = []
        for n in sorted(os.listdir(HAL)):
            stamm, art = os.path.splitext(n)
            if art not in ('.c', '.s'):
                continue
            with open(os.path.join(HAL, n), encoding='utf-8') as d:
                neu = bool(pins_def) or 'GEGENPROBE_%s' % gegenprobe in d.read()
            if not neu:
                rel.append(os.path.join(HB, stamm + '.rel'))
                continue
            rel.append(os.path.join(ordner, stamm + '.rel'))
            if art == '.c':
                ruf = ['sdcc'] + os.environ['OR_SDCC'].split() + ['--codeseg', 'CS_' + stamm, '--constseg', 'KS_' + stamm] + ['-I' + HAL, '-I' + ordner, '-c', os.path.join(HAL, n), '-o', rel[-1]]
            else:
                ruf = ['sdas6808', '-plosgffw', stamm + '.rel', os.path.join(HAL, n)]
            e = subprocess.run(ruf, cwd=ordner, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            if e.returncode or not os.path.exists(rel[-1]):
                raise RuntimeError('%s: %s' % (name, e.stdout))
        code, sym = abbild.binde(rel + os.environ['OR_KERN'].split(), os.path.join(ordner, 'x'))
        lader = ersatzlader(ordner)
        return Bau(abbild.baue(code, sym, lader), sym, liste, code, lader[1]['_lader_start'])
    finally:
        shutil.rmtree(ordner, ignore_errors=True)


def ersatzlader(ordner):
    """Der Ersatz-Lader mit den sicheren Pegeln der Pinliste aus diesem Ordner: (code, sym)"""
    subprocess.run(['sdas6808', '-plosgffw', 'ersatzlader.rel', os.path.join(HIER, 'ersatzlader.s')], cwd=ordner, check=True)
    return abbild.binde_lader([os.path.join(ordner, 'ersatzlader.rel')], os.path.join(ordner, 'l'))


# ---------------------------------------------------------------- Hilfen der Läufe
class P:
    """Sammelt Fehler eines Laufs."""

    def __init__(self):
        self.fehler = []

    def __call__(self, bedingung, text):
        if not bedingung:
            self.fehler.append(text)

    def sauber(self, c, resets=0):
        self(not c.verstoesse, 'Regelverstoß: %s' % (c.verstoesse[:3],))
        self(len(c.resets) == resets, '%d Resets statt %d: %s' % (len(c.resets), resets, c.resets[:3]))


def rahmen(typ, folge=0, nutz=b''):
    d = bytes((1, typ, folge)) + bytes(nutz)
    c = abbild.crc(d)
    d += bytes((c & 0xFF, c >> 8))
    aus = b''
    for block in d.split(b'\0'):
        aus += bytes((len(block) + 1,)) + block
    return aus + b'\0'


def befehl(nr, arg=0, folge=1):
    return rahmen(3, folge, bytes((nr,)) + (arg & 0xFFFFFFFF).to_bytes(4, 'little'))


def einst_nr(name):
    """Nummer einer Einstellung aus rr_einst.h"""
    with open(os.path.join(R, '..', 'gemeinsam', 'rr_einst.h'), encoding='utf-8') as d:
        return re.findall(r'^\s*X\(RR_E_(\w+)', d.read(), re.M).index(name)


def einst(schluessel, wert, folge=1):
    return rahmen(6, folge, schluessel.to_bytes(2, 'little') + (wert & 0xFFFFFFFF).to_bytes(4, 'little'))


def entpacke(roh):
    """Bytes am TX-Pin -> [(Typ, Folge, Nutzdaten)], Zahl der unlesbaren Rahmen."""
    aus, falsch = [], 0
    for teil in bytes(roh).split(b'\0')[:-1]:
        d, i = b'', 0
        while i < len(teil):
            d += teil[i + 1:i + teil[i]] + b'\0'
            i += teil[i]
        d = d[:-1]
        if len(d) < 5 or i != len(teil) or abbild.crc(d[:-2]) != d[-2] | d[-1] << 8:
            falsch += 1
        else:
            aus.append((d[1], d[2], d[3:-2]))
    return aus, falsch


def antworten(c, ab=0):
    return entpacke([b for _, b in c.gesendet[ab:]])


def status(c):
    s = [n for t, _, n in antworten(c)[0] if t == 0x81]
    if not s:
        return None
    n = s[-1]
    return {'zustand': n[4], 'aktiv': int.from_bytes(n[7:11], 'little'), 'fest': int.from_bytes(n[11:15], 'little'),
            'aus': n[29], 'hebel': n[30] & 1, 'sonde': tuple(n[32:34])}


def nach_aufruf(b, c, name, wo='_hal_uart_takt'):
    """Adresse hinter dem Aufruf von name in hal_uart_takt() oder wo"""
    a, bis = b.sym[wo], b.ende(wo)
    while a < bis:
        f = modell.dekodiere(c.ab.lies, a)
        if f.name in ('JSR', 'BSR') and f.ziel == b.sym[name]:
            return f.ende
        a = f.ende
    raise RuntimeError('%s ruft %s nicht auf' % (wo, name))


def speise(b, c, name, quelle):
    """Statt dessen, was name (or_senden, or_anz_senden) liefert, geht der Reihe nach quelle hinaus."""
    def f(k):
        w = next(quelle, None)
        k.x, k.a = (0xFF, 0xFF) if w is None else (0, w)
    c.hake(nach_aufruf(b, c, name), f)


def endlos(samen):
    z = random.Random(samen)
    while True:
        yield z.randrange(256)


class Leitungen:
    """Zeichnet für beide Leitungen auf, was beim Kern ankommt, und misst den Takt. Unabhängig davon, was der Kern damit anfängt.

    Reihenfolge überall: 0 = Display (SCI0), 1 = ESP (SCI1)."""
    SENDEN = '_or_anz_senden', '_or_senden'

    def __init__(self, b, c):
        self.b, self.c, self.an, self.takte, self.ab = b, c, ([], []), [], None
        for name, ziel in zip(('_or_anz_empfang', '_or_empfang'), self.an):
            c.hake(b.sym[name], lambda k, ziel=ziel: ziel.append(k.a))
        c.hake(b.sym['_hal_punkt'], self._anfang)
        c.hake(b.sym['_hal_warte_takt'], self._ende)

    def _anfang(self, k):
        if k.a == 0:
            self.ab = k.us()

    def _ende(self, k):
        if self.ab is not None:
            self.takte.append((k.us() - self.ab) / 1000)
        self.ab = None

    def fehler(self):
        return self.b.ram(self.c, '_hal_anz_fehler'), self.b.ram(self.c, '_hal_uart_fehler')

    def null(self):
        """Alles Bisherige vergessen, nur die Fehlerzähler im Chip laufen weiter."""
        c = self.c
        for a, s in zip(self.an, c.scis):
            a.clear()
            s.gesendet.clear()
            s.verloren = s.max_warten = 0
        self.takte.clear()
        c.max_kette = c.summe_kette = 0
        self.t0, self.f0 = c.t, self.fehler()

    def last(self):
        """Anteil der Rechenzeit in Interrupts seit null()"""
        return self.c.summe_kette / (self.c.t - self.t0)

    def masse(self):
        c = self.c
        return {'warten': max(s.max_warten for s in c.scis), 'kette': c.max_kette, 'isr_last': self.last(), 'takt': max(self.takte), 'max_i': c.max_i,
                'fuettern': c.max_fuetter_abstand / 1000}

    def ruhig(self, p, wo, ms):
        """Die Hauptschleife hat keinen Takt ausgelassen, kam mit ihm aus, und kein Zeichen wartete länger als ein halbes Zeichen dauert."""
        c = self.c
        p(abs(len(self.takte) - ms / 10) <= 1, '%s: %d Takte in %d ms' % (wo, len(self.takte), ms))
        p(self.takte and max(self.takte) < 10, '%s: Takt dauert %.1f ms' % (wo, max(self.takte, default=-1)))
        p(max(s.max_warten for s in c.scis) < 800, '%s: Zeichen wartet %d Bustakte' % (wo, max(s.max_warten for s in c.scis)))
        p(c.max_fuetter_abstand < 25600, '%s: %.1f ms ohne Füttern' % (wo, c.max_fuetter_abstand / 1000))


HD = (('srs', 1), ('grund', 1), ('abschaltungen', 1), ('fehler_esp', 2), ('fehler_anzeige', 2), ('takt_max_us', 2), ('stapel_frei', 2), ('icstrm', 1),
      ('ftrim', 1), ('lader', 1), ('fsec', 1), ('fprot', 1), ('korrektur_aus', 1), ('uuid', 8), ('prog_version', 2), ('prog_crc', 4))   # or_hal_daten_t


def hd(b, c):
    """or_hd des Kerns als dict"""
    a, aus = b.sym['_or_hd'], {}
    for name, n in HD:
        aus[name], a = int.from_bytes(c.ram[a:a + n], 'big'), a + n
    return aus


def grund_nach_reset(c):
    return c.resets[0][3] if c.resets else None


def letzter_grund(c):
    return c.resets[0][3] if c.resets else 0


# ---------------------------------------------------------------- 1. Läufe im Modell
def t_start(b):
    """Start des Programms: kein Zugriff auf Watchdog-Einstellung und SOPT1, Pegel vor Richtung, keine Last, auch wenn der Lader sie anließ"""
    p, c = P(), b.chip()
    c.protokoll = True
    ab, bei_haupt = [], []
    c.hake(b.sym['_hal_start'], lambda k: ab.append(len(k.log)))
    c.laufe(60)
    p.sauber(c)
    p(len(ab) == 1, 'hal_start %d-mal erreicht' % len(ab))
    log = c.log[ab[0]:] if ab else []
    p(not [a for _, a, _ in log if a in (0x3004, 0x3030, 0x3031, 0x3034, 0x3035)], 'Programm schreibt auf Watchdog-Einstellung oder SOPT1')
    for i, port in enumerate(pins.PORTS):
        oe = next((n for n, z in enumerate(log) if z[1] == 0x30B0 + i), None)
        dat = next((n for n, z in enumerate(log) if z[1] == i), None)
        p(oe is not None and dat is not None and dat < oe, 'Port %s: Richtung vor Pegel' % port)
    p(all(not b.lasten(z) for _, z in c.pinlog), 'Last beim Start: %s' % [b.lasten(z) for _, z in c.pinlog if b.lasten(z)][:2])
    p(c.kern_lief, 'Kern nicht gestartet')
    # Zweite Absicherung: Bei der Übergabe stehen alle Ausgänge falsch
    c = b.chip()

    def falsch(k):
        k.port[:], k.oe[:] = bytes(x ^ 0xFF for x in k.port), b'\xff' * 8
        k._pins()
        ab.append(b.lasten(k.pegel))
    c.hake(b.sym['_hal_start'], falsch)
    c.hake(b.sym['_haupt'], lambda k: bei_haupt.append(b.lasten(k.pegel)))
    c.laufe(60)
    p(len(ab) == 2 and ab[1], 'Vorbereitung: keine Last an')
    p(bei_haupt == [set()], 'Lasten bei haupt(): %s' % bei_haupt)
    return p


def t_abkuerzung(b):
    """Die Abkürzungen des Modells ändern nichts: Lauf mit und ohne sind taktgenau gleich, auch im sicheren Zustand"""
    p, c, d = P(), b.chip(genau=True), b.chip()
    for x in (c, d):
        x.sende(rahmen(1, 7, b'\0\1'), 60000)
        x.anz.sende(rahmen(1, 7, b'\0\1'), 60030)
        x.laufe(150)
        x.ram[K['HAL_WAECHTER']] = 0
        x.laufe(100)
    for name in ('gesendet', 'pinlog', 'fuettern', 'resets', 'ram', 'crc', 'max_i', 'max_kette', 'summe_kette', 'verstoesse', 'eeprom'):
        p(getattr(c, name) == getattr(d, name), '%s weicht ab' % name)
    p(d.schritte < c.schritte / 2, 'Abkürzungen greifen nicht: %d statt %d Befehle' % (d.schritte, c.schritte))
    return p


def t_nicht_abgeglichen(b):
    """Prüfbau ohne Trimmwert: sicherer Zustand, keine Last, kein Füttern"""
    p, c = P(), b.chip(trimm=(0xFF, 0xFF), lpo_hz=LPO_LANGSAM)
    c.laufe(200)
    p.sauber(c, 3)                                     # 40 LPO-Takte bei 670 Hz sind 60 ms
    p(grund_nach_reset(c) == G['ABGLEICH'], 'Grund %s' % grund_nach_reset(c))
    p(not c.fuettern and not c.kern_lief, 'Watchdog bedient oder Kern gestartet')
    p(all(not b.lasten(z) for _, z in c.pinlog), 'Last an')
    return p


def t_takt(b):
    """Takt: erst abgleichen, einrasten, dann Teiler weg; 18,432 MHz, UART 115200, 1 ms genau"""
    p, c = P(), b.chip()
    c.protokoll = True
    c.laufe(80)
    p.sauber(c)
    ics = [(a, w) for _, a, w in c.log if 0x3038 <= a <= 0x303E]
    p(ics == [(0x3039, 0x20), (0x303A, TRIMM[0]), (0x303B, TRIMM[1]), (0x303C, 0x80), (0x3039, 0)], 'ICS-Zugriffe %s' % ics)
    p(abs(c.f - 18.432) < 1e-6, 'Bustakt %.3f MHz' % c.f)
    for s in c.scis:
        p(abs(s.baud() - 115200) < 1, 'Baudrate %.0f' % s.baud())
    ms, us = b.ram(c, '_hal_ms', 4), c.us()
    c.laufe(500)
    p(abs((b.ram(c, '_hal_ms', 4) - ms) - (c.us() - us) / 1000) <= 1.01, '1 ms stimmt nicht')
    return p


def t_takt_rastet_nicht(b):
    """FLL rastet beim Start nicht ein: sicherer Zustand, bevor der Kern läuft"""
    p, c = P(), b.chip()
    c.fll_tot = True
    c.laufe(80)
    p(not c.verstoesse and grund_nach_reset(c) == G['TAKT'], 'Grund %s' % grund_nach_reset(c))
    p(not c.kern_lief, 'Kern gestartet')
    return p


def korrektur(b, c, k):
    """Der Kern verlangt diese Taktkorrektur (0,1 %)."""
    def f(x):
        x.a = k & 0xFF
    c.hake(nach_aufruf(b, c, '_or_takt_korrektur', '_hal_takt_korrektur'), f)


def versatz(c):
    return c.c3 * 2 + (c.c4 & 1) - TRIMM[0] * 2 - TRIMM[1]


def t_korrektur(b):
    """Taktkorrektur ±3 %, Chip bis ±4 % daneben: nie über 20 MHz, NVM-Takt erlaubt, FLL wieder eingerastet, Wirkung auf 0,35 % genau"""
    p = P()
    for k, daneben in [(k, 0) for k in (-30, -29, -17, -2, -1, 0, 1, 2, 5, 12, 29, 30)] + [(k, d) for k in (-30, 30, -128, 127) for d in (-0.04, 0.04)]:
        c = b.chip(fehltakt=daneben)
        korrektur(b, c, k)
        c.laufe(80)
        wo, wirkt = 'K %d, Chip %+.0f %%' % (k, daneben * 100), max(-30, min(30, k))
        p.sauber(c)
        p(versatz(c) == -int(wirkt * 10 / 17), '%s: %d halbe Stufen' % (wo, versatz(c)))
        p(abs(c.f / 18.432 / (1 + daneben) - 1 - wirkt / 1000) < 0.0035, '%s: Takt %.3f MHz' % (wo, c.f))
        p(c.f * 1.0055 < 20, '%s: %.3f MHz ohne Platz für Messfehler (0,35 %%) und Jitter (0,2 %%)' % (wo, c.f))
        p(0.8 <= c.f / ((c.nv['clk'] & 0x3F) + 1) <= 1.05, '%s: NVM-Takt %.3f MHz' % (wo, c.f / ((c.nv['clk'] & 0x3F) + 1)))
        p(c.c2 == 0 and c._lock() and not c.lols, '%s: FLL nicht eingerastet' % wo)
        d = hd(b, c)
        p((d['icstrm'], d['ftrim'], d['korrektur_aus']) == (c.c3, c.c4 & 1, 0), '%s: or_hd %s' % (wo, d))
        p(c.kern_lief and status(c), '%s: läuft nicht' % wo)
    return p


def t_korrektur_rastet_nicht(b):
    """FLL rastet nach der Korrektur nicht wieder ein: sicherer Zustand"""
    p, c = P(), b.chip()
    korrektur(b, c, 10)
    c.hake(b.sym['_hal_takt_korrektur'], lambda k: setattr(k, 'fll_tot', True))
    c.stopp_bei_reset = True
    c.laufe(100)
    p(grund_nach_reset(c) == G['TAKT'] and not c.verstoesse, 'Grund %s, %s' % (grund_nach_reset(c), c.verstoesse[:2]))
    return p


def t_korrektur_gespeichert(b):
    """Chip läuft 2 % zu schnell: takt_korrektur = -20 über die Leitung, gespeichert, wirkt ab dem nächsten Start auf beide Leitungen und die Zeit"""
    p, c = P(), in_standby(b, fehltakt=0.02)
    c.sende(einst(einst_nr('TAKT_KORREKTUR'), -20, 2))
    c.laufe(20)
    vorspulen(b, c)
    c.laufe(2300)
    p.sauber(c)
    p(versatz(c) == 0, 'wirkt schon vor dem Neustart')
    d = b.chip(eeprom=c.eeprom, fehltakt=0.02)
    d.laufe(200)
    p.sauber(d)
    p(versatz(d) == 11 and all(abs(s.baud() / 115200 - 1) < 0.0035 for s in d.scis), '%d halbe Stufen, %.0f Baud' % (versatz(d), d.esp.baud()))
    ms, us = b.ram(d, '_hal_ms', 4), d.us()
    d.laufe(500)
    p(abs((b.ram(d, '_hal_ms', 4) - ms) / ((d.us() - us) / 1000) - 1) < 0.0055, 'die Zeit läuft falsch')
    return p


def _rueckfall(b, wer):
    """Falsche Korrektur, und nur eine der beiden Gegenstellen ist da"""
    p, c = P(), b.chip(fehltakt=0.03)
    korrektur(b, c, 30)                                # zusammen 6 % zu schnell: kein Zeichen kommt richtig an
    zeichen = b'\0' + rahmen(2) if wer else bytes.fromhex('5AA5058200004F4B')
    for i in range(130):
        c.scis[wer].sende(zeichen, 100000 * i)
    c.laufe(9300)                                      # seine 10 Sekunden dauern 10 / 1,06 = 9,43 s
    p(versatz(c) == -17 and not hd(b, c)['korrektur_aus'], 'schon vor seinen 10 s zurück')
    p(hd(b, c)[('fehler_anzeige', 'fehler_esp')[wer]] > 50, 'die Gegenstelle ist zu verstehen, der Lauf prüft nichts')
    ab = c.us()
    while versatz(c) and c.us() < ab + 3e6:
        c.laufe(10)
    p(not versatz(c) and hd(b, c)['korrektur_aus'] == 1, 'nach %.1f s noch mit Korrektur' % (c.us() / 1e6))
    c.laufe(30)
    p(c.c2 == 0 and abs(c.f / 18.432 / 1.03 - 1) < 1e-6, 'Takt %.3f MHz' % c.f)
    n = len(c.gesendet)
    c.scis[1].rx.clear()
    c.sende(b'\0' + rahmen(1, 7, b'\0\1'), 20000)
    c.laufe(200)
    p(any(t == 0x80 for t, _, _ in antworten(c, n)[0]), 'ESP bekommt danach keine Antwort')
    p(c.max_fuetter_abstand < 25600, '%.1f ms ohne Füttern' % (c.max_fuetter_abstand / 1000))
    p.sauber(c)
    return p


def t_rueckfall_display(b):
    """Falsche Korrektur, ESP nie angeschlossen: nach 10 s mit gestörten Zeichen vom Display läuft der Chip ohne Korrektur"""
    return _rueckfall(b, 0)


def t_rueckfall_esp(b):
    """Falsche Korrektur, Display nie angeschlossen: nach 10 s mit gestörten Zeichen vom ESP läuft der Chip ohne Korrektur und antwortet"""
    return _rueckfall(b, 1)


def t_rueckfall_regeln(b):
    """Was zählt als Sekunde ohne Verständigung: gestörte Zeichen und auf keiner der beiden Leitungen ein gültiger Rahmen"""
    p = P()

    def folge(text, soll, *sekunden, k=30, vorher=lambda c: None):
        """sekunden: (Zahl, gestört, Rahmen ESP, Rahmen Display). Ruft hal_takt_sekunde() direkt auf, so oft wie in der Zeit fällig."""
        c = b.chip()
        korrektur(b, c, k)
        c.laufe(60)
        while c.i:
            c.laufe(0.02)
        c.i = 1
        fest, vor = versatz(c), hd(b, c)['korrektur_aus']
        vorher(c)
        for zahl, gestoert, esp, anz in sekunden:
            for _ in range(zahl):
                c.ram[b.sym['_hal_uart_gestoert']] = gestoert
                for name, n in (('_or_rahmen_esp', esp), ('_or_rahmen_anz', anz)):
                    c.ram[b.sym[name]] = c.ram[b.sym[name]] + n & 0xFF
                c.rufe(b.sym['_hal_takt_sekunde'], grenze=200000)
        aus = hd(b, c)['korrektur_aus']
        p((versatz(c), aus) == ((0, 1) if soll else (fest, vor)), '%s: %d halbe Stufen, korrektur_aus %d' % (text, versatz(c), aus))
        p(not c.verstoesse, '%s: %s' % (text, c.verstoesse[:2]))
        p(c.c2 == 0 and c._lock(), '%s: FLL nicht eingerastet' % text)
        return c
    folge('9 s gestört', False, (9, 1, 0, 0))
    folge('10 s gestört', True, (10, 1, 0, 0))
    folge('still', False, (40, 0, 0, 0))
    folge('gestört mit Pausen', True, (5, 1, 0, 0), (7, 0, 0, 0), (5, 1, 0, 0))
    folge('gültiger Rahmen vom ESP dazwischen', False, (9, 1, 0, 0), (1, 1, 1, 0), (9, 1, 0, 0))
    folge('gültiger Rahmen vom Display dazwischen', False, (9, 1, 0, 0), (1, 1, 0, 1), (9, 1, 0, 0))
    folge('Display versteht uns, der ESP nie', False, (40, 1, 0, 9))
    folge('ESP versteht uns, das Display nie', False, (40, 1, 10, 0))
    folge('ohne Korrektur gibt es nichts zurückzunehmen', False, (40, 1, 0, 0), k=0)
    folge('Korrektur zu klein für eine Stufe', False, (40, 1, 0, 0), k=1)

    def arbeitet(c):
        c.nv['stat'] &= 0x7F
    c = folge('EEPROM arbeitet', False, (30, 1, 0, 0), vorher=arbeitet)
    c.nv['stat'] |= 0x80
    c.rufe(b.sym['_hal_takt_sekunde'], grenze=200000)
    p(versatz(c) == 0, 'EEPROM fertig, trotzdem mit Korrektur')
    return p


def erzwinge(b, c, a):
    """Der Kern verlangt ab jetzt a: greift am Eingang von hal_ausgang() ein."""
    def f(k):
        k.a = a
    c.hake(b.sym['_hal_ausgang'], f)


def nach_stoerung(b, tun, grund, ms_aus=11.0, ms_reset=75.0, a=1 | 4 | 16, lpo=LPO_LANGSAM, durch=modell.WDOG):
    """Läuft mit eingeschalteter Pumpe und SSR, stört dann und misst: Lasten aus, Reset, danach F20 und alles aus."""
    p, c = P(), b.chip(lpo_hz=lpo)
    c.laufe(60)
    erzwinge(b, c, a)
    c.laufe(20)
    p(b.lasten(c.pegel) >= {'PUMPE', 'SSR_KAFFEE'}, 'Vorbereitung: Lasten nicht an')
    ab = c.us()
    tun(c)
    c.stopp_bei_reset = True
    c.laufe(ms_reset)
    p(len(c.resets) == 1, 'kein Reset in %d ms' % ms_reset)
    if not c.resets:
        return p
    p(c.resets[0][3] == grund, 'Grund %d statt %d' % (c.resets[0][3], grund))
    p(c.resets[0][1] == durch, 'Reset durch %02X statt %02X' % (c.resets[0][1], durch))
    aus = [t for t, z in c.pinlog if t >= ab and not b.lasten(z)]
    p(aus and aus[0] - ab <= ms_aus * 1000, 'Lasten erst nach %.1f ms aus' % ((aus[0] - ab) / 1000 if aus else -1))
    c.haken.pop(b.sym['_hal_ausgang'])
    c.speicher.clear()
    ab = c.us()
    c.gestoert = p
    return p, c, ab


def pruefe_stoerung(b, tun, grund, **k):
    e = nach_stoerung(b, tun, grund, **k)
    if isinstance(e, P):
        return e
    p, c, _ = e
    p(not c.verstoesse, 'Regelverstoß: %s' % c.verstoesse[:2])
    return p


def t_taktverlust(b):
    """Taktverlust im Betrieb: Lasten binnen 10 ms aus, Reset"""
    def tun(c):
        c.fll_tot = True
    return pruefe_stoerung(b, tun, G['TAKT'])


def t_takt_verstellt(b):
    """Taktregister verstellt: sicherer Zustand"""
    def tun(c):
        c._ics(0x303A, TRIMM[0] + 8)
        c.lock_ab, c.lols = 0, 0
    return pruefe_stoerung(b, tun, G['TAKT'])


def t_zeitgeber_steht(b):
    """Zeitgeber steht: Hauptschleife wartet, Watchdog greift, Pins hochohmig"""
    def tun(c):
        c.takt_tot = True
        c.mt_naechst = modell.UNENDLICH
        c._plane()
    return pruefe_stoerung(b, tun, 0, ms_aus=75.0)


def t_zeitgeber_verstellt(b):
    """Zeitgeber zählt zu schnell (MOD verstellt): sicherer Zustand"""
    def tun(c):
        c._mtim(0x1B, 71)
    return pruefe_stoerung(b, tun, G['ZEIT'])


def t_zeit_verfaelscht(b):
    """Millisekunden im RAM verfälscht: der zweite Zähler merkt es"""
    def tun(c):
        c.ram[b.sym['_hal_ms'] + 2] ^= 1
    return pruefe_stoerung(b, tun, G['ZEIT'], ms_aus=21.0)


def t_watchdog_frist(b):
    """Schnellster LPO: in 2 s kein Reset, Abstand der Auffrischungen unter 32 ms"""
    p, c = P(), b.chip(lpo_hz=LPO_SCHNELL)
    c.laufe(2000)
    p.sauber(c)
    p(c.max_fuetter_abstand < 32000 * 0.8, 'Abstand %.1f ms' % (c.max_fuetter_abstand / 1000))
    p(c.fuettern and c.fuettern[0] < 25600, 'erstes Füttern nach %.1f ms' % (c.fuettern[0] / 1000 if c.fuettern else -1))
    return p


def t_kern_haengt(b):
    """Kern hängt in or_takt(): Watchdog greift binnen 60 ms, Pins hochohmig"""
    def tun(c):
        c.flash[b.sym['_or_takt'] - 0x8000:][:0] = b''
        a = b.sym['_or_takt'] - 0x8000
        c.flash[a:a + 2] = b'\x20\xfe'                 # springt auf sich selbst
        c.speicher.clear()
    return pruefe_stoerung(b, tun, 0, ms_aus=75.0)


def t_kern_meldet_nicht(b):
    """or_wdog_frei() bleibt 0: kein Füttern, Reset"""
    def tun(c):
        a = b.sym['_or_wdog_frei'] - 0x8000
        c.flash[a:a + 2] = b'\x4f\x81'                 # CLRA, RTS
        c.speicher.clear()
    return pruefe_stoerung(b, tun, 0, ms_aus=75.0)


def t_schritt_fehlt(b):
    """Ein Schritt der Hauptschleife wird übersprungen: sicherer Zustand"""
    def tun(c):
        def f(k):
            if k.a == 2:
                k.a = 3
        c.hake(b.sym['_hal_punkt'], f)
    return pruefe_stoerung(b, tun, G['ABLAUF'])


def t_stapel(b):
    """Stapelwächter überschrieben: sicherer Zustand"""
    def tun(c):
        c.ram[K['HAL_WAECHTER'] + 5] = 0
    return pruefe_stoerung(b, tun, G['STAPEL'])


def t_flashschutz(b):
    """Flashschutz zur Laufzeit weg: sicherer Zustand; nach dem Reset gilt wieder NV_FPROT"""
    def tun(c):
        c.nv['prot'] = 0xFF
    p = pruefe_stoerung(b, tun, G['NVM'])
    c = b.chip()
    c.laufe(60)
    p(c.nv['prot'] & K['HAL_FPROT_MASKE'] == K['HAL_FPROT_SOLL'], 'FPROT im Betrieb %02X' % c.nv['prot'])
    c.reset(modell.PIN)
    p(c.nv['prot'] == c.flash[0x7F7C], 'FPROT nach dem Reset %02X' % c.nv['prot'])
    return p


def t_nvm_start(b):
    """FCLKDIV nimmt den Wert nicht an: sicherer Zustand vor dem Kern"""
    p, c = P(), b.chip()
    alt = c._nvm_schreibe
    c._nvm_schreibe = lambda a, w: None if a == 0x3020 else alt(a, w)
    c.laufe(100)
    p(grund_nach_reset(c) == G['NVM'] and not c.kern_lief, 'Grund %s, Kern lief %s' % (grund_nach_reset(c), c.kern_lief))
    return p


def t_flash_start(b):
    """Ein gekipptes Bit im eigenen Code, im Trimmwert, in der Blocktafel oder im Kopf: der Kern startet nicht"""
    p, tafel = P(), b.sym['_hal_tafel']
    for a, w in ((b.sym['_or_takt'] + 9, 4), (tafel + K['HAL_T_ICSTRM'], 1), (tafel + K['HAL_T_BLOCK'], 0x80), (tafel + K['HAL_T_BLOCK'], 1),
                 (tafel + K['HAL_T_BLOCK'] + 2, 0x40), (tafel + K['HAL_T_BLOCK'] + 3, 1), (tafel + K['HAL_T_BLOCK'] + 4 * K['HAL_BLOECKE'] - 3, 2),
                 (abbild.KOPF + K['HAL_K_VERSION'], 1), (abbild.SPRUNG + 3 * 7 + 2, 1)):
        flash = b.mit_trimm()
        flash[a - 0x8000] ^= w
        c = b.chip(flash=flash, lpo_hz=LPO_SCHNELL)
        c.laufe(90)                                    # ein zu langer Block rechnet bis zur Höchstzahl der Stücke
        p(grund_nach_reset(c) == G['PRUEFSUMME'] and not c.kern_lief, '0x%04X: Grund %s, Kern lief %s' % (a, grund_nach_reset(c), c.kern_lief))
        p(all(not b.lasten(z) for _, z in c.pinlog), 'Last an')
        p(not c.verstoesse, '%s' % c.verstoesse[:2])
    return p


def t_flash_laufend(b):
    """Bit kippt im Betrieb: binnen eines Durchgangs sicherer Zustand"""
    def tun(c):
        c.kippe(b.sym['_hal_ursache'] + 3)             # läuft nur beim Start, der Ablauf bleibt unberührt
    return pruefe_stoerung(b, tun, G['PRUEFSUMME'], ms_aus=3100.0, ms_reset=3200.0)


def t_uebergabe_falsch(b):
    """Watchdog oder SOPT1 stehen nicht so, wie der Lader sie einstellen muss: sicherer Zustand vor dem Kern"""
    p = P()
    for text, gut, wd, sopt in (('Watchdog aus', False, {'cs1': 0x03}, 0x0C), ('Watchdog noch verstellbar', False, {'cs1': 0xA3}, 0x0C),
                                ('Watchdog am Bustakt', False, {'cs2': 0x00}, 0x0C), ('Watchdog mit Vorteiler', False, {'cs2': 0x11}, 0x0C),
                                ('Frist wie ab Werk', False, {'toval': 4}, 0x0C), ('Frist zu lang', False, {'toval': 0x128}, 0x0C),
                                ('STOP erlaubt', False, {}, 0x2C), ('RESET-Pin abgeschaltet', False, {}, 0x08),
                                ('Merker in CS2 steht', True, {'cs2': 0x41}, 0x0C), ('alles richtig', True, {}, 0x0C)):
        for null in (False, True):
            if null and wd == {'toval': 4}:            # nur diesen einen Fall kann die zweite Lesart nicht sehen
                continue
            c = b.chip()
            c.tovall_null = null

            def stelle(k):
                k.wd.update(wd)
                k.reg[0x3004] = sopt
            c.hake(b.sym['_hal_uebergabe_pruefen'], stelle)
            c.stopp_bei_reset = True
            c.laufe(90)
            p(c.kern_lief == gut and (gut or c.ram[K['HAL_M_LETZTER']] == G['UEBERGABE']),
              '%s, TOVALL liest %s: Kern lief %s, Grund %d' % (text, '0' if null else 'zurück', c.kern_lief, c.ram[K['HAL_M_LETZTER']]))
            p(not any(b.lasten(z) for _, z in c.pinlog), '%s: Last an' % text)
    return p


def t_einsprung(b):
    """Benutzter Vektor, Sprungtabelle oder Startadresse führt nicht zu uns: der Kern startet nicht"""
    p = P()
    gut, isr = b.mit_trimm(), b.sym['_hal_isr'].to_bytes(2, 'big')

    def laeuft(text, soll, *aenderungen):
        flash = bytearray(gut)
        for a, d in aenderungen:
            flash[a - 0x8000:a - 0x8000 + len(d)] = d
        abbild.setze(flash, b.bl, b.sym['_hal_tafel'], TRIMM)                          # sonst schlüge im Kopf schon die Prüfsumme an
        c = b.chip(flash=flash, lpo_hz=LPO_SCHNELL)
        c.laufe(100)                                                                 # Prüfsumme über den ganzen Code, dann die Frist des Watchdogs
        p(c.kern_lief == soll and grund_nach_reset(c) == (None if soll else G['EINSPRUNG']),
          '%s: Kern lief %s, Grund %s' % (text, c.kern_lief, grund_nach_reset(c)))
    wort = lambda a: a.to_bytes(2, 'big')                                             # noqa: E731
    frei = b.leer(1)[0]
    for v in abbild.NOETIG[1:]:
        laeuft('Vektor 0x%04X fehlt' % v, False, (v, b'\xff\xff'))
        laeuft('Vektor 0x%04X ohne Sprung' % v, False, (v, wort(frei)))
        laeuft('Vektor 0x%04X, Sprung daneben' % v, False, (v, wort(frei)), (frei, b'\xcc' + bytes([isr[0], isr[1] ^ 2])))
    sprung = abbild.SPRUNG
    for i, v in enumerate(abbild.NOETIG[1:]):
        laeuft('Vektor 0x%04X neben der Sprungtabelle' % v, False, (v, wort(sprung + 3 * i + 1)))
        laeuft('Vektor 0x%04X führt in die Auffangroutine' % v, False, (v, wort(sprung + 21)))
        laeuft('Sprung für 0x%04X falsch' % v, False, (sprung + 3 * i, b'\xcc' + bytes([isr[0], isr[1] ^ 2])))
        laeuft('Sprung für 0x%04X kein JMP' % v, False, (sprung + 3 * i, b'\xbc'))
    laeuft('Startadresse daneben', False, (K['HAL_KOPF'] + K['HAL_K_START'], wort(b.sym['_hal_start'] + 1)))   # überspringt nur SEI, läuft also
    laeuft('zwei Vektoren teilen sich eine Stelle', True, (0xFFD8, wort(sprung + 3)))
    laeuft('Sprung im Kreis', False, (0xFFD8, wort(frei)), (frei, b'\x9d\x20\xfd'))
    laeuft('Ziel im RAM', False, (0xFFD8, b'\x01\x00'))
    laeuft('direkt zum Verteiler', False, (0xFFD8, isr))
    laeuft('unbenutzte Vektoren fehlen', True, *((v, b'\xff\xff') for v in range(abbild.VEKTOREN, abbild.RESET, 2) if v not in abbild.NOETIG))
    return p


def t_einsprung_laufend(b):
    """Benutzter Vektor kippt im Betrieb: binnen eines Durchgangs der Prüfsumme sicherer Zustand"""
    def tun(c):
        c.kippe(0xFFD1)                                # Fehler der Displayleitung: kommt in diesem Lauf nicht vor
    return pruefe_stoerung(b, tun, G['EINSPRUNG'], ms_aus=3100.0, ms_reset=3200.0)


def t_crc_baustein(b):
    """CRC-Baustein rechnet falsch: der Selbsttest merkt es vor dem Kern"""
    p, c = P(), b.chip()
    alt = c._crc

    def kaputt(a, w):
        alt(a, w)
        if a == 0x3063 and c.crc_ctrl == 0:
            c.crc |= 0x0100
    c._crc = kaputt
    c.laufe(60)
    p(grund_nach_reset(c) == G['CRC'] and not c.kern_lief, 'Grund %s' % grund_nach_reset(c))
    return p


def t_ausgaenge(b):
    """Jeder Ausgang des Kerns landet am richtigen Pin mit dem richtigen Pegel, nichts sonst"""
    p, c = P(), b.chip()
    c.laufe(60)
    erlaubt = {(pins.PORTS.index(x.p), int(x.port[3])) for x in b.liste.pins if x.benutzt and x.richtung == 'AUS'}
    for soll in ({'PUMPE', 'EV_R'}, {'PUMPE', 'EV_TAN'}, {'PUMPE', 'EV_R', 'EV_C'}, {'SSR_KAFFEE'}, {'SSR_DAMPF'}, set()):
        for lampe in (0, 0x40):
            erzwinge(b, c, sum(KERN[n] for n in soll) | lampe)
            c.laufe(21)
            p(b.lasten(c.pegel) == soll | ({'LAMPE'} if lampe else set()), '%s verlangt, %s an' % (sorted(soll), sorted(b.lasten(c.pegel))))
    p(all(set(z) <= erlaubt for _, z in c.pinlog), 'Ausgang an fremdem Pin')
    ein = [0] * 8
    for x in b.liste.pins:
        if x.benutzt and x.richtung in ('EIN', 'EIN_PU', 'UART_PU', 'I2C') and x.aktiv != '?' and x.eindeutig:
            ein[pins.PORTS.index(x.p)] |= x.maske
    p(ein[1:3] == [0x41, 0x40] and c.ie == bytes(ein), 'Eingang offen, den niemand liest: %s' % c.ie.hex())
    p.sauber(c)
    return p


def _unzulaessig(b, *werte):
    p = P()
    for w in werte:
        c = b.chip(lpo_hz=LPO_LANGSAM)
        c.laufe(60)
        erzwinge(b, c, w)
        ab = len(c.pinlog)
        c.stopp_bei_reset = True
        c.laufe(90)
        p(grund_nach_reset(c) == G['AUSGANG'], '0x%02X: Grund %s' % (w, grund_nach_reset(c)))
        p(all(not b.lasten(z) for _, z in c.pinlog[ab:]), '0x%02X: Last an' % w)
    return p


def t_aus_unbelegt(b):
    """Ausgang verlangt, den es nicht gibt: sicherer Zustand"""
    return _unzulaessig(b, 0x80)


def t_aus_beide(b):
    """Beide Heizungen verlangt: sicherer Zustand"""
    return _unzulaessig(b, 0x30)


def t_aus_pumpe(b):
    """Pumpe ohne Einlass oder Ventil ohne Pumpe: sicherer Zustand"""
    return _unzulaessig(b, 0x01, 0x02, 0x04)


def t_register_verstellt(b):
    """Verstellte Pegel- und Richtungsregister stehen nach höchstens 10 ms wieder richtig"""
    p, c = P(), b.chip()
    c.laufe(65)
    gut = bytes(c.port), bytes(c.oe), bytes(c.ie)
    c.port[:], c.oe[:], c.ie[:] = b'\xff' * 8, b'\xff' * 8, b'\xff' * 8
    c.reg[0x30F1], c.reg[0x30F2] = 0xFF, 0
    c.laufe(12)
    p((bytes(c.port), bytes(c.oe), bytes(c.ie)) == gut, 'Port %s OE %s IE %s' % (c.port.hex(), c.oe.hex(), c.ie.hex()))
    p((c.reg[0x30F1], c.reg[0x30F2]) == (0x41, 0x40), 'Pull-ups Port B %02X, C %02X' % (c.reg[0x30F1], c.reg[0x30F2]))
    return p


def t_fallen(b):
    """Leerer Flash: sofort Reset und danach F20. Interrupt ohne Merker, auch über benutzte Vektoren, und SWI: sicherer Zustand"""
    p = P()
    for i, a in enumerate(b.leer(3)):
        def leer(c):
            c.pc = a + i                               # Jede Adresse ist ein ganzer Befehl
        e = nach_stoerung(b, leer, 0, ms_aus=0.01, ms_reset=0.02, durch=modell.ILOP)
        if isinstance(e, P):
            p.fehler += e.fehler
            continue
        q, c, _ = e
        c.stopp_bei_reset = False
        c.laufe(400)
        p.fehler += q.fehler
        p((status(c) or {}).get('fest') == 1 << 20 and not b.lasten(c.pegel), 'nach dem Füllbefehl: STATUS %s' % status(c))
    for v in (0xFFB0, 0xFFC4, 0xFFC6, 0xFFC8, 0xFFCC, 0xFFD8, 0xFFFC):
        def vektor(c):
            c.unterbrich(v)
        p.fehler += pruefe_stoerung(b, vektor, G['VEKTOR'], ms_aus=0.1).fehler
    return p


def t_eintritt(b):
    """Ein Irrläufer landet im Betrieb auf hal_start: sicherer Zustand, kein „Netz-Ein“"""
    def tun(c):
        c.pc = b.sym['_hal_start']
    return pruefe_stoerung(b, tun, G['EINTRITT'], ms_aus=0.1)


def t_verteiler(b):
    """Der Verteiler sieht auf die Merker, nicht auf den Vektor: jede Quelle über jeden Vektor, nichts geht verloren"""
    # Kommen Display und ESP auf die Mikrosekunde gleich an, bedient ein Interrupt beide, und eine Quelle steht nie allein da. Ob das
    # so fällt, hängt an der Länge des Programms davor, auch gegen das eigene Senden. Deshalb drei Lagen über eine Zeichenzeit (87 us),
    # in jeder darf nichts fehlen
    p = P()
    tausch = {0xFFD8: 0xFFCC, 0xFFCC: 0xFFCA, 0xFFD0: 0xFFC6, 0xFFCE: 0xFFD8, 0xFFCA: 0xFFCE, 0xFFC8: 0xFFD0, 0xFFC6: 0xFFC8}
    benutzt = set()
    for versatz in (0, 29, 58):
        c = b.chip()
        echt, le = c.unterbrich, Leitungen(b, c)

        def vertauscht(v, echt=echt):
            benutzt.add(v)
            echt(tausch[v])
        c.unterbrich = vertauscht
        speise(b, c, '_or_anz_senden', iter(b'Display'))
        c.anz.sende(b'\x11\x22', 60000 + versatz)
        c.anz.sende(b'\x55', fehler=2)
        c.anz.sende(b'\x33')
        c.sende(rahmen(1, 7, b'\0\1'), 60000 + 2 * versatz % 87)
        c.sende(b'\x55', fehler=2)
        c.sende(b'\0' + rahmen(2) + befehl(17, 5, 99))
        c.laufe(400)
        r, falsch = antworten(c)
        wo = 'Versatz %d us: ' % versatz
        p(falsch == 0 and (0x83, 7, bytes((1, 7, 0))) in r and any(t == 0x83 and f == 99 for t, f, _ in r), wo + 'Antworten fehlen')
        p(le.fehler() == (1, 1), wo + 'Fehlerzähler %s' % (le.fehler(),))
        p(bytes(le.an[0]) == b'\x11\x22\x33' and bytes(x for _, x in c.anz.gesendet) == b'Display',
          wo + 'Display: %s %s' % (le.an[0], c.anz.gesendet))
        p(b.ram(c, '_hal_ms', 4) > 330, wo + 'Zeit steht: %d ms' % b.ram(c, '_hal_ms', 4))
        p.sauber(c)
    p(benutzt == set(tausch), 'nicht jede Quelle kam vor: %s' % sorted(map(hex, set(tausch) - benutzt)))
    return p


def t_fremder_trimmwert(b):
    """In FF6E/FF6F steht ein anderer Trimmwert als in der Tafel des Programms: Der Takt folgt der Tafel"""
    class Fremd(Bau):
        def mit_trimm(self, trimm=TRIMM):
            ab = Bau.mit_trimm(self, trimm)
            ab[0x7F6E:0x7F70] = b'\x01\x9c'
            return ab
    e = Fremd.__new__(Fremd)
    e.__dict__.update(b.__dict__)
    return t_takt(e)


def t_fremde_daten(b):
    """EEPROM des Originals und NV_EEPROT mit Schutz: F22, nichts schaltet; Quittieren stellt Werkswerte her, der Schutz bleibt F22"""
    p, z = P(), random.Random(3)
    fremd = z.randbytes(256)
    for schutz, danach in ((0xFF, 0), (0x07, 1)):
        flash = b.mit_trimm()
        flash[0x7F7D] = schutz
        c = in_standby(b, flash=flash, eeprom=fremd)
        p(status(c)['fest'] >> 22 & 1 and not any(b.lasten(x) for _, x in c.pinlog), 'EEPROT %02X: STATUS %s' % (schutz, status(c)))
        c.laufe(1500)                                 # erst schreibt der Kern den Ring der Füllmarke neu
        c.sende(befehl(QUITTIEREN, 22, 3))
        c.laufe(20)
        vorspulen(b, c)
        c.laufe(2500)
        p(status(c)['fest'] >> 22 & 1 == danach, 'EEPROT %02X nach dem Quittieren: STATUS %s' % (schutz, status(c)))
        p(not any(b.lasten(x) for _, x in c.pinlog), 'Last an')
        p.sauber(c)
    return p


def t_sicher_bleibt_aus(b):
    """Nach dem sicheren Zustand meldet der Start F20 und schaltet nichts ein"""
    p, c = P(), b.chip()
    c.laufe(60)
    c.ram[K['HAL_WAECHTER']] = 0
    c.laufe(60)
    ab, pl = len(c.gesendet), len(c.pinlog)
    c.sende(rahmen(1, 0, b'\0\1'), 50000)
    c.laufe(500)
    p(len(c.resets) == 1 and c.srs == 0x20, 'Resets %s' % c.resets)
    s = status(c)
    p(s and s['zustand'] == 12 and s['fest'] == 1 << 20, 'STATUS %s' % s)
    a = [n for t, _, n in antworten(c, ab)[0] if t == 0x80]
    p(a and a[0][6] == 3, 'gemeldete Ursache %s' % (a and a[0][6]))
    p(all(not b.lasten(z) for _, z in c.pinlog[pl:]), 'Last an')
    return p


def t_uart(b):
    """HALLO und Befehl beantwortet, STATUS alle 100 ms, Dauerempfang ohne Verlust, Empfänger erholt sich nach Fehlern"""
    p, c = P(), b.chip()
    empfangen = []
    c.hake(b.sym['_or_empfang'], lambda k: empfangen.append(k.a))
    c.sende(rahmen(1, 7, b'\0\1'), 60000)
    c.laufe(200)
    r, falsch = antworten(c)
    p(falsch == 0, '%d Rahmen unlesbar' % falsch)
    h = [n for t, f, n in r if t == 0x80 and f == 7]
    p(h and h[0][6] == 1 and h[0][10] == 2, 'HALLO_ANTWORT %s' % h)
    p((0x83, 7, bytes((1, 7, 0))) in r, 'ANTWORT auf HALLO fehlt')
    empfangen.clear()
    z = random.Random(5)
    flut = bytes(z.randrange(256) for _ in range(3000))
    c.sende(flut)
    c.laufe(300)
    p(bytes(empfangen) == flut, 'Dauerempfang: %d von %d Byte' % (len(empfangen), len(flut)))
    c.sende(b'\x55', fehler=2)                         # Rahmenfehler
    c.sende(b'\x55', fehler=4)                         # Störung
    c.sende(b'\0' + rahmen(2) + befehl(17, 5, 99))
    ab = len(c.gesendet)
    c.laufe(300)
    p(any(t == 0x83 and f == 99 for t, f, _ in antworten(c, ab)[0]), 'nach Fehlern keine Antwort')
    p(b.ram(c, '_hal_uart_fehler') == 2, 'Fehlerzähler %d' % b.ram(c, '_hal_uart_fehler'))
    c.esp.s1 |= 0x28                                       # Überlauf: OR und RDRF stehen
    c._irq()
    c.sende(b'\0' + befehl(17, 5, 100))
    ab = len(c.gesendet)
    c.laufe(200)
    p(any(t == 0x83 and f == 100 for t, f, _ in antworten(c, ab)[0]), 'nach Überlauf keine Antwort')
    n = sum(1 for t, _, _ in antworten(c)[0] if t == 0x81)
    p(8 <= n <= 11, '%d STATUS in 1 s' % n)
    p(c.max_i < 1600 / 4, 'Interrupts bis %d Bustakte gesperrt' % c.max_i)
    p.sauber(c)
    return p


def t_baudtoleranz(b):
    """Takt ±2 % daneben (DS Tab. 12): beide Leitungen laufen; bei 5 % nicht mehr (sonst prüfte das Modell nichts)"""
    p, text = P(), bytes(range(256))
    for ab, soll in ((0.02, True), (-0.02, True), (0.05, False)):
        c = b.chip(fehltakt=ab)
        le = Leitungen(b, c)
        speise(b, c, '_or_anz_senden', iter(text))
        c.anz.sende(text, 60000)
        c.sende(rahmen(1, 7, b'\0\1'), 60000)
        c.laufe(100)
        p((bytes(le.an[0]) == text) == soll, '%+.0f %%: Empfang vom Display %s' % (ab * 100, not soll))
        # Das Modell beginnt ein Byte erst am Ende des laufenden Befehls: im Mittel 0,09 µs später, also 0,1 %. Darum zählt jede
        # Lücke einzeln (unter 1 µs), und die Rate darf um 0,25 % abweichen
        g, byte = c.anz.gesendet, 10e6 / 115200 / (1 + ab)
        lang = [b1[0] - b0[0] - byte for b0, b1 in zip(g, g[1:])]
        p(bytes(x for _, x in g) == text and -0.1 < min(lang) and max(lang) < 1 and abs(sum(lang) / 255 / byte) < 0.0025,
          '%+.0f %%: Senden zum Display, Lücken %.2f bis %.2f µs' % (ab * 100, min(lang), max(lang)))
        p(any(t == 0x80 for t, _, _ in antworten(c)[0]) == soll, '%+.0f %%: Antwort %s' % (ab * 100, not soll))
    return p


# ---------------------------------------------------------------- Beide Leitungen
def beide(b, **k):
    """Chip im Betrieb mit Aufzeichnung beider Leitungen"""
    c = b.chip(**k)
    le = Leitungen(b, c)
    c.laufe(60)
    while any(s.schieber < modell.UNENDLICH for s in c.scis):      # was der Kern beim Start sendet, zählt nicht mit
        c.laufe(1)
    return P(), c, le


def volle_last(b, c, le, ms, samen, wer=(0, 1)):
    """Beide Richtungen der genannten Leitungen ab jetzt ohne Lücke belegt. Liefert je Leitung (kommt herein, geht hinaus)."""
    aus = {}
    for i in wer:
        z = random.Random(samen + i)
        flut, quelle = z.randbytes(int(ms * 11.52)), endlos(samen + 7 + i)
        speise(b, c, le.SENDEN[i], quelle)
        c.scis[i].sende(flut, z.uniform(0, 87))
        aus[i] = flut, endlos(samen + 7 + i)
    return aus


def nichts_verloren(p, c, le, wo, last, ms, voll=True):
    for i, (herein, hinaus) in last.items():
        s, name = c.scis[i], ('Display', 'ESP')[i]
        p(bytes(le.an[i]) == herein and not s.verloren, '%s, %s: %d von %d Byte empfangen, %d verworfen' % (wo, name, len(le.an[i]), len(herein), s.verloren))
        p(le.fehler()[i] == le.f0[i], '%s, %s: Fehlerzähler %s' % (wo, name, le.fehler()))
        weg = [x for _, x in s.gesendet]
        p(weg == [next(hinaus) for _ in weg], '%s, %s: falsche Bytes gesendet' % (wo, name))
        p(not voll or len(weg) >= (ms - 14) * 11.5, '%s, %s: nur %d Byte in %d ms gesendet' % (wo, name, len(weg), ms))


def langsamste_uhr(b, c):
    """Uhr mit der längsten Zeit je Takt: hält SDA acht Takte lang fest und quittiert nicht. Fragt in jedem Takt des Kerns."""
    z = UhrLauf(b, c, adresse=0xA0)

    def neu(k, alt=c.haken[b.sym['_hal_uhr_takt']]):
        k.ram[b.sym['_or_uhr_auftrag']], k.ram[b.sym['_or_uhr_schritt']] = 0x0C, 0
        z.u.n, z.u.klemme = 0, ('SDA', 0, 9)
        z.u.leitung()
        alt(k)
    c.hake(b.sym['_hal_uhr_takt'], neu)
    return z


def t_volllast(b):
    """Beide Leitungen in beiden Richtungen ohne Lücke belegt: kein Byte verloren, Takt bleibt bei 10 ms"""
    p, m = P(), {}
    for samen in range(3):                             # jedes Mal eine andere Lage der Zeichen zueinander
        q, c, le = beide(b)
        langsamste_uhr(b, c)
        le.null()
        last = volle_last(b, c, le, 1000, samen * 20)
        c.laufe(1030)
        nichts_verloren(q, c, le, 'Lage %d' % samen, last, 1030)
        le.ruhig(q, 'Lage %d' % samen, 1030)
        q.sauber(c)
        p.fehler += q.fehler
        m = {k: max(w, m.get(k, 0)) for k, w in le.masse().items()}
    p(m['isr_last'] < 0.35, 'Interrupts brauchen %.0f %% der Zeit' % (100 * m['isr_last']))
    p.masse = m
    return p


def t_alle_quellen(b):
    """Alle fünf Quellen melden sich im selben Takt, der Zeitzähler läuft über: Laufzeit am Stück, Reihenfolge, nichts fehlt"""
    p, c, le = beide(b)
    von, bis = b.sym['_hal_warte_takt'], b.ende('_hal_warte_takt')
    while c.i or not von <= c.pc < bis or c.irq or c.mt_naechst - c.t < 4000:       # nur zwischen zwei Takten, weit weg vom nächsten Tick
        c.laufe(0.01)
    folge, lesen, schreiben = [], c._reg_lesen, c._reg_schreiben
    c._reg_lesen = lambda a: (folge.append(('liest', a)) if a in (0x3087, 0x308F) else None, lesen(a))[1]
    c._reg_schreiben = lambda a, w: (folge.append(('schreibt', a)) if a in (0x18, 0x3087, 0x308F) else None, schreiben(a, w))[1]
    le.null()
    ms = b.sym['_hal_ms']
    c.ram[ms:ms + 4] = b'\x00\xff\xff\xff'                # längster Weg im Zeitzweig: Übertrag durch alle vier Byte
    for s, ring in zip(c.scis, ('_hal_anz_', '_hal_')):
        l = c.ram[b.sym[ring + 'tx_l']]
        c.ram[b.sym[ring + 'tx'] + l], c.ram[b.sym[ring + 'tx_s']] = 0x5A, l + 1 & 0xFF
        s.r[3], s.rd, s.rd_ab, s.s1 = 0xAC, 0xA5, c.t, 0xE0
    c.mt_tof = 1
    c._irq()
    c._plane()
    c.laufe(0.05)
    p(folge[:5] == [('schreibt', 0x18), ('liest', 0x3087), ('liest', 0x308F), ('schreibt', 0x3087), ('schreibt', 0x308F)], 'Reihenfolge %s' % folge)
    p(c.ram[ms:ms + 4] == b'\x01\0\0\0', 'Zeitzähler %s' % c.ram[ms:ms + 4].hex())
    for ring in ('_hal_anz_', '_hal_'):
        s, l = (c.ram[b.sym[ring + 'rx' + x]] for x in ('_s', '_l'))
        p(s == l + 1 and c.ram[b.sym[ring + 'rx'] + l] == 0xA5, '%srx: Byte fehlt' % ring)
    # Danach kommt je Sender höchstens noch der Interrupt „Puffer leer“, er gehört zur selben Kette
    p(0 < c.max_kette < 800, 'Kette %d Bustakte' % c.max_kette)
    p(max(s.max_warten for s in c.scis) < 400, 'Empfang wartet %d Bustakte' % max(s.max_warten for s in c.scis))
    p.masse = {'alle': c.max_kette, 'warten': max(s.max_warten for s in c.scis)}
    return p


def _stumm(b, still):
    """Eine Gegenstelle fehlt (Leitung in Ruhe, ihr Sender im Chip klemmt sogar), die andere läuft unter Volllast."""
    p, wo = P(), ('Display', 'ESP')[still] + ' stumm'
    for klemmt in (False, True):
        q, c, le = beide(b)
        c.scis[still].sender_tot = klemmt
        speise(b, c, le.SENDEN[still], endlos(3))
        le.null()
        last = volle_last(b, c, le, 1000, 50, (1 - still,))
        c.laufe(1030)
        nichts_verloren(q, c, le, wo, last, 1030)
        le.ruhig(q, wo, 1030)
        q(not le.an[still] and le.fehler()[still] == 0, '%s: Bytes empfangen' % wo)
        q((len(c.scis[still].gesendet) == 0) == klemmt, '%s: gesendet %d' % (wo, len(c.scis[still].gesendet)))
        q.sauber(c)
        p.fehler += q.fehler
    return p


def t_display_stumm(b):
    """SCI0 stumm oder ihr Sender klemmt: der ESP merkt nichts davon"""
    return _stumm(b, 0)


def t_esp_stumm(b):
    """SCI1 stumm oder ihr Sender klemmt: das Display merkt nichts davon"""
    return _stumm(b, 1)


def t_dauer_low(b):
    """Dauer-Low auf einer oder beiden Leitungen: kein Interruptsturm, der Takt läuft, die andere verliert nichts, danach geht es weiter"""
    p = P()
    for tief in ((0,), (1,), (0, 1)):
        for wiederholt in (False, True):               # so steht es im Handbuch, und das Schlimmste, was der Baustein tun könnte
            q, c, le = beide(b)
            wo = 'low auf %s, %s' % (' und '.join(('Display', 'ESP')[i] for i in tief), 'ein Fehler je Zeichenzeit' if wiederholt else 'einmal Break')
            le.null()
            last = volle_last(b, c, le, 500, 70, [i for i in (0, 1) if i not in tief])
            for i in tief:
                c.scis[i].low_wiederholt = wiederholt
                c.scis[i].lege('low')
            c.laufe(530)
            nichts_verloren(q, c, le, wo, last, 530)
            le.ruhig(q, wo, 530)
            q(le.last() < 0.35, '%s: Interrupts brauchen %.0f %% der Zeit' % (wo, 100 * le.last()))
            for i in tief:
                q(not le.an[i], '%s: %d Bytes an den Kern' % (wo, len(le.an[i])))
                q(wiederholt or le.fehler()[i] == 1, '%s: Fehlerzähler %s' % (wo, le.fehler()))
                c.scis[i].lege('ruhe')
                c.scis[i].sende(b'\x01\x80\xff', 500)
            c.laufe(20)
            for i in tief:
                q(bytes(le.an[i]) == b'\x01\x80\xff', '%s, danach: %s' % (wo, le.an[i]))
            q.sauber(c)
            p.fehler += q.fehler
    return p


def t_stecker_ab(b):
    """Stecker ab, einzeln und beide, ab dem Einschalten: Der Pull-up hält die Leitung in Ruhe, kein einziges Störzeichen"""
    p = P()
    for offen in ((0,), (1,), (0, 1)):
        c = b.chip()
        le = Leitungen(b, c)
        for i in offen:
            c.scis[i].lege('offen')
        c.laufe(400)
        p(all(not le.an[i] and not le.fehler()[i] for i in offen), 'offen %s: %d und %d Zeichen, Fehler %s' % (offen, len(le.an[0]), len(le.an[1]), le.fehler()))
        p.sauber(c)
    return p


def t_sci_register(b):
    """Jedes Register einer SCI verstellt: nach höchstens 10 ms wieder richtig, der Rest im Puffer geht hinaus, die andere verliert nichts"""
    p, gut = P(), {0: 0, 1: K['HAL_SCI_SBR'], 2: 0, 5: 0, 6: K['HAL_SCI_C3']}
    for i in (0, 1):
        q, c, le = beide(b)
        last = volle_last(b, c, le, 9 * 40, 90)
        le.null()
        for r, w in ((0, 1), (1, 11), (2, 0x10), (3, 0), (3, 0x08), (3, 0x2E), (5, 0x10), (6, 0)):
            # Verschwindet TIE, während der Verteiler schon läuft, findet er keine Quelle: sicherer Zustand, so verlangt. Hier geht es
            # um die Heilung, also nicht mitten im Interrupt (gemessen: 8 von 240 Zeitpunkten, alle im Interrupt)
            while c.isr:
                c.laufe(0.003)
            c.scis[i].r[r] = w
            c._irq()
            c._plane()
            c.laufe(12)
            r3 = c.scis[i].r[3]
            q({k: c.scis[i].r[k] for k in gut} == gut and r3 & 0x7F == K['HAL_SCI_C2_EIN'], 'SCI%d Register %d = %02X bleibt: %s' % (i, r, w, c.scis[i].r))
            ab = len(c.scis[i].gesendet), len(le.an[i])
            c.laufe(28)
            q(len(c.scis[i].gesendet) - ab[0] > 300 and len(le.an[i]) - ab[1] > 200, 'SCI%d Register %d = %02X: danach steht die Leitung' % (i, r, w))
        c.laufe(60)
        nichts_verloren(q, c, le, 'SCI%d verstellt' % i, {1 - i: last[1 - i]}, 380)
        q.sauber(c)
        p.fehler += q.fehler
        p.fehler += pruefe_stoerung(b, lambda c: c.scis[i].schreibe(3, 0x6C), G['VEKTOR'], ms_aus=0.2).fehler      # TCIE: Interrupt, den niemand kennt
    q, c, le = beide(b)
    for w in (0x7E & ~0x20, 0x7E & ~0x10, 0):                                        # Takt der Bausteine aus
        c._takte_der_bausteine(w)
        c.laufe(12)
        le.null()
        last = volle_last(b, c, le, 50, 95)
        c.laufe(80)
        nichts_verloren(q, c, le, 'SCG_C3 war %02X' % w, last, 80)
        for n in le.SENDEN:
            speise(b, c, n, iter(b''))
        c.laufe(40)
    q.sauber(c)
    p.fehler += q.fehler
    return p


def t_flut(b):
    """Dauerplappern auf beiden Leitungen (Nullen, Zufall, gültige Rahmen), auch beim schnellsten LPO: Takt und Füttern bleiben in der Frist"""
    p, m = P(), {}
    frage = b'\0' + rahmen(1, 7, b'\0\1') + rahmen(5, 3, b'\0\0') + rahmen(2)
    for wo, muster in (('Nullen', b'\0'), ('Zufall', random.Random(4).randbytes(997)), ('Rahmen', frage), ('0xFF', b'\xff')):
        q, c, le = beide(b, lpo_hz=LPO_SCHNELL)
        le.null()
        for s in c.scis:
            s.sende((muster * (5800 // len(muster) + 1))[:5760], 20)
        c.laufe(520)
        le.ruhig(q, wo, 520)
        q(not any(s.verloren for s in c.scis), '%s: Zeichen verworfen' % wo)
        q.sauber(c)
        p.fehler += q.fehler
        m = {k: max(w, m.get(k, 0)) for k, w in le.masse().items()}
    p.masse = m
    return p


ROH_MAX = 124                                          # RR_ANZ_ROH_MAX


def t_roh(b):
    """Roh-Modus am Display (RR_ANZ_ROH): ESP ohne Lücke mit längsten Nachrichten, alles kommt 1:1 an CN5 an, Antworten 1:1 zurück, Takt unter 10 ms"""
    p, m, z = P(), {}, random.Random(8)
    for wo, fuellung, zurueck in (('Zufall', None, 8), ('Nullen', 0, 8), ('Display plappert', None, None)):
        q, c, le = beide(b)
        c.sende(befehl(STANDBY, 0, 1))
        c.laufe(200)
        langsamste_uhr(b, c)
        n = 1000 * 1152 // 100 // (ROH_MAX + 7)
        roh = [bytes(ROH_MAX) if fuellung == 0 else z.randbytes(ROH_MAX) for _ in range(n)]
        c.sende(rahmen(0x0A, 255, b'\x5A'))
        c.laufe(40)
        le.null()
        c.sende(b''.join(rahmen(0x0A, i, d) for i, d in enumerate(roh)), 20)
        # Das Display quittiert jeden Rahmen mit 8 Byte, oder es redet ohne Pause (dann zählt nur die Zeit)
        antwort = z.randbytes(8 * n if zurueck else 11000)
        if zurueck:
            for i in range(n):
                c.anz.sende(antwort[8 * i:8 * i + 8], 3000)
                c.laufe(ROH_MAX * 0.0868 + 0.6)
        else:
            c.anz.sende(antwort, 20)
            c.laufe(1000)
        c.laufe(60)
        aus, falsch = antworten(c)
        q(not falsch, '%s: %d unlesbare Rahmen' % (wo, falsch))
        ok = [f for t, f, d in aus if t == 0x83 and d[0] == 0x0A and d[2] == 0]
        q(ok == list(range(n)) or not zurueck, '%s: Quittungen %s' % (wo, ok))
        kam = bytes(x for _, x in c.anz.gesendet)
        q(kam == b''.join(roh), '%s: an CN5 kamen %d von %d Byte' % (wo, len(kam), n * ROH_MAX))
        if zurueck:
            rueck = b''.join(d for t, _, d in aus if t == 0x88)
            q(rueck == antwort, '%s: zurück %d von %d Byte' % (wo, len(rueck), len(antwort)))
        q(status(c)['aus'] == 0, '%s: Last an' % wo)
        # Redet das Display dazu ohne Pause (kein T5 tut das), darf ein Takt länger werden: Es ist alles aus, nur der Watchdog zählt
        q(le.takte and max(le.takte) < (10 if zurueck else 12.5), '%s: Takt dauert %.2f ms' % (wo, max(le.takte)))
        q(c.max_fuetter_abstand < 25600, '%s: %.1f ms ohne Füttern' % (wo, c.max_fuetter_abstand / 1000))
        q(not any(s.verloren for s in c.scis), '%s: Zeichen verworfen' % wo)
        q.sauber(c)
        p.fehler += q.fehler
        m.update({k: max(w, m.get(k, 0)) for k, w in le.masse().items() if zurueck or k != 'takt'})
        m['roh_' + wo] = max(le.takte)
    # Die längste Antwort, die ein T5 geben kann (0x7D Worte), an jeder Stelle des 100-ms-Laufs: kein Byte fehlt
    q, c, le = beide(b)
    c.sende(befehl(STANDBY, 0, 1))
    c.laufe(200)
    for i in range(20):
        c.sende(rahmen(0x0A, i, z.randbytes(9)))
        c.laufe(33)
        c.gesendet.clear()
        d = z.randbytes(259)
        c.anz.sende(d, 0)
        c.laufe(70)
        rueck = b''.join(n for t, _, n in antworten(c)[0] if t == 0x88)
        q(rueck == d, 'längste Antwort %d: %d Byte, gleich %s' % (i, len(rueck), rueck == d))
    # Durchsatz: Der ESP hat so viele Nachrichten unterwegs, das Display quittiert 1 ms nach dem letzten Byte
    for fenster in (1, 2, 4):
        c.gesendet.clear()
        c.anz.gesendet.clear()
        t0, weg, da, n = c.us(), 0, 0, 40
        while da < n and c.us() - t0 < 3e6:
            kam = len(c.anz.gesendet) // ROH_MAX
            while weg < min(n, da + fenster):
                c.sende(rahmen(0x0A, weg, z.randbytes(ROH_MAX)), 0)
                weg += 1
            c.laufe(1)
            for _ in range(len(c.anz.gesendet) // ROH_MAX - kam):
                c.anz.sende(b'\x5A\xA5\x05\x82OK\0\0', 0)
            da = sum(len(d) for t, _, d in antworten(c)[0] if t == 0x88) // 8
        q(da == n, 'Fenster %d: %d von %d quittiert' % (fenster, da, n))
        m['roh_kb_s_%d' % fenster] = round(n * 116 / 1024 / ((c.us() - t0) / 1e6), 1)
    q(m['roh_kb_s_2'] > 4, 'Durchsatz %s' % m)
    q.sauber(c)
    p.fehler += q.fehler
    p.masse = m
    return p


def t_mini(b):
    """Shot-Timer an CN9: Jedes Byte vom ESP geht unverändert mit 9600 Baud hinaus, danach ist der Pin wieder frei; auch unter voller Last"""
    p, c = P(), in_standby(b)
    daten = bytes(range(0, 256, 5)) + b'\xff\0'
    p(not c.mini.treibt and c.mini.offen is None and not c.mini.gesendet, 'Pin getrieben, bevor etwas kam')
    # Wie der ESP: das nächste 2 ms nach der Quittung oder 11,5 ms nach dem Senden. Steht die Quittung hinter STATUS an, kostete Warten einen Takt
    ab, folgen = len(c.gesendet), set()
    for i, x in enumerate(daten):
        bis = c.us() + 11500
        c.sende(rahmen(9, i, bytes((x,))))
        while c.us() < bis and i not in {f for t, f, _ in antworten(c, ab)[0] if t == 0x83}:
            c.laufe(0.5)
        if c.us() < bis - 2000:
            c.laufe(2)
    c.laufe(30)
    folgen = [f for t, f, _ in antworten(c, ab)[0] if t == 0x83]
    p(folgen == list(range(len(daten))), 'Quittungen %s' % folgen)
    c.laufe(20)
    p(not c.mini.verschluckt, '%d Bytes beim Abschalten verschluckt: An der Maschine blieb das Display so ohne Daten' % c.mini.verschluckt)
    p(bytes(g[1] for g in c.mini.gesendet) == daten, 'kam an: %s' % bytes(g[1] for g in c.mini.gesendet).hex())
    p(all(abs(g[2] / 9600 - 1) < 0.02 for g in c.mini.gesendet), 'Baudrate %s' % sorted({round(g[2]) for g in c.mini.gesendet}))
    p(len(c.mini.treibt) == len(daten) and c.mini.offen is None, 'Pin nicht nach jedem Byte frei: %d' % len(c.mini.treibt))
    laenge = max((bis - ab for ab, bis in c.mini.treibt), default=0)
    p(0 < laenge < 2500, 'Pin %d us am Stück getrieben' % laenge)
    abstand = [b2[0] - a[0] for a, b2 in zip(c.mini.gesendet, c.mini.gesendet[1:])]
    p(max(abstand, default=0) < 15000, 'Abstand %d us, der Timer verwirft den Rahmen ab 20 ms' % max(abstand, default=0))
    for n in (b'', b'\1\2'):
        c.sende(rahmen(9, 0, n))
        c.laufe(30)
    p(len(c.mini.gesendet) == len(daten), 'falsche Länge durchgereicht')
    p.sauber(c)
    # Volle Last: 100 Byte je Sekunde fürs Display am Timer, dazu Dauerbetrieb auf CN5, langsamste Uhr
    q, c, le = beide(b)
    langsamste_uhr(b, c)
    le.null()
    c.anz.sende(random.Random(5).randbytes(5760), 20)
    for i in range(50):
        c.sende(rahmen(9, i, bytes((i,))) + rahmen(2, i) + rahmen(5, i, b'\0\0'))
        c.laufe(10)
    c.laufe(20)
    le.ruhig(q, 'mit Shot-Timer', 520)
    q.sauber(c)
    p.fehler += q.fehler
    p.masse = le.masse()
    return p


def bis_reset(c, ms=4300):
    """Der Kern speichert erst und bringt Seite und Antwort hinaus, das darf bis zu 4 s dauern (ENDE_MAX). Danach noch die 110 ms der HAL"""
    ende = c.us() + ms * 1000
    while not c.resets and c.us() < ende:
        c.laufe(10)


def _neustart(b, vorher, direkt=False, **k):
    """NEUSTART beim schnellsten LPO, vorher() stellt die Lage her. direkt: Der Kern verlangt ihn sofort, sonst kommt der Befehl vom ESP."""
    p, c = P(), in_standby(b, lpo_hz=LPO_SCHNELL, **k)
    le = Leitungen(b, c)
    vorher(c, le)
    if direkt:                                         # der Kern wartete sonst, bis die Last vorbei ist
        c.ram[b.sym['_or_neustart']] = 1
    else:
        c.sende(b'\0' + befehl(NEUSTART, 0, 9))
    return p, c, le


def t_neustart_frist(b):
    """NEUSTART mit vollen Sendepuffern, klemmenden Sendern und Dauerplappern: Der Merker steht, bevor der Watchdog zubeißt (Ursache 4)"""
    p = P()

    def voll(c, le):
        for n in le.SENDEN:
            speise(b, c, n, endlos(5))

    def flut(c, le):
        voll(c, le)
        z = random.Random(6)
        c.anz.sende(z.randbytes(1500))
        c.sende(z.randbytes(300))

    def klemmt(*wer):
        def f(c, le):
            voll(c, le)
            for i in wer:
                c.scis[i].sender_tot = True
        return f

    def tief(c, le):
        flut(c, le)
        c.anz.low_wiederholt = True
        c.anz.lege('low')
    for wo, vorher in (('Puffer voll', voll), ('Puffer voll und Dauerempfang', flut), ('Display klemmt', klemmt(0)), ('ESP klemmt', klemmt(1)),
                       ('beide klemmen', klemmt(0, 1)), ('Display dauernd low', tief)):
        for versatz in (0, 3.3, 6.7):                  # früh oder spät im Takt
            q, c, le = _neustart(b, lambda c, le: (c.laufe(versatz), vorher(c, le)), direkt=True)
            if wo == 'Puffer voll und Dauerempfang':
                c.sende(random.Random(7).randbytes(600))
            c.stopp_bei_reset = True
            c.laufe(110)
            p(len(c.resets) == 1 and c.resets[0][3] == G['NEUSTART'] and c.resets[0][1] == modell.WDOG, '%s, Versatz %.1f: Resets %s' % (wo, versatz, c.resets))
            p(not c.verstoesse, '%s: %s' % (wo, c.verstoesse[:2]))
    return p


def t_neustart_leert(b):
    """NEUSTART: Was in beiden Sendepuffern steht, geht noch ganz hinaus, solange es in die Frist passt"""
    text = bytes(range(1, 91))                         # 90 Byte = 7,8 ms, die Grenze liegt bei 10

    def vorher(c, le):
        def f(k):
            speise(b, c, '_or_anz_senden', iter(text))
            c.anz.gesendet.clear()                     # vom ESP bleibt alles: Seine Antwort läuft hier schon
        c.hake(b.sym['_hal_neustart'], f)
    p, c, le = _neustart(b, vorher)
    c.stopp_bei_reset = True
    bis_reset(c)
    p(len(c.resets) == 1 and c.resets[0][3] == G['NEUSTART'], 'Resets %s' % c.resets)
    p(bytes(x for _, x in c.anz.gesendet) == text, 'Display: %d von %d Byte' % (len(c.anz.gesendet), len(text)))
    r, falsch = antworten(c)
    p(any(t == 0x83 and f == 9 for t, f, _ in r) and not falsch, 'Antwort an den ESP fehlt')
    return p


def t_adc(b):
    """Summe aus 16 Wandlungen je Fühler, jeder am Pin aus pins.def; Ausfall und falsche Kontrollwerte liefern 0 (Kern: F01, F02)"""
    p, c = P(), b.chip()
    kaffee, dampf = (pins.ADP[b.liste.pin(n).port] for n in ('NTC_KAFFEE', 'NTC_DAMPF'))
    c.analog[kaffee], c.analog[dampf] = 2345, 1234
    c.laufe(100)
    adr = b.sym['_or_ein'] + 4
    lies = lambda: tuple(int.from_bytes(c.ram[adr + i:adr + i + 2], 'big') for i in (0, 2))   # noqa: E731
    p(lies() == (2345 * 16, 1234 * 16), 'Summen %s' % (lies(),))
    c.analog[kaffee], c.analog[dampf] = 0, 4095
    c.laufe(20)
    p(lies() == (0, 65520), 'offen/kurz %s' % (lies(),))
    c.analog[0], c.analog[1] = 2000, 2000
    # Einbruch der 5 V auf 3,2 V (Bandgap 1,16 V steigt auf 1485) und ein einzelner Ausreißer: Die Messung ist ratiometrisch und gilt weiter
    c.analog[23] = 1485
    c.laufe(300)
    p(lies() == (32000, 32000), 'bei 3,2 V verworfen: %s' % (lies(),))
    c.analog[23] = 958
    c.laufe(100)
    for kanal in (29, 30, 23):
        gut, einmal = c.analog[kanal], []
        c.analog[kanal] = lambda gut=gut, einmal=einmal: gut if einmal else (einmal.append(1) or 2222)
        for _ in range(12):
            c.laufe(10)
            p(lies() == (32000, 32000), 'einzelner Ausreißer an Kontrolle %d verwirft' % kanal)
        p(einmal, 'Kontrolle %d nicht gelesen' % kanal)
        c.analog[kanal] = gut
    for kanal, falsch in ((29, 3900), (30, 200), (23, 600), (23, 1800)):
        gut = c.analog[kanal]
        c.analog[kanal] = falsch
        c.laufe(300)
        for _ in range(9):                             # bleibt dabei, auch wenn die beiden anderen Kontrollen stimmen
            c.laufe(10)
            p(lies() == (0, 0), 'Kontrolle %d = %d nicht bemerkt' % (kanal, falsch))
        c.analog[kanal] = gut
        c.laufe(45)
        p(lies() == (32000, 32000), 'nach Kontrolle %d nicht erholt: %s' % (kanal, lies()))
    c.adc_tot = True
    c.laufe(700)
    p(lies() == (0, 0), 'ADC tot: %s' % (lies(),))
    s = status(c)
    p(s and s['aktiv'] & 6 == 6 and s['zustand'] == 12, 'Kern meldet %s' % s)
    p.sauber(c)
    return p


STANDBY, QUITTIEREN, NEUSTART = 2, 4, 14


def in_standby(b, **k):
    c = b.chip(**k)
    c.sende(befehl(STANDBY, 0, 1), 100000)
    c.laufe(200)
    return c


def vorspulen(b, c):
    """Kürzt nur die 5 s Wartezeit des Kerns vor dem Speichern ab: ruft seine eigene 100-ms-Funktion 50-mal auf."""
    rufe_zwischen(b, c, '_or_ee_100ms', 50)


def rufe_zwischen(b, c, name, mal=1):
    von, bis = b.sym['_hal_warte_takt'], b.ende('_hal_warte_takt')
    while c.i or not von <= c.pc < bis:                # nur zwischen zwei Takten
        c.laufe(0.02)
    alt = c.a, c.x, c.h, c.pc, c.sp, c.c, c.v, c.hc, c.n, c.z
    for _ in range(mal):
        c.rufe(b.sym[name])
    c.a, c.x, c.h, c.pc, c.sp, c.c, c.v, c.hc, c.n, c.z = alt


def t_eeprom(b):
    """Einstellung über die UART speichern, Netz aus, Netz ein: Wert ist da. Beide Lesarten des FCCOB, Takt bleibt frei"""
    p = P()
    for byte in ('lo', 'hi'):
        c = in_standby(b, nvm_byte=byte)
        c.sende(einst(0, 9150, 2))                     # soll_kaffee
        c.laufe(20)
        vorspulen(b, c)
        c.laufe(2300)
        p.sauber(c)
        p(c.eeprom != bytearray(b'\xff' * 256), '%s: nichts geschrieben' % byte)
        d = b.chip(eeprom=c.eeprom, nvm_byte=byte)
        d.sende(rahmen(5, 3, b'\0\0'), 80000)
        d.laufe(150)
        w = [n for t, f, n in antworten(d)[0] if t == 0x84 and f == 3]
        p(w and int.from_bytes(w[0][2:6], 'little') == 9150, '%s: gelesen %s' % (byte, w))
        p(not status(d)['fest'], '%s: Fehler nach dem Neustart %x' % (byte, status(d)['fest']))
        p(c.max_fuetter_abstand < 17000, 'EEPROM hält die Schleife auf')
    return p


def _eeprom_fehler(b, was):
    p, c = P(), in_standby(b)
    if was == 'tot':
        c.nvm_tot = True
    else:
        c.nvm_fehler = was
    c.sende(einst(0, 9150, 2))
    c.laufe(20)
    vorspulen(b, c)
    c.laufe(700)
    p.sauber(c)
    p(status(c)['fest'] >> 22 & 1, '%s: F22 fehlt, STATUS %s' % (was, status(c)))
    return p


def t_eeprom_mgstat(b):
    """EEPROM meldet einen Fehler: F22"""
    return _eeprom_fehler(b, 'mgstat')


def t_eeprom_kippt(b):
    """EEPROM behält den Wert nicht: das Rücklesen merkt es, F22"""
    return _eeprom_fehler(b, 'kippt')


def t_eeprom_klebt(b):
    """EEPROM-Sektor nicht ganz gelöscht: F22"""
    return _eeprom_fehler(b, 'klebt')


def t_eeprom_tot(b):
    """EEPROM-Befehl endet nie: F22, die Schleife läuft weiter"""
    return _eeprom_fehler(b, 'tot')


def t_ursache(b):
    """Resetursache aus SRS und Merker, dazu die beiden Zähler und der letzte Grund"""
    p, c = P(), b.chip()
    c.laufe(60)
    m = K['HAL_M_GRUND']
    n, l, x = G['NEUSTART'], G['LADER'], G['STAPEL']
    # SRS, Merker, Merker invertiert, ZAHL, SUMME, LETZTER -> Ursache, ZAHL, SUMME, LETZTER. hal_sicher() hat ZAHL und LETZTER schon gesetzt
    for srs, g, gn, zahl, summe, letzter, u, zahl2, summe2, letzter2 in (
            (0x182, 0, 0, 99, 98, 97, 1, 0, 0, 0), (0x180, n, n ^ 255, 99, 98, n, 1, 0, 0, 0),    # Netz-Ein: das RAM ist Zufall
            (0x02, n, n ^ 255, 3, 2, x, 5, 3, 2, x), (0x40, 0, 0, 3, 2, x, 2, 3, 2, x),          # Unterspannung, Pin: keine Störung
            (0x102, 0, 0, 0, 98, 97, 1, 0, 0, 0), (0xA502, n, n ^ 255, 99, 98, 97, 1, 0, 0, 0),  # Einbruch, bevor das Programm lief: Netz-Ein
            (0x20, n, n ^ 255, 3, 2, n, 4, 2, 2, n), (0x20, l, l ^ 255, 3, 2, l, 4, 2, 2, l),    # Befehle zählen nicht mit
            (0x20, n, n ^ 255, 0, 0, 0, 4, 0, 0, 0), (0x20, l, l ^ 255, 0, 0, 0, 4, 0, 0, 0),    # START durch den Lader: ZAHL ist schon 0
            (0x20, x, x ^ 255, 3, 2, x, 3, 3, 3, x), (0x20, x, x ^ 255, 255, 255, x, 3, 255, 255, x),
            (0x20, n, n, 3, 2, x, 3, 4, 3, 0), (0x20, 0, 0, 3, 2, x, 3, 4, 3, 0),                # Programm hing: niemand hat gezählt
            (0x20, 0, 0, 255, 255, 0, 3, 255, 255, 0), (0x60, n, n ^ 255, 3, 2, n, 3, 3, 3, n),
            (0x10, 0, 0, 0, 0, 0, 3, 1, 1, 0), (0x08, n, n ^ 255, 3, 2, n, 3, 3, 3, n), (0x04, 0, 0, 3, 2, 0, 3, 4, 3, 0),
            (0x00, n, n ^ 255, 3, 2, n, 3, 3, 3, n)):
        # HAL_M_LIEF: 1 vom letzten Lauf, 0 vom Lader nach Netz-Ein (oben 0x1..), sonst Zufall
        c.ram[K['HAL_M_LIEF']], srs = {0: 1, 1: 0}.get(srs >> 8, srs >> 8), srs & 0xFF
        c.srs, c.ram[m], c.ram[m + 1], c.sp, c.i = srs, g, gn, K['HAL_STAPEL_OBEN'], 1
        c.ram[K['HAL_M_SRS']] = 1                          # wie vom Lader hinterlassen
        wo = [K['HAL_M_' + z] for z in ('ZAHL', 'SUMME', 'LETZTER')]
        for a, w in zip(wo, (zahl, summe, letzter)):
            c.ram[a] = w
        text = 'SRS %02X, Merker %02X %02X, Zahl %d' % (srs, g, gn, zahl)
        ist = c.rufe(b.sym['_hal_ursache'])[1]
        p(ist == u, '%s: Ursache %d statt %d' % (text, ist, u))
        p([c.ram[a] for a in wo] == [zahl2, summe2, letzter2], '%s: Zahl, Summe, Letzter %s' % (text, [c.ram[a] for a in wo]))
        p(c.ram[m] == 0 == c.ram[m + 1], 'Merker nicht gelöscht')
        p(c.ram[K['HAL_M_SRS']] == srs, 'SRS nicht eingetragen: Daran sieht der Lader, dass das Programm so weit kam')
        p(c.ram[K['HAL_M_LIEF']] == 1, 'HAL_M_LIEF nicht gesetzt')
        d = hd(b, c)
        p((d['srs'], d['grund'], d['abschaltungen']) == (srs, letzter2, summe2), '%s: or_hd %s' % (text, d))
    return p


def t_zaehler(b):
    """Störung mit und ohne Merker zählt je einmal, NEUSTART nicht; nach 60 s am Stück beginnt HAL_M_ZAHL bei 0, die Summe bleibt"""
    p, c = P(), b.chip()
    stand = lambda: (c.ram[K['HAL_M_ZAHL']], c.ram[K['HAL_M_SUMME']], c.ram[K['HAL_M_LETZTER']])   # noqa: E731
    c.laufe(60)
    p(stand() == (0, 0, 0), 'nach Netz-Ein %s' % (stand(),))
    c.ram[K['HAL_WAECHTER']] = 0
    c.laufe(180)
    p(stand() == (1, 1, G['STAPEL']) and hd(b, c)['grund'] == G['STAPEL'], 'nach F20 über hal_sicher() %s' % (stand(),))
    c.reset(modell.WDOG)                               # Programm hing irgendwo, der Watchdog griff ohne hal_sicher()
    c.laufe(180)
    p(stand() == (2, 2, 0) and hd(b, c)['abschaltungen'] == 2, 'nach dem Hänger %s' % (stand(),))
    c.ram[b.sym['_or_neustart']] = 1
    n = len(c.resets)
    c.laufe(120)
    p(len(c.resets) == n + 1 and stand() == (2, 2, G['NEUSTART']), 'nach NEUSTART %s, Resets %d' % (stand(), len(c.resets) - n))
    a = b.sym['_hal_sekunden']
    p(c.ram[a] == 0, 'Sekunden %d' % c.ram[a])
    c.laufe(2050)
    p(c.ram[a] == 2, 'nach 2 s zählt hal_sekunden %d' % c.ram[a])
    c.ram[a] = K['HAL_RUHIG_S'] - 2                    # vorgespult
    c.laufe(850)
    p(stand()[0] == 2, 'schon vor 60 s gelöscht')
    c.laufe(1200)
    p(stand() == (0, 2, G['NEUSTART']), 'nach 60 s %s' % (stand(),))
    c.ram[K['HAL_M_ZAHL']] = 5
    c.laufe(1100)
    p(c.ram[a] == K['HAL_RUHIG_S'] and c.ram[K['HAL_M_ZAHL']] == 5, 'löscht mehr als einmal')
    return p


def t_neustart_lader(b):
    """Befehl BOOTLOADER: Reset über den Watchdog, Merker HAL_G_LADER für den Lader. Startet das Programm danach, gilt Ursache 4 ohne Fehler"""
    p, c = P(), in_standby(b)
    merker = []
    c.hake(b.sym['_hal_start'], lambda k: merker.append((k.srs, k.ram[K['HAL_M_GRUND']], k.ram[K['HAL_M_GRUND_N']])))
    c.ram[b.sym['_or_neustart']] = 2
    c.laufe(120)
    p(merker == [(0x20, G['LADER'], G['LADER'] ^ 255)], 'der Lader fände %s' % merker)
    ab = len(c.gesendet)
    c.sende(rahmen(1, 0, b'\0\1'), 20000)
    c.laufe(200)
    a = [n for t, _, n in antworten(c, ab)[0] if t == 0x80]
    p(a and a[0][6] == 4 and not status(c)['fest'], 'Ursache %s, STATUS %s' % (a and a[0][6], status(c)))
    p(c.ram[K['HAL_M_ZAHL']] == 0, 'zählt als Störung')
    p(not c.verstoesse, '%s' % c.verstoesse[:2])
    return p


def t_diagnose(b):
    """or_hd: Fehlerzähler je Leitung, längster Takt, freier Stapel, Trimmwert, Lader, Schutz, Chipnummer, Version und CRC-32"""
    p, flash = P(), b.mit_trimm()
    flash[K['HAL_LADER_TAFEL'] + 2 - 0x8000] = 7
    c = b.chip(flash=flash)
    le = Leitungen(b, c)
    c.laufe(60)
    d, kopf = hd(b, c), abbild.lies_kopf(flash)
    p(kopf['crc'] and kopf['version'], 'der Kopf ist leer, der Lauf prüft nichts')
    soll = {'srs': 0x82, 'grund': 0, 'abschaltungen': 0, 'fehler_esp': 0, 'fehler_anzeige': 0, 'icstrm': TRIMM[0], 'ftrim': TRIMM[1], 'lader': 7,
            'fsec': 0xFE, 'fprot': c.nv['prot'], 'korrektur_aus': 0, 'uuid': int.from_bytes(c.uuid, 'big'), 'prog_version': kopf['version'], 'prog_crc': kopf['crc']}
    p({k: d[k] for k in soll} == soll, 'or_hd %s statt %s' % (d, soll))
    # Fehler: gezählt je Leitung, dazu, was der Kern selbst dort einträgt
    f = b.sym['_or_hd'] + 3
    c.ram[f:f + 4] = b'\x01\x05\x02\x06'
    c.esp.sende(b'\x55' * 30, 100, fehler=2)
    c.anz.sende(b'\x55' * 90, 100, fehler=4)
    c.laufe(60)
    d = hd(b, c)
    p((d['fehler_esp'], d['fehler_anzeige']) == (0x105 + 30, 0x206 + 90), 'Fehler %d und %d' % (d['fehler_esp'], d['fehler_anzeige']))
    c.ram[f:f + 4] = b'\xff\xf0\xff\xf0'
    c.esp.sende(b'\x55' * 40, 100, fehler=2)
    c.anz.sende(b'\x55' * 15, 100, fehler=4)
    c.laufe(60)
    d = hd(b, c)
    p((d['fehler_esp'], d['fehler_anzeige']) == (0xFFFF, 0xFFFF), 'Zähler laufen über: %04X %04X' % (d['fehler_esp'], d['fehler_anzeige']))
    # Längster Takt: mit Volllast und in Ruhe. Der Kern setzt ihn nach jeder Abfrage auf 0
    werte = []
    for wo, last in (('Volllast', True), ('Ruhe', False)):
        if last:
            volle_last(b, c, le, 500, 30)
            c.laufe(100)
        else:
            c.laufe(500)
            for n in le.SENDEN:
                speise(b, c, n, iter(b''))
        le.takte.clear()
        c.ram[f + 4:f + 6] = b'\0\0'
        c.laufe(300)
        ist, gemessen = hd(b, c)['takt_max_us'], 1000 * max(le.takte)
        werte.append(ist)
        p(gemessen - 700 < ist < gemessen + 700, '%s: längster Takt %d us, gemessen %.0f' % (wo, ist, gemessen))
    p(werte[0] > werte[1] > 0, 'Volllast und Ruhe nicht unterschieden: %s' % werte)
    c.laufe(400)
    a = K['HAL_STAPEL_UNTEN']
    while c.ram[a] == K['HAL_STAPELMUSTER']:
        a += 1
    p(a > K['HAL_STAPEL_UNTEN'] + 200 and hd(b, c)['stapel_frei'] == a - K['HAL_STAPEL_UNTEN'], 'Stapel frei %d statt %d' % (hd(b, c)['stapel_frei'], a - K['HAL_STAPEL_UNTEN']))
    c.ram[K['HAL_STAPEL_UNTEN'] + 90] = 0
    c.laufe(700)
    p(hd(b, c)['stapel_frei'] == 90, 'tieferer Stapel nicht gemeldet: %d' % hd(b, c)['stapel_frei'])
    p.sauber(c)
    return p


def t_neustart(b):
    """Befehl NEUSTART: Antwort geht noch hinaus, Reset über den Watchdog, der Kern meldet Ursache 4 ohne Fehler"""
    p, c = P(), in_standby(b)
    ab = len(c.gesendet)
    c.sende(befehl(NEUSTART, 0, 9))
    bis_reset(c)
    c.laufe(60)
    p(len(c.resets) == 1 and c.resets[0][3] == G['NEUSTART'], 'Resets %s' % c.resets)
    r, falsch = antworten(c, ab)
    p(any(t == 0x83 and f == 9 for t, f, _ in r) and falsch == 0, 'Antwort fehlt')
    ab = len(c.gesendet)
    c.sende(rahmen(1, 0, b'\0\1'), 20000)
    c.laufe(300)
    a = [n for t, _, n in antworten(c, ab)[0] if t == 0x80]
    p(a and a[0][6] == 4 and not status(c)['fest'], 'Ursache %s, STATUS %s' % (a and a[0][6], status(c)))
    p(not c.verstoesse, '%s' % c.verstoesse[:2])
    return p


def ntc_adc(grad, kessel):
    """ADC-Wert (12 Bit) eines Fühlers bei dieser Temperatur, nach der Tabelle, die der Kern gerade hat"""
    with open(pins.NTC_TABELLE, encoding='utf-8') as d:
        text = d.read()
    r25, b, pullup = (int(re.search(r'#define OR_NTC_%s (\d+)' % k, text).group(1)) for k in ('R25_' + kessel, 'B_' + kessel, 'PULLUP'))
    r = r25 * math.exp(b * (1 / (grad + 273.15) - 1 / 298.15))
    return round(4095 * r / (r + pullup))


def kennlinie(c, kaffee=60):
    """Fühler auf 60 °C bzw. „kaffee“ und Kennlinie als belegt gemeldet: Erst damit nimmt der Kern den Befehl EIN an."""
    c.analog[0], c.analog[1] = ntc_adc(60, 'DAMPF'), ntc_adc(kaffee, 'KAFFEE')
    c.sende(einst(einst_nr('KENNLINIE_BELEGT'), 1, 10), 400000)
    c.laufe(700)


def t_ruhe(b):
    """Prüfbau im Betrieb ohne Sondenschaltung: Sonde unbekannt, also laufen Dampfheizung, Pumpe und Ventile nie; nach 10 s F13 und alles aus"""
    p, c = P(), in_standby(b)
    kennlinie(c)
    c.sende(befehl(1, 0, 50))
    ab = c.us()
    c.laufe(11000)
    p.sauber(c)
    # Der Kern heizt den Kaffeekessel bis F13 (Schutz dort: F06, F08); das ist seine Regel, nicht die der HAL
    p(all(b.lasten(z) <= {'SSR_KAFFEE'} for _, z in c.pinlog), 'Last ohne Sonde an')
    an = [t for t, z in c.pinlog if b.lasten(z)]
    p(an and an[-1] < ab + 10.3e6 and not b.lasten(c.pegel), 'nach F13 noch an')
    s = status(c)
    p(s['fest'] >> 13 & 1 and s['sonde'][0] == 2, 'STATUS %s' % s)
    p.masse = messwerte(b, c)
    return p


def messwerte(b, c):
    return {'stapel': K['HAL_STAPEL_OBEN'] - c.min_sp, 'max_i': c.max_i, 'fuettern': c.max_fuetter_abstand / 1000}


def t_hebel(b):
    """Hebel wie der echte Schalter, oben zu und unten offen: Bezug schaltet Pumpe und Netzwasser bis an die Pins, Loslassen schaltet ab"""
    p, c = P(), in_standby(b)
    oben, unten = (1, 0) if b.liste.pin('HEBEL').aktiv == 'high' else (0, None)
    hebel = [unten]
    c.aussen = lambda port, bit: hebel[0] if (port, bit) == (1, 6) else 1
    kennlinie(c)
    c.sende(befehl(1, 0, 50))
    c.laufe(400)
    last = lambda: b.lasten(c.pegel) - {'SSR_KAFFEE'}                                 # noqa: E731  heizt nebenher
    p(not last(), 'vor dem Bezug: %s an' % last())
    p(c.ie[1] == 0x41, 'IE Port B %02X' % c.ie[1])
    p([c.reg.get(0x30F0 + i, 0) for i in range(8)] == [0, 0x41, 0x40, 0, 0, 0, 0, 0], 'Pull-up nicht nur am Hebel und an den Empfangsleitungen')
    hebel[0] = oben
    c.laufe(400)
    p(last() == {'PUMPE', 'EV_R'}, 'Bezug: %s an, STATUS %s' % (last(), status(c)))
    hebel[0] = unten
    c.laufe(200)
    p(not last(), 'nach dem Bezug: %s an' % last())
    p.sauber(c)
    return p


# ---------------------------------------------------------------- Kesselsonde an der gemessenen Schaltung (sonde.py)
TROCKEN, NASS, UNBEKANNT = 0, 1, 2


def mit_sonde(b, rw=None, vorlauf=0, **k):
    """Chip mit angeschlossener Sondenschaltung, nur so weit gelaufen, dass das Hauptprogramm arbeitet."""
    c = b.chip()
    kreis = Kreis(c, rw, **k)
    c.laufe(60 + vorlauf)
    return c, kreis


def sonde(b, c):
    return c.ram[b.sym['_or_ein'] + 8]


def verlauf(b, c, ms, schritt=10):
    """Alle Ergebnisse, die der Kern in dieser Zeit zu sehen bekommt."""
    aus = []
    for _ in range(ms // schritt):
        c.laufe(schritt)
        if not aus or aus[-1] != sonde(b, c):
            aus.append(sonde(b, c))
    return aus


def t_sonde_werte(b):
    """Trocken und nass richtig, auch wenn die nicht gemessenen Bauteile anders sind als angenommen"""
    p = P()
    for r6, c5, c6 in ((387e3, 100e-9, 100e-9), (387e3, 1e-9, 100e-9), (387e3, 10e-9, 10e-9), (387e3, 100e-9, 220e-9), (330e3, 100e-9, 100e-9), (470e3, 100e-9, 100e-9)):
        for rw, soll in ((None, TROCKEN), (2e3, NASS), (15e3, NASS), (85e3, NASS)):
            c, _ = mit_sonde(b, rw, r6=r6, c5=c5, c6=c6)
            v = verlauf(b, c, 1600)
            wo = 'R6 %.0fk C5 %.0fn C6 %.0fn Sonde %s' % (r6 / 1e3, c5 * 1e9, c6 * 1e9, rw)
            p(v[-1] == soll and set(v) <= {UNBEKANNT, soll}, '%s: %s statt %d' % (wo, v, soll))
            p.sauber(c)
    return p


def t_sonde_bleibt(b):
    """Gegenprobe der Speisung stört die Anzeige nicht: nass bleibt nass, trocken bleibt trocken"""
    p = P()
    for rw, soll in ((None, TROCKEN), (15e3, NASS), (85e3, NASS)):
        c, _ = mit_sonde(b, rw, 1600)
        v = verlauf(b, c, 4000)
        p(v == [soll], 'Sonde %s: %s' % (rw, v))
    return p


def t_sonde_wechsel(b):
    """Wasser weg: binnen 1,2 s trocken. Wasser da: binnen 1 s nass. Dazwischen höchstens „unbekannt“, nie hin und her"""
    p = P()
    for versatz in (0, 130, 270, 410):
        c, k = mit_sonde(b, 15e3, 1000 + versatz)
        k.setze(rw=None)
        v = verlauf(b, c, 1200)
        p(v in ([NASS, TROCKEN], [NASS, UNBEKANNT, TROCKEN], [TROCKEN]), 'Wasser weg nach %d ms: %s' % (versatz, v))
        c.laufe(versatz)
        k.setze(rw=15e3)
        v = verlauf(b, c, 1000)
        p(v in ([TROCKEN, NASS], [TROCKEN, UNBEKANNT, NASS], [NASS]), 'Wasser da nach %d ms: %s' % (versatz, v))
        p.sauber(c)
    return p


FEHLER = (('R6 offen', dict(r6=None)), ('R7 offen', dict(r7=None)), ('Chip 26 an Masse', dict(fest=0.0)), ('Chip 26 an 5 V', dict(fest=5.0)),
          ('C6 zehnfach', dict(c6=1e-6)), ('C6 fünffach', dict(c6=470e-9)), ('Kriechstrom', dict(leck=1e-6)))


def t_sonde_defekt(b):
    """Fehler auf der Platine: „unbekannt“, nie „nass“ ohne Wasser und nie „trocken“ mit Wasser"""
    p = P()
    for text, k in FEHLER:
        for rw, falsch in ((None, NASS), (15e3, TROCKEN)):
            c, _ = mit_sonde(b, rw, **k)
            v = verlauf(b, c, 3000)
            p(falsch not in v, '%s, Sonde %s: %s' % (text, rw, v))
            if text not in ('C6 zehnfach', 'C6 fünffach'):
                p(v == [UNBEKANNT], '%s, Sonde %s wird nicht erkannt: %s' % (text, rw, v))
    c, _ = mit_sonde(b, None, r8=None)                 # einmal geladen, fällt Chip 26 nie mehr: sähe sonst aus wie trocken und füllte
    v = verlauf(b, c, 3000)
    p(v == [UNBEKANNT], 'R8 offen: %s' % v)
    c, _ = mit_sonde(b, 15e3, c5_kurz=True)            # Gleichstrom im Wasser: die Prüfung mit Dauer-high fällt durch
    v = verlauf(b, c, 3000)
    p(v == [UNBEKANNT], 'C5 kurz: %s' % v)
    return p


def t_sonde_kriechstrom(b):
    """Kriechstrom an Chip 26 (Feuchte, R8 zu klein, Leckstrom des Pins): nie „nass“ ohne Wasser, nie „trocken“ mit Wasser"""
    p = P()
    masse = [dict(leck=i) for i in (-3e-7, -7e-7, -1e-6, -1.5e-6)] + [dict(r8=r) for r in (1.5e6, 1e6, 850e3, 700e3)]
    plus = [dict(leck=i) for i in (3e-7, 5e-7, 7e-7)]
    for rw, falsch, reihe in ((None, NASS, masse), (15e3, TROCKEN, plus)):
        for k in reihe:
            for r6, c6 in ((387e3, 10e-9), (387e3, 100e-9), (387e3, 220e-9), (330e3, 100e-9), (470e3, 100e-9)):
                c, _ = mit_sonde(b, rw, r6=r6, c6=c6, **k)
                v = verlauf(b, c, 1800)
                p(falsch not in v, '%s, R6 %.0fk C6 %.0fn, Sonde %s: %s' % (k, r6 / 1e3, c6 * 1e9, rw, v))
    return p


def t_sonde_faellt_aus(b):
    """Speisung fällt im Betrieb aus, trocken und nass: binnen 1,2 s „unbekannt“, nie „nass“ bei leerem Kessel"""
    p = P()
    for versatz in range(0, 700, 100):
        for rw in (None, 15e3):
            c, k = mit_sonde(b, rw, 1600 + versatz)
            k.setze(r6=None)
            v = verlauf(b, c, 1200)
            p(v[-1] == UNBEKANNT and (rw or NASS not in v), 'R6 bricht nach %d ms, Sonde %s: %s' % (versatz, rw, v))
    return p


def t_sonde_takt_steht(b):
    """Zeitgeber der Speisung bleibt mitten im Betrieb stehen: sofort „unbekannt“, nie „nass“"""
    p = P()
    for versatz in range(0, 700, 60):
        c, _ = mit_sonde(b, None, 1600 + versatz)
        p(sonde(b, c) == TROCKEN, 'Vorbereitung: %d' % sonde(b, c))
        c.ftm_halt()
        v = verlauf(b, c, 600)
        p(v[-1] == UNBEKANNT and NASS not in v, 'nach %d ms: %s' % (versatz, v))
    return p


def t_sonde_register(b):
    """Verstellte Register des Zeitgebers stehen nach höchstens 10 ms wieder richtig, Kanal 5 (Status-LED) bleibt aus"""
    p = P()
    for name, falsch in (('c4sc', 0), ('c4v', 0), ('c5sc', 0x28), ('sc', 0)):
        c, _ = mit_sonde(b, None, 1600)
        c.ftm[name] = falsch
        c._ftm_neu(c.t)
        c.laufe(12)
        p(c.ftm['sc'] == 0x08 and c.ftm['c4sc'] == 0x28 and c.ftm['c5sc'] == 0 and c.ftm['mod'] == 1842, '%s: %s' % (name, c.ftm))
        v = verlauf(b, c, 1500)
        p(NASS not in v and v[-1] == TROCKEN, '%s verstellt: %s' % (name, v))
    return p


def t_sonde_adc(b):
    """ADC liefert Unsinn, während die Sonde trocken ist: „unbekannt“, nie „nass“"""
    p = P()
    for versatz in range(0, 700, 100):
        for art in ('tot', 'schief'):
            c, _ = mit_sonde(b, None, 1600 + versatz)
            if art == 'tot':
                c.adc_tot = True
            else:                                      # alles zu klein, auch die Kontrollen
                echt = c._analog
                c._analog = lambda k, echt=echt: echt(k) // 3
            v = verlauf(b, c, 300)
            p(v[-1] == UNBEKANNT and NASS not in v, '%s nach %d ms: %s' % (art, versatz, v))
    return p


def t_sonde_kern(b):
    """Vom Wasser bis zum Relais: nass heizt den Dampf, trocken füllt und heizt nicht, wieder nass beendet das Füllen; Ausfall sperrt beides"""
    p, c = P(), in_standby(b)
    k = Kreis(c, 15e3)
    kennlinie(c, 93)                                   # Kaffeekessel auf 93 °C, sonst bekommt er allein den Strom
    c.sende(befehl(1, 0, 50))
    ab = len(c.pinlog)
    c.laufe(8000)
    an = [b.lasten(z) for _, z in c.pinlog[ab:]]
    p(any('SSR_DAMPF' in z for z in an) and not any('EV_C' in z for z in an), 'nass: Dampf heizt nicht oder es wird gefüllt, STATUS %s' % status(c))
    k.setze(rw=None)
    c.laufe(1800)
    ab = len(c.pinlog)
    c.laufe(6000)
    an = [b.lasten(z) for _, z in c.pinlog[ab:]] + [b.lasten(c.pegel)]
    p(not any('SSR_DAMPF' in z for z in an), 'Dampf heizt trocken')
    p({'PUMPE', 'EV_C'} <= b.lasten(c.pegel), 'füllt nicht: %s, STATUS %s' % (b.lasten(c.pegel), status(c)))
    k.setze(rw=15e3)
    c.laufe(6000)
    p('EV_C' not in b.lasten(c.pegel), 'füllt weiter trotz Wasser')
    k.setze(r6=None)
    c.laufe(4000)
    ab = len(c.pinlog)
    c.laufe(9000)
    an = [b.lasten(z) for _, z in c.pinlog[ab:]]
    p(not any(z & {'SSR_DAMPF', 'EV_C', 'PUMPE'} for z in an) and status(c)['fest'] >> 13 & 1, 'Ausfall der Speisung: %s, STATUS %s' % (an[:3], status(c)))
    p.sauber(c)
    p.masse = messwerte(b, c)
    return p


# ---------------------------------------------------------------- Tanksonde und Lecksensor an Chip 25: dieselbe Schaltung ein zweites Mal
def mit_tank(b, rw, tank, k=None, vorlauf=0, **t):
    """Beide Sonden angeschlossen (k: Bauteile der Kesselstufe, t: der zweiten), Lecksensor an, der Kern im Standby"""
    c = in_standby(b)
    kessel, zweite = Kreis(c, rw, **(k or {})), Kreis(c, tank, kanal=3, **t)
    c.sende(einst(einst_nr('LECK_AN'), 1, 9), 100000)
    c.laufe(200 + vorlauf)
    return c, kessel, zweite


def verlauf2(b, c, ms, schritt=10):
    """Wie verlauf(), für Kessel und Tank"""
    aus = [], []
    for _ in range(ms // schritt):
        c.laufe(schritt)
        for i in (0, 1):
            w = c.ram[b.sym['_or_ein'] + 8 + i]
            if not aus[i] or aus[i][-1] != w:
                aus[i].append(w)
    return aus


def art(rw):
    return NASS if rw else TROCKEN


TANKFEHLER = FEHLER + (('R11 offen', dict(r8=None)), ('C5 kurz', dict(c5_kurz=True)))


def t_tank_werte(b):
    """Beide Sonden zugleich in allen Kombinationen richtig, auch wenn C8 und C6 verschieden groß sind"""
    p = P()
    for k, t in ((dict(), dict()), (dict(), dict(c6=82e-9)), (dict(), dict(c6=120e-9)), (dict(c6=82e-9), dict(c6=100e-9)), (dict(c5=10e-9, c6=10e-9), dict(c5=10e-9, c6=10e-9)),
                 (dict(), dict(r6=470e3)), (dict(r6=330e3), dict())):
        for rw in (None, 15e3):
            for tank in (None, 2e3, 85e3):
                c, _, _ = mit_tank(b, rw, tank, k, 1800, **t)
                v = verlauf2(b, c, 1600)
                p(v == ([art(rw)], [art(tank)]), 'Kessel %s %s, Tank %s %s: %s' % (rw, k, tank, t, v))
                p.sauber(c)
    return p


def t_tank_defekt(b):
    """Fehler am Tankeingang: Er wird „unbekannt“, nie „nass“ ohne Wasser und nie „trocken“ mit Wasser. Der Kessel merkt nichts davon"""
    p = P()
    for text, t in TANKFEHLER:
        for rw in (None, 15e3):
            for tank, falsch in ((None, NASS), (15e3, TROCKEN)):
                if (text, tank) in (('R11 offen', 15e3), ('C5 kurz', None)):
                    continue                               # nur in der anderen Lage ein Fehler
                c, _, _ = mit_tank(b, rw, tank, None, 1200, **t)
                v = verlauf2(b, c, 2500)
                p(v[0] == [art(rw)], '%s, Kessel %s, Tank %s: Kessel %s' % (text, rw, tank, v[0]))
                p(falsch not in v[1], '%s, Kessel %s, Tank %s: Tank %s' % (text, rw, tank, v[1]))
                if text not in ('C6 zehnfach', 'C6 fünffach'):
                    p(v[1] == [UNBEKANNT], '%s, Kessel %s, Tank %s wird nicht erkannt: %s' % (text, rw, tank, v[1]))
                p.sauber(c)
    return p


def t_tank_kessel(b):
    """Der Kessel bleibt so schnell und so sicher wie allein, gleich was am Tankeingang hängt, auch mit großem C6 dicht an seiner Frist"""
    p = P()
    lagen = [('offen', None, {}), ('nass', 15e3, {})] + [(text, None, t) for text, t in TANKFEHLER]
    for text, tank, t in lagen:
        for versatz in (0, 270):
            c, k, _ = mit_tank(b, 15e3, tank, None, 1200 + versatz, **t)
            k.setze(rw=None)
            v = verlauf(b, c, 1200)
            p(v in ([NASS, TROCKEN], [NASS, UNBEKANNT, TROCKEN], [TROCKEN]), '%s, Wasser weg nach %d ms: %s' % (text, versatz, v))
            c.laufe(versatz)
            k.setze(rw=15e3)
            v = verlauf(b, c, 1000)
            p(v in ([TROCKEN, NASS], [TROCKEN, UNBEKANNT, NASS], [NASS]), '%s, Wasser da nach %d ms: %s' % (text, versatz, v))
        for rw in (None, 15e3):
            c, _, _ = mit_tank(b, rw, tank, dict(c6=220e-9), 1800, **t)
            v = verlauf(b, c, 4000)
            p(v == [art(rw)], '%s, C6 220 nF, Sonde %s: %s' % (text, rw, v))
    return p


def t_tank_wechsel(b):
    """Wasser an der zweiten Sonde kommt und geht: binnen 1,5 s gemeldet, dazwischen höchstens „unbekannt“"""
    p = P()
    for rw in (None, 15e3):
        for versatz in (0, 130, 270, 410):
            c, _, z = mit_tank(b, rw, None, None, 1500 + versatz)
            for neu, alt in ((15e3, TROCKEN), (None, NASS)):
                z.setze(rw=neu)
                v = verlauf2(b, c, 1500)
                p(v[0] == [art(rw)], 'Kessel %s: %s' % (rw, v[0]))
                p(v[1] in ([alt, art(neu)], [alt, UNBEKANNT, art(neu)], [art(neu)]), 'Tank %s nach %d ms: %s' % (neu, versatz, v[1]))
                c.laufe(versatz)
    return p


def t_tank_aus(b):
    """Lecksensor aus bei Festwasser: Chip 25 wird nie gewandelt und bleibt „unbekannt“, der Kessel misst wie ohne die zweite Stufe"""
    p = P()
    for rw in (None, 15e3):
        c, _ = mit_sonde(b, rw)
        gelesen = []
        c.analog[3] = lambda: gelesen.append(1) or 0
        v = verlauf2(b, c, 2500)
        p(not gelesen and v[1] == [UNBEKANNT] and v[0][-1] == art(rw), 'Sonde %s: %s, %d mal gelesen' % (rw, v, len(gelesen)))
    return p


def t_tank_kern(b):
    """Vom Wasser an der Sonde bis zu F14: verriegelt, alle Lasten aus, quittierbar erst trocken"""
    p, c = P(), in_standby(b)
    Kreis(c, 15e3)
    z = Kreis(c, None, kanal=3)
    c.sende(einst(einst_nr('LECK_AN'), 1, 9), 100000)
    kennlinie(c, 93)
    c.sende(befehl(1, 0, 50))
    c.laufe(5000)
    p(b.lasten(c.pegel), 'Vorbereitung: nichts an, STATUS %s' % status(c))
    z.setze(rw=15e3)
    c.laufe(6000)
    s = status(c)
    p(s['fest'] >> 14 & 1 and not b.lasten(c.pegel), 'kein F14: STATUS %s' % s)
    c.sende(befehl(QUITTIEREN, 14, 51))
    c.laufe(300)
    p(status(c)['fest'] >> 14 & 1, 'nass quittiert')
    z.setze(rw=None)
    c.laufe(2500)
    c.sende(befehl(QUITTIEREN, 14, 52))
    c.laufe(300)
    p(not status(c)['fest'] >> 14 & 1 and not b.lasten(c.pegel), 'trocken nicht quittierbar: %s' % status(c))
    p.sauber(c)
    return p




# ---------------------------------------------------------------- Abwandlung: alles gemessen (nur zum Prüfen der gesperrten Teile)
def tausche(text, a, b):
    """Vertauscht Pin und Port zweier Zeilen."""
    muster = r'^(PIN\s+%s\s+)(\S+\s+\S+)'
    x, y = (re.search(muster % n, text, re.M).group(2) for n in (a, b))
    text = re.sub(muster % a, lambda m: m.group(1) + y, text, flags=re.M)
    return re.sub(muster % b, lambda m: m.group(1) + x, text, flags=re.M)


def erfundene_liste(ziel, hebel):
    """pins.def mit erfundenen Messwerten: Hebelpegel wie verlangt, Uhr frei. Nur für Läufe im Modell, die Freigabe prüft gegen pins.md."""
    with open(pins.PINS_DEF, encoding='utf-8') as d:
        t = d.read()
    t = re.sub(r'(PIN\s+HEBEL\s+\S+\s+\S+\s+EIN_PU\s+)\S+', r'\g<1>' + hebel, t)
    if hebel == 'high':                                # Zuordnung wie nach einer Messung, die das Foto widerlegt
        t = tausche(tausche(t, 'NTC_KAFFEE', 'NTC_DAMPF'), 'EV_R', 'EV_TAN')
    t = re.sub(r'(PIN\s+UHR_\w+\s+\S+\s+\S+\s+I2C\s+-\s+-\s+)gesperrt(\s+)F', r'\1benutzt \2G', t)
    with open(ziel, 'w', encoding='utf-8') as d:
        d.write(t)


def v_heizen(b):
    """Kern mit Kennlinie und nasser Sonde (im Modell vorgegeben): SSR Kaffee taktet am Pin, nie beide zugleich, Stapel gemessen"""
    p, c = P(), in_standby(b)
    a = b.sym['_or_ein']

    def sonden(k):                                     # or_ein.sonde = nass
        k.ram[a + 8] = k.ram[a + 9] = 1
    c.hake(b.sym['_or_takt'], sonden)
    kennlinie(c)
    c.sende(befehl(1, 0, 50))
    c.laufe(3000)
    p.sauber(c)
    an = [b.lasten(z) for _, z in c.pinlog]
    p(any('SSR_KAFFEE' in z for z in an), 'SSR Kaffee nie an, STATUS %s' % status(c))
    p(not any({'SSR_KAFFEE', 'SSR_DAMPF'} <= z for z in an), 'beide SSR zugleich')
    p.masse = messwerte(b, c)
    return p


class Uhr:
    """Uhrenbaustein M41T56 an PTA3 (SCL) und PTA2 (SDA) samt Leitungen mit Pull-up. Prüft die Zeiten des Datenblatts (Doc ID 6104 Rev. 9, Tab. 2).

    klemme = (Leitung, von, bis): Sie liegt low, während der Chip SCL zum von-ten bis (bis-1)-ten Mal loslässt, gezählt in n."""

    def __init__(self, c, zeit='251031235958', adresse=0xD0):
        self.c, self.adresse = c, adresse
        self.reg = bytearray(b'\x5A' * 64)
        self.stelle(zeit)
        self.voll = c.us() + 1e6                       # nächste volle Sekunde
        self.scl = self.sda = self.eigen = 1
        self.zog = self.n = 0
        self.klemme = None
        self.bits, self.phase, self.neu, self.zeiger = [], None, None, 0
        self.log, self.geschrieben, self.fehler, self.zahl = [], [], [], 0
        self.t = {n: -1e9 for n in ('auf', 'ab', 'sda', 'start', 'stop')}
        self.kurz = 1e9                                # kürzeste Periode von SCL in us
        self.beim_lesen = None                         # Haken: Der Baustein legt gerade ein 0-Bit auf SDA
        alt, aussen = c._pins, c.aussen

        def pins_neu():
            alt()
            self.leitung()
        c._pins = pins_neu
        c.aussen = lambda port, bit: (self.sda, self.scl)[bit - 2] if port == 0 and bit in (2, 3) else aussen(port, bit)

    def stelle(self, z):
        """JJMMTThhmmss, so wie es in den Registern steht (BCD); Stunde mit CEB und CB, dazu die unbenutzten Bits"""
        j, mo, t, h, mi, s = bytes.fromhex(z)
        self.reg[:7] = bytes((s, mi, h | 0xC0, 0x03, t, mo, j))

    def zeit(self):
        self.zaehle()
        r = self.reg
        return bytes((r[6], r[5], r[4] & 0x3F, r[2] & 0x3F, r[1], r[0])).hex()

    def zaehle(self):
        while self.c.us() >= self.voll:
            self.voll += 1e6
            if self.reg[0] & 0x80:
                continue
            try:
                d = datetime.datetime.strptime('20' + bytes((self.reg[6], self.reg[5], self.reg[4] & 0x3F, self.reg[2] & 0x3F, self.reg[1], self.reg[0])).hex(), '%Y%m%d%H%M%S')
                oben = self.reg[2] & 0xC0
                self.stelle((d + datetime.timedelta(seconds=1)).strftime('%y%m%d%H%M%S'))
                self.reg[2] = self.reg[2] & 0x3F | oben
            except ValueError:                         # Müll zählt auch
                self.reg[0] = self.reg[0] + 1 & 0x7F

    def _min(self, was, seit, mind):
        d = self.c.us() - self.t[seit]
        if d < mind - 1e-6:
            self.fehler.append('%s %.2f us statt mindestens %.2f' % (was, d, mind))

    def leitung(self):
        oe, port = self.c.oe[0], self.c.port[0]
        if oe & port & 0x0C:
            self.fehler.append('Leitung high getrieben')
        zieht = oe >> 3 & 1
        self.n += self.zog and not zieht
        self.zog = zieht
        for _ in range(4):
            k = self.klemme[0] if self.klemme and self.klemme[1] <= self.n < self.klemme[2] else None
            scl = int(not zieht and k != 'SCL')
            sda = int(not oe & 4 and self.eigen and k != 'SDA')
            if (scl, sda) == (self.scl, self.sda):
                break
            # Wechseln beide im selben Augenblick, kommt SCL zuerst: So steht es auch im Code
            if scl != self.scl:
                self._scl(scl)
            else:
                self._sda(sda)

    def _sda(self, sda):
        self.sda = sda
        if self.scl:
            if sda:
                self._min('Vorlauf vor STOP', 'auf', 4.7)
                self.phase, self.bits, self.eigen = None, [], 1
                self.t['stop'] = self.c.us()
            else:
                self._min('Vorlauf vor START', 'auf', 4.7)
                self._min('Pause nach STOP', 'stop', 4.7)
                self.phase, self.bits, self.eigen = 'adresse', [], 1
                self.t['start'] = self.c.us()
            self.log.append('P' if sda else 'S')
        self.t['sda'] = self.c.us()

    def _scl(self, scl):
        self.scl, us = scl, self.c.us()
        if scl:
            self._min('SCL low', 'ab', 4.7)
            self._min('Daten vor SCL', 'sda', 0.25)
            self.kurz = min(self.kurz, us - self.t['auf'])
            self.t['auf'] = us
            if self.phase:
                self.bits.append(self.sda)
            return
        self._min('SCL high', 'auf', 4.0)
        self._min('START halten', 'start', 4.0)
        self.t['ab'] = us
        self.zahl += 1
        if self.phase:
            self._fallend()

    def _fallend(self):
        n = len(self.bits)
        if self.phase == 'lesen':
            if n == 9:
                if self.bits[8]:
                    self.phase, self.eigen = None, 1
                    return
                self.bits, n = [], 0
                self.zeiger = self.zeiger + 1 & 63
            self.eigen = self.byte >> 7 - n & 1 if n < 8 else 1
            if not self.eigen and self.beim_lesen:
                self.beim_lesen(n)
            return
        if n == 8:
            b = int(''.join(map(str, self.bits)), 2)
            self.log.append(b)
            self.eigen = 0
            if self.phase == 'adresse':
                self.neu = {self.adresse: 'zeiger', self.adresse | 1: 'lesen'}.get(b)
                if not self.neu:
                    self.eigen = 1
            elif self.phase == 'zeiger':
                self.zeiger, self.neu = b & 63, 'daten'
            else:
                self.zaehle()
                self.reg[self.zeiger], self.neu = b, 'daten'
                self.geschrieben.append((self.zeiger, b))
                if self.zeiger == 0:
                    self.voll = self.c.us() + 1e6      # ab dem Schreiben der Sekunde zählt sie neu
                self.zeiger = self.zeiger + 1 & 63
        elif n == 9:
            self.phase, self.bits, self.eigen = self.neu, [], 1
            if self.phase == 'lesen':
                self.zaehle()
                self.byte = self.reg[self.zeiger]
                self.eigen = self.byte >> 7
                if not self.eigen and self.beim_lesen:
                    self.beim_lesen(0)


class UhrLauf:
    """Chip mit Uhr, durch die echte Hauptschleife. Misst hal_uhr_takt() je Aufruf und zählt, wie oft SCL dabei losgelassen wurde."""

    def __init__(self, b, c=None, **k):
        self.b, self.c = b, c or b.chip()
        self.u = Uhr(self.c, **k)
        self.dauer, self.takte, self.ab = 0, 0, None
        self.c.hake(b.sym['_hal_uhr_takt'], self._anfang)
        self.c.hake(nach_aufruf(b, self.c, '_hal_uhr_takt', '_haupt'), self._ende)

    def _anfang(self, k):
        self.ab, self.n = k.t, self.u.n

    def _ende(self, k):
        self.takte += 1
        self.dauer = max(self.dauer, k.t - self.ab)
        if k.oe[0] & 0x0C or not (self.u.scl or self.u.klemme):
            self.u.fehler.append('nach dem Takt nicht losgelassen')
        if self.u.n - self.n > 19:                     # neun zum Freimachen, ein Byte mit Quittung, STOP
            self.u.fehler.append('%d SCL-Takte in einem Aufruf' % (self.u.n - self.n))

    def ok(self):
        return self.b.ram(self.c, '_or_uhr_ok')

    def zeit(self):
        """Uhr des Kerns in derselben Schreibweise wie Uhr.zeit()"""
        a = self.b.sym['_or_uhr']
        t, mo, j, h, mi, s = self.c.ram[a:a + 6]
        return '%02d%02d%02d%02d%02d%02d' % (j, mo, t, h, mi, s)

    def gleich(self):
        """Kern und Baustein zählen getrennt: höchstens eine Sekunde Unterschied"""
        a, b = (datetime.datetime.strptime(x, '%y%m%d%H%M%S') for x in (self.zeit(), self.u.zeit()))
        return abs((a - b).total_seconds()) <= 1

    def sekunde(self):
        """Der nächste Versuch gleich statt erst zur vollen Sekunde: ruft or_uhr_sekunde() zwischen zwei Takten auf"""
        rufe_zwischen(self.b, self.c, '_or_uhr_sekunde')

    def fertig(self, p, wo):
        p(not self.u.fehler, '%s: %s' % (wo, sorted(set(self.u.fehler))[:4]))
        p(self.dauer < UHR_MAX, '%s: hal_uhr_takt() braucht %d Bustakte' % (wo, self.dauer))
        p(self.c.oe[0] & 0x0C == 0, '%s: Leitungen nicht losgelassen' % wo)
        p.dauer = max(getattr(p, 'dauer', 0), self.dauer)


UHR_MAX = 6700                                         # Bustakte, 0,36 ms: neun Takte zum Freimachen, START, ein Byte und STOP


def t_uhr(b):
    """Uhr M41T56: gestellt und laufend wird sie nach zwei Lesungen übernommen, sonst nie; höchstens 100 kHz, ein Byte je Takt, unter 0,36 ms"""
    p = P()
    z = UhrLauf(b, zeit='280228235957')
    z.c.laufe(2700)                                    # die erste Lesung kommt nach 2 s
    p(z.u.log and not z.ok(), 'schon nach einer Lesung geglaubt')
    z.c.laufe(1800)                                    # über Mitternacht am 28.02. im Schaltjahr
    p(z.ok() and z.gleich() and z.zeit().startswith('280229'), 'läuft: Kern %s, Baustein %s' % (z.zeit(), z.u.zeit()))
    p(z.u.kurz >= 10, 'SCL %.0f kHz' % (1000 / z.u.kurz))
    p(z.u.log[:9] == ['S', 0xD0, 0, 'S', 0xD1, 'P', 'S', 0xD0, 4], 'Ablauf auf dem Bus: %s' % z.u.log[:9])
    p(not z.u.geschrieben, 'beim Lesen geschrieben: %s' % z.u.geschrieben)
    n = z.u.zahl
    z.c.laufe(1500)
    p(z.u.zahl == n, 'liest weiter, obwohl die Zeit stimmt')
    z.fertig(p, 'läuft')
    p.sauber(z.c)
    for wo, zeit, sek, adresse, weiter in (('Quarz steht (ST)', '260101120000', 0x80, 0xD0, False), ('leer', '000000000000', 0, 0xD0, False),
                                           ('Müll', '997F3F7F7F7F', 0, 0xD0, False), ('Monat 13', '261301000000', 0, 0xD0, False), ('falsche Adresse', '260101120000', 0, 0xA0, True)):
        z = UhrLauf(b, zeit=zeit, adresse=adresse)
        z.u.reg[0] |= sek
        z.c.laufe(4300)
        p(not z.ok(), '%s: Zeit %s geglaubt' % (wo, z.zeit()))
        n = z.u.zahl
        z.c.laufe(1100)
        p((z.u.zahl > n) == weiter, '%s: %s' % (wo, 'Bus ist still' if weiter else 'fragt weiter'))
        z.fertig(p, wo)
        p.sauber(z.c)
    z = UhrLauf(b, zeit='260101120000')                # Quarz steht, ohne dass ST es sagt
    z.u.voll = 1e18
    z.c.laufe(4300)
    p(not z.ok(), 'stehende Uhr geglaubt')
    z.fertig(p, 'steht')
    p.sauber(z.c)
    c = b.chip()
    c.laufe(60)
    z = langsamste_uhr(b, c)
    c.laufe(300)
    p(5000 < z.dauer < UHR_MAX, 'langsamste Uhr: %d Bustakte' % z.dauer)
    return p


def t_uhr_klemmt(b):
    """SCL oder SDA klemmt, an jeder Stelle, kurz und dauernd: Bei SCL ist sofort Schluss, kein Takt fällt aus, danach geht es weiter"""
    p, c = P(), b.chip()
    z, le = UhrLauf(b, c, zeit='260704080910'), Leitungen(b, c)
    c.laufe(60)
    le.null()
    ab = c.us()
    c.laufe(2)
    auftrag, schritt = b.sym['_or_uhr_auftrag'], b.sym['_or_uhr_schritt']
    # Eine Lesung hat 39 Takte: START, Adresse, Register, START, Adresse, Wert, STOP. Klemmt erst der STOP, ist der Wert schon da
    for leitung in ('SCL', 'SDA'):
        for von in range(1, 40):
            for lang in (1, 10 ** 6):
                wo = '%s %s ab Takt %d' % (leitung, 'kurz' if lang == 1 else 'dauernd', von)
                rufe_zwischen(b, c, '_or_uhr_init')    # nach Müll läse der Kern sonst nicht mehr
                z.sekunde()
                z.u.n, z.u.klemme = 0, (leitung, von, von + lang)
                for _ in range(8):
                    c.laufe(10)
                    if z.u.n >= von or not c.ram[auftrag]:
                        break
                p(z.u.n >= von, '%s: nicht erreicht, %d Takte' % (wo, z.u.n))
                if leitung == 'SCL' and von < 39:
                    p(z.u.n <= von + 1 and not c.ram[auftrag], '%s: %d Takte weiter, Schritt %d' % (wo, z.u.n - von, c.ram[schritt]))
                p(z.u.n < von + 40, '%s: %d Takte' % (wo, z.u.n))
                p(not z.ok(), '%s: Zeit geglaubt' % wo)
                z.u.klemme = None
                z.u.leitung()
                c.laufe(10)
    # Dauernd low über mehrere Sekunden, wie eine kaputte Uhr
    for leitung in ('SCL', 'SDA'):
        rufe_zwischen(b, c, '_or_uhr_init')
        z.u.n, z.u.klemme = 0, (leitung, 0, 10 ** 9)
        z.u.leitung()
        c.laufe(2300)
        p(z.u.n > 2 and not z.ok(), '%s fest: %d Takte, ok %d' % (leitung, z.u.n, z.ok()))
        p(z.u.n <= 3 * (2 if leitung == 'SCL' else 10), '%s fest: %d Takte in 2,3 s' % (leitung, z.u.n))
        z.u.klemme = None
        z.u.leitung()
    rufe_zwischen(b, c, '_or_uhr_init')
    le.ruhig(p, 'Uhr klemmt', (c.us() - ab) / 1000)
    c.laufe(2300)
    p(z.ok() and z.gleich(), 'danach nicht erholt: Kern %s, Baustein %s' % (z.zeit(), z.u.zeit()))
    z.u.fehler = [f for f in z.u.fehler if not f.startswith(('SCL', 'START', 'Vorlauf', 'Daten', 'Pause'))]   # Zeiten gelten nur ohne Klemmen
    z.fertig(p, 'klemmt')
    p.sauber(c)
    return p


def t_uhr_reset(b):
    """Reset, während der Baustein ein 0-Bit auf SDA hält: Danach macht der Chip den Bus mit höchstens neun Takten frei und liest richtig"""
    p = P()
    for bit in range(8):
        c = b.chip()
        z = UhrLauf(b, c, zeit='260101000000')         # lauter Nullen: SDA bleibt lange low

        def schlag(n, c=c, z=z, bit=bit):
            if n == bit:
                z.u.beim_lesen = None
                c.nach_befehl = modell.PIN
        z.u.beim_lesen = schlag
        while not c.resets and c.us() < 4e6:
            c.laufe(5)
        p(len(c.resets) == 1, 'Bit %d: Resets %s' % (bit, c.resets))
        c.laufe(3800)
        p(len(c.resets) == 1 and z.ok() and z.gleich(), 'Bit %d: Kern %s, Baustein %s, ok %d' % (bit, z.zeit(), z.u.zeit(), z.ok()))
        p(not c.verstoesse, '%s' % c.verstoesse[:2])
        # Der Reset selbst schneidet einen Takt ab, das zählt nicht
        z.u.fehler = [f for f in z.u.fehler if not f.startswith(('SCL', 'Vorlauf', 'START', 'Daten'))]
        z.fertig(p, 'Bit %d' % bit)
    return p


def t_uhr_stellen(b):
    """Stellen über den ESP; Strom weg nach jedem Schreibschritt: Danach zeigt die Maschine keine Zeit oder die richtige, nie eine halb gestellte"""
    p, zeit = P(), '270315142530'
    unix = int((datetime.datetime(2027, 3, 15, 14, 25, 30) - datetime.datetime(1970, 1, 1)).total_seconds())
    for schritt in (*range(1, 8), None):
        c = in_standby(b)
        z = UhrLauf(b, c, zeit='260704080910')
        z.u.reg[7:] = bytes(range(57))
        rest = bytes(z.u.reg[7:])
        c.laufe(500)
        z.u.geschrieben.clear()
        c.sende(befehl(ORTSZEIT, unix, 7))
        while schritt and len(z.u.geschrieben) < schritt and c.us() < 6e6:
            c.laufe(5)
        if schritt:
            p(len(z.u.geschrieben) == schritt, 'Schritt %d nicht erreicht: %s' % (schritt, z.u.geschrieben))
            bis = len(z.u.fehler)
            c.netz_aus_ein()
            del z.u.fehler[bis:]                       # Der Strom fällt mitten im Bit weg, dabei gelten keine Zeiten
            c.laufe(3800)
            p(z.ok() == (schritt == 7), 'aus nach Schritt %d: ok %d, Kern %s, Baustein %s' % (schritt, z.ok(), z.zeit(), z.u.zeit()))
        else:
            c.laufe(2500)
            p([r for r, _ in z.u.geschrieben] == [0, 4, 5, 6, 2, 1, 0] and z.u.geschrieben[0][1] & 0x80, 'geschrieben %s' % z.u.geschrieben)
            p(z.u.reg[3] == 0x03 and bytes(z.u.reg[7:]) == rest, 'Wochentag, Kalibrierung oder NVRAM verändert')
        if schritt in (7, None):
            p(z.ok() and z.gleich() and z.u.zeit()[:10] == zeit[:10], 'gestellt: Kern %s, Baustein %s' % (z.zeit(), z.u.zeit()))
        p(not c.verstoesse, '%s' % c.verstoesse[:2])
        z.fertig(p, 'Schritt %s' % schritt)
    return p


# ---------------------------------------------------------------- Service: der Kern gegen die Ausgangsstufe der HAL
SERVICE, AUSGANG, ORTSZEIT, ZEIT = 10, 11, 19, 17
SERVICE_SOLL = (('Pumpe', 0, 0, {'PUMPE', 'EV_R'}), ('Pumpe', 0, 1, {'PUMPE', 'EV_TAN'}), ('Füllventil', 1, 0, {'PUMPE', 'EV_C', 'EV_R'}),
                ('Füllventil', 1, 1, {'PUMPE', 'EV_C', 'EV_TAN'}), ('Festwasser', 2, 0, {'PUMPE', 'EV_R'}), ('Tankventil', 3, 1, {'PUMPE', 'EV_TAN'}),
                ('SSR Kaffee', 4, 0, {'SSR_KAFFEE'}), ('SSR Dampf', 5, 0, {'SSR_DAMPF'}))


def verbunden(c, ms):
    """Läuft ms und schickt dabei alle 0,5 s einen Befehl ohne Wirkung, sonst gilt der ESP nach 1 s als weg"""
    while ms > 0:
        c.sende(befehl(ZEIT, 0, 99))
        c.laufe(min(ms, 500))
        ms -= 500


def im_service(b, quelle, sonde_ist, hebel):
    """Chip im Service, Fühler 60 °C, Sonden (Kessel, Tank) und Hebel vorgegeben"""
    c, je = in_standby(b), b.sym['_or_ein'] + 8
    c.aussen = lambda port, bit: hebel[0] if (port, bit) == (1, 6) else 1

    def sonden(k):
        k.ram[je:je + 2] = bytes(sonde_ist)
    c.hake(b.sym['_or_takt'], sonden)
    c.analog[0], c.analog[1] = ntc_adc(60, 'DAMPF'), ntc_adc(60, 'KAFFEE')
    if quelle:
        c.sende(einst(einst_nr('WASSERQUELLE'), 1, 3))
    c.laufe(400)
    c.sende(befehl(SERVICE, 1, 4))
    c.laufe(100)
    return c


def _service(b, nummern, enden, warten, neu):
    p, c = P(), None
    zu, unten = (1, 0) if b.liste.pin('HEBEL').aktiv == 'high' else (0, None)
    for name, nr, quelle, soll in SERVICE_SOLL:
        if nr not in nummern:
            continue
        c, anderer = None, 4 if nr < 4 else 0
        for ende in enden:
            wo = '%s an Quelle %d, %s' % (name, quelle, ende)
            if neu or not c:
                sonde_ist, hebel = [TROCKEN if nr == 1 else NASS, NASS], [unten]
                c = im_service(b, quelle, sonde_ist, hebel)
            ab = len(c.pinlog)
            c.sende(befehl(AUSGANG, nr << 8 | 1, 5))
            verbunden(c, warten)
            an = [b.lasten(z) for _, z in c.pinlog[ab:]]
            p(soll in an and all(z <= soll for z in an), '%s: %s statt %s, STATUS %s' % (wo, [sorted(z) for z in an if z][:3], sorted(soll), status(c)))
            if ende == 'aus':
                c.sende(befehl(AUSGANG, nr << 8, 6))
            elif ende == 'Wechsel':                    # erst abgelehnt, dann nach „aus“ angenommen
                ab = len(c.pinlog)
                c.sende(befehl(AUSGANG, anderer << 8 | 1, 6) + befehl(AUSGANG, nr << 8, 7) + befehl(AUSGANG, anderer << 8 | 1, 8))
                verbunden(c, 500)
                if nr != 1:                            # mit trockener Sonde heizt nichts
                    p(any(z and not z <= soll for z in (b.lasten(z) for _, z in c.pinlog[ab:])), '%s: der andere kommt nicht' % wo)
                c.sende(befehl(AUSGANG, anderer << 8, 9))
            elif ende == 'Hebel':
                hebel[0] = zu
                verbunden(c, 300)
                p((b.lasten(c.pegel) == soll) == (nr == 0), '%s: %s' % (wo, sorted(b.lasten(c.pegel))))
                hebel[0] = unten
                c.sende(befehl(AUSGANG, nr << 8, 9))
            elif ende == 'Sonde':
                sonde_ist[:] = [NASS if nr == 1 else UNBEKANNT, TROCKEN]
                verbunden(c, 2500)
                c.sende(befehl(AUSGANG, nr << 8, 9))
                sonde_ist[:] = [TROCKEN if nr == 1 else NASS, NASS]
            elif ende == 'Frist':
                verbunden(c, 5200 - warten)
            else:
                c.laufe(1300)
            c.laufe(200)
            p(not b.lasten(c.pegel), '%s: %s noch an' % (wo, sorted(b.lasten(c.pegel))))
            p(not c.resets and not c.verstoesse and not status(c)['fest'] >> 20 & 1, '%s: Resets %s, %s, STATUS %s' % (wo, c.resets, c.verstoesse[:1], status(c)))
            if p.fehler:
                return p
    return p


def t_service(b):
    """Service: jeder Ausgang einzeln, beide Wasserquellen; Frist, aus, Wechsel, Hebel, Sonde, ESP weg: nie Neustart, nie F20 (H9)"""
    return _service(b, (0, 2, 3, 4, 5), ('aus', 'Wechsel', 'Hebel', 'Frist', 'Sonde', 'ESP weg'), 300, False)


def t_service_fuellen(b):
    """Service: Füllventil samt Pumpe und Einlass, beide Wasserquellen, jedes Ende: nie Neustart, nie F20 (H9)"""
    return _service(b, (1,), ('Frist', 'aus', 'Wechsel', 'Hebel', 'Sonde', 'ESP weg'), 3000, True)


def erfunden(name, hebel):
    ziel = os.path.join(HB, name + '.def')
    erfundene_liste(ziel, hebel)
    try:
        return baue(name, pins_def=ziel)
    finally:
        os.remove(ziel)


# ---------------------------------------------------------------- Programm und echter Lader zusammen
class MitLader(Bau):
    """Derselbe Prüfbau, aber mit dem Lader, der auf den Chip kommt (lader/lader.s), und mit dem gemessenen Trimmwert"""

    def __init__(self, b, fenster=50):
        """fenster: ms, die der Lader nach dem Einschalten zuhört. None = das echte von 5 s"""
        self.__dict__.update(b.__dict__)
        with tempfile.TemporaryDirectory(dir=HB) as ordner:
            lader = abbild.binde_lader([os.path.join(HB, 'lader.rel')], os.path.join(ordner, 'l'))
        self.start, self.lader = lader[1]['_lader_start'], lader
        self.ab = bytearray(b.ab)
        for a, w in lader[0].items():
            if a < abbild.RESET:
                self.ab[a - 0x8000] = w
        if fenster is not None:
            wert = b'\x45' + (5000).to_bytes(2, 'big')           # ldhx #LADER_FENSTER
            i = self.ab.index(wert, 0x7800)
            if wert in self.ab[i + 1:]:
                raise ValueError('LADER_FENSTER nicht eindeutig')
            self.ab[i + 1:i + 3] = fenster.to_bytes(2, 'big')

    def chip(self, trimm=pins.trimm(pins.Liste()) or TRIMM, flash=None, **k):
        c = Chip(flash or self.mit_trimm(trimm), ERLAUBT | lader_register(), trimm=trimm, **k)
        self._abkuerzungen(c)
        return c


MERKER = bytes((1, 0xFE, 3, 1, 0x20, 7))                # GRUND und sein Gegenstück, ZAHL, LETZTER, SRS, SUMME


def bis_uebergabe(b, srs=modell.POR, ms=300):
    """Läuft bis hal_start. Ergebnis: (Chip, Zustand dort) oder (Chip, None)"""
    c, z = b.chip(srs=srs), []
    if srs != modell.POR:                              # Nur Netz-Ein lässt Zufall im RAM zurück
        c.ram[K['HAL_MERKER']:0x1040] = MERKER + bytes(0x1040 - K['HAL_MERKER'] - len(MERKER))

    def halt(k):
        z.append(dict({n: repr(getattr(k, n)) for n in ('i', 'port', 'oe', 'ie', 'c1', 'c2', 'mt_sc', 'mt_clk', 'mt_mod', 'mt_tof', 'ad', 'ad_sc1', 'ftm', 'crc_ctrl', 'crc_poly',
                                                    'spmsc1', 'spmsc2', 'srs', 'einmal')},
                      wd={n: k.wd[n] for n in ('cs1', 'cs2', 'toval')}, nv={n: k.nv[n] for n in ('clk', 'prot', 'eeprot', 'stat')},
                      sci=[(x.r, x.s1 & 0x3F) for x in k.scis], reg={a: w for a, w in k.reg.items() if w or a in (0x3004, 0x300E)}))
        k.am_start = bytes(k.ram)
        k.wd_rest = 1000 * k.wd['toval'] / k.lpo_hz - (k.us() - k.wd_start) / 1000
    c.hake(b.sym['_hal_start'], halt)
    c.laufe(ms)
    return c, z[0] if z else None


def t_uebergabe(b):
    """Der echte Lader übergibt bei Netz-Ein und nach einem Reset denselben Zustand wie der Ersatz-Lader aller übrigen Läufe"""
    p, e = P(), MitLader(b, None)
    trimm = {0x303A + i: w for i, w in enumerate(pins.trimm(pins.Liste()) or TRIMM)}
    for srs in (modell.POR, modell.LVD, modell.WDOG, modell.PIN):
        c, ist = bis_uebergabe(e, srs, 5300 if srs in (modell.POR, modell.LVD) else 300)
        d, soll = bis_uebergabe(b, srs)
        p(ist is not None and soll is not None, 'SRS %02X: Übergabe nicht erreicht' % srs)
        if ist and soll:                               # Den Takt hat der echte Lader schon abgeglichen, C3 und C4 prüft das Programm selbst
            p(all(ist['reg'].pop(a, 0) == w for a, w in trimm.items()), 'SRS %02X: C3 und C4 nicht aus der Tafel' % srs)
            p(ist == soll, 'SRS %02X: %s' % (srs, {n: (ist[n], soll[n]) for n in soll if ist[n] != soll[n]}))
            a = K['HAL_MERKER']                        # HAL_M_SRS trägt bis hal_ursache() das Zeichen des Laders „übergeben“
            m = bytearray(c.am_start[a:a + len(MERKER)])
            m[K['HAL_M_SRS'] - a] = MERKER[K['HAL_M_SRS'] - a]
            p(srs == modell.POR or m == MERKER, 'SRS %02X: Merker verändert: %s' % (srs, m.hex()))
            p(c.wd_rest > 30, 'SRS %02X: Watchdog läuft schon in %.1f ms ab' % (srs, c.wd_rest))
        p.sauber(c)
        p(all(not b.lasten(z) for _, z in c.pinlog), 'Last an')
    return p


def t_mit_lader(b):
    """Echter Lader: Maschine antwortet und bleibt aus; NEUSTART kommt mit Ursache 4 zurück; ein verfälschtes Programm startet nie"""
    p, e = P(), MitLader(b)
    c = e.chip()
    c.laufe(200)
    ab = len(c.gesendet)
    c.sende(rahmen(1, 0, b'\0\1') + befehl(STANDBY, 0, 1))
    c.laufe(300)
    p.sauber(c)
    a = [n for t, _, n in antworten(c, ab)[0] if t == 0x80]
    p(a and a[0][6] == 1, 'HALLO_ANTWORT %s' % a)
    c.sende(befehl(NEUSTART, 0, 9))
    bis_reset(c)
    c.laufe(400)
    ab = len(c.gesendet)
    c.sende(rahmen(1, 0, b'\0\1'))
    c.laufe(300)
    a = [n for t, _, n in antworten(c, ab)[0] if t == 0x80]
    p(len(c.resets) == 1 and a and a[0][6] == 4, 'nach NEUSTART: Resets %s, Antwort %s' % (c.resets, a))
    p(not c.verstoesse, '%s' % c.verstoesse[:2])
    for a in (0x8000, 0x8008, 0x800D, 0x8011, b.sym['_or_takt'] + 9, 0xF7FF):
        flash = e.mit_trimm()
        flash[a - 0x8000] ^= 0x10
        c, z = bis_uebergabe_flash(e, flash)
        p(z is None and not c.resets and not c.verstoesse, '0x%04X verfälscht: gestartet %s, Resets %s, %s' % (a, z is not None, c.resets, c.verstoesse[:1]))
        p(all(not b.lasten(z) for _, z in c.pinlog), 'Last an')
    return p


def t_netz_ein_mit_einbruch(b):
    """Die 5 V brechen beim Einschalten noch einmal ein (am Original bei jedem Einschalten): Netz-Ein. Im Betrieb: Unterspannung"""
    p, e = P(), MitLader(b)
    for ms in (0, 0.5, 20):                            # bevor der Lader etwas tat, vor und in seinem Startfenster
        c = e.chip()
        for soll in (1, 5):
            c.laufe(ms if soll == 1 else 300)
            c.reset(modell.LVD)
            c.laufe(200)
            ab = len(c.gesendet)
            c.sende(rahmen(1, 0, b'\0\1'))
            c.laufe(300)
            a = [n for t, _, n in antworten(c, ab)[0] if t == 0x80]
            p(a and a[0][6] == soll, 'Einbruch nach %s ms: Ursache %s statt %d' % (ms, a and a[0][6], soll))
            p((status(c) or {}).get('fest', 0) >> 20 & 1 == (soll == 5), 'F20 falsch, Soll-Ursache %d: %s' % (soll, status(c)))
        p(not c.verstoesse, '%s' % c.verstoesse[:2])
    return p


def t_einbruch(b):
    """Kurzer Einbruch der 5 V im Betrieb (das Netzteil liefert 0,5 A): bis 2,7 V läuft das Programm weiter, darunter Reset"""
    p, e = P(), MitLader(b)
    c = e.chip()
    c.laufe(6000)
    for volt in (4.1, 3.3, 2.7):
        c.spannung(volt)
        c.laufe(50)
        p(not c.resets, 'Reset bei %.1f V: %s' % (volt, c.resets))
    c.spannung(2.5)
    p([r[1] for r in c.resets[-1:]] == [modell.LVD], 'kein Reset bei 2,5 V: %s' % c.resets)
    return p


def bis_uebergabe_flash(e, flash):
    alt, e.chip = e.chip, lambda **k: MitLader.chip(e, flash=flash, **k)
    try:
        return bis_uebergabe(e, ms=600)
    finally:
        e.chip = alt


def t_irrlauf_in_lader(b):
    """Ein Irrläufer springt bei laufender Pumpe und Heizung in den echten Lader: Lasten aus, Reset, danach F20 statt „Netz-Ein“"""
    p, e = P(), MitLader(b)
    c = e.chip(lpo_hz=LPO_LANGSAM)
    c.laufe(200)
    erzwinge(b, c, 1 | 4 | 16)
    c.laufe(20)
    p(b.lasten(c.pegel) >= {'PUMPE', 'SSR_KAFFEE'}, 'Vorbereitung: Lasten nicht an')
    ab = c.us()
    c.i, c.pc = 1, e.start
    c.haken.pop(b.sym['_hal_ausgang'])
    c.speicher.clear()                                 # sonst bliebe der Eingriff am Befehl hängen
    c.laufe(700)
    aus = [t for t, z in c.pinlog if t >= ab and not b.lasten(z)]
    p(aus and aus[0] - ab < 100, 'Lasten nicht sofort aus')
    p(not any(b.lasten(z) for t, z in c.pinlog if aus and t >= aus[0]), 'Last wieder an')
    p(len(c.resets) == 1 and c.resets[0][3] == G['EINTRITT'], 'Resets %s' % c.resets)
    c.sende(rahmen(1, 0, b'\0\1'))
    c.laufe(300)
    p((status(c) or {}).get('fest', 0) >> 20 & 1, 'STATUS %s' % status(c))
    return p


LAEUFE = [f for n, f in list(globals().items()) if n.startswith('t_')]


ABWANDLUNG = {
    'erfunden_low': ('erfundene Messwerte: Heizen', lambda n: erfunden(n, 'low'), [v_heizen]),
    'erfunden_high': ('erfundene Messwerte: Hebel high-aktiv, Fühler und Ventile vertauscht', lambda n: erfunden(n, 'high'), [t_hebel, t_adc, t_ausgaenge]),
}

# Sicherung ausgebaut -> Lauf, der dann rot sein muss
GEGENPROBEN = {
    'RICHTUNG_ZUERST': t_start, 'SICHER_FUETTERT': t_stapel, 'WDOG_LANGSAM': t_start,
    'WDOG_FREI': t_kern_meldet_nicht, 'ABGLEICH': t_nicht_abgeglichen, 'LOCK': t_takt_rastet_nicht, 'TEILER': t_takt,
    'TAKTVERLUST': t_taktverlust, 'TAKTREGISTER': t_takt_verstellt, 'ZEIT_DOPPELT': t_zeit_verfaelscht,
    'ZEIT_REGISTER': t_zeitgeber_verstellt, 'ABLAUF': t_schritt_fehlt, 'STAPEL': t_stapel, 'FPROT': t_flashschutz,
    'NVM': t_nvm_start, 'PRUEFSUMME_START': t_flash_start, 'PRUEFSUMME': t_flash_laufend, 'CRC_BAUSTEIN': t_crc_baustein,
    'AUSGANG_UNBELEGT': t_aus_unbelegt, 'AUSGANG_BEIDE': t_aus_beide, 'AUSGANG_PUMPE': t_aus_pumpe, 'RICHTUNG': t_register_verstellt, 'PULLUP': t_hebel,
    'ISR_KETTE': t_uart, 'ISR_STOERUNG': t_dauer_low, 'SCI_REGISTER': t_sci_register, 'RX_PULLUP': t_stecker_ab, 'NEUSTART_FRIST': t_neustart_frist,
    'UART_LEER': t_neustart_leert, 'EINTRITT': t_eintritt, 'ISR_TIE': t_fallen, 'TRIMM_NV': t_fremder_trimmwert, 'EINSPRUNG': t_einsprung,
    'MINI_FREI': t_mini, 'MINI_FRUEH': t_mini, 'ADC_KONTROLLE': t_adc, 'EEPROM_FEHLER': t_eeprom_mgstat, 'EEPROM_RUECKLESEN': t_eeprom_kippt,
    'SONDE_HOCH': t_sonde_faellt_aus, 'SONDE_TIEF': t_sonde_defekt, 'SONDE_TAKT': t_sonde_takt_steht, 'SONDE_ADC': t_sonde_adc, 'SONDE_REGISTER': t_sonde_register,
    'TANK_TIEF': t_tank_defekt, 'TANK_HOCH': t_tank_defekt, 'TANK_START': t_tank_defekt, 'TANK_FRIST': t_tank_kessel,
    'UEBERGABE': t_uebergabe_falsch, 'TEILER_ZUERST': t_korrektur, 'KORREKTUR_GRENZE': t_korrektur, 'RUECKFALL': t_rueckfall_regeln, 'RUECKFALL_NVM': t_rueckfall_regeln,
    'UHR_KLEMMT': t_uhr_klemmt, 'UHR_FREIMACHEN': t_uhr_reset,
}


# ---------------------------------------------------------------- Ablauf
_basis = None


def arbeite(auftrag):
    """Ein Auftrag in einem der beiden Prozesse. Ergebnis: (Art, Name, Text, Fehler, Messwerte, Sekunden)."""
    global _basis
    t = time.time()
    art, name = auftrag
    try:
        if art == 'lauf':
            _basis = _basis or basis()
            f = globals()[name]
            p = f(_basis)
            return art, name, f.__doc__, p.fehler, getattr(p, 'masse', None), time.time() - t
        if art == 'gegen':
            f = GEGENPROBEN[name]
            p = f(baue(name, gegenprobe=name))
            return art, name, f.__name__, p.fehler, None, time.time() - t
        if art == 'abwandlung':
            text, bau, laeufe = ABWANDLUNG[name]
            b = bau(name)
            fehler, masse = [], {}
            for f in laeufe:
                p = f(b)
                fehler += ['%s: %s' % (f.__name__, z) for z in p.fehler]
                masse.update(getattr(p, 'masse', None) or {})
            return art, name, 'Abwandlung, ' + text, fehler, masse, time.time() - t
        import fest
        f = getattr(fest, name)
        return art, name, f.__doc__, f(basis()), None, time.time() - t
    except Exception as e:                             # noqa: BLE001  ein Absturz zählt als Fehler, nie als „rot wie verlangt“
        import traceback
        return 'absturz', name, repr(e), [traceback.format_exc(limit=-3)], None, time.time() - t


def main():
    beginn = time.time()
    nur = sys.argv[1:]
    import fest
    alle = set()
    for n in os.listdir(HAL):
        if n.endswith(('.c', '.s')):
            with open(os.path.join(HAL, n), encoding='utf-8') as d:
                alle |= set(re.findall(r'GEGENPROBE_(\w+)', d.read()))
    fehler = []
    if alle != set(GEGENPROBEN):
        fehler.append('Gegenproben im Quelltext und im Test verschieden: %s' % sorted(alle ^ set(GEGENPROBEN)))
    auftraege = [('abwandlung', n) for n in ABWANDLUNG] + [('lauf', f.__name__) for f in LAEUFE] + [('gegen', n) for n in GEGENPROBEN] \
        + [('fest', n) for n in fest.ALLE]
    if nur:
        auftraege = [a for a in auftraege if a[1] in nur]
    # Lange zuerst, damit am Ende nicht ein Prozess allein rechnet
    lang = {'erfunden_low': 0, 't_eeprom': 1, 't_flash_laufend': 2, 'PRUEFSUMME': 3, 't_ruhe': 1, 't_sonde_kern': 0, 't_sonde_werte': 0, 't_sonde_defekt': 0, 't_sonde_kriechstrom': 0,
            't_sonde_faellt_aus': 0, 'SONDE_HOCH': 0, 'SONDE_TIEF': 0, 't_tank_kessel': 0, 't_tank_werte': 0, 't_tank_defekt': 0, 'TANK_TIEF': 0, 'TANK_HOCH': 0, 'TANK_START': 0, 'TANK_FRIST': 0}
    auftraege.sort(key=lambda a: lang.get(a[1], 9))
    zahl, masse, zeiten = {}, {}, []
    with multiprocessing.get_context('fork').Pool(int(os.environ.get('OR_PROZESSE', 2))) as pool:
        for art, name, text, f, m, s in pool.imap_unordered(arbeite, auftraege):
            zahl[art] = zahl.get(art, 0) + 1
            zeiten.append((s, name))
            for k, w in (m or {}).items():
                masse[k] = max(masse.get(k, 0), w)
            if art == 'gegen':
                if f:
                    print('  %-20s ausgebaut: %s wird rot (%s)' % (name, text, f[0][:90]))
                else:
                    fehler.append('Gegenprobe %s: %s bleibt grün' % (name, text))
            elif f:
                fehler.append('%s (%s):\n    %s' % (name, text, '\n    '.join(f)))
            else:
                print('  %-20s %s' % (name, text), flush=True)
        pool.close()                                   # Ohne geordnetes Ende blieb Python 3.9 beim Abbau des Pools einmal für immer stehen
        pool.join()
    if nur or 'OR_ZEITEN' in os.environ:
        print(' '.join('%s %.1f' % (n, s) for s, n in sorted(zeiten, reverse=True)[:14]))
    if not nur and not fehler:
        fehler += fest.groesse(basis(), masse)
    print('%d Läufe, %d Gegenproben, %d feste Prüfungen in %.0f s, %d Fehler' % (
        zahl.get('lauf', 0) + sum(len(f) for n, (_, _, f) in ABWANDLUNG.items() if ('abwandlung', n) in auftraege), zahl.get('gegen', 0), zahl.get('fest', 0), time.time() - beginn, len(fehler)))
    for f in fehler:
        print('FEHLER ' + f)
    return 1 if fehler else 0


if __name__ == '__main__':
    sys.exit(main())
