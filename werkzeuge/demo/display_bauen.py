#!/usr/bin/env python3
"""Baut die Demo des großen Displays nach docs/demo/display/.

Gezeichnet wird nichts nach: Seitenbilder, Icons, Anzeigeelemente und Tastflächen kommen aus dem fertigen Satz für das
Display (firmware/dwin/rocket/B_T5_eigen/DWIN_SET), die Bilder des kleinen Displays aus dem Kern, der auch auf dem Chip
läuft (firmware/shot_timer). Oberfläche und Verhalten stehen in display_index.html und display_app.js.

Aufruf:  python3 werkzeuge/demo/display_bauen.py             neu erzeugen
         python3 werkzeuge/demo/display_bauen.py --pruefen   Exit 1, wenn das Erzeugte nicht zum Quellstand passt
Braucht Pillow und PyYAML (wie firmware/dwin) sowie make und einen C-Compiler (für den Kern des kleinen Displays).
"""
import argparse
import io
import json
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.dont_write_bytecode = True
HIER = Path(__file__).resolve().parent
REPO = HIER.parents[1]
DWIN = REPO / "firmware/dwin"
SATZ = DWIN / "rocket/B_T5_eigen/DWIN_SET"
SHOT = REPO / "firmware/shot_timer"
ZIEL = REPO / "docs/demo/display"
sys.path.insert(0, str(DWIN))

from PIL import Image, ImageDraw  # noqa: E402

import dwin_t5  # noqa: E402
import glyphen  # noqa: E402

# Seiten, die in der Demo vorkommen. Nicht dabei, weil sie ohne echtes Gerät nie erscheinen: 22/23 (Seitenmenü,
# entfallen), 12 und 14–17 („Datum / Uhrzeit“ ohne WLAN-Modul), 28 (kein WLAN), 39 und 56 (ohne WLAN-Modul), 88 (Update) und die Auffangseiten.
SEITEN = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 18, 19, 20, 21, 24, 25, 26, 27, 29, 30, 31, 32, 33, 34, 35,
          36, 37, 38, 51, 52, 53, 54, 55, 57, 58, 59, 60, 61, 62, 64, 65, 66, 67, 68, 69, 70, 71, 73, 79, 80, 82, 85, 99]
SPALTEN = 8          # Seitenbilder je Zeile im Sammelbild
ATLAS_BREITE = 4096
# Fester QR-Code auf Seite 25 (protokoll/dwin_rocket_eigen.yaml): Ecke, Kantenlänge, Farbe des Feldes darunter
QR_FEST = {25: (85, 101, 150)}


def platzhalter_qr(im: Image.Image, x: int, y: int, kante: int, saat: int):
    """Sichtbar ein QR-Feld, aber ohne Suchmuster und damit nicht lesbar."""
    d = ImageDraw.Draw(im)
    grund, tinte = (255, 240, 222), (24, 12, 8)
    d.rectangle((x, y, x + kante - 1, y + kante - 1), fill=grund)
    n = 15
    m = kante / n
    r = random.Random(saat)
    for j in range(n):
        for i in range(n):
            if r.random() < 0.42:
                d.rounded_rectangle((x + i * m + 1, y + j * m + 1, x + (i + 1) * m - 2, y + (j + 1) * m - 2), radius=2, fill=tinte)
    w, h = kante * 0.56, kante * 0.2
    cx, cy = x + kante / 2, y + kante / 2
    d.rounded_rectangle((cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2), radius=h / 2, fill=grund, outline=tinte, width=2)
    d.text((cx, cy), "DEMO", fill=tinte, anchor="mm", font=dwin_t5.db.schrift(16))


def webp(im: Image.Image) -> bytes:
    b = io.BytesIO()
    im.save(b, "WEBP", lossless=True, quality=75, method=4, exact=True)
    return b.getvalue()


def durchsichtig(im: Image.Image) -> Image.Image:
    """Bildchen der Basisgrafik: Seine Hintergrundfarbe zeichnet das Display nie, es deckt also nichts zu"""
    im = im.convert("RGBA")
    im.putalpha(dwin_t5.transparent(im.convert("RGB")))
    return im


