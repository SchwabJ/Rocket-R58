#!/usr/bin/env python3
"""Laufzeittexte in der Schrift der Oberfläche (Montserrat, geglättet wie die festen Texte der Seitenbilder).

Die Textfelder des Displays (Typ 0x11) können nur 1-Bit-Schriften, daneben sehen die festen Texte anders aus. Deshalb setzt der ESP
Rezeptnamen, Werte und Zeiten Zeichen für Zeichen: Jedes Zeichen ist ein Bildchen in 23_glyphen.BIN, das Element „Basisgrafik“ (Typ 0x21,
T5L-Leitfaden V2.8 §7.22, DGUS V4.3 §8.4.2) setzt mit dem Befehl 0x1707 beliebig viele davon: je Zeichen x, y, Icon-Nummer.

    Icon 0                          ein Punkt in Grundfarbe: Ein Paket aus Nullen zeichnet nichts Sichtbares
    Icon 1 + 224 · Stil + Code − 32  das Zeichen, Lücken in der Kodierung ebenfalls als Punkt

Das Display zeichnet diese Icons transparent (T5L-Leitfaden §7.3.16, DGUS V4.3 §8.4.2 „display mode is transparent“): Sie decken nichts
zu. Die Leiste der Hauptseite mit „Shots“ muss die eingebaute zudecken und ist deshalb kein Icon, sondern ein Ausschnitt eines
Seitenbilds: leisten_seite() malt sie in fünf Sprachen untereinander auf Seite LEISTE_SEITE, der Befehl 0x0006 (Copy & Paste) setzt eine
davon deckend auf die Hauptseite. Ebenso die Tasten von „Rezept“, auf denen „✓ Aktiv“ oder „✓ Standard“ steht (KNOEPFE, knopf_seite),
und der Bezug mit Waage: leeres und volles Glas, „Automatik“ und − + (WAAGE_SEITE, waage_seiten).

    Icon ab 1 + 224 · 3              Zeichen für den Bezug mit Waage in eigenen Größen (EXTRA): große Ziffern, „s“ und „g“, grüne Ziffern

Die Datei ist wie eine ICO aufgebaut (je Icon Breite, Höhe, Wortadresse, erstes Pixel), nur beginnen die Pixel gleich hinter den
benutzten Einträgen statt erst nach 256 KB: So passt sie in den einen Block vor Datei 24. Am Gerät bewiesen (Foto).

    glyphen.py [--pruefen]          schreibt die Maße für den ESP: firmware/n/components/n_kern/include/n_glyphen.h"""
from __future__ import annotations

import struct
import sys
from pathlib import Path

from PIL import Image, ImageChops

import dwin_bau as db

# Zeichen wie in n_shots.c: Latin-1, dazu Strich und Sterne auf freien Plätzen
ZUSATZ = {0x80: "–", 0x81: "★", 0x82: "☆"}
CODES = [c for c in range(0x21, 0x7F)] + [0x80] + [c for c in range(0xA1, 0x100) if c not in (0xAD,)]
STILE = {"text": {"g": 17, "f": "text", "fett": True}, "gold": {"g": 17, "f": "kaffee", "fett": True},
         "grau": {"g": 17, "f": "gedaempft", "fett": True}}
# Grau stehen nur eigene Wörter, Datum und Uhrzeit, nie ein Name: Akzente nur klein geschrieben und das À von „À la main“. Das spart 40 KB
NUR_GRAU = [c for c in CODES if c < 0x7F or c == 0x80 or c in (0xB7, 0xC0) or c >= 0xDF]
DATEI, NAME = 23, "23_glyphen.BIN"
AB, JE_STIL = 0x20, 224
STERNE = range(0x83, 0x88)          # fünf Sterne am Stück, 1–5 davon voll: ein Paket statt fünf
STERN_G, STERN_ABSTAND = 16, 17
# Vier Reiter in gleichen Vierteln, wie eine Tableiste am iPhone, statt der eingebauten Leiste mit drei Reitern (Reiter: Mitte)
LEISTE = (("cup", "Maschine", "kaffee"), ("siebtraeger", "Shots", "gedaempft"), ("thermo", "Soll", "gedaempft"), ("menue", "Menü", "gedaempft"))
LEISTE_MITTEN, LEISTE_ALT = (40, 120, 200, 280), {0: 53, 2: 160, 3: 267}
LEISTE_SPRACHEN = ("it", "en", "de", "fr", "sv")            # wie n_sprache
LEISTE_Y, LEISTE_H = 416, 64
# Auffangseite, die nie jemand zeigt: Fehlerseiten beginnen bei 60, die übrigen Nummern stehen in or_anzeige.c und n_anzeige.h, die der
# Original-Software enden bei 24 und 54. Käme sie doch, blieben Pfeil und OK
LEISTE_SEITE = 40
# Dieselbe Leiste, solange die Kessel abgesenkt sind: links statt „Maschine“ und „Shots“ die gefüllte Taste „Aufwärmen“ (
# „es sieht alles aus wie normal“)
GESENKT_SEITE = 44
# Tasten von „Rezept“ (31), auf denen steht, was gilt: Zustand → (Symbol, Text, Reihe, Füllung). Je Zustand eine Auffangseite wie oben, ab
# KNOPF_SEITE. Der Streifen reicht über die ganze Breite und deckt die Taste des Seitenbilds samt Rand
KNOEPFE = {"aktiv": ("check", "Aktiv", 0, "grund"), "wartet": ("uhr", "Nach dem Bezug", 0, "grund"), "standard": ("check", "Standard", 1, "grund")}
KNOPF_SEITE, KNOPF_H, KNOPF_Y = 41, 52, (310, 362, 414)
# Zusätzliche Zeichen für den Bezug mit Waage, hinter den drei Stilen: Name → (Zeichen, Stil)
EXTRA = {"gross": ("0123456789,.\x80", {"g": 58, "f": "text", "fett": 0.6}), "einheit": ("sg", {"g": 28, "f": "gedaempft", "fett": True}),
         "marke": ("0123456789,.", {"g": 17, "f": "bereit", "fett": True})}
