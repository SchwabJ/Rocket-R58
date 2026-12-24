"""Zahlen mit Einheit im ESP-Satz auf dem T5: genau an der Kante ihrer Beschriftung oder genau mittig.

Beim T5L stehen die vorderen Ziffern (<feld>_a) und die letzte Ziffer mit Einheit (<feld>_b) an einer festen Kante. Die
Ziffern von Montserrat sind verschieden breit (die „1“ halb so breit wie die „0“), also passt eine feste Kante nur für
eine Breite. Auf dem T5 trägt <feld>_b deshalb die ganze Zahl (Index der 0 + n), und alle Elemente einer Zahl lesen nur
diese VP. Ein Element, dessen Wertebereich den Wert nicht enthält, zeichnet nichts; es liegen also nie zwei Icons
gleichzeitig übereinander, und in welcher Reihenfolge das Display zeichnet, ist egal.

Lauf: aufeinanderfolgende Zehner, die sich zwei Elemente teilen, links die vorderen Ziffern, rechts die letzte Ziffer mit
Einheit, getrennt durch eine senkrechte Linie (Schnitt), die durch keine Ziffer geht. Die Kante, an der die letzte Ziffer
beginnt, darf je Zehner anders liegen. Mit Schein ist der Schnitt die Kante, sonst passte der Schein nicht zusammen.
Dieselbe Ziffer liegt für alle Zehner nur einmal im Speicher (ico_bauen). „–“ und einstellige Zahlen haben ein eigenes
Element. Mit `ganz` und `genau` ist jede Zahl ein Bild, das `kacheln` wieder in gemeinsame Stücke zerlegt.

Drei Ausrichtungen am Ort (dwin.yaml › t5 › zahlen):
  links: x    die erste Ziffer beginnt mit ihrer Tinte genau bei x, die Einheit steht direkt hinter der Zahl
  mitte: x    Zahl und Einheit zusammen mittig um x
  rechts: x   die Einheit endet bei x, die Kante liegt für alle Zahlen gleich
Bei mitte und rechts sind alle Ziffern außer der ersten gleich breit gesetzt (Tabellenziffern): Die Einheit und die
letzte Stelle bleiben stehen, wenn die Zahl läuft, und die Mitte hängt nur am Zehner. Ohne Einheit (Sekunden in Aussehen
C) zählt als rechter Rand die Ziffernbreite, nicht die schmale Tinte der „1“. Zahlen, die stehen, richtet `genau` einzeln
aus; `eins_bis` tut das nur für die Zahlen mit einer „1“ am Ende, in den Elementen des Laufs. `einzeln: [von, bis]` tut es
für diesen Bereich mit zwei Elementen je Zahl und braucht dafür kaum Speicher.
"""
from __future__ import annotations

import math
import re
from functools import lru_cache

from PIL import Image, ImageDraw

import dwin_bau as db
from dwin_t5 import BREITE

AUSRICHTUNG = ("links", "mitte", "rechts")
MITTE_LUFT = 0.6        # px, die die Mitte abweichen darf, damit mehr Zehner in einen Lauf passen
RAND = 1                # px um die Tinte ohne Schein
SAUM = 0.35             # px, die der weiche Rand einer Ziffer über den Schnitt zwischen zwei Elementen reichen darf
S = db.S


# ---------------------------------------------------------------- Maße


@lru_cache(maxsize=None)
def _tinte(t: str, g: float, schrift: str | None, st: int) -> tuple[float, float]:
    """Linker und rechter Rand der gezeichneten Pixel in px, gemessen ab dem Schreibpunkt."""
    fs = db.schrift(g * S, schrift)
    rand = round(g * S)
    im = Image.new("L", (round(fs.getlength(t)) + 2 * rand, 3 * rand), 0)
    ImageDraw.Draw(im).text((rand, 2 * rand), t, font=fs, fill=255, anchor="ls", stroke_width=st, stroke_fill=255)
    box = im.point(lambda v: 255 if v > 127 else 0).getbbox()
    return ((box[0] - rand) / S, (box[2] - rand) / S) if box else (0.0, 0.0)


