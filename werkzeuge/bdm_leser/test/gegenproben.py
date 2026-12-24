#!/usr/bin/env python3
"""Baut absichtlich Fehler in eine Kopie des Lesers ein. Jeder davon muss einen Test rot machen."""
import concurrent.futures
import pathlib
import shutil
import subprocess
import sys

TEST = pathlib.Path(__file__).resolve().parent
LESER = TEST.parent
ORT = TEST / "build/gegenproben"

KERN, DIENST = "kern/bdm_kern.c", "kern/bdm_dienst.c"
# (Name, Datei, alt, neu, Fall, der es merken muss, CPU-Takt in MHz)
C_FEHLER = [
    ("Befehlssperre fehlt", KERN, "if (code != STATUS_LESEN && code != BYTE_LESEN) return BDM_VERBOTEN;", "", "nur lesen"),
    ("Schreibbefehl statt Lesebefehl", KERN, "#define BYTE_LESEN 0xE1u", "#define BYTE_LESEN 0xC1u", "nur lesen"),
    ("Adressprüfung fehlt", KERN, "if (code == BYTE_LESEN && !bdm_adresse_erlaubt(adresse)) return BDM_VERBOTEN;", "", "nur lesen"),
    ("Flanke darf beliebig spät kommen", KERN, "if (t - b->flanke > b->z.abstand_max) return BDM_ZEITFEHLER;", "", "CPU steht"),
    ("Unsichere Flanke bleibt unbemerkt", KERN, "return b->flanke_nach - b->flanke > b->z.unsicher;", "return b == NULL;", "CPU steht"),
    ("High-Impuls endet nach Plan statt nach Dauer", KERN, "t0 + geschaltet + b->z.high", "t0 + low + b->z.high", "CPU steht"),
    ("Gesendete 1 wird nicht zurückgelesen", KERN, "if (!bdm_pegel()) return BDM_PEGELFEHLER;\n    }\n    return BDM_OK;", "}\n    return BDM_OK;", "Leitung gestört"),
    ("Gesendete 1 zu spät zurückgelesen", KERN, "z->high = bdc(sync, 4);", "z->high = bdc(sync, 6);", "Leitung gestört", 160),
    ("Pause d fehlt", KERN, "b->abstand += b->z.d;", "b->abstand += 0;", "Takt läuft weg"),
    ("Kein Abstand vor dem Befehl", KERN, "bdm_warte_bis(bdm_takt() + b->z.luecke);", "", "gesperrt"),
    ("Unterbrechungen nicht gesperrt", KERN, "const uint32_t sperre = bdm_sperren();\n    b->flanke", "const uint32_t sperre = 0;\n    b->flanke", "gesperrt"),
    ("SYNC beginnt zu früh", KERN, "uint32_t n = 0;\n    while (n < 3", "uint32_t n = 1;\n    while (n < 3", "Laufzeit"),
    ("Status wird nicht geprüft", KERN, "return status == STATUS_SOLL ? BDM_OK : BDM_STATUSFEHLER;", "return BDM_OK;", "Reset mitten im Lesen"),
    ("Sperre nur bei 11 erkannt", KERN, "(f->fsec[0] & 0x03u) != 0x02u", "(f->fsec[0] & 0x03u) == 0x03u", "gesperrt"),
    ("FSTAT wird nicht geprüft", KERN, "if (f->fclkdiv[0] != 0 || f->fstat[0] != 0x80u) return BDM_OK;", "", "unklar"),
    ("FSEC nicht mit dem Flash verglichen", KERN, "((f->nvfsec[0] ^ f->fsec[0]) & FSEC_MASKE) == 0", "true", "unklar"),
    ("Kennung wird nicht geprüft", KERN, "f->ergebnis == BDM_OK && kennung_passt(f)", "f->ergebnis == BDM_OK", "kein Urteil"),
    ("Fehlende Brücke bleibt unbemerkt", KERN, "b->zustand != BDM_Z_HALTEN || b->startpegel", "b->zustand != BDM_Z_HALTEN", "Brücke und Neustart"),
    ("High ohne bewiesene Versorgung", KERN, "bdm_los();\n    while (!bdm_pegel() && bdm_takt() - t < ANSTIEG_MAX)", "bdm_high();\n    while (!bdm_pegel() && bdm_takt() - t < ANSTIEG_MAX)", "kein Chip"),
    ("Nach Sperre nicht low gehalten", KERN, "BDM_Z_GESPERRT : BDM_Z_FEHLER;\n    bdm_halten();", "BDM_Z_GESPERRT : BDM_Z_FEHLER;\n    bdm_los();", "gesperrt"),
    ("Nach Fehler geht es weiter", KERN, "b->zustand = BDM_Z_FEHLER;\n    bdm_halten();\n    return e;", "bdm_halten();\n    return e;", "Reset mitten im Lesen"),
    ("Abgetastet, während der Chip loslässt", KERN, "z->abtast = bdc(sync, 10)", "z->abtast = bdc(sync, 14)", "leerer Chip"),
    ("Abgetastet, bevor der Chip high gibt", KERN, "z->abtast = bdc(sync, 10)", "z->abtast = bdc(sync, 6)", "kein Urteil"),
    ("Beim Lesen high getrieben", KERN, "bdm_warte_bis(t0 + b->z.low_l);\n    bdm_los();", "bdm_warte_bis(t0 + b->z.low_l);\n    bdm_high();", "gesperrt"),
    ("Takt wird nicht nachgemessen", KERN, "if (weg > b->sync_anfang / 20u) return BDM_SYNC_SCHWANKT;", "", "Takt läuft weg"),
    ("Fremde Startkennung angenommen", DIENST, 'if (strcmp(befehl, "HALLO") != 0 && strcmp(kennung, d->kennung) != 0) return ablehnen(d, nr, "NEUSTART");', "", "Protokoll"),
    ("Prüfsumme der Anfrage egal", DIENST, "strtoul(stern + 1, &ende, 16) != bdm_crc(zeile, (size_t)(stern - zeile)) || *ende", "strtoul(stern + 1, &ende, 16) > 65535 || *ende", "Protokoll"),
    ("Wiederholung liest den Chip noch einmal", DIENST, "if (strcmp(zeile, d->letzte_anfrage) == 0) return d->antwort;", "", "Protokoll"),
    ("Bereichsgrenze offen", KERN, "const bool eeprom = adresse >= BDM_EEPROM_ANFANG && ende <= BDM_EEPROM_ANFANG + BDM_EEPROM_LAENGE;", "const bool eeprom = adresse >= BDM_EEPROM_ANFANG && adresse < BDM_FLASH_ANFANG;", "nur lesen"),
]
SKRIPT = "bdm_lesen.py"
PY_FEHLER = [
    ("Durchgänge nicht verglichen", SKRIPT, "            if x != y\n", "            if False\n", "bitfehler2"),
    ("Resetvektor egal", SKRIPT, "if not 0x8000 <= reset < 0xFFB0:", "if False:", "vektor"),
    ("Gesperrt gilt als offen", SKRIPT, 'if urteil == "GESPERRT":', 'if urteil == "NIE":', "gesperrt"),
    ("Startpegel egal", SKRIPT, 'if h["startpegel"] != "0":', "if False:", "ohne_bruecke"),
    ("Prüfsumme der Antwort egal", SKRIPT, "or crc(text) != summe:", "or False:", "usb"),
    ("Öffnen startet den ESP neu", SKRIPT, "self.s.dtr = True", "self.s.dtr = False", "seriell"),
]
TEXT_FEHLER = [
    ("Verbotener Code im Kommentar", KERN, "// ------------------------------------------------------------------ Befehle", "// 0xC0"),
    ("Verbotener Code dezimal", KERN, "#define VERSUCHE 4", "#define VERSUCHE 4\n#define X 192"),
    ("Zweite Sendestelle", KERN, "    b->zustand = BDM_Z_FERTIG;", "    (void)byte_senden(b, 0);\n    b->zustand = BDM_Z_FERTIG;"),
    ("Pinzugriff am Kern vorbei", "esp/main/main.c", "    led_nachziehen();\n    static char", "    bdm_los();\n    static char"),
    ("Andere Partitionen", "esp/partitions.csv", "0x20000", "0x30000"),
]


