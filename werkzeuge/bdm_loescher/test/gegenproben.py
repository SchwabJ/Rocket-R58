#!/usr/bin/env python3
"""Baut je einen Fehler ein und verlangt, dass ihn eine Prüfung meldet. Aufruf: gegenproben.py [unverändert]"""
import concurrent.futures
import pathlib
import shutil
import subprocess
import sys
import tempfile

TEST = pathlib.Path(__file__).resolve().parent
LOESCHER, WERKZEUGE = TEST.parent, TEST.parents[1]
K, L, D, S, A = "kern/loescher_kern.c", "kern/lage_kern.c", "kern/loescher_dienst.c", "bdm_loeschen.py", "abbild.py"
I = ["-DSIM_MHZ=160", "-Ikern", "-Itest", "-I../bdm_schreiber/test", "-I../bdm_schreiber/kern", "-I../bdm_leser/kern"]

VOR = "    if (!s->warm && l->loeschungen == 0) e = vorprobe(l);\n"
C = [  # Name, Datei, alt, neu, Fall
    ("Löschen ohne geprüftes Abbild", K, ["    if (!l->abbild_gut) return SB_VERBOTEN;\n    sb_ergebnis_t e = chip_pruefen", "        if (!l->abbild_gut) return SB_VERBOTEN;\n"],
     ["    sb_ergebnis_t e = chip_pruefen", ""], "abbild"),
    ("falsche Chipnummer egal", K, ["    if (memcmp(s->uuid, uuid, sizeof s->uuid) != 0) return SB_KENNUNG;\n", "        if (e == SB_OK && memcmp(w, uuid, sizeof w) != 0) e = SB_KENNUNG;\n"], ["", ""], "chip"),
    ("unvollständiges Abbild", K, "if (l->puffer->da[i] != 0xFFu) return", "if (l->puffer->da[i] != 0xFFu && !l) return", "abbild"),
    ("Prüfsumme des Abbilds egal", K, "!= summe) return \"SUMME\"", "!= summe && !l) return \"SUMME\"", "abbild"),
    ("Abbild darf sperren", K, "|| p[7] != 0xFEu)", ")", "abbild"),
    ("Abbild darf schützen", K, "if (!nur_ff(p, 7) ||", "if (", "abbild"),
    ("Resetvektor ins Leere", K, "|| *im_abbild(l, (uint16_t)start) == 0xFFu", "", "abbild"),
    ("Füllmarke egal", K, "return \"FUELLMARKE\"", "continue", "abbild"),
    ("Kopien der Einstellungen egal", K, "if (!nur_ff(eeprom, LO_RING)) return \"EEPROM\";", "", "abbild"),
    ("neue Daten nach der Prüfung", K, "    l->abbild_gut = l->geloescht = false;", "    l->geloescht = false;", "abbild"),
    ("neue Daten ohne neues Löschen", K, "    l->abbild_gut = l->geloescht = false;", "    l->abbild_gut = false;", "chip"),
    ("Sicherheitsphrase nicht zuerst", K, "e = setzen(l, LO_FLASH_PROGRAMMIEREN, LO_SICHERHEIT, im_abbild(l, LO_SICHERHEIT));", "e = SB_OK;", "ablauf"),
    ("Sicherheitsphrase nicht zurückgelesen", K, "e = setzen(l, LO_FLASH_PROGRAMMIEREN, LO_SICHERHEIT, im_abbild(l, LO_SICHERHEIT));",
     "e = flash_befehl(l, LO_FLASH_PROGRAMMIEREN, LO_SICHERHEIT, im_abbild(l, LO_SICHERHEIT));", "flashfehler"),
    ("Löschen nicht am Speicher geprüft", K, ["        if (e == SB_OK || e == SB_ZWEIFEL) e = block_vergleichen(l, LO_SICHERHEIT, leer, SB_PHRASE);\n        if (e == SB_OK) e = block_vergleichen(l, LO_EINSTIEG, leer, SB_PHRASE);\n"],
     ["        if (e == SB_ZWEIFEL) e = SB_OK;\n"], "offen"),
    ("Resetvektor nicht zuletzt", K, "if (a != LO_SICHERHEIT && a != LO_EINSTIEG)", "if (a != LO_SICHERHEIT)", "strom"),
    ("Resetvektor ohne Vergleich", K, "if (!l->verglichen[i]) return SB_ZUSTAND;", ";", "chip"),
    ("Vergleich gilt nach neuem Schreiben weiter", K, "return SB_VERBOTEN;\n    memset(l->verglichen, 0, sizeof l->verglichen);", "return SB_VERBOTEN;", "chip"),
    ("Schreiben ohne Löschen", K, "return l->geloescht && l->abbild_gut", "return l->abbild_gut", "chip"),
    ("FCCOB nicht zurückgelesen", K, "if (e == SB_OK && w != wort[i][0]) return SB_RUECKLESEN;", "", "kippen"),
    ("Datenbyte nicht zurückgelesen", K, "if (e == SB_OK && w != wort[i][1]) return SB_RUECKLESEN;", "", "kippen"),
    ("Schutzfehler übersehen", K, "    if (s->fstat & FEHLERMARKEN) {", "    if (s->fstat & 0x20u) {", "schutz"),
    ("abgewiesenes Löschen mitgezählt", K, "        if (code == LO_ALLES_LOESCHEN) l->loeschungen--;\n", "", "schutz"),
    ("nur ein Löschversuch", K, "#define VERSUCHE_LOESCHEN 5", "#define VERSUCHE_LOESCHEN 1", "flashfehler"),
    ("FSEC-Register statt Flash", L, "if (lage_offen(a->fsec) || (a->warm && (nv != 0 || !nv_gleich)))", "if (lage_offen(a->fsec))", "neustart"),
    ("Reset-Fehler nicht erkannt", L, "!a->warm && (f->fstat[0] & 0x03u) != 0 ? LO_RESETFEHLER : LO_GESPERRT", "LO_GESPERRT", "doppelbit"),
    ("nach Reset weiterschreiben", K, "if (!a.warm || a.lage != LO_OFFEN || memcmp(a.uuid, s->uuid, sizeof a.uuid) != 0) l->geloescht = false;", "l->geloescht = l->geloescht || a.lage == LO_OFFEN;", "strom"),
    ("Programmieren auf beschriebene Zellen", K, "|| !nur_ff(ist, n) || nur_ff(w, n)) return g;", ") return g;", "flashfehler"),
    ("Verbinden nur einmal", K, "    if (s->zustand != SB_Z_HALTEN) halten(s, SB_Z_FEHLER);", "    if (s->zustand != SB_Z_HALTEN && s->zustand != SB_Z_FEHLER) { f->ergebnis = BDM_ZUSTAND; return; }", "chip"),
    ("EEPROM-Byte nur unten", K, "wort[2 + i][0] = wort[2 + i][1] = w[i];", "wort[2 + i][0] = w[i];", "ablauf"),
    ("keine Vorprobe", K, VOR, "", "vorprobe"),
    ("Warnung der Spannung egal", K, "l->stufe < STUFE_NOETIG) {", "l->stufe > 9u) {", "vorprobe"),
    ("RESET-Pin bleibt an", K, "sb_ergebnis_t e = setzen_und_lesen(s, R_SOPT1, SOPT1_OHNE_RESET);", "sb_ergebnis_t e = SB_OK;", "vorprobe"),
    ("Register der Vorprobe nicht zurückgelesen", K, "return e == SB_OK && w != wert ? SB_RUECKLESEN : e;", "return e;", "vorprobe"),
    ("Einbruch nicht gemeldet", K, "l->einbruch = (w & LVWF) != 0;", "l->einbruch = false;", "vorprobe"),
    ("Vorprobe im Fenster", K, "if (!s->warm && l->loeschungen == 0) e", "if (l->loeschungen < 99) e", "neustart"),
    ("leerer Chip wird nochmals gelöscht", K, "if (e == SB_OK && schon != SB_OK) e = flash_befehl", "if (e == SB_OK) e = flash_befehl", "vorprobe"),
    ("anderer Löschbefehl", K, "#define LO_ALLES_LOESCHEN 0x08u", "#define LO_ALLES_LOESCHEN 0x0Bu", "ablauf"),
    ("doppelte Anfrage doppelt ausgeführt", D, "if (strcmp(zeile, d->letzte_anfrage) == 0) return d->antwort;", "", "dienst"),
    ("Anfrage aus altem Start", D, "strcmp(kennung, d->kennung) != 0) return", "strcmp(kennung, d->kennung) != 0 && !d) return", "dienst"),
    ("Prüfsumme der Zeile egal", D, "!= sb_crc(zeile, (size_t)(stern - zeile)) ||", "== 0x10000u ||", "dienst"),
]
PY = [
    ("fehlende Messung egal", A, "    if fehlt:\n", "    if fehlt and not liste:\n", "freigabe"),
    ("alter Freigabe-Bau genügt", A, "    if b.returncode:\n", "    if b.returncode > 9:\n", "freigabe"),
    ("ohne Schutzprobe", A, "    if not gut:\n", "    if False:\n", "schutzprobe"),
    ("Schutzprobe eines anderen Chips", A, 'j["uuid"] == uuid and ', "", "schutzprobe"),
    ("Schutzprobe ohne Neueinschalten", A, "\n               and all(nach[r] == vor[r] for r in (\"fprot\", \"eeprot\", \"fclkdiv\"))", "", "schutzprobe"),
    ("Schutzprobe ohne Ergebnis", A, 'j["ergebnis"] == "GUT" and ', "", "schutzprobe"),
    ("Taktabgleich egal", A, 'if not uuid.endswith(j["trimm_chip"]):', "if False:", "schutzprobe"),
    ("zu wenig Spannung nicht genannt", S, 'text = VORPROBE.get(w.get("vorprobe", ""), text)', "pass", "sperren"),
    ("nach einem Reset weiter", S, 'if f["ergebnis"] == "STATUSFEHLER":', "if False:", "scheitert"),
    ("Füllmarke „leer“", A, "RING, PLAETZE, FOLGE, VOLL = 192, 32, 16, 3", "RING, PLAETZE, FOLGE, VOLL = 192, 32, 16, 0", "abbild"),
    ("Satz nicht verlangt", S, '.strip() != soll:', '.strip() == "":', "sperren"),
    ("offener Chip wird gelöscht", S, 'if f["lage"].startswith("OFFEN") and not self.stand.d and not self.traegt_unseres():', "if False:", "sperren"),
    ("unsere eigene Software gilt als fremd", S, " and not self.traegt_unseres():", ":", "sperren"),
    ("geschützt nach Abbruch: stecken lassen", S, 'if w["ergebnis"] == "SCHUTZ" and (self.lage == "RESETFEHLER" or not erster or self.unfertig)', 'if w["ergebnis"] == "SCHUTZ" and self.lage == "RESETFEHLER"', "ablauf"),
    ("zu wenig Spannung nach Abbruch: stecken lassen", S, 'elif w.get("vorprobe") in VORPROBE and self.unfertig', 'elif False and self.unfertig', "ablauf"),
    ("Ablage nicht zurückgesetzt", S, "for name, inhalt in dateien.items():", "for name, inhalt in ():", "ablauf"),
    ("anderer Chip egal", S, ['        if f["uuid"] != self.uuid:\n            raise Abbruch(f"Falscher Chip: angeschlossen ist {f[\'uuid\']}. Es wurde nichts verändert.")\n'], ["        self.uuid = f['uuid']\n"], "sperren"),
    ("Version des Löschers egal", S, 'if h.get("version") != "L2":', "if False:", "sperren"),
    ("Zurücklesen egal", S, "if flash != self.soll or eeprom != self.ee:", "if False:", "scheitert"),
    ("Stand nicht vorher abgelegt", S, "abbild=hashlib.sha256(self.alles).hexdigest(), fertig=False,", "abbild=hashlib.sha256(self.alles).hexdigest(), fertig=True,", "strom"),
    ("keine Warnung nach dem Abbruch", S, "        if not self.begonnen:\n            return\n", "        return\n", "strom"),
    ("ohne Terminal", S, "if a.art == \"aufspielen\" and not (sys.stdin.isatty()", "if False and not (sys.stdin.isatty()", "terminal"),
]
TEXT = [
    ("Abbild am echten Gerät", S, 'or (a.art == "aufspielen" and a.trocken))', 'or a.art == "aufspielen")'),
    ("vierter Flash-Befehl", K, "    default: return SB_VERBOTEN;\n    }\n    sb_ergebnis_t e = fertig", "    case 0x0A: letztes = 1; us = 1; break;\n    default: return SB_VERBOTEN;\n    }\n    sb_ergebnis_t e = fertig"),
    ("Dienst startet selbst", D, "    k->bdm = BDM_OK;\n", "    k->bdm = BDM_OK;\n    if (zahlwert) starten(k);\n"),
    ("Umweg am Freigabe-Bau vorbei", S, "if self.trocken else abbild.freigabe()", "if self.a.abbild else abbild.freigabe()"),
    ("Schalter zum Umgehen", S, '    p.add_argument("--stoerung"', '    p.add_argument("--egal")\n    p.add_argument("--stoerung"'),
    ("Abbild vor dem Löschen nicht geprüft", D, "    if (lo_abbild(&d->kern, (uint16_t)summe)) return SB_VERBOTEN;", "    "),
]


