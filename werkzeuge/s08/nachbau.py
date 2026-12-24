"""Python-Seite des Chip-Nachbaus (nachbau/nachbau.c): übersetzt ihn bei Bedarf und macht ihn bedienbar.

Der Nachbau führt einen Abbild aus, ohne die Platine anzufassen. Bustakt: aus dem Teiler von SCI0 bei belegten 115200 Baud.
"""
import ctypes as c
import os
import subprocess

import register as reg

HIER = os.path.dirname(os.path.abspath(__file__))
QUELLE = os.path.join(HIER, 'nachbau', 'nachbau.c')
BAU = os.path.join(HIER, 'build')
TAKTE = os.path.join(HIER, '..', '..', 'firmware', 'original', 'test', 'hal', 'daten', 'takte_rm.tsv')
ADC_INNEN = {23: 958, 29: 4095, 30: 0}              # Bandgap 1,17 V bei 5 V, VREFH, VREFL; wie firmware/original/test/hal/modell.py
GRUND = {1: 'Watchdog', 2: 'ungültiger Befehl', 3: 'ungültige Adresse', 4: 'BGND'}
ZAHLEN = ('rahmen', 'kaputt', 'resets', 'eeprom', 'flanken', 'zweidraht', 'watchdog', 'tx0', 'tx1', 'tx2')
_bib = None


def ort(port):
    """„PTB5“ → 13"""
    return reg.PORTS.index(port[2]) << 3 | int(port[3])


def name(nr):
    return 'PT%s%d' % (reg.PORTS[nr >> 3], nr & 7)


PINS = [name(i) for i in range(64)]


def bibliothek():
    global _bib
    if _bib:
        return _bib
    ziel = os.path.join(BAU, 'nachbau.dylib')
    if not os.path.exists(ziel) or os.path.getmtime(ziel) < os.path.getmtime(QUELLE):
        os.makedirs(BAU, exist_ok=True)
        neu = '%s.%d' % (ziel, os.getpid())
        subprocess.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Wno-parentheses', '-Werror', '-shared', '-fPIC', '-o', neu, QUELLE],
                       check=True)
        os.replace(neu, ziel)
    b = c.CDLL(ziel)
    for f, r in (('neu', c.c_void_p), ('kopie', c.c_void_p), ('us', c.c_double), ('takt', c.c_double), ('schritte', c.c_double),
                 ('ram', c.POINTER(c.c_uint8)), ('eeprom', c.POINTER(c.c_uint8)), ('besucht', c.POINTER(c.c_uint8)),
                 ('uhr', c.POINTER(c.c_uint8)), ('vp', c.POINTER(c.c_uint16)), ('vp_da', c.POINTER(c.c_uint8)),
                 ('analog', c.POINTER(c.c_uint16)), ('adc_zahl', c.POINTER(c.c_uint32)), ('pinlog', c.c_uint32), ('reset', c.c_uint32),
                 ('eelog', c.c_uint32), ('tx', c.POINTER(c.c_uint8)), ('tx_us', c.POINTER(c.c_double)), ('i2log', c.POINTER(c.c_uint8))):
        getattr(b, 'nb_' + f).restype = r
    b.nb_lauf.argtypes = [c.c_void_p, c.c_double, c.c_uint32]
    b.nb_generator.argtypes = [c.c_void_p, c.c_int, c.c_int, c.c_int, c.c_double]
    _bib = b
    return b


def _takte():
    t = [5] * 512
    with open(TAKTE, encoding='utf-8') as d:
        for z in d:
            if not z.startswith('#'):
                op, n = z.split()
                op = int(op, 16)
                t[256 + (op & 0xFF) if op > 0xFF else op] = int(n)
    return bytes(t)


def _pins():
    ftm = []
    for ps in (0, 1):
        for m in range(3):
            for k in range(6):
                p = reg.FTM2_PIN[ps][k] if m == 2 else reg.FTM_PIN.get(('FTM%d' % m, k))
                ftm.append(ort(p) if p else 0xFF)
    return bytes(ftm), bytes(ort(p) for m in ('KBI0', 'KBI1') for p in reg.KBI_PIN[m])


