"""Liest die Mitschnitte der TFT-Leitung für den Satz direkt an der Rocket-Hauptplatine.

Zwei Arten von Mitschnitten:
  usb_*.log   jeder DGUS-Rahmen mit Rohbytes. Gleiche Rahmen derselben Art und VP stehen nur einmal
              da, ein fehlender Rahmen heißt also „wie zuletzt“.
  wlan_*.log  nur Änderungen: „VP 1011 M→D: 03FD → 0400“,
              „letzte_taste = {…}“, „maschine.seite = 4“, Marken.

Genutzt von firmware/dwin/dwin_rocket_bau.py (Vorschau mit
Werten eines Mitschnitt-Zeitpunkts). Ohne Code aus den Bau-Werkzeugen.
"""
from __future__ import annotations

import json
import re
from dataclasses import dataclass, field
from pathlib import Path

PROJEKT = Path(__file__).resolve().parent.parent.parent
ORDNER = PROJEKT / "lauscher" / "mitschnitte"

VP_TASTE = 0x1000
VP_SEITE = 0x1001
VP_SEITE_WECHSELN = 0x0084

_USB = re.compile(r"^(\d\d:\d\d:\d\d) \[(\d+) ms\] (M→D|D→M) RAHMEN \d+ B: ([0-9A-F ]+?)(?: \||$)")
_WLAN_VP = re.compile(r"^(\d\d:\d\d:\d\d) VP ([0-9A-F]{4}) (?:M→D|D→M|D↔M|None): (.*?) → (.*?)  \[")
_WLAN_TASTE = re.compile(r"^(\d\d:\d\d:\d\d) letzte_taste = (\{.*\})")
_MARKE = re.compile(r"^(\d\d:\d\d:\d\d) # MARKE (.*)")


@dataclass
class Rahmen:
    zeit: str
    richtung: str           # "M→D" oder "D→M"
    befehl: int             # 0x82 schreiben, 0x83 lesen bzw. Daten
    vp: int | None
    worte: list[int]        # bei 0x83 M→D leer (Leseanfrage)


def _worte(hexteil: str) -> list[int]:
    return [int(hexteil[i:i + 4], 16) for i in range(0, len(hexteil), 4)]


def usb_rahmen(pfad: Path):
    """Alle vollständigen DGUS-Rahmen eines USB-Mitschnitts (Rohbytes ausgewertet, gekürzte Rahmen „…“ übergangen)."""
    for zeile in pfad.read_text(encoding="utf-8", errors="replace").splitlines():
        m = _USB.match(zeile)
        if not m or "…" in zeile.split("|")[0]:
            continue
        b = bytes(int(x, 16) for x in m.group(4).split())
        if len(b) < 6 or b[0:2] != b"\x5a\xa5" or b[2] != len(b) - 3:
            continue
        befehl, rumpf = b[3], b[4:-2]            # ohne CRC
        if befehl == 0x82 and rumpf == b"\x4f\x4b":
            continue                              # „OK“ des Displays
        vp = int.from_bytes(rumpf[0:2], "big")
        if befehl == 0x82:
            worte = _worte(rumpf[2:].hex())
        elif befehl == 0x83 and m.group(3) == "D→M":
            worte = _worte(rumpf[3:].hex())
        else:
            worte = []
        yield Rahmen(m.group(1), m.group(3), befehl, vp, worte)


_USB_RAHMEN = re.compile(r"^(\d\d:\d\d:\d\d) \[\d+ ms\] (?:M→D|D→M) RAHMEN \d+ B: ((?:[0-9A-F]{2} ?)+)")
_WLAN_KOPF = re.compile(r"^(\d\d:\d\d:\d\d) VP ([0-9A-F]{4}) [^:]+: (.*?) → (.*?)  \[")


def beruehrte_vps(ordner: Path = ORDNER) -> dict[int, str]:
    """Jede VP, die in einem Mitschnitt geschrieben, gelesen oder gemeldet wird → erster Beleg. Aus dem Kopf jedes
    Rahmens (Befehl, VP, Länge), deshalb zählen auch die gekürzten („…“), die usb_rahmen übergeht."""
    erg: dict[int, str] = {}
    for pfad in sorted(ordner.glob("usb_*.log")):
        for zeile in pfad.read_text(encoding="utf-8", errors="replace").splitlines():
            m = _USB_RAHMEN.match(zeile)
            b = bytes(int(x, 16) for x in m.group(2).split()) if m else b""
            if len(b) < 7 or b[:2] != b"\x5a\xa5" or b[3] not in (0x82, 0x83) or b[4:6] == b"\x4f\x4b":
                continue
            n = b[6] if b[3] == 0x83 else (b[2] - 5) // 2      # Länge zählt Befehl, VP und CRC mit
            for vp in range(int.from_bytes(b[4:6], "big"), int.from_bytes(b[4:6], "big") + n):
                erg.setdefault(vp, f"{pfad.name} {m.group(1)}")
    for pfad in sorted(ordner.glob("wlan_*.log")):
        for zeile in pfad.read_text(encoding="utf-8").splitlines():
            if m := _WLAN_KOPF.match(zeile):
                n = max(1, *(len(re.findall(r"\b[0-9A-F]{4}\b", teil)) for teil in m.group(3, 4)))
                for vp in range(int(m.group(2), 16), int(m.group(2), 16) + n):
                    erg.setdefault(vp, f"{pfad.name} {m.group(1)}")
    return erg