# Bezug mit Waage (3): Auffangseiten wie oben. WAAGE_SEITE: alles unter der Zeile „Bezug läuft“ mit leerem Glas und Ziellinie am Ort der
# Seite 3. + 1: dasselbe Glas voll, der ESP kopiert davon so viel, wie in der Tasse ist; darüber leere Fläche zum Zudecken. + 2: je
# Sprache die untere Reihe mit „Automatik“ an und aus. Die Ziellinie steht fest, das Gewicht füllt im Verhältnis zum Ziel
WAAGE_SEITE, WAAGE_AB = 46, 80
GLAS_X, GLAS_B, GLAS_Y, GLAS_LINIE = 50, 220, 206, 239   # schmaler als ohne Waage: Rechts daneben braucht „44,4“ bis zum Rand Luft
REIHE_Y, REIHE_H, REIHE_TEILUNG = 422, 48, 152  # „Automatik“ links, − und + ab x 152
# Geführtes Rückspülen (36, und genauso über 3 und 2): Auffangseiten wie oben, aber erst hinter den Fehlerseiten (60 + Nummer, höchstens 88).
# SPUEL_SEITE: je Anweisung ein Bild, drei untereinander; wo eine Zahl steht, gibt es keins. SPUEL_TEXT: je Sprache und Anweisung ein
# Streifen, zehn untereinander. SPUEL_KNOPF: je Sprache „Start“ und „Weiter“. SPUEL_ZAHL: große Sekunden 1 bis 10, zwei nebeneinander.
# SPUEL_STAND: die beiden Zähler von 36 nach 0 bis 10 Durchgängen, nebeneinander auf SPUEL_SEITE + 1. Eine Kopie der Seite 36 bringt nur ihr
# Seitenbild mit, nicht die Ziffern darüber. 16 breit und im Raster der 8 × 8 Punkte, damit im JPEG keine Spalte in die nächste läuft
SPUEL = {"hoch": ("hoch", "Hebel hoch"), "runter": ("runter", "Hebel runter"), "sieb": ("siebtraeger", "Sieb ausspülen"),
         "fertig": ("check", "Fertig"), "pause": (None, "Pause"), "spuelen": (None, "Spülen")}
SPUEL_SEITE, SPUEL_TEXT, SPUEL_KNOPF, SPUEL_ZAHL = 92, 94, 97, 98
SPUEL_ZAHL_B, SPUEL_ZAHL_H = 160, 96
SPUEL_STAND_X, SPUEL_STAND_Y, SPUEL_STAND_B, SPUEL_STAND_H, SPUEL_STAND_AB = 256, 304, 16, 80, 160    # Ort auf 36, Größe, Ort auf der Quellseite
SPUEL_ZIFFERN = ((260, 309), (260, 357))        # „Mit Reiniger“ und „Klar“, esp_sp_reiniger und esp_sp_klar
SPUEL_B, SPUEL_H, SPUEL_G, SPUEL_BREIT = 160, 48, 34, 288       # Höhe Bild und Streifen, Schriftgröße und größte Breite
SPUEL_KNOEPFE = ("Start", "Weiter")
# Geführter Kaffee nach Brew Ratio (n_shots.c, liegt über Seite 26). BRAU_SEITE: Grund mit Pfeil, Titel und Linie. BRAU_BILD: Waage und Mühle
# untereinander wie SPUEL_SEITE. BRAU_TEXTE: je Sprache und Anweisung ein Streifen, zwölf je
# Seite. BRAU_ZAHL: Ziffern und Komma für das Gewicht; der ESP kopiert von jeder nur so viel, wie sie breit ist
BRAU = {"waage": "Waage startet", "auflegen": "Auflegen", "mahlen": "Mahlen", "wiegen": "Kaffee wiegen", "wenig": "Zu wenig", "viel": "Zu viel",
        "fehlt": "Waage fehlt"}
BRAU_SEITE, BRAU_BILD, BRAU_TEXTE, BRAU_ZAHL = 45, 49, (50, 89, 90), 91
BRAU_H, BRAU_JE = 40, 12                        # Höhe eines Streifens, Streifen je Seite
# Hauptseite mit „Start“: je Sprache (wie LEISTE_SPRACHEN) die Reihe aus „Ein/Aus“ und „Start“, (Seite, y) unter den Bildern und Ziffern. Sie
# deckt „Ein/Aus“ in der Mitte ganz zu. HAUPT_ORT im Raster der 8 × 8 Punkte
HAUPT_X, HAUPT_Y, HAUPT_B, HAUPT_H, HAUPT_AUS_B, HAUPT_START_X = 20, 348, 280, 56, 84, 114
HAUPT_ORT = ((BRAU_BILD, 320), (BRAU_BILD, 376), (BRAU_ZAHL, 288), (BRAU_ZAHL, 344), (BRAU_ZAHL, 400))
BRAU_ZEICHEN, BRAU_STIL = "0123456789,.", {"g": 92, "f": "kaffee", "fett": True}
BRAU_ZAHL_B, BRAU_ZAHL_H, BRAU_ZAHL_JE, BRAU_ZAHL_LINIE = 64, 96, 5, 72    # Zelle, Zellen je Reihe, Schriftlinie darin
QUELLSEITEN = (LEISTE_SEITE, GESENKT_SEITE, *range(KNOPF_SEITE, KNOPF_SEITE + len(KNOEPFE)), *range(WAAGE_SEITE, WAAGE_SEITE + 3),
               *range(SPUEL_SEITE, SPUEL_ZAHL + 1), BRAU_SEITE, BRAU_BILD, *BRAU_TEXTE, BRAU_ZAHL)
