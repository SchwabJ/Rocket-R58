"""Kern von N im Simulator: Datenfluss, Zustand, Absichten, Pläne, Regeln und alle API-Funktionen.

Datenfluss je Schritt (live, im Vorlauf und beim Replay gleich):
  Modell → Kodierer (protokoll_demo.json) → Rohabbild → Dekodierer (geltender Vertrag)
         → N-Logik (§6) → zustand.werte → Absichten-Prüfung, Verlauf, Ereignisse

Die API-Funktionen sind reine Funktionen api(methode, pfad, query, koerper, quelle) → (status, obj).
HTTP (server.py) und die Display-Leitung (displayleitung.py) nutzen dieselben.
"""
from __future__ import annotations

import json
import math
import random
import re
import threading
import time
from collections import deque
from datetime import date, datetime, timedelta
from pathlib import Path

import absichten as absichten_mod
import daten_speicher
import kodec as kodec_mod
import bootschutz as bootschutz_mod
from mqtt import Mqtt
from muehle import Muehle
from waage import WaageDosis, WaageLive, WaageRest, akku_json
import leerlauf as leerlauf_mod
import matter as matter_mod
import n_logik
import rezepte as rezepte_mod
import uhr as uhr_mod
import wartung as wartung_mod
from kodec import Dekodierer, Kodierer, Rohabbild
from modell import RAUM, Modell, tagesablauf
from n_logik import ZIEL_REGELN, ziel_passt
from verlauf import Verlauf
from vertrag import VERWERTBAR, Vertrag

FW = "sim-0.1"
UHR_GESTELLT_MS = 1_700_000_000_000   # davor ist die Uhr nicht gestellt (n_intern.h UHR_GESTELLT)
WOCHENTAGE = ["Mo", "Di", "Mi", "Do", "Fr", "Sa", "So"]
PAUSEN_MIN = [15, 30, 45, 60, 90, 120, 180, 240]

# Tageswerte: welches Feld hängt an welchem Wert? (Layout fest, Bindung über den Status aus dem Vertrag)
TAGE_BINDUNG = {
    "bezuege": "bezug.heute", "spuelen": "bezug.heute", "reinigung": "bezug.heute",
    "kaffee_g": "bezug.kaffee_g_heute", "laufzeit_min": "maschine.laufzeit_s",
    "bereit_min": "bereitschaft.phase", "aufheizungen": "aufheizen.letzte_s",
    "aufwaermzeit_min": "aufheizen.letzte_s", "energie_kwh": "netz.energie_heute_kwh",
}

ZEIT_RE = re.compile(r"^([01]\d|2[0-3]):[0-5]\d$")
# Bis Schema 2 Werkswerte der Helligkeit, ab Schema 3 die neuen (n_kern.c HELLIGKEIT_ALT)
HELLIGKEIT_ALT = {"anzeige.helligkeit_tag": 80, "anzeige.helligkeit_nacht": 15}
# Bis Schema 1 ab Werk gesetzt, ohne Beleg (n_kern.c REGELN_OHNE_BELEG)
REGELN_OHNE_BELEG = {"shot.ziel_von_s": 25, "shot.ziel_bis_s": 30, "shot.warn_ab_s": 35, "shot.dosis_doppelt_g": 18,
                     "energie.preis_ct_kwh": 35, "wartung.rueckspuelen_bezuege": 50, "wartung.filter_monate": 6,
                     "wartung.entkalken_monate": 12}


# Kommt nur von der Originalsoftware über die Display-Leitung: Ein Regelrechner meldet davon nichts (nicht in ABGEBILDET, n_regel_kern.c)
NUR_ORIGINALSOFTWARE = ("maschine.uhr", "maschine.uhr_abweichung_s", "maschine.wochentag", "maschine.einheit", "maschine.seite",
                        "kalender_rocket.an")


def regel_ganzzahl(r: dict) -> bool:
    """Ganze Zahl? Aus dem Standard, bei Standard null (nicht gesetzt) aus dem Bereich; „nachkomma“ hebt das auf
    (wie n_vertrag.c)."""
    if r.get("nachkomma"):
        return False
    if r.get("standard") is None:
        return all(isinstance(x, int) for x in r.get("bereich") or [0.5])
    return isinstance(r["standard"], int) and not isinstance(r["standard"], bool)
PLAN_MODI = ("bereit", "abgesenkt", "aus")


def jetzt_ms() -> int:
    return int(time.time() * 1000)


def iso_zone(ms: int) -> str:
    return datetime.fromtimestamp(ms / 1000).astimezone().replace(microsecond=0).isoformat()



# Felder und Reihenfolge wie n_api.c, Block "bruecke" (main/leitung.c, leitung_bruecke_info)
BRUECKE_LEER = {
    "betrieb": "eigenes_dwin", "senden": False, "bytes": 0, "rahmen": 0, "unterdrueckt": 0, "seitenmeldungen": 0,
    "tasten_eingespeist": 0, "tasten_bestaetigt": 0, "tasten_unbestaetigt": 0, "tasten_verworfen": 0,
    "von_maschine_rahmen": 0, "von_maschine_crc_fehler": 0, "folgen_ok": 0, "folgen_abgebrochen": 0,
    "folge_laeuft": False, "folge_grund": None,
}
# Felder und Reihenfolge wie n_api.c, Block "platine" (nur Trägerplatine, n_platine.c)
PLATINE_LEER = {"wahl": "auto", "erkannt": None, "quelle": "original", "rahmen_original": 0, "rahmen_eigen": 0, "wechsel": 0,
                "zurueckgehalten": 0}

class ApiFehler(Exception):
    def __init__(self, status: int, text: str, code: str, **extra):
        super().__init__(text)
        self.status, self.text, self.code, self.extra = status, text, code, extra


def fehler(status: int, text: str, code: str, **extra):
    raise ApiFehler(status, text, code, **extra)


