"""Linien-Symbole der Oberfläche A und ein kleiner
SVG-Zeichner für Pillow. Er kann genau das, was diese Symbole brauchen: <path d> mit M L H V C S A Z (groß und klein),
<circle> und <rect rx>. Gezeichnet wird ohne Füllung als Strich mit runden Enden und Ecken, wie im Entwurf
(viewBox 0 0 24 24, stroke-linecap/-linejoin round).
"""
from __future__ import annotations

import math
import re

from PIL import ImageDraw

SYMBOLE = {
    # Siebträger mit Sieb und Griff: die Taste „Shots“
    "siebtraeger": '<path d="M3.5 8.5h11v2.5a5.5 5.5 0 0 1-11 0V8.5z"/><path d="M14.5 10h7M7 19.5h4"/>',
    "weiter_links": '<path d="M14.5 5.5L8 12l6.5 6.5"/>',
    "stern": '<path d="M12 3.5l2.6 5.3 5.9.9-4.25 4.1 1 5.85L12 16.9l-5.25 2.75 1-5.85L3.5 9.7l5.9-.9L12 3.5z"/>',
    "stern_voll": '<path d="M12 3.5l2.6 5.3 5.9.9-4.25 4.1 1 5.85L12 16.9l-5.25 2.75 1-5.85L3.5 9.7l5.9-.9L12 3.5z"/>',
    "flame": '<path d="M12 2.5c.8 3.3 5.6 5.4 5.6 10.6a5.6 5.6 0 0 1-11.2 0c0-2.2 1-3.6 2.2-4.8.1 2 .9 3 2 3.2'
             'C10 8.6 10.3 5.2 12 2.5z"/>',
    "cup": '<path d="M4.5 9h11v4.6a4.2 4.2 0 0 1-4.2 4.2H8.7a4.2 4.2 0 0 1-4.2-4.2V9z"/>'
           '<path d="M15.5 10.2h1.6a2.3 2.3 0 0 1 0 4.6h-1.9M8 3.8v2.4M12 3.8v2.4"/>',
    # Tasse auf Untertasse ohne Dampfstriche (Standby des T5, der Dampf ist dort eigene Linien; eigene Ergänzung)
    "tasse": '<path d="M4.5 9h11v4.6a4.2 4.2 0 0 1-4.2 4.2H8.7a4.2 4.2 0 0 1-4.2-4.2V9z"/>'
             '<path d="M15.5 10.2h1.6a2.3 2.3 0 0 1 0 4.6h-1.9M3 20.3h14"/>',
    "moon":'<path d="M19.5 14.5A8 8 0 1 1 9.5 4.5a6.3 6.3 0 0 0 10 10z"/>',
    "power": '<path d="M12 3.5v8M7 6.6a7.5 7.5 0 1 0 10 0"/>',
    # Handkaffeemühle mit Kurbel (eigene Zeichnung)
    "muehle": '<path d="M11.5 7.5V3h6M7.5 11.5a4.5 4.5 0 0 1 9 0M4 11.5h16M5.5 11.5v10h13v-10M10 16.5h4"/>',
    # Küchenwaage: Teller, Gehäuse und Zeiger (eigene Zeichnung)
    "waage": '<path d="M4 5h16M12 5v4M6.2 9h11.6l2 11.5H4.2zM12 16.2l1.8-2.4"/><path d="M8.3 16.2a3.7 3.7 0 0 1 7.4 0"/>',
    "warn": '<path d="M12 3.5l9.5 16.5h-19z"/><path d="M12 10v4.5M12 17.2v.1"/>',
    "thermo": '<path d="M10 14.5V5a2 2 0 0 1 4 0v9.5a4 4 0 1 1-4 0z"/><path d="M12 8v8"/>',
    "werkzeug": '<path d="M14.6 6.4a4.6 4.6 0 0 0-5.9 5.8l-4.9 4.9a2 2 0 0 0 2.9 2.9l4.9-4.9a4.6 4.6 0 0 0 5.8-5.9l-2.9 2.9-2.6-.7-.7-2.6z"/>',
    "info": '<circle cx="12" cy="12" r="8.5"/><path d="M12 11v5.5M12 7.8v.1"/>',
    "link": '<path d="M10 14a4 4 0 0 0 5.7 0l3-3a4 4 0 0 0-5.7-5.7l-1 1M14 10a4 4 0 0 0-5.7 0l-3 3a4 4 0 0 0 '
            '5.7 5.7l1-1"/>',
    # Verbindung getrennt: die Glieder aus „link“ auseinander, dazu ein Schrägstrich (eigene Ergänzung)
    "unlink": '<path d="M13.4 6.3l.6-.6a4 4 0 0 1 5.7 5.7l-1.7 1.7M10.6 17.7l-.6.6a4 4 0 0 1-5.7-5.7l1.7-1.7"/>'
              '<path d="M4 4l16 16"/>',
    "plus": '<path d="M12 5v14M5 12h14"/>',
    "minus": '<path d="M5 12h14"/>',
    "check": '<path d="M5 12.5l4.5 4.5L19 7.5"/>',
    # Schloss (eigene Ergänzung im selben Strichstil)
    "lock": '<rect x="5.5" y="10.5" width="13" height="9.5" rx="2"/><path d="M8.5 10.5V8a3.5 3.5 0 0 1 7 0v2.5"/>',
    # Für den Satz direkt an der Rocket-Hauptplatine (Menü der Rocket, eigene Ergänzungen im selben Strichstil)
    "zurueck": '<path d="M19 12H5.5M11 6l-6 6 6 6"/>',
    "weiter": '<path d="M9.5 5.5L16 12l-6.5 6.5"/>',
    "menue": '<path d="M4.5 7h15M4.5 12h15M4.5 17h15"/>',
    "kopieren": '<rect x="8.5" y="8.5" width="11" height="11" rx="2"/>'
                '<path d="M15.5 8.5v-2a2 2 0 0 0-2-2h-7a2 2 0 0 0-2 2v7a2 2 0 0 0 2 2h2"/>',
    "kalender": '<rect x="4" y="5.5" width="16" height="14.5" rx="2.5"/><path d="M4 10.5h16M8.5 3.5v4M15.5 3.5v4"/>',
    "uhr": '<circle cx="12" cy="12" r="8.5"/><path d="M12 7.5V12l3 2"/>',
    "stoppuhr": '<circle cx="12" cy="13.5" r="7.5"/><path d="M12 9.5v4M9.8 2.8h4.4M12 2.8V6M17.6 7.6l1.4-1.4"/>',
    "vorbruehen": '<path d="M4.5 4.5h15v3a3.5 3.5 0 0 1-3.5 3.5H8a3.5 3.5 0 0 1-3.5-3.5z"/><path d="M8.5 14.5v2M12 16.5v3M15.5 14.5v2"/>',
    "tropfen": '<path d="M12 3.5c3 4 6 7.2 6 10.5a6 6 0 0 1-12 0c0-3.3 3-6.5 6-10.5z"/>',
    "sonne": '<circle cx="12" cy="12" r="4"/><path d="M12 2.5v2.5M12 19v2.5M2.5 12H5M19 12h2.5M5.3 5.3l1.8 1.8'
             'M16.9 16.9l1.8 1.8M5.3 18.7l1.8-1.8M16.9 7.1l1.8-1.8"/>',
    "globus": '<circle cx="12" cy="12" r="8.5"/><path d="M3.5 12h17M12 3.5c2.4 2.4 3.6 5.2 3.6 8.5s-1.2 6.1-3.6 8.5'
              'c-2.4-2.4-3.6-5.2-3.6-8.5s1.2-6.1 3.6-8.5z"/>',
    "blatt": '<path d="M5.5 18.5c0-7.5 4.8-12.6 13.5-13 .4 8.6-4.8 13-13.5 13z"/><path d="M5.5 18.5c2.8-3.8 5.8-6.2 8.8-7.8"/>',
    # Für den Satz der eigenen Software (protokoll/dwin_rocket_eigen.yaml): WLAN, WLAN getrennt, Einrichtung, Update
    # Bildschirm auf Fuß (Menüzeile „Anzeigen“)
    "anzeige": '<rect x="3" y="4.5" width="18" height="12.5" rx="2.5"/><path d="M8.5 20.5h7M12 17v3.5"/>',
    "wlan": '<path d="M2.8 9.2a13 13 0 0 1 18.4 0M6.2 12.9a8.2 8.2 0 0 1 11.6 0M9.4 16.4a3.7 3.7 0 0 1 5.2 0M12 19.6v.1"/>',
    "wlan_aus": '<path d="M2.8 9.2a13 13 0 0 1 2.6 -2.1M9.6 5.7a13 13 0 0 1 11.6 3.5M6.2 12.9a8.2 8.2 0 0 1 3 -1.9'
                'M15 11.1a8.2 8.2 0 0 1 2.8 1.8M9.4 16.4a3.7 3.7 0 0 1 5.2 0M12 19.6v.1M4.5 3.5l15 15"/>',
    "regler": '<path d="M4 7h7.5M16.5 7H20M4 17h3.5M12.5 17H20"/><circle cx="14" cy="7" r="2.5"/><circle cx="10" cy="17" r="2.5"/>',
    # Rückspülen: Hebel hoch, Hebel runter
    "hoch": '<path d="M12 20V4.5M5 11.5l7-7 7 7"/>',
    "runter": '<path d="M12 4v15.5M5 12.5l7 7 7-7"/>',
    "erneuern": '<path d="M4.4 10.5a7.8 7.8 0 0 1 14.2 -2.6M19.6 13.5a7.8 7.8 0 0 1 -14.2 2.6M18.9 3.6v4.6h-4.6M5.1 20.4v-4.6h4.6"/>',
}

