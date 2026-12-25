#!/usr/bin/env python3
"""Liest einen DWIN_SET-Ordner zurück und prüft ihn. Nutzt bewusst keinen Code aus dwin_bau.py.

    python3 firmware/dwin/dwin_pruef.py firmware/dwin/DWIN_SET [--yaml protokoll/dwin.yaml]

Geprüft wird:
  - ICL: Kennung, CRC16, Längenfeld, Index, 4-Byte-Ausrichtung, Baseline-JPEG, jedes Bild dekodierbar
  - 14ShowFile.bin: Kopf, Index (4092 Seiten, Offsets lückenlos ab 0x4000), Elemente, Endmarke,
    Icon-IDs vorhanden, Icons ganz auf dem Bildschirm, keine Überlappung auf einer Seite
  - 13TouchFile.bin: Einträge, Endmarke, Rechtecke auf dem Bildschirm, keine Überlappung
  - 22_Config.bin: Größe, Anfangswerte im Wertebereich der Icons
  - T5LCFG.CFG: Kennung, Baudrate, Drehung, Seitenbild-Bibliothek vorhanden
  - Flash: keine Datei überschreibt eine andere (Nummer = Startsektor à 256 KB), DWIN_SET gesamt ≤ 4 MB
  - nur Projektdateien (13/14/22, T5LCFG.CFG, <n>.ICL), keine Kern- oder Betriebssystemdateien
  - Satz direkt an der Rocket-Hauptplatine (CRC an, Auto-Upload aus): Tasten dürfen die Seite selbst wechseln; mit
    --yaml protokoll/dwin_rocket.yaml Seiten, Tasten (VP, Code, Folgeseite), angezeigte VPs und ESP-Bereich
  - mit --yaml: jede VP und jeder Tastencode aus dwin.yaml steht in den Dateien und umgekehrt; jede ICL bleibt in
    ihrem Block aus `speicher` (Seitenbilder 32–35, Icons A 48–51, Icons B 52–56, Icons C 57–61), und keine
    andere Datei liegt in diesen Blöcken
  - DWIN T5 (sobald .bmp oder .ICO im Ordner liegen, oder --chip t5): pruefen_t5 – nur 13/14/22, <ID>_<name>.bmp und
    <n>_<name>.ICO, keine CFG, BMP 24 Bit gleich groß, ICO-Index lückenlos, Icons ≤ 255 px, ICO nur in Block 23–127,
    jedes Element auf vorhandene ICO und Icons, mit --yaml Tasten und VPs wie dwin_rocket.yaml mit t5 › einfach bzw.
    (ESP-Satz) wie protokoll/dwin.yaml mit dem Block t5, je Seite und Aussehen
  - Satz für die eigene Software (--yaml protokoll/dwin_rocket_eigen.yaml): dazu die OK-Taste (Code 48) genau auf allen
    Fehlerseiten, Pfeil zurück, Abstand der Texte zu Warnzeichen, Knopf und Rand; die Zahlen mit Punkten (IP-Adresse,
    Versionen, Zeit) für jede Stellenzahl lückenlos; ICO und Größe in den am Gerät belegten Grenzen; jede Seite, Taste und
    VP gegen den Kern des Mainboards (firmware/original/kern, rr_protokoll.h) und die Felder des ESP (n_anzeige.h).
    --wurzel <Repo>: diese Quellen aus einem anderen Checkout lesen
Rückgabe 0 = keine Fehler.
"""
from __future__ import annotations

import argparse
import copy
import io
import itertools
import re
import struct
import sys
import zlib
from pathlib import Path

from PIL import Image, ImageChops

import glyphen

SEKTOR = 256 * 1024
FLASH_SEKTOREN = 64          # 16 MB
BILD_MAX = 248 * 1024        # größtes Einzelbild beim T5L1
GESAMT_MAX = 4 * 1024 * 1024  # DWIN_SET gesamt
WURZEL = Path(__file__).resolve().parents[2]
DREHUNG = {0: 0, 1: 90, 2: 180, 3: 270}


class Pruefung:
    def __init__(self):
        self.fehler: list[str] = []
        self.hinweise: list[str] = []

    def f(self, text: str):
        self.fehler.append(text)

    def h(self, text: str):
        self.hinweise.append(text)


# ---------------------------------------------------------------- ICL

def yaml_lesen(pfad: Path) -> dict:
    """YAML des Satzes. `erweitert: <Datei>` (dwin_rocket_eigen.yaml): die genannte Datei, ergänzt um diese; Listen
    angehängt, neue Schlüssel dazu, ein geänderter Wert ist ein Fehler. Eigene Lesart, kein Code aus dem Bau."""
    import yaml
    y = yaml.safe_load(pfad.read_text(encoding="utf-8"))
    if "erweitert" not in y:
        return y
    erg = yaml.safe_load((pfad.parent / y.pop("erweitert")).read_text(encoding="utf-8"))
    offen = [(erg, y)]
    while offen:
        ziel, neu = offen.pop()
        for k, v in neu.items():
            alt = ziel.get(k, v)
            if alt is not v and isinstance(v, dict) and isinstance(alt, dict):
                offen.append((alt, v))
            elif alt is not v and isinstance(v, list) and isinstance(alt, list):
                ziel[k] = alt + v
            elif alt != v:
                raise ValueError(f"{pfad.name}: {k} ändert {alt!r} in {v!r}, die Datei darf nur ergänzen")
            else:
                ziel[k] = v
    # eigen › umbau: die genannten Stellen werden geändert, jede muss es geben
    umbau = (erg.get("eigen") or {}).get("umbau") or []
    if umbau:
        erg = copy.deepcopy(erg)
    for schritt in umbau:
        stellen = [erg]
        for teil in schritt["wo"]:
            if isinstance(teil, str):
                stellen = [s[teil] for s in stellen if teil in s]
                continue
            stellen = [e for s in stellen for e in s if isinstance(e, dict) and all(e.get(k) == v for k, v in teil.items())]
        if not stellen:
            raise ValueError(f"{pfad.name}: umbau {schritt['wo']} trifft nichts")
        for muster in schritt.get("entferne") or []:
            weg = [(s, e) for s in stellen for e in s if isinstance(e, dict) and all(e.get(k) == v for k, v in muster.items())]
            if not weg:
                raise ValueError(f"{pfad.name}: umbau {schritt['wo']} entferne {muster} trifft nichts")
            for s, e in weg:
                s.remove(e)
        if "entferne" in schritt:
            continue
        for s in stellen:
            s.extend(copy.deepcopy(schritt["dazu"])) if "dazu" in schritt else s.update(copy.deepcopy(schritt["setze"]))
    return erg


def crc16_modbus(daten: bytes) -> int:
    crc = 0xFFFF
    for b in daten:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def _jpeg_wiederherstellen(kopf: bytes, daten: bytes) -> bytes:
    """Macht aus ICL-Kopf und -Daten wieder ein normales JPEG (Füllbytes im SOS entfernen)."""
    i = 2
    k = bytearray(kopf)
    if k[:2] != b"\xff\xd8":
        raise ValueError("JPEG-Kopf beginnt nicht mit SOI")
    while i < len(k):
        if k[i] != 0xFF:
            raise ValueError(f"Marker erwartet bei {i}")
        marker = k[i + 1]
        laenge = struct.unpack(">H", k[i + 2:i + 4])[0]
        if marker in (0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7, 0xC9, 0xCA, 0xCB, 0xCD, 0xCE, 0xCF):
            raise ValueError("kein Baseline-JPEG")
        if marker == 0xDA:
            ns = k[i + 4]
            norm = 6 + 2 * ns
            fuell = laenge - norm
            if fuell < 0 or fuell > 3:
                raise ValueError(f"SOS-Länge {laenge} passt nicht zu {ns} Komponenten")
            if i + 2 + laenge != len(k):
                raise ValueError("JPEG-Kopf endet nicht mit dem SOS-Segment")
            if any(k[len(k) - fuell:]):
                raise ValueError("Füllbytes im SOS sind nicht 0x00")
            k[i + 2:i + 4] = struct.pack(">H", norm)
            del k[len(k) - fuell:]
            break
        i += 2 + laenge
    else:
        raise ValueError("kein SOS im Kopf")
    ende = daten.rfind(b"\xff\xd9")
    if ende < 0 or any(daten[ende + 2:]):
        raise ValueError("Daten enden nicht mit FF D9 und Nullbytes")
    if len(daten) - (ende + 2) < 8:
        raise ValueError("weniger als 8 Nullbytes nach EOI")
    return bytes(k) + daten[:ende + 2]


def icl_lesen(pfad: Path, p: Pruefung) -> list[tuple[int, int]]:
    """Gibt die Bildgrößen (Breite, Höhe) je ID zurück."""
    d = pfad.read_bytes()
    name = pfad.name
    groessen: list[tuple[int, int]] = []
    if d[:6] != b"DGUS_3":
        p.f(f"{name}: Kennung DGUS_3 fehlt")
        return groessen
    crc = struct.unpack("<H", d[6:8])[0]
    if crc != crc16_modbus(d[8:]):
        p.f(f"{name}: CRC16 stimmt nicht")
    if struct.unpack(">I", d[8:12])[0] != len(d) - 8:
        p.f(f"{name}: Längenfeld stimmt nicht")
    if d[12] != 0x04:
        p.f(f"{name}: Dateityp {d[12]:#x} statt 0x04")
    if d[15] != 0:
        p.f(f"{name}: Verschlüsselungs-Byte ist nicht 0")
    n = struct.unpack(">H", d[13:15])[0] + 1
    vorher = 16 + 4 * n
    for bid in range(n):
        off = struct.unpack(">I", d[16 + 4 * bid:20 + 4 * bid])[0]
        if off == 0:
            groessen.append((0, 0))
            continue
        if off % 4:
            p.f(f"{name}: Bild {bid} beginnt nicht auf 4 Byte")
        if off != vorher:
            p.f(f"{name}: Bild {bid} liegt bei {off}, erwartet {vorher}")
        w, h, kl, dl = struct.unpack(">HHHI", d[off:off + 10])
        if (10 + kl) % 4 or dl % 4:
            p.f(f"{name}: Bild {bid} nicht auf 4 Byte ausgerichtet (Kopf {kl}, Daten {dl})")
        kopf = d[off + 10:off + 10 + kl]
        daten = d[off + 10 + kl:off + 10 + kl + dl]
        vorher = off + 10 + kl + dl
        if kl + dl > BILD_MAX:
            p.f(f"{name}: Bild {bid} ist {kl + dl} Byte groß (höchstens {BILD_MAX})")
        try:
            jpeg = _jpeg_wiederherstellen(kopf, daten)
            im = Image.open(io.BytesIO(jpeg))
            im.load()
            if im.size != (w, h):
                p.f(f"{name}: Bild {bid} ist {im.size}, im Kopf {w}×{h}")
            if im.info.get("progressive") or im.info.get("progression"):
                p.f(f"{name}: Bild {bid} ist progressiv")
        except Exception as e:  # noqa: BLE001 – jeder Dekodierfehler ist ein Befund
            p.f(f"{name}: Bild {bid} lässt sich nicht dekodieren: {e}")
        groessen.append((w, h))
    if vorher != len(d):
        p.f(f"{name}: {len(d) - vorher} Byte nach dem letzten Bild")
    return groessen


# ---------------------------------------------------------------- 14ShowFile.bin

