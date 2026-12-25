"""Dateiformate des DWIN T5, gemeinsam für den Satz direkt an der Rocket (dwin_rocket_bau.py) und den
ESP-Satz (dwin_esp_t5.py): BMP je Seite, ICO mit Index und RGB565, variable Icons, Kacheln, Satz zurücklesen, Vorschau.

Belege (firmware/dwin/LIESMICH.md, „DWIN T5“): DWIN „T5UID2 Development Guide“ V2.2 (SD-Dateien, Font-Blöcke à 256 KB,
BMP 24 Bit, ICO im Font-Bereich), DGUS-Leitfaden V4.0 §8.2.1 (variables Icon, Len_Dsc 8) und ein öffentlicher
T5UID1-Satz (juliandroid/DWIN_CR_10s_Pro), byteweise gelesen: 13/14/22 wie beim T5L bis auf Len_Dsc 8, BMP wie unten,
ICO = 256 KB Index (je Icon-ID 8 Byte: Breite, Höhe, Wortadresse ab Dateianfang, erstes Pixel) und danach RGB565
big-endian zeilenweise von oben. Mit ihrer Datenreihenfolge sind 8 der 9 ICO dort byte-gleich nachgebaut (die neunte hat
verwaiste Lücken); in ID-Reihenfolge wie ico_bauen liegen 2 vor (60, 75), beide byte-gleich.
"""
from __future__ import annotations

import functools
import re
import struct
import subprocess
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw

import dwin_bau as db
import glyphen

BREITE, HOEHE = 320, 480
T5_DATEIEN = re.compile(r"^(13TouchFile\.bin|14ShowFile\.bin|22_Config\.bin|23_glyphen\.BIN|\d+_[A-Za-z0-9_]+\.bmp|\d+_[A-Za-z0-9_]+\.ICO)$")
ICO_KOPF = 0x40000          # Index: 32768 Einträge à 8 Byte, die Bilddaten beginnen bei Wortadresse 0x20000
ICON_MAX = 255              # Breite und Höhe je ein Byte (kein Beispiel-Icon breiter, Byte 2 der Adresse stets 0)
T5_GESCHUETZT_BIS = 22      # 0–11 Schriften, 12 Eingabe, 13 Touch, 14–17 Anzeige, 22 Anfangswerte
T5_ICO_BIS = 127            # ab 128 teilt sich der Font-Bereich mit dem Audio-Speicher


# ---------------------------------------------------------------- Farben


def stufe5(v: float) -> int:
    """Nächste der 32 Stufen von Rot und Blau in RGB565 (gerundet, nicht abgeschnitten: Abschneiden machte aus dem
    warmen Grund #150D09 ein grünliches und aus der Leiste #0F0805 ein olives Schwarz)."""
    return round(v * 31 / 255)


def stufe6(v: float) -> int:
    """Nächste der 64 Stufen von Grün."""
    return round(v * 63 / 255)


def voll5(s: int) -> int:
    """Stufe von Rot/Blau auf 8 Bit, wie das Display (und dwin_pruef.ico_bild) sie zeigt."""
    return (s << 3) | (s >> 2)


def voll6(s: int) -> int:
    return (s << 2) | (s >> 4)


def rgb565(im: Image.Image) -> bytes:
    """RGB565 big-endian, Zeile für Zeile von oben (wie die ICO des Beispielsatzes), auf die nächste Stufe gerundet."""
    r, g, b = im.convert("RGB").split()
    hoch = ImageChops.add(r.point(lambda v: stufe5(v) << 3), g.point(lambda v: stufe6(v) >> 3))
    tief = ImageChops.add(g.point(lambda v: (stufe6(v) & 7) << 5), b.point(stufe5))
    return Image.merge("LA", (hoch, tief)).tobytes()


