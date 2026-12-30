"""Längster Takt im Roh-Modus, gemessen in 20 Phasenlagen zum 100-ms-Lauf, ohne und mit Lecksensor (rund 1 min, höchstens 10 ms sind erlaubt).

„t_roh“ in pruefen.py misst nur eine Lage. Je nachdem, wo der 100-ms-Lauf auf den Empfang trifft, unterscheidet sich der
längste Takt um fast 2 ms. Vorher bauen, „make hal“ in firmware/original tut das am Anfang. Aufruf: python3 -B takt_phasen.py
"""
import os
import random
import sys
from multiprocessing import get_context
from pathlib import Path

ORT = Path(__file__).resolve().parents[2]
os.environ.setdefault("OR_HB", str(ORT / "bau/hal"))
os.chdir(ORT)

import pruefen as p  # noqa: E402  liest OR_HB beim Laden

GRENZE_MS, LAGEN, SCHRITT_MS = 10, 20, 5.3


def lauf(lage):
    ms, leck = lage
    z, b = random.Random(8), p.basis()
    _, c, le = p.beide(b)
    c.sende(p.befehl(p.STANDBY, 0, 1))
    c.laufe(200)
    if leck:                                           # dann misst der ADC auch die Tanksonde
        c.analog[3] = 1000
        c.sende(p.einst(p.einst_nr("LECK_AN"), 1, 2))
        c.laufe(200)
    p.langsamste_uhr(b, c)
    n = 1000 * 1152 // 100 // (p.ROH_MAX + 7)
    c.sende(p.rahmen(0x0A, 255, b"\x5A"))
    c.laufe(40 + ms)
    le.null()
    c.sende(b"".join(p.rahmen(0x0A, i, bytes(p.ROH_MAX)) for i in range(n)), 20)
    for _ in range(n):
        c.anz.sende(z.randbytes(8), 3000)
        c.laufe(p.ROH_MAX * 0.0868 + 0.6)
    c.laufe(60)
    return max(le.takte)


if __name__ == "__main__":
    with get_context("fork").Pool(int(os.environ.get("OR_PROZESSE", 4))) as pool:
        alle = pool.map(lauf, [(i * SCHRITT_MS, leck) for leck in (0, 1) for i in range(LAGEN)])
    for text, takte in (("ohne Lecksensor", alle[:LAGEN]), ("mit Lecksensor", alle[LAGEN:])):
        print(f"Längster Takt im Roh-Modus {text}: {min(takte):.2f} bis {max(takte):.2f} von {GRENZE_MS} ms in {LAGEN} Lagen")
    sys.exit(max(alle) >= GRENZE_MS)
