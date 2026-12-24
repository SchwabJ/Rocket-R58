"""Konstantenverfolgung: Welche Register, Variablen und Tabellen fasst der Code an, mit welchen Werten?

Je Funktion läuft eine Vorwärtsrechnung über A, X, H und direkt geschriebene RAM-Zellen. Ein Wert ist
- eine Zahl,
- ('m', adr, u, o, x): Inhalt von adr, danach (Inhalt UND u ODER o) EXKLUSIV-ODER x,
- ('p', reg): der Wert, mit dem die Funktion betreten wurde,
- STAPEL: H:X zeigt nach TSX in den Stapel (lokale Variablen),
- None: unbekannt.
"""
from collections import deque

import register
from befehle import AUFRUF, zugriffsart


class Zugriff:
    """Ein Lese- oder Schreibzugriff auf eine feste Adresse."""
    __slots__ = ('adr', 'ziel', 'art', 'ein', 'aus', 'um', 'offen', 'wert', 'maske', 'param', 'zeiger')

    def __init__(self, adr, ziel, art, zeiger=False):
        self.adr, self.ziel, self.art = adr, ziel, art      # art: r, w
        self.ein = self.aus = self.um = 0                   # Bits: gesetzt, gelöscht, umgeschaltet
        self.offen = 0                                      # Bits mit unbekanntem neuem Wert
        self.wert = None                                    # voller Wert, wenn bekannt
        self.maske = 0xFF                                   # beim Lesen: ausgewertete Bits
        self.param = None                                   # Wert kommt vom Aufrufer (Register)
        self.zeiger = zeiger


class Konstante:
    """Zahl im Code mit Verwendung. breite in Byte, bezug: Variable, mit der verglichen/gerechnet wird."""
    __slots__ = ('adr', 'wert', 'breite', 'art', 'bezug')

    def __init__(self, adr, wert, breite, art, bezug=None):
        self.adr, self.wert, self.breite, self.art, self.bezug = adr, wert, breite, art, bezug


STAPEL = ('s', 'S')


def _und(w, c):
    if isinstance(w, int):
        return w & c
    if isinstance(w, tuple) and w[0] == 'm':
        return ('m', w[1], w[2] & c, w[3] & c, w[4] & c)
    return 0 if c == 0 else None


def _oder(w, c):
    if isinstance(w, int):
        return w | c
    if isinstance(w, tuple) and w[0] == 'm':
        n = ~c & 0xFF
        return ('m', w[1], w[2] & n, w[3] & n | c, w[4] & n)
    return 0xFF if c == 0xFF else None


def _xor(w, c):
    if isinstance(w, int):
        return w ^ c
    if isinstance(w, tuple) and w[0] == 'm':
        return ('m', w[1], w[2], w[3], w[4] ^ c)
    return None


def _mem(a):
    return ('m', a, 0xFF, 0, 0)


def _var(w):
    """Adresse der Variable, wenn der Wert unverändert (oder nur maskiert) aus dem Speicher kommt."""
    return w[1] if isinstance(w, tuple) and w[0] == 'm' else None


class Zustand:
    __slots__ = ('a', 'x', 'h', 'ram')

    def __init__(self, a=None, x=None, h=None, ram=None):
        self.a, self.x, self.h, self.ram = a, x, h, ram or {}

    def kopie(self):
        return Zustand(self.a, self.x, self.h, dict(self.ram))

    def gleich(self, o):
        return (self.a, self.x, self.h, self.ram) == (o.a, o.x, o.h, o.ram)

    def vereinige(self, o):
        z = Zustand(self.a if self.a == o.a else None, self.x if self.x == o.x else None,
                    self.h if self.h == o.h else None)
        z.ram = {k: v for k, v in self.ram.items() if o.ram.get(k) == v}
        return z

    def hx(self):
        if isinstance(self.h, int) and isinstance(self.x, int):
            return self.h << 8 | self.x
        return None


