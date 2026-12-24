"""Rohabbild der DGUS-Leitung, generischer Dekodierer und Kodierer.

Dekodierer (Rohwerte → Werte) richtet sich nur nach dem geltenden Vertrag:
Quellarten vp / bit / gleich / ungleich / abbildung, Umrechnungen minus1000 /
minus100 / direkt / jahr2000 / ignorieren, dazu abgeleitet / shelly / box.
Es gibt KEINE Sonderfälle je Wert-ID. Trägt jemand in protokoll.yaml eine Quelle
nach, erscheint der Wert ohne Codeänderung.

Kodierer (Modell → Rohwerte) richtet sich nach protokoll_demo.json: Dort steht,
wo die fiktiven Größen liegen. Er schreibt sie immer dorthin, egal welcher
Vertrag zum Dekodieren gilt.

Bit, gleich, ungleich und abbildung werten das ROHWORT aus (vor der Umrechnung).
"""
from __future__ import annotations

from collections import deque

from vertrag import VERWERTBAR, Vertrag

# ---------------------------------------------------------------- Umrechnungen
def umrechnen(um: str | None, roh: int):
    if um == "minus1000":
        return roh - 1000
    if um == "minus100":
        return roh - 100
    if um == "jahr2000":
        return 2000 + roh
    if um == "ignorieren":
        return None
    return roh  # direkt oder unbekannt


def zurueckrechnen(um: str | None, wert) -> int | None:
    if wert is None or um == "ignorieren":
        return None
    w = int(round(float(wert)))
    if um == "minus1000":
        return w + 1000
    if um == "minus100":
        return w + 100
    if um == "jahr2000":
        return w - 2000 if w >= 2000 else w
    return w


def typ_wert(typ: str, v):
    if v is None:
        return None
    if typ == "float":
        return float(v)
    if typ == "int":
        return int(v)
    if typ == "bool":
        return bool(v)
    if typ == "enum":
        return str(v)
    return v


# ---------------------------------------------------------------- Rohabbild
# Einstellungen, die die Maschine nur beim eigenen Start und beim Seitenwechsel ins Menü schreibt (VP 1100–1109):
# ECO-Einstellung, Soll Kaffee, Soll Dampf, Dampfkessel an. N merkt sich ihr letztes Wort (Einstellungen/NVS) und
# nimmt es nach einem Neustart, bis die Maschine es neu meldet (Herkunft „gespeichert“).
GESPEICHERT_ADR = (0x1101, 0x1103, 0x1104, 0x1105)
GESPEICHERT_RUHE_MS = 30000   # erst speichern, wenn sich das Wort 30 s nicht mehr geändert hat (NVS schonen)
DAMPF_AN_AB_C = 100.0          # ab hier gilt der Dampfkessel als an, solange VP 1105 fehlt (n_intern.h)


class Rohabbild:
    """Was N von der Leitung weiß: je Adresse das letzte Wort, Empfangs- und Änderungszeit."""

    def __init__(self, protokoll_max: int = 400):
        self.gs: dict[int, int] = {}          # gemerkte Wörter (siehe GESPEICHERT_ADR)
        self.gs_ms: int | None = None         # Zeitpunkt, ab dem sie gelten (Start von N)
        self.gs_geaendert_ms: int | None = None
        self.wort: dict[int, int] = {}
        self.empfangen: dict[int, int] = {}
        self.geaendert: dict[int, int] = {}
        self.aenderungen: dict[int, int] = {}
        self.protokoll: deque = deque(maxlen=protokoll_max)  # Änderungen und Marken
        self.rahmen = 0
        self.letzter_rahmen_ms: int | None = None
        self.letzte_taste: dict | None = None

    def schreiben(self, adr: int, worte, ms: int, protokollieren: bool = True) -> None:
        for i, w in enumerate(worte):
            a = adr + i
            w = int(w) & 0xFFFF
            alt = self.wort.get(a)
            if alt != w:
                self.wort[a] = w
                self.geaendert[a] = ms
                self.aenderungen[a] = self.aenderungen.get(a, 0) + 1
                if protokollieren and alt is not None:
                    self.protokoll.append({"ms": ms, "adr": f"{a:04X}", "alt": alt, "neu": w})
            self.empfangen[a] = ms
            if a in GESPEICHERT_ADR and self.gs.get(a) != w:
                self.gs[a] = w
                self.gs_geaendert_ms = ms

    def rahmen_gesehen(self, ms: int) -> None:
        self.rahmen += 1
        self.letzter_rahmen_ms = ms

    def marke(self, ms: int, text: str) -> None:
        self.protokoll.append({"ms": ms, "marke": text})


