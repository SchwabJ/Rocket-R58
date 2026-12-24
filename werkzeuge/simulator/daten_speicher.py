"""Daten über Neustarts: Bezüge, Aufheizungen, Tageswerte und Verlauf (Minuten), wie n_speicher.c.

Auf dem Gerät liegt das in einem Flash-Bereich ohne Partition, im Simulator in einer JSON-Datei (Format,
Prüfsumme CRC32). Gesichert wird je Art nur zu ihrem Anlass, die Datei hält je Art den zuletzt gesicherten Stand:
  bezuege:       beim Ende, bei Umdeutung (Reinigung) und wenn die Erholung gemessen ist
  aufheizungen:  beim Ende
  tage (mit nr, gesamt): nach jedem Ereignis, alle 5 min wenn geändert, beim Tageswechsel
  verlauf:       alle 10 min die abgeschlossenen Minuten
  alles Offene vor admin/neustart (und auf dem Gerät vor einem Update und einem Uhrsprung)
Der Sekundenverlauf (1 h) beginnt nach jedem Start leer. Die Neustart-Lücke bleibt im Minutenverlauf leer.
Kaputte Datei, fremdes Format oder falsche Prüfsumme: leer beginnen (Journal), nie abbrechen. Ohne Pfad: nichts.
"""
from __future__ import annotations

import json
import zlib
from collections import deque
from pathlib import Path

import n_logik
import verlauf as verlauf_mod

FORMAT = 1
VERLAUF_VERSION = 2   # 2: mit kessel.*.am_soll; ältere Verläufe werden verworfen wie im Kern (n_speicher.c)
TAGE_MS = 300000
VERLAUF_MS = 600000
ARTEN = ("bezuege", "aufheizungen", "tage", "verlauf", "rezepte")   # rezepte: Rezepte und Logbuch (rezepte.py)


def pruefsumme(inhalt: dict) -> int:
    return zlib.crc32(json.dumps(inhalt, sort_keys=True, ensure_ascii=False).encode("utf-8"))


