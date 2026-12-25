#!/usr/bin/env python3
"""Prüft das fertige Abbild im Nachbau: Flash-Einstellungen, Start, Anzeige, Ausfall von Leitung und OLED, Watchdog, Stapel."""
import ctypes
import json
import multiprocessing
import os
import random
import re
import sys
import time

import anzeige as k
from geraet import FLASH, Glas, Platine

BAU = k.BAU
ABBILD = open(os.path.join(BAU, 'shot_timer.bin'), 'rb').read()
UPDATE = open(os.path.join(BAU, 'shot_timer_update.bin'), 'rb').read()


def karte(name):
    return {n: int(a, 16) for a, n in re.findall(r'^\s*(?:C:\s*)?([0-9A-F]{8})\s+(\S+)', open(os.path.join(BAU, name)).read(), re.M)}


KARTE, LADER = karte('shot_timer.map'), karte('lader.map')
KARTE['_empfange'] = LADER['_empfange']
BESTAETIGT = ABBILD[:8] + b'bestaet.' + ABBILD[16:]       # so sieht der Flash nach der ersten Frage des ESP aus
INFO = json.load(open(os.path.join(BAU, 'shot_timer.json')))
fehler, geprueft, tiefster, laengster = [], 0, 0xFFFF, 0.0


def pruefe(bedingung, text):
    global geprueft
    geprueft += 1
    if not bedingung:
        fehler.append(text)
        print('  FEHLER:', text)


def neu(art='ssd', adresse=0x3C, dco=1.0, roh=None):
    return Platine(BESTAETIGT if roh is None else roh, KARTE, Glas(art, adresse), dco)


def schluss(p, name, resets=0, verloren=0):
    global tiefster, laengster
    pruefe(not p.verstoesse, '%s: %s' % (name, p.verstoesse[:3]))
    pruefe(len(p.resets) == resets, '%s: Resets %s' % (name, p.resets[:3]))
    pruefe(verloren is None or not p.verloren, '%s: %d Zeichen verloren bei %s' % (name, p.verloren, ['%04X' % a for a in p.verloren_bei[:5]]))
    pruefe(not p.glas.unbekannt, '%s: Befehle, die das OLED nicht kennt: %s' % (name, p.glas.unbekannt[:5]))
    tiefster, laengster = min(tiefster, p.min_sp), max(laengster, p.max_wd)


def zeigt(p, *bild, **mehr):
    return p.glas.bild() == k.glas(k.zeichne(*bild, **mehr))


def rahmen(p, n, *a, baud=9600.0, **m):
    """n Rahmen im Abstand von 100 ms"""
    for _ in range(n):
        p.sende(k.rahmen(*a, **m), baud=baud)
        p.laufe(100)


def abbild():
    pruefe(len(ABBILD) == 16384, 'Länge')
    pruefe(ABBILD[0x3F6E:0x3F7F] == b'\xff' * 17 and ABBILD[0x3F7F] == 0xFE, 'Flash-Einstellungen: Chip offen, nichts geschützt')
    vek = [int.from_bytes(ABBILD[i:i + 2], 'big') for i in range(0x3FB0, 0x4000, 2)]
    pruefe(vek[-1] == LADER['_lader_start'] and set(vek[:-1]) == {LADER['_lader_falle']}, 'Vektoren')
    # Das S19 enthält genau dieselben Bytes und nichts unter 0xC000
    ab = {}
    for z in open(os.path.join(BAU, 'shot_timer.s19')):
        roh = bytes.fromhex(z[2:])
        pruefe(sum(roh) & 0xFF == 0xFF and roh[0] == len(roh) - 1, 'S19-Satz') if sum(roh) & 0xFF != 0xFF else None
        if z[1] == '1':
            ab.update({(roh[1] << 8 | roh[2]) + i: b for i, b in enumerate(roh[3:-1])})
    pruefe(sorted(ab) == list(range(FLASH, 0x10000)) and bytes(ab[a] for a in sorted(ab)) == ABBILD, 'S19 gleich BIN')
    pruefe(UPDATE == ABBILD[:0x3800] and k.KERN.st_datei_gut(UPDATE, len(UPDATE)), 'Update-Datei')


def start_ohne_daten():
    p = neu()
    p.laufe(500)
    pruefe(zeigt(p, k.A_LOGO, drehung=k.EINBAU), 'Logo binnen 0,5 s')
    pruefe(p.f == 16.0 and p.sbr == 104, 'Takt 16 MHz, 9615 Baud')
    p.laufe(9000)
    pruefe(zeigt(p, k.A_LOGO, drehung=k.EINBAU), 'Logo wartet auf die Hauptplatine')
    p.laufe(1200)
    pruefe(zeigt(p, k.A_KEINE, drehung=k.EINBAU), 'Keine Daten')
    schluss(p, 'Start ohne Daten')


