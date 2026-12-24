#!/usr/bin/env python3
"""Sucht einen Übersetzungsfehler von SDCC 4.6.0 (-ms08) im erzeugten Assembler. Aufruf: s08_h_register.py datei.asm …

Beim Vergleich zweier Byte legt SDCC eines auf den Stapel und wirft es danach mit „pulh“ weg (psha, cpx 1,s, pulh). Dabei geht H
verloren. Rechnet der Code dahinter weiter mit H = 0, liest oder schreibt „(_feld),x“ bis zu 65 KB daneben. Gefunden 22.12.2026 an
stell_max[] in or_anzeige.c. Verfolgt jeden Weg hinter so einem pulh, bis H neu gesetzt ist; ein Zugriff über X davor ist der Fehler."""
import glob
import os
import re
import sys

SETZT_H = {"clrh", "ldhx", "tsx", "pulh"}
WEITER = {"bra", "jmp"}
ENDE = {"rts", "rti", "rtc"}


def lesen(datei):
    """Auch von Hand geschriebener Assembler: Marke und Befehl in einer Zeile, eingerückte Marken in __asm, Marken ohne $ als Sprungziel"""
    befehle, marken, funktion = [], {}, ""
    for z in open(datei, encoding="utf-8"):
        z = z.split(";")[0].rstrip()
        m = re.match(r"^\s*(\w+\$?)::?(?!=)\s*(.*)$", z)
        if m:
            name = m[1]
            if not name.endswith("$"):
                funktion, name = name, ""
            marken[(funktion, name)] = len(befehle)
            z = "\t" + m[2]
        if re.match(r"^\s+[a-z]", z):
            t = z.split(None, 1)
            befehle.append((t[0], t[1] if len(t) > 1 else "", funktion))
    return befehle, marken


def suchen(datei):
    befehle, marken = lesen(datei)
    funde = []
    for i in range(1, len(befehle)):
        if befehle[i][0] != "pulh" or befehle[i - 1][0] in ("inc", "dec", "sta") or \
                not re.match(r"1, ?s$", befehle[i - 1][1]):   # nur Wegwerfen: pshx/pulh oder inc 1,s/pulh setzt H mit Absicht
            continue
        offen, gesehen = [i + 1], set()
        while offen:
            k = offen.pop()
            if k in gesehen or k >= len(befehle):
                continue
            gesehen.add(k)
            op, arg, funktion = befehle[k]
            if op in SETZT_H and not (op == "ldhx" and arg.endswith(",x")):
                continue
            if re.search(r",x(\+|,|$)", arg) or op in ("aix", "txs", "cphx", "sthx", "pshh"):
                funde.append(f"{datei}: {funktion}: „{op} {arg}“ mit verlorenem H")
                continue
            if op in ENDE:
                continue
            ziel = re.search(r"(\w+\$?)$", arg)
            if ziel and op not in ("jsr", "bsr"):
                k2 = marken.get((funktion, ziel[1]), marken.get((ziel[1], "")))
                if k2 is not None:
                    offen.append(k2)
            if op not in WEITER:
                offen.append(k + 1)
    return funde


def stapel(ordner):
    """OR_STAPEL muss im Kopf und an der Definition stehen, sonst übergibt der Aufrufer anders, als die Funktion liest. SDCC schweigt dazu"""
    mit = {}
    for d in sorted(glob.glob(os.path.join(ordner, "*.[ch]"))):
        for name, art, ende in re.findall(r"^(?!static|#|//)\w[\w ]*?[ *](\w+)\([^;{}()]*\)\s*(OR_STAPEL)?\s*([;{])",
                                          open(d, encoding="utf-8").read(), re.M):
            mit.setdefault(name, set()).add(bool(art))
    return [f"{n}: OR_STAPEL steht nur im Kopf oder nur an der Definition" for n, a in mit.items() if len(a) > 1]


def pruefen(dateien):
    alle = [f for d in dateien for f in suchen(d)] + stapel(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../kern"))
    if not alle:
        print(f"H-Register: {len(dateien)} Dateien ohne Fund")
    return alle


if __name__ == "__main__":
    sys.exit("\n".join(pruefen(sys.argv[1:])) or 0)
