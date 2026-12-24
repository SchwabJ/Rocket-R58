#!/usr/bin/env python3
"""Baut je einen Fehler ein und verlangt, dass ihn eine Prüfung meldet. Aufruf: gegenproben.py [unverändert]"""
import concurrent.futures
import pathlib
import shutil
import subprocess
import sys
import tempfile

TEST = pathlib.Path(__file__).resolve().parent
ABGLEICH, WERKZEUGE = TEST.parent, TEST.parents[1]
K, D, S = "kern/abgleich_kern.c", "kern/abgleich_dienst.c", "bdm_abgleich.py"
I = ["-DSIM_MHZ=160", "-Ikern", "-I../bdm_schreiber/test", "-I../bdm_leser/kern"]

C = [  # Name, Datei, alt, neu, Fall
    ("Schreibliste umgangen", K, "    if (!schreiben_erlaubt(adresse, wert)) return BDM_VERBOTEN;\n", "", "liste"),
    ("Schreibliste zu weit", K, "return wert <= 1u;", "return true;", "liste"),
    ("Trimmwert ohne Grenze", K, "trimm > AB_TRIMM_MAX || ", "", "liste"),
    ("Messungen ohne Grenze", K, "|| n > AB_MESSUNGEN_MAX", "", "liste"),
    ("Punkt ohne Verbindung", K, "    if (a->zustand != AB_Z_BEREIT) return AB_ZUSTAND;\n    if (trimm", "    if (trimm", "zustand"),
    ("Ende ohne Verbindung", K, "    if (a->zustand != AB_Z_BEREIT) return AB_ZUSTAND;\n    uint8_t teiler", "    uint8_t teiler", "zustand"),
    ("Startpegel egal", K, " || a->b.startpegel) return AB_ZUSTAND;", ") return AB_ZUSTAND;", "zustand"),
    ("Brücke noch drin beendet alles", K, "        bdm_halten();\n        return leitung(a, f->ergebnis);", "        return schluss(a, leitung(a, f->ergebnis));", "zustand"),
    ("C1 egal", K, "a->ics[0] != ICS_C1_SOLL || ", "", "startwert"),
    ("C2 egal", K, "a->ics[1] != ICS_C2_SOLL || ", "", "startwert"),
    ("C4 egal", K, "a->ics[3] > 1u || ", "", "startwert"),
    ("Anfangswert fest 80", K, "(uint16_t)(a->ics[2] << 1 | a->ics[3])", "256", "startwert"),
    ("Anfangswert nicht zurück", K, "e = stellen(a, a->anfang)", "e = stellen(a, a->trimm)", "genau"),
    ("Feinbit verkehrt", K, "c4 = trimm & 1u;", "c4 = (uint8_t)(~trimm & 1u);", "genau"),
    ("keine Wartezeit für die FLL", K, "        bdm_pause_us(EINSCHWINGEN_US);\n", "", "genau"),
    ("Zeiten nach dem Schritt nicht neu", K, "    zeiten_rechnen(&a->b, *sync);\n", "", "schnell"),
    ("LOCK egal", K, "        if ((s & ICS_S_MASKE) == ICS_S_SOLL) return", "        if (s || !s) return", "lock"),
    ("10 MHz egal", K, "sync < SYNC_SCHNELLSTE ? AB_ZU_SCHNELL : AB_OK", "sync ? AB_OK : AB_ZU_SCHNELL", "schnell"),
    ("bei zu schnell nicht zurück", K, "            const ab_ergebnis_t zurueck = schritt(a, vorher);\n            return zurueck == AB_OK ? AB_ZU_SCHNELL : zurueck;",
     "            return e;", "schnell"),
    ("große Schritte", K, "#define SCHRITT_MAX 8u", "#define SCHRITT_MAX 64u", "schnell"),
    ("Bereich der Bitebene egal", K, "    if (*sync < SYNC_MIN || *sync > SYNC_MAX) return leitung(a, BDM_TAKT_BEREICH);\n", "", "schnell"),
    ("nicht zurückgelesen", K, "        if (w[2] != c3 || w[3] != c4) e = AB_RUECKLESEN;\n", "", "kippen"),
    ("Rücklesen nur einmal versucht", K, "i < VERSUCHE && e == AB_RUECKLESEN; i++) {\n        uint8_t w", "i < 1 && e == AB_RUECKLESEN; i++) {\n        uint8_t w", "kippen"),
    ("nur eine Messung", K, "m->n < n && e", "m->n < 1 && e", "genau"),
    ("Ausreißer zählen mit", K, "        if (e == BDM_OK && m->max - m->min > m->min / 50u) e = BDM_SYNC_SCHWANKT;\n", "", "leitung"),
    ("beim Halten gegen den Chip", K, "    bdm_warte_bis(bdm_takt() + a->b.z.bit);\n", "", "genau"),
    ("nach einem Fehler nicht halten", K, "    halten(a, AB_Z_FEHLER);\n", "", "lock"),
    ("Dienst nimmt halbe Zahlen", D, "if (*ende != (i ? '\\0' : ' ')) return false;", "", "dienst"),
    ("Dienst führt doppelt aus", D, "    if (strcmp(zeile, d->letzte_anfrage) == 0) return d->antwort;\n", "", "dienst"),
    ("Dienst nimmt fremde Kennung", D, "strcmp(befehl, \"HALLO\") != 0 && strcmp(kennung, d->kennung) != 0", "0", "dienst"),
    ("Prüfsumme egal", D, "strtoul(stern + 1, &ende, 16) != bdm_crc(zeile, (size_t)(stern - zeile))", "!strtoul(\"1\", &ende, 16)", "dienst"),
]
PY = [  # Name, alt, neu, Fall
    ("falsches Ziel", "ZIEL_MHZ = 9.216 ", "ZIEL_MHZ = 9.25 ", "gut"),
    ("hört am Ziel auf", "DARUEBER = 0.01", "DARUEBER = -0.004", "gut"),
    ("nimmt den schlechtesten", "bester = min(wahl", "bester = max(wahl", "gut"),
    ("Richtung verkehrt", "zu_langsam = kurve[anfang] > SOLL", "zu_langsam = kurve[anfang] < SOLL", "gut"),
    ("Restabweichung egal", "if abs(prozent(takte)) > GRENZE * 100:", "if False:", "abbruch"),
    ("Runden dürfen wandern", "if any(max(r) - min(r) > SOLL * STREUUNG for r in runden.values()):", "if False:", "abbruch"),
    ("starre Antworten egal", "if 2 * len(self.starr) > len(kurve):", "if False:", "abbruch"),
    ("Kennung des Programms egal", 'if h.get("version") != "T1":', "if False:", "abbruch"),
    ("Takt des ESP egal", 'if h.get("takt") != str(CPU_MHZ):', "if False:", "abbruch"),
    ("Ende des Bereichs egal", "if not 0 <= t <= TRIMM_MAX:", "if False:", "abbruch"),
    ("Anfangswert bleibt weg", 'w = self.s.frage("ENDE", 8.0)', 'w = {"ergebnis": "OK"}', "gut"),
    ("Trockenlauf gibt Beleg aus", "        if self.a.trocken:\n            print(\"Trockenlauf: kein Beleg", "        if False:\n            print(\"Trockenlauf: kein Beleg", "trocken"),
    ("Trockenlauf im Protokoll nicht genannt", "TROCKENLAUF, KEINE MESSUNG", "", "trocken"),
    ("Register im Beleg verdreht", "0x{trimm >> 1:02X} FTRIM", "0x{trimm & 255:02X} FTRIM", "beleg"),
    ("volle Chipnummer im Beleg", "{self.uuid[-4:]}", "{self.uuid}", "beleg"),
]
TEXT = [  # Name, Datei, alt, neu
    ("drittes Register", K, "    case R_ICS_C4: return", "    case R_ICS_C2: return true;\n    case R_ICS_C4: return"),
    ("andere Adresse", K, "#define R_ICS_C4 0x303Bu", "#define R_ICS_C4 0x3039u"),
    ("Schreiber eingebunden", K, "../../bdm_leser/kern/bdm_kern.c", "../../bdm_schreiber/kern/schreiber_kern.c"),
    ("Schreiber im Hauptprogramm", "esp/main/main.c", "void app_main(void)\n", "#include \"../../../bdm_schreiber/kern/schreiber_kern.c\"\nvoid app_main(void)\n"),
    ("Flash-Controller im Hauptprogramm", "esp/main/main.c", "void app_main(void)\n", "#define R_FCCOBHI 0x302Au\nvoid app_main(void)\n"),
    ("zweite Schreibstelle", K, "        if (e == AB_OK) e = register_schreiben(a, R_ICS_C4, c4);", "        if (e == AB_OK) e = register_schreiben(a, R_ICS_C4, c4);\n        register_schreiben(a, 0x3028u, 0xFFu);"),
    ("Dienst schreibt selbst", D, "        ab_befund(a, &p);\n", "        ab_befund(a, &p);\n        register_schreiben(a, 1, 1);\n"),
    ("Skript schreibt pins.def", S, "    def los(self):\n", "    def los(self):\n        pathlib.Path('pins.def').write_text('')\n"),
    ("Störung am echten Gerät", S, "if a.stoerung and not a.trocken:", "if False:"),
    ("harter Neustart beim Aufspielen", "aufspielen.sh", "watchdog_reset", "hard_reset"),
]


