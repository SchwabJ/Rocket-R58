"""Seitenbilder des großen Displays je Sprache für den ESP: protokoll/erzeugt/seitenbilder.bin.

Seiten mit festem Text (fest: true) haben im Display keinen Platz für Text-Icons. Ihre Seitenbilder in den fünf Sprachen trägt deshalb der
ESP und schreibt sie beim Sprachwechsel ins Display (firmware/n/components/n_kern/src/n_sprache.c). Aufbau der Datei und Auspacken:
firmware/n/components/n_kern/include/n_seitenbild.h. Hier wird nur gepackt, gerufen vom Bau (dwin_rocket_bau.py › main_eigen).

Gepackt wird mit einem adaptiven binären Bereichskodierer wie in LZMA: erst das Bild ohne Text, dann je Sprache nur, was abweicht. Das ist
in Python langsam (rund 1 s je Bild). Eine Seite, deren Bilder sich nicht geändert haben, übernimmt der Bau deshalb aus der bisherigen Datei.
"""
from __future__ import annotations

import io
import struct
import sys
import zlib
from pathlib import Path

from PIL import Image

WURZEL = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(WURZEL / "werkzeuge" / "display_update"))
import display_update as du  # noqa: E402

DATEI = WURZEL / "protokoll" / "erzeugt" / "seitenbilder.bin"
BREITE, HOEHE = 320, 480
SPRACHEN = 5
FARBEN_MAX = 512
SEITEN_MAX = 16
VP_KENNUNG = 0x317E
KOPF, EINTRAG = 20, 68
M_LINKS, M_OBEN, M_FARBE = 16, 48, 80
MODELL = M_FARBE + 64 * FARBEN_MAX


class Kodierer:
    def __init__(self, modell: list[int]):
        self.m, self.tief, self.bereich, self.cache, self.offen, self.aus = modell, 0, 0xFFFFFFFF, 0, 1, bytearray()

    def bit(self, ort: int, bit: int):
        q = self.m[ort]
        grenze = (self.bereich >> 11) * q
        if bit:
            self.tief += grenze
            self.bereich -= grenze
            self.m[ort] = q - (q >> 4)
        else:
            self.bereich = grenze
            self.m[ort] = q + ((2048 - q) >> 4)
        while self.bereich < 1 << 24:
            self.bereich = self.bereich << 8 & 0xFFFFFFFF
            self._schieben()

    def _schieben(self):
        if self.tief < 0xFF000000 or self.tief >= 1 << 32:
            uebertrag = self.tief >> 32
            self.aus.append(self.cache + uebertrag & 0xFF)
            self.aus += bytes([0xFF + uebertrag & 0xFF]) * (self.offen - 1)
            self.offen, self.cache = 0, self.tief >> 24 & 0xFF
        self.offen += 1
        self.tief = (self.tief & 0x00FFFFFF) << 8

    def ende(self) -> bytes:
        for _ in range(5):
            self._schieben()
        while len(self.aus) > 5 and not self.aus[-1]:      # hinter dem Ende liest der ESP die nächste Tabelle, nie über die Datei hinaus
            self.aus.pop()
        return bytes(self.aus) + bytes(5)


def packen(x: list[int], bits: int, modell: list[int], grund: list[int] | None) -> bytes:
    """Farbnummern zeilenweise. Dieselben Zusammenhänge in derselben Reihenfolge wie auspacken() in n_seitenbild.c"""
    k = Kodierer(modell)
    bit = k.bit
    zeile, g1, g2 = [1] * (BREITE + 1), 1, 1
    for i, c in enumerate(x):
        s = i % BREITE
        if grund is not None:
            g = int(c == grund[i])
            bit(g1 | zeile[s] << 1 | zeile[s + 1] << 2 | g2 << 3, g)
            zeile[s] = g
            if not s:
                zeile[BREITE] = g
            g1, g2 = g, g1
            if g:
                continue
        w = x[i - 1] if i else 0
        n = x[i - BREITE] if i >= BREITE else 0
        nw = x[i - BREITE - 1] if i > BREITE else 0
        no = x[i - BREITE + 1] if i >= BREITE else 0
        ww = x[i - 2] if i > 1 else 0
        z = (w == n) | (n == nw) << 1 | (n == no) << 2 | (w == ww) << 3 | (w == nw) << 4
        bit(M_LINKS + z, int(c == w))
        if c == w:
            continue
        if n != w:
            bit(M_OBEN + z, int(c == n))
            if c == n:
                continue
        t, ort = 1, M_FARBE + (w >> 3) * FARBEN_MAX
        for b in range(bits - 1, -1, -1):
            v = c >> b & 1
            bit(ort + t, v)
            t = t << 1 | v
    return k.ende()


def _punkte(bmp: bytes) -> list[int]:
    im = Image.open(io.BytesIO(bmp)).convert("RGB")
    if im.size != (BREITE, HOEHE):
        raise ValueError(f"Seitenbild {im.size}")
    b = im.tobytes()
    return [(r >> 3) << 11 | (g >> 2) << 5 | bl >> 3 for r, g, bl in zip(b[::3], b[1::3], b[2::3])]


