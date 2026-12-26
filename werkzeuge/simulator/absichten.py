"""Absichten nach docs/schnittstellen.md §7: Verfügbarkeit, Lebenslauf, Bestätigung.

Referenzlogik für N (später C++). Kennt weder HTTP noch Modell. Die Ausführung
(Tastenfolge über B bzw. im Simulator direkt im Modell) übergibt N über den
Rückruf `ausfuehren(eintrag)`; bestätigt wird NUR durch Beobachtung des Zielwerts.
"""
from __future__ import annotations

import math
from collections import deque
from datetime import datetime

LAUFEND_FENSTER_MS = 60000
# Sicherer Modus (früher Boot-Schutz, §11.3): N bedient die Maschine nur noch wie das Original-Display.
SENDEN_GRUND = "Senden an die Maschine ist nicht freigegeben"   # NA_SENDEN_GRUND im Kern
SICHER_GRUND = "Sicherer Modus nach Abstürzen: nur Anzeige und Tasten am Display (unter Admin oder am Gerät zurücksetzen)"
SICHER_SOLLWERT_GRUND = "Sicherer Modus nach Abstürzen: Sollwerte ändern ist aus (unter Admin oder am Gerät zurücksetzen)"
WEG_MAX_SCHRITTE = 8   # NV_MAX_WEG im Kern
WEG_MAX_TASTEN = 32    # N_WEG_MAX im Kern
SOLLWERT_ARTEN = ("soll_kaffee", "soll_dampf")


def grundsaetzlich(vertrag, art: str, quelle: str, stufe: str) -> tuple[bool, str | None]:
    """Grundsätzliche Schritte aus §7 (Quelle, Weg). Sie hängen nur von Vertrag und Quelle ab,
    nicht von der Lage im Moment. Matter nutzt sie für die Regel „Endpunkt aktiv“.
    stufe sperrt nichts mehr: verfügbar, sobald der Weg vollständig ist."""
    a = vertrag.absicht.get(art)
    if a is None:
        return False, "unbekannte Absicht"
    # 1. Quelle
    if quelle not in a["quellen"]:
        return False, "nur am Gerät" if a["quellen"] == ["lokal"] else "nicht für diese Quelle"
    # 2. Weg
    if not a.get("weg_vollstaendig"):
        if a["status"] == "geplant":
            return False, "kommt mit der Box"
        return False, f"Weg noch unbekannt: {a.get('luecke') or '–'}"
    return True, None


def verfuegbarkeit(vertrag, art: str, quelle: str, stufe: str, zustand: str | None,
                   sperre: bool, regeln: dict, werte: dict, sicher: bool = False, senden: bool = True,
                   gesenkt: bool = False) -> tuple[bool, str | None]:
    """Prüft in genau der Reihenfolge aus §7. Ergebnis (verfügbar, Grund).
    sicher = sicherer Modus aktiv (Schritt 3a, §11.3). senden = False: Firmware ohne Sendefreigabe (Schritt 3s).
    gesenkt = Standby in Stufen hat gerade abgesenkt (Schritt 5: „Ein“ weckt daraus)."""
    ok, grund = grundsaetzlich(vertrag, art, quelle, stufe)
    if not ok:
        return ok, grund
    a = vertrag.absicht[art]
    # 3s. Sendefreigabe: ohne sie geht nichts zur Maschine (interne Absichten bleiben)
    if not senden and not a.get("intern"):
        return False, SENDEN_GRUND
    # 3a. Sicherer Modus: N bedient die Maschine nur noch so, wie es das Original-Display täte.
    #     Es gelten nur Tasten am Gerät (Quelle lokal), ohne Sollwerte. Web, Matter, Zeitplan und
    #     Automationen (system) sind aus. Beenden (bootschutz_zuruecksetzen) geht immer, auch über web.
    if sicher and art != "bootschutz_zuruecksetzen":
        if quelle != "lokal":
            return False, SICHER_GRUND
        if art in SOLLWERT_ARTEN:
            return False, SICHER_SOLLWERT_GRUND
    # 4. Sperre
    if sperre and art != "sperre":
        return False, "gesperrt"
    # 5. Zustand (Entscheidung: gilt nicht für interne Absichten wie abwesend_bis)
    if not a.get("intern"):
        if zustand == "aus" and art != "ein":
            return False, "Maschine aus"
        if zustand == "fehler":
            return False, "Fehler aktiv"
        if art == "ein" and zustand not in ("standby", "eco", "aus") and not gesenkt:     # abgesenkt weckt „Ein“
            return False, "läuft schon"
    # 6. Fern-Ein: jede Quelle außer „lokal“ gilt als Fern-Ein (auch matter, system und
    #    künftige Quellen), damit eine neue Quelle eine Sperre nie umgehen kann.
    #    Modus „frei“: Ein aus der Ferne ohne Freigabe am Gerät.
    #    Ein unbekannter Modus sperrt, damit ein Tippfehler im Vertrag nie freischaltet.
    modus = regeln.get("fern_ein.modus", "frei")
    if art == "ein" and quelle != "lokal":
        if modus == "A":
            fg = (werte.get("box.freigabe") or {}).get("wert")
            if fg != "scharf":
                return False, "Fern-Ein nicht freigegeben (am Gerät freigeben)"
        elif modus != "frei":
            return False, "Fern-Ein abgeschaltet"
    # Die Freigabe am Gerät braucht es nur im Modus A.
    if art == "freigabe" and modus == "frei":
        return False, "nicht nötig: Fern-Ein ist frei"
    return True, None