def lauf(befehl, ort):
    try:
        return subprocess.run(befehl, cwd=ort, capture_output=True, text=True, timeout=100)
    except subprocess.TimeoutExpired:
        return None


def probe(nr, art, name, datei, alt, neu, fall):
    ort = ORT / f"{nr:02}/bdm_loescher"
    shutil.copytree(LOESCHER, ort, ignore=shutil.ignore_patterns("build", "__pycache__", "sdkconfig"))
    for n in ("bdm_leser", "bdm_schreiber", "s08"):
        (ort.parent / n).symlink_to(WERKZEUGE / n)
    if datei:
        t = (ort / datei).read_text()
        for a, n in zip(alt, neu) if isinstance(alt, list) else [(alt, neu)]:
            if t.count(a) != 1:
                return name, "passt nicht", f"{t.count(a)}-mal: {a[:60]}"
            t = t.replace(a, n)
        (ort / datei).write_text(t)
    if art == "C":
        b = lauf(["clang", "-std=c11", "-O1", "-w", *I, "-o", "t", "test/loescher_test.c", "kern/ansehen_kern.c", D, str(ORT / "modell.o")], ort)
        if b is None or b.returncode:
            return name, "kaputt", b.stderr[-300:] if b else "Frist"
        e = lauf(["./t", "-1", fall], ort)
    elif art == "PY":
        shutil.copytree(TEST / "build/fw", ort / "test/build/fw")
        for n in ("loescher_host", "marke_test"):
            shutil.copy2(TEST / "build" / n, ort / "test/build" / n)
        for n in (S, A):  # Ablage und Original liegen im echten Repo, gelesen wird dort nur
            t = (ort / n).read_text()
            (ort / n).write_text(t.replace("REPO = HIER.parent.parent\n", f"REPO = pathlib.Path({str(WERKZEUGE.parent)!r})\n"))
        e = lauf([sys.executable, "test/skript_test.py", "-1", fall], ort)
    else:
        e = lauf([sys.executable, str(TEST / "quelltext.py"), str(ort)], ort)
    shutil.rmtree(ort.parent, ignore_errors=True)
    if e is None:
        return name, "kaputt", "Frist"
    if e.returncode == 0:
        return name, "grün", ""
    if e.returncode == 1 and "  FEHLER " in e.stdout and "Traceback" not in e.stderr:
        return name, "rot", ""
    return name, "kaputt", f"Ende {e.returncode} {e.stdout[-300:]} {e.stderr[-300:]}"


