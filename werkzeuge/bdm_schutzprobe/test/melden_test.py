#!/usr/bin/env python3
"""melden.py gegen einen nachgestellten ESP: Nur ein vollständiges, gutes, echtes Ergebnis geht hinaus, und nur ein
ausdrückliches „ok“ des ESP zählt als angekommen."""
import copy
import http.server
import json
import pathlib
import subprocess
import sys
import tempfile
import threading

HIER = pathlib.Path(__file__).resolve().parent
CHIP = "1122334455667788"
GUT = {"uuid": CHIP, "ergebnis": "GUT", "vorher": {"fprot": "FF", "eeprot": "87", "fclkdiv": "00"},
       "fprot": {"zu": "7F", "auf": "FF", "urteil": "aufhebbar"}, "eeprot": {"zu": "07", "auf": "87", "urteil": "aufhebbar"},
       "nach_einschalten": {"fprot": "FF", "eeprot": "87", "fclkdiv": "00"}, "nur_gelesen": {},
       "zeit": "2026-12-23T08:00:00+01:00", "werkzeug": "bdm_schutzprobe"}
ANTWORT = (200, {"ok": True, "schutzprobe": "gut"})
empfangen, antwort = [], [ANTWORT]


class Esp(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        empfangen.append((self.path, json.loads(self.rfile.read(int(self.headers["Content-Length"])))))
        status, j = antwort[0]
        self.send_response(status)
        self.end_headers()
        self.wfile.write(j if isinstance(j, bytes) else json.dumps(j).encode())

    def log_message(self, *a):
        pass


def lauf(inhalt, wohin, ordner=CHIP, zweiter=False):
    with tempfile.TemporaryDirectory() as t:
        for name in [ordner] + (["99AA334455667788"] if zweiter else []):
            d = pathlib.Path(t) / name
            d.mkdir()
            (d / "schutzprobe.json").write_text(json.dumps({**inhalt, "uuid": name} if zweiter else inhalt) if isinstance(inhalt, dict) else inhalt)
        empfangen.clear()
        p = subprocess.run([sys.executable, str(HIER.parent / "melden.py"), "--esp", wohin, "--ordner", t], capture_output=True, text=True, timeout=30)
        return p.returncode, p.stdout + p.stderr


def mit(**teile):
    j = copy.deepcopy(GUT)
    j.update(teile)
    return j


def main():
    srv = http.server.HTTPServer(("127.0.0.1", 0), Esp)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    esp, n, falsch = f"127.0.0.1:{srv.server_port}", 0, 0

    def pruefe(name, ok, text=""):
        nonlocal n, falsch
        n += 1
        if not ok:
            falsch += 1
            print(f"FEHLER {name}: {text}")

    ende, text = lauf(GUT, esp)
    pruefe("gut", ende == 0 and empfangen == [("/api/v1/platine/cnp/schutzprobe", {"chip": CHIP, "ergebnis": "GUT", "zeit": 1798009200})], f"{ende} {text} {empfangen}")
    antwort[0] = (200, {"ok": True, "schutzprobe": "offen"})   # abgelegt, der ESP hat den Chip aber noch nicht angesehen
    ende, text = lauf(GUT, esp)
    pruefe("vor dem Ansehen", ende == 0 and "angesehen" in text, f"{ende} {text}")
    antwort[0] = ANTWORT
    for name, j in {"trocken": mit(trocken=True), "ohne zweites Einschalten": mit(nach_einschalten=None),
                    "FPROT bleibt": mit(fprot={"zu": "7F", "auf": "7F"}), "anderes Werkzeug": mit(werkzeug="x"), "fremde Nummer": mit(uuid="0" * 16),
                    "ohne Zeit": mit(zeit=None), "Zeit ohne Zone": mit(zeit="2026-12-23T08:00:00"), "kaputt": "{"}.items():
        ende, text = lauf(j, esp)
        pruefe(name, ende != 0 and not empfangen and "Traceback" not in text, f"{ende} {text} {empfangen}")
    # Ein schlechtes nimmt ein früheres gutes zurück. Der ESP antwortet darauf mit 409 „schutzprobe“, alles andere heißt: nicht angekommen
    for name, a, wort in (("schlecht", (409, {"fehler": "x", "code": "schutzprobe"}), "gemeldet"), ("schlecht, ESP belegt", (409, {"fehler": "x", "code": "belegt"}), "nicht angenommen"),
                          ("schlecht, ESP alt", (404, b"<html>"), "nicht angenommen")):
        antwort[0] = a
        ende, text = lauf(mit(ergebnis="FPROT_BLEIBT"), esp)
        pruefe(name, ende == 1 and [e[1] for e in empfangen] == [{"chip": CHIP, "ergebnis": "FPROT_BLEIBT", "zeit": 1798009200}] and wort in text and "Traceback" not in text, f"{ende} {text} {empfangen}")
    ende, text = lauf(mit(ergebnis="FPROT_BLEIBT"), "127.0.0.1:1")
    pruefe("schlecht, ESP weg", ende == 1 and "nicht angekommen" in text and "Traceback" not in text, text)
    antwort[0] = ANTWORT
    ende, text = lauf(GUT, esp, zweiter=True)
    pruefe("zwei Chips", ende != 0 and not empfangen, f"{ende} {text}")
    for name, a in {"abgelehnt": (409, {"fehler": "Es läuft schon etwas über CNP.", "code": "belegt"}), "nicht gespeichert": (500, {"fehler": "x"}),
                    "anderer Chip": (200, {"ok": True, "schutzprobe": "anderer_chip"}), "kein JSON": (200, b"<html>"), "ohne ok": (200, {"schutzprobe": "gut"})}.items():
        antwort[0] = a
        ende, text = lauf(GUT, esp)
        pruefe(name, ende != 0 and len(empfangen) == 1 and "Traceback" not in text, f"{ende} {text}")
    antwort[0] = (409, {"fehler": "Es läuft schon etwas über CNP.", "code": "belegt"})
    pruefe("Grund steht da", "Es läuft schon etwas" in lauf(GUT, esp)[1])
    ende, text = lauf(GUT, "127.0.0.1:1")
    pruefe("ESP weg", ende != 0 and "Traceback" not in text, text)
    print(f"melden.py: {n} Prüfungen, {falsch} Fehler")
    return 1 if falsch else 0


if __name__ == "__main__":
    sys.exit(main())