def seitenweg(wechsel: list, von: int, ziel: int) -> list[int] | None:
    """Seiten NACH `von`, die das Original-Display selbst geht (seitenwechsel_lokal), wie seitenweg() im Kern:
    Tiefensuche mit wachsender Tiefe (höchstens 4), erste Lösung in Listenreihenfolge. [] = schon dort, None = kein Weg."""
    if von == ziel:
        return []

    def suche(cur: int, tiefe: int, pfad: list):
        if tiefe == 0:
            return pfad if cur == ziel else None
        for w in wechsel:
            if w["von"] == cur:
                r = suche(w["nach"], tiefe - 1, pfad + [w["nach"]])
                if r is not None:
                    return r
        return None

    for tiefe in range(1, 5):
        r = suche(von, tiefe, [])
        if r is not None:
            return r
    return None


def weg_planen(a: dict, wert, ist, seite=None, wechsel=()) -> list[tuple[int, int]] | None:
    """Tastenfolge einer Absicht als [(taste, seite), …], genau wie na_weg_bauen im Kern (n_absichten.c).
    [] = der Zielwert steht schon, None = geht nicht (Ist unbekannt, Weg unvollständig, Folge zu lang).
    Schritte mit `wiederholen: differenz`: |Soll − Ist| / schritt mal `taste` (Soll > Ist) bzw. `minus_taste`.
    `kippen`: nur wenn Ist ≠ Soll. Steht das Display (seite) woanders als auf der ersten Seite des Wegs, kommen vorn die
    Seitenmeldungen (taste 0) des Wegs über `wechsel` (seitenwechsel_lokal). Den Weg gleicht tests/weg_faelle.json mit dem
    C-Kern ab."""
    weg = a.get("weg")
    if not a.get("weg_vollstaendig") or not weg or len(weg) > WEG_MAX_SCHRITTE:
        return None
    diff = 0
    wiederholt = any("wiederholen" in s for s in weg)
    if a.get("kippen") or wiederholt:
        if not a.get("ziel"):
            return None
        if a.get("kippen"):
            if not isinstance(ist, bool) or not isinstance(wert, bool):
                return None
            if ist == wert:
                return []
        if wiederholt:
            schritt = a.get("schritt", 1)
            if isinstance(ist, bool) or isinstance(wert, bool) or not isinstance(ist, (int, float)) \
                    or not isinstance(wert, (int, float)) or schritt <= 0:
                return None
            diff = int(round((wert - ist) / schritt))
            if abs(diff) > WEG_MAX_TASTEN:
                return None
            if diff == 0:
                return []
    folge: list[tuple[int, int]] = []
    if isinstance(seite, int) and not isinstance(seite, bool) and weg[0].get("auf_seite") is not None:
        for p in seitenweg(list(wechsel), seite, weg[0]["auf_seite"]) or []:
            folge.append((0, p))
    for s in weg:
        if s.get("taste") is None or s.get("auf_seite") is None:
            return None
        mal, taste = 1, s["taste"]
        if "wiederholen" in s:
            mal = abs(diff)
            if diff < 0:
                if s.get("minus_taste") is None:
                    return None
                taste = s["minus_taste"]
        for _ in range(mal):
            if len(folge) >= WEG_MAX_TASTEN:
                return None
            folge.append((taste, s["auf_seite"]))
    return folge


def bereich(a: dict, einst: dict | None) -> tuple | None:
    """Was die Maschine gerade annimmt (na_bereich im Kern). einst = Einstellung der Hauptplatine mit ihren Grenzen in 0,01 °C,
    None: Rockets Software, dort geht der Sollwert über ihre Tasten."""
    if "bereich" not in a:
        return None
    if einst is None:
        return tuple(a.get("tasten_bereich", a["bereich"]))
    lo, hi = a["bereich"]
    mi, ma = math.ceil(einst["min"] / 100), math.floor(einst["max"] / 100)
    return (max(lo, mi), min(hi, ma)) if mi <= hi and ma >= lo else (lo, hi)


def grenze_pruefen(a: dict, einst: dict | None, wert) -> str | None:
    """Schritt 7b: Der Wert passt zum Vertrag, aber nimmt ihn die Maschine auch an? (na_grenze_pruefen)"""
    b = bereich(a, einst)
    if b is None or b[0] <= wert <= b[1]:
        return None
    return f"{'Rockets Software' if einst is None else 'Die Hauptplatine'} nimmt {b[0]} bis {b[1]} {a.get('einheit')} an"