_ZAHL = r"[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?"


def _zahlen(text: str) -> list[float]:
    return [float(z) for z in re.findall(_ZAHL, text)]


def _bogen(p0, rx, ry, phi, gross, sweep, p1, schritte_je_rad=10):
    """Elliptischer Bogen nach SVG 1.1 (Anhang F.6.5) als Punktfolge ohne den Startpunkt."""
    x1, y1 = p0
    x2, y2 = p1
    if rx == 0 or ry == 0 or (x1 == x2 and y1 == y2):
        return [p1]
    rx, ry = abs(rx), abs(ry)
    c, s = math.cos(math.radians(phi)), math.sin(math.radians(phi))
    dx, dy = (x1 - x2) / 2, (y1 - y2) / 2
    xs, ys = c * dx + s * dy, -s * dx + c * dy
    lam = (xs * xs) / (rx * rx) + (ys * ys) / (ry * ry)
    if lam > 1:
        rx, ry = rx * math.sqrt(lam), ry * math.sqrt(lam)
    zaehler = rx * rx * ry * ry - rx * rx * ys * ys - ry * ry * xs * xs
    nenner = rx * rx * ys * ys + ry * ry * xs * xs
    f = math.sqrt(max(0.0, zaehler / nenner)) * (-1 if gross == sweep else 1)
    cxs, cys = f * rx * ys / ry, -f * ry * xs / rx
    cx, cy = c * cxs - s * cys + (x1 + x2) / 2, s * cxs + c * cys + (y1 + y2) / 2

    def winkel(ux, uy, vx, vy):
        w = math.atan2(ux * vy - uy * vx, ux * vx + uy * vy)
        return w

    t1 = winkel(1, 0, (xs - cxs) / rx, (ys - cys) / ry)
    dt = winkel((xs - cxs) / rx, (ys - cys) / ry, (-xs - cxs) / rx, (-ys - cys) / ry)
    if not sweep and dt > 0:
        dt -= 2 * math.pi
    elif sweep and dt < 0:
        dt += 2 * math.pi
    n = max(4, int(abs(dt) * schritte_je_rad))
    punkte = []
    for i in range(1, n + 1):
        t = t1 + dt * i / n
        ex, ey = rx * math.cos(t), ry * math.sin(t)
        punkte.append((c * ex - s * ey + cx, s * ex + c * ey + cy))
    return punkte


