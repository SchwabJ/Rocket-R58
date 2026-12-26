"""JPEG ohne die Symbole, die das große Display falsch entpackt.

Ein JPEG speichert je Koeffizient ein Symbol RS: R Nullen davor, dann ein Wert mit S Bit. Verliest sich das Display bei einem, ist der Rest
des Bildes verschoben und bunt. Zwei Stellen am Glas belegen es, beide auf den Block genau: Seite 50 ab Zeile 88 (Farbe, RS C3)
und der Countdown auf Seite 98 ab Block (5, 1) (Helligkeit, RS C5). Welche seltenen Symbole sonst noch betroffen sind, ist nicht
bekannt. Benutzt werden deshalb nur die, die auf Seiten stehen, die über den ESP kamen und am Glas richtig aussehen (BELEGT).

entschaerfen() teilt die Reihe vor einem anderen Symbol mit einer ±1 statt einer der Nullen. Das ist die kleinste Stufe, zu sehen ist sie nicht."""
from __future__ import annotations

import struct

_Y = """01 02 03 04 05 06 07 08 09 0A 11 12 13 14 15 16 17 18 19 1A 21 22 23 24 25 26 27 28 31 32 33 34 35 36 37 38 39 3A 41 42 43 44 45 46 47
 51 52 53 54 55 56 57 58 59 61 62 63 64 65 67 71 72 73 74 75 76 77 81 82 83 84 85 91 92 93 94 95 96 97 A1 A2 A3 A4 A5 A6 A7 B1 B2 B3 B4 B5
 C1 C2 D1 D2 D3 D4 E2 E4"""
_C = """01 02 03 04 05 06 07 11 12 13 14 15 16 17 21 22 23 24 25 31 32 33 34 35 36 41 42 43 44 51 52 53 54 55 61 62 63 64 71 72 81 82 91 92 93 94
 A1 A2 A3 B1 B2 B3 C1 C2 D1 D2 D3 E1 E2 E3 E4 F0 F1"""
BELEGT = {(0, int(x, 16)) for x in _Y.split()} | {(1, int(x, 16)) for x in _C.split()} | {(0, 0), (1, 0)}      # (0 = Helligkeit, 1 = Farbe; RS)