def auf_565(im: Image.Image) -> Image.Image:
    """Farben auf die 65 536 Werte von RGB565 gerundet (wie die Icons), damit Icon und Hintergrund an den Kanten gleich
    aussehen, egal ob das Display das BMP mit 24 oder 16 Bit ablegt."""
    r, g, b = im.convert("RGB").split()
    fuenf = lambda v: voll5(stufe5(v))      # noqa: E731
    return Image.merge("RGB", (r.point(fuenf), g.point(lambda v: voll6(stufe6(v))), b.point(fuenf)))


def dither_565(im: Image.Image, box: tuple[int, int, int, int]) -> Image.Image:
    """Geordnetes Dithern (Bayer 4 × 4) auf die Stufen von RGB565 im Rechteck box (x0, y0, x1, y1): Ein Verlauf zeigt
    am Display sonst Streifen (Stufen von 8 bzw. 4). Jede Ausgabe ist eine genaue RGB565-Farbe, auf_565 ändert sie
    nicht mehr. Die Schwelle bleibt 0,18 von 0 und 1 entfernt, so weit liegt voll6 höchstens neben der genauen Stufe:
    Eine Farbe, die auf einer Stufe liegt, bleibt glatt, der Rand des Verlaufs trifft den Grund genau."""
    im = im.copy()
    px = im.load()
    x0, y0, x1, y1 = box
    for y in range(y0, y1):
        for x in range(x0, x1):
            s = 0.18 + 0.64 * db.BAYER4[(y % 4) * 4 + x % 4] / 15
            r, g, b = px[x, y]
            px[x, y] = (voll5(int(r * 31 / 255 + s)), voll6(int(g * 63 / 255 + s)), voll5(int(b * 31 / 255 + s)))
    return im


@functools.lru_cache(maxsize=None)
def _dither_tafel(voll, stufen: int, schwelle: float) -> list[int]:
    """Je Wert 0–255 die angezeigte Stufe: die untere, oder die obere, wenn der Anteil dazwischen über der Schwelle liegt."""
    zeigt = [voll(s) for s in range(stufen + 1)]
    erg, s = [], 0
    for v in range(256):
        while s < stufen and zeigt[s + 1] <= v:
            s += 1
        anteil = (v - zeigt[s]) / (zeigt[s + 1] - zeigt[s]) if s < stufen else 0
        erg.append(zeigt[s + 1] if anteil > schwelle else zeigt[s])
    return erg


@functools.lru_cache(maxsize=2048)
def _raster(groesse: tuple[int, int], i: int) -> Image.Image:
    """Maske der Pixel, für die Feld i des 4 × 4-Musters gilt."""
    maske = Image.new("L", groesse)
    maske.putdata([255 if (y % 4) * 4 + x % 4 == i else 0 for y in range(groesse[1]) for x in range(groesse[0])])
    return maske


def dither_weich(im: Image.Image) -> Image.Image:
    """Wie dither_565 über das ganze Bild, aber mit den Stufen, die das Display wirklich zeigt: Eine Farbe auf einer Stufe
    bleibt glatt, dazwischen stimmt das Mittel über 4 × 4 Pixel. dither_565 rundet nahe an jeder Stufe hart, über eine
    breite Fläche (Füllung des Shot-Glases) bleiben davon Streifen sichtbar."""
    im = im.convert("RGB")
    erg = Image.new("RGB", im.size)
    for i, b in enumerate(db.BAYER4):
        schwelle = (b + 0.5) / 16
        fuenf, sechs = _dither_tafel(voll5, 31, schwelle), _dither_tafel(voll6, 63, schwelle)
        erg.paste(im.point(fuenf + sechs + fuenf), (0, 0), _raster(im.size, i))
    return erg


# ---------------------------------------------------------------- ICO, BMP, Elemente


