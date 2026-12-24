"""Nachbau des HCS08-Rechenkerns, nur zum Auswerten: führt Code aus einem Abbild auf dem Mac aus.

Wird gebraucht, um Verteiler (switch) aufzulösen, deren Tabelle hinter dem Aufruf steht, und für den
Probelauf (probelauf.py). Verhalten nach HCS08RMv1 Tab. 6-12; geprüft gegen ucsim_m68hc08 aus SDCC.
"""
from befehle import NUR_MIT_SEITEN, dekodiere


class Halt(Exception):
    """Der Lauf endet: ungültiger Befehl, Lesen aus nicht vorhandenem Speicher oder Abbruch von außen."""


class Kern:
    def __init__(self, abbild):
        self.ab = abbild
        self.ram = bytearray(65536)
        self.a = self.x = self.h = 0
        self.sp = 0xFF
        self.pc = 0
        self.v = self.hc = self.n = self.z = self.c = 0
        self.i = 1
        self.schlaeft = False
        self.speicher = {}          # Adresse -> übersetzter Befehl

    # Speicher: Unterklassen überschreiben lese/schreibe
    def lese(self, a):
        a &= 0xFFFF
        if a >= 0x8000:
            b = self.ab.lies(a)
            if b is None:
                raise Halt('Lesen bei 0x%04X, dort steht im Abbild nichts' % a)
            return b
        return self.ram[a]

    def schreibe(self, a, w):
        a &= 0xFFFF
        if a < 0x8000:
            self.ram[a] = w

    def push(self, w):
        self.schreibe(self.sp, w)
        self.sp = (self.sp - 1) & 0xFFFF

    def pull(self):
        self.sp = (self.sp + 1) & 0xFFFF
        return self.lese(self.sp)

    def ccr(self):
        return self.v << 7 | 0x60 | self.hc << 4 | self.i << 3 | self.n << 2 | self.z << 1 | self.c

    def setze_ccr(self, w):
        self.v, self.hc, self.i = w >> 7 & 1, w >> 4 & 1, w >> 3 & 1
        self.n, self.z, self.c = w >> 2 & 1, w >> 1 & 1, w & 1

    def unterbrich(self, vektor):
        for w in (self.pc & 0xFF, self.pc >> 8, self.x, self.a, self.ccr()):
            self.push(w)
        self.i = 1
        self.schlaeft = False
        self.pc = self.lese(vektor) << 8 | self.lese(vektor + 1)

    def schritt(self):
        pc = self.pc
        t = self.speicher.get(pc)
        if t is None:
            f = dekodiere(self.ab.lies, pc)
            if f is None or f.code in NUR_MIT_SEITEN:
                raise Halt('kein gültiger Befehl bei 0x%04X' % pc)
            t = self.speicher[pc] = (uebersetze(f), f.ende & 0xFFFF)
        self.pc = t[1]
        t[0](self)


# --- Rechenwerk -----------------------------------------------------------------------------------

def _nz(k, r):
    k.n = r >> 7
    k.z = 0 if r else 1


def _logik(k, r):
    k.v = 0
    k.n = r >> 7
    k.z = 0 if r else 1


def _add(k, m, c):
    a = k.a
    r = a + m + c
    k.hc = 1 if (a & 15) + (m & 15) + c > 15 else 0
    k.v = (~(a ^ m) & (a ^ r)) >> 7 & 1
    k.c = r >> 8
    k.a = r = r & 0xFF
    _nz(k, r)


def _sub(k, a, m, c):
    r = a - m - c
    k.v = ((a ^ m) & (a ^ r)) >> 7 & 1
    k.c = 1 if r < 0 else 0
    r &= 0xFF
    _nz(k, r)
    return r


def _neg(k, w):
    r = -w & 0xFF
    k.v = 1 if r == 0x80 else 0
    k.c = 1 if r else 0
    _nz(k, r)
    return r


