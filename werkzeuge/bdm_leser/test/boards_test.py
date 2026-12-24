#!/usr/bin/env python3
"""Jedes Aufspielskript nimmt nur das eingetragene Board: ohne werkzeuge/boards.eigen das vorgegebene, sonst das eigene, nie ein gesperrtes.
Die echten Skripte laufen in einer Kopie, esptool und pyserial sind nachgebildet. Braucht kein Gerät."""
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

WURZEL = pathlib.Path(__file__).resolve().parents[3]
W = WURZEL / "werkzeuge"
SKRIPTE = {  # Skript: (Befehl, Name in boards.eigen)
    "werkzeuge/bdm_abgleich/aufspielen.sh": ("abgleich", "C3"),
    "werkzeuge/bdm_loescher/aufspielen.sh": ("loescher", "C3"),
    "werkzeuge/bdm_schutzprobe/aufspielen.sh": ("probe", "C3"),
    "werkzeuge/bdm_leser/aufspielen.sh": ("c3-leser", "C3"),
    "firmware/shot_timer/schreiber/schreiben.sh": ("c3", "C3"),
}
EIGEN, FREMD = "aa:bb:cc:dd:ee:ff", "aa:bb:cc:dd:ee:01"
fehler = []


def wahr(bedingung, text):
    if not bedingung:
        fehler.append(text)
        print("FEHLER", text)


def vorgabe(skript, name):
    text = (WURZEL / skript).read_text()
    return re.findall(rf"^(?:{name}|MAC)=((?:[0-9a-f]{{2}}:){{5}}[0-9a-f]{{2}})$" if "c3-leser" not in SKRIPTE[skript] else r"c3-\*\).*ZERO=(\S+)", text, re.M)[0]


def aufbauen(t, skript):
    ziel = t / skript
    ziel.parent.mkdir(parents=True)
    shutil.copy(WURZEL / skript, ziel)
    leser = t / "werkzeuge/bdm_leser"
    leser.mkdir(parents=True, exist_ok=True)
    if (W / "bdm_leser/boards.py").exists():
        shutil.copy(W / "bdm_leser/boards.py", leser)
    for n, dateien in (("sicherung_c3", ["alles.bin"]), ("sicherung_n", ["anfang.bin", "programm.bin"])):
        (leser / n).mkdir()
        for d in dateien:
            (leser / n / d).write_bytes(b"x")
        with open(leser / n / "SHA256SUMS", "w") as f:
            subprocess.run(["shasum", "-a", "256", *dateien], cwd=leser / n, stdout=f, check=True)
    for bau in ("esp/build", "esp/build_c3", "build"):
        (ziel.parent / bau).mkdir(parents=True)
        for d in ("flash_args",):
            (ziel.parent / bau / d).touch()
    heim, falsch = t / "heim", t / "falsch"
    python = heim / ".espressif/python_env/idf5.5_env/bin/python"
    python.parent.mkdir(parents=True)
    python.write_text(f'#!/bin/bash\nPYTHONPATH="{falsch}" exec "{sys.executable}" "$@"\n')
    (falsch / "serial/tools").mkdir(parents=True)
    (falsch / "serial/__init__.py").touch()
    (falsch / "serial/tools/__init__.py").touch()
    (falsch / "serial/tools/list_ports.py").write_text(
        "import os\nclass P: device, serial_number = '/dev/x', os.environ['ANGESTECKT'].upper()\ndef comports(): return [P]\n")
    (falsch / "esptool.py").write_text(
        "import os, sys\nif 'read_mac' in sys.argv: print('MAC: ' + os.environ['ANGESTECKT'])\n"
        "if 'write_flash' in sys.argv: open(os.environ['GESCHRIEBEN'], 'a').write('x')\n")
    (heim / "esp/esp-idf").mkdir(parents=True)
    (heim / "esp/esp-idf/export.sh").write_text("idf.py() { :; }\n")
    (t / "bin").mkdir()
    (t / "bin/make").write_text("#!/bin/sh\n")
    for p in (python, t / "bin/make"):
        p.chmod(0o755)


