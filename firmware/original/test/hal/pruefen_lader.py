#!/usr/bin/env python3
"""Tests des Laders (lader/lader.s) im Chipmodell. Aufruf: pruefen_lader.py [Name ...], Rückgabe 0 = alles grün.

Drei Teile, verteilt auf OR_PROZESSE Prozesse (sonst zwei), gleiche Bauart wie pruefen.py:
  1. Läufe: der fertig gebundene Lader ab dem Resetvektor, jeder Registerzugriff geprüft, Watchdog am schnellen Ende (1250 Hz).
  2. Gegenproben: derselbe Lauf mit einer ausgebauten Sicherung (GEGENPROBE_L_x) muss rot werden.
  3. Prüfungen ohne Lauf: Befehlscode des Flash, Registeradressen, Zahlen des Protokolls, Vektoren.
Kurze Programme (LANG_KURZ) kürzen nur das Schreiben. Gelöscht werden immer alle 60 Sektoren.
"""
import functools
import multiprocessing
import os
import random
import re
import sys
import time

HIER = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, HIER)
import lader_modell as lm  # noqa: E402
import modell  # noqa: E402
from lader_modell import (ABSCHLUSS, ANFANG, BEGINN, EMPFANG, GUELTIG, INFO, LADER, LAENGE, LEER, LESEN, SCHREIBEN, START, Lader, antworten,  # noqa: E402
                          beginn, block, kopf_crc, programm, rahmen)

K = modell._konstanten()
KURZ = 0x284                                    # fünf ganze Blöcke und ein angebrochener
M_GRUND, M_GRUND_N, M_ZAHL, M_LETZTER, M_SRS, M_SUMME, M_STUMM = 0x1030, 0x1031, 0x1032, 0x1033, 0x1034, 0x1035, 0x103F
WD_FRIST = 40 / 1.25                            # ms: 40 Takte des schnellsten LPO (DS Tab. 7)
bytes_ = lambda *a: bytes(a)                    # noqa: E731


class P:
    def __init__(self):
        self.fehler, self.masse = [], {}

    def __call__(self, gut, text):
        if not gut and len(self.fehler) < 12:
            self.fehler.append(text)
        return gut

    def sauber(self, m, wo=''):
        """Kein Regelverstoß, keine Last, EEPROM und Lader unberührt, Watchdog mit Abstand, nur erlaubte Flash-Befehle"""
        c = m.c
        self(not c.verstoesse, wo + 'Verstöße: %s' % c.verstoesse[:3])
        self(c.eeprom == bytearray(b'\xff' * 256), wo + 'EEPROM verändert')
        self(bytes(c.flash[LADER - ANFANG:]) == m.anfangs, wo + 'Lader verändert')
        for us, befehl, a, f in c.nvm_liste:
            if not self(befehl in (0x06, 0x0A) and ANFANG <= a < LADER and not f, wo + 'Flash-Befehl %02X an %04X, Fehler %02X' % (befehl, a, f)):
                break
        for us, pegel in c.pinlog:
            falsch = {k: v for k, v in pegel.items() if v != K['HAL_PT%s_SICHER' % 'ABCDEFGH'[k[0]]] >> k[1] & 1}
            if not self(not falsch, wo + 'Pins nicht sicher bei %.0f us: %s' % (us, falsch)):
                break
        self.masse['fuettern_ms'] = max(self.masse.get('fuettern_ms', 0), c.max_fuetter_abstand / 1000)
        self(c.max_fuetter_abstand / 1000 < WD_FRIST * 0.75, wo + 'Watchdog erst nach %.1f ms bedient' % (c.max_fuetter_abstand / 1000))
        self.masse['zeichen_takte'] = max(self.masse.get('zeichen_takte', 0), c.esp.max_warten if not c.esp.verloren else 0)


GP = None                                       # Gegenprobe, mit der dieser Prozess gerade baut


def neu(prog=None, fenster=50, **k):
    """fenster: ms nach dem Einschalten. Nur t_fenster prüft das echte (None), sonst dauerte jeder Lauf 5 s mehr"""
    m = Lader(prog, gegenprobe=GP, fenster=fenster, **k)
    m.anfangs = bytes(m.c.flash[LADER - ANFANG:])
    return m


def im_lader(prog=None, **k):
    """Lader, der stehen geblieben ist und sich gemeldet hat."""
    m = neu(prog, **k)
    m.laufe(150)
    if prog:
        m.einstieg()
        m.laufe(150)
    m.neu()
    return m


@functools.lru_cache(None)
def alt():
    return programm(100, KURZ)


@functools.lru_cache(None)
def frisch():
    return programm(101, KURZ)


ERWARTET = {BEGINN: 3000, ABSCHLUSS: 5000}


def frage(m, nutz, folge=1, ms=None):
    return m.frage(folge, nutz, ms or ERWARTET.get(nutz[0], 80))


def schritte(prog):
    yield beginn(prog)
    for a in range(ANFANG, ANFANG + len(prog), 128):
        yield block(prog, a)
    yield bytes_(ABSCHLUSS)
    yield bytes_(START)


def update(p, m, prog, wo=''):
    """Ganzer Ablauf, am Ende läuft das neue Programm."""
    for i, n in enumerate(schritte(prog)):
        a = frage(m, n, i & 0xFF)
        if not p(a is not None and a.ergebnis == 0, wo + 'Schritt %d (Befehl %d): %s' % (i, n[0], a)):
            return False
    m.laufe(400)
    return p(m.im_programm and bytes(m.c.flash[:len(prog)]) == prog, wo + 'nach START läuft das neue Programm nicht') \
        and p(m.uebergaben[-1][1] == modell.WDOG, wo + 'Neustart nicht über den Watchdog')


# ---------------------------------------------------------------- Start und Übergabe
def t_start():
    """Nach dem Reset binnen 128 Bustakten: Watchdog, SOPT1, alle Pins sicher, Status-LED und Lasten aus"""
    p = P()
    for srs in (modell.POR, modell.WDOG, modell.PIN, modell.LVD):
        m = neu(alt(), srs=srs)
        c = m.c
        c.ram[M_GRUND:M_STUMM + 1] = bytes(16)
        c.protokoll = True
        t0 = c.t
        c.laufe(0.0165 * 1)                     # 128 Takte beim ungetrimmten Bustakt von 8 MHz sind 16 us
        soll = {n for n in range(0x30B0, 0x30B8)} | {0x3034, 0x3035, 0x3031, 0x3030, 0x3004} | set(range(8))
        zeiten = {a: t - t0 for t, a, w in c.log}
        p(soll <= set(zeiten) and max(zeiten[a] for a in soll if a in zeiten) < 128, 'SRS %02X: zu spät oder nie: %s' % (
            srs, {hex(a): zeiten.get(a) for a in soll if zeiten.get(a, 999) >= 128}))
        p.masse['start_takte'] = max(p.masse.get('start_takte', 0), max(zeiten.get(a, 0) for a in soll))
        m.laufe(400)
        p(c.wd_fest and (c.wd['cs1'], c.wd['cs2'], c.wd['toval']) == (K['HAL_WDOG_CS1'], K['HAL_WDOG_CS2'], K['HAL_WDOG_FRIST']), 'Watchdog falsch eingestellt')
        for i in range(8):
            n = 'ABCDEFGH'[i]
            p(c.oe[i] == K['HAL_PT%s_AUS' % n] and c.port[i] == K['HAL_PT%s_SICHER' % n], 'Port %s: %02X %02X' % (n, c.oe[i], c.port[i]))
        p(m.im_programm, 'SRS %02X: Programm nicht erreicht' % srs)
        p.sauber(m)
    return p


def _zustand(c):
    """Alles, was das Programm vorfindet, außer Zeit, RAM und SRS"""
    return {'pins': (bytes(c.port), bytes(c.oe), bytes(c.ie)), 'pull': [c.reg.get(a, 0) for a in range(0x30F0, 0x30F8)], 'sopt1': c.reg.get(0x3004),
            'wd': (c.wd['cs1'], c.wd['cs2'], c.wd['toval'], c.wd_fest), 'ics': (c.c1, c.c2, c.c3, c.c4, c._lock()), 'einmal': set(c.einmal),
            'spmsc': (c.spmsc1, c.spmsc2), 'nvm': (c.nv['clk'], c.nv['prot'], c.nv['eeprot'], c.nv['stat']),
            'sci': [(s.r, s.s1 & 0xBF, s.puffer) for s in c.scis], 'mtim': (c.mt_sc & 0x50, c.mt_clk, c.mt_mod, c.mt_tof),
            'crc': (c.crc_ctrl, c.crc_poly), 'i': c.i, 'takt': c.reg.get(0x300E, 0x7E), 'adc': c.ad, 'ftm': c.ftm}