def bezug():
    p = neu(adresse=0x3D)
    p.laufe(300)
    rahmen(p, 25, k.HEIZT, laeuft=k.KAFFEE | k.DAMPF)
    pruefe(zeigt(p, k.A_ZUSTAND, k.W_HEIZT, k.KAFFEE | k.DAMPF), 'Heizt')
    rahmen(p, 5, k.BEREIT, laeuft=k.PUMPE | k.FUELLT)
    pruefe(zeigt(p, k.A_ZUSTAND, k.W_FUELLT, k.FUELLT | k.KAFFEE | k.DAMPF), 'Füllt')
    rahmen(p, 55, k.BEREIT)
    pruefe(zeigt(p, k.A_BEREIT), 'Bereit')
    # 31,2 s Bezug. 100 ms nach jedem Rahmen steht die richtige Sekunde da, auch während das Bild ganz neu gesendet wird
    for ds in range(0, 313):
        rahmen(p, 1, k.BEZUG, ds, k.PUMPE)
        if not zeigt(p, k.A_BEZUG, 0, k.PUMPE, ds // 10):
            pruefe(False, 'Bezug, Sekunde %d' % (ds // 10))
    rahmen(p, 19, k.BEREIT, 312, halten_s=2)
    pruefe(zeigt(p, k.A_ENDE, 0, 0, 31), 'Zeit bleibt stehen')
    rahmen(p, 3, k.BEREIT, 312, halten_s=2)
    pruefe(zeigt(p, k.A_BEREIT), 'danach Ruheanzeige')
    rahmen(p, 2, k.DUNKEL)
    pruefe(not p.glas.an, 'Maschine aus: Glas aus')
    rahmen(p, 2, k.FEHLER)
    pruefe(zeigt(p, k.A_FEHLER), 'Fehler')
    schluss(p, 'Bezug')


def gewicht():
    p = neu()
    p.laufe(300)
    rahmen(p, 5, k.BEZUG, 0, k.PUMPE | k.KAFFEE)
    # Das Gewicht wächst auch innerhalb einer Sekunde, 100 ms nach dem Rahmen steht es da
    for ds in range(0, 300, 4):
        g = ds * 194 // 296
        rahmen(p, 1, k.BEZUG, ds, k.PUMPE | k.KAFFEE, halten_s=k.GEWICHT + g)
        pruefe(zeigt(p, k.A_BEZUG, 0, 0, ds // 10, gramm=g), 'Gewicht %d g bei %d' % (g, ds))
    # Waage weg: Symbole. ESP ohne Waage: ebenso, die Haltezeit ist kein Gewicht
    for halten in (0, 1, 20, 60):
        rahmen(p, 2, k.BEZUG, 300, k.PUMPE, halten_s=halten)
        pruefe(zeigt(p, k.A_BEZUG, 0, k.PUMPE | k.KAFFEE, 30), 'Bezug ohne Gewicht, Haltezeit %d' % halten)
    rahmen(p, 2, k.BEZUG, 301, k.PUMPE, halten_s=k.GEWICHT + 26)
    rahmen(p, 19, k.BEREIT, 312, halten_s=2)
    pruefe(zeigt(p, k.A_ENDE, 0, 0, 31), 'danach nur die Zeit')
    rahmen(p, 60, k.BEREIT, 312, halten_s=2)
    pruefe(zeigt(p, k.A_BEREIT), 'danach Ruheanzeige')
    schluss(p, 'Gewicht')


def gewicht_takt():
    # Der Takt der Hauptplatine: ein Byte je 10 ms, alle 200 ms ein Rahmen, jeder mit neuer Zeit und neuem Gewicht
    p = neu()
    p.laufe(300)
    for i in range(65):
        for b in k.rahmen(k.BEZUG, i * 23, k.PUMPE, halten_s=k.GEWICHT + (194 - 3 * i)):
            p.sende(bytes([b]))
            p.laufe(10)
        p.laufe(80)
        if i > 2:
            pruefe(zeigt(p, k.A_BEZUG, 0, 0, i * 23 // 10, gramm=194 - 3 * i), 'Gewicht im Takt der Hauptplatine, Rahmen %d' % i)
    pruefe(p.empfangen == 65 * 12, 'Gewicht im Takt der Hauptplatine: %d Zeichen angekommen' % p.empfangen)
    schluss(p, 'Gewicht im Takt der Hauptplatine')


def gewicht_flut():
    # Rahmen ganz ohne Pause: Drei Ziffern Zeit und drei Ziffern Gewicht zeichnen dauert länger, als der Puffer reicht. Kein Zeichen bleibt am
    # Empfänger liegen, und der nächste Rahmen nach der Flut stimmt
    p = neu()
    p.laufe(190)
    for i in range(6 * 80):
        p.sende(k.rahmen(k.BEZUG, i * 5, k.PUMPE, halten_s=k.GEWICHT + i % 195))
    p.laufe(6300)
    pruefe(p.empfangen == 6 * 80 * 12, 'Gewicht im Dauerstrom: %d Zeichen angekommen' % p.empfangen)
    rahmen(p, 1, k.BEZUG, 2400, k.PUMPE, halten_s=k.GEWICHT + 90)
    pruefe(zeigt(p, k.A_BEZUG, 0, 0, 240, gramm=90), 'Gewicht nach dem Dauerstrom: Bild')
    schluss(p, 'Gewicht im Dauerstrom')


def sprachen():
    p = neu()
    p.laufe(300)
    rahmen(p, 25, k.HEIZT, laeuft=k.KAFFEE)
    pruefe(zeigt(p, k.A_ZUSTAND, k.W_HEIZT, k.KAFFEE), 'ohne Sprache: Deutsch')
    for nr in (*k.SPRACHEN, k.DEUTSCH):
        # Das Wort wechselt mit dem Rahmen der Sprache, ohne dass sich am Zustand etwas ändert
        p.sende(k.sprache(nr))
        p.laufe(100)
        pruefe(zeigt(p, k.A_ZUSTAND, k.W_HEIZT, k.KAFFEE, sprache=nr), 'Sprache %d' % nr)
        rahmen(p, 3, k.HEIZT, laeuft=k.KAFFEE)
        pruefe(zeigt(p, k.A_ZUSTAND, k.W_HEIZT, k.KAFFEE, sprache=nr), 'Sprache %d bleibt' % nr)
        for lage, wort in ((k.SPUELT, k.W_SPUELT), (k.ENTKALKT, k.W_ENTKALKT), (k.VORBRUEHEN, k.W_VORBRUEHEN)):
            rahmen(p, 2, lage, laeuft=k.PUMPE)
            pruefe(p.glas.bild() in [k.glas(k.zeichne(k.A_ZUSTAND, wort, k.PUMPE | h, sprache=nr)) for h in (0, k.KAFFEE)], 'Sprache %d, Lage %d' % (nr, lage))
        rahmen(p, 2, k.HEIZT, laeuft=k.KAFFEE)
    # Ein Rahmen mit der Sprache ist kein Lebenszeichen
    for _ in range(25):
        p.sende(k.sprache(k.ENGLISH))
        p.laufe(100)
    pruefe(zeigt(p, k.A_KEINE, sprache=k.ENGLISH), 'nur Sprache: Keine Daten')
    schluss(p, 'Sprachen')


def vorwaermen():
    p = neu()
    p.laufe(300)
    rahmen(p, 25, k.HEIZT, laeuft=k.KAFFEE | k.DAMPF)
    # Beim Vorwärmen läuft die Restzeit herunter, das Nachheizen eines Kessels ändert daran nichts
    for i, s in enumerate(range(3600, 0, -211)):
        rahmen(p, 2, k.HEIZT, k.REST | s, laeuft=(0, k.KAFFEE, k.DAMPF)[i % 3])
        pruefe(zeigt(p, k.A_VORWAERMEN, k.W_VORWAERMEN, 0, s), 'Vorwärmen, noch %d s' % s)
    for nr in k.SPRACHEN:
        p.sende(k.sprache(nr))
        p.laufe(100)
        for s in (338, k.OHNE_REST):
            rahmen(p, 2, k.HEIZT, k.REST | s)
            pruefe(zeigt(p, k.A_VORWAERMEN, k.W_VORWAERMEN, 0, s, sprache=nr), 'Vorwärmen, Sprache %d, %d s' % (nr, s))
    p.sende(k.sprache(k.DEUTSCH))
    rahmen(p, 60, k.HEIZT, k.REST | 9)
    rahmen(p, 2, k.HEIZT, laeuft=k.KAFFEE)
    pruefe(zeigt(p, k.A_ZUSTAND, k.W_HEIZT, k.KAFFEE), 'Rückfall: Heizt')
    rahmen(p, 5, k.BEZUG, 270, k.PUMPE)
    rahmen(p, 5, k.HEIZT, k.REST | 90, halten_s=1)
    pruefe(zeigt(p, k.A_ENDE, 0, 0, 27), 'nach dem Bezug steht die Zeit')
    rahmen(p, 8, k.HEIZT, k.REST | 89, halten_s=1)
    pruefe(zeigt(p, k.A_VORWAERMEN, k.W_VORWAERMEN, 0, 89), 'dann wieder die Restzeit')
    schluss(p, 'Vorwärmen')
    # Rahmen ohne Pause, jeder mit einer anderen Restzeit: das größte Bild, und kein Zeichen geht verloren
    p = neu()
    p.laufe(190)
    for i in range(6 * 80):
        p.sende(k.rahmen(k.HEIZT, k.REST | 3600 - i * 7))
    p.laufe(6300)
    pruefe(p.empfangen == 6 * 80 * 12, 'Vorwärmen im Dauerstrom: %d Zeichen angekommen' % p.empfangen)
    pruefe(zeigt(p, k.A_VORWAERMEN, k.W_VORWAERMEN, 0, 3600 - (6 * 80 - 1) * 7), 'Vorwärmen im Dauerstrom: Bild')
    schluss(p, 'Vorwärmen im Dauerstrom')


def dauerstrom():
    # Rahmen ohne jede Pause, 80 je Sekunde: Geht beim Zeichnen oder Senden ein Zeichen verloren, ist irgendwo zu lange nicht abgeholt worden
    p = neu()
    p.laufe(190)
    for i in range(12 * 80):
        p.sende(k.rahmen(k.BEZUG, i * 5))
    p.laufe(12500)
    pruefe(p.empfangen == 12 * 80 * 12, 'Dauerstrom: %d Zeichen angekommen' % p.empfangen)
    pruefe(zeigt(p, k.A_BEZUG, 0, 0, (12 * 80 - 1) * 5 // 10), 'Dauerstrom: Bild')
    schluss(p, 'Dauerstrom')


def leitung_ab():
    p = neu()
    p.laufe(300)
    rahmen(p, 3, k.BEZUG, 100)
    p.laufe(1700)
    pruefe(zeigt(p, k.A_BEZUG, 0, 0, 10), 'kurze Lücke: Zeit bleibt')
    p.laufe(400)
    pruefe(zeigt(p, k.A_KEINE), 'Leitung ab: Keine Daten')
    # Nur Störungen auf der Leitung, dann wieder Daten
    z = random.Random(3)
    p.sende(bytes(z.randrange(256) for _ in range(700)))
    p.laufe(800)
    pruefe(zeigt(p, k.A_KEINE), 'Störungen ändern nichts')
    rahmen(p, 2, k.BEZUG, 137)
    pruefe(zeigt(p, k.A_BEZUG, 0, 0, 13), 'Leitung wieder da: Zeit stimmt sofort')
    schluss(p, 'Leitung ab')


def baud():
    for dco in (0.98, 1.02):
        for b in (9500.0, 9700.0):
            p = neu(dco=dco)
            p.laufe(300)
            rahmen(p, 12, k.BEZUG, 55, baud=b)
            pruefe(zeigt(p, k.A_BEZUG, 0, 0, 5), 'Takt %.2f, %d Baud' % (dco, b))
            schluss(p, 'Baudrate')


def einstellungen():
    p = neu('sh')
    p.laufe(300)
    rahmen(p, 5, k.BEZUG, 270, sh1106=1)  # neu einstellen und das ganze Glas löschen dauert gut 0,3 s
    p.glas.unbekannt.clear()             # vor dem ersten Rahmen spricht der Chip es als SSD1306 an
    pruefe(zeigt(p, k.A_BEZUG, 0, 0, 27), 'SH1106 nach Umstellung')
    for d in range(1, 4):
        rahmen(p, 2, k.BEZUG, 270, sh1106=1, drehung=d)
        pruefe(zeigt(p, k.A_BEZUG, 0, 0, 27, drehung=d), 'Drehung %d' % d)
    rahmen(p, 2, k.BEZUG, 270, sh1106=1, mitte_x=-6, mitte_y=3)
    pruefe(zeigt(p, k.A_BEZUG, 0, 0, 27, dx=-6, dy=3), 'Mitte verschoben')
    for h, soll in ((0, 0), (50, 127), (100, 255)):
        rahmen(p, 2, k.BEZUG, 270, sh1106=1, helligkeit=h)
        pruefe(p.glas.kontrast == soll, 'Helligkeit %d' % h)
    schluss(p, 'Einstellungen')
    # Falsch eingestellter Controller: nichts geht kaputt, zurückstellen genügt
    p = neu()
    p.laufe(300)
    rahmen(p, 5, k.BEZUG, 270, sh1106=1)
    p.glas.unbekannt.clear()
    p.glas.wartet = None
    rahmen(p, 5, k.BEZUG, 270)
    pruefe(zeigt(p, k.A_BEZUG, 0, 0, 27), 'zurück auf SSD1306')
    schluss(p, 'Controller zurückgestellt')


def oled_weg():
    p = neu()
    p.glas.da = False
    p.laufe(300)
    rahmen(p, 25, k.BEREIT)
    pruefe(not p.resets, 'ohne OLED kein Reset')
    p.glas.da = True
    p.glas.strom_an()
    rahmen(p, 24, k.BEREIT)
    pruefe(zeigt(p, k.A_BEREIT), 'OLED erscheint: Bild kommt')
    # Bricht mitten in der Übertragung weg und kommt mit leerem Speicher zurück
    p.sende(k.rahmen(k.BEZUG, 88))
    p.laufe(20)
    p.glas.da = False
    rahmen(p, 5, k.BEZUG, 88)
    p.glas.da = True
    p.glas.strom_an()
    rahmen(p, 14, k.BEZUG, 99)
    pruefe(zeigt(p, k.A_BEZUG, 0, 0, 9), 'OLED kam zurück')
    # Reset mitten im Byte: Das OLED hält SDA fest, bis es 9 Takte gesehen hat
    p.glas.haelt_sda = 9
    rahmen(p, 16, k.BEZUG, 170)
    pruefe(zeigt(p, k.A_BEZUG, 0, 0, 17) and not p.glas.haelt_sda, 'festgehaltene Leitung befreit')
    # Störung verstellt das OLED: nach höchstens 10 s wieder richtig
    p.glas.ram[2][50:70] = b'\xff' * 20
    p.glas.kontrast, p.glas.an = 3, False
    rahmen(p, 105, k.BEZUG, 175)
    pruefe(zeigt(p, k.A_BEZUG, 0, 0, 17) and p.glas.kontrast == 204, 'verstelltes OLED geheilt')
    schluss(p, 'OLED weg')


def haenger():
    p = neu()
    p.laufe(300)
    rahmen(p, 3, k.BEREIT)

    def haengt(q):                       # Programm läuft im Kreis, ohne den Watchdog zu bedienen
        q.pc = KARTE['_st_falle']
        q.haken.clear()
    p.haken[KARTE['_st_leerlauf']] = haengt
    p.laufe(450)
    pruefe(not p.resets, 'noch kein Reset')
    p.laufe(100)
    pruefe(len(p.resets) == 1 and p.resets[0][1] == 'Watchdog', 'Watchdog greift nach 0,5 s: %s' % p.resets)
    rahmen(p, 30, k.BEREIT)
    pruefe(zeigt(p, k.A_BEREIT), 'nach dem Reset wieder da')
    schluss(p, 'Hänger', resets=1, verloren=None)


# ------------------------------------------------------------------ Update über die blaue Ader
def esp(p, datei=None, hoechstens=90, stoere=None, ms0=0xFFFFF000):
    """Der Sender des ESP (gemeinsam/st_sender.c) am Nachbau. stoere(nr, Rahmen) darf ihn verändern oder mit None verschlucken.
    Die Uhr läuft dabei über. Rückgabe: Ergebnis"""
    s, aus, nr, anfang = k.Sender(), (ctypes.c_uint8 * 517)(), 0, p.us()

    def ms():
        return int((p.us() - anfang) / 1000) + ms0 & 0xFFFFFFFF
    if datei is None:
        k.KERN.st_sender_frage(ctypes.byref(s), ms())
    else:
        k.KERN.st_sender_start(ctypes.byref(s), datei, len(datei), ms())
    echo = []
    while not s.ergebnis and p.us() - anfang < hoechstens * 1e6:
        n = k.KERN.st_sender_takt(ctypes.byref(s), ms(), aus)
        if n:
            roh = bytes(aus[:n])
            if stoere:
                roh = stoere(nr, roh)
            nr += 1
            if roh:
                p.sende(roh)
                echo = [(t, b) for t, b, _ in p.rx]
        p.laufe(5)
        da = [e for e in echo if e[0] <= p.us()]
        echo = echo[len(da):]
        for _, b in sorted(da + p.antworten(), key=lambda x: x[0]):
            k.KERN.st_sender_byte(ctypes.byref(s), 0 if b is None else b, ms())
    p.laufe(300)
    return s


def blind(p, datei, runden=2, takt=10.0, leer=0, verliert=None, ms0=0xFFFFF000):
    """Der blinde Sender, Bytes im Takt der Hauptplatine (ms). leer: jeder wievielte Takt ohne Byte bleibt. verliert(nr): dieses Byte kommt nicht an"""
    s, nr, i, anfang, stand = k.Blind(), 0, 0, p.us(), []
    pruefe(k.KERN.st_blind_start(ctypes.byref(s), datei, len(datei), runden, ms0), 'blind: Datei angenommen')
    while s.laeuft and p.us() - anfang < 900e6:
        i += 1
        b = -1 if leer and i % leer == 0 else k.KERN.st_blind_byte(ctypes.byref(s), int((p.us() - anfang) / 1000) + ms0 & 0xFFFFFFFF)
        if b >= 0:
            nr += 1
            if not (verliert and verliert(nr)):
                p.sende(bytes([b]))
        stand.append(s.fortschritt)
        p.laufe(takt)
    pruefe(stand == sorted(stand) and s.fortschritt == 100, 'blind: Fortschritt steigt bis 100')
    p.laufe(1500)
    return (p.us() - anfang) / 1e6


def andere(version, bei=0x1000):
    """Dasselbe Programm mit anderer Version und ein paar anderen Füllbytes"""
    d = bytearray(UPDATE)
    d[6:8] = version.to_bytes(2, 'big')
    d[0x3700:0x3704] = b'\x8e\x9d\x8e\x9d'
    d[4:6] = k.KERN.st_crc(bytes(d[16:]), len(d) - 16).to_bytes(2, 'big')
    return bytes(d)


def frage():
    p = neu(roh=ABBILD)                     # frisch über CN3 beschrieben
    p.laufe(2500)
    pruefe(not p.glas.an, 'unbestätigt: Lader wartet 3 s')
    p.laufe(1200)
    pruefe(zeigt(p, k.A_LOGO, drehung=k.EINBAU), 'dann startet das Programm')
    s = esp(p)
    pruefe((s.ergebnis, s.von, s.version, s.pruefsumme) == (k.S_FERTIG, 1, INFO['version'], int(INFO['pruefsumme'], 16)), 'Antwort auf die Frage')
    pruefe(bytes(p.ab.roh) == BESTAETIGT and len(p.resets) == 1, 'bestätigt, ein Neustart')
    s = esp(p)
    pruefe(s.ergebnis == k.S_FERTIG and len(p.resets) == 1, 'zweite Frage: kein Neustart mehr')
    p.einschalten()
    p.laufe(500)
    pruefe(zeigt(p, k.A_LOGO, drehung=k.EINBAU), 'ab jetzt sofort das Logo')
    schluss(p, 'Frage', resets=1, verloren=None)


def update():
    neu_ = andere(7)
    p = neu()
    p.laufe(300)
    rahmen(p, 25, k.BEREIT)
    pruefe(esp(p, UPDATE).ergebnis == k.S_SCHON_DA and not p.resets, 'schon da')
    pruefe(esp(p, UPDATE[:-1]).ergebnis == k.S_DATEI, 'beschädigte Datei abgelehnt')
    bilder = []
    t = p.us()
    s = esp(p, neu_, stoere=lambda nr, r: (bilder.append(zeigt(p, k.A_ZUSTAND, k.W_UPDATE)), r)[1])
    pruefe(s.ergebnis == k.S_FERTIG and s.version == 7, 'Update: Ergebnis %d, Version %d' % (s.ergebnis, s.version))
    print('      Update dauert %.0f s' % ((p.us() - t) / 1e6))
    pruefe(all(bilder[2:29]), '„Update“ steht währenddessen da')
    pruefe(bytes(p.ab.roh) == neu_[:8] + b'bestaet.' + neu_[16:] + ABBILD[0x3800:], 'Flash genau die neue Datei, Lader unverändert')
    rahmen(p, 25, k.BEZUG, 270)
    pruefe(zeigt(p, k.A_BEZUG, 0, 0, 27), 'neues Programm zeigt an')
    schluss(p, 'Update', resets=len(p.resets), verloren=None)
    pruefe(len(p.resets) == 3, 'Resets beim Update: %s' % p.resets)


def falsche_nummer():
    # Gültiger Rahmen, unmögliche Sektornummer: ab 128 läuft Nummer x 512 über 16 Bit. Der Lader muss ablehnen und nichts anfassen
    p = neu(roh=ABBILD[:0x100] + bytes([ABBILD[0x100] ^ 1]) + ABBILD[0x101:])     # kaputtes Programm: Der Lader bleibt da
    p.laufe(300)

    def rahmen_(kopf):
        p.antworten()
        p.sende(kopf + k.KERN.st_crc(kopf, len(kopf)).to_bytes(2, 'big'))
        p.laufe(700)
        return [b for _, b in p.antworten()]
    a = rahmen_(bytes([0xA5, 0x4C, 2, 0x16]) + UPDATE[2:8])
    pruefe(a[:3] == [0x5A, 2, 0], 'Auftrag angenommen: %s' % a)
    vorher, befehle = bytes(p.ab.roh), p.nvm_zahl
    for nr in (28, 127, 128, 155, 255):
        a = rahmen_(bytes([0xA5, 0x53, nr]) + bytes(range(256)) * 2)
        pruefe(a[:4] == [0x5A, 2, 4, nr], 'Sektor %d abgelehnt: %s' % (nr, a[:4]))
    pruefe(bytes(p.ab.roh) == vorher and p.nvm_zahl == befehle, 'Flash unberührt')
    pruefe(esp(p, UPDATE).ergebnis == k.S_FERTIG, 'danach geht ein richtiges Update')
    schluss(p, 'falsche Nummer', resets=len(p.resets), verloren=None)


def update_blind(fall):
    neu_ = andere(5)
    p = neu(dco={'langsam': 0.98, 'schnell': 1.02}.get(fall, 1.0))
    p.laufe(300)
    z = random.Random(8)
    # verlust: rund jeder siebte Sektor einer Runde geht verloren
    dauer = blind(p, neu_, runden=3 if fall == 'verlust' else 2, verliert=(lambda nr: z.random() < 0.0003) if fall == 'verlust' else None)
    print('      blind, %s: %.0f s' % (fall, dauer))
    pruefe(bytes(p.ab.roh) == neu_[:8] + b'bestaet.' + neu_[16:] + ABBILD[0x3800:], 'blind, %s: neue Datei samt Bestätigung im Flash, Lader unverändert' % fall)
    rahmen(p, 25, k.BEZUG, 270)
    pruefe(zeigt(p, k.A_BEZUG, 0, 0, 27), 'blind, %s: neues Programm zeigt an' % fall)
    schluss(p, 'blind, %s' % fall, resets=len(p.resets), verloren=None)


def update_gestoert():
    neu_ = andere(3)
    z = random.Random(5)

    def stoere(nr, r):                       # jeder fünfte Rahmen fehlt oder ist beschädigt
        if z.random() < 0.1:
            return None
        if z.random() < 0.1:
            r = bytearray(r)
            r[z.randrange(len(r))] ^= 1 << z.randrange(8)
        return bytes(r)
    p = neu(dco=1.015)
    p.laufe(300)
    s = esp(p, neu_, stoere=stoere)
    pruefe(s.ergebnis == k.S_FERTIG and p.ab.roh[:8] == neu_[:8], 'gestörte Leitung: Ergebnis %d' % s.ergebnis)
    schluss(p, 'gestört', resets=len(p.resets), verloren=None)


def stromausfall(wann):
    neu_ = andere(4)
    # 1. Löschen des Kopfs, mitten in Sektor 0, mitten im Programm, letzter Befehl: der Kopf
    bei = wann
    if isinstance(wann, str):
        probe = neu()
        probe.laufe(300)
        esp(probe, neu_)
        bei = probe.nvm_zahl - 1 + {'ende-1': -1, 'ende': 0, 'ende+1': 1}[wann]   # der letzte Befehl vermerkt „bestätigt“
    p = neu()
    p.laufe(300)
    p.strom_weg_bei = bei
    s = esp(p, neu_)
    if s.ergebnis != k.S_FERTIG:             # bis zu drei Anläufe darf der Sender brauchen, dann drückt man noch einmal auf Update
        s = esp(p, neu_)
    gut = s.ergebnis in (k.S_FERTIG, k.S_SCHON_DA) and p.ab.roh[:8] == neu_[:8] and p.ab.roh[16:0x3800] == neu_[16:]
    pruefe(gut and p.ab.roh[0x3800:] == ABBILD[0x3800:], 'Strom weg bei Flash-Befehl %d: Ergebnis %d' % (bei, s.ergebnis))
    pruefe(not p.verstoesse, 'Strom weg bei %d: %s' % (bei, p.verstoesse[:3]))


def kaputtes_programm():
    # Programm hängt sich sofort auf: Nach fünf Abstürzen bleibt der Lader stehen und nimmt ein neues an
    roh = bytearray(BESTAETIGT)
    a = KARTE['_st_haupt'] - FLASH
    roh[a:a + 2] = b'\x20\xfe'               # bra *
    roh[4:6] = k.KERN.st_crc(bytes(roh[16:0x3800]), 0x3800 - 16).to_bytes(2, 'big')
    p = neu(roh=bytes(roh))
    p.laufe(4000)
    pruefe(len(p.resets) == 5, 'fünf Abstürze, dann Ruhe: %d' % len(p.resets))
    pruefe(esp(p, UPDATE).ergebnis == k.S_FERTIG, 'Rettung nach Abstürzen')
    # Unvollständiges Programm: Lader bleibt da
    roh = bytearray(BESTAETIGT)
    roh[0x2000] ^= 1
    p = neu(roh=bytes(roh))
    p.laufe(1000)
    pruefe(not p.glas.an and esp(p, UPDATE).ergebnis == k.S_FERTIG, 'Rettung bei falscher Prüfsumme')
    # Update angefangen, dann hört der ESP auf: nach 30 s läuft wieder das alte Programm, denn geschrieben wurde noch nichts
    p = neu()
    p.laufe(300)
    esp(p, andere(9), stoere=lambda nr, r: r if nr < 2 else None, hoechstens=2)
    p.laufe(32000)
    pruefe(zeigt(p, k.A_KEINE, drehung=k.EINBAU) or zeigt(p, k.A_LOGO, drehung=k.EINBAU), 'abgebrochen: altes Programm läuft')
    schluss(p, 'abgebrochen', resets=len(p.resets), verloren=None)


BLIND = ('glatt', 'langsam', 'schnell', 'verlust')
STROM_WEG = (1, 2, 3, 40, 700, 'ende-1', 'ende', 'ende+1')


def lauf(auftrag):
    """Eine Prüfung in einem eigenen Prozess, Ergebnis samt eigener Zähler"""
    global geprueft, tiefster, laengster
    name, a = auftrag
    fehler.clear()
    geprueft, tiefster, laengster = 0, 0xFFFF, 0.0
    t = time.time()
    globals()[name](*a)
    return name + ''.join(' %s' % x for x in a), list(fehler), geprueft, tiefster, laengster, time.time() - t


if __name__ == '__main__':
    namen = ('kaputtes_programm', 'update', 'update_gestoert', 'falsche_nummer', 'abbild', 'start_ohne_daten', 'bezug', 'gewicht', 'gewicht_takt', 'gewicht_flut', 'sprachen', 'vorwaermen', 'dauerstrom', 'leitung_ab', 'baud', 'einstellungen',
             'oled_weg', 'haenger', 'frage')
    auftraege = [('stromausfall', (b,)) for b in STROM_WEG] + [('update_blind', (f,)) for f in BLIND] + [(n, ()) for n in namen]
    if sys.argv[1:]:
        auftraege = [a for a in auftraege if a[0] in sys.argv[1:]]
    alle, zahl = [], 0
    with multiprocessing.get_context('fork').Pool(int(os.environ.get('GLEICHZEITIG', min(6, os.cpu_count() or 1)))) as pool:
        for name, f, n, sp, wd, dauer in pool.imap_unordered(lauf, auftraege):
            print('%s  %-20s %5.1f s' % ('ROT ' if f else 'gut ', name, dauer), flush=True)
            alle, zahl, tiefster, laengster = alle + f, zahl + n, min(tiefster, sp), max(laengster, wd)
    fehler, geprueft = alle, zahl
    stapel = 0x837 - tiefster
    if tiefster != 0xFFFF:
        pruefe(stapel + 32 <= INFO['stapel_platz'], 'Stapel: %d von %d Byte' % (stapel, INFO['stapel_platz']))
        pruefe(laengster < 250e3, 'Watchdog erst nach %.0f ms bedient' % (laengster / 1000))
    print('%d Prüfungen, %d Fehler. Stapel %d von %d Byte, Watchdog längstens nach %.0f von 500 ms bedient' %
          (geprueft, len(fehler), stapel, INFO['stapel_platz'], laengster / 1000))
    sys.exit(bool(fehler))
