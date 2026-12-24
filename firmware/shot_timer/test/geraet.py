"""Nachbau der OLED-Platine: MC9S08PA16A, soweit benutzt, und das OLED am I²C. Führt das fertige Abbild aus.

Rechenwerk: werkzeuge/s08/kern.py (gegen ucsim geprüft, hier nur importiert), Bustakte je Befehl aus firmware/original. Verhalten der
Bausteine nach MC9S08PA16RM Rev. 3, des Glases nach den Datenblättern SSD1306 Rev. 1.1 und SH1106 V2.2. Regelverstöße des Programms
sammelt `verstoesse`. Der Flash lässt sich löschen und beschreiben, auch mit Stromausfall mittendrin. Nicht nachgebildet: analoges
Verhalten, Rauschen, BDM.
"""
import os
import sys

HIER = os.path.dirname(os.path.abspath(__file__))
WURZEL = os.path.join(HIER, '..', '..', '..')
sys.dont_write_bytecode = True            # nichts in werkzeuge/s08 hinterlassen
sys.path.insert(0, os.path.join(WURZEL, 'werkzeuge', 's08'))
from befehle import NUR_MIT_SEITEN, dekodiere  # noqa: E402
from kern import Kern, uebersetze  # noqa: E402

FLASH = 0xC000
NIE = 1 << 62


def _takte():
    with open(os.path.join(WURZEL, 'firmware', 'original', 'test', 'hal', 'daten', 'takte_rm.tsv'), encoding='utf-8') as d:
        return {int(z.split()[0], 16): int(z.split()[1]) for z in d if not z.startswith('#')}


TAKTE = _takte()


class Glas:
    """OLED am Bus: 'ssd' (128 Spalten) oder 'sh' (132 Spalten, das Glas zeigt 2..129)"""
    ZWEI = {'ssd': {0x81, 0x8D, 0x20, 0xA8, 0xD3, 0xD5, 0xD9, 0xDA, 0xDB}, 'sh': {0x81, 0xAD, 0xA8, 0xD3, 0xD5, 0xD9, 0xDA, 0xDB}}
    EINS = {'ssd': {0xA1, 0xC8, 0xA4, 0xA6, 0x2E, 0x40}, 'sh': {0xA1, 0xC8, 0xA4, 0xA6, 0x40}}

    def __init__(self, art='ssd', adresse=0x3C):
        self.art, self.adresse, self.da = art, adresse, True
        self.haelt_sda = 0                # so viele Takte von Hand braucht es noch, bis es SDA loslässt
        self.strom_an()

    def strom_an(self):
        self.spalten = 128 if self.art == 'ssd' else 132
        self.ram = [bytearray(b'\x5a' * self.spalten) for _ in range(8)]
        self.an, self.pumpe, self.kontrast, self.wartet = False, self.art == 'sh', 0x80, None
        self.seite = self.spalte = 0
        self.unbekannt, self.werte, self.gewaehlt, self.steuer, self.gesamt = [], {}, False, None, 0

    def start(self):
        self.gewaehlt, self.steuer, self.erstes = False, None, True

    def byte(self, b):
        """Rückgabe: bestätigt?"""
        if not self.da:
            return False
        if self.erstes:
            self.erstes = False
            self.gewaehlt = b == self.adresse << 1
            return self.gewaehlt
        if not self.gewaehlt:
            return False
        self.gesamt += 1
        if self.steuer is None:
            self.steuer = b
            if b not in (0x00, 0x40):
                self.unbekannt.append(b)
        elif self.steuer == 0x40:
            self.ram[self.seite][self.spalte] = b
            self.spalte = (self.spalte + 1) % self.spalten
        elif self.wartet is not None:
            self.werte[self.wartet] = b
            if self.wartet == 0x81:
                self.kontrast = b
            if self.wartet in (0x8D, 0xAD):
                self.pumpe = b == (0x14 if self.art == 'ssd' else 0x8B)
            self.wartet = None
        elif b < 0x10:
            self.spalte = self.spalte & 0xF0 | b
        elif b < 0x20:
            self.spalte = (self.spalte & 0x0F | (b & 15) << 4) % self.spalten
        elif 0xB0 <= b < 0xB8:
            self.seite = b & 7
        elif b in (0xAE, 0xAF):
            self.an = b == 0xAF
        elif b in self.ZWEI[self.art]:
            self.wartet = b
        elif b not in self.EINS[self.art]:
            self.unbekannt.append(b)
        return True

    def bild(self):
        """8 x 128 Byte, wie das Auge sie sieht; dunkel, wenn aus oder ohne Pumpe"""
        if not (self.an and self.pumpe):
            return bytes(1024)
        v = 0 if self.art == 'ssd' else 2
        return b''.join(bytes(z[v:v + 128]) for z in self.ram)


