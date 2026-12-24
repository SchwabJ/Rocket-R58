#!/usr/bin/env python3
"""Großes Display der Rocket über den ESP neu bespielen, ohne SD-Karte und ohne Aufschrauben.

    display_update.py lesen                       Version und Seite des Displays
    display_update.py abgleich <auf dem Display>  nur lesen: Liegt dieser Satz auf dem Display?
    display_update.py probe                       einen Block in unbenutzten Speicher schreiben und zurücklesen
    display_update.py plan  <auf dem Display> <neuer Satz>     was übertragen würde
    display_update.py flashen <auf dem Display> <neuer Satz>   umpacken, übertragen, prüfen, neu starten

Weg: Mac → POST /api/v1/platine/anzeige/roh → Hauptplatine im Roh-Modus (ab 1.8) → Display (firmware/original/LIESMICH.md, „Display über den
ESP bespielen“). Die Maschine muss in Standby sein, solange ist jeder Ausgang aus.

Ablauf: Neue Icons zuerst, sie liegen in freiem Speicher (firmware/dwin/dwin_umpacken.py). Dann die Seitenbilder, zuletzt 14ShowFile und
13TouchFile, danach startet das Display neu. Bricht es vorher ab, läuft der alte Satz weiter. Noch einmal gestartet macht es dort weiter, wo es
war (stand.json). Notweg bleibt die SD-Karte."""
from __future__ import annotations

import argparse
import hashlib
import http.client
import io
import json
import struct
import sys
import time
from pathlib import Path

WURZEL = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(WURZEL / "firmware" / "dwin"))
import dwin_umpacken as du  # noqa: E402

BLOCK = 32 * 1024                    # so viel schreibt ein Auftrag
PUFFER = 0x8000                      # VP-Bereich des Displays für die Daten
LESEPUFFER = 0xC000
WORTE = 58                           # je Rahmen, dann sind es 124 Byte: eine Nachricht an die Hauptplatine
PORTION = 300                        # Rahmen je Anfrage, 37 KB: Der ESP nimmt höchstens 40.000 Byte (anzeige_roh.c)
PROBE_BLOCK = 127 * 8 + 7            # letzter Block vor dem Audio-Bereich, kein Satz benutzt ihn
LESBAR_AB = 0x40                     # erst ab dieser Datei liest das Display seinen Flash zurück
SEITE_UPDATE = 88
VERSUCHE = 6


class Fehler(Exception):
    pass


def crc(d: bytes) -> bytes:
    c = 0xFFFF
    for b in d:
        c ^= b
        for _ in range(8):
            c = c >> 1 ^ 0xA001 if c & 1 else c >> 1
    return struct.pack("<H", c)


def rahmen(inhalt: bytes) -> bytes:
    return b"\x5a\xa5" + bytes([len(inhalt) + 2]) + inhalt + crc(inhalt)


def schreiben(vp: int, daten: bytes) -> bytes:
    return rahmen(b"\x82" + struct.pack(">H", vp) + daten)


def lesen(vp: int, worte: int) -> bytes:
    return rahmen(b"\x83" + struct.pack(">HB", vp, worte))


def zerlegen(d: bytes) -> list[bytes]:
    """Inhalt der gültigen Rahmen in einem Strom des Displays"""
    erg, i = [], 0
    while (i := d.find(b"\x5a\xa5", i)) >= 0:
        n = d[i + 2] if i + 2 < len(d) else 0
        f = d[i + 3:i + 3 + n]
        if n > 2 and len(f) == n and crc(f[:-2]) == f[-2:]:
            erg.append(f[:-2])
            i += 3 + n
        else:
            i += 1
    return erg


