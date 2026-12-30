#!/usr/bin/env python3
"""Neuen T5-Satz so umpacken, dass Icons, die schon auf dem Display liegen, ihren Platz behalten.

    dwin_umpacken.py <Satz auf dem Display> <neuer Satz> <Ziel>

Der Bau (dwin_rocket_bau.py) packt jedes Mal von vorn: Ein neues Icon verschiebt alle dahinter, und fast jeder 32-KB-Block gilt als geändert.
Hier bleiben die ICO-Dateien des Displays Byte für Byte, wie sie sind. Was es dort noch nicht gibt, kommt in eine weitere ICO-Datei
dahinter, in einen bisher freien Bereich. Braucht ein Element vorhandene Bilder nur in neuer Folge (Soll-Balken mit neuer Skala), bekommt
ihre Datei hinten neue Einträge im Index, die auf die vorhandenen Pixel zeigen: kein neues Pixel. In 14ShowFile.bin ändern sich nur Datei und
Nummer der Icons. So überträgt das Update über den ESP (werkzeuge/display_update) nur das Neue, und bis die kleinen Tabellen 13 und 14 am
Schluss umgeschaltet sind, zeigt das Display den alten Satz: Vorhandene Einträge und Pixel bleiben, auch in neu geschriebenen Indexblöcken.

Nach vielen Updates ist so der ganze Speicher belegt, zum großen Teil mit Icons, die kein Element mehr zeigt. Dann wird die Datei mit dem
wenigsten Gebrauchten freigeräumt und neu beschrieben (raeumen). Bis das Update fertig ist, fehlen dem alten Satz dann einzelne Icons.

Das Ziel ist ein vollständiger Satz, auch für die SD-Karte. Geprüft wird hier jedes Element mit jedem Wert: gleiche Größe, gleiche Pixel."""
from __future__ import annotations

import hashlib
import struct
import sys
from pathlib import Path

BLOCK = 256 * 1024
KOPF = 256 * 1024                  # Index einer ICO-Datei
DATEI_MAX = 16 * BLOCK
BIS = 127                          # letzter Block für Icons (dwin_t5.py, T5_ICO_BIS)
PROBE = 32 * 1024                  # das Ende von Block BIS gehört dem Probeblock (display_update.py, PROBE_BLOCK)
OHNE_ICONS = (b"\x5a\x25", b"\x5a\x21")   # QR-Codes und Basisgrafik (glyphen.py) verweisen hier auf keine Icons und bleiben, wie sie sind
SHOW_TABELLE = 16                  # 14ShowFile.bin: Kopf, dann je Seite 4 Byte (Anzahl, 0, Adresse)