class DatenSpeicher:
    def __init__(self, pfad: Path | None):
        self.pfad = Path(pfad) if pfad else None
        self.stand: dict = {}                 # Art → zuletzt gesicherter Inhalt
        self.geladen = False
        self.tage_ms: int | None = None
        self.verlauf_ms: int | None = None
        self.verlauf_bis: int | None = None   # Minuten davor sind gesichert
        self.tage_text: str | None = None
        self.minute: int | None = None
        self.datum: str | None = None
        self.letzt = {a: None for a in ARTEN}
        self.saetze = {a: 0 for a in ARTEN}

    # ------------------------------------------------------------ Laden
    def laden(self, n) -> None:
        if not self.pfad:
            return
        self.geladen = True
        lg, vl = n.logik, n.verlauf
        unlesbar = False
        rz = None
        if self.pfad.exists():
            try:
                d = json.loads(self.pfad.read_text(encoding="utf-8"))
                if not isinstance(d, dict) or d.get("format") != FORMAT:
                    raise ValueError(f"Format {d.get('format') if isinstance(d, dict) else '?'} unbekannt")
                inhalt = d.get("inhalt")
                if not isinstance(inhalt, dict) or d.get("pruefsumme") != pruefsumme(inhalt):
                    raise ValueError("Prüfsumme falsch")
                bezuege = [dict(b) for b in inhalt.get("bezuege", [])]
                for b in bezuege:
                    if "unter_soll" not in b:
                        # vor dem 10.12.2026 gesichert: ob die Temperatur beim Bezug sichtbar war, ist nicht bekannt
                        b["unter_soll"] = False
                        b["erholung_s"] = None
                aufheizungen = [dict(a) for a in inhalt.get("aufheizungen", [])]
                tage = inhalt.get("tage") or {}
                tage_dict = {str(k): dict(v) for k, v in (tage.get("tage") or {}).items()}
                vd = inhalt.get("verlauf") or {}
                if vd.get("version") != VERLAUF_VERSION:
                    vd = {}
                bis = vd.get("bis")
                reihen = {i: list(w) for i, w in (vd.get("reihen") or {}).items() if i in vl.m}
                if bis is not None and not isinstance(bis, int):
                    raise ValueError("Verlauf ohne Minute")
                rz = inhalt.get("rezepte")
            except (OSError, ValueError, TypeError, AttributeError) as e:
                n._journal("system", f"Gespeicherte Daten unlesbar ({e}), neu begonnen")
                bezuege, aufheizungen, tage, tage_dict, bis, reihen, rz = [], [], {}, {}, None, {}, None
                unlesbar = True
            self.stand = {}
            if bezuege:
                lg.bezuege = deque(bezuege, maxlen=lg.bezuege.maxlen)
                lg.nr = max(lg.nr, max(int(b["nr"]) for b in bezuege))
                lg.bew_regeln = ()   # nach den aktuellen Regeln bewerten
                self.stand["bezuege"] = bezuege
            if aufheizungen:
                lg.aufheizungen = deque(aufheizungen, maxlen=lg.aufheizungen.maxlen)
                self.stand["aufheizungen"] = aufheizungen
            if tage:
                lg.tage = tage_dict
                lg.nr = max(lg.nr, int(tage.get("nr") or 0))
                lg.gesamt = int(tage.get("gesamt") or 0)
                self.stand["tage"] = tage
            hat_verlauf = bis is not None and bool(reihen)
            if hat_verlauf:
                von = bis - (verlauf_mod.MIN - 1)
                for i, werte in reihen.items():
                    for k, w in enumerate(werte[:bis - von]):
                        vl.m[i][(von + k) % verlauf_mod.MIN] = w
                if vl.m_akt is None:
                    vl.m_akt = bis           # Lücke bis jetzt füllt eintragen() mit None
                self.verlauf_bis = bis
                self.stand["verlauf"] = {"version": VERLAUF_VERSION, "bis": bis, "reihen": reihen}
            if isinstance(rz, dict):
                n.rezepte.laden(rz)
                self.stand["rezepte"] = n.rezepte.stand()
            if bezuege or aufheizungen or lg.tage or hat_verlauf:
                n._journal("system", f"Gespeicherte Daten geladen (Bezüge {len(lg.bezuege)}, Aufheizungen "
                                     f"{len(lg.aufheizungen)}, Tage {len(lg.tage)}, Verlauf {'ja' if hat_verlauf else 'nein'})")
        lg.geaendert.clear()
        lg.bew_neu = True                    # Bewertung und Gramm nach dem Geladenen
        self.tage_text = self._tage_text(lg)
        lg.tage_nachrechnen(n.ms)            # danach: das Ergebnis gilt als ungesichert und wird geschrieben
        self.tage_ms = self.verlauf_ms = n.ms
        self.minute = n.ms // 60000
        self.datum = n_logik.datum(n.ms)
        if unlesbar:
            self._schreiben([], n.ms)        # leer neu beginnen (auf dem Gerät: kaputte Sätze werden übersprungen)

    # ------------------------------------------------------------ Sichern
    @staticmethod
    def _tage_inhalt(lg) -> dict:
        return {"nr": lg.nr, "gesamt": lg.gesamt, "tage": lg.tage}

    def _tage_text(self, lg) -> str:
        return json.dumps(self._tage_inhalt(lg), sort_keys=True)

    def _schreiben(self, arten: list, ms: int) -> None:
        inhalt = json.loads(json.dumps(self.stand))
        d = {"format": FORMAT, "pruefsumme": pruefsumme(inhalt), "inhalt": inhalt}
        self.pfad.parent.mkdir(parents=True, exist_ok=True)
        tmp = Path(str(self.pfad) + ".tmp")
        tmp.write_text(json.dumps(d, ensure_ascii=False), encoding="utf-8")
        tmp.replace(self.pfad)
        for a in arten:
            self.letzt[a] = ms
            self.saetze[a] += 1

    def _ereignisse(self, n, arten: list) -> None:
        lg = n.logik
        if "bezuege" in lg.geaendert:
            self.stand["bezuege"] = [dict(b) for b in lg.bezuege]
            arten.append("bezuege")
        if "aufheizungen" in lg.geaendert:
            self.stand["aufheizungen"] = [dict(a) for a in lg.aufheizungen]
            arten.append("aufheizungen")

    def _tage(self, n, arten: list) -> None:
        t = self._tage_text(n.logik)
        if t != self.tage_text:
            self.stand["tage"] = json.loads(t)
            self.tage_text = t
            arten.append("tage")

    def _verlauf(self, n, arten: list) -> None:
        vl = n.verlauf
        if vl.m_akt is None:
            return
        bis = vl.m_akt
        von = bis - (verlauf_mod.MIN - 1)
        reihen = {}
        for i in vl.ids:
            werte = [vl.m[i][k % verlauf_mod.MIN] for k in range(von, bis)]
            if any(w is not None for w in werte):
                reihen[i] = werte
        neu = self.verlauf_bis is None or bis > self.verlauf_bis
        self.verlauf_bis = bis
        if reihen and neu:
            self.stand["verlauf"] = {"version": VERLAUF_VERSION, "bis": bis, "reihen": reihen}
            arten.append("verlauf")

    def schritt(self, n) -> None:
        """Je Takt nach dem Verlauf (wie nsp_schritt)."""
        if not self.geladen:
            n.logik.geaendert.clear()
            return
        lg, ms = n.logik, n.ms
        arten: list = []
        tage = bool(lg.geaendert)
        self._ereignisse(n, arten)
        lg.geaendert.clear()
        minute = ms // 60000
        if minute != self.minute:
            self.minute = minute
            d = n_logik.datum(ms)
            if d != self.datum:
                tage = True
                self.datum = d
        if tage or ms - self.tage_ms >= TAGE_MS:
            self._tage(n, arten)
            self.tage_ms = ms
        if ms - self.verlauf_ms >= VERLAUF_MS:
            self._verlauf(n, arten)
            self.verlauf_ms = ms
        if arten:
            self._schreiben(arten, ms)

    def sichern(self, n) -> None:
        """Alles Offene jetzt (wie nsp_sichern)."""
        if not self.geladen:
            return
        arten: list = []
        self._ereignisse(n, arten)
        n.logik.geaendert.clear()
        self._tage(n, arten)
        self._verlauf(n, arten)
        self.tage_ms = self.verlauf_ms = n.ms
        if arten:
            self._schreiben(arten, n.ms)

    def rezepte_sichern(self, stand: dict, ms: int) -> None:
        """Rezepte und Logbuch nach jeder Änderung (im Kern sofort in ihre Bank)."""
        if not self.pfad:
            return
        self.stand["rezepte"] = stand
        self._schreiben(["rezepte"], ms)

    def info(self) -> dict:
        return {"aktiv": self.pfad is not None, "geladen": self.geladen, "datei": str(self.pfad) if self.pfad else None,
                "verlauf_gesichert_bis_ms": self.verlauf_bis * 60000 if self.verlauf_bis is not None else None,
                "bereiche": {a: {"saetze": self.saetze[a], "letzte_ms": self.letzt[a]} for a in ARTEN}}