class _Flash:
    def __init__(self, roh):
        self.roh = roh

    def lies(self, a):
        a &= 0xFFFF
        return self.roh[a - FLASH] if a >= FLASH else None


class _Ram:
    def __init__(self, ram):
        self.ram = ram

    def lies(self, a):
        return self.ram[a & 0xFFFF]


class Platine(Kern):
    LESEN = {0x18, 0x3000, 0x3026, 0x3039, 0x303C, 0x3073, 0x308C, 0x308F}
    SCHREIBEN = {0x00, 0x02, 0x3020, 0x3022, 0x3026, 0x3028, 0x302A, 0x302B, 0x3040, 0x30B2, 0x18, 0x19, 0x1B, 0x3004, 0x3030, 0x3031, 0x3032, 0x3033, 0x3034, 0x3035, 0x3039, 0x3041, 0x3070, 0x3071, 0x3072,
                 0x3073, 0x3074, 0x3088, 0x3089, 0x308A, 0x308B, 0x308D, 0x308E, 0x30B0, 0x30BA, 0x30F2}

    def __init__(self, abbild, karte, glas, dco=1.0):
        super().__init__(_Flash(bytearray(abbild)))
        self.glas, self.dco = glas, dco
        self.leer_pc = {karte['_st_leerlauf'], karte['_empfange']}
        self.t, self.us0, self.t0 = 0, 0.0, 0
        self.verstoesse, self.resets = [], []
        self.rx = []                      # (us, Byte), aufsteigend
        self.verloren = self.empfangen = 0
        self.verloren_bei = []            # wo das Programm dabei gerade war
        self.haken = {}
        self.min_sp, self.max_wd = 0xFFFF, 0.0
        self.befehle = {}
        self.flanken = []                 # (us, zieht der Chip die Ader nach unten?)
        self.nvm_zahl, self.nvm_bis = 0, 0
        self.strom_weg = False
        self.strom_weg_bei = None         # beim wievielten Flash-Befehl der Strom ausfällt
        self.f = 8.0
        self.einschalten()

    def einschalten(self):
        self.ram[0x40:0x840] = bytes((i * 73 + 41 + self.nvm_zahl) & 255 for i in range(0x800))
        self.glas.strom_an()
        self.reset(None)

    def us(self):
        return self.us0 + (self.t - self.t0) / self.f

    def takt(self, f):
        self.us0, self.t0, self.f = self.us(), self.t, f

    def verstoss(self, text):
        self.verstoesse.append('%.0f us, PC %04X: %s' % (self.us(), self.pc, text))

    def reset(self, grund):
        if grund:
            self.resets.append((self.us(), grund))
        self.i, self.h, self.sp = 1, 0, 0xFF
        self.pc = self.ab.lies(0xFFFE) << 8 | self.ab.lies(0xFFFF)
        self.takt(8.0 * self.dco)
        self.einmal = set()
        self.reg = {0x3072: 0, 0x3073: 0x80, 0x30B0: 0, 0x3039: 0x20, 0x3028: 0xFF}
        self.srs = {None: 0x82, 'Befehl': 0x10}.get(grund, 0x20)
        self.neu_ab = self.us()
        self.fccob, self.nvm_fehler, self.nvm_bis = [[0, 0] for _ in range(6)], 0, 0
        self.zieht(False)
        self.wd_an, self.wd_frist, self.wd_ab, self.wd_folge = 0x80, 4, self.us(), None
        self.wd_bis = self.t + 128
        self.sbr = 4
        self.re = False
        self.rdrf = self.oder = self.s1_gelesen = False
        self.d = 0
        self.mt_an, self.mt_ab, self.mt_tof, self.mt_gelesen, self.mt_n = False, 0, False, False, NIE
        self.ii_ende, self.ii_belegt, self.ii_flag, self.ii_nack, self.ii_verloren, self.ii_frei = NIE, False, False, False, False, NIE
        self.glas.start()

    # ------------------------------------------------------------ Leitung vom ESP
    def sende(self, daten, ab_ms=0.0, baud=9600.0):
        """Fällt aus, was der Sender nicht im Fenster des Empfängers sendet: mehr als 4 % daneben kommt als Unsinn an (RM S. 404 f.)"""
        us = max(self.us() + ab_ms * 1000, self.rx[-1][0] if self.rx else 0)
        for b in daten:
            us += 10e6 / baud
            self.rx.append((us, b, baud))

    def zieht(self, unten):
        if unten != (self.flanken[-1][1] if self.flanken else False):
            self.flanken.append((self.us(), unten))
            if unten and self.rx and self.rx[0][0] - 10e6 / self.rx[0][2] < self.us():
                self.verstoss('Chip antwortet, während der ESP sendet')

    def antworten(self):
        """Was der ESP bei genau 9600 Baud hört: (us am Ende, Byte). Verbraucht die Flanken; das letzte Zeichen muss schon fertig sein"""
        aus, bit, fl = [], 1e6 / 9600, self.flanken

        def pegel(us):
            w = False
            for t, u in fl:
                if t > us:
                    break
                w = u
            return not w
        while True:
            i = next((i for i, (t, u) in enumerate(fl) if u), None)
            if i is None or fl[i][0] + 9.6 * bit > self.us():
                self.flanken = fl if i is None else fl[i:]
                return aus
            t = fl[i][0]
            bits = [pegel(t + (n + 0.5) * bit) for n in range(10)]
            aus.append((t + 9.5 * bit, sum(b << n for n, b in enumerate(bits[1:9])) if not bits[0] and bits[9] else None))
            fl = [x for x in fl if x[0] > t + 9.5 * bit]

    # ------------------------------------------------------------ Flash (RM S. 73 ff.)
    def nvm(self):
        self.nvm_zahl += 1
        op, adr = self.fccob[0][0], self.fccob[1][0] << 8 | self.fccob[1][1]
        if self.pc >= FLASH:
            self.verstoss('Flash-Befehl aus dem Flash gestartet')
        if self.reg.get(0x3020) != 0x4F or abs(self.f - 16) > 0.7:
            self.verstoss('Flash-Takt')
        if self.fccob[0][1] or op not in (0x06, 0x0A) or adr < FLASH or adr & (511 if op == 0x0A else 7):
            self.nvm_fehler = 0x20
            self.verstoss('Flash-Befehl 0x%02X nach 0x%04X' % (op, adr))
            return
        if adr >= 0xF800:
            self.nvm_fehler = 0x10 if self.reg[0x3028] == 0xC0 else 0
            self.verstoss('Angriff auf den Lader')
            return
        o, roh = adr - FLASH, self.ab.roh
        bricht = self.nvm_zahl == self.strom_weg_bei
        if op == 0x0A:
            roh[o:o + 512] = bytes((i * 37) & 255 | 0x11 for i in range(512)) if bricht else b'\xff' * 512
            self.nvm_bis = self.t + int(20000 * self.f)
        else:
            neu = bytes(b for w in self.fccob[2:6] for b in w)
            if roh[o:o + 8] != b'\xff' * 8:
                self.verstoss('0x%04X ist nicht leer' % adr)
            roh[o:o + 8] = bytes(b | 0x5A for b in neu) if bricht else neu
            self.nvm_bis = self.t + int(150 * self.f)
        self.befehle = {}
        if bricht:
            self.strom_weg = True

    # ------------------------------------------------------------ Zeit
    def naechstes(self):
        """Zeitpunkt des nächsten Ereignisses in Bustakten"""
        n = min(self.mt_n, self.ii_ende, self.ii_frei)
        if self.rx:
            n = min(n, self.t0 + int((self.rx[0][0] - self.us0) * self.f) + 1)
        return min(n, self.t0 + int((self.wd_ab + self.wd_frist * 1000.0 - self.us0) * self.f) + 1)

    def ereignisse(self):
        us = self.us() + 1e-6            # naechstes() rundet: Ohne den Zuschlag kann ein Ereignis ewig „gleich“ fällig sein
        while self.rx and self.rx[0][0] <= us:
            _, b, baud = self.rx.pop(0)
            if not self.re:
                continue
            ist = self.f * 1e6 / (16 * self.sbr)
            if abs(ist - baud) / baud > 0.039:
                b ^= 0x55
            if self.rdrf:
                self.oder = True
                self.verloren += 1
                self.verloren_bei.append(self.pc)
            else:
                self.d, self.rdrf = b, True
                self.empfangen += 1
        while self.t >= self.mt_n:
            self.mt_tof = True
            self.mt_n += self.mt_dauer
        if self.t >= self.ii_ende:
            self.ii_ende, self.ii_flag = NIE, True
            if self.glas.haelt_sda and self.glas.da:
                self.ii_verloren, self.reg[0x3072] = True, self.reg[0x3072] & ~0x20
            else:
                self.ii_nack = not self.glas.byte(self.ii_byte)
        if self.t >= self.ii_frei:
            self.ii_frei, self.ii_belegt = NIE, False
        if us - self.wd_ab > self.wd_frist * 1000.0:
            self.reset('Watchdog')

    # ------------------------------------------------------------ Speicher und Register
    def lese(self, a):
        a &= 0xFFFF
        if a >= FLASH:
            if self.t < self.nvm_bis:
                self.verstoss('liest den Flash während eines Flash-Befehls')
            return self.ab.lies(a)
        if 0x40 <= a < 0x840:
            return self.ram[a]
        if a not in self.LESEN:
            self.verstoss('liest 0x%04X' % a)
            return 0
        if a == 0x3000:
            return self.srs
        if a == 0x3039:
            return self.reg[a]
        if a == 0x3026:
            return (self.t >= self.nvm_bis) << 7 | self.nvm_fehler
        if a == 0x18:
            self.mt_gelesen = self.mt_tof
            return self.mt_tof << 7 | (not self.mt_an) << 4
        if a == 0x303C:
            return 0x50 if self.us() - self.us0_reset() > 1000 else 0x10
        if a == 0x3073:
            fertig = self.ii_ende == NIE
            return fertig << 7 | self.ii_belegt << 5 | self.ii_verloren << 4 | self.ii_flag << 1 | self.ii_nack
        if a == 0x308C:
            self.s1_gelesen = True
            return 0xC0 | self.rdrf << 5 | self.oder << 3
        if self.s1_gelesen:
            self.rdrf = self.oder = self.s1_gelesen = False
        return self.d

    def us0_reset(self):
        return self.neu_ab

    def schreibe(self, a, w):
        a &= 0xFFFF
        if 0x40 <= a < 0x840:
            self.ram[a] = w
            return
        if a not in self.SCHREIBEN:
            self.verstoss('schreibt 0x%02X nach 0x%04X' % (w, a))
            return
        if a in (0x3004, 0x3040, 0x3041):
            if a in self.einmal:
                self.verstoss('zweiter Schreibzugriff auf 0x%04X' % a)
            self.einmal.add(a)
        if a in (0x3030, 0x3031, 0x3034, 0x3035):
            if self.t > self.wd_bis or a in self.einmal:
                self.verstoss('Watchdog zu spät oder zweimal eingestellt')
            self.einmal.add(a)
        alt = self.reg.get(a, 0)
        self.reg[a] = w
        if a in (0x3032, 0x3033):
            self.wdog(a, w)
        elif a in (0x3034, 0x3035):
            self.wd_frist = self.reg.get(0x3034, 0) << 8 | self.reg.get(0x3035, 4)
        elif a == 0x3030 and w != 0x80 or a == 0x3031 and w != 1 or a == 0x3004 and w != 0x0C:
            self.verstoss('unerwarteter Wert 0x%02X in 0x%04X' % (w, a))
        elif a == 0x3039:
            self.takt(16.0 * self.dco / (1 << (w >> 5)))
        elif a == 0x18:
            self.mtim(w)
        elif a in (0x3088, 0x3089):
            self.sbr = (self.reg.get(0x3088, 0) & 31) << 8 | self.reg.get(0x3089, 4)
        elif a == 0x308B:
            self.re = bool(w & 4)
            if w not in (0, 4):
                self.verstoss('SCI1_C2 = 0x%02X, erlaubt ist nur der Empfänger' % w)
        elif a == 0x02 and w or a == 0x30B2 and w & ~0x40:
            self.verstoss('Port C: 0x%02X nach 0x%04X' % (w, a))
        elif a == 0x30B2:
            if w and self.re:
                self.verstoss('Antwort bei eingeschaltetem Empfänger')
            self.zieht(bool(w))
        elif a in (0x302A, 0x302B):
            self.fccob[self.reg.get(0x3022, 0)][a - 0x302A] = w
        elif a == 0x3026:
            if w & 0x30:
                self.nvm_fehler &= ~w
            if w & 0x80:
                self.nvm()
        elif a == 0x00 and w:
            self.verstoss('PTA auf high')
        elif a == 0x30B0:
            self.hand(alt, w)
        elif a == 0x3072:
            self.iic_c1(alt, w)
        elif a == 0x3073:
            if w & 2:
                self.ii_flag = False
            if w & 0x10:
                self.ii_verloren = False
        elif a == 0x3074:
            self.iic_d(w)

    def wdog(self, a, w):
        if self.wd_folge is None or self.t - self.wd_folge[1] > 16:
            self.wd_folge = ([], self.t)
        self.wd_folge[0].append((a, w))
        soll = [(0x3032, 0xA6), (0x3033, 0x02), (0x3032, 0xB4), (0x3033, 0x80)]
        n = len(self.wd_folge[0])
        if self.wd_folge[0] != soll[:n]:
            self.reset('Watchdog, falsche Folge')
        elif n == 4:
            self.max_wd = max(self.max_wd, self.us() - self.wd_ab)
            self.wd_ab, self.wd_folge = self.us(), None

    def mtim(self, w):
        if self.mt_gelesen and not w & 0x80:
            self.mt_tof = self.mt_gelesen = False
        self.mt_dauer = (self.reg.get(0x1B, 0) + 1) << (self.reg.get(0x19, 0) & 15)
        if w & 0x20 or not self.mt_an:
            self.mt_n = self.t + self.mt_dauer
        self.mt_an = not w & 0x10

    def hand(self, alt, w):
        if w & ~0x0C:
            self.verstoss('PTAOE = 0x%02X' % w)
        if w and self.reg[0x3072] & 0x80:
            self.verstoss('Pins von Hand, während das I²C-Modul läuft')
        if alt & 8 and not w & 8 and self.glas.haelt_sda:
            self.glas.haelt_sda -= 1

    def iic_c1(self, alt, w):
        if w & 0x20 and not alt & 0x20:
            if self.ii_belegt:
                self.verstoss('START, während der Bus noch belegt ist')
            self.ii_belegt = True
            self.glas.start()
        if alt & 0x20 and not w & 0x20:
            if self.ii_ende != NIE:
                self.verstoss('STOP mitten im Byte')
            self.ii_frei = self.t + 160
        if not w & 0x80:
            self.ii_belegt, self.ii_ende, self.ii_frei = False, NIE, NIE

    def iic_d(self, w):
        if self.reg[0x3072] & 0xB0 != 0xB0 or self.ii_ende != NIE or self.ii_flag:
            self.verstoss('IIC_D geschrieben, C1 0x%02X' % self.reg[0x3072])
            return
        if self.reg.get(0x3071) != 0x1D:
            self.verstoss('I²C-Takt nicht 100 kHz')
        self.ii_byte, self.ii_ende = w, self.t + 9 * 160 + 80

    # ------------------------------------------------------------ Lauf
    def befehl(self, pc):
        im_ram = 0x40 <= pc < 0x838
        f = dekodiere(self.ab.lies, pc) if pc >= FLASH else dekodiere(_Ram(self.ram).lies, pc) if im_ram else None
        if f is None or f.code in NUR_MIT_SEITEN or f.name in ('STOP', 'BGND', 'WAIT', 'SWI'):
            def falsch(k):
                k.verstoss('ungültiger Befehl')
                k.reset('Befehl')
            e = falsch, pc, 1
        else:
            e = uebersetze(f), f.ende & 0xFFFF, TAKTE[f.code]
        if not im_ram:
            self.befehle[pc] = e
        return e

    def laufe(self, ms):
        ziel = self.us() + ms * 1000.0
        haken, leer = self.haken, self.leer_pc
        while self.us() < ziel:
            befehle = self.befehle            # nach jedem Flash-Befehl ein neuer Vorrat
            naechstes = self.naechstes()
            while self.t < naechstes:
                pc = self.pc
                if pc in leer and not self.rdrf and not self.mt_tof:
                    # Nichts zu tun bis zum nächsten Ereignis: vorspringen, sonst rechnet der Nachbau Minuten im Leerlauf
                    self.t = min(naechstes, self.t0 + int((ziel - self.us0) * self.f) + 1)
                    if self.t < naechstes:
                        return self
                    break
                if pc in haken:
                    haken[pc](self)
                    pc = self.pc
                e = befehle.get(pc) or self.befehl(pc)
                self.pc = e[1]
                e[0](self)
                self.t += e[2]
                if befehle is not self.befehle:
                    break
                if 0x100 < self.sp < self.min_sp:
                    self.min_sp = self.sp
                if pc >= 0xC000 and e[2] >= 4:
                    naechstes = min(naechstes, self.mt_n, self.ii_ende, self.ii_frei)
            self.ereignisse()
            if self.strom_weg:
                self.strom_weg, self.strom_weg_bei = False, None
                self.einschalten()
        return self
