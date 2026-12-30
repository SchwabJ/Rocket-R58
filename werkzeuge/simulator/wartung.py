"""Wartungs-Erinnerungen (Regel `wartung`, docs/schnittstellen.md §11). Referenzlogik für N.

Greift nicht in die Maschine ein. Je Eintrag aus dem Vertrag (Abschnitt `wartung`):
  grundlage bezuege  Stand = bezug.gesamt − gesamt beim letzten Mal; fällig ab Regelwert (0 = aus)
  grundlage monate   Stand = Tage seit dem letzten Mal; fällig ab Datum des letzten Mals + n Kalendermonate
                     (Ortsdatum von N; der 31. wird im kürzeren Monat zum Monatsletzten)

Gespeichert (Einstellungen, auf N im NVS) wird je Art nur {"ms": Zeitpunkt, "gesamt": bezug.gesamt damals}.
Der erste Start setzt den Anker („seit Inbetriebnahme“). Läuft bezug.gesamt zurück (Zähler verloren),
wird der Anker auf den neuen Stand gesetzt, statt negativ zu zählen.
"""
from __future__ import annotations

import calendar
from datetime import date, datetime


def ortsdatum(ms: int) -> date:
    return datetime.fromtimestamp(ms / 1000.0).date()


def wirksamer_abstand(monate: int, haerte) -> int:
    """Wirksamer Abstand in Monaten: hartes Wasser verkürzt ihn. 0 bis 8 °dH unverändert, 9 bis 14 drei Viertel,
    15 bis 21 die Hälfte, ab 22 ein Drittel; kaufmännisch auf ganze Monate, mindestens 1. 0 (Erinnerung aus) bleibt 0."""
    if monate <= 0 or haerte is None or haerte <= 8:
        return monate
    n = (monate * 3 + 2) // 4 if haerte <= 14 else (monate + 1) // 2 if haerte <= 21 else (2 * monate + 3) // 6
    return max(1, n)


def monate_addieren(d: date, n: int) -> date:
    m = d.month - 1 + int(n)
    jahr, monat = d.year + m // 12, m % 12 + 1
    return date(jahr, monat, min(d.day, calendar.monthrange(jahr, monat)[1]))


class Wartung:
    def __init__(self, eintraege: list):
        self.defs = list(eintraege or [])
        self.stand: dict = {}          # art → {"ms": int, "gesamt": int | None}
        self.geaendert = False         # True: Stand muss gespeichert werden
        self.letzte: list = []         # Ergebnis des letzten Schritts je Eintrag

    # ------------------------------------------------------------ Speicher
    def laden(self, d) -> None:
        if not isinstance(d, dict):
            return
        for e in self.defs:
            s = d.get(e["art"])
            if isinstance(s, dict) and isinstance(s.get("ms"), int):
                g = s.get("gesamt")
                self.stand[e["art"]] = {"ms": s["ms"], "gesamt": g if isinstance(g, int) else None}

    def daten(self) -> dict:
        return {k: dict(v) for k, v in self.stand.items()}

    # ------------------------------------------------------------ Bedienung
    def erledigt(self, art: str, ms: int, gesamt) -> None:
        """Absicht wartung_erledigt: Stand zurücksetzen."""
        self.stand[art] = {"ms": int(ms), "gesamt": gesamt if isinstance(gesamt, int) else None}
        self.geaendert = True

    # ------------------------------------------------------------ Schritt
    def schritt(self, ms: int, regeln: dict, gesamt, verwertbar) -> dict:
        """Werte je Wert-ID. gesamt = bezug.gesamt (int oder None), verwertbar(wert_id) → bool (Status
        aus dem Vertrag). wartung.faellig zählt nur Einträge, deren Grundlage verwertbar ist."""
        heute = ortsdatum(ms)
        h = regeln.get("wartung.haerte_dh")
        haerte = None if h is None else int(h)   # 0 = nicht gesetzt: verkürzt nichts
        aus, liste, faellig_gesamt = {}, [], False
        for e in self.defs:
            art = e["art"]
            r = regeln.get(e["regel"])
            n = None if r is None else int(r)   # None = nicht gesetzt: fällig unbekannt, „seit“ zählt weiter
            if art == "entkalken" and n:
                n = wirksamer_abstand(n, haerte)   # die eingestellten Monate selbst bleiben, wie sie stehen
            s = self.stand.get(art)
            if s is None:
                s = self.stand[art] = {"ms": int(ms), "gesamt": gesamt if isinstance(gesamt, int) else None}
                self.geaendert = True
            seit = faellig = ab = None
            if e["grundlage"] == "bezuege":
                if isinstance(gesamt, int):
                    if s.get("gesamt") is None or gesamt < s["gesamt"]:
                        s["gesamt"] = gesamt          # erster Wert bzw. Zähler lief zurück: neu ankern
                        self.geaendert = True
                    seit = gesamt - s["gesamt"]
                    faellig = None if n is None else (n > 0 and seit >= n)
            else:
                letzte = ortsdatum(s["ms"])
                seit = max(0, (heute - letzte).days)   # Vorlauf/Replay kann vor dem Anker liegen
                if n is None:
                    faellig = None
                elif n > 0:
                    ab = monate_addieren(letzte, n)
                    faellig = heute >= ab
                else:
                    faellig = False
            aus[e["seit"]] = seit
            aus[e["faellig"]] = faellig
            nutzbar = verwertbar(e["seit"])
            if nutzbar and faellig:
                faellig_gesamt = True
            liste.append({"art": art, "label": e["label"], "grundlage": e["grundlage"], "regel": e["regel"],
                          "intervall": n, "seit": seit, "faellig": faellig, "faellig_ab": ab.isoformat() if ab else None,
                          "letzte_ms": s["ms"], "verwertbar": nutzbar, "text": e.get("text")})
        aus["wartung.faellig"] = faellig_gesamt
        self.letzte = liste
        return aus

    def meldung(self) -> str | None:
        """Text der Meldung (Stufe hinweis) oder None, wenn nichts fällig ist."""
        teile = []
        for x in self.letzte:
            if not (x["verwertbar"] and x["faellig"]):
                continue
            if x["grundlage"] == "bezuege":
                teile.append(f"{x['label']} ({x['seit']} Bezüge)")
            else:
                teile.append(f"{x['label']} (seit {x['seit']} Tagen)")
        return ("Wartung fällig: " + ", ".join(teile)) if teile else None