def _rand(lauf: dict) -> tuple[float, float]:
    """Tinte eines Laufs ab seinem Schreibpunkt (mit Sperrung: Zeichen für Zeichen wie Leinwand.laeufe)."""
    fett = lauf.get("fett") or 0
    st = round(lauf["g"] * S * db.FETT * (1 if fett is True else fett))
    sp, x, erg = lauf.get("sperrung", 0), 0.0, []
    for teil in ([lauf["t"]] if not sp else list(lauf["t"])):
        if teil.strip():
            a, b = _tinte(teil, lauf["g"], lauf.get("schrift"), st)
            erg.append((x + a, x + b))
        x += db.Leinwand.lauf_breite([{**lauf, "t": teil, "vor": 0}])
    return (min(a for a, _ in erg), max(b for _, b in erg)) if erg else (0.0, 0.0)


def _weite(lauf: dict) -> float:
    return db.Leinwand.lauf_breite([{**lauf, "vor": 0}])


class Zeile:
    """Läufe mit Schreibpunkt x; x = 0 ist die Kante, an der die letzte Ziffer beginnt."""

    def __init__(self, teile: list[tuple[dict, float]]):
        self.teile = [(l, x) for l, x in teile if l["t"]]
        self._tinte: tuple[float, float] | None = None

    def tinte(self) -> tuple[float, float]:
        if self._tinte is None:
            self._tinte = self._messen()
        return self._tinte

    def _messen(self) -> tuple[float, float]:
        r = [(x + a, x + b) for l, x in self.teile if l["t"].strip() for a, b in [_rand(l)]]
        return min(a for a, _ in r), max(b for _, b in r)

    def laeufe(self, dx: float = 0) -> list[dict]:
        """Für icon_text: `vor` so, dass jeder Lauf an seinem Schreibpunkt beginnt."""
        erg, ende = [], 0.0
        for l, x in self.teile:
            erg.append({**l, "vor": x + dx - ende})
            ende = x + dx + _weite(l)
        return erg


def _ziffern_vorlage(satz: dict, vorlage: list[dict], aufgeloest) -> tuple[list[dict], dict, list[dict]]:
    """Vorlage „{n}“ zerlegt in (davor, Ziffer, danach), Stil schon aufgelöst."""
    davor, danach, ziffer = [], [], None
    for l in aufgeloest(satz, vorlage):
        if "{n}" not in l["t"]:
            (davor if ziffer is None else danach).append(l)
            continue
        v, h = l["t"].split("{n}")
        ziffer = {**l, "t": ""}
        davor += [{**l, "t": v}] if v else []
        danach += [{**l, "t": h, "vor": 0}] if h else []
    return davor, ziffer, danach


# ---------------------------------------------------------------- Eine Zahl setzen