def ico_bauen(bilder: list[Image.Image]) -> bytes:
    """ICO aus Bildern (Icon-ID = Listenplatz): Index, dann die Pixel in ID-Reihenfolge. Gleiche Bilder (gleiche Größe
    und gleiche RGB565-Pixel) liegen nur einmal in den Daten, ihre Einträge zeigen auf dieselbe Adresse: Das Display
    liest ein Icon über Breite, Höhe und Adresse aus dem Index (im Beispielsatz liegen die Daten nicht in ID-Reihenfolge),
    die Lage der Daten ist frei. Mehrfach genutzte Daten sind dort nicht zu sehen, am Gerät zu prüfen."""
    if len(bilder) > ICO_KOPF // 8:
        raise ValueError(f"ICO: {len(bilder)} Icons, höchstens {ICO_KOPF // 8}")
    index, daten, adr = bytearray(ICO_KOPF), bytearray(), ICO_KOPF // 2
    schon: dict[tuple, int] = {}
    for i, im in enumerate(bilder):
        w, h = im.size
        if not (1 <= w <= ICON_MAX and 1 <= h <= ICON_MAX):
            raise ValueError(f"ICO: Icon {i} ist {w}×{h}, Breite und Höhe höchstens {ICON_MAX}")
        px = rgb565(im)
        if (w, h, px) not in schon:
            schon[(w, h, px)] = adr
            daten += px
            adr += w * h
        index[8 * i:8 * i + 8] = bytes([w, h]) + schon[(w, h, px)].to_bytes(4, "big") + px[:2]
    return bytes(index + daten)


def bmp_bytes(im: Image.Image) -> bytes:
    """24-Bit-BMP wie im Beispielsatz: 54 Byte Kopf, BI_RGB, Höhe positiv (unterste Zeile zuerst), BGR, 2834 px/m.
    Farben auf RGB565 gerundet (auf_565)."""
    im = auf_565(im)
    w, h = im.size
    zeile = w * 3
    fuell = (-zeile) % 4
    r, g, b = im.split()
    roh = Image.merge("RGB", (b, g, r)).transpose(Image.FLIP_TOP_BOTTOM).tobytes()
    if fuell:
        roh = b"".join(roh[y * zeile:(y + 1) * zeile] + b"\0" * fuell for y in range(h))
    kopf = b"BM" + struct.pack("<IHHI", 54 + len(roh), 0, 0, 54)
    kopf += struct.pack("<IiiHHIIiiII", 40, w, h, 1, 24, 0, len(roh), 2834, 2834, 0, 0)
    return kopf + roh


def drehen(im: Image.Image, drehung: int) -> Image.Image:
    """drehung 90: Bild im Uhrzeigersinn gedreht (Variante für ein quer eingebautes Panel ohne Drehung beim Laden)."""
    return im.transpose(Image.ROTATE_270) if drehung == 90 else im


def _schnitte(bilder: list[Image.Image], n_max: int) -> list[tuple[int, list[int]] | None]:
    """Für 1 … n_max Teile nebeneinander: (Pixel, die verschiedene Teile zusammen belegen, Schnitte samt 0 und Breite).
    Breite Bilder nur an jeder zweiten bzw. vierten Spalte, das kostet kaum Speicher und spart viel Rechenzeit."""
    w, h = bilder[0].size
    schritt = 1 if w <= 110 else 2 if w <= 220 else 4
    orte = [*range(0, w, schritt), w]
    nr: dict = {}
    reihen = set()                                          # je Bild die Nummern seiner Spaltenstücke
    for im in bilder:
        hoch = im.transpose(Image.TRANSPOSE).tobytes()      # Spalte für Spalte, je 3 · h Byte
        reihen.add(tuple(nr.setdefault(hoch[a * 3 * h:b * 3 * h], len(nr)) for a, b in zip(orte, orte[1:])))
    m = len(orte) - 1
    beste: list = [[(0, [0])] + [None] * m]
    kosten = []                                             # kosten[a][i]: Pixel der verschiedenen Stücke a … a + i
    for a in range(m):
        klasse, zeile = dict.fromkeys(reihen, 0), []
        for x in range(a, m):
            if orte[x + 1] - orte[a] > ICON_MAX:
                break
            neu: dict = {}
            klasse = {s: neu.setdefault((k, s[x]), len(neu)) for s, k in klasse.items()}
            zeile.append(len(neu) * (orte[x + 1] - orte[a]) * h)
        kosten.append(zeile)
    for _ in range(n_max):
        neue: list = [None] * (m + 1)
        for a, stand in enumerate(beste[-1][:m]):
            if stand is not None:
                for i, k in enumerate(kosten[a]):
                    if neue[a + i + 1] is None or stand[0] + k < neue[a + i + 1][0]:
                        neue[a + i + 1] = (stand[0] + k, stand[1] + [orte[a + i + 1]])
        beste.append(neue)
    return [b[m] for b in beste[1:]]


