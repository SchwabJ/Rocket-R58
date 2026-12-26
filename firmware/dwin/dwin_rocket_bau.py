#!/usr/bin/env python3
"""Erzeugt den DWIN-Satz direkt an der Rocket-Hauptplatine (ohne ESP) aus protokoll/dwin_rocket.yaml.

    python3 firmware/dwin/dwin_bau.py --quelle protokoll/dwin_rocket.yaml [--aussehen A|B|C|alle] [--ziel <ordner>]
    python3 firmware/dwin/dwin_bau.py --quelle protokoll/dwin_rocket.yaml --chip t5 [--drehung 0|90|beide]
        (DWIN T5: rocket/B_T5 und rocket/B_T5_quer mit BMP und ICO, keine CFG; Abschnitt „DWIN T5“ unten)

Ergebnis je Aussehen (Standard firmware/dwin/rocket/<A|B|C>):
  DWIN_SET/   13TouchFile.bin, 14ShowFile.bin, 22_Config.bin, T5LCFG.CFG, 32.ICL (Seiten 0–seiten_bis), 48.ICL (Icons)
  vorschau/   jede Vorschau aus dwin_rocket.yaml › vorschau, gerechnet aus den gebauten Dateien mit den Werten eines
              Mitschnitt-Zeitpunkts (Seitenbild, darüber die Icons wie das Display sie wählt)

Zeichnen, Icons, ICL und Dateiformate kommen aus dwin_bau.py (ein Generator, zwei Quellen). Hier steht nur, was der
Rocket-Satz anders macht: feste VPs mit Versatz (v_min), Tasten mit Folgeseite, Auffangseiten, Farbrollen.
"""
from __future__ import annotations

import math
import copy
import hashlib
import io
import re
import struct
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFilter

import dwin_bau as db
import glyphen
import rocket_mitschnitt as rm
import seitenbild
from dwin_t5 import (  # noqa: F401 – auch für Tests, die den Satz über dieses Modul lesen
    BREITE, HOEHE, ICO_KOPF, ICON_MAX, T5_DATEIEN, anfangswert, auf_565, bmp_bytes, dither_565, drehen, elemente_bauen,
    ico_aufteilen, ico_bauen, ico_packen, kacheln_bauen, kontaktbogen, rendern, rgb565, schreiben, stufe5, stufe6, t5_satz_lesen, voll5, voll6)

HIER = db.HIER
PROJEKT = db.PROJEKT
QUELLE = PROJEKT / "protokoll" / "dwin_rocket.yaml"
ZIEL = HIER / "rocket"
KONTAKTBOGEN = PROJEKT / "docs" / "oberflaeche" / "2026-12-20-rocket-direkt"
KOPF_H = 64
REIHE_H = 52
PROJEKT_DATEIEN = re.compile(r"^(13TouchFile\.bin|14ShowFile\.bin|22_Config\.bin|T5LCFG\.CFG|\d+\.ICL)$")
_MIX = re.compile(r"mix\((\w+),\s*(\w+),\s*([\d.]+)\)")


# ---------------------------------------------------------------- Aussehen

def _pfad(d: dict, punkt: str):
    for k in punkt.split("."):
        d = d[k]
    return d


def _hexrgb(wert: str) -> tuple[int, int, int]:
    w = wert.lstrip("#")
    return tuple(int(w[i:i + 2], 16) for i in (0, 2, 4))


def _aufloesen(obj, schein: dict, schriften: dict):
    """Schein (glimm: g160 …) und Schriften (schrift: versal/ziffern) eines Aussehens in die Werte von dwin_bau."""
    if isinstance(obj, list):
        return [_aufloesen(o, schein, schriften) for o in obj]
    if not isinstance(obj, dict):
        return obj
    erg = {}
    for k, v in obj.items():
        if k == "glimm" and isinstance(v, str):
            erg[k] = schein.get(v)
        elif k == "schrift" and v in ("versal", "ziffern"):
            erg[k] = schriften.get(v)
        else:
            erg[k] = _aufloesen(v, schein, schriften)
    return erg


def aussehen_cfg(r: dict, k: str, d: dict) -> dict:
    """cfg im Format von dwin_bau für Aussehen k: Farben aus dwin.yaml (r › aussehen › k › farben) und die Rollen
    dieses Satzes darauf, Icon-Sätze mit den Änderungen des Aussehens, Schein und Schriften aufgelöst."""
    a = r["aussehen"][k]
    basis = dict(_pfad(d, a["farben"]))
    farben = dict(basis)
    for rolle, wert in a["rollen"].items():
        m = _MIX.fullmatch(str(wert))
        try:
            if m:
                farben[rolle] = db._hex(db._mischen(_hexrgb(basis[m.group(1)]), _hexrgb(basis[m.group(2)]),
                                                    float(m.group(3))))
            else:
                farben[rolle] = basis[wert]
        except KeyError as e:
            raise ValueError(f"Aussehen {k}: Rolle {rolle} = {wert}, Farbe {e} fehlt in {a['farben']}") from None
    schein = _pfad(d, a["schein"]) if a.get("schein") else {}
    schriften = a.get("schriften") or {}
    saetze = {n: dict(s) for n, s in r["iconsaetze"].items()}
    for n, s in saetze.items():
        if s.get("vorlage"):
            # Maße und Farben aus dwin.yaml (z. B. crema.iconsaetze.b_glas), nicht kopiert; eine Liste wird der Reihe
            # nach zusammengeführt (Grundsatz, dann die Änderungen von crema), eigene Schlüssel gelten zuletzt
            neu = {}
            for pfad in [s["vorlage"]] if isinstance(s["vorlage"], str) else s["vorlage"]:
                neu.update(_pfad(d, pfad))
            saetze[n] = {**neu, **{k: v for k, v in s.items() if k != "vorlage"}}
    for n, o in (a.get("iconsaetze") or {}).items():
        if n not in saetze:
            raise ValueError(f"Aussehen {k}: Icon-Satz {n} gibt es nicht")
        neu = {**saetze[n], **o}
        if isinstance(saetze[n].get("stil"), dict) and isinstance(o.get("stil"), dict):
            neu["stil"] = {**saetze[n]["stil"], **o["stil"]}
        saetze[n] = neu
    return {"version": r["version"], "farben": farben, "anzeige": r["anzeige"],
            "iconsaetze": _aufloesen(saetze, schein, schriften),
            "_seiten": _aufloesen(r["seiten"], schein, schriften),
            "_bausteine": _aufloesen(r.get("bausteine") or {}, schein, schriften),
            "_auffang": _aufloesen(r["auffang"], schein, schriften),
            "_k": k, "_a": a}


# ---------------------------------------------------------------- Fehler (protokoll.yaml)

def fehler_eintrag(nummer: int) -> dict:
    for f in db.protokoll().get("fehler") or []:
        if f["nummer"] == nummer:
            return f
    raise ValueError(f"Fehler {nummer} fehlt in protokoll.yaml › fehler")


def icon_fehlerblock(cfg: dict, satz: dict, wert: dict) -> Image.Image:
    """Fehler mittig: Titel groß, darunter (nur wenn belegt) die Handlung. Wert fehler: n = Titel und Handlung aus
    protokoll.yaml, sonst Titel aus titel bzw. der Zahl („Fehler 7“)."""
    w, h = satz["zelle"]
    lw = db.Leinwand(cfg, w, h, satz["grund"])
    tun = None
    if wert.get("fehler"):
        f = fehler_eintrag(wert["fehler"])
        titel, tun = f["titel"], f.get("tun")
    elif wert.get("lauf"):
        titel = wert["lauf"][0]["t"]
    else:
        titel = wert.get("titel") or ""
    lt = db._lauf(satz["titel"], {"t": titel})
    zt = db._umbrechen(lw, titel, lt, w - 8)
    th = lt["g"] * 1.25
    lu = db._lauf(satz["tun"], {"t": tun or ""})
    zu = db._umbrechen(lw, tun, lu, w - 8) if tun else []
    zh = satz["zeilenhoehe"]
    hoehe = len(zt) * th + (14 + len(zu) * zh if zu else 0)
    if hoehe > h:
        raise ValueError(f"Fehlerblock „{titel}“ braucht {hoehe:.0f} px, Platz für {h}")
    y = (h - hoehe) / 2
    for z in zt:
        lw.laeufe([{**lt, "t": z}], w / 2, y + lt["g"] * 0.95, "m")
        y += th
    y += 14
    for z in zu:
        lw.laeufe([{**lu, "t": z}], w / 2, y + lu["g"] * 1.0, "m")
        y += zh
    return lw.bild()


def icon_zahl_fest(cfg: dict, satz: dict, wert: dict) -> Image.Image:
    """Zahl mit festen Ziffernbreiten (wie Tabellenziffern): jede Ziffer mittig in einem Feld so breit wie die breiteste
    Ziffer, die Zahl mittig auf x. So stehen „10:00“ und „08:00“ gleich, ein Satz reicht für Stunde und Minute."""
    w, h = satz["zelle"]
    lw = db.Leinwand(cfg, w, h, satz["grund"])
    laeufe = db._text_laeufe(cfg, satz, wert)
    glimm = [l.get("glimm") for l in laeufe or []]

    def zeichnen():
        if not laeufe:
            return
        lauf = laeufe[0]
        t = lauf["t"]
        if not t.isdigit():
            lw.laeufe([lauf], satz.get("strich_x", satz["x"]), satz["grundlinie"], "m")
            return
        fs = db.schrift(lauf["g"] * db.S, lauf.get("schrift"))
        feld = max(fs.getlength(c) for c in "0123456789") / db.S
        feld = satz.get("feld", feld)          # gegebene Breite: ganze Pixel, gleiche Ziffern ergeben gleiche Kacheln
        if feld * len(t) > w:
            raise ValueError(f"zahl_fest: „{t}“ braucht {feld * len(t):.1f} px, Zelle {w} px")
        x0 = satz["x"] - feld * len(t) / (1 if satz.get("ausrichtung") == "rechts" else 2)
        for i, c in enumerate(t):
            lw.laeufe([{**lauf, "t": c}], x0 + feld * (i + 0.5), satz["grundlinie"], "m")
    pad = db._schein_rand(glimm)
    if pad:
        lw.mit_schein(zeichnen, pad, satz.get("schein_rand", (0, 0, 0, 0)))
    else:
        zeichnen()
    return lw.bild()


def _pegel_anteil(satz: dict, wert: dict) -> float:
    """Anteil 0 … 1 eines Füllstands nach der Zahl: maßgeblich ist der letzte Bereich aus skala (je Ton eine Liste
    [von, bis]), dessen von ≤ Zahl ist; darüber voll, unter allen Bereichen und beim Strich leer. ab_eins: wie die
    Soll-Skala von B ((n − von + 1)/(bis − von + 1), der kleinste Wert ist schon ein Strich), sonst (n − von)/(bis − von).
    stufen: auf so viele Stufen gerundet (wie fuellstand).
    raster: je Eintrag von skala eine Zahl L, der Anteil wird auf k/L gerundet. So zeigt eine neue Skala nur Füllstände einer
    früheren (L = bis − von + 1 von dort), die schon auf dem Display liegen. 0 und 1 bleiben genau."""
    n = wert.get("zahl")
    skala = satz["skala"][wert["ton"]] if isinstance(satz["skala"], dict) else satz["skala"]
    anteil = 0.0
    if n is not None:
        # Überschneiden sich Bereiche (Dampf-Soll 104–126 gibt es in °C und in °F), gilt der erste, der die Zahl enthält
        bereich = next((b for b in skala if b[0] <= n <= b[1]), None) or next((b for b in reversed(skala) if n >= b[0]), None)
        if bereich:
            von, bis = bereich
            anteil = (n - von + 1) / (bis - von + 1) if satz.get("ab_eins") else (n - von) / (bis - von)
    anteil = min(max(anteil, 0.0), 1.0)
    if satz.get("raster") and n is not None and bereich:
        stufen = satz["raster"][skala.index(bereich)]
        k = round(anteil * stufen)
        anteil = (min(k, stufen - 1) if anteil < 1 else stufen) / stufen
    if satz.get("stufen"):
        anteil = round(anteil * satz["stufen"]) / satz["stufen"]
    return anteil


_PEGEL: dict = {}


def icon_pegel(cfg: dict, satz: dict, wert: dict) -> Image.Image:
    """Füllstand nach dem Wert einer VP (Säule, Röhre, Soll-Balken, Tasse): gezeichnet wie fuellstand (Glas, Verlauf,
    Crema-Kante, Glanz), Anteil aus _pegel_anteil. Gleiche Anteile ergeben gleiche Bilder (das ICO legt sie nur einmal
    ab)."""
    anteil = _pegel_anteil(satz, wert)
    schluessel = (id(satz), anteil)
    if schluessel in _PEGEL:
        return _PEGEL[schluessel].copy()
    grob = 1 << 20
    fuellung = satz.get("fuellung") or satz["fuellung_je_bereich"][satz["fuellung_nr"]]
    if isinstance(fuellung, str):                   # eine Farbe (Shot-Glas von crema)
        fuellung = [[0, fuellung], [1, fuellung]]
    glanz = {"oben": 0, **satz["glanz"]} if satz.get("glanz") else None
    zeichnen = {**satz, "art": "fuellstand", "stufen": grob, "fuellung": fuellung, "glanz": glanz}
    voll = db.icon_fuellstand(cfg, zeichnen, {"stufe": round(anteil * grob)})
    _PEGEL[schluessel] = voll
    return voll.copy()