class Esp:
    """Portionen über den ESP. Antwortet er nicht, wird gewartet und wiederholt: Das WLAN an der Maschine ist schwach."""

    def __init__(self, adresse: str, port: int = 80, geduld: float = 60):
        self.adresse, self.port, self.geduld = adresse, port, geduld

    def anfrage(self, methode: str, weg: str, koerper: bytes | None = None, typ: str = "application/octet-stream") -> tuple[int, bytes, dict]:
        bis = time.monotonic() + self.geduld
        while True:
            v = http.client.HTTPConnection(self.adresse, self.port, timeout=25)
            try:
                v.request(methode, weg, koerper, {"Content-Type": typ} if koerper is not None else {})
                a = v.getresponse()
                return a.status, a.read(), dict(a.getheaders())
            except (OSError, http.client.HTTPException) as e:
                if time.monotonic() > bis:
                    raise Fehler(f"Der ESP antwortet nicht: {e}") from e
                time.sleep(1)
            finally:
                v.close()

    def roh(self, daten: bytes, erwartet: int = 0, warte: int = 500, fenster: int = 1) -> bytes:
        for _ in range(VERSUCHE):
            st, d, _ = self.anfrage("POST", f"/api/v1/platine/anzeige/roh?erwartet={erwartet}&warte={warte}&fenster={fenster}", daten)
            if st == 200:
                return d
            try:
                grund = json.loads(d)
            except ValueError:
                grund = {"fehler": f"HTTP {st}"}
            if grund.get("code") != "leitung" and st != 503:
                break
            time.sleep(1)                    # Funkloch oder die Leitung war kurz belegt
        raise Fehler(grund.get("fehler", f"HTTP {st}"))