MASSE = Path(__file__).resolve().parents[1] / "n/components/n_kern/include/n_glyphen.h"
RAND = 4
SCHWACH = 0.35


def zeichen(code: int) -> str:
    return ZUSATZ.get(code) or bytes([code]).decode("latin-1")


def _vorschub(t: str, stil: dict) -> float:
    return db.schrift(stil["g"] * db.S).getlength(t) / db.S


def _sterne(cfg: dict, code: int, stil: dict) -> tuple[Image.Image, int, int, float]:
    voll = [code == 0x81] if code in (0x81, 0x82) else [i <= code - STERNE.start for i in range(5)]
    w = STERN_ABSTAND * (len(voll) - 1) + STERN_G
    lw = db.Leinwand(cfg, w, STERN_G, "grund")
    for i, v in enumerate(voll):
        lw.symbol("stern_voll" if v else "stern", i * STERN_ABSTAND, 0, STERN_G, stil["f"], 1.8)
    return lw.bild(), 0, -14, w + 1.0


def bild(cfg: dict, code: int, stil: dict, wie: tuple | None = None) -> tuple[Image.Image, int, int, float]:
    """(Bildchen, dx, dy, Vorschub): auf die Tinte beschnitten, dx/dy ab Schreibmarke auf der Schriftlinie. wie: Ausschnitt
    desselben Zeichens in einem anderen Stil übernehmen"""
    if code in (0x81, 0x82) or code in STERNE:
        return _sterne(cfg, code, stil)
    g = stil["g"]
    w, h, x0, y0 = 2 * g + 2 * RAND, 2 * g, RAND + 2, round(1.4 * g)
    lw, leer = db.Leinwand(cfg, w, h, "grund"), db.Leinwand(cfg, w, h, "grund").bild()
    lw.laeufe([{**stil, "t": zeichen(code)}], x0, y0)
    im = lw.bild()
    if wie:
        (w, h), dx, dy, vor = wie[0].size, *wie[1:]
        return im.crop((x0 + dx, y0 + dy, x0 + dx + w, y0 + dy + h)), dx, dy, vor
    unterschied = ImageChops.difference(im, leer)
    kasten = unterschied.getbbox()
    if not kasten or kasten[0] == 0 or kasten[1] == 0 or kasten[2] == w or kasten[3] == h:
        raise ValueError(f"Zeichen {code:#04x} passt nicht in seine Zelle: {kasten}")
    # Fast unsichtbare Randspalten weg: Manche Bildchen decken ihren Rand (erster Punkt ein Hauch von Schrift) und schnitten sonst den Nachbarn an
    l, o, r, u = kasten
    grau = unterschied.convert("L")
    schwach = SCHWACH * grau.getextrema()[1]
    while r - l > 1 and grau.crop((l, o, l + 1, u)).getextrema()[1] < schwach:
        l += 1
    while r - l > 1 and grau.crop((r - 1, o, r, u)).getextrema()[1] < schwach:
        r -= 1
    kasten = l, o, r, u
    return im.crop(kasten), kasten[0] - x0, kasten[1] - y0, _vorschub(zeichen(code), stil)


def saetze(cfg: dict) -> dict[str, dict[int, tuple]]:
    """Alle Zeichen in allen Stilen. Maße und Lage sind in jedem Stil gleich (nur die Farbe ist anders), der ESP hat eine Tafel"""
    erg = {}
    for s, stil in STILE.items():
        erg[s] = {c: bild(cfg, c, stil, (erg.get("text") or {}).get(c)) for c in (NUR_GRAU if s == "grau" else (*CODES, 0x81, 0x82, *STERNE))}
    return erg


def _leiste_malen(cfg: dict, sprache: str, eintraege) -> Image.Image:
    """Der Streifen ab LEISTE_Y, wie g_leiste in protokoll/dwin_rocket.yaml. eintraege: ((Symbol, Wort, Farbe), Mitte). Gemalt auf der
    ganzen Seite, damit auch Trennlinie und Kantenglättung genau die der eingebauten Leiste sind"""
    lw = db.Leinwand(cfg, 320, 480, "grund")
    lw.rechteck(0, LEISTE_Y, 320, LEISTE_H, 0, "leiste_grund")
    lw.linie(0, LEISTE_Y, 319, LEISTE_Y, "trenner")
    for (symbol, text, f), x in eintraege:
        lw.symbol(symbol, x - 13, LEISTE_Y + 9, 26, f)
        lw.laeufe([{"t": wort(cfg, text, sprache), "g": 14, "f": f, "fett": True}], x, LEISTE_Y + 51, "m")
    return lw.bild().crop((0, LEISTE_Y, 320, LEISTE_Y + LEISTE_H))