def geschrieben(skript, angesteckt, boards=None):
    with tempfile.TemporaryDirectory() as o:
        t = pathlib.Path(o).resolve()
        aufbauen(t, skript)
        if boards is not None:
            (t / "werkzeuge/boards.eigen").write_text(boards)
        log = t / "geschrieben"
        umgebung = {"HOME": str(t / "heim"), "PATH": f"{t}/bin:{os.environ['PATH']}", "ANGESTECKT": angesteckt, "GESCHRIEBEN": str(log)}
        r = subprocess.run(["bash", str(t / skript), SKRIPTE[skript][0]], input="ja\n", env=umgebung, capture_output=True, text=True)
        return log.exists(), r.stdout + r.stderr


def pruefe(skript):
    name = SKRIPTE[skript][1]
    normal = vorgabe(skript, name)
    for text, angesteckt, boards, soll in (
            ("vorgegebenes Board", normal, None, True),
            ("fremdes Board ohne Datei", FREMD, None, False),
            ("eigenes Board", EIGEN, f"# meins\n{name} = {EIGEN.upper()}\n", True),
            ("fremdes Board trotz Datei", FREMD, f"{name}={EIGEN}\n", False),
            ("Vorgabe gilt nicht mehr", normal, f"{name}={EIGEN}\n", False),
            ("gesperrt 1", "02:00:00:00:00:a1", f"{name}=02:00:00:00:00:a1\n", False),
            ("gesperrt 2", "02:00:00:00:00:b1", f"{name}=02:00:00:00:00:b1\n", False),
            ("Tippfehler", normal, f"{name}=aa:bb:cc\n", False),
            ("unbekannter Name", normal, f"XY={EIGEN}\n", False)):
        ist, aus = geschrieben(skript, angesteckt, boards)
        wahr(ist == soll, f"{skript}, {text}: {'geschrieben' if ist else 'nicht geschrieben'}\n   {aus.strip()[-200:]}")


with ThreadPoolExecutor(4) as pool:
    list(pool.map(pruefe, SKRIPTE))

# Die Python-Werkzeuge und das Aufspielen auf den Zero fragen dieselbe Stelle
with tempfile.TemporaryDirectory() as o:
    t = pathlib.Path(o).resolve() / "werkzeuge"
    for n in ("bdm_leser", "bdm_abgleich", "bdm_loescher", "bdm_schreiber", "bdm_schutzprobe", "z1_probe", "s08"):
        (t / n).mkdir(parents=True)
        for p in (W / n).glob("*.py"):
            shutil.copy(p, t / n)
    for n in ("firmware", "protokoll"):
        (t.parent / n).symlink_to(WURZEL / n)
    (t / "boards.eigen").write_text(f"C3={EIGEN}\nZERO={FREMD}\n")
    for ordner, modul, ausdruck, soll in (
            ("bdm_leser", "bdm_lesen", "ZERO", (FREMD.upper(), EIGEN.upper())), ("bdm_abgleich", "bdm_abgleich", "C3", EIGEN.upper()),
            ("bdm_loescher", "bdm_loeschen", "C3", EIGEN.upper()), ("bdm_schutzprobe", "bdm_schutzprobe", "C3", EIGEN.upper()),
            ("z1_probe", "z1_probe", "ZERO", FREMD)):
        r = subprocess.run([sys.executable, "-B", "-c", f"import {modul} as m; print(repr(m.{ausdruck}))"], cwd=t / ordner, capture_output=True, text=True)
        wahr(r.stdout.strip() == repr(soll), f"{modul}: {r.stdout.strip()} {r.stderr.strip()[-200:]}")
platine = (WURZEL / "firmware/n/flashen_platine.sh").read_text()
wahr(re.search(r"^ZERO=\S+\nZERO=\$\(python3 \.\./\.\./werkzeuge/bdm_leser/boards\.py ZERO \$ZERO\) \|\| exit 1$", platine, re.M)
     and '[ "$mac" = "$ZERO" ] || stopp' in platine, "firmware/n/flashen_platine.sh fragt boards.py nicht")

print("Boards: " + ("ROT" if fehler else f"{len(SKRIPTE)} Aufspielskripte und 6 Programme nehmen nur das eingetragene Board."))
sys.exit(bool(fehler))
