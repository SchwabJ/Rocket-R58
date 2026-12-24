#!/usr/bin/env python3
"""Prüft den Quelltext des Löschers: genau drei Flash-Befehle an einer Stelle, kein Löschen ohne geprüftes Abbild, der Resetvektor
zuletzt, am echten Gerät nur der Freigabe-Bau. Aufruf: quelltext.py [Ordner bdm_loescher]"""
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


kern, dienst = ohne_kommentar("kern/loescher_kern.c"), ohne_kommentar("kern/loescher_dienst.c")
anzahl(kern, r'#include "../../bdm_schreiber/kern/schreiber_kern.c"', 1, "Schreibbefehl und Bitebene unverändert eingebunden")
codes = sorted(int(c, 16) for c in re.findall(r"#define LO_(?:ALLES_LOESCHEN|FLASH_PROGRAMMIEREN|EEPROM_PROGRAMMIEREN) (0x[0-9A-F]{2})u", kern))
if codes != [0x06, 0x08, 0x11]:
    fehler.append(f"Flash-Befehle: {codes}")
stelle = re.search(r"static sb_ergebnis_t flash_befehl\(.*?\n}\n", kern, re.S)
stelle = stelle.group(0) if stelle else ""
if re.findall(r"case (\w+):", stelle) != ["LO_ALLES_LOESCHEN", "LO_FLASH_PROGRAMMIEREN", "LO_EEPROM_PROGRAMMIEREN"] or "default: return SB_VERBOTEN;" not in stelle:
    fehler.append("flash_befehl() nimmt andere Befehle")
anzahl(stelle, r"case LO_ALLES_LOESCHEN:\s*if \(!l->abbild_gut\) return SB_VERBOTEN;", 1, "kein Löschen ohne geprüftes Abbild")
anzahl(kern, r"\bstarten\(", 1, "eine einzige Startstelle")
anzahl(kern, r"\bbefehl_laden\(", 2, "befehl_laden (Definition, flash_befehl)")
anzahl(kern, r"\bflash_befehl\(", 3, "flash_befehl (Definition, setzen, lo_loeschen)")
anzahl(kern, r"flash_befehl\(l, LO_ALLES_LOESCHEN,", 1, "eine einzige Stelle löscht")
anzahl(kern, r"\b(?:nvm|phrase_programmieren|sektor_schreiben|sb_sektor|sb_eeprom|schreibbefehl|bit_senden|byte_senden)\(", 0, "Schreibwege des Schreibers")
aufrufe = re.findall(r"setzen\(l, (\w+), ([^,]+),", kern)
if aufrufe != [("LO_FLASH_PROGRAMMIEREN", "LO_SICHERHEIT"), ("LO_FLASH_PROGRAMMIEREN", "(uint16_t)a"),
               ("LO_EEPROM_PROGRAMMIEREN", "(uint16_t)(BDM_EEPROM_ANFANG + i)"), ("LO_FLASH_PROGRAMMIEREN", "LO_EINSTIEG")]:
    fehler.append(f"setzen(): {aufrufe}")
# Vor dem ersten Löschen: Spannung, RESET-Pin. LVDV (Bit 6 von SPMSC2) darf nie gesetzt werden
anzahl(kern, r"if \(!s->warm && l->loeschungen == 0\) e = vorprobe\(l\);\s*if \(e != SB_OK\) return ende\(s, e\);", 1, "Vorprobe vor dem Löschen")
anzahl(kern, r"#define SB_ZUSATZ\(adresse, wert\) \\\n\s*\(\(\(adresse\) == 0x3004u && \(wert\) == 0x08u\) \|\| \(\(adresse\) == 0x3040u && \(wert\) == 0x5Cu\) \|\| \\\n"
             r"\s*\(\(adresse\) == 0x3041u && \(\(wert\) & 0xCFu\) == 0\)\)\n", 1, "Register der Vorprobe")