# Shot-Ziel (T5): Linie und Zahl eines Werts am Shot-Glas. Alle Maße im Glas: ganze Pixel je Sekunde (skala), Linie zwei
# Pixel um die Höhe des Werts, dieselbe Strichelung in der Vorschau (zielzone) und auf der Seite Bezug (zielstrich).

def _ziel_y(satz: dict, n: int) -> int:
    """Höhe des Werts n im Glas (Pixel von oben): die Kante, bis zu der die Füllung bei n Sekunden reicht."""
    rb = satz.get("randbreite", 2)
    je, rest = divmod(satz["glas"] - 2 * rb, satz["skala"])
    if rest:
        raise ValueError(f"Shot-Ziel: Glas innen {satz['glas'] - 2 * rb} px ist kein Vielfaches der Skala {satz['skala']} s")
    return satz["glas"] - rb - je * n


def _zielstrich(cfg: dict, satz: dict, breite: int) -> Image.Image:
    """Die gestrichelte Linie über die ganze Innenbreite des Glases, je `einzug` px vor dem Rand. Lücken in der Farbe des
    leeren Glases: das Icon ist deckend, über der Füllung bleibt die Linie dadurch lesbar."""
    im = Image.new("RGB", (breite, 2), tuple(round(c) for c in db.farbe(cfg, satz["innen"])))
    f = tuple(round(c) for c in db.farbe(cfg, satz["ziel"]))
    for x in range(breite):
        if (x + satz["einzug"]) % (satz["strich"] + satz["luecke"]) < satz["strich"]:
            im.paste(f, (x, 0, x + 1, 2))
    return im


def icon_zielstrich(cfg: dict, satz: dict, wert: dict) -> Image.Image:
    return _zielstrich(cfg, satz, satz["zelle"][0])


def icon_zielzone(cfg: dict, satz: dict, wert: dict) -> Image.Image:
    """Ausschnitt des leeren Glases ab Zeile `ab` mit der Linie des Werts und dem getönten Band auf der Seite `band`
    (oben: von der Linie bis zum oberen Rand des Ausschnitts). Die beiden Ausschnitte (von, bis) stoßen zwischen ihren
    Wertebereichen aneinander, das Band läuft deshalb ohne Lücke von einer Linie zur anderen."""
    w, h = satz["zelle"]
    rb = satz.get("randbreite", 2)
    innen = tuple(round(c) for c in db.farbe(cfg, satz["innen"]))
    band = db._hex(db._mischen(innen, db.farbe(cfg, satz["ziel"]), satz.get("band_deckkraft", 0.16)))
    leer, getoent = (db.icon_fuellstand(cfg, {**satz, "art": "fuellstand", "zelle": [w, satz["glas"]], "richtung": "v",
                                              "stufen": 1, "fuellung": [[0, "text"]], "glanz": None, "innen": f},
                                        {"stufe": 0}) for f in (satz["innen"], band))
    y = _ziel_y(satz, wert["zahl"])
    if not satz["ab"] <= y - 1 < y + 1 <= satz["ab"] + h:
        raise ValueError(f"Shot-Ziel: Linie {wert['zahl']} s liegt außerhalb des Ausschnitts")
    oben, unten = (satz["ab"], y) if satz["band"] == "oben" else (y, satz["ab"] + h)
    leer.paste(getoent.crop((0, oben, w, unten)), (0, oben))
    strich = _zielstrich(cfg, satz, w - 2 * rb - 2 * satz["einzug"])
    # Lücken der Linie zeigen hier das Glas darunter (die Füllung gibt es auf dieser Seite nicht)
    maske = ImageChops.difference(strich, Image.new("RGB", strich.size, innen)).convert("L").point(lambda v: 255 if v else 0)
    leer.paste(strich, (rb + satz["einzug"], y - 1), maske)
    return leer.crop((0, satz["ab"], w, satz["ab"] + h))


def icon_zielmarke(cfg: dict, satz: dict, wert: dict) -> Image.Image:
    """Zahl neben dem Glas, mittig auf der Höhe ihrer Linie; die Zelle beginnt `ab` Pixel unter der Oberkante des Glases."""
    w, h = satz["zelle"]
    lw = db.Leinwand(cfg, w, h, satz["grund"])
    laeufe = db._text_laeufe(cfg, satz, wert)
    grundlinie = _ziel_y(satz, wert["zahl"]) - satz["ab"] + laeufe[0]["g"] * 0.35
    lw.laeufe(laeufe, satz["x"], grundlinie, db.ANKER[satz["ausrichtung"]])
    return lw.bild()


def icon_wahl(cfg: dict, satz: dict, wert: dict) -> Image.Image:
    """Auswahlpunkt einer Zeile (Sprache, T5): gefüllt, wenn der Wert ihr Wert `wahl` ist; die Zeile des Standards
    (t5 › sprache › standard) ist auch bei Werten ohne Sprache gefüllt, wie die Texte, die dann den Standard zeigen.
    Mit `bekannt` (andere Auswahl, z. B. Wassereinlauf): gefüllt bei `wahl`, mit `sonst` auch bei jedem unbekannten Wert."""
    w, h = satz["zelle"]
    lw = db.Leinwand(cfg, w, h, satz["grund"])
    sp = cfg.get("_sprache") or {}
    werte = set((sp.get("werte") or {}).values())
    n = wert.get("zahl")
    if "bekannt" in satz:
        an = n == satz["wahl"] or (n not in satz["bekannt"] and bool(satz.get("sonst")))
    else:
        an = n == satz["wahl"] or (n not in werte and bool(sp) and satz["wahl"] == sp["werte"][sp["standard"]])
    cx, cy = w / 2, h / 2
    lw.kreis(cx, cy, 10, "akzent" if an else "gedaempft")
    lw.kreis(cx, cy, 8, "grund")
    if an:
        lw.kreis(cx, cy, 5, "akzent")
    return lw.bild()


def icon_bohne(cfg: dict, satz: dict, wert: dict) -> Image.Image:
    """Kaffeebohne wie auf dem kleinen Display (docs/plans/2026-12-23-shot-timer-oled/entwurf_live.py › bohne), hier
    geglättet und in der Farbe des Kaffees: achtfach gezeichnet, gedreht und verkleinert."""
    w, h = satz["zelle"]
    f = 8
    mx, my = satz.get("mitte", w / 2) * f, h * f / 2
    g = min(20, w, h) * f / 24 * 0.52          # Maß der Vorlage (28 × 42) auf die Zelle
    maske = Image.new("L", (w * f, h * f), 0)
    q = ImageDraw.Draw(maske)
    q.ellipse((mx - 14 * g, my - 21 * g, mx + 14 * g, my + 21 * g), fill=255)
    q.line([(mx + math.sin(t / 20 * math.pi) * 4.2 * g, my + (t * 1.1 - 22) * g) for t in range(41)], fill=0,
           width=round(3.6 * g), joint="curve")
    maske = maske.rotate(-32, resample=Image.BICUBIC, center=(mx, my)).resize((w, h), Image.LANCZOS)
    bild = db.Leinwand(cfg, w, h, satz["grund"]).bild()
    return Image.composite(Image.new("RGB", (w, h), db.farbe(cfg, "kaffee")), bild, maske)


def icon_stufen(cfg: dict, satz: dict, wert: dict) -> Image.Image:
    """Balken aus n Feldern (Helligkeit, T5): Wert s<k> füllt die ersten k Felder, die übrigen nur mit Rand wie im
    Seitenbild."""
    w, h = satz["zelle"]
    lw = db.Leinwand(cfg, w, h, satz["grund"])
    k = int(wert["name"][1:])
    for i in range(satz["n"]):
        x = i * satz["abstand"]
        if i < k:
            lw.rechteck(x, satz["y"], satz["breite"], satz["hoehe"], satz["r"], satz["voll"])
        else:
            lw.rechteck(x, satz["y"], satz["breite"], satz["hoehe"], satz["r"], satz["grund"], satz["rand"],
                        satz["randbreite"])
    return lw.bild()


ARTEN = {**db.ICON_ARTEN, "fehlerblock": icon_fehlerblock, "zahl_fest": icon_zahl_fest, "pegel": icon_pegel,
         "wahl": icon_wahl, "stufen": icon_stufen, "zielstrich": icon_zielstrich, "zielzone": icon_zielzone,
         "zielmarke": icon_zielmarke, "bohne": icon_bohne}


def icons_bauen(cfg: dict, namen: list[str]) -> tuple[list[Image.Image], dict]:
    """Icons der genutzten Sätze (Reihenfolge wie in iconsaetze): Liste und Index {Satz: erstes, anzahl, werte}."""
    alle: list[Image.Image] = []
    index: dict = {}
    for name, satz in cfg["iconsaetze"].items():
        if name not in namen:
            continue
        werte = db.satz_werte(cfg, satz)
        if satz.get("nur_bereiche"):
            # Zahlen außerhalb dieser Bereiche zeigt das Icon als `sonst` (z. B. „–“): belegt sind nur diese Werte,
            # gleiche Bilder legt das ICO nur einmal ab. Ein Bereich [von, bis, text] schreibt die Zahl mit diesem Text
            # (z. B. „{n} °C“, wenn die Bereiche für °C und °F getrennt liegen). text und sonst dürfen Listen von
            # Läufen sein (eigene Größe und Farbe, z. B. die Einheit klein hinter der Zahl)
            neu = []
            for w in werte:
                n = w.get("zahl")
                if n is not None:
                    nb = satz["nur_bereiche"]          # je Ton eigene Bereiche: {ton: [[von, bis], …]}
                    nb = nb[w.get("ton")] if isinstance(nb, dict) else nb
                    b = next((b for b in nb if b[0] <= n <= b[1]), None)
                    t = satz["sonst"] if b is None else b[2] if len(b) > 2 else None
                    if t is not None:
                        w = {**w, "lauf": [{**l, "t": l["t"].format(n=n)} for l in
                                           (t if isinstance(t, list) else [{**w["lauf"][0], "t": t}])]}
                neu.append(w)
            werte = neu
        bilder = []
        for w in werte:
            db._breite_pruefen(cfg, name, satz, w)
            b = ARTEN[satz.get("art", "text")](cfg, satz, w)
            if b.size != tuple(satz["zelle"]):
                raise ValueError(f"{name}: Icon hat {b.size}, erwartet {satz['zelle']}")
            bilder.append(b)
        index[name] = {"erstes": len(alle), "anzahl": len(bilder), "werte": werte, "zelle": tuple(satz["zelle"])}
        alle.extend(bilder)
    return alle, index


# ---------------------------------------------------------------- Felder → Anzeige-Elemente

def auffang_seiten(r: dict) -> list[int]:
    belegt = {s["id"] for s in r["seiten"]}
    return [i for i in range(r["seiten_bis"] + 1) if i not in belegt]


def ort_seiten(r: dict, ort: dict) -> list[int]:
    return auffang_seiten(r) if ort["seiten"] == "auffang" else list(ort["seiten"])


def abstand_aufteilen(elemente: list[dict]) -> list[dict]:
    """Element {abstand: s, von, bis} als zwei Elemente: Zahlen ab s auf 0 … bis − s, Zahlen unter s auf die
    16-Bit-Werte 65536 − (s − n). So liegen die Werte in beiden Lesarten (mit und ohne Vorzeichen) aufsteigend: Ob das
    variable Icon V_Min/V_Max mit Vorzeichen vergleicht, sagt der DGUS-Leitfaden nicht."""
    erg = []
    for el in elemente:
        if "abstand" not in el:
            erg.append(el)
            continue
        s, von, bis = el["abstand"], el["von"], el["bis"]
        if von < s:
            erg.append({"versatz": 0x10000 - s, "von": von, "bis": s - 1})
        erg.append({"versatz": -s, "von": s, "bis": bis})
    return erg


def element_bereiche(r: dict, feld: dict, satz_name: str) -> list[tuple[int, int, int]]:
    """Je Element (v_min, v_max, Index des ersten Icons im Satz). Ein Element legt lückenlos aufeinanderfolgende Werte
    der Maschine auf aufeinanderfolgende Icons: Zahl n → Wert versatz + n (bis höchstens `bis`), benannte Werte → namen.
    Eine VP hat auf allen Seiten dieselben Bereiche (Prüfer), `von`/`bis` gleichen einen größeren Satz daran an.
    abstand: s (nur T5, Shot-Ziel) heißt: Die VP trägt den Abstand der Zahl vom Standard s, 0 = Standard."""
    werte = db.satz_werte({"version": r["version"]}, r["iconsaetze"][satz_name])
    erg = []
    for el in abstand_aufteilen(feld["elemente"]):
        paare = []   # (Wert der Maschine, Icon-Index)
        ton = el.get("ton")          # Satz mit toene: nur die Icons dieses Tons (z. B. °C oder °F)
        for name, wert in (el.get("namen") or {}).items():
            idx = [i for i, w in enumerate(werte) if w.get("name") == name and w.get("ton") == ton]
            if len(idx) != 1:
                raise ValueError(f"{feld['name']}: Satz {satz_name} hat keinen Wert {name!r}")
            paare.append((wert, idx[0]))
        if "versatz" in el:
            paare += [(el["versatz"] + w["zahl"], i) for i, w in enumerate(werte)
                      if w.get("zahl") is not None and el.get("von", w["zahl"]) <= w["zahl"] <= el.get("bis", w["zahl"])
                      and w.get("ton") == ton]
        paare.sort()
        if not paare:
            raise ValueError(f"{feld['name']}: Element ohne Werte")
        v0, i0 = paare[0]
        for n, (v, i) in enumerate(paare):
            if v != v0 + n or i != i0 + n:
                raise ValueError(f"{feld['name']} ({satz_name}): Werte {paare[0][0]}…{paare[-1][0]} liegen nicht "
                                 "lückenlos auf aufeinanderfolgenden Icons")
        erg.append((v0, paare[-1][0], i0))
    for (a0, a1, _), (b0, b1, _) in [(x, y) for n, x in enumerate(erg) for y in erg[n + 1:]]:
        if not (a1 < b0 or b1 < a0):
            raise ValueError(f"{feld['name']}: Bereiche {a0}–{a1} und {b0}–{b1} überschneiden sich")
    return erg


