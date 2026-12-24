#!/usr/bin/env python3
"""Probe der Trägerplatine Z1 mit eingelötetem Zero, siehe LIESMICH.md. Braucht die ESP-IDF-Umgebung.

    z1_probe.py aufspielen   Probeprogramm auf den Zero (ersetzt dort die Software, zurück mit firmware/n/flashen_platine.sh)
    z1_probe.py ruhe         Ruheprogramm auf den Zero: schläft ohne Mac. Vor jeder Arbeit über CNP, wenn die Z1 schon an CN4 hängt
    z1_probe.py ohne         5-V-Litze dran, ohne Drahtbrücke: Senden und Empfangen müssen getrennt sein
    z1_probe.py mit          5-V-Litze und Drahtbrücke J1 RX–TX: alles muss unverändert zurückkommen
"""
import glob
import pathlib
import re
import subprocess
import sys
import time

HIER = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HIER.parent / "bdm_leser"))
from boards import board  # noqa: E402

ZERO = board("ZERO", "02:00:00:00:00:53")
LAEUFE = 10
ZEILE = re.compile(r"Z1 lauf=\d+ 5V=(\d) pegel=(\d) selbst=(\d+) 9600=(\d+) 115200=(\d+) 230400=(\d+)")


def urteil(art, zeilen):
    """zeilen: je Lauf (5V, Pegel, selbst, falsch bei 9600, 115200, 230400). Gibt (bestanden, Text) zurück"""
    if len(zeilen) < LAEUFE:
        return False, f"nur {len(zeilen)} von {LAEUFE} Läufen gelesen"
    if any(z[2] for z in zeilen):
        return False, "die Probe selbst arbeitet falsch, Ergebnis ungültig"
    if not all(z[0] for z in zeilen):
        return False, "an J1 fehlen die 5 V: Litze Zero 5V – J1 5V prüfen"
    if art == "ohne":
        if any(z[1] != 3 for z in zeilen):
            return False, "Senden und Empfangen sind ohne Brücke verbunden oder der Empfang hängt: Lötbrücke am Zero oder an J1 suchen"
        return all(min(z[3:]) == 256 for z in zeilen), "Leitungen getrennt"
    if any(z[1] != 2 for z in zeilen):
        return False, "es kommt nichts zurück: Drahtbrücke, Lötstellen GP1, GP2, 5V und GND prüfen, sonst die nächste Z1 nehmen"
    schlecht = sum(sum(z[3:]) for z in zeilen)
    return schlecht == 0, f"{schlecht} von {len(zeilen) * 3 * 256} Bytes falsch"


def anschluss():
    p = glob.glob("/dev/cu.usbmodem*")
    if len(p) != 1:
        sys.exit("STOPP: Genau ein ESP darf am Mac hängen.")
    return p[0]


def esptool(*a, bau="esp"):
    return subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32s3", "-p", anschluss(), *a], capture_output=True, text=True, cwd=HIER / bau / "build")


def aufspielen(bau="esp"):
    r = esptool("--after", "no_reset", "read_mac")
    if ZERO not in r.stdout.lower():
        sys.exit(f"STOPP: Das ist nicht der Zero {ZERO}.\n{r.stdout}{r.stderr}")
    r = esptool("-b", "460800", "--after", "watchdog_reset", "write_flash", "@flash_args", bau=bau)
    if r.returncode or r.stdout.count("Hash of data verified") != 4:
        sys.exit(f"STOPP: Aufspielen gescheitert.\n{r.stdout[-800:]}{r.stderr}")
    print("Aufgespielt und geprüft.")


def ruhe():
    """Meldet sich das Ruheprogramm, und ist die Hauptplatine dabei wirklich stromlos?"""
    aufspielen("ruhe")
    time.sleep(3)
    werte = [m.group(1) for m in lesen(re.compile(r"Z1 ruhe 5V=(\d)"))]
    if len(werte) < LAEUFE or set(werte) != {"0"}:
        sys.exit(f"STOPP: Ruheprogramm meldet {werte}, erwartet {LAEUFE}-mal 0.")
    print("BESTANDEN: Ruheprogramm läuft, an CN4 liegt vom Mac aus keine Spannung.")


def lesen(muster=ZEILE):
    import serial
    s = serial.Serial()
    # Zuerst RTS weg, dann DTR: sonst startet macOS den ESP beim Öffnen neu (../bdm_leser/bdm_lesen.py)
    s.port, s.baudrate, s.timeout, s.dtr, s.rts = anschluss(), 115200, .5, True, False
    s.open()
    s.dtr = False
    zeilen, ende = [], time.time() + 40
    while len(zeilen) < LAEUFE and time.time() < ende:
        m = muster.search(s.readline().decode("utf-8", "replace"))
        if m:
            print(m.group(0))
            zeilen.append(tuple(map(int, m.groups())) if muster is ZEILE else m)
    return zeilen


if __name__ == "__main__":
    art = sys.argv[1] if len(sys.argv) == 2 else ""
    if art == "aufspielen":
        aufspielen()
    elif art == "ruhe":
        ruhe()
    elif art in ("ohne", "mit"):
        gut, text = urteil(art, lesen())
        print(("BESTANDEN: " if gut else "NICHT BESTANDEN: ") + text)
        sys.exit(not gut)
    else:
        sys.exit(__doc__)