anzahl(kern, r"block_vergleichen\(l, LO_(?:SICHERHEIT|EINSTIEG), leer, SB_PHRASE\);", 4, "Löschen am Speicher geprüft")
anzahl(kern, r"if \(a != LO_SICHERHEIT && a != LO_EINSTIEG\) e = setzen", 1, "lo_flash() lässt die beiden besonderen Phrasen aus")
anzahl(kern, r"if \(!l->verglichen\[i\]\) return SB_ZUSTAND;", 1, "Resetvektor erst nach dem Vergleich")
anzahl(kern, r"if \(!darf\(l\)\) return SB_ZUSTAND;", 4, "Schreiben und Vergleichen nur nach eigenem Löschen")
# „Ansehen“ besteht nur aus dem Leser: kein Schreibbefehl, kein Flash-Befehl, keine Quelle, die einen enthält
an = ohne_kommentar("kern/ansehen_kern.c") + ohne_kommentar("kern/lage_kern.c")
if re.findall(r'#include "([^"]*\.c)"', an) != ["../../bdm_leser/kern/bdm_kern.c", "lage_kern.c"]:
    fehler.append("Quellen von „ansehen“")
anzahl(an, r"0xC1|BYTE_SCHREIBEN|register_schreiben|flash_befehl|starten\(|schreiber_kern|loescher_kern", 0, "Schreibwege in „ansehen“")
# Der Dienst kommt nur über die sechs Funktionen des Kerns an den Chip
if re.search(r"\b(?:starten|flash_befehl|setzen|register_schreiben|bdm_\w+)\(", dienst) or re.search(r"\bsb_(?!lesen|leitungstest|abschluss|crc|ergebnis_t)\w+\(", dienst):
    fehler.append("der Dienst greift am Kern vorbei auf den Chip zu")
if set(re.findall(r"\blo_(?:loeschen|flash|eeprom|vergleichen|einstieg|verbinden|abbild|daten|start)\(", dienst)) != {
        f"lo_{n}(" for n in ("loeschen", "flash", "eeprom", "vergleichen", "einstieg", "verbinden", "abbild", "daten", "start")}:
    fehler.append("Befehle des Dienstes")
anzahl(dienst, r"if \(lo_abbild\(&d->kern, \(uint16_t\)summe\)\) return SB_VERBOTEN;\s*return lo_loeschen", 1, "Abbild unmittelbar vor dem Löschen geprüft")

skript, abbild = (ORT / "bdm_loeschen.py").read_text(), (ORT / "abbild.py").read_text()
if re.findall(r'add_argument\("(-[^"]*)"', skript) != ["--trocken", "--stoerung"]:
    fehler.append("Schalter im Skript")
anzahl(skript, r'or \(a\.art == "aufspielen" and a\.trocken\)\)', 1, "ein anderes Abbild nur im Trockenlauf")
anzahl(skript, r"environ|getenv", 0, "Umgebungsvariablen im Skript")
anzahl(skript, r"allow_abbrev=False", 1, "keine abgekürzten Schalter")
anzahl(skript, r"abbild\.abbild_laden\(self\.a\.abbild\) if self\.trocken else abbild\.freigabe\(\)", 1, "am echten Gerät nur der Freigabe-Bau")
anzahl(abbild, r"fehlt = pins\.pruefe\(liste\) \+ pins\.fehlende\(liste\)\n    if fehlt:\n        raise Abbruch", 1, "Sperre durch fehlende Messungen")
anzahl(skript, r"abbild\.schutzprobe_verlangen\(self\.uuid, \*\(\[f\"\{self\.a\.trocken\}\.schutzprobe\"\] if self\.trocken else \[\]\)\)\n", 1,
       "ohne gutes Ergebnis der Schutzprobe wird nicht gelöscht")
anzahl(skript, r"LOESCHEN \{", 1, "eine einzige Stelle im Skript löscht")

aufspielen = (ORT / "aufspielen.sh").read_text()
if re.search(r"hard_reset|erase_flash|espefuse|erase_region", aufspielen) or "02:00:00:00:00:c3" not in aufspielen:
    fehler.append("aufspielen.sh")
if (ORT / "esp/sdkconfig.defaults").read_bytes() != (WERKZEUGE / "bdm_leser/esp/sdkconfig.c3.defaults").read_bytes():
    fehler.append("sdkconfig.defaults weicht vom Leser am C3 ab")
if subprocess.run([sys.executable, str(WERKZEUGE / "bdm_schreiber/test/quelltext.py")], capture_output=True).returncode:
    fehler.append("die Quelltextprüfung von Schreiber und Leser ist rot")

for f in fehler:
    print("  FEHLER", f)
print(f"Quelltext: {len(fehler)} Fehler, Schreiber und Leser unverändert")
sys.exit(bool(fehler))
