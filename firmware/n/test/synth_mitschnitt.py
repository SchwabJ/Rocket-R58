#!/usr/bin/env python3
"""Erzeugt einen künstlichen Mitschnitt für den Prüfstand (pruefen.sh): Kaltstart, Brühgruppe,
bereit, zwei Shots mit Erholung, Spülen, Standby und Warmstart. Damit
prüft vergleich.py auch bereit_um, teilung, Urteil,
Erholung, Schnitt, die letzten Bezüge und die übliche Aufheizkurve gegen den Simulator.

    python3 firmware/n/test/synth_mitschnitt.py [ausgabe]
Standard: werkzeuge/simulator/tests/daten/usb_2026-12-10_060000_synth.log
"""
from __future__ import annotations

import sys
from datetime import datetime, timedelta
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from vergleich import rahmen  # noqa: E402

WURZEL = Path(__file__).resolve().parents[3]
START = datetime(2026, 12, 10, 6, 0, 0)
DAUER_S = 66 * 60


def temp_heiz(t: float, start: float, ziel: float, dauer: float) -> float:
    return ziel if t >= dauer else start + (ziel - start) * (t / dauer) ** 0.85


def szene(s: int):
    """(seite, kaffee, dampf, heizt, timer) zur Sekunde s; timer None = Shot-Timer bleibt stehen."""
    kaffee = round(temp_heiz(s, 21, 96, 25 * 60))
    dampf = round(temp_heiz(s, 21, 124, 28 * 60))
    seite, timer = 2, None
    for beginn, dauer in ((50 * 60, 27), (55 * 60, 22), (58 * 60, 5)):
        x = s - beginn
        if 0 <= x < dauer + 5:          # Seite 3 bleibt etwa 5 s nach dem Shot stehen
            seite = 3
            timer = min(x, dauer)
        if 0 <= x < dauer + 70:         # Abfall im Shot, danach Erholung um 1 K je 12 s
            kaffee = min(96, round(max(91, 96 - min(x, dauer) / 6.0 + max(0, x - dauer) / 12.0)))
    if 60 * 60 <= s < 62 * 60:
        seite = 1
        kaffee, dampf = 92, 120
    elif 62 * 60 <= s < 63 * 60:
        kaffee, dampf = 93 + (s - 62 * 60) // 30, 121 + (s - 62 * 60) // 30
    heizt = 1 if (kaffee < 96 and seite != 1) else 0
    return seite, kaffee, dampf, heizt, timer


def zeile(t: datetime, ms: int, richtung: str, adr: int | None, worte, text: str) -> str:
    b = rahmen(richtung, adr, worte)
    return (f"{t:%H:%M:%S} [{ms} ms] {richtung} RAHMEN {len(b)} B: {b.hex(' ').upper()} | {text} [CRC ok]")


def main() -> None:
    aus = Path(sys.argv[1]) if len(sys.argv) > 1 else WURZEL / "werkzeuge/simulator/tests/daten/usb_2026-12-10_060000_synth.log"
    z = [f"# USB-Mitschnitt Rocket-Lauscher, Start {START:%Y-%m-%d %H:%M:%S} (künstlich, firmware/n/test/synth_mitschnitt.py)"]
    seite_alt = None
    letzter_timer = 0
    for s in range(0, DAUER_S):
        t = START + timedelta(seconds=s)
        ms = 1000 + s * 1000
        seite, kaffee, dampf, heizt, timer = szene(s)
        if timer is not None:
            letzter_timer = timer
        if s == 0 or (s == 62 * 60):
            worte = [2, 0, 0, 0x60, 0x7C, 1, 1, 2, 6, 7]   # VP 1100–1109: Soll 96 / 124 °C, Dampfkessel an
            z.append(zeile(t, ms, "M→D", 0x1100, worte, "Schreiben VP 1100: " + " ".join(f"{w:04X}" for w in worte)))
        worte = [0, 1000 + kaffee, 1000 + dampf, 0xD8E0, 0x7C, 0, heizt, 0, 5, 100 + t.minute, 100 + t.hour,
                 100 + t.day, 100 + t.month, t.year - 2000, 1000 + letzter_timer]
        z.append(zeile(t, ms, "M→D", 0x1010, worte, "Schreiben VP 1010: " + " ".join(f"{w:04X}" for w in worte)))
        if seite != seite_alt or s % 5 == 0:
            worte = [0, seite, 0]
            z.append(zeile(t, ms + 100, "D→M", 0x1000, worte, "Daten VP 1000 ×3: " + " ".join(f"{w:04X}" for w in worte)))
            seite_alt = seite
    aus.write_text("\n".join(z) + "\n", encoding="utf-8")
    print(f"{aus}: {len(z)} Zeilen")


if __name__ == "__main__":
    main()
