#!/usr/bin/env python3
"""Baut die Demo der Web-App nach docs/demo/app/: die unveränderten Dateien aus firmware/n/web, davor das Modell demo.js
und die Ausgangsdaten als JSON. Läuft ohne Server, z. B. auf GitHub Pages. Nur Standardbibliothek.

    python3 werkzeuge/demo/app_bauen.py                  bauen
    python3 werkzeuge/demo/app_bauen.py --pruefen        Exit 1, wenn docs/demo/app nicht zum Quellstand passt
    python3 werkzeuge/demo/app_bauen.py --aufzeichnen    Ausgangsdaten (app_daten.json) neu aus dem Simulator holen, dann bauen
"""
from __future__ import annotations

import argparse
import importlib.util
import json
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

sys.dont_write_bytecode = True

HIER = Path(__file__).resolve().parent
REPO = HIER.parent.parent
WEB = REPO / "firmware/n/web"
ZIEL = REPO / "docs/demo/app"
DATEN = HIER / "app_daten.json"
MODELL = HIER / "demo.js"
SIM = REPO / "werkzeuge/simulator"

# Die Fassungen in der Demo sind die des Quellstands: Hauptplatine und ESP
_OR = int(re.search(r"#define OR_FW_VERSION 0x(\w+)", (REPO / "firmware/original/kern/or_kern.h").read_text(encoding="utf-8"))[1], 16)
VERSION = f"{_OR >> 8}.{_OR & 255}"
ESP = re.search(r'PROJECT_VER "([^"]+)"', (REPO / "firmware/n/CMakeLists.txt").read_text(encoding="utf-8"))[1]
TEXTE = {".js", ".html", ".css", ".json", ".svg"}
EINSATZ = '<meta charset="utf-8">\n'
SKRIPT = '<script src="demo.js"></script>\n'


# ------------------------------------------------------------------ Bauen
def bereiniger():
    """Dieselben Ersetzungen wie beim Export ins öffentliche Repo (dort sind die Quellen schon bereinigt, die Datei fehlt)."""
    pfad = REPO / "werkzeuge/oeffentlich/export.py"
    if not pfad.is_file():
        return lambda t: t
    spec = importlib.util.spec_from_file_location("export_oeffentlich", pfad)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod.ersetzen


def soll_dateien() -> dict[str, bytes]:
    ersetzen = bereiniger()
    aus: dict[str, bytes] = {}
    for p in sorted(WEB.rglob("*")):
        if not p.is_file() or p.name.startswith("."):
            continue
        name = p.relative_to(WEB).as_posix()
        roh = p.read_bytes()
        if p.suffix in TEXTE:
            roh = ersetzen(roh.decode("utf-8")).encode("utf-8")
        aus[name] = roh
    index = aus["index.html"].decode("utf-8")
    if index.count(EINSATZ) != 1:
        sys.exit("index.html: Einsatzstelle für demo.js nicht gefunden")
    aus["index.html"] = index.replace(EINSATZ, EINSATZ + SKRIPT).encode("utf-8")
    aus["demo.js"] = MODELL.read_bytes()
    aus["demo-daten.json"] = DATEN.read_bytes()
    return aus


def vorhanden() -> set[str]:
    return {p.relative_to(ZIEL).as_posix() for p in ZIEL.rglob("*") if p.is_file() and p.name != ".DS_Store"} if ZIEL.is_dir() else set()


def bauen() -> None:
    soll = soll_dateien()
    for name in vorhanden() - set(soll):
        (ZIEL / name).unlink()
    for name, inhalt in soll.items():
        (ZIEL / name).parent.mkdir(parents=True, exist_ok=True)
        (ZIEL / name).write_bytes(inhalt)
    print(f"{ZIEL.relative_to(REPO)}: {len(soll)} Dateien, {sum(map(len, soll.values())) / 1024:.0f} KB")


