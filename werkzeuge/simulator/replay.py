"""Replay eines Mitschnitts (docs/schnittstellen.md §10) statt des Maschinenmodells.

Liest die Datei einmal beim Start komplett ein (nur lesen, nie schreiben) und
spielt die Rahmen in Modellzeit ins Rohabbild von N. Der Dekodierer arbeitet danach genau wie mit
dem Modell, d. h. was der aktive Vertrag nicht kennt, bleibt null.

Zeilenarten:
    15:31:01 [6335 ms] M→D RAHMEN 38 B: 5A A5 … | Schreiben VP 1010: 0000 03FD … [CRC ok]
    15:31:15 [20430 ms] D→M RAHMEN 15 B: 5A A5 … | Daten VP 1000 ×3: 002F 0007 0000 [CRC ok]
    15:31:15 [20450 ms] M→D RAHMEN 8 B: … | Lesen VP 1000 ×3 [CRC ok]
    15:17:14 [700080 ms] lebt: M→D 115200 Bd 108387 B / 5141 Rahmen, D→M 115200 Bd 62121 B / 5141 Rahmen, …
    15:21:28 # Port weg (…)
    ----- MARKE #3: ECO an -----

Entscheidungen:
- Zeit: Datum aus der Kopfzeile, Uhrzeit aus HH:MM:SS, Millisekunden aus dem ESP-Zähler [n ms]
  (neu verankert, wenn der ESP neu startet oder mehr als ~2 s von der Wanduhr abweicht).
- Der Mitschnitt lässt gleiche Wiederholungen weg. Läuft die Leitung (Rahmen in den letzten 10,5 s
  oder steigende Zähler in der letzten „lebt“-Zeile), gelten alle bekannten Werte als frisch empfangen.
  „still“ wird deshalb erst erkannt, wenn eine „lebt“-Zeile keine neuen Rahmen zählt (bis ~10 s später).
- Verbindung: "still" ohne Rahmen, "start" nach dem Aufwachen bis zum ersten Normaltakt
  (VP 1010-Block oder ≥ 20 Rahmen M→D in 10 s), sonst "ok".
- Zeilen ohne „[CRC ok]“ (auch die abgeschnittene letzte Zeile eines wachsenden Logs) werden übersprungen.
- Der Replay beginnt 2 s vor dem ersten Rahmen; Ereignisse davor werden beim ersten Schritt nachgeholt.
"""
from __future__ import annotations

import os
import re
from datetime import datetime, timedelta

RE_ZEIT = re.compile(r"^(\d\d):(\d\d):(\d\d)\s+\[(\d+) ms\]\s+(.*)$")
RE_ZEIT_KURZ = re.compile(r"^(\d\d):(\d\d):(\d\d)\s+(.*)$")
RE_KOPF = re.compile(r"Start\s+(\d{4}-\d\d-\d\d)\s+(\d\d:\d\d:\d\d)")
RE_DATEI = re.compile(r"(\d{4}-\d\d-\d\d)_(\d\d)(\d\d)(\d\d)")
RE_SCHREIBEN = re.compile(r"(M→D|D→M)\s+RAHMEN.*\|\s*(Schreiben|Daten) VP ([0-9A-Fa-f]{4})(?:\s*×\d+)?:\s*(.*)$")
RE_RAHMEN = re.compile(r"(M→D|D→M)\s+RAHMEN")
RE_LEBT = re.compile(r"lebt: M→D .*?/\s*(\d+) Rahmen, D→M .*?/\s*(\d+) Rahmen")
RE_MARKE = re.compile(r"^-{3,}\s*MARKE\s*#?(\d+)?:?\s*(.*?)\s*-{3,}\s*$")
HEX4 = re.compile(r"^[0-9A-Fa-f]{4}$")

TAKT_ADR = 0x1010          # Normaltakt der Maschine (VP 1010–101E)
TASTEN_ADR = 0x1000        # D→M: Tastencode, aktuelle Seite
STILL_NACH_MS = 10500     # gleiche Rahmen fehlen im Log: Stille erst, wenn auch die nächste „lebt“-Zeile nichts zählt
LEBT_GUELTIG_MS = 11000    # „lebt“ kommt alle 10 s
NORMALTAKT_RAHMEN = 20     # so viele M→D-Rahmen je „lebt“-Abstand heißen: Maschine läuft im Takt