class Satz:
    """Vordere Ziffern (Satz a) und letzte Ziffer mit Einheit (Satz b) eines Felds in einem Aussehen und Ton."""

    def __init__(self, cfg: dict, name_a: str, name_b: str, ton: str | None, ort: dict):
        self.cfg, self.ort, self.ton = cfg, ort, ton
        self.a, self.b = cfg["iconsaetze"][name_a], cfg["iconsaetze"][name_b]
        self.art = next(k for k in AUSRICHTUNG if k in ort)
        self.x = ort[self.art]
        self.werte = [w for w in db.satz_werte(cfg, self.b) if w.get("ton") == ton]
        self.namen = [w for w in self.werte if w.get("name")]
        self.zahlen = [w["zahl"] for w in self.werte if w.get("zahl") is not None]
        if self.zahlen != list(range(len(self.zahlen))) or self.werte[:len(self.namen)] != self.namen:
            raise ValueError(f"{name_b}: erst benannte Werte, dann die ganzen Zahlen ab 0 (bereiche [[0, n]])")
        self.tabelle = self.art != "links" and not ort.get("genau")
        for n in ("zeile", "rechts", "kante"):           # je Zahl nur einmal rechnen
            setattr(self, n, lru_cache(maxsize=None)(getattr(self, n)))

    def _aufgeloest(self, satz: dict, laeufe: list[dict]) -> list[dict]:
        return db._text_laeufe(self.cfg, satz, {"ton": self.ton, "lauf": laeufe})

    def _ziffer(self, lauf: dict, z: str, fest: bool) -> tuple[dict, float, float]:
        """(Lauf, Versatz in der Stelle, Breite der Stelle)."""
        l = {**lauf, "t": z, "vor": 0}
        w = _weite(l)
        if not fest:
            return l, 0.0, w
        breite = db.ziffer_breite(l)
        return l, (breite - w) / 2, breite

    def zeile(self, n: int) -> tuple[Zeile, Zeile]:
        """Zahl n als (vorderer Teil, letzte Ziffer mit Einheit), beide mit x = 0 an der Kante."""
        gross = {"g": self.ort["ab_100"]} if n >= 100 and "ab_100" in self.ort else {}
        davor, za, _ = _ziffern_vorlage(self.a, self.a["zahl"], self._aufgeloest)
        _, zb, danach = _ziffern_vorlage(self.b, self.b["zahl"], self._aufgeloest)
        za, zb = {**za, **gross}, {**zb, **gross}
        vorn = str(n)[:-1]
        x, teile = 0.0, []
        eng = self.a.get("zahl_eng") or {}
        stellen = [self._ziffer(za, z, self.tabelle and i > 0) for i, z in enumerate(vorn)]
        for i in reversed(range(len(stellen))):
            l, versatz, w = stellen[i]
            x -= w
            teile.insert(0, (l, x + versatz))
            if i == 1 and eng and n // 10 >= eng["ab"]:
                x -= eng["vor"]
        for l in reversed(davor):
            x -= _weite(l)
            teile.insert(0, (l, x))
        l, versatz, w = self._ziffer(zb, str(n)[-1], self.tabelle and (n >= 10 or self.art == "rechts"))
        hinten, x = [(l, versatz)], w
        for d in danach:
            x += d.get("vor", 0)
            hinten.append((d, x))
            x += _weite(d)
        return Zeile(teile), Zeile(hinten)

    def natuerlich(self, n: int) -> tuple[Zeile, Zeile]:
        """Wie zeile, aber jede Ziffer in ihrer eigenen Breite."""
        fest, self.tabelle = self.tabelle, False
        try:
            return type(self).zeile(self, n)                 # am Merker von zeile vorbei
        finally:
            self.tabelle = fest

    def benannt(self, w: dict) -> Zeile:
        """„–“, „1 Bezug“ …: ganzer Text mit dem, was vor der Zahl steht; x = 0 am Anfang des Werts."""
        lauf = db._text_laeufe(self.cfg, self.b, w)
        if not lauf:
            return Zeile([])
        davor, _, _ = _ziffern_vorlage(self.a, self.a["zahl"], self._aufgeloest)
        x, teile = 0.0, []
        for l in reversed(davor):
            x -= _weite(l)
            teile.insert(0, (l, x))
        x = 0.0
        for l in lauf:
            x += l.get("vor", 0)
            teile.append((l, x))
            x += _weite(l)
        return Zeile(teile)

    def rechts(self, n: int) -> float:
        """Rechter Rand ab der Kante: Tinte der Einheit, ohne Einheit die Ziffernbreite (Mittel ohne „1“)."""
        _, hinten = self.zeile(n)
        if len(hinten.teile) > 1 or not (self.tabelle and n >= 10 or self.art == "rechts"):
            return hinten.tinte()[1]
        zehner = n - n % 10
        r = [self.zeile(zehner + z)[1].tinte()[1] for z in (0, 2, 3, 4, 5, 6, 7, 8, 9)]
        return sum(r) / len(r)

    def kante(self, n: int) -> float:
        """Lage der Kante, bei der die Zahl n genau steht."""
        links, rechts = self.zeile(n)[0].tinte()[0] if n >= 10 else None, self.rechts(n)
        if self.art == "rechts":
            return self.x - rechts
        return self.x - links if self.art == "links" else self.x - (links + rechts) / 2

    def versatz_vorn(self, n: int, kante: int) -> float:
        """Verschiebung der vorderen Ziffern gegen ihren Platz an der Kante, damit die Zahl genau steht (sie geht im
        Abstand zur letzten Ziffer auf). Mittig bleibt davon weg, was die Mitte um höchstens MITTE_LUFT verschiebt."""
        if self.art == "rechts":
            return 0.0
        if self.art == "links":
            return self.kante(n) - kante
        v = 2 * (self.kante(n) - kante)
        return math.copysign(max(0.0, abs(v) - 2 * MITTE_LUFT), v)

    def luft(self) -> float:
        """So viel darf der Abstand der letzten zwei Ziffern vom Schriftbild abweichen."""
        return self.ort.get("luft", max(1.0, 0.03 * self.a["stil"]["g"]))

    def _erlaubt(self, z: int) -> list[int]:
        """Ganze Kanten, an denen die Zahlen mit den vorderen Ziffern z innerhalb von luft stehen."""
        m = round(self.kante(z * 10))
        if self.art == "rechts":
            return [m]
        erg = [k for k in range(m - 12, m + 13) if abs(self.versatz_vorn(z * 10, k)) <= self.luft() + 1e-6]
        if not erg:
            raise ValueError(f"Zehner {z}: keine Kante mit höchstens {self.luft()} px Luft")
        return erg

    def _teilen(self, zehner: list[int], grundabstand: int) -> tuple | None:
        """(Schnitt, Kante je Zehner) für Zehner, die sich zwei Elemente teilen, oder None. Der Schnitt ist eine senkrechte
        Linie zwischen den vorderen Ziffern und der letzten; die Kanten dürfen verschieden sein. Die Icons der letzten
        Ziffer hängen vom Abstand Kante − Schnitt ab: Bevorzugt ist der Grundabstand, den alle Läufe teilen, dann wenig
        Verschiebung."""
        erlaubt = {z: self._erlaubt(z) for z in zehner}
        if _schein_rand(self.b) or self.art == "rechts":     # der Schein geht über die Kante: nur an ihr passt er zusammen
            k = set.intersection(*(set(v) for v in erlaubt.values()))
            k = min(k, key=lambda k: max(abs(self.versatz_vorn(z * 10, k)) for z in zehner)) if k else None
            return None if k is None else (k, {z: k for z in zehner})
        if "ab_100" in self.ort and zehner[0] < 10 <= zehner[-1]:
            return None
        beste = None
        for s in range(min(v[0] for v in erlaubt.values()) - 4, max(v[-1] for v in erlaubt.values()) + 5):
            passt = {z: [k for k in erlaubt[z] if self._frei(z, k, s)] for z in zehner}
            if not all(passt.values()):
                continue
            kanten = {z: s + grundabstand for z in zehner if s + grundabstand in passt[z]}
            offen = sorted((z for z in zehner if z not in kanten), key=lambda z: passt[z][-1])
            while offen:                                     # wenigste weitere Kanten, die die übrigen Zehner abdecken
                k = passt[offen[0]][-1]
                gleich = [z for z in offen if k in passt[z]]
                k = min((x for x in passt[offen[0]] if all(x in passt[z] for z in gleich)),
                        key=lambda x: max(abs(self.versatz_vorn(z * 10, x)) for z in gleich))
                kanten |= {z: k for z in gleich}
                offen = [z for z in offen if z not in gleich]
            note = (len({k - s for k in kanten.values()} - {grundabstand}),
                    max(abs(self.versatz_vorn(z * 10, k)) for z, k in kanten.items()))
            if beste is None or note < beste[0]:
                beste = note, s, kanten
        if beste:
            return beste[1:]
        if len(zehner) == 1:                                 # Ziffern berühren sich fast: an der Kante teilen
            k = min(erlaubt[zehner[0]], key=lambda k: abs(self.versatz_vorn(zehner[0] * 10, k)))
            return k, {zehner[0]: k}
        return None

    def _frei(self, z: int, k: int, s: int) -> bool:
        """Mit der Kante k: Bei s liegt nur Grund, höchstens der weiche Rand einer Ziffer."""
        hinten = min(self.zeile(z * 10 + i)[1].tinte()[0] for i in range(10))
        return k + self.versatz_vorn(z * 10, k) + self.zeile(z * 10)[0].tinte()[1] <= s + SAUM and k + hinten >= s - SAUM

    def laeufe(self) -> list[tuple[int, int, int, dict[int, int]]]:
        """(erster Zehner, letzter Zehner, Schnitt, Kante je Zehner), möglichst wenige und mit wenig Icons."""
        lo = max(10, self.ort.get("von", 0))
        zehner = sorted({n // 10 for n in self.zahlen if n >= lo})
        beste = None
        for grundabstand in range(-3, 6):
            erg, offen = [], zehner
            while offen:
                n = next(i for i in range(len(offen), 0, -1) if self._teilen(offen[:i], grundabstand))
                erg.append((offen[0], offen[n - 1], *self._teilen(offen[:n], grundabstand)))
                offen = offen[n:]
            note = (len(erg), len({(k - s, z >= 10 and "ab_100" in self.ort) for *_, s, je in erg for z, k in je.items()}),
                    max((abs(self.versatz_vorn(z * 10, k)) for *_, je in erg for z, k in je.items()), default=0))
            if beste is None or note < beste[0]:
                beste = note, erg
            if _schein_rand(self.b) or self.art == "rechts":
                break
        return beste[1]


# ---------------------------------------------------------------- Icons und Elemente


def _schein_rand(satz: dict) -> int:
    """Platz für den Schein links und rechts der Tinte (nichts ohne Schein)."""
    g = (satz.get("stil") or {}).get("glimm")
    return min(26, db._schein_rand([g])) if g else 0


def zahl_elemente(cfg: dict, name_a: str, name_b: str, ort: dict, y: int, basis: str) -> list[dict]:
    """Elemente einer Zahl an einem Ort: {name, x, y, v_min, bilder, satz}; bilder je Wert ab v_min, alle gleich groß."""
    sa, sb = cfg["iconsaetze"][name_a], cfg["iconsaetze"][name_b]
    erg: list[dict] = []
    toene = sb.get("toene") or [None]
    je_ton = len(db.satz_werte(cfg, sb)) // len(toene)
    for t, ton in enumerate(toene):
        for e in _ton_elemente(cfg, Satz(cfg, name_a, name_b, ton, ort), sa, sb):
            erg.append({**e, "name": f"{basis}#{len(erg)}", "y": y, "v_min": e["v_min"] + t * je_ton,
                        "satz": {"kacheln": ort["kacheln"]} if "kacheln" in ort and not e.get("ganz") else {}})
    return erg


def _ton_elemente(cfg: dict, z: Satz, sa: dict, sb: dict) -> list[dict]:
    h = sb["zelle"][1]
    if sa["zelle"][1] != h or sa["grundlinie"] != sb["grundlinie"]:
        raise ValueError(f"Zahl: {sa['zelle']}/{sa['grundlinie']} und {sb['zelle']}/{sb['grundlinie']} passen nicht zusammen")
    schein = _schein_rand(sb)
    rand = max(RAND, schein)
    oben, _, unten, _ = sb.get("schein_rand", (0, 0, 0, 0))
    ab = len(z.namen)
    lo, hi = z.ort.get("von", 0), z.zahlen[-1]
    grund = {"grund": sb["grund"], "grundlinie": sb["grundlinie"], "ausrichtung": "links", "x": 0}

    def bild(zeile: Zeile, x0: int, x1: int, kante: float) -> Image.Image:
        """Ganzer Text ohne Nachbarn in der Zelle x0 … x1, seine Kante bei `kante` (Bildschirm)."""
        satz = {**grund, "zelle": [x1 - x0, h], "schein_rand": (oben, 8 if schein else 0, unten, 8 if schein else 0)}
        return db.icon_text(cfg, satz, {"lauf": zeile.laeufe(kante - x0)} if zeile.teile else {})

    def kante_ganz(zeile: Zeile, rechts: float | None = None) -> float:
        a, b = zeile.tinte()
        b = b if rechts is None else rechts
        return {"links": z.x - a, "rechts": z.x - b, "mitte": z.x - (a + b) / 2}[z.art]

    genau = z.ort.get("genau")
    e_von, e_bis = z.ort.get("einzeln", (0, -1))
    if e_bis >= e_von and (schein or genau or z.ort.get("ganz") or z.art == "rechts" or e_von < max(10, lo) or e_bis > hi):
        raise ValueError("einzeln: nur für Zahlen ab 10 ohne Schein, mit links oder mitte und ohne genau oder ganz")
    # „–“ und einstellige Zahlen: jede für sich genau gesetzt und mit ihrem ganzen Schein
    einzeln: list[tuple[Zeile, float]] = []
    for w in z.namen:
        zeile = z.benannt(w)
        einzeln.append((zeile, kante_ganz(zeile) if zeile.teile else 0))
    for n in range(max(10, lo)):
        if n < lo:                                       # kommt nicht vor: wie „–“
            einzeln.append(einzeln[ab - 1])
            continue
        ganz = Zeile([t for teil in z.zeile(n) for t in teil.teile])
        einzeln.append((ganz, round(kante_ganz(ganz, None if genau else z.rechts(n))) if z.art == "rechts" else kante_ganz(ganz)))
    laeufe = [] if genau else z.laeufe()
    kanten = {n: k for *_, je in laeufe for n, k in je.items()}
    if z.ort.get("ganz") or genau:                       # jede Zahl ganz gezeichnet
        for n in range(max(10, lo), hi + 1):
            vorn, hinten = z.zeile(n)
            if genau:
                zeile = Zeile(vorn.teile + hinten.teile)
                einzeln.append((zeile, round(kante_ganz(zeile))))
                continue
            v = z.versatz_vorn(n - n % 10, kanten[n // 10])
            einzeln.append((Zeile([(l, x + v) for l, x in vorn.teile] + hinten.teile), kanten[n // 10]))
        laeufe = []
    # Gemeinsamer Schein an der Kante (Aussehen C): beide Seiten rechnen mit demselben Mittel aller Ziffern, die drüben
    # stehen können (dwin_bau › _naht_mittel). Vorn zählen die Zehner 1–9, damit gleich gestaltete Zahlen (Ist und Soll)
    # dieselben Icons haben.
    satz_a, satz_b = dict(grund), dict(grund)
    if schein and sb.get("naht") and hi >= 10:
        vorn = [Zeile(z.zeile(n * 10)[0].teile) for n in range(1, 10)]
        breite = max(math.ceil(-zl.tinte()[0]) for zl in vorn) + rand
        breite_b = max(math.ceil(z.zeile(10 + i)[1].tinte()[1]) for i in range(10)) + rand
        cfg = {**cfg, "iconsaetze": {
            **cfg["iconsaetze"],
            "_vorn": {**grund, "zelle": [breite, h],
                      "werte": [{"zahl": i, "lauf": zl.laeufe(breite)} for i, zl in enumerate(vorn)]},
            "_letzte": {**grund, "zelle": [breite_b, h],
                        "werte": [{"zahl": i, "lauf": z.zeile(10 + i)[1].laeufe()} for i in range(10)]}}}
        satz_a |= {"stil": sa["stil"], "naht": {"partner": "_letzte", "seite": "rechts"}, "naht_breite": sa["naht_breite"]}
        satz_b |= {"stil": sb["stil"], "naht": {"partner": "_vorn", "seite": "links"}, "naht_breite": sb["naht_breite"]}
    am_rand = 8 if schein else 0
    zellen: dict = {}

    def zelle(satz: dict, breite: int, zeile: Zeile, x: float, rand_l: int, rand_r: int) -> Image.Image:
        schl = (satz is satz_a, breite)
        if schl not in zellen:                           # je Zelle ein Satz: dwin_bau merkt sich das Mittel über id(satz)
            zellen[schl] = {**satz, "zelle": [breite, h], "schein_rand": (oben, rand_l, unten, rand_r)}
            _BLEIBEN.append((cfg, zellen[schl]))
        return db.icon_text(cfg, zellen[schl], {"zahl": 0, "lauf": zeile.laeufe(x)})

    # rechts: „–“ und einstellige Zahlen auf die zwei Zellen des einzigen Laufs verteilt
    davor = einzeln if z.art == "rechts" and laeufe else []
    erg = []
    if not davor:
        x0 = max(0, math.floor(min(k + zl.tinte()[0] for zl, k in einzeln if zl.teile)) - rand)
        x1 = min(BREITE, math.ceil(max(k + zl.tinte()[1] for zl, k in einzeln if zl.teile)) + rand)
        fertig: dict = {}
        for i, (zl, k) in enumerate(einzeln):
            if id(zl) in fertig:
                continue
            if genau and "naht" in satz_a and i - ab >= 10:     # vordere und letzte Ziffer, an der Kante gestoßen
                vorn, hinten = z.zeile(i - ab)
                fertig[id(zl)] = im = Image.new("RGB", (x1 - x0, h))
                im.paste(zelle(satz_a, k - x0, vorn, k - x0, am_rand, 0), (0, 0))
                im.paste(zelle(satz_b, x1 - k, hinten, 0, 0, am_rand), (k - x0, 0))
            else:
                fertig[id(zl)] = bild(zl, x0, x1, k)
        bilder = [fertig[id(zl)] for zl, _ in einzeln]
        erg.append({"x": x0, "v_min": 0, "bilder": bilder})

    # Alle rechten Zellen gleich breit, damit die letzte Ziffer für alle Läufe dieselben Icons hat
    breite_b = max((math.ceil(k - s + z.zeile(n * 10 + i)[1].tinte()[1])
                    for *_, s, je in laeufe for n, k in je.items() for i in range(10)), default=0) + rand
    for i, (von, bis, s, _) in enumerate(laeufe):
        dazu = davor if i == 0 else []
        zehner = range(von, bis + 1)
        versatz = {n: kanten[n] + z.versatz_vorn(n * 10, kanten[n]) for n in zehner}
        x0 = max(0, math.floor(min([versatz[n] + z.zeile(n * 10)[0].tinte()[0] for n in zehner]
                                   + [k + zl.tinte()[0] for zl, k in dazu if zl.teile])) - rand)
        rechts = max([breite_b, *(math.ceil(k + zl.tinte()[1]) + rand - s for zl, k in dazu if zl.teile)])
        x1 = min(BREITE, s + rechts)
        bild_a = {n: zelle(satz_a, s - x0, z.zeile(n * 10)[0], versatz[n] - x0, am_rand, 0) for n in zehner}
        bild_b = {}
        for n in zehner:
            for j in range(10):
                schl = (kanten[n], n >= 10 and "ab_100" in z.ort, j)
                if schl not in bild_b:
                    bild_b[schl] = zelle(satz_b, x1 - s, z.zeile(n * 10 + j)[1], kanten[n] - s, 0, am_rand)
        zahlen = range(max(lo, von * 10), min(hi, bis * 10 + 9) + 1)
        v_min = 0 if dazu else ab + zahlen[0]

        def geteilt(zl: Zeile, k: float) -> tuple[Image.Image, Image.Image]:
            """Ganzer Text, am Schnitt auf beide Zellen verteilt."""
            im = bild(zl, x0, x1, k)
            return im.crop((0, 0, s - x0, h)), im.crop((s - x0, 0, x1 - x0, h))
        teile = [geteilt(zl, k) for zl, k in dazu]
        for n in zahlen:
            if n % 10 == 1 and n <= z.ort.get("eins_bis", 0):        # steht still: die schmale „1“ ohne Lücke dahinter
                vorn, hinten = z.natuerlich(n)
                zl = Zeile(vorn.teile + hinten.teile)
                teile.append(geteilt(zl, kante_ganz(zl)))
            else:
                teile.append((bild_a[n // 10], bild_b[kanten[n // 10], n >= 100 and "ab_100" in z.ort, n % 10]))
        for a, b in _ohne(v_min, v_min + len(teile), ab + e_von, ab + e_bis + 1):
            erg.append({"x": x0, "v_min": a, "bilder": [l for l, _ in teile[a - v_min:b - v_min]]})
            erg.append({"x": s, "v_min": a, "bilder": [r for _, r in teile[a - v_min:b - v_min]]})

    # einzeln: je Zahl zwei Elemente an ihrem eigenen Platz. Die Bilder hängen nur an den vorderen Ziffern bzw. an der
    # letzten, liegen also für alle Zahlen und Orte nur einmal im Speicher
    breite_b = math.ceil(max(z.natuerlich(10 + i)[1].tinte()[1] for i in range(10))) + RAND
    for n in range(e_von, e_bis + 1):
        vorn, hinten = z.natuerlich(n)
        if vorn.tinte()[1] > SAUM or hinten.tinte()[0] < -SAUM:
            raise ValueError(f"einzeln: bei {n} ragt eine Ziffer über die Kante")
        k = round(kante_ganz(Zeile(vorn.teile + hinten.teile)))
        breite_a = math.ceil(-vorn.tinte()[0]) + RAND
        erg.append({"x": k - breite_a, "v_min": ab + n, "bilder": [zelle(satz_a, breite_a, vorn, breite_a, 0, 0)], "ganz": True})
        erg.append({"x": k, "v_min": ab + n, "bilder": [zelle(satz_b, breite_b, hinten, 0, 0, 0)], "ganz": True})
    return erg


def _ohne(von: int, bis: int, a: int, b: int) -> list[tuple[int, int]]:
    """Der Bereich von … bis − 1 ohne a … b − 1, als höchstens zwei Bereiche."""
    return [(x, y) for x, y in ((von, min(bis, a)), (max(von, b), bis)) if x < y] if a < b else [(von, bis)]


_BLEIBEN: list = []     # dwin_bau merkt sich das Mittel je Satz über id(satz): die Sätze dürfen nicht verschwinden


# ---------------------------------------------------------------- Werte


def zahl_wert(cfg: dict, name_b: str, a, b) -> int:
    """Wert der VP <feld>_b aus dem Zahlenpaar der Beispiele (a: leer, code oder Zehner; b: Name oder letzte Ziffer), so
    wie N ihn schreibt: Index der 0 + ganze Zahl. Mit Ton („glut:7“) kommt Ton · JE_TON dazu."""
    satz = cfg["iconsaetze"][name_b]
    ton, rest = b.split(":") if isinstance(b, str) and ":" in b else (None, b)
    vorn = a.split(":")[-1] if isinstance(a, str) else a
    werte = db.satz_werte(cfg, satz)
    ziffer = isinstance(rest, int) or re.fullmatch(r"\d", str(rest))
    n = (int(vorn) if str(vorn).isdigit() else 0) * 10 + int(rest) if ziffer else None
    for i, w in enumerate(werte):
        if w.get("ton") == ton and (w.get("zahl") == n if ziffer else w.get("name") == rest):
            return i
    raise ValueError(f"{name_b}: kein Wert für {a!r}/{b!r}")