def show_lesen(pfad: Path, p: Pruefung, laenge: int = 10) -> dict[int, list[dict]]:
    """laenge: Len_Dsc des variablen Icons, 10 beim T5L (Werkzeuge), 8 beim T5 (DGUS-Leitfaden V4.0, T5UID1-Satz)."""
    d = pfad.read_bytes()
    seiten: dict[int, list[dict]] = {}
    if d[:7] != b"\x14DGUS_2":
        p.f("14ShowFile.bin: Kennung 14 DGUS_2 fehlt")
        return seiten
    hoechste = struct.unpack(">H", d[8:10])[0]
    erwartet = 0x4000
    laenge_soll = laenge
    for s in range(4092):
        n, null, off = d[16 + 4 * s], d[17 + 4 * s], struct.unpack(">H", d[18 + 4 * s:20 + 4 * s])[0]
        if null != 0:
            p.f(f"14ShowFile.bin: Seite {s}: Byte 1 des Index ist nicht 0")
        if off != erwartet:
            p.f(f"14ShowFile.bin: Seite {s}: Offset {off:#x}, erwartet {erwartet:#x}")
        for k in range(n):
            e = d[off + 32 * k:off + 32 * (k + 1)]
            if e[0] != 0x5A:
                p.f(f"14ShowFile.bin: Seite {s} Element {k}: Byte 0 ist {e[0]:#x} statt 0x5A")
                continue
            typ = e[1]
            sp, laenge, vp, x, y = struct.unpack(">HHHHH", e[2:12])
            el = {"typ": typ, "sp": sp, "laenge": laenge, "vp": vp, "x": x, "y": y}
            if typ == 0x00:
                el.update(zip(("v_min", "v_max", "icon_min", "icon_max"), struct.unpack(">HHHH", e[12:20])))
                el["lib"], el["modus"] = e[20], e[21]
                if el["laenge"] != laenge_soll:
                    p.f(f"14ShowFile.bin: Seite {s} Element {k}: Länge {el['laenge']} statt {laenge_soll} Wörter")
                if any(e[27:32]):
                    p.f(f"14ShowFile.bin: Seite {s} Element {k}: Bytes 27–31 nicht 0")
            elif typ == 0x25:                      # QR-Code (DGUS V4.3 §8.4.4)
                el["einheit"] = struct.unpack(">H", e[12:14])[0]
                if laenge != 4 or not 1 <= el["einheit"] <= 7 or any(e[14:32]):
                    p.f(f"14ShowFile.bin: Seite {s} Element {k}: QR-Code nicht wie im Leitfaden")
            elif typ == 0x21:                      # Basisgrafik (T5L V2.8 §7.22), Aufbau in glyphen.element
                if laenge != 8 or struct.unpack(">4H", e[8:16]) != (0, 0, 319, 479) or any(e[16:32]) or sp != 0xFFFF:
                    p.f(f"14ShowFile.bin: Seite {s} Element {k}: Basisgrafik nicht wie im Leitfaden")
            else:
                p.f(f"14ShowFile.bin: Seite {s} Element {k}: unerwarteter Typ {typ:#x}")
            seiten.setdefault(s, []).append(el)
        erwartet = off + 32 * n
        if n and s > hoechste:
            p.f(f"14ShowFile.bin: Seite {s} hat Elemente, im Kopf steht höchste Seite {hoechste}")
    if d[erwartet:erwartet + 32] != b"\xff" * 32 or len(d) != erwartet + 32:
        p.f("14ShowFile.bin: Endmarke (32 × FF) fehlt oder Datei geht danach weiter")
    return seiten


# ---------------------------------------------------------------- 13TouchFile.bin

def _schritt_lesen(e: bytes, i: int, t: dict, p: Pruefung):
    """Schrittweise verstellen (Touch-Typ 02, DGUS-Leitfaden V4.3 §7.4): code = ±Schrittweite, grenzen mit Vorzeichen."""
    t["vp"], t["modus"], auf, schleife, weite, v_min, v_max, t["halten"] = struct.unpack(">HBBBHhhB", e[17:29])
    t["code"], t["grenzen"] = (weite if auf else -weite), (v_min, v_max)
    if e[16] != 0xFE or t["modus"] or auf not in (0, 1) or t["halten"] not in (0, 1) or any(e[29:32]):
        p.f(f"13TouchFile.bin: Eintrag bei {i}: Verstell-Eintrag (FE 02) nicht wie im Leitfaden")
    if schleife:
        p.f(f"13TouchFile.bin: Eintrag bei {i}: springt an der Grenze um statt stehen zu bleiben")
    if not weite or v_min >= v_max:
        p.f(f"13TouchFile.bin: Eintrag bei {i}: Schritt {weite}, Grenzen {v_min}…{v_max}")
    if t["folgeseite"] is not None:
        p.f(f"13TouchFile.bin: Eintrag bei {i}: Verstell-Eintrag mit Folgeseite")


def touch_lesen(pfad: Path, p: Pruefung, direkt: bool = False, schritt: bool = False) -> list[dict]:
    """Tasten (Tastencode zurückgeben). direkt: Satz an der Rocket-Hauptplatine, dort darf eine Taste die Seite selbst
    wechseln (Folgeseite, wie das Original-Display auf 2→23, 4→11 …). schritt: auch Verstell-Einträge (nur T5, Shot-Ziel),
    sie haben zusätzlich grenzen."""
    d = pfad.read_bytes()
    erg = []
    i = 0
    while True:
        if d[i:i + 2] == b"\xff\xff":
            if i + 2 != len(d):
                p.f("13TouchFile.bin: Daten nach der Endmarke")
            break
        if i + 32 > len(d):
            p.f("13TouchFile.bin: Endmarke FF FF fehlt")
            break
        e = d[i:i + 32]
        seite, x0, y0, x1, y1 = struct.unpack(">HHHHH", e[0:10])
        t = {"seite": seite & 0x03FF, "rechteck": (x0, y0, x1, y1),
             "folgeseite": None if e[10:12] == b"\xff\x00" else struct.unpack(">H", e[10:12])[0]}
        if e[12:14] != b"\xff\x00":
            p.f(f"13TouchFile.bin: Eintrag bei {i}: Druckbild gesetzt")
        if t["folgeseite"] is not None and not direkt:
            p.f(f"13TouchFile.bin: Eintrag bei {i}: Folgeseite gesetzt")
        if schritt and e[14:16] == b"\xfe\x02":
            _schritt_lesen(e, i, t, p)
            erg.append(t)
            i += 32
            continue
        if e[14:16] != b"\xfe\x05" or e[16] != 0xFE:
            p.f(f"13TouchFile.bin: Eintrag bei {i}: kein Tastencode-Eintrag (FE 05 / FE)")
        t["vp"], t["modus"], t["code"], t["halten"] = (struct.unpack(">H", e[17:19])[0], e[19],
                                                       struct.unpack(">H", e[20:22])[0], e[22])
        if any(e[23:32]):
            p.f(f"13TouchFile.bin: Eintrag bei {i}: Bytes 23–31 nicht 0")
        erg.append(t)
        i += 32
    seiten = [t["seite"] for t in erg]
    if seiten != sorted(seiten):
        p.f("13TouchFile.bin: Einträge nicht nach Seite sortiert")
    return erg


# ---------------------------------------------------------------- CFG und 22

def cfg_lesen(pfad: Path, p: Pruefung) -> dict:
    d = pfad.read_bytes()
    if d[:5] != b"T5LC1":
        p.f("T5LCFG.CFG: Kennung T5LC1 fehlt")
        return {}
    teiler = struct.unpack(">H", d[0x0A:0x0C])[0]
    erg = {"crc": bool(d[5] & 0x80), "lade_22": bool(d[5] & 0x20), "auto_upload": bool(d[5] & 0x10),
           "drehung": DREHUNG[d[5] & 3], "seitenbilder": d[8],
           "baud": round(3225600 / teiler) if teiler else 0, "helligkeit": d[0x0C]}
    if not teiler or teiler > 0x3FF:
        p.f(f"T5LCFG.CFG: Baudraten-Teiler {teiler} ungültig")
    if not 0 < erg["helligkeit"] <= 100:
        p.f(f"T5LCFG.CFG: Helligkeit {erg['helligkeit']} außerhalb 1–100")
    return erg


def config22_lesen(pfad: Path, p: Pruefung) -> bytes:
    d = pfad.read_bytes()
    if len(d) != 131076:
        p.f(f"22_Config.bin: {len(d)} Byte statt 131076")
    return d


# ---------------------------------------------------------------- Gesamtprüfung

def _ueberlappen(a, b) -> bool:
    return not (a[2] < b[0] or b[2] < a[0] or a[3] < b[1] or b[3] < a[1])


def _vereinigt(bereiche: set) -> set:
    """Aneinanderstoßende Wertebereiche zusammengefasst (T5: ein Bereich kann über zwei ICO-Dateien laufen)."""
    erg: list[list[int]] = []
    for a, b in sorted(bereiche):
        if erg and a <= erg[-1][1] + 1:
            erg[-1][1] = max(erg[-1][1], b)
        else:
            erg.append([a, b])
    return {tuple(x) for x in erg}


def _anzeige_pruefen(seiten: dict, icon_groesse, n_seiten: int, breite: int, hoehe: int, c22: bytes,
                     p: Pruefung, vereinigen: bool = False, system_vps: tuple = (),
                     darueber: dict | None = None, verschoben: bool = False, esp: frozenset = frozenset(),
                     ketten: frozenset = frozenset(), abdeckung: dict | None = None, wechsel: frozenset = frozenset(),
                     zeichen: bool = False, zeichen_worte: dict = {}) -> dict[int, set]:   # noqa: B006
    """Variable Icons aller Seiten: Datei und Icons da, gleich groß, auf dem Bildschirm, keine Überlappung, je VP
    überall dieselben Bereiche, Anfangswert in einem Bereich. icon_groesse(lib, id) → (w, h) oder Fehlertext.
    darueber: {obere VP: untere VP}, nur dieses Paar darf sich überdecken, und nur wenn das obere später in der Datei
    steht (weiter hinten liegt oben) und ganz innerhalb der Fläche des unteren liegt. verschoben: Elemente derselben VP
    mit getrennten Wertebereichen dürfen verschieden groß sein und an verschiedenen Plätzen übereinander liegen (nur eines
    davon zeichnet etwas). esp: Felder des ESP, ihr Anfangswert 0 zeigt nichts. ketten: Zeichen einer Zahl mit Punkten
    dürfen untereinander überlappen, welche zugleich stehen, prüft _ketten_pruefen."""
    vps: dict[int, set] = {}
    starts: dict[int, int] = {}
    for sid, elemente in seiten.items():
        je_vp: dict[int, set] = {}
        if sid >= n_seiten:
            p.f(f"Seite {sid} hat Elemente, aber kein Seitenbild")
        flaechen = []
        for el in elemente:
            if el["typ"] == 0x25:                  # QR-Code: 45 × 45 Module, liegt frei
                kante = 45 * el["einheit"]
                r = (el["x"], el["y"], el["x"] + kante - 1, el["y"] + kante - 1)
                if r[2] >= breite or r[3] >= hoehe:
                    p.f(f"Seite {sid} VP {el['vp']:#06x}: QR-Code {r} ragt über den Bildschirm")
                for andere_vp, ar, _ in flaechen:
                    if _ueberlappen(r, ar):
                        p.f(f"Seite {sid}: QR-Code VP {el['vp']:#06x} und {andere_vp:#06x} überlappen")
                flaechen.append((el["vp"], r, (0, 0xFFFF)))
                je_vp.setdefault(el["vp"], set()).add((0, 0xFFFF))
                starts[el["vp"]] = struct.unpack(">H", c22[el["vp"] * 2:el["vp"] * 2 + 2])[0]
                continue
            if el["typ"] == 0x21:                  # Texte des ESP: liegen über allem, Orte prüft der ESP selbst (shots_test.c)
                if not zeichen:
                    p.f(f"Seite {sid} VP {el['vp']:#06x}: 23_glyphen.BIN fehlt im Satz")
                if any(e["typ"] != 0x21 for e in elemente[elemente.index(el):]):
                    p.f(f"Seite {sid} VP {el['vp']:#06x}: hinter der Basisgrafik steht noch ein Element")
                if not {el["vp"], el["vp"] + zeichen_worte.get(el["vp"], 0) - 1} <= esp:
                    p.f(f"Seite {sid} VP {el['vp']:#06x}: verlässt den Bereich des ESP (eigen › esp_vps)")
                if any(c22[el["vp"] * 2:(el["vp"] + zeichen_worte.get(el["vp"], 2)) * 2]):
                    p.f(f"Seite {sid} VP {el['vp']:#06x}: Anfangswerte nicht 0, ohne ESP stünde dort etwas")
                vps.setdefault(el["vp"], set()).add((0, 0xFFFF))
                continue
            if el["typ"] != 0x00:
                continue
            groessen = {icon_groesse(el["lib"], i) for i in range(el["icon_min"], el["icon_max"] + 1)}
            texte = sorted(g for g in groessen if isinstance(g, str))
            if texte:
                p.f(f"Seite {sid} VP {el['vp']:#06x}: {texte[0]}")
                continue
            if el["v_max"] - el["v_min"] != el["icon_max"] - el["icon_min"]:
                p.f(f"Seite {sid} VP {el['vp']:#06x}: Werte- und Icon-Bereich verschieden lang")
            if len(groessen) != 1:
                p.f(f"Seite {sid} VP {el['vp']:#06x}: Icons verschieden groß {groessen}")
            w, h = max(groessen)
            r = (el["x"], el["y"], el["x"] + w - 1, el["y"] + h - 1)
            if r[2] >= breite or r[3] >= hoehe:
                p.f(f"Seite {sid} VP {el['vp']:#06x}: Icon {r} ragt über den Bildschirm")
            bereich = (el["v_min"], el["v_max"])
            for andere_vp, ar, ab in flaechen:
                getrennt = andere_vp == el["vp"] and (verschoben or ar == r) and (bereich[1] < ab[0] or ab[1] < bereich[0])
                erlaubt = (darueber or {}).get(el["vp"]) == andere_vp
                for oben, unter in (abdeckung or {}).get(sid) or ():
                    ganz = r[0] <= ar[0] and r[1] <= ar[1] and r[2] >= ar[2] and r[3] >= ar[3]
                    if el["vp"] == oben and (el["v_min"] == el["v_max"] or ganz):
                        erlaubt = erlaubt or andere_vp in unter
                kette = (el["vp"] in ketten and andere_vp in ketten
                         or el["vp"] in wechsel and andere_vp in ketten or andere_vp in wechsel and el["vp"] in ketten)
                if _ueberlappen(r, ar) and not getrennt and not erlaubt and not kette:
                    p.f(f"Seite {sid}: Icons VP {el['vp']:#06x} und {andere_vp:#06x} überlappen")
            unten = [a for v, a, _ in flaechen if v == (darueber or {}).get(el["vp"])]
            if any(_ueberlappen(r, a) for a in unten):
                box = (min(a[0] for a in unten), min(a[1] for a in unten), max(a[2] for a in unten), max(a[3] for a in unten))
                if not (box[0] <= r[0] and box[1] <= r[1] and r[2] <= box[2] and r[3] <= box[3]):
                    p.f(f"Seite {sid}: Icon VP {el['vp']:#06x} {r} ragt über VP {darueber[el['vp']]:#06x} {box} hinaus")
            flaechen.append((el["vp"], r, bereich))
            if not 0x1000 <= el["vp"] <= 0xFFFF and el["vp"] not in system_vps:
                p.f(f"Seite {sid}: VP {el['vp']:#06x} liegt im Systembereich")
            je_vp.setdefault(el["vp"], set()).add(bereich)
            starts[el["vp"]] = struct.unpack(">H", c22[el["vp"] * 2:el["vp"] * 2 + 2])[0]
        for vp, bereiche in je_vp.items():
            bereiche = _vereinigt(bereiche) if vereinigen else bereiche
            if vps.setdefault(vp, bereiche) != bereiche and vp not in wechsel:
                p.f(f"VP {vp:#06x}: auf verschiedenen Seiten verschiedene Wertebereiche")
    for vp, bereiche in vps.items():
        if vp in esp and starts.get(vp, 0) == 0:
            continue
        if not any(a <= starts[vp] <= b for a, b in bereiche):
            p.f(f"VP {vp:#06x}: Anfangswert {starts[vp]} außerhalb {sorted(bereiche)}")
    return vps


