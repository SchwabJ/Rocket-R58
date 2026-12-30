#!/usr/bin/env python3
"""Großes Display der Rocket über den ESP neu bespielen, ohne SD-Karte und ohne Aufschrauben.

    display_update.py lesen                       Version und Seite des Displays
    display_update.py abgleich <auf dem Display>  nur lesen: Liegt dieser Satz auf dem Display?
    display_update.py probe                       einen Block in unbenutzten Speicher schreiben und zurücklesen
    display_update.py plan  <auf dem Display> <neuer Satz>     was übertragen würde
    display_update.py flashen <auf dem Display> <neuer Satz>   umpacken, übertragen, prüfen, neu starten
    display_update.py seite <auf dem Display> --nr 50          ein Seitenbild noch einmal schreiben und 20 s zeigen
    display_update.py tabelle <auf dem Display> <Ersatzsatz>   nur 14ShowFile.bin tauschen, bei Bedarf auch die Schrift

Weg: Mac → POST /api/v1/platine/anzeige/roh → Hauptplatine im Roh-Modus (ab 1.8) → Display (firmware/original/LIESMICH.md, „Display über den
ESP bespielen“). Die Maschine muss in Standby sein, solange ist jeder Ausgang aus.

Ablauf: Neue Icons zuerst, sie liegen in freiem Speicher (firmware/dwin/dwin_umpacken.py). Dann die Seitenbilder, zuletzt 14ShowFile und
13TouchFile, danach startet das Display neu. Bricht es vorher ab, läuft der alte Satz weiter. Noch einmal gestartet macht es dort weiter, wo es
war (stand.json). Ist der Speicher voll, wird eine Icon-Datei freigeräumt: Dann zeigt der alte Satz bis dahin einzelne falsche Bilder. Notweg bleibt die SD-Karte.

Die Zeichen der Laufzeittexte (23_glyphen.BIN, firmware/dwin/glyphen.py) gehen mit den Icons mit. Zurücklesen lassen sie sich nicht, deshalb
wird vor dem Schreiben geprüft, ob sie richtig im RAM des Displays stehen. „tabelle“ prüft auch 14ShowFile.bin so."""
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

sys.path.insert(0, str(Path(__file__).resolve().parent))
import jpeg_symbole  # noqa: E402