unveraendert = sys.argv[1:] == ["unverändert"]
if unveraendert:
    arbeit = [("C", x, None, "", "", x) for x in sorted({p[4] for p in C})] + [("PY", x, None, "", "", x) for x in sorted({p[4] for p in PY})] + [("T", "Quelltext", None, "", "", "")]
else:
    arbeit = [("C", *p) for p in C] + [("PY", *p) for p in PY] + [("T", *p, "") for p in TEXT]
soll = "grün" if unveraendert else "rot"
ORT = pathlib.Path(tempfile.mkdtemp(prefix="gegenproben_"))
schlecht = 0
try:
    subprocess.run(["make", "-s", "-C", str(TEST), "build/loescher_host", "build/marke_test", "build/fw/hal/pruefbau.pruef"], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["clang", "-std=c11", "-O2", "-w", "-DSIM_MHZ=160", "-c", "-o", str(ORT / "modell.o"), str(WERKZEUGE / "bdm_schreiber/test/pa32_modell.c")], check=True)
    with concurrent.futures.ThreadPoolExecutor(3) as p:
        for name, ist, text in p.map(lambda x: probe(x[0], *x[1]), enumerate(arbeit)):
            if ist != soll:
                schlecht += 1
                print(f"  {ist.upper()} statt {soll}: {name} {text}", flush=True)
finally:
    shutil.rmtree(ORT, ignore_errors=True)
print(f"{'Unveränderte Kopien' if unveraendert else 'Gegenproben'}: {len(arbeit)}, davon {len(arbeit) - schlecht} {soll}")
sys.exit(bool(schlecht))