def _tasten_pruefen(tasten: list, n_seiten: int, breite: int, hoehe: int, vps: dict, direkt: bool, p: Pruefung):
    je_seite: dict[int, list] = {}
    for t in tasten:
        x0, y0, x1, y1 = t["rechteck"]
        if not (x0 <= x1 < breite and y0 <= y1 < hoehe):
            p.f(f"Taste {t['code']:#06x} auf Seite {t['seite']}: Rechteck {t['rechteck']} ungültig")
        if t["seite"] >= n_seiten:
            p.f(f"Taste {t['code']:#06x}: Seite {t['seite']} hat kein Seitenbild")
        if t["folgeseite"] is not None and t["folgeseite"] >= n_seiten:
            p.f(f"Taste {t['code']:#06x} auf Seite {t['seite']}: Folgeseite {t['folgeseite']} fehlt")
        if t["vp"] in vps and not direkt:
            p.f(f"Taste {t['code']:#06x}: VP {t['vp']:#06x} ist zugleich ein Anzeigefeld")
        for andere in je_seite.get(t["seite"], []):
            if _ueberlappen(t["rechteck"], andere["rechteck"]):
                p.f(f"Seite {t['seite']}: Tasten {t['code']:#06x} und {andere['code']:#06x} überlappen")
        je_seite.setdefault(t["seite"], []).append(t)