def kacheln_legen(bilder: list[Image.Image], n: int) -> list[tuple[int, int, int, int]]:
    """Höchstens n Kacheln (x0, y0, x1, y1), die ein Icon lückenlos bedecken und über alle Werte am wenigsten
    verschiedene Pixel haben: Zeilen über die ganze Breite, jede Zeile für sich in Spalten geteilt."""
    w, h = bilder[0].size
    einmal = list({im.tobytes(): im for im in bilder}.values())
    quer = _schnitte([im.transpose(Image.TRANSPOSE) for im in einmal], min(n, h))
    beste, spalten = None, {}
    for zeilen in quer:
        if zeilen is None:
            continue
        ys = zeilen[1]
        for a, b in zip(ys, ys[1:]):
            if (a, b) not in spalten:
                spalten[a, b] = _schnitte([im.crop((0, a, w, b)) for im in einmal], n)
        je = [spalten[a, b][:n - len(ys) + 2] for a, b in zip(ys, ys[1:])]
        teile = [next((i for i, k in enumerate(z) if k), None) for z in je]
        if None in teile or sum(teile) + len(teile) > n:
            continue
        while sum(teile) + len(teile) < n:                  # die nächste Spalte bekommt, wo sie am meisten bringt
            gewinn = [(z[i][0] - z[i + 1][0], -j) if i + 1 < len(z) else (0, -j) for j, (z, i) in enumerate(zip(je, teile))]
            if max(gewinn)[0] <= 0:
                break
            teile[-max(gewinn)[1]] += 1
        kosten = sum(z[i][0] for z, i in zip(je, teile))
        if beste is None or kosten < beste[0]:
            beste = kosten, [(xa, ya, xb, yb) for ya, yb, z, i in zip(ys, ys[1:], je, teile)
                             for xa, xb in zip(z[i][1], z[i][1][1:])]
    if beste is None:
        raise ValueError(f"Icon {w} × {h} px passt nicht in {n} Kacheln von höchstens {ICON_MAX} px")
    return beste[1]


