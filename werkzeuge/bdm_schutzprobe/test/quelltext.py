#!/usr/bin/env python3
"""Prüft den Quelltext der Schutzprobe: ein Schreibbefehl, zwei Register, vier Werte, kein Flash-Befehl, nichts vom Schreiber
oder Löscher. Aufruf: quelltext.py [Ordner bdm_schutzprobe]"""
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


kern, dienst = ohne_kommentar("kern/probe_kern.c"), ohne_kommentar("kern/probe_dienst.c")
if re.findall(r"#include\s*(\S+)", kern) != ['"../../bdm_leser/kern/bdm_kern.c"', '"probe_kern.h"']:
    fehler.append("der Kern bindet etwas anderes als den Leser ein")
if re.findall(r"#include\s*(\S+)", dienst) != ['"../../bdm_leser/kern/bdm_dienst.c"', '"probe_dienst.h"']:
    fehler.append("der Dienst bindet etwas anderes als den Leser ein")
for d in [x for teil in ("kern", "esp/main", "esp/components") for x in sorted((ORT / teil).rglob("*")) if x.is_file()]:
    text = re.sub({".lf": r"#.*", ".txt": r"(?!)"}.get(d.suffix, r"//.*"), "", d.read_text())  # in C ist # kein Kommentar
    if re.search(r"schreiber|loescher|FCCOB|FCMD|0x302[0-7ABC]|(?i:erase|unsecure)", text):
        fehler.append(f"{d.relative_to(ORT)}: Schreiber, Löscher oder Flash-Controller")
# Alle Festwerte im Kern sind benannt: Schreibbefehl, Schutzwerte, Ruhewert von FSTAT. Kein Flash-Befehlscode, keine andere Zahl
if re.findall(r"#define (\w+) (0x[0-9A-F]+)u", kern) != [
        ("BYTE_SCHREIBEN", "0xC1"), ("R_SOPT1", "0x3004"), ("R_FPROT", "0x3028"), ("R_EEPROT", "0x3029"), ("R_ICS_C1", "0x3038"),
        ("R_SPMSC1", "0x3040"), ("R_SPMSC2", "0x3041"), ("R_UUID", "0x30F8"), ("FPROT_ZU", "0x7F"), ("EEPROT_ZU", "0x07"),
        ("ALLES_AUF", "0xFF"), ("EEPROT_AUF", "0x87"), ("FSTAT_RUHE", "0x80")]:
    fehler.append("Festwerte im Kern")
anzahl(kern, r"0x[0-9A-Fa-f]+", 13, "Hexwerte im Kern, nur in den Festlegungen")
anzahl(kern, r"#\s*(?:define|undef)", 13, "Festlegungen")
anzahl(kern, r"\bBYTE_SCHREIBEN\b", 2, "Schreibbefehl (Festlegung, eine Verwendung)")
anzahl(kern, r"\bbyte_senden\(", 4, "byte_senden, alle vier im Schreibbefehl")
anzahl(kern, r"\b(?:bit_senden|bdm_low|bdm_high|flanke)\(", 0, "Zugriff auf einzelne Bits")
anzahl(kern, r"\bschreibbefehl\(", 2, "schreibbefehl (Definition, register_schreiben)")
anzahl(kern, r"\bregister_schreiben\(", 2, "register_schreiben (Definition, stellen)")
anzahl(kern, r"\{\n    if \(!schreiben_erlaubt\(adresse, wert\)\) return BDM_VERBOTEN;", 1, "Positivliste vor dem Senden")
liste = re.search(r"static bool schreiben_erlaubt\(.*?\n}\n", kern, re.S)
if not liste or re.findall(r"(case \w+|default): return ([^;]+);", liste.group(0)) != [
        ("case R_FPROT", "wert == FPROT_ZU || wert == ALLES_AUF"), ("case R_EEPROT", "wert == EEPROT_ZU || wert == ALLES_AUF"), ("default", "false")]:
    fehler.append("Positivliste")
if re.findall(r"\bstellen\(p, (\w+), (\w+),", kern) != [
        ("R_FPROT", "FPROT_ZU"), ("R_EEPROT", "EEPROT_ZU"), ("R_FPROT", "ALLES_AUF"), ("R_FPROT", "FPROT_ZU"), ("R_EEPROT", "ALLES_AUF"), ("R_FPROT", "ALLES_AUF")]:
    fehler.append("Reihenfolge der Probe")
if re.search(r"\b(?:schreibbefehl|register_schreiben|stellen|ablauf|bdm_(?!leitung_t|befund_t|ergebnis_t|crc)\w+)\(", dienst):
    fehler.append("der Dienst greift am Kern vorbei auf den Chip zu")

skript = (ORT / "bdm_schutzprobe.py").read_text()
if re.findall(r'add_argument\("(-[^"]*)"', skript) != ["--trocken", "--stoerung"]:
    fehler.append("Schalter im Skript")
if re.findall(r'\.frage\(f?"(\w+)', skript) != ["HALLO", "VERBINDEN", "PROBE", "ENDE"]:
    fehler.append("Anfragen im Skript")
anzahl(skript, r"    if a\.stoerung and not a\.trocken:\n        p\.error\(", 1, "--stoerung nur am nachgebildeten Chip")
anzahl(skript, r"environ|getenv|write_text|write_bytes|\bopen\(", 0, "Umgebungsvariablen oder eigene Dateien im Skript")
anzahl(skript, r'if h\.get\("mac"\) != C3:', 1, "Kennung des ESP geprüft")
aufspielen = (ORT / "aufspielen.sh").read_text()
if re.search(r"hard_reset|erase_flash|espefuse|erase_region", aufspielen) or "C3=02:00:00:00:00:c3\n" not in aufspielen or \
        '[ "$MAC" = "$C3" ] || stopp' not in aufspielen:
    fehler.append("aufspielen.sh")
if (ORT / "esp/sdkconfig.defaults").read_bytes() != (WERKZEUGE / "bdm_leser/esp/sdkconfig.c3.defaults").read_bytes():
    fehler.append("sdkconfig.defaults weicht vom Leser am C3 ab")
if subprocess.run([sys.executable, str(WERKZEUGE / "bdm_leser/test/quelltext.py")], capture_output=True).returncode:
    fehler.append("die Quelltextprüfung des Lesers ist rot")

for f in fehler:
    print("  FEHLER", f)
print(f"Quelltext: {len(fehler)} Fehler")
sys.exit(bool(fehler))