def start_wert(feld: dict) -> int:
    """Anfangswert in 22_Config.bin: `start` des Felds, sonst der Strich (Versatz − 1), sonst 0."""
    if "start" in feld:
        return feld["start"]
    for el in feld["elemente"]:
        if "strich" in (el.get("namen") or {}):
            return el["namen"]["strich"]
    return 0


def anzeige_elemente(r: dict, index: dict, lib: int) -> tuple[dict[int, list[bytes]], list[dict]]:
    """14ShowFile-Elemente je Seite und eine lesbare Liste (für Vorschau und Prüfung)."""
    je_seite: dict[int, list[bytes]] = {i: [] for i in range(r["seiten_bis"] + 1)}
    liste = []
    esp_von, esp_bis = r["reserviert"]["esp_extras"]
    frei = (r.get("eigen") or {}).get("esp_vps") or []     # [von, bis]: im Satz der eigenen Software schreibt sie der ESP
    for feld in r["felder"]:
        if esp_von <= feld["vp"] <= esp_bis and not any(a <= feld["vp"] <= b for a, b in frei):
            raise ValueError(f"{feld['name']}: VP {feld['vp']:#06x} liegt im freien Bereich für den ESP")
        for ort in feld["orte"]:
            satz_name = ort.get("satz", feld["satz"])
            if "je_wert" in ort:
                # Nur T5 (t5_aussehen_bauen baut aus der Liste): ein Icon, das mit dem Wert wandert (Ziellinie). Je Zahl
                # n ein Element mit genau diesem Wert und eigener Höhe je_wert[0] + n · je_wert[1]; nur das Element des
                # aktuellen Werts zeichnet
                y0, je = ort["je_wert"]
                (el,) = feld["elemente"]
                for n in range(el["von"], el["bis"] + 1):
                    for seite in ort_seiten(r, ort):
                        liste.append({"seite": seite, "vp": feld["vp"], "x": ort["x"], "y": y0 + n * je, "satz": satz_name,
                                      "v_min": (n - el["abstand"]) & 0xFFFF, "v_max": (n - el["abstand"]) & 0xFFFF,
                                      "icon_min": index[satz_name]["erstes"]})
                continue
            for v_min, v_max, i0 in element_bereiche(r, feld, satz_name):
                erstes = index[satz_name]["erstes"] + i0
                for seite in ort_seiten(r, ort):
                    je_seite[seite].append(db.var_icon(0xFFFF, feld["vp"], ort["x"], ort["y"], v_max, erstes,
                                                       erstes + v_max - v_min, lib, v_min=v_min))
                    liste.append({"seite": seite, "vp": feld["vp"], "x": ort["x"], "y": ort["y"], "satz": satz_name,
                                  "v_min": v_min, "v_max": v_max, "icon_min": erstes,
                                  **({"ueber": True} if ort.get("ueber") else {})})
    return je_seite, liste


def config_bauen(r: dict) -> bytes:
    b = bytearray(db.CONFIG_GROESSE)
    gesetzt: dict[int, int] = {}
    for feld in r["felder"]:
        s = start_wert(feld)
        if gesetzt.setdefault(feld["vp"], s) != s:
            raise ValueError(f"VP {feld['vp']:#06x}: zwei Felder mit verschiedenem Anfangswert")
        b[feld["vp"] * 2:feld["vp"] * 2 + 2] = struct.pack(">H", s)
    return bytes(b)


# ---------------------------------------------------------------- Tasten

def taste_ziel(t: dict, r: dict) -> tuple[int, int, int | None]:
    """(VP, Code, Folgeseite) einer Taste. folge: das Display wechselt auf diese eigene Seite, VP 1001 meldet der Maschine
    weiter `seite` (sie sieht nie eine Seitennummer, die sie nicht kennt)."""
    if "seite" in t:
        return r["vp"]["seite"], t["seite"], t.get("folge", t["seite"])
    return t.get("vp", r["vp"]["taste"]), t["code"], None


def schritt_eintrag(seite: int, rechteck: list[int], vp: int, schritt: int, v_min: int, v_max: int) -> bytes:
    """Schrittweise verstellen (Touch-Typ 0x02, 32 Byte) nach DGUS-Leitfaden V4.3 §7.4: 0A Pic_Next FF00 (muss FF** sein),
    0C Pic_On FF00, 0E FE02, 10 FE, 11 VP, 13 VP_Mode 0 (ganzes Wort, Integer mit Vorzeichen), 14 Adj_Mode 0 = −, 1 = +,
    15 Return_Mode 0 = an der Grenze stehen bleiben, 16 Schrittweite, 18 V_Min, 1A V_Max, 1C Key_Mode 0 = Halten wiederholt."""
    x0, y0, x1, y1 = rechteck
    return struct.pack(">HHHHH", seite, x0, y0, x1, y1) + b"\xff\x00\xff\x00\xfe\x02\xfe" + struct.pack(
        ">HBBBHhhB", vp, 0, int(schritt > 0), 0, abs(schritt), v_min, v_max, 0) + bytes(3)


def touch_bauen(r: dict) -> bytes:
    """Touch-Einträge. VP 1101–1109 liest die Maschine nach Taste 12 zurück: dorthin schreibt eine Taste nur, wo
    t5 › galerie › einstellung_tasten es für diese Seite erlaubt (Wassereinlauf, VP 1106 auf Seite 13)."""
    erlaubt = ((r.get("t5") or {}).get("galerie") or {}).get("einstellung_tasten") or {} if r.get("_t5") else {}
    eintraege = []
    for seite in range(r["seiten_bis"] + 1):
        for t in r["tasten"]:
            if seite in t["seiten"] and "schritt" in t:
                von, bis = r["reserviert"].get("display_eigen") or (0, -1)
                if not r.get("_t5") or not von <= t["vp"] <= bis:
                    raise ValueError(f"Taste {t['name']}: verstellen nur auf dem T5 und nur eigene VPs des Displays")
                eintraege.append(schritt_eintrag(seite, t["rechteck"], t["vp"], t["schritt"], *t["grenzen"]))
            elif seite in t["seiten"]:
                vp, code, folge = taste_ziel(t, r)
                if 0x1101 <= vp <= 0x1109 and seite not in erlaubt.get(vp, []):
                    raise ValueError(f"Taste {t['name']}: VP {vp:#06x} liest die Maschine nach Taste 12 zurück")
                eintraege.append(db.taste_eintrag(seite, t["rechteck"], vp, code, folgeseite=folge))
    return b"".join(eintraege) + b"\xff\xff"


# ---------------------------------------------------------------- Seitenbilder

def _elemente(cfg: dict, seite: dict) -> list[dict]:
    """Elemente einer Seite, Bausteine und basis aufgelöst."""
    erg: list[dict] = []
    if seite.get("basis"):
        basis = next(s for s in cfg["_seiten"] if s["name"] == seite["basis"])
        erg += _elemente(cfg, basis)
    for op in seite.get("elemente") or []:
        if "baustein" in op:
            erg += cfg["_bausteine"][op["baustein"]]
        else:
            erg.append(op)
    return erg


def _reihe(cfg: dict, lw: db.Leinwand, op: dict):
    y = op["reihe"]
    mitte = y + REIHE_H / 2
    x = 20
    if op.get("symbol"):
        lw.symbol(op["symbol"], 20, mitte - 11, 22, op.get("symbol_f", "zeile_symbol"), 1.8)
        x = 56
    lw.laeufe([db._lauf({"g": 17, "f": op.get("f", "text"), "fett": True}, {"t": op["text"]})], x, mitte + 6)
    if op.get("weiter"):
        lw.symbol("weiter", 282, mitte - 9, 18, "gedaempft", 2.0)
    if op.get("ring"):
        lw.kreis(290, mitte, 10, op.get("f", "gedaempft"))
        lw.kreis(290, mitte, 8, "grund")
    if not op.get("ohne_linie"):
        lw.linie(20, y + REIHE_H - 1, 299, y + REIHE_H - 1, "trenner")


def _kopf(cfg: dict, lw: db.Leinwand, titel: str):
    lw.symbol("zurueck", 18, 20, 24, "text", 2.0)
    if titel:
        lw.laeufe([db._lauf({"g": 18, "f": "text", "fett": True}, {"t": titel})], BREITE / 2, 40, "m")


def _status(cfg: dict, lw: db.Leinwand):
    """Doppelpunkt der Uhr zwischen Stunde (rechtsbündig bis x 44) und Minute (ab x 51), im Stil der Uhr-Icons."""
    stil = cfg["iconsaetze"]["uhr_hh"]["stil"]
    lw.laeufe([db._lauf(stil, {"t": ":", "sperrung": 0})], 47.5, 14 + cfg["iconsaetze"]["uhr_hh"]["grundlinie"], "m")


def seite_zeichnen(cfg: dict, index_icons: dict | None, seite: dict, sid: int) -> Image.Image:
    """Seitenbild. Fehlerseiten (fehler: n) und Auffangseiten zeigen den Fehlerblock fest bzw. als Feld."""
    lw = db.Leinwand(cfg, BREITE, HOEHE, "grund")
    if seite.get("basis"):
        # kopf und status erbt eine Seite von ihrer basis
        basis = next(s for s in cfg["_seiten"] if s["name"] == seite["basis"])
        seite = {**{k: basis[k] for k in ("kopf", "status") if k in basis}, **seite}
    if seite.get("fehler") or seite.get("auffang"):
        # Fehlerseite: wie die Auffangseite, ohne die Seitennummer (die Seite ist bekannt)
        ops = [op for op in cfg["_auffang"]["elemente"]
               if not (seite.get("fehler") and "{seite}" in str(op.get("text", "")))]
        ops = [{**op, "text": op["text"].format(seite=sid)} if "text" in op else op for op in ops]
    else:
        ops = _elemente(cfg, seite)
    feste_icons = [op for op in ops if "icon" in op]
    ops = [op for op in ops if "icon" not in op]

    def zeichnen():
        if seite.get("kopf") is not None:
            _kopf(cfg, lw, seite["kopf"])
        if seite.get("status"):
            _status(cfg, lw)
        for op in ops:
            if "reihe" in op:
                if lw.masken is None:
                    _reihe(cfg, lw, op)
            else:
                db.op_zeichnen(cfg, lw, op)
    pad = db._schein_rand([op.get("glimm") for op in ops])
    if pad:
        lw.mit_schein(zeichnen, pad)
    else:
        zeichnen()
    im = lw.bild()
    for op in feste_icons:
        satz = cfg["iconsaetze"][op["icon"]]
        wert = next(w for w in db.satz_werte(cfg, satz) if w.get("name") == op["wert"])
        im.paste(ARTEN[satz.get("art", "text")](cfg, satz, wert), (op["x"], op["y"]))
    if seite.get("fehler"):
        satz = cfg["iconsaetze"]["fehlerblock"]
        feld = next(f for f in cfg["_felder"] if f["satz"] == "fehlerblock")
        im.paste(icon_fehlerblock(cfg, satz, {"fehler": seite["fehler"]}), (feld["orte"][0]["x"], feld["orte"][0]["y"]))
    return im


# ---------------------------------------------------------------- Bauen

def genutzte_saetze(r: dict) -> list[str]:
    namen = []
    for feld in r["felder"]:
        for ort in feld["orte"]:
            n = ort.get("satz", feld["satz"])
            if n not in namen:
                namen.append(n)
    return namen


def pruefen_quelle(r: dict):
    if r.get("art") != "rocket_direkt":
        raise ValueError("dwin_rocket.yaml: art muss rocket_direkt sein")
    a = r["anzeige"]
    if not a.get("crc") or a.get("touch_auto_upload"):
        raise ValueError("Rocket-Satz: CRC an und Auto-Upload aus (die Maschine ist Master)")
    ids = [s["id"] for s in r["seiten"]]
    if len(set(ids)) != len(ids) or not all(0 <= i <= r["seiten_bis"] for i in ids):
        raise ValueError("Seiten-IDs doppelt oder außerhalb 0…seiten_bis")
    for t in r["tasten"]:
        if sum(k in t for k in ("code", "seite", "schritt")) != 1:
            raise ValueError(f"Taste {t['name']}: genau eines von code, seite oder schritt")
        for s in t["seiten"]:
            if (s in ids) == bool(t.get("auffang")):       # auffang: nur Seiten ohne eigenen Eintrag (t5_galerie)
                raise ValueError(f"Taste {t['name']}: Seite {s} gibt es nicht")
        if "seite" in t and t["seite"] not in ids:
            raise ValueError(f"Taste {t['name']}: Ziel {t['seite']} gibt es nicht")
        if t.get("folge", ids[0]) not in ids:
            raise ValueError(f"Taste {t['name']}: Folgeseite {t['folge']} gibt es nicht")


