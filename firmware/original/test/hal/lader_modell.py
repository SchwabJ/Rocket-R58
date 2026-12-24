#!/usr/bin/env python3
"""Der echte Lader im Chipmodell, für seine Tests und für alle, die gegen ihn prüfen wollen (ESP, Gesamttest).

Als Modul: Lader(...) mit sende(), laufe(), strom_aus_ein(), einstieg().
Als Programm: eine Zeile herein, eine Zeile heraus, virtuelle Zeit. Fehler beginnen mit „!“.
  L <ms> [hex]     Bytes ab jetzt auf die Leitung zum Chip legen und <ms> laufen lassen (Kommazahl erlaubt)
                   -> <Zeit in ms> <alle Bytes, die der Chip inzwischen sendete, hex oder ->
  B <baud>         Baudrate der Gegenstelle, in beide Richtungen; passt sie nicht zum Chip, kommen Bytes verfälscht an  -> ok
  T <prozent>      Takt des Chips verstimmen                                                                             -> ok
  P [bleibt]       Strom aus und wieder ein, auch mitten in Löschen und Schreiben. bleibt = RAM behält seinen Inhalt      -> ok
  E                das laufende Programm hat BOOTLOADER bekommen: Merker setzen, Neustart über den Watchdog               -> ok
  H                das laufende Programm hängt: Neustart über den Watchdog                                               -> ok
  Z                -> lader|programm <Zustand 0..2> <Version> <CRC-32 im Kopf hex> <Zahl der Neustarts> <Zahl der Regelverstöße>
  N <art>          Flash-Fehler: mgstat, klebt (Löschen), kippt (Schreiben), - (keiner)                                  -> ok
  F <datei>        Programm (0x8000.., höchstens 30 KB) vor dem nächsten P in den Flash legen, - = leer                   -> ok
  D <datei>        Flash 0x8000..0xF7FF in eine Datei schreiben                                                           -> ok
  V                -> Regelverstöße, durch | getrennt, oder -
Von selbst (op 0) trägt ergebnis den Grund des Stehenbleibens: 0 verlangt oder Startfenster, 1 kein gültiges Programm, 2 zehn Störungen.
Läuft das Programm, antwortet niemand: Hier ist nur der Lader echt, das Programm bedient bloß den Watchdog.
Anfang: gültiges Programm mit Version 100, Strom gerade eingeschaltet. Schalter: leer = ohne Programm.
"""
import os
import random
import re
import sys
import zlib

HIER = os.path.dirname(os.path.abspath(__file__))
R = os.path.normpath(os.path.join(HIER, '..', '..'))
sys.dont_write_bytecode = True
sys.path[:0] = [os.path.join(R, 'lader'), HIER]
import bauen  # noqa: E402
import modell  # noqa: E402

ANFANG, LADER, LAENGE = 0x8000, 0xF800, 0x7800
KOPF_START, KOPF_CODE = 12, 40                  # hal_konst.h HAL_K_START, HAL_K_CODE
TRIMM = (0x57, 1)
RR_LADER, RR_LADER_ANTWORT = 0x10, 0x90
INFO, BEGINN, SCHREIBEN, ABSCHLUSS, START, LESEN = range(1, 7)
OK, ABGELEHNT, UNBEKANNT, FALSCHER_ZUSTAND, GRENZE, FLASH = 0, 1, 2, 3, 4, 8
LEER, EMPFANG, GUELTIG = range(3)


def register():
    aus = {}
    for n, muster in ((os.path.join(R, 'hal', 'hal_reg.h'), r'^#define (\w+) (0x[0-9A-F]{4})$'),
                      (os.path.join(R, 'lader', 'lader_reg.inc'), r'^(\w+) = (0x[0-9A-F]{4})$')):
        with open(n, encoding='utf-8') as d:
            aus.update((k, int(a, 16)) for k, a in re.findall(muster, d.read(), re.M))
    aus.update(('SYS_UUID%d' % i, 0x30F7 + i) for i in range(1, 9))
    return aus


ERLAUBT = {a for a in register().values() if a < 0x8000}


