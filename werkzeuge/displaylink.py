#!/usr/bin/env python3
"""Referenz für die Rahmen der Display-Leitung N ↔ D (docs/schnittstellen.md §5).

Rahmen auf der Leitung:  COBS( nutzdaten || crc32_le(nutzdaten) ) || 0x00
  nutzdaten = UTF-8-JSON eines Objekts mit Feld "typ"
  crc32     = IEEE 802.3 (wie zlib.crc32), 4 Byte little-endian
  höchstens 16384 Byte Nutzdaten je Rahmen

    python3 werkzeuge/displaylink.py           # druckt die Prüfvektoren
    python3 werkzeuge/displaylink.py --test    # prüft Kodieren/Dekodieren
"""
from __future__ import annotations

import json
import sys
import zlib

MAX_NUTZ = 16384


def cobs_kodieren(daten: bytes) -> bytes:
    aus = bytearray()
    block = bytearray()
    for b in daten:
        if b == 0:
            aus.append(len(block) + 1)
            aus += block
            block.clear()
        else:
            block.append(b)
            if len(block) == 254:
                aus.append(255)
                aus += block
                block.clear()
    aus.append(len(block) + 1)
    aus += block
    return bytes(aus)


def cobs_dekodieren(daten: bytes) -> bytes:
    aus = bytearray()
    i = 0
    while i < len(daten):
        code = daten[i]
        if code == 0:
            raise ValueError("0x00 im COBS-Block")
        i += 1
        stueck = daten[i:i + code - 1]
        if len(stueck) != code - 1:
            raise ValueError("COBS-Block zu kurz")
        aus += stueck
        i += code - 1
        if code != 255 and i < len(daten):
            aus.append(0)
    return bytes(aus)


def rahmen_bauen(obj: dict) -> bytes:
    nutz = json.dumps(obj, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    if len(nutz) > MAX_NUTZ:
        raise ValueError(f"Nutzdaten {len(nutz)} > {MAX_NUTZ}")
    crc = zlib.crc32(nutz) & 0xFFFFFFFF
    return cobs_kodieren(nutz + crc.to_bytes(4, "little")) + b"\x00"


def rahmen_lesen(rahmen: bytes) -> dict:
    """rahmen ohne abschließende 0x00."""
    roh = cobs_dekodieren(rahmen)
    if len(roh) < 5:
        raise ValueError("Rahmen zu kurz")
    nutz, crc = roh[:-4], int.from_bytes(roh[-4:], "little")
    if zlib.crc32(nutz) & 0xFFFFFFFF != crc:
        raise ValueError("CRC32 falsch")
    return json.loads(nutz.decode("utf-8"))


class Empfaenger:
    """Sammelt Bytes und liefert vollständige Objekte; verwirft kaputte Rahmen."""

    def __init__(self):
        self.puffer = bytearray()
        self.verworfen = 0

    def futtern(self, daten: bytes) -> list[dict]:
        aus = []
        for b in daten:
            if b == 0:
                if self.puffer:
                    try:
                        aus.append(rahmen_lesen(bytes(self.puffer)))
                    except (ValueError, UnicodeDecodeError, json.JSONDecodeError):
                        self.verworfen += 1
                    self.puffer.clear()
            else:
                self.puffer.append(b)
                if len(self.puffer) > MAX_NUTZ + 4 + MAX_NUTZ // 254 + 2:
                    self.puffer.clear()
                    self.verworfen += 1
        return aus


PRUEFVEKTOREN = [
    {"typ": "lebt"},
    {"typ": "hallo", "link": 1, "vertrag": "2026-12-07", "fw": "0.1.0", "rolle": "display"},
    {"typ": "absicht", "id": 7, "art": "soll_kaffee", "wert": 94},
    {"typ": "lebt", "n": 25},  # CRC endet auf 0x00 → prüft COBS
]


def main() -> int:
    if "--test" in sys.argv:
        import random
        rnd = random.Random(58)
        for _ in range(2000):
            n = rnd.choice([0, 1, 2, 253, 254, 255, 256, 508, 509, rnd.randint(0, 3000)])
            d = bytes(rnd.choice([0, 0, 1, 0x5A, 255, rnd.randint(0, 255)]) for _ in range(n))
            k = cobs_kodieren(d)
            assert 0 not in k, "0x00 in COBS-Ausgabe"
            assert cobs_dekodieren(k) == d, f"COBS rund {n}"
        e = Empfaenger()
        strom = b"\x00\x13\x37\x00" + b"".join(rahmen_bauen(o) for o in PRUEFVEKTOREN)
        kaputt = bytearray(rahmen_bauen({"typ": "lebt"}))
        kaputt[2] ^= 0x01
        strom += bytes(kaputt) + rahmen_bauen({"typ": "ü€"})
        got = []
        for i in range(0, len(strom), 3):
            got += e.futtern(strom[i:i + 3])
        assert got == PRUEFVEKTOREN + [{"typ": "ü€"}], got
        assert e.verworfen == 2, e.verworfen
        print("displaylink: alle Tests grün")
        return 0
    for o in PRUEFVEKTOREN:
        nutz = json.dumps(o, ensure_ascii=False, separators=(",", ":"))
        print(f"JSON:   {nutz}")
        print(f"CRC32:  {zlib.crc32(nutz.encode()) & 0xFFFFFFFF:08X}")
        print(f"Rahmen: {rahmen_bauen(o).hex(' ').upper()}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