def packen(bilder: list) -> tuple[Image.Image, list[int]]:
    """Sammelbild und je Bild x, y, Breite, Höhe; gleiche Bilder liegen nur einmal darin."""
    gleiche, orte = {}, [None] * len(bilder)
    x = y = zeile = 0
    for i in sorted(range(len(bilder)), key=lambda i: (-bilder[i].height, -bilder[i].width, i)):
        w, h = bilder[i].size
        k = (bilder[i].size, bilder[i].tobytes())
        if k in gleiche:
            orte[i] = gleiche[k]
            continue
        if x + w > ATLAS_BREITE:
            x, y, zeile = 0, y + zeile, 0
        orte[i] = gleiche[k] = (x, y)
        x, zeile = x + w, max(zeile, h)
    bogen = Image.new(bilder[0].mode, (ATLAS_BREITE, y + zeile))
    for im, o in zip(bilder, orte):
        bogen.paste(im, o)
    return bogen, [n for im, o in zip(bilder, orte) for n in (*o, im.width, im.height)]


def glyphen_masse() -> dict:
    """Tafel, Leiste und Tasten, wie der ESP sie hat (n_glyphen.h)."""
    t = glyphen.MASSE.read_text()
    knopf = {"seite": int(re.search(r"#define NSH_KNOPF_SEITE (\d+)", t)[1]), "h": int(re.search(r"#define NSH_KNOPF_H (\d+)", t)[1]),
             "y": [int(y) for y in re.search(r"#define NSH_KNOPF_Y \{([\d, ]+)\}", t)[1].split(",")]}
    zahl = lambda name: int(re.search(rf"#define NSH_{name} (\d+)", t)[1])  # noqa: E731
    saetze = {n.lower(): {"ab": zahl(n + "_AB"), "zeichen": re.search(rf'#define NSH_{n}_ZEICHEN "([^"]+)"', t)[1].replace(r"\x80", "–"),
                          "tafel": json.loads(re.search(rf"NSH_{n}\[\d+\] = (.+);", t)[1].replace("{", "[").replace("}", "]"))}
              for n in ("GROSS", "EINHEIT", "MARKE")}
    waage = {"seite": zahl("WAAGE_SEITE"), "ab": zahl("WAAGE_AB"), **{k.lower(): zahl(k) for k in
             ("GLAS_X", "GLAS_Y", "GLAS_B", "GLAS_H", "GLAS_LINIE", "REIHE_Y", "REIHE_H", "REIHE_TEILUNG")}}
    spuel = {k.lower(): zahl("SPUEL_" + k) for k in ("SEITE", "B", "TEXT", "H", "KNOPF", "ZAHL", "ZAHL_B", "ZAHL_H", "STAND_X", "STAND_Y", "STAND_B", "STAND_H", "STAND_AB")}
    spuel |= {k: i for i, k in enumerate(glyphen.SPUEL)} | {"n": len(glyphen.SPUEL)}
    brau = {k.lower(): zahl("BRAU_" + k) for k in ("SEITE", "BILD", "H", "JE", "ZAHL", "ZAHL_B", "ZAHL_H", "ZAHL_JE", "ZAHL_LINIE")}
    brau |= {"texte": list(glyphen.BRAU_TEXTE), "zeichen": glyphen.BRAU_ZEICHEN, "n": len(glyphen.BRAU), **{k: i for i, k in enumerate(glyphen.BRAU)},
             "tafel": json.loads(re.search(r"NSH_BRAU_ZIFFER\[\d+\] = (.+);", t)[1].replace("{", "[").replace("}", "]"))}
    haupt = {k.lower(): zahl("HAUPT_" + k) for k in "XYBH"} | {"ort": glyphen.HAUPT_ORT}
    return {"tafel": glyphen.tafel(), "haupt": haupt, "spuel": spuel, "brau": brau, "knopf": knopf, **saetze, "waage": waage, "leiste": {k.lower(): int(re.search(rf"#define NSH_LEISTE_{k} (\d+)", t)[1]) for k in ("SEITE", "Y", "H")}}


