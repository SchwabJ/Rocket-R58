"""Referenzlogik von N für abgeleitete Werte (docs/schnittstellen.md §6).

Dieses Modul ist die Vorlage für die spätere C++-Firmware von N. Es kennt weder
HTTP noch das Maschinenmodell. Eingänge je Schritt:
  ms         Zeit von N (Unix-ms)
  eingang    dekodierte Messwerte je Wert-ID; None, wenn unbekannt oder Status < wahrscheinlich
  roh        Rohwörter je VP-Adresse (für die Uhr, Regel uhr_aus_1019_101d)
  verbindung "ok" | "still" | "start"
  regeln     aktuelle Regelwerte (id → wert)
Ausgang: Werte je Wert-ID (nur abgeleitete) und Ereignisse in self.ereignisse.

Zeit: Ortszeit von N = datetime.fromtimestamp(ms / 1000) (Zeitzone des Rechners).
"""
from __future__ import annotations

import math
from collections import deque
from datetime import datetime

AUS_ZUSTAENDE = ("aus", "start", "standby", "eco")
NICHT_LAUFEND = ("aus", "start", "standby")

# Nennleistung der Heizungen für Schätzungen ohne Messsteckdose.
# FIKTIV, laut Typenschild noch zu prüfen (Messung MP-04).
NENN_KAFFEE_W = 1200.0
NENN_DAMPF_W = 1400.0
WARMSTART_AB_C = 50.0          # über 50 °C beim Einschalten = vorgewärmt
AUFHEIZ_BASIS_C = 20.0          # Ausgangstemperatur für den Temperaturanteil der Restzeit (n_intern.h)
RAUM_C = 21.0
ERHOLT_UNTER_SOLL_K = 1.0       # bezug.letzter.erholung_s: Kaffeekessel wieder mindestens Soll − 1 K
ERHOLUNG_MAX_MS = 1800000       # danach gilt die Erholung als nicht gemessen (null)
SCHNITT_BEZUEGE = 20            # bezug.schnitt_s
LETZTE_BEZUEGE = 5              # bezug.letzte


def lokal(ms: int) -> datetime:
    return datetime.fromtimestamp(ms / 1000.0)


def iso_lokal(ms: int | None) -> str | None:
    if ms is None:
        return None
    return lokal(ms).replace(microsecond=0).isoformat()


def datum(ms: int) -> str:
    return lokal(ms).date().isoformat()


def dauer_text(s: float) -> str:
    m = int(round(abs(s) / 60.0))
    if m < 60:
        return f"{m} min"
    h, r = divmod(m, 60)
    return f"{h} h {r} min" if r else f"{h} h"


def klasse_von(dauer: float, regeln: dict) -> str:
    if dauer < float(regeln["bezugsklassen.geste_bis_s"]):
        return "geste"
    if dauer < float(regeln["bezugsklassen.spuelen_bis_s"]):
        return "spuelen"
    if dauer <= float(regeln["bezugsklassen.bezug_bis_s"]):
        return "bezug"
    return "wasser"


# Shot-Ziel: die drei Regeln in ihrer Reihenfolge (von < bis < „zu lang ab“), Namen wie in der Oberfläche
ZIEL_REGELN = (("shot.ziel_von_s", "Ziel von"), ("shot.ziel_bis_s", "Ziel bis"), ("shot.warn_ab_s", "Zu lang ab"))


def ziel_passt(werte) -> bool:
    """Reihenfolge der gesetzten Werte (None = nicht gesetzt), wie nl_ziel_passt."""
    w = [x for x in werte if x is not None]
    return all(a < b for a, b in zip(w, w[1:]))


def leerer_tag(d: str) -> dict:
    return {"datum": d, "bezuege": 0, "spuelen": 0, "reinigung": 0, "wasser": 0,
            "laufzeit_s": 0.0, "bereit_s": 0.0, "aufheizungen": 0, "aufwaerm_summe_s": 0.0,
            "energie_wh": 0.0, "energie_bekannt": False, "auf_wh": 0.0, "bezug_wh": 0.0}