def pruefen(dset: Path, yaml_pfad: Path | None = None, chip: str | None = None, wurzel: Path = WURZEL) -> Pruefung:
    """chip: t5l oder t5; ohne Angabe t5, sobald eine .bmp oder .ICO im Ordner liegt."""
    if chip is None:
        chip = "t5" if any(f.suffix in (".bmp", ".ICO") for f in dset.iterdir()) else "t5l"
    if chip == "t5":
        return pruefen_t5(dset, yaml_pfad, wurzel)
    p = Pruefung()
    noetig = ["13TouchFile.bin", "14ShowFile.bin", "22_Config.bin", "T5LCFG.CFG"]
    for n in noetig:
        if not (dset / n).is_file():
            p.f(f"{n} fehlt")
    if p.fehler:
        return p
    cfg = cfg_lesen(dset / "T5LCFG.CFG", p)
    # Satz direkt an der Rocket-Hauptplatine: CRC an, Auto-Upload aus (die Maschine ist Master). Dort darf eine Taste
    # die Seite selbst wechseln, eine Auswahl (VP 1100) zugleich angezeigt werden, und dieselbe VP zwei Elemente mit
    # getrennten Bereichen an derselben Stelle haben (°C 999–1299 und °F 0–299).
    direkt = bool(cfg.get("crc")) and not cfg.get("auto_upload")
    for datei in sorted(dset.iterdir()):
        if not re.match(r"^(13TouchFile\.bin|14ShowFile\.bin|22_Config\.bin|T5LCFG\.CFG|\d+\.ICL)$", datei.name):
            p.f(f"{datei.name}: keine Projektdatei (nur 13/14/22, T5LCFG.CFG und <n>.ICL; nie Kern- oder "
                "Betriebssystemdateien)")
    breite, hoehe = (320, 480) if cfg.get("drehung") in (90, 270) else (480, 320)

    # Flash-Belegung
    belegt: dict[int, str] = {}
    dateien_sektoren: dict[str, tuple[int, int]] = {}   # Name → (erster, letzter Sektor)
    gesamt = 0
    icl: dict[int, list[tuple[int, int]]] = {}
    for datei in sorted(dset.iterdir()):
        m = re.match(r"(\d+)", datei.name)
        if not m:
            if datei.name != "T5LCFG.CFG":
                p.h(f"{datei.name}: ohne Nummer, wird nicht in den Flash geladen")
            continue
        start = int(m.group(1))
        gesamt += datei.stat().st_size
        sektoren = max(1, -(-datei.stat().st_size // SEKTOR))
        dateien_sektoren[datei.name] = (start, start + sektoren - 1)
        for s in range(start, start + sektoren):
            if s in belegt:
                p.f(f"Flash: {datei.name} überschreibt Sektor {s} von {belegt[s]}")
            if s >= FLASH_SEKTOREN:
                p.f(f"Flash: {datei.name} reicht über 16 MB hinaus")
            belegt[s] = datei.name
        if datei.suffix.upper() == ".ICL":
            icl[start] = icl_lesen(datei, p)

    gesamt += (dset / "T5LCFG.CFG").stat().st_size
    if gesamt > GESAMT_MAX:
        p.f(f"DWIN_SET ist {gesamt} Byte groß, höchstens {GESAMT_MAX}")

    seitenbilder = icl.get(cfg.get("seitenbilder", -1))
    if seitenbilder is None:
        p.f(f"T5LCFG.CFG: Seitenbilder in {cfg.get('seitenbilder')}.ICL, die Datei fehlt")
        seitenbilder = []
    for sid, groesse in enumerate(seitenbilder):
        if groesse != (breite, hoehe):
            p.f(f"Seitenbild {sid} ist {groesse}, Bildschirm {breite}×{hoehe}")

    seiten = show_lesen(dset / "14ShowFile.bin", p)
    c22 = config22_lesen(dset / "22_Config.bin", p)

    def icon_groesse(lib: int, i: int):
        bib = icl.get(lib)
        if bib is None:
            return f"Icon-Datei {lib}.ICL fehlt"
        return bib[i] if i < len(bib) else f"Icon {i} fehlt in {lib}.ICL"
    vps = _anzeige_pruefen(seiten, icon_groesse, len(seitenbilder), breite, hoehe, c22, p)
    tasten = touch_lesen(dset / "13TouchFile.bin", p, direkt)
    _tasten_pruefen(tasten, len(seitenbilder), breite, hoehe, vps, direkt, p)

    if yaml_pfad:
        if (yaml_lesen(yaml_pfad).get("art") or "esp") == "rocket_direkt":
            _gegen_rocket(yaml_pfad, vps, tasten, cfg, len(seitenbilder), p)
        else:
            _gegen_yaml(yaml_pfad, vps, tasten, cfg, len(seitenbilder), p)
        _speicher_pruefen(yaml_pfad, dateien_sektoren, gesamt, p)
    p.ergebnis = {"seiten": len(seitenbilder), "elemente": sum(len(v) for v in seiten.values()),
                  "vps": len(vps), "tasten": len(tasten), "cfg": cfg,
                  "icons": {k: len(v) for k, v in icl.items()}, "gesamt": gesamt}
    return p


def _gegen_yaml(pfad: Path, vps: dict, tasten: list, cfg: dict, n_seiten: int, p: Pruefung):
    y = yaml_lesen(pfad)
    erwartet_vps = set()
    vp = y["vp"]["felder_ab"]
    for f in y["felder"]:
        erwartet_vps.update(range(vp, vp + f["stellen"]))
        vp += f["stellen"]
    if set(vps) != erwartet_vps:
        p.f(f"VPs weichen von dwin.yaml ab: fehlen {sorted(map(hex, erwartet_vps - set(vps)))}, "
            f"zu viel {sorted(map(hex, set(vps) - erwartet_vps))}")
    versaetze = [s["versatz"] for s in ((y.get("aussehen") or {}).get("saetze") or {"A": {"versatz": 0, "da": True}})
                 .values() if s.get("da")]
    codes_yaml = {(v + s, t["code"]) for t in y["tasten"] for s in t["seiten"] for v in versaetze}
    codes_datei = {(t["seite"], t["code"]) for t in tasten}
    if codes_yaml != codes_datei:
        p.f(f"Tasten weichen von dwin.yaml ab: {sorted(codes_yaml ^ codes_datei)}")
    if any(t["vp"] != y["vp"]["taste"] for t in tasten):
        p.f("Tasten schreiben nicht in vp.taste")
    if cfg.get("baud") != y["anzeige"]["baud"]:
        p.f(f"Baudrate {cfg.get('baud')} statt {y['anzeige']['baud']}")
    if cfg.get("drehung") != y["anzeige"]["drehung"]:
        p.f(f"Drehung {cfg.get('drehung')} statt {y['anzeige']['drehung']}")
    # Seitensätze je Aussehen: Satz k belegt die Bilder versatz … versatz + Seitenzahl − 1, nur Sätze mit da: true
    saetze = (y.get("aussehen") or {}).get("saetze") or {"A": {"versatz": 0, "da": True}}
    erwartet = max(s["versatz"] + len(y["seiten"]) for s in saetze.values() if s.get("da"))
    if n_seiten != erwartet:
        p.f(f"{n_seiten} Seitenbilder, nach dwin.yaml (Seiten und Seitensätze) {erwartet}")


def _gegen_rocket(pfad: Path, vps: dict, tasten: list, cfg: dict, n_seiten: int, p: Pruefung):
    """Satz direkt an der Rocket-Hauptplatine gegen protokoll/dwin_rocket.yaml: CRC an, Auto-Upload aus, Seiten
    0 … seiten_bis, jede Taste mit VP, Code und Folgeseite wie dort, angezeigt genau die gedeuteten VPs mit
    anzeigen: true, nichts im freien ESP-Bereich, kein Touch in VP 1101–1109 (liest die Maschine nach Taste 12)."""
    y = yaml_lesen(pfad)
    if not cfg.get("crc") or cfg.get("auto_upload"):
        p.f("T5LCFG.CFG: Rocket-Satz braucht CRC an und Auto-Upload aus")
    if cfg.get("baud") != y["anzeige"]["baud"] or cfg.get("drehung") != y["anzeige"]["drehung"]:
        p.f(f"Baud/Drehung {cfg.get('baud')}/{cfg.get('drehung')} statt {y['anzeige']['baud']}/{y['anzeige']['drehung']}")
    if n_seiten != y["seiten_bis"] + 1:
        p.f(f"{n_seiten} Seitenbilder, erwartet {y['seiten_bis'] + 1} (0 … seiten_bis)")
    erwartet = set()
    for t in y["tasten"]:
        for s in t["seiten"]:
            if "seite" in t:
                erwartet.add((s, y["vp"]["seite"], t["seite"], t["seite"]))
            else:
                erwartet.add((s, t.get("vp", y["vp"]["taste"]), t["code"], None))
    datei = {(t["seite"], t["vp"], t["code"], t["folgeseite"]) for t in tasten}
    if erwartet != datei:
        p.f(f"Tasten weichen von dwin_rocket.yaml ab: {sorted(erwartet ^ datei, key=str)}")
    for t in tasten:
        if 0x1101 <= t["vp"] <= 0x1109:
            p.f(f"Taste auf Seite {t['seite']} schreibt VP {t['vp']:#06x} (liest die Maschine nach Taste 12 zurück)")
    zeigen = {vp for vp, g in y["gedeutet"].items() if g["anzeigen"]}
    if set(vps) != zeigen:
        p.f(f"Angezeigte VPs weichen ab: fehlen {sorted(map(hex, zeigen - set(vps)))}, "
            f"zu viel {sorted(map(hex, set(vps) - zeigen))}")
    von, bis = y["reserviert"]["esp_extras"]
    if any(von <= vp <= bis for vp in vps) or any(von <= t["vp"] <= bis for t in tasten):
        p.f(f"VP im freien ESP-Bereich {von:#06x}–{bis:#06x}")


def _speicher_pruefen(pfad: Path, dateien: dict[str, tuple[int, int]], gesamt: int, p: Pruefung):
    """Feste Blöcke aus dwin.yaml › speicher: die ICL mit der ersten Nummer eines Blocks bleibt darin, keine andere
    Datei beginnt oder reicht in den Block, und das Ganze bleibt unter speicher.gesamt_max."""
    y = yaml_lesen(pfad)
    sp = y.get("speicher")
    if not sp:
        p.f("dwin.yaml: Abschnitt speicher fehlt")
        return
    if gesamt > sp.get("gesamt_max", GESAMT_MAX):
        p.f(f"DWIN_SET ist {gesamt} Byte groß, dwin.yaml erlaubt {sp['gesamt_max']}")
    bloecke = {name: tuple(v) for name, v in sp.items() if name != "gesamt_max"}
    for name, (von, bis) in bloecke.items():
        if y["dateien"][name] != von:
            p.f(f"dwin.yaml: dateien.{name} = {y['dateien'][name]}, Block beginnt bei {von}")
    for (a, (av, ab)), (b, (bv, bb)) in [(x, z) for i, x in enumerate(bloecke.items())
                                         for z in list(bloecke.items())[i + 1:]]:
        if not (ab < bv or bb < av):
            p.f(f"dwin.yaml: Speicherblöcke {a} {av}–{ab} und {b} {bv}–{bb} überschneiden sich")
    for datei, (erster, letzter) in dateien.items():
        for name, (von, bis) in bloecke.items():
            eigene = datei.upper() == f"{von}.ICL"
            if eigene and letzter > bis:
                p.f(f"Flash: {datei} braucht die Sektoren {erster}–{letzter}, Block {name} reicht nur bis {bis}")
            if not eigene and not (letzter < von or bis < erster):
                p.f(f"Flash: {datei} (Sektoren {erster}–{letzter}) liegt im Block {name} {von}–{bis}")
        if datei.upper().endswith(".ICL") and not any(datei.upper() == f"{v}.ICL" for v, _ in bloecke.values()):
            p.h(f"{datei}: ICL außerhalb der festen Blöcke")


# ---------------------------------------------------------------- DWIN T5 (BMP, ICO, keine CFG)
#
# Formate nach DWIN „T5UID2 Development Guide“ V2.2 (SD-Dateien, Font-Bereich in Blöcken à 256 KB, BMP 24 Bit, ICO im
# Font-Bereich) und byteweise am öffentlichen T5UID1-Satz juliandroid/DWIN_CR_10s_Pro (firmware/dwin/LIESMICH.md).

T5_NAMEN = re.compile(r"^(13TouchFile\.bin|14ShowFile\.bin|22_Config\.bin|23_glyphen\.BIN|(\d+)_[A-Za-z0-9_]+\.(bmp|ICO))$")
T5_GESCHUETZT = range(0, 23)      # 0–11 Schriften, 12 Eingabe, 13 Touch, 14–17 Anzeige, 22 Anfangswerte
T5_AUDIO_AB = 128                 # hintere Hälfte des Font-Bereichs teilt sich mit dem Audio-Speicher
T5_BMP = {(320, 480), (480, 320)}
T5_SYSTEM_VPS = (0x0082,)         # Helligkeit (LED-Register), die Maschine schreibt 3F00/0A00 dorthin
T5_DARUEBER = {0x6000: 0x101E, 0x6001: 0x101E, 0x39F0: 0x101E, 0x39F1: 0x101E}    # Linien des Shot-Ziels liegen über der Tasse (Füllung nach VP 101E)
# Dampf aus auf der Hauptseite: Abdeckungen an VP 1105 (je ein einziger Wert) liegen über „Soll“, der Soll-Zahl und „Aus“.
# Nur dort, nur diese VPs, und nur, weil sie in der Datei dahinter stehen: {Seite: ((VP der Abdeckung, VPs darunter), …)}
# Mit ESP deckt VP 3041 ebenso die Flamme im Kopf (VP 1016) zu, und darüber liegt die Taste der Waage (VP 305A)
T5_ABDECKUNG = {2: ((0x1105, (0x1100, 0x1104, 0x1010)), (0x3041, (0x1016,)), (0x305A, (0x1016, 0x3041)))}
T5_ELEMENTE_MAX = 64              # Anzeige-Elemente je Seite; 128 erst mit PAGE128 in der CFG (die bleibt im Display)
T5_ELEMENTE_ESP = 60              # ESP-Satz: vier Plätze bleiben frei
T5_TIPP_MIN = 44                  # Tippfläche mindestens so breit und hoch (Pixel), iPhone-Maß
ICO_INDEX = 0x40000


def bmp_lesen(pfad: Path, p: Pruefung) -> tuple[int, int] | None:
    """24-Bit-BMP: BM, 54 Byte Kopf, BITMAPINFOHEADER, BI_RGB, Höhe positiv, Dateigröße passend."""
    d = pfad.read_bytes()
    if len(d) < 54 or d[:2] != b"BM":
        p.f(f"{pfad.name}: kein BMP")
        return None
    groesse, _, _, ab = struct.unpack("<IHHI", d[2:14])
    kopf, w, h, ebenen, bits, kompr = struct.unpack("<IiiHHI", d[14:34])
    zeile = (w * 3 + 3) // 4 * 4
    if (ab, kopf, ebenen, bits, kompr) != (54, 40, 1, 24, 0):
        p.f(f"{pfad.name}: Kopf {ab}/{kopf}/{ebenen}/{bits}/{kompr}, erwartet 54/40/1/24 Bit/unkomprimiert")
    if h <= 0:
        p.f(f"{pfad.name}: Höhe {h}, erwartet positiv (unterste Zeile zuerst wie im Beispielsatz)")
    if groesse != len(d) or len(d) != 54 + zeile * abs(h):
        p.f(f"{pfad.name}: {len(d)} Byte, Kopf sagt {groesse}, {w}×{abs(h)} braucht {54 + zeile * abs(h)}")
    return w, abs(h)


def ico_lesen(pfad: Path, p: Pruefung) -> dict[int, tuple[int, int, int]]:
    """ICO: Index 256 KB (je ID Breite, Höhe, Wortadresse, erstes Pixel), Daten RGB565 lückenlos bis Dateiende; gleiche
    Icons dürfen auf dieselben Daten zeigen.
    Rückgabe ID → (Breite, Höhe, Byte-Adresse)."""
    d = pfad.read_bytes()
    erg: dict[int, tuple[int, int, int]] = {}
    if len(d) < ICO_INDEX:
        p.f(f"{pfad.name}: kürzer als der Index (256 KB)")
        return erg
    spannen = []
    for i in range(ICO_INDEX // 8):
        e = d[8 * i:8 * i + 8]
        if e == bytes(8):
            continue
        w, h, adr = e[0], e[1], int.from_bytes(e[2:6], "big")
        if not w or not h:
            p.f(f"{pfad.name}: Icon {i} hat Größe {w}×{h}")
            continue
        if e[2]:
            p.f(f"{pfad.name}: Icon {i}: Byte 2 der Adresse ist {e[2]} (im Beispielsatz stets 0)")
        if 2 * adr + 2 * w * h > len(d) or 2 * adr < ICO_INDEX:
            p.f(f"{pfad.name}: Icon {i} liegt außerhalb der Daten")
            continue
        if e[6:8] != d[2 * adr:2 * adr + 2]:
            p.f(f"{pfad.name}: Icon {i}: Byte 6–7 ist nicht das erste Pixel")
        erg[i] = (w, h, 2 * adr)
        spannen.append((2 * adr, 2 * adr + 2 * w * h, i))
    # Gleiche Icons dürfen dieselben Daten nutzen (gleiche Adresse und Größe); sonst liegen die Daten lückenlos und
    # ohne Überlappung hintereinander
    pos = ICO_INDEX
    vorige = None
    for a, b, i in sorted(spannen):
        if vorige and (a, b) == vorige[:2]:
            if erg[i][:2] != erg[vorige[2]][:2]:
                p.f(f"{pfad.name}: Icon {i} nutzt die Daten von Icon {vorige[2]} mit anderer Breite/Höhe")
            continue
        if a != pos:
            p.f(f"{pfad.name}: Icon {i} beginnt bei {a:#x}, erwartet {pos:#x} (Lücke oder Überlappung)")
        pos = max(pos, b)
        vorige = (a, b, i)
    if pos != len(d):
        p.f(f"{pfad.name}: Daten enden bei {pos:#x}, Datei bei {len(d):#x}")
    if sorted(erg) != list(range(len(erg))):
        p.f(f"{pfad.name}: Icon-IDs nicht lückenlos ab 0")
    return erg


def ico_bild(daten: bytes, eintrag: tuple[int, int, int]) -> Image.Image:
    """Ein Icon aus den RGB565-Daten (big-endian) als RGB-Bild."""
    w, h, adr = eintrag
    la = Image.frombytes("LA", (w, h), daten[adr:adr + 2 * w * h])
    hoch, tief = la.split()
    r = hoch.point(lambda v: (v & 0xF8) | (v >> 5))
    g_roh = ImageChops.add(hoch.point(lambda v: (v & 7) << 5), tief.point(lambda v: (v & 0xE0) >> 3))
    g = g_roh.point(lambda v: v | (v >> 6))
    b = tief.point(lambda v: ((v & 31) << 3) | ((v & 31) >> 2))
    return Image.merge("RGB", (r, g, b))


def pruefen_t5(dset: Path, yaml_pfad: Path | None = None, wurzel: Path = WURZEL) -> Pruefung:
    """T5-Satz: nur 13/14/22, <ID>_<name>.bmp und <n>_<name>.ICO; keine CFG (die Original-CFG im Display bleibt),
    kein ICL, keine Kern-, OS-, Schrift- oder Audiodateien. BMP 24 Bit, alle gleich groß (320 × 480 oder gedreht
    480 × 320), Seiten 0 … n lückenlos. ICO lückenlos, Icons höchstens 255 × 255, Blöcke nur 23–127 und ohne Überlappung.
    14ShowFile.bin mit Len_Dsc 8, jedes Element zeigt auf eine vorhandene ICO und vorhandene Icons, Seiten ≤ 255."""
    p = Pruefung()
    for n in ("13TouchFile.bin", "14ShowFile.bin", "22_Config.bin"):
        if not (dset / n).is_file():
            p.f(f"{n} fehlt")
    if p.fehler:
        return p
    bmp: dict[int, tuple[int, int]] = {}
    ico: dict[int, dict] = {}
    bloecke: dict[int, str] = {}
    gesamt = 0
    for datei in sorted(dset.iterdir()):
        gesamt += datei.stat().st_size
        m = T5_NAMEN.match(datei.name)
        if not m:
            if datei.suffix.upper() == ".CFG":
                p.f(f"{datei.name}: keine CFG in den T5-Satz (die Original-CFG mit CRC und Panel-Timing bleibt)")
            elif datei.suffix.upper() == ".ICL":
                p.f(f"{datei.name}: ICL ist ein T5L-Format, der T5 lädt Bilder als BMP und Icons als ICO")
            else:
                p.f(f"{datei.name}: keine Projektdatei des T5-Satzes (nie Kern-, OS-, Schrift- oder Audiodateien)")
            continue
        if datei.name == "23_glyphen.BIN":
            try:
                glyphen.lesen(datei.read_bytes())
            except ValueError as e:
                p.f(str(e))
            if datei.stat().st_size > SEKTOR:
                p.f(f"{datei.name}: {datei.stat().st_size} Byte, vor Datei 24 ist nur ein Block frei")
            if 23 in bloecke:
                p.f(f"{datei.name}: Block 23 gehört schon {bloecke[23]}")
            bloecke[23] = datei.name
        if not m.group(2):
            continue
        nr = int(m.group(2))
        if m.group(3) == "bmp":
            if nr in bmp:
                p.f(f"{datei.name}: Bild-ID {nr} doppelt")
            g = bmp_lesen(datei, p)
            if g:
                bmp[nr] = g
            continue
        eintraege = ico_lesen(datei, p)
        ico[nr] = eintraege
        n_bl = -(-datei.stat().st_size // SEKTOR)
        for bl in range(nr, nr + n_bl):
            if bl in T5_GESCHUETZT:
                p.f(f"{datei.name}: Block {bl} ist geschützt (0–22: Schriften, 12/13/14–17/22)")
            if bl >= T5_AUDIO_AB:
                p.f(f"{datei.name}: Block {bl} liegt im Audio-Bereich (ab {T5_AUDIO_AB})")
            if bl in bloecke:
                p.f(f"{datei.name}: Block {bl} gehört schon {bloecke[bl]}")
            bloecke[bl] = datei.name
        for i, (w, h, _) in eintraege.items():
            if w > 255 or h > 255:
                p.f(f"{datei.name}: Icon {i} ist {w}×{h}")
    groessen = set(bmp.values())
    if len(groessen) != 1 or not groessen <= T5_BMP:
        p.f(f"BMP-Größen {sorted(groessen)}, erwartet alle 320×480 oder alle 480×320")
    gedreht = groessen == {(480, 320)}
    if sorted(bmp) != list(range(len(bmp))):
        p.f("Bild-IDs der BMP nicht lückenlos ab 0")
    breite, hoehe = 320, 480        # Bedienoberfläche immer hochkant; gedreht: Bilder und Icons um 90° gedreht

    seiten = show_lesen(dset / "14ShowFile.bin", p, laenge=8)
    c22 = config22_lesen(dset / "22_Config.bin", p)

    def icon_groesse(lib: int, i: int):
        if lib not in ico:
            return f"Icon-Datei {lib}_*.ICO fehlt"
        if i not in ico[lib]:
            return f"Icon {i} fehlt in {lib}_*.ICO"
        w, h, _ = ico[lib][i]
        return (h, w) if gedreht else (w, h)
    if any(sid > 255 for sid in seiten):
        p.f("14ShowFile.bin: Seite über 255")
    art = None
    eigen: dict = {}
    if yaml_pfad:
        y = yaml_lesen(yaml_pfad)
        art, eigen = y.get("art") or "esp", y.get("eigen") or {}
    # Die Zahlen des ESP-Satzes liegen je Wert an einem anderen Platz; ohne --yaml ist nicht zu sehen, welcher Satz es ist
    # T5: VP 0082 (Helligkeit, von der Maschine beschrieben) darf als Feld und Taste im Satz stehen (Menü › Helligkeit)
    vps = _anzeige_pruefen(seiten, icon_groesse, len(bmp), breite, hoehe, c22, p, vereinigen=True,
                           system_vps=T5_SYSTEM_VPS, darueber=T5_DARUEBER, verschoben=art != "rocket_direkt",
                           abdeckung=T5_ABDECKUNG if art == "rocket_direkt" else None,
                           esp=_esp_vps(eigen), ketten=frozenset(_ketten_vps(eigen)),
                           wechsel=frozenset(eigen.get("wechsel") or []),
                           zeichen=(dset / "23_glyphen.BIN").exists(),
                           zeichen_worte={g["vp"]: g["worte"] for g in eigen.get("grafiken") or []})
    if eigen.get("grafiken"):
        ziele = {z for t in touch_lesen(dset / "13TouchFile.bin", Pruefung(), direkt=True, schritt=True)
                 for z in (t["folgeseite"], t["code"] if t["vp"] == 0x1001 else None)}
        for sid in sorted(ziele & set(glyphen.QUELLSEITEN), key=str):
            p.f(f"13TouchFile.bin: eine Taste führt auf Seite {sid}, die trägt nur Bilder zum Kopieren")
    for sid, els in seiten.items():
        if len(els) > T5_ELEMENTE_MAX:
            p.f(f"14ShowFile.bin: Seite {sid} hat {len(els)} Elemente, höchstens {T5_ELEMENTE_MAX}")
    roh = (dset / "13TouchFile.bin").read_bytes()
    tasten = touch_lesen(dset / "13TouchFile.bin", p, direkt=True, schritt=True)
    # eigen › tipp_min: eine Seite, deren Zeilen niedriger sind („Kleines Display“ mit acht Zeilen)
    tipp_min = (eigen.get("tipp_min") or {}) if art == "rocket_direkt" else {}
    for i, t in enumerate(tasten):
        if roh[32 * i] != 0 or t["seite"] > 255 or (t["folgeseite"] or 0) > 255:
            p.f(f"13TouchFile.bin: Eintrag {i}: Seite über 255 (der T5 liest die Seite im unteren Byte)")
        x0, y0, x1, y1 = t["rechteck"]
        mindestens = tipp_min.get(t["seite"], T5_TIPP_MIN)
        if min(x1 - x0, y1 - y0) + 1 < mindestens:
            p.f(f"13TouchFile.bin: Taste auf Seite {t['seite']} VP {t['vp']:#06x} = {t['code']} ist nur "
                f"{x1 - x0 + 1}×{y1 - y0 + 1} px groß, mindestens {mindestens}")
    _tasten_pruefen(tasten, len(bmp), breite, hoehe, vps, True, p)
    if art == "rocket_direkt":
        _gegen_rocket_t5(yaml_pfad, vps, tasten, len(bmp), p)
        nur_icons = {s: [e for e in els if e["typ"] == 0x00] for s, els in seiten.items()}     # ohne QR-Codes und Textfelder
        _quittieren_pruefen(y, nur_icons, tasten, icon_groesse, p, None if gedreht else _tinte_t5(dset, ico))
        if eigen:
            _ketten_pruefen(eigen, nur_icons, icon_groesse, p)
            _gegen_kern(y, seiten, tasten, wurzel, p)
            _sprachbilder_pruefen(dset, wurzel, p)
            if max(bloecke) > eigen["belegt"]["block"] or gesamt > eigen["belegt"]["byte"]:
                p.f(f"ICO bis Block {max(bloecke)}, {gesamt} Byte: am Gerät belegt sind Block {eigen['belegt']['block']} und "
                    f"{eigen['belegt']['byte']} Byte")
    elif art:
        _gegen_esp_t5(yaml_pfad, seiten, tasten, len(bmp), p)
        for vp, bereiche in vps.items():
            if len(bereiche) != 1:
                p.f(f"VP {vp:#06x}: Werte ohne Icon zwischen {sorted(bereiche)}")
    p.ergebnis = {"seiten": len(bmp), "elemente": sum(len(v) for v in seiten.values()), "vps": len(vps),
                  "tasten": len(tasten), "cfg": "keine (Original bleibt)",
                  "icons": {k: len(v) for k, v in ico.items()}, "gesamt": gesamt,
                  "bmp": sorted(groessen), "bloecke": f"{min(bloecke)}–{max(bloecke)}" if bloecke else "-"}
    return p


T5_TEXT_ABSTAND = 12        # Fehlerseiten der eigenen Software: Text zu Warnzeichen, Knopf und Bildrand
T5_OHNE_TASTE = {"verbinden", "shot", "fehler", "keine_daten"}   # diese Seiten verlässt N selbst (n_dwin.c › seite_waehlen)


def _gegen_esp_t5(pfad: Path, seiten: dict, tasten: list, n_seiten: int, p: Pruefung):
    """ESP-Satz auf dem T5 gegen protokoll/dwin.yaml mit dem Block t5: Seiten 0 … seiten_bis; je Seite jedes Aussehens
    genau die VPs, die dort einen Ort haben (zahlen: nur <feld>_b), und genau die Tasten mit Code und Rechteck, alle in
    vp.taste, ohne Folgeseite und ohne Verstellen im Display (der ESP rechnet). Freie Seiten sind leer. Jede Seite, die N nicht selbst
    verlässt, hat eine Taste. Eigene Lesart der YAML, kein Code aus dem Bau."""
    y = yaml_lesen(pfad)
    t5 = y["t5"]
    if n_seiten != t5["seiten_bis"] + 1:
        p.f(f"{n_seiten} Seitenbilder, erwartet {t5['seiten_bis'] + 1} (0 … t5 › seiten_bis)")
    vp_von, vp = {}, y["vp"]["felder_ab"]
    for f in y["felder"] + t5["felder"]:
        vp_von[f["name"]] = range(vp, vp + f["stellen"])
        vp += f["stellen"]
    namen = {s["id"]: s["name"] for s in y["seiten"] + t5["seiten"]}
    codes = {t["name"]: t["code"] for t in y["tasten"] + t5["tasten"] if "code" in t}
    soll_vps: dict[int, set] = {}
    soll_tasten = set()
    for k, satz in y["aussehen"]["saetze"].items():
        if not satz.get("da"):
            continue
        von_a = {f["name"]: f["orte"] for f in y["felder"] + t5["felder"]}
        if k == "A":
            orte, neu, rechtecke = dict(von_a), t5, {}
        else:
            block = y[satz["block"]]
            neu = t5[satz["block"]]
            orte = {n: von_a[n] if o == "wie_a" else o for n, o in block["orte"].items()}
            rechtecke = {**(block.get("tasten") or {}), **neu.get("tasten", {})}
        for n, o in neu["orte"].items():
            if n.endswith("_dazu"):
                orte[n[:-5]] = orte[n[:-5]] + o
            else:
                orte[n] = o
        for n, o in neu["zahlen"].items():
            orte[f"{n}_a"], orte[f"{n}_b"] = [], o
        for n, liste in orte.items():
            for s in [s for o in liste for s in o["seiten"]]:
                soll_vps.setdefault(satz["versatz"] + s, set()).update(vp_von[n])
        basis = {t["name"]: dict(t) for t in y["tasten"]}
        for t in t5["tasten"]:
            basis[t["name"]] = {**basis.get(t["name"], {}), **t}
        for n, t in basis.items():
            code = codes[t.get("wie", n)]
            for s in t["seiten"]:
                soll_tasten.add((satz["versatz"] + s, code, tuple(rechtecke.get(n, t["rechteck"]))))
        for s, name in namen.items():
            if name not in T5_OHNE_TASTE and not any(t["seite"] == satz["versatz"] + s for t in tasten):
                p.f(f"Seite {satz['versatz'] + s} ({k} {name}): keine Taste, von dort kommt man nicht zurück")
    for s, els in seiten.items():
        if len(els) > T5_ELEMENTE_ESP:
            p.f(f"Seite {s}: {len(els)} Elemente, der ESP-Satz hat höchstens {T5_ELEMENTE_ESP}")
    ist_vps = {s: {e["vp"] for e in els} for s, els in seiten.items() if els}
    for s in sorted(set(soll_vps) | set(ist_vps)):
        ab = soll_vps.get(s, set()) ^ ist_vps.get(s, set())
        if ab:
            p.f(f"Seite {s}: VPs weichen von dwin.yaml › t5 ab: {sorted(map(hex, ab))}")
    ist_tasten = {(t["seite"], t["code"], tuple(t["rechteck"])) for t in tasten}
    if soll_tasten != ist_tasten:
        p.f(f"Tasten weichen von dwin.yaml › t5 ab: {sorted(soll_tasten ^ ist_tasten)}")
    if any(t["vp"] != y["vp"]["taste"] or t["folgeseite"] is not None or "grenzen" in t for t in tasten):
        p.f("Tasten: nur Tastencodes in vp.taste, ohne Folgeseite und ohne Verstellen im Display")


def _gegen_rocket_t5(pfad: Path, vps: dict, tasten: list, n_seiten: int, p: Pruefung):
    """Wie _gegen_rocket, aber ohne CFG, mit t5 › einfach (dort nur der Pfeil zurück mit seinem Code, keine anderen
    Tasten und keine Felder; seit Phase 2 leer) und dem Aussehen aus t5 › galerie (auf seinen Seiten nur seine Tasten
    und Felder, gedeutet ergänzt, Tasten in VP 1101–1109 nur nach einstellung_tasten). Eigene Lesart der YAML, kein
    Code aus dem Bau."""
    y = yaml_lesen(pfad)
    einfach = {s: e for e in y["t5"]["einfach"] for s in e["seiten"]}
    galerie = y["t5"].get("galerie") or {"seiten": [], "tasten": [], "felder": []}
    g_seiten = {s["id"] for s in galerie["seiten"]}
    auffang = [i for i in range(y["seiten_bis"] + 1) if i not in {s["id"] for s in y["seiten"]} | g_seiten]
    weg = set(einfach) | g_seiten
    if n_seiten != y["seiten_bis"] + 1:
        p.f(f"{n_seiten} Seitenbilder, erwartet {y['seiten_bis'] + 1} (0 … seiten_bis)")
    erwartet = {(s, y["vp"]["taste"], e["zurueck"], None) for s, e in einfach.items()}
    ohne = (y.get("eigen") or {}).get("ohne_tasten") or []       # Tasten, die der Satz der eigenen Software ersetzt
    for t in y["tasten"] + galerie["tasten"]:
        if t in galerie["tasten"] and t["name"] in ohne:
            continue
        for s in (auffang if t["seiten"] == "auffang" else t["seiten"]):
            if s in einfach or (s in g_seiten and t not in galerie["tasten"]):
                continue
            if "seite" in t:
                erwartet.add((s, y["vp"]["seite"], t["seite"], t.get("folge", t["seite"])))
            elif "schritt" in t:
                erwartet.add((s, t["vp"], t["schritt"], tuple(t["grenzen"])))
            else:
                erwartet.add((s, t.get("vp", y["vp"]["taste"]), t["code"], None))
    datei = {(t["seite"], t["vp"], t["code"], t.get("grenzen", t["folgeseite"])) for t in tasten}
    if erwartet != datei:
        p.f(f"Tasten weichen von dwin_rocket.yaml (mit t5 › einfach und galerie) ab: {sorted(erwartet ^ datei, key=str)}")
    erlaubt = galerie.get("einstellung_tasten") or {}
    for t in tasten:
        if 0x1101 <= t["vp"] <= 0x1109 and t["seite"] not in erlaubt.get(t["vp"], []):
            p.f(f"Taste auf Seite {t['seite']} schreibt VP {t['vp']:#06x} (liest die Maschine nach Taste 12 zurück)")
    mit_ort = {f["vp"] for f in y["felder"] for o in f["orte"]
               if o["seiten"] == "auffang" or any(s not in weg for s in o["seiten"])}
    mit_ort |= {f["vp"] for f in galerie["felder"] if f["orte"]}    # ohne Ort: nur der Anfangswert in 22_Config
    gedeutet = {**y["gedeutet"], **(galerie.get("gedeutet") or {})}
    esp = y.get("eigen") or {}
    mit_ort |= {q["vp"] for q in (esp.get("qr_variablen") or []) + (esp.get("grafiken") or [])}
    zeigen = {vp for vp, g in gedeutet.items() if g["anzeigen"] and vp in mit_ort} | _ketten_vps(esp)
    if set(vps) != zeigen:
        p.f(f"Angezeigte VPs weichen ab: fehlen {sorted(map(hex, zeigen - set(vps)))}, "
            f"zu viel {sorted(map(hex, set(vps) - zeigen))}")
    von, bis = y["reserviert"]["esp_extras"]
    if any(von <= vp <= bis and vp not in _esp_vps(esp) for vp in vps) or any(von <= t["vp"] <= bis for t in tasten):
        p.f(f"VP im freien ESP-Bereich {von:#06x}–{bis:#06x}")
    _eigene_pruefen(y, galerie, vps, tasten, p)


def _eigene_pruefen(y: dict, galerie: dict, vps: dict, tasten: list, p: Pruefung):
    """Eigene Werte des Displays (Shot-Ziel): Verstell-Tasten nur dort, kein Tastencode dorthin, ein Feld zeigt genau die
    Werte, die die Tasten erreichen, und „von“ bleibt an jeder Grenze unter „bis“."""
    von, bis = y["reserviert"].get("display_eigen") or (0, -1)
    grenzen: dict[int, set] = {}
    for t in tasten:
        eigen = von <= t["vp"] <= bis
        if "grenzen" in t:
            grenzen.setdefault(t["vp"], set()).add(t["grenzen"])
        if eigen != ("grenzen" in t):
            p.f(f"Taste auf Seite {t['seite']}: VP {t['vp']:#06x} "
                + ("gehört dem Display, wird aber nicht schrittweise verstellt" if eigen else "gehört nicht dem Display"))
    for vp, g in grenzen.items():
        if len(g) != 1:
            p.f(f"VP {vp:#06x}: Tasten mit verschiedenen Grenzen {sorted(g)}")
        lo, hi = min(g)
        gezeigt = {v - 0x10000 if v > 0x7FFF else v for a, b in vps.get(vp, ()) for v in range(a, b + 1)}
        if gezeigt != set(range(lo, hi + 1)):
            p.f(f"VP {vp:#06x}: Tasten verstellen {lo}…{hi}, angezeigt wird "
                f"{min(gezeigt, default='-')}…{max(gezeigt, default='-')}")
    ziel = galerie.get("ziel")
    if ziel:
        try:
            hoch = ziel["von"]["standard"] + max(b for _, b in grenzen[ziel["von"]["vp"]])
            tief = ziel["bis"]["standard"] + min(a for a, _ in grenzen[ziel["bis"]["vp"]])
        except KeyError as e:
            p.f(f"Shot-Ziel: keine Verstell-Taste für VP {e}")
            return
        if hoch >= tief:
            p.f(f"Shot-Ziel: von reicht bis {hoch} s, bis beginnt bei {tief} s, sie können sich kreuzen")


def _sprachbilder_pruefen(dset: Path, wurzel: Path, p: Pruefung):
    """Der ESP trägt die Seiten mit festem Text in fünf Sprachen (protokoll/erzeugt/seitenbilder.bin, Aufbau in n_seitenbild.h). Er schreibt
    sie nur in einen Satz mit derselben Kennung und hält das deutsche Bild für das, was der Satz mitbringt. Beides muss also stimmen"""
    datei = wurzel / "protokoll/erzeugt/seitenbilder.bin"
    if not datei.is_file():                              # nachgestellter Baum in den Tests: ohne diese Datei
        datei = WURZEL / "protokoll/erzeugt/seitenbilder.bin"
    d = datei.read_bytes() if datei.is_file() else b""
    if d[:4] != b"RSB1" or len(d) < 20 or struct.unpack_from("<II", d, 4) != (len(d), zlib.crc32(d[12:])):
        p.f(f"{datei.name} fehlt oder ist beschädigt: Der ESP kann die Seiten mit festem Text nicht übersetzen")
        return
    kennung, seiten, sprachen, kopf = struct.unpack_from("<IBBH", d, 12)
    satz = (dset / "22_Config.bin").read_bytes()[0x317E * 2:0x317E * 2 + 4]
    if int.from_bytes(satz, "big") != kennung:
        p.f(f"Kennung im Satz {satz.hex()}, in {datei.name} {kennung:08x}: Der ESP würde die Seiten nicht übersetzen")
    if sprachen != 5:
        p.f(f"{datei.name}: {sprachen} Sprachen statt 5")
        return
    sys.path.insert(0, str(WURZEL / "werkzeuge/display_update"))
    from display_update import jpeg                      # dasselbe JPEG, das auch das Update ins Display schreibt
    for i in range(seiten):
        e = struct.unpack_from("<BBH16I", d, 20 + kopf + 68 * i)
        bmp = [f for f in dset.glob("*.bmp") if int(f.name.split("_")[0]) == e[0]]
        deutsch = jpeg(bmp[0].read_bytes()) if bmp else b""
        if (len(deutsch), zlib.crc32(deutsch)) != (e[9 + 2], e[14 + 2]):
            p.f(f"Seite {e[0]}: das deutsche Bild in {datei.name} ist nicht das im Satz")


def _tinte_t5(dset: Path, ico: dict):
    """tinte(seite, el_oder_rechteck) → Rechteck der wirklich sichtbaren Pixel (oder None): was vom Grund der Seite (Ecke
    oben links) um mehr als 40 Stufen abweicht. Bei einem Element über alle Icons seines Wertebereichs, sonst im Rechteck
    des Seitenbilds. Der leere Rand einer Kachel und die Zelle eines Zeichens sind nicht zu sehen."""
    daten: dict[int, bytes] = {}
    bilder: dict[int, Image.Image] = {}

    def seitenbild(sid: int) -> Image.Image:
        if sid not in bilder:
            datei = next(f for f in dset.iterdir() if (m := T5_NAMEN.match(f.name)) and m.group(3) == "bmp"
                         and int(m.group(2)) == sid)
            bilder[sid] = Image.open(datei).convert("RGB")
        return bilder[sid]

    def rahmen(bild: Image.Image, grund: tuple, x: int, y: int):
        r, g, b = ImageChops.difference(bild, Image.new("RGB", bild.size, grund)).split()
        box = ImageChops.lighter(ImageChops.lighter(r, g), b).point(lambda v: 255 if v > 40 else 0).getbbox()
        return box and (x + box[0], y + box[1], x + box[2] - 1, y + box[3] - 1)

    def tinte(sid: int, was):
        grund = seitenbild(sid).getpixel((0, 0))
        if isinstance(was, tuple):
            x0, y0, x1, y1 = was
            return rahmen(seitenbild(sid).crop((x0, y0, x1 + 1, y1 + 1)), grund, x0, y0)
        lib = was["lib"]
        if lib not in daten:
            datei = next(f for f in dset.iterdir() if (m := T5_NAMEN.match(f.name)) and m.group(3) != "bmp"
                         and m.group(2) and int(m.group(2)) == lib)
            daten[lib] = datei.read_bytes()
        boxen = [b for i in range(was["icon_min"], was["icon_max"] + 1)
                 if (b := rahmen(ico_bild(daten[lib], ico[lib][i]), grund, was["x"], was["y"]))]
        return boxen and (min(b[0] for b in boxen), min(b[1] for b in boxen), max(b[2] for b in boxen), max(b[3] for b in boxen)) or None
    return tinte


def _quittieren_pruefen(y: dict, seiten: dict, tasten: list, icon_groesse, p: Pruefung, tinte=None):
    """Satz für die eigene Software (dwin_rocket_eigen.yaml › eigen): Die OK-Taste mit dem Code quittieren liegt genau
    einmal auf jeder Fehlerseite (Füllzeit, Einrichtung offen, Seiten mit Meldung, Auffangseiten) und sonst nirgends, ihre Tippfläche ist die
    der OK-Taste auf Seite 24. Jede Fehlerseite hat außerdem den Pfeil zurück. Texte und Zahlen liegen im Abstand zum
    Warnzeichen, zum Knopf und zum Rand; im Knopf steht dasselbe Wort an derselben Stelle wie auf Seite 24. Ohne eigen
    prüft das hier nichts (dort gleicht _gegen_rocket_t5 die Tasten ab)."""
    g = y["t5"].get("galerie") or {"seiten": []}
    if "eigen" not in y:
        return
    code, taste_vp = y["eigen"]["quittieren"], y["vp"]["taste"]
    belegt = {s["id"] for s in y["seiten"]} | {s["id"] for s in g["seiten"]}
    fehlerseiten = ({y["eigen"]["fuellzeit"], *y["eigen"]["einrichtung"]} | {s["id"] for s in g["seiten"] if "meldung" in s}
                    | {i for i in range(y["seiten_bis"] + 1) if i not in belegt})
    vorbild = [t["rechteck"] for t in tasten if t["seite"] == 24 and (t["vp"], t["code"]) == (taste_vp, 27)]
    frage = y["eigen"].get("frage")
    if frage:                                            # Frage statt OK: Ja (quittieren) rechts, Nein links, kein Pfeil
        sid = frage["seite"]
        t = sorted(((t["vp"], t["code"], t["rechteck"]) for t in tasten if t["seite"] == sid), key=lambda t: t[2][0])
        if [(vp, c) for vp, c, _ in t] != [(taste_vp, frage["nein"]), (taste_vp, code)]:
            p.f(f"Seite {sid}: Frage braucht genau Nein (Code {frage['nein']}) links und Ja (Code {code}) rechts, ist {t}")
        elif len({(r[2] - r[0], r[3] - r[1], r[1]) for _, _, r in t}) != 1:
            p.f(f"Seite {sid}: Ja und Nein nicht gleich groß auf gleicher Höhe {t}")
        fehlerseiten.discard(sid)
    for sid in range(y["seiten_bis"] + 1):
        if frage and sid == frage["seite"]:
            continue
        ok = [t["rechteck"] for t in tasten if t["seite"] == sid and (t["vp"], t["code"]) == (taste_vp, code)]
        if ok != (vorbild if sid in fehlerseiten else []):
            p.f(f"Seite {sid}: OK-Taste (Code {code}) {ok}, erwartet {vorbild if sid in fehlerseiten else 'keine'}")
        if sid in fehlerseiten and not any(t["seite"] == sid and t["vp"] == y["vp"]["seite"] and t["rechteck"][:2] == (0, 0)
                                           for t in tasten):
            p.f(f"Seite {sid}: Pfeil zurück ohne Taste")
    elemente = g["auffang"]["elemente"]
    kx, ky, kw, kh = next(e["rect"] for e in elemente if e.get("f") == "kaffee")
    warn = next(e for e in elemente if e.get("symbol") == "warn")
    knopf, zeichen = (kx, ky, kx + kw - 1, ky + kh - 1), (warn["x"], warn["y"], warn["x"] + warn["g"] - 1, warn["y"] + warn["g"] - 1)

    def flaeche(el: dict) -> tuple:
        w, h = icon_groesse(el["lib"], el["icon_min"])
        return el["x"], el["y"], el["x"] + w - 1, el["y"] + h - 1

    def im_knopf(sid: int) -> list:
        return sorted((el["x"], el["y"], el["lib"], el["icon_min"], el["v_max"]) for el in seiten.get(sid, [])
                      if (f := flaeche(el))[0] >= knopf[0] and f[1] >= knopf[1] and f[2] <= knopf[2] and f[3] <= knopf[3])
    if any(isinstance(icon_groesse(el["lib"], el["icon_min"]), str) for els in seiten.values() for el in els):
        return                                      # Icon fehlt, schon gemeldet
    for sid in sorted(fehlerseiten):
        zweiter = sid in y["eigen"]["einrichtung"]           # darunter liegt die zweite Taste, ohne Warnzeichen
        if not im_knopf(sid) or im_knopf(sid) != im_knopf(24):
            p.f(f"Seite {sid}: Beschriftung der OK-Taste weicht von Seite 24 ab")
        innen = {k[:2] for k in im_knopf(sid)}
        for el in seiten.get(sid, []):
            f = flaeche(el)
            if (el["x"], el["y"]) in innen:
                continue
            for name, b in (("Knopf", knopf), ("Warnzeichen", zeichen))[:1 if zweiter else 2]:
                t = f
                if name == "Warnzeichen" and tinte:             # Zeichen gegen Schrift: was man sieht, nicht die Zellen
                    t, b = tinte(sid, el), tinte(sid, b)
                if t and b and _ueberlappen(t, (b[0], b[1] - T5_TEXT_ABSTAND, b[2], b[3] + T5_TEXT_ABSTAND)):
                    p.f(f"Seite {sid}: Text {t} liegt näher als {T5_TEXT_ABSTAND} px am {name} {b}")
            if f[0] < T5_TEXT_ABSTAND or f[2] > 319 - T5_TEXT_ABSTAND:
                p.f(f"Seite {sid}: Text {f} liegt näher als {T5_TEXT_ABSTAND} px am Bildrand")


# ---------------------------------------------------------------- Satz der eigenen Software gegen Kern und ESP

def _esp_vps(eigen: dict) -> frozenset:
    """eigen › esp_vps: Bereiche [von, bis] der VPs, die der ESP schreibt."""
    return frozenset(vp for von, bis in eigen.get("esp_vps") or [] for vp in range(von, bis + 1))


def _ketten_texte(k: dict) -> list[str]:
    """Alle Texte einer Zahl mit Punkten, die sich in der Lage der Zeichen unterscheiden, je einmal mit 0 und mit 9."""
    if "muster" in k:
        return [k["muster"].replace("0", z) for z in "09"]
    return [".".join(z * n for n in teile) for teile in itertools.product(range(1, k["stellen"] + 1), repeat=k["teile"])
            for z in "09"]


def _ketten_werte(k: dict, text: str) -> dict[int, int]:
    """VP → Wert, wie n_anzeige.h › NANZ_K_RECHTS bzw. NANZ_K_LINKS es beschreibt. Eigene Lesart, kein Code aus dem Bau."""
    c = "?0123456789.:".index
    if "muster" in k:
        return {k["vp"] + i: c(z) for i, z in enumerate(text.replace(" ", ""))}
    erg, punkte = {}, 0
    for i, z in enumerate(text[::-1]):
        erg[k["vp"] + i] = c(z) + 16 * punkte
        punkte += z == "."
    return erg


def _ketten_vps(eigen: dict) -> set:
    return {vp for k in eigen.get("ketten") or [] for t in _ketten_texte(k) for vp in _ketten_werte(k, t)}


def _ketten_pruefen(eigen: dict, seiten: dict, icon_groesse, p: Pruefung):
    """Jede mögliche Länge der Zahlen mit Punkten: Für jedes Zeichen zeichnet genau ein Element, die Zeichen stoßen
    lückenlos aneinander (muster: Leerzeichen = Lücke), das letzte endet an rechts, dasselbe Zeichen ist überall dasselbe
    Icon."""
    icons: dict[str, set] = {}
    for k in eigen["ketten"]:
        for text in _ketten_texte(k):
            werte = _ketten_werte(k, text)
            if max(werte) >= k["vp"] + k["worte"]:
                p.f(f"Kette {k['name']}: „{text}“ braucht mehr als {k['worte']} Worte")
            zeichen = text.replace(" ", "") if "muster" in k else text[::-1]
            kaesten = []
            for (vp, wert), z in zip(sorted(werte.items()), zeichen):
                els = [el for el in seiten.get(k["seite"], []) if el["vp"] == vp and el["v_min"] <= wert <= el["v_max"]]
                if len(els) != 1:
                    p.f(f"Kette {k['name']}: „{text}“, Zeichen „{z}“ an VP {vp:#06x} = {wert}: {len(els)} Elemente statt einem")
                    return
                el = els[0]
                icon = (el["lib"], el["icon_min"] + wert - el["v_min"])
                groesse = icon_groesse(*icon)
                if isinstance(groesse, str):
                    return                              # Icon fehlt, schon gemeldet
                icons.setdefault((str(k.get("zeichen")), z), set()).add(icon)
                kaesten.append((el["x"], el["x"] + groesse[0], el["y"], groesse[1]))
            kaesten.sort()
            luecken = [b[0] - a[1] for a, b in zip(kaesten, kaesten[1:])]
            soll = [0] * len(luecken)
            if " " in text:
                soll[text.index(" ") - 1] = (k.get("zeichen") or eigen["zeichen"])["luecke"]
            if luecken != soll or kaesten[-1][1] != k["rechts"] or len({x[2:] for x in kaesten}) != 1:
                p.f(f"Kette {k['name']}: „{text}“ steht nicht lückenlos bis x {k['rechts']}: {kaesten}")
                return
    if any(len(v) != 1 for v in icons.values()) or len({min(v) for v in icons.values()}) != len(icons):
        p.f(f"Ketten: ein Zeichen hat verschiedene Icons oder zwei Zeichen dasselbe: {icons}")


def _c_lesen(pfad: Path) -> str:
    """C-Quelle ohne Kommentare."""
    return re.sub(r"//[^\n]*|/\*.*?\*/", " ", pfad.read_text(encoding="utf-8"), flags=re.S)


def _c_regel(quelle: str, name: str):
    """Einzeilige Regel `static inline bool name(…) { return …; }` aus rr_protokoll.h als Python-Funktion."""
    m = re.search(rf"bool {name}\(([^)]*)\)\s*\{{\s*return (.*?);\s*\}}", quelle, re.S)
    if not m:
        raise ValueError(f"rr_protokoll.h: {name} nicht gefunden")
    namen = [a.split()[-1] for a in m.group(1).split(",")]
    ausdruck = m.group(2).replace("&&", " and ").replace("||", " or ")
    if not re.fullmatch(r"[\w\s()<>=+-]*", ausdruck):
        raise ValueError(f"rr_protokoll.h: {name} ist nicht lesbar: {ausdruck}")
    werte = {k: int(v, 0) for k, v in re.findall(r"#define (\w+) (0x[0-9A-Fa-f]+|\d+)\b", quelle)}
    code = compile(" ".join(ausdruck.split()), name, "eval")
    return lambda *a: bool(eval(code, {"__builtins__": {}}, {**werte, **dict(zip(namen, a))}))   # noqa: S307


def kern_lesen(wurzel: Path) -> dict:
    """Was der Kern des Mainboards mit dem Display tut, aus or_anzeige.c, den übrigen Quellen des Kerns und rr_protokoll.h:
    seiten (S_*), tasten, die er selbst verarbeitet, vps, die er schreibt ({VP: Aufträge A_*}), fehler (Nummern, die er
    meldet), dazu die Regeln und Seiten des Protokolls."""
    proto = _c_lesen(wurzel / "firmware/gemeinsam/rr_protokoll.h")
    kern = wurzel / "firmware/original/kern"
    c = _c_lesen(kern / "or_anzeige.c")
    tasten = {int(n) for n in re.findall(r"\bcase (\d+):|\bt == (\d+)\b", c) for n in n if n}
    namen = dict(re.findall(r"#define (RR_TASTE_\w+) (\d+)", proto))
    tasten |= {int(namen[n]) for n in re.findall(r"\bcase (RR_TASTE_\w+):", c)}
    for a, b in re.findall(r"\bt >= (\d+) && t <= (\d+)", c):
        tasten |= set(range(int(a), int(b) + 1))

    def worte(text: str, ab: int = 0) -> int:
        """a16 im Text, mit den Hilfsfunktionen darin; ein a16 hinter else zählt nicht (if und else schreiben eines).
        Ein a16 hinter `if (seite != S_X …)` schreibt auf Seite X nicht laufend: Das Wort landet in `ausser`."""
        text = re.sub(r"else a16\(", "(", text)
        text = re.sub(r"if \((?:laeuft != A_\w+ \|\| )?seite != S_(\w+) \|\|[^;]*?\) a16\(", r"S_AUSSER_\1() a16(", text)
        n = 0
        for lauf, name in re.findall(r"(?:for \(\w+ = 0; \w+ < (\d+); \w+\+\+\) )?\b(\w+)\(", text):
            if name == "a16":
                n += int(lauf or 1)
            elif name.startswith("S_AUSSER_"):
                ausser[ab + n] = name[len("S_AUSSER_"):]
            elif name not in ("bauen", "rahmen") and (m := re.search(rf"static void {name}\([^)]*\)[^{{;]*\{{(.*?)\n\}}", c, re.S)):
                n += int(lauf or 1) * worte(m.group(1), ab + n)
        return n
    vps: dict[int, set] = {}
    vp_ausser: dict[int, str] = {}
    c = re.sub(r"rahmen\(0x82, (VP_\w+)\)", lambda m: f"rahmen(0x82, {re.search(rf'#define {m[1]} (0x[0-9A-Fa-f]+)', c)[1]})", c)
    for m in re.finditer(r"rahmen\(0x82, (0x[0-9A-Fa-f]+)\);(.*?)(?=\} else|abschicken\()", c, re.S):
        auftrag = re.findall(r"a == (A_\w+)\) \{|else (\{)", c[:m.start()])[-1][0] or "sonst"
        ausser: dict[int, str] = {}
        n = worte(m.group(2))
        vp_ausser |= {int(m.group(1), 0) + i: s for i, s in ausser.items()}
        if not n:
            raise ValueError(f"or_anzeige.c: keine Worte für VP {m.group(1)} gefunden")
        for i in range(n):
            vps.setdefault(int(m.group(1), 0) + i, set()).add(auftrag)
    nummern = {k: int(v) for k, v in re.findall(r"\b(RR_F_\w+) = (\d+)", proto)}
    alles = " ".join(_c_lesen(f) for f in sorted(kern.glob("*.c")))
    fehler = set()
    for name, plus in re.findall(r"\b(RR_F_\w+)(\s*\+\s*\w+)?", alles):
        if name != "RR_F_ANZAHL":
            fehler |= {nummern[name], nummern[name] + bool(plus)}       # + i: Kaffee und Dampf
    seiten = {k: int(v) for k, v in re.findall(r"#define (S_\w+) (\d+)", c)}
    fest = {k: int(v) for k, v in re.findall(r"#define (RR_SEITE_\w+) (\d+)", proto)}
    if not (tasten and vps and fehler and seiten and len(fest) >= 2):
        raise ValueError("or_anzeige.c oder rr_protokoll.h: Seiten, Tasten, VPs oder Fehler nicht gefunden")
    return {"seiten": seiten, "tasten": tasten, "vps": vps, "vp_ausser": {v: seiten["S_" + s] for v, s in vp_ausser.items()}, "fehler": fehler, "fest": fest, "nummern": nummern,
            "vp_esp": _c_regel(proto, "rr_anz_vp_erlaubt"), "taste_esp": _c_regel(proto, "rr_anz_taste_esp"),
            "seite_esp": _c_regel(proto, "rr_anz_seite_esp")}


def esp_felder_lesen(wurzel: Path) -> dict | None:
    """Felder des ESP aus n_anzeige.h (NANZ_FELDER): {erste VP: (Worte, Seiten)}, None ohne diese Datei."""
    pfad = wurzel / "firmware/n/components/n_kern/include/n_anzeige.h"
    if not pfad.is_file():
        return None
    felder = {}
    shots = pfad.with_name("n_shots.h")           # NSH_FELDER: die Seiten von „Shots“ und das Shot-Ziel
    for quelle in [pfad, *([shots] if shots.is_file() else [])]:
        for vp, worte, seiten in re.findall(r"X\(\w+,\s*(0x[0-9A-Fa-f]+),\s*(\d+),[^\"]*\"([^\"]*)\"\)", _c_lesen(quelle)):
            liste = set()
            for teil in seiten.split(","):
                a, _, b = teil.strip().partition("–")
                liste |= set(range(int(a), int(b or a) + 1))
            felder[int(vp, 0)] = (int(worte), liste)
    return felder


def _gegen_kern(y: dict, seiten: dict, tasten: list, wurzel: Path, p: Pruefung):
    """Satz der eigenen Software gegen den Kern des Mainboards (or_anzeige.c), das Protokoll und die Felder des ESP:
      - jede gezeigte VP schreibt der Kern, der ESP darf sie schreiben, oder sie gehört dem Display
      - jeden Tastencode verarbeitet der Kern oder er gehört dem ESP; eine Taste in eine andere VP als 1000/1001 stört
        kein Wert, den der Kern laufend schreibt
      - jede Seite, die Kern oder ESP zeigen, ist eine eigene Seite, zu jedem Fehler des Kerns gehört genau eine; keine
        eigene Seite ist unerreichbar
      - ohne ESP und während des Updates schickt keine Taste einen Code (39, 88)"""
    try:
        k = kern_lesen(wurzel)
        esp = esp_felder_lesen(wurzel)
    except (OSError, ValueError, KeyError) as e:
        p.f(f"Kern nicht lesbar: {e!r}")
        return
    eigen, g = y["eigen"], y["t5"]["galerie"]
    da = {s["id"] for s in y["seiten"]} | {s["id"] for s in g["seiten"]}
    von, bis = y["reserviert"].get("display_eigen") or (0, -1)
    gezeigt: dict[int, set] = {}
    for sid, els in seiten.items():
        for el in els:
            gezeigt.setdefault(el["vp"], set()).add(sid)
    taste_vp, seite_vp, menue = y["vp"]["taste"], y["vp"]["seite"], k["seiten"]["S_MENUE"]
    # Seiten des Kerns, die das Display selbst aus dem Menü öffnet und dorthin zurück (99 „Rezept“). Der Kern hält 99 dabei für das
    # Menü (Code 4). Auch von dort geht es weiter, und auf denen aus esp_vorab schreibt der ESP schon, solange das Menü steht
    hin = {t["folgeseite"] for t in tasten if t["vp"] == seite_vp and t["seite"] == menue and t["folgeseite"]}
    vom_menue = {s for s in hin - set(eigen.get("esp_selbst") or [])
                 if any(t["vp"] == seite_vp and t["seite"] == s and t["code"] == menue for t in tasten)}
    vorab = vom_menue & set(eigen.get("esp_vorab") or [])
    for vp, wo in sorted(gezeigt.items()):
        if vp not in k["vps"] and not k["vp_esp"](vp, 1) and not von <= vp <= bis:
            p.f(f"Seite {min(wo)}: VP {vp:#06x} schreibt weder der Kern noch der ESP")
        if k["vp_esp"](vp, 1):
            fremd = sorted(s for s in wo if not k["seite_esp"](s))
            fremd = [s for s in fremd if s not in (eigen.get("esp_selbst") or []) and s not in vorab]
            if fremd and vp not in (eigen.get("esp_haupt") or []):
                p.f(f"VP {vp:#06x}: Feld des ESP auf den Seiten {fremd}, die er nicht zeigen darf")
    laufend = {vp for vp, a in k["vps"].items() if a - {"A_LISTE", "A_HELL"}}      # Liste nur nach dem Start, Helligkeit nur bei Standby
    for t in tasten:
        wo = f"Taste auf Seite {t['seite']}"
        if t["vp"] == taste_vp:
            if t["code"] not in k["tasten"] and not k["taste_esp"](t["code"]):
                p.f(f"{wo}: Code {t['code']} kennt weder der Kern noch der ESP")
            if t["seite"] in k["fest"].values():
                p.f(f"{wo}: Code {t['code']}, dort antwortet niemand darauf")
        elif t["vp"] == seite_vp:
            if t["code"] not in da:
                p.f(f"{wo}: Ziel {t['code']} ist keine eigene Seite")
        elif t["vp"] in laufend and k["vp_ausser"].get(t["vp"]) != t["seite"]:
            p.f(f"{wo}: VP {t['vp']:#06x} überschreibt der Kern laufend")
    erreicht = set(vom_menue)  # selbst gewechselte Seiten, deren Weg belegt ist (auch über eine solche: Menü → Anzeigen → Region)
    offen = list(eigen.get("esp_selbst") or [])   # der ESP kann sie nicht verlangen: Zeile hin und Pfeil zurück wechseln selbst
    while True:
        neu = []
        for s in offen:
            # Von wo aus: aus dem Menü, von einer Seite des ESP oder von einer schon belegten, und genau dorthin führt der Pfeil zurück
            eltern = {t["seite"] for t in tasten if t["vp"] == seite_vp and t["code"] == s
                      and (t["seite"] == menue or k["seite_esp"](t["seite"]) or t["seite"] in erreicht)}
            if any(t["vp"] == seite_vp and t["seite"] == s and t["code"] in eltern for t in tasten):
                neu.append(s)
        if not neu:
            break
        erreicht.update(neu)
        offen = [s for s in offen if s not in erreicht]
    for s in offen:
        p.f(f"Seite {s}: das Display wechselt nicht selbst aus dem Menü oder von einer Seite des ESP hin und zurück")
    if any(t["seite"] == k["fest"]["RR_SEITE_UPDATE"] for t in tasten):
        p.f(f"Seite {k['fest']['RR_SEITE_UPDATE']}: während des Updates antwortet niemand, keine Taste")
    fuell = k["nummern"]["RR_F_FUELLZEIT"]
    if (eigen["fehler_ab"], eigen["fuellzeit"], eigen["fuellzeit_nummer"]) != (k["seiten"]["S_FEHLER"], k["seiten"]["S_FUELLZEIT"], fuell):
        p.f("eigen › fehler_ab, fuellzeit oder fuellzeit_nummer weichen vom Kern ab")
    ab = k["seiten"]["S_FEHLER"]
    fehlerseiten = {k["seiten"]["S_FUELLZEIT"] if n == fuell else ab + n for n in k["fehler"]}
    pflicht = set(k["seiten"].values()) | set(k["fest"].values()) | fehlerseiten
    for s in sorted(pflicht - da):
        p.f(f"Seite {s} zeigt der Kern, im Satz ist es keine eigene Seite")
    zuviel = {s for s in da if ab < s < ab + 32} - fehlerseiten - set(k["fest"].values())
    if zuviel:
        p.f(f"Seiten {sorted(zuviel)}: diesen Fehler meldet der Kern nicht")
    ziele = {t["folgeseite"] for t in tasten} | {0}                                # 0: Start des Displays
    kern_seiten = pflicht | set(range(k["seiten"]["S_DATUM"], 18))                 # 13 bis 17: Display selbst, or_anzeige.c › Taste 25
    ziele |= {x["nach"] for x in g.get("ersetzt_selbst") or []}                    # Rockets Seitenmenü 23: entfällt, bleibt im Satz
    unerreicht = {s for s in da if s not in kern_seiten | ziele and not k["seite_esp"](s)}
    if unerreicht:
        p.f(f"Seiten {sorted(unerreicht)} zeigt niemand")
    if esp is None:
        p.h("n_anzeige.h fehlt in diesem Stand: Felder des ESP nur gegen rr_protokoll.h geprüft")
        return
    im_satz = {vp: wo for vp, wo in gezeigt.items() if vp in _esp_vps(eigen)}
    for vp, wo in im_satz.items():
        passend = [s for a, (n, s) in esp.items() if a <= vp < a + n and wo <= s]
        if passend and wo != passend[0]:        # der ESP schreibt auf mehr Seiten, als der Satz zeigt: schadet nicht
            p.h(f"VP {vp:#06x}: n_anzeige.h nennt auch Seiten {sorted(passend[0] - wo)}, dort zeigt ihn der Satz nicht")
        if not passend:
            p.f(f"VP {vp:#06x} auf Seite {sorted(wo)} passt zu keinem Feld in n_anzeige.h")
    for a, (n, s) in esp.items():
        if a in _esp_vps(eigen) and a not in im_satz:
            p.f(f"Feld {a:#06x} aus n_anzeige.h (Seite {sorted(s)}) zeigt der Satz nicht")
    for kette in eigen["ketten"]:
        if esp.get(kette["vp"]) != (kette["worte"], {kette["seite"]}):
            p.f(f"Kette {kette['name']}: {kette['worte']} Worte auf Seite {kette['seite']}, n_anzeige.h sagt {esp.get(kette['vp'])}")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="Prüft einen DWIN_SET-Ordner")
    ap.add_argument("dwin_set", type=Path)
    ap.add_argument("--yaml", type=Path)
    ap.add_argument("--chip", choices=("t5l", "t5"), default=None,
                    help="Standard: t5, sobald .bmp oder .ICO im Ordner liegen, sonst t5l")
    ap.add_argument("--wurzel", type=Path, default=WURZEL,
                    help="Checkout, aus dem Kern, rr_protokoll.h und n_anzeige.h gelesen werden (Satz der eigenen Software)")
    a = ap.parse_args(argv)
    p = pruefen(a.dwin_set, a.yaml, a.chip, a.wurzel)
    for h in p.hinweise:
        print("Hinweis:", h)
    for f in p.fehler:
        print("FEHLER:", f)
    if not p.fehler:
        e = p.ergebnis
        print(f"ok: {e['seiten']} Seiten, {e['elemente']} Anzeige-Elemente, {e['vps']} VPs, "
              f"{e['tasten']} Tasten, Icons je Datei {e['icons']}, gesamt {e['gesamt']} Byte, CFG {e['cfg']}")
    return 1 if p.fehler else 0


if __name__ == "__main__":
    sys.exit(main())
