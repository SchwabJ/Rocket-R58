"""Ringpuffer für den Verlauf: 1 s für 1 h und 1 min für 48 h (docs/schnittstellen.md §3).

Gespeichert werden die dekodierten Werte (also nach dem geltenden Vertrag).
Werte ohne Quelle bleiben None. bool wird als 1/0 abgelegt, je Minute der Anteil 0…1.
"""
from __future__ import annotations

SEK = 3600
MIN = 2880


class Verlauf:
    def __init__(self, ids: list):
        self.ids = list(ids)
        self.s = {i: [None] * SEK for i in self.ids}
        self.m = {i: [None] * MIN for i in self.ids}
        self.s_letzt: int | None = None     # letzter Sekundenindex (ms // 1000)
        self.m_akt: int | None = None       # aktueller Minutenindex
        self.summe = {i: [0.0, 0.0] for i in self.ids}  # Summe, Gewicht

    @staticmethod
    def _zahl(v):
        if v is None:
            return None
        if v is True:
            return 1.0
        if v is False:
            return 0.0
        if isinstance(v, (int, float)):
            return float(v)
        return None

    def eintragen(self, ms: int, werte: dict, gewicht: float = 1.0) -> None:
        """werte: id → Zahl/bool/None. gewicht = Sekunden, die dieser Eintrag abdeckt."""
        sek = ms // 1000
        z = {i: self._zahl(werte.get(i)) for i in self.ids}
        # Sekundenpuffer
        if self.s_letzt is not None and sek <= self.s_letzt:
            return
        if self.s_letzt is not None:
            luecke = min(sek - self.s_letzt - 1, SEK)
            fuell = z if gewicht > 1 else None
            for k in range(luecke):
                pos = (self.s_letzt + 1 + k) % SEK
                for i in self.ids:
                    self.s[i][pos] = fuell[i] if fuell else None
        pos = sek % SEK
        for i in self.ids:
            self.s[i][pos] = z[i]
        self.s_letzt = sek
        # Minutenpuffer
        minute = sek // 60
        if self.m_akt is None:
            self.m_akt = minute
        if minute != self.m_akt:
            self._minute_abschliessen(minute)
        for i in self.ids:
            v = z[i]
            if v is not None:
                self.summe[i][0] += v * gewicht
                self.summe[i][1] += gewicht

    def _minute_abschliessen(self, neu: int) -> None:
        pos = self.m_akt % MIN
        for i in self.ids:
            s, n = self.summe[i]
            self.m[i][pos] = round(s / n, 3) if n > 0 else None
            self.summe[i] = [0.0, 0.0]
        for k in range(1, min(neu - self.m_akt, MIN)):
            p = (self.m_akt + k) % MIN
            for i in self.ids:
                self.m[i][p] = None
        self.m_akt = neu

    def abfrage(self, bereich: str, ids: list) -> dict:
        if self.s_letzt is None:
            return {"bereich": bereich, "start_ms": None, "schritt_ms": 1000, "reihen": {i: [] for i in ids}}
        if bereich in ("30min", "1h"):
            n = 1800 if bereich == "30min" else 3600
            ende = self.s_letzt
            start = ende - n + 1
            reihen = {}
            for i in ids:
                puf = self.s.get(i)
                if puf is None:
                    reihen[i] = [None] * n
                    continue
                reihen[i] = [puf[k % SEK] for k in range(start, ende + 1)]
            return {"bereich": bereich, "start_ms": start * 1000, "schritt_ms": 1000, "reihen": reihen}
        # 48 h: abgeschlossene Minuten plus die laufende
        ende = self.m_akt
        start = ende - MIN + 1
        reihen = {}
        for i in ids:
            puf = self.m.get(i)
            if puf is None:
                reihen[i] = [None] * MIN
                continue
            r = [puf[k % MIN] for k in range(start, ende)]
            s, n = self.summe[i]
            r.append(round(s / n, 3) if n > 0 else None)
            reihen[i] = r
        return {"bereich": bereich, "start_ms": start * 60000, "schritt_ms": 60000, "reihen": reihen}
