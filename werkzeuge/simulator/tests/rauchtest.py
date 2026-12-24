#!/usr/bin/env python3
"""Rauchtest: startet den Simulator (echt und demo), fragt alle Endpunkte ab, prüft die Formen,
liest SSE und die Display-Leitung und beendet den Simulator wieder.

    python3 werkzeuge/simulator/tests/rauchtest.py [--port 18058] [--link-port 17658]

Benutzt eigene Ports und eine Einstellungsdatei in einem Temp-Ordner, den er am Ende löscht.
Rückgabe 0 = alles grün.
"""
from __future__ import annotations

import argparse
import json
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

sys.dont_write_bytecode = True
HIER = Path(__file__).resolve().parent
SIM = HIER.parent
WURZEL = SIM.parent.parent
sys.path.insert(0, str(SIM.parent))
import displaylink  # noqa: E402

ergebnisse = []


def pruefe(name: str, bedingung: bool, info: str = "") -> None:
    ergebnisse.append((name, bool(bedingung)))
    print(("  ok    " if bedingung else "  FEHLER") + f" {name}" + (f"  ({info})" if info and not bedingung else ""))


class Sim:
    def __init__(self, args: list, port: int, link: int, ordner: Path, name: str):
        self.port, self.link = port, link
        self.log = open(ordner / f"{name}.log", "w", encoding="utf-8")
        cmd = [sys.executable, "-B", str(SIM / "sim.py"), "--port", str(port), "--link-port", str(link),
               "--einstellungen", str(ordner / f"{name}_einst.json")] + args
        self.p = subprocess.Popen(cmd, stdout=self.log, stderr=subprocess.STDOUT, cwd=str(WURZEL))
        frist = time.time() + 30
        while time.time() < frist:
            try:
                self.get("/api/v1/zustand")
                return
            except Exception:
                time.sleep(0.2)
        raise RuntimeError("Simulator startet nicht")

    def anfrage(self, methode: str, pfad: str, koerper=None):
        daten = None if koerper is None else json.dumps(koerper).encode()
        req = urllib.request.Request(f"http://127.0.0.1:{self.port}{pfad}", data=daten, method=methode,
                                     headers={"Content-Type": "application/json"} if daten else {})
        try:
            with urllib.request.urlopen(req, timeout=10) as r:
                return r.status, json.loads(r.read() or b"null"), dict(r.headers)
        except urllib.error.HTTPError as e:
            return e.code, json.loads(e.read() or b"null"), dict(e.headers)

    def get(self, pfad):
        return self.anfrage("GET", pfad)

    def roh_get(self, pfad):
        with urllib.request.urlopen(f"http://127.0.0.1:{self.port}{pfad}", timeout=10) as r:
            return r.status, r.read(), r.headers.get("Content-Type", "")

    def stoppen(self):
        self.p.terminate()
        try:
            self.p.wait(10)
        except subprocess.TimeoutExpired:
            self.p.kill()
        self.log.close()


def sse_lesen(port: int, sekunden: float = 2.5) -> dict:
    s = socket.create_connection(("127.0.0.1", port), timeout=sekunden + 2)
    s.sendall(b"GET /api/v1/ereignisse HTTP/1.1\r\nHost: x\r\nAccept: text/event-stream\r\n\r\n")
    s.settimeout(0.5)
    puffer, ende = b"", time.time() + sekunden
    while time.time() < ende:
        try:
            teil = s.recv(65536)
            if not teil:
                break
            puffer += teil
        except socket.timeout:
            pass
    s.close()
    text = puffer.decode("utf-8", "replace")
    arten = {}
    for block in text.split("\n\n"):
        ev = [z[7:] for z in block.splitlines() if z.startswith("event: ")]
        if ev:
            arten[ev[0]] = arten.get(ev[0], 0) + 1
    return {"kopf": text.split("\r\n\r\n")[0], "arten": arten}