def _com(k, w):
    r = w ^ 0xFF
    k.c = 1
    _logik(k, r)
    return r


def _schieb(k, r, c):
    k.c = c
    _nz(k, r)
    k.v = k.n ^ c
    return r


def _lsr(k, w):
    return _schieb(k, w >> 1, w & 1)


def _ror(k, w):
    return _schieb(k, w >> 1 | k.c << 7, w & 1)


def _asr(k, w):
    return _schieb(k, w >> 1 | w & 0x80, w & 1)


def _lsl(k, w):
    return _schieb(k, w << 1 & 0xFF, w >> 7)


def _rol(k, w):
    return _schieb(k, (w << 1 | k.c) & 0xFF, w >> 7)


def _dec(k, w):
    r = (w - 1) & 0xFF
    k.v = 1 if w == 0x80 else 0
    _nz(k, r)
    return r


def _inc(k, w):
    r = (w + 1) & 0xFF
    k.v = 1 if w == 0x7F else 0
    _nz(k, r)
    return r


def _clr(k, w):
    _logik(k, 0)
    return 0


RMW = {'NEG': _neg, 'COM': _com, 'LSR': _lsr, 'ROR': _ror, 'ASR': _asr, 'LSL': _lsl, 'ROL': _rol,
       'DEC': _dec, 'INC': _inc, 'CLR': _clr}

BEDINGUNG = {
    'BRA': lambda k: True, 'BRN': lambda k: False,
    'BHI': lambda k: not (k.c | k.z), 'BLS': lambda k: k.c | k.z,
    'BCC': lambda k: not k.c, 'BCS': lambda k: k.c, 'BNE': lambda k: not k.z, 'BEQ': lambda k: k.z,
    'BHCC': lambda k: not k.hc, 'BHCS': lambda k: k.hc, 'BPL': lambda k: not k.n, 'BMI': lambda k: k.n,
    'BMC': lambda k: not k.i, 'BMS': lambda k: k.i, 'BIL': lambda k: False, 'BIH': lambda k: True,
    'BGE': lambda k: k.n == k.v, 'BLT': lambda k: k.n != k.v,
    'BGT': lambda k: not k.z and k.n == k.v, 'BLE': lambda k: k.z or k.n != k.v,
}


def _daa(k):
    a, h, c = k.a, k.hc, k.c
    lo, hi, plus = a & 15, a >> 4, 0
    if h or lo > 9:
        plus = 6
    if c or hi > 9 or (hi == 9 and lo > 9):
        plus |= 0x60
        c = 1
    k.a = (a + plus) & 0xFF
    k.c = c
    _nz(k, k.a)


def _div(k):
    n = k.h << 8 | k.a
    if k.x == 0 or n // k.x > 0xFF:
        k.c = 1
        k.z = 0
        return
    k.a, k.h = n // k.x, n % k.x
    k.c = 0
    k.z = 0 if k.a else 1


def _mul(k):
    r = k.x * k.a
    k.x, k.a = r >> 8, r & 0xFF
    k.hc = k.c = 0


def _hx(k, w):
    k.h, k.x = w >> 8 & 0xFF, w & 0xFF


def _schlaf(k):
    k.i = 0
    k.schlaeft = True


def _rti(k):
    k.setze_ccr(k.pull())
    k.a = k.pull()
    k.x = k.pull()
    h = k.pull()
    k.pc = h << 8 | k.pull()


def _rts(k):
    h = k.pull()
    k.pc = h << 8 | k.pull()


def _swi(k):
    k.unterbrich(0xFFFC)


def _bgnd(k):
    raise Halt('BGND bei 0x%04X' % ((k.pc - 1) & 0xFFFF))


def _setzer(**w):
    def f(k):
        for n, v in w.items():
            setattr(k, n, v)
    return f


def _tax(k):
    k.x = k.a


def _txa(k):
    k.a = k.x


def _nsa(k):
    k.a = (k.a << 4 | k.a >> 4) & 0xFF