def _kubisch(p0, p1, p2, p3, n=16):
    erg = []
    for i in range(1, n + 1):
        t = i / n
        a, b, c_, d = (1 - t) ** 3, 3 * (1 - t) ** 2 * t, 3 * (1 - t) * t * t, t ** 3
        erg.append((a * p0[0] + b * p1[0] + c_ * p2[0] + d * p3[0], a * p0[1] + b * p1[1] + c_ * p2[1] + d * p3[1]))
    return erg


def pfad_linien(d: str) -> list[tuple[list[tuple[float, float]], bool]]:
    """Zerlegt ein SVG-„d“ in Linienzüge (Punkte, geschlossen)."""
    teile = re.findall(r"([MmLlHhVvCcSsAaZz])([^MmLlHhVvCcSsAaZz]*)", d)
    zuege: list[tuple[list, bool]] = []
    akt: list = []
    x = y = 0.0
    start = (0.0, 0.0)
    letzte_kontrolle = None
    for cmd, arg in teile:
        z = _zahlen(arg)
        rel = cmd.islower()
        c = cmd.upper()
        if c == "Z":
            if akt:
                zuege.append((akt, True))
            akt = []
            x, y = start
            letzte_kontrolle = None
            continue
        if c == "M":
            if akt:
                zuege.append((akt, False))
            for i in range(0, len(z), 2):
                nx, ny = (x + z[i], y + z[i + 1]) if rel else (z[i], z[i + 1])
                if i == 0:
                    akt = [(nx, ny)]
                    start = (nx, ny)
                else:
                    akt.append((nx, ny))
                x, y = nx, ny
            letzte_kontrolle = None
        elif c == "L":
            for i in range(0, len(z), 2):
                x, y = (x + z[i], y + z[i + 1]) if rel else (z[i], z[i + 1])
                akt.append((x, y))
            letzte_kontrolle = None
        elif c == "H":
            for v in z:
                x = x + v if rel else v
                akt.append((x, y))
            letzte_kontrolle = None
        elif c == "V":
            for v in z:
                y = y + v if rel else v
                akt.append((x, y))
            letzte_kontrolle = None
        elif c == "C":
            for i in range(0, len(z), 6):
                p = z[i:i + 6]
                if rel:
                    p = [p[0] + x, p[1] + y, p[2] + x, p[3] + y, p[4] + x, p[5] + y]
                akt.extend(_kubisch((x, y), (p[0], p[1]), (p[2], p[3]), (p[4], p[5])))
                letzte_kontrolle = (p[2], p[3])
                x, y = p[4], p[5]
        elif c == "S":
            for i in range(0, len(z), 4):
                p = z[i:i + 4]
                if rel:
                    p = [p[0] + x, p[1] + y, p[2] + x, p[3] + y]
                k1 = (2 * x - letzte_kontrolle[0], 2 * y - letzte_kontrolle[1]) if letzte_kontrolle else (x, y)
                akt.extend(_kubisch((x, y), k1, (p[0], p[1]), (p[2], p[3])))
                letzte_kontrolle = (p[0], p[1])
                x, y = p[2], p[3]
        elif c == "A":
            # Flaggen dürfen ohne Trennzeichen stehen („0 0 1-11.2 0“ ist eindeutig, „011“ hier nicht nötig)
            for i in range(0, len(z), 7):
                rx, ry, phi, fa, fs, ex, ey = z[i:i + 7]
                if rel:
                    ex, ey = ex + x, ey + y
                akt.extend(_bogen((x, y), rx, ry, phi, int(fa), int(fs), (ex, ey)))
                x, y = ex, ey
            letzte_kontrolle = None
    if akt:
        zuege.append((akt, False))
    return zuege