def t_uebergabe():
    """Das Programm findet bei jedem Weg denselben Zustand vor, und zwar genau den des Vorspanns; Merker und SRS stehen"""
    p = P()
    v = modell.Chip(neu(alt()).c.flash, lm.ERLAUBT, vorspann=ANFANG + 40)
    soll = _zustand(v)
    for name, srs, vorher in (('Netz-Ein', modell.POR, None), ('Netz-Ein mit Störzeichen', modell.POR, b'\x55\0\x12\x34\0'), ('Watchdog', modell.WDOG, None),
                              ('RESET', modell.PIN, None), ('LVD', modell.LVD, None), ('BDM', 0, None)):
        m = neu(alt(), srs=srs, ursache=False, laeuft_weiter=False)
        c = m.c
        c.ram[M_GRUND:M_SUMME + 1] = b'\x07\xf8\x03\x07\x55\x09'
        c.ram[M_STUMM] = 0
        gesehen = []
        c.hake(ANFANG + 40, lambda k: (gesehen.append((_zustand(k), k.us() - k.wd_start, k.sp)), setattr(k, 'halt', True)))
        if vorher:
            m.sende(vorher, 20000)
        c.laufe(400)
        if not p(gesehen, name + ': Programm nicht erreicht'):
            continue
        ist, wd, sp = gesehen[0]
        for n in soll:
            p(ist[n] == soll[n], '%s: %s = %s statt %s' % (name, n, ist[n], soll[n]))
        p(wd < 20, '%s: Watchdog vor %.0f us bedient' % (name, wd))
        p(c.srs == srs, name + ': SRS')
        p(bytes(c.ram[M_GRUND:M_SUMME + 1]) == bytes_(7, 0xF8, 0 if srs & 0x80 else 3, 7, 1, 9), name + ': Merker %s' % c.ram[M_GRUND:M_SUMME + 1].hex())
        p.masse['start_ms_' + ('kalt' if srs & 0x80 else 'warm')] = max(p.masse.get('start_ms_' + ('kalt' if srs & 0x80 else 'warm'), 0), c.us() / 1000)
        p.sauber(m, name + ': ')
    return p


def t_fenster():
    """Netz-Ein oder Unterspannung: 5 s lang holt jeder gültige Rahmen den Lader, danach nicht mehr; gesendet wird im Fenster nichts von selbst"""
    p = P()
    netz, lvd = modell.POR, modell.LVD
    # Der ESP hängt an denselben 5 V und braucht selbst rund 2 s, bis er sendet
    for srs, ab in ((netz, 4), (netz, 48), (netz, 2000), (netz, 4990), (lvd, 4), (lvd, 4990)):
        m = neu(alt(), None if ab > 50 else 50, srs=srs)
        m.sende(rahmen(9, bytes_(INFO)), ab * 1000)
        m.laufe(ab + 600)
        a = antworten(m.neu())
        p(all(x.ergebnis == 0 for x in a) and len(a) > 1, 'Startfenster: gemeldeter Grund %s' % a)
        p(not m.im_programm and a and (a[0].folge, a[0].op, a[0].zustand) == (9, INFO, GUELTIG), 'SRS %02X, Rahmen nach %d ms: %s' % (srs, ab, a[:1]))
        p.sauber(m)
    for text, roh, ab, ms in (('nichts', b'', 0, 5000), ('zu spät', rahmen(9, bytes_(INFO)), 5010, 5000), ('anderer Typ', rahmen(9, bytes_(INFO), typ=0x01), 10, 50),
                          ('andere Version', rahmen(9, bytes_(INFO), version=2), 10, 50), ('CRC falsch', rahmen(9, bytes_(INFO))[:-2] + b'\x77\0', 10, 50),
                          ('ohne Befehl', rahmen(9, b''), 10, 50), ('halb', rahmen(9, bytes_(INFO))[:-3], 10, 50)):
        m = neu(alt(), None if ms == 5000 else ms)
        m.sende(roh, ab * 1000)
        m.laufe(ms + 130)
        p(m.im_programm and not m.neu(), text + ': startet nicht still')
        p(m.uebergaben and ms * 1000 < m.uebergaben[0][0] < ms * 1000 + 130000, 'Fenster nicht %d ms: %s' % (ms, [u[0] for u in m.uebergaben]))
        p.sauber(m)
    # Der ESP redet im ganzen Fenster mit dem Programm, das noch nicht läuft (HALLO, HERZ, Rahmen fürs Display), dazu Rauschen
    m = neu(alt(), None)
    for i in range(500):
        m.sende(rahmen(i & 0xFF, bytes_(*range(i % 40)), typ=(0x01, 0x02, 0x03, 0x05, 0x11, 0x90)[i % 6]) if i % 7 else b'\x5a\xa5\x00\xff', i * 10000)
    m.laufe(5130)
    p(m.im_programm and not m.neu(), 'normaler Verkehr hält den Lader fest')
    p.sauber(m)
    # ohne gültiges Programm meldet er sich gleich nach dem Fenster
    m = neu(None, None)
    m.laufe(5020)
    a = antworten(m.neu())
    p(a and (a[0].op, a[0].folge, a[0].zustand) == (0, 0, LEER), 'leer: meldet sich nicht: %s' % a)
    # Nach Unterspannung bleibt stehen, was das Programm darüber wissen will (F20), und es wird nichts gezählt
    m = neu(alt(), srs=lvd, ursache=False)
    m.c.ram[M_GRUND:M_SUMME + 1] = b'\x07\xf8\x03\x07\x02\x09'
    m.c.ram[M_STUMM] = 4
    m.laufe(200)
    u = m.uebergaben[0] if p(m.uebergaben, 'Unterspannung: Programm nicht erreicht') else (0, 0, bytes(4096))
    p(u[1] == lvd and u[2][M_GRUND:M_SUMME + 1] == b'\x07\xf8\x03\x07\x01\x09' and u[2][M_STUMM] == 4, 'Unterspannung: SRS %02X, Merker %s' % (
        u[1], u[2][M_GRUND:M_STUMM + 1].hex()))
    for srs in (modell.WDOG, modell.PIN, modell.WDOG | lvd):  # sonst gibt es kein Fenster
        m = neu(alt(), srs=srs)
        m.c.ram[M_GRUND:M_GRUND + 3] = b'\0\0\0'
        m.c.ram[M_SRS] = srs
        m.laufe(100)
        p(m.im_programm and m.uebergaben[0][0] < 90000, 'SRS %02X: Start nach %s' % (srs, m.uebergaben[:1] and m.uebergaben[0][0]))
    return p


def t_merker():
    """BOOTLOADER: bleibt nur bei gültigem Merker und reinem Watchdog-Reset, dann aber immer, auch nach einem weiteren Watchdog-Reset"""
    p = P()
    for g, n, srs, bleibt in ((15, 0xF0, 0x20, True), (15, 0xF1, 0x20, False), (15, 0, 0x20, False), (14, 0xF1, 0x20, False), (1, 0xFE, 0x20, False),
                              (15, 0xF0, 0x40, False), (15, 0xF0, 0x02, False), (15, 0xF0, 0x82, False), (15, 0xF0, 0x30, False), (0, 0, 0x20, False)):
        m = neu(alt(), srs=srs)
        m.c.ram[M_GRUND:M_GRUND + 3] = bytes_(g, n, 2)
        m.c.ram[M_SRS] = 2
        m.laufe(200)
        p(m.im_programm != bleibt, 'Merker %02X %02X SRS %02X: %s' % (g, n, srs, 'startet' if m.im_programm else 'bleibt'))
        if bleibt:
            m.zuruecksetzen(modell.WDOG)
            m.laufe(200)
            p(not m.im_programm, 'nach dem zweiten Watchdog-Reset gestartet')
        p.sauber(m)
    return p


def _abwandlungen():
    a = alt()
    b = bytearray
    def mit(i, w, neu_crc=True):                                                # noqa: E306
        x = b(a)
        x[i:i + len(w)] = w
        return kopf_crc(x) if neu_crc else bytes(x)
    yield 'Kennung', mit(0, b'R58I')
    yield 'Kennung vorn', mit(0, b'S58H')
    yield 'CRC im Kopf', mit(6, bytes_(a[6] ^ 1), False)
    yield 'letztes Byte', mit(KURZ - 1, bytes_(a[-1] ^ 0x80), False)
    yield 'Version', mit(11, bytes_(a[11] ^ 1), False)
    yield 'Aufbau', mit(14, b'\0\2')
    yield 'Länge zu groß', mit(8, b'\x78\x04')
    yield 'Länge riesig', mit(8, b'\xff\xfc')
    yield 'Länge 0', mit(8, b'\0\0')
    yield 'Länge 40', kopf_crc(mit(8, b'\0\x28')[:40])
    yield 'Länge krumm', kopf_crc(mit(8, b'\x02\x82')[:0x282])
    yield 'Start im Kopf', mit(12, b'\x80\x24')
    yield 'Start dahinter', mit(12, (ANFANG + KURZ).to_bytes(2, 'big'))
    yield 'Start im Lader', mit(12, b'\xf8\x00')
    yield 'Start im RAM', mit(12, b'\x01\x00')
    yield 'Kennung gelöscht', b'\xff' * 8 + a[8:]
    yield 'leer', b''


def t_ungueltig():
    """Kein Start bei falscher Kennung, CRC, Länge, Aufbau oder Startadresse, nach keiner Resetursache; meldet LEER, keine Version"""
    p = P()
    for name, prog in _abwandlungen():
        for srs in (modell.POR, modell.WDOG):
            m = neu(prog, srs=srs)
            m.c.ram[M_GRUND:M_GRUND + 3] = b'\0\0\0'
            m.laufe(260)
            a = antworten(m.neu())
            p(not m.uebergaben and a and (a[0].zustand, a[0].version, a[0].crc, a[0].naechste, a[0].ergebnis) == (LEER, 0, 0, 0, 1), '%s, SRS %02X: %s %s' % (name, srs, m.uebergaben and 'gestartet', a[:1]))
            p.sauber(m, name + ': ')
    for srs in range(256):                                                      # nie, egal was in SRS und Merkern steht
        if srs % 7 == 0:
            m = neu(b'', srs=srs & 0xFE)
            m.laufe(80)
            p(not m.im_programm, 'SRS %02X: leerer Chip gestartet' % srs)
    return p