def aussehen_bauen(r: dict, d: dict, k: str) -> dict:
    cfg = aussehen_cfg(r, k, d)
    cfg["_felder"] = r["felder"]
    namen = genutzte_saetze(r)
    icons, index = icons_bauen(cfg, namen)
    lib = r["dateien"]["icons"]
    je_seite, liste = anzeige_elemente(r, index, lib)
    seiten = []
    belegt = {s["id"]: s for s in cfg["_seiten"]}
    for sid in range(r["seiten_bis"] + 1):
        seite = belegt.get(sid) or {"name": "auffang", "auffang": True}
        seiten.append(seite_zeichnen(cfg, index, seite, sid))
    a = r["aussehen"][k]
    q_icons = a.get("jpeg_qualitaet", db.JPEG_QUALITAET_ICONS)
    q_seiten = a.get("jpeg_qualitaet_seiten", db.JPEG_QUALITAET)
    dateien = {
        "13TouchFile.bin": touch_bauen(r),
        "14ShowFile.bin": db.show_datei(je_seite),
        "22_Config.bin": config_bauen(r),
        "T5LCFG.CFG": db.t5lcfg_bauen(r),
        f"{r['dateien']['seitenbilder']}.ICL": db.icl_bauen(seiten, q_seiten),
        f"{lib}.ICL": db.icl_bauen(icons, q_icons),
    }
    db.speicher_pruefen(r, dateien)
    return {"k": k, "dateien": dateien, "liste": liste, "index": index, "cfg": cfg}


# ---------------------------------------------------------------- Vorschau aus den gebauten Dateien

def satz_lesen(dset: Path) -> dict:
    """Liest einen gebauten Satz zurück (nur Dateien, kein Code aus dem Bau): Seitenbilder, Icons, Elemente, Tasten,
    Anfangswerte. Für Vorschau und Abspieltest."""
    import dwin_pruef as dp   # noqa: PLC0415
    p = dp.Pruefung()
    cfg = dp.cfg_lesen(dset / "T5LCFG.CFG", p)

    def icl(nr: int) -> list[Image.Image]:
        d = (dset / f"{nr}.ICL").read_bytes()
        n = struct.unpack(">H", d[13:15])[0] + 1
        bilder = []
        for i in range(n):
            off = struct.unpack(">I", d[16 + 4 * i:20 + 4 * i])[0]
            w, h, kl, dl = struct.unpack(">HHHI", d[off:off + 10])
            jpeg = dp._jpeg_wiederherstellen(d[off + 10:off + 10 + kl], d[off + 10 + kl:off + 10 + kl + dl])
            bilder.append(Image.open(io.BytesIO(jpeg)).convert("RGB"))
        return bilder
    seiten = dp.show_lesen(dset / "14ShowFile.bin", p)
    tasten = dp.touch_lesen(dset / "13TouchFile.bin", p, direkt=True)
    c22 = (dset / "22_Config.bin").read_bytes()
    libs = {el["lib"] for els in seiten.values() for el in els}
    return {"cfg": cfg, "seitenbilder": icl(cfg["seitenbilder"]), "icons": {lib: icl(lib) for lib in libs},
            "elemente": seiten, "tasten": tasten, "c22": c22, "fehler": p.fehler}


def vorschauen(r: dict, ziel: Path, satz: dict | None = None, fest: dict | None = None) -> list[tuple[str, Image.Image]]:
    """fest: VPs, die für alle Vorschauen gelten (T5: VP 1100 = Deutsch, auch wo der Mitschnitt English zeigt)."""
    satz = satz or satz_lesen(ziel / "DWIN_SET")
    vdir = ziel / "vorschau"
    vdir.mkdir(exist_ok=True)
    for alt in vdir.glob("*.png"):
        alt.unlink()
    erg = []
    for nr, v in enumerate(r["vorschau"], 1):
        vps, _seite = rm.zustand(v["mitschnitt"], v["zeit"])
        vps.update(fest or {})
        vps.update(v.get("werte") or {})
        im = rendern(satz, v["seite"], vps)
        im.save(vdir / f"{nr:02d}_{v['seite']:02d}_{v['name']}.png")
        erg.append((f"{v['seite']} · {v['name']}" + (" (Beispiel)" if v.get("werte") else ""), im))
    return erg


# ---------------------------------------------------------------- DWIN T5
#
# Dateiformate (BMP, ICO, Len_Dsc 8, Blöcke) und ihre Belege: dwin_t5.py, gemeinsam mit dem ESP-Satz.

T5_ZIEL = {0: ZIEL / "B_T5", 90: ZIEL / "B_T5_quer"}


def t5_galerie(r: dict) -> dict:
    """Aussehen der Zeile „DWIN“ der Galerie B für den T5 (t5 › galerie): seine Seiten ersetzen die
    gleichen IDs (eine neue ID kommt dazu), Orte von Feldern und Tasten auf diesen Seiten entfallen, dafür gelten
    Felder, Tasten, Sätze, Bausteine, abgeleitete Paare und Vorschauen der Galerie. Ein Feld der Galerie ersetzt das
    gleichnamige von B (alle Orte), auffang ersetzt die Auffangseite, eine Taste mit seiten: auffang liegt auf jeder
    Auffangseite. Der T5L-Satz B bleibt, wie er ist."""
    g = r["t5"].get("galerie")
    if not g:
        return r
    r = copy.deepcopy(r)
    neu = {s["id"]: s for s in g["seiten"]}
    alt = {s["id"] for s in r["seiten"]}
    r["seiten"] = [neu.get(s["id"], s) for s in r["seiten"]] + [s for s in g["seiten"] if s["id"] not in alt]
    for z in g.get("zusatz") or []:
        r["seiten"] = [{**s, "elemente": list(s.get("elemente") or []) + z["elemente"]} if s["id"] in z["seiten"] else s
                       for s in r["seiten"]]
    felder = []
    for feld in r["felder"]:
        orte = [o if o["seiten"] == "auffang" else {**o, "seiten": [s for s in o["seiten"] if s not in neu]}
                for o in feld["orte"]]
        orte = [o for o in orte if o["seiten"]]
        if orte:
            felder.append({**feld, "orte": orte})
    ersetzt = {f["name"] for f in g["felder"]}
    r["felder"] = [f for f in felder if f["name"] not in ersetzt] + g["felder"]
    if g.get("auffang"):
        r["auffang"] = g["auffang"]
    tasten = []
    for t in r["tasten"]:
        seiten = [s for s in t["seiten"] if s not in neu]
        if seiten:
            tasten.append({**t, "seiten": seiten})
    r["tasten"] = tasten + [{**t, "seiten": ort_seiten(r, t), "auffang": t["seiten"] == "auffang"} for t in g["tasten"]]
    doppelt = set(g["iconsaetze"]) & set(r["iconsaetze"])
    if doppelt:
        raise ValueError(f"t5 › galerie: Icon-Sätze {sorted(doppelt)} gibt es schon")
    r["iconsaetze"].update(g["iconsaetze"])
    r["bausteine"] = {**(r.get("bausteine") or {}), **(g.get("bausteine") or {})}
    r["abgeleitet"] = r["abgeleitet"] + (g.get("abgeleitet") or [])
    r["gedeutet"] = {**r["gedeutet"], **(g.get("gedeutet") or {})}
    r["vorschau"] = r["vorschau"] + (g.get("vorschau") or [])
    for feld in ketten_felder(r):
        r["felder"].append(feld)
        r["gedeutet"].setdefault(feld["vp"], {"name": feld["name"], "status": "esp", "anzeigen": True})
    return r


def ketten_felder(r: dict) -> list[dict]:
    """Felder der Zahlen mit Punkten (dwin_rocket_eigen.yaml › eigen › ketten): Jedes Wort trägt ein Zeichen und sagt mit
    q, wie viele Punkte rechts davon stehen. Damit steht sein Platz fest, und je Wort, q und Art (Ziffer, Punkt) ist es
    ein Feld mit einem Ort."""
    e = r.get("eigen") or {}
    felder: list[dict] = []
    if not e.get("ketten"):
        return felder
    def dazu(k: dict, wort: int, q: int, art: str, x: int, name: str = "punkt"):
        if wort >= k["worte"]:
            raise ValueError(f"Kette {k['name']}: Zeichen {wort} passt nicht in {k['worte']} Worte")
        werte = {"versatz": 1 + 16 * q} if art == "ziffer" else {"namen": {name: {"punkt": 11, "doppelpunkt": 12}[name] + 16 * q}}
        felder.append({"name": f"{k['name']}_{wort}_{art}_{q}", "vp": k["vp"] + wort, "satz": z[art], "elemente": [werte],
                       "orte": [{"seiten": [k["seite"]], "x": x, "y": k["y"]}]})
    for k in e["ketten"]:
        z = k.get("zeichen") or e["zeichen"]
        breite = {a: r["iconsaetze"][z[a]]["zelle"][0] for a in ("ziffer", "punkt")}
        if "muster" in k:
            arten = [(c, z["luecke"] if c == " " else breite["ziffer" if c == "0" else "punkt"]) for c in k["muster"]]
            x, wort = k["rechts"] - sum(b for _, b in arten), 0
            for c, b in arten:
                if c != " ":
                    dazu(k, wort, 0, "ziffer" if c == "0" else "punkt", x, "doppelpunkt" if c == ":" else "punkt")
                    wort += 1
                x += b
            continue
        n, m = k["teile"], k["stellen"]
        for q in range(n):
            # rechts einer Ziffer im Teil q: q Punkte, q bis q · m Ziffern der Teile rechts davon und 0 bis m − 1 im eigenen
            for ziffern in range(q, q * m + m):
                dazu(k, q + ziffern, q, "ziffer", k["rechts"] - ziffern * breite["ziffer"] - q * breite["punkt"] - breite["ziffer"])
            for ziffern in range(q + 1, (q + 1) * m + 1) if q < n - 1 else ():
                dazu(k, q + ziffern, q, "punkt", k["rechts"] - ziffern * breite["ziffer"] - q * breite["punkt"] - breite["punkt"])
    return felder


def ziel_pruefen(r: dict):
    """Shot-Ziel (t5 › galerie › ziel) gegen Felder und Tasten: von und bis kreuzen sich nie (getrennte Bereiche), der
    Standard ist der Wert 0, jedes Feld zeigt genau den Bereich und die Tasten enden an seinen Grenzen."""
    ziel = r["t5"]["galerie"].get("ziel")
    if not ziel:
        return
    if not ziel["von"]["max"] < ziel["bis"]["min"]:
        raise ValueError(f"Shot-Ziel: von (bis {ziel['von']['max']}) und bis (ab {ziel['bis']['min']}) können sich kreuzen")
    for k in ("von", "bis"):
        z = ziel[k]
        s = z["standard"]
        if not z["min"] < s < z["max"]:
            raise ValueError(f"Shot-Ziel {k}: Standard {s} braucht nach beiden Seiten einen Schritt")
        for feld in [f for f in r["felder"] if f["vp"] == z["vp"]]:
            if feld["elemente"] != [{"abstand": s, "von": z["min"], "bis": z["max"]}] or feld.get("start") != 0:
                raise ValueError(f"Shot-Ziel {k}: Feld {feld['name']} passt nicht zu {z}")
        grenzen = {(t["schritt"], *t["grenzen"]) for t in r["tasten"] if t.get("schritt") and t["vp"] == z["vp"]}
        if grenzen != {(st, z["min"] - s, z["max"] - s) for st in (-1, 1)}:
            raise ValueError(f"Shot-Ziel {k}: Tasten {sorted(grenzen)} passen nicht zu {z}")


def t5_quelle(r: dict) -> dict:
    """Quelle für den T5-Satz: Aussehen der Galerie (t5_galerie), die Seiten aus t5 › einfach (seit Phase 2 leer) nur
    mit Titel, Symbol und Zurück, ihre Felder und übrigen Tasten entfallen; gedeutete VPs ohne Feld werden nicht
    angezeigt."""
    r = copy.deepcopy(t5_galerie(r))
    r["_t5"] = True
    einfach = {s: e for e in r["t5"]["einfach"] for s in e["seiten"]}
    r["seiten"] = [{"id": s["id"], "name": s["name"], "kopf": einfach[s["id"]]["kopf"],
                    "elemente": [{"symbol": einfach[s["id"]]["symbol"], "x": 136, "y": 196, "g": 48,
                                  "f": "gedaempft"}]}
                   if s["id"] in einfach else s for s in r["seiten"]]
    felder = []
    for feld in r["felder"]:
        orte = []
        for ort in feld["orte"]:
            if ort["seiten"] != "auffang":
                ort = {**ort, "seiten": [s for s in ort["seiten"] if s not in einfach]}
            if ort["seiten"]:
                orte.append(ort)
        if orte or not feld["orte"]:     # schon ohne Ort (umbau): behält seinen Anfangswert in 22_Config
            felder.append({**feld, "orte": orte})
    r["felder"] = felder
    tasten = []
    for t in r["tasten"]:
        seiten = [s for s in t["seiten"] if s not in einfach]
        if seiten:
            tasten.append({**t, "seiten": seiten})
    for e in r["t5"]["einfach"]:
        tasten.append({"name": f"zurueck_{e['zurueck']}", "seiten": e["seiten"], "rechteck": [0, 0, 99, 63],
                       "code": e["zurueck"]})
    ohne = (r.get("eigen") or {}).get("ohne_tasten") or []       # Tasten von Rocket, die die eigene Software nicht hat
    r["tasten"] = [t for t in tasten if t["name"] not in ohne]
    gezeigt = {f["vp"] for f in felder if f["orte"]}
    for vp, g in r["gedeutet"].items():
        if g["anzeigen"] and vp not in gezeigt:
            r["gedeutet"][vp] = {**g, "anzeigen": False, "grund": "T5: auf keiner Seite (t5 › einfach)"}
    return r