def lauf(befehl, ort):
    try:
        return subprocess.run(befehl, cwd=ort, capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired:
        return None


def probe(nr, eintrag):
    art, name, *rest = eintrag
    ort = ORT / str(nr) / "werkzeuge/bdm_abgleich"
    shutil.copytree(ABGLEICH, ort, ignore=shutil.ignore_patterns("build", "__pycache__", "sdkconfig"))
    for n in ("bdm_leser", "bdm_schreiber"):
        (ort.parent / n).symlink_to(WERKZEUGE / n)
    for n in ("firmware", "docs"):
        (ort.parent.parent / n).symlink_to(WERKZEUGE.parent / n)
    datei, alt, neu, fall = (rest + [""])[:4] if art != "PY" else (S, *rest)
    if alt is not None:
        t = (ort / datei).read_text()
        for x, y in zip([alt] if isinstance(alt, str) else alt, [neu] if isinstance(neu, str) else neu):
            if t.count(x) != 1:
                return name, "kaputt", f"{t.count(x)}-mal gefunden: {x[:60]}"
            t = t.replace(x, y)
        (ort / datei).write_text(t)
    if art == "C":
        b = lauf(["clang", "-std=c11", "-O1", "-w", *I, "-o", "t", "test/abgleich_test.c", D, str(ORT / "modell.o")], ort)
        if b is None or b.returncode:
            return name, "kaputt", b.stderr[-300:] if b else "Frist"
        e = lauf(["./t", "-1", fall], ort)
    elif art == "PY":
        (ort / "test/build").mkdir()
        shutil.copy2(TEST / "build/abgleich_host", ort / "test/build")
        e = lauf([sys.executable, "test/skript_test.py", "-1", fall], ort)
    else:
        e = lauf([sys.executable, str(TEST / "quelltext.py"), str(ort)], ort)
    shutil.rmtree(ort.parent.parent, ignore_errors=True)
    if e is None:
        return name, "kaputt", "Frist"
    if e.returncode == 0:
        return name, "grün", ""
    if e.returncode == 1 and "  FEHLER " in e.stdout and "Traceback" not in e.stderr:
        return name, "rot", ""
    return name, "kaputt", f"Ende {e.returncode} {e.stdout[-300:]} {e.stderr[-300:]}"


unveraendert = sys.argv[1:] == ["unverändert"]
if unveraendert:
    arbeit = [("C", x, K, None, "", x) for x in sorted({p[4] for p in C})] + [("PY", x, None, "", x) for x in sorted({p[3] for p in PY})] + [("T", "Quelltext", K, None, "")]
else:
    arbeit = [("C", *p) for p in C] + [("PY", *p) for p in PY] + [("T", *p) for p in TEXT]
soll = "grün" if unveraendert else "rot"
ORT = pathlib.Path(tempfile.mkdtemp(prefix="gegenproben_"))
schlecht = 0
try:
    subprocess.run(["make", "-s", "-C", str(TEST), "build/abgleich_host"], check=True)
    subprocess.run(["clang", "-std=c11", "-O2", "-w", "-DSIM_MHZ=160", "-c", "-o", str(ORT / "modell.o"), str(WERKZEUGE / "bdm_schreiber/test/pa32_modell.c")], check=True)
    with concurrent.futures.ThreadPoolExecutor(3) as p:
        for name, ist, text in p.map(lambda x: probe(*x), enumerate(arbeit)):
            if ist != soll:
                schlecht += 1
                print(f"  {ist.upper()} statt {soll}: {name} {text}", flush=True)
finally:
    shutil.rmtree(ORT, ignore_errors=True)
print(f"{'Unveränderte Kopien' if unveraendert else 'Gegenproben'}: {len(arbeit)}, davon {len(arbeit) - schlecht} {soll}")
sys.exit(bool(schlecht))