# ---------------------------------------------------------------- Dekodierer
class Dekodierer:
    """Rohabbild + externe Quellen + Ergebnisse der N-Logik → zustand.werte."""

    def __init__(self, vertrag: Vertrag):
        self.v = vertrag
        self.gespeichert: set = set()
        self.abgeleitet: set = set()   # Werte mit Ersatz aus anderen Messwerten (kessel.dampf.an)
        self.mess = []      # (id, typ, status, herkunft, art, quelle, umrechnung)
        self.abgel = []     # (id, typ, status, herkunft)
        self.ohne = []      # (id, status, herkunft)
        for w in vertrag.werte:
            q = w.get("quelle")
            st, hk, typ = w["status"], w.get("herkunft"), w["typ"]
            if q is None:
                self.ohne.append((w["id"], st, hk))
            elif "abgeleitet" in q:
                self.abgel.append((w["id"], typ, st, hk))
            elif "vp" in q:
                um = vertrag.umrechnung_an(q["vp"])
                self.mess.append((w["id"], typ, st, hk, "vp", q, um))
            elif "shelly" in q:
                self.mess.append((w["id"], typ, st, hk, "shelly", q, None))
            elif "box" in q:
                self.mess.append((w["id"], typ, st, hk, "box", q, None))
            else:
                self.ohne.append((w["id"], st, hk))

    @staticmethod
    def _vp_wert(q: dict, um, roh: Rohabbild):
        adr = q["vp"]
        r = roh.wort.get(adr)
        ms = roh.empfangen.get(adr)
        if r is None:
            r = roh.gs.get(adr)          # noch nichts gehört: letztes gemerktes Wort
            if r is None:
                return None, None, None
            ms = roh.gs_ms
        if "bit" in q:
            return bool((r >> int(q["bit"])) & 1), ms, r
        if "gleich" in q:
            return r == int(q["gleich"]), ms, r
        if "ungleich" in q:
            return r != int(q["ungleich"]), ms, r
        if "abbildung" in q:
            return q["abbildung"].get(str(r)), ms, r
        return umrechnen(um, r), ms, umrechnen(um, r)

    def messwerte(self, roh: Rohabbild, extern: dict) -> dict:
        """Alle Werte mit Quelle vp/shelly/box: id → (wert, ms, rohwert). Ohne Statusprüfung."""
        aus = {}
        self.gespeichert = set()
        for wid, typ, st, hk, art, q, um in self.mess:
            if art == "vp":
                w, ms, r = self._vp_wert(q, um, roh)
                if w is not None and q["vp"] not in roh.wort:
                    self.gespeichert.add(wid)
            else:
                feld = q[art]
                quelle = extern.get(art) or {}
                w = quelle.get(feld)
                ms = extern.get(art + "_ms") if w is not None else None
                r = w
            aus[wid] = (typ_wert(typ, w), ms, r)
        # Ersatz für kessel.dampf.an (VP 1105): Die Maschine schreibt das Wort nur beim Start und im Menü. Fehlt es (und ist
        # nichts gemerkt), gilt der Dampfkessel ab DAMPF_AN_AB_C Ist-Temperatur als an (Herkunft „abgeleitet“). Darunter
        # bleibt der Wert unbekannt, nie „aus“. Gleich in n_kern.c (messwerte).
        self.abgeleitet = set()
        an, ist = aus.get("kessel.dampf.an"), aus.get("kessel.dampf.ist")
        if an is not None and ist is not None and an[0] is None and ist[0] is not None and ist[0] >= DAMPF_AN_AB_C:
            aus["kessel.dampf.an"] = (True, ist[1], an[2])
            self.abgeleitet.add("kessel.dampf.an")
        return aus

    def eingang(self, mess: dict) -> dict:
        """Für die N-Logik: nur Werte mit Status ≥ wahrscheinlich, sonst None."""
        e = {}
        for wid, typ, st, hk, art, q, um in self.mess:
            e[wid] = mess[wid][0] if st in VERWERTBAR else None
        return e

    def zusammensetzen(self, mess: dict, logik: dict, jetzt_ms: int) -> dict:
        werte = {}
        for wid, typ, st, hk, art, q, um in self.mess:
            w, ms, r = mess.get(wid, (None, None, None))
            hk_jetzt = "abgeleitet" if wid in self.abgeleitet and w is not None else \
                "gespeichert" if wid in self.gespeichert else hk
            werte[wid] = self._eintrag(w, st, hk_jetzt, ms, r)
        for wid, typ, st, hk in self.abgel:
            w = typ_wert(typ, logik.get(wid)) if typ not in ("objekt",) else logik.get(wid)
            werte[wid] = self._eintrag(w, st, hk, jetzt_ms, w)
        for wid, st, hk in self.ohne:
            werte[wid] = {"wert": None, "status": st, "herkunft": hk, "ms": None}
        # Reihenfolge wie im Vertrag
        return {w["id"]: werte[w["id"]] for w in self.v.werte}

    @staticmethod
    def _eintrag(w, st, hk, ms, r) -> dict:
        if st in ("offen", "geplant"):
            return {"wert": None, "status": st, "herkunft": hk, "ms": None}
        if st == "hypothese":
            return {"wert": None, "status": st, "herkunft": hk, "ms": ms if r is not None else None, "roh": r}
        return {"wert": w, "status": st, "herkunft": hk, "ms": ms}