def _attr(teil: str, name: str) -> float:
    m = re.search(rf'\b{name}="({_ZAHL})"', teil)
    return float(m.group(1)) if m else 0.0


def symbol_linien(name: str) -> list[tuple[list[tuple[float, float]], bool]]:
    quelle = SYMBOLE[name]
    zuege = []
    for teil in re.findall(r"<(?:path|circle|rect)[^>]*>", quelle):
        if teil.startswith("<path"):
            zuege += pfad_linien(re.search(r'd="([^"]+)"', teil).group(1))
        elif teil.startswith("<circle"):
            cx, cy, r = _attr(teil, "cx"), _attr(teil, "cy"), _attr(teil, "r")
            n = 48
            zuege.append(([(cx + r * math.cos(2 * math.pi * i / n), cy + r * math.sin(2 * math.pi * i / n))
                           for i in range(n)], True))
        else:
            x, y, w, h, rx = (_attr(teil, k) for k in ("x", "y", "width", "height", "rx"))
            p = [(x + rx, y), (x + w - rx, y)]
            p += _bogen(p[-1], rx, rx, 0, 0, 1, (x + w, y + rx))
            p.append((x + w, y + h - rx))
            p += _bogen(p[-1], rx, rx, 0, 0, 1, (x + w - rx, y + h))
            p.append((x + rx, y + h))
            p += _bogen(p[-1], rx, rx, 0, 0, 1, (x, y + h - rx))
            p.append((x, y + rx))
            p += _bogen(p[-1], rx, rx, 0, 0, 1, (x + rx, y))
            zuege.append((p, True))
    return zuege


def zeichnen(d: ImageDraw.ImageDraw, name: str, x: float, y: float, groesse: float, farbe, strich: float = 1.8):
    """Symbol name mit linker oberer Ecke (x, y) und Kantenlänge groesse (alles in Pixeln des Zielbilds)."""
    m = groesse / 24.0
    breite = max(1, round(strich * m))
    r = breite / 2
    for punkte, zu in symbol_linien(name):
        p = [(x + px * m, y + py * m) for px, py in punkte]
        if zu:
            p = p + [p[0]]
        if len(p) == 1:
            p = p * 2
        if name.endswith("_voll"):
            d.polygon(p, fill=farbe)
        d.line(p, fill=farbe, width=breite, joint="curve")
        for px, py in (p[0], p[-1]):   # runde Enden
            d.ellipse((px - r, py - r, px + r, py + r), fill=farbe)
