"""Rezepte und Shot-Logbuch, wie n_rezepte.c.

Felder und API: docs/schnittstellen.md. Der Kern legt Rezepte und Logbuch in zwei Bänken je Art im Flash ab; hier
liegen sie im Speicher und in der Datei von daten_speicher.py. Grenzen und Verdrängung rechnen mit denselben
Satzgrößen wie der Kern (Kopf 12 Byte, Nutzlast auf 4 Byte aufgefüllt, Texte als UTF-8-Bytes), damit Belegung,
Grenzen und herausfallende Einträge gleich sind.

Intern wie im Kern: Dosis und Ausbeute in 0,1 g (0 = nicht gesetzt), Zielfenster, Soll und Bewertung 0 = nicht
gesetzt, Texte "" = nicht gesetzt. Nach außen wird daraus null.
"""
from __future__ import annotations

import math
from collections import deque

from n_logik import lokal

SEKTOR = 4096
BANK_KOPF = 16
SATZ_KOPF = 12
UHR_AB_MS = 1735689600000            # NSP_UHR_AB_MS: davor ist die Uhr nicht gestellt
NSP_S_REZEPTE = 8                    # Sektoren
NSP_S_LOGBUCH = 24
SOLL_KAFFEE, SOLL_DAMPF = (40, 100), (40, 126)   # wie die Absichten soll_kaffee/soll_dampf im Vertrag (test_rezepte.py)
ZIEL_BEREICH = (10, 60)                # Zielzeit in s, wie die Regeln shot.ziel_* (ZIEL_LO, ZIEL_HI im Kern)
REZEPTE_MAX = 20                     # NRZ_REZEPTE_MAX
REZEPTE_PLAETZE = 32                 # NRZ_REZEPTE_PLAETZE: gelesen wird auch ein älterer Stand mit mehr
EINTRAEGE_MAX = 500                  # NRZ_EINTRAEGE_MAX
KEIN_SOLL = 0xFF
VORBR_N = 32                         # NRZ_VORBR_N: so viele Bezüge zurück ist das Vorbrühen gemerkt (nur im RAM)
DOSIS_MAX = 65535                    # 6553,5 g (0,1 g in 16 Bit)

R_TEXTE = ("kurzname", "bohne", "roester", "roestdatum", "getraenk", "mahlgrad", "notiz")
R_ZEICHEN = {"kurzname": 16, "bohne": 40, "roester": 40, "roestdatum": 10, "getraenk": 24, "mahlgrad": 16,
             "notiz": 120}
R_FEST = 18
R_VORBR = 5                          # Schwanz nur bei gesetztem Vorbrühen: Art, an, Pause
R_ENDE = 2                           # dahinter, nur wenn das Rezept das Ende des Bezugs festlegt
ENDE_ART = ("aus", "gewicht", "zeit", "zuerst", "verhaeltnis")   # gespeichert als Platz + 1, 0 = wie allgemein eingestellt
VB_OHNE, VB_AUS, VB_AN = 0, 1, 2
VORBR_ZEIT = {"vorbruehen_ms": ("vorbr_ms", 500, 8000), "vorbruehen_pause_ms": ("vorbr_pause_ms", 500, 10000)}   # wie rr_einst.h
E_FEST = 31
META_GROESSE = SATZ_KOPF + 12        # nächste id, aktiv, Standard
TEILE = ("kaffee_soll", "dampf_soll", "vorbruehen", "zielfenster")
TEIL_NAME = ("Kaffee-Soll", "Dampf-Soll", "Vorbrühen", "Shot-Ziel")
ANW_FRIST_MS, ANW_WARTEN_MS = 20000, 60000
WEG_GROESSE = SATZ_KOPF + 4


def _auf4(n: int) -> int:
    return (n + 3) & ~3


def _bytes(s: str) -> int:
    return len(s.encode("utf-8"))


E_MIN_GROESSE = SATZ_KOPF + _auf4(E_FEST + 4)


def rezept_groesse(r: dict) -> int:
    ende = bool(r["ende_art"] or r["ende_s"] or r["sieb"])
    return SATZ_KOPF + _auf4(R_FEST + 2 * len(R_TEXTE) + sum(_bytes(r[t]) for t in R_TEXTE) + (R_VORBR if r["vorbr"] or ende else 0) +
                             (R_ENDE if ende else 0) + (1 if r["sieb"] else 0))


def eintrag_groesse(e: dict) -> int:
    return SATZ_KOPF + _auf4(E_FEST + 4 + _bytes(e["mahlgrad"]) + _bytes(e["notiz"]))


def _ist_zahl(x) -> bool:
    return isinstance(x, (int, float)) and not isinstance(x, bool) and math.isfinite(x)


def _ganz(x) -> bool:
    return _ist_zahl(x) and float(x).is_integer()


def _dosis(x):
    """(Fehlertext, Wert in 0,1 g); null → 0."""
    if x is None:
        return None, 0
    if not _ist_zahl(x):
        return "Zahl erwartet", 0
    v = float(x)
    if not v > 0 or v > DOSIS_MAX / 10.0:
        return "größer als 0 und höchstens 6553,5", 0
    z = math.floor(v * 10.0 + 0.5)
    if abs(v * 10.0 - z) > 1e-6:
        return "in Schritten von 0,1", 0
    return None, int(z)