class Display:
    def __init__(self, esp: Esp, fenster: int = 3, sagen=print):
        self.esp, self.fenster, self.sagen, self.wiederholt = esp, fenster, sagen, 0

    def _wieder(self, was: str, tun):
        for n in range(VERSUCHE):
            if (erg := tun(n)) is not None:
                return erg
            self.wiederholt += 1
            # Steckt das Display mitten in einem Rahmen, schluckt es alles bis zu dessen Länge: mit Nullen auffüllen
            self.esp.roh(bytes(260), warte=200)
        raise Fehler(f"Das Display antwortet nicht richtig: {was}")

    def worte_lesen(self, vp: int, n: int) -> bytes:
        kopf = b"\x83" + struct.pack(">HB", vp, n)

        def tun(_):
            d = self.esp.roh(lesen(vp, n), erwartet=9 + 2 * n)
            return next((f[4:] for f in zerlegen(d) if f[:4] == kopf and len(f) == 4 + 2 * n), None)
        return self._wieder(f"VP {vp:04X} lesen", tun)

    def worte_schreiben(self, vp: int, daten: bytes, schnell: bool = True):
        """Ins RAM. Gut ist es erst, wenn das Display jeden Rahmen mit OK beantwortet hat"""
        daten += bytes(len(daten) % 2)
        alle = [schreiben(vp + i // 2, daten[i:i + 2 * WORTE]) for i in range(0, len(daten), 2 * WORTE)]
        for i in range(0, len(alle), PORTION):
            self._rahmen_schreiben(alle[i:i + PORTION], f"{len(daten)} Byte nach {vp:04X}", schnell)

    def _rahmen_schreiben(self, teile: list[bytes], was: str, schnell: bool):
        def tun(n):
            d = self.esp.roh(b"".join(teile), erwartet=8 * len(teile), warte=600, fenster=self.fenster if schnell and n < 2 else 1)
            return True if sum(f == b"\x82OK" for f in zerlegen(d)) == len(teile) else None
        self._wieder(was, tun)

    def auftrag(self, vp: int, daten: bytes, was: str, geduld: float = 15):
        """Ein Auftrag beginnt mit 5A, fertig ist er, wenn das Display das 5A gelöscht hat. Derselbe Auftrag darf zweimal kommen"""
        self.worte_schreiben(vp, daten, schnell=False)
        bis = time.monotonic() + geduld
        while time.monotonic() < bis:
            d = self.esp.roh(lesen(vp, 1), erwartet=11, warte=300)
            f = next((f for f in zerlegen(d) if f[:4] == b"\x83" + struct.pack(">HB", vp, 1)), None)
            if f and f[4] != 0x5A:
                return
            time.sleep(0.05)
        raise Fehler(f"Das Display wird nicht fertig: {was}")

    def block_schreiben(self, nr: int, daten: bytes):
        self.worte_schreiben(PUFFER, daten.ljust(BLOCK, b"\xff"))
        self.auftrag(0xAA, struct.pack(">BBHHHHH", 0x5A, 0x02, nr, PUFFER, 1, 0, 0), f"Block {nr}")

    def block_lesen(self, nr: int, stellen: list[tuple[int, int]]) -> list[bytes]:
        """(Byte ab Blockanfang, Länge) je Stelle, nur Dateien ab LESBAR_AB"""
        datei, wort = nr // 8, nr % 8 * (BLOCK // 2)
        self.auftrag(0xAA, bytes([0x5A, 0x01, datei]) + wort.to_bytes(3, "big") + struct.pack(">HHH", LESEPUFFER, BLOCK // 2, 0), f"Block {nr} lesen")
        erg = []
        for ab, n in stellen:
            d = b""
            while len(d) < n:
                m = min(240, n - len(d))
                d += self.worte_lesen(LESEPUFFER + (ab + len(d)) // 2, m // 2)
            erg.append(d)
        return erg

    def seite_schreiben(self, nr: int, jpeg: bytes):
        self.worte_schreiben(PUFFER, jpeg)
        self.auftrag(0xA6, struct.pack(">BBHHH", 0x5A, 0x02, PUFFER, nr, 0), f"Seite {nr}")

    def seite_zeigen(self, nr: int):
        self.worte_schreiben(0x84, struct.pack(">HH", 0x5A01, nr), schnell=False)

    def neustart(self):
        self.esp.roh(schreiben(0x04, bytes.fromhex("55aa5aa5")), warte=300)
        for _ in range(20):
            if zerlegen(self.esp.roh(lesen(0x0F, 1), erwartet=11, warte=500)):
                return
        raise Fehler("Das Display meldet sich nach dem Neustart nicht")


# ------------------------------------------------------------------ Satz
def jpeg(bmp: bytes, untertastung: int = 0) -> bytes:
    """Das Display rechnet auf RGB565. Jede Farbe kommt vorher in die Mitte ihrer Stufe, sonst kippt sie durch das JPEG in die nächste, und die
    Icons (sie sind exakt) hätten einen sichtbaren Rand."""
    from PIL import Image  # noqa: PLC0415
    fuenf, sechs = [v >> 3 << 3 | 4 for v in range(256)], [v >> 2 << 2 | 2 for v in range(256)]
    im = Image.open(io.BytesIO(bmp)).convert("RGB").point(fuenf + sechs + fuenf)
    aus = io.BytesIO()
    im.save(aus, "JPEG", quality=98, subsampling=untertastung, progressive=False, optimize=False)
    if len(aus.getvalue()) > 2 * (LESEPUFFER - PUFFER) * 2:
        raise Fehler("Seitenbild zu groß")
    return aus.getvalue()


def satz_lesen(ordner: Path) -> dict[str, bytes]:
    d = {f.name: f.read_bytes() for f in ordner.iterdir() if f.is_file() and not f.name.startswith(".")}
    if not {"13TouchFile.bin", "14ShowFile.bin", "22_Config.bin"} <= set(d):
        raise Fehler(f"{ordner} ist kein Satz für das Display")
    return d


def nummer(name: str) -> int:
    return int(name[:2]) if name[2] in "TSC_" else int(name.split("_")[0])


def bloecke(satz: dict[str, bytes]) -> dict[int, bytes]:
    return {nummer(n) * 8 + o // BLOCK: b[o:o + BLOCK].ljust(BLOCK, b"\xff")
            for n, b in satz.items() if n.upper().endswith((".ICO", ".BIN")) for o in range(0, len(b), BLOCK)}


def planen(alt: dict[str, bytes], neu: dict[str, bytes]) -> tuple[list[tuple[int, bytes]], list[tuple[int, bytes]], list[tuple[int, bytes]]]:
    """(Icons, Seitenbilder, Tabellen), jeweils nur, was sich ändert. Tabellen in der Reihenfolge 22, 14, 13: Tasten zuletzt"""
    a, n = bloecke(alt), bloecke(neu)
    anders = [(k, b) for k, b in sorted(n.items()) if a.get(k) != b]
    leer = b"\xff" * BLOCK                      # der ungenutzte Teil des Index: im neuen Speicher steht dort irgendetwas, gelesen wird es nie
    icons = [(k, b) for k, b in anders if k // 8 > 22 and b != leer]
    tabellen = sorted(((k, b) for k, b in anders if k // 8 <= 22), key=lambda x: (-(x[0] // 8), x[0]))
    bilder = {nummer(x): b for x, b in alt.items() if x.lower().endswith(".bmp")}
    seiten = sorted((nummer(x), b) for x, b in neu.items() if x.lower().endswith(".bmp") and bilder.get(nummer(x)) != b)
    if any(k // 8 not in (13, 14, 22) for k, _ in tabellen):
        raise Fehler("Der Satz will in den geschützten Bereich schreiben")
    if any(b < a_ for a_, b in [(23, min((k // 8 for k, _ in icons), default=23))]) or any(k >= 128 * 8 for k, _ in icons):
        raise Fehler("Icons außerhalb ihres Bereichs")
    return icons, seiten, tabellen


class Stand:
    """Was auf dem Weg zu diesem Ziel schon geschrieben ist"""

    def __init__(self, datei: Path, ziel: str):
        self.datei, self.ziel = datei, ziel
        try:
            d = json.loads(datei.read_text())
        except (OSError, ValueError):
            d = {}
        self.fertig = d.get("fertig", {}) if d.get("ziel") == ziel else {}

    def ist(self, was: str) -> bool:
        return was in self.fertig

    def merken(self, was: str):
        self.fertig[was] = True
        self.datei.write_text(json.dumps({"ziel": self.ziel, "fertig": self.fertig}))


def abgleich(d: Display, alt: dict[str, bytes], anzahl: int = 8) -> int:
    """Liegt wirklich der angenommene Satz auf dem Display? Nur lesen: verteilte Blöcke, je die Stelle mit den meisten verschiedenen Werten"""
    def vielfalt(b: bytes, o: int) -> int:
        return len(set(struct.unpack(">120H", b[o:o + 240])))
    alle = [(k, b, max(range(0, BLOCK - 240, 240), key=lambda o, b=b: vielfalt(b, o))) for k, b in sorted(bloecke(alt).items()) if k // 8 >= LESBAR_AB]
    alle = [x for x in alle if vielfalt(x[1], x[2]) > 1 or len(set(x[1])) > 1]
    wahl = alle[::max(1, len(alle) // anzahl)]
    for k, b, o in wahl:
        if d.block_lesen(k, [(o, 240)])[0] != b[o:o + 240]:
            raise Fehler(f"Auf dem Display liegt ein anderer Satz (Block {k}). Nichts geschrieben")
    return len(wahl)


def probe(d: Display):
    muster = b"".join(hashlib.sha256(struct.pack(">Id", i, time.time())).digest() for i in range(BLOCK // 32))
    d.block_schreiben(PROBE_BLOCK, muster)
    if d.block_lesen(PROBE_BLOCK, [(0, BLOCK)])[0] != muster:
        raise Fehler("Der Probeblock kommt anders zurück. Der Satz auf dem Display ist unberührt, dann bleibt die SD-Karte")


def flashen(d: Display, alt: dict[str, bytes], neu: dict[str, bytes], stand: Stand, untertastung: int = 0, sagen=print):
    icons, seiten, tabellen = planen(alt, neu)
    gesamt, ab, getan = len(icons) + len(seiten) + len(tabellen), time.monotonic(), 0
    sagen(f"{len(icons)} Blöcke Icons, {len(seiten)} Seitenbilder, {len(tabellen)} Tabellen")
    sagen(f"{abgleich(d, alt)} Stellen verglichen, der Satz auf dem Display stimmt")
    if not stand.ist("probe"):
        probe(d)
        stand.merken("probe")
        sagen("Probeblock geschrieben und richtig zurückgelesen")
    d.seite_zeigen(SEITE_UPDATE)

    def weiter(was: str):
        nonlocal getan
        stand.merken(was)
        getan += 1
        n = sum(stand.ist(x) for x in namen)
        rest = (time.monotonic() - ab) / getan * (gesamt - n)
        sagen(f"{100 * n // gesamt:3d} %  {was}, noch etwa {max(1, round(rest / 60))} min, {d.wiederholt} wiederholt")

    namen = [f"Block {k}" for k, _ in icons] + [f"Seite {k}" for k, _ in seiten] + [f"Tabelle {k}" for k, _ in tabellen]
    for k, b in icons:
        if stand.ist(f"Block {k}"):
            continue
        for versuch in range(3):
            d.block_schreiben(k, b)
            if k // 8 < LESBAR_AB:
                break
            stellen = [(0, 240), (BLOCK // 2 & ~1, 240), (BLOCK - 240, 240)]
            if d.block_lesen(k, stellen) == [b[o:o + n] for o, n in stellen]:
                break
            d.wiederholt += 1
        else:
            raise Fehler(f"Block {k} steht nicht richtig im Display")
        weiter(f"Block {k}")
    for k, b in seiten:
        if not stand.ist(f"Seite {k}"):
            d.seite_schreiben(k, jpeg(b, untertastung))
            weiter(f"Seite {k}")
    # Ab hier passt der alte Satz nicht mehr ganz: die Tabellen immer alle, auch beim zweiten Anlauf
    for k, b in tabellen:
        d.block_schreiben(k, b)
        weiter(f"Tabelle {k}")
    d.neustart()
    d.esp.roh(b"")
    sagen("Fertig, das Display hat neu gestartet")


def kennung(satz: dict[str, bytes]) -> str:
    return hashlib.sha256(b"".join(k.encode() + satz[k] for k in sorted(satz))).hexdigest()[:16]


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("befehl", choices=["lesen", "abgleich", "probe", "plan", "flashen"])
    p.add_argument("alt", nargs="?", type=Path)
    p.add_argument("neu", nargs="?", type=Path)
    p.add_argument("--esp", default="rocket.local")
    p.add_argument("--fenster", type=int, default=3, choices=[1, 2, 3, 4])
    p.add_argument("--jpeg", default="444", choices=["444", "420"], help="420, falls eine Seite falsch aussieht")
    p.add_argument("--ablage", type=Path, default=WURZEL / "firmware/dwin/auf_dem_display", help="nach dem Erfolg liegt hier der Satz des Displays")
    a = p.parse_args()
    esp = Esp(a.esp)
    d = Display(esp, a.fenster)
    try:
        if a.befehl in ("plan", "flashen"):
            if not a.alt or not a.neu:
                p.error("Es fehlen der Satz auf dem Display und der neue Satz")
            alt = satz_lesen(a.alt)
            neu = du.umpacken(a.alt, a.neu)
            du.pruefen(a.neu, neu)
            icons, seiten, tabellen = planen(alt, neu)
            print(f"{len(icons)} Blöcke Icons, Seiten {[k for k, _ in seiten]}, {len(tabellen)} Blöcke Tabellen, grob {round((len(icons) + len(tabellen)) * 6 / 60)} min")
            if a.befehl == "plan":
                return 0
        try:
            if a.befehl == "flashen":
                flashen(d, alt, neu, Stand(Path(__file__).with_name("stand.json"), kennung(neu)), {"444": 0, "420": 2}[a.jpeg])
                a.ablage.mkdir(parents=True, exist_ok=True)
                for f in a.ablage.iterdir():
                    if f.name not in neu:
                        f.unlink()
                for name, b in neu.items():
                    (a.ablage / name).write_bytes(b)
                return 0
            print("Version", d.worte_lesen(0x0F, 1).hex(), "Einstellung", d.worte_lesen(0x80, 2).hex(), "Seite", d.worte_lesen(0x14, 1).hex())
            if a.befehl == "abgleich":
                if not a.alt:
                    p.error("Es fehlt der Satz, der auf dem Display liegen soll")
                print(abgleich(d, satz_lesen(a.alt), 24), "Stellen verglichen, der Satz stimmt")
            if a.befehl == "probe":
                probe(d)
                print("Probeblock geschrieben und richtig zurückgelesen")
        finally:
            if a.befehl != "plan":
                esp.roh(b"")
    except Fehler as e:
        print(f"Abgebrochen: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