def ico_lesen(daten: bytes) -> list[tuple[int, int, bytes]]:
    """(Breite, Höhe, Pixel) je Icon-ID"""
    erg = []
    for i in range(KOPF // 8):
        w, h = daten[8 * i], daten[8 * i + 1]
        if not w or not h or w == 0xFF == h:
            break
        a = 2 * int.from_bytes(daten[8 * i + 2:8 * i + 6], "big")
        px = daten[a:a + 2 * w * h]
        if len(px) != 2 * w * h or a < KOPF:
            raise ValueError(f"ICO: Icon {i} liegt außerhalb der Datei")
        erg.append((w, h, px))
    return erg


def ico_bauen(icons: list[tuple[int, int, bytes]]) -> bytes:
    index, daten, schon = bytearray(KOPF), bytearray(), {}
    for i, k in enumerate(icons):
        if k not in schon:
            schon[k] = (KOPF + len(daten)) // 2
            daten += k[2]
        index[8 * i:8 * i + 8] = bytes(k[:2]) + schon[k].to_bytes(4, "big") + k[2][:2]
    return bytes(index + daten)


def ico_anhaengen(alt: bytes, icons: list[tuple[int, int, bytes]]) -> bytes:
    """Eine ICO-Datei des Displays verlängern: Die vorhandenen Einträge und Daten bleiben, wo sie sind. Ein Bild, das die
    Datei schon hat, bekommt nur einen Eintrag."""
    vorhanden = ico_lesen(alt)
    n = len(vorhanden)
    index, daten = bytearray(alt[:KOPF]), bytearray(alt[KOPF:])
    if len(daten) % 2 or 8 * (n + len(icons)) > KOPF:
        raise ValueError("ICO lässt sich nicht verlängern")
    schon = {k: int.from_bytes(alt[8 * i + 2:8 * i + 6], "big") for i, k in enumerate(vorhanden)}
    for i, k in enumerate(icons):
        if k not in schon:
            schon[k] = (KOPF + len(daten)) // 2
            daten += k[2]
        index[8 * (n + i):8 * (n + i) + 8] = bytes(k[:2]) + schon[k].to_bytes(4, "big") + k[2][:2]
    return bytes(index + daten)


def dateien_lesen(ordner: Path) -> dict[int, bytes]:
    return {int(f.name.split("_")[0]): f.read_bytes() for f in ordner.glob("*.ICO")}


def element_stellen(show: bytes) -> list[int]:
    """Lage jedes variablen Icons in 14ShowFile.bin"""
    erg = []
    for t in range(SHOW_TABELLE, struct.unpack(">H", show[SHOW_TABELLE + 2:SHOW_TABELLE + 4])[0], 4):
        n, adr = show[t], struct.unpack(">H", show[t + 2:t + 4])[0]
        erg += [adr + 32 * i for i in range(n)]
    erg = [a for a in erg if show[a:a + 2] not in OHNE_ICONS]
    for a in erg:
        if show[a] != 0x5A or show[a + 1] != 0 or show[a + 21] != 1:
            raise ValueError(f"14ShowFile.bin: bei {a:#06x} steht kein variables Icon")
    return erg


def element(show: bytes, a: int) -> tuple[int, int, int]:
    """(Datei, erstes Icon, Anzahl)"""
    v0, v1, i0, i1 = struct.unpack(">4H", show[a + 12:a + 20])
    if i1 - i0 != v1 - v0 or v1 < v0:
        raise ValueError(f"14ShowFile.bin: bei {a:#06x} passen Werte und Icons nicht zusammen")
    return show[a + 20], i0, i1 - i0 + 1


class Ablage:
    """Icon-Folgen finden: Ein Element braucht seine Icons lückenlos in einer Datei."""

    def __init__(self):
        self.icons: dict[int, list] = {}
        self.wo: dict = {}

    def dazu(self, datei: int, k):
        liste = self.icons.setdefault(datei, [])
        self.wo.setdefault(k, []).append((datei, len(liste)))
        liste.append(k)

    def finden(self, folge: list) -> tuple[int, int] | None:
        return next(((d, i) for d, i in self.wo.get(folge[0], ()) if self.icons[d][i:i + len(folge)] == folge), None)


class KeinPlatz(ValueError):
    pass


def umpacken(alt: Path, neu: Path) -> dict[str, bytes]:
    ico_alt = dateien_lesen(alt)
    try:
        return _umpacken(alt, neu, ico_alt)
    except KeinPlatz:
        for d in raeumen(ico_alt, neu):
            try:
                return _umpacken(alt, neu, {**ico_alt, d: b"\xff" * KOPF})
            except KeinPlatz:
                continue
        raise


def raeumen(ico_alt: dict[int, bytes], neu: Path) -> list[int]:
    """Die Dateien des Displays, zuerst die, von der der neue Satz am wenigsten braucht"""
    ico_neu, show = {d: ico_lesen(b) for d, b in dateien_lesen(neu).items()}, (neu / "14ShowFile.bin").read_bytes()
    gebraucht = {k for d, i, n in (element(show, a) for a in element_stellen(show)) for k in ico_neu[d][i:i + n]}
    return sorted(ico_alt, key=lambda d: sum(len(k[2]) for k in set(ico_lesen(ico_alt[d])) & gebraucht))


def _umpacken(alt: Path, neu: Path, ico_alt: dict[int, bytes]) -> dict[str, bytes]:
    ico_neu = {d: ico_lesen(b) for d, b in dateien_lesen(neu).items()}
    ablage = Ablage()
    for d, b in ico_alt.items():
        ablage.icons[d] = []           # auch die freigeräumte
        for k in ico_lesen(b):
            ablage.dazu(d, k)
    bestand = {d: set(liste) for d, liste in ablage.icons.items()}
    anzahl_alt = {d: len(liste) for d, liste in ablage.icons.items()}
    show = bytearray((neu / "14ShowFile.bin").read_bytes())
    stellen = element_stellen(show)
    folgen = {}
    for a in stellen:
        d, i, n = element(show, a)
        folgen[(d, i, n)] = ico_neu[d][i:i + n]
    frei = max(d + -(-len(b) // BLOCK) for d, b in ico_alt.items())
    letzte = max(ico_alt)
    platz, belegt = {}, {}                   # belegt: neue oder verlängerte Datei → Byte, je Bild einmal
    for f in sorted(folgen, key=lambda f: -f[2]):   # lange Folgen zuerst: kürzere liegen oft in ihnen
        folge = folgen[f]
        ort = ablage.finden(folge)
        if ort is None:
            # alle Bilder liegen schon in einer Datei des Displays: Dort reichen Einträge im Index
            d = next((d for d, b in bestand.items() if set(folge) <= b and 8 * (len(ablage.icons[d]) + len(folge)) <= KOPF), None)
            if d is not None:
                ort = (d, len(ablage.icons[d]))
                for k in folge:
                    ablage.dazu(d, k)
        if ort is None:
            # erst die schon angefangenen Dateien, dann eine neue. Passt keine mehr (ihr Index braucht allein 256 KB), wird
            # die letzte Datei des Displays verlängert, zuletzt eine frühere bis zur nächsten
            for d in [*sorted(belegt), None, letzte, *sorted(set(ico_alt) - {letzte}, reverse=True)]:
                if d is None:
                    d, (byte, da) = frei, (KOPF, set())
                else:
                    byte, da = belegt.get(d, (len(ico_alt.get(d, b"")), bestand.get(d, set())))
                mehr = sum(len(k[2]) for k in set(folge) - da)
                bis = min((x for x in (*ico_alt, *belegt) if x > d), default=None)
                if byte + mehr <= min(DATEI_MAX, (bis - d) * BLOCK if bis else (BIS + 1 - d) * BLOCK - PROBE):
                    if d == frei:
                        frei += 16
                    break
            else:
                raise KeinPlatz("Für die neuen Icons ist auf dem Display kein Platz mehr")
            belegt[d] = (byte + mehr, da | set(folge))
            ort = (d, len(ablage.icons.get(d, [])))
            for k in folge:
                ablage.dazu(d, k)
        platz[f] = ort
    for a in stellen:
        d, i, n = element(show, a)
        d2, i2 = platz[(d, i, n)]
        show[a + 16:a + 21] = struct.pack(">HHB", i2, i2 + n - 1, d2)
    muster = next(f.name for f in neu.glob("*.ICO")).split("_", 1)[1]
    erg = {f.name: f.read_bytes() for f in neu.iterdir() if f.is_file() and f.suffix.upper() != ".ICO" and not f.name.startswith(".")}
    erg |= {f.name: ico_alt[int(f.name.split("_")[0])] for f in alt.glob("*.ICO")}
    erg |= {f"{d}_{muster}": ico_bauen(ablage.icons[d]) for d in sorted(belegt) if d not in ico_alt}
    for f in alt.glob("*.ICO"):
        d = int(f.name.split("_")[0])
        if len(ablage.icons[d]) > anzahl_alt[d]:
            erg[f.name] = ico_anhaengen(ico_alt[d], ablage.icons[d][anzahl_alt[d]:])
    erg["14ShowFile.bin"] = bytes(show)
    return erg


def zeichen_pruefen(neu: Path, erg: dict[str, bytes]):
    """Die Zeichen der Laufzeittexte (23_glyphen.BIN) sind dieselben, und eine Basisgrafik hat sie"""
    def lesen(satz):
        return {n: b for n, b in satz.items() if n.endswith(".BIN")}
    vor, nach = lesen({f.name: f.read_bytes() for f in neu.glob("*.BIN")}), lesen(erg)
    if vor != nach:
        raise ValueError(f"Zeichen: im neuen Satz {sorted(vor)}, umgepackt {sorted(nach)}, oder ihr Inhalt weicht ab")
    show = erg["14ShowFile.bin"]
    for t in range(SHOW_TABELLE, struct.unpack(">H", show[SHOW_TABELLE + 2:SHOW_TABELLE + 4])[0], 4):
        for i in range(show[t]):
            a = struct.unpack(">H", show[t + 2:t + 4])[0] + 32 * i
            if show[a:a + 2] == b"\x5a\x21" and not any(n.startswith("23_") for n in nach):
                raise ValueError(f"14ShowFile.bin: Die Basisgrafik bei {a:#06x} braucht die Zeichen in Datei 23, sie fehlen")


def pruefen(neu: Path, erg: dict[str, bytes]) -> int:
    """Jedes Element zeigt mit jedem Wert dasselbe Bild an derselben Stelle. Rückgabe: Zahl der Elemente"""
    zeichen_pruefen(neu, erg)
    vor = (neu / "14ShowFile.bin").read_bytes()
    nach = erg["14ShowFile.bin"]
    ico_vor = {d: ico_lesen(b) for d, b in dateien_lesen(neu).items()}
    ico_nach = {int(n.split("_")[0]): ico_lesen(b) for n, b in erg.items() if n.endswith(".ICO")}
    lagen = sorted((d, d + -(-len(erg[n]) // BLOCK)) for n in erg if n.endswith((".ICO", ".BIN")) for d in [int(n.split("_")[0])])
    if any(a1 > b0 for (_, a1), (b0, _) in zip(lagen, lagen[1:])) or lagen[-1][1] > BIS + 1 or lagen[0][0] < 23:
        raise ValueError(f"Icons und Zeichen überschneiden sich: {lagen}")
    stellen = element_stellen(vor)
    if stellen != element_stellen(nach):
        raise ValueError("14ShowFile.bin: andere Elemente")
    for a in stellen:
        if vor[a:a + 16] != nach[a:a + 16] or vor[a + 21:a + 32] != nach[a + 21:a + 32]:
            raise ValueError(f"14ShowFile.bin: Element bei {a:#06x} verändert")
        (d, i, n), (d2, i2, n2) = element(vor, a), element(nach, a)
        if n != n2 or ico_vor[d][i:i + n] != ico_nach[d2][i2:i2 + n]:
            raise ValueError(f"14ShowFile.bin: Element bei {a:#06x} zeigt andere Icons")
    anders = [i for i in range(len(vor)) if vor[i] != nach[i] and not any(a + 16 <= i < a + 21 for a in stellen)]
    if len(vor) != len(nach) or anders:
        raise ValueError(f"14ShowFile.bin: außerhalb der Icon-Verweise verändert, erstes Byte {anders[:1]}")
    return len(stellen)


def main() -> int:
    if len(sys.argv) != 4:
        print(__doc__)
        return 2
    alt, neu, ziel = map(Path, sys.argv[1:])
    erg = umpacken(alt, neu)
    n = pruefen(neu, erg)
    ziel.mkdir(parents=True, exist_ok=True)
    if fremd := {f.name for f in ziel.iterdir()} - set(erg):
        raise ValueError(f"{ziel} enthält anderes: {sorted(fremd)[:5]}")
    for name, b in erg.items():
        (ziel / name).write_bytes(b)
    dazu = {k: len(b) for k, b in erg.items() if k.endswith(".ICO") and not (alt / k).exists()}
    laenger = {k: len(b) - (alt / k).stat().st_size for k, b in erg.items()
               if k.endswith(".ICO") and (alt / k).exists() and len(b) != (alt / k).stat().st_size}
    print(f"{n} Elemente gleich, neue ICO: {dazu}, verlängert (Byte): {laenger}, Satz {hashlib.sha256(b''.join(k.encode() + erg[k] for k in sorted(erg))).hexdigest()[:8]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