def leisten_seite(cfg: dict, seite: Image.Image) -> Image.Image:
    """Das Bild der Seite LEISTE_SEITE: je Sprache die Leiste mit vier Reitern, untereinander ab y 0"""
    im = seite.copy()
    for i, s in enumerate(LEISTE_SPRACHEN):
        im.paste(_leiste_malen(cfg, s, zip(LEISTE, LEISTE_MITTEN)), (0, LEISTE_H * i))
    return im


def gesenkt_seite(cfg: dict, seite: Image.Image) -> Image.Image:
    """Das Bild der Seite GESENKT_SEITE: je Sprache „Ein/Aus“ und „Aufwärmen“, untereinander ab y 0"""
    im = seite.copy()
    for i, s in enumerate(LEISTE_SPRACHEN):
        im.paste(_haupt_reihe(cfg, s, "Aufwärmen"), (HAUPT_X, HAUPT_H * i))
    return im


def wort(cfg: dict, text: str, sprache: str) -> str:
    t = cfg["_sprache"]["texte"][text]
    return text if sprache == "de" or t == "gleich" else t[sprache]


def _knopf_malen(cfg: dict, sprache: str, zustand: str) -> Image.Image:
    """Der Streifen einer Taste von „Rezept“ (31) in einem Zustand, gemalt an ihrem Ort und ausgeschnitten. „kaffee“ gefüllt fragt
    nach, sonst sagt der goldene Rand: gilt"""
    symbol, text, reihe, fuellung = KNOEPFE[zustand]
    lw, y = db.Leinwand(cfg, 320, 480, "grund"), KNOPF_Y[reihe]
    farbe = "dunkel" if fuellung == "kaffee" else "kaffee"
    lw.rechteck(20, y + 2, 280, 46, 23, fuellung, None if fuellung == "kaffee" else "kaffee", 0 if fuellung == "kaffee" else 2)
    lauf = [{"t": wort(cfg, text, sprache), "g": 17, "f": farbe, "fett": True}]
    breit, platz = lw.lauf_breite(lauf), 28 if symbol else 0
    links = 160 - (breit + platz) / 2
    if symbol:
        lw.symbol(symbol, round(links), y + 15, 20, farbe, 2.4)
    lw.laeufe(lauf, links + platz, y + 32)
    return lw.bild().crop((0, y, 320, y + KNOPF_H))


def knopf_seite(cfg: dict, zustand: str, seite: Image.Image) -> Image.Image:
    """Das Bild der Seite KNOPF_SEITE + Platz des Zustands: je Sprache die Taste, untereinander ab y 0"""
    im = seite.copy()
    for i, s in enumerate(LEISTE_SPRACHEN):
        im.paste(_knopf_malen(cfg, s, zustand), (0, KNOPF_H * i))
    return im


def _glas(cfg: dict, voll: bool) -> Image.Image:
    """Das Shot-Glas der Seite 3 leer oder voll, mit der gestrichelten Ziellinie auf GLAS_LINIE"""
    satz = {**cfg["iconsaetze"]["g_tasse"]}
    schmaler, h = satz["zelle"][0] - GLAS_B, satz["zelle"][1]
    satz["zelle"] = [GLAS_B, h]
    im = db.icon_fuellstand(cfg, {**satz, "art": "fuellstand", "stufen": 1, "fuellung": [[0, satz["fuellung"]], [1, satz["fuellung"]]],
                                  "glanz": {"oben": 0, **satz["glanz"]}}, {"stufe": int(voll)})
    linie = cfg["iconsaetze"]["g_ziel_linie"]
    farben = [tuple(round(c) for c in db.farbe(cfg, linie[n])) for n in ("ziel", "innen")]
    for x in range(linie["zelle"][0] - schmaler):
        an = (x + linie["einzug"]) % (linie["strich"] + linie["luecke"]) < linie["strich"]
        im.paste(farben[0 if an else 1], (4 + x, GLAS_LINIE - 1 - GLAS_Y, 5 + x, GLAS_LINIE + 1 - GLAS_Y))
    assert h == 196
    return im


def _reihe_malen(cfg: dict, sprache: str, an: bool) -> Image.Image:
    """Der Streifen ab REIHE_Y: „✓ Automatik“ (an: Kaffeefarbe, aus: grau ohne Haken), daneben − und + wie auf den Unterseiten"""
    lw, y = db.Leinwand(cfg, 320, 480, "grund"), REIHE_Y + 6
    lw.rechteck(20, y, 126, 36, 18, "grund", "kaffee" if an else "knopfrand", 2)
    lauf = [{"t": wort(cfg, "Automatik", sprache), "g": 15.5, "f": "kaffee" if an else "gedaempft", "fett": True}]
    breit, platz = lw.lauf_breite(lauf), 19 if an else 0
    links = 83 - (breit + platz) / 2
    if an:
        lw.symbol("check", round(links) - 1, y + 10, 16, "kaffee", 2.2)
    lw.laeufe(lauf, links + platz, y + 23.5)
    for x, zeichen_ in ((156, "minus"), (264, "plus")):
        lw.rechteck(x, y, 36, 36, 18, "grund", "knopfrand", 2)
        lw.symbol(zeichen_, x + 9, y + 9, 18, "text", 2.0)
    return lw.bild().crop((0, REIHE_Y, 320, REIHE_Y + REIHE_H))


