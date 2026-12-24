#!/usr/bin/env python3
"""Prüft den Quelltext des Schreibers: ein einziger Schreibbefehl, nur Register des Flash-Controllers, nur vier
Flash-Befehle, keiner davon ab FE00, kein Weg an den Sperren vorbei. Aufruf: quelltext.py [Ordner bdm_schreiber]"""
import pathlib
import re
import subprocess
import sys

ORT = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).parent.parent).resolve()
WURZEL = pathlib.Path(__file__).resolve().parents[3]
LESER = WURZEL / "werkzeuge/bdm_leser"
# Kurze Hexwerte im Kern: Schreibbefehl, vier Flash-Befehle, Masken. Die Codes zum Löschen des ganzen Chips, zum
# Entsperren, für den Schlüssel und das Einmalfeld [RM Tab. 4-9] kommen auch in Kommentaren nicht vor.
ERLAUBT = {0xC1, 0x03, 0x06, 0x0A, 0x11, 0x12, 0x80, 0x30, 0xA4, 0x02, 0xFF, 0xC8, 0x00}
VERBOTEN = {0x07, 0x08, 0x09, 0x0B, 0x0C, 0x0D, 0x0E}
fehler = []


def anzahl(text, muster, soll, was):
    ist = len(re.findall(muster, text))
    if ist != soll:
        fehler.append(f"{was}: {ist}-mal statt {soll}-mal")


dateien = [d for teil in ("kern",) for d in sorted((ORT / teil).rglob("*"))
           if d.is_file() and d.suffix in (".c", ".h", ".lf", ".txt", ".S") and "build" not in d.relative_to(ORT).parts]
if len(dateien) < 4:
    fehler.append(f"nur {len(dateien)} Dateien gefunden")
for d in dateien:
    t = d.read_text()
    for x in re.finditer(r"0[xX]([0-9A-Fa-f]{1,2})(?![0-9A-Fa-f])", t):
        if int(x.group(1), 16) not in ERLAUBT:
            fehler.append(f"{d.relative_to(ORT)}:{t.count(chr(10), 0, x.start()) + 1}: Hexwert {x.group(0)}")
    for x in re.finditer(r"\b0[bB][01]+|(?<![\w.])0[0-7]{2,}(?![\w.])|\\x[0-9A-Fa-f]|(?i:mass_?erase|unsecure|entsperren\()", t):
        fehler.append(f"{d.relative_to(ORT)}:{t.count(chr(10), 0, x.start()) + 1}: {x.group(0)}")

kern = re.sub(r"//.*", "", (ORT / "kern/schreiber_kern.c").read_text())
dienst = re.sub(r"//.*", "", (ORT / "kern/schreiber_dienst.c").read_text())
anzahl(kern, r'#include "../../bdm_leser/kern/bdm_kern.c"', 1, "Bitebene des Lesers eingebunden")
anzahl(kern, r"#define \w+ 0xC1u", 1, "Schreibbefehl festgelegt")
anzahl(kern, r"\bBYTE_SCHREIBEN\b", 2, "Schreibbefehl (Festlegung, eine Verwendung)")
anzahl(kern, r"\bbyte_senden\(", 7, "byte_senden (vier im Schreibbefehl, drei im Lesebefehl für FCCOB)")
anzahl(kern, r"\bbit_senden\(", 0, "Zugriff auf einzelne Bits")
anzahl(kern, r"\bschreibbefehl\(", 3, "schreibbefehl (Definition, register_schreiben, starten)")
anzahl(kern, r"if \(!schreiben_erlaubt\(adresse, wert\)\) return BDM_VERBOTEN;", 1, "Adressliste vor dem Senden")
anzahl(kern, r"R_FSTAT, CCIF", 1, "eine einzige Stelle startet Flash-Befehle")
anzahl(kern, r"\bstarten\(", 2, "starten (Definition, nvm)")
anzahl(kern, r"\bladen_und_pruefen\(", 2, "laden_und_pruefen (Definition, nvm)")
liste = re.search(r"static bool schreiben_erlaubt\(.*?\n}\n", kern, re.S)
faelle = re.findall(r"case (\w+):", liste.group(0)) if liste else []
if faelle != ["R_FCLKDIV", "R_FCCOBIX", "R_FCCOBHI", "R_FCCOBLO", "R_FSTAT", "R_FERSTAT", "R_FPROT", "R_EEPROT"]:
    fehler.append(f"beschreibbare Register: {faelle}")
