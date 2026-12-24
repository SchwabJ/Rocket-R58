#!/usr/bin/env python3
"""Rechenzeit je 10-ms-Takt im S08-Simulator. Aufruf: s08_zeit.py nachlauf.ihx spur.ein

s08_nachlauf.c schreibt vor und hinter jedem Takt auf 0x7FFE, dort hält der Simulator an und nennt die Taktzahl. Gemessen
sind Empfang, or_takt() und das Abholen aller Sendebytes, ohne Interrupts, ADC und EEPROM der HAL. ucsim zählt einzelne
Befehle anders als das Datenblatt (z. B. STA ,X mit 3 statt 2 Takten), die Werte sind also Näherungen.
"""
import os
import re
import subprocess
import sys

GRENZE = 100_000          # Bustakte je Takt: gut die Hälfte von 10 ms bei 18,432 MHz
BUS_HZ = {"8 MHz (nach Reset)": 8_000_000, "18,432 MHz": 18_432_000}

ihx, ein = sys.argv[1:3]
n = int.from_bytes(open(ein, "rb").read(3), "little")
befehle = "break rom w 0x7ffe\n" + "run\nstate\n" * (2 * n) + "quit\n"
aus = subprocess.run(["ucsim_m68hc08", "-t", "HCS08", "-q", "-b", "-I", f"if=rom[0x7fff],in={ein},out=/dev/null", ihx],
                     input=befehle, capture_output=True, text=True, timeout=600).stdout
t = [int(x) for x in re.findall(r"Total time since last reset=.*\((\d+) clks\)", aus)]
if len(t) != 2 * n:
    sys.exit(f"Zeitmessung unvollständig: {len(t)} von {2 * n} Marken")
d = [t[i + 1] - t[i] for i in range(0, 2 * n, 2)]
s = sorted(d)
print(f"{os.path.basename(ein)}: Rechenzeit je Takt in Bustakten: Mittel {sum(d) // n}, 99 % unter {s[n * 99 // 100]}, längster {s[-1]} (Takt {d.index(s[-1])})")
for name, hz in BUS_HZ.items():
    print(f"  {name}: Mittel {sum(d) / n / hz * 1e3:.2f} ms, längster {s[-1] / hz * 1e3:.2f} ms von 10 ms, "
          f"Auslastung {sum(d) / n / hz * 1e4:.0f} %")
if s[-1] > GRENZE:
    sys.exit(f"längster Takt über {GRENZE} Bustakten")