# ---------------------------------------------------------------- Rahmen (rr_protokoll.h)
def crc16(d):
    c = 0xFFFF
    for b in d:
        c = (c << 8 & 0xFF00) ^ modell._CRC[c >> 8 ^ b]
    return c


def cobs(d):
    aus, stueck = bytearray(), bytearray()
    for b in d:
        if b:
            stueck.append(b)
        else:
            aus.append(len(stueck) + 1)
            aus += stueck
            stueck = bytearray()
    return bytes(aus + bytes([len(stueck) + 1]) + stueck)


def rahmen(folge, nutz, typ=RR_LADER, version=1):
    d = bytes([version, typ, folge]) + bytes(nutz)
    return cobs(d + crc16(d).to_bytes(2, 'little')) + b'\0'


def entpacke(roh):
    """Alle gültigen Rahmen aus einem Bytestrom: (Typ, Folge, Nutzdaten), dazu die Zahl der ungültigen."""
    gut, schlecht = [], 0
    for z in bytes(roh).split(b'\0')[:-1]:
        d, i = bytearray(), 0
        while i < len(z):
            d += z[i + 1:i + z[i]] + b'\0'
            i += z[i]
        d = bytes(d[:-1])
        if not z:
            continue
        if i == len(z) and len(d) >= 5 and d[0] == 1 and crc16(d[:-2]) == int.from_bytes(d[-2:], 'little'):
            gut.append((d[1], d[2], d[3:-2]))
        else:
            schlecht += 1
    return gut, schlecht


class Antwort:
    """rr_lader_antwort_t"""

    def __init__(self, folge, n):
        w = lambda a, b: int.from_bytes(n[a:b], 'little')                       # noqa: E731
        self.folge, self.op, self.ergebnis, self.zustand, self.lader, self.srs = (folge,) + tuple(n[:5])
        self.anfang, self.ende, self.naechste, self.version, self.crc = w(5, 7), w(7, 9), w(9, 11), w(11, 13), w(13, 17)
        self.uuid, self.daten = n[17:25], n[25:]

    def __repr__(self):
        return 'op %d folge %d ergebnis %d zustand %d naechste %04X version %d crc %08X +%d' % (
            self.op, self.folge, self.ergebnis, self.zustand, self.naechste, self.version, self.crc, len(self.daten))


def antworten(roh):
    return [Antwort(f, n) for t, f, n in entpacke(roh)[0] if t == RR_LADER_ANTWORT and len(n) >= 25]


# ---------------------------------------------------------------- Programme
SCHLEIFE = bytes.fromhex('45A602' '963032' '45B480' '963032' '20F2')            # Watchdog bedienen, für immer


def kopf_crc(ab):
    ab = bytearray(ab)
    ab[4:8] = zlib.crc32(ab[8:]).to_bytes(4, 'big')
    return bytes(ab)


def programm(version=100, laenge=LAENGE, samen=0, code=SCHLEIFE, start=None):
    """Ein gültiges Programm mit Kopf wie von abbild.py: big endian, Rest zufällig und mit einigen leeren Stellen."""
    z = random.Random(version * 1000 + samen)
    ab = bytearray(z.randrange(256) for _ in range(laenge))
    for a in range(0x100, laenge - 0x100, 0x700):
        ab[a:a + 0x90] = b'\xff' * 0x90
    ab[:4] = b'R58H'
    ab[8:10], ab[10:12] = laenge.to_bytes(2, 'big'), version.to_bytes(2, 'big')
    ab[12:14], ab[14:16] = (start or ANFANG + KOPF_CODE).to_bytes(2, 'big'), b'\0\1'
    ab[16:KOPF_CODE] = b'\xcc\x80\x28' * 8
    ab[KOPF_CODE:KOPF_CODE + len(code)] = code
    return kopf_crc(ab[:laenge])


# ---------------------------------------------------------------- Lader
_gebaut = {}