def t_zehn():
    """Zehn Störungen in Folge: Der Lader bleibt stehen, ob das Programm selbst zählt oder schon vorher stirbt; Strom aus oder START hilft"""
    p = P()
    for name, ursache, wie in (('hängt', True, 'haengt'), ('hal_sicher', True, 'sicher'), ('stirbt sofort', False, 'haengt')):
        m = neu(alt(), ursache=ursache)
        m.laufe(150)
        n = 0
        while m.im_programm and n < 30:
            if wie == 'sicher':
                m.merke(9)
            m.zuruecksetzen((modell.WDOG, modell.ILOP, modell.ILAD, modell.LOC)[n % 4] if wie == 'haengt' else modell.WDOG)
            m.laufe(150)
            n += 1
        # Zählt erst der nächste Start (harter Hänger), sieht der Lader die 10 einen Reset später
        p(n == (11 if name == 'hängt' else 10), '%s: bleibt nach %d Resets stehen' % (name, n))
        m.laufe(500)
        a = [x.ergebnis for x in antworten(m.neu()) if not x.op]
        p(a and set(a) == {2}, '%s: gemeldeter Grund %s statt 2' % (name, a))
        a = frage(m, bytes_(START))
        m.laufe(300)
        p(a and a.ergebnis == 0 and m.im_programm, '%s: START nach zehn Störungen: %s' % (name, a))
        p(m.c.ram[M_ZAHL] == 0 and m.c.ram[M_STUMM] == int(ursache), '%s: Zähler nach START %d %d' % (name, m.c.ram[M_ZAHL], m.c.ram[M_STUMM]))
        p.sauber(m, name + ': ')
    for name, tu in (('RESET-Taste', lambda m: m.zuruecksetzen(modell.PIN)), ('Unterspannung', lambda m: m.zuruecksetzen(modell.LVD)),
                     ('Netz-Ein', lambda m: m.strom_aus_ein(True))):
        m = neu(alt(), ursache=False)
        for _ in range(12):
            m.laufe(150)
            p(m.im_programm, name + ' zählt als Störung')
            tu(m)
    m = neu(alt())                                                              # nach je 60 s gutem Lauf setzt das Programm HAL_M_ZAHL auf 0
    for i in range(14):
        m.laufe(150)
        p(m.im_programm, 'Hänger nach gutem Lauf, Nummer %d, gilt als „in Folge“' % i)
        m.c.ram[M_ZAHL] = 0
        m.zuruecksetzen(modell.WDOG)
    return p


# ---------------------------------------------------------------- Update
def t_update():
    """Voller Ablauf mit 30 KB: gelöscht wird je Sektor einmal, geschrieben jede Phrase höchstens einmal, die Kennung zuletzt"""
    p = P()
    prog = programm(101)
    m = im_lader(programm(100))
    p(m.c.spmsc1 & 0x14 == 0x14 and m.c.spmsc2 == K['HAL_LADER_SPMSC2'], 'LVD nicht mit Reset und hoher Schwelle an')
    p(m.c.nv['prot'] == K['HAL_LADER_FPROT'] and m.c.nv['eeprot'] == 7, 'FPROT %02X EEPROT %02X' % (m.c.nv['prot'], m.c.nv['eeprot']))
    ab = m.c.us()
    if update(p, m, prog):
        l = m.c.nvm_liste
        loeschen, schreiben = [a for _, b, a, _ in l if b == 0x0A], [a for _, b, a, _ in l if b == 0x06]
        p(loeschen == list(range(ANFANG, LADER, 512)), 'gelöscht: %d Sektoren' % len(loeschen))
        soll = [a for a in range(ANFANG + 8, LADER, 8) if prog[a - ANFANG:a - ANFANG + 8] != b'\xff' * 8] + [ANFANG]
        p(schreiben == soll, 'geschrieben %d Phrasen statt %d' % (len(schreiben), len(soll)))
        p.masse['update_s'] = (m.c.us() - ab) / 1e6
    p.sauber(m)
    return p


def t_kurz():
    """Kurze Programme, letzter Block nur angefangen; Zustände, naechste, Version und CRC in den Antworten"""
    p = P()
    for laenge in (44, 128, 132, KURZ):
        prog = programm(300 + laenge, laenge)
        m = im_lader(alt())
        a = frage(m, bytes_(INFO), 77)
        p(a and (a.folge, a.ergebnis, a.zustand, a.lader, a.anfang, a.ende, a.naechste, a.version, a.crc, a.uuid, a.daten, a.srs) ==
          (77, 0, GUELTIG, 1, ANFANG, LADER, 0, 100, int.from_bytes(alt()[4:8], 'big'), m.c.uuid, b'', 0x20), 'INFO: %s' % a)
        a = frage(m, beginn(prog))
        p(a and (a.zustand, a.naechste, a.version, a.crc) == (EMPFANG, ANFANG, 0, 0), 'BEGINN: %s' % a)
        for x in range(ANFANG, ANFANG + laenge, 128):
            a = frage(m, block(prog, x))
            p(a and (a.zustand, a.naechste, a.ergebnis) == (EMPFANG, x + 128, 0), 'SCHREIBEN: %s' % a)
        p(m.c.flash[:8] == b'\xff' * 8, 'Kennung schon vor dem ABSCHLUSS geschrieben')
        a = frage(m, bytes_(ABSCHLUSS))
        p(a and (a.zustand, a.naechste, a.version, a.crc) == (GUELTIG, 0, 300 + laenge, int.from_bytes(prog[4:8], 'big')), 'ABSCHLUSS: %s' % a)
        a = frage(m, bytes_(ABSCHLUSS))
        p(a and (a.zustand, a.ergebnis) == (GUELTIG, 0), 'ABSCHLUSS noch einmal: %s' % a)
        frage(m, bytes_(START))
        m.laufe(300)
        p(m.im_programm and bytes(m.c.flash[:laenge]) == prog, 'Länge %d: startet nicht' % laenge)
        p.sauber(m)
    return p


def t_wiederholung():
    """Jede Anfrage dreimal (Antworten gingen verloren): keine Phrase doppelt beschrieben, BEGINN löscht nicht noch einmal"""
    p = P()
    m = im_lader(alt())
    prog = frisch()
    for i, n in enumerate(schritte(prog)):
        if n[0] == START:
            break
        zahl = []
        for j in range(3):
            a = frage(m, n, i)
            p(a and a.ergebnis == 0, 'Schritt %d, %d. Mal: %s' % (i, j + 1, a))
            zahl.append(len(m.c.nvm_liste))
        p(zahl[0] == zahl[2], 'Schritt %d: Wiederholung schreibt' % i)
        if n[0] == SCHREIBEN:                                                   # auch alles Frühere noch einmal, und einmal gefälscht
            for x in range(ANFANG, ANFANG + 128 * i, 128):
                a = frage(m, block(prog, x))
                p(a and a.ergebnis == 0 and a.naechste == ANFANG + 128 * i, 'früherer Block %04X: %s' % (x, a))
                f = bytearray(block(prog, x))
                f[3 + (x >> 7) * 37 % 128] ^= 4
                a = frage(m, bytes(f))
                p(a and a.ergebnis == lm.ABGELEHNT and a.zustand == EMPFANG, 'früherer Block %04X mit anderem Inhalt: %s' % (x, a))
            p(len(m.c.nvm_liste) == zahl[0], 'früherer Block noch einmal geschrieben')
    p.sauber(m)
    a = frage(m, beginn(prog), ms=3000)                                         # nach dem Schreiben löscht dasselbe BEGINN wieder alles
    p(a and a.zustand == EMPFANG and a.naechste == ANFANG and m.c.flash[:LAENGE] == b'\xff' * LAENGE, 'BEGINN von vorn: %s' % a)
    m.sende(rahmen(1, bytes_(INFO)) * 3 + rahmen(2, bytes_(INFO)))              # dicht an dicht: verlieren darf er, verwirren nicht
    m.laufe(40)
    p(antworten(m.neu()), 'keine Antwort auf Rahmen dicht an dicht')
    update(p, m, prog, 'zweiter Durchgang: ')
    p.sauber(m)
    return p