def waage_seiten(cfg: dict) -> dict[int, Image.Image]:
    """Die drei Seiten ab WAAGE_SEITE"""
    seiten = [db.Leinwand(cfg, 320, 480, "grund").bild() for _ in range(3)]
    for im, voll in zip(seiten, (False, True)):
        im.paste(_glas(cfg, voll), (GLAS_X, GLAS_Y))
    for i, s in enumerate(LEISTE_SPRACHEN):
        for aus in (0, 1):
            seiten[2].paste(_reihe_malen(cfg, s, not aus), (0, REIHE_H * (2 * i + aus)))
    return {WAAGE_SEITE + i: im for i, im in enumerate(seiten)}


def _spuel_bild(cfg: dict, symbol: str) -> Image.Image:
    lw = db.Leinwand(cfg, 320, 480, "grund")
    lw.symbol(symbol, 160 - 52, 28, 104, "kaffee", 1.7)
    return lw.bild().crop((0, 0, 320, SPUEL_B))


def _spuel_text(cfg: dict, text: str, sprache: str) -> Image.Image:
    """Eine Anweisung, groß und mittig; zu lange in kleinerer Schrift"""
    lw, g = db.Leinwand(cfg, 320, 480, "grund"), SPUEL_G
    while lw.lauf_breite([{"t": wort(cfg, text, sprache), "g": g, "fett": True}]) > SPUEL_BREIT:
        g -= 1
    lw.laeufe([{"t": wort(cfg, text, sprache), "g": g, "f": "text", "fett": True}], 160, 35, "m")
    return lw.bild().crop((0, 0, 320, SPUEL_H))


def _spuel_knopf(cfg: dict, text: str, sprache: str) -> Image.Image:
    lw = db.Leinwand(cfg, 320, 480, "grund")
    lw.rechteck(20, 1, 280, 46, 23, "kaffee")
    lw.laeufe([{"t": wort(cfg, text, sprache), "g": 17, "f": "dunkel", "fett": True}], 160, 30, "m")
    return lw.bild().crop((0, 0, 320, SPUEL_H))