def kopie(nr, datei, alt, neu):
    ziel = ORT / f"{nr:02}"
    shutil.copytree(LESER, ziel, ignore=shutil.ignore_patterns("build*", "sicherung_*", "__pycache__", "sdkconfig", "sdkconfig.c3"))
    text = (ziel / datei).read_text()
    if text.count(alt) != 1:
        raise SystemExit(f"Gegenprobe passt nicht mehr zum Quelltext ({text.count(alt)}-mal): {alt[:60]}")
    (ziel / datei).write_text(text.replace(alt, neu))
    return ziel


def lauf(befehl, ort, frist=60):
    try:
        return subprocess.run(befehl, cwd=ort, capture_output=True, text=True, timeout=frist)
    except subprocess.TimeoutExpired:
        return None


def c_probe(nr, name, datei, alt, neu, fall, mhz=240):
    ort = kopie(nr, datei, alt, neu)
    bau = lauf(["clang", "-std=c11", "-O1", "-w", f"-DSIM_MHZ={mhz}", "-Itest", "-Ikern", "-o", "t", "test/bdm_test.c", "kern/bdm_dienst.c",
                "test/s08_modell.c", "-lm"], ort)
    if bau is None or bau.returncode:
        return name, False, "ließ sich nicht bauen: " + (bau.stderr[-200:] if bau else "Frist")
    e = lauf(["./t", fall], ort)
    return name, e is None or e.returncode == 1, f"Fall „{fall}“"


def py_probe(nr, name, datei, alt, neu, szenario):
    ort = kopie(nr, datei, alt, neu)
    e = lauf([sys.executable, "test/skript_test.py", szenario], ort)
    return name, e is None or e.returncode != 0, szenario


def text_probe(nr, name, datei, alt, neu):
    ort = kopie(nr, datei, alt, neu)
    e = lauf([sys.executable, str(TEST / "quelltext.py"), str(ort)], ort)
    return name, e.returncode != 0, "Quelltextprüfung"


shutil.rmtree(ORT, ignore_errors=True)
ORT.mkdir(parents=True)
arbeit = [(c_probe, x) for x in C_FEHLER] + [(py_probe, x) for x in PY_FEHLER] + [(text_probe, x) for x in TEXT_FEHLER]
schlecht = 0
with concurrent.futures.ThreadPoolExecutor(4) as pool:
    for name, rot, wo in pool.map(lambda x: x[1][0](x[0], *x[1][1]), enumerate(arbeit)):
        schlecht += not rot
        print(f"{'rot  ' if rot else 'GRÜN '} {name}: {wo}")
shutil.rmtree(ORT, ignore_errors=True)
print(f"{len(arbeit)} Gegenproben, {schlecht} nicht erkannt")
sys.exit(schlecht != 0)