class Nachbau:
    def __init__(self, flash, eeprom=None, *, _zeiger=None):
        self.b = bibliothek()
        neu = _zeiger is None
        if neu:
            assert len(flash) == 0x8000
            ftm, kbi = _pins()
            _zeiger = self.b.nb_neu(bytes(flash), bytes(eeprom or b'\xff' * 256), _takte(), ftm, kbi)
        self.n = c.c_void_p(_zeiger)
        self.analog = self.b.nb_analog(self.n)
        self.vp = self.b.nb_vp(self.n)
        self.ram = self.b.nb_ram(self.n)
        self.uhr = self.b.nb_uhr(self.n)
        if neu:
            for k, w in ADC_INNEN.items():
                self.analog[k] = w

    def __del__(self):
        if getattr(self, 'n', None):
            self.b.nb_frei(self.n)
            self.n = None

    def kopie(self):
        return Nachbau(None, _zeiger=self.b.nb_kopie(self.n))

    def lauf(self, ms, resets=0):
        self.b.nb_lauf(self.n, ms * 1000.0, resets)
        return self

    ms = property(lambda s: s.b.nb_us(s.n) / 1000)
    takt = property(lambda s: s.b.nb_takt(s.n))
    schritte = property(lambda s: int(s.b.nb_schritte(s.n)))

    def zahlen(self):
        z = (c.c_uint32 * len(ZAHLEN))()
        self.b.nb_zahlen(self.n, z)
        return dict(zip(ZAHLEN, z))

    def eingang(self, port, wert):
        o = ort(port)
        self.b.nb_ein(self.n, o >> 3, o & 7, int(bool(wert)))

    def generator(self, nr, port, halb_us):
        o = ort(port)
        self.b.nb_generator(self.n, nr, o >> 3, o & 7, float(halb_us))

    def anzeige(self, an=True):
        self.b.nb_anzeige(self.n, int(an))

    def uhr_pins(self, scl, sda, adr=0):
        self.b.nb_uhr_pins(self.n, 1, ort(scl), ort(sda), adr)

    def sende(self, sci, daten):
        self.b.nb_sende(self.n, sci, bytes(daten), len(daten))

    def reg(self, a):
        """Zuletzt geschriebener Wert eines Registers, ohne Nebenwirkung"""
        return self.b.nb_reg(self.n, a)

    def flankeneingaenge(self):
        """Pins, die eine Flanke melden: KBI, IRQ, Einfang der Zeitgeber. Bleibt dort alles ruhig, wartet das Programm vielleicht darauf."""
        aus = {}
        for m, a in (('KBI0', 0x307C), ('KBI1', 0x307E)):
            aus.update({p: m for i, p in enumerate(reg.KBI_PIN[m]) if self.reg(a) >> i & 1})
        if self.reg(0x3B) & 0x10:
            aus['PTA5'] = 'IRQ'
        for (m, k), p in reg.FTM_PIN.items():
            sc = self.reg({'FTM0': 0x25, 'FTM1': 0x35}[m] + 3 * k) if m != 'FTM2' else 0
            if sc & 0x30 == 0 and sc & 0x0C:
                aus[p] = '%s Kanal %d' % (m, k)
        return aus

    def register(self):
        """oe, ie, pe, da, pegel, frei: je Menge von Ports mit gesetztem Bit. frei: beim Freigeben als Ausgang schon auf 1."""
        r = [(c.c_uint8 * 8)() for _ in range(6)]
        self.b.nb_register(self.n, *r)
        return {n: {PINS[i] for i in range(64) if x[i >> 3] >> (i & 7) & 1} for n, x in zip(('oe', 'ie', 'pe', 'da', 'pegel', 'frei'), r)}

    def stat_neu(self):
        self.b.nb_stat_neu(self.n)

    def stat(self):
        """Port -> (Anteil der Zeit auf 1, Zahl der Flanken) seit stat_neu, nur für Ausgänge."""
        a, f = (c.c_double * 64)(), (c.c_uint32 * 64)()
        self.b.nb_stat(self.n, a, f)
        aus = self.register()['da']
        return {PINS[i]: (a[i], f[i]) for i in range(64) if PINS[i] in aus}

    def adc(self):
        z = self.b.nb_adc_zahl(self.n)
        return {k: z[k] for k in range(31) if z[k]}

    def _liste(self, f, n, hoechstens):
        z = c.c_double()
        return [(f(self.n, i, c.byref(z)), z.value / 1000) for i in range(min(n, hoechstens))]

    def pinlog(self):
        """[(ms, Port, Pegel)]"""
        return [(t, PINS[(w >> 8) << 3 | w >> 4 & 15], w & 1) for w, t in self._liste(self.b.nb_pinlog, self.zahlen()['flanken'], 65536)]

    def resets(self):
        return [(t, GRUND.get(w >> 16, '?'), w & 0xFFFF) for w, t in self._liste(self.b.nb_reset, self.zahlen()['resets'], 64)]

    def eeprom_schreibzugriffe(self):
        return [(t, w >> 8, w & 0xFF) for w, t in self._liste(self.b.nb_eelog, self.zahlen()['eeprom'], 1024)]

    def gesendet(self, sci):
        return bytes(self.b.nb_tx(self.n, sci)[:min(self.zahlen()['tx%d' % sci], 65536)])

    def zweidraht(self):
        return bytes(self.b.nb_i2log(self.n)[:min(self.zahlen()['zweidraht'], 256)])

    def besucht(self):
        """Codeadressen seit stat_neu: ({im Hauptprogramm}, {in Unterbrechungen})"""
        b = bytes(self.b.nb_besucht(self.n)[:0x8000])
        return ({0x8000 + i for i, w in enumerate(b) if w & 1}, {0x8000 + i for i, w in enumerate(b) if w & 2})

    def zugriffe(self, leeren=True):
        """Registername -> (gelesen, geschrieben, letzte Lesestelle)"""
        n = 0x140
        l, s, p = (c.c_uint32 * n)(), (c.c_uint32 * n)(), (c.c_uint16 * n)()
        self.b.nb_zugriffe(self.n, l, s, p, int(leeren))
        adr = lambda i: i if i < 0x40 else i - 0x40 + 0x3000
        return {adr(i): (l[i], s[i], p[i]) for i in range(n) if l[i] or s[i]}

    def variablen(self):
        """VP -> Wert, soweit das Programm ihn ans Display geschrieben hat"""
        da = bytes(self.b.nb_vp_da(self.n)[:65536])
        return {i: self.vp[i] for i, w in enumerate(da) if w}