def worte_lesen(text: str) -> list:
    """Wörter hinter „Schreiben VP xxxx:“ bis zum ersten Token, das kein 4-stelliges Hex ist."""
    out = []
    for t in text.split():
        if not HEX4.match(t):
            break
        out.append(int(t, 16))
    return out


class Replay:
    def __init__(self, pfad: str, faktor: float = 1.0):
        self.pfad = pfad
        self.faktor = faktor
        self.ereignisse = []      # (ms, art, daten)
        self.zeilen = 0
        self.uebersprungen = 0
        self._einlesen()
        rahmen_ms = [e[0] for e in self.ereignisse if e[1] in ("wert", "rahmen")]
        if rahmen_ms:
            self.start_ms = min(rahmen_ms) - 2000
        elif self.ereignisse:
            self.start_ms = self.ereignisse[0][0]
        else:
            self.start_ms = self._basis_ms
        self.ende_ms = self.ereignisse[-1][0] if self.ereignisse else self.start_ms
        self.i = 0
        self.letzter_rahmen_ms = None
        self.aktiv_bis_ms = None
        self.normaltakt = False
        self.lebt_alt = None
        self.rahmen_m_d = 0
        self.rahmen_d_m = 0
        self.rate_m_d = 0.0
        self.marken = 0

    # ------------------------------------------------------------ Einlesen
    def _einlesen(self) -> None:
        with open(self.pfad, "r", encoding="utf-8", errors="replace") as f:
            zeilen = f.read().splitlines()
        self.zeilen = len(zeilen)
        datum = None
        for z in zeilen[:5]:
            m = RE_KOPF.search(z)
            if m:
                datum = datetime.strptime(m.group(1), "%Y-%m-%d")
                break
        if datum is None:
            m = RE_DATEI.search(os.path.basename(self.pfad))
            datum = datetime.strptime(m.group(1), "%Y-%m-%d") if m else datetime.now().replace(hour=0, minute=0, second=0, microsecond=0)
        self._basis_ms = int(datum.timestamp() * 1000)
        tag = datum
        letzte_sek = None
        anker = None          # (wand_ms, esp_ms)
        letzt_ms = self._basis_ms
        for z in zeilen:
            z = z.rstrip()
            if not z:
                continue
            mk = RE_MARKE.match(z)
            if mk:
                text = mk.group(2) or "Marke"
                nr = mk.group(1)
                self.ereignisse.append((letzt_ms, "marke", f"#{nr}: {text}" if nr else text))
                continue
            m = RE_ZEIT.match(z)
            esp = None
            if m:
                hh, mm, ss, esp, rest = int(m.group(1)), int(m.group(2)), int(m.group(3)), int(m.group(4)), m.group(5)
            else:
                m = RE_ZEIT_KURZ.match(z)
                if not m:
                    continue
                hh, mm, ss, rest = int(m.group(1)), int(m.group(2)), int(m.group(3)), m.group(4)
            sek = hh * 3600 + mm * 60 + ss
            if letzte_sek is not None and sek < letzte_sek - 12 * 3600:
                tag += timedelta(days=1)       # Mitternacht
            letzte_sek = sek
            wand = int((tag + timedelta(seconds=sek)).timestamp() * 1000)
            if esp is not None:
                if anker is None or esp < anker[1]:
                    anker = (wand, esp)
                ms = anker[0] + (esp - anker[1])
                if not (wand - 1500 <= ms <= wand + 2500):
                    anker = (wand, esp)
                    ms = wand
            else:
                ms = wand
            letzt_ms = ms
            if rest.startswith("lebt:"):
                ml = RE_LEBT.search(rest)
                if ml:
                    self.ereignisse.append((ms, "lebt", (int(ml.group(1)), int(ml.group(2)))))
                continue
            if rest.startswith("#"):
                if "Port weg" in rest:
                    self.ereignisse.append((ms, "weg", None))
                continue
            if not RE_RAHMEN.search(rest):
                continue
            if "[CRC ok]" not in rest:
                self.uebersprungen += 1
                continue
            ms_ = RE_SCHREIBEN.search(rest)
            if ms_:
                worte = worte_lesen(ms_.group(4))
                if worte:
                    self.ereignisse.append((ms, "wert", (ms_.group(1), int(ms_.group(3), 16), worte)))
                    continue
            self.ereignisse.append((ms, "rahmen", "M→D" if "M→D" in rest else "D→M"))
        self.ereignisse.sort(key=lambda e: e[0])

    # ------------------------------------------------------------ Abspielen
    def vorruecken(self, ms: int, roh, marke_fn=None) -> str:
        """Alle Ereignisse bis ms ins Rohabbild; liefert die Verbindung "ok" | "start" | "still"."""
        ev = self.ereignisse
        while self.i < len(ev) and ev[self.i][0] <= ms:
            t, art, d = ev[self.i]
            self.i += 1
            if art == "wert":
                richtung, adr, worte = d
                roh.schreiben(adr, worte, t)
                roh.rahmen_gesehen(t)
                self.letzter_rahmen_ms = t
                if richtung == "D→M" and adr == TASTEN_ADR and worte and worte[0] != 0:
                    roh.letzte_taste = {"code": worte[0], "seite": worte[1] if len(worte) > 1 else None, "ms": t}
                if richtung == "M→D" and adr <= TAKT_ADR < adr + len(worte):
                    self.normaltakt = True
            elif art == "rahmen":
                roh.rahmen_gesehen(t)
                self.letzter_rahmen_ms = t
            elif art == "lebt":
                md, dm = d
                if self.lebt_alt is not None:
                    dmd = md - self.lebt_alt[0] if md >= self.lebt_alt[0] else md
                    ddm = dm - self.lebt_alt[1] if dm >= self.lebt_alt[1] else dm
                    self.rahmen_m_d += max(0, dmd)
                    self.rahmen_d_m += max(0, ddm)
                    self.rate_m_d = max(0, dmd) / 10.0
                    if dmd > 0 or ddm > 0:
                        self.aktiv_bis_ms = t + LEBT_GUELTIG_MS
                        roh.letzter_rahmen_ms = t
                        if dmd >= NORMALTAKT_RAHMEN:
                            self.normaltakt = True
                    else:
                        self.aktiv_bis_ms = t - 1
                        self.letzter_rahmen_ms = None
                self.lebt_alt = (md, dm)
            elif art == "weg":
                # Zähler nicht vergessen: startet der ESP neu, fallen sie und werden oben als Neustart erkannt.
                self.aktiv_bis_ms = t - 1
                self.letzter_rahmen_ms = None
                self.rate_m_d = 0.0
            elif art == "marke":
                self.marken += 1
                if marke_fn is not None:
                    marke_fn(t, d)
                else:
                    roh.marke(t, d)
        lebendig = ((self.letzter_rahmen_ms is not None and ms - self.letzter_rahmen_ms <= STILL_NACH_MS)
                    or (self.aktiv_bis_ms is not None and ms <= self.aktiv_bis_ms))
        if not lebendig:
            self.normaltakt = False
            self.rate_m_d = 0.0
            return "still"
        # Der Mitschnitt lässt gleiche Wiederholungen weg: bei laufender Leitung gilt jeder bekannte Wert als frisch.
        for a in roh.wort:
            roh.empfangen[a] = ms
        roh.letzter_rahmen_ms = max(roh.letzter_rahmen_ms or 0, ms)
        return "ok" if self.normaltakt else "start"

    def info(self) -> dict:
        n = len(self.ereignisse)
        return {
            "datei": os.path.basename(self.pfad),
            "zeilen": self.zeilen,
            "ereignisse": n,
            "position": self.i,
            "anteil": round(self.i / n, 4) if n else 1.0,
            "start_ms": self.start_ms,
            "ende_ms": self.ende_ms,
            "ende": self.i >= n,
            "marken": self.marken,
            "uebersprungen": self.uebersprungen,
        }
