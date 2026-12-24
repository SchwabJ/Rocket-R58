"""Befehlssatz HCS08 (V6): Tabelle, Dekoder, Ausgabe als Listing und in der Schreibweise von sdas6808.

Quellen: HCS08RMv1 Rev. 2 (Tab. 6-12 S. 121-129, Codekarte Tab. 6-13 S. 130 f.) und
MC9S08PA60RM Rev. 3 (Tab. 10-3 S. 274-285). Beide nennen dieselben 300 Codes.
CALL (0xAC) und RTC (0x8D) stehen nur in MC9S08QE128RM (Tab. zum Befehlssatz). Der MC9S08PA32
hat sie nicht; tauchen sie auf, liegt an der Stelle sehr wahrscheinlich kein Code.
"""

# Adressarten -> Zahl der Operandenbytes
LAENGE = {
    'INH': 0, 'IX': 0, 'REL': 1, 'IMM': 1, 'IMM16': 2, 'DIR': 1, 'EXT': 2,
    'IX1': 1, 'IX2': 2, 'SP1': 1, 'SP2': 2,
    'BIT': 1, 'BITREL': 2,                     # BSET/BCLR n,dd   BRSET/BRCLR n,dd,rr
    'DIRREL': 2, 'IMMREL': 2, 'IX1PREL': 2, 'IXPREL': 1,       # CBEQ, DBNZ dd,rr
    'IX1REL': 2, 'IXREL': 1, 'SP1REL': 2, 'INHREL': 1,         # DBNZ, CBEQ ff,SP,rr
    'DD': 2, 'DIXP': 1, 'IMD': 2, 'IXPD': 1,                   # MOV
    'SEITE': 3,                                                # CALL Seite,Adresse
}

NUR_MIT_SEITEN = {0xAC, 0x8D}   # CALL, RTC: nicht im PA32