class Lader:
    """Chip mit dem echten Lader. Erreicht er das Programm, hält das Modell dessen Zustand fest (uebergaben) und lässt nur noch Zeit vergehen."""

    def __init__(self, prog=None, *, gegenprobe=None, fenster=None, abkuerzen=True, ursache=True, laeuft_weiter=True, **k):
        if gegenprobe not in _gebaut:
            _gebaut[gegenprobe] = bauen.baue(gegenprobe)
        lader, self.sym = _gebaut[gegenprobe]
        flash = bytearray(b'\xff' * LAENGE + lader)
        if fenster is not None:                                 # ms statt LADER_FENSTER, für schnelle Läufe
            i = self.sym['fenster_wert'] - ANFANG
            if flash[i:i + 3] != b'\x45' + self.sym['LADER_FENSTER'].to_bytes(2, 'big'):
                raise ValueError('Befehl mit LADER_FENSTER nicht gefunden')
            flash[i + 1:i + 3] = fenster.to_bytes(2, 'big')
        flash[0xFFAC - ANFANG:0xFFAE - ANFANG] = bytes(k.get('trimm', TRIMM))
        if prog:
            flash[:len(prog)] = prog
        self.baud, self.ursache, self.laeuft_weiter = 115200.0, ursache, laeuft_weiter
        self.uebergaben, self.gelesen, self.im_programm = [], 0, False
        k.setdefault('lpo_hz', 1250.0)                          # der kürzeste Watchdog, DS Tab. 7
        self.c = c = modell.Chip(flash, ERLAUBT, flash_befehle=True, **k)
        self.haken_programm()
        if abkuerzen:
            s, l = self.sym, lader
            suche = lambda muster, ab: LADER + l.index(bytes.fromhex(muster), s[ab] - LADER)         # noqa: E731
            c.hake(suche('F6C73063AF01', 'crc_baustein'), lambda k: k.crc32_stueck(s['bis'], 21))
            c.hake(suche('F6B8', 'crc_hand'), lambda k: k.crc32_hand_stueck(s['crc'], s['bis'], 8 * 30 + 27, 32))
            c.hake(s['ram_code'] + 5, lambda k: k.warte_flash(s['warten']))
            c.hake(s['haupt'], lambda k: k.lader_wartet())

    # Das Programm, wo immer es anfängt
    def haken_programm(self):
        c = self.c
        for a in {int.from_bytes(c.flash[KOPF_START:KOPF_START + 2], 'big')} - {0xFFFF}:
            if ANFANG <= a < LADER:
                c.hake(a, self._programm)

    def _programm(self, c):
        self.uebergaben.append((c.us(), c.srs, bytes(c.ram)))
        self.im_programm = True
        if self.ursache:                                        # hal_ursache(): erster Schritt des echten Programms
            self._ursache()
        if self.laeuft_weiter:
            c.halt = True

    def _ursache(self):
        r, srs = self.c.ram, self.c.srs & 0xFE
        g = r[0x1030] if not srs & 0x80 and r[0x1030] ^ r[0x1031] == 0xFF else 0
        r[0x1030] = r[0x1031] = 0
        r[0x1034] = srs
        if srs & 0x82 and r[0x103F] != 1:
            r[0x1032] = r[0x1033] = 0
        elif srs == 0x20 and g in (1, 15):
            r[0x1032] -= r[0x1032] > 0
        elif not srs & 2 and srs != 0x40 and not g:
            r[0x1032] = min(255, r[0x1032] + 1)
        r[0x103F] = 1

    def laufe(self, ms):
        c, ziel = self.c, self.c.us() + ms * 1000.0
        while c.us() < ziel - 1e-3:
            if self.im_programm and self.laeuft_weiter:         # nur Zeit
                c.t += int((ziel - c.us()) * c.f) + 1
                c.wd_start = c.us()
                c.esp.rx = [z for z in c.esp.rx if z[0] > c.us()]
                c._plane()
                break
            c.laufe((ziel - c.us()) / 1000.0)
        return self

    def zuruecksetzen(self, srs):
        self.im_programm = False
        self.haken_programm()
        self.c.reset(srs)

    def strom_aus_ein(self, ram_bleibt=False):
        self.im_programm = False
        self.c.esp.rx.clear()
        self.c.netz_aus_ein(ram_bleibt)
        self.haken_programm()

    def merke(self, grund):
        r = self.c.ram                                          # hal_sicher()
        r[0x1030], r[0x1031], r[0x1033], r[0x1032] = grund, grund ^ 0xFF, grund, min(255, r[0x1032] + 1)

    def einstieg(self):
        """hal_sicher(HAL_G_LADER) und der Watchdog danach"""
        self.merke(15)
        self.zuruecksetzen(modell.WDOG)

    # Leitung
    def sende(self, daten, ab_us=0.0):
        self.c.sende(daten, ab_us, self.baud)

    def neu(self):
        """Bytes vom Chip seit dem letzten Aufruf, so wie die Gegenstelle sie sieht."""
        g = self.c.esp.gesendet
        teil, self.gelesen = g[self.gelesen:], len(g)
        if teil and abs(self.c.baud() / self.baud - 1) > 0.04:
            return bytes(b ^ 0x80 for _, b in teil)
        return bytes(b for _, b in teil)

    def frage(self, folge, nutz, ms=60.0):
        """Ein Befehl und die Antwort darauf oder None. Wartet höchstens ms (virtuell)."""
        self.neu()
        self.sende(rahmen(folge, nutz))
        ziel, roh = self.c.us() + ms * 1000, b''
        while self.c.us() < ziel:
            self.laufe(min(5.0, (ziel - self.c.us()) / 1000 + 0.001))
            roh += self.neu()
            for a in antworten(roh):
                if a.folge == folge and a.op == nutz[0]:
                    return a
        return None

    @property
    def zustand(self):
        return self.c.ram[self.sym['zustand']]

    def im_lader(self):
        return not self.im_programm


