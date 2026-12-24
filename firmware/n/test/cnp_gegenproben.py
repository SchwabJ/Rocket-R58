#!/usr/bin/env python3
"""Baut cnp_test.c, lässt ihn laufen und baut dann je einen Wächter aus: Jedes Mal muss der Test rot werden.
Aufruf: cnp_gegenproben.py <Arbeitsordner> <cJSON> <protokoll/erzeugt>"""
import os
import pathlib
import subprocess
import sys

HIER = pathlib.Path(__file__).resolve().parent
N, WURZEL = HIER.parent, HIER.parents[2]
W, KERN = WURZEL / "werkzeuge", N / "components/n_kern"
ORT, CJSON, ERZEUGT = pathlib.Path(sys.argv[1]), sys.argv[2], sys.argv[3]
API, LAUF = KERN / "src/n_cnp.c", N / "components/n_cnp/n_cnp_lauf.c"
FLAGGEN = ["-std=gnu11", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-DSIM_MHZ=160", "-Wno-deprecated-declarations",
           *(f"-I{p}" for p in (KERN / "include", KERN / "src", ERZEUGT, WURZEL / "firmware/gemeinsam", CJSON, W / "bdm_schreiber/test", W / "bdm_loescher/test",
                                W / "bdm_loescher/kern", W / "bdm_schreiber/kern", W / "bdm_leser/kern"))]
WARN = ["-Wall", "-Wextra", "-Werror", "-Wshadow", "-Wformat=2", "-Wno-format-nonliteral", "-Wstrict-prototypes"]
FEST = [HIER / "cnp_test.c", KERN / "src/n_json.c", W / "bdm_loescher/kern/loescher_kern.c", W / "bdm_loescher/kern/ansehen_kern.c", W / "bdm_schreiber/test/pa32_modell.c",
        pathlib.Path(CJSON) / "cJSON.c"]
PROBEN = [  # Name, Datei, alt, neu
    ("Schutzprobe egal (Anfrage)", API, 'if (strcmp(c->probe, chip) != 0)\n', 'if (0)\n'),
    ("Schutzprobe egal (vor dem Löschen)", API, 'if (strcmp(gelesen, c->probe) != 0)', 'if (0)'),
    ("schlechtes Ergebnis abgelegt", API, 'const bool gut = strcmp(e->valuestring, "GUT") == 0;', 'const bool gut = true;'),
    ("nicht gespeichert gilt trotzdem", API, "(int64_t)z->valuedouble)) return", "(int64_t)z->valuedouble) && !c) return"),
    ("umgesteckter Chip", API, "strcmp(gelesen, auftrag) != 0)", "0)"),
    ("Strom aus der Maschine (Anfrage)", API, "    if (c->pf.versorgt(x)) return", "    if (0) return"),
    ("Update über CN4 läuft", API, "if (n_flash_belegt(c->k->fl)) return", "if (0) return"),
    ("Bestätigung egal", API, "strcmp(w->valuestring, NC_BESTAETIGUNG) != 0", "0"),
    ("nicht angesehen", API, "if (c->zustand != NC_FERTIG || !c->da) return", "if (0) return"),
    ("fremde Software löschen", API, "if (a->software == NC_SW_FREMD) return", "if (0) return"),
    ("falscher Taktabgleich", API, "strcmp(c->abbild.trimm_chip, chip + 12) != 0", "0"),
    ("Sperre egal", API, "if (k->sperre && ", "if (0 && "),
    ("Prüfsumme des Abbilds egal", API, "if (c != zahl(d + 6, 2)) return false;", ""),
    ("Freigabe vor dem Löschen fehlt", LAUF, "if (*g) return SCHLUSS;", "*g = 0;"),
    ("angefangener Chip gilt als fremd", LAUF, "const bool unfertig = strcmp(c->angefangen, a.chip) == 0;", "const bool unfertig = false;"),
    ("nicht gemerkt", LAUF, "if (!c->pf.merken(c->pf.ctx, chip)) {", "if (0) {"),
    ("nach einem Reset weiter", LAUF, "f.ergebnis == BDM_STATUSFEHLER ? SCHLUSS", "0 ? SCHLUSS"),
    ("ausgeglichenes Bit verschwiegen", LAUF, "*schwach = z[1] & 1;", "*schwach = 0;"),
    ("Brücke nicht erkannt", LAUF, "if (z.f.ergebnis == BDM_LEITUNG_LOW)", "if (0)"),
]


def bauen(api, lauf, ziel, warn=()):
    subprocess.run(["clang", *FLAGGEN, *warn, "-o", ziel, *FEST, api, lauf, "-lm"], check=True)


def test(ziel, *a):
    return subprocess.run([ziel, *a], capture_output=True, text=True, timeout=600, env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0"})


ORT.mkdir(parents=True, exist_ok=True)
bauen(API, LAUF, ORT / "t", WARN)
r = test(ORT / "t")
print(r.stdout, r.stderr[-2000:], end="")
schlecht = r.returncode
for i, (name, datei, alt, neu) in enumerate(PROBEN):
    text = datei.read_text()
    if text.count(alt) != 1:
        print(f"  PASST NICHT ({text.count(alt)}-mal): {name}")
        schlecht = 1
        continue
    kopie = ORT / f"{i}_{datei.name}"
    kopie.write_text(text.replace(alt, neu))
    bauen(kopie if datei == API else API, kopie if datei == LAUF else LAUF, ORT / "g")
    r = test(ORT / "g", "-1")
    if r.returncode != 1 or "FEHLER" not in r.stdout:
        print(f"  NICHT ROT: {name} (Ende {r.returncode}) {r.stderr[-300:]}")
        schlecht = 1
print(f"CNP, Gegenproben: {len(PROBEN)}")
sys.exit(bool(schlecht))