class Werte:
    def __init__(self, v):
        self.v = v
        self.zugriffe = []          # Zugriff auf Register, RAM, EEPROM und Flash-Daten
        self.konst = []
        self.zeiger = []            # (Befehl, Adresse) Konstanten, die in den Flash oder ins EEPROM zeigen
        self.vielleicht = []        # (Befehl, Basis) Registerzugriff mit unbekanntem Index
        self.ungeklaert = 0         # Schreibzugriffe über völlig unbekannte Zeiger
        self.aufruf = {}            # Aufruf -> Zustand (A, X, H) beim Aufruf
        self._merk = False
        for s in sorted(v.fkt):
            self._funktion(v.fkt[s])
        self._je_adr = {}
        for z in self.zugriffe:
            self._je_adr.setdefault(z.ziel, []).append(z)

    def auf(self, adr, art=None):
        return [z for z in self._je_adr.get(adr, []) if art is None or z.art == art]

    # ----------------------------------------------------------------------------------------------
    def _funktion(self, g):
        v = self.v
        vor = {}
        for a in g.koerper:
            for z in v.folge(v.bef[a]):
                if z in g.koerper:
                    vor.setdefault(z, set()).add(a)
        kopf = {g.start}
        for a in g.koerper:
            p = vor.get(a, ())
            if len(p) != 1 or len([z for z in v.folge(v.bef[next(iter(p))])]) > 1:
                kopf.add(a)
        ein = {g.start: Zustand(('p', 'A'), ('p', 'X'), ('p', 'H'))}
        arbeit = deque([g.start])
        runden = 0
        while arbeit and runden < 20000:
            runden += 1
            b = arbeit.popleft()
            z = ein[b].kopie()
            for ziel, zu in self._block(b, z, g, kopf):
                if ziel not in ein:
                    ein[ziel] = zu.kopie()
                    arbeit.append(ziel)
                else:
                    neu = ein[ziel].vereinige(zu)
                    if not neu.gleich(ein[ziel]):
                        ein[ziel] = neu
                        if ziel not in arbeit:
                            arbeit.append(ziel)
        self._merk = True
        for b in sorted(ein):
            self._block(b, ein[b].kopie(), g, kopf)
        self._merk = False

    def _block(self, b, z, g, kopf):
        """Rechnet einen Grundblock durch. Rückgabe: (Folgeblock, Zustand)."""
        a, letzte = b, []
        while True:
            f = self.v.bef[a]
            self._befehl(f, z, letzte)
            folge = [n for n in self.v.folge(f) if n in g.koerper]
            if len(folge) == 1 and folge[0] not in kopf:
                a = folge[0]
                continue
            aus = []
            for n in folge:
                zu = z
                if f.name in ('CBEQA', 'CBEQX') and n == f.ziel and len(folge) == 2:
                    zu = z.kopie()
                    setattr(zu, f.name[-1].lower(), f.imm)
                aus.append((n, zu))
            return aus

    # ----------------------------------------------------------------------------------------------
    def _adresse(self, f, z):
        """(feste Adresse oder None, über Zeiger?)"""
        if f.mem is not None:
            return f.mem, False
        if f.modus.startswith('IX'):
            hx = z.hx()
            if hx is not None:
                return (hx + (f.offs or 0)) & 0xFFFF, True
        return None, True

    def _lies(self, z, adr):
        if adr is None:
            return None
        if adr in z.ram:
            return z.ram[adr]
        if adr >= 0x8000:
            return self.v.ab.lies(adr)
        return _mem(adr)

    def _melde_lesen(self, f, adr, zeiger, maske=0xFF):
        if self._merk and adr is not None:
            zu = Zugriff(f.adr, adr, 'r', zeiger)
            zu.maske = maske
            self.zugriffe.append(zu)

    def _maske(self, f, w, maske):
        """Ein gelesener Wert wird nur in einigen Bits ausgewertet: letztes Lesen eingrenzen, sonst ein eigenes melden."""
        if not self._merk or _var(w) is None:
            return
        maske &= w[2]
        for zu in reversed(self.zugriffe[-6:]):
            if zu.art == 'r' and zu.ziel == w[1] and zu.maske == 0xFF:
                zu.maske = maske
                return
        if w[1] in register.REGISTER:
            self._melde_lesen(f, w[1], False, maske)

    def _schreibe(self, f, z, adr, zeiger, wert):
        if adr is None and f.modus.startswith('IX') and z.h == STAPEL:
            return                                              # lokale Variable
        if adr is None:
            if self._merk:
                basis = f.offs if f.modus.startswith('IX') else None
                # Index unbekannt, Basis im Registerbereich: PORT_PTxOE[i] und Ähnliches
                if f.modus == 'IX2' and 0x3000 <= basis < 0x3100:
                    self.vielleicht.append((f.adr, basis))
                elif f.modus in ('IX', 'IX1') and z.h == 0 and basis is not None and basis < 0x40:
                    self.vielleicht.append((f.adr, basis))
                elif not f.modus.startswith('SP'):
                    self.ungeklaert += 1
            if not f.modus.startswith('SP'):
                z.ram.clear()
            return
        if self._merk:
            zu = Zugriff(f.adr, adr, 'w', zeiger)
            if isinstance(wert, int):
                zu.wert, zu.ein, zu.aus = wert, wert, ~wert & 0xFF
            elif isinstance(wert, tuple) and wert[0] == 'm' and wert[1] == adr:
                _, _, u, o, x = wert
                zu.um = u & x
                zu.ein = ~u & (o ^ x) & 0xFF
                zu.aus = ~u & ~(o ^ x) & 0xFF
            elif isinstance(wert, tuple) and wert[0] == 'm':
                _, _, u, o, x = wert
                zu.ein = ~u & (o ^ x) & 0xFF
                zu.aus = ~u & ~(o ^ x) & 0xFF
                zu.offen = u
            else:
                zu.offen = 0xFF
                if isinstance(wert, tuple) and wert[0] == 'p':
                    zu.param = wert[1]
            self.zugriffe.append(zu)
        kopie = isinstance(wert, tuple) and (wert[0] == 'p' or wert[0] == 'm' and wert[1] in register.REGISTER)
        if 0x40 <= adr < 0x3000 and (isinstance(wert, int) or kopie):
            z.ram[adr] = wert
        else:
            z.ram.pop(adr, None)

    def _konst(self, f, wert, breite, art, bezug=None):
        if self._merk:
            self.konst.append(Konstante(f.adr, wert, breite, art, bezug))

    def _zeig(self, f, adr):
        if self._merk and (0x8000 <= adr < 0xFFB0 or 0x3100 <= adr < 0x3200):
            self.zeiger.append((f.adr, adr))

    def _befehl(self, f, z, letzte):
        n, m = f.name, f.modus
        if n in AUFRUF:
            if self._merk:
                self.aufruf[f.adr] = (z.a, z.x, z.h)
                self._kette(f, z, letzte, 'ruf')
            z.a = z.x = z.h = None
            z.ram = {}
            letzte[:] = []
            return
        if n in ('JMP', 'BRA', 'BRN', 'NOP', 'RTS', 'RTI', 'SEI', 'CLI', 'SEC', 'CLC', 'TAP', 'PSHH', 'AIS', 'RSP',
                 'TXS', 'BGND', 'SWI', 'STOP', 'WAIT', 'PSHA', 'PSHX') or m == 'REL':
            if self._merk:
                self._kette(f, z, letzte, n)
            if n in ('BPL', 'BMI') and self._merk and self.zugriffe:        # LDA/TST Port, BPL: Bit 7 wird geprüft
                zu = self.zugriffe[-1]
                g = self.v.bef.get(zu.adr)
                if zu.art == 'r' and zu.maske == 0xFF and g is not None and g.ende == f.adr and g.name in ('LDA', 'LDX', 'TST'):
                    zu.maske = 0x80
            return
        if self._merk:
            self._kette(f, z, letzte, n)
        adr, zeiger = self._adresse(f, z) if m not in ('INH', 'IMM', 'IMM16') else (None, False)
        if m == 'IX2' and f.offs >= 0x8000:
            self._zeig(f, f.offs)
        # --- Laden ---
        if n == 'LDA':
            if m == 'IMM':
                z.a = f.imm
            else:
                self._melde_lesen(f, adr, zeiger)
                z.a = self._lies(z, adr)
        elif n == 'LDX':
            if m == 'IMM':
                z.x = f.imm
            else:
                self._melde_lesen(f, adr, zeiger)
                z.x = self._lies(z, adr)
        elif n == 'LDHX':
            if m == 'IMM16':
                z.h, z.x = f.imm >> 8, f.imm & 0xFF
                self._zeig(f, f.imm)
                self._konst(f, f.imm, 2, 'Laden')
            else:
                self._melde_lesen(f, adr, zeiger)
                if adr is not None:
                    self._melde_lesen(f, adr + 1, zeiger)
                z.h, z.x = self._lies(z, adr), self._lies(z, None if adr is None else adr + 1)
        # --- Speichern ---
        elif n in ('STA', 'STX'):
            self._schreibe(f, z, adr, zeiger, z.a if n == 'STA' else z.x)
        elif n == 'STHX':
            h, x = z.h, z.x
            self._schreibe(f, z, adr, zeiger, h)
            if adr is not None:
                self._schreibe(f, z, adr + 1, zeiger, x)
        elif n == 'MOV':
            if m == 'IMD':
                w = f.imm
            elif m == 'IXPD':
                w = self._lies(z, z.hx())
                self._melde_lesen(f, z.hx(), True)
            else:
                w = self._lies(z, f.mem)
                self._melde_lesen(f, f.mem, False)
            if m == 'DIXP':
                hx = z.hx()
                self._schreibe(f, z, hx, True, w)
            else:
                self._schreibe(f, z, f.mem2, False, w)
            if m in ('DIXP', 'IXPD'):
                self._plus(z, 1)
        elif n == 'CLR':
            self._schreibe(f, z, adr, zeiger, 0)
        elif n in ('BSET', 'BCLR'):
            w = self._lies(z, adr)
            w = _oder(w, 1 << f.bit) if n == 'BSET' else _und(w, ~(1 << f.bit) & 0xFF)
            self._schreibe(f, z, adr, zeiger, w)
        elif n in ('BRSET', 'BRCLR'):
            self._melde_lesen(f, adr, zeiger, 1 << f.bit)
            self._maske(f, z.ram.get(adr), 1 << f.bit)          # Bittest an einer RAM-Kopie eines Registers
        elif m != 'INH' and zugriffsart(n) == 'rw':
            self._melde_lesen(f, adr, zeiger)
            w = self._lies(z, adr)
            self._schreibe(f, z, adr, zeiger, _xor(w, 0xFF) if n == 'COM' else None)
        elif n == 'TST' or n == 'CBEQ':
            self._melde_lesen(f, adr, zeiger)
            if n == 'CBEQ' and isinstance(z.a, int):
                self._konst(f, z.a, 1, 'Vergleich', adr)
            if m in ('IX1PREL', 'IXPREL'):
                self._plus(z, 1)
        # --- Rechnen mit A ---
        elif n in ('AND', 'BIT', 'ORA', 'EOR'):
            c = f.imm
            if m != 'IMM':
                self._melde_lesen(f, adr, zeiger, z.a if n in ('AND', 'BIT') and isinstance(z.a, int) else 0xFF)
                w = self._lies(z, adr)
                if isinstance(z.a, int) and not isinstance(w, int):     # LDA #maske / AND reg
                    z.a, c = w, z.a
                else:
                    c = w if isinstance(w, int) else None
            if n == 'BIT':
                if m == 'IMM':
                    self._maske(f, z.a, f.imm)
                else:
                    z.a = c if isinstance(c, int) else None
                return
            if c is None:
                z.a = None
            else:
                if n == 'AND':
                    self._maske(f, z.a, c)
                z.a = {'AND': _und, 'ORA': _oder, 'EOR': _xor}[n](z.a, c)
        elif n in ('ADD', 'ADC', 'SUB', 'SBC', 'CMP', 'CPX', 'CPHX'):
            if m not in ('IMM', 'IMM16'):
                self._melde_lesen(f, adr, zeiger)
                if n == 'CPHX' and adr is not None:
                    self._melde_lesen(f, adr + 1, zeiger)
                if n in ('CMP', 'CPX') and isinstance(z.a if n == 'CMP' else z.x, int):
                    self._konst(f, z.a if n == 'CMP' else z.x, 1, 'Vergleich', adr)
            if n == 'CPHX' and m == 'IMM16':
                self._konst(f, f.imm, 2, 'Vergleich', _var(z.h))
                self._zeig(f, f.imm)
            if n in ('ADD', 'SUB') and m == 'IMM' and isinstance(z.a, int):
                z.a = (z.a + f.imm if n == 'ADD' else z.a - f.imm) & 0xFF
            elif n in ('ADD', 'ADC', 'SUB', 'SBC'):
                z.a = None
        elif n in ('CBEQA', 'CBEQX'):
            pass
        elif n in ('DBNZ',):
            pass
        elif n == 'AIX':
            self._plus(z, f.imm - 256 if f.imm & 0x80 else f.imm)
        # --- Inhärent ---
        elif n == 'TAX':
            z.x = z.a
        elif n == 'TXA':
            z.a = z.x
        elif n == 'CLRH':
            z.h = 0
        elif n == 'TSX':
            z.h = z.x = STAPEL
        elif n == 'PULA':
            z.a = None
        elif n == 'PULX':
            z.x = None
        elif n == 'PULH':
            z.h = None
        elif n in ('TPA', 'NSA', 'DAA'):
            z.a = (z.a << 4 | z.a >> 4) & 0xFF if n == 'NSA' and isinstance(z.a, int) else None
        elif n == 'MUL':
            z.x = z.a = None
        elif n == 'DIV':
            z.h = z.a = None
        elif m in ('INH', 'INHREL') and n[-1] in 'AX' and n[:-1] in ('CLR', 'INC', 'DEC', 'COM', 'NEG', 'LSL', 'LSR', 'ASR',
                                                                    'ROL', 'ROR', 'TST', 'DBNZ'):
            r = n[-1].lower()
            w, op = getattr(z, r), n[:-1]
            if op == 'TST':
                return
            if op == 'CLR':
                w = 0
            elif op == 'COM':
                w = _xor(w, 0xFF)
            elif isinstance(w, int) and op in ('INC', 'DEC', 'NEG', 'LSL', 'LSR'):
                w = {'INC': w + 1, 'DEC': w - 1, 'NEG': -w, 'LSL': w << 1, 'LSR': w >> 1}[op] & 0xFF
            else:
                w = None
            setattr(z, r, w)

    @staticmethod
    def _plus(z, d):
        hx = z.hx()
        if z.h == STAPEL:
            return
        if hx is None:
            z.x = z.h = None
        else:
            hx = (hx + d) & 0xFFFF
            z.h, z.x = hx >> 8, hx & 0xFF

    # -- Mehrbyte-Konstanten ----------------------------------------------------------------------
    def _kette(self, f, z, letzte, n):
        """Sammelt Sofortwerte. SUB #lo/SBC #hi, ADD/ADC und zwei Schreibzugriffe auf Nachbarzellen werden
        zu einer 16-Bit-Zahl zusammengesetzt. letzte: Liste offener Teilstücke im Grundblock."""
        m = f.modus
        if n == 'ruf':
            for w in (z.a, z.x):
                if isinstance(w, int):
                    self.konst.append(Konstante(f.adr, w, 1, 'Übergabe'))
            for hi, lo in ((z.h, z.x), (z.x, z.a)):
                if isinstance(hi, int) and isinstance(lo, int) and hi:
                    self.konst.append(Konstante(f.adr, hi << 8 | lo, 2, 'Übergabe'))
        elif m == 'IMM' and n in ('CMP', 'CPX', 'SUB', 'ADD'):
            bezug = _var(z.x if n == 'CPX' else z.a)
            art = 'Vergleich' if n in ('CMP', 'CPX') else 'Abziehen' if n == 'SUB' else 'Addieren'
            k = Konstante(f.adr, f.imm, 1, art, bezug)
            self.konst.append(k)
            letzte.append(('ADC' if n == 'ADD' else 'SBC', k, 0))
        elif m == 'IMM' and n in ('SBC', 'ADC'):
            for i, (was, k, _) in enumerate(reversed(letzte)):
                if was == n and i < 3 and k.breite < 4:
                    k.wert |= f.imm << 8 * k.breite
                    k.breite += 1
                    if _var(z.a) is not None:
                        k.bezug = _var(z.a)
                    if k.art == 'Abziehen' and k.breite == 2:
                        k.art = 'Vergleich/Abziehen'
                    break
        elif m == 'IMM' and n == 'EOR':
            self.konst.append(Konstante(f.adr, f.imm, 1, 'Exklusiv-Oder', _var(z.a)))
        elif n in ('CBEQA', 'CBEQX'):
            self.konst.append(Konstante(f.adr, f.imm, 1, 'Vergleich', _var(z.a if n == 'CBEQA' else z.x)))
        elif n in ('STA', 'STX', 'MOV', 'CLR', 'STHX', 'PSHA', 'PSHX', 'PSHH'):
            self._speicherkette(f, z, letzte, n)
        del letzte[:-6]

    def _speicherkette(self, f, z, letzte, n):
        if n in ('PSHA', 'PSHX', 'PSHH'):
            w = {'PSHA': z.a, 'PSHX': z.x, 'PSHH': z.h}[n]
            if isinstance(w, int):
                self.konst.append(Konstante(f.adr, w, 1, 'Stapel'))
                if letzte and letzte[-1][0] == 'push':
                    self.konst.append(Konstante(f.adr, w << 8 | letzte[-1][1], 2, 'Stapel'))
                letzte.append(('push', w, 0))
            else:
                letzte.append(('nichts', 0, 0))
            return
        if n == 'STHX':
            hx, (adr, _) = z.hx(), self._adresse(f, z)
            if hx is not None and adr is not None:
                self.konst.append(Konstante(f.adr, hx, 2, 'Schreiben', adr))
                for was, wert, wo in reversed(letzte):          # zwei Worte nebeneinander: 32 Bit
                    if was == 'wort' and abs(wo - adr) == 2:
                        w = wert << 16 | hx if wo < adr else hx << 16 | wert
                        self.konst.append(Konstante(f.adr, w, 4, 'Schreiben', min(wo, adr)))
                        break
                letzte.append(('wort', hx, adr))
            return
        if n == 'MOV':
            w, adr = (f.imm if f.modus == 'IMD' else None), f.mem2
        else:
            w = 0 if n == 'CLR' else z.a if n == 'STA' else z.x
            adr = self._adresse(f, z)[0]
        if not isinstance(w, int) or adr is None:
            return
        self.konst.append(Konstante(f.adr, w, 1, 'Schreiben', adr))
        for was, wert, wo in reversed(letzte):
            if was == 'schreib' and abs(wo - adr) == 1:
                hi, lo = (wert, w) if wo < adr else (w, wert)
                self.konst.append(Konstante(f.adr, hi << 8 | lo, 2, 'Schreiben', min(wo, adr)))
                break
        letzte.append(('schreib', w, adr))

    def werte_vom_aufrufer(self, funktion, reg):
        """Konstanten, mit denen eine Funktion in A, X oder H aufgerufen wird: {Wert: [Aufrufstellen]}, offen."""
        aus, offen = {}, 0
        i = 'AXH'.index(reg)
        for a, _ in self.v.fkt[funktion].gerufen:
            w = self.aufruf.get(a, (None,) * 3)[i]
            if isinstance(w, int):
                aus.setdefault(w, []).append(a)
            else:
                offen += 1
        return aus, offen