def _tabelle():
    t = {}
    for n in range(8):
        t[0x00 + 2 * n] = ('BRSET', 'BITREL', n)
        t[0x01 + 2 * n] = ('BRCLR', 'BITREL', n)
        t[0x10 + 2 * n] = ('BSET', 'BIT', n)
        t[0x11 + 2 * n] = ('BCLR', 'BIT', n)
    for i, m in enumerate('BRA BRN BHI BLS BCC BCS BNE BEQ BHCC BHCS BPL BMI BMC BMS BIL BIH'.split()):
        t[0x20 + i] = (m, 'REL', None)
    for i, m in enumerate('BGE BLT BGT BLE'.split()):
        t[0x90 + i] = (m, 'REL', None)
    # Lesen-Ändern-Schreiben
    rmw = {0: 'NEG', 3: 'COM', 4: 'LSR', 6: 'ROR', 7: 'ASR', 8: 'LSL', 9: 'ROL', 0xA: 'DEC',
           0xC: 'INC', 0xD: 'TST', 0xF: 'CLR'}
    for lo, m in rmw.items():
        t[0x30 + lo] = (m, 'DIR', None)
        t[0x40 + lo] = (m + 'A', 'INH', None)
        t[0x50 + lo] = (m + 'X', 'INH', None)
        t[0x60 + lo] = (m, 'IX1', None)
        t[0x70 + lo] = (m, 'IX', None)
        t[0x9E60 + lo] = (m, 'SP1', None)
    t[0x31] = ('CBEQ', 'DIRREL', None)
    t[0x41] = ('CBEQA', 'IMMREL', None)
    t[0x51] = ('CBEQX', 'IMMREL', None)
    t[0x61] = ('CBEQ', 'IX1PREL', None)
    t[0x71] = ('CBEQ', 'IXPREL', None)
    t[0x9E61] = ('CBEQ', 'SP1REL', None)
    t[0x3B] = ('DBNZ', 'DIRREL', None)
    t[0x4B] = ('DBNZA', 'INHREL', None)
    t[0x5B] = ('DBNZX', 'INHREL', None)
    t[0x6B] = ('DBNZ', 'IX1REL', None)
    t[0x7B] = ('DBNZ', 'IXREL', None)
    t[0x9E6B] = ('DBNZ', 'SP1REL', None)
    t[0x4E] = ('MOV', 'DD', None)
    t[0x5E] = ('MOV', 'DIXP', None)
    t[0x6E] = ('MOV', 'IMD', None)
    t[0x7E] = ('MOV', 'IXPD', None)
    # H:X
    t[0x32] = ('LDHX', 'EXT', None)
    t[0x45] = ('LDHX', 'IMM16', None)
    t[0x55] = ('LDHX', 'DIR', None)
    t[0x9EAE] = ('LDHX', 'IX', None)
    t[0x9EBE] = ('LDHX', 'IX2', None)
    t[0x9ECE] = ('LDHX', 'IX1', None)
    t[0x9EFE] = ('LDHX', 'SP1', None)
    t[0x35] = ('STHX', 'DIR', None)
    t[0x96] = ('STHX', 'EXT', None)
    t[0x9EFF] = ('STHX', 'SP1', None)
    t[0x3E] = ('CPHX', 'EXT', None)
    t[0x65] = ('CPHX', 'IMM16', None)
    t[0x75] = ('CPHX', 'DIR', None)
    t[0x9EF3] = ('CPHX', 'SP1', None)
    for c, m in {0x42: 'MUL', 0x52: 'DIV', 0x62: 'NSA', 0x72: 'DAA',
                 0x80: 'RTI', 0x81: 'RTS', 0x82: 'BGND', 0x83: 'SWI', 0x84: 'TAP', 0x85: 'TPA',
                 0x86: 'PULA', 0x87: 'PSHA', 0x88: 'PULX', 0x89: 'PSHX', 0x8A: 'PULH', 0x8B: 'PSHH',
                 0x8C: 'CLRH', 0x8D: 'RTC', 0x8E: 'STOP', 0x8F: 'WAIT',
                 0x94: 'TXS', 0x95: 'TSX', 0x97: 'TAX', 0x98: 'CLC', 0x99: 'SEC', 0x9A: 'CLI',
                 0x9B: 'SEI', 0x9C: 'RSP', 0x9D: 'NOP', 0x9F: 'TXA'}.items():
        t[c] = (m, 'INH', None)
    # Register/Speicher
    reihe = 'SUB CMP SBC CPX AND BIT LDA STA EOR ADC ORA ADD JMP JSR LDX STX'.split()
    for lo, m in enumerate(reihe):
        for hi, a in ((0xB0, 'DIR'), (0xC0, 'EXT'), (0xD0, 'IX2'), (0xE0, 'IX1'), (0xF0, 'IX')):
            t[hi + lo] = (m, a, None)
        if m not in ('STA', 'STX', 'JMP', 'JSR'):
            t[0xA0 + lo] = (m, 'IMM', None)
        if m not in ('JMP', 'JSR'):
            t[0x9ED0 + lo] = (m, 'SP2', None)
            t[0x9EE0 + lo] = (m, 'SP1', None)
    t[0xA7] = ('AIS', 'IMM', None)
    t[0xAF] = ('AIX', 'IMM', None)
    t[0xAD] = ('BSR', 'REL', None)
    t[0xAC] = ('CALL', 'SEITE', None)
    return t


TABELLE = _tabelle()

LESEN = set('ADC ADD AND BIT CMP CPX EOR LDA LDX ORA SBC SUB LDHX CPHX TST CBEQ BRSET BRCLR'.split())
SCHREIBEN = set('STA STX STHX CLR'.split())
AENDERN = set('NEG COM LSR ROR ASR LSL ROL DEC INC DBNZ BSET BCLR'.split())
BEDINGT = set('BHI BLS BCC BCS BNE BEQ BHCC BHCS BPL BMI BMC BMS BIL BIH BGE BLT BGT BLE '
              'BRSET BRCLR CBEQ CBEQA CBEQX DBNZ DBNZA DBNZX'.split())
ENDE = set('RTS RTI RTC'.split())
AUFRUF = set('JSR BSR CALL'.split())