def _ganzzahl(x, lo: int, hi: int, bereich: str):
    if x is None:
        return None, 0
    if not _ganz(x):
        return "ganze Zahl erwartet", 0
    if x < lo or x > hi:
        return bereich, 0
    return None, int(x)


def _text(x, max_zeichen: int):
    if x is None:
        return None, ""
    if not isinstance(x, str):
        return "Text erwartet", ""
    if len(x) > max_zeichen:
        return f"höchstens {max_zeichen} Zeichen", ""
    return None, x


def _datum_gueltig(j: int, m: int, t: int) -> bool:
    tage = [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31]
    if j < 1 or j > 9999 or m < 1 or m > 12 or t < 1:
        return False
    mx = tage[m - 1]
    if m == 2 and ((j % 4 == 0 and j % 100 != 0) or j % 400 == 0):
        mx = 29
    return t <= mx


def _datum_ok(s: str) -> bool:
    if len(s.encode("utf-8")) != 10 or s[4] != "-" or s[7] != "-":
        return False
    if any(not ("0" <= c <= "9") for i, c in enumerate(s) if i not in (4, 7)):
        return False
    return _datum_gueltig(int(s[:4]), int(s[5:7]), int(s[8:10]))


def zahl_pfad(s: str) -> int | None:
    """Wie zahl_pfad in n_rezepte.c: Ziffern ohne führende 0, höchstens 2147483647."""
    if not s or s[0] == "0" or any(not ("0" <= c <= "9") for c in s):
        return None
    v = int(s)
    return v if v <= 2147483647 else None


def _q_zahl(s, standard: int, lo: int, hi: int) -> int:
    try:
        return max(lo, min(hi, int(s)))
    except (TypeError, ValueError):
        return standard


def _f(status: int, text: str, code: str, **extra):
    o = {"fehler": text, "code": code}
    o.update(extra)
    return status, o


def _leeres_rezept(rid: int) -> dict:
    r = {"id": rid, "bestes": 0, "dosis": 0, "ausbeute": 0, "von": 0, "bis": 0, "kaffee": 0, "dampf": 0}
    r.update({t: "" for t in R_TEXTE})
    r.update(vorbr=VB_OHNE, vorbr_ms=0, vorbr_pause_ms=0, ende_art=0, ende_s=0, sieb=0)
    return r


