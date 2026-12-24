#!/usr/bin/env python3
"""Baut absichtlich Fehler in eine Kopie des Schreibers ein, vor allem jede Sperre einmal aus. Jeder muss einen Test rot
machen, und zwar mit einer gemeldeten Prüfung: Ein Absturz oder eine Zeitüberschreitung zählt nicht.
Aufruf: gegenproben.py [unverändert|Textstück im Namen], immer ein Prozess. „unverändert“ lässt dieselben Fälle in
unveränderten Kopien laufen: Dort muss alles grün sein, sonst läge das Rot an der Kopie statt am eingebauten Fehler."""
import pathlib
import shutil
import subprocess
import sys

TEST = pathlib.Path(__file__).resolve().parent
SCHREIBER = TEST.parent
ART = sys.argv[1] if len(sys.argv) > 1 else ""
ORT = TEST / "build/gegenproben"
KERN, DIENST = "kern/schreiber_kern.c", "kern/schreiber_dienst.c"
VOR_DEM_LADEN = "    if (adresse < ab || adresse >= bis) return SB_VERBOTEN;\n"

# (Name, Datei, alt, neu, Fall, der es merken muss). alt als Liste: mehrere Stellen [(alt, neu), …]
C_FEHLER = [
    ("Gesperrter Chip gilt als offen", KERN, "if (!sec_offen(f->fsec[0])) {", "if (false) {", "gesperrt"),
    ("Chipnummer egal", KERN, "(memcmp(w, uuid, sizeof w) != 0 || memcmp(w, s->uuid, sizeof w) != 0)", "false", "chip"),
    ("Schreiben ohne Freigabe", KERN, "sb_ergebnis_t sb_sektor(sb_t *s, uint16_t adresse, uint16_t zuletzt)\n{\n    if (s->zustand != SB_Z_FREI) return SB_ZUSTAND;", "sb_ergebnis_t sb_sektor(sb_t *s, uint16_t adresse, uint16_t zuletzt)\n{", "chip"),
    ("Letzter Sektor: Schranke am Eingang", KERN, " || adresse >= SB_LETZTER", "", "letzter"),
    ("Letzter Sektor: Schranke vor dem Laden", KERN, VOR_DEM_LADEN, "", "letzter"),
    ("Letzter Sektor: beide Schranken", KERN, [(" || adresse >= SB_LETZTER", ""), (VOR_DEM_LADEN, "")], "", "dienst"),
    ("FF7F nur nach Erfolg nachgesehen", KERN, "if (e != SB_OK && !inhalt_schlecht(e)) return e;", "if (e != SB_OK) return e;", "letzter"),
    ("FF7F nach dem Sektor egal", KERN, "return sec_offen(nv) ? e : SB_FSEC;", "return e;", "letzter"),
    ("FF7F beim Verbinden egal", KERN, "    if (!sec_offen(f->nvfsec[0])) return SB_OK;", "", "letzter"),
    ("FF7F beim Abschluss egal", KERN, "    if (e == SB_OK && !sec_offen(*nvfsec)) e = SB_FSEC;\n", "", "letzter"),
    ("Schutz egal", KERN, "(neu & frei) != frei ? SB_SCHUTZ : e;", "false ? SB_SCHUTZ : e;", "schutz"),
    ("Flash-Takt fest eingestellt", KERN, "while (khz * 102u > 105000u * (n + 1u)) n++;", "n = khz > 0 ? 7 : 0;", "takt"),
    ("Flash-Takt nicht nachgeführt", KERN, "    s->fdiv = sb_fdiv(s->b.sync);\n    if (w", "    if (s->fdiv == 0) s->fdiv = 7;\n    if (w", "schreiben"),
    ("Geladener Befehl nicht zurückgelesen", KERN, "if (e == SB_OK && w != wort[i][0]) return SB_RUECKLESEN;", "", "kippen"),
    ("Geladene Adresse nicht zurückgelesen", KERN, "if (e == SB_OK && w != wort[i][1]) return SB_RUECKLESEN;", "", "kippen"),
    ("Adresse FE statt FC nicht bemerkt", KERN, "if (e == SB_OK && w != wort[i][0]) return SB_RUECKLESEN;", "if (e == SB_OK && w != wort[i][0] && i != 1) return SB_RUECKLESEN;", "nachbar"),
    ("Teiler vor dem Start nicht geprüft", KERN, "    if (e == SB_OK && w != (FDIVLD | s->fdiv)) return SB_TAKT;\n", "", "kippen"),
    ("Start nicht nachgewiesen", KERN, "start == SB_OK && laeuft ?", "start == SB_OK ?", "kippen"),
    ("Zweifelhafter Start wiederholt", KERN, "if (zweifel) {", "if (false) {", "leitung"),
    ("Fehlerbits egal", KERN, "if (s->fstat != CCIF) return SB_FLASHFEHLER;", "", "flashfehler"),
    ("Kein Vergleich nach dem Schreiben", KERN, "{ return gut_lesen(s, adresse, s->soll, s->ist, SB_SEKTOR); }", "{ (void)s; (void)adresse; return SB_OK; }", "flashfehler"),
    ("Ende des Befehls nicht abgewartet", KERN, "if (s->fstat & CCIF) return SB_OK;", "return SB_OK;", "schreiben"),
    ("BKGD low, während der Chip noch treibt", KERN, "    bdm_warte_bis(bdm_takt() + s->b.z.luecke);\n", "", "schreiben"),
    ("Alte Lesefehler nicht gelöscht", KERN, "register_schreiben(s, R_FERSTAT, LESEMARKEN);", "SB_OK;", "strom"),
    ("Doppelbitfehler beim Vergleich egal", KERN, "(marken & DFDIF) == 0 && ", "", "flashfehler"),
    ("Doppelbitfehler im EEPROM egal", KERN, "(marken & DFDIF) == 0 && ", "", "eeprom"),
    ("Schwache EEPROM-Zelle, die richtig liest, stehen gelassen", KERN, "        e = SB_VERGLEICH;\n        for (", "        e = gut_lesen(s, adresse, w, ist, 2);\n        for (", "eeprom"),
    ("EEPROM-Wert im falschen Byte", KERN, "{{0, w[0]}, {0, w[1]}}", "{{w[0], 0}, {w[1], 0}}", "eeprom"),
    ("Wiederholte Anfrage schreibt noch einmal", DIENST, "if (strcmp(zeile, d->letzte_anfrage) == 0) return d->antwort;", "", "dienst"),
    ("Unvollständiger Sektor angenommen", DIENST, "if (d->gefuellt[i] != 0xFF) return SB_VERBOTEN;", "(void)d->gefuellt[i];", "dienst"),
    ("Prüfsumme des Sektors egal", DIENST, "if (sb_crc(d->kern.soll, SB_SEKTOR) != summe) return SB_VERBOTEN;", "", "dienst"),
]
TEXT_FEHLER = [
    ("Adressliste vor dem Schreiben fehlt", KERN, "if (!schreiben_erlaubt(adresse, wert)) return BDM_VERBOTEN;", ""),
    ("Weiteres Register beschreibbar", KERN, "    case R_FSTAT: return", "    case 0x3021u:\n    case R_FSTAT: return"),
    ("Falscher Flash-Befehl", KERN, "#define NVM_FLASH_SEKTOR 0x0Au", "#define NVM_FLASH_SEKTOR 0x0Bu"),
    ("Letzter Sektor, Eingang", KERN, " || adresse >= SB_LETZTER", ""),
    ("Letzter Sektor, vor dem Laden", KERN, VOR_DEM_LADEN, ""),
    ("Letzter Sektor fängt später an", "kern/schreiber_kern.h", "#define SB_LETZTER 0xFE00u", "#define SB_LETZTER 0xFF00u"),
    ("Adresse nach der Schranke geändert", KERN, "    if (worte > 4) return SB_VERBOTEN;\n", "    if (worte > 4) return SB_VERBOTEN;\n    wort[1][0] |= 0x02u;\n"),
    ("Zweite Startstelle", KERN, "    halten(s, SB_Z_FERTIG);", "    (void)starten(s);\n    halten(s, SB_Z_FERTIG);"),
]