def _spuel_zahl(cfg: dict, n: int) -> Image.Image:
    lw = db.Leinwand(cfg, 320, 480, "grund")
    lw.laeufe([{"t": str(n), "g": 112, "f": "kaffee", "fett": True}], SPUEL_ZAHL_B // 2, 88, "m")
    return lw.bild().crop((0, 0, SPUEL_ZAHL_B, SPUEL_ZAHL_H))


def spuel_worte(was: str, sprache: str) -> dict[int, int]:
    """Anweisung auf Seite 36 für die Vorschau (n_anzeige_wartung.c)"""
    i = list(SPUEL).index(was)
    n, b = len(SPUEL) * LEISTE_SPRACHEN.index(sprache) + i, SPUEL_B * (i % 3)
    t = SPUEL_H * (n % 10)
    return {0x3130 + k: w for k, w in enumerate((6, 2, SPUEL_SEITE + i // 3, 0, b, 319, b + SPUEL_B - 1, 0, 64,
                                                  SPUEL_TEXT + n // 10, 0, t, 319, t + SPUEL_H - 1, 0, 64 + SPUEL_B, 0xFF00))}


def _spuel_stand(cfg: dict, grund: Image.Image, n: int) -> Image.Image:
    """Der Ausschnitt mit beiden Zählern nach n Durchgängen. grund: das Seitenbild von 36"""
    ziffern, index = db.icons_bauen(cfg, ["esp_ziffer"])
    im = grund.copy()
    for ort, z in zip(SPUEL_ZIFFERN, (min(n, 5), max(n - 5, 0))):
        im.paste(ziffern[index["esp_ziffer"]["erstes"] + z], ort)
    return im.crop((SPUEL_STAND_X, SPUEL_STAND_Y, SPUEL_STAND_X + SPUEL_STAND_B, SPUEL_STAND_Y + SPUEL_STAND_H))


def spuel_seiten(cfg: dict, grund: Image.Image) -> dict[int, Image.Image]:
    """Die Seiten ab SPUEL_SEITE. grund: das Seitenbild von 36"""
    seiten = {s: db.Leinwand(cfg, 320, 480, "grund").bild() for s in range(SPUEL_SEITE, SPUEL_ZAHL + 1)}
    for n in range(1, 11):
        seiten[SPUEL_ZAHL].paste(_spuel_zahl(cfg, n), (SPUEL_ZAHL_B * ((n - 1) % 2), SPUEL_ZAHL_H * ((n - 1) // 2)))
    for n in range(11):
        seiten[SPUEL_SEITE + 1].paste(_spuel_stand(cfg, grund, n), (SPUEL_STAND_B * n, SPUEL_STAND_AB))
    for i, (symbol, _) in enumerate(SPUEL.values()):
        if symbol:
            seiten[SPUEL_SEITE + i // 3].paste(_spuel_bild(cfg, symbol), (0, SPUEL_B * (i % 3)))
    for i, s in enumerate(LEISTE_SPRACHEN):
        for j, (_, text) in enumerate(SPUEL.values()):
            n = len(SPUEL) * i + j
            seiten[SPUEL_TEXT + n // 10].paste(_spuel_text(cfg, text, s), (0, SPUEL_H * (n % 10)))
        for j, text in enumerate(SPUEL_KNOEPFE):
            seiten[SPUEL_KNOPF].paste(_spuel_knopf(cfg, text, s), (0, SPUEL_H * (2 * i + j)))
    return seiten


def _brau_grund(cfg: dict) -> Image.Image:
    lw = db.Leinwand(cfg, 320, 480, "grund")
    lw.symbol("zurueck", 20, 20, 24, "text", 1.8)
    lw.laeufe([{"t": "Brew Ratio", "g": 18, "f": "text", "fett": True}], 160, 40, "m")
    lw.linie(20, 344, 299, 344)
    return lw.bild()


def _haupt_reihe(cfg: dict, sprache: str, text: str = "Start") -> Image.Image:
    lw, lauf = db.Leinwand(cfg, 320, 480, "grund"), {"t": wort(cfg, text, sprache), "g": 22, "f": "dunkel", "fett": True}
    x, y, h, breit = HAUPT_X, HAUPT_Y, HAUPT_H, HAUPT_X + HAUPT_B - HAUPT_START_X
    lw.rechteck(x, y, HAUPT_AUS_B, h, h // 2, "kachel", "knopfrand", 2)       # wie auf Seite 2 (dwin_rocket_eigen.yaml), nur schmaler
    lw.symbol("power", x + HAUPT_AUS_B // 2 - 15, y + h // 2 - 15, 30, "text", 2.2)
    lw.rechteck(HAUPT_START_X, y, breit, h, h // 2, "kaffee")
    while lw.lauf_breite([lauf]) > breit - 32:
        lauf["g"] -= .5
    lw.laeufe([lauf], HAUPT_START_X + breit / 2, y + 36, "m")
    return lw.bild().crop((x, y, x + HAUPT_B, y + h))


def brau_ziffer(cfg: dict, z: str) -> tuple[Image.Image, int, int]:
    """(Zelle, Ort der Tinte in der Zelle, ihre Breite)"""
    im, dx, dy, _ = bild(cfg, ord(z), BRAU_STIL)
    zelle = db.Leinwand(cfg, BRAU_ZAHL_B, BRAU_ZAHL_H, "grund").bild()
    if im.width > BRAU_ZAHL_B or BRAU_ZAHL_LINIE + dy < 0 or BRAU_ZAHL_LINIE + dy + im.height > BRAU_ZAHL_H:
        raise ValueError(f"„{z}“ passt nicht in seine Zelle")
    zelle.paste(im, (0, BRAU_ZAHL_LINIE + dy))
    return zelle, dx, im.width


def brau_seiten(cfg: dict) -> dict[int, Image.Image]:
    seiten = {s: db.Leinwand(cfg, 320, 480, "grund").bild() for s in (BRAU_BILD, *BRAU_TEXTE, BRAU_ZAHL)}
    seiten[BRAU_SEITE] = _brau_grund(cfg)
    for i, symbol in enumerate(("waage", "muehle")):
        seiten[BRAU_BILD].paste(_spuel_bild(cfg, symbol), (0, SPUEL_B * i))
    for i, s in enumerate(LEISTE_SPRACHEN):
        seiten[HAUPT_ORT[i][0]].paste(_haupt_reihe(cfg, s), (HAUPT_X, HAUPT_ORT[i][1]))
        for j, text in enumerate(BRAU.values()):
            n = len(BRAU) * i + j
            seiten[BRAU_TEXTE[n // BRAU_JE]].paste(_spuel_text(cfg, text, s).crop((0, 6, 320, 6 + BRAU_H)), (0, BRAU_H * (n % BRAU_JE)))
    for i, z in enumerate(BRAU_ZEICHEN):
        seiten[BRAU_ZAHL].paste(brau_ziffer(cfg, z)[0], (BRAU_ZAHL_B * (i % BRAU_ZAHL_JE), BRAU_ZAHL_H * (i // BRAU_ZAHL_JE)))
    return seiten


def quellseiten(cfg: dict, bilder: dict) -> dict[int, Image.Image]:
    """Alle Seiten, von denen das Display nur kopiert. bilder: ihre Bilder als Auffangseiten"""
    return {LEISTE_SEITE: leisten_seite(cfg, bilder[LEISTE_SEITE]), GESENKT_SEITE: gesenkt_seite(cfg, bilder[GESENKT_SEITE]),
            **{KNOPF_SEITE + i: knopf_seite(cfg, z, bilder[KNOPF_SEITE + i]) for i, z in enumerate(KNOEPFE)}, **waage_seiten(cfg), **spuel_seiten(cfg, bilder[36]),
            **brau_seiten(cfg)}


def extra(cfg: dict) -> list[tuple]:
    """Die Zeichen aus EXTRA der Reihe nach, wie bild()"""
    return [bild(cfg, ord(t), stil) for texte, stil in EXTRA.values() for t in texte]


def icons(cfg: dict) -> list[Image.Image]:
    satz, leer = saetze(cfg), db.Leinwand(cfg, 1, 1, "grund").bild()
    return [leer] + [satz[s][c][0] if c in satz[s] else leer for s in STILE for c in range(AB, AB + JE_STIL)] + [z[0] for z in extra(cfg)]


def datei_bauen(cfg: dict) -> bytes:
    import dwin_t5 as t5   # noqa: PLC0415
    bilder = icons(cfg)
    index, daten, schon = bytearray(8 * len(bilder)), bytearray(), {}
    for i, b in enumerate(bilder):
        px = t5.rgb565(b)
        if (b.size, px) not in schon:
            schon[b.size, px] = (len(index) + len(daten)) // 2
            daten += px
        index[8 * i:8 * i + 8] = bytes(b.size) + schon[b.size, px].to_bytes(4, "big") + px[:2]
    return bytes(index + daten)


def lesen(daten: bytes) -> list[Image.Image]:
    import dwin_pruef as dp   # noqa: PLC0415
    n = int.from_bytes(daten[2:6], "big") * 2 // 8              # die Pixel von Icon 0 stehen gleich hinter dem Index
    erg = []
    for i in range(n):
        w, h, adr = daten[8 * i], daten[8 * i + 1], 2 * int.from_bytes(daten[8 * i + 2:8 * i + 6], "big")
        if not w or not h or adr < 8 * n or adr + 2 * w * h > len(daten) or daten[8 * i + 6:8 * i + 8] != daten[adr:adr + 2]:
            raise ValueError(f"{NAME}: Zeichen {i} liegt außerhalb der Datei")
        erg.append(dp.ico_bild(daten, (w, h, adr)))
    return erg


def tafel() -> list[tuple[int, int, int, int]]:
    """(Breite, dx, dy, Vorschub · 8) je Code ab 0x20, wie der ESP sie hat"""
    import re   # noqa: PLC0415
    return [tuple(map(int, t)) for t in re.findall(r"\{(\d+),(-?\d+),(-?\d+),(\d+)\}", MASSE.read_text())][:JE_STIL]


def setzen(stil: str, text: str, x: int, y: int) -> list[tuple[int, int, int]]:
    """Wie n_shots.c › setzen, linksbündig: (x, y, Icon) je Zeichen"""
    masse_, rueck, erg, frei, x8 = tafel(), {v: k for k, v in ZUSATZ.items()}, [], 0, 8 * x
    for t in text:
        c = (rueck.get(t) or t.encode("latin-1")[0]) - AB
        b, dx, dy, vor = masse_[c]
        if b:
            links = max((x8 + 4) // 8 + dx, frei)
            erg.append((links, y + dy, 1 + JE_STIL * list(STILE).index(stil) + c))
            frei = links + b
        x8 += vor
    return erg


def element(vp: int, kasten: tuple[int, int, int, int] = (0, 0, 319, 479)) -> bytes:
    """Basisgrafik ab vp"""
    return struct.pack(">BB3H4H", 0x5A, 0x21, 0xFFFF, 0x0008, vp, *kasten) + bytes(16)


def masse(cfg: dict) -> str:
    """Die Tafel für den ESP: Breite, Lage zur Schreibmarke auf der Schriftlinie, Vorschub in 1/8 px"""
    satz = saetze(cfg)["text"]
    zeilen = []
    for c in range(AB, AB + JE_STIL):
        b, dx, dy, vor = satz.get(c) or (None, 0, 0, _vorschub(" ", STILE["text"]) if c in (0x20, 0xA0) else 0)
        if vor * 8 > 1023 or not -128 <= dy <= 127:
            raise ValueError(f"Zeichen {c:#04x}: Maße passen nicht in die Tafel")
        zeilen.append(f"{{{b.width if b else 0},{dx},{dy},{round(vor * 8)}}}")
    zusatz, ab = "", 1 + JE_STIL * len(STILE)
    alle = iter(extra(cfg))
    for name, (texte, _) in EXTRA.items():
        werte = ",".join(f"{{{b.width},{dx},{dy},{round(vor * 8)}}}" for b, dx, dy, vor in (next(alle) for _ in texte))
        zusatz += (f"#define NSH_{name.upper()}_AB {ab}\n#define NSH_{name.upper()}_ZEICHEN \"{texte.replace(chr(0x80), chr(92) + 'x80')}\"\n"
                   f"static const nsh_glyphe_t NSH_{name.upper()}[{len(texte)}] = {{{werte}}};\n")
        ab += len(texte)
    reihen = "\n".join("    " + ",".join(zeilen[i:i + 8]) + "," for i in range(0, len(zeilen), 8))
    return ("// Erzeugt von firmware/dwin/glyphen.py, nicht von Hand ändern: Zeichen 0x20–0xFF in 23_glyphen.BIN (Montserrat, 17 px).\n"
            "// 0x80 –, 0x81 ★, 0x82 ☆, 0x83–0x87 fünf Sterne mit 1–5 vollen, sonst Latin-1. b = 0: kein Bild\n"
            "#pragma once\n#include <stdint.h>\n\n"
            "typedef struct { uint8_t b; int8_t dx, dy; uint16_t vor8; } nsh_glyphe_t;    // Breite, Lage zur Schreibmarke, Vorschub in 1/8 px\n"
            f"static const nsh_glyphe_t NSH_GLYPHE[{JE_STIL}] = {{\n{reihen}\n}};\n\n"
            "// Leiste der Hauptseite mit „Shots“: je Sprache ein Streifen über die ganze Breite, untereinander auf dieser Seite\n"
            f"#define NSH_LEISTE_SEITE {LEISTE_SEITE}\n#define NSH_GESENKT_SEITE {GESENKT_SEITE}          // je Sprache „Ein/Aus“ und „Aufwärmen“, wie NSH_HAUPT_ORT\n#define NSH_LEISTE_Y {LEISTE_Y}              // Ort auf der Hauptseite\n#define NSH_LEISTE_H {LEISTE_H}\n\n"
            "// Tasten von „Rezept“ in ihren Zuständen: je Zustand eine Seite, je Sprache ein Streifen, untereinander\n"
            f"#define NSH_KNOPF_SEITE {KNOPF_SEITE}\n#define NSH_KNOPF_H {KNOPF_H}\n"
            f"typedef enum {{ {', '.join('NSH_K_' + z.upper() for z in KNOEPFE)} }} nsh_knopf_t;\n"
            f"#define NSH_KNOPF_Y {{{', '.join(str(KNOPF_Y[r]) for _, _, r, _ in KNOEPFE.values())}}}    // Ort auf „Rezept“ je Zustand\n\n"
            "// Bezug mit Waage: Zeichen in eigenen Größen (Icon-Nummer des ersten, Zeichen, Maße) …\n" + zusatz +
            "// … und die Seiten zum Kopieren: Fläche mit leerem Glas (ab y NSH_WAAGE_AB am Ort der Seite 3), + 1 volles Glas, + 2 die Reihe mit\n"
            "// „Automatik“ (links) und − + (ab x NSH_REIHE_TEILUNG), je Sprache an und aus untereinander\n"
            f"#define NSH_WAAGE_SEITE {WAAGE_SEITE}\n#define NSH_WAAGE_AB {WAAGE_AB}\n"
            f"#define NSH_GLAS_X {GLAS_X}\n#define NSH_GLAS_Y {GLAS_Y}\n#define NSH_GLAS_B {GLAS_B}\n#define NSH_GLAS_H 196\n"
            f"#define NSH_GLAS_LINIE {GLAS_LINIE}          // so hoch steht das Zielgewicht\n"
            f"#define NSH_REIHE_Y {REIHE_Y}\n#define NSH_REIHE_H {REIHE_H}\n#define NSH_REIHE_TEILUNG {REIHE_TEILUNG}\n\n"
            "// Geführtes Rückspülen: je Anweisung ein Bild (drei je Seite), je Sprache und Anweisung ein Streifen (zehn je Seite), je Sprache\n"
            "// die Tasten „Start“ und „Weiter“. STAND: beide Zähler von 36 nach 0 bis 10 Durchgängen, nebeneinander ab y STAND_AB auf der zweiten Seite\n"
            f"typedef enum {{ {', '.join('NSH_SP_' + z.upper() for z in SPUEL)}, NSH_SP_N }} nsh_spuel_t;\n"
            f"#define NSH_SPUEL_SEITE {SPUEL_SEITE}\n#define NSH_SPUEL_B {SPUEL_B}\n#define NSH_SPUEL_TEXT {SPUEL_TEXT}\n"
            f"#define NSH_SPUEL_H {SPUEL_H}\n#define NSH_SPUEL_KNOPF {SPUEL_KNOPF}\n"
            f"#define NSH_SPUEL_ZAHL {SPUEL_ZAHL}\n#define NSH_SPUEL_ZAHL_B {SPUEL_ZAHL_B}\n#define NSH_SPUEL_ZAHL_H {SPUEL_ZAHL_H}\n"
            + "".join(f"#define NSH_SPUEL_STAND_{k} {v}\n" for k, v in (("X", SPUEL_STAND_X), ("Y", SPUEL_STAND_Y), ("B", SPUEL_STAND_B), ("H", SPUEL_STAND_H), ("AB", SPUEL_STAND_AB)))
            + "\n// Geführter Kaffee: Grund, Bilder (Waage, Mühle) mit den Tasten „Start“ darunter, Anweisungen je Sprache, Ziffern für das Gewicht\n"
            f"typedef enum {{ {', '.join('NSH_BR_' + z.upper() for z in BRAU)}, NSH_BR_N }} nsh_brau_t;\n"
            f"#define NSH_BRAU_SEITE {BRAU_SEITE}\n#define NSH_BRAU_BILD {BRAU_BILD}\n#define NSH_BRAU_TEXTE {{{', '.join(map(str, BRAU_TEXTE))}}}\n"
            f"#define NSH_BRAU_H {BRAU_H}\n#define NSH_BRAU_JE {BRAU_JE}\n"
            f"#define NSH_HAUPT_X {HAUPT_X}\n#define NSH_HAUPT_Y {HAUPT_Y}\n#define NSH_HAUPT_B {HAUPT_B}\n#define NSH_HAUPT_H {HAUPT_H}\n"
            f"#define NSH_HAUPT_ORT {{{', '.join(f'{{{a}, {b}}}' for a, b in HAUPT_ORT)}}}      // je Sprache Seite und y\n"
            f"#define NSH_BRAU_ZAHL {BRAU_ZAHL}\n#define NSH_BRAU_ZAHL_B {BRAU_ZAHL_B}\n#define NSH_BRAU_ZAHL_H {BRAU_ZAHL_H}\n"
            f"#define NSH_BRAU_ZAHL_JE {BRAU_ZAHL_JE}\n#define NSH_BRAU_ZAHL_LINIE {BRAU_ZAHL_LINIE}\n#define NSH_BRAU_ZEICHEN \"{BRAU_ZEICHEN}\"\n"
            f"static const nsh_glyphe_t NSH_BRAU_ZIFFER[{len(BRAU_ZEICHEN)}] = {{"
            + ",".join(f"{{{b.width},{dx},{dy},{round(vor * 8)}}}" for b, dx, dy, vor in (bild(cfg, ord(z), BRAU_STIL) for z in BRAU_ZEICHEN)) + "};\n")


def quelle_cfg() -> dict:
    import dwin_rocket_bau as rb   # noqa: PLC0415
    r = rb.t5_quelle(db.laden(Path(__file__).resolve().parents[2] / "protokoll/dwin_rocket_eigen.yaml"))
    return {**rb.aussehen_cfg(r, "B", db.laden(db.YAML)), "_sprache": r["t5"]["sprache"]}


def main() -> int:
    text = masse(quelle_cfg())
    if sys.argv[1:] == ["--pruefen"]:
        if MASSE.read_text() != text:
            print(f"{MASSE.name} ist veraltet: firmware/dwin/glyphen.py laufen lassen", file=sys.stderr)
            return 1
        return 0
    MASSE.write_text(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