def noch_filter(minuten, hoch_seit_ms, rest_s, ms):
    """Ruhige Restminuten (wie nl_noch_min in n_logik.c): fallend sofort, steigend erst nach 30 s mit 2 min Abstand."""
    roh = min(99, max(1, (rest_s + 59) // 60))
    if minuten is not None and roh > minuten:
        if roh < minuten + 2:
            return minuten, None
        if hoch_seit_ms is None:
            return minuten, ms
        if ms - hoch_seit_ms < 30000:
            return minuten, hoch_seit_ms
    return roh, None


class NLogik:
    def __init__(self, fehlertabelle: dict | None = None):
        # fehlertabelle: nummer → {"text", "hinweis"} aus dem Vertrag
        self.fehlertabelle = fehlertabelle or {}
        self.letzt_ms: int | None = None
        self.zustand: str | None = None
        self.zustand_seit_ms: int | None = None
        self.ein_flanke_ms: int | None = None
        # Bereitschaft
        self.phase: str | None = None
        self.gruppe_seit_ms: int | None = None
        self.bereit_seit_ms: int | None = None
        self.warmstart = False
        self.nach_rueckfall = False
        self.durch_ms = 0   # beim Rückfall im Durchwärmen: so lange lief der Timer schon
        self.temp_fenster: deque = deque()   # (ms, {kessel: T}) der letzten 130 s
        self.rest_s: int | None = None
        self.noch_min: int | None = None
        self.noch_hoch_ms: int | None = None
        self.fortschritt: float | None = None
        self.bereit_um_ms: int | None = None
        self.teilung: float | None = None
        # Bezüge
        self.bezug_aktiv = False
        self.bezug: dict | None = None
        self.bezuege: deque = deque(maxlen=1000)
        self.bew_regeln = ()       # (Zielfenster, Dosis, Tag) der letzten Bewertung; () = neu bewerten (wie n_logik.c)
        self.bew_neu = True        # Bezug beendet, Rezepte oder Logbuch geändert
        self.g_heute = None        # Kaffee heute in g (rezepte.py), None = nicht bekannt
        self.rezepte = None        # rezepte.Rezepte (vom Kern gesetzt)
        self.vorzeitig_jetzt = lambda: False   # wie nwk_vorzeitig (WaageLive)
        self.lauf_rezept = 0       # beim Start des laufenden Bezugs aktives Rezept
        self.letzter_rezept: int | None = None   # Rezept, nach dessen Ziel der letzte Shot bewertet ist (0 = keins), None = kein Shot
        self.letzter_fest = None   # (Fenster,): vor dem Umstellen durch ein Rezept festgehalten
        self.lauf_soll = None      # Kaffee-Soll beim Start des laufenden Bezugs
        self.lauf_vorbr = None     # Vorbrühen beim Start, fürs Logbuch
        self.nr = 0
        self.gesamt = 0
        self.letztes_bezug_ende_ms: int | None = None
        self.vorbrueht = False             # n_regel_vorbrueht: Vorbrühen läuft, die Zeit steht noch auf 0
        self.erholung_offen: dict | None = None   # Bezug, dessen Erholung noch läuft
        # Aufheizungen
        self.aufheizung: dict | None = None
        self.aufheizungen: deque = deque(maxlen=60)
        # Warmhalten und Heiztakt (Stichproben im Zustand bereit ohne Bezug)
        self.warm_proben: deque = deque()     # (ms, dt, P, heizt_an, flanke)
        self.warm_geschaetzt = False
        self.heizt_vorher = None
        # Fehler
        self.fehler_vorher = 0
        self.fehler_seit_ms: int | None = None
        # Uhr
        self.uhr_minute_vorher = None
        self.uhr_abw_s: int | None = None
        self.uhr_text: str | None = None
        # Tage und Meldungen
        self.tage: dict[str, dict] = {}
        self.meldungen: dict[str, dict] = {}
        self.ereignisse: list = []
        self.leistung_herkunft: str | None = None
        self.leistung_w = None
        # Seit dem letzten Sichern geändert (daten_speicher.py): "bezuege", "aufheizungen"
        self.geaendert: set = set()
        # Am Soll: im Band um das Soll meldet die Maschine den Sollwert
        self.am_soll: dict = {"kaffee": None, "dampf": None}
        self.am_soll_seit_ms: dict = {"kaffee": None, "dampf": None}
        self.unter_soll: dict = {"kaffee": False, "dampf": False}   # Ist < Soll: eine echte Messung
        self.soll_vorher: dict = {"kaffee": None, "dampf": None}
        self.ueber_vorher: dict = {"kaffee": None, "dampf": None}  # (Ist, Soll) des letzten Schritts mit Ist > Soll
        self.ueber_gemeldet: set = set()
        self.wechsel_ist: dict = {"kaffee": None, "dampf": None}  # Ist auf dem alten Soll nach einem Sollwechsel

    # ------------------------------------------------------------ Hilfen
    def _tag(self, ms: int) -> dict:
        d = datum(ms)
        t = self.tage.get(d)
        if t is None:
            t = self.tage[d] = leerer_tag(d)
        return t

    def tage_nachrechnen(self, ms: int) -> None:
        """Wie nl_tage_nachrechnen: je Tag mindestens so viele Zähler wie in der Bezugsliste (nie addiert)."""
        felder = {"bezug": "bezuege", "spuelen": "spuelen", "reinigung": "reinigung", "wasser": "wasser"}
        zahl: dict = {}
        bezuege = 0
        for b in self.bezuege:
            feld = felder.get(b["klasse"])
            if feld is None or b["start_ms"] < 1735689600000:    # NSP_UHR_AB_MS: ohne gestellte Uhr kein Datum
                continue
            bezuege += feld == "bezuege"
            je = zahl.setdefault(datum(b["start_ms"]), {})
            je[feld] = je.get(feld, 0) + 1
        heute = datum(ms)
        for d, je in zahl.items():
            t = self.tage.get(d)
            if t is None:
                t = self.tage[d] = leerer_tag(d)
                if d < heute:
                    t["auf_wh"] = t["bezug_wh"] = None           # Strom von damals unbekannt
            for feld, anzahl in je.items():
                t[feld] = max(t[feld], anzahl)
        self.gesamt = max(self.gesamt, bezuege)

    def _ereignis(self, art: str, daten) -> None:
        self.ereignisse.append((art, daten))

    def _journal(self, ms: int, art: str, text: str) -> None:
        self._ereignis("journal", {"ms": ms, "art": art, "text": text})

    def _meldung(self, mid: str, stufe: str, text: str, ms: int) -> None:
        alt = self.meldungen.get(mid)
        if alt and alt["text"] == text and alt["stufe"] == stufe:
            return
        m = {"id": mid, "stufe": stufe, "text": text, "seit_ms": alt["seit_ms"] if alt else ms}
        self.meldungen[mid] = m
        if not alt:
            self._ereignis("meldung", m)

    def _meldung_weg(self, mid: str) -> None:
        self.meldungen.pop(mid, None)

    def erwartet_s(self, art: str = "kalt") -> int | None:
        xs = [a["bis_bereit_s"] for a in self.aufheizungen
              if a["art"] == art and not a["abgebrochen"] and a["bis_bereit_s"] is not None][-5:]
        return int(round(sum(xs) / len(xs))) if xs else None

    def letzte_s(self) -> int | None:
        for a in reversed(self.aufheizungen):
            if not a["abgebrochen"] and a["bis_bereit_s"] is not None:
                return a["bis_bereit_s"]
        return None

    def zaehler(self, ms: int) -> dict:
        heute = datum(ms)
        t = self.tage.get(heute)
        h = t["bezuege"] if t else 0
        tage = sorted(self.tage.keys())[-7:]
        heute_dt = lokal(ms).date()
        woche = sum(self.tage[d]["bezuege"] for d in tage
                    if (heute_dt - datetime.fromisoformat(d).date()).days < 7)
        return {"heute": h, "woche": woche, "gesamt": self.gesamt}

    def letzter_bezug(self) -> dict | None:
        for b in reversed(self.bezuege):
            if b["klasse"] != "geste":
                return {k: b.get(k, False if k == "unter_soll" else None)
                        for k in ("nr", "start_ms", "dauer_s", "klasse", "kaffee_start", "kaffee_min", "bewertung",
                                  "erholung_s", "unter_soll")}
        return None

    def bezuege_klasse_bezug(self, anzahl: int) -> list:
        """Die letzten `anzahl` Bezüge der Klasse „bezug“, älteste zuerst."""
        aus = []
        for b in reversed(self.bezuege):
            if len(aus) >= anzahl:
                break
            if b["klasse"] == "bezug":
                aus.append(b)
        return list(reversed(aus))

    def ueblich(self) -> dict | None:
        """Übliche Kaltstartkurve im 1-min-Raster: Mittel der letzten 5 vollständigen Kaltstarts je Minute."""
        kurven = [a for a in self.aufheizungen if a["art"] == "kalt" and not a["abgebrochen"]][-5:]
        if not kurven:
            return None
        n = max(len(a["kaffee"]) for a in kurven)
        aus = {"schritt_s": 60, "anzahl": len(kurven), "kaffee": [], "dampf": []}
        for i in range(0, n, 12):
            for name in ("kaffee", "dampf"):
                xs = [a[name][i] for a in kurven if i < len(a[name]) and a[name][i] is not None]
                aus[name].append(round(sum(xs) / len(xs), 1) if xs else None)
        return aus

    def warmhalten(self):
        """(mittlere Leistung W, Pulse je h, Einschaltanteil) aus den Stichproben der letzten 2 h."""
        dauer = sum(p[1] for p in self.warm_proben)
        if dauer < 600:
            return None, None, None
        e = sum(p[1] * p[2] for p in self.warm_proben if p[2] is not None)
        mit_p = sum(p[1] for p in self.warm_proben if p[2] is not None)
        w = e / mit_p if mit_p >= 600 else None
        mit_h = [p for p in self.warm_proben if p[3] is not None]
        h_dauer = sum(p[1] for p in mit_h)
        if h_dauer >= 600:
            pulse = sum(1 for p in mit_h if p[4]) / (h_dauer / 3600.0)
            anteil = sum(p[1] for p in mit_h if p[3]) / h_dauer
        else:
            pulse = anteil = None
        return w, pulse, anteil

    # ------------------------------------------------------------ Schritt
    def schritt(self, ms: int, eingang: dict, roh: dict, verbindung: str, regeln: dict) -> dict:
        dt = 0.0 if self.letzt_ms is None else max(0.0, min(120.0, (ms - self.letzt_ms) / 1000.0))
        self.letzt_ms = ms
        g = eingang.get
        tk, td = g("kessel.kaffee.ist"), g("kessel.dampf.ist")
        sk, sd = g("kessel.kaffee.soll"), g("kessel.dampf.soll")
        dampf_an = g("kessel.dampf.an")
        laeuft = g("bezug.laeuft")
        fehlernr = g("fehler.nummer")

        # 0. Am Soll: true = Ist ist das bekannte Soll (keine Messung), false = Ist < Soll, None = unbekannt
        self._am_soll(ms, "kaffee", tk, sk)
        self._am_soll(ms, "dampf", td, sd)

        # 1. Zustandsautomat, Schritte 1–6
        if verbindung == "still":
            basis = "aus"
        elif verbindung == "start":
            basis = "start"
        elif fehlernr is not None and fehlernr > 0:
            basis = "fehler"
        elif g("maschine.standby") is True:
            basis = "standby"
        elif g("eco.an") is True:
            basis = "eco"
        elif laeuft is True:
            basis = "bezug"
        else:
            basis = None

        vorher = self.zustand
        laeuft_jetzt = basis not in NICHT_LAUFEND
        ein_flanke = (vorher is None or vorher in AUS_ZUSTAENDE) and basis not in AUS_ZUSTAENDE

        # aktive Kessel: Kaffee immer, Dampf nur, wenn kessel.dampf.an nicht false ist
        z_off = float(regeln["bereitschaft.z_offset_k"])
        kessel = []
        if tk is not None and sk is not None:
            kessel.append(("kaffee", tk, sk + z_off))
        # Ohne Kaffee-Soll (Einstieg mitten im Betrieb, nichts gemerkt) keine Bereitschaftsschätzung: kein Ersatzwert
        if dampf_an is not False and td is not None and sd is not None:
            kessel.append(("dampf", td, sd + z_off))

        if ein_flanke:
            self.ein_flanke_ms = ms
            warm_ab = float(regeln.get("bereitschaft.warm_ab_c", WARMSTART_AB_C))
            self.warmstart = tk is not None and tk > warm_ab
            self.nach_rueckfall = False
            self.durch_ms = 0
            self.phase = "aufheizen"
            self.gruppe_seit_ms = None
            self.bereit_seit_ms = None
            self.temp_fenster.clear()
            if kessel and any(t < z for _, t, z in kessel):
                kalt = (tk is None or tk <= warm_ab) and (td is None or td <= warm_ab)
                self.aufheizung = {"start_ms": ms, "art": "kalt" if kalt else "warm",
                                   "start_temp": tk, "bis_z_s": None, "bis_bereit_s": None,
                                   "abgebrochen": False, "schritt_ms": 5000,
                                   "kaffee": [tk], "dampf": [td], "naechste_ms": ms + 5000,
                                   "energie_wh": 0.0, "energie_bis_z_wh": None}

        # 2. Bereitschaft
        if not laeuft_jetzt:
            self.phase = "aus"
            self.bereit_seit_ms = None
            self.gruppe_seit_ms = None
            self.durch_ms = 0
            self.temp_fenster.clear()
        elif not kessel:
            self.phase = None
        else:
            if self.phase in (None, "aus"):
                self.phase = "aufheizen"
            self.temp_fenster.append((ms, {n: t for n, t, _ in kessel}))
            while self.temp_fenster and ms - self.temp_fenster[0][0] > 130000:
                self.temp_fenster.popleft()
            alle_ueber = all(t >= z for _, t, z in kessel)
            wartezeit_s = 0.0 if (self.warmstart or self.nach_rueckfall) else float(regeln["bereitschaft.n_min"]) * 60.0
            if self.phase == "aufheizen" and alle_ueber:
                if self.aufheizung and self.aufheizung["bis_z_s"] is None:
                    self.aufheizung["bis_z_s"] = int(round((ms - self.aufheizung["start_ms"]) / 1000.0))
                    self.aufheizung["energie_bis_z_wh"] = round(self.aufheizung["energie_wh"], 1)
                if wartezeit_s <= 0:
                    self._bereit(ms)
                else:
                    self.phase = "gruppe"
                    self.gruppe_seit_ms = ms - self.durch_ms
            if self.phase == "gruppe" and ms - (self.gruppe_seit_ms or ms) >= wartezeit_s * 1000:
                self._bereit(ms)
            if self.phase in ("gruppe", "bereit"):
                # Schutz während und bis 2 min nach einem Bezug. bezug_aktiv deckt den ersten Schritt nach dem
                # Ende ab: dessen Ende wird erst unten in Schritt 5 verbucht.
                schutz = (laeuft is True or self.bezug_aktiv
                          or (self.letztes_bezug_ende_ms is not None and ms - self.letztes_bezug_ende_ms < 120000))
                grenze = float(regeln["bereitschaft.rueckfall_k"])
                if not schutz and any(t < z - grenze for _, t, z in kessel):
                    # Im Durchwärmen hält der Timer nur an; erst nach „bereit“ entfällt die Wartezeit
                    if self.phase == "gruppe":
                        self.durch_ms = ms - self.gruppe_seit_ms
                    else:
                        self.nach_rueckfall = True
                    self.phase = "aufheizen"
                    self.bereit_seit_ms = None
                    self.gruppe_seit_ms = None
                    self._journal(ms, "zustand", "Rückfall auf „aufheizen“ (Kessel unter Z − %g °C)" % grenze)
            # Restzeit und Fortschritt
            vergangen = (ms - self.ein_flanke_ms) / 1000.0 if self.ein_flanke_ms else 0.0
            rest = None
            # Anteil des Temperaturwegs, der noch fehlt (0…1), vom kältesten Kessel aus AUFHEIZ_BASIS_C gerechnet. Damit steht
            # nie „gleich bereit“ da, wenn ein Kessel weit unter dem Ziel liegt (Zeit seit dem Einschalten allein reicht nicht).
            temp_rest = 0.0
            for name, t, z in kessel:
                if t < z and z > AUFHEIZ_BASIS_C:
                    temp_rest = max(temp_rest, min(1.0, (z - t) / (z - AUFHEIZ_BASIS_C)))
            if self.phase == "aufheizen":
                wartezeit_s = 0.0 if (self.warmstart or self.nach_rueckfall) else float(regeln["bereitschaft.n_min"]) * 60.0
                wartezeit_s = max(0.0, wartezeit_s - self.durch_ms / 1000.0)   # was vom Durchwärmen noch fehlt
                rest_heiz = 0.0
                brauchbar = True
                for name, t, z in kessel:
                    if t >= z:
                        continue
                    st = self._steigung(name, ms)
                    if st is None or st <= 0.005:
                        brauchbar = False
                        break
                    rest_heiz = max(rest_heiz, (z - t) / st)
                if brauchbar:
                    rest = rest_heiz + wartezeit_s
                else:
                    art = self.aufheizung["art"] if self.aufheizung else ("warm" if self.warmstart else "kalt")
                    erw = self.erwartet_s(art)
                    if erw is not None:
                        rest = max(max(60.0, erw - vergangen), erw * temp_rest, wartezeit_s)
            elif self.phase == "gruppe":
                rest = max(0.0, wartezeit_s - (ms - self.gruppe_seit_ms) / 1000.0)
            elif self.phase == "bereit":
                rest = 0.0
            self.bereit_um_ms, self.teilung = None, None
            if rest is None:
                self.rest_s, self.fortschritt = None, None
            else:
                self.rest_s = int(round(rest))
                summe = rest + vergangen
                f = 1.0 if summe <= 0 else max(0.0, min(1.0, 1.0 - rest / summe))
                if self.phase == "aufheizen":
                    f = min(f, 1.0 - temp_rest)   # nie weiter als die Temperatur
                self.fortschritt = round(f, 3)
                if self.phase in ("aufheizen", "gruppe"):
                    # „Bereit gegen 6:43“: Uhr von N + Restzeit, auf die Minute gerundet
                    self.bereit_um_ms = (ms + self.rest_s * 1000 + 30000) // 60000 * 60000
                    # Kesselabschnitt des zweiteiligen Balkens: alles außer der Wartezeit der Brühgruppe
                    self.teilung = 1.0 if summe <= 0 else round(max(0.0, min(1.0, 1.0 - wartezeit_s / summe)), 3)
        if self.phase in (None, "aus"):
            self.rest_s, self.fortschritt = None, None
        if self.phase not in ("aufheizen", "gruppe"):
            self.bereit_um_ms, self.teilung = None, None

        if self.phase != "aufheizen":   # die nächste Aufheizung fängt neu an
            self.noch_min, self.noch_hoch_ms = None, None
        elif self.rest_s is not None:
            self.noch_min, self.noch_hoch_ms = noch_filter(self.noch_min, self.noch_hoch_ms, self.rest_s, ms)

        # 3. Zustandsautomat, Schritte 7–9
        if basis is not None:
            zustand = basis
        elif self.phase == "bereit":
            zustand = "bereit"
        elif self.phase in ("aufheizen", "gruppe"):
            zustand = "aufheizen"
        else:
            zustand = "unbekannt"
        if zustand != vorher:
            self.zustand_seit_ms = ms
            self._ereignis("zustand", {"von": vorher, "nach": zustand, "ms": ms})
            self._journal(ms, "zustand", f"Zustand {vorher or '–'} → {zustand}")
        self.zustand = zustand

        # 4. Aufheizung verfolgen
        a = self.aufheizung
        if a is not None:
            while ms >= a["naechste_ms"] and len(a["kaffee"]) < 1440:
                a["kaffee"].append(tk)
                a["dampf"].append(td)
                a["naechste_ms"] += 5000
            if self.phase == "bereit":
                a["bis_bereit_s"] = int(round((ms - a["start_ms"]) / 1000.0))
                self._aufheizung_ende(ms, False)
            elif zustand in AUS_ZUSTAENDE or zustand == "fehler" or ms - a["start_ms"] > 7200000:
                self._aufheizung_ende(ms, True)

        # 5. Bezüge
        self._bezug_schritt(ms, laeuft, g("bezug.dauer_s"), tk, td, regeln, sk)
        # 5a. Erholung nach dem Bezug: vom Bezugsende (Start + Dauer), bis der Kaffeekessel wieder ≥ Soll − 1 K hat
        e = self.erholung_offen
        if e is not None:
            ende_ms = e["start_ms"] + e["dauer_s"] * 1000.0
            if not laeuft_jetzt or ms - ende_ms > ERHOLUNG_MAX_MS:
                self.erholung_offen = None
            elif tk is not None and sk is not None and tk >= sk - ERHOLT_UNTER_SOLL_K:   # ohne Soll keine Erholung
                e["erholung_s"] = max(0, int(round((ms - ende_ms) / 1000.0)))
                self.erholung_offen = None
                self.geaendert.add("bezuege")

        # 6. Leistung, Energie, Warmhalten, Heiztakt
        p = g("netz.leistung_w")
        hk, hd = g("kessel.kaffee.heizt"), g("kessel.dampf.heizt")
        if p is not None:
            self.leistung_herkunft = "gemessen"
        elif hk is not None:
            p = (NENN_KAFFEE_W if hk else 0.0) + (NENN_DAMPF_W if hd else 0.0)
            self.leistung_herkunft = "geschaetzt"
        else:
            self.leistung_herkunft = None
        self.leistung_w = p
        tag = self._tag(ms)
        if p is not None and dt > 0:
            tag["energie_wh"] += p * dt / 3600.0
            tag["energie_bekannt"] = True
            # Aufteilung wie nl_schritt; Tage aus alten Ständen haben keine
            teil = "bezug_wh" if laeuft is True else "auf_wh" if self.phase in ("aufheizen", "gruppe") else None
            if teil and tag.get(teil) is not None:
                tag[teil] += p * dt / 3600.0
            if self.aufheizung is not None:
                self.aufheizung["energie_wh"] += p * dt / 3600.0
        if laeuft_jetzt and dt > 0:
            tag["laufzeit_s"] += dt
        if self.phase == "bereit" and dt > 0:
            tag["bereit_s"] += dt
        heizt = None if hk is None else bool(hk or hd)
        ruhig = (zustand == "bereit" and laeuft is not True and
                 (self.letztes_bezug_ende_ms is None or ms - self.letztes_bezug_ende_ms >= 300000))
        if ruhig and dt > 0:
            flanke = bool(heizt) and self.heizt_vorher is False
            self.warm_proben.append((ms, dt, p, heizt, flanke))
        while self.warm_proben and ms - self.warm_proben[0][0] > 7200000:
            self.warm_proben.popleft()
        self.heizt_vorher = heizt

        # 7. Fehler
        nr = fehlernr or 0
        if nr > 0 and self.fehler_vorher == 0:
            self.fehler_seit_ms = ms
            f = self.fehlertabelle.get(nr)
            self._journal(ms, "fehler", f"Fehler {nr}: {f['titel']}" if f else f"Fehler Nr. {nr} (unbekannt)")
        if nr == 0 and self.fehler_vorher > 0:
            self._journal(ms, "fehler", f"Fehler {self.fehler_vorher} behoben")
            self.fehler_seit_ms = None
        if nr > 0:
            f = self.fehlertabelle.get(nr)
            text = f["titel"] if f else f"Fehler Nr. {nr} (unbekannt)"
            tun = (f or {}).get("tun")
            self._meldung("fehler", "stoerung", (f"Fehler {nr}: {text}" + (f". {tun}" if tun else "")) if f else text, ms)
            fehler_text = text
        else:
            self._meldung_weg("fehler")
            fehler_text = None
        self.fehler_vorher = nr

        # 8. Uhr der Maschine (VP 101D/101C/101B/101A/1019)
        uhr = self._uhr(roh)
        if uhr is not None and verbindung != "still":
            minute = roh.get(0x1019)
            if minute != self.uhr_minute_vorher or self.uhr_abw_s is None:
                self.uhr_minute_vorher = minute
                jetzt_min = lokal(ms).replace(second=0, microsecond=0)
                self.uhr_abw_s = int(round((uhr - jetzt_min).total_seconds() / 60.0)) * 60
        if self.uhr_abw_s is not None and abs(self.uhr_abw_s) >= 120:
            richtung = "vor" if self.uhr_abw_s > 0 else "nach"
            self._meldung("uhr", "hinweis", f"Uhr der Maschine geht {dauer_text(self.uhr_abw_s)} {richtung}", ms)
        else:
            self._meldung_weg("uhr")

        # 9. Ergebnis
        self._bewertungen_pruefen(ms, regeln)
        z = self.zaehler(ms)
        wh, _, _ = self.warmhalten()
        dosis = regeln.get("shot.dosis_doppelt_g")   # None = nicht gesetzt: keine Gramm
        laufzeit = int((ms - self.ein_flanke_ms) / 1000) if (self.ein_flanke_ms and zustand not in AUS_ZUSTAENDE) else None
        akt_art = self.aufheizung["art"] if self.aufheizung else "kalt"
        lb = self.letzter_bezug()
        schnitt = self.bezuege_klasse_bezug(SCHNITT_BEZUEGE)
        letzte = self.bezuege_klasse_bezug(LETZTE_BEZUEGE)
        return {
            "maschine.zustand": zustand,
            "maschine.laufzeit_s": laufzeit,
            "maschine.uhr": uhr.isoformat() if uhr is not None else None,
            "maschine.uhr_abweichung_s": self.uhr_abw_s if uhr is not None else None,
            "kessel.kaffee.am_soll": self.am_soll["kaffee"],
            "kessel.kaffee.am_soll_seit": iso_lokal(self.am_soll_seit_ms["kaffee"]),
            "kessel.dampf.am_soll": self.am_soll["dampf"],
            "kessel.dampf.am_soll_seit": iso_lokal(self.am_soll_seit_ms["dampf"]),
            "bereitschaft.phase": self.phase,
            "bereitschaft.rest_s": self.rest_s,
            "bereitschaft.noch_min": self.noch_min if self.phase == "aufheizen" and self.rest_s is not None else None,
            "bereitschaft.fortschritt": self.fortschritt,
            "bereitschaft.bereit_seit": iso_lokal(self.bereit_seit_ms),
            "bereitschaft.bereit_um": iso_lokal(self.bereit_um_ms),
            "bereitschaft.teilung": self.teilung,
            "aufheizen.letzte_s": self.letzte_s(),
            "aufheizen.erwartet_s": self.erwartet_s(akt_art),
            "fehler.text": fehler_text,
            "fehler.seit": iso_lokal(self.fehler_seit_ms) if nr > 0 else None,
            "bezug.heute": z["heute"],
            "bezug.woche": z["woche"],
            "bezug.gesamt": z["gesamt"],
            "bezug.kaffee_g_heute": int(round(self.g_heute)) if self.g_heute is not None else None,   # rezepte.py
            "bezug.letzter": lb,
            "bezug.letzter.urteil": lb["bewertung"] if lb else None,
            "bezug.letzter.erholung_s": lb["erholung_s"] if lb else None,
            "bezug.schnitt_s": round(sum(b["dauer_s"] for b in schnitt) / len(schnitt), 1) if schnitt else None,
            "bezug.letzte": [{"dauer_s": b["dauer_s"], "urteil": b["bewertung"]} for b in letzte] if letzte else None,
            "netz.warmhalten_w": round(wh, 1) if wh is not None else None,
        }

    # ------------------------------------------------------------ Teile
    def _am_soll(self, ms: int, name: str, ist, soll) -> None:
        vorher, self.soll_vorher[name] = self.soll_vorher[name], soll
        ueber = None
        wechsel, self.wechsel_ist[name] = self.wechsel_ist[name], None
        if ist is None or soll is None:
            wert = None
        else:
            # Nach einem Sollwechsel kommt der neue Wert von VP 1011/1012 erst mit dem nächsten Takt der Maschine
            # (gemessen). Steht er noch auf dem alten Soll, ist offen, ob gemessen: None.
            gewechselt = vorher is not None and abs(vorher - soll) >= 0.05
            if abs(ist - soll) < 0.05:
                wert = True
            elif (gewechselt and abs(ist - vorher) < 0.05) or (wechsel is not None and abs(ist - wechsel) < 0.05):
                wert = None
                self.wechsel_ist[name] = ist
            else:
                wert = False
                if ist > soll:
                    ueber = (ist, soll)
                    # nicht belegt: einmal je Kessel ins Journal, wenn es auch im nächsten Schritt (gleiches Soll) so bleibt
                    if self.ueber_vorher[name] is not None and self.ueber_vorher[name][1] == soll \
                            and name not in self.ueber_gemeldet:
                        self.ueber_gemeldet.add(name)
                        self._journal(ms, "kessel", "%s: Ist über Soll (%g > %g °C)"
                                      % ("Kaffee" if name == "kaffee" else "Dampf", ist, soll))
        self.ueber_vorher[name] = ueber
        if wert is True and self.am_soll[name] is not True:
            self.am_soll_seit_ms[name] = ms
        elif wert is not True:
            self.am_soll_seit_ms[name] = None
        self.am_soll[name] = wert
        self.unter_soll[name] = wert is False and ist < soll

    def _bereit(self, ms: int) -> None:
        self.durch_ms = 0
        self.phase = "bereit"
        self.bereit_seit_ms = ms
        self.gruppe_seit_ms = None

    def _steigung(self, name: str, ms: int):
        alt = None
        for t_ms, temps in self.temp_fenster:
            if ms - t_ms <= 120000 and name in temps:
                alt = (t_ms, temps[name])
                break
        if alt is None or not self.temp_fenster:
            return None
        neu_ms, neu = self.temp_fenster[-1][0], self.temp_fenster[-1][1].get(name)
        spanne = (neu_ms - alt[0]) / 1000.0
        if spanne < 60 or neu is None:
            return None
        return (neu - alt[1]) / spanne

    def _aufheizung_ende(self, ms: int, abgebrochen: bool) -> None:
        a = self.aufheizung
        self.aufheizung = None
        if a is None:
            return
        a["abgebrochen"] = abgebrochen
        a.pop("naechste_ms", None)
        if not abgebrochen and (a["bis_bereit_s"] or 0) < 10:
            return  # kein echtes Aufheizen (Kessel waren schon warm)
        a["energie_wh"] = round(a["energie_wh"], 1)
        self.aufheizungen.append(a)
        self.geaendert.add("aufheizungen")
        if not abgebrochen:
            t = self._tag(ms)
            t["aufheizungen"] += 1
            t["aufwaerm_summe_s"] += a["bis_bereit_s"]
            self._journal(ms, "aufheizen", f"Bereit nach {dauer_text(a['bis_bereit_s'])} ({a['art']})")
        else:
            self._journal(ms, "aufheizen", "Aufheizen abgebrochen")
        self._ereignis("aufheizung", a)

    # ------------------------------------------------------------ Bewertung (Rezepte, wie n_logik.c)
    def rezept_jetzt(self, rezept: int) -> int:
        """0, wenn das Fenster von Hand über das aktive Rezept ging (nl_rezept_jetzt)."""
        return 0 if self.rezepte and self.rezepte.ziel_hand and rezept == self.rezepte.aktiv_id else rezept

    def letzter_festhalten(self, regeln: dict) -> None:
        if self.letzter_rezept is not None and self.letzter_fest is None:
            self.letzter_fest = (self.ziel(self.letzter_rezept, regeln),)

    def ziel(self, rezept: int, regeln: dict) -> dict | None:
        """Die eine Quelle für das Shot-Ziel (nl_ziel): Ziel des Rezepts, sonst die Regeln. Ein Ziel braucht von und bis;
        „zu lang ab“ ist freiwillig und kommt immer aus der Regel. Fehlt es oder liegt es nicht hinter bis, ist alles nach
        dem Fenster „lang“."""
        von, bis, warn = (regeln.get(r) for r, _ in ZIEL_REGELN)
        z = self.rezepte.rezept(rezept) if self.rezepte else None
        rid = None
        if z and z["von"] and z["bis"] >= z["von"]:
            von, bis, rid = z["von"], z["bis"], z["id"]
        if von is None or bis is None:
            return None
        return {"von_s": von, "bis_s": bis, "zu_lang_ab_s": warn if warn is not None and warn > bis else None, "rezept_id": rid}

    def ziel_block(self, regeln: dict) -> dict:
        """Block „shot_ziel“ im Zustand: jetzt (im Bezug mit dem Rezept vom Start, sonst mit dem aktiven) und letzter (das
        Ziel, nach dem der letzte Shot bewertet ist)."""
        aktiv = self.rezepte.aktiv_id if self.rezepte else 0
        letzter = None if self.letzter_rezept is None else \
            self.letzter_fest[0] if self.letzter_fest else self.ziel(self.letzter_rezept, regeln)
        return {"jetzt": self.ziel(self.rezept_jetzt(self.lauf_rezept if self.bezug_aktiv else aktiv), regeln),
                "letzter": letzter}

    def bewertung(self, rezept: int, dauer: float, regeln: dict) -> str | None:
        z = self.ziel(rezept, regeln)
        if z is None:
            return None
        dauer = int(dauer)      # ganze Sekunden wie beide Displays (abgeschnitten), siehe nl_sekunden
        if dauer < z["von_s"]:
            return "kurz"
        if dauer <= z["bis_s"]:
            return "ziel"
        return "lang" if z["zu_lang_ab_s"] is None or dauer < z["zu_lang_ab_s"] else "warnung"

    @staticmethod
    def vorzeitig(beendet, end_g, ziel_g) -> bool:
        """Von Hand weit vor dem Zielgewicht beendet, wie nrz_vorzeitig. Unter 2 g stand keine Tasse auf der Waage"""
        return not beendet and bool(ziel_g) and end_g is not None and 2 <= end_g < .8 * ziel_g

    @staticmethod
    def bewertung_hand(b: str | None, vorzeitig: bool) -> str | None:
        return None if vorzeitig and b in ("kurz", "ziel") else b

    def _bewertungen_pruefen(self, ms: int, regeln: dict) -> None:
        r = tuple(regeln.get(x) for x, _ in ZIEL_REGELN)
        dosis = regeln.get("shot.dosis_doppelt_g")
        heute = datum(ms)
        schluessel = (r, dosis, heute)
        if not self.bew_neu and schluessel == self.bew_regeln:
            return
        self.bew_neu = False
        self.bew_regeln = schluessel
        lb = self.rezepte.logbuch if self.rezepte else {}
        self.letzter_rezept = None
        fest = None
        if self.letzter_fest:   # der letzte Shot bleibt, wie er bewertet wurde
            fest = next((b for b in reversed(self.bezuege) if b["klasse"] == "bezug"), None)
            alt = fest["bewertung"] if fest else None
        for b in self.bezuege:   # ältester zuerst, der letzte Shot gewinnt
            e = lb.get(b["nr"])
            if b["klasse"] == "bezug":
                self.letzter_rezept = e["rezept"] if e else 0
            b["bewertung"] = self.bewertung(e["rezept"] if e else 0, b["dauer_s"], regeln) if b["klasse"] == "bezug" else None
        if fest:
            fest["bewertung"] = alt
        for b in self.bezuege:
            w = self.rezepte.wiegung.get(b["nr"]) if self.rezepte else None
            hand = self.vorzeitig(w[0]["beendet"], w[0]["gewicht_g"], w[0]["ziel_g"]) if w else b["nr"] == self.nr and self.vorzeitig_jetzt()
            b["bewertung"] = self.bewertung_hand(b["bewertung"], hand)
        # Kaffee heute: je Eintrag von heute seine Dosis, sonst die seines Rezepts, sonst die Regel; Bezüge ohne Eintrag
        # mit der Regel. Fehlt eine Dosis: nicht bekannt. Ohne Einträge von heute wie bisher: Anzahl × Regel.
        t = self.tage.get(heute)
        bezuege = t["bezuege"] if t else 0
        m, summe, ok = 0, 0.0, True
        for _, e in sorted(lb.items()):
            if datum(e["start_ms"]) != heute:
                continue
            m += 1
            z = self.rezepte.rezept(e["rezept"])
            g = e["dosis"] / 10.0 if e["dosis"] else (z["dosis"] / 10.0 if z and z["dosis"] else dosis)
            if g is None:
                ok = False
            else:
                summe += g
        if m == 0:
            self.g_heute = None if dosis is None else bezuege * dosis
        else:
            if bezuege > m:
                if dosis is None:
                    ok = False
                else:
                    summe += (bezuege - m) * dosis
            self.g_heute = summe if ok else None

    def _bezug_schritt(self, ms, laeuft, dauer, tk, td, regeln, sk=None) -> None:
        if laeuft is True and not self.bezug_aktiv:
            # Rezept und Kaffee-Soll beim Start: ein Wechsel während des Bezugs verfälscht nichts
            self.lauf_rezept = self.rezepte.aktiv_id if self.rezepte else 0
            self.lauf_soll = sk
            m = self.rezepte.maschine if self.rezepte else None
            self.lauf_vorbr = m.rz_vorbr_jetzt() if m else None
            self.erholung_offen = None
            self.bezug_aktiv = True
            self.bezug = {"start_ms": ms, "kurve_kaffee": [tk], "kaffee_start": tk, "kaffee_min": tk,
                          "dampf_start": td, "dauer_max": dauer, "naechste_ms": ms + 1000,
                          "unter_soll": self.unter_soll["kaffee"], "vorbrueht": self.vorbrueht}
            self._ereignis("bezug", {"phase": "start", "bezug": {"start_ms": ms, "kaffee_start": tk, "dampf_start": td}})
            return
        if self.bezug_aktiv and laeuft is True:
            b = self.bezug
            b["vorbrueht"] = self.vorbrueht
            if self.vorbrueht:   # Zeit und Kurve beginnen erst nach der Pause
                b.update(start_ms=ms, kurve_kaffee=[tk], naechste_ms=ms + 1000)
            while ms >= b["naechste_ms"] and len(b["kurve_kaffee"]) < 600:
                b["kurve_kaffee"].append(tk)
                b["naechste_ms"] += 1000
            if tk is not None and (b["kaffee_min"] is None or tk < b["kaffee_min"]):
                b["kaffee_min"] = tk
            if self.unter_soll["kaffee"]:
                b["unter_soll"] = True
            if dauer is not None:
                b["dauer_max"] = dauer if b["dauer_max"] is None else max(b["dauer_max"], dauer)
            return
        if self.bezug_aktiv and laeuft is not True:
            b = self.bezug
            self.bezug_aktiv = False
            self.bezug = None
            if b["dauer_max"] is not None and b["dauer_max"] > 0:
                d = float(b["dauer_max"])
            elif b["vorbrueht"]:   # Hebel im Vorbrühen wieder unten: kein Shot
                d = 0.0
            else:
                d = round((ms - b["start_ms"]) / 1000.0, 1)
            self.nr += 1
            k = klasse_von(d, regeln)
            e = {"nr": self.nr, "start_ms": b["start_ms"], "dauer_s": d, "klasse": k,
                 "kaffee_start": b["kaffee_start"], "kaffee_min": b["kaffee_min"],
                 "dampf_start": b["dampf_start"],
                 "bewertung": self.bewertung_hand(self.bewertung(self.rezept_jetzt(self.lauf_rezept), d, regeln), self.vorzeitig_jetzt()) if k == "bezug" else None,
                 "erholung_s": None,
                 "unter_soll": b["unter_soll"],
                 "kurve_kaffee": b["kurve_kaffee"]}
            self.bezuege.append(e)
            if k == "bezug":
                self.letzter_fest = None
                if self.rezept_jetzt(self.lauf_rezept) != self.lauf_rezept:   # Fenster von Hand: so bleibt es
                    self.letzter_rezept = 0
                    self.letzter_festhalten(regeln)
            self.letztes_bezug_ende_ms = ms
            # Erholung nur, wenn die Temperatur beim Bezug sichtbar unter das Soll fiel (sonst meldet die Maschine das Soll)
            self.erholung_offen = e if k != "geste" and e["unter_soll"] else None
            t = self._tag(b["start_ms"])
            if k == "bezug":
                t["bezuege"] += 1
                self.gesamt += 1
            elif k == "spuelen":
                t["spuelen"] += 1
            elif k == "wasser":
                t["wasser"] += 1
            self._reinigung(ms)
            self.geaendert.add("bezuege")
            # Logbuch: jeder Bezug (Klasse bezug, auch nach der Reinigungserkennung) mit Rezept und Soll vom Start
            if e["klasse"] == "bezug" and self.rezepte:
                self.rezepte.bezug_fertig(e, self.lauf_rezept, self.lauf_soll, self.lauf_vorbr)
            self.bew_neu = True
            self._ereignis("bezug", {"phase": "ende", "bezug": dict(e)})   # Stand am Ende (wie n_logik.c)
            if e["klasse"] != "geste":
                self._journal(ms, "bezug", f"{ {'bezug': 'Bezug', 'spuelen': 'Spülen', 'wasser': 'Wasser', 'reinigung': 'Reinigung'}.get(e['klasse'], e['klasse']) } {d:.0f} s")

    def _reinigung(self, ms: int) -> None:
        kandidaten = [b for b in self.bezuege
                      if ms - b["start_ms"] <= 180000 and 5.0 <= b["dauer_s"] <= 15.0]
        if len(kandidaten) < 3:
            return
        for b in kandidaten:
            if b["klasse"] == "reinigung":
                continue
            t = self._tag(b["start_ms"])
            if b["klasse"] == "bezug":
                t["bezuege"] -= 1
                self.gesamt -= 1
                if self.rezepte:
                    self.rezepte.umgedeutet(b["nr"])   # Logbuch: Eintrag ohne Ergänzungen fällt weg
            elif b["klasse"] == "spuelen":
                t["spuelen"] -= 1
            t["reinigung"] += 1
            b["klasse"] = "reinigung"
            b["bewertung"] = None

    @staticmethod
    def _uhr(roh: dict):
        try:
            mi = roh[0x1019] - 100
            h = roh[0x101A] - 100
            d = roh[0x101B] - 100
            mo = roh[0x101C] - 100
            j = roh[0x101D] + 2000
            return datetime(j, mo, d, h, mi)
        except (KeyError, ValueError, TypeError):
            return None

    # ------------------------------------------------------------ Tageswerte
    def tageswerte(self, d: str, dosis) -> dict:
        t = self.tage.get(d) or leerer_tag(d)
        return {"datum": d, "bezuege": t["bezuege"], "spuelen": t["spuelen"], "reinigung": t["reinigung"],
                "kaffee_g": int(round(t["bezuege"] * dosis)) if dosis is not None else None,
                "laufzeit_min": int(round(t["laufzeit_s"] / 60.0)),
                "bereit_min": int(round(t["bereit_s"] / 60.0)),
                "aufheizungen": t["aufheizungen"],
                "aufwaermzeit_min": round(t["aufwaerm_summe_s"] / t["aufheizungen"] / 60.0, 1) if t["aufheizungen"] else None,
                "energie_kwh": round(t["energie_wh"] / 1000.0, 2) if t["energie_bekannt"] else None}
