#!/usr/bin/env python3
"""Ein fertiges Aufspielpaket ohne Netz prüfen, bevor jemand an die Maschine steht.

    paket_pruefen.py PAKET [--display SATZ]

Das Paket ist ein Ordner mit flashen.sh und je nach Inhalt esp_<Version>/rocket_n.bin, hauptplatine_<Version>/rocket.json und
rocket_app.bin sowie display_<Version>/. Die Ordner display_vorher und vorher sind die Sicherung und werden nicht geprüft. Mit --display
ist SATZ der Satz, der jetzt auf dem Display liegt: Dann wird der neue Display-Satz entpackt (firmware/dwin/dwin_umpacken.py), jedes Bild
verglichen und der Übertragungsplan gerechnet (werkzeuge/display_update/display_update.py). Nichts wird geschrieben.

Je Teil eine Zeile „ok …“ oder „FEHLER …“. Ende 0, wenn alles ok ist, sonst 1."""
from __future__ import annotations

import argparse
import json
import shutil
import subprocess
import sys
from pathlib import Path

WURZEL = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(WURZEL / "firmware" / "dwin"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import dwin_umpacken as du  # noqa: E402
import display_update as u  # noqa: E402

MAX_ESP = 0x370000                          # größte App-Partition (firmware/n/partitions_cn4.csv, ota_0/ota_1)
KENNUNG = bytes.fromhex("3254cdab")         # ab Byte 32 in rocket_n.bin
FASSUNG_AB, FASSUNG_LANG = 48, 32           # Fassung als Text, mit Nullen aufgefüllt
TEILE = (("esp_", "ESP"), ("hauptplatine_", "Hauptplatine"), ("display_", "Display"))
SICHERUNG = ("display_vorher", "vorher")


def teile(paket: Path) -> dict[str, tuple[str, Path]]:
    """Teil → (Version, Ordner). display_vorher und vorher sind die Sicherung und zählen nicht"""
    erg = {}
    for p in sorted(paket.iterdir()):
        if not p.is_dir() or p.name in SICHERUNG:
            continue
        for prefix, teil in TEILE:
            if p.name.startswith(prefix):
                erg[teil] = (p.name[len(prefix):], p)
    return erg


def flashen_pruefen(paket: Path) -> str:
    sh = paket / "flashen.sh"
    if not sh.is_file():
        return "FEHLER flashen.sh: fehlt"
    bash = shutil.which("bash")
    if bash is None:
        return "FEHLER flashen.sh: bash nicht gefunden, ungeprüft"
    r = subprocess.run([bash, "-n", str(sh)], capture_output=True, text=True)
    if r.returncode:
        return f"FEHLER flashen.sh: besteht bash -n nicht: {r.stderr.strip()}"
    return "ok flashen.sh: besteht bash -n"


def esp_pruefen(version: str, ordner: Path) -> str:
    datei = ordner / "rocket_n.bin"
    if not datei.is_file():
        return "FEHLER ESP: rocket_n.bin fehlt"
    d = datei.read_bytes()
    if len(d) > MAX_ESP:
        return f"FEHLER ESP: rocket_n.bin hat {len(d)} Byte, höchstens sind {MAX_ESP} Byte"
    if d[32:36] != KENNUNG:
        return "FEHLER ESP: rocket_n.bin hat ab Byte 32 nicht die Kennung 32 54 cd ab"
    fassung = d[FASSUNG_AB:FASSUNG_AB + FASSUNG_LANG].split(b"\0")[0].decode("utf-8", "replace").strip()
    if fassung != version:
        return f"FEHLER ESP: Fassung {fassung!r} passt nicht zum Ordnernamen {version!r}"
    return f"ok ESP: rocket_n.bin {len(d)} Byte, {(MAX_ESP - len(d)) // 1024} KB frei"


def hauptplatine_pruefen(version: str, ordner: Path) -> str:
    datei = ordner / "rocket.json"
    if not datei.is_file():
        return "FEHLER Hauptplatine: rocket.json fehlt"
    try:
        d = json.loads(datei.read_text())
    except ValueError as e:
        return f"FEHLER Hauptplatine: rocket.json ist kein gültiges JSON: {e}"
    if d.get("version") != version:
        return f"FEHLER Hauptplatine: Version {d.get('version')!r} passt nicht zum Ordnernamen {version!r}"
    app = ordner / "rocket_app.bin"
    if not app.is_file():
        return "FEHLER Hauptplatine: rocket_app.bin fehlt"
    groesse = app.stat().st_size
    if not groesse:
        return "FEHLER Hauptplatine: rocket_app.bin ist leer"
    return f"ok Hauptplatine: Version {version}, rocket_app.bin {groesse} Byte"


def display_pruefen(version: str, ordner: Path, auf_display: Path | None) -> str:
    if auf_display is None:
        return f"FEHLER Display: display_{version} liegt im Paket, aber --display fehlt: ungeprüft"
    try:
        alt = u.satz_lesen(auf_display)
        erg = du.umpacken(auf_display, ordner)
        du.pruefen(ordner, erg)
        icons, seiten, tabellen = u.planen(alt, erg)
    except ValueError as e:
        return f"FEHLER Display: {e}"
    return f"ok Display: {len(icons) + len(tabellen)} Blöcke, {len(seiten)} Seiten geändert"


def _sicher(pruefer, *args) -> str:
    """Eine unerwartete Ausnahme darf den Lauf nicht reißen, sie ist ein FEHLER"""
    try:
        return pruefer(*args)
    except Exception as e:  # noqa: BLE001
        return f"FEHLER {pruefer.__name__}: unerwartete Ausnahme {type(e).__name__}: {e}"


def pruefe_paket(paket: Path, auf_display: Path | None = None) -> tuple[list[str], int]:
    """(Zeilen, Ende): je Teil eine Zeile, Ende 0 wenn alles ok ist, sonst 1"""
    try:
        ordner = teile(paket)
    except OSError as e:
        return [f"FEHLER Paket: {paket}: {e}"], 1
    zeilen = [_sicher(flashen_pruefen, paket)]
    for teil, pruefer in (("ESP", esp_pruefen), ("Hauptplatine", hauptplatine_pruefen), ("Display", display_pruefen)):
        if teil in ordner:
            version, o = ordner[teil]
            zeilen.append(_sicher(pruefer, version, o, auf_display) if teil == "Display" else _sicher(pruefer, version, o))
    if auf_display is not None and "Display" not in ordner:
        zeilen.append("FEHLER Display: --display angegeben, aber kein display_<Version>-Ordner im Paket")
    if not ordner:
        zeilen.append("FEHLER Paket: kein esp_, hauptplatine_ oder display_<Version>-Ordner")
    return zeilen, 0 if all(z.startswith("ok") for z in zeilen) else 1


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Ein Aufspielpaket ohne Netz prüfen")
    parser.add_argument("paket", type=Path, help="Paketordner mit flashen.sh")
    parser.add_argument("--display", type=Path, default=None, help="Satz, der jetzt auf dem Display liegt")
    args = parser.parse_args(argv)
    zeilen, code = pruefe_paket(args.paket, args.display)
    for z in zeilen:
        print(z)
    return code


if __name__ == "__main__":
    sys.exit(main())