class Rezepte:
    def __init__(self, sektoren_rezepte: int = NSP_S_REZEPTE, sektoren_logbuch: int = NSP_S_LOGBUCH):
        self.nutzbar_r = sektoren_rezepte // 2 * SEKTOR - BANK_KOPF
        self.nutzbar_e = sektoren_logbuch // 2 * SEKTOR - BANK_KOPF
        self.naechste_id = 1
        self.aktiv_id = 0
        self.standard_id = 0
        self.war_an = False
        self.ziel_hand = False       # Zielfenster von Hand: gilt statt des Rezepts, bis neu angewendet wird
        self.anw = None              # laufendes „Anwenden“ (wie nrz_anw_t)
        self.maschine = None         # der Kern (kern.py): Absichten, Regeln, Hauptplatine
        self.rezepte: dict[int, dict] = {}
        self.logbuch: dict[int, dict] = {}
        self.vorbr = deque(maxlen=VORBR_N)   # (nr, Vorbrühen beim Bezugsstart), nicht gesichert
        self.wiegung: dict[int, tuple] = {}   # nr → (Block „waage“, Kurve), im Simulator nicht gesichert
        self.sichern = None          # Rückruf nach jeder Änderung (daten_speicher)
        self.geaendert = None        # Rückruf: neu bewerten (n_logik)

    # ------------------------------------------------------------ Bestand
    @property
    def aktiv(self) -> dict | None:
        return self.rezepte.get(self.aktiv_id)

    def rezept(self, rid: int) -> dict | None:
        return self.rezepte.get(rid) if rid else None

    def r_bytes(self) -> int:
        return META_GROESSE + sum(rezept_groesse(r) for r in self.rezepte.values())

    def e_bytes(self) -> int:
        return sum(eintrag_groesse(e) for e in self.logbuch.values())

    def eintraege_max(self) -> int:
        return min(EINTRAEGE_MAX, self.nutzbar_e // E_MIN_GROESSE)

    def _fertig(self) -> None:
        if self.sichern:
            self.sichern(self.stand())
        if self.geaendert:
            self.geaendert()

    def stand(self) -> dict:
        return {"naechste_id": self.naechste_id, "aktiv": self.aktiv_id, "standard": self.standard_id,
                "rezepte": [dict(r) for _, r in sorted(self.rezepte.items())],
                "logbuch": [dict(e) for _, e in sorted(self.logbuch.items())]}

    def laden(self, d) -> None:
        """Gesicherten Stand übernehmen; Unlesbares wird übersprungen (wie ein kaputter Satz im Kern)."""
        if not isinstance(d, dict):
            return
        self.naechste_id = max(1, int(d.get("naechste_id") or 1))
        for r in d.get("rezepte") or []:
            try:
                x = _leeres_rezept(int(r["id"]))
                for k in x:   # Felder, die es bei älteren Ständen noch nicht gab, bleiben leer
                    if not (k.startswith(("vorbr", "ende_", "sieb")) and k not in r):
                        x[k] = type(x[k])(r[k])
            except (KeyError, TypeError, ValueError):
                continue
            if len(self.rezepte) < REZEPTE_PLAETZE or x["id"] in self.rezepte:
                self.rezepte[x["id"]] = x
            self.naechste_id = max(self.naechste_id, x["id"] + 1)
        for e in d.get("logbuch") or []:
            try:
                x = {"nr": int(e["nr"]), "rezept": int(e["rezept"]), "start_ms": int(e["start_ms"]),
                     "uhr": bool(e["uhr"]), "dauer_s": float(e["dauer_s"]), "soll": int(e["soll"]),
                     "dosis": int(e["dosis"]), "ausbeute": int(e["ausbeute"]), "bewertung": int(e["bewertung"]),
                     "mahlgrad": str(e["mahlgrad"]), "notiz": str(e["notiz"])}
            except (KeyError, TypeError, ValueError):
                continue
            self.logbuch[x["nr"]] = x
        a = int(d.get("aktiv") or 0)
        self.aktiv_id = a if a in self.rezepte else 0
        s = int(d.get("standard") or 0)
        self.standard_id = s if s in self.rezepte else 0

    # ------------------------------------------------------------ JSON
    @staticmethod
    def _dosis_json(v: int):
        return v / 10.0 if v else None

    def rezept_json(self, r: dict) -> dict:
        o = {"id": r["id"]}
        for t in R_TEXTE[:5]:
            o[t] = r[t] or None
        o["dosis_g"] = self._dosis_json(r["dosis"])
        o["ausbeute_g"] = self._dosis_json(r["ausbeute"])
        o["ziel_von_s"] = r["von"] or None
        o["ziel_bis_s"] = r["bis"] or None
        o["kaffee_soll"] = r["kaffee"] or None
        o["dampf_soll"] = r["dampf"] or None
        o["vorbruehen_an"] = None if r["vorbr"] == VB_OHNE else r["vorbr"] == VB_AN
        o["vorbruehen_ms"] = r["vorbr_ms"] or None
        o["vorbruehen_pause_ms"] = r["vorbr_pause_ms"] or None
        o["ende_art"] = ENDE_ART[r["ende_art"] - 1] if r["ende_art"] else None
        o["ende_s"] = r["ende_s"] or None
        o["siebtraeger"] = r["sieb"] or None
        o["mahlgrad"] = r["mahlgrad"] or None
        o["notiz"] = r["notiz"] or None
        o["bestes_nr"] = r["bestes"] or None
        return o

    def eintrag_json(self, e: dict) -> dict:
        v = self._vorbr_gemerkt(e["nr"])
        return {**({"vorbruehen_an": v["an"], "vorbruehen_ms": v["ms"], "vorbruehen_pause_ms": v["pause_ms"]} if v else {}),
                "nr": e["nr"], "rezept_id": e["rezept"] or None, "start_ms": e["start_ms"] if e["uhr"] else None,
                "dauer_s": e["dauer_s"], "kaffee_soll": None if e["soll"] == KEIN_SOLL else e["soll"],
                "dosis_g": self._dosis_json(e["dosis"]), "ausbeute_g": self._dosis_json(e["ausbeute"]),
                "mahlgrad": e["mahlgrad"] or None, "notiz": e["notiz"] or None, "bewertung": e["bewertung"] or None,
                **({"waage": self.wiegung[e["nr"]][0]} if e["nr"] in self.wiegung else {})}

    def liste_json(self) -> dict:
        return {"rezepte": [self.rezept_json(r) for _, r in sorted(self.rezepte.items())],
                "aktiv": self.aktiv_id or None, "standard": self.standard_id or None,
                "anwenden": self.anwenden_json(False), "rezepte_max": REZEPTE_MAX, "eintraege_max": self.eintraege_max(),
                "eintraege_belegt": len(self.logbuch),
                "speicher": {"rezepte_bytes": self.r_bytes(), "rezepte_bytes_max": self.nutzbar_r,
                             "logbuch_bytes": self.e_bytes(), "logbuch_bytes_max": self.nutzbar_e}}

    # ------------------------------------------------------------ Prüfen
    def pruefen(self, b: dict, r: dict) -> dict:
        """Felder aus b in r übernehmen (r wird geändert). Rückgabe: Fehler je Feld (leer = in Ordnung)."""
        f: dict = {}
        for name, x in b.items():
            fe = None
            if name in R_TEXTE:
                fe, v = _text(x, R_ZEICHEN[name])
                if not fe:
                    r[name] = v
                    if name == "roestdatum" and v and not _datum_ok(v):
                        fe = "Datum JJJJ-MM-TT erwartet"
            elif name in ("dosis_g", "ausbeute_g"):
                fe, v = _dosis(x)
                if not fe:
                    r["dosis" if name == "dosis_g" else "ausbeute"] = v
            elif name in ("ziel_von_s", "ziel_bis_s"):
                fe, v = _ganzzahl(x, *ZIEL_BEREICH, "10 bis 60 s")
                if not fe:
                    r["von" if name == "ziel_von_s" else "bis"] = v
            elif name == "kaffee_soll":
                fe, v = _ganzzahl(x, *SOLL_KAFFEE, "%d bis %d °C" % SOLL_KAFFEE)
                if not fe:
                    r["kaffee"] = v
            elif name == "dampf_soll":
                fe, v = _ganzzahl(x, *SOLL_DAMPF, "%d bis %d °C" % SOLL_DAMPF)
                if not fe:
                    r["dampf"] = v
            elif name == "vorbruehen_an":
                if x is None:
                    r["vorbr"] = VB_OHNE
                elif isinstance(x, bool):
                    r["vorbr"] = VB_AN if x else VB_AUS
                else:
                    fe = "true, false oder null erwartet"
            elif name in VORBR_ZEIT:
                feld, lo, hi = VORBR_ZEIT[name]
                text = f"{lo / 1000:g} bis {hi / 1000:g} s".replace(".", ",")
                fe, v = _ganzzahl(x, lo, hi, text)
                if not fe:
                    r[feld] = v
            elif name == "ende_art":
                if x is None:
                    r["ende_art"] = 0
                elif isinstance(x, str) and x in ENDE_ART:
                    r["ende_art"] = ENDE_ART.index(x) + 1
                else:
                    fe = "aus, gewicht, zeit, zuerst, verhaeltnis oder null erwartet"
            elif name == "ende_s":
                fe, v = _ganzzahl(x, 3, 180, "3 bis 180 s")
                if not fe:
                    r["ende_s"] = v
            elif name == "siebtraeger":
                fe, v = _ganzzahl(x, 1, 255, "1 bis 255")
                if not fe:
                    r["sieb"] = v
            elif name in ("id", "bestes_nr"):
                fe = "nicht änderbar"
            else:
                fe = "unbekanntes Feld"
            if fe:
                f[name] = fe
        if "kurzname" not in f and not r["kurzname"]:
            f["kurzname"] = "Pflichtfeld"
        for name, (feld, _, _) in VORBR_ZEIT.items():
            if "vorbruehen_an" in f or name in f:
                continue
            if r["vorbr"] == VB_AN and not r[feld]:
                f[name] = "Pflichtfeld bei Vorbrühen"
            elif r["vorbr"] != VB_AN:
                if b.get(name) is not None:
                    f[name] = "nur bei eingeschaltetem Vorbrühen"
                r[feld] = 0
        if "ziel_von_s" not in f and "ziel_bis_s" not in f:
            if (r["von"] == 0) != (r["bis"] == 0):
                f["ziel_bis_s" if r["bis"] == 0 else "ziel_von_s"] = "von und bis gemeinsam angeben"
            elif r["von"] and r["von"] >= r["bis"]:
                f["ziel_von_s"] = "„von“ muss kleiner sein als „bis“"
        return f

    def _voll(self, r: dict, neu: bool):
        if neu and len(self.rezepte) >= REZEPTE_MAX:
            return _f(409, f"Höchstens {REZEPTE_MAX} Rezepte", "voll")
        alt = self.rezepte.get(r["id"])
        b = self.r_bytes() - (rezept_groesse(alt) if alt else 0) + rezept_groesse(r)
        if b > self.nutzbar_r:
            return _f(409, "Speicher für Rezepte voll", "voll")
        return None

    # ------------------------------------------------------------ Rezepte
    def anlegen(self, b):
        if not isinstance(b, dict):
            return _f(400, "Körper muss ein JSON-Objekt sein", "ungueltig")
        r = _leeres_rezept(self.naechste_id)
        f = self.pruefen(b, r)
        if f:
            return _f(400, "Rezept ungültig", "ungueltig", felder=f)
        v = self._voll(r, True)
        if v:
            return v
        self.naechste_id += 1
        self.rezepte[r["id"]] = r
        self._fertig()
        return 201, self.rezept_json(r)

    def aendern(self, rid: int, b):
        alt = self.rezepte.get(rid)
        if not alt:
            return _f(404, "Rezept nicht gefunden", "nicht_gefunden")
        if not isinstance(b, dict):
            return _f(400, "Körper muss ein JSON-Objekt sein", "ungueltig")
        r = dict(alt)
        f = self.pruefen(b, r)
        if f:
            return _f(400, "Rezept ungültig", "ungueltig", felder=f)
        v = self._voll(r, False)
        if v:
            return v
        ziel = rid == self.aktiv_id and ("ziel_von_s" in b or "ziel_bis_s" in b)
        if ziel and self.maschine:   # der letzte Shot behält sein Urteil
            self.maschine.logik.letzter_festhalten(self.maschine.regeln)
        self.rezepte[rid] = r
        self._fertig()
        if ziel and self.ziel_hand:   # ein neues Shot-Ziel im aktiven Rezept beendet den Handgriff
            self.ziel_hand = False
            if self.maschine:
                self.maschine._einstellungen_speichern()
        return 200, self.rezept_json(r)

    def loeschen(self, rid: int):
        if rid not in self.rezepte:
            return _f(404, "Rezept nicht gefunden", "nicht_gefunden")
        if self.aktiv_id == rid:
            self.aktiv_id = 0
        if self.standard_id == rid:
            self.standard_id = 0
        if self.anw and self.anw["id"] == rid:
            self.anw = None
        del self.rezepte[rid]
        self._fertig()
        return 200, {"ok": True}

    def _id_lesen(self, b, text: str):
        """Körper {"id": n | null} → (None, id) oder (Fehlerantwort, 0)."""
        if not isinstance(b, dict):
            return _f(400, "Körper muss ein JSON-Objekt sein", "ungueltig"), 0
        f: dict = {}
        rid = 0
        for name, x in b.items():
            fe = None
            if name == "id":
                if x is None:
                    rid = 0
                elif not _ganz(x):
                    fe = "ganze Zahl erwartet"
                elif x < 1 or x > 4294967295 or int(x) not in self.rezepte:
                    fe = "Rezept gibt es nicht"
                else:
                    rid = int(x)
            else:
                fe = "unbekanntes Feld"
            if fe:
                f[name] = fe
        if "id" not in b and "id" not in f:
            f["id"] = "Pflichtfeld"
        if f:
            return _f(400, text, "ungueltig", felder=f), 0
        return None, rid

    def aktiv_setzen(self, b, quelle: str = "web"):
        fehler, rid = self._id_lesen(b, "Aktives Rezept ungültig")
        if fehler:
            return fehler
        if rid:
            self.anwenden(rid, quelle)
        else:
            self.aktiv_id = 0
            self.anw = None
            self._fertig()
        o = {"aktiv": rid or None}
        if self.anw:   # ohne Stellwerte im Rezept: nur „aktiv“
            o["anwenden"] = self.anwenden_json(True)
        return 200, o

    def standard_setzen(self, b):
        fehler, rid = self._id_lesen(b, "Standardrezept ungültig")
        if fehler:
            return fehler
        self.standard_id = rid
        self._fertig()
        return 200, {"standard": rid or None}

    # ------------------------------------------------------------ Anwenden (wie n_rezepte.c)
    def anwenden_json(self, fertig_zeigen: bool):
        a = self.anw
        if not a:
            return None
        fehler = any(t == "fehler" for t, _ in a["teile"].values())
        if a["stand"] == "fertig" and not fehler and not fertig_zeigen:
            return None
        stand = a["stand"] if a["stand"] != "fertig" else "fehler" if fehler else "ok"
        return {"id": a["id"], "stand": stand,
                "teile": [{"teil": n, "stand": a["teile"][n][0], "grund": a["teile"][n][1]} for n in TEILE if n in a["teile"]]}

    def _neu_anwenden(self, rid: int, quelle: str):
        r = self.rezepte[rid]
        hat = (r["kaffee"], r["dampf"], r["vorbr"], r["von"])
        teile = {n: ("offen", None) for n, h in zip(TEILE, hat) if h}
        if not teile:
            return None
        return {"id": rid, "stand": "laeuft", "teile": teile, "quelle": quelle, "absicht": {}, "jobs": [], "schritt": 0,
                "abwarten": False, "frist": 0}

    def anwenden(self, rid: int, quelle: str) -> None:
        self.aktiv_id = rid
        if self.ziel_hand:   # neu angewendet: der Handgriff ist vorbei
            self.ziel_hand = False
            if self.maschine:
                self.maschine._einstellungen_speichern()
        self._fertig()
        self.anw = self._neu_anwenden(rid, quelle)
        if not self.anw or self.maschine is None:
            return
        if self.maschine.rz_bezug():
            self.anw["stand"] = "wartet"
            return
        self._ausfuehren()
        self._abschluss()

    def _teil(self, name: str, stand: str, grund: str | None = None) -> None:
        self.anw["teile"][name] = (stand, grund)

    def _ausfuehren(self) -> None:
        a, m, r = self.anw, self.maschine, self.rezepte[self.anw["id"]]
        a["stand"] = "laeuft"
        a["frist"] = m.ms + ANW_FRIST_MS
        if "zielfenster" in a["teile"]:
            self._teil("zielfenster", *(("ok",) if m.rz_ziel(r["von"], r["bis"]) else ("fehler", "Shot-Ziel abgelehnt")))
        for name, art, soll in (("kaffee_soll", "soll_kaffee", r["kaffee"]), ("dampf_soll", "soll_dampf", r["dampf"])):
            if name not in a["teile"]:
                continue
            if not m.rz_platine_da():
                self._teil(name, "fehler", "Hauptplatine nicht erreichbar")
                continue
            ok, x = m.rz_absicht(art, soll, a["quelle"])
            if ok:
                a["absicht"][name] = x
            elif m.rz_soll_ist(art, soll):
                self._teil(name, "ok")
            else:
                self._teil(name, "fehler", x)
        if "vorbruehen" in a["teile"]:
            self._vorbruehen(r)

    def _vorbruehen(self, r: dict) -> None:
        a, m = self.anw, self.maschine
        if not m.rz_platine_da():
            self._teil("vorbruehen", "fehler", "Hauptplatine nicht erreichbar")
        elif not m.rz_vorbruehen_kann():
            self._teil("vorbruehen", "fehler", "Diese Hauptplatine kann nicht vorbrühen")
        elif m.sperre and a["quelle"] != "lokal":
            self._teil("vorbruehen", "fehler", "Maschine ist gesperrt")
        elif r["vorbr"] != VB_AN:
            self._vorbruehen_an(r)
        else:
            a["schritt"] = 0
            jobs = []
            for name, wert in (("vorbruehen_ms", r["vorbr_ms"]), ("vorbruehen_pause_ms", r["vorbr_pause_ms"])):
                ok, job = m.rz_einst(name, wert)
                if not ok:
                    self._teil("vorbruehen", "fehler", "Ging nicht an die Hauptplatine")
                    return
                jobs.append(job)
            a["jobs"] = jobs

    def _vorbruehen_an(self, r: dict) -> None:
        a, m = self.anw, self.maschine
        a["schritt"] = 1
        a["frist"] = m.ms + ANW_FRIST_MS
        ok, job = m.rz_einst("vorbruehen_an", int(r["vorbr"] == VB_AN))
        a["jobs"] = [job]
        if not ok:
            self._teil("vorbruehen", "fehler", "Ging nicht an die Hauptplatine")
        elif job is None:
            self._teil("vorbruehen", "ok")

    def _abschluss(self) -> None:
        a = self.anw
        if any(t == "offen" for t, _ in a["teile"].values()):
            return
        a["stand"] = "fertig"
        r = self.rezepte.get(a["id"])
        fehlt = [f"{TEIL_NAME[i]} ({a['teile'][n][1]})" for i, n in enumerate(TEILE) if n in a["teile"] and a["teile"][n][0] == "fehler"]
        self.maschine.rz_journal(f"Rezept „{r['kurzname'] if r else '?'}“"
                                 + (": nicht übernommen: " + ", ".join(fehlt) if fehlt else " angewendet"))

    def schritt(self) -> None:
        """Je Takt: Standardrezept beim Einschalten, Aufgeschobenes nachholen, Antworten prüfen (wie nrz_schritt)."""
        m = self.maschine
        an = m.rz_an()
        if an is not None:
            eben, self.war_an = an and not self.war_an, an
            s = self.standard_id
            if eben and s and s != self.aktiv_id and not m.bootschutz.aktiv and s in self.rezepte:
                self.aktiv_id = s
                self._fertig()
                self.anw = self._neu_anwenden(s, "lokal")
                if self.anw:
                    self.anw.update(stand="wartet", abwarten=True, frist=m.ms + ANW_WARTEN_MS)
        a = self.anw
        if not a or a["stand"] == "fertig":
            return
        if a["stand"] == "wartet":
            if m.rz_bezug() or (a["abwarten"] and not m.rz_platine_da() and m.ms < a["frist"]):
                return
            self._ausfuehren()
            self._abschluss()
            return
        zu_spaet = m.ms > a["frist"]
        for name, aid in a["absicht"].items():
            if a["teile"][name][0] != "offen":
                continue
            stand, grund = m.rz_absicht_stand(aid)
            if stand == "erledigt":
                self._teil(name, "ok")
            elif stand != "ausstehend":
                self._teil(name, "fehler", grund or "Keine Bestätigung")
        if a["teile"].get("vorbruehen", ("",))[0] == "offen":
            e = [m.rz_job(j) for j in a["jobs"]]
            fertig = all(x == 1 for x in e)
            if any(x < 0 for x in e):
                self._teil("vorbruehen", "fehler", "Die Hauptplatine hat abgelehnt oder nicht geantwortet")
            elif fertig and a["schritt"]:
                self._teil("vorbruehen", "ok")
            elif fertig and not m.rz_bezug():
                self._vorbruehen_an(self.rezepte[a["id"]])
            elif zu_spaet:
                self._teil("vorbruehen", "fehler", "Die Hauptplatine antwortet nicht")
        self._abschluss()

    # ------------------------------------------------------------ Logbuch
    def _ist_bestes(self, nr: int) -> bool:
        return any(r["bestes"] == nr for r in self.rezepte.values())

    def _logbuch_schreiben(self, nr: int, e: dict | None) -> bool:
        """Wie logbuch_schreiben: neuer Stand von nr (None = fällt weg); verdrängt, bis Anzahl und Bytes passen."""
        andere = [x for k, x in sorted(self.logbuch.items()) if k != nr]
        anzahl, b = len(andere), sum(eintrag_groesse(x) for x in andere)
        if e is not None:
            anzahl += 1
            b += eintrag_groesse(e)
        weg: list = []
        while anzahl > EINTRAEGE_MAX or b > self.nutzbar_e:
            opfer = None
            for runde in (False, True):
                opfer = next((x for x in andere if x["nr"] not in weg and bool(x["bewertung"]) == runde
                              and not self._ist_bestes(x["nr"])), None)
                if opfer:
                    break
            if opfer is None:
                break
            weg.append(opfer["nr"])
            anzahl -= 1
            b -= eintrag_groesse(opfer)
        if b > self.nutzbar_e:
            return False             # passt auch umkopiert nicht (nur „bestes“ übrig)
        for k in weg:
            del self.logbuch[k]
        if e is None:
            self.logbuch.pop(nr, None)
        else:
            self.logbuch[nr] = e
        return True

    def eintraege(self, q: dict):
        s = q.get("rezept")
        filt = 0
        if s:
            filt = zahl_pfad(s)
            if filt is None:
                return _f(400, "rezept muss eine ganze Zahl ab 1 sein", "ungueltig")
        anzahl = _q_zahl(q.get("anzahl") or None, 50, 1, EINTRAEGE_MAX)
        aus = []
        for _, e in sorted(self.logbuch.items(), reverse=True):
            if len(aus) >= anzahl:
                break
            if filt and e["rezept"] != filt:
                continue
            aus.append(self.eintrag_json(e))
        return 200, {"eintraege": aus}

    def eintrag_aendern(self, nr: int, b):
        alt = self.logbuch.get(nr)
        if not alt:
            return _f(404, "Eintrag nicht gefunden", "nicht_gefunden")
        if not isinstance(b, dict):
            return _f(400, "Körper muss ein JSON-Objekt sein", "ungueltig")
        e = dict(alt)
        f: dict = {}
        for name, x in b.items():
            fe = None
            if name == "rezept_id":
                if x is None:
                    e["rezept"] = 0
                elif not _ganz(x):
                    fe = "ganze Zahl erwartet"
                elif x < 1 or x > 4294967295 or int(x) not in self.rezepte:
                    fe = "Rezept gibt es nicht"
                else:
                    e["rezept"] = int(x)
            elif name in ("dosis_g", "ausbeute_g"):
                fe, v = _dosis(x)
                if not fe:
                    e["dosis" if name == "dosis_g" else "ausbeute"] = v
            elif name in ("mahlgrad", "notiz"):
                fe, v = _text(x, 16 if name == "mahlgrad" else 120)
                if not fe:
                    e[name] = v
            elif name == "bewertung":
                fe, v = _ganzzahl(x, 1, 5, "1 bis 5")
                if not fe:
                    e["bewertung"] = v
            elif name in ("nr", "start_ms", "dauer_s", "kaffee_soll"):
                fe = "nicht änderbar"
            else:
                fe = "unbekanntes Feld"
            if fe:
                f[name] = fe
        if f:
            return _f(400, "Eintrag ungültig", "ungueltig", felder=f)
        if not self._logbuch_schreiben(nr, e):
            return _f(500, "Speicher-Fehler beim Schreiben", "speicher")
        self._fertig()
        return 200, self.eintrag_json(e)

    def bestes(self, nr: int):
        e = self.logbuch.get(nr)
        if not e:
            return _f(404, "Eintrag nicht gefunden", "nicht_gefunden")
        alt = self.rezepte.get(e["rezept"]) if e["rezept"] else None
        if not alt:
            return _f(409, "Eintrag gehört zu keinem Rezept", "kein_rezept")
        # Nur gesetzte Felder des Eintrags; das Zielfenster bleibt (aus einer Dauer kein Fenster)
        r = dict(alt)
        r["bestes"] = nr
        if e["dosis"]:
            r["dosis"] = e["dosis"]
        if e["ausbeute"]:
            r["ausbeute"] = e["ausbeute"]
        if e["mahlgrad"]:
            r["mahlgrad"] = e["mahlgrad"]
        if e["soll"] != KEIN_SOLL and SOLL_KAFFEE[0] <= e["soll"] <= SOLL_KAFFEE[1]:
            r["kaffee"] = e["soll"]
        v = self._voll(r, False)
        if v:
            return v
        self.rezepte[r["id"]] = r
        self._fertig()
        return 200, self.rezept_json(r)

    # ------------------------------------------------------------ Bezüge
    def bezug_fertig(self, b: dict, rezept: int, kaffee_soll, vorbr: dict | None = None) -> None:
        if vorbr:   # beim Bezugsstart gemerkt: {"an", "ms", "pause_ms"}
            self.vorbr.append((b["nr"], dict(vorbr)))
        s = KEIN_SOLL if kaffee_soll is None else math.floor(kaffee_soll + 0.5)
        if not 0 <= s < KEIN_SOLL:
            s = KEIN_SOLL
        e = {"nr": b["nr"], "rezept": rezept, "start_ms": b["start_ms"], "uhr": b["start_ms"] >= UHR_AB_MS,
             "dauer_s": float(b["dauer_s"]), "soll": int(s), "dosis": 0, "ausbeute": 0, "bewertung": 0,
             "mahlgrad": "", "notiz": ""}
        if self._logbuch_schreiben(e["nr"], e):
            self._fertig()

    def wiegung_nachtragen(self, nr: int, block: dict, kurve: list) -> None:
        if nr in self.logbuch:
            self.wiegung[nr] = (block, list(kurve))
            if self.geaendert:
                self.geaendert()

    def kurve(self, nr: int):
        if nr not in self.logbuch:
            return _f(404, "Eintrag nicht gefunden", "nicht_gefunden")
        if nr not in self.wiegung or not self.wiegung[nr][1]:
            return _f(404, "Keine Gewichtskurve zu diesem Bezug", "keine_kurve")
        return 200, {"nr": nr, "abstand_s": 0.5, "gewicht_g": self.wiegung[nr][1]}

    # ------------------------------------------------------------ „Als Rezept speichern“ (wie nrz_aus_eintrag)
    def _vorbr_gemerkt(self, nr: int) -> dict | None:
        return next((v for n, v in self.vorbr if n == nr), None)

    def aus_eintrag(self, nr: int):
        for _, r in sorted(self.rezepte.items()):
            if r["bestes"] == nr:
                return 200, self.rezept_json(r)
        e = self.logbuch.get(nr)
        if not e:
            return _f(404, "Eintrag nicht gefunden", "nicht_gefunden")
        if len(self.rezepte) >= REZEPTE_MAX:
            return _f(409, f"Höchstens {REZEPTE_MAX} Rezepte", "voll")
        akt = self.aktiv
        r = _leeres_rezept(self.naechste_id)
        r["bestes"] = nr
        if e["uhr"]:
            r["kurzname"] = f"Shot {lokal(e['start_ms']):%d.%m %H:%M}"
        else:
            r["kurzname"] = f"Shot {nr}"
        if e["soll"] != KEIN_SOLL and SOLL_KAFFEE[0] <= e["soll"] <= SOLL_KAFFEE[1]:
            r["kaffee"] = e["soll"]
        # Fenster des aktiven Rezepts, wenn die Dauer hineinpasst, sonst Dauer ± 2 s
        d = int(e["dauer_s"] + 1e-6)              # wie beide Displays: abgeschnitten (nl_sekunden)
        if akt and akt["von"] and akt["von"] <= d <= akt["bis"]:
            r["von"], r["bis"] = akt["von"], akt["bis"]
        else:
            lo, hi = ZIEL_BEREICH
            r["von"] = max(lo, min(hi - 1, d - 2))
            r["bis"] = min(hi, max(r["von"] + 1, d + 2))
        for feld in ("dosis", "ausbeute"):
            r[feld] = e[feld] or (akt[feld] if akt else 0)
        r["mahlgrad"] = e["mahlgrad"]
        v = self._vorbr_gemerkt(nr)
        if v is None and self.maschine:   # nach einem Neustart das, was gerade gilt
            v = self.maschine.rz_vorbr_jetzt()
        if v:
            r["vorbr"] = VB_AN if v["an"] and v["ms"] else VB_AUS
            if r["vorbr"] == VB_AN:
                r["vorbr_ms"], r["vorbr_pause_ms"] = v["ms"], v["pause_ms"]
        self.naechste_id += 1
        if self.r_bytes() + rezept_groesse(r) > self.nutzbar_r:   # wie der Kern: das Schreiben scheitert
            return _f(500, "Speicher-Fehler beim Schreiben", "speicher")
        self.rezepte[r["id"]] = r
        self._fertig()
        return 201, self.rezept_json(r)

    def umgedeutet(self, nr: int) -> None:
        e = self.logbuch.get(nr)
        if (e and not e["dosis"] and not e["ausbeute"] and not e["mahlgrad"] and not e["notiz"]
                and not e["bewertung"] and not self._ist_bestes(nr)):
            if self._logbuch_schreiben(nr, None):
                self._fertig()

    # ------------------------------------------------------------ API
    def api(self, methode: str, r: str, q: dict, b, quelle: str = "web"):
        """Pfad ohne /api/v1/; None = kein Pfad der Rezepte (wie nrz_api −1)."""
        rz = r == "rezepte" or r.startswith("rezepte/")
        lb = r == "logbuch" or r.startswith("logbuch/")
        if not rz and not lb:
            return None
        s = r[7:]
        teil = rest = ""
        if s.startswith("/"):
            t = s.find("/", 1)
            teil = s[1:t] if t >= 0 else s[1:]
            if t >= 0:
                rest = s[t + 1:]
            if _bytes(teil) >= 48 or (t >= 0 and _bytes(rest) >= 24) or (t >= 0 and not rest):
                return _f(404, "unbekannter Pfad", "pfad")
        i = zahl_pfad(teil) if teil else None
        get, post, put = methode == "GET", methode == "POST", methode == "PUT"
        if rz:
            if not s and get:
                return 200, self.liste_json()
            if not s and post:
                return self.anlegen(b)
            if teil == "aktiv" and not rest and put:
                return self.aktiv_setzen(b, quelle)
            if teil == "standard" and not rest and put:
                return self.standard_setzen(b)
            if i is not None and not rest and put:
                return self.aendern(i, b)
            if i is not None and rest == "loeschen" and post:
                return self.loeschen(i)
        else:
            if not s and get:
                return self.eintraege(q)
            if i is not None and not rest and put:
                return self.eintrag_aendern(i, b)
            if i is not None and rest == "kurve" and get:
                return self.kurve(i)
            if i is not None and rest == "bestes" and post:
                return self.bestes(i)
            if i is not None and rest == "rezept" and post:
                return self.aus_eintrag(i)
        return _f(404, "unbekannter Pfad", "pfad")