def link_pruefen(link: int, vertrag_stand: str, tag: str) -> None:
    s = socket.create_connection(("127.0.0.1", link), timeout=5)
    emp = displaylink.Empfaenger()
    s.sendall(displaylink.rahmen_bauen({"typ": "hallo", "link": 1, "vertrag": vertrag_stand, "fw": "rauchtest", "rolle": "display"}))
    s.sendall(displaylink.rahmen_bauen({"typ": "anfrage", "id": 1, "pfad": "/api/v1/system"}))
    s.sendall(displaylink.rahmen_bauen({"typ": "absicht", "id": 2, "art": "sperre", "wert": False}))
    s.sendall(displaylink.rahmen_bauen({"typ": "lebt"}))
    s.settimeout(0.3)
    nachr, ende = [], time.time() + 2.0
    while time.time() < ende:
        try:
            teil = s.recv(65536)
            if not teil:
                break
            nachr += emp.futtern(teil)
        except socket.timeout:
            pass
    s.close()
    typen = [m.get("typ") for m in nachr]
    hallo = next((m for m in nachr if m.get("typ") == "hallo"), {})
    pruefe(f"{tag} Link: hallo-Antwort von N", hallo.get("rolle") == "n" and hallo.get("link") == 1, str(hallo)[:120])
    pruefe(f"{tag} Link: zustand ≥ 4/2 s", typen.count("zustand") >= 4, str(typen.count("zustand")))
    z = next((m for m in nachr if m.get("typ") == "zustand"), {}).get("daten", {})
    pruefe(f"{tag} Link: zustand mit Absichten aus Sicht lokal", "absichten" in z and "werte" in z)
    pruefe(f"{tag} Link: zustand mit Matter-Block", isinstance(z.get("matter"), dict) and "gekoppelt" in z["matter"], str(z.get("matter")))
    a1 = next((m for m in nachr if m.get("typ") == "antwort" and m.get("id") == 1), {})
    pruefe(f"{tag} Link: anfrage → antwort 200", a1.get("status") == 200 and "stufe" in (a1.get("daten") or {}), str(a1)[:120])
    a2 = next((m for m in nachr if m.get("typ") == "antwort" and m.get("id") == 2), {})
    pruefe(f"{tag} Link: absicht → antwort", a2.get("status") in (202, 409), str(a2)[:120])


def warten_bis(sim: Sim, bedingung, sekunden: float = 8.0) -> bool:
    ende = time.time() + sekunden
    while time.time() < ende:
        if bedingung(sim.get("/api/v1/zustand")[1]):
            return True
        time.sleep(0.3)
    return False