# ---------------------------------------------------------------- T5: Sprache nur im Display
#
# Die Sprachwahl stellt die Texte des Displays um, nicht die Maschine. Jeder feste Text mit
# Buchstaben ist ein variables Icon an VP 1100 (t5 › sprache), im BMP bleiben nur Ziffern und Zeichen. Ein Text-Icon ist
# der Ausschnitt der fertigen Seite in jeder Sprache (Vereinigung der Umrisse, 1 px Rand): so stimmen Grund, Schrift,
# Größe und Farbe, auch auf Pillen, Leiste und Segment. Ein variables Icon folgt nur einer VP; Wörter in Wert-Icons
# (Kaffee, Bereich, Wochentag, Fehler) sind deshalb getrennt: das Wort an VP 1100, der Wert daneben.

T5_TEXT_RAND = 1


def _buchstaben(t: str) -> bool:
    return any(c.isalpha() for c in t)


def _op_texte(op: dict) -> list[str]:
    """Alle Texte eines Elements (text, block, lauf, reihe, kopf), für die Probe „fester Text im BMP“."""
    erg = [op[k] for k in ("text", "block", "kopf") if isinstance(op.get(k), str)]
    erg += [l.get("t", "") for l in op.get("lauf") or []]
    if "reihe" in op:
        erg.append(op.get("text", ""))
    return erg


def _ist_sprachtext(op: dict) -> bool:
    """fest: True am Element: Der Text steht deutsch im Seitenbild (kein Icon, keine Übersetzung, folgt der Sprache nicht)."""
    return (("text" in op or "block" in op) and "reihe" not in op and not op.get("fest")
            and _buchstaben(op.get("text", op.get("block", ""))))


def _reihe_ops(op: dict) -> list[dict]:
    """Menüzeile wie _reihe, als einzelne Elemente (Text und Zeichen getrennt)."""
    y, hoehe = op["reihe"], op.get("hoehe", REIHE_H)
    mitte = y + hoehe / 2
    erg, x = [], 20
    if op.get("symbol"):
        erg.append({"symbol": op["symbol"], "x": 20, "y": mitte - 11, "g": 22, "f": op.get("symbol_f", "zeile_symbol"),
                    "strich": 1.8})
        x = 56
    erg.append({"text": op["text"], "x": x, "y": mitte + 6, "g": 17, "f": op.get("f", "text"), "fett": True,
                **({"sk": op["sk"]} if "sk" in op else {}), **({"fest": True} if op.get("fest") else {})})
    if op.get("weiter"):
        erg.append({"symbol": "weiter", "x": 282, "y": mitte - 9, "g": 18, "f": "gedaempft", "strich": 2.0})
    if op.get("ring"):
        erg.append({"kreis": [290, mitte, 10], "f": op.get("ring_f", op.get("f", "gedaempft"))})
        erg.append({"kreis": [290, mitte, 8], "f": "grund"})
    if not op.get("ohne_linie"):
        erg.append({"linie": [20, y + hoehe - 1, 299, y + hoehe - 1], "f": "trenner"})
    return erg


def _fehler_ops(cfg: dict, nummer: int) -> list[dict]:
    """Titel und Handlung eines Fehlers (protokoll.yaml) als Textblöcke an den Stellen des Fehlerblocks von B (Lage aus
    dem deutschen Text, für alle Sprachen gleich)."""
    satz = cfg["iconsaetze"]["fehlerblock"]
    feld = next(f for f in cfg["_felder_b"] if f["satz"] == "fehlerblock")
    x0, y0 = feld["orte"][0]["x"], feld["orte"][0]["y"]
    w, h = satz["zelle"]
    f = fehler_eintrag(nummer)
    lw = db.Leinwand(cfg, 8, 8, satz["grund"])
    lt, lu = db._lauf(satz["titel"], {"t": f["titel"]}), db._lauf(satz["tun"], {"t": f.get("tun") or ""})
    zt = db._umbrechen(lw, f["titel"], lt, w - 8)
    zu = db._umbrechen(lw, f["tun"], lu, w - 8) if f.get("tun") else []
    th, zh = lt["g"] * 1.25, satz["zeilenhoehe"]
    y = y0 + (h - (len(zt) * th + (14 + len(zu) * zh if zu else 0))) / 2
    erg = [{**satz["titel"], "block": f["titel"], "x": x0 + w / 2, "y": y + lt["g"] * 0.95, "breite": w - 8,
            "zeilenhoehe": th, "anker": "m"}]
    if zu:
        erg.append({**satz["tun"], "block": f["tun"], "x": x0 + w / 2, "y": y + len(zt) * th + 14 + lu["g"],
                    "breite": w - 8, "zeilenhoehe": zh, "anker": "m"})
    return erg


MELDUNG_ZEILEN = {"titel": 2, "tun": 3}   # Raster der eigenen Fehlerseiten: Titel genau zwei Zeilen, Handlung bis drei
MELDUNG_KACHELN = 6                       # Teile je Zeile: der leere Rand kürzerer Sprachen liegt im ICO nur einmal


def _meldung_ops(cfg: dict, seite: dict) -> list[dict]:
    """Titel und Handlung einer eigenen Fehlerseite (dwin_rocket_eigen.yaml › meldung) in Schrift und Raster des
    Fehlerblocks von Seite 54, mittig wie dort, die Handlung etwas größer (eigen › meldung). Gerechnet ist immer mit zwei Titelzeilen und drei Zeilen Handlung: So
    steht alles auf jeder dieser Seiten und in jeder Sprache an derselben Stelle. Die Zeilen sind in der YAML von Hand
    geteilt; jede ist ein eigener Text, gleiche Zeilen verschiedener Seiten liegen im ICO nur einmal."""
    satz, m = cfg["iconsaetze"]["fehlerblock"], cfg["_eigen"]["meldung"]
    ort = next(f for f in cfg["_felder_b"] if f["satz"] == "fehlerblock")["orte"][0]
    w, h = satz["zelle"]
    th, zh, n = satz["titel"]["g"] * 1.25, satz["zeilenhoehe"], MELDUNG_ZEILEN
    y = ort["y"] + (h - (n["titel"] * th + 14 + n["tun"] * zh)) / 2       # Titel, wo er mit der Schrift von 54 stünde
    satz, zh = {**satz, "tun": {**satz["tun"], "g": m["g"]}}, m["zeilenhoehe"]
    grundlinie = {"titel": [y + i * th + satz["titel"]["g"] * 0.95 for i in range(n["titel"])],
                  "tun": [y + n["titel"] * th + 14 + satz["tun"]["g"] + i * zh for i in range(n["tun"])]}
    lw = db.Leinwand(cfg, 8, 8, satz["grund"])
    erg = []
    for teil, orte in grundlinie.items():
        texte = seite["meldung"][teil]
        anzahl = {s: len(z) for s, z in texte.items()}
        if len(set(anzahl.values())) != 1 or anzahl["de"] > n[teil] or (teil == "titel" and anzahl["de"] != n[teil]):
            raise ValueError(f"Seite {seite['id']}: {teil} hat {anzahl} Zeilen, in jeder Sprache gleich viele und Platz für {n[teil]}")
        for i in range(anzahl["de"]):
            for s, z in texte.items():
                breit = lw.lauf_breite([db._lauf(satz[teil], {"t": z[i]})])
                if breit > w - 8:
                    raise ValueError(f"Seite {seite['id']} ({s}): „{z[i]}“ ist {breit:.0f} px breit, Platz für {w - 8}")
            erg.append({**satz[teil], "text": texte["de"][i], "je_sprache": {s: z[i] for s, z in texte.items()},
                        "x": ort["x"] + w / 2, "y": orte[i], "anker": "m", "kacheln": MELDUNG_KACHELN})
    return erg


def t5_seite_ops(cfg: dict, seite: dict, sid: int) -> tuple[list[dict], list[dict]]:
    """Elemente einer Seite wie seite_zeichnen sie zeichnet, Kopf, Uhr und Menüzeilen als einzelne Elemente; dazu die
    festen Icons."""
    if seite.get("basis"):
        basis = next(s for s in cfg["_seiten"] if s["name"] == seite["basis"])
        seite = {**{k: basis[k] for k in ("kopf", "status") if k in basis}, **seite}
    ops: list[dict] = []
    if seite.get("kopf") is not None:
        ops.append({"symbol": "zurueck", "x": 18, "y": 20, "g": 24, "f": "text", "strich": 2.0})
        if seite["kopf"]:
            ops.append({"text": seite["kopf"], "x": BREITE / 2, "y": 40, "g": 18, "f": "text", "fett": True,
                        "anker": "m", **({"fest": True} if seite.get("kopf_fest") else {})})
    if seite.get("status"):
        stil = cfg["iconsaetze"]["uhr_hh"]["stil"]
        ops.append({**stil, "text": ":", "sperrung": 0, "x": 47.5, "y": 14 + cfg["iconsaetze"]["uhr_hh"]["grundlinie"],
                    "anker": "m"})
    fest = seite.get("fehler") or seite.get("meldung")
    if fest or seite.get("auffang"):
        for op in cfg["_auffang"]["elemente"]:
            if fest and op.get("rolle") in ("titel", "seite"):
                continue
            ops.append({**op, "text": op["text"].format(seite=sid)} if "text" in op else op)
        if fest:
            ops += _meldung_ops(cfg, seite) if seite.get("meldung") else _fehler_ops(cfg, seite["fehler"])
    else:
        for op in _elemente(cfg, seite):
            ops += _reihe_ops(op) if "reihe" in op else [op]
    return [op for op in ops if "icon" not in op], [op for op in ops if "icon" in op]


def _farbe_565(cfg: dict, name: str) -> tuple[int, int, int]:
    """Farbe so, wie das Display sie zeigt (wie auf_565 auf die nächste Stufe gerundet)."""
    r, g, b = db.farbe(cfg, name)
    return voll5(stufe5(r)), voll6(stufe6(g)), voll5(stufe5(b))


def _verlauf_t5(cfg: dict, lw: db.Leinwand, op: dict):
    """Verlauf im Rechteck verlauf: [x, y, w, h], glatt (Dithern erst im fertigen Bild, dither_565). radial:
    [cx, cy, rx, ry] = elliptisch von der Mitte nach außen, sonst von oben nach unten. Die Stopps sind auf RGB565
    gerundet, damit der Rand (letzter Stopp = grund) genau den Grund daneben trifft."""
    x0, y0, w, h = op["verlauf"]
    stopps = [(a, _farbe_565(cfg, f)) for a, f in op["stopps"]]

    def farbe_bei(a: float) -> tuple[int, int, int]:
        for (a0, f0), (a1, f1) in zip(stopps, stopps[1:]):
            if a <= a1:
                u = (a - a0) / (a1 - a0) if a1 > a0 else 0
                return tuple(round(p + (q - p) * u) for p, q in zip(f0, f1))
        return stopps[-1][1]
    tafel = [farbe_bei(i / 1023) for i in range(1024)]
    daten = []
    for y in range(h):
        for x in range(w):
            if op.get("radial"):
                cx, cy, rx, ry = op["radial"]
                a = (((x0 + x + 0.5 - cx) / rx) ** 2 + ((y0 + y + 0.5 - cy) / ry) ** 2) ** 0.5
            else:
                a = (y + 0.5) / h
            daten.append(tafel[round(min(max(a, 0.0), 1.0) * 1023)])
    im = Image.new("RGB", (w, h))
    im.putdata(daten)
    lw.im.paste(im.resize((w * db.S, h * db.S), Image.BILINEAR), (x0 * db.S, y0 * db.S))


def _schwung_t5(cfg: dict, lw: db.Leinwand, op: dict):
    """Weiche Linie durch die Punkte schwung: [[x, y], …] (Catmull-Rom), Deckkraft von deckkraft[0] am ersten bis
    deckkraft[1] am letzten Punkt (Dampf, der nach oben verblasst)."""
    p = [tuple(q) for q in op["schwung"]]
    p = [p[0]] + p + [p[-1]]
    punkte = []
    for i in range(1, len(p) - 2):
        a, b, c, d = p[i - 1], p[i], p[i + 1], p[i + 2]
        for k in range(16):
            t = k / 16
            punkte.append(tuple(0.5 * (2 * b[j] + (-a[j] + c[j]) * t + (2 * a[j] - 5 * b[j] + 4 * c[j] - d[j]) * t * t
                                       + (-a[j] + 3 * b[j] - 3 * c[j] + d[j]) * t ** 3) for j in (0, 1)))
    punkte.append(p[-2])
    d0, d1 = op.get("deckkraft", (1.0, 1.0))
    breite = op.get("breite", 2.0) * db.S
    maske = Image.new("L", lw.im.size, 0)
    zeichner = ImageDraw.Draw(maske)
    n = len(punkte) - 1
    for i in range(n):
        wert = round(255 * (d0 + (d1 - d0) * (i + 0.5) / n))
        (xa, ya), (xb, yb) = punkte[i], punkte[i + 1]
        zeichner.line((xa * db.S, ya * db.S, xb * db.S, yb * db.S), fill=wert, width=round(breite))
        zeichner.ellipse((xb * db.S - breite / 2, yb * db.S - breite / 2, xb * db.S + breite / 2,
                          yb * db.S + breite / 2), fill=wert)
    lw.im.paste(db.farbe(cfg, op.get("f", "text")), (0, 0), maske)