def t_falsch():
    """Falsche Befehle, Längen, Adressen und Reihenfolgen: richtiger Fehler, nichts gelöscht, Zustand bleibt"""
    p = P()
    m = im_lader(alt())
    prog = frisch()

    def fall(name, nutz, ergebnis, zustand):
        n = len(m.c.nvm_liste)
        a = frage(m, nutz)
        p(a and (a.ergebnis, a.zustand) == (ergebnis, zustand) and len(m.c.nvm_liste) == n, '%s: %s, %d Flash-Befehle' % (name, a, len(m.c.nvm_liste) - n))
    for op in (0, 7, 8, 0x80, 0xFF):
        fall('Befehl %d' % op, bytes_(op), lm.UNBEKANNT, GUELTIG)
    for n in range(1, 7):
        fall('Befehl %d zu lang' % n, bytes_(n) + bytes(140 if n == SCHREIBEN else 20), lm.UNBEKANNT, GUELTIG)
    for n in (BEGINN, SCHREIBEN, LESEN):
        fall('Befehl %d ohne Daten' % n, bytes_(n), lm.UNBEKANNT, GUELTIG)
    for name, w in (('Anfang', {'anfang': 0x8100}), ('Anfang 0', {'anfang': 0}), ('Anfang im Lader', {'anfang': 0xF800}), ('Anfang krumm', {'anfang': 0x8001}),
                    ('Länge 0', {'laenge': 0}), ('Länge 40', {'laenge': 40}), ('Länge krumm', {'laenge': 0x282}), ('Länge 7804', {'laenge': 0x7804}),
                    ('Länge FFFC', {'laenge': 0xFFFC}), ('Länge 8000', {'laenge': 0x8000})):
        fall('BEGINN ' + name, beginn(prog, **w), lm.GRENZE, GUELTIG)
    fall('SCHREIBEN ohne BEGINN', block(prog, ANFANG), lm.FALSCHER_ZUSTAND, GUELTIG)
    p(m.c.flash[:KURZ] == alt(), 'altes Programm verändert')
    frage(m, beginn(prog))
    fall('START im Empfang', bytes_(START), lm.FALSCHER_ZUSTAND, EMPFANG)
    fall('ABSCHLUSS zu früh', bytes_(ABSCHLUSS), lm.FALSCHER_ZUSTAND, EMPFANG)
    frage(m, block(prog, ANFANG))
    fall('ABSCHLUSS nach einem Block', bytes_(ABSCHLUSS), lm.FALSCHER_ZUSTAND, EMPFANG)
    for adr in (0, 0x0100, 0x3100, 0x7F80, ANFANG + 256, ANFANG + 384, 0xF780, 0xF800, 0xFF80, ANFANG + 129, ANFANG + 1, ANFANG + 64):
        fall('SCHREIBEN an %04X' % adr, bytes_(SCHREIBEN) + adr.to_bytes(2, 'little') + bytes(128), lm.GRENZE, EMPFANG)
    for x in range(ANFANG + 128, ANFANG + KURZ, 128):
        frage(m, block(prog, x))
    fall('hinter dem Ende', bytes_(SCHREIBEN) + (ANFANG + 128 * 6).to_bytes(2, 'little') + bytes(128), lm.GRENZE, EMPFANG)
    a = frage(m, bytes_(ABSCHLUSS))
    p(a and a.ergebnis == 0, 'nach allen Fehlern gelingt der ABSCHLUSS nicht: %s' % a)
    p.sauber(m)
    m = im_lader()
    for n in (SCHREIBEN, ABSCHLUSS, START):
        a = frage(m, block(prog, ANFANG) if n == SCHREIBEN else bytes_(n))
        p(a and (a.ergebnis, a.zustand) == (lm.FALSCHER_ZUSTAND, LEER), 'LEER, Befehl %d: %s' % (n, a))
    m.laufe(200)
    p(not m.im_programm and not m.c.resets, 'START ohne Programm')
    p.sauber(m)
    return p


def t_abschluss():
    """ABSCHLUSS lehnt ab, was nicht zu BEGINN passt oder falsch ist: LEER, Kennung nie geschrieben, danach gelingt ein neuer Versuch"""
    p = P()
    gut = frisch()
    faelle = [('%s im Kopf' % n, x, {}) for n, x in _abwandlungen() if len(x) == KURZ and n != 'Kennung gelöscht']
    faelle = [(n, x, dict(laenge=KURZ) if 'Länge' in n else {}) for n, x, _ in faelle]
    faelle += [('BEGINN mit anderer CRC', gut, {'crc': 0x12345678}), ('BEGINN mit anderer Version', gut, {'version': 5}), ('BEGINN mit anderer Länge', gut, {'laenge': KURZ - 4})]
    m = im_lader(alt())
    for name, prog, w in faelle:
        a = frage(m, beginn(prog, **w))
        p(a and a.ergebnis == 0, name + ': BEGINN %s' % a)
        for x in range(ANFANG, ANFANG + KURZ, 128):
            frage(m, block(prog, x))
        a = frage(m, bytes_(ABSCHLUSS))
        p(a and (a.ergebnis, a.zustand) == (lm.ABGELEHNT, LEER), '%s: %s' % (name, a))
        p(m.c.flash[:8] == b'\xff' * 8, name + ': Kennung geschrieben')
        a = frage(m, bytes_(START))
        p(a and a.ergebnis == lm.FALSCHER_ZUSTAND, name + ': START danach %s' % a)
    # Ein Byte kippt im Flash nach dem Schreiben und Rücklesen
    frage(m, beginn(gut))
    for x in range(ANFANG, ANFANG + KURZ, 128):
        frage(m, block(gut, x))
    m.c.kippe(ANFANG + 0x155)
    a = frage(m, bytes_(ABSCHLUSS))
    p(a and (a.ergebnis, a.zustand) == (lm.ABGELEHNT, LEER) and m.c.flash[0] == 0xFF, 'gekipptes Byte: %s' % a)
    update(p, m, gut, 'danach: ')
    p.sauber(m)
    # alle Blöcke da, aber kein ABSCHLUSS: Nach dem Ausschalten startet nichts
    m = im_lader(alt())
    for n in list(schritte(gut))[:-2]:
        frage(m, n)
    m.strom_aus_ein()
    m.laufe(200)
    p(not m.im_programm, 'ohne ABSCHLUSS gestartet')
    return p


def t_lesen():
    """LESEN: jeder Bereich im Flash bis 0xFFFF, sonst nirgends"""
    p = P()
    m = im_lader(alt())
    for adr, n in ((ANFANG, 128), (ANFANG + 3, 1), (0xF800, 128), (0xFF80, 128), (0xFFFF, 1), (0xFFC0, 64), (0x9000, 77)):
        a = frage(m, bytes_(LESEN) + adr.to_bytes(2, 'little') + bytes_(n))
        p(a and a.ergebnis == 0 and a.daten == bytes(m.c.flash[adr - ANFANG:adr - ANFANG + n]), 'LESEN %04X+%d: %s' % (adr, n, a))
    for adr, n in ((ANFANG, 0), (ANFANG, 129), (ANFANG, 255), (0x7FFF, 1), (0x7FFF, 2), (0, 1), (0x3100, 16), (0x308F, 1), (0xFFFF, 2), (0xFF81, 128), (0xFFC0, 65)):
        a = frage(m, bytes_(LESEN) + adr.to_bytes(2, 'little') + bytes_(n))
        p(a and a.ergebnis == lm.GRENZE and not a.daten, 'LESEN %04X+%d nicht abgelehnt: %s' % (adr, n, a))
    p.sauber(m)
    return p


def t_melden():
    """Von selbst: gleich nach dem Entschluss, dann alle 500 ms, in jedem Zustand; auch wenn auf der Leitung ein halber Rahmen steht"""
    p = P()
    for name, vor in (('GUELTIG', []), ('EMPFANG', [beginn(frisch()), block(frisch(), ANFANG)]), ('halber Rahmen', None)):
        m = neu(alt())
        m.laufe(150)
        m.einstieg()
        ab = m.c.us()
        m.laufe(120)
        z = m.c.esp.gesendet
        p(z and z[0][0] - ab < 90000, name + ': erste Meldung nach %.0f ms' % ((z[0][0] - ab) / 1000 if z else -1))
        for n in vor or ():
            frage(m, n)
        if vor is None:
            m.sende(rahmen(3, bytes_(INFO))[:-4])
        m.laufe(30)
        m.neu()
        g = len(m.c.esp.gesendet)
        m.laufe(2600)
        a = antworten(m.neu())
        zeiten = [t for i, (t, _) in enumerate(m.c.esp.gesendet[g:]) if i == 0 or t - m.c.esp.gesendet[g:][i - 1][0] > 5000]
        ab_ = [(y - x) / 1000 for x, y in zip(zeiten, zeiten[1:])]
        p(len(a) in (5, 6) and all(x.op == 0 and x.folge == 0 and x.ergebnis == 0 for x in a) and all(495 < d < 505 for d in ab_), '%s: %d Meldungen, Abstände %s' % (name, len(a), ab_))
        p.sauber(m)
    return p


def t_mitten_in_meldung():
    """Kommt ein langer Rahmen, während der Lader selbst sendet, geht kein Zeichen verloren"""
    p = P()
    m = im_lader(alt())
    z = random.Random(5)
    c, ms = m.c, m.sym['ms']
    c.esp.max_warten = 0
    for i in range(60):
        rest = c.ram[ms] << 8 | c.ram[ms + 1]
        m.laufe(max(0.01, rest - z.uniform(-1, 14)))
        a = frage(m, block(alt(), ANFANG), i)
        p(a and a.ergebnis == lm.FALSCHER_ZUSTAND, 'Rahmen %d um die Meldung herum: %s' % (i, a))
    p(not c.esp.verloren and c.esp.max_warten < 700, 'verloren %d, Zeichen wartet %d von 800 Takten' % (c.esp.verloren, c.esp.max_warten))
    p.sauber(m)
    return p


# ---------------------------------------------------------------- Leitung
def t_gestoert():
    """Verfälschte, gekürzte, verlängerte Rahmen: nie ausgeführt, der nächste saubere kommt immer an"""
    p = P()
    m = im_lader(alt())
    z = random.Random(3)
    heil = rahmen(5, beginn(frisch()))
    c = m.c
    for i in range(240):
        d = bytearray(heil)
        art = i % 6
        if art == 0:
            d[z.randrange(len(d) - 1)] ^= 1 << z.randrange(8)
        elif art == 1:
            del d[z.randrange(len(d) - 1)]
        elif art == 2:
            d.insert(z.randrange(len(d) - 1), z.randrange(1, 256))
        elif art == 3:
            d = d[:z.randrange(1, len(d) - 1)] + b'\0'
        elif art == 4:
            d = bytearray(z.randrange(1, 256) for _ in range(z.randrange(1, 420))) + b'\0'
        else:
            d = bytearray(z.randrange(256) for _ in range(z.randrange(1, 420))) + b'\0'
        if bytes(d) == heil:
            continue
        m.sende(d)
        m.laufe(len(d) * 0.087 + 4)
        if not p(not c.nvm_liste, 'gestörter Rahmen (Art %d) ausgeführt: %s' % (art, bytes(d).hex()[:80])):
            break
        if i % 8 == 0:
            m.neu()
            a = frage(m, bytes_(INFO), i)
            p(a is not None, 'nach Störung %d (Art %d) keine Antwort' % (i, art))
    p.sauber(m)
    return p


