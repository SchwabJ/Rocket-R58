#!/usr/bin/env python3
"""Erzeugt das DGUS-II-Projekt für das DWIN-Display (T5L) aus protokoll/dwin.yaml.

    python3 firmware/dwin/dwin_bau.py [--ziel <ordner>] [--header <datei>]
    python3 firmware/dwin/dwin_bau.py --quelle protokoll/dwin_rocket.yaml [--aussehen B] [--ziel firmware/dwin/rocket/B]
        (Satz direkt an der Rocket-Hauptplatine, ohne ESP: firmware/dwin/dwin_rocket_bau.py)
    python3 firmware/dwin/dwin_bau.py --chip t5
       

Ergebnis:
  <ziel>/DWIN_SET/13TouchFile.bin   Tasten (Touch-Typ 0x05, Tastencode zurückgeben)
  <ziel>/DWIN_SET/14ShowFile.bin    Anzeige-Elemente (nur variable Icons, Typ 0x00)
  <ziel>/DWIN_SET/22_Config.bin     Anfangswerte des VP-Speichers
  <ziel>/DWIN_SET/T5LCFG.CFG        Grundeinstellungen (Drehung, Baudrate, Helligkeit)
  <ziel>/DWIN_SET/32.ICL            Seitenbilder (Bild-ID = Versatz des Seitensatzes + Seiten-ID)
  <ziel>/DWIN_SET/48.ICL            Icons von Aussehen A (Zahlen, Texte, Pillen, Balken, Tasten)
  <ziel>/DWIN_SET/52.ICL            Icons von Aussehen B „Crema“ (dwin.yaml › crema)
  <ziel>/vorschau/                  start_<id>_<seite>.png mit den Anfangswerten, demo_<nn>_<lage>.png je Beispiel,
                                    für B dasselbe mit b_ davor
  protokoll/erzeugt/dwin.h          Header für die ESP-Firmware

Die Dateiformate stammen aus drei Open-Source-Werkzeugen (MIT bzw. MIT/Apache-2.0),
die die Dateien des DGUS-Tools nachbauen und gegen echte Projekte abgleichen:
omarchavezq/t5l-studio, sudo-atharva/uwin-studio, zcm-jx/dwin-dgus-t5l-codex-skill.
Details stehen in firmware/dwin/LIESMICH.md.

Gezeichnet wird vierfach vergrößert und dann verkleinert (glatte Rundungen und Linien). Schrift: Montserrat Medium
(firmware/dwin/schriften), „fett“ verstärkt die Striche leicht; ein Lauf kann mit `schrift: <datei>` eine andere TTF aus
firmware/dwin/schriften nehmen (Aussehen C: Roboto Condensed). Symbole: firmware/dwin/symbole.py.
Leuchtschein (Aussehen C): Elemente mit `glimm: [[sigma, deckkraft], …]` bekommen einen weichgezeichneten Schein in
ihrer Farbe unter die Schrift, gerechnet wie firmware/display/werkzeuge/schrift_pil.py (mehrere text-shadow).
"""
from __future__ import annotations

import argparse
import copy
import io
import re
import struct
import sys
from pathlib import Path

import yaml
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
import symbole  # noqa: E402

HIER = Path(__file__).resolve().parent
PROJEKT = HIER.parent.parent
YAML = PROJEKT / "protokoll" / "dwin.yaml"
PROTOKOLL = PROJEKT / "protokoll" / "protokoll.yaml"
RR_C = PROJEKT / "firmware" / "gemeinsam" / "rr_protokoll.c"
RR_H = PROJEKT / "firmware" / "gemeinsam" / "rr_protokoll.h"
HEADER = PROJEKT / "protokoll" / "erzeugt" / "dwin.h"
SCHRIFT_TEXT = HIER / "schriften" / "Montserrat-Medium.ttf"

SEKTOR = 256 * 1024
JPEG_QUALITAET = 90        # Seitenbilder
JPEG_QUALITAET_ICONS = 85  # Icons: am Bild nicht von 90 zu unterscheiden, 48.ICL rund 10 % kleiner (Budget 1 MB)
S = 4                      # Vergrößerung beim Zeichnen
FETT = 0.02                # Strichverstärkung „fett“ je Seite, Anteil der Schriftgröße


# ---------------------------------------------------------------- Laden

def laden(pfad: Path = YAML) -> dict:
    """YAML einer Quelle. `erweitert: <Datei>` (im selben Ordner) heißt: Diese Datei ergänzt nur die genannte."""
    with open(pfad, encoding="utf-8") as f:
        quelle = yaml.safe_load(f)
    if "erweitert" in quelle:
        return umbauen(erweitern(laden(Path(pfad).parent / quelle.pop("erweitert")), quelle))
    return quelle


def umbauen(quelle: dict) -> dict:
    """eigen › umbau: die wenigen Stellen, an denen ein Zusatz Werte seiner Grundlage ändert. wo ist der Weg durch die YAML
    (Schlüssel, oder ein Muster, das jeden passenden Listeneintrag wählt), setze überschreibt, dazu hängt an, entferne
    nimmt aus der Liste am Ende des Wegs jeden Eintrag, der zu einem der Muster passt. Jeder Weg und jedes Muster muss
    etwas treffen, damit eine geänderte Grundlage nicht still vorbeigeht."""
    schritte = (quelle.get("eigen") or {}).get("umbau")
    if not schritte:
        return quelle
    quelle = copy.deepcopy(quelle)                # YAML-Anker teilen sonst Objekte
    for s in schritte:
        ziele = [quelle]
        for teil in s["wo"]:
            if isinstance(teil, dict):
                ziele = [e for z in ziele for e in z if isinstance(e, dict) and all(e.get(k) == v for k, v in teil.items())]
            else:
                ziele = [z[teil] for z in ziele if teil in z]
        if not ziele:
            raise ValueError(f"umbau: {s['wo']} trifft nichts")
        for muster in s.get("entferne") or []:
            def passt(e, muster=muster):
                return isinstance(e, dict) and all(e.get(k) == v for k, v in muster.items())
            if not any(passt(e) for z in ziele for e in z):
                raise ValueError(f"umbau: {s['wo']} entferne {muster} trifft nichts")
            for z in ziele:
                z[:] = [e for e in z if not passt(e)]
        for z in ziele:
            if "entferne" in s:
                break
            if "dazu" in s:
                z.extend(copy.deepcopy(s["dazu"]))
            else:
                z.update(copy.deepcopy(s["setze"]))
    return quelle


def erweitern(basis, zusatz, ort: str = ""):
    """basis mit den Ergänzungen aus zusatz: Listen angehängt, neue Schlüssel dazu. Einen vorhandenen Wert ändern geht
    nicht (ValueError), so bleibt alles aus basis, wie es ist."""
    if isinstance(basis, dict) and isinstance(zusatz, dict):
        erg = dict(basis)
        for k, v in zusatz.items():
            erg[k] = erweitern(basis[k], v, f"{ort} › {k}".removeprefix(" › ")) if k in basis else v
        return erg
    if isinstance(basis, list) and isinstance(zusatz, list):
        return basis + zusatz
    if basis != zusatz:
        raise ValueError(f"{ort}: der Zusatz ändert {basis!r} in {zusatz!r}, er darf nur ergänzen")
    return basis


def farbe(cfg: dict, name: str | None, standard: str = "text") -> tuple[int, int, int]:
    wert = cfg["farben"].get(name or standard, name or cfg["farben"][standard])
    wert = wert.lstrip("#")
    if len(wert) != 6:
        raise ValueError(f"unbekannte Farbe {name!r}")
    return tuple(int(wert[i:i + 2], 16) for i in (0, 2, 4))


def _mischen(a, b, anteil: float):
    return tuple(round(x * (1 - anteil) + y * anteil) for x, y in zip(a, b))


_schriften: dict = {}


def schrift(groesse: float, datei: str | None = None) -> ImageFont.FreeTypeFont:
    """Schrift in Zeichengröße (schon vergrößert); datei = TTF in firmware/dwin/schriften, sonst Montserrat Medium."""
    g = round(groesse)
    if (datei, g) not in _schriften:
        _schriften[(datei, g)] = ImageFont.truetype(str(HIER / "schriften" / datei if datei else SCHRIFT_TEXT), g)
    return _schriften[(datei, g)]


_protokoll: dict | None = None


def protokoll() -> dict:
    global _protokoll
    if _protokoll is None:
        with open(PROTOKOLL, encoding="utf-8") as f:
            _protokoll = yaml.safe_load(f)
    return _protokoll


def absicht_bereich(art: str) -> tuple[int, int]:
    for a in protokoll()["absichten"]:
        if a["art"] == art:
            lo, hi = a["bereich"]
            return int(lo), int(hi)
    raise ValueError(f"Absicht {art} fehlt in protokoll.yaml")


def rr_nummern() -> dict[str, int]:
    """Fehlernamen der Ersatzplatine (RR_F_<NAME> in firmware/gemeinsam/rr_protokoll.h) → Nummer."""
    return {m.group(1): int(m.group(2)) for m in re.finditer(r"RR_F_(\w+)\s*=\s*(\d+)", RR_H.read_text("utf-8"))
            if m.group(1) != "ANZAHL"}


def rr_fehler() -> dict[int, str]:
    """Fehlertexte der Ersatzplatine: Nummer → Text aus rr_fehler_text (firmware/gemeinsam/rr_protokoll.c)."""
    nummern = rr_nummern()
    texte = {}
    for m in re.finditer(r'case RR_F_(\w+): return "([^"]*)";', RR_C.read_text("utf-8")):
        texte[nummern[m.group(1)]] = m.group(2)
    if not texte:
        raise ValueError("rr_fehler_text nicht gefunden")
    return dict(sorted(texte.items()))


def platzhalter(cfg: dict, text: str) -> str:
    text = re.sub(r"\{bereich:(\w+)\}", lambda m: "{}–{}".format(*absicht_bereich(m.group(1))), text)
    return text.replace("{version}", str(cfg["version"]))


# ---------------------------------------------------------------- Zeichnen