def beginn(prog, **anders):
    w = dict(anfang=ANFANG, laenge=int.from_bytes(prog[8:10], 'big'), crc=int.from_bytes(prog[4:8], 'big'), version=int.from_bytes(prog[10:12], 'big'))
    w.update(anders)
    return bytes([BEGINN]) + w['anfang'].to_bytes(2, 'little') + w['laenge'].to_bytes(2, 'little') + w['crc'].to_bytes(4, 'little') \
        + w['version'].to_bytes(2, 'little')


def block(prog, adr):
    d = prog[adr - ANFANG:adr - ANFANG + 128]
    return bytes([SCHREIBEN]) + adr.to_bytes(2, 'little') + d + b'\xff' * (128 - len(d))


def main():
    m = Lader(None if 'leer' in sys.argv[1:] else programm())
    c, resets = m.c, 0
    for z in sys.stdin:
        t = z.split()
        if not t:
            continue
        try:
            aus = 'ok'
            if t[0] == 'L':
                if len(t) > 2:
                    m.sende(bytes.fromhex(t[2]))
                m.laufe(float(t[1]))
                aus = '%.3f %s' % (c.us() / 1000, m.neu().hex() or '-')
            elif t[0] == 'B':
                m.baud = float(t[1])
            elif t[0] == 'T':
                c.fehltakt = float(t[1]) / 100
                c._neuer_takt(c._bus())
            elif t[0] == 'P':
                m.strom_aus_ein(t[1:] == ['bleibt'])
                resets += 1
            elif t[0] == 'E':
                m.einstieg()
            elif t[0] == 'H':
                m.zuruecksetzen(modell.WDOG)
            elif t[0] == 'Z':
                aus = '%s %d %d %s %d %d' % ('programm' if m.im_programm else 'lader', m.zustand, c.flash[10] << 8 | c.flash[11], c.flash[4:8].hex(),
                                             resets + len(c.resets), len(c.verstoesse))
            elif t[0] == 'N':
                c.nvm_fehler = None if t[1] == '-' else t[1]
            elif t[0] == 'F':
                neu = b''
                if t[1] != '-':
                    with open(t[1], 'rb') as d:
                        neu = d.read()
                if len(neu) > LAENGE:
                    raise ValueError('Datei länger als 0x7800')
                c.flash[:LAENGE] = neu + b'\xff' * (LAENGE - len(neu))
                c.speicher.clear()
            elif t[0] == 'D':
                with open(t[1], 'wb') as d:
                    d.write(c.flash[:LAENGE])
            elif t[0] == 'V':
                aus = ' | '.join(c.verstoesse) or '-'
            else:
                aus = '! unbekannt: ' + t[0]
        except (ValueError, IndexError, OSError) as e:
            aus = '! %s' % e
        print(aus, flush=True)


if __name__ == '__main__':
    main()