def _t5_op(cfg: dict, lw: db.Leinwand, op: dict, dy: float = 0):
    if "verlauf" in op:
        _verlauf_t5(cfg, lw, op)
    elif "schwung" in op:
        _schwung_t5(cfg, lw, op)
    elif "qr" in op:
        # Fester QR-Code (eigen › qr): je Modul modul × modul volle Pixel, waagrechte Läufe in einem Rechteck
        m = op["modul"]
        for j, zeile in enumerate(cfg["_eigen"]["qr"][op["qr"]]["matrix"]):
            for lauf in re.finditer("#+", zeile):
                lw.rechteck(op["x"] + lauf.start() * m, op["y"] + j * m + dy, len(lauf.group()) * m, m, 0, op["f"])
    elif "block" in op:
        lauf = db._lauf(op, {"t": ""})
        y = op["y"]
        for z in db._umbrechen(lw, op["block"], lauf, op["breite"]):
            lw.laeufe([{**lauf, "t": z}], op["x"], y + dy, op.get("anker", "m"))
            y += op["zeilenhoehe"]
    elif "schild" in op:
        # Wort im Schild wie ECO: Rahmen um das Wort, linke Kante fest bei x, Breite nach dem Wort (je Sprache). y ist die
        # Schriftlinie, der Rahmen beginnt 14,5 px darüber (wie im Icon-Satz eco)
        s, lauf = op["schild"], db._lauf(op, {"t": op["text"]})
        breite = lw.lauf_breite([lauf]) - lauf.get("sperrung", 0) + 2 * s["rand_x"]
        lw.rechteck(op["x"], op["y"] - 14.5 + dy, breite, s["hoehe"], s["r"], "grund", op["f"], 1.5)
        lw.laeufe([lauf], op["x"] + s["rand_x"], op["y"] + dy, "l")
    else:
        db.op_zeichnen(cfg, lw, op, 0, dy)


def _t5_zeichnen(cfg: dict, ops: list[dict], feste: list[dict]) -> Image.Image:
    if db._schein_rand([op.get("glimm") for op in ops]):
        raise ValueError("T5: Leuchtschein ist im T5-Satz nicht vorgesehen")
    lw = db.Leinwand(cfg, BREITE, HOEHE, "grund")
    for op in ops:
        _t5_op(cfg, lw, op)
    im = lw.bild()
    for op in ops:
        if "verlauf" in op:
            x, y, w, h = op["verlauf"]
            im = dither_565(im, (x, y, x + w, y + h))
    for op in feste:
        satz = cfg["iconsaetze"][op["icon"]]
        wert = next(w for w in db.satz_werte(cfg, satz) if w.get("name") == op["wert"])
        im.paste(ARTEN[satz.get("art", "text")](cfg, satz, wert), (op["x"], op["y"]))
    return im


def _sprachen(sp: dict) -> list[str]:
    return sorted(sp["werte"], key=lambda k: sp["werte"][k])


def uebersetzen(sp: dict, op: dict, sprache: str) -> dict:
    """Element mit dem Text in sprache (t5 › sprache › texte, Schlüssel = deutscher Text oder sk; je_sprache: die Texte
    stehen schon am Element, eigene Fehlerseiten)."""
    k = op.get("sk", op.get("text", op.get("block")))
    if "je_sprache" in op:
        fehlt = [s for s in _sprachen(sp) if not op["je_sprache"].get(s)]
        if fehlt:
            raise ValueError(f"T5 Sprache: fehlende Übersetzung für „{k}“ in {fehlt}")
        return {**op, ("block" if "block" in op else "text"): op["je_sprache"][sprache]}
    if k not in sp["texte"]:
        raise ValueError(f"T5 Sprache: fehlende Übersetzung für „{k}“ (t5 › sprache › texte)")
    e = sp["texte"][k]
    original = op.get("text", op.get("block"))
    if e == "gleich":
        t = original
    else:
        fehlt = [s for s in _sprachen(sp) if s != "de" and s not in (e if isinstance(e, dict) else {})]
        if fehlt:
            raise ValueError(f"T5 Sprache: fehlende Übersetzung für „{k}“ in {fehlt}")
        t = e.get(sprache, original) if sprache != "de" else e.get("de", original)
    return {**op, ("block" if "block" in op else "text"): t}


def _textmaske(cfg: dict, op: dict) -> tuple[Image.Image, int]:
    """Text allein auf einem Fenster in Magenta (keine Farbe der Oberfläche): wo er etwas zeichnet, und die erste Zeile des Fensters."""
    g = op.get("g", 16)
    y0 = max(0, int(op["y"] - 2 * g - 8))
    y1 = min(HOEHE, int(op["y"] + g + 8 + (8 * op["zeilenhoehe"] if "block" in op else 0)))
    lw = db.Leinwand(cfg, BREITE, y1 - y0, "#FF00FF")
    _t5_op(cfg, lw, op, -y0)
    return ImageChops.difference(lw.bild(), Image.new("RGB", (BREITE, y1 - y0), (255, 0, 255))), y0


def _textbox(cfg: dict, op: dict) -> tuple[int, int, int, int] | None:
    """Umriss eines Texts in Bildschirm-Pixeln."""
    maske, y0 = _textmaske(cfg, op)
    b = maske.getbbox()
    return None if b is None else (b[0], b[1] + y0, b[2], b[3] + y0)


def _raender_stossen(umrisse: list[tuple]) -> list[tuple]:
    """Zwei Textzeilen untereinander, von denen sich nur der Rand (je T5_TEXT_RAND) überdeckt, stoßen stattdessen
    aneinander. Von den Buchstaben geht dabei nichts verloren, tiefer bleibt es eine Überlappung (Titel in zwei Zeilen:
    „p“ in einer Sprache, „å“ darunter in einer anderen)."""
    erg = [list(u) for u in umrisse]
    for a in erg:
        for b in erg:
            tief = a[3] - b[1]
            if a[1] < b[1] and 0 < tief <= 2 * T5_TEXT_RAND and a[0] < b[2] and b[0] < a[2]:
                a[3] -= tief // 2
                b[1] = a[3]
    return [tuple(u) for u in erg]


def t5_texte(cfg: dict, r: dict, seiten: dict[int, dict]) -> tuple[dict[int, Image.Image], list[dict]]:
    """Hintergründe ohne Sprachtexte und je Sprachtext {seite, box, bilder (je Sprache), text}. Probe: ein Text mit
    Buchstaben, der nicht als Sprachtext erkannt wird, bricht ab („fester Text im BMP“)."""
    sp = r["t5"]["sprache"]
    sprachen = _sprachen(sp)
    bmps: dict[int, Image.Image] = {}
    texte: list[dict] = []
    cache: dict = {}
    for sid, seite in seiten.items():
        ops, feste = t5_seite_ops(cfg, seite, sid)
        sprach = [op for op in ops if _ist_sprachtext(op)]
        basis = [op for op in ops if not _ist_sprachtext(op)]
        fest = [t for op in basis if not op.get("fest") for t in _op_texte(op) if _buchstaben(t)]
        if fest:
            raise ValueError(f"T5 Seite {sid}: fester Text im BMP {fest} (jeder Text mit Buchstaben ist ein Sprach-Icon)")
        bmps[sid] = _t5_zeichnen(cfg, basis, feste)
        if not sprach:
            continue
        # Auffangseiten unterscheiden sich nur in der Seitennummer (Ziffern im BMP): ihre Sprachtexte einmal rechnen
        schluessel = ("auffang",) if seite.get("auffang") else (sid,)
        if schluessel not in cache:
            uebersetzt = {s: [uebersetzen(sp, op, s) for op in sprach] for s in sprachen}
            je_sprache = {s: _t5_zeichnen(cfg, basis + uebersetzt[s], feste) for s in sprachen}
            umrisse, gruppen = [], {}               # gruppe: Texte einer Zeile als ein Icon (spart Elemente, höchstens 64 je Seite)
            for i, op in enumerate(sprach):
                gruppen.setdefault(op.get("gruppe", i), []).append(i)
            for g in gruppen.values():
                boxen = [b for s in sprachen for i in g if (b := _textbox(cfg, uebersetzt[s][i]))]
                umrisse.append((max(0, min(b[0] for b in boxen) - T5_TEXT_RAND), max(0, min(b[1] for b in boxen) - T5_TEXT_RAND),
                                min(BREITE, max(b[2] for b in boxen) + T5_TEXT_RAND),
                                min(HOEHE, max(b[3] for b in boxen) + T5_TEXT_RAND)))
            # kacheln: an einem Element oder für alle Texte seiner Seite (leere Ränder kürzerer Sprachen liegen nur einmal)
            erg = [{"box": box, "text": op.get("sk", op.get("text", op.get("block"))),
                    "kacheln": op.get("kacheln", seite.get("kacheln")),
                    "bilder": {s: je_sprache[s].crop(box) for s in sprachen}}
                   for op, box in zip((sprach[g[0]] for g in gruppen.values()), _raender_stossen(umrisse))]
            for a, b in [(a, b) for n, a in enumerate(erg) for b in erg[n + 1:]]:
                if not (a["box"][2] <= b["box"][0] or b["box"][2] <= a["box"][0] or a["box"][3] <= b["box"][1]
                        or b["box"][3] <= a["box"][1]):
                    raise ValueError(f"T5 Seite {sid}: Texte „{a['text']}“ und „{b['text']}“ überlappen "
                                     f"{a['box']} {b['box']}")
            cache[schluessel] = erg
        texte += [{**t, "seite": sid} for t in cache[schluessel]]
    return bmps, texte


def t5_wort_icons(cfg: dict, r: dict, namen: list[str]):
    """Wert-Icons (an anderen VPs als 1100) dürfen keine Wörter enthalten, außer Einheiten und neutral_icons: sie
    könnten der Sprache nicht folgen."""
    erlaubt = list(r["t5"]["sprache"].get("neutral_icons") or []) + ["°C", "°F"]
    for name in namen:
        satz = cfg["iconsaetze"][name]
        for w in db.satz_werte(cfg, satz):
            for l in w.get("lauf") or []:
                t = l.get("t", "")
                for e in erlaubt:
                    t = t.replace(e, "")
                if _buchstaben(t):
                    raise ValueError(f"T5 Icon-Satz {name}: Wort „{l['t']}“ im Wert-Icon folgt nicht der Sprache")
            if satz.get("art") == "fehlerblock":
                raise ValueError(f"T5 Icon-Satz {name}: Fehlerblock mit Text folgt nicht der Sprache")


def t5_text_beschneiden(texte: list[dict], liste: list[dict], index: dict, rand: int = 3) -> list[dict]:
    """Ein Text-Umriss, der ein Wert-Icon höchstens `rand` px berührt (Ausläufer und Rand), wird dort beschnitten: diese
    Pixel deckte das Wert-Icon schon vorher zu. Tiefer hinein bleibt es eine Überlappung (t5_ueberlappung)."""
    rechtecke: dict[int, list] = {}
    for el in liste:
        w, h = index[el["satz"]]["zelle"]
        rechtecke.setdefault(el["seite"], []).append((el["x"], el["y"], el["x"] + w, el["y"] + h))
    erg = []
    for t in texte:
        x0, y0, x1, y1 = t["box"]
        for a0, b0, a1, b1 in rechtecke.get(t["seite"], []):
            if x1 <= a0 or a1 <= x0 or y1 <= b0 or b1 <= y0:
                continue
            seiten = {"unten": y1 - b0, "oben": b1 - y0, "rechts": x1 - a0, "links": a1 - x0}
            seite, tief = min(seiten.items(), key=lambda kv: kv[1])
            if tief > rand:
                continue
            if seite == "unten":
                y1 = b0
            elif seite == "oben":
                y0 = b1
            elif seite == "rechts":
                x1 = a0
            else:
                x0 = a1
        if (x0, y0, x1, y1) != t["box"]:
            bx, by = t["box"][:2]
            t = {**t, "box": (x0, y0, x1, y1),
                 "bilder": {s: im.crop((x0 - bx, y0 - by, x1 - bx, y1 - by)) for s, im in t["bilder"].items()}}
        erg.append(t)
    return erg