def matter_pruefen(sim: Sim, tag: str, demo: bool) -> None:
    st, z, _ = sim.get("/api/v1/zustand")
    pruefe(f"{tag} zustand.matter nicht gekoppelt", z.get("matter") == {"gekoppelt": False, "controller": 0}, str(z.get("matter")))
    st, d, _ = sim.get("/api/v1/matter")
    pruefe(f"{tag} GET matter 200", st == 200 and "endpunkte" in d, f"{st}")
    k = d.get("kopplung", {})
    pruefe(f"{tag} matter: QR MT:… 22 Zeichen, manueller Code 11 Ziffern",
           k.get("qr", "").startswith("MT:") and len(k.get("qr", "")) == 22 and len(k.get("manuell", "")) == 11
           and k.get("manuell", "").isdigit(), str(k))
    pruefe(f"{tag} matter: Test-IDs gekennzeichnet", d.get("geraet", {}).get("test_ids") is True)
    ep = {e["id"]: e for e in d.get("endpunkte", [])}
    pruefe(f"{tag} matter: 10 Endpunkte mit zustand und grund (8 Wassermelder, 9 Energie, 10 Gefahr)", len(ep) == 10
           and all(e["zustand"] in ("aktiv", "wartet") and "grund" in e for e in ep.values()))
    pruefe(f"{tag} matter: Kessel als Temperatursensoren aktiv",
           all(ep.get(i, {}).get("zustand") == "aktiv" and ep[i]["typ"] == "temperatursensor" for i in (1, 2)),
           str([(ep.get(i, {}).get("zustand"), ep.get(i, {}).get("grund")) for i in (1, 2)]))
    m7 = ep.get(7, {})
    pruefe(f"{tag} matter: Endpunkt 7 Wartung fällig, Kontaktsensor aktiv, geschlossen (nichts fällig)",
           m7.get("typ") == "kontaktsensor" and m7.get("zustand") == "aktiv" and m7.get("matter_wert") is True,
           str({k: m7.get(k) for k in ("typ", "zustand", "grund", "wert", "matter_wert")}))
    m4 = ep.get(4, {})
    if demo:
        pruefe(f"{tag} matter: Maschine (Ein/Aus) aktiv in Stufe 3", m4.get("zustand") == "aktiv", str(m4.get("grund")))
    else:
        # Keine Stufen-Sperre mehr: Maschine wartet höchstens auf den Wert, nie auf eine Stufe
        pruefe(f"{tag} matter: Maschine nicht nach Stufe gesperrt (Stufe 1a)",
               "Stufe" not in str(m4.get("grund")), f"{m4.get('zustand')} {m4.get('grund')}")
    st, d, _ = sim.anfrage("POST", "/api/v1/matter", {"aktion": "koppeln_simulieren"})
    pruefe(f"{tag} POST matter koppeln_simulieren", st == 200 and d.get("controller", {}).get("fabric_index") == 1, f"{st} {d}")
    pruefe(f"{tag} zustand.matter gekoppelt (1 Controller)",
           warten_bis(sim, lambda z: z.get("matter") == {"gekoppelt": True, "controller": 1}, 3))
    if demo:
        # Ein über Matter (Fern-Ein „frei“): in Standby bringen, dann Ein vom Controller → ausgeführt
        sim.anfrage("POST", "/api/v1/sim", {"aktion": "szenario", "name": "standby"})
        ok = warten_bis(sim, lambda z: z["werte"]["maschine.zustand"]["wert"] == "standby")
        st, d, _ = sim.anfrage("POST", "/api/v1/matter", {"aktion": "befehl_simulieren", "endpunkt": 4, "an": True})
        pruefe(f"{tag} Matter-Ein im Standby → 202 ausstehend",
               ok and st == 202 and d.get("zustand") == "ausstehend", f"{ok} {st} {d}")
        pruefe(f"{tag} Matter-Ein: Maschine verlässt Standby",
               warten_bis(sim, lambda z: z["werte"]["maschine.zustand"]["wert"] != "standby", 5))
        sim.anfrage("POST", "/api/v1/sim", {"aktion": "szenario", "name": "bereit"})
        warten_bis(sim, lambda z: z["werte"]["maschine.zustand"]["wert"] in ("bereit", "aufheizen"))
        st, d, _ = sim.anfrage("POST", "/api/v1/matter", {"aktion": "befehl_simulieren", "endpunkt": 4, "an": False})
        pruefe(f"{tag} Matter-Aus (Standby) → 202 ausstehend", st == 202 and d.get("zustand") == "ausstehend", f"{st} {d}")
        frist, zustand = time.time() + 5, None
        while time.time() < frist and st == 202:
            zustand = sim.get(f"/api/v1/absicht/{d['id']}")[1].get("zustand")
            if zustand != "ausstehend":
                break
            time.sleep(0.3)
        e = sim.get(f"/api/v1/absicht/{d.get('id')}")[1] if st == 202 else {}
        pruefe(f"{tag} Matter-Aus wird erledigt, Quelle matter", zustand == "erledigt" and e.get("quelle") == "matter", f"{zustand} {e}")
    else:
        st, d, _ = sim.anfrage("POST", "/api/v1/matter", {"aktion": "befehl_simulieren", "endpunkt": 4, "an": True})
        # Stufe 1a sperrt nichts mehr: Ein über Matter wird nach der Lage geprüft (Maschine läuft schon)
        pruefe(f"{tag} Matter-Ein in Stufe 1a → 409 nach Lage, nicht nach Stufe",
               st == 409 and d.get("fehler") == "läuft schon", f"{st} {d}")
    st, d, _ = sim.anfrage("POST", "/api/v1/matter", {"aktion": "zuruecksetzen"})
    pruefe(f"{tag} POST matter zuruecksetzen", st == 200 and d.get("entfernt") == 1, f"{st} {d}")
    st, d, _ = sim.anfrage("POST", "/api/v1/matter", {"aktion": "gibtsnicht"})
    pruefe(f"{tag} POST matter unbekannte aktion → 400", st == 400 and "fehler" in d, f"{st}")