class N:
    def __init__(self, vertrag: Vertrag, kodier_vertrag: Vertrag, stufe: str = "1a",
                 einstellungen: Path | None = None, zeitraffer: float = 1.0,
                 replay=None, start_ms: int | None = None, seed: int = 58, daten: Path | None = None,
                 regel: str | None = None, platine: str | None = None):
        self.lock = threading.RLock()
        self.regel_sim = None            # Nachbildung der Regel-Schnittstelle (nur mit --regel)
        self.bruecke = None              # Zähler der Brücke wie leitung.bruecke in N (nur per Sim-Aktion „bruecke“)
        if regel:
            from regel import Regel
            self.regel_sim = Regel(regel, zeitraffer)
        # Trägerplatine (nur mit --platine): welche Software auf der Originalplatine spricht, "original", "eigen" oder "nichts"
        self.darf_senden = True               # False = Firmware ohne Sendefreigabe (n_plattform_t.ohne_senden), Aktion „platine“
        self.platine = None
        self.platine_regel = None
        self.platine_api = None               # /api/v1/platine/… (platine_api.py)
        self.platine_wechsel = 0
        self.cn4 = platine == "cn4"           # Trägerplatine an CN4: kein Display am ESP, nur eigene Software (main/leitung.c)
        if self.cn4:
            self.bruecke = {**BRUECKE_LEER, "betrieb": "cn4", "senden": True}
            platine = "eigen"
        if platine:
            self._platine_setzen(platine)
        self.v = vertrag
        self.kv = kodier_vertrag
        self.stufe = stufe
        self.faktor = float(zeitraffer)
        self.replay = replay
        self.simulator = True
        self.einstellungen_pfad = einstellungen
        self.ms = int(start_ms if start_ms is not None else (replay.start_ms if replay else jetzt_ms()))
        self.start_real = time.time()
        self.rng = random.Random(seed)
        self.dek = Dekodierer(vertrag)
        self.kod = Kodierer(kodier_vertrag)
        self.roh = Rohabbild()
        self.modell = None if replay else self._modell_neu(random.Random(seed))
        self.muehle = Muehle()
        self.waage, self.waage_dosis = WaageRest(self), WaageDosis(self)
        self.akku_seit_ms = {}
        self.waage_live = None         # regel.waage, sobald eigene Software auf der Platine läuft
        self.mqtt = Mqtt()
        self.logik = n_logik.NLogik({f["nummer"]: f for f in vertrag.daten.get("fehler", [])})
        self.verlauf = Verlauf([w["id"] for w in vertrag.werte if w["typ"] in ("float", "int", "bool")])
        self.journal_liste: deque = deque(maxlen=500)
        self.journal_id = 0
        self.abs = absichten_mod.Absichten(vertrag, self._journal, self._absicht_gemeldet)
        self.regeln = vertrag.regel_standard()
        # Keine voreingestellten Pläne: Pläne legt nur der Betreiber an.
        self.plaene = {"aktiv": True, "abwesend_bis": None, "plaene": []}
        self.sperre = False
        self.sperre_seit_ms = None   # Beginn der Meldung „aus der Ferne gesperrt“
        # Matter: Kopplung im Simulator nur im Speicher (der echte N hält die Fabrics im NVS)
        self.matter = matter_mod.Matter(vertrag)
        # Automationen (§11): Wartung, Standby in Stufen, Boot-Schutz. Stand liegt in den Einstellungen.
        self.wartung = wartung_mod.Wartung(vertrag.daten.get("wartung", []))
        self.leerlauf = leerlauf_mod.Leerlauf()
        self.bootschutz = bootschutz_mod.Bootschutz()
        self._lokal = False                  # lokale Bedienung seit dem letzten Automatik-Schritt
        self._bezug_alt = None
        self._taste_alt = 0
        self._beruehrung_alt = None
        self._wartung_meldung_ms = None
        self._nach_start: list | None = []   # Journal beim Laden der Einstellungen: erst nach „N gestartet“ (wie N)
        self._ziel_hand_geladen = False
        self.anw_schreibt = False   # gerade stellt ein Rezept die Regeln
        self._einstellungen_laden()
        # Start des Simulators = Power-on (Maschine am Hauptschalter), zählt nicht für den Boot-Schutz
        self.bootschutz.start(self.ms, False, self.regeln)
        # Laufzeitzustand
        self.werte: dict = {w["id"]: {"wert": None, "status": w["status"], "herkunft": w.get("herkunft"), "ms": None} for w in vertrag.werte}
        self.verbindung = "still"
        self.nur_start = False
        self.init_geschickt = False
        self.rahmen_m_d = 0
        self.rahmen_d_m = 0
        self.rahmen_s = 0.0
        self.geplant: list = []          # (ms, fn) verzögerte Ausführungen im Modell
        self.scheitern = False
        self.n_pause_bis = 0.0           # Echtzeit
        self.abonnenten: list = []       # Queues für SSE und Display-Leitung
        self.zustand_web: dict = {}
        self.zustand_lokal: dict = {}
        self.zustand_web_json = "{}"
        self.signatur = None
        self.letzter_push = 0.0
        self.display = {"verbunden": False, "fw": None, "link": None, "seit_ms": None,
                        "letzt_lebt": 0.0, "beruehrung_ms": None, "verworfen": 0}
        self.ntp_ms = self.ms
        self.uhr = uhr_mod.Uhr()
        self.plan_erledigt: set = set()
        self.tage_synth: dict = {}
        self._journal("system", f"ESP gestartet ({FW}), Daten {vertrag.art} {vertrag.stand}")
        for t in self._nach_start:
            self._journal("system", t)
        self._nach_start = None
        # Bezüge, Aufheizungen, Tage, Verlauf über Neustarts (wie n_speicher.c; ohne Pfad nur im Speicher)
        self.daten = daten_speicher.DatenSpeicher(daten)
        # Rezepte und Logbuch (wie n_rezepte.c): jede Änderung sofort in die Datei, danach neu bewerten
        self.rezepte = rezepte_mod.Rezepte()
        self.logik.rezepte = self.rezepte
        self.daten.laden(self)
        self.rezepte.maschine = self
        self.rezepte.ziel_hand = self._ziel_hand_geladen
        self.rezepte.sichern = lambda stand: self.daten.rezepte_sichern(stand, self.ms)
        self.rezepte.geaendert = self._rezepte_geaendert

    def _rezepte_geaendert(self) -> None:
        self.logik.bew_neu = True

    # ------------------------------------------------------------ Rezept anwenden (rezepte.py, wie n_rezepte.c)
    def rz_bezug(self) -> bool:
        return bool(self.logik.bezug_aktiv or self.werte.get("bezug.laeuft", {}).get("wert") is True or self.logik.vorbrueht)

    def rz_an(self) -> bool | None:
        s = self.werte.get("maschine.standby", {}).get("wert")
        return None if not isinstance(s, bool) or self.verbindung != "ok" else not s

    def rz_platine_da(self) -> bool:
        return self.regel_sim is None or bool(self.regel_sim.verbunden and self.regel_sim.senden)

    def rz_absicht(self, art: str, wert, quelle: str):
        try:
            return True, self.absicht(art, wert, quelle)[1]["id"]
        except ApiFehler as e:
            return False, e.text

    def rz_absicht_stand(self, aid: int):
        e = self.abs.finden(aid)
        return (e["zustand"], e.get("grund")) if e else ("gescheitert", None)

    def rz_soll_ist(self, art: str, wert) -> bool:
        ist = self.werte.get("kessel.kaffee.soll" if art == "soll_kaffee" else "kessel.dampf.soll", {}).get("wert")
        return ist is not None and abs(ist - wert) < 0.01

    def rz_vorbruehen_kann(self) -> bool:
        return self.regel_sim is not None and "vorbruehen_an" in self.regel_sim.kennt

    def rz_vorbr_jetzt(self) -> dict | None:
        """Eingestelltes Vorbrühen wie nrz_vorbr_jetzt; None = die Hauptplatine kann es nicht."""
        if not self.rz_vorbruehen_kann():
            return None
        e = self.regel_sim.einst
        return {"an": bool(e.get("vorbruehen_an")), "ms": e.get("vorbruehen_ms") or 0,
                "pause_ms": e.get("vorbruehen_pause_ms") or 0}

    def rz_einst(self, name: str, wert: int):
        """(ging hinaus, Auftragsnummer oder None, wenn der Wert schon steht)."""
        from regel import Fehler as RegelFehler
        r = self.regel_sim
        if r.einst.get(name) == wert:
            return True, None
        try:
            return True, r._put(name, {"wert": wert})[1]["job"]
        except RegelFehler:
            return False, None

    def rz_job(self, nr) -> int:
        j = self.regel_sim.jobs.get(nr) if nr is not None else None
        return 1 if not j or j["erg"] == 0 else -1   # der Simulator hat den Wert beim Schreiben schon übernommen

    def rz_ziel(self, von: int, bis: int) -> bool:
        ids = ("shot.ziel_von_s", "shot.ziel_bis_s", "shot.warn_ab_s")
        neu = {ids[0]: von, ids[1]: bis}
        alt_bis, warn = self.regeln.get(ids[1]), self.regeln.get(ids[2])
        if warn is not None and warn <= bis:   # „zu lang ab“ rückt mit
            hi = self.v.regel[ids[2]].get("bereich", [None, None])[1]
            w = bis + (warn - alt_bis if alt_bis is not None and warn > alt_bis else 5)
            if hi is not None and w > hi:
                w = hi
            neu[ids[2]] = int(w) if w > bis else None
        self.logik.letzter_festhalten(self.regeln)
        self.rezepte.ziel_hand = False   # das Rezept selbst ist kein Handgriff
        self.anw_schreibt = True
        ok = self.api("PUT", "/api/v1/regeln", {}, neu, "lokal")[0] == 200
        self.anw_schreibt = False
        return ok

    def rz_journal(self, text: str) -> None:
        self._journal("system", text)

    # ================================================================ Einstellungen
    def _einstellungen_laden(self) -> None:
        p = self.einstellungen_pfad
        if not p or not Path(p).exists():
            return
        try:
            d = json.loads(Path(p).read_text(encoding="utf-8"))
            if isinstance(d.get("regeln"), dict):
                for k, w in d["regeln"].items():
                    r = self.v.regel.get(k)
                    if not r or r.get("nur_lesen"):
                        continue
                    b = r.get("bereich")
                    if (b and isinstance(w, (int, float)) and not isinstance(w, bool)
                            and (r.get("standard") is None or isinstance(r.get("standard"), (int, float)))
                            and not b[0] <= w <= b[1]):
                        # z. B. nach geänderten Grenzen im Protokoll: nie mit einem Wert außerhalb des Bereichs weiterrechnen
                        st = "nicht gesetzt" if r.get("standard") is None else f"{r['standard']:g}"
                        self._journal_laden(f"Gespeicherte Regel {k} = {w:g} außerhalb {b[0]:g}…{b[1]:g}, "
                                                       f"Standard {st}")
                        continue
                    if w is None and not ("standard" in r and r["standard"] is None):
                        continue
                    self.regeln[k] = w
            alt = 0
            schema = d.get("schema")
            if not isinstance(schema, (int, float)) or isinstance(schema, bool) or schema < 2:
                # wie n_kern.c REGELN_OHNE_BELEG: übernommene alte Standards ohne Beleg → nicht gesetzt
                for rid, w_alt in REGELN_OHNE_BELEG.items():
                    r = self.v.regel.get(rid)
                    if r and r.get("standard") is None and self.regeln.get(rid) == w_alt:
                        self.regeln[rid] = None
                        alt += 1
            hell = False
            if not isinstance(schema, (int, float)) or isinstance(schema, bool) or schema < 3:
                for rid, w_alt in HELLIGKEIT_ALT.items():
                    if self.regeln.get(rid) == w_alt:
                        self.regeln[rid] = self.v.regel[rid]["standard"]
                        hell = True
            # Reihenfolge des Shot-Ziels erst nach allen Regeln: ein Stand von vor der Prüfung gilt nicht halb (wie n_kern.c)
            ziel_text = None
            ziel = [self.regeln.get(rid) for rid, _ in ZIEL_REGELN]
            if not ziel_passt(ziel):
                ziel_text = "Gespeichertes Shot-Ziel passt nicht zusammen, jetzt nicht gesetzt: " + ", ".join(
                    f"{name} –" if w is None else f"{name} {w:g} s" for (_, name), w in zip(ZIEL_REGELN, ziel))
                self.regeln.update({rid: None for rid, _ in ZIEL_REGELN})
            if isinstance(d.get("plaene"), dict):
                self.plaene.update({k: d["plaene"][k] for k in ("aktiv", "abwesend_bis", "plaene") if k in d["plaene"]})
            self.sperre = bool(d.get("sperre", False))
            self._ziel_hand_geladen = d.get("ziel_hand") is True
            self.wartung.laden(d.get("wartung"))
            self.leerlauf.laden(d.get("leerlauf"))
            self.bootschutz.laden(d.get("bootschutz"))
            gs = d.get("gespeichert")
            if isinstance(gs, dict):
                for k, w in gs.items():
                    try:
                        a = int(k, 16)
                    except ValueError:
                        continue
                    if a in kodec_mod.GESPEICHERT_ADR and isinstance(w, int) and not isinstance(w, bool) and 0 <= w <= 0xFFFF:
                        self.roh.gs[a] = w
                self.roh.gs_ms = self.ms
            if alt:
                self._journal_laden(f"{alt} alte Standardregeln jetzt nicht gesetzt")
            if ziel_text:
                self._journal_laden(ziel_text)
            if hell:
                self._journal_laden("Helligkeit auf die neuen Werkswerte gestellt, das Display bleibt so hell wie bisher")
            if alt or hell or ziel_text:
                self._einstellungen_speichern()
        except (OSError, ValueError, TypeError) as e:
            self._journal_laden(f"Einstellungen nicht lesbar: {e}")

    def _journal_laden(self, text: str) -> None:
        if self._nach_start is not None:
            self._nach_start.append(text)
        else:
            self._journal("system", text)

    def _einstellungen_speichern(self) -> None:
        self.wartung.geaendert = self.leerlauf.geaendert = self.bootschutz.geaendert = False
        self.roh.gs_geaendert_ms = None
        p = self.einstellungen_pfad
        if not p:
            return
        Path(p).parent.mkdir(parents=True, exist_ok=True)
        tmp = Path(str(p) + ".tmp")
        hand = {"ziel_hand": True} if getattr(getattr(self, "rezepte", None), "ziel_hand", False) else {}
        tmp.write_text(json.dumps({**hand, "schema": 3, "regeln": self.regeln, "plaene": self.plaene, "sperre": self.sperre,
                                   "wartung": self.wartung.daten(), "leerlauf": self.leerlauf.daten(),
                                   "bootschutz": self.bootschutz.daten(),
                                   "gespeichert": {f"{a:04X}": w for a, w in sorted(self.roh.gs.items())}},
                                  ensure_ascii=False, indent=1), encoding="utf-8")
        tmp.replace(p)

    def _speichern_wenn_noetig(self) -> None:
        gs = self.roh.gs_geaendert_ms
        if (self.wartung.geaendert or self.leerlauf.geaendert or self.bootschutz.geaendert
                or (gs is not None and self.ms - gs >= kodec_mod.GESPEICHERT_RUHE_MS)):
            self._einstellungen_speichern()

    # ================================================================ Journal und Ereignisse
    def _journal(self, art: str, text: str, daten=None) -> None:
        self.journal_id += 1
        e = {"id": self.journal_id, "ms": getattr(self, "ms", jetzt_ms()), "art": art, "text": text}
        if daten is not None:
            e["daten"] = daten
        self.journal_liste.append(e)
        self.senden("journal", e)

    def _absicht_gemeldet(self, eintrag: dict) -> None:
        self.senden("absicht", {k: eintrag[k] for k in ("id", "art", "wert", "quelle", "zustand", "seit_ms", "frist_ms", "grund")})
        self.signatur = None  # sofort neuen Zustand schicken

    def senden(self, art: str, daten) -> None:
        if not getattr(self, "abonnenten", None):
            return
        text = json.dumps(daten, ensure_ascii=False, separators=(",", ":"))
        for q in list(self.abonnenten):
            try:
                q.put_nowait((art, text, daten))
            except Exception:
                pass

    def abonnieren(self, q) -> None:
        with self.lock:
            self.abonnenten.append(q)

    def abbestellen(self, q) -> None:
        with self.lock:
            if q in self.abonnenten:
                self.abonnenten.remove(q)

    # ================================================================ Datenfluss
    def _quelle_schritt(self, ms: int) -> None:
        """Rohwerte aus Modell oder Replay ins Rohabbild."""
        if self.replay is not None:
            self.verbindung = self.replay.vorruecken(ms, self.roh, self._marke_replay)
            return
        art = self.modell.sendet(ms)
        if art is None:
            pass
        elif art == "start":
            for adr, w in self.modell.basis_vps(ms, "start").items():
                self.roh.schreiben(adr, [w], ms)
            self.roh.rahmen_gesehen(ms)
            self.nur_start = True
            self.init_geschickt = False
        else:
            if not self.init_geschickt:
                for adr, w in self.modell.init_tabelle().items():
                    self.roh.schreiben(adr, [w], ms, protokollieren=False)
                self.init_geschickt = True
            r = self.regel_sim
            an = r is not None and r.einst.get("vorbruehen_an")
            self.modell.vorbrueh_ms = r.einst["vorbruehen_ms"] + r.einst["vorbruehen_pause_ms"] if an else 0
            self.logik.vorbrueht = self.modell.vorbrueht(ms)
            if r is not None:
                r.vorbrueht = self.logik.vorbrueht
                r.bezug_modell(self.modell.bezug_start_ms is not None)
            bild = self.kod.kodieren(self.modell.wahrheit(ms), self.modell.basis_vps(ms, "ok"))
            for adr, w in bild.items():
                self.roh.schreiben(adr, [w], ms)
            self.roh.rahmen_gesehen(ms)
            self.nur_start = False
        lr = self.roh.letzter_rahmen_ms
        if lr is None or ms - lr > 3000:
            self.verbindung = "still"
        elif self.nur_start:
            self.verbindung = "start"
        else:
            self.verbindung = "ok"

    def _extern(self, ms: int) -> dict:
        return {} if self.modell is None else self.modell.extern(ms)

    def _verarbeiten(self, ms: int, gewicht: float = 1.0, aufzeichnen: bool = True) -> None:
        self._quelle_schritt(ms)
        mess = self.dek.messwerte(self.roh, self._extern(ms))
        if self.logik.vorbrueht and "bezug.dauer_s" in mess:
            # Die eigene Software meldet hier 0 s. Die nachgebildete Display-Leitung kann das nicht: 101E = 1000 heißt dort „kein Bezug“
            mess["bezug.dauer_s"] = (0.0,) + mess["bezug.dauer_s"][1:]
        eingang = self.dek.eingang(mess)
        abgel = self.logik.schritt(ms, eingang, self.roh.wort, self.verbindung, self.regeln)
        abgel.update(self._automationen_werte(ms, abgel))
        self.werte = self.dek.zusammensetzen(mess, abgel, ms)
        if self.regel_sim is not None:
            for i in NUR_ORIGINALSOFTWARE:
                if i in self.werte:
                    self.werte[i].update(wert=None, ms=None)
        self._lokal_erkennen()
        # erst die beobachteten Zustandswechsel ins Journal, dann die Bestätigung der Absichten (wie n_kern.c)
        for art, daten in self.logik.ereignisse:
            if art == "journal":
                self._journal(daten["art"], daten["text"])
            elif art in ("bezug", "meldung"):
                self.senden(art, daten)
        self.logik.ereignisse.clear()
        self.abs.pruefen(ms, self.werte)
        self.rezepte.schritt()      # Rezept anwenden und Standardrezept
        if self.regel_sim is not None and self.modell is not None:
            if self.waage_live is None:
                self.waage_live = WaageLive(self)
                self.logik.vorzeitig_jetzt = self.waage_live.vorzeitig
            self.waage_live.schritt(ms)
        if aufzeichnen:
            self.verlauf.eintragen(ms, {i: self.werte[i]["wert"] for i in self.verlauf.ids}, gewicht)
        self.daten.schritt(self)

    # ================================================================ Automationen (§11)
    def _automationen_werte(self, ms: int, abgel: dict) -> dict:
        """Abgeleitete Werte aus Wartung, Boot-Schutz und Leerlauf (Quelle {abgeleitet: …})."""
        g = abgel.get("bezug.gesamt")
        gesamt = g if (isinstance(g, int) and not isinstance(g, bool) and self.v.verwertbar("bezug.gesamt")) else None
        d = self.wartung.schritt(ms, self.regeln, gesamt, self.v.verwertbar)
        self.bootschutz.schritt(ms, self.regeln)
        d["bootschutz.aktiv"] = self.bootschutz.aktiv
        d["bootschutz.neustarts"] = self.bootschutz.zaehler
        d["leerlauf.phase"] = self.leerlauf.phase
        d["leerlauf.rest_s"] = self.leerlauf.rest_s
        d["plan.naechster"] = self.naechster_eintrag(ms)
        return d

    def _werte_nachtragen(self, d: dict) -> None:
        """Abgeleitete Werte sofort nach einer internen Absicht aktualisieren (nur, was gezeigt werden darf)."""
        for wid, w in d.items():
            e = self.werte.get(wid)
            if e is not None and e["status"] in VERWERTBAR:
                e["wert"] = w

    def _lokal_erkennen(self) -> None:
        """Lokale Bedienung: Bezug beginnt, Taste am Original (VP 0x1000 ≠ 0, neu) oder Berührung am
        eigenen Display. Tasten, die N selbst einspeist, zählen NICHT (im Simulator landen sie nie in 0x1000)."""
        b = self.werte.get("bezug.laeuft", {}).get("wert")
        if b is True and self._bezug_alt is False:
            self._lokal = True
        self._bezug_alt = b
        t = self.roh.wort.get(0x1000) or 0
        if t and t != self._taste_alt:
            self._lokal = True
        self._taste_alt = t
        br = self.display.get("beruehrung_ms") if hasattr(self, "display") else None
        if br is not None and br != self._beruehrung_alt:
            self._lokal = True
        self._beruehrung_alt = br

    def _automatik_frei(self) -> tuple[bool, str | None]:
        """Standby in Stufen grundsätzlich möglich? Die Regel im Vertrag (Quelle system) entscheidet."""
        if not self.darf_senden:
            return False, absichten_mod.SENDEN_GRUND
        if self.bootschutz.aktiv:
            return False, absichten_mod.SICHER_GRUND
        for art in ("soll_kaffee", "standby"):
            ok, g = absichten_mod.grundsaetzlich(self.v, art, "system", self.stufe)
            if not ok:
                return False, f"{self.v.absicht[art]['label']}: {g}"
        if self.sperre:
            return False, "gesperrt"
        return True, None

    def _gesenkt(self) -> bool:
        """Absenkung wirkt gerade: „Ein“ weckt daraus (nau_gesenkt)"""
        return self.leerlauf.lief and self.leerlauf.gesenkt(self.werte.get("kessel.kaffee.soll", {}).get("wert"),
                                                            self.werte.get("kessel.dampf.soll", {}).get("wert"))

    def _automatik(self, ms: int) -> None:
        frei, _ = self._automatik_frei()
        w = self.werte
        lokal, self._lokal = self._lokal, False
        auftraege = self.leerlauf.schritt(ms, w.get("maschine.zustand", {}).get("wert"),
                                          w.get("kessel.kaffee.soll", {}).get("wert"),
                                          w.get("kessel.dampf.soll", {}).get("wert"),
                                          lokal, self._fenster_jetzt(ms), self.regeln, frei,
                                          {a: absichten_mod.bereich(self.v.absicht[a], self._einst(a)) for a in ("soll_kaffee", "soll_dampf")},
                                          w.get("bereitschaft.phase", {}).get("wert") == "bereit")
        self._speichern_wenn_noetig()        # gemerkte Sollwerte liegen sicher, bevor gesendet wird
        for art, wert, quelle, anlass in auftraege:
            label = self.v.absicht[art]["label"]
            was = label if wert is None else f"{label} {wert}"
            try:
                self.absicht(art, wert, quelle)
                self._journal("leerlauf", f"Leerlauf: {was} ({anlass})")
            except ApiFehler as e:
                self._journal("leerlauf", f"Leerlauf: {was} nicht möglich: {e.text}")

    def leerlauf_sicht(self) -> dict:
        frei, grund = self._automatik_frei()
        L = self.leerlauf
        r = self.regeln
        return {"verfuegbar": frei, "grund": grund, "phase": L.phase, "ziel": L.ziel, "rest_s": L.rest_s,
                "normal": L.normal, "fenster": self._fenster_jetzt(self.ms),
                "absenken_nach_min": r.get("leerlauf.absenken_nach_min"),
                "standby_nach_min": r.get("leerlauf.standby_nach_min"),
                "abgesenkt_kaffee_c": r.get("leerlauf.abgesenkt_kaffee_c"),
                "abgesenkt_dampf_c": r.get("leerlauf.abgesenkt_dampf_c")}

    def wartung_sicht(self) -> dict:
        return {"faellig": any(x["verwertbar"] and x["faellig"] for x in self.wartung.letzte),
                "meldung": self.wartung.meldung(), "wartungen": self.wartung.letzte}

    # ================================================================ Vorlauf
    def vorlauf(self, stunden: float) -> float:
        """Rechnet die Vergangenheit durch das Modell (typischer Tagesablauf), damit Diagramme nicht leer sind."""
        if self.modell is None or stunden <= 0:
            self._verarbeiten(self.ms)
            return 0.0
        t0 = time.time()
        ende = self.ms
        start = ende - int(stunden * 3600 * 1000)
        self._tage_synthetisch(start)
        m = self.modell
        m.netz = False
        m.t_k = m.t_d = RAUM
        ereignisse = []
        tag = datetime.fromtimestamp(start / 1000).date()
        while tag <= datetime.fromtimestamp(ende / 1000).date():
            rng = random.Random(tag.toordinal())
            for zp, aktion, dauer in tagesablauf(datetime(tag.year, tag.month, tag.day), rng):
                ms = int(zp.timestamp() * 1000)
                if start <= ms < ende:
                    ereignisse.append((ms, aktion, dauer))
            tag += timedelta(days=1)
        ereignisse.append((ende - 35 * 60000, "sicher_ein", None))
        ereignisse.sort(key=lambda e: e[0])
        i = 0
        t = start - start % 1000
        self.ms = t
        while t < ende:
            while i < len(ereignisse) and ereignisse[i][0] <= t:
                self._modell_aktion(ereignisse[i][1], ereignisse[i][2], t)
                i += 1
            naechstes = ereignisse[i][0] if i < len(ereignisse) else None
            aktiv = (m.bezug_start_ms is not None or m.start_bis_ms is not None or ende - t <= 3600000
                     or (naechstes is not None and naechstes - t <= 15000))
            schritt = 1000 if aktiv else 10000
            for k in range(schritt // 1000):
                m.schritt(t + k * 1000, 1.0)
            t += schritt
            self.ms = t
            self._verarbeiten(t, gewicht=schritt / 1000.0)
        self.ms = ende
        self.ntp_ms = ende
        dauer = time.time() - t0
        self._journal("system", f"Vorlauf {stunden:g} h in {dauer:.1f} s gerechnet")
        return dauer

    def _modell_neu(self, rng) -> Modell:
        m = Modell(self.ms, rng)
        m.nachlauf_ms = 0 if self.kv.art == "demo" else 5000
        return m

    def _modell_aktion(self, aktion: str, dauer, ms: int) -> None:
        m = self.modell
        if aktion == "netz_ein":
            m.netz_ein(ms)
        elif aktion == "netz_aus":
            m.netz_aus()
        elif aktion == "ein":
            m.ein(ms)
        elif aktion == "standby":
            m.in_standby()
        elif aktion == "bezug":
            m.bezug_starten(ms, dauer)
        elif aktion == "sicher_ein":
            if not m.netz or m.standby:
                m.ein(ms)

    def _tage_synthetisch(self, bis_ms: int) -> None:
        """30 Tage synthetisch und plausibel (fiktiv), für Tage vor dem Vorlauf."""
        bis = datetime.fromtimestamp(bis_ms / 1000).date()
        basis = 1650
        for k in range(32, 0, -1):
            d = bis - timedelta(days=k - 1)
            rng = random.Random(d.toordinal() * 7)
            werktag = d.weekday() < 5
            if rng.random() < 0.06:  # abwesend
                t = n_logik.leerer_tag(d.isoformat())
                t["energie_bekannt"] = True
                t["energie_wh"] = 0.0
            else:
                t = n_logik.leerer_tag(d.isoformat())
                t["bezuege"] = rng.randint(4, 6) if werktag else rng.randint(4, 7)
                t["spuelen"] = rng.randint(1, 3)
                t["reinigung"] = 3 if d.day % 2 == 0 else 0
                t["wasser"] = 1 if d.day % 3 == 0 else 0
                lauf = (450 if werktag else 345) + rng.randint(-40, 40)
                t["laufzeit_s"] = lauf * 60.0
                t["aufheizungen"] = 3 if werktag else 2
                t["aufwaerm_summe_s"] = t["aufheizungen"] * (rng.uniform(19, 26) * 60)
                t["bereit_s"] = (lauf - t["aufwaerm_summe_s"] / 60.0) * 60.0
                t["energie_wh"] = 1000.0 * (0.25 + lauf / 60.0 * 0.15 + t["aufheizungen"] * 0.12 + t["bezuege"] * 0.02) * rng.uniform(0.92, 1.08)
                t["energie_bekannt"] = True
            self.logik.tage[d.isoformat()] = t
            basis += t["bezuege"]
        self.logik.gesamt = basis

    # ================================================================ Live
    def tick(self, dt_real: float) -> None:
        """Ein Schritt der Echtzeit-Schleife (alle ~0,2 s)."""
        with self.lock:
            pause = time.time() < self.n_pause_bis
            rest = dt_real * self.faktor * 1000.0
            while rest > 0.5:
                d = min(1000.0, rest, 1000.0 - (self.ms % 1000) if self.ms % 1000 else 1000.0)
                rest -= d
                neu = self.ms + int(round(d))
                if self.modell is not None:
                    self.modell.schritt(neu, d / 1000.0)
                self.ms = neu
                self._geplante(neu)
                if not pause:
                    self._verarbeiten(neu)
                    self._plaene_ausfuehren(neu)
                    self._automatik(neu)
            if self.replay is not None:
                # Zähler aus den „lebt“-Zeilen des Mitschnitts
                self.rahmen_m_d, self.rahmen_d_m = self.replay.rahmen_m_d, self.replay.rahmen_d_m
                self.rahmen_s = self.replay.rate_m_d
            else:
                self.rahmen_m_d += int(round(dt_real * self.faktor * (12.4 if self.verbindung != "still" else 0)))
                self.rahmen_d_m += int(round(dt_real * self.faktor * (6.2 if self.verbindung == "ok" else 0)))
                self.rahmen_s = 12.4 * self.faktor if self.verbindung != "still" else 0.0
            if self.regel_sim is not None:
                self.regel_sim.tick(dt_real)
            if self.platine_api is not None:
                self.platine_api.tick(dt_real)
            if self.display["verbunden"] and time.time() - self.display["letzt_lebt"] > 3.0:
                self.display["verbunden"] = False
                self._journal("display", "Display getrennt (3 s ohne „lebt“)")
            if not pause:
                self._speichern_wenn_noetig()
                self._zustand_bauen()

    def push_faellig(self) -> bool:
        """True, wenn der Zustand per SSE raus soll (2×/s oder sofort bei Änderung)."""
        z = self.zustand_web
        sig = (z.get("werte", {}).get("maschine.zustand", {}).get("wert"),
               json.dumps(z.get("laufend")), json.dumps(z.get("meldungen")),
               json.dumps(z.get("shot_ziel")), z.get("sprache"))
        jetzt = time.time()
        if sig != self.signatur or jetzt - self.letzter_push >= 0.5:
            self.signatur = sig
            self.letzter_push = jetzt
            return True
        return False

    def _geplante(self, ms: int) -> None:
        faellig = [g for g in self.geplant if g[0] <= ms]
        self.geplant = [g for g in self.geplant if g[0] > ms]
        for _, fn in faellig:
            fn(ms)

    # ================================================================ Zustand
    def _absichten_sicht(self, quelle: str) -> dict:
        zustand = self._maschine()
        aus = {}
        for a in self.v.absichten:
            ok, grund = absichten_mod.verfuegbarkeit(self.v, a["art"], quelle, self.stufe, zustand,
                                                     self.sperre, self.regeln, self.werte,
                                                     sicher=self.bootschutz.aktiv, senden=self.darf_senden,
                                                     gesenkt=self._gesenkt())
            e = {"verfuegbar": ok, "grund": grund, "quellen": a["quellen"]}
            b = absichten_mod.bereich(a, self._einst(a["art"]))
            if b:
                e["bereich"] = list(b)
            if a["art"] == "sperre":
                e["aktuell"] = self.sperre
            elif a["art"] == "zeitplan_aktiv":
                e["aktuell"] = bool(self.plaene.get("aktiv"))
            elif a["art"] == "abwesend_bis":
                e["aktuell"] = self.plaene.get("abwesend_bis")
            elif a["art"] == "freigabe":
                e["aktuell"] = self.werte.get("box.freigabe", {}).get("wert")
            aus[a["art"]] = e
        return aus

    def _meldungen(self) -> list:
        m = list(self.logik.meldungen.values())
        if not self.sperre:
            self.sperre_seit_ms = None
        else:   # Beginn merken, sonst gilt der Zustand ständig als neu
            if self.sperre_seit_ms is None:
                self.sperre_seit_ms = self.ms
            m.append({"id": "sperre", "stufe": "hinweis", "text": "Bedienung aus der Ferne gesperrt",
                      "seit_ms": self.sperre_seit_ms})
        for nr, text, waage in (("waage_akku_tasse", "Waage unter der Tasse: Akku fast leer", self.waage),
                                ("waage_akku", "Waage für den Siebträger: Akku fast leer", self.waage_dosis)):
            if (akku_json(waage, waage.akku) or {}).get("warnung"):
                m.append({"id": nr, "stufe": "hinweis", "text": text, "seit_ms": self.akku_seit_ms.setdefault(nr, self.ms)})
            else:
                self.akku_seit_ms.pop(nr, None)
        bs = self.bootschutz
        if bs.aktiv:
            m.append({"id": "bootschutz", "stufe": "warnung", "seit_ms": bs.seit_ms,
                      "text": f"Sicherer Modus: ESP ist {max(bs.zaehler, self.regeln.get('sicherheit.bootschutz_neustarts', 3))}-mal "
                              "in Folge unerwartet neu gestartet. Nur Anzeige und Tasten am Display; Automationen, "
                              "Zeitpläne, Fern-Ein und Sollwerte aus, Web und Matter nur lesend. Zurücksetzen unter Admin."})
        wt = self.wartung.meldung()
        if wt:
            if self._wartung_meldung_ms is None:
                self._wartung_meldung_ms = self.ms
            m.append({"id": "wartung", "stufe": "hinweis", "text": wt, "seit_ms": self._wartung_meldung_ms})
        else:
            self._wartung_meldung_ms = None
        return sorted(m, key=lambda x: {"stoerung": 0, "warnung": 1, "hinweis": 2}.get(x["stufe"], 3))

    def _sprache(self) -> str:
        """Eine Sprache für beide Displays und die App: Einstellung „sprache“ der Hauptplatine (n_sprache.c), sonst Deutsch"""
        nr = self.regel_sim.einst.get("sprache", 2) if self.regel_sim is not None else 2
        return ("it", "en", "de", "fr", "sv")[nr] if nr in range(5) else "de"

    def _zustand_bauen(self) -> None:
        lr = self.roh.letzter_rahmen_ms
        basis = {
            "link": self.v.link_version,
            "vertrag": {"stand": self.v.stand, "art": self.v.art},
            "ms": self.ms,
            "zeit": iso_zone(self.ms),
            "stufe": self.stufe,
            "verbindung": {"maschine": self.verbindung, "alter_ms": (self.ms - lr) if lr is not None else None,
                           "quelle": "replay" if self.replay else "simulator", "senden": self.darf_senden,
                           "rahmen_s": round(self.rahmen_s, 1), "crc_fehler": 0},
            "werte": self.werte,
            "laufend": self.abs.laufend(self.ms),
            "meldungen": self._meldungen(),
            "shot_ziel": self.logik.ziel_block(self.regeln),
            "sprache": self._sprache(),
        }
        if self.matter.vorhanden:
            basis["matter"] = self.matter.kurz()
        self._platine_quelle()
        if self.regel_sim is not None:
            basis["regel"] = self.regel_sim.json()
            if self.waage_live is not None:
                basis["regel"]["waage"] = self.waage_live.json()
        if self._eigene():
            self.platine_api.zustand_angleichen(basis)
        web = dict(basis)
        web["absichten"] = self._absichten_sicht("web")
        lokal = dict(basis)
        lokal["absichten"] = self._absichten_sicht("lokal")
        self.zustand_web = web
        self.zustand_lokal = lokal
        self.zustand_web_json = json.dumps(web, ensure_ascii=False, separators=(",", ":"))

    # ================================================================ Absichten
    def _eigene(self) -> bool:
        """Auf der Hauptplatine läuft die eigene Software: Sie allein bestimmt Zustand und Heizung, nicht das Modell der Maschine."""
        return self.regel_sim is not None and self.regel_sim is self.platine_regel

    def _einst(self, art: str) -> dict | None:
        """Einstellung der Hauptplatine zu einer Sollwert-Absicht mit den Grenzen, die sie meldet; None bei Rockets Software."""
        return next((e for e in self.regel_sim.info if e["name"] == art), None) if self.regel_sim is not None else None

    def _maschine(self) -> str | None:
        return self.platine_api.zustand_text() if self._eigene() else self.werte.get("maschine.zustand", {}).get("wert")

    def absicht(self, art: str, wert, quelle: str) -> tuple[int, dict]:
        a = self.v.absicht.get(art)
        if a is None:
            fehler(400, f"unbekannte Absicht „{art}“", "unbekannt")
        if a.get("wert") is None:
            wert = None
        else:
            f = absichten_mod.wert_pruefen(a, wert)
            if f:
                fehler(400, f, "wert_ungueltig")
            f = absichten_mod.grenze_pruefen(a, self._einst(art), wert)
            if f:
                fehler(400, f, "grenze")
        zustand = self._maschine()
        ok, grund = absichten_mod.verfuegbarkeit(self.v, art, quelle, self.stufe, zustand,
                                                 self.sperre, self.regeln, self.werte,
                                                 sicher=self.bootschutz.aktiv, senden=self.darf_senden,
                                                 gesenkt=self._gesenkt())
        if not ok:
            fehler(409, grund, "nicht_verfuegbar")
        if quelle == "lokal" or (art == "ein" and self._gesenkt()):
            self._lokal = True
        e = self.abs.neu(self.ms, art, wert, quelle, self._ausfuehren)
        self._zustand_bauen()
        return 202, {"id": e["id"], "zustand": e["zustand"]}

    def _ausfuehren(self, e: dict) -> None:
        a = self.v.absicht[e["art"]]
        art, wert = e["art"], e["wert"]
        if a.get("intern"):
            if art == "sperre":
                self.sperre = bool(wert)
            elif art == "zeitplan_aktiv":
                self.plaene["aktiv"] = bool(wert)
            elif art == "abwesend_bis":
                self.plaene["abwesend_bis"] = wert or None
            elif art == "freigabe" and self.modell is not None:
                self.modell.box["freigabe"] = wert
            elif art == "wartung_erledigt":
                g = self.werte.get("bezug.gesamt", {}).get("wert")
                self.wartung.erledigt(wert, self.ms, g if isinstance(g, int) and not isinstance(g, bool) else None)
                self._werte_nachtragen(self.wartung.schritt(self.ms, self.regeln, g if isinstance(g, int) else None,
                                                            self.v.verwertbar))
                self._journal("wartung", f"Wartung erledigt: {self._wartung_label(wert)} (von {e['quelle']})")
            elif art == "bootschutz_zuruecksetzen":
                war = self.bootschutz.aktiv
                self.bootschutz.zuruecksetzen()
                self._werte_nachtragen({"bootschutz.aktiv": False, "bootschutz.neustarts": 0})
                self._journal("system", ("Sicherer Modus beendet" if war else "Neustart-Zähler gelöscht")
                              + f" (von {e['quelle']})")
            self._einstellungen_speichern()
            return
        if self.scheitern:
            self.scheitern = False
            self._journal("sim", f"Absicht {e['id']} wird absichtlich nicht ausgeführt (Simulator)")
            return
        if self.modell is None:
            return
        verzug = int(self.rng.uniform(500, 2000))
        ziele = list(a.get("ziel") or {})
        ist = self.werte.get(ziele[0], {}).get("wert") if ziele else None
        folge = absichten_mod.weg_planen(a, wert, ist, self.roh.wort.get(0x1001), self.v.daten.get("seitenwechsel_lokal", [])) or []   # wie der Kern: Wiederholungen bis zum Zielwert, Kippen nur bei Ist ≠ Soll
        if folge:
            self.roh.letzte_taste = {"code": folge[-1][0], "seite": folge[-1][1], "ms": self.ms + verzug}
        m = self.modell

        def wirkung(ms, art=art, wert=wert):
            if self._eigene() and art in ("ein", "standby"):
                self.platine_regel._befehl(art, {})
            if self.regel_sim is not None and art in ("soll_kaffee", "soll_dampf"):
                self.regel_sim.einst[art] = int(wert) * 100
            if art == "ein":
                m.ein(ms)
            elif art == "standby":
                m.in_standby()
            elif art == "eco":
                m.eco = bool(wert)
            elif art == "dampfkessel":
                m.dampf_schalter = bool(wert)
            elif art == "soll_kaffee":
                m.soll_k = int(wert)
            elif art == "soll_dampf":
                m.soll_d = int(wert)
            elif art == "uhr_stellen":
                m.uhr_vor_s = 0
        self.geplant.append((self.ms + verzug, wirkung))

    def _wartung_label(self, art) -> str:
        for x in self.v.daten.get("wartung", []):
            if x["art"] == art:
                return x["label"]
        return str(art)

    # ================================================================ Matter
    def _matter_befehl_pruefen(self, art: str) -> tuple[bool, str | None]:
        """Verfügbarkeit einer Absicht für die Quelle matter in der Lage im Moment (§7 komplett)."""
        zustand = self._maschine()
        return absichten_mod.verfuegbarkeit(self.v, art, "matter", self.stufe, zustand,
                                            self.sperre, self.regeln, self.werte,
                                            sicher=self.bootschutz.aktiv, senden=self.darf_senden,
                                            gesenkt=self._gesenkt())

    def matter_info(self) -> dict:
        if not self.matter.vorhanden:
            fehler(404, "Matter ist nicht eingerichtet", "kein_matter")
        return self.matter.info(self.stufe, self.werte, self._matter_befehl_pruefen, self.simulator, self.muehle.stand())

    def matter_befehl(self, eid, an) -> tuple[int, dict]:
        """Ein Controller schaltet einen Ein/Aus-Endpunkt. Das wird eine Absicht mit Quelle matter und
        läuft durch dieselbe Prüfung wie jede andere (Fern-Ein inklusive). Nie optimistisch: Der
        Ein/Aus-Zustand in Matter folgt erst dem beobachteten Wert."""
        if not isinstance(an, bool):
            fehler(400, "„an“ muss true oder false sein", "ungueltig")
        if eid == matter_mod.MUEHLE and self.muehle.eingerichtet():
            if self.bootschutz.aktiv:                                      # wie matter_n.cpp: der Stand bleibt, wie er ist
                self._journal("matter", "Matter: Mühle abgelehnt: sicherer Modus")
                fehler(423, absichten_mod.SICHER_GRUND, "sicherer_modus")
            return self.muehle.post({"aktion": "schalten", "an": an})      # derselbe Weg wie die Taste in der App
        e = self.matter.endpunkt(eid) if isinstance(eid, int) and not isinstance(eid, bool) else None
        if e is None:
            fehler(404, f"Matter-Endpunkt {eid} gibt es nicht", "nicht_gefunden")
        if e["typ"] != "ein_aus":
            fehler(400, f"Endpunkt {eid} ({e['name']}) ist kein Ein/Aus-Endpunkt", "ungueltig")
        aktiv, grund = self.matter.lage(e, self.stufe, self.werte)
        if not aktiv:
            fehler(409, f"Endpunkt {e['name']} wartet: {grund}", "nicht_verfuegbar")
        b = e["ein" if an else "aus"]
        return self.absicht(b["absicht"], b.get("wert"), "matter")

    def _matter_post(self, k: dict):
        akt = k.get("aktion")
        if not self.matter.vorhanden:
            fehler(404, "Matter ist nicht eingerichtet", "kein_matter")
        if akt == "zuruecksetzen":
            n = self.matter.zuruecksetzen()
            text = f"Matter-Kopplung zurückgesetzt ({n} Steuerung{'' if n == 1 else 'en'} entfernt), wieder kopplungsbereit"
            self._journal("matter", text)
            self._zustand_bauen()
            return 200, {"ok": True, "text": text, "entfernt": n}
        if akt == "kopplung_starten":
            self._journal("matter", "Kopplung aus der Oberfläche gestartet")
            return 200, {"ok": True, "offen_s": 900,
                         "text": "Kopplung 15 Minuten offen: in der Home-App „Gerät hinzufügen“ wählen und den Code scannen"}
        if akt == "koppeln_simulieren":
            if not self.simulator:
                fehler(501, "nicht auf dem Gerät, nur im Simulator", "nur_simulator")
            try:
                c = self.matter.koppeln_simulieren(self.ms, k.get("name"))
            except ValueError as e:
                fehler(409, str(e), "voll")
            text = f"Matter: Steuerung „{c['label']}“ gekoppelt (Fabric {c['fabric_index']}, simuliert)"
            self._journal("matter", text)
            self._zustand_bauen()
            return 200, {"ok": True, "text": text, "controller": c}
        if akt == "befehl_simulieren":
            if not self.simulator:
                fehler(501, "nicht auf dem Gerät, nur im Simulator", "nur_simulator")
            if not self.matter.gekoppelt:
                fehler(409, "keine Steuerung gekoppelt", "nicht_gekoppelt")
            return self.matter_befehl(k.get("endpunkt"), k.get("an"))
        fehler(400, "aktion muss zuruecksetzen, kopplung_starten, koppeln_simulieren oder befehl_simulieren sein",
               "ungueltig")

    # ================================================================ Pläne
    def _plan_zeiten(self, p: dict, d, erw: int) -> tuple:
        """(Zeit am Tag d, Ein, Aus oder None, Aus am Folgetag) eines Plans, der am Tag d beginnt. Ist „aus“ <=
        „zeit“, gehört das Aus zum Folgetag (wie n_api.c)."""
        hh, mm = map(int, p["zeit"].split(":"))
        ziel = datetime(d.year, d.month, d.day, hh, mm)
        ein = ziel - timedelta(seconds=erw + 300) if p.get("art") == "bereit_um" else ziel
        if not p.get("aus"):
            return ziel, ein, None, False
        nacht = p["aus"] <= p["zeit"]
        t = d + timedelta(days=1) if nacht else d
        hh, mm = map(int, p["aus"].split(":"))
        return ziel, ein, datetime(t.year, t.month, t.day, hh, mm), nacht

    def _plan_aktionen(self, ms: int, tage: int = 8) -> list:
        """Alle Aktionen ab gestern (dessen Aus kann heute liegen) bis in tage - 1 Tagen, nach ms sortiert."""
        erw = self.logik.erwartet_s("kalt") or 1980
        heute = datetime.fromtimestamp(ms / 1000).date()
        aus = []
        for p in self.plaene.get("plaene", []):
            if not p.get("aktiv", True):
                continue
            modus = p.get("modus") or "bereit"
            for k in range(-1, tage):
                d = heute + timedelta(days=k)
                if d.isoweekday() not in p.get("tage", []):
                    continue
                ziel, ein, ende, nacht = self._plan_zeiten(p, d, erw)
                if modus == "aus":
                    # Modus aus: nur Standby zur Zeit des Plans
                    aus.append({"art": "standby", "ms": int(ziel.timestamp() * 1000), "plan": p["id"],
                                "zeit": ziel, "zusatz": "", "modus": modus})
                    continue
                zusatz = f" (bereit {p['zeit']})" if p["art"] == "bereit_um" else ""
                if modus == "abgesenkt":
                    zusatz += ", abgesenkt"
                aus.append({"art": "ein", "ms": int(ein.timestamp() * 1000), "plan": p["id"],
                            "zeit": ein, "zusatz": zusatz, "modus": modus})
                if ende:
                    aus.append({"art": "standby", "ms": int(ende.timestamp() * 1000), "plan": p["id"], "zeit": ende,
                                "zusatz": "", "modus": modus, "nacht": nacht})
        return sorted(aus, key=lambda a: a["ms"])

    def _im_fenster(self, ms: int) -> str | None:
        """Modus des Zeitfensters [Ein, Aus), das bei ms läuft, „bereit“ geht vor „abgesenkt“. None = keines."""
        heute = datetime.fromtimestamp(ms / 1000).date()
        erw = self.logik.erwartet_s("kalt") or 1980
        gefunden = None
        for p in self.plaene.get("plaene", []):
            modus = p.get("modus") or "bereit"
            if not p.get("aktiv", True) or not p.get("aus") or modus == "aus":
                continue
            for k in (-1, 0, 1):   # + 1: „bereit um“ beginnt schon vor Mitternacht
                d = heute + timedelta(days=k)
                if d.isoweekday() not in p.get("tage", []):
                    continue
                _, ein, ende, _ = self._plan_zeiten(p, d, erw)
                if int(ein.timestamp() * 1000) <= ms < int(ende.timestamp() * 1000):
                    if modus == "bereit":
                        return "bereit"
                    gefunden = modus
        return gefunden

    def _aus_gedeckt(self, a: dict) -> bool:
        """Ein Aus am Folgetag beendet kein Zeitfenster, das dann noch läuft."""
        return bool(a.get("nacht")) and self._im_fenster(a["ms"]) is not None

    def _fenster_jetzt(self, ms: int) -> str | None:
        """Modus des Plan-Fensters, in dem N gerade steht: [Ein-Zeitpunkt, Aus-Zeit). Nur Pläne mit Aus-Zeit
        bilden ein Fenster. None = kein Fenster (Leerlauf-Regel gilt)."""
        if not self.plaene.get("aktiv") or ms < UHR_GESTELLT_MS or self._abwesend(ms):
            return None
        return self._im_fenster(ms)

    def _abwesend(self, ms: int) -> bool:
        ab = self.plaene.get("abwesend_bis")
        if not ab:
            return False
        try:
            return datetime.fromisoformat(ab).timestamp() * 1000 > ms
        except ValueError:
            return False

    def _plan_grund(self, art: str) -> str | None:
        if not self.plaene.get("aktiv"):
            return "Zeitplan aus"
        ok, grund = absichten_mod.verfuegbarkeit(self.v, art, "zeitplan", self.stufe, "standby",
                                                 self.sperre, self.regeln, self.werte,
                                                 sicher=self.bootschutz.aktiv, senden=self.darf_senden)
        if art == "standby" and not ok and grund == "läuft schon":
            return None
        return None if ok else grund

    def naechster_eintrag(self, ms: int) -> dict | None:
        """Wert plan.naechster: nächster Eintrag der aktiven Pläne (ohne Prüfung, ob N ihn ausführen kann)."""
        if not self.plaene.get("aktiv") or ms < UHR_GESTELLT_MS:
            return None
        ab = self.plaene.get("abwesend_bis")
        ab_ms = None
        if ab:
            try:
                ab_ms = int(datetime.fromisoformat(ab).timestamp() * 1000)
            except ValueError:
                ab_ms = None
        namen = {p["id"]: p for p in self.plaene.get("plaene", [])}
        for a in self._plan_aktionen(ms):
            if a["ms"] <= ms or (ab_ms and a["ms"] < ab_ms) or self._aus_gedeckt(a):
                continue
            p = namen.get(a["plan"], {})
            return {"ms": a["ms"], "art": a["art"], "zeit": a["zeit"].strftime("%H:%M"),
                    "bereit_um": p.get("zeit") if a["art"] == "ein" and p.get("art") == "bereit_um" else None,
                    "plan": a["plan"], "name": p.get("name")}
        return None

    def naechste(self) -> dict | None:
        ms = self.ms
        if ms < UHR_GESTELLT_MS:
            return None
        ab = self.plaene.get("abwesend_bis")
        ab_ms = None
        if ab:
            try:
                ab_ms = int(datetime.fromisoformat(ab).timestamp() * 1000)
            except ValueError:
                ab_ms = None
        for a in self._plan_aktionen(ms):
            if a["ms"] <= ms or (ab_ms and a["ms"] < ab_ms) or self._aus_gedeckt(a):
                continue
            wt = WOCHENTAGE[a["zeit"].weekday()]
            hm = a["zeit"].strftime("%H:%M")
            grund = self._plan_grund(a["art"])
            verb = "ein" if a["art"] == "ein" else "Standby"
            if grund is None:
                text = f"{wt} {hm} {verb}{a['zusatz']}"
            else:
                verb2 = "einschalten" if a["art"] == "ein" else "in Standby schalten"
                text = f"würde {wt} {hm} {verb2}{a['zusatz']} (noch nicht aktiv: {grund})"
            hinweis = None
            if a.get("modus") == "abgesenkt" and a["art"] == "ein":
                ok, g = absichten_mod.grundsaetzlich(self.v, "soll_kaffee", "zeitplan", self.stufe)
                if not ok:
                    hinweis = f"Absenken noch nicht aktiv: {g}"
                    if grund is None:
                        text += f" ({hinweis})"
            return {"art": a["art"], "ms": a["ms"], "plan": a["plan"], "text": text,
                    "aktiv": grund is None, "grund": grund, "modus": a.get("modus", "bereit"), "hinweis": hinweis,
                    "abwesend_bis": ab if ab_ms and ab_ms > ms else None}
        return None

    def _plaene_ausfuehren(self, ms: int) -> None:
        if ms < UHR_GESTELLT_MS or self._abwesend(ms):
            return
        for a in self._plan_aktionen(ms, 2):
            schluessel = (a["plan"], a["art"], a["ms"])
            if a["ms"] <= ms < a["ms"] + 60000 and schluessel not in self.plan_erledigt and not self._aus_gedeckt(a):
                self.plan_erledigt.add(schluessel)
                if self._plan_grund(a["art"]) is None:
                    try:
                        self.absicht(a["art"], None, "zeitplan")
                    except ApiFehler as e:
                        self._journal("plan", f"Plan {a['plan']}: {a['art']} nicht möglich: {e.text}")

    # ================================================================ Prüfungen
    def regeln_pruefen(self, neu: dict) -> tuple[dict, dict]:
        if not isinstance(neu, dict):
            fehler(400, "Körper muss ein Objekt {regel-id: wert} sein", "ungueltig")
        ergebnis = dict(self.regeln)
        felder = {}
        for rid, w in neu.items():
            r = self.v.regel.get(rid)
            if r is None:
                felder[rid] = "unbekannte Regel"
                continue
            if rid == "uhr.zone":
                kurz = uhr_mod.zone(w)
                if kurz is None:
                    felder[rid] = "unbekannte Zeitzone"
                else:
                    ergebnis[rid] = kurz
                continue
            if r.get("nur_lesen"):
                if w != self.regeln.get(rid):
                    felder[rid] = "nur lesen"
                continue
            if "werte" in r:
                if w not in r["werte"]:
                    felder[rid] = "erlaubt: " + ", ".join(map(str, r["werte"]))
                    continue
            elif "bereich" in r and w is None and r.get("standard") is None:
                pass   # wieder „nicht gesetzt“
            elif "bereich" in r:
                if isinstance(w, bool) or not isinstance(w, (int, float)):
                    felder[rid] = "Zahl erwartet"
                    continue
                if regel_ganzzahl(r) and int(w) != w:
                    felder[rid] = "ganze Zahl erwartet"
                    continue
                nk = r.get("nachkomma")
                if nk and abs(w - round(w, nk)) > 1e-9:
                    felder[rid] = f"höchstens {nk} {'Nachkommastelle' if nk == 1 else 'Nachkommastellen'}"
                    continue
                lo, hi = r["bereich"]
                if not (lo <= w <= hi):
                    felder[rid] = f"erlaubt {lo}…{hi}" + (f" {r['einheit']}" if r.get("einheit") else "")
                    continue
                w = int(w) if regel_ganzzahl(r) else float(w)
            elif isinstance(r["standard"], str) and ZEIT_RE.match(r["standard"]):
                if not isinstance(w, str) or not ZEIT_RE.match(w):
                    felder[rid] = "Uhrzeit HH:MM erwartet"
                    continue
            elif type(w) is not type(r["standard"]):
                felder[rid] = "falscher Typ"
                continue
            ergebnis[rid] = w
        self._ziel_reihenfolge(neu, ergebnis, felder)
        return ergebnis, felder

    @staticmethod
    def _ziel_reihenfolge(neu: dict, ergebnis: dict, felder: dict) -> None:
        """von < bis < „zu lang ab“, nur gesetzte Werte und nur, wenn der Aufruf einen der drei nennt (n_api.c). Der Fehler
        steht an einem genannten Feld, je Feld einer."""
        for a, b in ((0, 1), (1, 2), (0, 2)):   # Nachbarn zuerst: ihr Text hilft am meisten
            (ra, na), (rb, nb) = ZIEL_REGELN[a], ZIEL_REGELN[b]
            wa, wb = ergebnis.get(ra), ergebnis.get(rb)
            if wa is None or wb is None or wa < wb or ra in felder or rb in felder or not (ra in neu or rb in neu):
                continue
            if ra in neu:
                felder[ra] = f"muss kleiner sein als „{nb}“ ({wb:g} s)"
            else:
                felder[rb] = f"muss größer sein als „{na}“ ({wa:g} s)"

    def plaene_pruefen(self, liste) -> list:
        if not isinstance(liste, list):
            fehler(400, "„plaene“ muss eine Liste sein", "ungueltig")
        aus, ids = [], set()
        for i, p in enumerate(liste):
            wo = f"Plan {i + 1}"
            if not isinstance(p, dict):
                fehler(400, f"{wo}: Objekt erwartet", "ungueltig")
            tage = p.get("tage")
            if not isinstance(tage, list) or not tage or any(not isinstance(t, int) or not 1 <= t <= 7 for t in tage):
                fehler(400, f"{wo}: Tage müssen 1 (Mo) bis 7 (So) sein, mindestens einer", "ungueltig")
            modus = p.get("modus") or "bereit"
            if modus not in PLAN_MODI:
                fehler(400, f"{wo}: Modus muss bereit, abgesenkt oder aus sein", "ungueltig")
            if modus == "aus" and p.get("art") not in ("bereit_um", "ein_um"):
                p = dict(p, art="ein_um")       # Art spielt bei Modus aus keine Rolle
            if p.get("art") not in ("bereit_um", "ein_um"):
                fehler(400, f"{wo}: Art muss „bereit_um“ oder „ein_um“ sein", "ungueltig")
            if not isinstance(p.get("zeit"), str) or not ZEIT_RE.match(p["zeit"]):
                fehler(400, f"{wo}: Zeit muss HH:MM sein", "ungueltig")
            if p.get("aus") not in (None, "") and (not isinstance(p["aus"], str) or not ZEIT_RE.match(p["aus"])):
                fehler(400, f"{wo}: Aus-Zeit muss HH:MM sein oder leer", "ungueltig")
            if modus == "aus" and p.get("aus"):
                fehler(400, f"{wo}: Modus aus schaltet zur Zeit in Standby, eine Aus-Zeit gibt es dann nicht", "ungueltig")
            if modus == "abgesenkt" and not p.get("aus"):
                fehler(400, f"{wo}: Modus abgesenkt braucht eine Aus-Zeit (Ende des Fensters)", "ungueltig")
            pid = str(p.get("id") or "")
            if not pid or pid in ids:
                n = 1
                while f"p{n}" in ids or any(str(q.get("id")) == f"p{n}" for q in liste):
                    n += 1
                pid = f"p{n}"
            ids.add(pid)
            name = str(p.get("name") or f"Plan {i + 1}")[:40]
            aus.append({"id": pid, "name": name, "tage": sorted(set(tage)), "art": p["art"], "zeit": p["zeit"],
                        "aus": p.get("aus") or None, "modus": modus, "aktiv": bool(p.get("aktiv", True))})
        return aus

    # ================================================================ Auswertungen
    def tage(self, anzahl: int) -> list:
        dosis = self.regeln.get("shot.dosis_doppelt_g")   # None = nicht gesetzt: keine Gramm
        heute = datetime.fromtimestamp(self.ms / 1000).date()
        aus = []
        for k in range(anzahl):
            d = (heute - timedelta(days=k)).isoformat()
            t = self.logik.tageswerte(d, dosis)
            for feld, wid in TAGE_BINDUNG.items():
                if not self.v.verwertbar(wid):
                    t[feld] = None
            aus.append(t)
        return aus

    def energie(self) -> dict:
        p_ok = self.v.verwertbar("netz.leistung_w")
        h_ok = self.v.verwertbar("kessel.kaffee.heizt")
        if h_ok and self.regel_sim is not None and self.regel_sim.original:   # keine Strommessung (n_api.c energie_json)
            p_ok = False
        if p_ok:
            status, herkunft = self.v.status_von("netz.leistung_w"), "gemessen"
        elif h_ok:
            status, herkunft = self.v.status_von("kessel.kaffee.heizt"), "geschaetzt"
        else:
            status, herkunft = self.v.status_von("netz.leistung_w"), None
        preis = self.regeln["energie.preis_ct_kwh"]
        leer = {"status": status, "herkunft": herkunft, "leistung_w": None, "heute_kwh": None, "woche_kwh": None,
                "monat_kwh": None, "preis_ct_kwh": preis, "kosten_monat_eur": None, "warmhalten_w": None,
                "takt": {"pulse_h": None, "anteil": None},
                "lohnt_standby": [{"pause_min": p, "ersparnis_wh": None, "wartezeit_min": None} for p in PAUSEN_MIN],
                "modell": None, "tage": []}
        if herkunft is None:
            return leer
        dosis = self.regeln.get("shot.dosis_doppelt_g")   # None = nicht gesetzt: keine Gramm
        heute = datetime.fromtimestamp(self.ms / 1000).date()
        tage = [(heute - timedelta(days=k)) for k in range(31)]
        kwh = {d: self.logik.tageswerte(d.isoformat(), dosis)["energie_kwh"] for d in tage}
        woche = sum(v or 0 for d, v in kwh.items() if (heute - d).days < 7)
        monat = sum(v or 0 for d, v in kwh.items() if d.month == heute.month and d.year == heute.year)
        wh, pulse, anteil = self.logik.warmhalten()
        e = dict(leer)
        e.update({"leistung_w": None if self.logik.leistung_w is None else round(self.logik.leistung_w, 1),
                  "heute_kwh": kwh.get(heute), "woche_kwh": round(woche, 2), "monat_kwh": round(monat, 2),
                  "kosten_monat_eur": None if preis is None else round(monat * preis / 100.0, 2),
                  "warmhalten_w": None if wh is None else round(wh, 1),
                  "takt": {"pulse_h": None if pulse is None else round(pulse, 1),
                           "anteil": None if anteil is None else round(anteil, 3)}})
        e["lohnt_standby"], e["modell"] = self._lohnt_standby(wh)
        e["tage"] = [self._strom_tag((heute - timedelta(days=k)).isoformat()) for k in range(6, -1, -1)]
        return e

    def _strom_tag(self, d: str) -> dict:
        t = self.logik.tage.get(d)
        da = bool(t and t["energie_bekannt"])
        def kwh(feld, stellen):
            return round(t[feld] / 1000.0, stellen) if da and t.get(feld) is not None else None
        return {"datum": d, "kwh": kwh("energie_wh", 2), "aufheizen_kwh": kwh("auf_wh", 3), "bezug_kwh": kwh("bezug_wh", 3)}

    def _lohnt_standby(self, warmhalten_w):
        """Schätzung aus gemessenen Aufheizungen (Wärmekapazität) und Warmhalten (Verlust)."""
        leer = [{"pause_min": p, "ersparnis_wh": None, "wartezeit_min": None} for p in PAUSEN_MIN]
        kalt = [a for a in self.logik.aufheizungen if a["art"] == "kalt" and not a["abgebrochen"]
                and a.get("energie_bis_z_wh") and a["start_temp"] is not None]
        # Ohne gemeldete Sollwerte keine Schätzung (keine Ersatzwerte)
        sk = self.werte.get("kessel.kaffee.soll", {}).get("wert")
        sd = self.werte.get("kessel.dampf.soll", {}).get("wert")
        if not kalt or not warmhalten_w or not sk or not sd:
            return leer, None
        a = kalt[-1]
        dT = ((sk - a["start_temp"]) + (sd - a["start_temp"])) / 2.0
        if dT <= 5:
            return leer, None
        c_wh = a["energie_bis_z_wh"] / dT                 # Wh/K
        t_mittel = (sk + sd) / 2.0
        k_w = warmhalten_w / max(1.0, t_mittel - RAUM)     # W/K
        tau_s = c_wh * 3600.0 / k_w
        bis_z = a["bis_z_s"] or 1080
        n_s = float(self.regeln["bereitschaft.n_min"]) * 60.0
        aus = []
        for p in PAUSEN_MIN:
            f = 1.0 - math.exp(-p * 60.0 / tau_s)
            e_wieder = c_wh * (t_mittel - RAUM) * f
            ersparnis = warmhalten_w * p / 60.0 - e_wieder
            t_k = RAUM + (sk - RAUM) * (1.0 - f)
            warte = f * bis_z + (0.0 if t_k > float(self.regeln.get("bereitschaft.warm_ab_c", n_logik.WARMSTART_AB_C)) else n_s)
            aus.append({"pause_min": p, "ersparnis_wh": round(ersparnis), "wartezeit_min": round(warte / 60.0, 1)})
        return aus, {"waermekapazitaet_wh_k": round(c_wh, 2), "verlust_w_k": round(k_w, 2), "zeitkonstante_h": round(tau_s / 3600.0, 1)}

    # ================================================================ Rohdaten
    def rohdaten(self) -> dict:
        roh = self.roh
        bedeutung: dict[int, list] = {}
        kandidat: dict[int, list] = {}
        for w in self.v.werte:
            q = w.get("quelle") or {}
            if "vp" in q:
                bedeutung.setdefault(q["vp"], []).append(w["id"])
            for k in w.get("kandidaten") or []:
                kandidat.setdefault(k, []).append(w["id"])
        zeilen = []
        gesehen = set()
        for vp in self.v.vps:
            adrs = [vp["adr"] + i for i in range(vp["wort"])]
            gesehen.update(adrs)
            worte = [roh.wort.get(a) for a in adrs]
            hat = any(x is not None for x in worte)
            um = vp["umrechnung"]
            gedeutet = [None if x is None else n_umrechnen(um, x) for x in worte]
            ids = sorted({i for a in adrs for i in bedeutung.get(a, [])})
            zeilen.append({
                "adr": vp["adr_hex"], "name": vp["name"], "status": vp["status"], "text": vp.get("text"),
                "richtung": vp.get("richtung"), "umrechnung": um,
                "roh": worte if hat else None,
                "wert": (gedeutet[0] if len(gedeutet) == 1 else gedeutet) if hat else None,
                "geaendert_ms": max([roh.geaendert.get(a) or 0 for a in adrs]) or None,
                "empfangen_ms": max([roh.empfangen.get(a) or 0 for a in adrs]) or None,
                "aenderungen": sum(roh.aenderungen.get(a, 0) for a in adrs),
                "im_vertrag": True,
                "werte": [{"id": i, "label": self.v.wert[i]["label"], "status": self.werte[i]["status"],
                           "wert": self.werte[i]["wert"], "roh": self.werte[i].get("roh")} for i in ids],
                "kandidat_fuer": sorted({i for a in adrs for i in kandidat.get(a, [])}),
            })
        for a in sorted(roh.wort):
            if a in gesehen:
                continue
            zeilen.append({"adr": f"{a:04X}", "name": None, "status": None, "text": None, "richtung": None,
                           "umrechnung": None, "roh": [roh.wort[a]], "wert": roh.wort[a],
                           "geaendert_ms": roh.geaendert.get(a), "empfangen_ms": roh.empfangen.get(a),
                           "aenderungen": roh.aenderungen.get(a, 0), "im_vertrag": False, "werte": [], "kandidat_fuer": []})
        return {"vps": zeilen, "seite": roh.wort.get(0x1001), "letzte_taste": roh.letzte_taste,
                "ms": self.ms, "protokoll": list(reversed(roh.protokoll))[:150]}

    def _marke_replay(self, ms: int, text: str) -> None:
        self.roh.marke(ms, text)
        self._journal("marke", text)

    # ================================================================ System
    def system(self) -> dict:
        z = self.v.zaehlung()
        ab = {}
        for a in self.v.absichten:
            ab[a["status"]] = ab.get(a["status"], 0) + 1
        d = self.display
        return {
            "simulator": self.simulator, "stufe": self.stufe, "stufen": self.v.stufen,
            "modus": "replay" if self.replay else "modell", "zeitraffer": self.faktor,
            "replay": self.replay.info() if self.replay else None,
            "n": {"fw": FW, "laufzeit_s": int(time.time() - self.start_real), "heap_frei": None,
                  "heap_min": None, "start_stapel_frei": None,
                  "wlan": {"ssid": "Simulator", "rssi": -58, "ip": "127.0.0.1", "dauernd": not self._bluetooth() and self.rz_an() is not False},
                  "bluetooth": self._bluetooth(),
                  "ntp": {"ok": True, "letzte_ms": self.ntp_ms}},
            "b": {"fw": None, "verbunden": self.verbindung != "still"},
            "display": {"verbunden": d["verbunden"], "fw": d["fw"], "link": d["link"], "seit_ms": d["seit_ms"],
                        "beruehrung_ms": d["beruehrung_ms"], "verworfen": d["verworfen"]},
            "leitung": {"m_d": {"baud": 115200, "rahmen": self.rahmen_m_d or self.roh.rahmen, "crc_fehler": 0, "abbrueche": 0},
                        "d_m": {"baud": 115200, "rahmen": self.rahmen_d_m, "crc_fehler": 0, "abbrueche": 0},
                        **({"bruecke": dict(self.bruecke)} if self.bruecke else {}),
                        **({"platine": self._platine_json()} if self.platine else {})},
            "speicher": {"verlauf_1s_h": 1, "verlauf_1min_h": 48, "tage": 40, "bezuege": self.logik.bezuege.maxlen,
                         "aufheizungen": self.logik.aufheizungen.maxlen, "dauerhaft": self.daten.info()},
            "vertrag": {"stand": self.v.stand, "art": self.v.art, "pfad": Path(self.v.pfad).name,
                        "werte": z, "absichten": ab,
                        "kodierer": Path(self.kv.pfad).name},
            "bootschutz": self.bootschutz.sicht(self.ms, self.regeln),
        }

    # ================================================================ Trägerplatine (n_platine.c, vereinfacht)
    def _platine_setzen(self, spricht: str):
        from regel import Regel
        if self.platine_regel is None:
            from platine_api import PlatineApi
            self.platine_regel = Regel("bereit", getattr(self, "faktor", 1.0), geraet="originalplatine")
            self.platine_api = PlatineApi(self)
        self.platine = spricht
        self.platine_wechsel += spricht != "nichts"

    def _ersatz(self) -> bool:
        """Wie nrk_ersatz: Regelrechner da und auf der Ersatzplatine (Mini-Display, STM32-Update nur dort)."""
        return self.regel_sim is not None and self.regel_sim.geraet == "ersatzplatine"

    def _platine_wahl(self) -> str:
        """An CN4 zählt die Einstellung nicht (leitung_platine_wahl)."""
        return "eigen" if self.cn4 else self.regeln.get("platine.software", "auto")

    def _platine_quelle(self):
        """Quelle wie nsw_quelle: feste Wahl gilt sofort, sonst die gehörte Software; hört N nichts, bleibt die bisherige."""
        if not self.platine:
            return
        wahl = self._platine_wahl()
        ziel = wahl if wahl != "auto" else self.platine
        if ziel not in ("nichts", "lader"):    # der Lader spricht dieselbe Sprache, er schickt nur keine Werte
            self.regel_sim = self.platine_regel if ziel == "eigen" else None
        self.platine_api.tick(0.0)

    def _bluetooth(self) -> bool:
        """Läuft wie am Gerät (n_funk.h) nur für die erste Kopplung"""
        return not self.matter.gekoppelt and self.regeln.get("funk.bluetooth") != "aus"

    def _platine_json(self) -> dict:
        wahl = self._platine_wahl()
        spricht = {"nichts": None, "lader": "eigen"}.get(self.platine, self.platine)
        gehoert = spricht if wahl in ("auto", spricht) else None
        return {**PLATINE_LEER, "wahl": wahl, "erkannt": gehoert, "quelle": "eigen" if self.regel_sim else "original",
                "rahmen_original": 1240 if self.platine == "original" else 0,
                "rahmen_eigen": 1240 if spricht == "eigen" else 0, "wechsel": self.platine_wechsel}

    # ================================================================ API
    def api(self, methode: str, pfad: str, query: dict, koerper, quelle: str = "web") -> tuple[int, object]:
        try:
            with self.lock:
                return self._api(methode, pfad, query, koerper, quelle)
        except ApiFehler as e:
            o = {"fehler": e.text, "code": e.code}
            o.update(e.extra)
            return e.status, o

    @staticmethod
    def wlan_netze() -> dict:
        return {"netze": [{"ssid": "Heimnetz", "rssi": -48, "offen": False},
                          {"ssid": "Nachbar", "rssi": -77, "offen": False}]}

    def _api(self, methode, pfad, q, k, quelle):
        p = pfad.rstrip("/")
        if not p.startswith("/api/v1/"):
            fehler(404, "unbekannter Pfad", "pfad")
        r = p[len("/api/v1/"):]
        # Sicherer Modus: Web und Matter nur lesend. Schreiben geht nur noch vom Gerät (Quelle lokal).
        # POST absicht prüft selbst (§7 Schritt 3a, Beenden des Modus geht immer), sim ist der Testtreiber.
        if (methode != "GET" and self.bootschutz.aktiv and quelle != "lokal"
                and r not in ("absicht", "sim")
                and r not in ("wlan", "wlan/netze")
                and not (r == "matter" and isinstance(k, dict) and k.get("aktion") == "kopplung_starten")):
            fehler(423, absichten_mod.SICHER_GRUND, "sicherer_modus")
        if r in ("muehle", "mqtt", "waage", "waage/dosis"):
            teil = getattr(self, r.replace("/", "_"))
            if methode == "GET":
                return 200, teil.stand()
            if methode == "POST":
                return teil.post(k)
            fehler(405, "Methode nicht erlaubt", "methode")
        if r.startswith("platine/"):
            if self.platine_api is None:
                fehler(404, "keine Originalplatine", "keine_platine")
            return self.platine_api.api(methode, r, k, quelle)
        if r == "sim/lagen" and methode == "GET" and self.platine_api is not None:
            return 200, self.platine_api.lagen_json()
        if r == "regel/waage" and self.waage_live is not None and self.regel_sim is not None:
            if methode == "GET":
                return 200, self.waage_live.json()
            if methode == "POST":
                st, a = self.waage_live.post(k)
                if st >= 400:
                    fehler(st, a["fehler"], "eingabe")
                self._zustand_bauen()
                return st, a
        if self.regel_sim is not None and (r == "regel" or r.startswith("regel/")):
            return self.regel_sim.api(methode, r, q, k, quelle, self)
        if self._ersatz() and r in ("mini/mitschnitt", "mini/status") and methode == "GET":
            from regel import diagnose_muster   # Musterdaten aus dem echten Kern, Mini-Display sendet nichts
            return 200, diagnose_muster()[r]
        if self._ersatz() and r == "mini/mitschnitt/loeschen" and methode == "POST":
            return 200, {"ok": True}
        x = self.rezepte.api(methode, r, q, k, quelle)   # Rezepte und Logbuch
        if x is not None:
            if x[0] >= 400:
                fehler(x[0], x[1]["fehler"], x[1]["code"], **{a: b for a, b in x[1].items() if a not in ("fehler", "code")})
            return x
        if r == "uhr":
            if methode == "GET":
                return 200, self.uhr.stand(self.regeln, self.ms)
            if methode == "POST":
                st, a = self.uhr.post(self.regeln, self.ms, k)
                if st >= 400:
                    fehler(st, a["fehler"], a["code"])
                return st, a
        if methode == "GET":
            if r == "zustand":
                return 200, self.zustand_web if quelle == "web" else self.zustand_lokal
            if r == "vertrag":
                return 200, self.v.daten
            if r.startswith("absicht/"):
                try:
                    e = self.abs.finden(int(r.split("/", 1)[1]))
                except ValueError:
                    e = None
                if e is None:
                    fehler(404, "Absicht nicht gefunden", "nicht_gefunden")
                return 200, e
            if r == "verlauf":
                bereich = q.get("bereich", "1h")
                if bereich not in ("30min", "1h", "48h"):
                    fehler(400, "bereich muss 30min, 1h oder 48h sein", "ungueltig")
                ids = [x for x in (q.get("werte") or "kessel.kaffee.ist,kessel.dampf.ist").split(",") if x]
                unbekannt = [x for x in ids if x not in self.v.wert]
                if unbekannt:
                    fehler(400, "unbekannter Wert: " + ", ".join(unbekannt), "ungueltig")
                d = self.verlauf.abfrage(bereich, ids)
                d["status"] = {i: self.v.status_von(i) for i in ids}
                return 200, d
            if r == "bezuege":
                n = _zahl(q.get("anzahl"), 50, 1, 1000)
                st = self.v.status_von("bezug.laeuft")
                liste = [] if st not in VERWERTBAR else list(reversed(self.logik.bezuege))[:n]
                return 200, {"status": st, "bezuege": liste}
            if r == "aufheizungen":
                n = _zahl(q.get("anzahl"), 20, 1, 60)
                liste = list(reversed(self.logik.aufheizungen))[:n]
                return 200, {"aufheizungen": liste, "mittel_kalt_s": self.logik.erwartet_s("kalt"),
                             "mittel_warm_s": self.logik.erwartet_s("warm"), "ueblich": self.logik.ueblich(),
                             "laufend": _ohne(self.logik.aufheizung, ("naechste_ms",)) if self.logik.aufheizung else None}
            if r == "tage":
                return 200, {"tage": self.tage(_zahl(q.get("anzahl"), 30, 1, 32))}
            if r == "energie":
                return 200, self.energie()
            if r == "plaene":
                d = dict(self.plaene)
                d["naechste"] = self.naechste()
                d["erwartet_s"] = self.logik.erwartet_s("kalt")
                d["leerlauf"] = self.leerlauf_sicht()
                return 200, d
            if r == "wartung":
                return 200, self.wartung_sicht()
            if r == "regeln":
                return 200, dict(self.regeln)
            if r == "system":
                return 200, self.system()
            if r == "wlan/netze":
                return 200, self.wlan_netze()
            if r == "rohdaten":
                return 200, self.rohdaten()
            if r == "matter":
                return 200, self.matter_info()
            if r == "journal":
                n = _zahl(q.get("anzahl"), 200, 1, 500)
                return 200, {"eintraege": list(reversed(self.journal_liste))[:n]}
            if r == "admin/sicherung":
                return 200, {"schema": 1, "erstellt": iso_zone(self.ms), "fw": FW,
                             "regeln": self.regeln, "plaene": {"aktiv": self.plaene["aktiv"],
                                                               "abwesend_bis": self.plaene["abwesend_bis"],
                                                               "plaene": self.plaene["plaene"]}}
            fehler(404, "unbekannter Pfad", "pfad")
        if methode == "POST":
            if r == "absicht":
                if not isinstance(k, dict) or "art" not in k:
                    fehler(400, "Körper {\"art\": …, \"wert\": …} erwartet", "ungueltig")
                return self.absicht(str(k["art"]), k.get("wert"), quelle)
            if r == "marke":
                text = str((k or {}).get("text") or "Marke").strip()[:120]
                self.roh.marke(self.ms, text)
                self._journal("marke", text)
                return 200, {"ok": True, "ms": self.ms}
            if r == "admin/sicherung":
                if not isinstance(k, dict):
                    fehler(400, "Sicherung muss ein JSON-Objekt sein", "ungueltig")
                regeln, felder = self.regeln_pruefen({x: y for x, y in (k.get("regeln") or {}).items()
                                                      if not (self.v.regel.get(x) or {}).get("nur_lesen")
                                                      and not (x == "uhr.zone" and uhr_mod.zone(y) is None)})
                if felder:
                    fehler(400, "Regeln in der Sicherung ungültig", "ungueltig", felder=felder)
                pl = k.get("plaene") or {}
                liste = self.plaene_pruefen(pl.get("plaene", self.plaene["plaene"]))
                geaendert = [x for x in regeln if regeln[x] != self.regeln.get(x)]
                self.regeln = regeln
                self.uhr.quelle(regeln.get("uhr.quelle", "internet"))
                self.plaene["plaene"] = liste
                if "aktiv" in pl:
                    self.plaene["aktiv"] = bool(pl["aktiv"])
                if "abwesend_bis" in pl:
                    self.plaene["abwesend_bis"] = pl["abwesend_bis"]
                self._einstellungen_speichern()
                self._journal("admin", "Sicherung eingelesen")
                if geaendert:
                    self._journal("regeln", "Regeln geändert: " + ", ".join(geaendert))
                return 200, {"ok": True}
            if r == "admin/neustart":
                self.daten.sichern(self)
                self._neustart()
                return 200, {"ok": True, "text": "ESP neu gestartet (Simulator: Modell zurückgesetzt)"}
            if r == "admin/ota":
                fehler(501, "nicht im Simulator", "nicht_im_simulator")
            if r == "wlan/netze":
                return 200, self.wlan_netze()   # auf dem Gerät stößt nur POST die Suche an, hier gibt es nichts zu suchen
            if r == "wlan":
                if not isinstance(k, dict) or not isinstance(k.get("ssid"), str) or not 0 < len(k["ssid"]) <= 32:
                    fehler(400, "WLAN-Name fehlt oder ist länger als 32 Zeichen", "ungueltig")
                pw = k.get("passwort") or ""
                if not isinstance(pw, str) or len(pw) > 64 or 0 < len(pw) < 8:
                    fehler(400, "Das WLAN-Passwort hat 8 bis 64 Zeichen (leer nur bei offenem WLAN)", "ungueltig")
                text = f"WLAN „{k['ssid']}“ hinterlegt, verbinde"
                self._journal("system", text)
                return 200, {"ok": True, "text": text}
            if r == "matter":
                if not isinstance(k, dict):
                    fehler(400, "Körper {\"aktion\": …} erwartet", "ungueltig")
                return self._matter_post(k)
            if r == "sim":
                return self._sim(k or {})
            fehler(404, "unbekannter Pfad", "pfad")
        if methode == "PUT":
            if r == "regeln":
                regeln, felder = self.regeln_pruefen(k)
                if felder:
                    fehler(400, "Regeln ungültig: " + "; ".join(f"{a}: {b}" for a, b in felder.items()), "ungueltig", felder=felder)
                geaendert = [x for x in regeln if regeln[x] != self.regeln.get(x)]
                if any(regeln.get(x) is not None and regeln.get(x) != self.regeln.get(x)
                       for x in ("shot.ziel_von_s", "shot.ziel_bis_s")) and not self.anw_schreibt:
                    self.rezepte.ziel_hand = True      # von Hand: gilt bis zum nächsten Anwenden
                self.regeln = regeln
                self.uhr.quelle(regeln.get("uhr.quelle", "internet"))
                self._einstellungen_speichern()
                if geaendert:
                    self._journal("regeln", "Regeln geändert: " + ", ".join(geaendert))
                return 200, dict(self.regeln)
            if r == "plaene":
                if not isinstance(k, dict):
                    fehler(400, "Körper {\"plaene\": […]} erwartet", "ungueltig")
                self.plaene["plaene"] = self.plaene_pruefen(k.get("plaene"))
                self._einstellungen_speichern()
                self._journal("plaene", f"Pläne gespeichert ({len(self.plaene['plaene'])})")
                d = dict(self.plaene)
                d["naechste"] = self.naechste()
                d["leerlauf"] = self.leerlauf_sicht()
                return 200, d
            fehler(404, "unbekannter Pfad", "pfad")
        fehler(405, "Methode nicht erlaubt", "methode")

    def _neustart(self) -> None:
        if self.modell is not None:
            alt = self.modell
            self.modell = self._modell_neu(random.Random(self.rng.random()))
            self.modell.netz = False
            self.modell.t_k, self.modell.t_d = alt.t_k, alt.t_d
            self.modell.netz_ein(self.ms)
        self.geplant.clear()
        self.scheitern = False
        self.bootschutz.start(self.ms, False, self.regeln)   # geplanter Neustart: zählt nicht
        self.leerlauf.neustart()
        self._journal("system", "Neustart des ESP (Simulator: Modell zurückgesetzt, Netz ein)")

    def _absturz(self, anzahl: int) -> str:
        """Unerwartete Neustarts von N (Absturz/Watchdog). Die Maschine läuft weiter."""
        griff = False
        for _ in range(anzahl):
            griff = self.bootschutz.start(self.ms, True, self.regeln) or griff
        self.geplant.clear()                  # laufende Tastenfolgen bricht ein Absturz ab
        self.leerlauf.neustart()
        self.n_pause_bis = 0.0
        if griff:
            if self.modell is not None:
                self.modell.box["modus"] = "PASSIV"
            self._journal("system", f"Sicherer Modus greift: {self.bootschutz.zaehler} unerwartete Neustarts in Folge, "
                                    "nur Anzeige und Tasten am Display, Web und Matter nur lesend")
        self._einstellungen_speichern()
        return (f"Simulator: {anzahl}× Absturz des ESP (Neustarts in Folge: {self.bootschutz.zaehler}"
                + (", sicherer Modus aktiv)" if self.bootschutz.aktiv else ")"))

    def _sim(self, k: dict):
        akt = k.get("aktion")
        m = self.modell
        braucht_modell = akt in ("ein", "aus", "standby", "bezug", "fehler", "datenabriss", "szenario", "taste", "platine", "lage")
        if braucht_modell and m is None:
            fehler(409, "im Replay nicht möglich", "replay")
        text = None
        if akt == "ein":
            m.ein(self.ms)
            text = "Simulator: Ein"
        elif akt == "aus":
            m.netz_aus()
            text = "Simulator: Netz aus"
        elif akt == "standby":
            m.in_standby()
            text = "Simulator: Standby"
        elif akt == "bezug":
            d = float(k.get("dauer_s", 27))
            if not 0.2 <= d <= 180:
                fehler(400, "dauer_s 0,2…180", "ungueltig")
            if not m.bezug_starten(self.ms, d):
                fehler(409, "Bezug geht gerade nicht (aus, Standby oder Bezug läuft)", "nicht_moeglich")
            text = f"Simulator: Bezug {d:g} s"
        elif akt == "fehler":
            m.fehler = int(k.get("nummer", 1))
            text = f"Simulator: Fehler {m.fehler}"
        elif akt == "datenabriss":
            d = float(k.get("dauer_s", 10))
            m.abriss_bis_ms = self.ms + int(d * 1000)
            text = f"Simulator: Datenabriss {d:g} s"
        elif akt == "n_pause":
            d = min(120.0, float(k.get("dauer_s", 5)))
            self.n_pause_bis = time.time() + d
            text = f"Simulator: ESP antwortet {d:g} s nicht"
        elif akt == "taste":
            c = k.get("code", 1)
            if isinstance(c, bool) or not isinstance(c, int) or not 1 <= c <= 0xFFFF:
                fehler(400, "code 1…65535", "ungueltig")
            m.taste(self.ms, c)
            text = f"Simulator: Taste {c} am Original-Display"
        elif akt == "absturz":
            n = k.get("anzahl", 1)
            if isinstance(n, bool) or not isinstance(n, int) or not 1 <= n <= 10:
                fehler(400, "anzahl 1…10", "ungueltig")
            text = self._absturz(n)
        elif akt == "waage":
            text = self.waage_live.sim(k) if self.waage_live is not None else None
            if text is None:
                fehler(400, "lage, grund oder platine unbekannt, oder keine eigene Software", "ungueltig")
            text = "Simulator: " + text
        elif akt == "naechste_absicht_scheitert":
            self.scheitern = True
            text = "Simulator: nächste Absicht scheitert"
        elif akt == "zeitraffer":
            f = float(k.get("faktor", 1))
            if not 1 <= f <= 60:
                fehler(400, "faktor 1…60", "ungueltig")
            self.faktor = f
            text = f"Simulator: Zeitraffer {f:g}×"
        elif akt == "stufe":
            s = str(k.get("stufe"))
            if s not in self.v.stufen:
                fehler(400, "Stufe muss eine von " + ", ".join(self.v.stufen) + " sein", "ungueltig")
            self.stufe = s
            text = f"Simulator: Stufe {s}"
        elif akt == "bruecke":
            # Wie n_api.c (leitung.bruecke): N gibt den Block nur in der Brücke aus. "aus": true nimmt ihn weg.
            if k.get("aus"):
                self.bruecke = None
                text = "Simulator: Brücke aus"
            else:
                felder = k.get("felder") or {}
                unbekannt = sorted(set(felder) - set(BRUECKE_LEER))
                if unbekannt:
                    fehler(400, "unbekannte Felder: " + ", ".join(unbekannt), "ungueltig")
                self.bruecke = {**(self.bruecke or BRUECKE_LEER), **felder}
                text = "Simulator: Brücke " + str(self.bruecke["betrieb"])
        elif akt == "platine":
            # Trägerplatine: Software der Originalplatine tauschen, während N läuft
            s = str(k.get("spricht"))
            if s not in ("original", "eigen", "nichts"):
                fehler(400, "spricht: original, eigen oder nichts", "ungueltig")
            self._platine_setzen(s)
            # freigabe false = Firmware ohne Sendefreigabe: N antwortet nicht, die Originalsoftware bleibt bei ihren Startrahmen
            self.darf_senden = self.platine_regel.senden = bool(k.get("freigabe", True))
            m.ohne_antwort = s == "original" and not self.darf_senden
            text = f"Simulator: Auf der Platine spricht {s}" + ("" if self.darf_senden else ", ohne Sendefreigabe")
        elif akt == "lage":
            # Lagen der Originalplatine mit eigener Software: LAGEN in platine_api.py
            from regel import Fehler
            if self.platine_api is None:
                fehler(409, "nur mit --platine", "nicht_moeglich")
            try:
                text = "Simulator: " + self.platine_api.lage(str(k.get("name")), k.get("wert"))
            except Fehler as e:
                fehler(e.status, e.text, e.code)
        elif akt == "senden":
            # Nur mithören (Originaldisplay hängt weiter an der Platine): Werte kommen, aber N darf nichts senden
            self.darf_senden = bool(k.get("an", True))
            text = "Simulator: Senden " + ("freigegeben" if self.darf_senden else "nicht freigegeben, nur mithören")
        elif akt == "szenario":
            name = str(k.get("name"))
            if not m.szenario(name, self.ms):
                fehler(400, "Szenario: kalt, aufheizen, bereit, bezug, fehler, standby, aus", "ungueltig")
            if name == "kalt":
                m.netz_ein(self.ms)
            self.logik.letztes_bezug_ende_ms = None
            text = f"Simulator: Szenario {name}"
        else:
            fehler(400, "unbekannte aktion", "ungueltig")
        self._journal("sim", text)
        self._zustand_bauen()
        return 200, {"ok": True, "text": text}


def n_umrechnen(um, x):
    from kodec import umrechnen
    return umrechnen(um, x)


def _zahl(s, standard: int, lo: int, hi: int) -> int:
    try:
        return max(lo, min(hi, int(s)))
    except (TypeError, ValueError):
        return standard


def _ohne(d: dict, schluessel) -> dict:
    return {k: v for k, v in d.items() if k not in schluessel}