def t_zeichenfehler():
    """Ein Zeichen mit NF, FE, PF oder OR macht den ganzen Rahmen ungültig, auch wenn der Inhalt stimmt"""
    p = P()
    m = im_lader(alt())
    roh = rahmen(5, beginn(frisch()))
    for fehler in (1, 2, 4, 8):
        for wo in (0, 7, len(roh) - 2):
            for i, b in enumerate(roh):
                m.c.sende(bytes_(b), 0, 115200.0, fehler if i == wo else 0)
            m.laufe(20)
            p(not m.c.nvm_liste, 'Zeichen %d mit Fehler %d: ausgeführt' % (wo, fehler))
            p(frage(m, bytes_(INFO)) is not None, 'Zeichen %d mit Fehler %d: danach taub' % (wo, fehler))
    p.sauber(m)
    return p


def t_rauschen():
    """Dauerrauschen, Dauer-Low, abgezogener Stecker: startet das Programm nach dem Einschalten trotzdem, meldet sich im Lader weiter"""
    p = P()

    def rauschen(m, ms, z, nullen):
        t = 0.0
        while t < ms:
            b = 0 if z.random() < nullen else z.randrange(256)
            m.c.sende(bytes_(b), 0, 115200.0, z.choice((0, 0, 0, 0, 1, 2)))
            t += 0.0868
    for nullen in (0.0, 0.05, 0.3, 1.0):
        z = random.Random(int(nullen * 100))
        m = neu(alt())
        rauschen(m, 400, z, nullen)
        m.laufe(230)
        p(m.im_programm, 'Rauschen (%.2f Nullen): Programm startet nicht binnen 230 ms' % nullen)
        p.masse['start_ms_rauschen'] = max(p.masse.get('start_ms_rauschen', 0), m.uebergaben[0][0] / 1000 if m.uebergaben else 0)
        p.sauber(m)
        m = im_lader(alt())
        rauschen(m, 1700, z, nullen)
        m.laufe(1700)
        a = antworten(m.neu())
        p(len(a) >= 3, 'Rauschen (%.2f Nullen): nur %d Meldungen in 1,7 s' % (nullen, len(a)))
        m.sende(b'\0')
        m.laufe(20)
        p(frage(m, bytes_(INFO)) is not None, 'nach dem Rauschen taub')
        p(not m.c.nvm_liste and not m.c.resets[1:], 'Rauschen löste etwas aus')
        p.sauber(m)
    for art in ('low', 'offen'):
        for wieder in (False, True):
            m = neu(alt())
            m.c.esp.low_wiederholt = wieder
            m.c.esp.lege(art)
            m.laufe(200)
            p(m.im_programm, 'Leitung %s: Programm startet nicht' % art)
            m = im_lader(alt())
            m.c.esp.low_wiederholt = wieder
            m.c.esp.lege(art)
            m.laufe(1100)
            p(len(antworten(m.neu())) >= 2, 'Leitung %s: keine Meldungen' % art)
            m.c.esp.lege('ruhe')
            m.sende(b'\0', 1000)
            m.laufe(5)
            p(frage(m, bytes_(INFO)) is not None, 'nach Leitung %s taub' % art)
            p.sauber(m, art + ': ')
    return p


def t_verlust():
    """Zufällig gestörte Leitung in beide Richtungen, die Gegenstelle wiederholt nur: Das Update kommt immer richtig an"""
    p = P()
    for samen in range(4):
        z = random.Random(samen)
        m = im_lader(alt())
        prog = programm(200 + samen, KURZ)
        alle = list(schritte(prog))
        versuche = i = 0
        while i < len(alle) - 1 and versuche < 200:
            versuche += 1
            roh = bytearray(rahmen(versuche & 0xFF, alle[i]))
            if z.random() < 0.3:
                roh[z.randrange(len(roh))] ^= 1 << z.randrange(8)
            if z.random() < 0.2:
                del roh[z.randrange(len(roh)):]
            m.neu()
            m.sende(roh)
            m.laufe(1500 if alle[i][0] == BEGINN else 200 if alle[i][0] == ABSCHLUSS else 40)
            a = [x for x in antworten(m.neu()) if x.folge == versuche & 0xFF and x.op == alle[i][0]]
            if a and z.random() < 0.7:                                          # jede dritte Antwort geht verloren
                p(a[0].ergebnis == 0, 'Lauf %d, Schritt %d: %s' % (samen, i, a[0]))
                i += 1
        p(i == len(alle) - 1, 'Lauf %d hängt bei Schritt %d' % (samen, i))
        m.neu()
        m.sende(b'\0')
        a = frage(m, bytes_(START))
        m.laufe(300)
        p(m.im_programm and bytes(m.c.flash[:KURZ]) == prog, 'Lauf %d: neues Programm läuft nicht: %s' % (samen, a))
        p.sauber(m, 'Lauf %d: ' % samen)
    return p


def t_takt():
    """Takt um bis zu 3,5 % daneben und langsamer LPO: Update gelingt, NVM-Takt bleibt in 0,8..1,05 MHz"""
    p = P()
    for fehl, lpo in ((-0.035, 670.0), (0.035, 1250.0), (0.0, 670.0)):
        m = neu(alt(), fehltakt=fehl, lpo_hz=lpo)
        m.laufe(150)
        m.einstieg()
        m.laufe(200)
        update(p, m, frisch(), 'Takt %+.1f %%: ' % (fehl * 100))
        p.sauber(m)
    for fehl in (-0.08, 0.08):                                                  # CN4 geht dann nicht mehr, aber gestartet und gemeldet wird
        m = neu(alt(), fehltakt=fehl)
        m.laufe(200)
        p(m.im_programm, 'Takt %+.0f %%: startet nicht' % (fehl * 100))
    return p


# ---------------------------------------------------------------- Stromausfall
class Aus(Exception):
    pass


class Begrenzt(Lader):
    """Lader, der zur Zeit grenze (us) stehen bleibt: Dort fällt der Strom."""
    grenze = None

    def laufe(self, ms):
        if self.grenze is not None and self.c.us() + ms * 1000 >= self.grenze:
            super().laufe(max(0.0, self.grenze - self.c.us()) / 1000)
            raise Aus
        return super().laufe(ms)


def _bezug():
    """Ein ungestörter Lauf: Zeitpunkte der Flash-Befehle, gerechnet ab dem ersten Rahmen"""
    m = im_lader(alt())
    ab = m.c.us()
    p = P()
    update(p, m, frisch())
    if p.fehler:
        raise RuntimeError(p.fehler)
    return [t - ab for t, _, _, _ in m.c.nvm_liste], m.c.us() - ab


def _stromausfall(teil):
    p = P()
    z = random.Random(1000 + teil)
    zeiten, ende = _bezug()
    stellen = []
    for i in range(48):
        art = i % 6
        if art == 0:                                                            # irgendwo
            stellen.append(z.uniform(0, ende))
        elif art == 1:                                                          # Löschen von Sektor 0 oder 1
            stellen.append(zeiten[0] + z.choice((z.uniform(-50, 50), z.uniform(0, 21800), z.uniform(21700, 22200), z.uniform(21800, 43600))))
        elif art == 2:                                                          # anderes Löschen
            stellen.append(zeiten[z.randrange(2, 60)] + z.uniform(-20, 21900))
        elif art == 3:                                                          # Schreiben einer Phrase
            stellen.append(zeiten[z.randrange(60, len(zeiten) - 1)] + z.uniform(-20, 420))
        elif art == 4:                                                          # die letzte Phrase mit der Kennung
            stellen.append(zeiten[-1] + z.uniform(-20, 420))
        else:                                                                   # zwischen ABSCHLUSS und Neustart
            stellen.append(z.uniform(zeiten[-1], ende))
    zahl = {'alt': 0, 'neu': 0, 'lader': 0}
    for i, us in enumerate(stellen):
        art = z.choice(('zufall', 'bleibt', 'wdog', 'lvd', 'pin'))
        m = Begrenzt(alt(), gegenprobe=GP, fenster=50, samen=z.randrange(1 << 30))
        m.anfangs = bytes(m.c.flash[LADER - ANFANG:])
        m.laufe(150)
        m.einstieg()
        m.laufe(150)
        m.grenze = m.c.us() + us
        wo = 'Teil %d Nr. %d, %s bei %.0f us: ' % (teil, i, art, us)
        try:
            update(p, m, frisch())
        except Aus:
            pass
        m.grenze = None
        if art in ('zufall', 'bleibt'):
            m.strom_aus_ein(art == 'bleibt')
        else:
            m.zuruecksetzen({'wdog': modell.WDOG, 'lvd': modell.LVD, 'pin': modell.PIN}[art])
        m.uebergaben.clear()
        m.laufe(400)
        inhalt = bytes(m.c.flash[:KURZ])
        if m.im_programm:
            zahl['alt' if inhalt == alt() else 'neu'] += 1
            p(inhalt in (alt(), frisch()), wo + 'Mischung aus altem und neuem Programm gestartet')
            p(inhalt == alt() or not m.c.unfertig, wo + 'neues Programm auf halb gelöschtem Sektor')
            m.einstieg()
            m.laufe(150)
        else:
            zahl['lader'] += 1
            p(antworten(m.neu()), wo + 'Lader meldet sich nicht')
        m.neu()
        m.sende(b'\0')
        m.laufe(1)
        if update(p, m, frisch(), wo + 'neuer Versuch, '):
            p(not m.c.unfertig, wo + 'halb gelöschter Sektor blieb')
        p.sauber(m, wo)
        if p.fehler:
            break
    p(GP or zahl['lader'] >= 24 and zahl['neu'] >= 3, 'zu wenig getroffen: %s' % zahl)
    for k, n in zahl.items():
        p.masse['ausfall_' + k + '_%d' % teil] = n
    return p