def automationen_pruefen(sim: Sim, tag: str, demo: bool) -> None:
    """§11: Wartung, Standby in Stufen, Boot-Schutz."""
    # Wartung
    st, d, _ = sim.get("/api/v1/wartung")
    pruefe(f"{tag} GET wartung: 3 Erinnerungen, nichts fällig",
           st == 200 and [x["art"] for x in d.get("wartungen", [])] == ["rueckspuelen", "filter", "entkalken"]
           and d.get("faellig") is False, f"{st} {d}")
    z = sim.get("/api/v1/zustand")[1]["werte"]
    # erster Anker = Beginn des Vorlaufs (der Simulator rechnet 48 h Vergangenheit), daher 0–3 Tage
    # Seit der Bezug (bezug.laeuft) belegt ist, zählt auch der echte Vertrag die Bezüge seit dem Rückspülen
    pruefe(f"{tag} wartung: Filter seit 0–3 Tagen, Rückspülen gezählt",
           z["wartung.filter.seit_tage"]["wert"] in (0, 1, 2, 3) and isinstance(z["wartung.rueckspuelen.seit"]["wert"], int),
           str((z["wartung.filter.seit_tage"], z["wartung.rueckspuelen.seit"])))
    st, d, _ = sim.anfrage("POST", "/api/v1/absicht", {"art": "wartung_erledigt", "wert": "filter"})
    pruefe(f"{tag} absicht wartung_erledigt → 202 erledigt", st == 202 and d.get("zustand") == "erledigt", f"{st} {d}")
    st, d, _ = sim.anfrage("POST", "/api/v1/absicht", {"art": "wartung_erledigt", "wert": "kaffee"})
    pruefe(f"{tag} wartung_erledigt mit falschem Wert → 400", st == 400, f"{st}")
    pruefe(f"{tag} wartung: Journal „Wartung erledigt“", any("Wartung erledigt: Wasserfilter" in e["text"]
           for e in sim.get("/api/v1/journal?anzahl=50")[1]["eintraege"]))
    # Pläne mit Modus
    st, p, _ = sim.get("/api/v1/plaene")
    pruefe(f"{tag} plaene: modus je Plan und Block leerlauf",
           st == 200 and all(x.get("modus") in ("bereit", "abgesenkt", "aus") for x in p["plaene"]) and "leerlauf" in p, str(p)[:200])
    st, d, _ = sim.anfrage("PUT", "/api/v1/plaene", {"plaene": [{"tage": [1], "art": "ein_um", "zeit": "07:00", "modus": "abgesenkt"}]})
    pruefe(f"{tag} PUT plaene abgesenkt ohne Aus-Zeit → 400", st == 400, f"{st} {d}")
    # Standby in Stufen
    ll = p.get("leerlauf", {})
    if demo:
        pruefe(f"{tag} leerlauf verfügbar in Stufe 3", ll.get("verfuegbar") is True, str(ll))
        sim.anfrage("PUT", "/api/v1/regeln", {"leerlauf.absenken_nach_min": 1})
        sim.anfrage("POST", "/api/v1/sim", {"aktion": "szenario", "name": "bereit"})
        sim.anfrage("POST", "/api/v1/sim", {"aktion": "zeitraffer", "faktor": 60})
        ok = warten_bis(sim, lambda z: z["werte"]["kessel.kaffee.soll"]["wert"] == 90
                        and z["werte"]["kessel.dampf.soll"]["wert"] == 117, 12)
        pruefe(f"{tag} leerlauf: nach 1 min abgesenkt (90/117 °C beobachtet)", ok,
               str(sim.get("/api/v1/plaene")[1].get("leerlauf")))
        pruefe(f"{tag} leerlauf: Phase abgesenkt", warten_bis(sim, lambda z: z["werte"]["leerlauf.phase"]["wert"] == "abgesenkt", 3))
        sim.anfrage("POST", "/api/v1/sim", {"aktion": "zeitraffer", "faktor": 1})
        st, d, _ = sim.anfrage("POST", "/api/v1/sim", {"aktion": "taste", "code": 7})
        pruefe(f"{tag} POST sim taste", st == 200, f"{st} {d}")
        pruefe(f"{tag} leerlauf: Taste stellt 96/124 °C wieder her",
               warten_bis(sim, lambda z: z["werte"]["kessel.kaffee.soll"]["wert"] == 96
                          and z["werte"]["kessel.dampf.soll"]["wert"] == 124, 8))
        sim.anfrage("PUT", "/api/v1/regeln", {"leerlauf.absenken_nach_min": 20})
    else:
        pruefe(f"{tag} leerlauf verfügbar (Wege beider Sollwerte belegt)", ll.get("verfuegbar") is True, str(ll))
    # Sicherer Modus (Kennungen weiter bootschutz.*)
    st, d, _ = sim.anfrage("POST", "/api/v1/sim", {"aktion": "absturz", "anzahl": 3})
    pruefe(f"{tag} POST sim absturz 3× → sicherer Modus aktiv", st == 200 and "sicherer Modus aktiv" in d.get("text", ""), f"{st} {d}")
    pruefe(f"{tag} bootschutz.aktiv im Zustand und Meldung (warnung)",
           warten_bis(sim, lambda z: z["werte"]["bootschutz.aktiv"]["wert"] is True
                      and any(m["id"] == "bootschutz" and m["stufe"] == "warnung" for m in z["meldungen"]), 3))
    st, d, _ = sim.anfrage("POST", "/api/v1/absicht", {"art": "standby"})
    pruefe(f"{tag} sicherer Modus: Standby → 409" + (" „Sicherer Modus …“" if demo else " (Stufe zuerst)"),
           st == 409 and (str(d.get("fehler")).startswith("Sicherer Modus") if demo else True), f"{st} {d}")
    st, d, _ = sim.anfrage("PUT", "/api/v1/regeln", {"leerlauf.absenken_nach_min": 20})
    pruefe(f"{tag} sicherer Modus: Web nur lesend (PUT regeln → 423)",
           st == 423 and d.get("code") == "sicherer_modus", f"{st} {d}")
    st, sy, _ = sim.get("/api/v1/system")
    pruefe(f"{tag} system.bootschutz", st == 200 and sy.get("bootschutz", {}).get("aktiv") is True
           and sy["bootschutz"].get("neustarts") == 3, str(sy.get("bootschutz")))
    st, d, _ = sim.anfrage("POST", "/api/v1/absicht", {"art": "bootschutz_zuruecksetzen"})
    pruefe(f"{tag} absicht bootschutz_zuruecksetzen → 202 erledigt", st == 202 and d.get("zustand") == "erledigt", f"{st} {d}")
    pruefe(f"{tag} sicherer Modus aus nach Zurücksetzen",
           warten_bis(sim, lambda z: z["werte"]["bootschutz.aktiv"]["wert"] is False
                      and not any(m["id"] == "bootschutz" for m in z["meldungen"]), 3))