class Leinwand:
    """Zeichenfläche in Pixeln des Ziels, intern S-fach vergrößert.

    Leuchtschein in zwei Durchgängen (mit_schein): zuerst zeichnen alle Elemente mit `glimm` nur in Masken (je Farbe
    und Schein eine, mit Rand `pad` rundherum, damit der Schein über den Zellrand hinaus richtig weich wird), daraus
    entsteht der Schein auf dem Grund; dann wird alles normal darüber gezeichnet."""

    def __init__(self, cfg: dict, w: int, h: int, grund: str):
        self.cfg, self.w, self.h = cfg, w, h
        self.im = Image.new("RGB", (w * S, h * S), farbe(cfg, grund))
        self.d = ImageDraw.Draw(self.im)
        self.masken: dict | None = None   # im Maskendurchgang: (Farbe, Schein) → Maske (S-fach, mit Rand pad)
        self.pad = 0

    def f(self, name):
        return farbe(self.cfg, name)

    def _zeichner(self, f, glimm, dx: float = 0):
        """(ImageDraw, Füllung, Versatz in S-Pixeln): normal auf das Bild, im Maskendurchgang nur Elemente mit Schein
        in ihre Maske (None = nicht zeichnen)."""
        if self.masken is None:
            return self.d, self.f(f), 0
        if not glimm:
            return None, None, 0
        schluessel = (self.f(f), tuple(tuple(g) for g in glimm))
        m = self.masken.get(schluessel)
        if m is None:
            m = self.masken[schluessel] = Image.new("L", ((self.w + 2 * self.pad) * S, (self.h + 2 * self.pad) * S), 0)
        return ImageDraw.Draw(m), 255, round(self.pad * S + dx * S)

    def rechteck(self, x, y, w, h, r=0, f="kachel", rand=None, randbreite=0, glimm=None):
        d, fill, o = self._zeichner(rand if (self.masken is not None and rand) else f, glimm)
        if d is None:
            return
        box = (round(x * S) + o, round(y * S) + o, round((x + w) * S) - 1 + o, round((y + h) * S) - 1 + o)
        if self.masken is not None and rand:
            # Rahmen leuchten: nur der Rand in die Maske
            d.rounded_rectangle(box, radius=round(r * S), fill=None, outline=255, width=round(randbreite * S))
            return
        d.rounded_rectangle(box, radius=round(r * S), fill=fill,
                            outline=(self.f(rand) if self.masken is None else 255) if rand else None,
                            width=round(randbreite * S))

    def kreis(self, cx, cy, r, f, glimm=None):
        d, fill, o = self._zeichner(f, glimm)
        if d is None:
            return
        d.ellipse(((cx - r) * S + o, (cy - r) * S + o, (cx + r) * S + o, (cy + r) * S + o), fill=fill)

    def linie(self, x0, y0, x1, y1, f="linie", breite=1):
        if self.masken is not None:
            return
        # Haarlinie genau auf ganze Pixel: als Rechteck
        self.d.rectangle((round(x0 * S), round(y0 * S), round(x1 * S) + S - 1 if x1 > x0 else round(x0 * S) + breite * S - 1,
                          round(y1 * S) + S - 1 if y1 > y0 else round(y0 * S) + breite * S - 1), fill=self.f(f))

    def symbol(self, name, x, y, g, f="text", strich=1.8, glimm=None):
        d, fill, o = self._zeichner(f, glimm)
        if d is None:
            return
        symbole.zeichnen(d, name, x * S + o, y * S + o, g * S, fill, strich)

    @staticmethod
    def lauf_breite(laeufe: list[dict]) -> float:
        return sum(l.get("vor", 0) + schrift(l["g"] * S, l.get("schrift")).getlength(l["t"]) / S
                   + l.get("sperrung", 0) * len(l["t"]) for l in laeufe)

    def laeufe(self, laeufe: list[dict], x: float, y: float, anker: str = "l", dx: float = 0):
        """Läufe nebeneinander auf der Schriftlinie y; anker l/r/m bezieht sich auf x. Ein Lauf mit `hoch` steht so
        viele px über der Schriftlinie (hochgestelltes Grad). dx verschiebt nur im Maskendurchgang (Nachbarn)."""
        breite = self.lauf_breite(laeufe)
        x0 = x if anker == "l" else x - breite if anker == "r" else x - breite / 2
        for l in laeufe:
            x0 += l.get("vor", 0)
            fs = schrift(l["g"] * S, l.get("schrift"))
            fett = l.get("fett") or 0
            st = round(l["g"] * S * FETT * (1 if fett is True else fett))
            sp = l.get("sperrung", 0)
            d, fill, o = self._zeichner(l["f"], l.get("glimm"), dx)
            yl = (y - l.get("hoch", 0)) * S
            # Mit Sperrung Zeichen für Zeichen (wie CSS letter-spacing: Abstand nach jedem Zeichen)
            for teil in ([l["t"]] if not sp else list(l["t"])):
                if teil and d is not None:
                    d.text((x0 * S + o, yl + (o - round(dx * S))), teil, font=fs, fill=fill, anchor="ls",
                           stroke_width=st, stroke_fill=fill)
                x0 += fs.getlength(teil) / S + (sp if sp else 0)

    def mit_schein(self, zeichnen, pad: int, rand=(0, 0, 0, 0), nachbarn=None, naht=None):
        """zeichnen() zweimal aufrufen: Masken für den Schein, Schein auf den Grund, dann alles normal.
        rand = Breite in px (oben, rechts, unten, links), über die der Schein zum Zellrand hin auf 0 ausläuft; 0 = kein
        Auslaufen (Kante an einem Zahlenpaar, dort setzt der Nachbar fort). nachbarn(lw) zeichnet im Maskendurchgang
        zusätzlich, was außerhalb der Zelle leuchtet (gemittelter Nachbar eines Paars).
        naht = (masken(lw), seite, weite): an der Kante eines Paars (seite rechts/links) geht der Schein über `weite` px
        in den Schein der Masken über, die beide Hälften gleich rechnen (Mittel aller Werte beider Seiten). So stimmt der
        Schein an der Kante links und rechts überein, wie auch immer die Ziffern drüben aussehen."""
        self.masken, self.pad = {}, pad
        zeichnen()
        eigen, self.masken = self.masken, {}
        if nachbarn:
            nachbarn(self)
        drueben = self.masken
        ziel = naht[0](self) if naht else {}
        self.masken = None
        w, h = self.w, self.h
        fenster = _fenster(w, h, rand)
        gewicht = _naht_gewicht(w, h, naht[1], naht[2]) if naht else None
        leer = Image.new("L", (w, h), 0)

        def schein(m, glimm):
            if m is None or not glimm:
                return leer
            klein = m.resize((w + 2 * pad, h + 2 * pad), Image.LANCZOS)
            return schein_maske(klein, glimm).crop((pad, pad, pad + w, pad + h))
        # Weiter Schein (Sigma ab 3) aus eigenen und Nachbar-Ziffern, an der Naht in den gemeinsamen übergehend; der
        # scharfe Schein nah am Strich nur aus den eigenen Ziffern (sonst zeichnen sich gemittelte Ziffern ab)
        for (rgb, glimm) in list(dict.fromkeys(list(eigen) + list(drueben) + list(ziel))):
            weit = [c for c in glimm if c[0] >= 3]
            scharf = [c for c in glimm if c[0] < 3]
            m = eigen.get((rgb, glimm))
            if (rgb, glimm) in drueben:
                m = drueben[(rgb, glimm)] if m is None else ImageChops.lighter(m, drueben[(rgb, glimm)])
            g = schein(m, weit)
            if gewicht is not None:
                g = Image.composite(schein(ziel.get((rgb, glimm)), weit), g, gewicht)
            g = ImageChops.screen(g, schein(eigen.get((rgb, glimm)), scharf))
            if fenster is not None:
                g = ImageChops.multiply(g, fenster)
            self.im = Image.composite(Image.new("RGB", self.im.size, rgb), self.im,
                                      g.resize(self.im.size, Image.BILINEAR))
        self.d = ImageDraw.Draw(self.im)
        zeichnen()

    def bild(self) -> Image.Image:
        return self.im.resize((self.w, self.h), Image.LANCZOS)


def schein_maske(m: Image.Image, glimm) -> Image.Image:
    """Deckung des Leuchtscheins aus einer Maske: weichgezeichnete Kopien übereinander (wie schrift_pil.schein)."""
    rest = Image.new("L", m.size, 255)
    for sigma, deck in glimm:
        weich = m.filter(ImageFilter.GaussianBlur(sigma)).point(lambda v, d=deck: 255 - round(v * d))
        rest = ImageChops.multiply(rest, weich)
    return rest.point(lambda v: 255 - v)


def _naht_gewicht(w: int, h: int, seite: str, weite: float) -> Image.Image:
    """Anteil 0–255 je Pixel, mit dem der gemeinsame Schein an der Naht gilt: 255 an der Kante (seite rechts: x = w,
    links: x = 0), weich (smoothstep) auf 0 nach `weite` px."""
    def f(d):
        t = min(max(1 - (d + 0.5) / weite, 0.0), 1.0)
        return t * t * (3 - 2 * t)
    spalten = [round(255 * f(w - 1 - x if seite == "rechts" else x)) for x in range(w)]
    im = Image.new("L", (w, h))
    im.putdata(spalten * h)
    return im


def _fenster(w: int, h: int, rand) -> Image.Image | None:
    """Faktor 0–255 je Pixel: läuft zu den Seiten mit rand > 0 weich (smoothstep) auf 0 aus."""
    if not any(rand):
        return None
    o, r, u, l = rand

    def f(d, b):
        if b <= 0:
            return 1.0
        t = min(max((d + 0.5) / b, 0.0), 1.0)
        return t * t * (3 - 2 * t)
    spalten = [f(x, l) * f(w - 1 - x, r) for x in range(w)]
    zeilen = [f(y, o) * f(h - 1 - y, u) for y in range(h)]
    im = Image.new("L", (w, h))
    im.putdata([round(255 * a * b) for b in zeilen for a in spalten])
    return im


LAUF_SCHLUESSEL = ("t", "g", "f", "fett", "vor", "sperrung", "schrift", "hoch", "glimm")


def _lauf(stil: dict | None, *teile: dict | None) -> dict:
    erg = {"t": "", "g": 16, "f": "text", "fett": False, "vor": 0}
    for t in (stil, *teile):
        if t:
            erg.update({k: v for k, v in t.items() if k in LAUF_SCHLUESSEL})
    return erg


def op_zeichnen(cfg: dict, lw: Leinwand, op: dict, dx: float = 0, dy: float = 0):
    """Ein Element aus hintergrund: oder form: (rect, linie, text, lauf, symbol)."""
    if "rect" in op:
        x, y, w, h = op["rect"]
        lw.rechteck(x + dx, y + dy, w, h, op.get("r", 0), op.get("f", "kachel"), op.get("rand"), op.get("randbreite", 0),
                    op.get("glimm"))
    elif "kreis" in op:
        cx, cy, r = op["kreis"]
        lw.kreis(cx + dx, cy + dy, r, op.get("f", "text"), op.get("glimm"))
    elif "linie" in op:
        if lw.masken is not None:
            return
        x0, y0, x1, y1 = op["linie"]
        lw.linie(x0 + dx, y0 + dy, x1 + dx, y1 + dy, op.get("f", "linie"), op.get("breite", 1))
    elif "symbol" in op:
        lw.symbol(op["symbol"], op["x"] + dx, op["y"] + dy, op["g"], op.get("f", "text"), op.get("strich", 1.8),
                  op.get("glimm"))
    elif "text" in op or "lauf" in op:
        laeufe = op.get("lauf") or [{"t": op["text"]}]
        laeufe = [_lauf(op, {"t": ""}, l) for l in laeufe]
        for l in laeufe:
            l["t"] = platzhalter(cfg, l["t"])
        lw.laeufe(laeufe, op["x"] + dx, op["y"] + dy, op.get("anker", "l"))
        if op.get("punkt"):
            # Zustand als Punkt und Wort (Aussehen C): Punkt 8 px vor dem Wort, mittig auf der Versalhöhe
            b = Leinwand.lauf_breite(laeufe)
            a = op.get("anker", "l")
            x0 = op["x"] + dx - (b if a == "r" else b / 2 if a == "m" else 0)
            r = op.get("punkt_r", 4.5)
            lw.kreis(x0 - 8 - r, op["y"] + dy - laeufe[0]["g"] * 0.325, r, op["punkt"], op.get("punkt_glimm"))
    else:
        raise ValueError(f"unbekanntes Element {op}")


# ---------------------------------------------------------------- Werte der Icon-Sätze

def ziffer_breite(lauf: dict) -> float:
    """Breite einer Tabellenziffer: Mittel aller Ziffern ohne die schmale „1“ (bei Roboto Condensed sind alle gleich)."""
    return sum(Leinwand.lauf_breite([{**lauf, "t": z, "vor": 0}]) for z in "023456789") / 9


def tabellenziffern(satz: dict, laeufe: list[dict]) -> list[dict]:
    """Jede Ziffer mittig in einer gleich breiten Stelle: Zahlen mit gleich vielen Ziffern sind gleich breit (Zahlenpaar
    an fester Kante, das als Ganzes mittig stehen soll). erste_links: {Ziffer: px}, um so viel rückt die erste Ziffer nach
    links, damit ihre Tinte für jede Zahl an derselben Stelle beginnt."""
    erg, rest, erste = [], 0.0, True
    for l in laeufe:
        st = _lauf(satz.get("stil"), l)
        for i, teil in enumerate(re.findall(r"\d|\D+", l["t"])):
            vor = rest + (l.get("vor", 0) if i == 0 else 0)
            rest = 0.0
            if teil.isdigit():
                rest = (ziffer_breite(st) - Leinwand.lauf_breite([{**st, "t": teil, "vor": 0}])) / 2
                vor += rest
                if erste:
                    links = satz.get("erste_links", {}).get(int(teil), 0)
                    vor -= links
                    rest += links
                erste = False
            erg.append({**l, "t": teil, "vor": vor})
    return erg


