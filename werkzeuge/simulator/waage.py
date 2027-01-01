"""Nachgemachte Funkwaage: WebSocket /snapshot in Fassung 1 oder im Format der HDS, dazu die Antworten von GET/POST /api/v1/waage
und /api/v1/waage/dosis (zweite Waage).

    python3 werkzeuge/simulator/waage.py --port 8123                      Waage zum Verbinden, nur auf diesem Rechner
    python3 werkzeuge/simulator/waage.py --port 8123 --adresse 0.0.0.0    auch für den ESP im selben Netz
    python3 werkzeuge/simulator/waage.py --port 8123 --stoerung neustart  mit einer Störung, siehe STOERUNGEN

Auf „an“ (der ESP schickt es beim Hebel) stellt sie sich nach --verzug s einen Bezug vor: --fluss g/s bis --menge g. Nur
Standardbibliothek. Der Host-Test firmware/n/test/waage_ws_test.c verbindet den Code des ESP damit."""
import argparse
import base64
import hashlib
import json
import math
import os
import random
import re
import socket
import struct
import sys
import threading
import time

STOERUNGEN = {
    "keine": "läuft ohne Fehler",
    "langsam": "jedes Byte einzeln",
    "geteilt": "jede Nachricht in drei Rahmen, dazwischen ping",
    "riesig": "zwischen den Werten Nachrichten mit 60 KB",
    "unsinn": "zwischen den Werten NaN, Riesenzahlen, halbes JSON, Binärdaten",
    "zufall": "nach dem Handschlag nur Zufallsbytes",
    "rahmen": "ein Rahmen, der 2^40 Bytes ankündigt",
    "maskiert": "Rahmen mit Maske, das darf ein Server nicht",
    "stumm": "nimmt die Verbindung an und antwortet nie",
    "stumm_spaeter": "nach 2 s kommt nichts mehr, auch kein pong",
    "webseite": "antwortet wie ein gewöhnlicher Webserver",
    "kopf": "Antwort auf den Handschlag ohne Ende",
    "flut": "Tausende Werte je Sekunde",
    "abbruch": "trennt nach 2 s",
    "schluss": "verabschiedet sich nach 2 s ordentlich",
    "luecke": "nach 3 s Bezug 2,5 s lang kein Wert, die Verbindung bleibt",
    "neustart": "nach 3 s Bezug aus und wieder an: Nullwert weg, zählt von vorn",
    "aus": "ist aus, bis „an“ kommt",
}


# GET /stand, nur was die Rocket daraus liest (waage_wlan.ino › standGet). --stand stellt die Fehlerfälle
STAENDE = ("normal", "ohne", "404", "haengt", "riesig", "offen")


class Waage:
    """Eine Waage, viele Verbindungen. Gewicht in g, Zeit aus der eigenen Uhr"""

    def __init__(self, art="1", stoerung="keine", fluss=2.0, menge=60.0, verzug=3.0, tasse=212.4, takt=None, stand="normal", akku=(3, False)):
        self.stand_art, self.akku, self.name = stand, akku, "Nachgemacht"
        self.art, self.stoerung, self.fluss, self.menge, self.verzug = art, stoerung, fluss, menge, verzug
        self.takt = takt or (0.25 if art == "1" else 0.5)
        self.ab = time.monotonic()
        self.start, self.nr, self.null = random.getrandbits(31) + 1, 0, 0.0
        self.tasse, self.bezug_ab, self.an, self.gestoert = tasse, None, stoerung != "aus", False
        self.befehle = []
        self.sperre = threading.Lock()

    def ms(self):
        return int((time.monotonic() - self.ab) * 1000)

    def last(self):
        """Was wirklich auf der Waage steht"""
        t = 0 if self.bezug_ab is None else time.monotonic() - self.bezug_ab - self.verzug
        return self.tasse + min(max(t, 0) * self.fluss, self.menge)

    def bezug_s(self):
        return 0 if self.bezug_ab is None else time.monotonic() - self.bezug_ab

    def neustart(self):
        self.ab, self.start, self.nr, self.null = time.monotonic(), random.getrandbits(31) + 1, 0, self.last()

    def wert(self):
        with self.sperre:
            self.nr += 1
            if self.art == "hds":
                return {"grams": round(self.last() - self.null, 2), "ms": self.ms()}
            if not self.an:
                return {"grams": None, "ms": self.ms(), "nr": self.nr, "ok": False, "grund": "aus"}
            return {"grams": round(self.last() - self.null, 1), "ms": self.ms(), "nr": self.nr, "ok": True}

    def befehl(self, t):
        with self.sperre:
            self.befehle.append(t)
            print("befehl", t, flush=True)
            if t in ("an", "soft_sleep off"):
                war_an, self.an = self.an, True
                self.bezug_ab = time.monotonic()
                if not war_an:
                    self.null = self.last()
                return {"type": "ok", "cmd": "an", "neustart": not war_an, "rest_s": 165} if self.art == "1" else None
            if t in ("aus", "soft_sleep on"):
                self.an = False
            elif t == "tare":
                self.null = self.last()
            elif t.startswith("rate "):
                self.takt = 0.1
            elif t == "info" and self.art == "1":
                return {"type": "info", "cmd": "info", "v": 1, "fassung": "1.5", "modell": "Nachgemacht", "start": self.start,
                        "rssi": -61, "ms": self.ms(), "an": self.an}
            elif self.art == "1":
                return {"type": "error", "cmd": "?", "grund": "unbekannt"}
            return {"type": "ok", "cmd": t} if self.art == "1" else None


def rahmen(d, op=1, ende=True, maske=False):
    n = len(d)
    k = bytes([op | (0x80 if ende else 0)])
    m = 0x80 if maske else 0
    k += bytes([m | n]) if n < 126 else bytes([m | 126]) + struct.pack(">H", n) if n < 65536 else bytes([m | 127]) + struct.pack(">Q", n)
    return k + (b"\1\2\3\4" + bytes(b ^ (1 + i % 4) for i, b in enumerate(d)) if maske else d)


