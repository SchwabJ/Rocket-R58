#!/usr/bin/env python3
"""Vergleicht die Ausgaben des S08-Laufs mit dem Host. Aufruf: s08_vergleich.py soll ist [stapel.txt]: merkt sich den tiefsten Stapel"""
import os
import sys

STAPEL_OBEN = 0x103F


def dahinter(d, pos):
    """Ein Takt: Ausgang, Watchdog, Zahl und Bytes zum ESP, Zahl und Bytes zum Display"""
    pos += 3 + d[pos + 2]
    return pos + 1 + d[pos]


soll = open(sys.argv[1], "rb").read()
ist = open(sys.argv[2], "rb").read()
rest = ist[len(soll):]
gleich = ist[:len(soll)]
if gleich != soll:
    k = next((i for i in range(min(len(soll), len(gleich))) if soll[i] != gleich[i]), min(len(soll), len(gleich)))
    takt = pos = 0
    while dahinter(soll, pos) <= k:
        pos = dahinter(soll, pos)
        takt += 1
    sys.exit(f"S08 weicht ab: Takt {takt}, Byte {k - pos} (soll {soll[k:k + 8].hex()}, ist {gleich[k:k + 8].hex()}), "
             f"{len(gleich)} von {len(soll)} Byte")
if len(rest) != 2:
    sys.exit(f"S08-Lauf unvollständig: {len(rest)} Byte hinter der Spur")
tief = rest[0] | rest[1] << 8
stapel = STAPEL_OBEN - tief + 1 if tief < 0x1000 else STAPEL_OBEN - 0x1000 + 1
takte = pos = 0
while pos < len(soll):
    pos = dahinter(soll, pos)
    takte += 1
print(f"S08: {takte} Takte, {len(soll)} Byte Ausgabe gleich dem Host. Stapel {'' if tief < 0x1000 else 'höchstens '}{stapel} Byte")
if len(sys.argv) > 3:
    alt = int(open(sys.argv[3]).read()) if os.path.exists(sys.argv[3]) else 0
    open(sys.argv[3], "w").write(f"{max(alt, stapel)}\n")