def lauf(befehl, ort, frist=90):
    try:
        return subprocess.run(befehl, cwd=ort, capture_output=True, text=True, timeout=frist)
    except subprocess.TimeoutExpired:
        return None


def kopie(nr, datei, alt, neu):
    ziel = ORT / f"{nr:02}/bdm_schreiber"
    shutil.copytree(SCHREIBER, ziel, ignore=shutil.ignore_patterns("build", "__pycache__", "sdkconfig"))
    (ziel.parent / "bdm_leser").symlink_to(SCHREIBER.parent / "bdm_leser")
    if datei:
        text = (ziel / datei).read_text()
        for a, n in alt if isinstance(alt, list) else [(alt, neu)]:
            if text.count(a) != 1:
                raise SystemExit(f"Gegenprobe passt nicht mehr zum Quelltext ({text.count(a)}-mal): {a[:70]}")
            text = text.replace(a, n)
        (ziel / datei).write_text(text)
    return ziel


def urteil(e, wo):
    """grün, rot (eine Prüfung hat den Fehler gemeldet) oder kaputt"""
    if e is None:
        return "kaputt", f"{wo}: Zeitüberschreitung"
    if e.returncode == 0:
        return "grün", wo
    if e.returncode == 1 and "  FEHLER " in e.stdout and "Traceback" not in e.stderr:
        return "rot", wo
    return "kaputt", f"{wo}: Ende {e.returncode} {e.stdout[-200:]} {e.stderr[-300:]}"