def _zahl_werte(satz: dict) -> list[dict]:
    erg = []
    for von, bis in satz.get("bereiche", []):
        for n in range(von, bis + 1):
            # mal: das Wort zählt in Schritten (Prozent, Sekunden in Fünfern); h, m: n als halbe Stunde des Tages
            teile = {"n": n * satz.get("mal", 1), "h": n // 2, "m": n % 2 * 30}
            w = {"name": None, "zahl": n, "lauf": [{**l, "t": l.get("t", "").format(**teile)} for l in satz.get("zahl", [{"t": "{n}"}])]}
            if satz.get("zahl_ton"):
                w["ton"] = satz["zahl_ton"]
            if satz.get("zahl_form"):
                w["form"] = satz["zahl_form"]
            eng = satz.get("zahl_eng")       # {ab, vor}: ab dieser Zahl die erste Ziffer enger an die zweite
            if eng and n >= eng["ab"]:
                erster, *rest = w["lauf"]
                w["lauf"] = [{**erster, "t": erster["t"][0]}, {**erster, "t": erster["t"][1:], "vor": eng["vor"]}] + rest
            if satz.get("tabelle"):          # Ziffern gleich breit (nur T5-Satz)
                w["lauf"] = tabellenziffern(satz, w["lauf"])
            nur = satz.get("nur_zahlen")     # [von, bis]: andere Zahlen schreibt N an diesem Ort nie, Icon bleibt leer
            if nur and not nur[0] <= n <= nur[1]:
                w["lauf"] = []
            erg.append(w)
    return erg


def _fehlertext_werte(cfg: dict, satz: dict) -> list[dict]:
    """Titel oder Handlung je Fehlernummer. Gleiche Texte stehen nur einmal im Satz (spart Icons); `nummern` nennt je
    Nummernkreis (m Maschine, r Ersatzplatine) die Fehler, die diesen Text zeigen."""
    fehler = protokoll().get("fehler") or []
    if satz["quelle"] == "titel":
        roh = [("m", f["nummer"], f["titel"]) for f in fehler]
        roh += [("r", n, t) for n, t in rr_fehler().items()]
        anfang, ende = [{"name": "leer"}], [{"name": "unbekannt", "t": "Unbekannter Fehler"}]
    else:
        roh = [("m", f["nummer"], f["tun"]) for f in fehler if f.get("tun")]
        roh += [("r", n, t) for n, t in _fehler_tun_r(cfg)]
        anfang = [{"name": "leer"},
                  {"name": "allgemein", "t": "Ursache beheben. Einzelheiten stehen in der App unter Meldungen."}]
        ende = []
    werte: list[dict] = []
    je_text: dict[str, dict] = {}
    for kreis, nr, text in roh:
        w = je_text.get(text)
        if w is None:
            w = je_text[text] = {"name": f"{kreis}_{nr}", "t": text, "nummern": {"m": [], "r": []}}
            werte.append(w)
        w["nummern"][kreis].append(nr)
    return anfang + werte + ende


def _fehler_tun_r(cfg: dict) -> list[tuple[int, str]]:
    """Handlungen zu den Fehlern der Ersatzplatine aus dwin.yaml › fehler_tun_r (Schlüssel = RR_F_<NAME>)."""
    nummern = rr_nummern()
    tun = cfg.get("fehler_tun_r") or {}
    fremd = sorted(set(tun) - set(nummern))
    if fremd:
        raise ValueError(f"fehler_tun_r: unbekannte Fehlernamen {fremd} (rr_protokoll.h)")
    fehlt = sorted(set(nummern) - set(tun))
    if fehlt:
        raise ValueError(f"fehler_tun_r: Handlung fehlt für {fehlt}")
    return [(nummern[n], tun[n]) for n in sorted(tun, key=nummern.get)]


ZEITLEISTE_POS = ("links", "mitte", "rechts")
ZEITLEISTE_ZIEL = ("kein", "anfang", "mitte", "ende", "einzeln")


def satz_werte(cfg: dict, satz: dict) -> list[dict]:
    """Alle Werte eines Satzes in Index-Reihenfolge: benannte zuerst, dann die Zahlen der Bereiche."""
    art = satz.get("art", "text")
    if art in ("balken", "fuellstand") or (art == "segmente" and "stufen" in satz):
        werte = [{"name": None, "stufe": i} for i in range(satz["stufen"] + 1)]
        return [{**w, "ton": t} for t in satz["toene"] for w in werte] if satz.get("toene") else werte
    if art in ("schalter", "schalter_rahmen"):
        return [{"name": w} for w in satz["werte"]]
    if art in ("zeitleiste", "glasreihe", "segment"):
        return [{"name": None, "pos": p, "voll": v, "ziel": z}
                for p in range(3) for v in range(2) for z in range(5)]
    if art == "fehlertext":
        return _fehlertext_werte(cfg, satz)
    werte = [dict(w) for w in satz.get("werte", [])] + _zahl_werte(satz)
    if satz.get("toene"):
        # Ein Block je Ton (Aussehen C: Farbe der großen Zahl nach Zustand), Index = Ton · je Ton + Index im Block.
        # zahl_je_ton: die Zahlen eines Tons mit eigenem Lauf (z. B. „{n}“ mit „°C“ bzw. „°F“ im selben Icon)
        je = satz.get("zahl_je_ton") or {}
        return [{**w, "ton": t, **({"lauf": [{**l, "t": l.get("t", "").format(n=w["zahl"])} for l in je[t]]}
                                   if t in je and w.get("zahl") is not None else {})}
                for t in satz["toene"] for w in werte]
    return werte


def bereiche_pruefen(satz_name: str, satz: dict):
    """Bereiche, die aus protokoll.yaml stammen sollen (bereiche_aus), müssen dort genau so stehen."""
    for (von, bis), art in zip(satz.get("bereiche", []), satz.get("bereiche_aus", [])):
        if (von, bis) != absicht_bereich(art):
            raise ValueError(f"{satz_name}: Bereich {von}–{bis}, protokoll.yaml › {art} sagt "
                             "{}–{}".format(*absicht_bereich(art)))


# ---------------------------------------------------------------- Icons

def _ton(cfg, name):
    t = cfg["toene"][name]
    return t["grund"], t["schrift"]


def _text_laeufe(cfg, satz, wert) -> list[dict] | None:
    """Läufe eines Werts: Grundschrift des Satzes, Farbe des Werts (oder seines Tons, siehe toene), dann der Lauf."""
    if not (wert.get("lauf") or wert.get("t")):
        return None
    f = wert.get("f") or (satz.get("ton_f") or {}).get(wert.get("ton"))
    laeufe = [_lauf(satz.get("stil"), wert.get("stil"), {"f": f} if f else None, l)
              for l in (wert.get("lauf") or [{"t": wert["t"]}])]
    for l in laeufe:
        l["t"] = platzhalter(cfg, l["t"])
    return laeufe


ANKER = {"links": "l", "rechts": "r", "mitte": "m"}


def _schein_rand(glimm_listen) -> int:
    """Rand in px, den der Schein über das Element hinaus braucht (3 Sigma)."""
    sig = [g[0] for gl in glimm_listen if gl for g in gl]
    return int(3 * max(sig)) + 2 if sig else 0


def icon_text(cfg, satz, wert):
    w, h = satz["zelle"]
    lw = Leinwand(cfg, w, h, wert.get("grund", satz["grund"]))
    laeufe = _text_laeufe(cfg, satz, wert)
    anker = ANKER[satz.get("ausrichtung", "links")]
    formen = satz.get("form", []) + wert.get("form", [])

    def zeichnen():
        for op in formen:
            op_zeichnen(cfg, lw, op)
        if laeufe:
            lw.laeufe(laeufe, satz.get("x", 0), satz["grundlinie"], anker)
            if wert.get("punkt"):
                # Zustand als Punkt und Wort (Aussehen C): Punkt links vor dem Text, mittig zur Versalhöhe
                b = Leinwand.lauf_breite(laeufe)
                x0 = satz.get("x", 0) - (b if anker == "r" else b / 2 if anker == "m" else 0)
                r = satz.get("punkt_r", 4)
                lw.kreis(x0 - satz.get("punkt_abstand", 8) - r, satz["grundlinie"] - laeufe[0]["g"] * 0.325, r, wert["punkt"],
                         wert.get("punkt_glimm", satz.get("punkt_glimm")))

    glimm = [l.get("glimm") for l in laeufe or []] + [op.get("glimm") for op in formen] + \
        [wert.get("punkt_glimm", satz.get("punkt_glimm")) if wert.get("punkt") else None]
    naht = satz.get("naht")
    # Naht eines Zahlenpaars: eine Zahl schließt immer an den gemeinsamen Schein an, die vordere Hälfte ohne Ziffer
    # nur, wenn der Satz das sagt (naht.leer: auch einstellige Zahlen kommen vor, z. B. Sekunden 0–9)
    an_naht = naht and (wert.get("zahl") is not None and bool(laeufe) or
                        (naht["seite"] == "rechts" and naht.get("leer") and wert.get("zahl") is None and not laeufe))
    if an_naht:
        glimm.append((satz.get("stil") or {}).get("glimm"))
    pad = _schein_rand(glimm)
    if pad:
        nachbarn = (lambda lw_: _naht_nachbarn(cfg, satz, wert, lw_)) if naht else None
        lw.mit_schein(zeichnen, pad + (satz.get("naht_breite", 0) if naht else 0), satz.get("schein_rand", (0, 0, 0, 0)),
                      nachbarn, (lambda lw_: _naht_mittel(cfg, satz, wert, lw_), naht["seite"],
                                 naht.get("weite", 16)) if an_naht else None)
    else:
        zeichnen()
    return lw.bild()


_NAHT_CACHE: dict = {}


def _paar_bevoelkerung(cfg, satz, ton) -> tuple[list[dict], int]:
    """Werte eines Paar-Satzes, die an der Naht leuchten können: Zahlen (im Ton) mit Text; dazu die Zahl der leeren
    Werte, die als „ohne Schein“ mitzählen (naht.leer der vorderen Hälfte)."""
    werte = [w for w in satz_werte(cfg, satz) if w.get("ton") == ton]
    zahlen = [w for w in werte if w.get("zahl") is not None and _text_laeufe(cfg, satz, w)]
    leer = sum(1 for w in werte if w.get("zahl") is None and not _text_laeufe(cfg, satz, w)) \
        if (satz.get("naht") or {}).get("leer") else 0
    return zahlen, leer


def _naht_mittel(cfg, satz, wert, lw) -> dict:
    """Masken des gemeinsamen Scheins an der Naht: Mittel aller Ziffern der eigenen Hälfte und der Gegenseite (beide
    Hälften rechnen dasselbe, jede in ihrer Zelle). Je Satz und Ton nur einmal."""
    schl = (id(satz), wert.get("ton"), lw.w, lw.h, lw.pad)
    if schl in _NAHT_CACHE:
        return _NAHT_CACHE[schl]
    naht = satz["naht"]
    partner = cfg["iconsaetze"][naht["partner"]]
    rechts = naht["seite"] == "rechts"
    eigene = lw.masken
    erg: dict = {}
    for s_, x, a in ((satz, satz.get("x", 0), ANKER[satz.get("ausrichtung", "links")]),
                     (partner, (satz["zelle"][0] + partner.get("x", 0)) if rechts
                      else (partner.get("x", 0) - partner["zelle"][0]), ANKER[partner.get("ausrichtung", "links")])):
        zahlen, leer = _paar_bevoelkerung(cfg, s_, wert.get("ton"))
        summe: dict = {}
        for k, pw in enumerate(zahlen):
            lw.masken = {}
            lw.laeufe(_text_laeufe(cfg, s_, pw), x, s_["grundlinie"], a)
            for key, m in lw.masken.items():
                summe[key] = m if key not in summe else Image.blend(summe[key], m, 1 / (k + 1))
        if leer and zahlen:
            anteil = len(zahlen) / (len(zahlen) + leer)
            summe = {key: m.point(lambda v, a_=anteil: round(v * a_)) for key, m in summe.items()}
        for key, m in summe.items():
            erg[key] = ImageChops.lighter(erg[key], m) if key in erg else m
    lw.masken = eigene
    _NAHT_CACHE[schl] = erg
    return erg


def _naht_nachbarn(cfg, satz, wert, lw):
    """Schein des Nachbarn an der festen Kante eines Zahlenpaars (Aussehen C). Jedes Icon kennt nur seine eigenen
    Ziffern; der Schein der Ziffer jenseits der Kante fehlte sonst und gäbe an der Kante einen Sprung. Deshalb leuchtet
    in jedes Icon der Mittelwert aller Ziffern hinein, die drüben stehen können (gleicher Ton). Rechts (vordere Hälfte):
    immer, links (letzte Ziffer): nur bei einer Zahl, denn zum Strich gehört keine vordere Ziffer."""
    naht = satz["naht"]
    partner = cfg["iconsaetze"][naht["partner"]]
    rechts = naht["seite"] == "rechts"
    if not rechts and wert.get("zahl") is None:
        return
    kandidaten = [pw for pw in satz_werte(cfg, partner)
                  if pw.get("zahl") is not None and pw.get("ton") == wert.get("ton") and pw.get("lauf")]
    if not kandidaten:
        return
    pa = ANKER[partner.get("ausrichtung", "links")]
    px = (satz["zelle"][0] + partner.get("x", 0)) if rechts else (partner.get("x", 0) - partner["zelle"][0])
    eigene, summe = lw.masken, {}
    for k, pw in enumerate(kandidaten):
        lw.masken = {}
        lw.laeufe(_text_laeufe(cfg, partner, pw), px, partner["grundlinie"], pa)
        for schl, m in lw.masken.items():
            summe[schl] = m if schl not in summe else Image.blend(summe[schl], m, 1 / (k + 1))
    lw.masken = eigene
    for schl, m in summe.items():
        eigene[schl] = ImageChops.lighter(eigene[schl], m) if schl in eigene else m


def icon_pille(cfg, satz, wert):
    w, h = satz["zelle"]
    grund, schrift_f = _ton(cfg, wert["ton"])
    lw = Leinwand(cfg, w, h, satz["grund"])
    if satz["seite"] == "links":
        lw.rechteck(0, 0, w + h, h, h / 2, grund)
        x = 18
        if wert.get("symbol"):
            lw.symbol(wert["symbol"], 18, (h - 20) / 2, 20, schrift_f, 2.4 if wert["symbol"] == "check" else 1.8)
            x = 46
        if wert.get("t"):
            lw.laeufe([_lauf({"g": 19, "f": schrift_f, "fett": True}, {"t": wert["t"]})], x, 28)
    else:
        lw.rechteck(-h, 0, w + h, h, h / 2, grund)
        t = wert.get("t") or (wert["lauf"][0]["t"] if wert.get("lauf") else "")
        if t:
            # Entwurf: rechte Angabe mit 85 % Deckkraft
            cfg_f = dict(cfg["farben"])
            ff = _mischen(farbe(cfg, schrift_f), farbe(cfg, grund), 0.15)
            cfg_f["_pille_r"] = "#%02X%02X%02X" % ff
            lw.cfg = {**cfg, "farben": cfg_f}
            lw.laeufe([_lauf({"g": 15, "f": "_pille_r", "fett": True}, {"t": t})], w - 18, 26, "r")
    return lw.bild()


def icon_taste(cfg, satz, wert):
    """Taste: Fläche (optional mit Rand) und Text, mittig. Aussehen C: `einzug` lässt Platz für den Schein des Rahmens
    (`glimm`, je Wert abschaltbar mit glimm: null), Rand und Schrift je Wert (rand, stil)."""
    w, h = satz["zelle"]
    lw = Leinwand(cfg, w, h, satz["grund"])
    e = satz.get("einzug", 0)
    glimm = wert.get("glimm", satz.get("glimm"))
    lauf = None
    if wert.get("t"):
        lauf = _lauf(satz.get("stil"), wert.get("stil"), {"t": wert["t"]}, {"f": wert["f"]} if wert.get("f") else None)

    def zeichnen():
        if not wert.get("ohne_flaeche"):
            lw.rechteck(e, e, w - 2 * e, h - 2 * e, satz.get("radius", h / 2 - e), satz["flaeche"],
                        wert.get("rand", satz.get("rand")), satz.get("randbreite", 0), glimm)
        if lauf:
            sg = lauf["g"] + 4
            breite = lw.lauf_breite([lauf]) + (sg + 10 if wert.get("symbol") else 0)
            x = (w - breite) / 2
            if wert.get("symbol"):
                lw.symbol(wert["symbol"], x, (h - sg) / 2, sg, lauf["f"])
                x += sg + 10
            lw.laeufe([lauf], x + (lauf.get("sperrung", 0) / 2 if not wert.get("symbol") else 0),
                      h / 2 + lauf["g"] * satz.get("kappe", 0.35))
    pad = _schein_rand([glimm, lauf.get("glimm") if lauf else None]) if not wert.get("ohne_flaeche") else 0
    if pad:
        lw.mit_schein(zeichnen, pad)
    else:
        zeichnen()
    return lw.bild()


def icon_schalter(cfg, satz, wert):
    w, h = satz["zelle"]
    lw = Leinwand(cfg, w, h, satz["grund"])
    bw, bh = 51, 31
    x0, y0 = (w - bw) / 2, (h - bh) / 2
    r = bh / 2
    n = wert["name"]
    if n == "an":
        lw.rechteck(x0, y0, bw, bh, r, satz.get("an", "bereit"))
        lw.kreis(x0 + bw - r, y0 + r, r - 2.5, satz.get("knopf_an", "text"))
    elif n == "aus":
        lw.rechteck(x0, y0, bw, bh, r, satz.get("aus", "linie"))
        lw.kreis(x0 + r, y0 + r, r - 2.5, satz.get("knopf_aus", "gedaempft"))
    elif n in ("unbekannt", "gesperrt"):
        lw.rechteck(x0, y0, bw, bh, r, satz["grund"], "linie", 2)
        if n == "unbekannt":
            lw.laeufe([_lauf({"g": 18, "f": "gedaempft", "fett": True}, {"t": "–"})], w / 2, h / 2 + 6, "m")
        else:
            lw.symbol("lock", w / 2 - 8, h / 2 - 8, 16, "gedaempft")
    else:
        raise ValueError(f"unbekannter Schalterwert {n!r}")
    return lw.bild()


def icon_balken(cfg, satz, wert):
    w, h = satz["zelle"]
    lw = Leinwand(cfg, w, h, satz["grund"])
    lw.rechteck(0, 0, w, h, h / 2, satz["spur"])
    breite = w * wert["stufe"] / satz["stufen"]
    if breite > 0:
        lw.rechteck(0, 0, max(breite, h), h, h / 2, satz["farbe"])
    return lw.bild()


def icon_zeitleiste(cfg, satz, wert):
    w, h = satz["zelle"]
    r = satz["radius"]
    lw = Leinwand(cfg, w, h, satz["grund"])
    farbe_spur = satz["fuellung"] if wert["voll"] else satz["spur"]
    pos = ZEITLEISTE_POS[wert["pos"]]
    x0 = 0 if pos == "links" else -3 * r
    x1 = w if pos == "rechts" else w + 3 * r
    lw.rechteck(x0, 0, x1 - x0, h, r if pos != "mitte" else 0, farbe_spur)
    ziel = ZEITLEISTE_ZIEL[wert["ziel"]]
    if ziel != "kein":
        zx0 = 0 if ziel in ("anfang", "einzeln") else -20
        zx1 = w if ziel in ("ende", "einzeln") else w + 20
        lw.rechteck(zx0, 0, zx1 - zx0, h, 6, satz["fuellung"] if wert["voll"] else satz["ziel_grund"],
                    satz["ziel"], 2)
    return lw.bild()


def icon_meldung(cfg, satz, wert):
    w, h = satz["zelle"]
    lw = Leinwand(cfg, w, h, satz["grund"])
    if wert.get("t"):
        x = 0
        if wert.get("punkt"):
            lw.kreis(4, satz["grundlinie"] - 5, 3.5, wert["punkt"])
            x = 16
        lauf = _lauf(satz.get("stil"), {"t": wert["t"]}, {"f": wert["f"]} if wert.get("f") else None)
        if x + lw.lauf_breite([lauf]) > w:
            raise ValueError(f"Meldung „{wert['t']}“ zu lang für {w} px")
        lw.laeufe([lauf], x, satz["grundlinie"])
    return lw.bild()


def icon_umschalter(cfg, satz, wert):
    w, h = satz["zelle"]
    lw = Leinwand(cfg, w, h, satz["grund"])
    lw.rechteck(0, 0, w, h, h / 2, satz["flaeche"], satz.get("rand"), satz.get("randbreite", 0))
    n = len(satz["optionen"])
    aktiv = [x["name"] for x in satz["werte"]].index(wert["name"])
    tb = (w - 8) / n
    lw.rechteck(4 + aktiv * tb, 4, tb, h - 8, (h - 8) / 2, satz["aktiv"])
    g = satz.get("g", 16)
    for i, o in enumerate(satz["optionen"]):
        lauf = _lauf({"g": g, "fett": True, "f": satz.get("aktiv_schrift", "dunkel") if i == aktiv else "gedaempft"},
                     {"t": o})
        if Leinwand.lauf_breite([lauf]) > tb - 8:
            raise ValueError(f"Umschalter: „{o}“ passt nicht in {tb - 8:.0f} px")
        lw.laeufe([lauf], 4 + (i + 0.5) * tb, h / 2 + g * 0.35, "m")
    return lw.bild()


def _umbrechen(lw: Leinwand, text: str, lauf: dict, breite: float) -> list[str]:
    zeilen, akt = [], ""
    for wort in text.split():
        probe = f"{akt} {wort}".strip()
        if akt and lw.lauf_breite([{**lauf, "t": probe}]) > breite:
            zeilen.append(akt)
            akt = wort
        else:
            akt = probe
    if akt:
        zeilen.append(akt)
    return zeilen


def icon_fehlertext(cfg, satz, wert):
    w, h = satz["zelle"]
    lw = Leinwand(cfg, w, h, satz["grund"])
    if wert.get("t"):
        lauf = _lauf(satz.get("stil"), {"t": wert["t"]})
        zeilen = _umbrechen(lw, wert["t"], lauf, w)
        if len(zeilen) > satz["zeilen"]:
            raise ValueError(f"Fehlertext „{wert['t']}“ braucht {len(zeilen)} Zeilen, Platz für {satz['zeilen']}")
        zh = satz["zeilenhoehe"]
        y = (h - len(zeilen) * zh) / 2 + zh * 0.78
        for z in zeilen:
            lw.laeufe([{**lauf, "t": z}], w / 2, y, "m")
            y += zh
    return lw.bild()


# ---------------------------------------------------------------- Füllstände (Aussehen B „Crema“)
# Verläufe werden in Zielpixeln mit geordnetem Dithering (Bayer 4 × 4, ±½ Stufe) gerechnet, damit JPEG keine Bänder
# zeigt; Formen und Kanten entstehen wie überall vierfach vergrößert.

BAYER4 = (0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5)


def _stop_farbe(cfg, stops, anteil: float) -> tuple[float, float, float]:
    """Farbe im Verlauf: stops = [[anteil, farbe], …] aufsteigend."""
    pkt = [(a, farbe(cfg, f)) for a, f in stops]
    if anteil <= pkt[0][0]:
        return pkt[0][1]
    for (a0, f0), (a1, f1) in zip(pkt, pkt[1:]):
        if anteil <= a1:
            u = (anteil - a0) / (a1 - a0) if a1 > a0 else 0
            return tuple(x + (y - x) * u for x, y in zip(f0, f1))
    return pkt[-1][1]


def _verlauf(cfg, w: int, h: int, box, stops, richtung: str) -> Image.Image:
    """Bild w × h mit Verlauf über box (x0, y0, x1, y1), richtung v (oben → unten) oder h (links → rechts)."""
    x0, y0, x1, y1 = box
    daten = []
    for y in range(h):
        for x in range(w):
            if richtung == "v":
                a = (y + 0.5 - y0) / max(y1 - y0, 1e-6)
            else:
                a = (x + 0.5 - x0) / max(x1 - x0, 1e-6)
            c = _stop_farbe(cfg, stops, min(max(a, 0.0), 1.0))
            d = (BAYER4[(y % 4) * 4 + x % 4] + 0.5) / 16 - 0.5
            daten.append(tuple(min(255, max(0, int(k + d + 0.5))) for k in c))
    im = Image.new("RGB", (w, h))
    im.putdata(daten)
    return im


def _maske(w: int, h: int, *formen) -> Image.Image:
    """Schnitt mehrerer Formen als Maske in Zielgröße; Form = ("rund", x0, y0, x1, y1, r) oder ("eck", x0, y0, x1, y1)."""
    erg = None
    for f in formen:
        m = Image.new("L", (w * S, h * S), 0)
        d = ImageDraw.Draw(m)
        box = tuple(round(v * S) for v in f[1:5])
        if box[2] <= box[0] or box[3] <= box[1]:
            return Image.new("L", (w, h), 0)
        if f[0] == "rund":
            d.rounded_rectangle((box[0], box[1], box[2] - 1, box[3] - 1), radius=round(f[5] * S), fill=255)
        else:
            d.rectangle((box[0], box[1], box[2] - 1, box[3] - 1), fill=255)
        erg = m if erg is None else ImageChops.multiply(erg, m)
    return erg.resize((w, h), Image.LANCZOS)


def _deckend(im: Image.Image, cfg, f, maske: Image.Image, deckkraft: float = 1.0):
    if deckkraft < 1:
        maske = maske.point(lambda v: round(v * deckkraft))
    im.paste(Image.new("RGB", im.size, farbe(cfg, f)), (0, 0), maske)


def icon_fuellstand(cfg, satz, wert):
    """Glas (richtung v, Füllung steigt von unten, Crema-Kante, Glanzstreifen) oder liegende Röhre (richtung h,
    Füllung von links). Wert = Stufe 0 … stufen; Art skala: Wert = Zahl, Anteil im Bereich der Zahl."""
    w, h = satz["zelle"]
    rb = satz.get("randbreite", 2)
    r = satz.get("radius", min(w, h) / 2)
    lw = Leinwand(cfg, w, h, satz["grund"])
    lw.rechteck(0, 0, w, h, r, satz["rand"])
    lw.rechteck(rb, rb, w - 2 * rb, h - 2 * rb, r - rb, satz["innen"])
    im = lw.bild()
    stops = satz.get("fuellung")
    if satz.get("art") == "skala":
        anteil = 0.0
        if wert.get("zahl") is not None:
            for i, (von, bis) in enumerate(satz["bereiche"]):
                if von <= wert["zahl"] <= bis:
                    anteil = (wert["zahl"] - von + 1) / (bis - von + 1)
                    stops = satz["fuellung_je_bereich"][i]
    else:
        anteil = wert["stufe"] / satz["stufen"]
    innen = ("rund", rb, rb, w - rb, h - rb, r - rb)
    if satz["richtung"] == "v":
        oben = h - rb - (h - 2 * rb) * anteil
        fbox = (rb, oben, w - rb, h - rb)
    else:
        rechts = rb + (w - 2 * rb) * anteil
        fbox = (rb, rb, rechts, h - rb)
    if anteil > 0:
        m = _maske(w, h, innen, ("eck",) + fbox)
        im.paste(_verlauf(cfg, w, h, fbox, stops, satz["richtung"]), (0, 0), m)
        if satz.get("crema"):
            ch = min(satz.get("crema_hoehe", 7), fbox[3] - fbox[1])
            _deckend(im, cfg, satz["crema"], _maske(w, h, innen, ("eck", rb, oben, w - rb, oben + ch)), 0.95)
        gl = satz.get("glanz")
        if gl and fbox[3] - fbox[1] > gl["oben"] + gl["unten"] + 4:
            gx = rb + (w - 2 * rb) * gl["x"]
            _deckend(im, cfg, gl["f"], _maske(w, h, innen, ("rund", gx, oben + gl["oben"], gx + gl["breite"],
                                                            h - rb - gl["unten"], gl["breite"] / 2)), gl["deckkraft"])
    return im


def _schuss_glas(satz) -> dict:
    """Maße des Shot-Glases aus Reihen: unten und oben je `ende` hoch (mit Rand), dazwischen 38 Reihen à `reihe`."""
    ende, reihe = satz["ende"], satz["reihe"]
    return {"ende": ende, "reihe": reihe, "hoehe": 2 * ende + 38 * reihe}


def _glas_spalten(cfg, satz, w: int) -> list[tuple[int, int, int]]:
    """Füllfarbe je Spalte: flache Füllung mit runder Schattierung (Mitte links heller, Ränder dunkler)."""
    basis = farbe(cfg, satz["fuellung"])
    erg = []
    for x in range(w):
        u = (x + 0.5) / w
        k = 1.06 - 0.22 * (u - 0.35) ** 2 / 0.4225 if u < 0.35 else 1.06 - 0.26 * ((u - 0.35) / 0.65) ** 2
        erg.append(tuple(min(255, round(c * k)) for c in basis))
    return erg


def icon_glasreihe(cfg, satz, wert):
    """Eine Reihe (1 s) des stehenden Shot-Glases. Wert wie die Zeitleiste (pos · 10 + voll · 5 + ziel). Satz mit
    teil ende (Zelle ende hoch): pos 0 = unterste Reihe, pos 2 = oberste, beide mit der Rundung; teil mitte (Zelle
    reihe hoch): pos 1. N schreibt in eine Stelle nur Werte ihrer Lage (Stelle 0 pos 0, Stelle 39 pos 2, sonst pos 1),
    die übrigen Werte des Satzes zeigt die Stelle nie; sie sind da, weil jede Stelle den ganzen Wertebereich hat.
    Füllung flach (eine Reihe kennt die Füllkante nicht), Zielband als Tönung, gestrichelte Linien am Anfang (unten)
    und Ende (oben)."""
    g = _schuss_glas(satz)
    w = satz["zelle"][0]
    hg = g["hoehe"]
    rb = satz.get("randbreite", 2)
    r = satz["radius"]
    teil = "mitte" if satz["teil"] == "mitte" else "oben" if wert["pos"] == 2 else "unten"
    y0 = 0 if teil == "oben" else hg - g["ende"] if teil == "unten" else hg // 2
    h = g["ende"] if teil != "mitte" else g["reihe"]
    if satz["zelle"][1] != h:
        raise ValueError(f"Glasreihe {teil}: Zelle {satz['zelle']} passt nicht zur Reihenhöhe {h}")
    ziel = ZEITLEISTE_ZIEL[wert["ziel"]]
    # ganzes Glas im Zustand dieser Reihe zeichnen, dann die Reihe ausschneiden
    lw = Leinwand(cfg, w, hg, satz["grund"])
    lw.rechteck(0, 0, w, hg, r, satz["rand"])
    innen_f = satz["innen"]
    if ziel != "kein" and not wert["voll"]:
        cfg = {**cfg, "farben": {**cfg["farben"], "_band": "#%02X%02X%02X" % _mischen(
            farbe(cfg, satz["innen"]), farbe(cfg, satz["ziel"]), satz.get("band_deckkraft", 0.16))}}
        lw.cfg = cfg
        innen_f = "_band"
    lw.rechteck(rb, rb, w - 2 * rb, hg - 2 * rb, r - rb, innen_f)
    ganz = lw.bild()
    innen = _maske(w, hg, ("rund", rb, rb, w - rb, hg - rb, r - rb))
    if wert["voll"]:
        spalten = _glas_spalten(cfg, satz, w - 2 * rb)
        fill = Image.new("RGB", (w, hg))
        fill.putdata([spalten[min(max(x - rb, 0), len(spalten) - 1)] for _ in range(hg) for x in range(w)])
        ganz.paste(fill, (0, 0), innen)
        gl = satz.get("glanz")
        if gl:
            gx = rb + (w - 2 * rb) * gl["x"]
            _deckend(ganz, cfg, gl["f"], _maske(w, hg, ("eck", gx, rb, gx + gl["breite"], hg - rb - gl["unten"])),
                     gl["deckkraft"])
    im = ganz.crop((0, y0, w, y0 + h))
    m = innen.crop((0, y0, w, y0 + h))
    # Linien: Anfang = untere Kante der Reihe (im Innenraum), Ende = obere Kante
    innen_oben = rb if teil == "oben" else 0
    innen_unten = h - rb if teil == "unten" else h
    d = ImageDraw.Draw(im)
    lf = farbe(cfg, satz["ziel"])
    strich, luecke, dicke = satz.get("strich", 6), satz.get("luecke", 4), satz.get("liniendicke", 2)
    zeilen = []
    if ziel in ("anfang", "einzeln"):
        zeilen += range(innen_unten - dicke, innen_unten)
    if ziel in ("ende", "einzeln"):
        zeilen += range(innen_oben, innen_oben + dicke)
    for y in zeilen:
        for x in range(rb, w - rb):
            if (x - rb) % (strich + luecke) < strich and m.getpixel((x, y)) > 128:
                d.point((x, y), fill=lf)
    return im


def icon_marke(cfg, satz, wert):
    """Zahl neben dem Shot-Glas auf der Höhe ihrer Sekunde (Grenze zwischen zwei Reihen); leer = nichts. Das Glas hat 40
    Reihen; mit Tönen sagt skala_je_ton, bis zu welcher Sekunde sie in diesem Ton reichen (nur T5-Satz, sonst 40)."""
    w, h = satz["zelle"]
    lw = Leinwand(cfg, w, h, satz["grund"])
    n = wert.get("zahl")
    skala = (satz.get("skala_je_ton") or {}).get(wert.get("ton"), 40)
    if n is not None and n <= satz.get("skala_bis", n) * skala / 40:     # über dem Ende der Skala steht am Glas keine Zahl
        g = _schuss_glas(satz)
        rb = satz.get("randbreite", 2)
        oben = satz["glas_y"]           # Oberkante des Glases in der Zelle
        reihe = round(n * 40 / skala)
        y = oben + rb if reihe >= 40 else oben + g["hoehe"] - g["ende"] - g["reihe"] * (reihe - 1)
        stil = satz["stil"]
        lauf = _lauf(stil, {"t": str(n)})
        hoehe = schrift(lauf["g"] * S).getbbox("0")
        kappe = (hoehe[3] - hoehe[1]) / S
        anker = {"links": "l", "rechts": "r", "mitte": "m"}[satz.get("ausrichtung", "links")]
        lw.laeufe([lauf], satz.get("x", 0), y + kappe / 2, anker)
        if y - kappe / 2 < 1 or y + kappe / 2 > h - 1:
            raise ValueError(f"Marke {n}: Zelle {satz['zelle']} zu klein")
    return lw.bild()


# ---------------------------------------------------------------- Leuchtsegmente (Aussehen C „Glimmlicht“)
# Wie Display D (c_balken_*): gleich breite Segmente mit Rundung 2 und 3 px Abstand, kein Schein ober- und unterhalb;
# zwischen zwei leuchtenden Segmenten ein schwacher Schimmer (11 %, 6 %, 11 % der Farbe, gemessen an c_10_shot_im_ziel).

SCHIMMER = (0.11, 0.06, 0.11)
SCHIMMER_EINSEITIG = (0.08, 0.04, 0.02)   # Segment der Shot-Leiste: es kennt nur sich, nicht den Nachbarn


def _hex(rgb) -> str:
    return "#%02X%02X%02X" % tuple(rgb)


def _segment(lw, cfg, x, y, b, h, f, rand=None, rand_deck=1.0):
    if rand:
        lw.rechteck(x, y, b, h, 2, f, _hex(_mischen(farbe(cfg, f), farbe(cfg, rand), rand_deck)), 1)
    else:
        lw.rechteck(x, y, b, h, 2, f)


def _schimmer(im: Image.Image, cfg, x: int, y: int, h: int, f, anteile=SCHIMMER):
    """Schimmer in einer Lücke von 3 px ab x (Zielpixel) zwischen zwei leuchtenden Segmenten."""
    c = farbe(cfg, f)
    for i, a in enumerate(anteile):
        im.paste(tuple(round(k * a) for k in c), (x + i, y, x + i + 1, y + h))


def icon_segmente(cfg, satz, wert):
    """Leuchtbalken aus n Segmenten. Wert = Stufe (stufen; leuchtend = Stufe / stufen · n, gerundet) oder Zahl in einem
    Bereich (bereiche; Anteil im Bereich, mindestens ein Segment; Farbe je Bereich aus farbe_je_bereich)."""
    w, h = satz["zelle"]
    n, sb, ab = satz["n"], satz["seg_b"], satz.get("abstand", 3)
    x0, y0, sh = satz.get("x", 0), satz.get("y", 0), satz.get("seg_h", h)
    f = (satz.get("ton_f") or {}).get(wert.get("ton"), satz.get("farbe"))
    an = 0
    if "stufe" in wert:
        an = round(wert["stufe"] * n / satz["stufen"])
    elif wert.get("zahl") is not None:
        for i, (von, bis) in enumerate(satz["bereiche"]):
            if von <= wert["zahl"] <= bis:
                an = max(1, round((wert["zahl"] - von) * n / (bis - von)))
                f = satz["farbe_je_bereich"][i]
    lw = Leinwand(cfg, w, h, satz["grund"])
    for i in range(n):
        _segment(lw, cfg, x0 + i * (sb + ab), y0, sb, sh, f if i < an else satz["aus"])
    im = lw.bild()
    for i in range(an - 1):
        _schimmer(im, cfg, x0 + i * (sb + ab) + sb, y0 + 2, sh - 4, f)
    return im


def icon_segment(cfg, satz, wert):
    """Ein Segment der Shot-Leiste (eine Sekunde, Wert wie die Zeitleiste: pos · 10 + voll · 5 + ziel). Zelle = Segment
    und die Lücke rechts davon; Zielsegmente grün umrandet (leuchtend voll, sonst 55 %) auf dunkelgrünem Grund."""
    w, h = satz["zelle"]
    sb = w - 3
    lw = Leinwand(cfg, w, h, satz["grund"])
    ziel = ZEITLEISTE_ZIEL[wert["ziel"]] != "kein"
    f = satz["farbe"] if wert["voll"] else satz["ziel_aus"] if ziel else satz["aus"]
    _segment(lw, cfg, 0, 0, sb, h, f, satz["ziel"] if ziel else None, 1.0 if wert["voll"] else 0.55)
    im = lw.bild()
    if wert["voll"] and wert["pos"] != 2:
        _schimmer(im, cfg, sb, 2, h - 4, satz["farbe"], SCHIMMER_EINSEITIG)
    return im


def icon_reiter(cfg, satz, wert):
    """Auswahl als Reiter in Versalien (Aussehen C, Info): gewählter Reiter in Bernstein mit Leuchtstrich darunter.
    x = Mitte je Reiter."""
    w, h = satz["zelle"]
    lw = Leinwand(cfg, w, h, satz["grund"])
    aktiv = [x["name"] for x in satz["werte"]].index(wert["name"])
    stil = satz["stil"]
    xs = satz["x"]

    def zeichnen():
        for i, o in enumerate(satz["optionen"]):
            an = i == aktiv
            lauf = _lauf(stil, {"t": o, "f": satz["aktiv"] if an else satz["inaktiv"],
                                "glimm": satz.get("glimm") if an else None})
            sp = lauf.get("sperrung", 0)
            b = Leinwand.lauf_breite([lauf]) - sp
            lw.laeufe([lauf], xs[i] + sp / 2, satz["grundlinie"], "m")
            if an:
                lw.rechteck(xs[i] - b / 2, satz["strich_y"], b, satz.get("strich_h", 3), 1, satz["aktiv"],
                            glimm=satz.get("glimm"))
    pad = _schein_rand([satz.get("glimm")])
    if pad:
        lw.mit_schein(zeichnen, pad, satz.get("schein_rand", (0, 0, 0, 0)))
    else:
        zeichnen()
    return lw.bild()


def icon_schalter_rahmen(cfg, satz, wert):
    """Schalter als dünner Rahmen (Aussehen C): 52 × 28, Rundung 6, Knopf 20 × 20 mit Rundung 4; an = Knopf rechts in
    der Farbe `an` mit Schein, aus = links in `inaktiv`, unbekannt = nur Rahmen, gesperrt = aus auf 40 %. Lage des
    Schalters in der Zelle: schalter_xy (sonst mittig); form und form_je (je Wert) zeichnen Text daneben."""
    w, h = satz["zelle"]
    lw = Leinwand(cfg, w, h, satz["grund"])
    bw, bh = 52, 28
    x0, y0 = satz.get("schalter_xy", ((w - bw) / 2, (h - bh) / 2))
    n = wert["name"]
    for op in satz.get("form", []) + (satz.get("form_je") or {}).get(n, []):
        op_zeichnen(cfg, lw, op)
    if n == "gesperrt":
        f = _hex(_mischen(farbe(cfg, satz["grund"]), farbe(cfg, satz["inaktiv"]), 0.4))
    else:
        f = satz["an"] if n == "an" else satz["inaktiv"]
    an = n == "an"

    def zeichnen():
        lw.rechteck(x0, y0, bw, bh, 6, satz["grund"], f, 2)
        if n != "unbekannt":
            lw.rechteck(x0 + (28 if an else 4), y0 + 4, 20, 20, 4, f, glimm=satz.get("glimm") if an else None)
    if an and satz.get("glimm"):
        lw.mit_schein(zeichnen, _schein_rand([satz["glimm"]]))
    else:
        zeichnen()
    return lw.bild()


ICON_ARTEN = {
    "text": icon_text, "pille": icon_pille, "taste": icon_taste, "schalter": icon_schalter, "balken": icon_balken,
    "zeitleiste": icon_zeitleiste, "meldung": icon_meldung, "umschalter": icon_umschalter,
    "fehlertext": icon_fehlertext, "fuellstand": icon_fuellstand, "skala": icon_fuellstand,
    "glasreihe": icon_glasreihe, "marke": icon_marke, "segmente": icon_segmente, "segment": icon_segment,
    "reiter": icon_reiter, "schalter_rahmen": icon_schalter_rahmen,
}


def _breite_pruefen(cfg: dict, name: str, satz: dict, wert: dict):
    """Text darf nicht über die Zelle hinaus laufen (würde sonst abgeschnitten)."""
    if satz.get("art", "text") != "text" or not (wert.get("lauf") or wert.get("t")):
        return
    laeufe = [_lauf(satz.get("stil"), l) for l in (wert.get("lauf") or [{"t": wert["t"]}])]
    for l in laeufe:
        l["t"] = platzhalter(cfg, l["t"])
    b = Leinwand.lauf_breite(laeufe)
    x = satz.get("x", 0)
    a = satz.get("ausrichtung", "links")
    links = x if a == "links" else x - b if a == "rechts" else x - b / 2
    if links < -0.01 or links + b > satz["zelle"][0] + 0.01:
        text = "".join(l["t"] for l in laeufe)
        raise ValueError(f"{name}: „{text}“ ({b:.1f} px) passt nicht in die Zelle {satz['zelle'][0]} px")


def icons_bauen(cfg: dict, namen: set[str] | None = None) -> tuple[list[Image.Image], dict]:
    """Alle Icons in einer Liste; je Satz: erste Icon-ID, Anzahl, Werte. namen: nur diese Sätze (die ein Aussehen
    wirklich zeigt), in der Reihenfolge von iconsaetze."""
    alle: list[Image.Image] = []
    index: dict = {}
    for name, satz in cfg["iconsaetze"].items():
        if namen is not None and name not in namen or satz.get("wie"):
            continue
        bereiche_pruefen(name, satz)
        werte = satz_werte(cfg, satz)
        bilder = []
        for w in werte:
            _breite_pruefen(cfg, name, satz, w)
            b = ICON_ARTEN[satz.get("art", "text")](cfg, satz, w)
            if b.size != tuple(satz["zelle"]):
                raise ValueError(f"{name}: Icon hat {b.size}, erwartet {satz['zelle']}")
            bilder.append(b)
        index[name] = {"erstes": len(alle), "anzahl": len(bilder), "zelle": tuple(satz["zelle"]), "werte": werte}
        alle.extend(bilder)
    # `wie: <satz>`: dieselben Bilder wie die ersten Icons eines anderen Satzes (Aussehen C: Stunden = Minuten 0–23,
    # die Ziffern von Roboto Condensed sind gleich breit, Stunden- und Minutenpaar sehen also gleich aus)
    for name, satz in cfg["iconsaetze"].items():
        if namen is not None and name not in namen or not satz.get("wie"):
            continue
        andere = satz["wie"]
        if andere not in index:
            raise ValueError(f"{name}: wie {andere}, der Satz wird aber nicht gebaut")
        werte = satz_werte(cfg, satz)
        vorbild = index[andere]["werte"]
        if [_wert_schluessel(w, satz) for w in werte] != \
                [_wert_schluessel(w, cfg["iconsaetze"][andere]) for w in vorbild[:len(werte)]]:
            raise ValueError(f"{name}: Werte sind nicht der Anfang von {andere}")
        index[name] = {"erstes": index[andere]["erstes"], "anzahl": len(werte), "zelle": index[andere]["zelle"],
                       "werte": werte}
    return alle, index


def wert_index(cfg: dict, index: dict, satz_name: str, wert) -> int:
    """Wert aus demo: Name, Zahl (bei Sätzen mit Bereichen die Zahl selbst) oder Index."""
    werte = index[satz_name]["werte"]
    if isinstance(wert, str) and re.fullmatch(r"[a-z]+:\w+", wert):   # Satz mit toene: „glut:7“, „glut:strich“
        ton, rest = wert.split(":")
        for i, w in enumerate(werte):
            if w.get("ton") == ton and (w.get("name") == rest or (rest.isdigit() and int(rest) in
                                                                  (w.get("zahl"), w.get("stufe")))):
                return i
        raise ValueError(f"{satz_name}: kein Wert {wert!r}")
    if isinstance(wert, str):
        for i, w in enumerate(werte):
            if w.get("name") == wert:
                return i
        m = re.fullmatch(r"([mr])_(\d+)", wert)   # Fehlernummer, deren Text mit einem anderen zusammengelegt ist
        for i, w in enumerate(werte):
            if m and int(m.group(2)) in (w.get("nummern") or {}).get(m.group(1), []):
                return i
        raise ValueError(f"{satz_name}: kein Wert {wert!r}")
    for i, w in enumerate(werte):
        if w.get("zahl") == wert:
            return i
    if cfg["iconsaetze"][satz_name].get("bereiche"):
        raise ValueError(f"{satz_name}: Zahl {wert} liegt in keinem Bereich")
    return int(wert)


# ---------------------------------------------------------------- Seitenbilder

def _status(cfg: dict, lw: Leinwand):
    """Statusleiste: Doppelpunkt der Uhr (Stunden- und Minutenpaar sind Icons) auf dem Grund der Seite. Ein Aussehen
    kann Lage und Schrift im Block ändern (status: {x, y, …Lauf})."""
    st = (cfg.get("_block") or {}).get("status")
    if st:
        lw.laeufe([_lauf(st, {"t": ":"})], st["x"], st["y"])
        return
    lw.laeufe([_lauf({"g": 18, "f": "text", "fett": True, "sperrung": 1.1}, {"t": ":"})], 44, 29)


def _leiste(cfg: dict, lw: Leinwand, aktiv: int):
    breite, hoehe = cfg["anzeige"]["breite"], cfg["anzeige"]["hoehe"]
    ls = (cfg.get("_block") or {}).get("leiste")
    if ls:
        # Aussehen C: Hairline, Versalien ohne Symbole, aktives Feld mit kurzem Leuchtstrich oben (wie Display D)
        lw.linie(0, hoehe - 64, breite - 1, hoehe - 64, ls.get("linie", "linie"))
        n = len(cfg["leiste"])
        for i, r in enumerate(cfg["leiste"]):
            mitte = breite * (i + 0.5) / n
            an = i == aktiv
            if an:
                sb, sh = ls["strich"]
                lw.rechteck(mitte - sb / 2, hoehe - 63, sb, sh, sh / 2, ls["aktiv"], glimm=ls.get("glimm"))
            lw.laeufe([_lauf(ls["stil"], {"f": ls["aktiv"] if an else ls["inaktiv"], "t": r["name"].upper(),
                                          "glimm": ls.get("glimm") if an else None})],
                      mitte + ls["stil"].get("sperrung", 0) / 2, ls["grundlinie"], "m")
        return
    if "leiste_grund" in cfg["farben"]:
        lw.rechteck(0, hoehe - 64, breite, 64, 0, "leiste_grund")
    lw.linie(0, hoehe - 64, breite - 1, hoehe - 64, "trenner" if "trenner" in cfg["farben"] else "linie")
    n = len(cfg["leiste"])
    for i, r in enumerate(cfg["leiste"]):
        fb = "kaffee" if i == aktiv else "gedaempft"
        mitte = breite * (i + 0.5) / n
        lw.symbol(r["symbol"], mitte - 13, hoehe - 55, 26, fb)
        lw.laeufe([_lauf({"g": 14, "f": fb, "fett": True}, {"t": r["name"]})], mitte, hoehe - 13, "m")


def seite_bauen(cfg: dict, seite: dict) -> Image.Image:
    breite, hoehe = cfg["anzeige"]["breite"], cfg["anzeige"]["hoehe"]
    lw = Leinwand(cfg, breite, hoehe, "grund")
    ops = cfg.get("hintergrund", {}).get(seite["name"], [])

    def zeichnen():
        for op in ops:
            op_zeichnen(cfg, lw, op)
        if seite.get("status"):
            _status(cfg, lw)
        if seite.get("leiste") is not None:
            _leiste(cfg, lw, seite["leiste"])
    blk = cfg.get("_block") or {}
    pad = _schein_rand([op.get("glimm") for op in ops] + [op.get("punkt_glimm") for op in ops] +
                       [(blk.get("leiste") or {}).get("glimm")])
    if pad:
        lw.mit_schein(zeichnen, pad)
    else:
        zeichnen()
    return lw.bild()


# ---------------------------------------------------------------- Felder und VPs

def felder_mit_vp(cfg: dict) -> list[dict]:
    vp = cfg["vp"]["felder_ab"]
    erg = []
    for feld in cfg["felder"]:
        f = dict(feld)
        f["vp"] = vp
        vp += feld["stellen"]
        erg.append(f)
    return erg


def ort_stellen(feld: dict, ort: dict) -> list[tuple[int, int]]:
    """(x, y) je Stelle; y ist eine Zahl für alle Stellen oder eine Liste je Stelle."""
    ys = ort["y"] if isinstance(ort["y"], list) else [ort["y"]] * len(ort["x"])
    if len(ort["x"]) != feld["stellen"] or len(ys) != feld["stellen"]:
        raise ValueError(f"{feld['name']}: {len(ort['x'])} x- und {len(ys)} y-Werte für {feld['stellen']} Stellen")
    return list(zip(ort["x"], ys))


# ---------------------------------------------------------------- JPEG und ICL

def jpeg_bytes(im: Image.Image, qualitaet: int = JPEG_QUALITAET) -> bytes:
    puffer = io.BytesIO()
    im.convert("RGB").save(puffer, "JPEG", quality=qualitaet, subsampling=2,
                           progressive=False, optimize=False)
    return puffer.getvalue()


def _jpeg_zerlegen(daten: bytes) -> tuple[int, int]:
    """Gibt (Beginn des SOS-Segments, Ende des SOS-Kopfs) zurück. Prüft Baseline."""
    if daten[:2] != b"\xff\xd8":
        raise ValueError("kein JPEG")
    i = 2
    sof0 = 0
    while i < len(daten):
        if daten[i] != 0xFF:
            raise ValueError(f"JPEG-Marker erwartet bei {i}")
        marker = daten[i + 1]
        laenge = struct.unpack(">H", daten[i + 2:i + 4])[0]
        if marker in (0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7, 0xC9, 0xCA, 0xCB, 0xCD, 0xCE, 0xCF):
            raise ValueError("nur Baseline-JPEG (SOF0) erlaubt")
        if marker == 0xC0:
            sof0 += 1
        if marker == 0xDA:
            if sof0 != 1:
                raise ValueError("genau ein SOF0 erwartet")
            return i, i + 2 + laenge
        i += 2 + laenge
    raise ValueError("kein SOS gefunden")


def icl_eintrag(im: Image.Image, qualitaet: int = JPEG_QUALITAET) -> bytes:
    """Ein Bild im ICL-Format: 10 Byte Kopf, JPEG-Kopf bis einschließlich SOS
    (mit 0x00 aufgefüllt, SOS-Länge vergrößert), dann Scan + FF D9 + 8 × 00, auf 4 aufgefüllt."""
    j = jpeg_bytes(im, qualitaet)
    sos, scan = _jpeg_zerlegen(j)
    kopf = bytearray(j[:scan])
    fuell = (-(10 + len(kopf))) % 4
    if fuell:
        alte = struct.unpack(">H", kopf[sos + 2:sos + 4])[0]
        kopf[sos + 2:sos + 4] = struct.pack(">H", alte + fuell)
        kopf += b"\x00" * fuell
    rest = j[scan:]
    if not rest.endswith(b"\xff\xd9"):
        raise ValueError("JPEG endet nicht mit EOI")
    daten = rest + b"\x00" * 8
    daten += b"\x00" * ((-len(daten)) % 4)
    w, h = im.size
    return struct.pack(">HHHI", w, h, len(kopf), len(daten)) + bytes(kopf) + daten


def crc16_modbus(daten: bytes) -> int:
    crc = 0xFFFF
    for b in daten:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def icl_bauen(bilder: list[Image.Image], qualitaet: int | list[int] = JPEG_QUALITAET) -> bytes:
    """ICL aus Bildern; qualitaet je Datei oder je Bild (Liste)."""
    n = len(bilder)
    qs = qualitaet if isinstance(qualitaet, list) else [qualitaet] * n
    eintraege = [icl_eintrag(b, q) for b, q in zip(bilder, qs)]
    start = 16 + 4 * n
    offsets, pos = [], start
    for e in eintraege:
        offsets.append(pos)
        pos += len(e)
    rumpf = bytearray(b"\x00" * 16)
    rumpf += b"".join(struct.pack(">I", o) for o in offsets)
    rumpf += b"".join(eintraege)
    rumpf[0:6] = b"DGUS_3"
    rumpf[8:12] = struct.pack(">I", len(rumpf) - 8)
    rumpf[12] = 0x04
    rumpf[13:15] = struct.pack(">H", n - 1)
    rumpf[15] = 0
    rumpf[6:8] = struct.pack("<H", crc16_modbus(bytes(rumpf[8:])))
    return bytes(rumpf)


# ---------------------------------------------------------------- 14ShowFile.bin

SHOW_SEITEN = 4092
SHOW_DATEN_AB = 0x4000


def var_icon(sp: int, vp: int, x: int, y: int, v_max: int, icon_min: int, icon_max: int, lib: int,
             v_min: int = 0) -> bytes:
    """Variables Icon (Typ 0x00, 10 Wörter), Felder nach uwin control.rs / t5l display.ts. Gezeigt wird Icon
    icon_min + (Wert − v_min) für Werte v_min … v_max (Rocket-Satz: v_min = Versatz der Maschine, z. B. 1000)."""
    b = bytearray(32)
    b[0] = 0x5A
    b[1] = 0x00
    b[2:4] = struct.pack(">H", sp)
    b[4:6] = struct.pack(">H", 10)
    b[6:8] = struct.pack(">H", vp)
    b[8:10] = struct.pack(">H", x)
    b[10:12] = struct.pack(">H", y)
    b[12:14] = struct.pack(">H", v_min)
    b[14:16] = struct.pack(">H", v_max)
    b[16:18] = struct.pack(">H", icon_min)
    b[18:20] = struct.pack(">H", icon_max)
    b[20] = lib                              # Nummer der ICL-Datei
    b[21] = 1                                # Modus 1 = Icon deckend mit eigenem Hintergrund
    return bytes(b)


QR_MODULE = 45                              # Kantenlänge in Modulen bei Text unter 155 Byte (DGUS V4.3 §8.4.4)


def qr_element(vp: int, x: int, y: int, einheit: int) -> bytes:
    """QR-Code, den das Display selbst zeichnet (Typ 0x25, DGUS V4.3 §8.4.4): Text ab vp, Ende 0x0000 oder 0xFFFF, obere
    linke Ecke, einheit Pixel je Modul (1–7). Am Gerät noch unbewiesen."""
    if not 1 <= einheit <= 7:
        raise ValueError(f"QR an VP {vp:#06x}: Modulgröße {einheit}, erlaubt 1–7")
    b = bytearray(32)
    b[0:14] = struct.pack(">BBHHHHHH", 0x5A, 0x25, 0xFFFF, 4, vp, x, y, einheit)
    return bytes(b)


def show_elemente(cfg: dict, bauten: list[dict]) -> dict[int, list[bytes]]:
    """Variable Icons je Seite, für jedes gebaute Aussehen auf seinen Seiten versatz + id mit seiner Icon-Datei."""
    je_seite: dict[int, list[bytes]] = {}
    for b in bauten:
        for s in b["cfg"]["seiten"]:
            je_seite[b["versatz"] + s["id"]] = []
        for feld, ort, saetze in b["orte"]:
            for seite in ort["seiten"]:
                for i, (x, y) in enumerate(ort_stellen(feld, ort)):
                    satz = b["index"][saetze[i]]
                    je_seite[b["versatz"] + seite].append(var_icon(
                        0xFFFF, feld["vp"] + i, x, y, satz["anzahl"] - 1, satz["erstes"],
                        satz["erstes"] + satz["anzahl"] - 1, b["lib"]))
    return je_seite


def show_bauen(cfg: dict, bauten: list[dict]) -> bytes:
    return show_datei(show_elemente(cfg, bauten))


def show_datei(je_seite: dict[int, list[bytes]]) -> bytes:
    """14ShowFile.bin aus den Elementen je Seite (32 Byte je Element)."""
    hoechste = max(je_seite)
    kopf = bytearray(16)
    kopf[0:7] = b"\x14DGUS_2"
    kopf[7] = 0x10
    kopf[8:10] = struct.pack(">H", hoechste)
    tabelle = bytearray()
    daten = bytearray()
    pos = SHOW_DATEN_AB
    for seite in range(SHOW_SEITEN):
        elemente = je_seite.get(seite, [])
        if len(elemente) > 255:
            raise ValueError(f"Seite {seite}: {len(elemente)} Elemente, höchstens 255")
        if pos > 0xFFFF:
            raise ValueError("14ShowFile.bin überschreitet den 16-Bit-Index")
        tabelle += bytes([len(elemente), 0]) + struct.pack(">H", pos)
        for e in elemente:
            daten += e
        pos += 32 * len(elemente)
    return bytes(kopf + tabelle + daten + b"\xff" * 32)


def cfg_seiten_ids(cfg: dict) -> list[int]:
    return [s["id"] for s in cfg["seiten"]]


# ---------------------------------------------------------------- 13TouchFile.bin

def taste_eintrag(seite: int, rechteck: list[int], vp: int, code: int, folgeseite: int | None = None) -> bytes:
    """Tastencode zurückgeben (Touch-Typ 0x05, 32 Byte), ohne Druckbild. Ohne folgeseite kein Seitenwechsel; mit
    folgeseite wechselt das Display nach dem Schreiben selbst auf diese Seite (Rocket-Satz: Seiten 11, 13, 23 …)."""
    x0, y0, x1, y1 = rechteck
    b = bytearray(32)
    b[0:2] = struct.pack(">H", seite)
    b[2:10] = struct.pack(">HHHH", x0, y0, x1, y1)
    b[10:12] = b"\xff\x00" if folgeseite is None else struct.pack(">H", folgeseite)   # FF 00 = keine Folgeseite
    b[12:14] = b"\xff\x00"                   # kein Druckbild
    b[14:16] = b"\xfe\x05"                   # FE = ohne Druckeffekt, 05 = Tastencode
    b[16] = 0xFE                             # Erweiterungszeile
    b[17:19] = struct.pack(">H", vp)
    b[19] = 0                                # ganzes Wort schreiben
    b[20:22] = struct.pack(">H", code)
    b[22] = 0                                # sofort beim Antippen
    return bytes(b)


def touch_bauen(cfg: dict, bauten: list[dict]) -> bytes:
    """Tasten je Seite; ein Aussehen darf die Rechtecke seiner Seiten ändern (Block › tasten), die Codes bleiben."""
    vp = cfg["vp"]["taste"]
    eintraege = []
    for b in bauten:
        eigene = b["tasten"]
        for seite in sorted(cfg_seiten_ids(cfg)):
            for t in cfg["tasten"]:
                if seite in t["seiten"]:
                    eintraege.append(taste_eintrag(b["versatz"] + seite, eigene.get(t["name"], t["rechteck"]), vp,
                                                   t["code"]))
    return b"".join(eintraege) + b"\xff\xff"


# ---------------------------------------------------------------- 22_Config.bin

CONFIG_GROESSE = 131076


def start_wert(feld: dict, i: int) -> int:
    """Anfangswert der Stelle i: eine Zahl für alle Stellen oder eine Liste je Stelle."""
    s = feld["start"]
    return s[i] if isinstance(s, list) else s


def config_bauen(cfg: dict) -> bytes:
    b = bytearray(CONFIG_GROESSE)
    for feld in felder_mit_vp(cfg):
        for i in range(feld["stellen"]):
            vp = feld["vp"] + i
            b[vp * 2:vp * 2 + 2] = struct.pack(">H", start_wert(feld, i))
    return bytes(b)


# ---------------------------------------------------------------- T5LCFG.CFG

DREHUNG = {0: 0, 90: 1, 180: 2, 270: 3}


def t5lcfg_bauen(cfg: dict) -> bytes:
    a = cfg["anzeige"]
    b = bytearray(128)
    b[0:5] = b"T5LC1"
    bits = (1 << 5)                                   # 22_Config.bin beim Start laden
    if a.get("touch_auto_upload", True):
        bits |= 1 << 4
    if a.get("touch_ton", True):
        bits |= 1 << 3
    if a.get("crc", False):
        bits |= 1 << 7                                # CRC16/Modbus an (Rocket-Satz: die Maschine sendet mit CRC)
    bits |= DREHUNG[a["drehung"]]                     # ESP-Satz: CRC aus; Summer, kein Standby-Dimmen
    b[5] = bits
    b[8] = cfg["dateien"]["seitenbilder"]
    teiler = round(3225600 / a["baud"])
    if not 1 <= teiler <= 0x3FF:
        raise ValueError(f"Baudrate {a['baud']} nicht einstellbar")
    b[0x0A:0x0C] = struct.pack(">H", teiler)
    b[0x0C] = a["helligkeit"]
    b[0x0D] = a["helligkeit"]
    return bytes(b)


# ---------------------------------------------------------------- Header

AUSSEHEN = ("A", "B", "C")
SEITEN_JE_SATZ = 20


def aussehen_pruefen(cfg: dict) -> None:
    """Seitensätze je Aussehen (dwin.yaml › aussehen): A, B, C mit festen Versätzen; A ist immer da."""
    a = cfg.get("aussehen") or {}
    saetze = a.get("saetze") or {}
    if a.get("regel") != "anzeige.aussehen":
        raise ValueError("aussehen.regel muss anzeige.aussehen sein")
    if sorted(saetze) != list(AUSSEHEN):
        raise ValueError(f"aussehen.saetze muss genau {', '.join(AUSSEHEN)} haben")
    if not saetze["A"].get("da") or saetze["A"].get("versatz") != 0:
        raise ValueError("Seitensatz A muss da sein und bei Seite 0 beginnen")
    if len(cfg["seiten"]) > SEITEN_JE_SATZ:
        raise ValueError(f"{len(cfg['seiten'])} Seiten, ein Seitensatz hat höchstens {SEITEN_JE_SATZ}")
    for i, k in enumerate(AUSSEHEN):
        if saetze[k].get("versatz") != i * SEITEN_JE_SATZ or not isinstance(saetze[k].get("da"), bool):
            raise ValueError(f"Seitensatz {k}: versatz {i * SEITEN_JE_SATZ} und da (true/false) nötig")
        if k != "A" and saetze[k]["da"] and not isinstance(cfg.get(saetze[k].get("block") or ""), dict):
            raise ValueError(f"Seitensatz {k} steht auf da: true, der Block mit Seiten und Icons (block) fehlt")


# ---------------------------------------------------------------- Aussehen B und C (eigener Block in dwin.yaml)

def aussehen_cfg(cfg: dict, k: str) -> dict:
    """Konfiguration, mit der Aussehen k gezeichnet wird. A ist dwin.yaml selbst. B und C haben einen eigenen Block
    (aussehen.saetze.<k>.block) mit farben, toene, hintergrund, orte, tasten und iconsaetze. Ein Satz dort ändert den
    gleichnamigen Satz von A (Schlüssel für Schlüssel, stil zusammengeführt), mit `erbt: <satz>` entsteht ein neuer
    Satz aus einem Satz von A, sonst ist er ganz neu. Die Werte eines Felds bleiben in jedem Aussehen dieselben."""
    if k == "A":
        return cfg
    blk = cfg[cfg["aussehen"]["saetze"][k]["block"]]
    saetze = {n: dict(s) for n, s in cfg["iconsaetze"].items()}
    for n, o in (blk.get("iconsaetze") or {}).items():
        basis = cfg["iconsaetze"].get(o.get("erbt", n), {}) if (n in cfg["iconsaetze"] or "erbt" in o) else {}
        neu = {**basis, **{a: b for a, b in o.items() if a != "erbt"}}
        if isinstance(basis.get("stil"), dict) and isinstance(o.get("stil"), dict):
            neu["stil"] = {**basis["stil"], **o["stil"]}
        saetze[n] = neu
    farben = {**blk["farben"]}
    return {**cfg, "farben": farben, "toene": blk.get("toene", cfg["toene"]), "iconsaetze": saetze,
            "hintergrund": blk.get("hintergrund") or {}, "_block": blk}


def orte_liste(cfg: dict, k: str) -> list[tuple[dict, dict, list[str]]]:
    """Alle Orte der Felder auf den Seiten von Aussehen k: (Feld mit vp, Ort, Satz je Stelle)."""
    felder = felder_mit_vp(cfg)
    if k == "A":
        # satz am Ort: nur im T5-Block (dieselben Werte, dort anders gezeigt)
        return [(f, o, [o.get("satz", f["satz"])] * f["stellen"]) for f in felder for o in f["orte"]]
    blk = cfg[cfg["aussehen"]["saetze"][k]["block"]]
    je_name = {f["name"]: f for f in felder}
    erg = []
    for name, orte in (blk.get("orte") or {}).items():
        if name not in je_name:
            raise ValueError(f"Aussehen {k}: Feld {name} gibt es nicht")
        f = je_name[name]
        if orte == "wie_a":
            orte = f["orte"]
        for o in orte:
            if "aus_a" in o:
                raise ValueError(f"Aussehen {k}: {name} hat aus_a; jedes Aussehen zeigt nur Icons aus seiner eigenen "
                                 "Datei")
            s = o.get("satz", f["satz"])
            erg.append((f, o, s if isinstance(s, list) else [s] * f["stellen"]))
    return erg


def _wert_schluessel(w: dict, satz: dict) -> tuple:
    """Was ein Feld schreibt: Name oder Zahl, bei Sätzen mit toene der Ton, bei Stufen die Stufe (der Ton der Pille
    von A ist nur Aussehen)."""
    return w.get("name"), w.get("zahl"), w.get("ton") if satz.get("toene") else None, w.get("stufe")


def _gleiche_werte(cfg: dict, cfg_k: dict, k: str, orte: list):
    """Ein Feld schreibt in jedem Aussehen dieselben Werte: Satz des Aussehens = Satz des Felds in Namen und Zahlen."""
    for feld, ort, saetze in orte:
        sa = cfg["iconsaetze"][feld["satz"]]
        soll = [_wert_schluessel(w, sa) for w in satz_werte(cfg, sa)]
        for s in set(saetze):
            if s not in cfg_k["iconsaetze"]:
                raise ValueError(f"Aussehen {k}: Satz {s} für {feld['name']} fehlt")
            sk = cfg_k["iconsaetze"][s]
            ist = [_wert_schluessel(w, sk) for w in satz_werte(cfg_k, sk)]
            if ist != soll:
                raise ValueError(f"Aussehen {k}: Satz {s} hat für {feld['name']} andere Werte als {feld['satz']}")


def aussehen_header(cfg: dict) -> list[str]:
    aussehen_pruefen(cfg)
    z = ["", "/* Aussehen (Regel anzeige.aussehen): Seitensatz je Aussehen. Seite id des Satzes = Bild versatz + id in",
         " * 32.ICL. DA = 0: Satz noch nicht gebaut, N zeigt dann Satz A. */"]
    for k in AUSSEHEN:
        s = cfg["aussehen"]["saetze"][k]
        z.append(f"#define DW_AUSSEHEN_{k}_VERSATZ {s['versatz']}  /* {s['name']} */")
        z.append(f"#define DW_AUSSEHEN_{k}_DA {int(s['da'])}")
    return z


def _c_name(t: str) -> str:
    return re.sub(r"[^A-Z0-9_]", "_", t.upper())


def _c_text(t: str) -> str:
    return t.replace("*/", "* /")


def header_bauen(cfg: dict) -> str:
    z = ["/* Erzeugt aus protokoll/dwin.yaml von firmware/dwin/dwin_bau.py. Nicht von Hand ändern. */",
         "#pragma once", "", f"#define DW_VERSION {cfg['version']}",
         f"#define DW_BAUD {cfg['anzeige']['baud']}",
         f"#define DW_VP_TASTE 0x{cfg['vp']['taste']:04X}",
         f"#define DW_VP_SEITE_WECHSELN 0x{cfg['system']['seite_wechseln']:04X}  /* 5A 01 00 <seite> */",
         f"#define DW_VP_SEITE_AKTUELL 0x{cfg['system']['seite_aktuell']:04X}",
         f"#define DW_VP_HELLIGKEIT 0x{cfg['system']['helligkeit']:04X}  /* <aktiv 0–100> <Ruhe 0–100>, dann Ruhezeit in 10 ms */",
         "", "/* Seiten */"]
    for s in cfg["seiten"]:
        z.append(f"#define DW_SEITE_{s['name'].upper()} {s['id']}")
    z.append(f"#define DW_SEITEN_ANZAHL {len(cfg['seiten'])}")
    z += aussehen_header(cfg)
    z += ["", "/* Tastencodes (stehen nach dem Antippen in DW_VP_TASTE) */"]
    for t in cfg["tasten"]:
        z.append(f"#define DW_TASTE_{t['name'].upper()} 0x{t['code']:04X}")
    z += ["", "/* Felder: erste VP und Anzahl Stellen (je Stelle ein Wort) */"]
    for f in felder_mit_vp(cfg):
        n = f["name"].upper()
        z.append(f"#define DW_VP_{n} 0x{f['vp']:04X}")
        z.append(f"#define DW_STELLEN_{n} {f['stellen']}")
    z += ["", "/* Werte der Icon-Sätze: benannte Werte, je Bereich Index der ersten Zahl (AB) und die Zahlen VON–BIS */"]
    for name, satz in cfg["iconsaetze"].items():
        N = name.upper()
        art = satz.get("art", "text")
        werte = satz_werte(cfg, satz)
        if satz.get("toene"):
            # Ein Block je Ton: Index = DW_<SATZ>_TON_<TON> · DW_<SATZ>_JE_TON + Index im Block (Namen und Bereiche unten)
            for i, t in enumerate(satz["toene"]):
                z.append(f"#define DW_{N}_TON_{_c_name(t)} {i}")
            z.append(f"#define DW_{N}_JE_TON {len(werte) // len(satz['toene'])}")
            werte = werte[:len(werte) // len(satz["toene"])]
        if art in ("balken", "fuellstand") or (art == "segmente" and "stufen" in satz):
            z.append(f"#define DW_{N}_STUFEN {satz['stufen']}")
        elif art == "zeitleiste":
            for i, p in enumerate(ZEITLEISTE_POS):
                z.append(f"#define DW_{N}_POS_{p.upper()} {i}")
            z.append(f"#define DW_{N}_VOLL 5")
            for i, p in enumerate(ZEITLEISTE_ZIEL):
                z.append(f"#define DW_{N}_ZIEL_{p.upper()} {i}")
            z.append(f"#define DW_{N}_WERT(pos, voll, ziel) ((pos) * 10 + (voll) * 5 + (ziel))")
        else:
            for i, w in enumerate(werte):
                if w.get("name"):
                    text = platzhalter(cfg, w.get("t") or "".join(l.get("t", "") for l in w.get("lauf", [])))
                    kommentar = f"  /* {_c_text(text)} */" if text else ""
                    z.append(f"#define DW_{N}_{_c_name(w['name'])} {i}{kommentar}")
            if art == "fehlertext":
                # Nachschlagetabellen Fehlernummer → Index, getrennt nach Nummernkreis (m_ Maschine, r_ Ersatzplatine)
                for kreis in ("m", "r"):
                    paare = sorted((nr, i) for i, w in enumerate(werte) for nr in (w.get("nummern") or {}).get(kreis, []))
                    if paare:
                        liste = ", ".join(f"{{{nr}, {i}}}" for nr, i in paare)
                        z.append(f"#define DW_{N}_{kreis.upper()}_LISTE {{{liste}}}  /* {{Nummer, Index}} */")
            ab = sum(1 for w in werte if w.get("name"))
            for b, (von, bis) in enumerate(satz.get("bereiche", [])):
                z.append(f"#define DW_{N}_B{b}_AB {ab}")
                z.append(f"#define DW_{N}_B{b}_VON {von}")
                z.append(f"#define DW_{N}_B{b}_BIS {bis}")
                ab += bis - von + 1
        z.append(f"#define DW_{N}_ANZAHL {len(satz_werte(cfg, satz))}")
    z.append("")
    return "\n".join(z)


# ---------------------------------------------------------------- Speicher

def speicher_pruefen(cfg: dict, dateien: dict[str, bytes]):
    """Jede ICL bleibt in ihrem festen Block (dwin.yaml › speicher, Sektoren à 256 KB ab ihrer Nummer)."""
    sp = cfg["speicher"]
    for name, block in sp.items():
        if name == "gesamt_max":
            continue
        von, bis = block
        datei = f"{cfg['dateien'][name]}.ICL"
        if datei in dateien:
            letzter = von + (len(dateien[datei]) - 1) // SEKTOR
            if letzter > bis:
                raise ValueError(f"{datei}: {len(dateien[datei])} Byte brauchen die Sektoren {von}–{letzter}, "
                                 f"Block {name} reicht nur bis {bis} ({(bis - von + 1) * SEKTOR} Byte)")
    if sum(len(i) for i in dateien.values()) > sp.get("gesamt_max", 4 * 1024 * 1024):
        raise ValueError("DWIN_SET ist größer als speicher.gesamt_max")


# ---------------------------------------------------------------- Vorschau

def vorschau(b: dict, sid: int, werte: dict | None = None) -> Image.Image:
    """Seitenbild eines Aussehens mit Anfangswerten aus 22_Config.bin, darüber die Werte aus `werte`
    (Feldname → Wert)."""
    im = b["seiten"][sid].copy()
    for feld, ort, saetze in b["orte"]:
        if sid not in ort["seiten"]:
            continue
        cfg, index, icons = b["cfg"], b["index"], b["icons"]
        w = (werte or {}).get(feld["name"])
        if w is not None and not isinstance(w, list):
            w = [w] * feld["stellen"]
        for i, (x, y) in enumerate(ort_stellen(feld, ort)):
            satz = index[saetze[i]]
            wert = start_wert(feld, i) if w is None else wert_index(cfg, index, saetze[i], w[i])
            if not 0 <= wert < satz["anzahl"]:
                raise ValueError(f"{feld['name']}: Wert {wert} außerhalb 0..{satz['anzahl'] - 1}")
            im.paste(icons[satz["erstes"] + wert], (x, y))
    return im


# ---------------------------------------------------------------- Hauptteil

def aussehen_bauen(cfg: dict, k: str) -> dict:
    """Icons, Seitenbilder und Orte eines Aussehens. Jedes Aussehen zeigt nur Icons aus seiner eigenen Datei."""
    s = cfg["aussehen"]["saetze"][k]
    cfg_k = aussehen_cfg(cfg, k)
    orte = orte_liste(cfg, k)
    _gleiche_werte(cfg, cfg_k, k, orte)
    namen = {n for _f, _o, saetze in orte for n in saetze}
    icons, index = icons_bauen(cfg_k, namen)
    seiten = {sp["id"]: seite_bauen(cfg_k, sp) for sp in cfg["seiten"]}
    blk = cfg_k.get("_block") or {}
    lib = cfg["dateien"][blk.get("datei", "icons")]
    b = {"k": k, "cfg": cfg_k, "versatz": s["versatz"], "lib": lib, "icons": icons, "index": index,
         "orte": orte, "seiten": seiten, "tasten": blk.get("tasten") or {}, "demo": blk.get("demo") or {},
         "qualitaet": blk.get("jpeg_qualitaet", JPEG_QUALITAET_ICONS)}
    return b


def quelle_pruefen(cfg: dict):
    """Aussehen, Seiten-IDs, Bereiche und Anfangswerte der Quelle (gilt für T5L und T5)."""
    aussehen_pruefen(cfg)
    if sorted(s["id"] for s in cfg["seiten"]) != list(range(len(cfg["seiten"]))):
        raise ValueError("Seiten-IDs müssen lückenlos ab 0 laufen (Bild-ID = Versatz + Seiten-ID)")
    for name, satz in cfg["iconsaetze"].items():
        bereiche_pruefen(name, satz)
    for feld in cfg["felder"]:
        if isinstance(feld["start"], list) and len(feld["start"]) != feld["stellen"]:
            raise ValueError(f"{feld['name']}: {len(feld['start'])} Anfangswerte für {feld['stellen']} Stellen")
        for i in range(feld["stellen"]):
            start = start_wert(feld, i)
            if not 0 <= start < len(satz_werte(cfg, cfg["iconsaetze"][feld["satz"]])):
                raise ValueError(f"{feld['name']}: Anfangswert {start} außerhalb des Satzes {feld['satz']}")


def bauen(ziel: Path, header: Path | None = HEADER, cfg: dict | None = None) -> dict:
    cfg = cfg or laden()
    quelle_pruefen(cfg)
    bauten = []
    for k in AUSSEHEN:
        if cfg["aussehen"]["saetze"][k]["da"]:
            bauten.append(aussehen_bauen(cfg, k))
    libs = [b["lib"] for b in bauten]
    if len(set(libs)) != len(libs):
        raise ValueError(f"Icon-Dateien der Aussehen müssen verschieden sein: {libs}")

    # Seitenbilder: Satz A ab 0, B ab 20, C ab 40; Lücken davor mit Seite 0 von A (falls doch angesprungen). Ein Block
    # mit `luecke: leer` füllt die Lücke vor seinem Satz mit einer leeren Seite in seinem Grund (C: spart rund 60 KB).
    # `jpeg_qualitaet_seiten` im Block: JPEG-Qualität der Seitenbilder dieses Satzes (sonst JPEG_QUALITAET).
    bilder: list[Image.Image] = []
    qualitaeten: list[int] = []
    for b in bauten:
        blk = b["cfg"].get("_block") or {}
        fueller, fq = bauten[0]["seiten"][0], JPEG_QUALITAET
        q = blk.get("jpeg_qualitaet_seiten", JPEG_QUALITAET)
        if blk.get("luecke") == "leer":
            fueller, fq = Leinwand(b["cfg"], cfg["anzeige"]["breite"], cfg["anzeige"]["hoehe"], "grund").bild(), q
        while len(bilder) < b["versatz"]:
            bilder.append(fueller)
            qualitaeten.append(fq)
        bilder += [b["seiten"][i] for i in sorted(b["seiten"])]
        qualitaeten += [q] * len(b["seiten"])

    dset = ziel / "DWIN_SET"
    dset.mkdir(parents=True, exist_ok=True)
    for alt in dset.iterdir():
        if alt.is_file():
            alt.unlink()
    dateien = {
        "13TouchFile.bin": touch_bauen(cfg, bauten),
        "14ShowFile.bin": show_bauen(cfg, bauten),
        "22_Config.bin": config_bauen(cfg),
        "T5LCFG.CFG": t5lcfg_bauen(cfg),
        f"{cfg['dateien']['seitenbilder']}.ICL": icl_bauen(bilder, qualitaeten),
    }
    for b in bauten:
        dateien[f"{b['lib']}.ICL"] = icl_bauen(b["icons"], b["qualitaet"])
    speicher_pruefen(cfg, dateien)
    for name, inhalt in dateien.items():
        (dset / name).write_bytes(inhalt)

    vdir = ziel / "vorschau"
    vdir.mkdir(exist_ok=True)
    for alt in vdir.glob("*.png"):
        alt.unlink()
    namen = {s["name"]: s["id"] for s in cfg["seiten"]}
    for b in bauten:
        vor = "" if b["k"] == "A" else b["k"].lower() + "_"
        for sid in sorted(b["seiten"]):
            vorschau(b, sid).save(vdir / f"{vor}start_{sid:02d}_{cfg['seiten'][sid]['name']}.png")
        gezeigt = set()
        for nr, d in enumerate(cfg.get("demo", []), 1):
            sid = namen[d["seite"]]
            gezeigt.add(sid)
            werte = {**cfg.get("demo_grund", {}), **d["werte"], **b["demo"].get(d["name"], {})}
            vorschau(b, sid, werte).save(vdir / f"{vor}demo_{nr:02d}_{d['name']}.png")
        if gezeigt != set(b["seiten"]):
            raise ValueError(f"demo: Seiten ohne Beispiel: {sorted(set(b['seiten']) - gezeigt)}")

    if header:
        header.parent.mkdir(parents=True, exist_ok=True)
        header.write_text(header_bauen(cfg), encoding="utf-8")
    return {"dateien": {n: len(i) for n, i in dateien.items()}, "icons": {b["k"]: len(b["icons"]) for b in bauten},
            "seiten": len(bilder), "saetze": {b["k"]: {n: i["anzahl"] for n, i in b["index"].items()} for b in bauten}}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--ziel", type=Path, default=None)
    ap.add_argument("--header", type=Path, default=None)
    ap.add_argument("--ohne-header", action="store_true")
    ap.add_argument("--quelle", type=Path, default=YAML,
                    help="YAML des Satzes; protokoll/dwin_rocket.yaml baut den Satz für die Rocket-Hauptplatine")
    ap.add_argument("--aussehen", default=None, help="nur Rocket-Satz: A, B, C oder alle (Standard B, geprüft und ausgeliefert ist bisher nur B)")
    ap.add_argument("--chip", choices=("t5l", "t5"), default="t5l",
                    help="t5 baut für den DWIN T5 (BMP + ICO, keine CFG): den ESP-Satz nach firmware/dwin/T5 (dazu "
                         "protokoll/erzeugt/dwin_t5.h), den Rocket-Satz nach rocket/B_T5 und rocket/B_T5_quer; mit --quelle "
                         "protokoll/dwin_rocket_eigen.yaml den Satz für die eigene Software nach rocket/B_T5_eigen")
    ap.add_argument("--drehung", choices=("0", "90", "beide"), default="beide",
                    help="nur Rocket-Satz mit --chip t5: 0 = Bilder aufrecht 320 × 480, 90 = im Uhrzeigersinn gedreht 480 × 320")
    a = ap.parse_args(argv)
    if (laden(a.quelle).get("art") or "esp") == "rocket_direkt":
        import dwin_rocket_bau   # noqa: PLC0415 – nur für den Rocket-Satz
        return dwin_rocket_bau.main(a.quelle, a.aussehen or "B", a.ziel, a.chip, a.drehung)
    if a.quelle.resolve() != YAML.resolve():
        ap.error("--quelle: der ESP-Satz kommt nur aus protokoll/dwin.yaml")
    if a.chip == "t5":
        import dwin_esp_t5   # noqa: PLC0415 – nur für den T5
        return dwin_esp_t5.main(a.ziel, a.header, a.ohne_header)
    erg = bauen(a.ziel or HIER, None if a.ohne_header else a.header or HEADER)
    for n, g in erg["dateien"].items():
        print(f"{n:18} {g:9d} Byte")
    print(f"DWIN_SET gesamt    {sum(erg['dateien'].values()):9d} Byte")
    print(f"{erg['seiten']} Seitenbilder, Icons je Aussehen {erg['icons']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