def pruefen() -> int:
    soll, ist = soll_dateien(), vorhanden()
    funde = [f"fehlt: {n}" for n in sorted(set(soll) - ist)]
    funde += [f"zu viel: {n}" for n in sorted(ist - set(soll))]
    funde += [f"veraltet: {n}" for n in sorted(set(soll) & ist) if (ZIEL / n).read_bytes() != soll[n]]
    for f in funde:
        print(f)
    print("docs/demo/app passt NICHT zum Quellstand: python3 werkzeuge/demo/app_bauen.py" if funde else "docs/demo/app ist aktuell")
    return 1 if funde else 0


# ------------------------------------------------------------------ Aufzeichnen
class Sim:
    def __init__(self, port: int):
        self.basis = f"http://127.0.0.1:{port}/api/v1/"

    def ruf(self, pfad: str, koerper=None, methode: str | None = None):
        daten = None if koerper is None else json.dumps(koerper).encode("utf-8")
        a = urllib.request.Request(self.basis + pfad, data=daten, method=methode or ("POST" if daten else "GET"),
                                   headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(a, timeout=10) as r:
            return json.loads(r.read().decode("utf-8"))


def freier_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


REZEPTE = [
    {"kurzname": "Haus-Espresso", "bohne": "Brasilien Santos", "roester": "Rösterei am Markt", "getraenk": "Espresso",
     "dosis_g": 18.0, "ausbeute_g": 36.0, "ziel_von_s": 25, "ziel_bis_s": 30, "kaffee_soll": 93, "dampf_soll": 124, "mahlgrad": "12"},
    {"kurzname": "Äthiopien hell", "bohne": "Yirgacheffe", "roester": "Kleine Trommel", "getraenk": "Lungo",
     "dosis_g": 18.0, "ausbeute_g": 45.0, "ziel_von_s": 28, "ziel_bis_s": 34, "kaffee_soll": 95, "mahlgrad": "10,5"},
    {"kurzname": "Koffeinfrei", "bohne": "Kolumbien Decaf", "getraenk": "Cappuccino",
     "dosis_g": 17.0, "ausbeute_g": 34.0, "ziel_von_s": 24, "ziel_bis_s": 29, "kaffee_soll": 92},
]
REGELN = {"shot.ziel_von_s": 25, "shot.ziel_bis_s": 30, "shot.warn_ab_s": 35, "shot.dosis_doppelt_g": 18, "shot.ausbeute_g": 36, "shot.ende_art": "zuerst", "shot.ende_s": 40,
          "energie.preis_ct_kwh": 35,
          "bereitschaft.n_min": 10, "wartung.rueckspuelen_bezuege": 50, "wartung.filter_monate": 6, "wartung.entkalken_monate": 12}
PLAENE = [{"id": "p1", "name": "Werktag", "tage": [1, 2, 3, 4, 5], "art": "bereit_um", "zeit": "06:45", "aus": "09:00", "modus": "bereit", "aktiv": True},
          {"id": "p2", "name": "Wochenende", "tage": [6, 7], "art": "ein_um", "zeit": "08:30", "aus": "12:00", "modus": "bereit", "aktiv": True}]
NOTIZEN = [
    {"dosis_g": 18.0, "ausbeute_g": 37.0, "mahlgrad": "12", "bewertung": 5, "notiz": "Schokoladig, dichte Crema"},
    {"dosis_g": 18.0, "ausbeute_g": 36.0, "mahlgrad": "12", "bewertung": 4},
    {"dosis_g": 18.0, "ausbeute_g": 35.0, "mahlgrad": "12,5", "bewertung": 3, "notiz": "Etwas sauer, feiner mahlen"},
]


def fuellen(s: Sim) -> None:
    """Die Maschine so bedienen, dass Rezepte, Logbuch und Mühle nicht leer sind. Alles erfunden."""
    s.ruf("regeln", REGELN, "PUT")
    s.ruf("plaene", {"plaene": PLAENE}, "PUT")
    ids = [s.ruf("rezepte", r)["id"] for r in REZEPTE]
    s.ruf("rezepte/aktiv", {"id": ids[0]}, "PUT")
    for eintrag, notiz in zip(s.ruf("logbuch?anzahl=20")["eintraege"], NOTIZEN):
        s.ruf(f"logbuch/{eintrag['nr']}", {**notiz, "rezept_id": ids[0]}, "PUT")
    s.ruf("muehle", {"aktion": "einrichten", "typ": "shelly", "adresse": "192.0.2.10"})  # Beispieladresse (RFC 5737)
    s.ruf("sim", {"aktion": "lage", "name": "bereit"})


def saeubern(d: dict) -> None:
    """Keine Netzangaben, keine Kopplungscodes, nichts, was nach Simulator aussieht."""
    d["vertrag"]["art"] = "echt"                   # „demo“ setzte auf jede Seite das Band „Demo-Werte“
    d["system"].update(simulator=False)
    d["system"]["n"].update(fw=ESP, heap_frei=148000, heap_min=121000, wlan={"ssid": "Demo-WLAN", "rssi": -56, "ip": ""})
    z = d["zustand"]
    z["meldungen"] = []
    z["verbindung"]["quelle"] = "leitung"
    # Die Bezüge des Vorlaufs sind älter als das Zielfenster: nachträglich daran messen
    for b in d["bezuege"]["bezuege"]:
        if b["klasse"] == "bezug":
            t = b["dauer_s"]
            b["bewertung"] = "kurz" if t < 25 else "ziel" if t <= 30 else "lang" if t < 35 else "warnung"
    # Der Vorlauf kennt keine Waage: zu jedem Bezug mit Ausbeute ein passendes Gewicht, die Kurve rechnet demo.js
    for e in d["logbuch"]["eintraege"]:
        if e["ausbeute_g"]:
            g, dosis = e["ausbeute_g"], e["dosis_g"]
            e["waage"] = {"gewicht_g": g, "ziel_g": 36, "dosis_g": dosis, "verhaeltnis": round(g / dosis, 2), "ende_art": "zuerst", "beendet": "gewicht", "hinweis": None,
                          "gewicht_zaehlt_nicht": None, "fluss_gs": round((g - 1.8) / (e["dauer_s"] - 7.5), 1), "bezug_s": e["dauer_s"], "tropfen_s": 6, "kurve": True}
    d["platine/diagnose"]["takt"].update(abweichung_promille=0, vorschlag=0)
    d["regel/diagnose"]["warnungen"] = []        # stammt aus Messungen, die nur der Simulator hat
    d["regel/bezug_plus"] = {"bezuege": []}        # Strommessung gibt es auf der Originalplatine nicht
    d["matter"].update(simulator=False, controller=[], gekoppelt=False, controller_anzahl=0)
    d["matter"]["kopplung"] = {"manuell": "00000000000", "manuell_lesbar": "0000-000-0000", "qr": "DEMO-KEIN-KOPPLUNGSCODE", "diskriminator": 0, "passcode": 0,
                               "entdeckung": ["ble"], "demo": True}
    d["platine/mini"].update(version=6)            # der Simulator zeigt eine ältere Fassung
    d["mqtt"].update(kennung="demo00", basis="rocket_demo")
    d["muehle"].update(adresse="muehle.local", gefunden=[])
    d["journal"]["eintraege"] = [e for e in d["journal"]["eintraege"] if e["art"] != "sim" and "Vorlauf" not in e["text"] and "Simulator" not in e["text"]]
    d["wlan/netze"] = {"netze": [{"ssid": "Demo-WLAN", "rssi": -56, "offen": False}, {"ssid": "Nachbar", "rssi": -77, "offen": False}]}
    for r in (z["regel"], d["regel"]):
        r["stm32"]["firmware"] = VERSION
    sw = d["platine/software"]
    sw["laeuft"]["version"] = sw["mitgeliefert"]["version"] = VERSION
    sw["mitgeliefert"].update(crc=sw["laeuft"]["crc"], neuer=False)
    for s in d["platine/einrichtung"]["schritte"]:
        if s["id"] == "verbindung":
            s["text"] = f"Eigene Software {VERSION} meldet sich"
        if s.get("geprueft"):
            s["geprueft"] = {k: "geprueft" for k in s["geprueft"]}


def aufzeichnen() -> None:
    port = freier_port()
    with tempfile.TemporaryDirectory(prefix="r58-demo-") as tmp:
        p = subprocess.Popen([sys.executable, "-B", str(SIM / "sim.py"), "--demo", "--stufe", "3", "--platine", "eigen", "--port", str(port),
                              "--link-port", "0", "--einstellungen", str(Path(tmp) / "einstellungen.json")], stdout=subprocess.DEVNULL)
        try:
            s = Sim(port)
            for _ in range(120):
                time.sleep(0.25)
                try:
                    s.ruf("zustand")
                    break
                except OSError:
                    if p.poll() is not None:
                        sys.exit("Simulator ist nicht gestartet")
            fuellen(s)
            d = {}
            for pfad in ("vertrag", "system", "regeln", "rezepte", "plaene", "wartung", "matter", "mqtt", "muehle", "energie",
                         "regel", "regel/roh", "regel/diagnose", "regel/ereignisse", "regel/einstellungen", "regel/bezug_plus",
                         "platine/software", "platine/cnp", "platine/diagnose", "platine/fehler", "platine/einrichtung", "platine/lernen", "platine/mini"):
                d[pfad] = s.ruf(pfad)
            d["logbuch"] = s.ruf("logbuch?anzahl=200")
            d["bezuege"] = s.ruf("bezuege?anzahl=200")
            d["aufheizungen"] = s.ruf("aufheizungen?anzahl=10")
            d["tage"] = s.ruf("tage?anzahl=14")
            d["journal"] = s.ruf("journal?anzahl=60")
            ids = "kessel.kaffee.ist,kessel.dampf.ist,kessel.kaffee.soll,kessel.dampf.soll,kessel.kaffee.heizt,kessel.kaffee.am_soll,kessel.dampf.am_soll"
            for b in ("1h", "48h"):
                d[f"verlauf/{b}"] = s.ruf(f"verlauf?bereich={b}&werte={ids}")
            time.sleep(1)
            d["zustand"] = s.ruf("zustand")
            # Kurztexte, wie die Hauptplatine sie im Zustand meldet, für die Störungen der Demo
            d["demo/fehlertexte"] = {}
            for nr in (1, 4, 12):
                s.ruf("sim", {"aktion": "lage", "name": "fehler", "wert": nr})
                time.sleep(0.6)
                d["demo/fehlertexte"][nr] = next(f["text"] for f in s.ruf("regel")["fehler"] if f["nr"] == nr)
                s.ruf("sim", {"aktion": "lage", "name": "fehler_aus"})
                time.sleep(0.4)
        finally:
            p.terminate()
            p.wait(timeout=10)
    saeubern(d)
    DATEN.write_text(bereiniger()(json.dumps(d, ensure_ascii=False, separators=(",", ":"))) + "\n", encoding="utf-8")
    print(f"{DATEN.relative_to(REPO)}: {DATEN.stat().st_size / 1024:.0f} KB")


def main() -> int:
    p = argparse.ArgumentParser(description="Demo der Web-App bauen")
    g = p.add_mutually_exclusive_group()
    g.add_argument("--pruefen", action="store_true", help="nur vergleichen, nichts schreiben")
    g.add_argument("--aufzeichnen", action="store_true", help="Ausgangsdaten neu aus dem Simulator holen")
    a = p.parse_args()
    if a.pruefen:
        return pruefen()
    if a.aufzeichnen:
        aufzeichnen()
    bauen()
    return 0


if __name__ == "__main__":
    sys.exit(main())