def _clrh(k):
    k.h = 0
    _logik(k, 0)


def _tpa(k):
    k.a = k.ccr()


def _pula(k):
    k.a = k.pull()


def _pulx(k):
    k.x = k.pull()


def _pulh(k):
    k.h = k.pull()


def _rsp(k):
    k.sp = k.sp & 0xFF00 | 0xFF


def _txs(k):
    k.sp = ((k.h << 8 | k.x) - 1) & 0xFFFF


INH = {
    'RTI': _rti, 'RTS': _rts, 'SWI': _swi, 'BGND': _bgnd, 'STOP': _schlaf, 'WAIT': _schlaf,
    'TAP': lambda k: k.setze_ccr(k.a), 'TPA': _tpa, 'TAX': _tax, 'TXA': _txa, 'NSA': _nsa, 'DAA': _daa,
    'PULA': _pula, 'PSHA': lambda k: k.push(k.a), 'PULX': _pulx, 'PSHX': lambda k: k.push(k.x),
    'PULH': _pulh, 'PSHH': lambda k: k.push(k.h), 'CLRH': _clrh, 'TXS': _txs,
    'TSX': lambda k: _hx(k, k.sp + 1), 'CLC': _setzer(c=0), 'SEC': _setzer(c=1), 'CLI': _setzer(i=0),
    'SEI': _setzer(i=1), 'RSP': _rsp, 'NOP': lambda k: None, 'MUL': _mul, 'DIV': _div,
}


def _adresse(f):
    m, o, a = f.modus, f.offs, f.mem
    if m.startswith('SP'):
        return lambda k: k.sp + o
    if m.startswith('IX'):
        return lambda k: (k.h << 8 | k.x) + o
    return lambda k: a