def t_strom1():
    """Stromausfall und Reset an 48 Stellen: startet nur ganz alt oder ganz neu, sonst Lader; der neue Versuch gelingt immer"""
    return _stromausfall(1)


def t_strom2():
    """Weitere 48 Stellen"""
    return _stromausfall(2)


def t_strom3():
    """Weitere 48 Stellen"""
    return _stromausfall(3)


def t_strom4():
    """Weitere 48 Stellen"""
    return _stromausfall(4)


def t_strom_oft():
    """Fünf Ausfälle hintereinander im selben Update, dann gelingt es"""
    p = P()
    z = random.Random(8)
    _, ende = _bezug()
    for lauf in range(4):
        m = Begrenzt(alt(), gegenprobe=GP, fenster=50, samen=lauf)
        m.anfangs = bytes(m.c.flash[LADER - ANFANG:])
        m.laufe(150)
        for _ in range(5):
            if m.im_programm:
                m.einstieg()
            m.laufe(150)
            m.grenze = m.c.us() + z.uniform(0, ende)
            try:
                update(p, m, frisch())
            except Aus:
                pass
            m.grenze = None
            m.strom_aus_ein(z.random() < 0.5)
            m.laufe(400)
        if m.im_programm:
            m.einstieg()
            m.laufe(150)
        update(p, m, frisch(), 'Lauf %d: ' % lauf)
        p.sauber(m)
    return p


def t_unterspannung():
    """LVD ist im Lader an (4,2 V), auf dem Weg ins Programm unberührt"""
    p = P()
    m = im_lader(alt())
    frage(m, beginn(frisch()))
    m.c.spannung(4.1)
    p([r[1] for r in m.c.resets[-1:]] == [modell.LVD], 'kein Reset bei 4,1 V: %s' % m.c.resets)
    m.laufe(200)
    p(not m.im_programm and antworten(m.neu()), 'nach Unterspannung im Empfang nicht wieder im Lader')
    update(p, m, frisch())
    p.sauber(m)
    return p


# ---------------------------------------------------------------- Fehler im Flash und im Baustein
def t_flashfehler():
    """Löschen oder Schreiben misslingt: RR_FLASH und LEER, nie GUELTIG; der Befehl hängt: Neustart durch den Watchdog, wieder im Lader"""
    p = P()
    for art, ab in (('mgstat', 'B'), ('mgstat', 'S'), ('mgstat', 'A'), ('kippt', 'S'), ('kippt', 'A'), ('klebt', 'B')):
        m = im_lader(alt())
        prog = frisch()
        ergebnis = None
        for n in schritte(prog):
            if n[0] == {'B': BEGINN, 'S': SCHREIBEN, 'A': ABSCHLUSS}[ab]:
                m.c.nvm_fehler = art
            a = frage(m, n)
            if a is None or a.ergebnis:
                ergebnis = a
                break
        p(ergebnis is not None and (ergebnis.ergebnis, ergebnis.zustand) == (lm.FLASH, LEER), '%s bei %s: %s' % (art, ab, ergebnis))
        m.c.nvm_fehler = None
        m.strom_aus_ein()
        m.laufe(200)
        # Meldet der Controller bei der letzten Phrase einen Fehler, obwohl alles richtig dasteht, ist das Programm vollständig und geprüft
        ganz = (art, ab) == ('mgstat', 'A') and bytes(m.c.flash[:KURZ]) == prog
        p(m.im_programm == ganz, '%s bei %s: danach gestartet' % (art, ab))
        if m.im_programm:
            m.einstieg()
            m.laufe(150)
        update(p, m, prog, '%s bei %s, neuer Versuch: ' % (art, ab))
        p(not [v for v in m.c.verstoesse if 'ohne Löschen' not in v], 'Verstöße: %s' % m.c.verstoesse)
    for n in (0, 1, 9):
        m = im_lader(alt())
        teile = list(schritte(frisch()))
        for x in teile[:n]:
            frage(m, x)
        m.c.nvm_tot = True
        ab = len(m.c.resets)
        m.sende(rahmen(1, teile[min(n, 5)] if n else teile[0]))
        m.laufe(250)
        r = m.c.resets[ab:]
        if n < 9:
            p([x[1] for x in r] == [modell.WDOG], 'hängender Befehl: Resets %s' % r)
            p(not m.im_programm and antworten(m.neu()), 'nach hängendem Befehl nicht im Lader')
        p(not m.c.verstoesse, 'hängender Befehl: %s' % m.c.verstoesse)
    return p


def t_leer():
    """Eine Phrase, die nicht leer ist, wird nie beschrieben"""
    p = P()
    m = im_lader(alt())
    frage(m, beginn(frisch()))
    m.c.flash[0x20:0x28] = b'\xff\xff\xff\xff\xff\xff\xff\x7f'                  # nach dem Löschen gekippt
    m.c.speicher.clear()
    a = frage(m, block(frisch(), ANFANG))
    p(a and (a.ergebnis, a.zustand) == (lm.FLASH, LEER), 'nicht leere Phrase: %s' % a)
    p.sauber(m)
    return p


def t_crc_baustein():
    """Rechnet der CRC-Baustein im Chip anders als im Handbuch, entscheidet die Rechnung von Hand: gültig startet, falsch startet nicht"""
    p = P()
    m = neu(programm(100), srs=modell.PIN)
    m.c.crc32_falsch = True
    m.laufe(1700)
    p(m.im_programm, 'gültiges Programm (30 KB) startet nicht')
    p.masse['start_ms_von_hand'] = m.uebergaben[0][0] / 1000 if m.uebergaben else 0
    p.sauber(m)
    m = neu(alt())
    m.c.crc32_falsch = True
    m.laufe(300)
    if p(m.im_programm, 'gültiges Programm (kurz) startet nicht'):
        m.einstieg()
        m.laufe(300)
        update(p, m, frisch())
    p.sauber(m)
    falsch = bytearray(programm(100))
    falsch[0x5000] ^= 1
    m = neu(bytes(falsch), srs=modell.PIN)
    m.c.crc32_falsch = True
    m.laufe(1700)
    p(not m.uebergaben and antworten(m.neu()), 'falsches Programm')
    p.sauber(m)
    return p


# ---------------------------------------------------------------- Schutz
def _rufe(m, name, **ram):
    for n, w in ram.items():
        m.c.ram[m.sym[n]:m.sym[n] + 2] = w.to_bytes(2, 'big')
    m.c.flash[0x7FF0 - 0x8000 & 0x7FFF] = m.c.flash[0x7FF0 - 0x8000 & 0x7FFF]
    n = len(m.c.nvm_liste)
    m.c.sp = 0x1000
    m.c.rufe(m.sym[name], grenze=2000000)
    return m.c.c, m.c.nvm_liste[n:]


def t_schutz():
    """Verfälschte Adresse, Schutz, Teiler, LVD oder Takt unmittelbar vor dem Befehl: Er wird nicht gestartet"""
    p = P()
    for name in ('loeschen', 'programmieren'):
        m = im_lader(alt())
        m.c.ram[0x100:0x108] = bytes(range(1, 9))
        for adr in (0x0000, 0x0100, 0x3100, 0x31F8, 0x7FF8, 0xF800, 0xFE00, 0xFFF8):
            m.c.flash[0x7FF8 - 0x8000 & 0x7FFF:][:0] = b''
            c, l = _rufe(m, name, adr=adr, dat=0x100)
            p(c and not l and not m.c.verstoesse, '%s an %04X: C %s %s %s' % (name, adr, c, l, m.c.verstoesse))
        for text, tu in (('FPROT', lambda c: c.nv.update(prot=0xFF)), ('FCLKDIV', lambda c: c.nv.update(clk=0x92)), ('FCLKDIV fehlt', lambda c: c.nv.update(clk=0)),
                         ('LVD', lambda c: setattr(c, 'spmsc1', 0x0D)), ('FLL', lambda c: setattr(c, 'fll_tot', True))):
            m = im_lader(b'')
            if text == 'LVD':                                                   # das Modell liest SPMSC1 aus dem Register
                m.c.reg[0x3040] = 0x0D
            m.c.ram[0x100:0x108] = bytes(range(1, 9))
            tu(m.c)
            c, l = _rufe(m, name, adr=0x9000, dat=0x100)
            p(c and not l, '%s mit falschem %s: C %s %s' % (name, text, c, l))
        m = im_lader(b'')
        m.c.ram[0x100:0x108] = bytes(range(1, 9))
        c, l = _rufe(m, name, adr=0x9000, dat=0x100)
        p(not c and len(l) == 1, '%s an 9000 geht nicht: %s %s' % (name, c, l))
    return p


def t_pins():
    """Kippt ein Pinregister, steht es nach höchstens 2 ms wieder richtig"""
    p = P()
    m = im_lader(alt())
    c = m.c
    for i in range(8):
        n = 'ABCDEFGH'[i]
        for feld, soll in ((c.oe, K['HAL_PT%s_AUS' % n]), (c.port, K['HAL_PT%s_SICHER' % n])):
            feld[i] ^= 0xFF
            m.laufe(2.2)
            p(feld[i] == soll, 'Port %s bleibt bei %02X' % (n, feld[i]))
    return p