def rezepte_pruefen(sim: Sim, tag: str, demo: bool) -> None:
    """Rezepte und Logbuch (Testdaten nur im Simulator, ohne Datei): anlegen, aktiv, Bezug → Eintrag, ergänzen,
    bewerten, „bestes“ übernehmen, löschen (Eintrag behält die Rezept-Nr., die Web zeigt „Rezept gelöscht“)."""
    st, d, _ = sim.get("/api/v1/rezepte")
    pruefe(f"{tag} GET rezepte leer mit Grenzen", st == 200 and d.get("rezepte") == [] and d.get("aktiv") is None
           and d.get("rezepte_max", 0) > 0 and d.get("eintraege_max", 0) > 0, f"{st} {d}")
    st, d, _ = sim.anfrage("POST", "/api/v1/rezepte", {"kurzname": "Rauchtest", "kaffee_soll": 89})
    pruefe(f"{tag} POST rezepte Soll 89 → 400 mit felder", st == 400 and "kaffee_soll" in d.get("felder", {}), f"{st} {d}")
    st, r, _ = sim.anfrage("POST", "/api/v1/rezepte", {"kurzname": "Rauchtest", "getraenk": "Espresso",
                                                         "ziel_von_s": 25, "ziel_bis_s": 30, "kaffee_soll": 94})
    pruefe(f"{tag} POST rezepte → 201", st == 201 and r.get("id") and r.get("dosis_g") is None, f"{st} {r}")
    rid = r.get("id")
    st, d, _ = sim.anfrage("PUT", "/api/v1/rezepte/aktiv", {"id": rid})
    pruefe(f"{tag} PUT rezepte/aktiv", st == 200 and d.get("aktiv") == rid, f"{st} {d}")
    st, d, _ = sim.get("/api/v1/logbuch")
    pruefe(f"{tag} GET logbuch", st == 200 and isinstance(d.get("eintraege"), list), f"{st}")
    if not demo:
        sim.anfrage("POST", f"/api/v1/rezepte/{rid}/loeschen")
        return
    vorher = {e["nr"] for e in d["eintraege"]}
    sim.anfrage("POST", "/api/v1/sim", {"aktion": "szenario", "name": "bereit"})
    sim.anfrage("POST", "/api/v1/sim", {"aktion": "zeitraffer", "faktor": 10})
    st, d, _ = sim.anfrage("POST", "/api/v1/sim", {"aktion": "bezug", "dauer_s": 27})
    neu = []
    frist = time.time() + 15
    while time.time() < frist and not neu:
        neu = [e for e in sim.get("/api/v1/logbuch")[1]["eintraege"] if e["nr"] not in vorher]
        time.sleep(0.3)
    sim.anfrage("POST", "/api/v1/sim", {"aktion": "zeitraffer", "faktor": 1})
    e = neu[0] if neu else {}
    pruefe(f"{tag} Bezug → Logbuch-Eintrag mit aktivem Rezept", e.get("rezept_id") == rid and e.get("dauer_s"), f"{st} {e}")
    if not e:
        return
    st, d, _ = sim.anfrage("PUT", f"/api/v1/logbuch/{e['nr']}", {"dosis_g": 18.5, "bewertung": 5, "notiz": "gut"})
    pruefe(f"{tag} PUT logbuch ergänzen", st == 200 and d.get("dosis_g") == 18.5 and d.get("bewertung") == 5, f"{st} {d}")
    st, d, _ = sim.anfrage("POST", f"/api/v1/logbuch/{e['nr']}/bestes")
    pruefe(f"{tag} POST bestes übernimmt Dosis, Zielfenster bleibt",
           st == 200 and d.get("bestes_nr") == e["nr"] and d.get("dosis_g") == 18.5 and d.get("ziel_von_s") == 25, f"{st} {d}")
    st, d, _ = sim.anfrage("POST", f"/api/v1/rezepte/{rid}/loeschen")
    st2, r, _ = sim.get("/api/v1/rezepte")
    st3, l, _ = sim.get(f"/api/v1/logbuch?rezept={rid}")
    pruefe(f"{tag} Rezept löschen: aktiv null, Eintrag behält rezept_id",
           st == 200 and r.get("aktiv") is None and [x["nr"] for x in l["eintraege"]] == [e["nr"]], f"{st} {r} {l}")