def wert_pruefen(a: dict, wert) -> str | None:
    """Prüft den mitgeschickten Wert. Rückgabe: Fehlertext oder None (Schritt 7)."""
    typ = a.get("wert")
    if typ is None:
        return None
    if typ == "bool":
        return None if isinstance(wert, bool) else "Wert muss true oder false sein"
    if typ == "int":
        if isinstance(wert, bool) or not isinstance(wert, (int, float)) or int(wert) != wert:
            return "Wert muss eine ganze Zahl sein"
        lo, hi = a.get("bereich", [None, None])
        if lo is not None and not (lo <= wert <= hi):
            e = a.get("einheit")
            return f"Wert außerhalb {lo}…{hi}" + (f" {e}" if e else "")
        return None
    if typ == "enum":
        return None if wert in (a.get("werte") or []) else f"Wert muss einer von {', '.join(a.get('werte') or [])} sein"
    if typ == "datetime":
        if wert is None:
            return None
        try:
            datetime.fromisoformat(str(wert))
            return None
        except ValueError:
            return "Wert muss Datum und Uhrzeit sein (JJJJ-MM-TTTHH:MM)"
    return None


class Absichten:
    def __init__(self, vertrag, journal, melden):
        self.v = vertrag
        self.journal = journal        # journal(art, text, daten)
        self.melden = melden          # melden(eintrag) bei jedem Wechsel
        self.liste: list[dict] = []
        self.archiv: deque = deque(maxlen=200)
        self.naechste_id = 1

    def neu(self, ms: int, art: str, wert, quelle: str, ausfuehren) -> dict:
        a = self.v.absicht[art]
        # wie n_absichten.c: Wege mit „wiederholen“ (Sollwerte, jede Taste ≈ 1 s) bekommen 45 s
        wiederholt = any(isinstance(x, dict) and x.get("wiederholen") == "differenz" for x in (a.get("weg") or []))
        frist = 30000 if art == "ein" else (45000 if wiederholt else 10000)
        e = {"id": self.naechste_id, "art": art, "wert": wert, "quelle": quelle,
             "zustand": "ausstehend", "seit_ms": ms, "frist_ms": ms + frist, "grund": None}
        self.naechste_id = self.naechste_id % 65535 + 1
        for alt in self.liste:
            if alt["art"] == art and alt["zustand"] == "ausstehend":
                self._ende(alt, ms, "gescheitert", "ersetzt")
        self.liste.append(e)
        self.archiv.append(e)
        self.journal("absicht", f"Absicht {a['label']} ({self._wert_text(wert)}) von {quelle}: ausstehend", dict(e))
        self.melden(dict(e))
        if a.get("intern"):
            ausfuehren(e)
            self._ende(e, ms, "erledigt", None)
        else:
            ausfuehren(e)
        return e

    @staticmethod
    def _wert_text(w) -> str:
        if w is None:
            return "–"
        if w is True:
            return "an"
        if w is False:
            return "aus"
        return str(w)

    def _ende(self, e: dict, ms: int, zustand: str, grund: str | None) -> None:
        e["zustand"] = zustand
        e["grund"] = grund
        e["ende_ms"] = ms
        label = self.v.absicht[e["art"]]["label"]
        text = f"Absicht {label} ({self._wert_text(e['wert'])}) von {e['quelle']}: {zustand}" + (f": {grund}" if grund else "")
        self.journal("absicht", text, dict(e))
        self.melden(dict(e))

    def pruefen(self, ms: int, werte: dict) -> None:
        """Bestätigung nur durch Beobachtung; Frist 10 s bzw. 30 s."""
        for e in self.liste:
            if e["zustand"] != "ausstehend":
                continue
            a = self.v.absicht[e["art"]]
            ziel = a.get("ziel") or {}
            if ziel and all(self._passt(werte.get(wid, {}).get("wert"), e["wert"] if soll == "wert" else soll)
                            for wid, soll in ziel.items()):
                self._ende(e, ms, "erledigt", None)
            elif ms > e["frist_ms"]:
                s = int((e["frist_ms"] - e["seit_ms"]) / 1000)
                self._ende(e, ms, "gescheitert", f"keine Bestätigung von der Maschine in {s} s")
        self.liste = [e for e in self.liste if e["zustand"] == "ausstehend" or ms - e.get("ende_ms", ms) <= LAUFEND_FENSTER_MS]

    @staticmethod
    def _passt(ist, soll) -> bool:
        if ist is None:
            return False
        if isinstance(soll, bool) or isinstance(ist, bool):
            return ist is soll or ist == soll
        if isinstance(soll, (int, float)) and isinstance(ist, (int, float)):
            return abs(ist - soll) < 0.01
        return ist == soll

    def laufend(self, ms: int) -> list:
        return [{k: e[k] for k in ("id", "art", "wert", "quelle", "zustand", "seit_ms", "frist_ms", "grund")}
                for e in self.liste
                if e["zustand"] == "ausstehend" or ms - e.get("ende_ms", e["seit_ms"]) <= LAUFEND_FENSTER_MS]

    def finden(self, aid: int) -> dict | None:
        for e in reversed(self.archiv):
            if e["id"] == aid:
                return {k: e[k] for k in ("id", "art", "wert", "quelle", "zustand", "seit_ms", "frist_ms", "grund")}
        return None