BLOCK = 32 * 1024                    # so viel schreibt ein Auftrag
PUFFER = 0x8000                      # VP-Bereich des Displays für die Daten
LESEPUFFER = 0xC000
WORTE = 58                           # je Rahmen, dann sind es 124 Byte: eine Nachricht an die Hauptplatine
PORTION = 300                        # Rahmen je Anfrage, 37 KB: Der ESP nimmt höchstens 40.000 Byte (anzeige_roh.c)
PROBE_BLOCK = 127 * 8 + 7            # letzter Block vor dem Audio-Bereich, kein Satz benutzt ihn
LESBAR_AB = 0x40                     # erst ab dieser Datei liest das Display seinen Flash zurück
SCHRIFT = 23                         # Datei mit den Zeichen der Laufzeittexte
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

    def __init__(self, adresse: str, port: int = 80, geduld: float = 60, pause: float = 1):
        self.adresse, self.port, self.geduld, self.pause = adresse, port, geduld, pause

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
                time.sleep(self.pause)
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
            time.sleep(self.pause)           # Funkloch oder die Leitung war kurz belegt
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

    def _puffer_fuellen(self, daten: bytes, was: str):
        """In den Puffer schreiben und nachsehen, bis er stimmt, höchstens drei Mal"""
        for _ in range(3):
            self.worte_schreiben(PUFFER, daten)
            if self.puffer_pruefen(PUFFER, daten):
                return
            self.wiederholt += 1
        raise Fehler(f"{was} kommt nicht richtig im Display an")

    def block_schreiben(self, nr: int, daten: bytes, geprueft: bool = False):
        """geprueft: für Blöcke, die das Display später nicht zurückliest. Ohne richtigen Puffer wird nichts geschrieben"""
        daten = daten.ljust(BLOCK, b"\xff")
        if geprueft:
            self._puffer_fuellen(daten, f"Block {nr}")
        else:
            self.worte_schreiben(PUFFER, daten)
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

    def puffer_pruefen(self, vp: int, daten: bytes) -> bool:
        """Steht im RAM wirklich, was geschickt wurde? Seitenbilder liest das Display später nicht mehr aus dem Flash zurück, und ein
        falsches Byte verschiebt im JPEG alles, was danach kommt (Seite 50 am, trotz OK auf jeden Rahmen)"""
        daten += bytes(len(daten) % 2)
        return all(self.worte_lesen(vp + o // 2, len(daten[o:o + 240]) // 2) == daten[o:o + 240] for o in range(0, len(daten), 240))

    def seite_schreiben(self, nr: int, jpeg: bytes):
        self._puffer_fuellen(jpeg, f"Seite {nr}")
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
def jpeg(bmp: bytes, untertastung: int = 2) -> bytes:
    """JPEG für das Display, nur mit Symbolen, die es richtig entpackt (jpeg_symbole.py). Dieselbe Regel steht in n_seitenbild.c"""
    return jpeg_symbole.entschaerfen(jpeg_roh(bmp, untertastung))


def jpeg_roh(bmp: bytes, untertastung: int = 2) -> bytes:
    """Das Display rechnet auf RGB565. Jede Farbe kommt vorher in die Mitte ihrer Stufe, sonst kippt sie durch das JPEG in die nächste, und die
    Icons (sie sind exakt) hätten einen sichtbaren Rand.
    4:2:0 mit Güte 95: Mit 4:4:4 und Güte 98 packte das Display Seite 50 falsch aus (ab Zeile 88 verschoben und grün, jedes Mal an derselben
    Stelle, Daten im RAM geprüft richtig). Am Glas verglichen."""
    from PIL import Image  # noqa: PLC0415
    fuenf, sechs = [v >> 3 << 3 | 4 for v in range(256)], [v >> 2 << 2 | 2 for v in range(256)]
    im = Image.open(io.BytesIO(bmp)).convert("RGB").point(fuenf + sechs + fuenf)
    aus = io.BytesIO()
    im.save(aus, "JPEG", quality=95 if untertastung else 98, subsampling=untertastung, progressive=False, optimize=False)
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

    @staticmethod
    def vergessen(datei: Path, was: list[str]):
        """Diese Blöcke sind inzwischen anders beschrieben, zu welchem Ziel der Merkzettel auch gehört. Der Rest bleibt stehen"""
        try:
            d = json.loads(datei.read_text())
        except (OSError, ValueError):
            return
        d["fertig"] = {k: v for k, v in d.get("fertig", {}).items() if k not in was}
        datei.write_text(json.dumps(d))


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


def flashen(d: Display, alt: dict[str, bytes], neu: dict[str, bytes], stand: Stand, untertastung: int = 2, sagen=print):
    icons, seiten, tabellen = planen(alt, neu)
    gesamt, ab, getan = len(icons) + len(seiten) + len(tabellen), time.monotonic(), 0
    sagen(f"{len(icons)} Blöcke Icons und Schrift, {len(seiten)} Seitenbilder, {len(tabellen)} Tabellen")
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
            d.block_schreiben(k, b, geprueft=k // 8 < LESBAR_AB)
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


def tabelle_tauschen(d: Display, alt: dict[str, bytes], neu: dict[str, bytes], stand: Path | None = None, sagen=print) -> dict[str, bytes]:
    """Ersatzsatz aufspielen, der sich nur in 14ShowFile.bin unterscheidet, bei Bedarf auch in der Schrift. Rückgabe: der Satz, der danach
    auf dem Display liegt. Braucht der neue Satz die Schrift nicht mehr, bleibt sie liegen und steht deshalb weiter darin"""
    icons, seiten, tabellen = planen(alt, neu)
    andere = [f"Block {k}" for k, _ in icons if k // 8 != SCHRIFT] + [f"Seite {k}" for k, _ in seiten] + [f"Tabelle {k}" for k, _ in tabellen if k // 8 != 14]
    if andere:
        raise Fehler(f"Der Satz unterscheidet sich nicht nur in 14ShowFile.bin und der Schrift ({', '.join(andere[:4])}). Dafür ist „flashen“ da")
    if not icons and not tabellen:
        raise Fehler("Der Satz liegt schon auf dem Display, es gibt nichts zu tauschen")
    sagen(f"{len(icons)} Blöcke Schrift, {len(tabellen)} Blöcke Tabelle")
    sagen(f"{abgleich(d, alt)} Stellen verglichen, der Satz auf dem Display stimmt")
    d.seite_zeigen(SEITE_UPDATE)
    for k, b in icons + tabellen:
        if stand:
            Stand.vergessen(stand, [f"Block {k}"])
        d.block_schreiben(k, b, geprueft=True)
        sagen(f"Block {k} geschrieben, {d.wiederholt} wiederholt")
    d.neustart()
    d.esp.roh(b"")
    sagen("Fertig, das Display hat neu gestartet")
    return {**alt, **{n: b for n, b in neu.items() if n == "14ShowFile.bin" or (n.endswith(".BIN") and nummer(n) == SCHRIFT)}}


def ablegen(ordner: Path, satz: dict[str, bytes]):
    """Der Satz, der jetzt auf dem Display liegt"""
    ordner.mkdir(parents=True, exist_ok=True)
    for f in ordner.iterdir():
        if f.name not in satz:
            f.unlink()
    for name, b in satz.items():
        (ordner / name).write_bytes(b)


def kennung(satz: dict[str, bytes]) -> str:
    return hashlib.sha256(b"".join(k.encode() + satz[k] for k in sorted(satz))).hexdigest()[:16]


def main() -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(line_buffering=True)      # der Fortschritt soll gleich in der Datei zu lesen sein
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("befehl", choices=["lesen", "abgleich", "probe", "plan", "flashen", "seite", "tabelle"])
    p.add_argument("--nr", type=int, help="Seite für „seite“")
    p.add_argument("angaben", nargs="*", help="Satz auf dem Display und neuer Satz")
    p.add_argument("--esp", default="rocket.local")
    p.add_argument("--fenster", type=int, default=3, choices=[1, 2, 3, 4])
    p.add_argument("--jpeg", default="420", choices=["420", "444"], help="444 = feinere Farben, vom Display nicht immer richtig ausgepackt")
    p.add_argument("--ablage", type=Path, default=WURZEL / "firmware/dwin/auf_dem_display", help="nach dem Erfolg liegt hier der Satz des Displays")
    a = p.parse_args()
    if len(a.angaben) > 2:
        p.error("Zu viele Angaben")
    a.alt, a.neu = [Path(x) for x in a.angaben[:2]] + [None] * (2 - len(a.angaben[:2]))
    esp, merkzettel = Esp(a.esp), Path(__file__).with_name("stand.json")
    d = Display(esp, a.fenster)
    try:
        if a.befehl in ("plan", "flashen", "tabelle"):
            if not a.alt or not a.neu:
                p.error("Es fehlen der Satz auf dem Display und der neue Satz")
            alt = satz_lesen(a.alt)
            neu = du.umpacken(a.alt, a.neu)
            du.pruefen(a.neu, neu)
            icons, seiten, tabellen = planen(alt, neu)
            print(f"{len(icons)} Blöcke Icons und Schrift, Seiten {[k for k, _ in seiten]}, {len(tabellen)} Blöcke Tabellen, grob {round((len(icons) + len(tabellen)) * 6 / 60)} min")
            if a.befehl == "plan":
                return 0
        try:
            if a.befehl == "flashen":
                flashen(d, alt, neu, Stand(merkzettel, kennung(neu)), {"444": 0, "420": 2}[a.jpeg])
                ablegen(a.ablage, neu)
                return 0
            if a.befehl == "tabelle":
                ablegen(a.ablage, tabelle_tauschen(d, alt, neu, merkzettel))
                return 0
            print("Version", d.worte_lesen(0x0F, 1).hex(), "Einstellung", d.worte_lesen(0x80, 2).hex(), "Seite", d.worte_lesen(0x14, 1).hex())
            if a.befehl == "abgleich":
                if not a.alt:
                    p.error("Es fehlt der Satz, der auf dem Display liegen soll")
                print(abgleich(d, satz_lesen(a.alt), 24), "Stellen verglichen, der Satz stimmt")
            if a.befehl == "seite":
                bild = {nummer(n): b for n, b in satz_lesen(a.alt).items() if n.lower().endswith(".bmp")}.get(a.nr) if a.alt else None
                if bild is None:
                    p.error("Es fehlt der Satz oder die Seite (--nr)")
                j = jpeg(bild, {"444": 0, "420": 2}[a.jpeg])
                d.seite_schreiben(a.nr, j)
                d.seite_zeigen(a.nr)
                print(f"Seite {a.nr} geschrieben ({len(j)} Byte, {d.wiederholt} wiederholt), 20 s zu sehen")
                for _ in range(10):
                    time.sleep(2)
                    d.worte_lesen(0x14, 1)       # hält den Roh-Modus wach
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
