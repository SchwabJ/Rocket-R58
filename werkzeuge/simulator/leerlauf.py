"""Standby in Stufen (Regel `leerlauf`, docs/schnittstellen.md §11). Referenzlogik für N.

Kennt weder HTTP noch Modell. Je Schritt entscheidet sie, was die Maschine sein SOLL, und gibt dafür
Aufträge (art, wert, quelle, anlass) zurück. N schickt jeden Auftrag als Absicht durch §7; was der
Vertrag für die Quelle `system` bzw. `zeitplan` nicht erlaubt, lehnt §7 ab. Ein gibt es hier nie.

Stufen: bereit (normale Sollwerte) → nach `leerlauf.absenken_nach_min` „abgesenkt“ (Sollwerte aus
`leerlauf.abgesenkt_*_c`, nie über dem normalen Soll) → nach `leerlauf.standby_nach_min` Standby.
Leerlauf zählt ab dem Ende der Heizphase (durchgewärmt, spätestens HEIZEN_MAX_MS nach der Ein-Flanke) bzw. der letzten
lokalen Bedienung (Bezug, Taste, Display). Kühlt sie danach kurz ab, zählt er weiter.

Zeitfenster der Pläne (fenster): bereit → nichts absenken, kein Leerlauf-Standby; abgesenkt → abgesenkt
halten (nach lokaler Bedienung erst wieder nach absenken_nach_min), kein Leerlauf-Standby;
None oder aus → Leerlauf wie oben.

Nie optimistisch: „abgesenkt“ heißt, die BEOBACHTETEN Sollwerte liegen unter den gemerkten normalen.
Die normalen Sollwerte werden gespeichert (geaendert = True), BEVOR der Auftrag zum Absenken rausgeht,
damit ein Neustart von N die Maschine nicht abgesenkt zurücklässt. Wiederhergestellt wird bei jeder
lokalen Bedienung und bei der Ein-Flanke (Maschine wacht abgesenkt auf).
Jeder Schritt (absenken, wiederherstellen, standby) wird je Leerlauf-Abschnitt höchstens einmal
versucht. Eine lokale Bedienung oder die Ein-Flanke beginnt einen neuen Abschnitt.
"""
from __future__ import annotations

LAUFEND = ("aufheizen", "bereit", "bezug")
HEIZEN_MAX_MS = 45 * 60000   # wird sie nie „durchgewärmt“ (Fühler, Software von Rocket), zählt der Leerlauf ab hier trotzdem


