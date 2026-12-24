#!/usr/bin/env python3
"""Baut je einen Fehler ein und verlangt, dass ihn eine Prüfung meldet. Aufruf: gegenproben.py [unverändert]"""
import concurrent.futures
import pathlib
import shutil
import subprocess
import sys
import tempfile

TEST = pathlib.Path(__file__).resolve().parent
PROBE, WERKZEUGE = TEST.parent, TEST.parents[1]
K, D, S = "kern/probe_kern.c", "kern/probe_dienst.c", "bdm_schutzprobe.py"
I = ["-DSIM_MHZ=160", "-Ikern", "-Itest", "-I../bdm_leser/kern"]

C = [  # Name, Datei, alt, neu, Fall
    ("Positivliste umgangen", K, "    if (!schreiben_erlaubt(adresse, wert)) return BDM_VERBOTEN;\n", "", "liste"),
    ("Positivliste zu weit", K, "return wert == EEPROT_ZU || wert == ALLES_AUF;", "return wert == EEPROT_ZU || wert == ALLES_AUF || wert == FPROT_ZU;", "liste"),
    ("Probe ohne Vorprüfung", K, "    if (p->zustand != SP_Z_BEREIT) return SP_ZUSTAND;\n    if (memcmp", "    if (memcmp", "vorpruefung"),
    ("Startpegel egal", K, " || p->b.startpegel) return SP_ZUSTAND;", ") return SP_ZUSTAND;", "vorpruefung"),
    ("offener Chip erlaubt", K, "    if (f->urteil != BDM_GESPERRT)", "    if (f->urteil != BDM_GESPERRT && f->urteil != BDM_OFFEN)", "vorpruefung"),
    ("FPROT vorher egal", K, "p->fprot != ALLES_AUF || ", "", "vorpruefung"),
    ("EEPROT vorher egal", K, " || p->eeprot != EEPROT_AUF)", ")", "vorpruefung"),
    ("Chipnummer egal", K, "    if (memcmp(uuid, p->uuid, sizeof p->uuid) != 0) return SP_CHIP;\n", "    (void)uuid;\n", "vorpruefung"),
    ("Zeuge egal", K, "        if (e == SP_OK && anderes != zeuge) e = SP_ZEUGE;\n", "", "ausfall"),
    ("ohne Zeugen für EEPROT", K, "stellen(p, R_FPROT, FPROT_ZU, p->fprot_zu, p->eeprot_zu, &w)", "stellen(p, R_FPROT, ALLES_AUF, p->fprot_auf, p->eeprot_zu, &w)", "ausgang"),
    ("nur ein Versuch", K, "    for (int i = 0; i < VERSUCHE; i++) {\n        uint8_t anderes", "    for (int i = 0; i < 1; i++) {\n        uint8_t anderes", "kippen"),
    ("FCLKDIV egal", K, "    if (e == SP_OK && w != 0) e = SP_NACHBAR;\n", "", "kippen"),
    ("nach einem Fehler nicht halten", K, "    if (e != SP_OK) halten(p, SP_Z_FEHLER);\n", "", "leitung"),
    ("Dienst nimmt kurze Nummer", D, "strlen(text) != 16 || ", "", "dienst"),
    ("Dienst führt doppelt aus", D, "    if (strcmp(zeile, d->letzte_anfrage) == 0) return d->antwort;\n", "", "dienst"),
    ("Dienst nimmt fremde Kennung", D, "strcmp(befehl, \"HALLO\") != 0 && strcmp(kennung, d->kennung) != 0", "0", "dienst"),
]
PY = [  # Name, alt, neu, Fall
    ("GUT schon vor dem Ausschalten", '        self.festhalten("KEIN_ERGEBNIS", **self.werte)\n        return', "        self.festhalten(gesamt, **self.werte)\n        return", "ausgang"),
    ("vor der Probe nichts vermerkt", '        self.festhalten("KEIN_ERGEBNIS")\n', "", "abbruch"),
    ("Verschärfen egal", 'if all(w[f"{r}_zu"] == ZU[r] for r in wort):', "if True:", "ausgang"),
    ("andere Werte gelten als bleibt", '.get(w[f"{r}_auf"], "kein Ergebnis")', '.get(w[f"{r}_auf"], "nicht aufhebbar")', "ausgang"),
    ("nur FPROT zählt", 'bleibt = [r for r in wort if', 'bleibt = [r for r in ("fprot",) if', "ausgang"),
    ("Stromtrennung nicht belegt", 'if h["kennung"] == self.kennung or h.get("grund") != "1":', "if False:", "abbruch"),
    ("Schutz danach egal", 'if f["ergebnis"] != "OK" or jetzt != VORHER:', "if False:", "abbruch"),
    ("anderer Chip danach", 'if f["uuid"] != self.uuid:', "if False:", "abbruch"),
    ("unbekannter Chip", "if self.uuid not in self.a.bekannt:", "if False:", "abbruch"),
    ("fremder ESP", 'if h.get("mac") != C3:', "if False:", "abbruch"),
    ("ohne Ja", '.strip().lower() != "ja"', '.strip().lower() == "?"', "abbruch"),
    ("kürzer stromlos", "STROMLOS_S = 10", "STROMLOS_S = 5", "stromlos"),
    ("zu frühes Einstecken egal", "            if port() is not None:\n                print(\"   Zu früh", "            if False:\n                print(\"   Zu früh", "stromlos"),
    ("Trockenlauf nicht gekennzeichnet", 'inhalt["trocken"] = True', "pass", "trocken"),
]
TEXT = [  # Name, Datei, alt, neu
    ("drittes Register", K, "    default: return false;", "    case R_SOPT1: return true;\n    default: return false;"),
    ("andere Adresse", K, "#define R_FPROT 0x3028u", "#define R_FPROT 0x3020u"),
    ("Startbefehl", K, "    return leitung(p, e);\n}\n\n// Dreimal", "    byte_senden(&p->b, 8);\n    return leitung(p, e);\n}\n\n// Dreimal"),
    ("Schreiber eingebunden", K, "../../bdm_leser/kern/bdm_kern.c", "../../bdm_schreiber/kern/schreiber_kern.c"),
    ("Schreiber im Hauptprogramm", "esp/main/main.c", "void app_main(void)\n", "#include \"../../../bdm_schreiber/kern/schreiber_kern.c\"\nvoid app_main(void)\n"),
    ("FSTAT im Hauptprogramm", "esp/main/main.c", "void app_main(void)\n", "#define R_START 0x3026u\nvoid app_main(void)\n"),
    ("Dienst schreibt selbst", D, "        sp_befund(s, &p);\n", "        sp_befund(s, &p);\n        register_schreiben(s, 1, 1);\n"),
    ("Störung am echten Gerät", S, "if a.stoerung and not a.trocken:", "if False:"),
    ("Aufspielen auf jedes Board", "aufspielen.sh", '[ "$MAC" = "$C3" ]', '[ -n "$MAC" ]'),
]