def c_probe(nr, datei, alt, neu, fall):
    ort = kopie(nr, datei, alt, neu)
    bau = lauf(["clang", "-std=c11", "-O1", "-w", "-Itest", "-Ikern", "-I../bdm_leser/kern", "-o", "t", "test/schreiber_test.c",
                "kern/schreiber_dienst.c", str(ORT / "modell.o")], ort)
    if bau is None or bau.returncode:
        return "kaputt", "ließ sich nicht bauen: " + (bau.stderr[-300:] if bau else "Frist")
    return urteil(lauf(["./t", "-1", fall], ort), f"C, „{fall}“")


def text_probe(nr, datei, alt, neu):
    ort = kopie(nr, datei, alt, neu)
    return urteil(lauf([sys.executable, str(TEST / "quelltext.py"), str(ort)], ort), "Quelltextprüfung")


c_teil = [(c_probe, *x) for x in C_FEHLER] + [(text_probe, *x) for x in TEXT_FEHLER]
soll = "rot"
if ART == "unverändert":
    soll = "grün"
    arbeit = [(c_probe, f"C {x}", "", "", "", x) for x in sorted({x[4] for x in C_FEHLER})]
    arbeit += [(text_probe, "Quelltext", "", "", "")]
else:
    arbeit = [x for x in c_teil if ART in x[1]]

shutil.rmtree(ORT, ignore_errors=True)
ORT.mkdir(parents=True)
subprocess.run(["clang", "-std=c11", "-O2", "-w", "-c", "-o", str(ORT / "modell.o"), str(TEST / "pa32_modell.c")], check=True)
schlecht = 0
for nr, (probe, name, *rest) in enumerate(arbeit):
    ergebnis, wo = probe(nr, *rest)
    if ergebnis != soll:
        schlecht += 1
        print(f"  {ergebnis.upper()} statt {soll}: {name}: {wo}", flush=True)
shutil.rmtree(ORT, ignore_errors=True)
if soll == "rot":
    print(f"Gegenproben{' ' + ART if ART else ''}: {len(arbeit)} eingebaute Fehler, {len(arbeit) - schlecht} erkannt")
else:
    print(f"Unveränderte Kopien: {len(arbeit)} Fälle, {len(arbeit) - schlecht} grün")
sys.exit(bool(schlecht))
