"""Verfolgt den Code ab allen Vektoren, trennt Code von Daten und bildet Funktionen und Aufrufgraph.

Verteiler (switch) werden am Verhalten erkannt, nicht am Compiler:
- Holt eine aufgerufene Funktion ihre Rücksprungadresse vom Stapel, steht hinter dem Aufruf meist eine
  Tabelle. Dort wird nicht blind weiterdekodiert, sondern der Nachbau (kern.py) mit allen Auswahlwerten
  gefragt, wo es weitergeht.
- Ein indirekter Sprung (JMP ,X oder JMP Tabelle,X) wird ab der Bereichsprüfung davor ebenso durchgespielt.
Was sich so nicht klären lässt, bleibt als offen stehen und wird im Bericht genannt.
"""
import bisect
from collections import deque

import register
from befehle import AUFRUF, BEDINGT, NUR_MIT_SEITEN, dekodiere
from kern import Halt, Kern

FLASH_VON, FLASH_BIS = 0x8000, 0xFFB0
VEKTOR_VON = 0xFFB0

BUDGET = 8000000            # Schritte im Nachbau für alle Sprungtabellen zusammen, höchstens rund 10 s
STAPEL = {'PSHA': 1, 'PSHX': 1, 'PSHH': 1, 'PULA': -1, 'PULX': -1, 'PULH': -1}


class Funktion:
    def __init__(self, start):
        self.start = start
        self.name = 'F_%04X' % start
        self.koerper = set()
        self.vektoren = []
        self.rufe = []              # (von, Ziel)
        self.gerufen = []           # (von, Funktion)
        self.springt = set()        # Einsprung in andere Funktionen ohne Aufruf
        self.kehrt = False
        self.unterbrechung = False
        self.helfer = False         # holt die Rücksprungadresse vom Stapel


class Tabelle:
    def __init__(self, von, bis, stelle, ziele, art):
        self.von, self.bis, self.stelle, self.ziele, self.art = von, bis, stelle, ziele, art


class _Probe(Kern):
    """Kern für das Durchspielen: Alles, was noch nie geschrieben wurde, liest sich als Auswahlwert."""

    def __init__(self, ab, speicher, wahl):
        Kern.__init__(self, ab)
        self.speicher = speicher
        self.wahl = wahl
        self.geschrieben = {}
        self.gelesen = set()

    def lese(self, a):
        a &= 0xFFFF
        if a >= 0x8000:
            self.gelesen.add(a)
            b = self.ab.lies(a)
            if b is None:
                raise Halt('leer')
            return b
        return self.geschrieben.get(a, self.wahl)

    def schreibe(self, a, w):
        self.geschrieben[a & 0xFFFF] = w


