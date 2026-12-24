#!/usr/bin/env python3
"""Spielt bdm_lesen.py --trocken in allen Szenarien durch und prüft Ende, Meldung und Dateien.
Aufruf: skript_test.py [Szenario …]"""
import concurrent.futures
import hashlib
import importlib.util
import os
import pathlib
import pty
import re
import subprocess
import sys
import tempfile
import threading
import time
import tty

TEST = pathlib.Path(__file__).resolve().parent
SKRIPT = TEST.parent / "bdm_lesen.py"
GUT, GESPERRT, UNKLAR, WEG = 0, 2, 3, 4
# Szenario: (Ende, Text in der Ausgabe, Ordnerzusatz)
FAELLE = {
    "offen": (GUT, "beide Durchgänge gleich", ""),
    "usb": (GUT, "beide Durchgänge gleich", ""),
    "register": (GUT, "nur reservierte Bits", ""),
    "ecc": (GUT, "selbst korrigiert", ""),
    "gesperrt": (GESPERRT, "GESPERRT", "_GESPERRT"),
    "leer": (UNKLAR, "fast nur FF", "_UNKLAR"),
    "unklar": (UNKLAR, "kein Abbild", "_UNKLAR"),
    "bitfehler": (UNKLAR, "9234: ", "_UNKLAR"),
    "bitfehler2": (UNKLAR, "C3C1: ", "_UNKLAR"),
    "eeprom2": (UNKLAR, "3142: ", "_UNKLAR"),
    "vektor": (UNKLAR, "Resetvektor 01", "_UNKLAR"),
    "reset": (UNKLAR, "meldet nicht mehr C8", "_UNKLAR"),
    "laeuft": (WEG, "Originalsoftware läuft", "_UNKLAR"),
    "kein_chip": (WEG, "antwortet nicht auf SYNC", "_UNKLAR"),
    "leitung_low": (WEG, "BKGD steigt nicht", "_UNKLAR"),
    "bruecke": (WEG, "Brücke steckt noch", "_UNKLAR"),
    "neustart": (WEG, "zwischendurch neu gestartet", "_UNKLAR"),
    "ohne_bruecke": (WEG, "Die Brücke fehlte", "_UNKLAR"),
}


def inhalt():
    """Der Speicher des nachgebildeten Chips, hier unabhängig vom C-Quelltext gerechnet (test/s08_modell.c)."""
    flash = bytearray((i * 7 ^ i >> 5 ^ 0x5A) & 0xFF for i in range(32768))
    flash[0x7000:0x7F00] = b"\xff" * 0xF00
    for i in range(0x7FB0, 0x8000, 2):
        flash[i], flash[i + 1] = 0x80 + i % 0x40, i * 3 & 0xFF
    flash[0x7F7C:0x7F80] = b"\xff\xff\xff\xfe"
    return bytes(flash), bytes(255 - i for i in range(256))


def pruefe(szenario):
    ende, text, zusatz = FAELLE[szenario]
    fehler = []
    with tempfile.TemporaryDirectory() as ziel:
        e = subprocess.run([sys.executable, str(SKRIPT), "--trocken", "--szenario", szenario, "--ziel", ziel],
                           capture_output=True, text=True, timeout=50)
        if e.returncode != ende:
            fehler.append(f"Ende {e.returncode} statt {ende}")
        if text not in e.stdout:
            fehler.append(f"„{text}“ fehlt")
        if "Traceback" in e.stderr:
            fehler.append(e.stderr[-300:])
        ordner = list(pathlib.Path(ziel).iterdir())
        if len(ordner) != 1 or not re.fullmatch(r"TROCKEN_[\d-]+_\d{6}" + zusatz, ordner[0].name):
            return szenario, fehler + [f"Ordner {[o.name for o in ordner]}"]
        o = ordner[0]
        namen = {d.name for d in o.iterdir()}
        summen = dict(reversed(z.split("  ")) for z in (o / "SHA256SUMS").read_text().splitlines())
        if set(summen) | {"SHA256SUMS"} != namen:
            fehler.append("SHA256SUMS unvollständig")
        fehler += [f"Summe {n}" for n, s in summen.items() if hashlib.sha256((o / n).read_bytes()).hexdigest() != s]
        protokoll = (o / "protokoll.txt").read_text()
        if "TROCKENLAUF" not in protokoll or " VERBINDEN" not in protokoll and szenario != "ohne_bruecke":
            fehler.append("Protokoll unvollständig")
        if ende == GUT:
            flash, eeprom = inhalt()
            if szenario == "register":
                flash = flash[:0x7F7F] + b"\xc2" + flash[0x7F80:]
            if (o / "flash.bin").read_bytes() != flash or (o / "eeprom.bin").read_bytes() != eeprom:
                fehler.append("Abbild falsch")
            speicher = {}
            for z in (o / "original.s19").read_text().split():
                roh = bytes.fromhex(z[2:])
                if sum(roh) & 0xFF != 0xFF:
                    fehler.append("S19-Prüfsumme")
                if z.startswith("S1"):
                    speicher.update({int.from_bytes(roh[1:3], "big") + i: b for i, b in enumerate(roh[3:-1])})
            if speicher != {**{0x8000 + i: b for i, b in enumerate(flash)}, **{0x3100 + i: b for i, b in enumerate(eeprom)}}:
                fehler.append("S19 falsch")
        elif namen & {"flash.bin", "eeprom.bin", "original.s19"}:
            fehler.append("Abbild trotz Abbruch als gut gespeichert")
        if szenario == "gesperrt" and "BLOCK" in protokoll:
            fehler.append("nach „gesperrt“ weitergelesen")
    return szenario, fehler