def t_irrlauf():
    """Das laufende Programm springt an irgendeine Stelle des Laders: Reset mit Lasten aus, kein Flash-Befehl, kein Start am Reset vorbei"""
    p = P()
    m = neu(alt())
    m.laufe(150)
    c = m.c
    code = [e for e in _befehle(m) if e[0] < m.sym['ende']]
    tafel = range(m.sym['befehle'], m.sym['b_info'])
    ziel_ok = _uebergabe_ende(m)
    voll = bytes(c.flash)
    naht = {'zeit': 0.0}
    c.hake(m.sym['aus'], lambda k: _warte_aus(k, naht))
    dauer = 0.0
    for adr, _ in code:
        if adr in tafel:
            continue
        m.im_programm = True
        c.netz_aus_ein()
        m.im_programm = False
        m.haken_programm()
        c.laufe(150)
        m.uebergaben.clear()
        c.resets.clear()
        # Zustand im Betrieb (hal_konst.h): Teiler 1, Flash ganz geschützt, NVM-Takt des Programms, Heizung und Pumpe an
        for a, w in ((0x3039, 0x00), (0x3020, 0x52), (0x3028, K['HAL_FPROT'])):
            c._reg_schreiben(a, w)
        c.port[:], c.oe[:] = bytes(b ^ 0xFF for b in c.port), b'\xff' * 8
        c.ram[0x40:0x1000] = bytes(0xFC0)
        c.nvm_liste.clear()
        c.fuettern[-1] = c.wd_start = c.us()
        c.sp, c.i, c.pc = 0x0F80, 1, adr
        c.stopp_bei_reset = True
        pegel = []
        ab = c.us()
        merk, c.reset_haken = None, None
        alt_reset = c.reset
        c.reset = lambda srs, zaehlen=True: (pegel.append((bytes(c.port), bytes(c.oe))), alt_reset(srs, zaehlen))[1]
        c._plane()
        c.laufe(200)
        del c.reset
        c.stopp_bei_reset = False
        dauer = max(dauer, c.us() - ab)
        p(c.resets or m.uebergaben and adr in ziel_ok, '%04X: kein Reset binnen 200 ms' % adr)
        p(not c.nvm_liste and bytes(c.flash) == voll, '%04X: Flash-Befehl %s' % (adr, c.nvm_liste))
        p(not m.uebergaben or adr in ziel_ok, '%04X: Programm ohne Reset gestartet' % adr)
        if len(p.fehler) > 5:
            break
    p.masse['irrlauf_ms'] = dauer / 1000
    m = neu(alt())                                                              # am Anfang: Grund und Zähler wie hal_sicher(HAL_G_EINTRITT)
    m.laufe(150)
    m.c._reg_schreiben(0x3039, 0)
    m.im_programm = False
    m.c.ram[M_ZAHL] = 4
    m.c.pc, m.c.stopp_bei_reset = LADER, True
    m.c.laufe(200)
    p(m.c.resets and m.c.resets[0][1] == modell.WDOG and m.c.ram[M_ZAHL] == 5 and m.c.ram[M_LETZTER] == 2 and m.c.ram[M_GRUND] == 2 and m.c.ram[M_GRUND_N] == 0xFD,
      'Eintritt ohne Reset: %s, Merker %s' % (m.c.resets, m.c.ram[M_GRUND:M_SUMME].hex()))
    p(all(m.c.oe[i] == 0 for i in range(8)), 'nach dem Reset')
    return p


def _warte_aus(k, s):
    """Endlosschleife mit Lasten aus: ab der zweiten gleichen Runde bis zum nächsten Ereignis springen"""
    d = k.t - s.get('t', -1 << 40)
    if d == s.get('d') and d < 400:
        k.t += d * k._runden(d)
    s['t'], s['d'] = k.t, d


def _befehle(m):
    """(Adresse, Befehl) in der Reihenfolge des Codes, die Tabelle ausgenommen"""
    from befehle import dekodiere
    a, aus = LADER, []
    lies = lambda x: m.c.flash[x - ANFANG]                                      # noqa: E731
    while a < m.sym['ende']:
        if a == m.sym['befehle']:
            a = m.sym['b_info']
        f = dekodiere(lies, a)
        aus.append((a, f))
        a = f.ende
    return aus


def _uebergabe_ende(m):
    """Die Befehle hinter dem letzten Füttern: Von dort geht es ohne weitere Prüfung ins Programm, das ICS_C2 dann selbst prüft (hal_start.s)"""
    b = _befehle(m)
    i = [i for i, (a, _) in enumerate(b) if a == m.sym['lader']][0]
    return {b[i - 1][0], b[i - 2][0]}


def t_abkuerzung():
    """Die Abkürzungen des Modells ändern nichts: derselbe Ablauf ganz gerechnet sendet dieselben Bytes zur selben Zeit"""
    p = P()
    aus = []
    for kurz in (True, False):
        m = neu(alt(), abkuerzen=kurz)
        m.c.crc32_falsch = False
        m.laufe(150)
        m.einstieg()
        m.laufe(150)
        a = frage(m, beginn(frisch()))
        frage(m, block(frisch(), ANFANG))
        m.laufe(600)
        m.zuruecksetzen(modell.WDOG)
        m.c.crc32_falsch = True
        m.c.flash[:KURZ] = alt()
        m.c.speicher.clear()
        m.c.ram[M_GRUND] = 0
        m.laufe(150)
        aus.append((m.c.esp.gesendet[:], m.uebergaben[-1][0], [x[1:] for x in m.c.nvm_liste], bytes(m.c.flash)))
        p.sauber(m)
    a, b = aus
    p(len(a[0]) == len(b[0]) and [x for _, x in a[0]] == [x for _, x in b[0]], 'andere Bytes: %d %d' % (len(a[0]), len(b[0])))
    p(max(abs(x[0] - y[0]) for x, y in zip(a[0], b[0])) < 30 and abs(a[1] - b[1]) < 30, 'andere Zeiten: Übergabe %.0f %.0f' % (a[1], b[1]))
    p(a[2:] == b[2:], 'Flash anders')
    return p


# ---------------------------------------------------------------- Prüfungen ohne Lauf
def f_flashbefehle():
    """Im Code: nur 0x06 und 0x0A als Direktwert, genau eine Stelle setzt CCIF, kein Zugriff aufs EEPROM, kein STOP/WAIT/CLI/SWI"""
    p = P()
    m = neu()
    b = _befehle(m)
    lies = lambda f: bytes(m.c.flash[f.adr - ANFANG:f.ende - ANFANG]) if hasattr(f, 'adr') else b''       # noqa: E731
    roh = [(a, bytes(m.c.flash[a - ANFANG:f.ende - ANFANG]), f) for a, f in b]
    laden = m.sym['laden']
    codes = []
    for i, (a, r, f) in enumerate(roh):
        if r[0] in (0xAD, 0xCD) and (a + 2 + (r[1] ^ 0x80) - 0x80 if r[0] == 0xAD else r[1] << 8 | r[2]) == laden:
            codes.append(roh[i - 1][1])
    p(codes == [b'\xa6\x06', b'\xa6\x0a'] or codes == [b'\xa6\x0a', b'\xa6\x06'], 'Befehlscodes vor laden: %s' % [c.hex() for c in codes])
    # FSTAT wird an zwei Stellen beschrieben: 0x30 in bereit (Fehlermerker), 0x80 in der Routine fürs RAM
    voll = bytes(m.c.flash[LADER - ANFANG:m.sym['ende'] - ANFANG])
    p(voll.count(b'\xa6\x80\xc7\x30\x26') == 1 and voll.index(b'\xa6\x80\xc7\x30\x26') + LADER == m.sym['ram_quelle'], 'CCIF nicht genau einmal')
    p(len(re.findall(b'\xc7\x30\x26', voll)) == 1 and voll.count(b'\xa6\x30\xe7\x06') == 1 and voll[m.sym['bereit'] - LADER:m.sym['ram_quelle'] - LADER].count(b'\xe7\x06') == 1, 'weitere Schreibzugriffe auf FSTAT')
    namen = [f.name for _, _, f in roh]
    p(not {'STOP', 'WAIT', 'CLI', 'SWI', 'BGND', 'TAP', 'RTI'} & set(namen), 'unerwartete Befehle: %s' % sorted(set(namen) & {'STOP', 'WAIT', 'CLI', 'SWI', 'BGND', 'TAP', 'RTI'}))
    ext = [r[1] << 8 | r[2] for _, r, _ in roh if len(r) == 3 and r[0] >> 4 in (0xC, 0x4) or len(r) == 3 and r[0] in (0x32, 0x3E, 0x96)]
    p(not [x for x in ext if 0x3100 <= x < 0x3200], 'EEPROM im Code')
    return p.fehler


