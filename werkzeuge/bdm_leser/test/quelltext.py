#!/usr/bin/env python3
"""Prüft den Quelltext des Lesers: Er kennt nur zwei Befehle und kann nur lesen. Aufruf: quelltext.py [Ordner bdm_leser]"""
import pathlib
import re
import sys

ORT = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).parent.parent)
# Alle Befehle des BDC außer READ_STATUS und READ_BYTE_WS [RM Tab. 23-1 S. 611–612]
VERBOTEN = [0x90, 0xD5, 0xD6, 0xC4, 0xE0, 0xE2, 0xC0, 0xC1, 0xE8, 0xC2, 0x08, 0x10, 0x18, 0x68, 0x6B, 0x69, 0x6A, 0x6C, 0x6F,
            0x6D, 0x6E, 0x70, 0x71, 0x48, 0x4B, 0x49, 0x4A, 0x4C, 0x4F, 0x4D, 0x4E, 0x50, 0x51]
# Kurze Hexwerte, die im Kern vorkommen dürfen: die zwei Befehle, Sollwerte und Masken
ERLAUBT = {0xE4, 0xE1, 0xC8, 0xC3, 0x80, 0x40, 0x0F, 0x03, 0x02, 0x01, 0x00}
fehler = []


def finde(datei, text, muster, was):
    for m in re.finditer(muster, text):
        zeile = text.count("\n", 0, m.start()) + 1
        fehler.append(f"{datei.relative_to(ORT)}:{zeile}: {was}: {m.group(0)}")


def anzahl(text, muster, soll, was):
    ist = len(re.findall(muster, text))
    if ist != soll:
        fehler.append(f"{was}: {ist}-mal statt {soll}-mal")


dateien = [d for teil in ("kern", "esp") for d in sorted((ORT / teil).rglob("*"))
           if d.is_file() and d.suffix in (".c", ".h", ".lf", ".txt", ".S") and not any(t.startswith("build") for t in d.parts)]
if len(dateien) < 10:
    fehler.append(f"nur {len(dateien)} Dateien gefunden")
for d in dateien:
    t = d.read_text()
    for m in re.finditer(r"0[xX]([0-9A-Fa-f]{1,2})(?![0-9A-Fa-f])", t):  # auch in Kommentaren
        if int(m.group(1), 16) not in ERLAUBT:
            fehler.append(f"{d.relative_to(ORT)}:{t.count(chr(10), 0, m.start()) + 1}: Hexwert {m.group(0)}")
    dezimal = "|".join(str(v) for v in VERBOTEN if v >= 0x68)
    finde(d, t, rf"(?<![\w.])(?:{dezimal})[uU]?(?![\w.])", "Befehlscode dezimal")
    finde(d, t, r"\b0[bB][01]+|(?<![\w.])0[0-7]{2,}(?![\w.])|\\x[0-9A-Fa-f]", "Schreibweise nicht erlaubt")
    finde(d, t, r"\b(?:WRITE_(?:BYTE|CONTROL|NEXT|HX|PC|BKPT)\w*|TAGGO|TRACE1|BACKGROUND|FCCOB\w*|(?i:mass_?erase|unsecure)\w*)\b", "Name eines Schreibbefehls")

kern = re.sub(r"//.*", "", (ORT / "kern/bdm_kern.c").read_text())
anzahl(kern, r"#define \w+ 0xE4u", 1, "STATUS_LESEN festgelegt")
anzahl(kern, r"#define \w+ 0xE1u", 1, "BYTE_LESEN festgelegt")
anzahl(kern, r"\bbit_senden\(", 2, "bit_senden (Definition, byte_senden)")
anzahl(kern, r"\bbyte_senden\(", 4, "byte_senden (Definition, Code und zwei Adressbytes)")
anzahl(kern, r"\bbefehl\(", 2, "befehl (Definition, befehl_wiederholt)")
anzahl(kern, r"\bbefehl_wiederholt\(", 3, "befehl_wiederholt (Definition, zwei Aufrufe)")
anzahl(kern, r"befehl_wiederholt\(b, (?:STATUS_LESEN|BYTE_LESEN), ", 2, "befehl_wiederholt nur mit den zwei Befehlen")
anzahl(kern, r"if \(code != STATUS_LESEN && code != BYTE_LESEN\) return BDM_VERBOTEN;", 1, "Sperre in befehl")
anzahl(kern, r"if \(code == BYTE_LESEN && !bdm_adresse_erlaubt\(adresse\)\) return BDM_VERBOTEN;", 1, "Adressprüfung")
anzahl(kern, r"\bbdm_high\(", 2, "bdm_high (Bit senden, SYNC)")
for d in dateien:
    if d.name in ("bdm_kern.c", "bdm_kern.h", "bdm_port.h", "bdm_port.c"):
        continue
    finde(d, re.sub(r"//.*", "", d.read_text()), r"\bbdm_(?:low|high|los|halten)\(|GPIO_(?:OUT|ENABLE)_W1", "Pinzugriff am Kern vorbei")

wurzel = pathlib.Path(__file__).resolve().parents[3]
if (ORT / "esp/partitions.csv").read_bytes() != (wurzel / "firmware/n/partitions.csv").read_bytes():
    fehler.append("esp/partitions.csv weicht von firmware/n/partitions.csv ab")

for f in fehler:
    print("  FEHLER", f)
print(f"Quelltext: {len(dateien)} Dateien, {len(fehler)} Fehler")
sys.exit(bool(fehler))