def t5_text_icons(sp: dict, texte: list[dict], icons: list[Image.Image], index: dict, cfg: dict) -> list[dict]:
    """Text-Icons als Sätze tx_<n> (gleiche Sätze nur einmal) und Anzeige-Elemente an VP 1100, Werte 0 … bis."""
    sprachen = _sprachen(sp)
    nach_wert = {v: s for s, v in sp["werte"].items()}
    schon: dict = {}
    liste = []
    for t in texte:
        bilder = [t["bilder"][nach_wert.get(v, sp["standard"])] for v in range(sp["bis"] + 1)]
        schluessel = (bilder[0].size, tuple(t["bilder"][s].tobytes() for s in sprachen))
        if schluessel not in schon:
            name = f"tx_{len(schon)}"
            schon[schluessel] = name
            index[name] = {"erstes": len(icons), "anzahl": len(bilder), "werte": [], "zelle": bilder[0].size}
            cfg["iconsaetze"][name] = {"zelle": list(bilder[0].size), **({"kacheln": t["kacheln"]} if t["kacheln"] else {})}
            icons.extend(bilder)
        name = schon[schluessel]
        liste.append({"seite": t["seite"], "vp": sp["vp"], "x": t["box"][0], "y": t["box"][1], "satz": name,
                      "v_min": 0, "v_max": sp["bis"], "icon_min": index[name]["erstes"], "text": t["text"]})
    return liste


def _fest_uebersetzt(sp: dict, op: dict, sprache: str) -> dict:
    """Fester Text in einer Sprache. Zahlen und Zeichen brauchen keine Übersetzung"""
    return uebersetzen(sp, op, sprache) if op.get("fest") and any(map(_buchstaben, _op_texte(op))) else op


def t5_fest_ueberdeckt(cfg: dict, seiten: dict[int, dict], liste: list[dict], index: dict) -> list[str]:
    """Fest gezeichnete Texte (fest: True) liegen im Seitenbild, in jeder Sprache (t5_sprachseiten): Kein Wert-Icon darf sie zudecken
    (außer mit ueber), sie dürfen einander nicht berühren, nicht über den Rand laufen und müssen auf einer Fläche stehen (keine Linie, kein
    Zeichen, kein Rand einer Taste dahinter). Rückgabe: was nicht stimmt."""
    sp, rand, erg = cfg["_sprache"], 12, []
    for sid, seite in seiten.items():
        ops, feste = t5_seite_ops(cfg, seite, sid)
        if not any(op.get("fest") for op in ops):
            continue
        grund = _t5_zeichnen(cfg, [op for op in ops if not _ist_sprachtext(op) and not op.get("fest")], feste)
        for sprache in _sprachen(sp):
            boxen = [(op, box) for op in (_fest_uebersetzt(sp, op, sprache) for op in ops if op.get("fest")) if (box := _textbox(cfg, op))]
            for n, (op, box) in enumerate(boxen):
                wo = f"T5 Seite {sid} ({sprache}): "
                text = f"„{op.get('text', op.get('block'))}“"
                if box[0] < rand or box[2] > BREITE - rand:
                    erg.append(f"{wo}fester Text {text} läuft über den Rand ({box[0]}…{box[2]})")
                maske, y0 = _textmaske(cfg, op)          # der Text und ein Bildpunkt ringsum, nicht der ganze Umriss: Tasten sind rund
                maske = maske.convert("L").point(lambda v: 255 if v else 0).filter(ImageFilter.MaxFilter(3))
                dahinter = grund.crop((0, y0, BREITE, y0 + maske.height))
                farben = [c for c, m in zip(dahinter.getdata(), maske.getdata()) if m]
                if any(max(k) - min(k) > 16 for k in zip(*farben)):      # neben einem runden Rand schwankt die Fläche um ein paar Stufen
                    erg.append(f"{wo}hinter dem festen Text {text} liegt etwas anderes {box}")
                for a, andere in boxen[:n]:
                    if not (andere[2] <= box[0] or box[2] <= andere[0] or andere[3] <= box[1] or box[3] <= andere[1]):
                        erg.append(f"{wo}feste Texte {text} und „{a.get('text', a.get('block'))}“ überlappen")
                for el in liste:
                    w, h = index[el["satz"]]["zelle"]
                    if el["seite"] == sid and not (el.get("ueber") or el["x"] + w <= box[0] or box[2] <= el["x"]
                                                   or el["y"] + h <= box[1] or box[3] <= el["y"]):
                        erg.append(f"{wo}Icon „{el.get('text', el['satz'])}“ deckt den festen Text {text} zu")
    return erg


def t5_sprachseiten(cfg: dict, seiten: dict[int, dict]) -> dict[int, tuple[Image.Image, list[Image.Image]]]:
    """{Seite: (Bild ohne festen Text, Bilder in der Reihenfolge der Werte von „sprache“)} aller Seiten mit festem Text. Deutsch steht im
    Satz, die anderen bringt der ESP (seitenbild.py)"""
    sp, erg = cfg["_sprache"], {}
    for sid, seite in seiten.items():
        ops, feste = t5_seite_ops(cfg, seite, sid)
        # Was in jeder Sprache gleich ist („s“), braucht nur das Bild im Satz
        if not any(op.get("fest") and any(map(_buchstaben, _op_texte(op))) and sp["texte"].get(op.get("sk", op.get("text"))) != "gleich" for op in ops):
            continue
        basis = [op for op in ops if not _ist_sprachtext(op)]
        erg[sid] = (_t5_zeichnen(cfg, [op for op in basis if not op.get("fest")], feste),
                    [_t5_zeichnen(cfg, [_fest_uebersetzt(sp, op, s) for op in basis], feste) for s in _sprachen(sp)])
    return erg


def t5_kennung(seiten: list[int], dateien: dict[str, bytes], liste: list[dict], index: dict) -> int:
    """Zahl für alles, was zu den Sprachbildern im ESP passen muss: das deutsche Bild, Ort und VP der Icons und die Tasten dieser Seiten.
    Steht im Satz ab seitenbild.VP_KENNUNG (22_Config.bin). Liegt ein anderer Satz auf dem Display, schreibt der ESP keine Seitenbilder.
    Icon-Nummern zählen nicht mit: Sie wandern mit jedem neuen Icon, auch wenn an diesen Seiten nichts anders ist"""
    h = hashlib.sha256()
    tasten = dateien["13TouchFile.bin"]
    for sid in seiten:
        h.update(next(b for n, b in dateien.items() if n.startswith(f"{sid:02d}_") and n.endswith(".bmp")))
        h.update(repr([(el["x"], el["y"], el["vp"], el["v_min"], el["v_max"], tuple(index[el["satz"]]["zelle"]))
                       for el in liste if el["seite"] == sid]).encode())
        h.update(b"".join(e for i in range(0, len(tasten) - 31, 32) if (e := tasten[i:i + 32])[:2] != b"\xff\xff"
                          and struct.unpack(">H", e[:2])[0] & 0x3FF == sid))
    return struct.unpack(">I", h.digest()[:4])[0] or 1


def t5_ueberlappung(liste: list[dict], index: dict):
    """Text-Icons dürfen kein anderes Icon der Seite berühren (deckend gezeichnet)."""
    je_seite: dict[int, list] = {}
    for el in liste:
        w, h = index[el["satz"]]["zelle"]
        je_seite.setdefault(el["seite"], []).append((el, (el["x"], el["y"], el["x"] + w, el["y"] + h)))
    for sid, els in je_seite.items():
        for n, (a, ra) in enumerate(els):
            for b, rb_ in els[n + 1:]:
                if "text" not in a and "text" not in b:
                    continue
                if not (ra[2] <= rb_[0] or rb_[2] <= ra[0] or ra[3] <= rb_[1] or rb_[3] <= ra[1]):
                    raise ValueError(f"T5 Seite {sid}: Icon „{a.get('text', a['satz'])}“ {ra} überlappt "
                                     f"„{b.get('text', b['satz'])}“ {rb_}")


def t5_aussehen_bauen(r: dict, d: dict, k: str, drehung: int = 0) -> dict:
    _PEGEL.clear()              # Schlüssel ist id(satz): nie Bilder aus einem früheren Bau
    felder_b = r["felder"]
    r = t5_quelle(r)
    pruefen_quelle(r)
    ziel_pruefen(r)
    cfg = aussehen_cfg(r, k, d)
    cfg["_felder"] = r["felder"]
    cfg["_felder_b"] = felder_b
    cfg["_sprache"] = sp = r["t5"]["sprache"]
    cfg["_eigen"] = r.get("eigen")
    namen = genutzte_saetze(r)
    t5_wort_icons(cfg, r, namen)
    icons, index = icons_bauen(cfg, namen)
    _, liste = anzeige_elemente(r, index, 0)
    belegt = {s["id"]: s for s in cfg["_seiten"]}
    seiten = {sid: belegt.get(sid) or {"name": "auffang", "auffang": True} for sid in range(r["seiten_bis"] + 1)}
    bmps, texte = t5_texte(cfg, r, seiten)
    if (cfg["_eigen"] or {}).get("grafiken"):               # Leisten und Tasten in fünf Sprachen, von dort kopiert das Display (glyphen.py)
        for sid in glyphen.QUELLSEITEN:
            if not seiten[sid].get("auffang"):
                raise ValueError(f"Seite {sid} ist belegt, sie trägt Bilder zum Kopieren")
        bmps.update(glyphen.quellseiten(cfg, bmps))
    # Orte mit ueber: decken Text-Icons zu und stehen deshalb in 14ShowFile.bin hinter ihnen (weiter hinten liegt oben)
    ueber = [el for el in liste if el.get("ueber")]
    liste = [el for el in liste if not el.get("ueber")]
    texte = t5_text_beschneiden(texte, liste, index)
    liste += t5_text_icons(sp, texte, icons, index, cfg)
    t5_ueberlappung(liste, index)
    if fehler := t5_fest_ueberdeckt(cfg, seiten, liste, index):
        raise ValueError("\n".join(fehler))
    liste += ueber
    kacheln, kachel_index = kacheln_bauen(cfg, index, icons)
    if cfg["_eigen"]:                                       # mehr Texte: dichter gepackt, sonst reichen die belegten Blöcke nicht
        gruppen = [(erstes, index[name]["anzahl"]) for name, ks in kachel_index.items() for _, _, erstes in ks]
        platz, dateien_ico = ico_packen(kacheln, gruppen, r["t5"]["ico_ab"], r["t5"]["ico_bloecke_max"])
    else:
        platz, dateien_ico = ico_aufteilen(kacheln, r["t5"]["ico_ab"], r["t5"]["ico_bloecke_max"])
    je_seite = elemente_bauen(liste, index, kachel_index, platz, range(r["seiten_bis"] + 1))
    for q in (cfg["_eigen"] or {}).get("qr_variablen") or []:     # zuletzt auf ihrer Seite
        je_seite[q["seite"]].append(db.qr_element(q["vp"], q["x"], q["y"], q["einheit"]))
    for g in (cfg["_eigen"] or {}).get("grafiken") or []:           # Texte des ESP, über allem anderen
        je_seite[g["seite"]].append(glyphen.element(g["vp"]))
    c22 = bytearray(config_bauen(r))
    alt = struct.unpack(">H", c22[sp["vp"] * 2:sp["vp"] * 2 + 2])[0]
    if any(f["vp"] == sp["vp"] for f in r["felder"]) and alt != sp["werte"][sp["standard"]]:
        raise ValueError(f"VP {sp['vp']:#06x}: Anfangswert {alt}, erwartet {sp['werte'][sp['standard']]} (Standard)")
    c22[sp["vp"] * 2:sp["vp"] * 2 + 2] = struct.pack(">H", sp["werte"][sp["standard"]])
    dateien = {"13TouchFile.bin": touch_bauen(r), "14ShowFile.bin": db.show_datei(je_seite),
               "22_Config.bin": bytes(c22)}
    if (cfg["_eigen"] or {}).get("grafiken"):
        dateien[glyphen.NAME] = glyphen.datei_bauen(cfg)
    if max(je_seite) > 255:
        raise ValueError("T5: Seiten-IDs höchstens 255 (13TouchFile.bin: Seite im unteren Byte)")
    for sid, seite in seiten.items():
        name = re.sub(r"[^A-Za-z0-9_]", "", seite["name"]) or "seite"
        dateien[f"{sid:02d}_{name}.bmp"] = bmp_bytes(drehen(bmps[sid], drehung))
    for nr, bilder in dateien_ico:
        dateien[f"{nr}_rocket_{k}.ICO"] = ico_bauen([drehen(b, drehung) for b in bilder])
    sprachseiten, kennung = {sid: (bmp_bytes(g), [bmp_bytes(b) for b in bilder]) for sid, (g, bilder) in t5_sprachseiten(cfg, seiten).items()}, 0
    if sprachseiten:
        kennung = t5_kennung(sorted(sprachseiten), dateien, liste, index)
        vp = seitenbild.VP_KENNUNG * 2
        if any(c22[vp:vp + 4]):
            raise ValueError(f"VP {seitenbild.VP_KENNUNG:#06x}: Platz für die Kennung ist belegt")
        c22[vp:vp + 4] = struct.pack(">I", kennung)
        dateien["22_Config.bin"] = bytes(c22)
    return {"k": k, "dateien": dateien, "liste": liste, "index": index, "cfg": cfg, "r": r, "drehung": drehung,
            "texte": texte, "sprachseiten": sprachseiten, "kennung": kennung}