def uebersetze(f):
    """Macht aus einem Befehl eine Funktion, die ihn auf einem Kern ausführt (PC steht schon dahinter)."""
    n, m, ziel, imm, bit = f.name, f.modus, f.ziel, f.imm, f.bit
    ea = _adresse(f)
    if m == 'INH':
        if n in INH:
            return INH[n]
        reg = n[-1].lower()                               # NEGA, INCX, TSTA ...
        if n[:-1] == 'TST':
            return lambda k: _logik(k, getattr(k, reg))
        op = RMW[n[:-1]]
        return lambda k: setattr(k, reg, op(k, getattr(k, reg)))
    if n in BEDINGUNG:
        wahr = BEDINGUNG[n]

        def spring(k):
            if wahr(k):
                k.pc = ziel
        return spring
    if n in ('BSR', 'JSR', 'JMP'):
        fest = ziel is not None

        def ruf(k):
            z = ziel if fest else ea(k) & 0xFFFF
            if n != 'JMP':
                k.push(k.pc & 0xFF)
                k.push(k.pc >> 8)
            k.pc = z
        return ruf
    if m == 'BITREL':
        soll = 1 if n == 'BRSET' else 0

        def pruef(k):
            k.c = k.lese(ea(k)) >> bit & 1
            if k.c == soll:
                k.pc = ziel
        return pruef
    if m == 'BIT':
        if n == 'BSET':
            return lambda k: k.schreibe(ea(k), k.lese(ea(k)) | 1 << bit)
        return lambda k: k.schreibe(ea(k), k.lese(ea(k)) & ~(1 << bit) & 0xFF)
    if n in ('CBEQA', 'CBEQX'):
        reg = n[-1].lower()

        def cbeqi(k):
            if getattr(k, reg) == imm:
                k.pc = ziel
        return cbeqi
    if n == 'CBEQ':
        plus = m in ('IX1PREL', 'IXPREL')

        def cbeq(k):
            w = k.lese(ea(k))
            if plus:
                _hx(k, (k.h << 8 | k.x) + 1)
            if w == k.a:
                k.pc = ziel
        return cbeq
    if n in ('DBNZA', 'DBNZX'):
        reg = n[-1].lower()

        def dbnzr(k):
            w = (getattr(k, reg) - 1) & 0xFF
            setattr(k, reg, w)
            if w:
                k.pc = ziel
        return dbnzr
    if n == 'DBNZ':
        def dbnz(k):
            e = ea(k)
            w = (k.lese(e) - 1) & 0xFF
            k.schreibe(e, w)
            if w:
                k.pc = ziel
        return dbnz
    if n in RMW:
        op = RMW[n]

        def rmw(k):
            e = ea(k)
            k.schreibe(e, op(k, k.lese(e)))
        return rmw
    if n == 'TST':
        return lambda k: _logik(k, k.lese(ea(k)))
    if n == 'MOV':
        quelle, dahin = f.mem, f.mem2

        def mov(k):
            if m == 'IMD':
                w = imm
            elif m == 'IXPD':
                w = k.lese(k.h << 8 | k.x)
            else:
                w = k.lese(quelle)
            if m == 'DIXP':
                k.schreibe(k.h << 8 | k.x, w)
            else:
                k.schreibe(dahin, w)
            if m in ('DIXP', 'IXPD'):
                _hx(k, (k.h << 8 | k.x) + 1)
            _logik(k, w)
        return mov
    if n in ('AIS', 'AIX'):
        s = imm - 256 if imm & 0x80 else imm

        def add_adr(k):
            if n == 'AIS':
                k.sp = (k.sp + s) & 0xFFFF
            else:
                _hx(k, (k.h << 8 | k.x) + s)
        return add_adr
    if n in ('LDHX', 'CPHX'):
        def wort(k):
            if m == 'IMM16':
                w = imm
            else:
                e = ea(k)
                w = k.lese(e) << 8 | k.lese(e + 1)
            if n == 'LDHX':
                _hx(k, w)
                k.v = 0
                r = w
            else:
                hx = k.h << 8 | k.x
                r = hx - w
                k.v = ((hx ^ w) & (hx ^ r)) >> 15 & 1
                k.c = 1 if r < 0 else 0
                r &= 0xFFFF
            k.n = r >> 15
            k.z = 0 if r else 1
        return wort
    if n == 'STHX':
        def sthx(k):
            e = ea(k)
            k.schreibe(e, k.h)
            k.schreibe(e + 1, k.x)
            k.v = 0
            k.n = k.h >> 7
            k.z = 0 if k.h | k.x else 1
        return sthx
    if n in ('STA', 'STX'):
        reg = n[-1].lower()

        def st(k):
            w = getattr(k, reg)
            k.schreibe(ea(k), w)
            _logik(k, w)
        return st
    hol = (lambda k: imm) if m == 'IMM' else (lambda k: k.lese(ea(k)))
    if n == 'LDA':
        def lda(k):
            k.a = w = hol(k)
            _logik(k, w)
        return lda
    if n == 'LDX':
        def ldx(k):
            k.x = w = hol(k)
            _logik(k, w)
        return ldx

    def rechne(k):
        w = hol(k)
        if n == 'ADD':
            _add(k, w, 0)
        elif n == 'ADC':
            _add(k, w, k.c)
        elif n == 'SUB':
            k.a = _sub(k, k.a, w, 0)
        elif n == 'SBC':
            k.a = _sub(k, k.a, w, k.c)
        elif n == 'CMP':
            _sub(k, k.a, w, 0)
        elif n == 'CPX':
            _sub(k, k.x, w, 0)
        elif n == 'AND':
            k.a &= w
            _logik(k, k.a)
        elif n == 'ORA':
            k.a |= w
            _logik(k, k.a)
        elif n == 'EOR':
            k.a ^= w
            _logik(k, k.a)
        elif n == 'BIT':
            _logik(k, k.a & w)
        else:
            raise Halt('Befehl %s fehlt im Nachbau' % n)      # CALL
    return rechne