class Verbindung(threading.Thread):
    UNSINN = [b'{"grams":NaN,"ms":1,"nr":2}', b'{"grams":1e999,"ms":1,"nr":2}', b'{"grams":99999999,"ms":5,"nr":4294967296}', b'{"grams":', b"[]", b"",
              b'{"grams":"38","ms":7}', b'{"a":' + b"[" * 200, b'{"grams":3,"ms":-4,"nr":-1}', b'{"type":"ok"}', b'{"type":"info","start":-1}', b"\xff\xfe{}", b'{"grams":1,"nr":3}']

    def __init__(self, s, waage):
        super().__init__(daemon=True)
        self.s, self.w = s, waage
        self.schloss = threading.Lock()

    def raus(self, d):
        with self.schloss:
            if self.w.stoerung == "langsam":
                for i in range(len(d)):
                    self.s.sendall(d[i:i + 1])
                    time.sleep(0.0005)
            else:
                self.s.sendall(d)

    def nachricht(self, o):
        d = json.dumps(o, separators=(",", ":")).encode()
        if self.w.stoerung == "geteilt":
            self.raus(rahmen(d[:5], 1, False) + rahmen(b"hallo", 9) + rahmen(d[5:9], 0, False) + rahmen(d[9:], 0, True))
        else:
            self.raus(rahmen(d, maske=self.w.stoerung == "maskiert"))

    def lesen(self, n):
        d = b""
        while len(d) < n:
            t = self.s.recv(n - len(d))
            if not t:
                raise OSError("zu")
            d += t
        return d

    def hoeren(self):
        try:
            while True:
                a, b = self.lesen(2)
                if not b & 0x80:
                    raise OSError("ohne Maske")
                m = self.lesen(4)
                d = bytes(x ^ m[i % 4] for i, x in enumerate(self.lesen(b & 0x7f)))
                if a & 15 == 9:
                    if self.w.stoerung != "stumm_spaeter":
                        self.raus(rahmen(d, 10))
                elif a & 15 == 1:
                    o = self.w.befehl(d.decode("ascii", "replace"))
                    if o:
                        self.nachricht(o)
        except OSError:
            pass

    def name_annehmen(self, n):
        """namePost in waage_wlan.ino: 1 bis 24 Byte. Die echte Waage startet danach neu"""
        t = b""
        while len(t) < n:
            t += self.s.recv(n - len(t)) or b"\0" * (n - len(t))
        gut = 1 <= n <= 24 and min(t) >= 32
        if gut:
            self.w.name = t.decode()
        k = b"ok" if gut else b"1 bis 24 Zeichen"
        self.raus(f"HTTP/1.1 {'200 OK' if gut else '400 Bad Request'}\r\nContent-Length: {len(k)}\r\n\r\n".encode() + k)

    def stand_antworten(self):
        """Wie die Waage: „Connection: close“ steht da, die Verbindung bleibt trotzdem offen, das Ende sagt Content-Length"""
        art = self.w.stand_art
        if art == "haengt":
            time.sleep(60)
            return
        d = {"name": self.w.name, "fassung": "1.20"}
        if art != "ohne":
            d["akku"] = {"zeichen": "7F", "balken": self.w.akku[0], "laedt": self.w.akku[1]}
        d["netze"] = ["n" * 8000] if art == "riesig" else []
        k = json.dumps(d, separators=(",", ":"), ensure_ascii=False).encode()
        status = "404 Not Found" if art == "404" else "200 OK"
        laenge = "" if art == "offen" else f"Content-Length: {len(k)}\r\n"
        self.raus(f"HTTP/1.1 {status}\r\nContent-Type: application/json\r\nConnection: close\r\n{laenge}\r\n".encode() + k)
        if art != "offen":
            time.sleep(10)

    def run(self):
        try:
            self.ablauf()
        except OSError:
            pass
        finally:
            self.s.close()

    def ablauf(self):
        w, st = self.w, self.w.stoerung
        kopf = b""
        while not kopf.endswith(b"\r\n\r\n"):
            t = self.s.recv(1)
            if not t or len(kopf) > 4096:
                return
            kopf += t
        if kopf.startswith(b"GET /stand "):
            self.stand_antworten()
            return
        if kopf.startswith(b"POST /name "):
            self.name_annehmen(int(re.search(rb"content-length: *(\d+)", kopf, re.I)[1]))
            return
        if st == "stumm":
            time.sleep(60)
            return
        if st == "webseite":
            self.raus(b"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 5\r\n\r\nHallo")
            return
        if st == "kopf":
            while True:
                self.raus(b"HTTP/1.1 101 Switching Protocols\r\n" + b"X-Lang: y\r\n" * 50)
        k = re.search(rb"sec-websocket-key: *(\S+)", kopf, re.I)
        if not k or len(base64.b64decode(k[1])) != 16 or not kopf.startswith(b"GET /snapshot HTTP/1.1\r\n"):
            self.raus(b"HTTP/1.1 400 Bad Request\r\n\r\n")
            return
        accept = base64.b64encode(hashlib.sha1(k[1] + b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest())
        self.raus(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + accept + b"\r\n\r\n")
        threading.Thread(target=self.hoeren, daemon=True).start()
        ab, i = time.monotonic(), 0
        while True:
            seit, i = time.monotonic() - ab, i + 1
            if st == "zufall":
                self.raus(os.urandom(200))
            if st == "rahmen" and i == 4:
                self.raus(b"\x81\x7f" + struct.pack(">Q", 1 << 40))
            if st == "abbruch" and seit > 2:
                return
            if st == "schluss" and seit > 2:
                self.raus(rahmen(b"\x03\xe8", 8))
                time.sleep(1)
                return
            if st == "stumm_spaeter" and seit > 2:
                time.sleep(60)
                return
            if st in ("neustart", "luecke") and w.bezug_s() > 3 + w.verzug and not w.gestoert:
                w.gestoert = True
                time.sleep(2.5)
                if st == "neustart":
                    w.neustart()
            if st == "riesig" and i % 3 == 0:
                self.raus(rahmen(b'{"x":"' + b"a" * 60000 + b'"}'))
            if st == "unsinn":
                self.raus(rahmen(self.UNSINN[i % len(self.UNSINN)], 1 if i % 5 else 2))
            self.nachricht(w.wert())
            time.sleep(0.0002 if st == "flut" else w.takt if w.an or w.art == "hds" else 1)


def starten(waage, port=0, adresse="127.0.0.1"):
    """Ohne adresse nur auf diesem Rechner. Rückgabe: Port"""
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind((adresse, port))
    s.listen(4)

    def annehmen():
        while True:
            c, _ = s.accept()
            c.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            Verbindung(c, waage).start()

    threading.Thread(target=annehmen, daemon=True).start()
    return s.getsockname()[1]


# ------------------------------------------------------------------ REST wie firmware/n/main/waage_ws.c, ohne Netz
FUNDE = [{"name": "Kaffeewaage", "adresse": "192.0.2.70", "port": 80, "art": "waage"},
         {"name": "hds", "adresse": "192.0.2.71", "port": 80, "art": "hds"},
         {"name": "Nano", "adresse": "02:00:00:00:00:10", "port": 0, "art": "direkt"}]   # Direktfunk, erfundene Funkadresse
SUCHE_S = 2.0
# POST /api/v1/sim {"aktion": "waage", "lage": …}: Zustand der Verbindung wie main/waage_ws.c, None = verbunden
LAGEN = {"verbindet": "verbindet", "nicht_gefunden": "nicht_gefunden", "nicht_erreichbar": "nicht_erreichbar", "antwortet_nicht": "antwortet_nicht",
         "keine_waage": "keine_waage", "unverstaendlich": "unverstaendlich", "getrennt": "getrennt", "ruht": "ruht", "kein_wlan": "kein_wlan",
         "still": None, "aus": None}
GRUENDE = ("waage_weg", "tasse_weg", "stoss", "waage_neu", "abgelehnt", "waage_aus", "tariert", "lief_schon")


def name_setzen(waage, b):
    """benennen() in main/waage_ws.c und main/waage_zwei.c: nur die Anzeige, leer = zurück zum Gerätenamen. None = gesetzt"""
    name = b.get("name")
    if name not in (None, "") and not (isinstance(name, str) and len(name) <= 16 and name.isprintable()):
        return 422, "Name mit 1 bis 16 Zeichen", "name"
    if not waage.ziel:
        return 404, "Diese Waage wurde nicht gefunden", "name"
    waage.eigen = name or None
    return None


def akku_json(waage, a):
    """waage_akku_json() in main/waage_ws.c. Dass erst zwei gleiche Meldungen warnen, prüft der Host-Test (n_waage_zwei.c)"""
    if not waage.ziel or not a or a["balken"] < 0 and not a["laedt"]:
        return None
    warnung = 0 <= a["balken"] <= 1 and not a["laedt"] and (not waage.kern or waage.kern.regeln.get("waage.akku_warnung", "an") == "an")
    return {"balken": a["balken"] if a["balken"] >= 0 else None, "laedt": a["laedt"], "alter_s": 0, "warnung": warnung}


class WaageRest:
    """Eine Adresse auf .99 ist nicht erreichbar, auf .98 antwortet etwas anderes als eine Waage"""

    def __init__(self, kern=None):
        self.kern = kern
        self.ziel, self.suche_ab, self.funde, self.seit = None, None, [], 0.0
        self.akku = None              # stellt POST /sim {"aktion": "waage", "akku_tasse": …}; die Nano am Dauerstrom meldet keinen
        self.eigen = None             # selbst vergebener Name
        self.lage = None              # nur im Simulator gestellt, siehe LAGEN
        self.wach, self.benutzt = True, None   # eingeschaltet; über die App „an“ oder „tara“ (WaageLive.ein_aus)

    def stand(self):
        if self.suche_ab is not None and time.monotonic() - self.suche_ab >= SUCHE_S:
            self.suche_ab, self.funde = None, FUNDE
        z = self.ziel
        ende = z["adresse"].rsplit(".", 1)[-1] if z else ""
        fehler = {"99": "nicht_erreichbar", "98": "keine_waage"}.get(ende)
        fehler = fehler or LAGEN.get(self.lage)
        da = z is not None and not fehler and time.monotonic() - self.seit > 1
        return {"eingerichtet": z is not None, "name": z["name"] or None if z else None, "eigener_name": self.eigen, "adresse": z["adresse"] if z else None, "port": z["port"] or None if z else None,
                "art": z["art"] if z else None, "fest": bool(z and not z["name"]), "verbunden": da,
                "zustand": "aus" if not z else "verbunden" if da else fehler or "verbindet", "modell": "Nachgemacht" if da else None,
                "fassung": "1.5" if da else None, "rssi": -61 if da else None, "werte": 0, "verworfen": 0, "abbrueche": 0,
                "akku": akku_json(self, self.akku), "sucht": self.suche_ab is not None, "gefunden": self.funde,
                **({"direktfunk": {"kanal": 6, "pakete": 0, "luecken": 0, "doppelt": 0, "laengste_pause_ms": 0, "verzug_ms": -1, "verzug_max_ms": -1, "rssi_min": 0}}
                   if z and z["art"] == "direkt" else {})}

    def post(self, b):
        def nein(status, text, code):
            return status, {"fehler": text, "code": code}
        aktion = b.get("aktion") if isinstance(b, dict) else None
        if aktion == "suchen":
            self.suche_ab = time.monotonic()
            return 202, {"ok": True}
        if aktion == "einrichten":
            fund = next((f for f in FUNDE if b.get("name") and f["name"] == b["name"]
                         and b.get("art", f["art"]) == f["art"] and b.get("adresse", f["adresse"]) == f["adresse"]), None)
            if b.get("name") and not fund:
                return nein(422, "Diese Waage wurde nicht gefunden", "name")
            ip = b.get("adresse")
            if not fund and not (isinstance(ip, str) and re.fullmatch(r"192\.168\.0\.(\d{1,3})", ip) and 1 <= int(ip.rsplit(".", 1)[1]) <= 254):
                return nein(422, "Keine Adresse im eigenen Netz", "adresse")
            if not fund and b.get("art", "waage") not in ("waage", "hds"):
                return nein(422, "Eingabe ungültig", "art")
            neu = fund["name"] if fund else ""
            self.eigen = self.eigen if neu and self.ziel and self.ziel["name"] == neu else None
            self.ziel = dict(fund) if fund else {"name": "", "adresse": ip, "port": b.get("port", 80), "art": b.get("art", "waage")}
            self.seit, self.wach = time.monotonic(), True
            return 200, self.stand()
        if aktion == "entfernen":
            self.ziel = self.eigen = None
            return 200, self.stand()
        if aktion == "name":
            nicht = name_setzen(self, b)
            return nein(*nicht) if nicht else (200, self.stand())
        if aktion == "messen":
            return 202, {"ok": True}
        if aktion in ("tara", "an", "aus"):
            if not self.stand()["verbunden"]:
                return nein(409, "Die Waage ist nicht verbunden", "getrennt")
            self.wach, self.benutzt = aktion == "an" or aktion == "tara" and self.wach, aktion
            return 202, {"ok": True}
        return nein(400, "Unbekannte Aktion", "eingabe")


SIEBE_MAX = 6                         # NBR_SIEBE
NACH_GEWICHT = ("gewicht", "zuerst", "verhaeltnis")


class WaageDosis:
    """Zweite Waage für das Kaffeemehl, /api/v1/waage/dosis (main/waage_zwei.c, n_waage_zwei.c). Verbunden nur, solange die App wiegt"""
    WIEGEN_S = 6.0

    def __init__(self, kern=None):
        self.kern = kern
        self.ziel, self.suche_ab, self.funde, self.bis, self.seit = None, None, [], 0.0, None
        self.eigen = None                        # selbst vergebener Name
        self.siebe = []                          # {"id", "name", "leer_g"}
        self.brutto, self.schlaeft, self.ruhig = 0.0, False, True      # stellt POST /sim {"aktion": "waage", "brutto": …}
        self.akku = {"balken": 3, "laedt": False}   # ebenso "akku"; null = die Waage meldet keinen

    def _frei(self):
        m = self.kern.modell if self.kern else None
        return m is None or not m.standby and m.bezug_start_ms is None

    def _sieb(self, g):
        """Der Siebträger, der zu diesem Gewicht gehört: nbr_deuten() und nbr_leer() in n_brauen.c"""
        live = getattr(self.kern, "waage_live", None)
        r = self.kern.rezepte.aktiv if live else None
        soll = (live._dosis_soll() if live else None) or 18
        passt = live._dosis_passt if live else lambda n: 5 <= n <= 40
        wunsch = next((s for s in self.siebe if r and s["id"] == r["sieb"]), None)
        if wunsch and passt(g - wunsch["leer_g"]):
            return wunsch
        leer = [s for s in self.siebe if abs(g - s["leer_g"]) <= 5]
        voll = [s for s in self.siebe if passt(g - s["leer_g"])]
        if leer:
            return min(leer, key=lambda s: abs(g - s["leer_g"]))
        if voll:
            return min(voll, key=lambda s: abs(g - s["leer_g"] - soll))
        return wunsch or (self.siebe[0] if self.siebe else None)

    def _sieb_setzen(self, b, weg):
        """sieb() in main/waage_zwei.c"""
        nr, name, g = b.get("id"), b.get("name"), b.get("g")
        zahl = lambda x: isinstance(x, (int, float)) and not isinstance(x, bool)
        if nr is not None and not (zahl(nr) and nr == int(nr) and 1 <= nr <= 255):
            return 422, "Eingabe ungültig", "id"
        if "name" in b and not (isinstance(name, str) and 1 <= len(name) <= 16 and name.isprintable()):
            return 422, "Name mit 1 bis 16 Zeichen", "name"
        if "g" in b and not (zahl(g) and 50 <= g <= 2000):
            return 422, "Leergewicht zwischen 50 und 2000 g", "g"
        alt = next((s for s in self.siebe if s["id"] == nr), None)
        if nr is not None and not alt:
            return 404, "Diesen Siebträger gibt es nicht", "id"
        if weg:
            if not alt:
                return 409, "Mehr Siebträger passen nicht", "voll"
            self.siebe.remove(alt)
        elif alt:
            alt.update({k: v for k, v in (("name", name), ("leer_g", g and round(g, 1))) if v is not None})
        elif name is None or g is None:
            return 422, "Name und Leergewicht fehlen", "g"
        elif len(self.siebe) >= SIEBE_MAX:
            return 409, "Mehr Siebträger passen nicht", "voll"
        else:
            self.siebe.append({"id": max((s["id"] for s in self.siebe), default=0) + 1, "name": name, "leer_g": round(g, 1)})
        return None

    def stand(self):
        if self.suche_ab is not None and time.monotonic() - self.suche_ab >= SUCHE_S:
            erste = self.kern.waage.ziel if self.kern else None
            self.suche_ab, self.funde = None, [{k: f[k] for k in ("name", "adresse", "art")} for f in FUNDE if f["art"] != "direkt" and (not erste or f["adresse"] != erste["adresse"])]
        z, jetzt = self.ziel, time.monotonic()
        wiegt = z is not None and jetzt < self.bis and self._frei()
        self.seit = (self.seit or jetzt) if wiegt else None
        da = wiegt and jetzt - self.seit > 0.5
        wert = da and not self.schlaeft
        sieb = self._sieb(self.brutto if wert else 0)
        leer = sieb and sieb["leer_g"]
        netto = self.brutto - leer if leer and self.brutto > leer / 2 else self.brutto
        return {"eingerichtet": z is not None, "name": z["name"] or None if z else None, "eigener_name": self.eigen, "adresse": z["adresse"] if z else None, "art": z["art"] if z else None,
                "zustand": "aus" if not z else "verbunden" if da else "verbindet" if wiegt else "ruht", "schlaeft": bool(da and self.schlaeft),
                "akku": akku_json(self, self.akku),
                "brutto_g": round(self.brutto, 1) if wert else None, "netto_g": round(netto, 1) if wert else None, "leer_g": leer, "sieb": sieb and sieb["id"],
                "siebtraeger": [dict(s) for s in self.siebe], "ruhig": wert and self.ruhig,
                "sucht": self.suche_ab is not None, "gefunden": self.funde}

    def post(self, b):
        def nein(status, text, code):
            return status, {"fehler": text, "code": code}
        b = b if isinstance(b, dict) else {}
        aktion = b.get("aktion")
        if aktion in ("wiegen", "an"):
            if self.ziel:
                self.bis = time.monotonic() + self.WIEGEN_S
                self.schlaeft = self.schlaeft and aktion != "an"
        elif aktion == "suchen":
            self.suche_ab = time.monotonic()
        elif aktion in ("siebtraeger", "siebtraeger_loeschen"):
            nicht = self._sieb_setzen(b, aktion != "siebtraeger")
            if nicht:
                return nein(*nicht)
        elif aktion == "einrichten":
            fund = next((f for f in self.funde if f["name"] == b.get("name") and b.get("art", f["art"]) == f["art"]), None)
            ip = b.get("adresse")
            if b.get("name") and not fund:
                return nein(422, "Diese Waage wurde nicht gefunden", "name")
            if not fund and not (isinstance(ip, str) and re.fullmatch(r"192\.168\.0\.(\d{1,3})", ip) and 1 <= int(ip.rsplit(".", 1)[1]) <= 254):
                return nein(422, "Keine Adresse im eigenen Netz", "adresse")
            if not fund and b.get("art", "waage") not in ("waage", "hds"):
                return nein(422, "Eingabe ungültig", "art")
            erste = self.kern.waage.ziel if self.kern else None
            if erste and erste["adresse"] == (fund or b)["adresse"]:
                return nein(409, "Diese Waage steht schon unter der Tasse", "doppelt")
            neu = fund["name"] if fund else ""
            self.eigen = self.eigen if neu and self.ziel and self.ziel["name"] == neu else None
            self.ziel = dict(fund) if fund else {"name": None, "adresse": ip, "art": b.get("art", "waage")}
        elif aktion == "entfernen":
            self.ziel = self.eigen = None        # die Siebträger bleiben
        elif aktion == "name":
            nicht = name_setzen(self, b)
            if nicht:
                return nein(*nicht)
        else:
            return nein(400, "Unbekannte Aktion", "eingabe")
        return 200, self.stand()


class WaageLive:
    """regel.waage wie n_waage_kern.c, dazu Gewicht und Kurve im Logbuch. Rechnet in ms des Simulators. Der Kaffee ist ausgedacht:
    erster Tropfen nach TROPFEN_S, dann rund 1,7 g/s, nach dem Ende tropfen VORLAUF_G nach"""
    TROPFEN_S, VORLAUF_G, NACH_S = 7.0, 1.8, 4.0
    AN_MS, WARTE_MS = 2000, 6000      # vom Hebel bis zum ersten Gewicht; so spät darf der Nullwert noch kommen (NWG_WARTE_MS)
    # Empfehlung nach dem Bezug, wie DOSIS_ABWEICH_DG in n_waage.h. Die Schwellen in Prozent sind Regeln (shot.empfehlung_*)
    DOSIS_ABWEICH_G = 0.3

    def __init__(self, kern):
        self.k = kern
        self.von_hand, self.ziel_hand, self.gelernt = False, None, 0
        self.grund = self.beginn = self.ende_ms = self.beendet = self.letzter = None
        self.netto = self.stopp_g = self.fluss = 0.0
        self.vor_lief = self.vor_standby = False
        self.mit = False                  # sie ist beim Bezug an, vom Hebel oder von Hand: Danach geht sie wieder aus
        self.shot, self.kurve, self.nr_vor, self.war_da, self.stopp = 0.0, [], 0, False, False
        self.jetzt, self.wach_ab, self.frist, self.null = 0, 0, None, False
        self.gewogen = None               # Kaffeemehl für den nächsten Kaffee in g
        self.platine = False              # POST /sim {"aktion": "waage", "platine": true}: Waage der Ersatzplatine
        self.wahl = self._wahl()

    # ---------------------------------------------------------------- Einstellungen, gelesen solange kein Bezug läuft
    def _wahl(self):
        r, g = self.k.rezepte.aktiv, self.k.regeln
        art = ("aus", "gewicht", "zeit", "zuerst", "verhaeltnis")[r["ende_art"] - 1] if r and r["ende_art"] else g.get("shot.ende_art", "aus")
        ziel, quelle = (r["ausbeute"] / 10, "rezept") if r and r["ausbeute"] else (g.get("shot.ausbeute_g"), "regel")
        dosis = self._dosis_soll()
        gemessen = self.gewogen is not None and self._dosis_passt(self.gewogen)
        if gemessen:
            if art == "verhaeltnis" and ziel and dosis:
                ziel, quelle = round(ziel * self.gewogen / dosis, 1), "dosis"
            dosis = self.gewogen
        if self.ziel_hand is not None:
            ziel, quelle = self.ziel_hand, "bezug"
        grenze, tropfen = g.get("shot.ende_notgrenze_s") or 0, g.get("shot.ende_ab") == "tropfen"
        return {"ziel": ziel, "quelle": quelle if ziel else None, "dosis": dosis, "gemessen": gemessen,
                # fuer die Empfehlung: das vorgemerkte Kaffeemehl und die Menge aus dem Rezept, getrennt.
                # Im Simulator ist self.gewogen nach bezugsklassen.spuelen_bis_s schon verbraucht, ein eigenes
                # Reinigungszeichen gibt es hier nicht (die Originalplatine meldet es nicht).
                "dosis_ist": self.gewogen,
                "dosis_soll": self._dosis_soll(),
                "art": art, "art_quelle": "rezept" if r and r["ende_art"] else "regel", "zeit": r["ende_s"] if r and r["ende_s"] else r["bis"] if r and r["bis"] else g.get("shot.ende_s", 35),
                # Die kürzeste Zeit für „feiner“: das Rezept geht vor der Regel, wie wahl_lesen() im Kern
                "von": (r["von"] if r and r["von"] else g.get("shot.ziel_von_s")) or 0,
                "grenze": grenze, "tropfen": tropfen and grenze > 0, "ersetzt": tropfen and not grenze}

    def _dosis_soll(self):
        r = self.k.rezepte.aktiv
        return r["dosis"] / 10 if r and r["dosis"] else self.k.regeln.get("shot.dosis_doppelt_g")

    def _dosis_passt(self, g):
        """Wie dosis_passt() in n_waage_kern.c"""
        soll = self._dosis_soll()
        return abs(g - soll) <= soll * 0.3 if soll else 5 <= g <= 40

    def _hinweis(self, end, gewogen):
        """Wie empfehlung() in n_waage.c, in derselben Reihenfolge: Zaehler (gewogen, Stopp, nicht
        abgelehnt), dann die Dosis, dann die Automatik-Sperre, dann der Mahlgrad. Ohne Stopp gibt es
        keine Empfehlung, auch keine zur Dosis. Die 10 %-Bestandsregel steht im Kern ausserhalb
        (n_waage.c, abschluss()), hier an ihrer einen Stelle unten."""
        w, g = self.wahl, self.k.regeln
        if g.get("shot.empfehlung") == "aus":
            return None
        # Wie n_waage.c: ohne gueltiges Gewicht, ohne Stopp oder abgelehntem Stopp gibt es nichts
        if not gewogen or not self.beendet or self.grund == "abgelehnt":
            return None
        ist, soll = w["dosis_ist"], w["dosis_soll"]
        if ist and soll:
            diff = abs(ist - soll)
            dgross = round(diff * 10) >= round(self.DOSIS_ABWEICH_G * 10)
            # Wie im Kern im Massstab 0,1 g und ohne Division: 3 % von 18,0 g sind 0,54 g, die naechste
            # Stufe ist 0,6 g. Mit Division kam C auf 0,5 g = 2,8 %
            pgross = round(diff * 10) * 100 >= round(soll * 10) * g.get("shot.empfehlung_dosis_prozent")
            if dgross and pgross:
                return "weniger_kaffee" if ist > soll else "mehr_kaffee"
        # Wie n_waage.c: die Zeit kam vom Menschen, sie sagt nichts. Beim von-hand-Bezug steht ohnehin
        # vorher schon der Stopp-Guard
        if self.von_hand:
            return None
        if self.beendet == "gewicht":
            # Nach Gewicht beendet: deutlich ueber der eingestellten Zeit ist er zu langsam gelaufen.
            # Bei "ab Tropfen" stoppt _beenden() ab dem ersten Tropfen; der Hinweis nimmt denselben
            # Massstab, sonst ist jeder Bezug mit Tropfenzeit zu langsam
            bezug = self.shot - self.TROPFEN_S if w.get("tropfen") else self.shot
            if w["zeit"] and bezug > w["zeit"] * (100 + g.get("shot.empfehlung_zeit_prozent")) / 100:
                return "groeber"
            if w["von"] and bezug < w["von"]:
                return "feiner"
        elif w["ziel"] and end < w["ziel"] * 0.9:
            return "groeber"
        return None

    def nach_gewicht(self):
        """Wie nwk_beim_bezug() in n_waage_kern.c: Rezept vor Regel"""
        return self._wahl()["art"] in NACH_GEWICHT

    def eingebaut(self):
        """Die Waage, die fest auf der Ersatzplatine sitzt. Sie gilt nur, solange keine Funkwaage eingerichtet ist"""
        return self.platine and not self.k.waage.stand()["eingerichtet"]

    def _da(self):
        if self.eingebaut():
            return True                       # sie sitzt fest drin, eine Verbindung gibt es nicht
        s = self.k.waage.stand()
        return s["verbunden"] and self.k.waage.lage not in ("still", "aus") and self._wach()

    def _wach(self):
        return self.k.waage.wach and self.jetzt >= self.wach_ab

    def ein_aus(self, ms, laeuft, los):
        """Wie nww_maschine() in n_waage_ws.c: an mit dem Hebel, wenn der Bezug nach Gewicht endet, aus nach
        waage.aus_nach_min (auch wenn sie von Hand anging) und mit dem Standby"""
        w, m = self.k.waage, self.k.modell
        if los:
            nach_gewicht = self.nach_gewicht()
            if nach_gewicht and not w.wach:
                w.wach, self.wach_ab = True, ms + self.AN_MS
            self.mit = nach_gewicht or self.frist is not None
        if w.benutzt == "an":
            self.mit, self.frist = True, ms
        elif w.benutzt == "aus":
            self.mit, self.frist = False, None
        elif w.benutzt == "tara" and self.frist is not None:
            self.frist = ms
        if laeuft:
            self.frist = None
        elif self.vor_lief and self.mit:
            self.frist = ms
        w.benutzt, self.vor_lief = None, laeuft
        if m is not None and m.standby:
            if not self.vor_standby:
                w.wach = False
            self.frist = self.gewogen = None
        self.vor_standby = m is not None and m.standby
        nach = self.k.regeln.get("waage.aus_nach_min") or 0
        if self.frist is not None and (not nach or self.beginn is None and ms - self.frist >= nach * 60000):
            w.wach, self.frist = w.wach and not nach, None

    @staticmethod
    def _fluss(t):
        """Durchfluss in g/s, t Sekunden nach dem ersten Tropfen"""
        return 0.0 if t <= 0 else 1.75 * min(1.0, t / 4) - 0.012 * max(0.0, t - 4)

    # ---------------------------------------------------------------- Takt
    def schritt(self, ms):
        m = self.k.modell
        laeuft = m is not None and m.bezug_start_ms is not None
        self.jetzt = ms
        self.ein_aus(ms, laeuft, laeuft and self.beginn != m.bezug_start_ms)
        da = self._da()
        if laeuft and self.beginn != m.bezug_start_ms:
            if self.ende_ms is not None:
                self._fertig(ms)
            self.wahl = self._wahl()
            self.beginn, self.nr_vor = m.bezug_start_ms, self.k.logik.nr
            self.grund = self.beendet = self.ende_ms = None
            self.netto = self.shot = 0.0
            self.kurve, self.stopp, self.vor, self.null = [], False, ms, False
            self.war_da = self.k.waage.stand()["verbunden"]
        if self.beginn is None:
            self.wahl = self._wahl()
            return
        self.war_da = self.war_da or da
        # Kommt der erste Wert erst nach WARTE_MS, gibt es für diesen Bezug keinen Nullwert mehr
        self.null = self.null or da and ms - self.beginn <= self.WARTE_MS
        if da and self.null and self.grund == "waage_weg":
            self.grund = None
        elif self.grund is None and ms - self.beginn > self.WARTE_MS and not (da and self.null):
            self.grund = "waage_aus" if self.k.waage.lage == "aus" and self.null else "waage_weg"
        dt = max(0, ms - self.vor) / 1000
        self.vor = ms
        if laeuft:
            t = (ms - self.beginn - m.vorbrueh_ms) / 1000
            self.shot, self.fluss = max(0.0, t), self._fluss(t - self.TROPFEN_S)
            self.netto += self.fluss * dt
        else:
            if self.ende_ms is None:
                self.ende_ms, self.am_ende = ms, self.netto
                self.ziel_hand, self.von_hand = None, False
                if ms - self.beginn >= self.k.regeln.get("bezugsklassen.spuelen_bis_s", 8) * 1000:
                    self.gewogen = None       # verbraucht, Spülen braucht keins
            rest = 1 - math.exp(-(ms - self.ende_ms) / 900)
            self.netto = self.am_ende + min(self.VORLAUF_G, self.am_ende / 4) * rest
        while len(self.kurve) * 500 <= ms - self.beginn and len(self.kurve) < 120:
            self.kurve.append(round(self.netto, 1) if self._misst() else None)
        if laeuft and not self.von_hand and not self.stopp:
            self._beenden(ms, m)
        # Der Eintrag kann später kommen als der Hebel (Modell.nachlauf_ms), höchstens so lange wird gewartet
        if self.ende_ms is not None and ms - self.ende_ms > self.NACH_S * 1000 and (self.k.logik.nr > self.nr_vor or ms - self.ende_ms > 12000):
            self._fertig(ms)

    def _misst(self):
        return self._da() and self.grund in (None, "abgelehnt")

    def vorzeitig(self):
        """Eben von Hand weit vor dem Ziel beendet, die Wiegung steht noch nicht im Logbuch (wie nwk_vorzeitig)"""
        if self.beginn is None or self.k.modell.bezug_start_ms is not None:
            return False
        return self.k.logik.vorzeitig(self.beendet, self.netto if self._misst() else None, self.wahl["ziel"])

    def _beenden(self, ms, m):
        w = self.wahl
        tropft = self.shot - self.TROPFEN_S if w["tropfen"] else self.shot
        if w["art"] in ("zeit", "zuerst") and tropft >= w["zeit"]:
            self.beendet = "zeit"
        elif w["art"] != "aus" and w["grenze"] and ms - self.beginn >= w["grenze"] * 1000:
            self.beendet = "notgrenze"
        elif w["art"] in NACH_GEWICHT and w["ziel"] and self._misst() and self.netto + self.VORLAUF_G >= w["ziel"]:
            self.beendet = "gewicht"
        if self.beendet:
            self.stopp, self.stopp_g, m.bezug_ende_ms = True, self.netto, ms

    def _fertig(self, ms):
        """Der Eintrag steht beim Ende des Bezugs im Logbuch, das Gewicht kommt erst nach dem Nachtropfen dazu"""
        w, nr = self.wahl, self.k.logik.nr
        gewogen, e = self._misst(), self.k.rezepte.logbuch.get(nr)
        end, dosis = round(self.netto, 2), w["dosis"]
        b = next((x for x in self.k.logik.bezuege if x["nr"] == nr), None)
        if b and nr > self.nr_vor:
            self.letzter = {"start_ms": b["start_ms"], "nr": nr, "dauer_s": b["dauer_s"], "energie_wh": 0, "kosten_ct": None, "ml": None,
                            "netto_g": end if gewogen else None, "ziel_g": w["ziel"], "ziel_quelle": w["quelle"], "stopp": self.stopp,
                            "ziel_erreicht": bool(w["ziel"] and gewogen and end >= w["ziel"])}
        if e and nr > self.nr_vor and (gewogen or self.beendet or self.war_da):
            hinweis = self._hinweis(end, gewogen)
            self.gelernt += self.beendet is not None and gewogen
            self.k.rezepte.wiegung_nachtragen(nr, {
                "gewicht_g": end if gewogen else None, "ziel_g": w["ziel"], "dosis_g": dosis, "dosis_gewogen": dosis is not None and w["gemessen"], "verhaeltnis": round(end / dosis, 2) if gewogen and dosis else None,
                "ende_art": w["art"], "beendet": self.beendet, "hinweis": hinweis, "gewicht_zaehlt_nicht": self.grund,
                "stopp_g": round(self.stopp_g, 2) if self.beendet and gewogen else None, "fluss_gs": round(self.fluss, 2) if self.beendet and gewogen else None,
                "bezug_s": round(self.shot, 1), "tropfen_s": self.TROPFEN_S if gewogen else None, "hebel_s": None, "gelernt": self.beendet is not None and gewogen,
                "ungenau": False, "waage_neu": False if gewogen else None, "waage_rest_s": None, "kurve": True}, self.kurve)
        self.beginn = self.ende_ms = self.grund = None

    # ---------------------------------------------------------------- Schnittstelle
    def json(self):
        s, w, lage = self.k.waage.stand(), self.wahl, self.k.waage.lage
        da, laeuft = self._da(), self.beginn is not None and self.ende_ms is None
        wiegt = self.beginn is not None and self._misst()
        rest = (w["ziel"] - self.VORLAUF_G - self.netto) / self.fluss if laeuft and wiegt and w["ziel"] and self.fluss > 0.1 else 0
        auto = w["art"] in NACH_GEWICHT and not self.von_hand and self.grund is None
        verh = lambda g: round(g / w["dosis"], 2) if w["dosis"] else None
        ein = self.eingebaut()
        stand = ("getrennt" if not s["verbunden"] else "aus" if lage == "aus" or not self._wach() else "an" if da else "still") if s["eingerichtet"] else "an" if ein else None
        return {"quelle": "funk" if s["eingerichtet"] else "platine" if ein else None,
                "stand": stand,
                "da": da, "beim_bezug": self.nach_gewicht(), "gewicht_g": round(self.netto if wiegt else 0.0, 2) if da else None, "bezug": laeuft, "netto_g": round(self.netto, 2) if wiegt else None,
                "ziel_g": w["ziel"], "ziel_quelle": w["quelle"], "dosis_g": w["dosis"], "dosis_gemessen": w["gemessen"], "verhaeltnis": verh(self.netto) if wiegt else None,
                "ziel_verhaeltnis": verh(w["ziel"]) if w["ziel"] else None, "fluss_gs": round(self.fluss, 1) if laeuft and wiegt else None,
                "stopp_in_s": round(rest, 1) if auto and rest > 0 else None,
                "ende": {"art": w["art"], "quelle": w["art_quelle"], "zeit_s": w["zeit"], "ab": "tropfen" if w["tropfen"] else "hebel",
                         "tropfen_braucht_notgrenze": w["ersetzt"], "notgrenze_s": w["grenze"] or None},
                "beenden": w["art"] != "aus" and not self.von_hand, "von_hand": self.von_hand, "gewicht_zaehlt_nicht": self.grund if laeuft else None,
                "vorlauf_g": self.VORLAUF_G, "gelernt_aus": self.gelernt, "stopp_gesendet": laeuft and self.stopp,
                "stopp_abgelehnt": laeuft and self.grund == "abgelehnt", "ziel_erreicht": bool(laeuft and wiegt and w["ziel"] and self.netto >= w["ziel"]),
                "energie_wh": 0 if laeuft else None, "letzter": self.letzter}

    def post(self, b):
        def antwort(fehler=None):
            return (400, {"ok": False, "fehler": fehler}) if fehler else (200, {"ok": True})
        b = b if isinstance(b, dict) else {}
        if b.get("aktion") == "von_hand":
            if not isinstance(b.get("an"), bool):
                return antwort("an: true oder false")
            self.von_hand = b["an"]
            return antwort()
        if b.get("aktion") == "ziel":
            z = b.get("ziel_g", "")
            if z is not None and (isinstance(z, (bool, str)) or not isinstance(z, (int, float)) or not 5 <= z <= 500):
                return antwort("ziel_g: 5 bis 500 oder null")
            self.ziel_hand = z
            neu = self._wahl()
            self.wahl = {**self.wahl, "ziel": neu["ziel"], "quelle": neu["quelle"]}
            return antwort()
        if b.get("aktion") == "dosis":
            g = b.get("g", "")
            if self.beginn is not None and self.ende_ms is None:
                return antwort("Nicht während eines Bezugs")
            if g is not None and (isinstance(g, (bool, str)) or not isinstance(g, (int, float))):
                return antwort("g: Gramm oder null")
            if g is not None and not self._dosis_passt(g):
                return antwort("Passt nicht zur eingestellten Kaffeemenge")
            self.gewogen = g if g is None else round(g, 1)
            if self.beginn is None:
                self.wahl = self._wahl()
            return antwort()
        if b.get("aktion") == "lernen_loeschen":
            if self.beginn is not None:
                return antwort("Nicht während eines Bezugs")
            self.gelernt = 0
            return antwort()
        return antwort("aktion: von_hand, ziel, dosis oder lernen_loeschen")

    def sim(self, k):
        """{"lage": LAGEN oder null, "grund": GRUENDE, "platine": bool} – ein Grund gilt für den laufenden Bezug"""
        if "lage" in k:
            if k["lage"] is not None and k["lage"] not in LAGEN:
                return None
            self.k.waage.lage = k["lage"]
        if "platine" in k:
            if not isinstance(k["platine"], bool):
                return None
            self.platine = k["platine"]
        zwei = self.k.waage_dosis
        for feld, ziel in (("akku", zwei), ("akku_tasse", self.k.waage)):
            if feld in k:
                a = k[feld]
                ziel.akku = a and {"balken": int(a["balken"]), "laedt": bool(a["laedt"])}
        zwei.brutto, zwei.schlaeft, zwei.ruhig = float(k.get("brutto", zwei.brutto)), bool(k.get("schlaeft", zwei.schlaeft)), bool(k.get("ruhig", zwei.ruhig))
        if k.get("grund"):
            if k["grund"] not in GRUENDE:
                return None
            self.grund = k["grund"]
        return f"Waage {k.get('lage') or k.get('grund') or ('eingebaut' if self.platine else 'verbunden')}"


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                                epilog="Störungen:\n" + "\n".join(f"  {k:14} {v}" for k, v in STOERUNGEN.items()))
    p.add_argument("--port", type=int, default=0)
    p.add_argument("--adresse", default="127.0.0.1", help="worauf sie lauscht")
    p.add_argument("--art", choices=("1", "hds"), default="1")
    p.add_argument("--stoerung", choices=STOERUNGEN, default="keine")
    p.add_argument("--fluss", type=float, default=2.0)
    p.add_argument("--menge", type=float, default=60.0)
    p.add_argument("--verzug", type=float, default=3.0)
    p.add_argument("--stand", choices=STAENDE, default="normal", help="was GET /stand antwortet")
    p.add_argument("--balken", type=int, default=3)
    p.add_argument("--laedt", action="store_true")
    a = p.parse_args()
    print("port", starten(Waage(a.art, a.stoerung, a.fluss, a.menge, a.verzug, stand=a.stand, akku=(a.balken, a.laedt)), a.port, a.adresse), flush=True)
    try:
        sys.stdin.read()             # endet mit dem, der sie gestartet hat
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