class Befehl:
    """Ein dekodierter Befehl. Felder, die es bei der Adressart nicht gibt, sind None."""
    __slots__ = ('adr', 'roh', 'code', 'name', 'modus', 'bit', 'imm', 'mem', 'mem2', 'offs', 'ziel')

    def __init__(self, adr, roh, code, name, modus, bit):
        self.adr = adr          # Adresse
        self.roh = roh          # Bytes
        self.code = code        # 0x00-0xFF oder 0x9Exx
        self.name = name
        self.modus = modus
        self.bit = bit          # Bitnummer bei BSET/BCLR/BRSET/BRCLR
        self.imm = None         # Sofortwert (8 oder 16 Bit)
        self.mem = None         # feste Operandenadresse (DIR/EXT)
        self.mem2 = None        # Zieladresse bei MOV nach DIR
        self.offs = None        # Versatz zu H:X oder SP
        self.ziel = None        # festes Sprung- oder Aufrufziel

    @property
    def ende(self):
        return self.adr + len(self.roh)

    @property
    def breite(self):
        return 2 if self.name in ('LDHX', 'STHX', 'CPHX') else 1

    def zugriffe(self):
        """Liste (Adresse, Art, Breite) der festen Speicheroperanden. Art: r, w, rw."""
        aus = []
        if self.modus in ('DD', 'DIXP') and self.mem is not None:
            aus.append((self.mem, 'r', 1))
        if self.mem2 is not None:
            aus.append((self.mem2, 'w', 1))
        if aus or self.mem is None or self.name in ('JMP', 'JSR', 'CALL'):
            return aus
        return [(self.mem, zugriffsart(self.name), self.breite)]


def zugriffsart(name):
    if name in LESEN:
        return 'r'
    if name in SCHREIBEN:
        return 'w'
    if name in AENDERN:
        return 'rw'
    return ''


def _s8(b):
    return b - 256 if b & 0x80 else b


def dekodiere(speicher, adr):
    """Dekodiert den Befehl bei adr. speicher: Funktion oder Folge, die zu einer Adresse das Byte
    liefert (None = nicht vorhanden). Rückgabe None, wenn dort kein gültiger Befehl steht."""
    lies = speicher if callable(speicher) else speicher.__getitem__
    try:
        b = lies(adr)
        if b is None:
            return None
        vor = 1
        code = b
        if b == 0x9E:
            b2 = lies(adr + 1)
            if b2 is None:
                return None
            code = 0x9E00 | b2
            vor = 2
        e = TABELLE.get(code)
        if e is None:
            return None
        name, modus, bit = e
        n = vor + LAENGE[modus]
        roh = []
        for i in range(n):
            if adr + i > 0xFFFF:
                return None
            x = lies(adr + i)
            if x is None:
                return None
            roh.append(x)
    except IndexError:
        return None
    o = roh[vor:]
    f = Befehl(adr, bytes(roh), code, name, modus, bit)
    nach = adr + n
    if modus == 'REL':
        f.ziel = (nach + _s8(o[0])) & 0xFFFF
    elif modus == 'IMM':
        f.imm = o[0]
    elif modus == 'IMM16':
        f.imm = o[0] << 8 | o[1]
    elif modus in ('DIR', 'BIT'):
        f.mem = o[0]
    elif modus == 'EXT':
        f.mem = o[0] << 8 | o[1]
    elif modus in ('IX1', 'SP1'):
        f.offs = o[0]
    elif modus in ('IX2', 'SP2'):
        f.offs = o[0] << 8 | o[1]
    elif modus == 'IX':
        f.offs = 0
    elif modus in ('BITREL', 'DIRREL'):
        f.mem = o[0]
        f.ziel = (nach + _s8(o[1])) & 0xFFFF
    elif modus == 'IMMREL':
        f.imm = o[0]
        f.ziel = (nach + _s8(o[1])) & 0xFFFF
    elif modus in ('IX1PREL', 'IX1REL', 'SP1REL'):
        f.offs = o[0]
        f.ziel = (nach + _s8(o[1])) & 0xFFFF
    elif modus in ('IXPREL', 'IXREL'):
        f.offs = 0
        f.ziel = (nach + _s8(o[0])) & 0xFFFF
    elif modus == 'INHREL':
        f.ziel = (nach + _s8(o[0])) & 0xFFFF
    elif modus == 'DD':
        f.mem, f.mem2 = o[0], o[1]
    elif modus == 'DIXP':
        f.mem = o[0]
    elif modus == 'IMD':
        f.imm, f.mem2 = o[0], o[1]
    elif modus == 'IXPD':
        f.mem2 = o[0]
        f.offs = 0
    elif modus == 'SEITE':
        f.imm = o[0]
        f.mem = o[1] << 8 | o[2]
    if name in ('JMP', 'JSR', 'CALL') and f.mem is not None:
        f.ziel = f.mem
    return f


