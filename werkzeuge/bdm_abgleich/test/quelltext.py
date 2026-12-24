#!/usr/bin/env python3
"""Prüft den Quelltext des Abgleichs: ein Schreibbefehl, zwei Register, kein Flash-Controller, nichts vom Schreiber oder
Löscher, kein Eintrag in pins.def von selbst. Aufruf: quelltext.py [Ordner bdm_abgleich]"""
import pathlib
import re
import subprocess
import sys

ORT = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).parent.parent).resolve()
WERKZEUGE = pathlib.Path(__file__).resolve().parents[2]
fehler = []


def anzahl(text, muster, soll, was):
    ist = len(re.findall(muster, text))
    if ist != soll:
        fehler.append(f"{was}: {ist}-mal statt {soll}-mal")


def ohne_kommentar(datei):
    return re.sub(r"//.*", "", (ORT / datei).read_text())


kern, dienst = ohne_kommentar("kern/abgleich_kern.c"), ohne_kommentar("kern/abgleich_dienst.c")
if re.findall(r'#include "([^"]+)"', kern) != ["../../bdm_leser/kern/bdm_kern.c", "abgleich_kern.h"]:
    fehler.append("der Kern bindet etwas anderes als den Leser ein")
if re.findall(r'#include "([^"]+)"', dienst) != ["../../bdm_leser/kern/bdm_dienst.c", "abgleich_dienst.h"]:
    fehler.append("der Dienst bindet etwas anderes als den Leser ein")
for d in [x for teil in ("kern", "esp/main", "esp/components") for x in sorted((ORT / teil).rglob("*")) if x.is_file()]:
    text = re.sub({".lf": r"#.*", ".txt": r"(?!)"}.get(d.suffix, r"//.*"), "", d.read_text())  # in C ist # kein Kommentar
    if re.search(r"schreiber|loescher|FCCOB|0x302[0-7AB]|(?i:mass_?erase|unsecure)", text):
        fehler.append(f"{d.relative_to(ORT)}: Schreiber, Löscher oder Flash-Controller")
# Kurze Hexwerte im Kern: Schreibbefehl, Sollwerte und Masken der Taktregister, FSTAT in Ruhe. Kein Flash-Befehlscode als Zahl
if {int(x, 16) for x in re.findall(r"\b0x([0-9A-F]{1,2})u?\b", kern)} != {0xC1, 0x04, 0x20, 0x5C, 0x50, 0x80}:
    fehler.append("Hexwerte im Kern")
anzahl(kern, r"#define BYTE_SCHREIBEN 0xC1u", 1, "Schreibbefehl festgelegt")
anzahl(kern, r"\bBYTE_SCHREIBEN\b", 2, "Schreibbefehl (Festlegung, eine Verwendung)")
anzahl(kern, r"\bbyte_senden\(", 4, "byte_senden, alle vier im Schreibbefehl")
anzahl(kern, r"\bbit_senden\(", 0, "Zugriff auf einzelne Bits")
anzahl(kern, r"\bschreibbefehl\(", 2, "schreibbefehl (Definition, register_schreiben)")
anzahl(kern, r"\{\n    if \(!schreiben_erlaubt\(adresse, wert\)\) return BDM_VERBOTEN;", 1, "Adressliste vor dem Senden")
liste = re.search(r"static bool schreiben_erlaubt\(.*?\n}\n", kern, re.S)
if not liste or re.findall(r"(case \w+|default): return ([^;]+);", liste.group(0)) != [
        ("case R_ICS_C3", "true"), ("case R_ICS_C4", "wert <= 1u"), ("default", "false")]:
    fehler.append("beschreibbare Register")
if re.findall(r"#define (R_ICS_C[34]) (0x[0-9A-F]{4})u", kern) != [("R_ICS_C3", "0x303A"), ("R_ICS_C4", "0x303B")]:
    fehler.append("Adressen der beiden Register")
if re.findall(r"\bregister_schreiben\(a, (\w+), (\w+)\)", kern) != [("R_ICS_C3", "c3"), ("R_ICS_C4", "c4")]:
    fehler.append("Aufrufe von register_schreiben()")
if re.search(r"\b(?:schreibbefehl|register_schreiben|schritt|stellen|bdm_(?!leitung_t|befund_t|ergebnis_t|crc)\w+)\(", dienst):
    fehler.append("der Dienst greift am Kern vorbei auf den Chip zu")

skript = (ORT / "bdm_abgleich.py").read_text()
if re.findall(r'add_argument\("(-[^"]*)"', skript) != ["--trocken", "--stoerung"]:
    fehler.append("Schalter im Skript")
anzahl(skript, r"    if a\.stoerung and not a\.trocken:\n        p\.error\(", 1, "--stoerung nur am nachgebildeten Chip")
anzahl(skript, r"allow_abbrev=False", 1, "keine abgekürzten Schalter")
anzahl(skript, r"environ|getenv", 0, "Umgebungsvariablen im Skript")
anzahl(skript, r"write_text|write_bytes|\bopen\(", 1, "eine einzige Stelle im Skript schreibt Dateien, nur in die Ablage")
anzahl(skript, r"\(self\.ordner / name\)\.write_text\(text\)", 1, "Ablage")
aufspielen = (ORT / "aufspielen.sh").read_text()
if re.search(r"hard_reset|erase_flash|espefuse|erase_region", aufspielen) or "02:00:00:00:00:c3" not in aufspielen:
    fehler.append("aufspielen.sh")
if (ORT / "esp/sdkconfig.defaults").read_bytes() != (WERKZEUGE / "bdm_leser/esp/sdkconfig.c3.defaults").read_bytes():
    fehler.append("sdkconfig.defaults weicht vom Leser am C3 ab")
if subprocess.run([sys.executable, str(WERKZEUGE / "bdm_leser/test/quelltext.py")], capture_output=True).returncode:
    fehler.append("die Quelltextprüfung des Lesers ist rot")

for f in fehler:
    print("  FEHLER", f)
print(f"Quelltext: {len(fehler)} Fehler")
sys.exit(bool(fehler))