def lauf(befehl, ort):
    try:
        return subprocess.run(befehl, cwd=ort, capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired:
        return None


def probe(nr, eintrag):
    art, name, *rest = eintrag
    ort = ORT / str(nr) / "werkzeuge/bdm_schutzprobe"
    shutil.copytree(PROBE, ort, ignore=shutil.ignore_patterns("build", "__pycache__", "sdkconfig"))
    for n in ("bdm_leser", "bdm_schreiber", "bdm_abgleich"):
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
        b = lauf(["clang", "-std=c11", "-O1", "-w", *I, "-o", "t", "test/probe_test.c", D, str(ORT / "modell.o")], ort)
        if b is None or b.returncode:
            return name, "kaputt", b.stderr[-300:] if b else "Frist"
        e = lauf(["./t", "-1", fall], ort)
    elif art == "PY":
        (ort / "test/build").mkdir()
        shutil.copy2(TEST / "build/probe_host", ort / "test/build")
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
    subprocess.run(["make", "-s", "-C", str(TEST), "build/probe_host"], check=True)
    subprocess.run(["clang", "-std=c11", "-O2", "-w", "-DSIM_MHZ=160", "-c", "-o", str(ORT / "modell.o"), str(TEST / "probe_modell.c")], check=True)
    with concurrent.futures.ThreadPoolExecutor(3) as p:
        for name, ist, text in p.map(lambda x: probe(*x), enumerate(arbeit)):
            if ist != soll:
                schlecht += 1
                print(f"  {ist.upper()} statt {soll}: {name} {text}", flush=True)
finally:
    shutil.rmtree(ORT, ignore_errors=True)
print(f"{'Unveränderte Kopien' if unveraendert else 'Gegenproben'}: {len(arbeit)}, davon {len(arbeit) - schlecht} {soll}")
sys.exit(bool(schlecht))