# ---------------------------------------------------------------- Kodierer
class Kodierer:
    """Modell-Wahrheit (je Wert-ID) → Rohwörter, nach den Quellen im Kodier-Vertrag (Demo)."""

    def __init__(self, kodier_vertrag: Vertrag):
        self.direkt = []   # (id, adr, umrechnung)
        self.flags = []    # (id, adr, quelle)
        for w in kodier_vertrag.werte:
            q = w.get("quelle")
            if not q or "vp" not in q:
                continue
            adr = q["vp"]
            if any(k in q for k in ("bit", "gleich", "ungleich", "abbildung")):
                self.flags.append((w["id"], adr, q))
            else:
                self.direkt.append((w["id"], adr, kodier_vertrag.umrechnung_an(adr)))

    def kodieren(self, wahrheit: dict, basis: dict) -> dict:
        bild = dict(basis)
        for wid, adr, um in self.direkt:
            v = wahrheit.get(wid)
            r = zurueckrechnen(um, v)
            if r is not None:
                bild[adr] = r & 0xFFFF
        for wid, adr, q in self.flags:
            v = wahrheit.get(wid)
            if v is None:
                continue
            alt = bild.get(adr, 0)
            if "bit" in q:
                m = 1 << int(q["bit"])
                bild[adr] = (alt | m) if v else (alt & ~m & 0xFFFF)
            elif "gleich" in q:
                k = int(q["gleich"])
                if v:
                    bild[adr] = k
                elif alt == k:
                    bild[adr] = (k + 1) & 0xFFFF
            elif "ungleich" in q:
                k = int(q["ungleich"])
                if not v:
                    bild[adr] = k
                elif alt == k:
                    bild[adr] = (k + 1) & 0xFFFF
            elif "abbildung" in q:
                for schluessel, wert in q["abbildung"].items():
                    if wert == v:
                        bild[adr] = int(schluessel)
                        break
        return bild
