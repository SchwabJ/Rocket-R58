#!/usr/bin/env python3
"""Packt firmware/n/web für die Firmware: jede Datei gzip-komprimiert als C-Feld (web_daten.c).

Aufruf (aus CMake): web_packen.py <web-ordner> <ausgabe.c>
Die Web-Dateien selbst bleiben unverändert. Gleiche Eingabe ergibt die gleiche Ausgabe (mtime=0).
"""
import gzip
import hashlib
import sys
from pathlib import Path

# Wie werkzeuge/simulator/server.py (MIME)
MIME = {
    ".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8",
    ".mjs": "text/javascript; charset=utf-8", ".css": "text/css; charset=utf-8",
    ".svg": "image/svg+xml", ".json": "application/json; charset=utf-8",
    ".png": "image/png", ".ico": "image/x-icon", ".webmanifest": "application/manifest+json",
}


def main() -> int:
    wurzel, aus = Path(sys.argv[1]).resolve(), Path(sys.argv[2])
    dateien = sorted(p for p in wurzel.rglob("*") if p.is_file() and not p.name.startswith("."))
    zeilen = ["// Erzeugt von main/web_packen.py, nicht bearbeiten.", '#include "web_daten.h"', ""]
    roh = gepackt = 0
    etags = []
    for i, p in enumerate(dateien):
        daten = p.read_bytes()
        etags.append(hashlib.sha256(daten).hexdigest()[:16])
        gz = gzip.compress(daten, compresslevel=9, mtime=0)
        roh += len(daten)
        gepackt += len(gz)
        zeilen.append(f"static const uint8_t d{i}[{len(gz)}] = {{")
        for k in range(0, len(gz), 24):
            zeilen.append("    " + ",".join(str(b) for b in gz[k:k + 24]) + ",")
        zeilen.append("};")
    zeilen.append("")
    zeilen.append("const web_datei_t web_dateien[] = {")
    for i, p in enumerate(dateien):
        pfad = "/" + p.relative_to(wurzel).as_posix()
        typ = MIME.get(p.suffix.lower(), "application/octet-stream")
        zeilen.append(f'    {{"{pfad}", "{typ}", d{i}, sizeof d{i}, "\\"{etags[i]}\\""}},')
    zeilen.append("};")
    zeilen.append(f"const size_t web_anzahl = {len(dateien)};")
    aus.write_text("\n".join(zeilen) + "\n", encoding="utf-8")
    print(f"web_packen: {len(dateien)} Dateien, {roh} → {gepackt} Bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
