#!/usr/bin/env python3
"""Vergleicht den C-Kern von N (Prüfstand) mit dem Python-Simulator an einem Mitschnitt.

    python3 -B firmware/n/test/vergleich.py <prüfstand> <mitschnitt> [--stufe 1a]

(test/pruefen.sh baut den Prüfstand und startet die Vergleiche aus --aufgaben einzeln und gleichzeitig.)

Beide Seiten bekommen dieselben Rahmen zur selben Zeit. Der C-Kern bekommt sie als Bytes durch den
Byte-Parser des Geräts (mit CRC). Die Verbindung ("still"/"start"/"ok") gibt der Replay vor, weil der
Mitschnitt gleiche Wiederholungen weglässt; auf dem Gerät erkennt N sie aus den Rahmen selbst.

Verglichen werden:
  1. jeder Rahmen des Mitschnitts einzeln (CRC, Adresse, Wörter) gegen die Deutung im Mitschnitt,
  2. je Sekunde der Zustand (Sicht web),
  3. an Prüfpunkten alle lesenden REST-Antworten, alle Absichten mit gültigen und ungültigen Werten
     aus web und lokal, Matter-Befehle je Endpunkt,
  4. Kopplungscodes (manuell, QR) für feste und zufällige Passcodes,
  5. Parser-Zähler nach Müll, falscher CRC und abgebrochenem Rahmen,
  6. Neustart mit gespeicherten Daten (Flash im Prüfstand, Datei im Simulator), geplant und nach Stromausfall.
Gewollte Abweichungen des Geräts (firmware/n/LIESMICH.md) werden vorher entfernt.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import random
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path

os.environ["TZ"] = "Europe/Berlin"
time.tzset()

WURZEL = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(WURZEL / "werkzeuge" / "simulator"))

import matter as matter_mod  # noqa: E402
import vertrag as vertrag_mod  # noqa: E402
from kern import ApiFehler, N  # noqa: E402
from replay import RE_RAHMEN, RE_SCHREIBEN, Replay, worte_lesen  # noqa: E402

RICHTUNG = {"M→D": 0, "D→M": 1}


def crc16(d: bytes) -> int:
    c = 0xFFFF
    for b in d:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ 0xA001 if c & 1 else c >> 1
    return c


def rahmen(richtung: str, adr: int | None, worte) -> bytes:
    """M→D-Werte als Schreibrahmen (0x82), D→M-Werte als Datenantwort (0x83), sonst Leseanfrage."""
    if worte is None:
        d = bytes([0x83, 0x10, 0x00, 0x01])
    elif richtung == "M→D":
        d = bytes([0x82, adr >> 8, adr & 0xFF]) + b"".join((w & 0xFFFF).to_bytes(2, "big") for w in worte)
    else:
        d = bytes([0x83, adr >> 8, adr & 0xFF, len(worte)]) + b"".join((w & 0xFFFF).to_bytes(2, "big") for w in worte)
    c = crc16(d)
    d += bytes([c & 0xFF, c >> 8])
    return bytes([0x5A, 0xA5, len(d)]) + d


class Pruefstand:
    def __init__(self, programm: str):
        self.p = subprocess.Popen([programm], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
                                  encoding="utf-8", bufsize=1)

    def senden(self, z: str) -> None:
        self.p.stdin.write(z + "\n")

    def frage(self, z: str) -> str:
        self.senden(z)
        self.p.stdin.flush()
        a = self.p.stdout.readline()
        if not a:
            raise SystemExit(f"Prüfstand antwortet nicht mehr (Befehl {z[:80]})")
        return a.rstrip("\n")

    def ende(self) -> None:
        self.p.stdin.close()
        self.p.wait(timeout=30)


# ---------------------------------------------------------------- Vergleich
def unterschiede(a, b, pfad: str, aus: list) -> None:
    if isinstance(a, dict) and isinstance(b, dict):
        for k in sorted(set(a) | set(b)):
            if k not in a:
                aus.append(f"{pfad}.{k}: nur im C-Kern ({json.dumps(b[k], ensure_ascii=False)[:80]})")
            elif k not in b:
                aus.append(f"{pfad}.{k}: fehlt im C-Kern (Python {json.dumps(a[k], ensure_ascii=False)[:80]})")
            else:
                unterschiede(a[k], b[k], f"{pfad}.{k}", aus)
    elif isinstance(a, list) and isinstance(b, list):
        if len(a) != len(b):
            aus.append(f"{pfad}: Länge {len(a)} (Python) ≠ {len(b)} (C)")
        for i, (x, y) in enumerate(zip(a, b)):
            unterschiede(x, y, f"{pfad}[{i}]", aus)
    elif (isinstance(a, (int, float)) and not isinstance(a, bool) and isinstance(b, (int, float))
          and not isinstance(b, bool)):
        if not math.isclose(a, b, rel_tol=1e-9, abs_tol=1e-9):
            aus.append(f"{pfad}: {a!r} (Python) ≠ {b!r} (C)")
    elif a != b or type(a) is not type(b):
        aus.append(f"{pfad}: {json.dumps(a, ensure_ascii=False)[:90]} (Python) ≠ {json.dumps(b, ensure_ascii=False)[:90]} (C)")


class Vergleich:
    def __init__(self, v):
        self.vp_ids = {w["id"] for w in v.werte if "vp" in (w.get("quelle") or {})}
        self.fehler: list = []
        self.zahl = 0

    def zustand(self, z: dict) -> dict:
        z = json.loads(json.dumps(z, ensure_ascii=False))
        z["verbindung"] = {"maschine": z["verbindung"]["maschine"]}   # Details: Gerät misst selbst
        for wid, e in z.get("werte", {}).items():
            if wid in self.vp_ids:
                e.pop("ms", None)        # Replay: jeder Wert gilt als frisch; Gerät: echte Empfangszeit
        return z

    def pruefen(self, was: str, py, c) -> None:
        self.zahl += 1
        f: list = []
        unterschiede(py, c, was, f)
        self.fehler.extend(f)


def antwort_normal(pfad: str, obj, vg: Vergleich):
    """Gewollte Abweichungen des Geräts aus einer REST-Antwort entfernen (beide Seiten gleich)."""
    if not isinstance(obj, dict):
        return obj
    o = json.loads(json.dumps(obj, ensure_ascii=False))
    if pfad == "zustand":
        return vg.zustand(o)
    if pfad == "matter":
        return {k: o.get(k) for k in ("stand", "gekoppelt", "controller_anzahl", "max_controller", "endpunkte")}
    if pfad == "rohdaten":
        for z in o.get("vps", []):
            z.pop("empfangen_ms", None)
    if pfad == "journal":
        for e in o.get("eintraege", o.get("journal", [])):
            e.pop("daten", None)
            if isinstance(e.get("text"), str):
                e["text"] = e["text"].replace("(sim-0.1)", "(n-0.0.0)")
    return o


def py_api(n: N, quelle: str, methode: str, pfad: str, query: dict, koerper):
    return n.api(methode, pfad, query, koerper, quelle)


def absicht_koerper(v) -> list:
    """Je Absicht: ohne Wert, gültige und ungültige Werte (Reihenfolge fest, beide Seiten gleich)."""
    liste = [{"art": "gibt_es_nicht"}, {"wert": True}, "kein json"]
    for a in v.absichten:
        art = a["art"]
        werte: list = [None, True, False, "x", 93, 3.5, "2026-12-24T08:00:00", -1]
        lo, hi = (a.get("bereich") or [None, None])[:2]
        if lo is not None:
            werte += [lo, hi, hi + 1]
        werte += list(a.get("werte") or [])[:2]
        for w in werte:
            liste.append({"art": art} if w is None else {"art": art, "wert": w})
        if a.get("wert") == "bool":      # zuletzt aus: Sperre, Zeitplan usw. nicht dauerhaft verstellen
            liste.append({"art": art, "wert": False})
    return liste


LESEN = [
    ("zustand", ""), ("vertrag", ""), ("matter", ""), ("regeln", ""), ("plaene", ""), ("journal", "anzahl=500"),
    ("rohdaten", ""), ("energie", ""), ("tage", "anzahl=3"), ("aufheizungen", "anzahl=5"), ("bezuege", "anzahl=5"),
    ("verlauf", "bereich=1h"), ("verlauf", "bereich=10m&werte=kessel.kaffee.ist,maschine.zustand,kessel.dampf.ist"),
    ("verlauf", "bereich=48h&werte=kessel.kaffee.ist"), ("verlauf", "bereich=quatsch"),
    ("verlauf", "werte=gibt.es.nicht"), ("sicherung", ""), ("gibt_es_nicht", ""),
    ("rezepte", ""), ("logbuch", "anzahl=500"), ("logbuch", "rezept=1&anzahl=3"), ("logbuch", "rezept=x"),
]


def pruefpunkt(n: N, c: Pruefstand, v, vg: Vergleich, mit_absichten: bool, lesen=LESEN) -> None:
    for quelle in ("web", "lokal"):
        for pfad, q in lesen:
            qd = {}
            for teil in q.split("&") if q else []:
                k, _, w = teil.partition("=")
                qd.setdefault(k, w)
            st_py, o_py = py_api(n, quelle, "GET", "/api/v1/" + pfad, qd, None)
            a = c.frage(f"A {quelle} GET /api/v1/{pfad} {q or '-'} -")
            _, st_c, o_c = a.split(" ", 2)
            vg.pruefen(f"GET {pfad}?{q} ({quelle}) Status", st_py, int(st_c))
            vg.pruefen(f"GET {pfad}?{q} ({quelle})", antwort_normal(pfad, o_py, vg),
                       antwort_normal(pfad, json.loads(o_c), vg))
    if not mit_absichten:
        return
    absichten_fragen(n, c, v, vg, ("web", "lokal"))
    matter_fragen(n, c, vg)


def absichten_fragen(n: N, c: Pruefstand, v, vg: Vergleich, quellen, auslassen=()) -> None:
    for quelle in quellen:
        for k in absicht_koerper(v):
            if isinstance(k, dict) and k.get("art") in auslassen:
                continue
            text = k if isinstance(k, str) else json.dumps(k, ensure_ascii=False)
            if isinstance(k, str):
                st_py, o_py = 400, {"fehler": "Körper ist kein gültiges JSON", "code": "json"}
            else:
                st_py, o_py = py_api(n, quelle, "POST", "/api/v1/absicht", {}, k)
            a = c.frage(f"A {quelle} POST /api/v1/absicht - {text}")
            _, st_c, o_c = a.split(" ", 2)
            vg.pruefen(f"POST absicht {text} ({quelle})", [st_py, o_py], [int(st_c), json.loads(o_c)])
            if st_py == 202:
                aid = o_py["id"]
                st2, o2 = py_api(n, quelle, "GET", f"/api/v1/absicht/{aid}", {}, None)
                a = c.frage(f"A {quelle} GET /api/v1/absicht/{aid} - -")
                _, st_c, o_c = a.split(" ", 2)
                vg.pruefen(f"GET absicht/{aid}", [st2, o2], [int(st_c), json.loads(o_c)])


def matter_fragen(n: N, c: Pruefstand, vg: Vergleich) -> None:
    for eid in range(0, 8):
        for an in (True, False):
            try:
                st_py, o = n.matter_befehl(eid, an)
                grund = None
            except ApiFehler as e:
                st_py, grund = e.status, e.text
            a = c.frage(f"X {eid} {1 if an else 0}").split(" ", 2)
            st_c, grund_c = int(a[1]), (a[2] if len(a) > 2 else "")
            vg.pruefen(f"Matter-Befehl {eid} {an}", [st_py, grund], [st_c, None if st_c == 202 else grund_c])


# Schreibende Aufrufe, die der sichere Modus für Web und Matter sperrt (423)
ZIEL = ("shot.ziel_von_s", "shot.ziel_bis_s", "shot.warn_ab_s")
SCHREIBEN = [
    ("PUT", "regeln", {"leerlauf.absenken_nach_min": 20}), ("PUT", "plaene", {"plaene": []}),
    ("POST", "marke", {"text": "Prüfstand"}), ("POST", "admin/neustart", {}), ("POST", "admin/sicherung", {}),
    ("POST", "admin/ota", {}), ("POST", "matter", {"aktion": "zuruecksetzen"}), ("POST", "gibt_es_nicht", {}),
    ("DELETE", "regeln", None), ("POST", "rezepte", {"kurzname": "x"}), ("PUT", "logbuch/1", {"bewertung": 1}),
]


def rz_frage(n: N, c: Pruefstand, vg: Vergleich, methode: str, pfad: str, q: str = "", k=None):
    """Ein Aufruf der Rezepte- oder Logbuch-API auf beiden Seiten, Status und Antwort gleich."""
    qd: dict = {}
    for teil in q.split("&") if q else []:
        a, _, w = teil.partition("=")
        qd.setdefault(a, w)
    text = "-" if k is None else json.dumps(k, ensure_ascii=False)
    st_py, o_py = py_api(n, "web", methode, "/api/v1/" + pfad, qd, k)
    _, st_c, o_c = c.frage(f"A web {methode} /api/v1/{pfad} {q or '-'} {text}").split(" ", 2)
    vg.pruefen(f"{methode} {pfad}?{q} {text[:60]}", [st_py, o_py], [int(st_c), json.loads(o_c)])
    return st_py, o_py


def ziel_regeln(n: N, c: Pruefstand, vg: Vergleich) -> None:
    """Shot-Ziel: Bereich und Reihenfolge am gesendeten Feld, Antworten wortgleich; danach steht wieder der Stand von vorher."""
    von, bis, warn = ZIEL
    vorher = {x: n.regeln.get(x) for x in ZIEL}
    for k in ({von: None, bis: None, warn: None}, {von: 25, bis: 30, warn: 35}, {von: 30}, {bis: 25}, {bis: 35}, {warn: 30},
              {von: 9}, {warn: 91}, {von: 31, bis: 28}, {von: 31, bis: 28, warn: 20}, {von: 99, bis: 20}, {von: "x", warn: 26},
              {von: 40, bis: 45, warn: 50}, {bis: None}, {von: 50}, {warn: None}, {von: 60}, {bis: 60}, {"web.aussehen": "B"},
              {von: None, bis: 45}, {warn: 45}, vorher):
        rz_frage(n, c, vg, "PUT", "regeln", "", k)
    for k in ({"regeln": {von: 30, bis: 25}}, {"regeln": {von: 26, bis: 29}}, {"regeln": vorher}):
        rz_frage(n, c, vg, "POST", "admin/sicherung", "", k)
    rz_frage(n, c, vg, "GET", "journal", "anzahl=10")


def rezepte_anlegen(n: N, c: Pruefstand, vg: Vergleich) -> None:
    """Rezepte vor dem Mitschnitt (Testdaten nur im Prüfstand): Prüfung, Anlegen, Ändern, Löschen, aktiv setzen.
    Danach laufen die Bezüge des Mitschnitts mit aktivem Rezept (Logbuch, Bewertung, Gramm)."""
    rz_frage(n, c, vg, "GET", "rezepte")
    for k in ({"bohne": "x"}, {"kurzname": "a", "kaffee_soll": 89}, {"kurzname": "a", "dampf_soll": 127},
              {"kurzname": "a", "ziel_von_s": 27}, {"kurzname": "a", "ziel_von_s": 31, "ziel_bis_s": 30},
              {"kurzname": "a", "bohne": "x" * 40 + "ä"}, {"kurzname": "a", "dosis_g": 18.25},
              {"kurzname": "a", "dosis_g": True}, {"kurzname": "a", "roestdatum": "2026-02-30"},
              {"kurzname": "a", "id": 5, "farbe": 1, "bestes_nr": 3}, [1], "x", None):
        rz_frage(n, c, vg, "POST", "rezepte", "", k)
    rz_frage(n, c, vg, "POST", "rezepte", "", {
        "kurzname": "Huila", "bohne": "x" * 39 + "ä", "roester": "Röster", "roestdatum": "2026-12-01",
        "getraenk": "Cappuccino", "dosis_g": 18, "ausbeute_g": 36.5, "ziel_von_s": 27, "ziel_bis_s": 30,
        "kaffee_soll": 94, "dampf_soll": 124, "mahlgrad": "12", "notiz": "ä" * 120})
    rz_frage(n, c, vg, "POST", "rezepte", "", {"kurzname": "Zweites", "dosis_g": 17.5})
    rz_frage(n, c, vg, "PUT", "rezepte/2", "", {"notiz": "geändert", "bohne": None})
    for k in ({"vorbruehen_an": True}, {"vorbruehen_ms": 2000}, {"vorbruehen_an": 1},
              {"vorbruehen_an": True, "vorbruehen_ms": 2100, "vorbruehen_pause_ms": 500},
              {"vorbruehen_an": True, "vorbruehen_ms": 3500, "vorbruehen_pause_ms": 10000}, {"vorbruehen_an": False}):
        rz_frage(n, c, vg, "PUT", "rezepte/2", "", k)
    for k in ({"ende_art": "halb"}, {"ende_art": 1}, {"ende_s": 2}, {"ende_s": 181}, {"ende_art": "zuerst", "ende_s": 32}, {"ende_art": "aus"}, {"ende_s": None}, {"ende_art": None}):
        rz_frage(n, c, vg, "PUT", "rezepte/2", "", k)
    for k in ({"id": 99}, {}, {"id": 2}, {"id": None}):
        rz_frage(n, c, vg, "PUT", "rezepte/standard", "", k)
    rz_frage(n, c, vg, "PUT", "rezepte/2", "", {"ziel_bis_s": 20})
    rz_frage(n, c, vg, "PUT", "rezepte/9", "", {"notiz": "x"})
    for k in ({"id": 99}, {}, {"id": "1"}, {"id": 1.5}, {"id": 1, "x": 2}, [], {"id": 2}, {"id": None}, {"id": 1}):
        rz_frage(n, c, vg, "PUT", "rezepte/aktiv", "", k)
    rz_frage(n, c, vg, "POST", "rezepte", "", {"kurzname": "Drittes"})
    rz_frage(n, c, vg, "POST", "rezepte/3/loeschen")
    rz_frage(n, c, vg, "POST", "rezepte/3/loeschen")
    for m, p in (("PUT", "rezepte/0"), ("GET", "rezepte/1"), ("DELETE", "rezepte"), ("PUT", "rezepte/01"),
                 ("POST", "rezepte/1/x"), ("PUT", "logbuch/x"), ("POST", "logbuch/1/bestes/x"), ("GET", "logbuchx")):
        rz_frage(n, c, vg, m, p, "", {})
    rz_frage(n, c, vg, "GET", "rezepte")


def logbuch_ergaenzen(n: N, c: Pruefstand, vg: Vergleich) -> None:
    """Nach dem Mitschnitt: Einträge ergänzen, bewerten, „bestes“ übernehmen, Zuordnung ändern, Rezept löschen."""
    nrs = sorted(n.rezepte.logbuch)
    rz_frage(n, c, vg, "PUT", "logbuch/999999", "", {})
    if nrs:
        a = nrs[-1]
        rz_frage(n, c, vg, "PUT", f"logbuch/{a}", "", {"dosis_g": 18.5, "bewertung": 5, "notiz": "gut", "mahlgrad": "11"})
        rz_frage(n, c, vg, "PUT", f"logbuch/{a}", "", {"bewertung": 6, "dauer_s": 1, "rezept_id": 99, "x": 1})
        rz_frage(n, c, vg, "POST", f"logbuch/{a}/bestes")
        rz_frage(n, c, vg, "PUT", f"logbuch/{nrs[0]}", "", {"rezept_id": None})
        rz_frage(n, c, vg, "POST", f"logbuch/{nrs[0]}/bestes")
        rz_frage(n, c, vg, "PUT", f"logbuch/{nrs[0]}", "", {"rezept_id": 2, "ausbeute_g": 40})
    rz_frage(n, c, vg, "GET", "logbuch", "rezept=2&anzahl=2")
    rz_frage(n, c, vg, "POST", "rezepte/1/loeschen")
    rz_frage(n, c, vg, "GET", "rezepte")
    rz_frage(n, c, vg, "GET", "logbuch", "anzahl=500")


def schritt(n: N, c: Pruefstand, vg: Vergleich, ms: int) -> None:
    """Ein Takt auf beiden Seiten (wie N.tick() je ganzer Sekunde), dann Zustand vergleichen."""
    n.ms = ms
    n._geplante(ms)
    n._verarbeiten(ms)
    n._plaene_ausfuehren(ms)
    n._automatik(ms)
    n._speichern_wenn_noetig()
    n._zustand_bauen()
    z = c.frage(f"S {ms} {n.verbindung}")
    vg.pruefen(f"Zustand {ms}", vg.zustand(n.zustand_web), vg.zustand(json.loads(z[2:])))


def sicherer_modus(n: N, c: Pruefstand, v, vg: Vergleich, ms: int) -> int:
    """§7 Schritt 3a und API 423. Die Mitschnitte lösen den sicheren Modus nie aus, deshalb hier: drei
    unerwartete Neustarts auf beiden Seiten, dieselben Fragen aus allen Quellen, am Ende Beenden über web.
    Das Journal bleibt außen vor: N schreibt beim echten Start „Unerwarteter Neustart …“, der Simulator nicht."""
    for _ in range(3):
        n.bootschutz.start(ms, True, n.regeln)
        c.frage(f"U {ms}")
    ms += 1000
    schritt(n, c, vg, ms)
    pruefpunkt(n, c, v, vg, mit_absichten=False, lesen=[x for x in LESEN if x[0] != "journal"])
    absichten_fragen(n, c, v, vg, ("web", "matter", "homekit", "zeitplan", "system", "lokal"),
                     auslassen=("bootschutz_zuruecksetzen",))
    for methode, pfad, k in SCHREIBEN:
        text = "-" if k is None else json.dumps(k, ensure_ascii=False)
        st_py, o_py = py_api(n, "web", methode, "/api/v1/" + pfad, {}, k)
        _, st_c, o_c = c.frage(f"A web {methode} /api/v1/{pfad} - {text}").split(" ", 2)
        vg.pruefen(f"sicherer Modus: {methode} {pfad} (web)", [st_py, o_py], [int(st_c), json.loads(o_c)])
    matter_fragen(n, c, vg)
    # Stabile Laufzeit (sicherheit.bootschutz_fenster_min, 10 min): Zähler auf 0, der Modus bleibt
    for _ in range(601):
        ms += 1000
        schritt(n, c, vg, ms)
    vg.pruefen("sicherer Modus nach 10 min stabil (Python)", [True, 0], [n.bootschutz.aktiv, n.bootschutz.zaehler])
    k = {"art": "bootschutz_zuruecksetzen"}
    st_py, o_py = py_api(n, "web", "POST", "/api/v1/absicht", {}, k)
    _, st_c, o_c = c.frage(f"A web POST /api/v1/absicht - {json.dumps(k)}").split(" ", 2)
    vg.pruefen("sicherer Modus beenden (web)", [st_py, o_py], [int(st_c), json.loads(o_c)])
    ms += 1000
    schritt(n, c, vg, ms)
    return ms


def sicher_sollwerte(programm: str, log: Path) -> int:
    """Sollwerte im sicheren Modus (§7 3a). Im echten Vertrag scheitern sie vorher am fehlenden Weg (Schritt 3),
    deshalb hier der Demo-Vertrag in Stufe 3, ohne Daten von der Leitung. Verglichen werden nur Verfügbarkeit
    und Ablehnung; ausgeführt wird nichts."""
    kv = vertrag_mod.laden(vertrag_mod.PFAD_DEMO)
    rp = Replay(str(log))
    rp.ereignisse = []
    n = N(kv, kv, stufe="3", einstellungen=None, replay=rp)
    c = Pruefstand(programm)
    vg = Vergleich(kv)
    if c.frage(f"V {vertrag_mod.PFAD_DEMO} {n.ms} 3") != "V ok":
        raise SystemExit("Prüfstand: Demo-Vertrag lädt nicht")
    for _ in range(3):
        n.bootschutz.start(n.ms, True, n.regeln)
        c.frage(f"U {n.ms}")
    schritt(n, c, vg, n.ms - n.ms % 1000 + 1000)
    for quelle in ("web", "lokal"):
        st_py, o_py = py_api(n, quelle, "GET", "/api/v1/zustand", {}, None)
        _, st_c, o_c = c.frage(f"A {quelle} GET /api/v1/zustand - -").split(" ", 2)
        vg.pruefen(f"Demo, sicherer Modus: absichten ({quelle})", [st_py, o_py.get("absichten")],
                   [int(st_c), json.loads(o_c).get("absichten")])
    for quelle in ("lokal", "web", "matter", "zeitplan", "system"):
        for art, w in (("soll_kaffee", 93), ("soll_dampf", 120), ("standby", None), ("sperre", True)):
            if quelle == "lokal" and art not in ("soll_kaffee", "soll_dampf"):
                continue          # ginge durch und würde ausgeführt: nicht Teil dieses Vergleichs
            k = {"art": art} if w is None else {"art": art, "wert": w}
            st_py, o_py = py_api(n, quelle, "POST", "/api/v1/absicht", {}, k)
            _, st_c, o_c = c.frage(f"A {quelle} POST /api/v1/absicht - {json.dumps(k)}").split(" ", 2)
            vg.pruefen(f"Demo, sicherer Modus: {art} ({quelle})", [st_py, o_py], [int(st_c), json.loads(o_c)])
    c.ende()
    print(f"Demo-Vertrag, Stufe 3, sicherer Modus: {vg.zahl} Vergleiche, {len(vg.fehler)} Unterschiede")
    for f in vg.fehler[:20]:
        print(f"  {f[:230]}")
    return len(vg.fehler)


def fehler_texte(programm: str, log: Path, stufe: str) -> int:
    """Fehlermeldung, Fehlertext und Journal für eine Nummer aus der Fehlertabelle (1) und eine unbekannte (4); die
    Mitschnitte enthalten keinen Fehler. Die Nummern stehen in VP 1015 (Schreibrahmen hinter dem Mitschnitt)."""
    v = vertrag_mod.laden(vertrag_mod.PFAD_ECHT)
    kv = vertrag_mod.laden(vertrag_mod.PFAD_DEMO)
    rp = Replay(str(log))
    ev = [e for e in rp.ereignisse if e[1] != "marke"]
    ev += [(rp.ende_ms + 1000 + 3000 * i, "wert", ("M→D", 0x1015, [nr])) for i, nr in enumerate((1, 0, 4, 0))]
    rp.ereignisse, rp.ende_ms = ev, ev[-1][0]
    n = N(v, kv, stufe=stufe, einstellungen=None, replay=rp)
    c = Pruefstand(programm)
    vg = Vergleich(v)
    if c.frage(f"V {vertrag_mod.PFAD_ECHT} {n.ms} {stufe}") != "V ok":
        raise SystemExit("Prüfstand: Vertrag lädt nicht")
    ev = [e for e in ev if e[1] in ("wert", "rahmen")]
    i, texte = 0, set()
    for ms in range(n.ms - n.ms % 1000 + 1000, rp.ende_ms + 3000, 1000):
        while i < len(ev) and ev[i][0] <= ms:
            t, art, d = ev[i]
            b = rahmen(d[0], d[1], d[2]) if art == "wert" else rahmen(d, None, None)
            c.senden(f"B {RICHTUNG[d[0] if art == 'wert' else d]} {t} {b.hex(' ')}")
            i += 1
        schritt(n, c, vg, ms)
        texte |= {m["text"] for m in n.zustand_web["meldungen"] if m["id"] == "fehler"}
    pruefpunkt(n, c, v, vg, mit_absichten=False, lesen=[("journal", "anzahl=500")])
    f1 = v.fehler[1]
    vg.pruefen("Fehlertexte", {f"Fehler 1: {f1['titel']}. {f1['tun']}", "Fehler Nr. 4 (unbekannt)"}, texte)
    c.ende()
    print(f"Fehlertexte: {vg.zahl} Vergleiche, {len(vg.fehler)} Unterschiede")
    for f in vg.fehler[:20]:
        print(f"  {f[:230]}")
    return len(vg.fehler)


def rahmen_einzeln(log: Path, c: Pruefstand, vg: Vergleich) -> int:
    anzahl = 0
    for z in log.read_text(encoding="utf-8", errors="replace").splitlines():
        if not RE_RAHMEN.search(z) or "[CRC ok]" not in z or "B:" not in z:
            continue
        hexteil = z.split("B:", 1)[1].split("|", 1)[0].strip()
        a = c.frage(f"P {hexteil}").split()
        gueltig, crc, adr, worte_c = a[1], a[2], a[3], [int(x, 16) for x in a[4:]]
        m = RE_SCHREIBEN.search(z)
        erwartet = [int(m.group(3), 16), worte_lesen(m.group(4))] if m else None
        ist = [int(adr, 16), worte_c] if worte_c else None
        vg.pruefen(f"Rahmen {hexteil[:40]}", ["1", "1", erwartet], [gueltig, crc, ist])
        anzahl += 1
    return anzahl


def codes(c: Pruefstand, vg: Vergleich) -> None:
    rng = random.Random(58)
    faelle = [(3840, 20202021), (0, 1), (4095, 99999998), (1234, 12345679)]
    faelle += [(rng.randrange(4096), rng.randrange(1, 99999999)) for _ in range(200)]
    for d, p in faelle:
        if not matter_mod.passcode_gueltig(p):
            continue
        a = c.frage(f"M {d} {p}").split()
        vg.pruefen(f"Codes {d}/{p}", [matter_mod.manueller_code(d, p), matter_mod.qr_nutzlast(0xFFF1, 0x8000, d, p, 2)],
                   [a[1], a[2]])


def mitten_zuschneiden(rp: Replay, dauer_ms: int = 600000) -> None:
    """Einstieg mitten im Betrieb: nur die Ereignisse nach dem letzten Schreiben von VP 1103 (die Maschine schreibt
    VP 1100–1109 nur beim eigenen Start und im Menü), höchstens dauer_ms lang."""
    letzte = max((t for t, art, d in rp.ereignisse if art == "wert" and d[1] <= 0x1103 < d[1] + len(d[2])), default=None)
    if letzte is None:
        raise SystemExit("Mitschnitt ohne VP 1103")
    rest = [e for e in rp.ereignisse if e[0] > letzte + 1000 and e[0] <= letzte + 1000 + dauer_ms]
    if not rest:
        raise SystemExit("Mitschnitt endet mit dem letzten VP 1103")
    rp.ereignisse = rest
    rp.start_ms = rest[0][0] - 2000
    rp.ende_ms = rest[-1][0]


# Mit Plänen, damit auch plan.naechster (Zeitplan, bereit um, Modus aus) gegen den Simulator läuft
EINSTELLUNGEN_MITTEN = {"schema": 1, "gespeichert": {"1101": 0, "1103": 0x60, "1104": 0x7C, "1105": 1},
                        "plaene": {"aktiv": True, "abwesend_bis": None, "plaene": [
                            {"id": "werktag", "name": "Werktag", "tage": [1, 2, 3, 4, 5], "art": "bereit_um", "zeit": "06:45",
                             "aus": "09:00", "modus": "bereit", "aktiv": True},
                            {"id": "abend", "name": "Abends aus", "tage": [1, 2, 3, 4, 5, 6, 7], "art": "ein_um",
                             "zeit": "22:30", "aus": None, "modus": "aus", "aktiv": True},
                            {"id": "wochenende", "name": "Wochenende", "tage": [6, 7], "art": "ein_um", "zeit": "08:30",
                             "aus": None, "modus": "bereit", "aktiv": True}]}}


def laufen(programm: str, log: Path, stufe: str, mitten: str | None = None, einst_daten: dict | None = None) -> int:
    """mitten: None = ganzer Mitschnitt; "leer" = ab der Mitte ohne gemerkte Einstellungen; "gespeichert" = mit.
    einst_daten: gespeicherte Einstellungen für beide Seiten."""
    v = vertrag_mod.laden(vertrag_mod.PFAD_ECHT)
    kv = vertrag_mod.laden(vertrag_mod.PFAD_DEMO)
    rp = Replay(str(log))
    # Marken stehen nur im Mitschnitt. Auf N gibt es dafür POST marke, das prüft pruefpunkt().
    rp.ereignisse = [e for e in rp.ereignisse if e[1] != "marke"]
    einst = None
    if mitten:
        mitten_zuschneiden(rp)
    if mitten == "gespeichert":
        einst_daten = EINSTELLUNGEN_MITTEN
    if einst_daten:
        einst = Path(tempfile.mkdtemp(prefix="n_mitten_")) / "einstellungen.json"
        einst.write_text(json.dumps(einst_daten), encoding="utf-8")
    n = N(v, kv, stufe=stufe, einstellungen=einst, replay=rp)
    c = Pruefstand(programm)
    vg = Vergleich(v)
    a = c.frage(f"V {vertrag_mod.PFAD_ECHT} {n.ms} {stufe}")
    if a != "V ok":
        raise SystemExit(f"Prüfstand: {a}")
    if einst:
        e = c.frage("E " + json.dumps(einst_daten))
        if e != "E ok":
            raise SystemExit(f"Prüfstand: {e}")
    einzeln = rahmen_einzeln(log, c, vg)
    codes(c, vg)
    ziel_regeln(n, c, vg)
    rezepte_anlegen(n, c, vg)
    # Rahmen für den C-Kern in Zeitfolge (dieselben Ereignisse wie im Replay)
    ev = [(t, art, d) for t, art, d in rp.ereignisse if art in ("wert", "rahmen")]
    i = 0
    ms = n.ms - n.ms % 1000 + 1000
    ende = rp.ende_ms + 15000
    schritte = 0
    while ms <= ende:
        while i < len(ev) and ev[i][0] <= ms:
            t, art, d = ev[i]
            b = rahmen(d[0], d[1], d[2]) if art == "wert" else rahmen(d, None, None)
            c.senden(f"B {RICHTUNG[d[0] if art == 'wert' else d]} {t} {b.hex(' ')}")
            i += 1
        schritt(n, c, vg, ms)
        if schritte % 300 == 0:
            pruefpunkt(n, c, v, vg, mit_absichten=schritte % 900 == 0)
        schritte += 1
        ms += 1000
    pruefpunkt(n, c, v, vg, mit_absichten=True)
    logbuch_ergaenzen(n, c, vg)
    ms += 1000
    schritt(n, c, vg, ms)                     # Bewertung und Gramm nach den Änderungen
    pruefpunkt(n, c, v, vg, mit_absichten=False)
    if not mitten:
        # Gemerkte Wörter (VP 1101/1103/1104/1105): C speichert dasselbe, das der Simulator im Rohabbild hat
        g = json.loads(c.frage("G")[2:]).get("gespeichert", {})
        vg.pruefen("gespeicherte Wörter", {f"{a:04X}": w for a, w in sorted(n.roh.gs.items())}, g)
    if mitten:
        # Bei laufender Maschine gibt es auch ohne neues VP 1103 kein „unbekannt“ (gemerkte Werte oder vorläufiges Soll)
        z = n.werte["maschine.zustand"]["wert"]
        ph = n.werte["bereitschaft.phase"]["wert"]
        if z in (None, "unbekannt") or ph is None:
            vg.fehler.append(f"Einstieg mitten im Betrieb ({mitten}): Zustand {z!r}, Phase {ph!r}")
        if mitten == "gespeichert":
            k = n.werte["kessel.kaffee.soll"]
            if k["wert"] != 96 or k["herkunft"] != "gespeichert":
                vg.fehler.append(f"Einstieg mitten im Betrieb: Soll Kaffee {k}")
    ms = sicherer_modus(n, c, v, vg, ms)
    # Parser: Müll, falsche CRC, abgebrochener Rahmen (nach dem Replay, damit die CRC-Erkennung steht)
    gut = rahmen("M→D", 0x1010, [1, 2, 3])
    schlecht = bytearray(gut)
    schlecht[-1] ^= 0xFF
    vorher = json.loads(c.frage("K")[2:])
    # zuerst ein gültiger Rahmen (Kanal kennt dann die CRC), dann Müll, falsche CRC, abgebrochener Rahmen
    c.senden(f"B 0 {ms} {gut.hex(' ')} 00 11 22 {schlecht.hex(' ')} 5A A5 08 82 10")
    nachher = json.loads(c.frage("K")[2:])
    v0, v1 = vorher["leitung"]["m_d"], nachher["leitung"]["m_d"]
    vg.pruefen("Parser: Müll, falsche CRC, Abbruch",
               {"rahmen": v0["rahmen"] + 2, "crc_fehler": v0["crc_fehler"] + 1, "abbrueche": v0["abbrueche"] + 1},
               {k: v1[k] for k in ("rahmen", "crc_fehler", "abbrueche")})
    c.ende()
    system = sum(1 for e in n.abs.archiv if e["quelle"] == "system")
    print(f"{log.name}: {einzeln} Rahmen einzeln, {schritte} Schritte, {vg.zahl} Vergleiche, "
          f"{len(vg.fehler)} Unterschiede, Absichten von system: {system}")
    gruppen: dict = {}
    for f in vg.fehler:      # nach Muster: Zeitstempel, Indizes und Ids heraus
        m = re.sub(r"\[\d+\]", "[]", re.sub(r"\b\d{10,}\b", "T", f.split(":", 1)[0]))
        m = re.sub(r"absicht/\d+", "absicht/N", m)
        gruppen.setdefault(m, []).append(f)
    for m, fs in sorted(gruppen.items(), key=lambda x: -len(x[1])):
        print(f"  {len(fs):5d} × {fs[0][:230]}")
    return len(vg.fehler)


FLASH_DATEN = 0xDA000     # Bereich wie auf dem S3 (0x726000–0x800000)


def neustart_mit_daten(programm: str, log: Path, stufe: str, geplant: bool) -> int:
    """Daten über Neustarts: Mitschnitt bis nach dem dritten Bezug, dann Neustart von N (geplant: admin/neustart
    sichert alles; sonst Stromausfall: nur was bis dahin gesichert war), 3 min Pause, weiter bis zum Ende.
    C mit Flash im Prüfstand, Python mit Datei. Danach müssen Bezüge, Aufheizungen, Tage und Verlauf gleich sein,
    die Pause muss im Verlauf als Lücke stehen."""
    v = vertrag_mod.laden(vertrag_mod.PFAD_ECHT)
    kv = vertrag_mod.laden(vertrag_mod.PFAD_DEMO)
    rp = Replay(str(log))
    rp.ereignisse = [e for e in rp.ereignisse if e[1] != "marke"]
    ordner = Path(tempfile.mkdtemp(prefix="n_daten_"))
    einst, daten = ordner / "einstellungen.json", ordner / "daten.json"
    n = N(v, kv, stufe=stufe, einstellungen=einst, replay=rp, daten=daten)
    c = Pruefstand(programm)
    vg = Vergleich(v)
    c.frage(f"F {FLASH_DATEN}")
    if c.frage(f"V {vertrag_mod.PFAD_ECHT} {n.ms} {stufe}") != "V ok":
        raise SystemExit("Prüfstand: Vertrag lädt nicht")
    ev = [(t, art, d) for t, art, d in rp.ereignisse if art in ("wert", "rahmen")]
    rezepte_anlegen(n, c, vg)

    def laufen_bis(n, ev, i, ms, ende, schritte, bedingung=None):
        while ms <= ende:
            while i < len(ev) and ev[i][0] <= ms:
                t, art, d = ev[i]
                b = rahmen(d[0], d[1], d[2]) if art == "wert" else rahmen(d, None, None)
                c.senden(f"B {RICHTUNG[d[0] if art == 'wert' else d]} {t} {b.hex(' ')}")
                i += 1
            schritt(n, c, vg, ms)
            if schritte % 300 == 0:
                pruefpunkt(n, c, v, vg, mit_absichten=False)
            schritte += 1
            ms += 1000
            if bedingung and bedingung():
                break
        return i, ms, schritte

    ms = n.ms - n.ms % 1000 + 1000
    i, ms, schritte = laufen_bis(n, ev, 0, ms, rp.ende_ms, 0,
                                 lambda: len(n.logik.bezuege) >= 3 and len(n.logik.aufheizungen) >= 1)
    if len(n.logik.bezuege) < 3:
        raise SystemExit(f"{log.name}: keine drei Bezüge für den Neustart-Test")
    i, ms, schritte = laufen_bis(n, ev, i, ms, ms + 30000, schritte)   # Erholung des letzten Bezugs abwarten
    pruefpunkt(n, c, v, vg, mit_absichten=False)
    vorher = {p: py_api(n, "web", "GET", "/api/v1/" + p, q, None)[1]
              for p, q in (("bezuege", {"anzahl": "5"}), ("aufheizungen", {"anzahl": "5"}), ("tage", {"anzahl": "3"}),
                           ("rezepte", {}), ("logbuch", {"anzahl": "500"}))}
    if geplant:
        st_py, o_py = py_api(n, "web", "POST", "/api/v1/admin/neustart", {}, None)
        _, st_c, _ = c.frage("A web POST /api/v1/admin/neustart - -").split(" ", 2)
        vg.pruefen("admin/neustart Status", st_py, int(st_c))
    # Neustart nach 3 min: beide Seiten neu, Ereignisse der Pause gehen verloren
    alt_ms = ms - 1000
    neu_ms = ms + 180000
    rp2 = Replay(str(log))
    rp2.ereignisse = [e for e in rp2.ereignisse if e[1] != "marke" and e[0] > neu_ms]
    rp2.start_ms = neu_ms
    n = N(v, kv, stufe=stufe, einstellungen=einst, replay=rp2, start_ms=neu_ms, daten=daten)
    g = c.frage("G")[2:]
    if c.frage(f"V {vertrag_mod.PFAD_ECHT} {neu_ms} {stufe}") != "V ok":
        raise SystemExit("Prüfstand: Neustart scheitert")
    c.frage("E " + g)
    ev2 = [(t, art, d) for t, art, d in rp2.ereignisse if art in ("wert", "rahmen")]
    ms = neu_ms - neu_ms % 1000 + 1000
    j, ms, schritte = laufen_bis(n, ev2, 0, ms, ms, schritte)
    pruefpunkt(n, c, v, vg, mit_absichten=False)
    # Nicht nur gleich, sondern auch da: Bezüge wie vor dem Neustart, Lücke im Verlauf
    nachher = {p: py_api(n, "web", "GET", "/api/v1/" + p, q, None)[1]
               for p, q in (("bezuege", {"anzahl": "5"}), ("aufheizungen", {"anzahl": "5"}), ("tage", {"anzahl": "3"}),
                           ("rezepte", {}), ("logbuch", {"anzahl": "500"}))}
    # gleich vor und nach dem Neustart; nicht: die laufende Aufheizung (beginnt nach dem Start neu) und nach einem
    # Stromausfall die Laufzeiten seit der letzten Sicherung der Tageswerte (höchstens 5 min)
    for d in (vorher, nachher):
        d["aufheizungen"].pop("laufend", None)
        d["rezepte"].pop("anwenden", None)   # Meldung zum letzten Anwenden: flüchtig, nach dem Neustart leer
        if not geplant:
            for t in d["tage"].get("tage", []):
                for x in ("laufzeit_min", "bereit_min"):
                    t.pop(x, None)
    for p in nachher:
        f: list = []
        unterschiede(vorher[p], nachher[p], p, f)
        for x in f[:5]:
            vg.fehler.append(f"Neustart ({'geplant' if geplant else 'Stromausfall'}), vorher ≠ nachher: {x}")
    _, _, o_c = c.frage("A web GET /api/v1/verlauf bereich=48h&werte=kessel.kaffee.ist -").split(" ", 2)
    o = json.loads(o_c)
    m0, r = o["start_ms"] // 60000, o["reihen"]["kessel.kaffee.ist"]
    alt_min = alt_ms // 60000                       # lief beim Neustart, nie abgeschlossen
    pause = r[alt_min - m0:neu_ms // 60000 - m0]
    davor = [w for w in r[:alt_min - m0] if w is not None]
    luecke = len(pause)
    if not davor or any(w is not None for w in pause) or luecke < 3 or (geplant and r[alt_min - 1 - m0] is None):
        vg.fehler.append(f"Neustart: Verlauf ohne Lücke oder ohne alte Werte ({len(davor)} Werte davor, "
                         f"Pause {pause}, letzte Minute davor {r[alt_min - 1 - m0]})")
    i, ms, schritte = laufen_bis(n, ev2, j, ms, rp2.ende_ms + 15000, schritte)
    pruefpunkt(n, c, v, vg, mit_absichten=False)
    k = json.loads(c.frage("K")[2:])["speicher"]["dauerhaft"]
    c.ende()
    for f in sorted(ordner.iterdir()):
        f.unlink()
    ordner.rmdir()
    art = "geplant" if geplant else "Stromausfall"
    b = k["bereiche"]
    print(f"{log.name}, Neustart {art}: {len(nachher['bezuege'].get('bezuege', []))} Bezüge, "
          f"geladen {b['bezuege']['geladen']}/{b['aufheizungen']['geladen']}/{b['tage']['geladen']}/{b['verlauf']['geladen']} "
          f"Sätze, Lücke {luecke} min, {vg.zahl} Vergleiche, {len(vg.fehler)} Unterschiede")
    for f in vg.fehler[:20]:
        print(f"  {f[:230]}")
    return len(vg.fehler)


def stand() -> str:
    """Prüfsumme der Referenz (Simulator und Vertrag): jedes Ergebnis gehört zu genau einem Stand."""
    h = hashlib.md5()
    for f in sorted((WURZEL / "werkzeuge" / "simulator").glob("*.py")) + [WURZEL / "protokoll" / "protokoll.yaml"]:
        h.update(f.read_bytes())
    return h.hexdigest()[:12]


# Regeln ohne Beleg (ab Werk null): einmal mit gesetzten Werten (Bewertung, Gramm, Kosten, Wartung), einmal Schema 1 mit
# den alten Standards (werden beim Laden nicht gesetzt, Journal). Unstimmiges Shot-Ziel aus einem Stand vor der Prüfung:
# beide Seiten laden es als nicht gesetzt, mit Journalzeile.
REGELSTAENDE = {
    "gesetzt": {"schema": 2, "regeln": {
        "shot.ziel_von_s": 24, "shot.ziel_bis_s": 31, "shot.warn_ab_s": 36, "shot.dosis_doppelt_g": 17,
        "energie.preis_ct_kwh": 32, "wartung.rueckspuelen_bezuege": 2, "wartung.filter_monate": 6,
        "wartung.entkalken_monate": 12}},
    "alt": {"schema": 1, "regeln": {
        "shot.ziel_von_s": 25, "shot.ziel_bis_s": 30, "shot.warn_ab_s": 35, "shot.dosis_doppelt_g": 18,
        "energie.preis_ct_kwh": 35, "wartung.rueckspuelen_bezuege": 50, "wartung.filter_monate": 6,
        "wartung.entkalken_monate": 12}},
    "unstimmig": {"schema": 2, "regeln": {"shot.ziel_von_s": 31, "shot.ziel_bis_s": 24, "shot.dosis_doppelt_g": 17}},
}


def aufgaben(programm: str, mitschnitte: list[str], stufe: str, nur_mitte: bool) -> dict:
    """Alle Vergleiche als Name → Aufruf, die Aufrufe hängen nicht voneinander ab (pruefen.sh startet sie gleichzeitig).
    Die längsten zuerst: ein ganzer Mitschnitt dauert so lange, wie er groß ist."""
    alle: dict = {}
    if not nur_mitte:
        for m in sorted(mitschnitte, key=lambda m: -Path(m).stat().st_size):
            alle[f"mitschnitt:{Path(m).name}"] = lambda m=m: laufen(programm, Path(m), stufe)
    # Einstieg mitten im Betrieb (N startet neu, die Maschine schreibt VP 1100–1109 nicht noch einmal)
    mitte = mitschnitte[-1]
    for art in ("leer", "gespeichert"):
        alle[f"mitte:{art}"] = lambda art=art: laufen(programm, Path(mitte), stufe, art)
    if nur_mitte:
        return alle
    alle["sicher"] = lambda: sicher_sollwerte(programm, Path(mitschnitte[0]))
    alle["fehlertexte"] = lambda: fehler_texte(programm, Path(mitschnitte[0]), stufe)
    synth = [m for m in mitschnitte if "synth" in m]
    for name, einst in REGELSTAENDE.items():
        alle[f"regeln:{name}"] = lambda einst=einst: laufen(programm, Path((synth or mitschnitte)[0]), stufe, None, einst)
    if synth:
        for name, geplant in (("geplant", True), ("stromausfall", False)):
            alle[f"neustart:{name}"] = lambda geplant=geplant: neustart_mit_daten(programm, Path(synth[0]), stufe, geplant)
    return alle


def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("pruefstand")
    p.add_argument("mitschnitt", nargs="+")
    p.add_argument("--stufe", default="1a")
    p.add_argument("--nur-mitte", action="store_true", help="nur der Einstieg mitten im Betrieb (schnell)")
    p.add_argument("--aufgaben", action="store_true", help="nur die Namen der Vergleiche ausgeben")
    p.add_argument("--aufgabe", help="nur diesen einen Vergleich (Name aus --aufgaben)")
    a = p.parse_args()
    alle = aufgaben(a.pruefstand, a.mitschnitt, a.stufe, a.nur_mitte)
    if a.aufgaben:
        print("\n".join(alle))
        return 0
    if a.aufgabe:
        if a.aufgabe not in alle:
            p.error(f"Vergleich „{a.aufgabe}“ gibt es nicht")
        alle = {a.aufgabe: alle[a.aufgabe]}
    print(f"Referenz: Simulator und protokoll.yaml, Stand {stand()}")
    return 1 if sum(f() for f in alle.values()) else 0


if __name__ == "__main__":
    sys.exit(main())