def grosses_display(erg: dict) -> dict:
    satz = dwin_t5.t5_satz_lesen(SATZ)
    if satz["fehler"]:
        raise SystemExit("DWIN_SET fehlerhaft: " + "; ".join(satz["fehler"][:5]))
    B, H = dwin_t5.BREITE, dwin_t5.HOEHE

    # Hinten im Sammelbild die Seiten, von denen das Display nur kopiert (Leiste der Hauptseite, Tasten von „Rezept“, Bezug mit Waage). Gezeigt werden sie nie
    kopie = {s: len(SEITEN) + i for i, s in enumerate(glyphen.QUELLSEITEN)}
    bilder = Image.new("RGB", (SPALTEN * B, -(-(len(SEITEN) + len(kopie)) // SPALTEN) * H))
    for s, n in kopie.items():
        bilder.paste(satz["seitenbilder"][s], ((n % SPALTEN) * B, (n // SPALTEN) * H))
    listen, listen_nr = [], {}
    sprite_nr, sprite_bilder = {}, []
    seiten, benutzt, grafik = {}, set(), set()

    def sprite(lib, i):
        im = satz["icons"][lib][i]
        k = (im.size, im.tobytes())
        if k not in sprite_nr:
            sprite_nr[k] = len(sprite_bilder)
            sprite_bilder.append(im)
        return sprite_nr[k]

    for n, s in enumerate(SEITEN):
        im = satz["seitenbilder"][s].copy()
        elemente, qr = [], []
        if s in QR_FEST:
            platzhalter_qr(im, *QR_FEST[s], saat=s)
        bilder.paste(im, ((n % SPALTEN) * B, (n // SPALTEN) * H))
        for el in satz["elemente"].get(s, []):
            if el["typ"] == 0x25:          # QR, den das echte Display selbst zeichnet: hier immer ein Platzhalter
                qr.append([el["x"], el["y"], 45 * el["einheit"]])
                continue
            if el["typ"] == 0x21:          # Basisgrafik: Text als Bildchen aus 23_glyphen.BIN, die Leiste als Ausschnitt einer Seite
                elemente.append([el["vp"]])
                grafik.add(el["vp"])
                continue
            if el["typ"] != 0:
                raise SystemExit(f"Seite {s}: unbekanntes Anzeigeelement {el['typ']:#x}")
            anzahl = el["v_max"] - el["v_min"] + 1
            k = (el["lib"], el["icon_min"], anzahl)
            if k not in listen_nr:
                listen_nr[k] = len(listen)
                listen.append([sprite(el["lib"], el["icon_min"] + i) for i in range(anzahl)])
            elemente.append([el["vp"], el["v_min"], el["v_max"], el["x"], el["y"], listen_nr[k]])
            benutzt.add(el["vp"])
        tasten = []
        for t in satz["tasten"]:
            if t["seite"] != s:
                continue
            e = {"r": list(t["rechteck"])}
            if "schritt" in t or "grenzen" in t:
                e.update(vp=t["vp"], schritt=t["code"], min=t["grenzen"][0], max=t["grenzen"][1])
            elif t["vp"] == 0x1000:
                e["code"] = t["code"]
            elif t["vp"] == 0x1001:        # das Display wechselt selbst
                e.update(meldet=t["code"], nach=t["folgeseite"] if t["folgeseite"] is not None else t["code"])
            else:
                e.update(vp=t["vp"], wert=t["code"])
            tasten.append(e)
        seiten[str(s)] = {"bild": n, "el": elemente, "qr": qr, "tasten": tasten}

    # Platzhalter für die selbst gezeichneten QR-Codes als eigene Bilder hinten an die Sprites
    for s in seiten.values():
        for q in s["qr"]:
            im = Image.new("RGB", (q[2], q[2]))
            platzhalter_qr(im, 0, 0, q[2], saat=q[2] + len(sprite_bilder))
            q.append(len(sprite_bilder))
            sprite_bilder.append(im)

    atlas, sprites = packen(sprite_bilder)
    bogen, glyphen_orte = packen([durchsichtig(b) for b in satz["glyphen"]])

    anfang = {str(v): w for v in sorted(benutzt) if (w := dwin_t5.anfangswert(satz, v))}
    for v in grafik:      # was das Display zeigt, solange niemand schreibt
        if dwin_t5.anfangswert(satz, v) == 0x1707:
            anfang.update({str(v + i): w for i in range(2 + 3 * dwin_t5.anfangswert(satz, v + 1)) if (w := dwin_t5.anfangswert(satz, v + i))})
    erg["seiten.webp"] = webp(bilder)
    erg["icons.webp"] = webp(atlas)
    erg["glyphen.webp"] = webp(bogen)
    return {"breite": B, "hoehe": H, "spalten": SPALTEN, "seiten": seiten, "listen": listen, "sprites": sprites, "anfang": anfang, "kopie": {str(s): n for s, n in kopie.items()},
            "glyphen": {**glyphen_masse(), "bilder": glyphen_orte}}


def kleines_display(erg: dict, bau: str) -> dict:
    """Alle Bilder, die die Demo braucht, als 1-Bit-Sammelbild (80 × 64 je Bild)."""
    subprocess.run(["make", "-s", "-C", str(SHOT), f"BAU={bau}", f"{bau}/kern.dylib"], check=True, stdout=subprocess.DEVNULL)
    os.environ["ST_BAU"] = bau
    sys.path.insert(0, str(SHOT / "test"))
    import anzeige as k  # noqa: PLC0415
    P, F, K, D = k.PUMPE, k.FUELLT, k.KAFFEE, k.DAMPF
    liste = [("aus", (k.A_AUS,)), ("logo", (k.A_LOGO,)), ("fehler", (k.A_FEHLER,))]
    liste += [(f"heizt{n}", (k.A_ZUSTAND, k.W_HEIZT, n)) for n in (0, K, D, K | D)]
    liste += [(f"bereit{n}", (k.A_BEREIT, 0, n)) for n in (0, K, D, K | D)]
    liste += [("vorbruehen_pumpe", (k.A_ZUSTAND, k.W_VORBRUEHEN, P)), ("vorbruehen_pause", (k.A_ZUSTAND, k.W_VORBRUEHEN, F)),
              ("service", (k.A_ZUSTAND, k.W_SERVICE, 0))]
    liste += [(f"spuelt{P | n}", (k.A_ZUSTAND, k.W_SPUELT, P | n)) for n in (0, K, D, K | D)]
    liste += [(f"pumpe{P | n}", (k.A_ZUSTAND, k.W_PUMPE, P | n)) for n in (0, K, D, K | D)]
    for s in range(100):
        liste += [(f"bezug{p | n}_{s}", (k.A_BEZUG, 0, p | n, s)) for p in (0, P) for n in (0, K, D, K | D)]
        liste += [(f"ende_{s}", (k.A_ENDE, 0, 0, s))]
    bilder = [(n, k.zeichne(*a)) for n, a in liste]
    # Gewicht im Bezug: nur die Punkte, die zum Bild mit der Zeit dazukommen
    zeit = k.zeichne(k.A_BEZUG)
    bilder += [(f"gramm_{g}", bytes(a & ~b for a, b in zip(k.zeichne(k.A_BEZUG, gramm=g), zeit))) for g in range(195)]
    W, H, spalten = k.BREITE, k.SEITEN * 8, 16
    bogen = Image.new("1", (spalten * W, -(-len(bilder) // spalten) * H), 0)
    for i, (_, f) in enumerate(bilder):
        ox, oy = (i % spalten) * W, (i // spalten) * H
        for y in range(H):
            for x in range(W):
                if f[y // 8 * W + x] >> (y % 8) & 1:
                    bogen.putpixel((ox + x, oy + y), 1)
    b = io.BytesIO()
    bogen.save(b, "PNG", optimize=True)
    erg["mini.png"] = b.getvalue()
    return {"breite": W, "hoehe": H, "spalten": spalten, "links": k.ERSTE_SPALTE, "bilder": {n: i for i, (n, _) in enumerate(bilder)}}


def bauen() -> dict:
    erg: dict = {}
    daten = grosses_display(erg)
    with tempfile.TemporaryDirectory() as bau:
        daten["mini"] = kleines_display(erg, bau)
    erg["daten.json"] = (json.dumps(daten, ensure_ascii=False, separators=(",", ":")) + "\n").encode()
    erg["index.html"] = (HIER / "display_index.html").read_bytes()
    erg["display.js"] = (HIER / "display_app.js").read_bytes()
    return erg


def gleich(name: str, a: bytes, b: bytes) -> bool:
    if name.endswith((".png", ".webp")):     # Bildpunkte vergleichen, die Bytes hängen von der Bibliotheksversion ab
        x, y = Image.open(io.BytesIO(a)).convert("RGB"), Image.open(io.BytesIO(b)).convert("RGB")
        return x.size == y.size and x.tobytes() == y.tobytes()
    return a == b


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--pruefen", action="store_true")
    ap.add_argument("--ziel", type=Path, default=ZIEL)
    a = ap.parse_args()
    erg = bauen()
    if a.pruefen:
        da = {p.name for p in a.ziel.iterdir() if not p.name.startswith(".")} if a.ziel.is_dir() else set()
        falsch = sorted((da ^ set(erg)) | {n for n in da & set(erg) if not gleich(n, erg[n], (a.ziel / n).read_bytes())})
        if falsch:
            print("Die Demo passt nicht zum Quellstand:", ", ".join(falsch), "\nNeu erzeugen: python3 werkzeuge/demo/display_bauen.py")
            return 1
        print("Die Demo passt zum Quellstand.")
        return 0
    if a.ziel.exists():
        shutil.rmtree(a.ziel)
    a.ziel.mkdir(parents=True)
    for n, inhalt in erg.items():
        (a.ziel / n).write_bytes(inhalt)
    print(f"{a.ziel}: {len(erg)} Dateien, {sum(map(len, erg.values())) / 1e6:.2f} MB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
