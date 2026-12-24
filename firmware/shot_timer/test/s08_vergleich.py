#!/usr/bin/env python3
"""Vergleicht die Ausgabe aus ucsim mit der vom Rechner. Aufruf: s08_vergleich.py soll ist"""
import sys

soll, ist = (open(d, 'rb').read() for d in sys.argv[1:3])
if soll != ist:
    k = next((i for i, (a, b) in enumerate(zip(soll, ist)) if a != b), min(len(soll), len(ist)))
    sys.exit('S08 weicht ab: Byte %d von %d (soll %s, ist %s), Länge %d' % (k, len(soll), soll[k:k + 8].hex(), ist[k:k + 8].hex(), len(ist)))
print('S08 in ucsim: %d Byte gleich dem Rechner (260 Abläufe samt Bild und Bus)' % len(soll))