def t5_bauen(k: str = "B", drehung: int = 0, ziel: Path | None = None, quelle: Path = QUELLE,
             vorschau: bool = True, r: dict | None = None) -> dict:
    r = r or db.laden(quelle)
    pruefen_quelle(r)
    ziel = ziel or T5_ZIEL[drehung]
    b = t5_aussehen_bauen(r, db.laden(db.YAML), k, drehung)
    schreiben(b, ziel, T5_DATEIEN)
    if vorschau:
        sp = b["r"]["t5"]["sprache"]
        b["satz"] = t5_satz_lesen(ziel / "DWIN_SET", drehung)
        b["vorschau"] = vorschauen(b["r"], ziel, b["satz"], {sp["vp"]: sp["werte"][sp["standard"]]})
    return b


T5_SPRACH_BOGEN = ("galerie_bereit", "galerie_soll", "galerie_shot", "menue", "shot_ziel", "standby")


def t5_sprachbogen(b: dict) -> list[tuple[str, Image.Image]]:
    """Hauptseite, Soll, Bezug, Menü, Shot-Ziel und Standby in allen Sprachen (Werte wie die Vorschau), aus den gebauten
    Dateien."""
    r, sp = b["r"], b["r"]["t5"]["sprache"]
    erg = []
    for s in _sprachen(sp):
        for name in T5_SPRACH_BOGEN:
            v = next(v for v in r["vorschau"] if v["name"] == name)
            vps, _ = rm.zustand(v["mitschnitt"], v["zeit"])
            vps.update(v.get("werte") or {})
            vps[sp["vp"]] = sp["werte"][s]
            erg.append((f"{s} · {v['seite']} · {name}", rendern(b["satz"], v["seite"], vps)))
    return erg


# ---------------------------------------------------------------- Aufruf

def bauen(k: str, ziel: Path | None = None, quelle: Path = QUELLE, vorschau: bool = True, r: dict | None = None) -> dict:
    """Baut Aussehen k nach ziel (Standard firmware/dwin/rocket/<k>); r statt quelle: schon geladene Quelle (Tests)."""
    r = r or db.laden(quelle)
    pruefen_quelle(r)
    d = db.laden(db.YAML)
    ziel = ziel or ZIEL / k
    b = aussehen_bauen(r, d, k)
    schreiben(b, ziel, PROJEKT_DATEIEN)
    if vorschau:
        b["vorschau"] = vorschauen(r, ziel)
    return b


EIGEN_VORSCHAU = ("de", "fr")          # Einzelbilder je Seite: Deutsch und die Sprache mit den längsten Texten


def kette_worte(k: dict, text: str) -> dict[int, int]:
    """Werte einer Kette für einen Text, wie der ESP sie schreibt (n_anzeige.h › NANZ_K_RECHTS und NANZ_K_LINKS)."""
    zeichen = {**{str(i): i + 1 for i in range(10)}, ".": 11, ":": 12}
    if "muster" in k:
        return {k["vp"] + i: zeichen[c] for i, c in enumerate(text)}
    return {k["vp"] + i: zeichen[c] + 16 * text[len(text) - i:].count(".") for i, c in enumerate(reversed(text))}


def ascii_worte(vp: int, text: str) -> dict[int, int]:
    """Text in VPs wie der ESP ihn für die QR-Variable schreibt: zwei Zeichen je Wort, das erste oben."""
    roh = text.encode("ascii") + bytes(2 - len(text) % 2)
    return {vp + i // 2: roh[i] << 8 | roh[i + 1] for i in range(0, len(roh), 2)}


def wartung_worte(zeile: int, stand: int, intervall: int, faellig=False, frage=False) -> dict[int, int]:
    """Beispielwerte einer Zeile von Seite 35, verteilt wie n_anzeige_wartung.c (Ziffer im Wort: 1–10 = „0“–„9“)."""
    vp = 0x3100 + 10 * zeile
    erg = {vp + i: int(z) + 1 for i, z in enumerate(reversed(str(stand)))}
    erg.update({vp + 3 + i: int(z) + 1 for i, z in enumerate(str(intervall) if intervall else "")})
    return {**erg, vp + 7: int(faellig), vp + 8: 2 if frage else 1, vp + 9: 2 if intervall else 1}


def eigen_seiten(r: dict) -> list[tuple[int, str, dict]]:
    """Neue und geänderte Seiten des Satzes für die eigene Software mit Beispielwerten, dazu eine Auffangseite (die erste
    freie Nummer ab fehler_ab). (Seite, Name, Werte)"""
    e = r["eigen"]
    kette = {k["name"]: k for k in e["ketten"]}
    werte = {25: {**kette_worte(kette["adresse"], "192.168.178.45"), 0x3014: 3},
             53: {**kette_worte(kette["version_platine"], "1.0"), **kette_worte(kette["version_modul"], "0.1.0"), 0x3030: 12,
                  **kette_worte(kette["fehler_zeit"], "22.12.07:45"), 0x303C: 1},
             27: {**{0x3010 + i: int(c, 16) + 1 for i, c in enumerate("A1B2")},
                  **{0x3818 + i: int(c, 16) + 1 for i, c in enumerate("7F3A09C2D4E1")},
                  **ascii_worte(0x3800, "WIFI:T:WPA;S:Rocket-R58-A1B2;P:7F3A09C2D4E1;;")},
             37: {**ascii_worte(0x3830, "http://192.168.178.45/"), **{0x383D + i: int(c) + 1 for i, c in enumerate("34970112332")},
                  0x3848: 1},
             38: {0x1011: 1093, 0x1012: 1124},
             50: {0x312A: 1, 0x312B: 4, 0x312C: 6},
             4: {0x303D: 2, 0x303F: 110}, 29: {0x303D: 2, 0x303E: 3, 0x3040: 1}, 30: {0x303F: 110},
             55: {0x303D: 2, 0x305A: 1, 0x3047: 144, 0x3048: 114}, 32: {0x3049: 120, 0x304A: 108, 0x304B: 104},
             52: {0x304C: 1, 0x304D: 1, 0x304E: 1, 0x3050: 1, 0x3051: 104, 0x3052: 116, 0x3053: 106},
             58: {0x3F1D: 4}, 99: {}, 34: {0x3058: 1}, 51: {0x3054: 1, 0x3055: 3, 0x3056: 1, 0x3057: 1},
             35: {**wartung_worte(0, 23, 50), **wartung_worte(1, 7, 6, faellig=True), **wartung_worte(2, 14, 36, frage=True)},
             36: {0x3126: 4, 0x3128: 1, **glyphen.spuel_worte("hoch", "de")}}
    neu = {s["id"] for s in r["t5"]["galerie"]["seiten"] if s["id"] in (39, 88) or s.get("meldung")}
    neu |= {*werte, 28, e["fuellzeit"], *e["einrichtung"]}
    namen = {s["id"]: s["name"] for s in r["seiten"]}
    frei = next(i for i in range(e["fehler_ab"] + 1, r["seiten_bis"]) if i not in namen)
    return [(i, namen[i], werte.get(i, {})) for i in sorted(neu)] + [(frei, "auffang", {0x1015: frei - e["fehler_ab"]})]


def eigen_bilder(b: dict) -> list[tuple[str, int, str, Image.Image]]:
    """(Sprache, Seite, Name, Bild) jeder dieser Seiten in jeder Sprache, Deutsch zuerst, aus den gebauten Dateien."""
    sp = b["r"]["t5"]["sprache"]
    sprachen = ["de"] + [s for s in _sprachen(sp) if s != "de"]
    erg = []
    for sid, name, werte in eigen_seiten(b["r"]):
        for s in sprachen:
            satz = b["satz"]
            if sid in b["sprachseiten"]:             # wie im Display, nachdem der ESP das Seitenbild geschrieben hat
                im = Image.open(io.BytesIO(b["sprachseiten"][sid][1][_sprachen(sp).index(s)])).convert("RGB")
                satz = {**satz, "seitenbilder": [im if i == sid else b0 for i, b0 in enumerate(satz["seitenbilder"])]}
            anweisung = glyphen.spuel_worte("hoch", s) if sid == 36 else {}
            erg.append((s, sid, name, rendern(satz, sid, {**werte, **anweisung, sp["vp"]: sp["werte"][s]})))
    return erg


def main_eigen(quelle: Path, r: dict, ziel: Path | None, chip: str, drehung: str) -> int:
    """Satz für die eigene Software der Originalplatine (dwin_rocket_eigen.yaml): nur T5, nur aufrecht."""
    if chip != "t5" or drehung == "90":
        raise SystemExit("Der Satz für die eigene Software: nur --chip t5, nur aufrecht (--drehung 0)")
    fertig = ziel is None
    ziel = ziel or ZIEL / r["eigen"]["ordner"]
    b = t5_bauen("B", 0, ziel, quelle, vorschau=False, r=r)
    b["satz"] = t5_satz_lesen(ziel / "DWIN_SET", 0)
    alt = seitenbild.DATEI.read_bytes() if seitenbild.DATEI.exists() else b""
    fuer_esp = seitenbild.bauen(b["sprachseiten"], b["kennung"], alt)
    if fertig:
        seitenbild.DATEI.write_bytes(fuer_esp)
    bilder = eigen_bilder(b)
    vdir = ziel / "vorschau"
    vdir.mkdir(exist_ok=True)
    for alt in vdir.glob("*.png"):
        alt.unlink()
    for s, sid, name, im in bilder:
        if s in EIGEN_VORSCHAU:
            im.save(vdir / f"{sid:02d}_{name}_{s}.png")
    if fertig:
        kontaktbogen([(f"{s} · {sid} · {name}", im) for s, sid, name, im in bilder],
                     "Eigene Software · DWIN T5 · neue Seiten in fünf Sprachen · aus BMP und ICO gelesen",
                     PROJEKT / r["eigen"]["kontaktbogen"], spalten=2 * len(_sprachen(b["r"]["t5"]["sprache"])))
        bogen = PROJEKT / r["eigen"]["kontaktbogen"]
        kontaktbogen([(f"{s} · {sid} · {name}", im) for s, sid, name, im in bilder if sid in b["sprachseiten"]],
                     "Seiten mit festem Text in fünf Sprachen · Seitenbilder, wie der ESP sie schreibt",
                     bogen.with_name(bogen.stem.replace("seiten", "feste_seiten") + bogen.suffix),
                     spalten=len(_sprachen(b["r"]["t5"]["sprache"])), massstab=1)
    print(f"T5 eigene Software: {ziel}/DWIN_SET, {sum(map(len, b['dateien'].values()))} Byte, "
          f"{sum(n.endswith('.bmp') for n in b['dateien'])} BMP, ICO "
          f"{ {n: len(i) for n, i in b['dateien'].items() if n.endswith('.ICO')} }")
    print(f"Seitenbilder für den ESP: {len(fuer_esp)} Byte, Seiten {sorted(b['sprachseiten'])} in {len(_sprachen(b['r']['t5']['sprache']))} "
          f"Sprachen, Kennung {b['kennung']:08X}")
    return 0


def main(quelle: Path = QUELLE, aussehen: str = "B", ziel: Path | None = None, chip: str = "t5l",
         drehung: str = "beide") -> int:
    r = db.laden(quelle)
    if "eigen" in r:
        return main_eigen(quelle, r, ziel, chip, drehung)
    alle = list(r["aussehen"])
    liste = alle if aussehen == "alle" else [aussehen]
    if any(k not in alle for k in liste):
        raise SystemExit(f"--aussehen: eines von {', '.join(alle)} oder alle")
    if ziel and len(liste) > 1:
        raise SystemExit("--ziel nur mit einem Aussehen")
    if chip == "t5":
        if liste != ["B"]:
            raise SystemExit("--chip t5: bisher nur Aussehen B")
        drehungen = [0, 90] if drehung == "beide" else [int(drehung)]
        if ziel and len(drehungen) > 1:
            raise SystemExit("--chip t5 --ziel nur mit --drehung 0 oder 90")
        for dr in drehungen:
            b = t5_bauen("B", dr, ziel, quelle, vorschau=dr == 0)
            if dr == 0:
                kontaktbogen(b["vorschau"], "Rocket direkt · DWIN T5 · B Crema · Deutsch · aus BMP und ICO gelesen",
                             KONTAKTBOGEN / "kontaktbogen_B_T5.png")
                kontaktbogen(t5_sprachbogen(b), "Rocket direkt · DWIN T5 · Sprachen " + " ".join(_sprachen(b["r"]["t5"]["sprache"]))
                             + " (VP 1100 = 0 … 4)",
                             KONTAKTBOGEN / "kontaktbogen_B_T5_sprachen.png", spalten=len(T5_SPRACH_BOGEN) * 2)
            groesse = sum(len(i) for i in b["dateien"].values())
            ico = [n for n in b["dateien"] if n.endswith(".ICO")]
            print(f"T5 B Drehung {dr}: {ziel or T5_ZIEL[dr]}/DWIN_SET, {groesse} Byte, "
                  f"{sum(n.endswith('.bmp') for n in b['dateien'])} BMP, ICO {ico}")
        return 0
    for k in liste:
        b = bauen(k, ziel, quelle)
        kontaktbogen(b["vorschau"], f"Rocket direkt · Aussehen {k} {r['aussehen'][k]['name']} · Werte aus den Mitschnitten",
                     KONTAKTBOGEN / f"kontaktbogen_{k}.png")
        groesse = sum(len(i) for i in b["dateien"].values())
        print(f"Aussehen {k} ({r['aussehen'][k]['name']}): {ziel or ZIEL / k}/DWIN_SET, {groesse} Byte, "
              + ", ".join(f"{n} {len(i)}" for n, i in b["dateien"].items()))
    return 0
