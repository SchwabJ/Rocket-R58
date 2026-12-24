#!/usr/bin/env python3
"""Welche ESP-Boards die Werkzeuge bespielen dürfen. Eine Stelle für alle Skripte.

Eigene Boards stehen in werkzeuge/boards.eigen (bleibt lokal, nicht im Repo), je Zeile Name und MAC:
    C3=aa:bb:cc:dd:ee:ff      ESP32-C3 SuperMini, schreibt über CNP und CN3
    ZERO=aa:bb:cc:dd:ee:00    ESP32-S3-Zero auf der Z1
Ohne Eintrag gilt die Vorgabe des Skripts. In Skripten: C3=$(python3 …/boards.py C3 $C3) || exit 1"""
import pathlib
import re
import sys

DATEI = pathlib.Path(__file__).resolve().parent.parent / "boards.eigen"
NAMEN = ("C3", "ZERO")
GESPERRT = ("02:00:00:00:00:a1", "02:00:00:00:00:b1")  # nie bespielen


def board(name, vorgabe):
    """MAC in Kleinbuchstaben. Eine fehlerhafte Datei bricht ab, statt still die Vorgabe zu nehmen."""
    boards = {name: vorgabe.lower()}
    for nr, zeile in enumerate(DATEI.read_text().splitlines() if DATEI.exists() else (), 1):
        zeile = zeile.split("#")[0].strip()
        if not zeile:
            continue
        m = re.fullmatch(r"(\w+)\s*=\s*((?:[0-9a-f]{2}:){5}[0-9a-f]{2})", zeile, re.I)
        if not m or m[1] not in NAMEN:
            sys.exit(f"STOPP: {DATEI.name}, Zeile {nr}: „{zeile}“ ist keine Zeile wie C3=aa:bb:cc:dd:ee:ff (Namen: {', '.join(NAMEN)}).")
        boards[m[1]] = m[2].lower()
    if boards[name] in GESPERRT:
        sys.exit(f"STOPP: Das Board {boards[name]} ist gesperrt.")
    return boards[name]


if __name__ == "__main__":
    print(board(*sys.argv[1:]))