class Leerlauf:
    def __init__(self):
        # gespeichert (Einstellungen bzw. NVS)
        self.normal: dict | None = None      # {"kaffee": int|None, "dampf": int|None} vor dem Absenken
        # flüchtig
        self.lief = False
        self.ein_ms: int | None = None
        self.lokal_ms: int | None = None
        self.warm_ms: int | None = None      # Heizphase dieses Einschaltens vorbei
        self.versucht: set = set()
        self.grenzen: dict = {}              # je Absicht (von, bis), was die Maschine gerade annimmt
        self.phase = "inaktiv"
        self.rest_s: int | None = None
        self.ziel: str | None = None
        self.geaendert = False

    # ------------------------------------------------------------ Speicher
    def laden(self, d) -> None:
        if isinstance(d, dict) and isinstance(d.get("normal"), dict):
            n = d["normal"]
            self.normal = {"kaffee": n.get("kaffee"), "dampf": n.get("dampf")}

    def daten(self) -> dict:
        return {"normal": dict(self.normal) if self.normal else None}

    def neustart(self) -> None:
        """Neustart von N: flüchtiger Zustand weg, die gemerkten Sollwerte bleiben."""
        self.lief, self.ein_ms, self.lokal_ms, self.warm_ms, self.versucht = False, None, None, None, set()
        self.phase, self.rest_s, self.ziel = "inaktiv", None, None

    # ------------------------------------------------------------ Hilfen
    def gesenkt(self, soll_k, soll_d) -> bool:
        """Beobachtete Sollwerte unter den gemerkten normalen?"""
        n = self.normal
        if not n:
            return False
        return any(ist is not None and norm is not None and ist < norm
                   for ist, norm in ((soll_k, self._klemme("soll_kaffee", n.get("kaffee"))), (soll_d, self._klemme("soll_dampf", n.get("dampf")))))

    def _klemme(self, art, c):
        """Auf das, was die Maschine annimmt (ll_klemme): Ein abgesenktes Soll unter ihrer Grenze wird die Grenze."""
        b = self.grenzen.get(art)
        return c if c is None or not b else min(max(c, b[0]), b[1])

    # ------------------------------------------------------------ Schritt
    def schritt(self, ms: int, zustand, soll_k, soll_d, lokal: bool, fenster, regeln: dict,
                frei: bool, grenzen: dict | None = None, durch: bool = True) -> list:
        """zustand = maschine.zustand; soll_k/soll_d = beobachtete Sollwerte (None, wenn unbekannt);
        lokal = lokale Bedienung seit dem letzten Schritt; fenster = Modus des Plan-Fensters jetzt
        (None, "bereit", "abgesenkt", "aus"); frei = Automatik grundsätzlich verfügbar (Quellen,
        Weg, Boot-Schutz); durch = bereitschaft.phase ist „bereit“. Rückgabe: Aufträge [(art, wert, quelle, anlass), …]."""
        self.grenzen = grenzen or {}
        laeuft = zustand in LAUFEND
        if laeuft and not self.lief:
            self.ein_ms = ms                 # Ein-Flanke: neuer Abschnitt
            self.warm_ms = None
            self.versucht = set()
        self.lief = laeuft
        if laeuft and self.warm_ms is None and (durch or ms - self.ein_ms >= HEIZEN_MAX_MS):
            self.warm_ms = ms
        if lokal:
            self.lokal_ms = ms
            self.versucht = set()
        # 0 = aus (Standard). Absenken wirkt nur, wenn Standby aus ist oder später kommt.
        ab = int(regeln.get("leerlauf.absenken_nach_min", 0) or 0) * 60000
        sb = int(regeln.get("leerlauf.standby_nach_min", 0) or 0) * 60000
        if sb and ab >= sb:
            ab = 0
        if not ab and fenster != "abgesenkt" and self.normal is not None:
            # Absenken aus: gemerkte „normale“ Sollwerte vergessen (auch die aus einem gescheiterten Versuch), sonst
            # schickt der Zweig „wiederherstellen“ bei der nächsten lokalen Bedienung von selbst Tasten
            self.normal = None
            self.geaendert = True
        gesenkt = self.gesenkt(soll_k, soll_d)
        self.ziel, self.rest_s = None, None
        if not frei or not laeuft:
            self.phase = "inaktiv"
            return []
        basis = max(self.ein_ms or ms, self.lokal_ms or 0)
        ruhe = 0 if self.warm_ms is None else ms - max(basis, self.warm_ms)
        if fenster == "bereit":
            ziel, rest = "bereit", None
        elif fenster == "abgesenkt":
            kuerzlich = (self.lokal_ms is not None and self.lokal_ms >= (self.ein_ms or 0)
                         and (ab == 0 or ms - self.lokal_ms < ab))
            ziel = "bereit" if kuerzlich else "abgesenkt"
            rest = (ab - (ms - self.lokal_ms)) if (kuerzlich and ab) else None
        elif sb and ruhe >= sb:
            ziel, rest = "standby", 0
        elif ab and ruhe >= ab:
            ziel, rest = "abgesenkt", (sb - ruhe) if sb else None
        else:
            ziel, rest = "bereit", ((ab or sb) - ruhe) if (ab or sb) else None
        self.ziel = ziel
        self.rest_s = None if rest is None else max(0, int(round(rest / 1000.0)))

        auftraege = []
        if ziel == "standby" and "standby" not in self.versucht:
            self.versucht.add("standby")
            auftraege.append(("standby", None, "system", "Leerlauf %d min" % (sb // 60000)))
        elif ziel == "abgesenkt" and not gesenkt and "absenken" not in self.versucht and soll_k is not None:
            self.versucht.add("absenken")
            if self.normal is None:
                self.normal = {"kaffee": soll_k, "dampf": soll_d}
                self.geaendert = True        # erst speichern, dann senden
            quelle = "zeitplan" if fenster == "abgesenkt" else "system"
            anlass = "Zeitfenster abgesenkt" if fenster == "abgesenkt" else "Leerlauf %d min" % (ab // 60000)
            for art, ist, norm, regel in (("soll_kaffee", soll_k, self.normal.get("kaffee"), "leerlauf.abgesenkt_kaffee_c"),
                                          ("soll_dampf", soll_d, self.normal.get("dampf"), "leerlauf.abgesenkt_dampf_c")):
                if ist is None or norm is None or regel not in regeln:
                    continue
                ziel_c = int(self._klemme(art, min(int(norm), int(regeln[regel]))))
                if ziel_c < ist:
                    auftraege.append((art, ziel_c, quelle, anlass))
        elif ziel == "bereit" and gesenkt and "wiederherstellen" not in self.versucht:
            self.versucht.add("wiederherstellen")
            anlass = "lokale Bedienung" if (self.lokal_ms is not None and self.lokal_ms >= basis) else "Ein bzw. Zeitfenster"
            for art, ist, norm in (("soll_kaffee", soll_k, self.normal.get("kaffee")),
                                   ("soll_dampf", soll_d, self.normal.get("dampf"))):
                norm = self._klemme(art, norm)
                if ist is not None and norm is not None and ist < norm:
                    auftraege.append((art, int(norm), "system", anlass))
        elif ziel == "bereit" and not gesenkt and self.normal is not None:
            self.normal = None               # wiederhergestellt (beobachtet) oder nie abgesenkt
            self.geaendert = True

        self.phase = "abgesenkt" if gesenkt else "bereit"
        return auftraege