class Verfolger:
    def __init__(self, ab):
        self.ab = ab
        self.bef = {}               # Adresse -> Befehl (nur erreichte)
        self.nach = {}              # Aufruf -> Fortsetzungen
        self.sprung = {}            # indirekter Sprung/Aufruf -> Ziele
        self.tabellen = []
        self.offen = {}             # indirekter Sprung/Aufruf ohne Lösung -> Grund
        self.stoerung = []          # (Adresse, von, Grund)
        self.fkt = {}
        self.besitzer = {}
        self.ausserhalb = []        # Aufrufe außerhalb des Flash (Code im RAM)
        self.vektoren = {}
        self._speicher = {}
        self._schlecht = set()
        self._versucht = {}
        self.budget = BUDGET
        self._vor = {}
        self._lauf()
        self._funktionen()

    # -- Dekodieren und Kanten --------------------------------------------------------------------
    def _hol(self, a, von):
        f = self.bef.get(a)
        if f is None:
            if a in self._schlecht:
                return None
            f = dekodiere(self.ab.lies, a) if FLASH_VON <= a < FLASH_BIS else None
            if f is None or f.code in NUR_MIT_SEITEN:
                self._schlecht.add(a)
                self.stoerung.append((a, von, 'kein gültiger Befehl' if f is None else
                                      '%s gibt es im PA32 nicht' % f.name))
                return None
            self.bef[a] = f
        return f

    def folge(self, f):
        """Nachfolger eines Befehls innerhalb der Funktion (Aufrufe werden übersprungen)."""
        n = f.name
        if n in ('RTS', 'RTI'):
            return []
        if n == 'BRA':
            return [f.ziel]
        if n == 'JMP':
            return [f.ziel] if f.ziel is not None else list(self.sprung.get(f.adr, []))
        if n in AUFRUF:
            return list(self.nach.get(f.adr, []))
        if n in BEDINGT:
            return [f.ende, f.ziel]
        return [f.ende]

    # -- Durchlauf --------------------------------------------------------------------------------
    def _lauf(self):
        for v in sorted(register.VEKTOREN):
            z = self.ab.wort(v)
            if z is not None and z not in (0xFFFF, 0x0000):
                self.vektoren[v] = z
        arbeit = deque()
        wartet = {}                 # Funktion -> Liste (Rufer, Aufruf)
        gesehen = {}

        def neu(z):
            if z not in self.fkt:
                self.fkt[z] = Funktion(z)
                gesehen[z] = set()
                arbeit.append((z, z, None))
            return self.fkt[z]

        for v, z in self.vektoren.items():
            if FLASH_VON <= z < FLASH_BIS:
                neu(z)
            else:
                self.stoerung.append((z, v, 'Vektor zeigt nicht in den Programmspeicher'))
        fertig = set()
        while True:
            while arbeit:
                F, a, von = arbeit.popleft()
                if a in gesehen[F]:
                    continue
                f = self._hol(a, von)
                if f is None:
                    continue
                gesehen[F].add(a)
                n = f.name
                if n in ('RTS', 'RTI'):
                    self.fkt[F].kehrt = True
                    self.fkt[F].unterbrechung |= n == 'RTI'
                    continue
                if n in AUFRUF or n == 'JMP':
                    if f.ziel is None and a not in self.sprung:
                        self._loese_sprung(F, f, gesehen[F])
                    ziele = [f.ziel] if f.ziel is not None else self.sprung.get(a, [])
                    if n in AUFRUF:
                        flash = [z for z in ziele if FLASH_VON <= z < FLASH_BIS]
                        if len(flash) < len(ziele):
                            self.ausserhalb.append(a)
                        if not flash:           # Ziel unbekannt oder im RAM: Rückkehr annehmen
                            self.nach[a] = [f.ende]
                        for z in flash:
                            neu(z)
                            if a in self.nach and z in fertig:
                                pass
                            else:
                                wartet.setdefault(z, set()).add(a)
                for z in self.folge(f):
                    self._vor.setdefault(z, set()).add(a)
                    arbeit.append((F, z, a))
            # Alles Bekannte ist abgearbeitet: Aufrufe fortsetzen, deren Ziel zurückkehrt
            weiter = False
            for z in sorted(wartet):
                g = self.fkt[z]
                if z not in fertig:
                    g.helfer = self._holt_ruecksprung(z, gesehen[z])
                    if not (g.kehrt or g.helfer):
                        continue
                for a in sorted(wartet[z]):
                    if g.helfer:
                        self.nach[a] = self._loese_helfer(self.bef[a], z, gesehen)
                    else:
                        self.nach[a] = [self.bef[a].ende]
                    for F in gesehen:
                        if a in gesehen[F]:
                            for n in self.nach[a]:
                                self._vor.setdefault(n, set()).add(a)
                                arbeit.append((F, n, a))
                    weiter = True
                wartet[z] = set()
                fertig.add(z)
            wartet = {z: s for z, s in wartet.items() if s}
            if not weiter and not arbeit:
                break
        for z, g in self.fkt.items():           # Sprung am Ende eines Verteilers: je Aufruf schon gelöst
            if g.helfer:
                for a in gesehen[z]:
                    self.offen.pop(a, None)
        self.ohne_rueckkehr = sorted(z for z in self.fkt if not self.fkt[z].kehrt and not self.fkt[z].helfer)

    # -- Rücksprungadresse ------------------------------------------------------------------------
    def _holt_ruecksprung(self, start, koerper):
        """True, wenn die Funktion ihre eigene Rücksprungadresse liest, ändert oder vom Stapel nimmt."""
        offen, gesehen = [(start, 0, None)], set()
        while offen:
            a, tiefe, hx = offen.pop()          # hx: Stapeltiefe, auf die H:X nach TSX zeigt
            if (a, tiefe, hx) in gesehen or len(gesehen) > 4000 or a not in koerper:
                continue
            gesehen.add((a, tiefe, hx))
            f = self.bef[a]
            n = f.name
            if n in STAPEL:
                tiefe += STAPEL[n]
                if tiefe < 0:
                    return True
                if n in ('PULX', 'PULH'):
                    hx = None
            elif n == 'AIS':
                tiefe -= f.imm - 256 if f.imm & 0x80 else f.imm
                if tiefe < 0:
                    return True
            elif n in ('TXS', 'RSP'):
                continue
            elif n == 'TSX':
                hx = tiefe
            elif f.modus.startswith('SP'):
                if any(f.offs + i - tiefe in (1, 2) for i in range(f.breite)):
                    return True
            elif f.modus.startswith('IX') and hx is not None and n not in ('JMP', 'JSR'):
                if any(f.offs + i - hx in (0, 1) for i in range(f.breite)):
                    return True
            if n in ('LDHX', 'LDX', 'AIX', 'TAX', 'CLRH', 'MUL', 'DIV', 'INCX', 'DECX', 'CLRX') or n in AUFRUF:
                hx = None
            for z in self.folge(f):
                offen.append((z, tiefe, hx))
        return False

    def _innen(self, z, gesehen):
        """Code einer Funktion samt allem, was sie ruft."""
        aus, offen, da = set(), [z], set()
        while offen:
            g = offen.pop()
            if g in da or g not in gesehen:
                continue
            da.add(g)
            aus |= gesehen[g]
            for a in gesehen[g]:
                f = self.bef[a]
                if f.name in AUFRUF and f.ziel is not None:
                    offen.append(f.ziel)
        return aus

    def _spiele(self, start, wahl, hx, a, ende, ruecksprung=None, grenze=3000, nur=None):
        """Führt ab start aus, bis ende(kern) wahr ist. Rückgabe: Kern oder None. nur: erlaubte Adressen."""
        if self.budget <= 0:
            return None
        k = _Probe(self.ab, self._speicher, wahl)
        k.a, k.x, k.h = a, hx & 0xFF, hx >> 8
        k.sp = 0x0F00
        if ruecksprung is not None:
            k.push(ruecksprung & 0xFF)
            k.push(ruecksprung >> 8)
        k.pc = start
        try:
            for i in range(grenze):
                k.schritt()
                if ende(k):
                    return k
                if nur is not None and k.pc not in nur:
                    return None
        except Halt:
            pass
        finally:
            self.budget -= i + 2
        return None

    def _taugt(self, z):
        """Steht bei z glaubhaft Code? Fünf gültige Befehle ohne CALL/RTC oder ein Ende davor."""
        if not FLASH_VON <= z < FLASH_BIS:
            return False
        for _ in range(5):
            f = dekodiere(self.ab.lies, z)
            if f is None or f.code in NUR_MIT_SEITEN:
                return False
            if f.name in ('RTS', 'RTI', 'BRA') or f.ziel is not None and f.name in ('JMP', 'JSR', 'BSR'):
                return f.ziel is None or FLASH_VON <= f.ziel < FLASH_BIS    # hinter JSR kann eine Tabelle stehen
            z = f.ende
        return True

    def _loese_helfer(self, ruf, z, gesehen):
        innen = self._innen(z, gesehen)
        hinten = ruf.ende
        ziele, ende_tab, kleinstes = [], hinten, 0x10000
        werte = [(w, w, w) for w in range(256)]
        roh = [self.ab.wort(hinten + i) for i in range(0, 96)]
        werte += [(w & 0xFF, w, w & 0xFF) for w in roh if w is not None and w > 0xFF]
        for wahl, hx, a in werte:
            k = self._spiele(z, wahl, hx, a, lambda k: k.pc not in innen, hinten)
            if k is None or not self._taugt(k.pc):
                continue
            tab = [x for x in k.gelesen if hinten <= x < hinten + 0x400]
            bis = max(tab) + 1 if tab else hinten
            if bis > kleinstes or hinten <= k.pc < bis:
                continue                        # läse über den ersten Zweig hinaus: Wert liegt außerhalb
            ende_tab = max(ende_tab, bis)
            if k.pc >= hinten:
                kleinstes = min(kleinstes, k.pc)
            if k.pc not in ziele:
                ziele.append(k.pc)
        ziele = [x for x in ziele if not hinten <= x < ende_tab]
        if not ziele:
            self.offen[ruf.adr] = 'Hilfsfunktion 0x%04X nimmt die Rücksprungadresse, Ziel unbekannt' % z
            return []
        if ende_tab > hinten:
            self.tabellen.append(Tabelle(hinten, ende_tab, ruf.adr, sorted(ziele),
                                         'Sprungtabelle hinter dem Aufruf' if len(ziele) > 1 else
                                         'Parameter hinter dem Aufruf'))
        return sorted(ziele)

    # -- indirekte Sprünge ------------------------------------------------------------------------
    def _rueckwaerts(self, a):
        """Startpunkte fürs Durchspielen: gerade Strecke vor dem Sprung, weiteste zuerst."""
        punkte, pruefung = [a], []
        while len(punkte) < 24:
            v = self._vor.get(punkte[-1], ())
            if len(v) != 1:
                break
            p = next(iter(v))
            f = self.bef.get(p)
            if f is None or f.name in AUFRUF or p in punkte:
                break
            if f.name in BEDINGT:
                pruefung.append(len(punkte))
            punkte.append(p)
        return punkte, pruefung

    def _loese_sprung(self, F, f, koerper):
        a = f.adr
        strecke, pruefung = self._rueckwaerts(a)
        if self._versucht.get(a) == strecke:    # schon gescheitert, am Weg dorthin hat sich nichts geändert
            return
        self._versucht[a] = strecke
        nur = set(strecke)
        # Erst ab der Strecke mit Bereichsprüfung, sonst ab dem weitesten Punkt, dann näher heran
        starts = [strecke[-1]] + [strecke[i] for i in range(len(strecke) - 2, 0, -1)]
        bestes = None
        for s in starts[:16]:
            ziele, tab, erreicht, zeiger = [], set(), 0, 0
            kleinstes, schluss = 0x10000, False
            for w in range(256):
                k = self._spiele(s, w, w, w, lambda k: k.pc == a, None, 200, nur) if s != a else None
                if s == a:
                    break
                if k is None:
                    continue
                erreicht += 1
                z = ((k.h << 8 | k.x) + (f.offs or 0)) & 0xFFFF
                if z == (w * 257 + (f.offs or 0)) & 0xFFFF and f.modus == 'IX':
                    zeiger += 1                 # Sprungziel kommt aus dem RAM, nicht aus dem Flash
                    continue
                daten = [x for x in k.gelesen if x not in koerper]
                quer = daten and min(tab | set(daten)) < kleinstes <= max(daten)     # läse in den ersten Zweig hinein
                if schluss or not self._taugt(z) or quer:
                    schluss = True
                    continue
                if f.modus == 'IX2' and ziele and self.ab.lies(z) != self.ab.lies(ziele[0]):
                    schluss = True              # Ende einer Reihe gleichartiger JMP/BRA
                    continue
                tab.update(daten)
                if daten and z > a:
                    kleinstes = min(kleinstes, z)
                if z not in ziele:
                    ziele.append(z)
            if zeiger > 4 or not ziele:
                continue
            wert = (erreicht < 256, len(ziele))
            if bestes is None or wert > bestes[0]:
                bestes = (wert, ziele, tab)
            if erreicht < 256 and len(ziele) > 1:
                break
        if bestes is None or (len(bestes[1]) == 1 and bestes[2] and not bestes[0][0]):
            self.offen[a] = 'Ziel von %s %s steht erst zur Laufzeit fest' % (f.name, 'Tabelle,X' if f.modus == 'IX2' else ',X')
            return
        _, ziele, tab = bestes
        self.sprung[a] = sorted(ziele)
        if tab:
            self.tabellen.append(Tabelle(min(tab), max(tab) + 1, a, sorted(ziele), 'Adresstabelle'))
        elif f.modus == 'IX2':
            self.tabellen.append(Tabelle(f.offs, f.offs, a, sorted(ziele), 'Reihe von Sprungbefehlen'))

    # -- Funktionen -------------------------------------------------------------------------------
    def _funktionen(self):
        for v, z in self.vektoren.items():
            if z in self.fkt:
                self.fkt[z].vektoren.append(v)
        # Endaufrufe: Springt JMP über den Anfang einer anderen Funktion hinweg, beginnt am Ziel eine eigene
        for s in [s for s in self.fkt if s not in self.bef]:     # Ziel ohne gültigen Befehl, steht unter stoerung
            del self.fkt[s]
        for runde in range(9):
            koerper = {s: self._koerper(s) for s in self.fkt}
            if runde == 8:
                break
            anfaenge = sorted(self.fkt)
            neu = set()
            for s, k in koerper.items():
                for a in k:
                    f = self.bef[a]
                    if f.name == 'JMP' and f.ziel is not None and f.ziel in k and f.ziel not in self.fkt:
                        u, o = min(a, f.ziel), max(a, f.ziel)
                        i = bisect.bisect_right(anfaenge, u)
                        if i < len(anfaenge) and anfaenge[i] <= o:
                            neu.add(f.ziel)
            if not neu:
                break
            for z in neu:
                self.fkt[z] = Funktion(z)
        eingaenge = set(self.fkt)
        for s in sorted(eingaenge):
            g = self.fkt[s]
            g.koerper = koerper[s]
            for a in sorted(g.koerper):
                f = self.bef[a]
                if f.name in AUFRUF:
                    for z in ([f.ziel] if f.ziel is not None else self.sprung.get(a, [])):
                        g.rufe.append((a, z))
                for z in self.folge(f):
                    if z in eingaenge and z != s:
                        g.springt.add((a, z))
                g.kehrt |= f.name in ('RTS', 'RTI')
                g.unterbrechung |= f.name == 'RTI'
                self.besitzer.setdefault(a, s)
        for _ in range(len(self.fkt)):          # Endaufruf: kehrt zurück, wenn das Sprungziel es tut
            anders = [g for g in self.fkt.values() if not g.kehrt and any(self.fkt[z].kehrt for _, z in g.springt)]
            if not anders:
                break
            for g in anders:
                g.kehrt = True
        for s, g in self.fkt.items():
            for a, z in g.rufe:
                if z in self.fkt:
                    self.fkt[z].gerufen.append((a, s))
        self._benenne()

    def _koerper(self, s):
        aus, offen = set(), [s]
        while offen:
            a = offen.pop()
            if a in aus or a not in self.bef:
                continue
            aus.add(a)
            offen += [z for z in self.folge(self.bef[a]) if z == s or z not in self.fkt]
        return aus

    def _benenne(self):
        for s, g in self.fkt.items():
            if 0xFFFE in g.vektoren:
                g.name = 'Start'
            elif len(g.vektoren) > 3:
                g.name = 'ISR_Standard'
            elif g.vektoren:
                g.name = 'ISR_' + register.VEKTOREN[g.vektoren[0]]
        start = self.fkt.get(self.vektoren.get(0xFFFE))
        if start:
            ziele = [z for _, z in sorted(start.rufe)] + [z for _, z in sorted(start.springt)]
            ziele = [z for z in ziele if z in self.fkt and not self.fkt[z].kehrt]
            if ziele and self.fkt[ziele[-1]].name.startswith('F_'):
                self.fkt[ziele[-1]].name = 'main'

    def marke(self, a):
        """Name für eine Codeadresse: Funktionsname oder L_xxxx."""
        if a in self.fkt:
            return self.fkt[a].name
        return 'L_%04X' % a if a in self.bef else None

    def wo(self, a):
        """Fundstelle als „0x8123 in F_8100“."""
        s = self.besitzer.get(a)
        return '0x%04X%s' % (a, ' in ' + self.fkt[s].name if s is not None else '')

    def aufrufgraph(self):
        return {s: sorted({z for _, z in g.rufe} | {z for _, z in g.springt}) for s, g in self.fkt.items()}
