"""Laden und Nachschlagen im Datenvertrag (protokoll/erzeugt/protokoll*.json).

Nur Standardbibliothek. Der Vertrag wird nie verändert, nur gelesen.
"""
from __future__ import annotations

import json
from pathlib import Path

WURZEL = Path(__file__).resolve().parent.parent.parent
ERZEUGT = WURZEL / "protokoll" / "erzeugt"
PFAD_ECHT = ERZEUGT / "protokoll.json"
PFAD_DEMO = ERZEUGT / "protokoll_demo.json"

# „Status ≥ wahrscheinlich“: nur diese beiden zählen als verwertbar.
# `geplant` steht in status_stufen zuletzt, zählt aber ausdrücklich NICHT.
VERWERTBAR = ("wahrscheinlich", "belegt")


class Vertrag:
    """Ein geladener Vertrag mit Nachschlage-Tabellen."""

    def __init__(self, daten: dict, pfad: str = ""):
        self.daten = daten
        self.pfad = pfad
        self.art = daten.get("art", "echt")
        self.stand = str(daten.get("stand", ""))
        self.link_version = int(daten.get("link_version", 1))
        self.werte = list(daten["werte"])
        self.wert = {w["id"]: w for w in self.werte}
        self.absichten = list(daten["absichten"])
        self.absicht = {a["art"]: a for a in self.absichten}
        self.stufen = [s["id"] for s in daten["stufen"]]
        self.stufe_label = {s["id"]: s["label"] for s in daten["stufen"]}
        self.regeln = list(daten["regeln"])
        self.regel = {r["id"]: r for r in self.regeln}
        self.fehler = {f["nummer"]: f for f in daten.get("fehler", [])}
        self.seiten = {s["nr"]: s for s in daten.get("seiten", [])}
        self.tasten = {t["code"]: t for t in daten.get("tasten", [])}
        self.vps = list(daten["vps"])
        # Adresse → (VP-Eintrag, Index des Worts). Mehrwortige VPs belegen mehrere Adressen.
        self.vp_an: dict[int, tuple[dict, int]] = {}
        for vp in self.vps:
            for i in range(int(vp.get("wort", 1))):
                self.vp_an[vp["adr"] + i] = (vp, i)

    # ------------------------------------------------------------------ Hilfen
    def stufe_index(self, stufe: str) -> int:
        try:
            return self.stufen.index(str(stufe))
        except ValueError:
            return -1

    def regel_standard(self) -> dict:
        return {r["id"]: r["standard"] for r in self.regeln}

    def status_von(self, wid: str) -> str | None:
        w = self.wert.get(wid)
        return w["status"] if w else None

    def verwertbar(self, wid: str) -> bool:
        return self.status_von(wid) in VERWERTBAR

    def zaehlung(self) -> dict:
        z = {s: 0 for s in self.daten.get("status_stufen", [])}
        for w in self.werte:
            z[w["status"]] = z.get(w["status"], 0) + 1
        return z

    def umrechnung_an(self, adr: int) -> str | None:
        e = self.vp_an.get(adr)
        return e[0]["umrechnung"] if e else None


def laden(pfad) -> Vertrag:
    p = Path(pfad)
    with p.open(encoding="utf-8") as f:
        return Vertrag(json.load(f), str(p))