def seite_packen(grund: bytes, bilder: list[bytes]) -> tuple[bytes, list[bytes], bytes, list[bytes]]:
    """(Farben, …) einer Seite: Farbtabelle, je Sprache das JPEG, gepacktes Grundbild, gepackte Sprachen"""
    alle = [_punkte(b) for b in [grund, *bilder]]
    farben = sorted(set().union(*alle), key=lambda c: ((c >> 11) * 2 + (c >> 5 & 63) + (c & 31) * 2, c))   # nach Helligkeit: Nachbarn ähnlich
    if len(farben) > FARBEN_MAX:
        raise ValueError(f"{len(farben)} Farben, höchstens {FARBEN_MAX}")
    nr = {c: i for i, c in enumerate(farben)}
    x = [[nr[c] for c in a] for a in alle]
    bits = (len(farben) - 1).bit_length()
    modell = [1024] * MODELL
    g = packen(x[0], bits, modell, None)
    # Jede Sprache beginnt mit dem Stand nach dem Grundbild: Der ESP packt nur eine aus
    return struct.pack(f"<{len(farben)}H", *farben), [du.jpeg(b) for b in bilder], g, [packen(y, bits, modell[:], x[0]) for y in x[1:]]


def jpeg_kopf(j: bytes) -> bytes:
    i = 2
    while j[i + 1] != 0xDA:
        i += 2 + (j[i + 2] << 8 | j[i + 3])
    return j[:i + 2 + (j[i + 2] << 8 | j[i + 3])]


def lesen(d: bytes) -> dict[int, tuple[list[int], list[int], int, bytes, int]]:
    """{Seite: (Längen, CRC der JPEG, Farben, Farbtabelle + gepackte Bilder am Stück, Ort)} einer fertigen Datei, {} wenn sie nicht passt"""
    if len(d) < KOPF or d[:4] != b"RSB1" or struct.unpack_from("<I", d, 4)[0] != len(d) or struct.unpack_from("<I", d, 8)[0] != zlib.crc32(d[12:]):
        return {}
    k = struct.unpack_from("<H", d, 18)[0]
    eintraege = [struct.unpack_from("<BBH16I", d, KOPF + k + i * EINTRAG) for i in range(d[16])]
    grenzen = [e[3] for e in eintraege] + [len(d)]
    return {e[0]: (list(e[9:14]), list(e[14:19]), e[2], d[a:b], e[3], [o - a for o in e[4:9]])
            for e, a, b in zip(eintraege, grenzen, grenzen[1:])}


def bauen(seiten: dict[int, tuple[bytes, list[bytes]]], kennung: int, alt: bytes = b"") -> bytes:
    """seiten: {Seite: (Bild ohne Text, Bilder in der Reihenfolge der Einstellung „sprache“)}, alles BMP. alt: bisherige Datei"""
    if not 0 < len(seiten) <= SEITEN_MAX:
        raise ValueError(f"{len(seiten)} Seiten mit festem Text, höchstens {SEITEN_MAX}")
    schon, teile, kopf = lesen(alt), [], b""
    for sid, (grund, bilder) in sorted(seiten.items()):
        if len(bilder) != SPRACHEN:
            raise ValueError(f"Seite {sid}: {len(bilder)} Sprachen")
        jpegs = [du.jpeg(b) for b in bilder]
        kopf = kopf or jpeg_kopf(jpegs[0])
        if any(not j.startswith(kopf) for j in jpegs):
            raise ValueError(f"Seite {sid}: anderer JPEG-Kopf")
        laengen, crcs = [len(j) for j in jpegs], [zlib.crc32(j) for j in jpegs]
        # Gleiche JPEG heißt gleiche Bilder. Das Grundbild steckt nur in der Packung, dort darf ein älteres bleiben
        if sid in schon and schon[sid][:2] == (laengen, crcs):
            _, _, n, block, _, orte = schon[sid]
        else:
            farben, _, g, sprachen = seite_packen(grund, bilder)
            block, orte, n = farben + g, [], len(farben) // 2
            for s in sprachen:
                orte.append(len(block))
                block += s
            block += bytes(len(block) % 2)
        teile.append((sid, n, block, orte, laengen, crcs))
    ab = KOPF + len(kopf) + EINTRAG * len(teile)
    tabelle = daten = b""
    for sid, n, block, orte, laengen, crcs in teile:
        o = ab + len(daten)
        tabelle += struct.pack("<BBH16I", sid, 0, n, o, *(o + x for x in orte), *laengen, *crcs)
        daten += block
    rest = struct.pack("<IBBH", kennung, len(teile), SPRACHEN, len(kopf)) + kopf + tabelle + daten
    return b"RSB1" + struct.pack("<II", 12 + len(rest), zlib.crc32(rest)) + rest