def kacheln_bauen(cfg: dict, index: dict, icons: list[Image.Image]) -> tuple[list[Image.Image], dict]:
    """Icons in Kacheln höchstens ICON_MAX breit und hoch; ein Satz mit `streifen: h` wird zusätzlich in waagrechte
    Streifen von etwa h px geteilt, mit `spalten: b` in Spalten von etwa b px (gleiche Kacheln verschiedener Werte legt
    das ICO nur einmal ab, z. B. der leere obere Teil der Tasse oder die „1“ von 100 bis 199). Jede Kachel ist ein eigenes
    Anzeige-Element. `kacheln: n` sucht sich die besten Schnitte für höchstens n Kacheln selbst (kacheln_legen). Je Satz
    eine Liste (dx, dy, Platz des ersten Icons der Kachel); die Kacheln eines Satzes liegen je Kachel lückenlos
    hintereinander (Wert → aufeinanderfolgende Icons)."""
    bilder: list[Image.Image] = []
    erg: dict = {}
    for name, s in index.items():
        w, h = s["zelle"]
        satz = cfg["iconsaetze"][name]
        if satz.get("kacheln"):
            eigene = icons[s["erstes"]:s["erstes"] + s["anzahl"]]
            erg[name] = []
            for box in kacheln_legen(eigene, satz["kacheln"]):
                erg[name].append((box[0], box[1], len(bilder)))
                bilder += [im.crop(box) for im in eigene]
            continue
        # schmaler: der Zusatzsatz darf B_T5 nur ergänzen, nicht ändern, und schneidet damit feiner (nur Speicher)
        nx = max(-(-w // ICON_MAX), -(-w // satz.get("schmaler", satz.get("spalten", w))))
        ny = max(-(-h // ICON_MAX), -(-h // satz.get("streifen", h)))
        kb, kh = -(-w // nx), -(-h // ny)
        erg[name] = []
        for ty in range(ny):
            for tx in range(nx):
                x0, x1, y0, y1 = tx * kb, min(w, (tx + 1) * kb), ty * kh, min(h, (ty + 1) * kh)
                erg[name].append((x0, y0, len(bilder)))
                bilder += [icons[s["erstes"] + i].crop((x0, y0, x1, y1)) for i in range(s["anzahl"])]
    return bilder, erg


def ico_aufteilen(bilder: list[Image.Image], ab: int, max_bloecke: int) -> tuple[list[tuple[int, int]], list]:
    """Verteilt die Kacheln auf ICO-Dateien (je höchstens max_bloecke Blöcke). Je Kachel (Dateinummer, Icon-ID) und
    je Datei (Nummer, Bilder). Die Nummer einer Datei ist ihr erster Block, die nächste beginnt dahinter. Gleiche Bilder
    zählen je Datei einmal (wie ico_bauen sie ablegt)."""
    grenze = max_bloecke * db.SEKTOR
    dateien: list[list[Image.Image]] = [[]]
    groessen: list[int] = [ICO_KOPF]
    schon: set = set()
    platz = []
    for im in bilder:
        schluessel = (im.size, rgb565(im))
        b = 0 if schluessel in schon else 2 * im.width * im.height
        if dateien[-1] and (groessen[-1] + b > grenze or len(dateien[-1]) >= ICO_KOPF // 8):
            dateien.append([])
            groessen.append(ICO_KOPF)
            schon = set()
            b = 2 * im.width * im.height
        schon.add(schluessel)
        platz.append((len(dateien) - 1, len(dateien[-1])))
        dateien[-1].append(im)
        groessen[-1] += b
    nummern, nr = [], ab
    for g in groessen:
        nummern.append(nr)
        nr += -(-g // db.SEKTOR)
    if ab <= T5_GESCHUETZT_BIS or nr - 1 > T5_ICO_BIS:
        raise ValueError(f"ICO-Blöcke {ab}–{nr - 1}: erlaubt sind {T5_GESCHUETZT_BIS + 1}–{T5_ICO_BIS}")
    return [(nummern[d], i) for d, i in platz], list(zip(nummern, dateien))



def ico_packen(bilder: list[Image.Image], gruppen: list[tuple[int, int]], ab: int, max_bloecke: int) -> tuple[list, list]:
    """Wie ico_aufteilen, aber die Reihenfolge ist frei: Jede Gruppe (erster Platz, Anzahl) bleibt lückenlos in einer
    Datei, weil ein Element nur eine Datei lesen kann. Große Gruppen zuerst, jede dorthin, wo sie am wenigsten neue Bilder
    mitbringt; so liegen gleiche Bilder selten in zwei Dateien."""
    schluessel = [(im.size, rgb565(im)) for im in bilder]
    inhalt = [{s: len(s[1]) for s in schluessel[a:a + n]} for a, n in gruppen]
    if sum(n for _, n in gruppen) != len(bilder):
        raise ValueError("ico_packen: die Gruppen decken nicht alle Kacheln ab")
    grenze = max_bloecke * db.SEKTOR
    folge = sorted(range(len(gruppen)), key=lambda i: (-sum(inhalt[i].values()), i))
    alle = {s: b for g in inhalt for s, b in g.items()}
    beste = None
    mindestens = -(-sum(alle.values()) // (grenze - ICO_KOPF))
    for anzahl in range(max(1, mindestens), mindestens + 3):
        dateien = [{"byte": ICO_KOPF, "icons": 0, "da": set(), "gruppen": []} for _ in range(anzahl)]
        for i in folge:
            wahl = []
            for nr, d in enumerate(dateien):
                neu = sum(b for s, b in inhalt[i].items() if s not in d["da"])
                if d["byte"] + neu <= grenze and d["icons"] + gruppen[i][1] <= ICO_KOPF // 8:
                    wahl.append((neu, -d["byte"], nr))
            if not wahl:
                break
            neu, _, nr = min(wahl)
            d = dateien[nr]
            d["byte"] += neu
            d["icons"] += gruppen[i][1]
            d["da"] |= set(inhalt[i])
            d["gruppen"].append(i)
        else:
            dateien = [d for d in dateien if d["gruppen"]]
            bloecke = sum(-(-d["byte"] // db.SEKTOR) for d in dateien)
            if beste is None or bloecke < beste[0]:
                beste = bloecke, dateien
    if beste is None:
        raise ValueError("ico_packen: eine Gruppe passt in keine Datei")
    bloecke, dateien = beste
    if ab <= T5_GESCHUETZT_BIS or ab + bloecke - 1 > T5_ICO_BIS:
        raise ValueError(f"ICO-Blöcke {ab}–{ab + bloecke - 1}: erlaubt sind {T5_GESCHUETZT_BIS + 1}–{T5_ICO_BIS}")
    platz: list = [None] * len(bilder)
    erg, nr = [], ab
    for d in dateien:
        liste: list[Image.Image] = []
        for i in sorted(d["gruppen"]):
            a, n = gruppen[i]
            for j in range(a, a + n):
                platz[j] = (nr, len(liste))
                liste.append(bilder[j])
        erg.append((nr, liste))
        nr += -(-d["byte"] // db.SEKTOR)
    return platz, erg


def t5_var_icon(vp, x, y, v_min, v_max, icon_min, lib) -> bytes:
    """Variables Icon wie beim T5L, aber Len_Dsc 8 wie im DGUS-Leitfaden V4.0 §8.2.1 und im T5UID1-Beispielsatz."""
    b = bytearray(db.var_icon(0xFFFF, vp, x, y, v_max, icon_min, icon_min + v_max - v_min, lib, v_min=v_min))
    b[4:6] = struct.pack(">H", 8)
    return bytes(b)


def elemente_bauen(liste: list[dict], index: dict, kachel_index: dict, platz: list, seiten) -> dict[int, list[bytes]]:
    """14ShowFile-Elemente je Seite. Ein Eintrag der liste {seite, vp, x, y, satz, icon_min, v_min, v_max} wird je Kachel ein
    Element, und eines mehr, wo seine Icons in der nächsten ICO-Datei weitergehen."""
    je_seite: dict[int, list[bytes]] = {i: [] for i in seiten}
    for el in liste:
        i0 = el["icon_min"] - index[el["satz"]]["erstes"]
        for dx, dy, erstes in kachel_index[el["satz"]]:
            v = el["v_min"]
            while v <= el["v_max"]:
                lib, id0 = platz[erstes + i0 + v - el["v_min"]]
                v1 = v
                while v1 < el["v_max"] and platz[erstes + i0 + v1 + 1 - el["v_min"]] == (lib, id0 + v1 + 1 - v):
                    v1 += 1
                je_seite[el["seite"]].append(t5_var_icon(el["vp"], el["x"] + dx, el["y"] + dy, v, v1, id0, lib))
                v = v1 + 1
    return je_seite


# ---------------------------------------------------------------- Schreiben, Zurücklesen, Vorschau


def schreiben(b: dict, ziel: Path, muster: re.Pattern = T5_DATEIEN):
    dset = ziel / "DWIN_SET"
    dset.mkdir(parents=True, exist_ok=True)
    for alt in dset.iterdir():
        if alt.is_file() and muster.match(alt.name):
            alt.unlink()
    fremd = [p.name for p in dset.iterdir() if not muster.match(p.name)]
    if fremd:
        raise ValueError(f"{dset}: fremde Dateien {fremd} (nur Projektdateien, nie Kern- oder Betriebssystemdateien)")
    for name, inhalt in b["dateien"].items():
        (dset / name).write_bytes(inhalt)


def t5_satz_lesen(dset: Path, drehung: int = 0) -> dict:
    """Liest einen T5-Satz zurück (nur Dateien): Hintergründe aus den BMP, Icons aus den ICO (beide wieder aufrecht),
    Elemente, Tasten, Anfangswerte. Gleiche Form wie satz_lesen, cfg ist None (die CFG bleibt im Display)."""
    import dwin_pruef as dp   # noqa: PLC0415
    p = dp.Pruefung()
    zurueck = (lambda im: im.transpose(Image.ROTATE_90)) if drehung == 90 else (lambda im: im)
    bmp = {int(f.name.split("_")[0]): f for f in dset.glob("*.bmp")}
    seitenbilder = [zurueck(Image.open(bmp[i]).convert("RGB")) for i in range(len(bmp))]
    icons = {}
    for f in dset.glob("*.ICO"):
        daten = f.read_bytes()
        eintraege = dp.ico_lesen(f, p)
        icons[int(f.name.split("_")[0])] = [zurueck(dp.ico_bild(daten, eintraege[i])) for i in range(len(eintraege))]
    seiten = dp.show_lesen(dset / "14ShowFile.bin", p, laenge=8)
    zeichen = dset / "23_glyphen.BIN"
    tasten = dp.touch_lesen(dset / "13TouchFile.bin", p, direkt=True, schritt=True)
    return {"cfg": None, "seitenbilder": seitenbilder, "icons": icons, "elemente": seiten, "tasten": tasten, "glyphen": glyphen.lesen(zeichen.read_bytes()) if zeichen.exists() else [],
            "c22": (dset / "22_Config.bin").read_bytes(), "fehler": p.fehler}


def anfangswert(satz: dict, vp: int) -> int:
    return struct.unpack(">H", satz["c22"][vp * 2:vp * 2 + 2])[0]


def rendern(satz: dict, seite: int, vps: dict[int, int]) -> Image.Image:
    """Seite wie das Display sie zeigt: Seitenbild, darüber je Element das Icon icon_min + Wert − v_min, wenn der Wert
    der VP im Bereich liegt (sonst zeichnet das Element nichts)."""
    im = satz["seitenbilder"][seite].copy()
    for el in satz["elemente"].get(seite, []):
        if el["typ"] == 0x25:
            _qr_zeichnen(im, el, satz, vps)
            continue
        if el["typ"] == 0x21:
            _grafik_zeichnen(im, el, satz, vps)
            continue
        wert = vps.get(el["vp"], anfangswert(satz, el["vp"]))
        if el["v_min"] <= wert <= el["v_max"]:
            im.paste(satz["icons"][el["lib"]][el["icon_min"] + wert - el["v_min"]], (el["x"], el["y"]))
    return im


def transparent(icon: Image.Image) -> Image.Image:
    """Maske zu einem Icon der Basisgrafik: Seine Hintergrundfarbe (das Farbwort im Index, gleich dem ersten Punkt) zeichnet das
    Display dort nie. Ein solches Icon deckt also nichts zu (am Gerät gesehen: zwei Leisten übereinander)"""
    r, g, b = ImageChops.difference(icon, Image.new("RGB", icon.size, icon.getpixel((0, 0)))).split()
    return ImageChops.lighter(ImageChops.lighter(r, g), b).point(lambda v: 255 * (v > 0))


def _grafik_zeichnen(im: Image.Image, el: dict, satz: dict, vps: dict[int, int]):
    """Basisgrafik ab el.vp: Befehl, Anzahl, Pakete. 0x1707 setzt Icons aus Datei 23 (x, y, Icon), transparent. 0x0006 kopiert
    deckend einen Ausschnitt eines Seitenbilds (Seite, links oben, rechts unten einschließlich, Ziel). FF im oberen Byte endet"""
    wort = lambda i: vps.get(el["vp"] + i, anfangswert(satz, el["vp"] + i))   # noqa: E731
    laenge = {0x1707: 3, 0x0006: 7}.get(wort(0))
    for i in range(wort(1) if laenge else 0):
        p = [wort(2 + laenge * i + k) for k in range(laenge)]
        if p[0] >> 8 == 0xFF:
            break
        if laenge == 3:
            icon = satz["glyphen"][p[2]]
            im.paste(icon, (p[0], p[1]), transparent(icon))
        else:
            im.paste(satz["seitenbilder"][p[0]].crop((p[1], p[2], p[3] + 1, p[4] + 1)), (p[5], p[6]))


def _qr_zeichnen(im: Image.Image, el: dict, satz: dict, vps: dict[int, int]):
    """Vorschau des QR-Codes, den das Display aus dem Text ab el.vp zeichnet: Version 7 (45 × 45), Matrix aus web/qr.js
    (node). Wie das Display ihn wirklich malt, ist am Gerät noch unbewiesen."""
    roh = bytearray()
    for i in range(79):                                     # höchstens 155 Byte
        roh += struct.pack(">H", vps.get(el["vp"] + i, anfangswert(satz, el["vp"] + i)))
        if 0 in roh or b"\xff\xff" in roh:
            break
    text = roh.split(b"\x00")[0].split(b"\xff\xff")[0].decode("ascii")
    if not text:
        return
    js = (f"import {{ qrMatrix }} from {str(Path(__file__).resolve().parents[1] / 'n/web/qr.js')!r};"
          "console.log(qrMatrix(process.argv[1], {ecc: 'M', minVersion: 7}).module.map(z => z.map(Number).join('')).join(' '))")
    zeilen = subprocess.run(["node", "--input-type=module", "-e", js, text], capture_output=True, text=True,
                            check=True).stdout.split()
    n = len(zeilen)
    bild = Image.new("L", (n, n), 255)
    bild.putdata([0 if c == "1" else 255 for z in zeilen for c in z])
    im.paste(bild.resize((n * el["einheit"],) * 2, Image.NEAREST).convert("RGB"), (el["x"], el["y"]))


def kontaktbogen(bilder: list[tuple[str, Image.Image]], titel: str, pfad: Path, spalten: int = 6,
                 massstab: float = 0.5):
    w, h = round(BREITE * massstab), round(HOEHE * massstab)
    rand, kopf, unter = 16, 44, 26
    zeilen = -(-len(bilder) // spalten)
    bogen = Image.new("RGB", (rand + spalten * (w + rand), kopf + zeilen * (h + unter + rand)), (40, 40, 44))
    d = ImageDraw.Draw(bogen)
    d.text((rand, 12), titel, font=db.schrift(20), fill=(235, 235, 240))
    for i, (name, im) in enumerate(bilder):
        x = rand + (i % spalten) * (w + rand)
        y = kopf + (i // spalten) * (h + unter + rand)
        bogen.paste(im.resize((w, h), Image.LANCZOS), (x, y))
        g = 12
        while g > 8 and db.schrift(g).getlength(name) > w:       # lange Namen kleiner, nie in die Nachbarspalte
            g -= 1
        d.text((x, y + h + 5), name, font=db.schrift(g), fill=(200, 200, 205))
    pfad.parent.mkdir(parents=True, exist_ok=True)
    bogen.save(pfad, optimize=True)
