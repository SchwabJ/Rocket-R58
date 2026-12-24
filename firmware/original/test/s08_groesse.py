#!/usr/bin/env python3
"""Größe des Kerns aus der Linkkarte gegen das Budget. Aufruf: s08_groesse.py bau/s08/nachlauf.map test-modul.sym stapel.txt

Gebunden ist der Kern mit dem Nachlaufprogramm und der SDCC-Bibliothek. Das Nachlaufprogramm wird abgezogen, die
Bibliothek zählt mit. Endet mit Fehler, wenn das Budget oder die Zero Page nicht reicht.
"""
import glob
import os
import re
import sys

import s08_h_register

FLASH_MAX = 26700         # Kern allein, nur eine Vorwarnung: Ob er mit der HAL zusammen passt, prüft abbild.py
RAM_MAX = 2560            # 2,5 KB einschließlich Stapel
ZERO_PAGE = 0x100         # direkte Adressierung reicht nur bis hier; der Linker meldet einen Überlauf nicht

karte = open(sys.argv[1]).read()
bereich = {}
for name, start, laenge in re.findall(r"^(\w+)\s+([0-9A-F]{8})\s+([0-9A-F]{8}) =\s+\d+\. bytes", karte, re.M):
    bereich[name] = (int(start, 16), int(laenge, 16))
test = {n: int(g, 16) for n, g in re.findall(r"[0-9A-F]+ (\w+)\s+size\s+([0-9A-F]+)", open(sys.argv[2]).read())}
stapel = int(open(sys.argv[3]).read())


def kern(*namen):
    return sum(bereich.get(n, (0, 0))[1] - (0 if n == "OSEG" else test.get(n, 0)) for n in namen)


flash = kern("GSINIT", "GSINIT0", "GSFINAL", "CSEG", "CONST", "XINIT", "CODEIVT0")
zero = kern("DSEG", "OSEG")
daten = zero + kern("XSEG", "XISEG")
ram = daten + stapel
ende = max(sum(bereich.get(n, (0, 0))) for n in ("DSEG", "OSEG"))
print(f"Flash {flash} Byte von {FLASH_MAX} ({flash * 100 // FLASH_MAX} %), frei auf dem Chip für O6: {32768 - flash} Byte")
print(f"RAM   {ram} Byte von {RAM_MAX} ({ram * 100 // RAM_MAX} %): Daten {daten}, Stapel {stapel} (gemessen, ohne Interrupts)")
print(f"Zero Page {zero} von 192 Byte (0x40..0xFF), mit Prüfprogramm bis 0x{ende - 1:02X}")
schlecht = s08_h_register.pruefen(sorted(glob.glob(os.path.join(os.path.dirname(sys.argv[1]), "*.asm"))))
if flash > FLASH_MAX:
    schlecht.append("Flash über Budget")
if ram > RAM_MAX:
    schlecht.append("RAM über Budget")
if ende > ZERO_PAGE:
    schlecht.append("Zero Page läuft über")
sys.exit(", ".join(schlecht) if schlecht else 0)