def _operand(f, dir_, ext, sprung, zahl):
    """Setzt den Operandentext zusammen. dir_, ext, sprung und zahl formatieren je eine Zahl."""
    m = f.modus
    if m == 'INH':
        return ''
    if m in ('REL', 'INHREL'):
        return sprung(f.ziel)
    if m == 'IMM' and f.name in ('AIS', 'AIX'):         # mit Vorzeichen
        return '#%d' % _s8(f.imm)
    if m == 'IMM':
        return '#' + zahl(f.imm, 2)
    if m == 'IMM16':
        return '#' + zahl(f.imm, 4)
    if m == 'DIR':
        return dir_(f.mem)
    if m == 'EXT':
        return sprung(f.mem) if f.name in ('JMP', 'JSR') else ext(f.mem)
    if m == 'IX':
        return ',x'
    if m == 'IX1':
        return zahl(f.offs, 2) + ',x'
    if m == 'IX2':
        return ext(f.offs) + ',x'
    if m == 'SP1':
        return zahl(f.offs, 2) + ',s'
    if m == 'SP2':
        return ext(f.offs) + ',s'
    if m == 'BIT':
        return '#%d,%s' % (f.bit, dir_(f.mem))
    if m == 'BITREL':
        return '#%d,%s,%s' % (f.bit, dir_(f.mem), sprung(f.ziel))
    if m == 'DIRREL':
        return dir_(f.mem) + ',' + sprung(f.ziel)
    if m == 'IMMREL':
        return '#' + zahl(f.imm, 2) + ',' + sprung(f.ziel)
    if m == 'IX1PREL':
        return zahl(f.offs, 2) + ',x+,' + sprung(f.ziel)
    if m == 'IXPREL':
        return ',x+,' + sprung(f.ziel)
    if m == 'IX1REL':
        return zahl(f.offs, 2) + ',x,' + sprung(f.ziel)
    if m == 'IXREL':
        return ',x,' + sprung(f.ziel)
    if m == 'SP1REL':
        return zahl(f.offs, 2) + ',s,' + sprung(f.ziel)
    if m == 'DD':
        return dir_(f.mem) + ',' + dir_(f.mem2)
    if m == 'DIXP':
        return dir_(f.mem) + ',x+'
    if m == 'IMD':
        return '#' + zahl(f.imm, 2) + ',' + dir_(f.mem2)
    if m == 'IXPD':
        return ',x+,' + dir_(f.mem2)
    if m == 'SEITE':
        return zahl(f.imm, 2) + ',' + sprung(f.mem)
    raise ValueError(m)


def text(f, name=None, marke=None):
    """Lesbare Fassung fürs Listing. DIR steht zweistellig ($12), EXT vierstellig ($0012), ebenso
    kurzer und langer Versatz ($04,X / $0004,X). name(adr) liefert einen Registernamen oder None,
    marke(adr) den Namen eines Sprungziels oder None."""
    name = name or (lambda a: None)
    marke = marke or (lambda a: None)
    s = _operand(
        f,
        lambda a: name(a) or '$%02X' % a,
        lambda a: name(a) or '$%04X' % a,
        lambda a: marke(a) or '$%04X' % a,
        lambda z, st: '$%0*X' % (st, z))
    s = s.replace(',x+', ',X+').replace(',x', ',X').replace(',s', ',SP')
    return ('%-6s%s' % (f.name, s)).rstrip()


def sdas(f, marke=None, lang=None):
    """Fassung für sdas6808 (.hcs08). marke(adr): Marke für Sprungziele oder None (dann Zahl).

    sdas kürzt feste Adressen unter 0x100 selbst auf die kurze Form. Lange Kodierungen mit High-Byte 0
    schreibt lang(zahl) als externes Symbol, das der Linker auflöst. CALL und RTC kennt sdas nicht,
    sie gehen als .db hinaus."""
    if f.code in NUR_MIT_SEITEN:
        return '.db ' + ','.join('0x%02x' % b for b in f.roh)
    marke = marke or (lambda a: None)

    def ext(a):
        if a < 0x100:
            if lang is None:
                raise ValueError('lange Form mit High-Byte 0 braucht ein externes Symbol')
            return lang(a)
        return '0x%04x' % a

    def sprung(a):
        if marke(a):
            return marke(a)
        if 'REL' in f.modus:
            weg = (a - f.adr + 0x8000) % 0x10000 - 0x8000
            return '.%+d' % weg
        return ext(a)

    s = _operand(f, lambda a: '*0x%02x' % a, ext, sprung, lambda z, st: '0x%0*x' % (st, z))
    return ('%s %s' % (f.name.lower(), s)).rstrip()