def seriell():
    """Dieselbe Strecke über eine echte serielle Schnittstelle (Pseudoterminal) statt über Pipes."""
    try:
        import serial  # noqa: F401
    except ImportError:
        return "seriell", ["pyserial fehlt: mit dem Python der ESP-IDF starten"]
    spec = importlib.util.spec_from_file_location("bdm_lesen", SKRIPT)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    haupt, neben = pty.openpty()
    tty.setraw(neben)
    p = subprocess.Popen([str(TEST / "build/leser_host"), "usb"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def hin():
        try:
            while d := os.read(haupt, 4096):
                p.stdin.write(d)
                p.stdin.flush()
        except (OSError, ValueError):
            pass

    def her():
        for z in p.stdout:
            for i in range(0, len(z), 37):  # in Stücken, wie über USB
                os.write(haupt, z[i : i + 37])
                time.sleep(0.0005)

    for f in (hin, her):
        threading.Thread(target=f, daemon=True).start()
    fehler = []
    # Das Pseudo-Terminal hat keine Steuerleitungen, also hier nachgebildet: Beim Öffnen sind beide an (macOS).
    # DTR aus bei RTS an startet den ESP neu, das darf nie anliegen.
    leitung, neustart = {"dtr": True, "rts": True}, []

    def stellen(name):
        def f(s):
            leitung[name] = getattr(s, f"_{name}_state")
            if leitung["rts"] and not leitung["dtr"]:
                neustart.append(name)
        return f

    import serial
    serial.Serial._update_dtr_state, serial.Serial._update_rts_state = stellen("dtr"), stellen("rts")
    weg = m.Seriell(os.ttyname(neben))
    if neustart or leitung != {"dtr": False, "rts": False}:
        fehler.append("Öffnen startet den ESP neu")
    l = m.Leser(weg, [], True)
    l.kennung = l.frage("HALLO")["kennung"]
    if l.frage("VERBINDEN")["urteil"] != "OFFEN":
        fehler.append("keine Verbindung")
    gelesen = b"".join(bytes.fromhex(l.frage(f"BLOCK F {a:04X} 128")["daten"]) for a in range(0, 4096, 128))
    if gelesen != inhalt()[0][:4096]:
        fehler.append("Daten falsch")
    if l.usb_wiederholt == 0:
        fehler.append("Störungen nicht nachgestellt")
    weg.zu()
    p.kill()
    return "seriell", fehler


wahl = sys.argv[1:] or [*FAELLE, "seriell"]
subprocess.run(["make", "-s", "-C", str(TEST), "build/leser_host"], check=True)
schlecht = 0
with concurrent.futures.ThreadPoolExecutor(3) as pool:
    for name, fehler in pool.map(lambda s: seriell() if s == "seriell" else pruefe(s), wahl):
        schlecht += bool(fehler)
        print(f"{'ROT  ' if fehler else 'ok   '} {name} {'; '.join(fehler)}".rstrip())
print(f"{len(wahl)} Szenarien, {schlecht} Fehler")
sys.exit(schlecht != 0)
