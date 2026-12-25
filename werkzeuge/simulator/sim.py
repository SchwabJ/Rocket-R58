#!/usr/bin/env python3
"""Simulator für N (ESP32 der Rocket-R58-Steuerung): Maschinenmodell, N-Logik, HTTP, SSE, Display-Leitung.

    python3 werkzeuge/simulator/sim.py [--demo] [--stufe 1a] [--replay <log>] [--zeitraffer 1]
                                       [--vertrag <json>] [--port 8058] [--link-port 7658]

Nur Python-Standardbibliothek (3.9). Liest protokoll/erzeugt/*.json, nie die YAML-Dateien.
Siehe werkzeuge/simulator/LIESMICH.md.
"""
from __future__ import annotations

import sys

sys.dont_write_bytecode = True

import argparse
import signal
import threading
import time
from pathlib import Path

HIER = Path(__file__).resolve().parent
sys.path.insert(0, str(HIER))
sys.path.insert(1, str(HIER.parent))

import vertrag as vertrag_mod  # noqa: E402
from kern import N  # noqa: E402

WEB = HIER.parent.parent / "firmware" / "n" / "web"


def argumente(argv=None):
    p = argparse.ArgumentParser(description="Simulator für N (Rocket R58)")
    p.add_argument("--demo", action="store_true", help="Demo-Vertrag (protokoll_demo.json) zum Dekodieren")
    p.add_argument("--vertrag", help="eigener Vertrag (JSON) zum Dekodieren, z. B. für den Abnahmetest")
    p.add_argument("--stufe", default="1a", help="Systemstufe (1a, 1b, 2, 3, 4, 5)")
    p.add_argument("--replay", help="Mitschnitt abspielen statt Modell")
    p.add_argument("--zeitraffer", type=float, default=1.0, help="Modellzeit schneller (1…60)")
    p.add_argument("--port", type=int, default=8058)
    p.add_argument("--link-port", type=int, default=7658, help="Display-Leitung (TCP); 0 = aus")
    p.add_argument("--host", default="127.0.0.1")
    p.add_argument("--vorlauf", type=float, default=48.0, help="Stunden Vergangenheit, die beim Start gerechnet werden")
    p.add_argument("--an", action="store_true", help="nach dem Vorlauf ist die Maschine an, egal wie spät es ist (der nachgestellte Tag endet 20:30)")
    p.add_argument("--einstellungen", default=str(HIER / "daten" / "einstellungen.json"),
                   help="Datei für Regeln und Pläne")
    p.add_argument("--daten", default=None,
                   help="Datei für Bezüge, Aufheizungen, Tage und Verlauf über Neustarts (wie N); dann ohne Vorlauf")
    p.add_argument("--regel", nargs="?", const="standby", choices=["standby", "bereit", "einrichtung", "fehler"],
                   help="Regel-Schnittstelle der Ersatzplatine (/api/v1/regel) nachbilden, Start im gewählten Zustand")
    p.add_argument("--platine", choices=["original", "eigen", "nichts", "cn4"], default=None,
                   help="Trägerplatine: diese Software spricht auf der Originalplatine (leitung.platine, Einstellung platine.software); "
                        "cn4 = Trägerplatine an CN4, eigene Software, kein Display am ESP")
    p.add_argument("--lage", action="append", default=[], metavar="NAME[:WERT]",
                   help="Originalplatine mit eigener Software in einer Lage starten (LAGEN in platine_api.py), z. B. update_laeuft, "
                        "fehler:5, einrichtung:display; mehrfach möglich, schließt --platine cn4 ein. Umschalten im Betrieb: Seite /sim")
    p.add_argument("--web", default=str(WEB), help="Ordner der Web-Oberfläche")
    return p.parse_args(argv)


def bauen(a) -> N:
    if a.vertrag:
        v = vertrag_mod.laden(a.vertrag)
    else:
        v = vertrag_mod.laden(vertrag_mod.PFAD_DEMO if a.demo else vertrag_mod.PFAD_ECHT)
    # Kodierer: der echte Vertrag kodiert auch echt (Seite 1 = Standby, Seite 3 = Bezug …), sonst sähe man im echten Vertrag nie
    # einen Bezug und nie den Standby. Demo und fremde Verträge (Abnahmetest) bekommen weiter die fiktiven Belegungen.
    kv = v if not a.demo and not a.vertrag else vertrag_mod.laden(vertrag_mod.PFAD_DEMO)
    if a.stufe not in v.stufen:
        raise SystemExit(f"Stufe „{a.stufe}“ unbekannt, erlaubt: {', '.join(v.stufen)}")
    if not 1 <= a.zeitraffer <= 60:
        raise SystemExit("--zeitraffer muss 1…60 sein")
    replay = None
    if a.replay:
        from replay import Replay
        replay = Replay(a.replay, a.zeitraffer)
    n = N(v, kv, stufe=a.stufe, einstellungen=Path(a.einstellungen) if a.einstellungen else None,
          zeitraffer=a.zeitraffer, replay=replay, daten=Path(a.daten) if a.daten else None, regel=a.regel,
          platine=a.platine or ("cn4" if a.lage else None))
    for l in a.lage:
        name, _, wert = l.partition(":")
        status, o = n.api("POST", "/api/v1/sim", {}, {"aktion": "lage", "name": name, "wert": int(wert) if wert.isdigit() else wert or None})
        if status != 200:
            raise SystemExit(f"--lage {l}: {o['fehler']}")
    return n


def schleife(n: N, halt: threading.Event) -> None:
    letzt = time.monotonic()
    while not halt.is_set():
        time.sleep(0.1)
        jetzt = time.monotonic()
        n.tick(jetzt - letzt)
        letzt = jetzt
        with n.lock:
            if time.time() >= n.n_pause_bis and n.push_faellig():
                for q in list(n.abonnenten):
                    try:
                        q.put_nowait(("zustand", n.zustand_web_json, None))
                    except Exception:
                        pass


def main(argv=None) -> int:
    a = argumente(argv)
    n = bauen(a)
    t0 = time.time()
    if not a.replay and not a.daten:
        n.vorlauf(a.vorlauf)
        if a.an and n.modell:
            n.modell.ein(n.ms)
    else:
        n.vorlauf(0)
    n._zustand_bauen()
    from server import starten
    srv = starten(n, Path(a.web), a.port, a.host)
    halt = threading.Event()
    threading.Thread(target=srv.serve_forever, daemon=True, name="http").start()
    link = None
    if a.link_port:
        from displayleitung import DisplayLeitung
        link = DisplayLeitung(n, a.host, a.link_port)
        link.starten()
    art = "Demo" if n.v.art == "demo" and not a.vertrag else (f"aus {a.vertrag}" if a.vertrag else "echt")
    print(f"N-Simulator läuft: http://{a.host}:{a.port}/  (Daten {art}, "
          f"Display-Leitung {a.link_port or 'aus'}, Start {time.time() - t0:.1f} s)", flush=True)

    def stopp(*_):
        halt.set()
    signal.signal(signal.SIGTERM, stopp)
    signal.signal(signal.SIGINT, stopp)
    try:
        schleife(n, halt)
    finally:
        srv.shutdown()
        srv.server_close()
        if link:
            link.stoppen()
    return 0


if __name__ == "__main__":
    sys.exit(main())