def lauf(sim: Sim, tag: str, demo: bool) -> None:
    st, z, _ = sim.get("/api/v1/zustand")
    st_v, v, _ = sim.get("/api/v1/vertrag")
    pruefe(f"{tag} GET zustand 200", st == 200)
    pruefe(f"{tag} GET vertrag 200", st_v == 200 and v.get("art") == ("demo" if demo else "echt"), str(v.get("art")))
    ids = [w["id"] for w in v["werte"]]
    pruefe(f"{tag} zustand.werte enthält jeden Vertragswert", list(z["werte"]) == ids)
    pruefe(f"{tag} zustand Felder", all(k in z for k in ("ms", "stufe", "verbindung", "werte", "absichten", "laufend", "meldungen")))
    pruefe(f"{tag} absichten für jede Art", set(z["absichten"]) == {a["art"] for a in v["absichten"]})
    falsch = [w["id"] for w in v["werte"] if w["status"] in ("offen", "geplant", "hypothese") and z["werte"][w["id"]]["wert"] is not None]
    pruefe(f"{tag} offen/geplant/hypothese haben wert null", not falsch, ",".join(falsch))
    pruefe(f"{tag} Uhr der Maschine 55 min vor", z["werte"]["maschine.uhr_abweichung_s"]["wert"] == 3300,
           str(z["werte"]["maschine.uhr_abweichung_s"]))

    for bereich in ("30min", "1h", "48h"):
        st, d, _ = sim.get(f"/api/v1/verlauf?bereich={bereich}&werte=kessel.kaffee.ist,kessel.kaffee.heizt,kessel.dampf.heizt")
        reihe = d.get("reihen", {}).get("kessel.kaffee.ist") or []
        pruefe(f"{tag} verlauf {bereich}", st == 200 and len(reihe) > 0 and d.get("schritt_ms") in (1000, 60000))
        heizt = d.get("reihen", {}).get("kessel.kaffee.heizt") or []
        if demo:
            pruefe(f"{tag} verlauf {bereich}: heizt hat Daten", any(x is not None for x in heizt))
        else:
            # Kaffeekessel heizt hat seit 09.12. eine Quelle (VP 1016), Dampfkessel heizt noch nicht (offen)
            pruefe(f"{tag} verlauf {bereich}: Kaffee heizt hat Daten", any(x is not None for x in heizt))
            dampf = d.get("reihen", {}).get("kessel.dampf.heizt") or []
            pruefe(f"{tag} verlauf {bereich}: Dampf heizt ohne Quelle komplett null", all(x is None for x in dampf))
    for pfad, schluessel in (("/api/v1/bezuege?anzahl=50", "bezuege"), ("/api/v1/aufheizungen?anzahl=20", "aufheizungen"),
                             ("/api/v1/tage?anzahl=30", "tage"), ("/api/v1/energie", "lohnt_standby"),
                             ("/api/v1/plaene", "plaene"), ("/api/v1/system", "leitung"),
                             ("/api/v1/rohdaten", "vps"), ("/api/v1/journal?anzahl=200", "eintraege")):
        st, d, _ = sim.get(pfad)
        pruefe(f"{tag} GET {pfad.split('?')[0]}", st == 200 and schluessel in d, f"{st} {list(d)[:6] if isinstance(d, dict) else d}")
    st, d, _ = sim.get("/api/v1/bezuege?anzahl=50")
    # Auch im echten Vertrag: Bezug läuft = Seite 3 (belegt 09.12.2026), der Kodierer in sim.py legt sie so ab
    pruefe(f"{tag} bezuege: gefüllt", bool(d["bezuege"]), str(len(d["bezuege"])))
    st, d, _ = sim.get("/api/v1/tage?anzahl=30")
    pruefe(f"{tag} tage: 30 Tage", len(d["tage"]) >= 30 if demo else isinstance(d["tage"], list), str(len(d["tage"])))
    st, regeln, _ = sim.get("/api/v1/regeln")
    pruefe(f"{tag} GET regeln", st == 200 and "shot.ziel_von_s" in regeln)
    st, d, _ = sim.anfrage("PUT", "/api/v1/regeln", {"shot.ziel_von_s": 999})
    pruefe(f"{tag} PUT regeln ungültig → 400 mit felder", st == 400 and "felder" in d, f"{st} {d}")
    st, d, _ = sim.anfrage("PUT", "/api/v1/regeln", {"shot.ziel_von_s": 24})
    pruefe(f"{tag} PUT regeln gültig", st == 200 and d.get("shot.ziel_von_s") == 24, f"{st}")
    st, d, _ = sim.anfrage("PUT", "/api/v1/regeln", {"fern_ein.modus": "A"})
    pruefe(f"{tag} PUT regeln nur_lesen → 400", st == 400, f"{st}")
    st, p, _ = sim.get("/api/v1/plaene")
    st, d, _ = sim.anfrage("PUT", "/api/v1/plaene", {"plaene": p["plaene"]})
    pruefe(f"{tag} PUT plaene", st == 200 and "naechste" in d, f"{st}")
    st, d, _ = sim.anfrage("POST", "/api/v1/marke", {"text": "Rauchtest"})
    pruefe(f"{tag} POST marke", st in (200, 201), f"{st}")
    st, sich, _ = sim.get("/api/v1/admin/sicherung")
    pruefe(f"{tag} GET sicherung", st == 200 and "regeln" in sich and "plaene" in sich)
    st, d, _ = sim.anfrage("POST", "/api/v1/admin/sicherung", sich)
    pruefe(f"{tag} POST sicherung", st == 200, f"{st} {d}")
    st, d, _ = sim.anfrage("POST", "/api/v1/admin/ota", {})
    pruefe(f"{tag} OTA → 501 nicht im Simulator", st == 501 and d.get("fehler") == "nicht im Simulator", f"{st} {d}")
    st, d, _ = sim.anfrage("POST", "/api/v1/absicht", {"art": "eco", "wert": True})
    if demo:
        pruefe(f"{tag} absicht eco (Stufe 3) → 202 ausstehend", st == 202 and d.get("zustand") == "ausstehend", f"{st} {d}")
        st2, e, _ = sim.get(f"/api/v1/absicht/{d.get('id')}")
        pruefe(f"{tag} GET absicht/<id>", st2 == 200 and e.get("art") == "eco")
        # Bestätigung nur durch Beobachtung: nach dem Modell-Verzug (≤ 2 s) erledigt
        frist, zustand = time.time() + 5, None
        while time.time() < frist:
            zustand = sim.get(f"/api/v1/absicht/{d['id']}")[1].get("zustand")
            if zustand != "ausstehend":
                break
            time.sleep(0.3)
        pruefe(f"{tag} absicht eco wird erledigt", zustand == "erledigt", str(zustand))
        sim.anfrage("POST", "/api/v1/sim", {"aktion": "naechste_absicht_scheitert"})
        st, d, _ = sim.anfrage("POST", "/api/v1/absicht", {"art": "eco", "wert": False})
        pruefe(f"{tag} gescheiterte Absicht startet ausstehend", st == 202, f"{st}")
        st, d, _ = sim.anfrage("POST", "/api/v1/absicht", {"art": "ein"})
        pruefe(f"{tag} Ein aus dem Web scheitert nicht an Fern-Ein",
               st == 202 or (st == 409 and not str(d.get("fehler", "")).startswith("Fern-Ein")), f"{st} {d}")
    else:
        st, d, _ = sim.anfrage("POST", "/api/v1/absicht", {"art": "uhr_stellen"})
        pruefe(f"{tag} absicht uhr_stellen (Weg fehlt) → 409 mit Grund", st == 409 and d.get("fehler", "").startswith("Weg noch unbekannt"), f"{st} {d}")
    st, d, _ = sim.anfrage("POST", "/api/v1/absicht", {"art": "soll_kaffee", "wert": 300})
    pruefe(f"{tag} absicht ungültiger Wert → 4xx", 400 <= st < 500, f"{st}")
    st, d, _ = sim.anfrage("POST", "/api/v1/sim", {"aktion": "zeitraffer", "faktor": 5})
    pruefe(f"{tag} POST sim zeitraffer", st == 200)
    sim.anfrage("POST", "/api/v1/sim", {"aktion": "zeitraffer", "faktor": 1})
    st, d, _ = sim.anfrage("POST", "/api/v1/sim", {"aktion": "gibtsnicht"})
    pruefe(f"{tag} POST sim unbekannt → 400", st == 400)
    st, d, _ = sim.get("/api/v1/gibtsnicht")
    pruefe(f"{tag} unbekannter Pfad → 404 mit fehler", st == 404 and "fehler" in d)

    matter_pruefen(sim, tag, demo)
    automationen_pruefen(sim, tag, demo)
    rezepte_pruefen(sim, tag, demo)

    sse = sse_lesen(sim.port)
    pruefe(f"{tag} SSE text/event-stream", "text/event-stream" in sse["kopf"], sse["kopf"][:80])
    pruefe(f"{tag} SSE zustand ≥ 3 in 2,5 s", sse["arten"].get("zustand", 0) >= 3, str(sse["arten"]))
    for datei, typ in (("/", "text/html"), ("/app.js", "javascript"), ("/app.css", "text/css"), ("/seiten/maschine.js", "javascript"),
                      ("/seiten/system.js", "javascript"), ("/qr.js", "javascript"),
                      ("/ui.js", "javascript"), ("/diagramm.js", "javascript"),
                      ("/seiten/verlauf.js", "javascript"), ("/seiten/einstellungen.js", "javascript"),
                      ("/seiten/technik.js", "javascript"), ("/seiten/home.js", "javascript"),
                      ("/seiten/logbuch.js", "javascript"), ("/seiten/zeitplan.js", "javascript"),
                      ("/seiten/gruppe.js", "javascript"), ("/seiten/temperaturen.js", "javascript"),
                      ("/seiten/admin.js", "javascript"), ("/seiten/rezepte.js", "javascript")):
        st, inhalt, ct = sim.roh_get(datei)
        pruefe(f"{tag} statisch {datei}", st == 200 and typ in ct and len(inhalt) > 100, ct)
    link_pruefen(sim.link, v.get("stand", ""), tag)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=18058)
    ap.add_argument("--link-port", type=int, default=17658)
    a = ap.parse_args()
    ordner = Path(tempfile.mkdtemp(prefix="rocket_rauchtest_"))
    t0 = time.time()
    try:
        for tag, args, demo in (("echt", ["--stufe", "1a"], False), ("demo", ["--demo", "--stufe", "3"], True)):
            print(f"[{tag}]")
            sim = Sim(args, a.port, a.link_port, ordner, tag)
            try:
                lauf(sim, tag, demo)
            finally:
                sim.stoppen()
    finally:
        shutil.rmtree(ordner, ignore_errors=True)
    gruen = sum(1 for _, ok in ergebnisse if ok)
    print(f"\n{gruen}/{len(ergebnisse)} Prüfungen grün in {time.time() - t0:.1f} s")
    return 0 if gruen == len(ergebnisse) else 1


if __name__ == "__main__":
    sys.exit(main())