def f_zahlen():
    """Zahlen des Protokolls wie in rr_protokoll.h, Registeradressen wie im Handbuch, Merker neben denen der HAL"""
    p = P()
    with open(os.path.join(lm.R, '..', 'gemeinsam', 'rr_protokoll.h'), encoding='utf-8') as d:
        h = {n: int(w, 0) for n, w in re.findall(r'^\s*(?:#define )?(RR_\w+)(?: =)? (0x[0-9A-Fa-f]+|\d+)\b', d.read(), re.M)}
    with open(os.path.join(lm.R, 'lader', 'lader.s'), encoding='utf-8') as d:
        text = d.read()
    s = {n: int(w, 0) for n, w in re.findall(r'^(RR_\w+) = (0x[0-9A-F]+|\d+)', text, re.M)}
    p(len(s) == 13 and all(h.get(n) == w for n, w in s.items()), 'verschieden: %s' % {n: (w, h.get(n)) for n, w in s.items() if h.get(n) != w})
    for n, w in (('RR_L_INFO', INFO), ('RR_L_BEGINN', BEGINN), ('RR_L_SCHREIBEN', SCHREIBEN), ('RR_L_ABSCHLUSS', ABSCHLUSS), ('RR_L_START', START), ('RR_L_LESEN', LESEN), ('RR_LADER_FEST', 25)):
        p(h.get(n) == w, n)
    with open(os.path.join(modell.HIER, '..', '..', '..', '..', 'werkzeuge', 's08', 'tests', 'daten', 'register_rm.tsv'), encoding='utf-8') as d:
        rm = {n: int(a, 16) for a, n in re.findall(r'^([0-9A-F]{4})\t(\w+)', d.read(), re.M)}
    with open(os.path.join(lm.R, 'lader', 'lader_reg.inc'), encoding='utf-8') as d:
        eigen = {n: int(a, 16) for n, a in re.findall(r'^(\w+) = (0x[0-9A-F]{4})$', d.read(), re.M)}
    p(eigen and all(rm.get(n) == a for n, a in eigen.items()), 'Register: %s' % {n: (hex(a), rm.get(n)) for n, a in eigen.items() if rm.get(n) != a})
    m = neu()
    for n, w in (('LADER_FENSTER', 5000), ('LADER_MELDEN', 500), ('LADER_ZAHL', 10), ('LADER_M_STUMM', M_STUMM)):
        p(m.sym[n] == w, n)
    p(m.sym['ZP_ENDE'] <= 0x100 and m.sym['ram_code'] + m.sym['ram_ende'] - m.sym['ram_quelle'] < 0x400, 'RAM')
    return p.fehler


def f_ende():
    """Flash-Einstellungen offen, Trimmwert leer, Vektoren auf der Sprungtabelle, Reset auf dem Lader, Lücken mit STOP gefüllt"""
    p = P()
    lader, sym = lm.bauen.baue()
    b = lambda a: lader[a - LADER]                                              # noqa: E731
    w = lambda a: b(a) << 8 | b(a + 1)                                          # noqa: E731
    p(bytes(b(a) for a in range(0xFF6E, 0xFF80)) == b'\xff' * 17 + b'\xfe', 'Flash-Einstellungen')
    p(bytes(b(a) for a in range(0xFFAC, 0xFFB0)) == b'\xff\xff\x01\xff', 'Tafel')
    s = {0xFFD8: 0, 0xFFD0: 3, 0xFFCE: 6, 0xFFCC: 9, 0xFFCA: 12, 0xFFC8: 15, 0xFFC6: 18}
    for a in range(0xFFB0, 0xFFFE, 2):
        p(w(a) == 0x8010 + s.get(a, 21), 'Vektor %04X -> %04X' % (a, w(a)))
    p(w(0xFFFE) == LADER == sym['_lader_start'], 'Resetvektor')
    p(all(b(a) == 0x8E for a in list(range(sym['ende'], 0xFF6E)) + list(range(0xFF80, 0xFFAC))), 'Lücke nicht mit STOP gefüllt')
    return p.fehler


def f_modell():
    """Das Modell rechnet CRC-16 wie das Beispiel des Handbuchs (S. 588) und CRC-32 wie zlib"""
    p = P()
    c = neu().c
    def lauf(ctrl, poly, start, daten):                                         # noqa: E306
        for a, w in list(zip(range(0x3064, 0x3068), poly)) + [(0x3068, ctrl | 2)] + [(0x3060 + i, start) for i in range(4)] + [(0x3068, ctrl)]:
            c._crc(a, w)
        for b in daten:
            c._crc(0x3063, b)
        return bytes(c._crc_lesen(0x3060 + i) for i in range(4))
    p(lauf(0, b'\0\0\x10\x21', 0xFF, b'A' * 256)[2:] == b'\xea\x0b', 'CRC-16')
    p(lauf(0x55, b'\x04\xc1\x1d\xb7', 0xFF, b'123456789') == (0xCBF43926).to_bytes(4, 'little'), 'CRC-32 von 123456789')
    p(lm.crc16(b'123456789') == 0x29B1, 'CRC-16 von 123456789')
    return p.fehler


LAEUFE = [t_start, t_uebergabe, t_fenster, t_merker, t_ungueltig, t_zehn, t_update, t_kurz, t_wiederholung, t_falsch, t_abschluss, t_lesen, t_melden,
          t_mitten_in_meldung, t_gestoert, t_zeichenfehler, t_rauschen, t_verlust, t_takt, t_strom1, t_strom2, t_strom3, t_strom4, t_strom_oft, t_unterspannung,
          t_flashfehler, t_leer, t_crc_baustein, t_schutz, t_pins, t_irrlauf, t_abkuerzung]
FEST = [f_flashbefehle, f_zahlen, f_ende, f_modell]
GEGENPROBEN = {
    'WDOG': t_start, 'EINTRITT': t_irrlauf, 'FUETTERN': t_irrlauf, 'MERKER': t_merker, 'ZAHL': t_zehn, 'STUMM': t_zehn, 'START_ZAHL': t_zehn,
    'CRC16': t_gestoert, 'CRC32': t_ungueltig, 'CRC_HAND': t_crc_baustein, 'CRC_ALLEIN': t_mitten_in_meldung, 'STOERUNG': t_zeichenfehler,
    'FPROT': t_kurz, 'EEPROT': t_update, 'LVD': t_unterspannung, 'PINS': t_pins, 'LAENGE': t_falsch, 'LESEN': t_lesen, 'NAECHSTE': t_falsch,
    'KENNUNG': t_kurz, 'LEER': t_leer, 'RUECKLESEN': t_flashfehler, 'ZURUECK': t_schutz, 'ZUSTAND': t_schutz, 'RAM_FUETTERN': t_kurz, 'HAENGER': t_flashfehler,
}


def arbeite(auftrag):
    global GP
    art, name = auftrag
    t = time.time()
    GP = name if art == 'gegen' else None
    try:
        f = GEGENPROBEN[name] if art == 'gegen' else globals()[name]
        r = f()
        fehler, masse = (r, {}) if isinstance(r, list) else (r.fehler, r.masse)
        return art, name, f.__name__ if art == 'gegen' else f.__doc__, fehler, masse, time.time() - t
    except Exception as e:                                                      # noqa: BLE001  ein Absturz zählt als Fehler, nie als „rot wie verlangt“
        import traceback
        return 'absturz', name, repr(e), [traceback.format_exc(limit=-4)], {}, time.time() - t


def main():
    beginn_ = time.time()
    nur = sys.argv[1:]
    fehler = []
    if set(lm.bauen.schalter()) != set(GEGENPROBEN):
        fehler.append('Gegenproben im Quelltext und im Test verschieden: %s' % sorted(set(lm.bauen.schalter()) ^ set(GEGENPROBEN)))
    auftraege = [('lauf', f.__name__) for f in LAEUFE] + [('gegen', n) for n in GEGENPROBEN] + [('fest', f.__name__) for f in FEST]
    if nur:
        auftraege = [a for a in auftraege if a[1] in nur]
    lang = ('t_fenster', 't_strom', 't_irrlauf', 't_update', 'EINTRITT', 'FUETTERN', 'EEPROT', 't_verlust', 't_abschluss', 't_abkuerzung')
    auftraege.sort(key=lambda a: not a[1].startswith(lang))
    zahl, masse, zeiten = {}, {}, []
    # Ohne maxtasksperchild: Ersatzprozesse entstehen im Faden des Pools, unter Python 3.9 blieb einer davon beim Abzweigen für immer stehen
    with multiprocessing.get_context('fork').Pool(int(os.environ.get('OR_PROZESSE', 2))) as pool:
        for art, name, text, f, m, s in pool.imap_unordered(arbeite, auftraege):
            zahl[art] = zahl.get(art, 0) + 1
            zeiten.append((s, name))
            for k, w in (m if art == 'lauf' else {}).items():
                masse[k] = max(masse.get(k, 0), w)
            if art == 'gegen':
                if f:
                    print('  %-20s ausgebaut: %s wird rot (%s)' % (name, text, f[0][:110]), flush=True)
                else:
                    fehler.append('Gegenprobe %s: %s bleibt grün' % (name, text))
            elif f:
                fehler.append('%s (%s):\n    %s' % (name, text, '\n    '.join(f)))
                print('  %-20s ROT' % name, flush=True)
            else:
                print('  %-20s %s' % (name, text), flush=True)
        pool.close()
        pool.join()
    if nur or 'OR_ZEITEN' in os.environ:
        print(' '.join('%s %.1f' % (n, s) for s, n in sorted(zeiten, reverse=True)[:14]))
    print('Gemessen: ' + ', '.join('%s %s' % (k, w if isinstance(w, int) else '%.1f' % w) for k, w in sorted(masse.items())))
    print('%d Läufe, %d Gegenproben, %d feste Prüfungen in %.0f s, %d Fehler' % (
        zahl.get('lauf', 0), zahl.get('gegen', 0), zahl.get('fest', 0), time.time() - beginn_, len(fehler)))
    for f in fehler:
        print('FEHLER ' + f)
    return 1 if fehler else 0


if __name__ == '__main__':
    sys.exit(main())