adressen = dict(re.findall(r"#define (R_\w+) (0x[0-9A-F]{4})u", kern + (LESER / "kern/bdm_kern.c").read_text()))
if [adressen.get(r) for r in faelle] != ["0x3020", "0x3022", "0x302A", "0x302B", "0x3026", "0x3027", "0x3028", "0x3029"]:
    fehler.append("eine Registeradresse stimmt nicht")
codes = {int(c, 16) for c in re.findall(r"#define NVM_\w+ (0x[0-9A-F]{2})u", kern)}
if codes != {0x06, 0x0A, 0x11, 0x12} or codes & VERBOTEN:
    fehler.append(f"Flash-Befehle: {sorted(codes)}")
aufrufe = re.findall(r"\bnvm\(s, (\w+),", kern)
if len(aufrufe) != kern.count("nvm(s, ") or set(aufrufe) - {f"NVM_{n}" for n in (
        "FLASH_PROGRAMMIEREN", "FLASH_SEKTOR", "EEPROM_PROGRAMMIEREN", "EEPROM_SEKTOR")}:
    fehler.append(f"nvm() mit {sorted(set(aufrufe))}")
# FE00–FFFF (Vektoren, FSEC) wird nie gelöscht und nie beschrieben. Zwei Schranken, jede für sich verlangt: am Eingang und
# unmittelbar vor dem Laden, vor der einzigen Startstelle. Dazwischen und danach ändert niemand die Adresse.
anzahl((ORT / "kern/schreiber_kern.h").read_text(), r"#define SB_LETZTER 0xFE00u ", 1, "Anfang des letzten Sektors")
anzahl(kern, r"\bSB_LETZTER\b", 2, "SB_LETZTER (zwei Schranken)")
eingang = re.search(r"sb_ergebnis_t sb_sektor\(.*?\n}\n", kern, re.S)
if not eingang or not re.search(r"\|\| adresse >= SB_LETZTER \|\|[^;]*return SB_VERBOTEN;.*sektor_schreiben\(", eingang.group(0), re.S):
    fehler.append("Schranke am Eingang von sb_sektor() fehlt")
laden = re.search(r"static sb_ergebnis_t nvm\(.*?\n}\n", kern, re.S)
if not laden or not re.search(r": SB_LETZTER;\s*if \(adresse < ab \|\| adresse >= bis\) return SB_VERBOTEN;\s*uint8_t wort\[6\]\[2\] = "
                              r"\{\{code, 0\}, \{\(uint8_t\)\(adresse >> 8\), \(uint8_t\)adresse\}\};", laden.group(0)):
    fehler.append("Schranke vor dem Laden fehlt oder steht nicht unmittelbar davor")
elif re.search(r"\b(?:adresse|ab|bis|wort\[[01]\]\[[01]\])\s*(?:[-+|&^]|<<|>>)?=(?!=)|&adresse", re.sub(r"const uint32_t (?:ab|bis) =", "", laden.group(0))):
    fehler.append("nvm() ändert die Adresse")
if re.search(r"\b(?:schreibbefehl|register_schreiben|starten|nvm|bdm_\w+)\(", dienst):
    fehler.append("der Dienst greift am Kern vorbei auf den Chip zu")
for d in dateien:
    if d.name in ("schreiber_kern.c", "schreiber_kern.h"):
        continue
    for x in re.findall(r"\bbdm_(?:low|high|los|halten)\(|GPIO_(?:OUT|ENABLE)_W1", re.sub(r"//.*", "", d.read_text())):
        fehler.append(f"{d.relative_to(ORT)}: Pinzugriff {x}")

if subprocess.run([sys.executable, str(LESER / "test/quelltext.py")], capture_output=True).returncode:
    fehler.append("die Quelltextprüfung des Lesers ist rot")

for f in fehler:
    print("  FEHLER", f)
print(f"Quelltext: {len(dateien)} Dateien, {len(fehler)} Fehler, Leser unverändert nur lesend")
sys.exit(bool(fehler))
