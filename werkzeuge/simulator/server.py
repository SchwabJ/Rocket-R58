"""HTTP-Server von N im Simulator: REST (§3), SSE (§4) und die statische Web-Oberfläche."""
from __future__ import annotations

import hashlib
import json
import queue
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, unquote, urlparse

from zugang import KENNWORT, Zugang

LAGEN_SEITE = Path(__file__).resolve().parent / "lagen.html"   # Bedienseite /sim, gibt es nur im Simulator

MIME = {
    ".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8",
    ".mjs": "text/javascript; charset=utf-8", ".css": "text/css; charset=utf-8",
    ".svg": "image/svg+xml", ".json": "application/json; charset=utf-8",
    ".png": "image/png", ".ico": "image/x-icon", ".webmanifest": "application/manifest+json",
}


def handler_fuer(kern, web_wurzel: Path):
    web_wurzel = web_wurzel.resolve()
    zugang = Zugang()

    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"
        server_version = "RocketN-Sim/0.1"

        def log_message(self, fmt, *args):  # ruhig
            pass

        # ------------------------------------------------------------ Hilfen
        def _json(self, status: int, obj, cookie: str | None = None) -> None:
            if isinstance(obj, str):
                daten = obj.encode("utf-8")
            else:
                with kern.lock:
                    daten = json.dumps(obj, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(daten)))
            self.send_header("Cache-Control", "no-store")
            if cookie:
                self.send_header("Set-Cookie", cookie)
            self.end_headers()
            self.wfile.write(daten)

        def _warten_bei_pause(self, pfad: str) -> None:
            if pfad.startswith("/api/v1/sim"):
                return
            while time.time() < kern.n_pause_bis:
                time.sleep(0.1)

        def _koerper(self):
            n = int(self.headers.get("Content-Length") or 0)
            if n <= 0:
                return None
            roh = self.rfile.read(n)
            try:
                return json.loads(roh.decode("utf-8"))
            except (ValueError, UnicodeDecodeError):
                return "__kaputt__"

        def _api(self, methode: str) -> None:
            u = urlparse(self.path)
            if kern.muehle.fort():               # der ESP ist gerade im Netz der Mühlen-Steckdose: keine Antwort
                self.close_connection = True
                return
            self._warten_bei_pause(u.path)
            q = {k: v[0] for k, v in parse_qs(u.query).items()}
            if methode == "POST" and u.path.rstrip("/") == "/api/v1/platine/software/datei":   # Rohbytes, kein JSON
                n = int(self.headers.get("Content-Length") or 0)
                if n > 1 << 20:
                    self.close_connection = True
                    self._json(413, {"fehler": "Datei zu groß", "code": "abbild"})
                    return
                k = {"roh": self.rfile.read(n), "name": unquote(self.headers.get("X-Dateiname") or "")}
            elif methode == "POST" and u.path.rstrip("/") == "/api/v1/platine/anzeige/roh":   # Rohbytes fürs große Display
                k = self.rfile.read(int(self.headers.get("Content-Length") or 0))
            else:
                k = self._koerper() if methode in ("POST", "PUT") else None
            if k == "__kaputt__":
                self._json(400, {"fehler": "Körper ist kein gültiges JSON", "code": "json"})
                return
            keks = self.headers.get("Cookie") or ""
            if u.path == "/api/v1/zugang":
                self._json(*((200, zugang.stand(keks)) if methode == "GET" else zugang.post(k)))
                return
            if not zugang.darf(methode, u.path.rstrip("/"), k, keks):
                self._json(401, KENNWORT)
                return
            if methode == "GET" and u.path.rstrip("/") == "/api/v1/zustand":
                with kern.lock:
                    txt = kern.zustand_web_json
                self._json(200, txt)
                return
            status, obj = kern.api(methode, u.path, q, k, "web")
            self._json(status, obj)

        # ------------------------------------------------------------ Methoden
        def do_GET(self):
            u = urlparse(self.path)
            if u.path == "/api/v1/ereignisse":
                self._sse()
                return
            if u.path.startswith("/api/"):
                self._api("GET")
                return
            if u.path.rstrip("/") == "/sim":
                self._datei(LAGEN_SEITE)
                return
            self._statisch(u.path)

        def do_POST(self):
            self._api("POST")

        def do_PUT(self):
            self._api("PUT")

        def do_DELETE(self):
            self._json(405, {"fehler": "Methode nicht erlaubt", "code": "methode"})

        # ------------------------------------------------------------ Statisch
        def _statisch(self, pfad: str) -> None:
            if pfad in ("", "/"):
                pfad = "/index.html"
            ziel = (web_wurzel / pfad.lstrip("/")).resolve()
            if web_wurzel not in ziel.parents and ziel != web_wurzel or not ziel.is_file():
                daten = "Nicht gefunden".encode("utf-8")
                self.send_response(404)
                self.send_header("Content-Type", "text/plain; charset=utf-8")
                self.send_header("Content-Length", str(len(daten)))
                self.end_headers()
                self.wfile.write(daten)
                return
            self._datei(ziel)

        def _datei(self, ziel: Path) -> None:
            daten = ziel.read_bytes()
            # Wie web.c: behalten, aber jedes Mal nachfragen (ETag = Prüfsumme des Inhalts)
            etag = f'"{hashlib.sha256(daten).hexdigest()[:16]}"'
            bekannt = self.headers.get("If-None-Match") == etag
            self.send_response(304 if bekannt else 200)
            self.send_header("ETag", etag)
            self.send_header("Cache-Control", "no-cache")
            if bekannt:
                self.end_headers()
                return
            self.send_header("Content-Type", MIME.get(ziel.suffix.lower(), "application/octet-stream"))
            self.send_header("Content-Length", str(len(daten)))
            self.end_headers()
            self.wfile.write(daten)

        # ------------------------------------------------------------ SSE
        def _sse(self) -> None:
            self._warten_bei_pause("/api/v1/ereignisse")
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream; charset=utf-8")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Connection", "keep-alive")
            self.end_headers()
            q: queue.Queue = queue.Queue(maxsize=500)
            kern.abonnieren(q)
            letzter_ping = time.time()
            try:
                with kern.lock:
                    start = kern.zustand_web_json
                self.wfile.write(f"event: zustand\ndata: {start}\n\n".encode("utf-8"))
                self.wfile.flush()
                while True:
                    try:
                        art, text, _ = q.get(timeout=1.0)
                    except queue.Empty:
                        art = None
                    if time.time() < kern.n_pause_bis:
                        # N antwortet nicht: nichts senden, Warteschlange leeren
                        while not q.empty():
                            q.get_nowait()
                        continue
                    if art is not None:
                        self.wfile.write(f"event: {art}\ndata: {text}\n\n".encode("utf-8"))
                        self.wfile.flush()
                    if time.time() - letzter_ping >= 10:
                        self.wfile.write(b": ping\n\n")
                        self.wfile.flush()
                        letzter_ping = time.time()
            except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError, OSError):
                pass
            finally:
                kern.abbestellen(q)

    return Handler


class _Server(ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, request, client_address):
        # Browser schließen Keep-alive- und SSE-Verbindungen einfach: kein Stacktrace dafür.
        import sys
        if isinstance(sys.exc_info()[1], (ConnectionResetError, BrokenPipeError, ConnectionAbortedError, TimeoutError)):
            return
        super().handle_error(request, client_address)


def starten(kern, web_wurzel: Path, port: int, host: str = "127.0.0.1") -> ThreadingHTTPServer:
    return _Server((host, port), handler_fuer(kern, web_wurzel))
