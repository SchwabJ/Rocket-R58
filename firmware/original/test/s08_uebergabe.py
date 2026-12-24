#!/usr/bin/env python3
"""Prüft, ob Aufrufer die Übergabezellen der Rechenroutinen aus kern/or_rechnen.c vollständig füllen.

Die Routinen für 16 und 32 Bit nehmen ihre Werte in festen Zellen (__mullong_PARM_1 usw.) entgegen, und mehrere teilen sich dieselben Zellen.
Zwei Fehler blieben sonst unbemerkt, weil der Host sie nicht zeigt:
  PRUEFEN       Vor einem Aufruf wurden nicht alle Zellen beschrieben: SDCC verließ sich darauf, dass eine noch vom vorigen Mal stimmt
  OSEG+Aufruf   Eine Funktion legt Werte in den geteilten Speicher (OSEG) und ruft dann eine andere auf, die ihn überschreiben kann

Aufruf: s08_uebergabe.py <.asm von SDCC> ...   Endet mit 1, wenn etwas gefunden wird oder gar kein Aufruf vorkam
"""
import re
import sys

BYTES = {"mullong": 8, "divulong": 8, "divslong": 8, "divuint": 2, "divsint": 2, "moduint": 2, "mulint": 2}


def aufrufe(pfad):
    """Verfolgt je Abschnitt zwischen zwei Aufrufen, welche Bytes der Übergabezellen beschrieben werden"""
    funktion, voll, zeiger, gut, befunde = "", set(), None, 0, []
    for nr, zeile in enumerate(open(pfad), 1):
        z = zeile.split(";")[0].rstrip()
        m = re.match(r"^(\w+):", z)
        if m:
            funktion, voll, zeiger = m[1], set(), None
            continue
        if re.match(r"^\d+\$:", z):           # Sprungziel: H:X kann von woanders kommen
            zeiger = None
            continue
        teile = z.split(None, 1)
        if not teile:
            continue
        op, arg = teile[0], teile[1].strip() if len(teile) > 1 else ""
        if op == "ldhx":
            m = re.search(r"#__(\w+)_PARM_(\d)$", arg)
            if m:
                zeiger = (m[1], int(m[2]))
            elif not arg.startswith("#__"):
                zeiger = None
        elif op in ("ldx", "tsx", "pulx", "clrh", "tax", "incx"):
            zeiger = None
        m = re.match(r"\(?__(\w+)_PARM_(\d)(?: \+ (\d+)\))?$", arg)
        if op in ("sta", "stx", "sthx") and m:
            for i in range(2 if op == "sthx" else 1):
                voll.add((m[1], int(m[2]), int(m[3] or 0) + i))
        m = re.match(r"(\d*) ?,x$", arg)
        if op in ("sta", "clr") and m and zeiger:
            voll.add((zeiger[0], zeiger[1], int(m[1] or 0)))
        if op in ("jsr", "bsr"):
            m = re.match(r"__(\w+)$", arg)
            if m and m[1] in BYTES:
                n = sum(1 for x in voll if x[0] == m[1])
                if n < BYTES[m[1]]:
                    befunde.append(f"PRUEFEN {pfad}:{nr} {funktion}: {m[1]} bekommt nur {n} von {BYTES[m[1]]} Byte, beschrieben {sorted(voll)}")
                else:
                    gut += 1
            voll = set()
    return gut, befunde


def geteilt(pfad):
    """Funktionen, die Namen aus dem OSEG benutzen und zugleich andere Funktionen aufrufen"""
    text = open(pfad).read()
    bereich = "".join(re.findall(r"\.area\s+OSEG[^\n]*\n(.*?)(?=\n\s*\.area)", text, re.S))
    namen = re.findall(r"^(_\w+):\s*\n\s+\.ds", bereich, re.M)
    funktion, benutzt, ruft = "", set(), {}
    for z in text.split("\n"):
        z = z.split(";")[0]
        m = re.match(r"^(_\w+):", z)
        if m:
            funktion = m[1]
        if re.search(r"\b[jb]sr\b", z):
            ruft.setdefault(funktion, []).append(z.split()[-1])
        if any(re.search(rf"\b{n}\b", z) and not z.startswith(n) for n in namen):
            benutzt.add(funktion)
    return [f"OSEG+Aufruf {pfad} {f}: ruft {', '.join(ruft[f])}" for f in sorted(benutzt) if f in ruft]


def main():
    dateien = [p for p in sys.argv[1:] if not p.endswith("or_rechnen.asm")]   # die Routinen selbst
    gut, befunde = 0, []
    for p in dateien:
        g, b = aufrufe(p)
        gut += g
        befunde += b + geteilt(p)
    print("\n".join(befunde + [f"Übergabezellen: {gut} Aufrufe in {len(dateien)} Dateien vollständig, {len(befunde)} Befunde"]))
    if not gut:
        print("FEHLER: kein einziger Aufruf gefunden, die Prüfung passt nicht mehr zum Code von SDCC")
    return bool(befunde) or not gut


if __name__ == "__main__":
    sys.exit(main())