def _zerlegen(j: bytes):
    """(Kopf bis vor die Daten, Tabellen {Klasse: {RS: (Länge, Code)}}, [(Art, H·V)], Breite in Blöcken, Blöcke, Koeffizienten je Block)"""
    p, tab, art = 2, {}, []
    while True:
        m, n = j[p + 1], struct.unpack(">H", j[p + 2:p + 4])[0]
        d = j[p + 4:p + 2 + n]
        if m == 0xC4:
            q = 0
            while q < len(d):
                k, anzahl, code, q, t = d[q], d[q + 1:q + 17], 0, q + 17, {}
                for i, a in enumerate(anzahl):
                    for _ in range(a):
                        t[d[q]] = (i + 1, code)
                        q, code = q + 1, code + 1
                    code <<= 1
                tab[k] = t
        elif m == 0xC0:
            h, b = struct.unpack(">HH", d[1:5])
            teile = [(d[7 + 3 * i] >> 4, d[7 + 3 * i] & 15) for i in range(d[5])]
            hm, vm = max(x for x, _ in teile), max(y for _, y in teile)
            breit, hoch = -(-b // (8 * hm)), -(-h // (8 * vm))
            art = [min(i, 1) for i, (x, y) in enumerate(teile) for _ in range(x * y)]
        elif m not in (0xE0, 0xDB, 0xDA):
            raise ValueError(f"JPEG mit Abschnitt {m:02X}")
        p += 2 + n
        if m == 0xDA:
            break
    if j[-2:] != b"\xff\xd9":
        raise ValueError("JPEG ohne Ende")
    daten = j[p:-2].replace(b"\xff\x00", b"\xff")
    bits, pos = bin(int.from_bytes(b"\x01" + daten, "big"))[3:], 0
    um = {k: {(n, c): rs for rs, (n, c) in t.items()} for k, t in tab.items()}

    def symbol(t):
        nonlocal pos
        c = 0
        for n in range(1, 17):
            c, pos = c << 1 | (bits[pos] == "1"), pos + 1
            if (n, c) in t:
                return t[n, c]
        raise ValueError("JPEG-Daten unlesbar")

    def wert(n):
        nonlocal pos
        if not n:
            return 0
        v, pos = int(bits[pos:pos + n], 2), pos + n
        return v if v >> (n - 1) else v - (1 << n) + 1

    bloecke = []
    for _ in range(breit * hoch):
        for a in art:
            b = [0] * 64
            b[0] = wert(symbol(um[a]))                    # Unterschied zum vorigen Block, bleibt so
            i = 1
            while i < 64:
                rs = symbol(um[16 + a])
                if rs == 0:
                    break
                i += rs >> 4
                if rs != 0xF0:
                    b[i] = wert(rs & 15)
                i += 1
            bloecke.append(b)
    return j[:p], tab, art, breit, bloecke


def _folge(b: list[int]) -> list[tuple[int, int, int]]:
    """[(Ort, RS, Wert)] eines Blocks ohne den ersten Koeffizienten"""
    aus, null = [], 0
    for i in range(1, 64):
        if not b[i]:
            null += 1
            continue
        while null > 15:
            aus.append((i - null + 15, 0xF0, 0))
            null -= 16
        aus.append((i, null << 4 | abs(b[i]).bit_length(), b[i]))
        null = 0
    return aus + [(64, 0, 0)] if null else aus


def symbole(j: bytes) -> list[tuple[int, int, tuple[int, int]]]:
    """[(0 Helligkeit / 1 Farbe, RS, (Spalte, Zeile) des Blocks aus 8 × 8 oder 16 × 16 Pixeln)] in der Reihenfolge der Datei"""
    _, _, art, breit, bloecke = _zerlegen(j)
    n = len(art)
    return [(art[k % n], rs, (k // n % breit, k // n // breit)) for k, b in enumerate(bloecke) for _, rs, _ in _folge(b)]


def entschaerfen(j: bytes) -> bytes:
    kopf, tab, art, _, bloecke = _zerlegen(j)
    n, anders = len(art), False
    for k, b in enumerate(bloecke):
        a = art[k % n]
        while (x := next((x for x in _folge(b) if (a, x[1]) not in BELEGT), None)) is not None:
            i, r = x[0], x[1] >> 4
            # So weit hinten wie möglich teilen: je höher die Frequenz, desto weniger fällt die ±1 auf
            for v in range(1, r + 1):
                # Nach F0 (16 Nullen ohne Wert) folgt noch etwas, das prüft die nächste Runde
                if (a, (r - v) << 4 | 1) in BELEGT and (x[1] == 0xF0 or (a, (v - 1) << 4 | x[1] & 15) in BELEGT):
                    b[i - v] = 1
                    break
            else:
                raise ValueError(f"Symbol {x[1]:02X} lässt sich nicht umgehen")
            anders = True
    if not anders:
        return j
    aus = []

    def dazu(t, rs, v):
        laenge, code = t[rs]
        aus.append(format(code, f"0{laenge}b"))
        if s := rs & 15:
            aus.append(format(v if v > 0 else v + (1 << s) - 1, f"0{s}b"))
    for k, b in enumerate(bloecke):
        a = art[k % n]
        dazu(tab[a], abs(b[0]).bit_length(), b[0])
        for _, rs, v in _folge(b):
            dazu(tab[16 + a], rs, v)
    s = "".join(aus)
    s += "1" * (-len(s) % 8)
    return kopf + int(s, 2).to_bytes(len(s) // 8, "big").replace(b"\xff", b"\xff\x00") + b"\xff\xd9"
