"""Display-Leitung N ↔ D (docs/schnittstellen.md §5) als TCP-Server.

Rahmen: COBS(nutzdaten || crc32_le) || 0x00, Referenz werkzeuge/displaylink.py.
Auf dem echten Gerät läuft dasselbe über UART 921600 8N1.
"""
from __future__ import annotations

import json
import queue
import socket
import threading
import time
from urllib.parse import parse_qs, urlparse

import displaylink  # werkzeuge/displaylink.py

# Regeln, die Display D selbst schreiben darf (Nachricht „regeln“): nur sein Aussehen, das der Betreiber am Display auf
# der Seite Info wählt. Alles andere stellt man in der App ein.
D_REGELN = {"anzeige.aussehen"}


class DisplayLeitung:
    def __init__(self, kern, host: str, port: int):
        self.kern = kern
        self.host, self.port = host, port
        self.sock: socket.socket | None = None
        self.halt = threading.Event()

    def starten(self) -> None:
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind((self.host, self.port))
        s.listen(2)
        s.settimeout(0.5)
        self.sock = s
        threading.Thread(target=self._annehmen, daemon=True, name="display-annahme").start()

    def stoppen(self) -> None:
        self.halt.set()
        if self.sock:
            try:
                self.sock.close()
            except OSError:
                pass

    def _annehmen(self) -> None:
        while not self.halt.is_set():
            try:
                c, _ = self.sock.accept()
            except socket.timeout:
                continue
            except OSError:
                return
            threading.Thread(target=Verbindung(self.kern, c, self.halt).laufen, daemon=True, name="display").start()


class Verbindung:
    def __init__(self, kern, c: socket.socket, halt: threading.Event):
        self.kern = kern
        self.c = c
        self.halt = halt
        self.ende = threading.Event()
        self.empf = displaylink.Empfaenger()
        self.hallo_ok = False
        self.q: queue.Queue = queue.Queue(maxsize=200)
        self.schreib_lock = threading.Lock()

    def senden(self, obj: dict) -> None:
        try:
            r = displaylink.rahmen_bauen(obj)
        except ValueError:
            if obj.get("typ") == "antwort":
                r = displaylink.rahmen_bauen({"typ": "antwort", "id": obj.get("id"), "status": 413,
                                              "daten": {"fehler": "Antwort größer als 16384 Byte", "code": "zu_gross"}})
            else:
                return
        with self.schreib_lock:
            self.c.sendall(r)

    def laufen(self) -> None:
        k = self.kern
        self.c.settimeout(0.05)
        threading.Thread(target=self._sender, daemon=True, name="display-sender").start()
        try:
            while not self.halt.is_set() and not self.ende.is_set():
                try:
                    daten = self.c.recv(4096)
                except socket.timeout:
                    continue
                if not daten:
                    break
                for obj in self.empf.futtern(daten):
                    self._nachricht(obj)
                with k.lock:
                    k.display["verworfen"] = self.empf.verworfen
        except OSError:
            pass
        finally:
            self.ende.set()
            if self.hallo_ok:
                k.abbestellen(self.q)
            with k.lock:
                if k.display["verbunden"]:
                    k.display["verbunden"] = False
                    k._journal("display", "Display-Leitung getrennt")
            try:
                self.c.close()
            except OSError:
                pass

    def _nachricht(self, o: dict) -> None:
        k = self.kern
        typ = o.get("typ")
        if time.time() < k.n_pause_bis:
            return  # N antwortet nicht
        if typ == "hallo":
            with k.lock:
                antwort = {"typ": "hallo", "link": k.v.link_version, "vertrag": k.v.stand, "fw": "sim-0.1",
                           "rolle": "n", "stufe": k.stufe}
                passt = o.get("link") == k.v.link_version
                k.display.update({"fw": o.get("fw"), "link": o.get("link"), "letzt_lebt": time.time()})
                if passt and not k.display["verbunden"]:
                    k.display["verbunden"] = True
                    k.display["seit_ms"] = k.ms
                    k._journal("display", f"Display verbunden (fw {o.get('fw')}, Link {o.get('link')})")
                elif not passt:
                    k._journal("display", f"Display meldet Link {o.get('link')}, N spricht {k.v.link_version}")
            self.senden(antwort)
            if passt and not self.hallo_ok:
                self.hallo_ok = True
                k.abonnieren(self.q)
        elif not self.hallo_ok:
            return
        elif typ == "lebt":
            with k.lock:
                k.display["letzt_lebt"] = time.time()
                if not k.display["verbunden"]:
                    k.display["verbunden"] = True
                    k.display["seit_ms"] = k.ms
                    k._journal("display", "Display wieder da")
        elif typ == "anfrage":
            pfad = str(o.get("pfad") or "")
            u = urlparse(pfad)
            if not u.path.startswith("/api/v1/"):
                self.senden({"typ": "antwort", "id": o.get("id"), "status": 400,
                             "daten": {"fehler": "nur /api/v1/…-Pfade", "code": "pfad"}})
                return
            q = {a: b[0] for a, b in parse_qs(u.query).items()}
            status, daten = k.api("GET", u.path, q, None, "lokal")
            with k.lock:
                daten = json.loads(json.dumps(daten, ensure_ascii=False))
            self.senden({"typ": "antwort", "id": o.get("id"), "status": status, "daten": daten})
        elif typ == "absicht":
            status, daten = k.api("POST", "/api/v1/absicht", {}, {"art": o.get("art"), "wert": o.get("wert")}, "lokal")
            self.senden({"typ": "antwort", "id": o.get("id"), "status": status, "daten": daten})
        elif typ == "regeln":
            regeln = o.get("regeln")
            if not isinstance(regeln, dict) or not regeln:
                self.senden({"typ": "antwort", "id": o.get("id"), "status": 400,
                             "daten": {"fehler": "regeln als Objekt erwartet", "code": "ungueltig"}})
                return
            fremd = sorted(set(regeln) - D_REGELN)
            if fremd:
                self.senden({"typ": "antwort", "id": o.get("id"), "status": 403,
                             "daten": {"fehler": "am Display nicht einstellbar: " + ", ".join(fremd),
                                       "code": "nicht_erlaubt"}})
                return
            status, daten = k.api("PUT", "/api/v1/regeln", {}, regeln, "lokal")
            with k.lock:
                daten = json.loads(json.dumps(daten, ensure_ascii=False))
            self.senden({"typ": "antwort", "id": o.get("id"), "status": status, "daten": daten})
        elif typ == "beruehrung":
            with k.lock:
                k.display["beruehrung_ms"] = k.ms
                k.display["letzt_lebt"] = time.time()

    def _sender(self) -> None:
        k = self.kern
        naechst = 0.0
        try:
            while not self.halt.is_set() and not self.ende.is_set():
                jetzt = time.time()
                if self.hallo_ok and jetzt >= naechst and jetzt >= k.n_pause_bis:
                    with k.lock:
                        z = json.loads(json.dumps(k.zustand_lokal, ensure_ascii=False))
                    self.senden({"typ": "zustand", "daten": z})
                    naechst = jetzt + 0.25
                try:
                    art, _, daten = self.q.get(timeout=0.05)
                except queue.Empty:
                    continue
                if art == "zustand" or time.time() < k.n_pause_bis:
                    continue
                if daten is not None:
                    self.senden({"typ": "ereignis", "art": art, "daten": daten})
        except OSError:
            self.ende.set()