@dataclass
class Auswertung:
    tasten: dict = field(default_factory=dict)        # (Code, Seite) → Beleg
    seiten: dict = field(default_factory=dict)        # Seite → Beleg (0084 oder VP 1001)
    selbst: dict = field(default_factory=dict)        # (von, nach) → Beleg: Display wechselt selbst und meldet 1001
    werte: dict = field(default_factory=dict)         # VP → {Wert: Beleg}


def _beleg(d: dict, schluessel, text: str):
    d.setdefault(schluessel, text)


def auswerten(ordner: Path = ORDNER) -> Auswertung:
    a = Auswertung()
    for pfad in sorted(ordner.glob("usb_*.log")):
        seite = None          # zuletzt vom Display gemeldete Seite
        m_seite = None        # zuletzt von der Maschine gesetzte Seite (0084 oder VP 1001 im Block ab 1000)
        for r in usb_rahmen(pfad):
            beleg = f"{pfad.name} {r.zeit}"
            if r.vp is None or not r.worte:
                continue
            for i, w in enumerate(r.worte):
                a.werte.setdefault(r.vp + i, {}).setdefault(w, beleg)
            if r.richtung == "M→D" and r.vp == VP_SEITE_WECHSELN and len(r.worte) >= 2 and r.worte[0] == 0x5A01:
                _beleg(a.seiten, r.worte[1], beleg + " (0084)")
                m_seite = r.worte[1]
            if r.vp <= VP_SEITE < r.vp + len(r.worte):
                p = r.worte[VP_SEITE - r.vp]
                _beleg(a.seiten, p, beleg + " (VP 1001)")
                if r.richtung == "M→D":
                    m_seite = p
            if r.richtung == "D→M" and r.vp == VP_TASTE and len(r.worte) >= 2:
                code, p = r.worte[0], r.worte[1]
                if code:
                    _beleg(a.tasten, (code, p), beleg)
                # Seite ohne Zutun der Maschine gewechselt: Wechsel durch das Display (Touch mit Folgeseite)
                if seite is not None and p != seite and p != m_seite:
                    _beleg(a.selbst, (seite, p), beleg)
                seite = p
    for pfad in sorted(ordner.glob("wlan_*.log")):
        for zeile in pfad.read_text(encoding="utf-8").splitlines():
            m = _WLAN_TASTE.match(zeile)
            if m:
                j = json.loads(m.group(2))
                _beleg(a.tasten, (j["code"], j["seite"]), f"{pfad.name} {m.group(1)}")
                continue
            m = _WLAN_VP.match(zeile)
            if not m:
                continue
            vp = int(m.group(2), 16)
            for teil in (m.group(3), m.group(4)):
                if not re.fullmatch(r"[0-9A-F]{4}( [0-9A-F]{4})*", teil.strip()):
                    continue                     # „(Start)“ oder leer (Wert unbekannt)
                for i, w in enumerate(int(x, 16) for x in teil.split()):
                    a.werte.setdefault(vp + i, {}).setdefault(w, f"{pfad.name} {m.group(1)}")
                if vp == VP_SEITE:
                    _beleg(a.seiten, int(teil.split()[0], 16), f"{pfad.name} {m.group(1)} (VP 1001)")
                if vp == VP_SEITE_WECHSELN and int(teil.split()[0], 16) == 0x5A01:
                    _beleg(a.seiten, int(teil.split()[1], 16), f"{pfad.name} {m.group(1)} (0084)")
    return a


def zustand(datei: str, zeit: str, ordner: Path = ORDNER) -> tuple[dict[int, int], int | None]:
    """VP-Speicher des Displays und Seite zum Zeitpunkt zeit (HH:MM:SS) eines Mitschnitts, nach allem bis dahin."""
    pfad = ordner / datei
    vps: dict[int, int] = {}
    seite = None
    if not pfad.is_file():      # ohne Mitschnitt: Vorschau ohne Werte
        return vps, seite
    if datei.startswith("usb_"):
        for r in usb_rahmen(pfad):
            if r.zeit > zeit:
                break
            if r.vp is None or not r.worte:
                continue
            if r.vp == VP_SEITE_WECHSELN and len(r.worte) >= 2:
                seite = r.worte[1]
                continue
            for i, w in enumerate(r.worte):
                vps[r.vp + i] = w
            if r.vp <= VP_SEITE < r.vp + len(r.worte):
                seite = vps[VP_SEITE]
    else:
        for zeile in pfad.read_text(encoding="utf-8").splitlines():
            m = _WLAN_VP.match(zeile)
            if not m:
                continue
            if m.group(1) > zeit:
                break
            neu = m.group(4).strip()
            if not re.fullmatch(r"[0-9A-F]{4}( [0-9A-F]{4})*", neu):
                continue
            vp = int(m.group(2), 16)
            worte = [int(x, 16) for x in neu.split()]
            if vp == VP_SEITE_WECHSELN:
                continue
            for i, w in enumerate(worte):
                vps[vp + i] = w
            if vp == VP_SEITE:
                seite = worte[0]
    return vps, seite


def marken(ordner: Path = ORDNER) -> list[tuple[str, str, str]]:
    """(Datei, Zeit, Text) aller Marken der WLAN-Mitschnitte."""
    erg = []
    for pfad in sorted(ordner.glob("wlan_*.log")):
        for zeile in pfad.read_text(encoding="utf-8").splitlines():
            m = _MARKE.match(zeile)
            if m:
                erg.append((pfad.name, m.group(1), m.group(2)))
    return erg
