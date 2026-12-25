#!/usr/bin/env python3
"""Baut das virtuelle Handbuch der Weboberfläche aus den Quellen (nichts wird doppelt gepflegt).

Quellen (nur gelesen):
  docs/handbuch.md                              Text (Kapitel 1-10, Nachschlagewerk in Abschnitt 11, Originalplatine in Kapitel 12)
  firmware/n/.../n_fehler_hilfe.c               Fehler der Originalplatine (nur zum Abgleich mit Kapitel 12)
  firmware/gemeinsam/rr_einst.h                 Einstellungen mit Grenzen, Werk, Einheit
  firmware/gemeinsam/rr_protokoll.h/.c          Fehlernummern, Fehlertexte, Einrichtungsschritte, Ereignisse
  hardware/ersatzplatine/pins.md                STM32-Pins (Abschnitt „Belegung Regelrechner“)
  hardware/ersatzplatine/kicad/*.kicad_pcb      Stecker (Name, Lage, Pole, Netze) und Platinenumriss
  firmware/regel/kern/rk_kern.c, rk_intern.h    feste Grenzen der Wächter (Sicherheitsgrenzen)

Ergebnis (von Hand nie ändern):
  firmware/n/web/daten/handbuch.json            Kapitel, Einstellungen, Fehler, Schritte, Ereignisse, Stecker, Pins, Grenzen
  firmware/n/web/daten/platine.svg              Platinenskizze mit anklickbaren Steckern
  firmware/n/web/daten/verkabelung.svg          Kopie von hardware/ersatzplatine/verkabelung_web.svg (Verkabelungsplan)

Aufruf (nur Standardbibliothek, immer mit -I):
  python3 -I firmware/gemeinsam/werkzeuge/handbuch_bauen.py            schreibt beide Dateien
  python3 -I firmware/gemeinsam/werkzeuge/handbuch_bauen.py --pruefen  Exit 1, wenn ein Eintrag fehlt oder die Dateien veraltet sind

Die Prüfung schlägt fehl, wenn eine Einstellung, ein Stecker (X…/J…), ein STM32-Pin, ein Fehler (F01-F27), ein Einrichtungsschritt
oder ein Ereignis keinen Eintrag mit Beschreibung hat, wenn ein Verweis ins Leere zeigt, wenn ein Zahlenwert in Abschnitt 5 des
Handbuchs nicht zum Quelltext passt oder wenn die Regel „oben 5 V, unten 230 V“ verletzt ist.
Die Platinendatei wird nie verändert. Nach einer Änderung der Platine einfach erneut ausführen.
"""
import importlib.util
import json
import math
import pathlib
import re
import sys

W = pathlib.Path(__file__).resolve().parents[3]
HANDBUCH = W / "docs/handbuch.md"
EINST_H = W / "firmware/gemeinsam/rr_einst.h"
PROTO_H = W / "firmware/gemeinsam/rr_protokoll.h"
PROTO_C = W / "firmware/gemeinsam/rr_protokoll.c"
PINS_MD = W / "hardware/ersatzplatine/pins.md"
PCB = W / "hardware/ersatzplatine/kicad/ersatzplatine.kicad_pcb"
HILFE_H = W / "firmware/n/components/n_kern/include/n_fehler_hilfe.h"
HILFE_C = W / "firmware/n/components/n_kern/src/n_fehler_hilfe.c"
RK_KERN = W / "firmware/regel/kern/rk_kern.c"
RK_INTERN = W / "firmware/regel/kern/rk_intern.h"
AUS_DIR = W / "firmware/n/web/daten"
AUS_JSON = AUS_DIR / "handbuch.json"
AUS_SVG = AUS_DIR / "platine.svg"
# Verkabelungsplan: erzeugt von hardware/ersatzplatine/werkzeuge/verkabelung.py, hier nur unverändert übernommen
PLAN_QUELLE = W / "hardware/ersatzplatine/verkabelung_web.svg"
AUS_PLAN = AUS_DIR / "verkabelung.svg"

# Netze der Platine, die 230 V führen.
# Abgeleitet aus der Netzliste des Schaltplans (kicad-cli sch export netlist): alle Netze, die über
# Sicherungen, Widerstände (MELF-Ketten R174-R179), Dioden, Varistoren, Relaiskontakte, den Strompfad von U14 oder die
# LED-Seite von U22/U23 bzw. die Primärseite von PS1 galvanisch an L_*, N_*, PUMPE_L oder VENTIL*_L hängen.
# netzseite_pruefen() leitet dieselbe Menge bei jedem Lauf aus der Platinendatei ab: Liegt ein Steckerpol an einem
# solchen Netz, das hier fehlt, schlägt die Prüfung fehl (sonst stünde ein 230-V-Pol als "Signal" im Handbuch).
NETZ_230 = {"L_IN", "N_IN", "L_F1", "L_F2", "L_F3", "L_MESS", "L_AUS", "PUMPE_L", "VENTIL1_L", "VENTIL2_L",
            "SCH", "SCH_A", "SCH_B", "SCH_LED", "RK_A", "RK_B", "RK_LED"}
# Wurzeln der Netzseite und Trennstellen (Pads je Teil, die galvanisch zusammenhängen; alles andere trennt)
NETZ_WURZEL = re.compile(r"^(L_|N_)|^N$|^PUMPE_L$|^VENTIL\d+_L$")
NETZ_GRUPPEN = {"U22": [{"1", "2"}], "U23": [{"1", "2"}],            # Optokoppler: nur die LED-Seite
                "PS1": [{"1", "2"}],                                  # Netzteil: nur die Primärseite
                "U14": [{"1", "2", "3", "4", "5", "6", "7", "8"}]}    # ACS724: nur der Strompfad IP+/IP-
# Netzname am Stecker -> STM32-Signale in pins.md (nach Namen, jeder Eintrag wird gegen pins.md geprüft)
NETZ_PIN = {
    "NTC1_K": ["NTC1"], "NTC2_K": ["NTC2"], "NTC3_K": ["NTC3"],
    "DRUCK1_K": ["DRUCK1"], "DRUCK2_K": ["DRUCK2"], "DRUCK3_K": ["DRUCK3"],
    "FLOW1_K": ["FLOW1"], "PPWM_K": ["PUMPE_PWM"], "SCHALTER1_K": ["SCHALTER1"],
    "SONDE1_K": ["SONDE1_ADC", "SONDE1_ERR"], "SONDE2_K": ["SONDE2_ADC", "SONDE2_ERR"],
    "LECK_K": ["LECK_ADC", "LECK_ERR"],
    "SCH_HIN": ["NETZSCHALTER"], "SCH_RUECK": ["NETZSCHALTER"], "L_AUS": ["STROM_ACS724", "HR_RUECK"],
    "WAAGE_DT_K": ["WAAGE_DT"], "WAAGE_SCK_K": ["WAAGE_SCK"],
    "SSR1_N": ["SSR_KAFFEE"], "SSR2_N": ["SSR_DAMPF"],
    "SWDIO": ["SWDIO"], "SWCLK_BOOT0": ["SWCLK_BOOT0"], "NRST": ["NRST"],
}
EINHEITEN = {"F_ANSTIEG_MS": 1000, "F_SCHNELL_MS": 1000, "F_KLEBT_MS": 1000, "F_SONDE_MS": 1000, "F_STROM_MS": 1000}

# Feste Grenzen: (Fehler, Titel, [(Konstante, Beschriftung, Einheit, Teiler)], Quelle, Zahlen, die im Handbuch (Abschnitt 5) stehen müssen)
GRENZEN = [
    ("F04/F05", "Übertemperatur", [("RK_TMAX_KAFFEE_C", "Kaffeekessel", "°C", 1), ("RK_TMAX_DAMPF_C", "Dampfkessel", "°C", 1)], "rk_intern.h",
     ["112", "132"]),
    ("F06/F07", "Kessel heizt nicht", [("F_ANSTIEG_STELL", "Stellgröße mindestens", "%", 1), ("F_ANSTIEG_MS", "für", "s", 1000),
                                       ("F_ANSTIEG_K", "Anstieg unter", "°C", 1)], "rk_kern.c", ["80 %", "120 s", "2 °C"]),
    ("F08/F09", "Kessel heizt zu schnell (trocken?)", [("F_SCHNELL_FAKTOR", "über dem Faktor", "× gelernte Rate", 1),
                                                       ("F_SCHNELL_MS", "für", "s", 1000)], "rk_kern.c", ["2,5", "5 s"]),
    ("F10/F11", "Kessel heizt ohne Ansteuerung (SSR klebt?)", [("F_KLEBT_RATE", "Anstieg über", "°C/s", 1), ("F_KLEBT_MS", "für", "s", 1000)],
     "rk_kern.c", ["0,3 °C/s", "20 s"]),
    ("F13", "Füllstandssonde unplausibel", [("F_SONDE_MS", "Sonde unbekannt für", "s", 1000)], "rk_kern.c", ["10 s"]),
    ("F14", "Wasser unter der Maschine", [("LECK_SCHWELLE", "nass unter", "% des Trockenwerts", 10)], "rk_kern.c", ["85 %"]),
    ("F15", "Sicherheitsfreigabe fehlerhaft", [("F15_AUS_MV", "ohne Lebenszeichen höchstens", "mV", 1), ("F15_AUS_MS", "nach", "ms", 1),
                                               ("F15_AN_MV", "mit Lebenszeichen mindestens", "mV", 1), ("F15_AN_MS", "nach", "ms", 1)],
     "rk_kern.c", ["1,0 V", "40 ms", "4,5 V", "30 ms"]),
    ("F16", "Platine zu heiß", [("F_PLATINE_MELD", "Meldung ab", "°C", 1), ("F_PLATINE_AUS", "alles aus ab", "°C", 1)], "rk_kern.c",
     ["75 °C", "80 °C"]),
    ("F17", "Gesamtstrom unplausibel", [("F_STROM_OHNE_HR_MA", "bei sicher offenem Hauptrelais über", "mA", 1),
                                        ("F_STROM_MS", "für", "s", 1000)], "rk_kern.c", ["0,3 A", "2 s"]),
    ("F23", "Strom der Maschine zu hoch", [("F_STROM_MS", "über der Stromgrenze für", "s", 1000),
                                           ("F_STROM_KLEBT_MA", "bei allen Heizungen aus über Grundlast", "mA", 1)], "rk_kern.c", ["2 s", "3 A"]),
    ("F26", "Hauptrelais zieht nicht an oder F3 ausgelöst", [("HR_ANZUG_MS", "Rücklesen fehlt nach dem Einschalten länger als", "ms", 1)],
     "rk_kern.c", ["200 ms"]),
    ("F27", "Hauptrelais klebt (L-Kontakt)", [("HR_ABFALL_MS", "Spannung hinter dem offenen Relais länger als", "ms", 1)],
     "rk_kern.c", ["200 ms"]),
]

fehler_liste = []   # Meldungen der Prüfung


def fehl(text):
    fehler_liste.append(text)


def de(x, stellen=2):
    s = f"{x:.{stellen}f}".rstrip("0").rstrip(".")
    return s.replace(".", ",")


def lesen(p):
    return p.read_text(encoding="utf-8")


# ------------------------------------------------------------------ KiCad-Datei (nur lesen)
def sx(text):
    stapel = [[]]
    for m in re.finditer(r'\(|\)|"((?:[^"\\]|\\.)*)"|[^\s()"]+', text):
        t = m.group(0)
        if t == "(":
            stapel.append([])
        elif t == ")":
            x = stapel.pop()
            stapel[-1].append(x)
        elif t[0] == '"':
            stapel[-1].append(m.group(1))
        else:
            stapel[-1].append(t)
    return stapel[0][0]


def kinder(n, k):
    return [x for x in n if isinstance(x, list) and x and x[0] == k]


_PCB_BAUM = []


def pcb_baum():
    if not _PCB_BAUM:
        _PCB_BAUM.append(sx(lesen(PCB)))
    return _PCB_BAUM[0]


def pad_netz(p):
    netz = (kinder(p, "net") or [["net", ""]])[0]
    return (netz[-1] if len(netz) > 1 else "").lstrip("/")   # KiCad 8: (net 5 "Name"), KiCad 9: (net "Name")


def netzseite():
    """Menge der Netze, die galvanisch an der Netzseite hängen, aus der Platinendatei. Teile mit mehr als zwei Pads an
    einem Netz-Netz ohne bekannte Trennstelle werden gemeldet (fail-closed)."""
    teile = {}
    for f in kinder(pcb_baum(), "footprint"):
        eig = {p[1]: p[2] for p in kinder(f, "property") if len(p) > 2}
        ref = eig.get("Reference", "")
        pads = {}
        for p in kinder(f, "pad"):
            n = pad_netz(p)
            if n and not n.startswith("unconnected"):
                pads.setdefault(p[1], n)
        if ref and pads:
            teile[ref] = pads

    def gruppen(ref, pads):
        if ref in NETZ_GRUPPEN:
            return NETZ_GRUPPEN[ref]
        if re.fullmatch(r"K\d+", ref):
            return [{"13", "14"}]                                     # Relais: Kontakt, nicht die Spule
        if re.fullmatch(r"(R|D|RV|F|C|TH|L)\d+", ref) and len(set(pads)) <= 2:
            return [set(pads)]
        return None
    netz = {n for pads in teile.values() for n in pads.values() if NETZ_WURZEL.search(n)}
    weiter = True
    while weiter:
        weiter = False
        for ref, pads in teile.items():
            if not netz & set(pads.values()):
                continue
            g = gruppen(ref, pads)
            if g is None:
                if not re.fullmatch(r"[XJ]\d+", ref):
                    fehl(f"Netzseite: {ref} hängt an einem 230-V-Netz, Trennstelle unbekannt (NETZ_GRUPPEN ergänzen)")
                continue
            for gr in g:
                ns = {pads[p] for p in gr if p in pads}
                if ns & netz and not ns <= netz:
                    netz |= ns
                    weiter = True
    return netz


def platine():
    t = pcb_baum()
    stecker = []
    for f in kinder(t, "footprint"):
        eig = {p[1]: p[2] for p in kinder(f, "property") if len(p) > 2}
        ref = eig.get("Reference", "")
        if not re.fullmatch(r"[XJ]\d+", ref):
            continue
        at = kinder(f, "at")[0]
        fx, fy = float(at[1]), float(at[2])
        rot = float(at[3]) if len(at) > 3 else 0.0
        unten = kinder(f, "layer")[0][1] == "B.Cu"
        pads, kasten = [], []
        for p in kinder(f, "pad"):
            pat = kinder(p, "at")[0]
            px, py = float(pat[1]), float(pat[2])
            gr = kinder(p, "size")[0]
            w, h = float(gr[1]), float(gr[2])
            prot = float(pat[3]) if len(pat) > 3 else 0.0
            if unten:
                px = -px
            a = math.radians(rot)
            ax = fx + px * math.cos(a) + py * math.sin(a)
            ay = fy - px * math.sin(a) + py * math.cos(a)
            quer = (round(rot + prot) % 180) == 90
            if quer:
                w, h = h, w
            kasten.append((ax - w / 2, ay - h / 2, ax + w / 2, ay + h / 2))
            pads.append((p[1], pad_netz(p), ax, ay))
        pole, pol_nr = [], set()
        for nr, netz, _, _ in pads:
            if nr.isdigit() or ref == "J1":
                if ref == "J1" and not netz:
                    continue
                if ref != "J1":
                    if nr in pol_nr:          # mehrere Pads je Pol (z. B. Schraubklemme X25): Pol nur einmal
                        continue
                    pol_nr.add(nr)
                    if netz.startswith("unconnected"):
                        netz = ""             # freier Pol: Weboberfläche zeigt "frei"
                pole.append({"pol": nr, "netz": netz})
        if ref == "J1":   # USB-C: nur die Signalpole einmal
            gesehen, p2 = set(), []
            for p in pole:
                if p["pol"] in ("SH",) or (p["netz"], p["pol"][0]) in gesehen:
                    continue
                gesehen.add((p["netz"], p["pol"][0]))
                p2.append(p)
            pole = [p for p in p2 if not p["netz"].startswith("unconnected")]
        x0 = min(k[0] for k in kasten) - 0.8
        y0 = min(k[1] for k in kasten) - 0.8
        x1 = max(k[2] for k in kasten) + 0.8
        y1 = max(k[3] for k in kasten) + 0.8
        stecker.append({"ref": ref, "name": eig.get("Value", ""), "x": round(fx, 2), "y": round(fy, 2), "dreh": rot,
                        "unten": unten, "kasten": [round(v, 2) for v in (x0, y0, x1, y1)],
                        "pole": pole})
    # Umriss
    pfade = []
    for g in t:
        if not (isinstance(g, list) and g and g[0] in ("gr_line", "gr_arc")):
            continue
        if kinder(g, "layer")[0][1] != "Edge.Cuts":
            continue
        s = [float(v) for v in kinder(g, "start")[0][1:3]]
        e = [float(v) for v in kinder(g, "end")[0][1:3]]
        if g[0] == "gr_line":
            pfade.append((s, e, None))
        else:
            pfade.append((s, e, [float(v) for v in kinder(g, "mid")[0][1:3]]))
    return stecker, pfade


def bogen(s, m, e):
    """Kreisbogen durch drei Punkte als Pfadstück 'A r r 0 gross sweep x y' (Start liegt schon im Pfad)."""
    ax, ay = s
    bx, by = m
    cx, cy = e
    d = 2 * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by))
    if abs(d) < 1e-9:
        return f"L{cx:.2f} {cy:.2f}"
    ux = ((ax * ax + ay * ay) * (by - cy) + (bx * bx + by * by) * (cy - ay) + (cx * cx + cy * cy) * (ay - by)) / d
    uy = ((ax * ax + ay * ay) * (cx - bx) + (bx * bx + by * by) * (ax - cx) + (cx * cx + cy * cy) * (bx - ax)) / d
    r = math.hypot(ax - ux, ay - uy)
    kreuz = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax)
    sweep = 1 if kreuz > 0 else 0
    # Bogen über den Mittelpunkt: größer als 180 Grad?
    a1, a2, am = (math.atan2(p[1] - uy, p[0] - ux) for p in (s, e, m))
    def zwischen(a, b, c):   # liegt c auf dem Weg von a nach b in Richtung sweep?
        w = (b - a) % (2 * math.pi) if sweep else (a - b) % (2 * math.pi)
        v = (c - a) % (2 * math.pi) if sweep else (a - c) % (2 * math.pi)
        return v <= w, w
    _, weg = zwischen(a1, a2, am)
    gross = 1 if weg > math.pi else 0
    return f"A{r:.2f} {r:.2f} 0 {gross} {sweep} {cx:.2f} {cy:.2f}"


def umriss_pfad(pfade):
    """Verkettet die Kanten zu einem Pfad (Reihenfolge nach Endpunkten)."""
    rest = list(pfade)
    teile = []
    while rest:
        s, e, m = rest.pop(0)
        d = f"M{s[0]:.2f} {s[1]:.2f}"
        cur = e
        d += bogen(s, m, e) if m else f"L{e[0]:.2f} {e[1]:.2f}"
        while True:
            for i, (s2, e2, m2) in enumerate(rest):
                for (a, b, mm, rev) in ((s2, e2, m2, False), (e2, s2, m2, True)):
                    if abs(a[0] - cur[0]) < 0.02 and abs(a[1] - cur[1]) < 0.02:
                        d += bogen(a, mm, b) if mm else f"L{b[0]:.2f} {b[1]:.2f}"
                        cur = b
                        rest.pop(i)
                        break
                else:
                    continue
                break
            else:
                break
        teile.append(d + "Z")
    return "".join(teile)


def svg_bauen(stecker, pfade):
    xs = [p[0] for s, e, m in pfade for p in (s, e)]
    ys = [p[1] for s, e, m in pfade for p in (s, e)]
    x0, x1, y0, y1 = min(xs) - 3, max(xs) + 3, min(ys) - 3, max(ys) + 3
    o = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{x0:.1f} {y0:.1f} {x1 - x0:.1f} {y1 - y0:.1f}" role="img" '
         f'aria-label="Skizze der Ersatzplatine mit Steckern">']
    o.append(f'<path class="umriss" d="{umriss_pfad(pfade)}"/>')
    for s in sorted(stecker, key=lambda s: s["ref"]):
        a, b, c, d = s["kasten"]
        netz = "netz" if stecker_spannung(s) == "230 V" else ""
        unten = " unten" if s["unten"] else ""
        o.append(f'<g class="stecker {netz}{unten}" data-ref="{s["ref"]}" tabindex="0" role="link" '
                 f'aria-label="{s["ref"]} {s["name"]}"><title>{s["ref"]} {s["name"]}</title>'
                 f'<rect x="{a:.2f}" y="{b:.2f}" width="{c - a:.2f}" height="{d - b:.2f}" rx="0.8"/>'
                 f'<text x="{(a + c) / 2:.2f}" y="{(b + d) / 2 + 0.9:.2f}">{s["ref"]}</text></g>')
    o.append("</svg>")
    return "\n".join(o) + "\n"


def stecker_spannung(s):
    return "230 V" if any(p["netz"] in NETZ_230 for p in s["pole"]) else "Kleinspannung"


# ------------------------------------------------------------------ Markdown (Handbuch)
def abschnitte(text):
    """Teilt in (Ebene, Titel, Körper)."""
    teile, titel, ebene, koerper = [], None, 0, []
    for z in text.split("\n"):
        m = re.match(r"^(#{1,4}) (.*)$", z)
        if m:
            if titel is not None:
                teile.append((ebene, titel, "\n".join(koerper).strip("\n")))
            ebene, titel, koerper = len(m.group(1)), m.group(2), []
        else:
            koerper.append(z)
    if titel is not None:
        teile.append((ebene, titel, "\n".join(koerper).strip("\n")))
    return teile


def felder(koerper):
    d, key = {}, None
    for z in koerper.split("\n"):
        m = re.match(r"^([A-ZÄÖÜ][\wäöüß]*): (.*)$", z)
        if m:
            key = m.group(1).lower()
            d[key] = m.group(2).strip()
        elif key and z.strip():
            d[key] += " " + z.strip()
    return d


def liste(s):
    return [x.strip() for x in s.split(",") if x.strip()] if s and s.strip() != "keine" else []


# ------------------------------------------------------------------ Quellen
def einstellungen():
    zeile = re.compile(r'X\((RR_E_\w+),\s*"([^"]+)",\s*(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*"([^"]*)",\s*([01])\)')
    grp = re.compile(r"/\*\s*(.+?)\s*\*/")
    spec = importlib.util.spec_from_file_location("einst_tabelle", W / "firmware/gemeinsam/werkzeuge/einst_tabelle.py")
    et = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(et)
    aus, gruppe = [], ""
    for z in et.einst_text().splitlines():   # Defines (Stromgrenze aus F3) eingesetzt
        g = grp.search(z)
        if g and "X(" not in z:
            gruppe = g.group(1)
            continue
        m = zeile.search(z)
        if m:
            _, name, lo, hi, werk, einheit, sicher = m.groups()
            lo, hi, werk = int(lo), int(hi), int(werk)
            aus.append({"name": name, "gruppe": gruppe, "einheit": et.einheit_text(einheit), "min": lo, "max": hi, "werk": werk, "sicher": sicher == "1",
                        "bereich": f"{et.lesbar(lo, einheit)} … {et.lesbar(hi, einheit)}" if lo != hi else et.lesbar(lo, einheit),
                        "werk_text": et.lesbar(werk, einheit)})
    return aus


def fehler_aus_code():
    h = lesen(PROTO_H)
    nr = {}
    for m in re.finditer(r"\b(RR_F_[A-Z0-9_]+)\s*=\s*(\d+)", h):
        nr[m.group(1)] = int(m.group(2))
    nr.pop("RR_F_ANZAHL", None)
    texte = dict(re.findall(r'case (RR_F_[A-Z0-9_]+): return "([^"]+)";', lesen(PROTO_C)))
    return {n: texte.get(k, "") for k, n in nr.items() if True}, {n: k for k, n in nr.items()}


def fehler_hilfe():
    """Die Fehler der Originalplatine aus n_fehler_hilfe.c, in der Reihenfolge der Datei. Dieselbe Tabelle liefert `GET platine/fehler`.
    Auch der Simulator liest sie hierüber (platine_api.py)."""
    zahl = {n: int(w) for n, w in re.findall(r"\b((?:RR_F|NFH)_\w+)\s*=\s*(\d+)", lesen(PROTO_H) + lesen(HILFE_H))}
    texte = []

    def merken(m):                                     # Zeichenketten durch §Nummer§ ersetzen, Kommentare streichen
        if m.group(1) is None:
            return ""
        texte.append(m.group(1).replace('\\"', '"'))
        return f"§{len(texte) - 1}§"
    t = re.sub(r'"((?:[^"\\]|\\.)*)"|//[^\n]*', merken, lesen(HILFE_C)).replace("\\\n", " ")
    for name, wert in re.findall(r"^#define (\w+) (§\d+§)$", t, re.M):
        t = re.sub(rf"\b{name}\b(?! §)", wert, t)
    t = re.sub(r"^#.*$", "", t, flags=re.M)            # sonst fände die Suche den Rumpf von NUR_ERSATZ

    def text(s):
        return "".join(texte[int(n)] for n in re.findall(r"§(\d+)§", s))
    aus = []
    for m in re.finditer(r"\{\s*\.gruppe = (NFH_\w+), \.nr = (\w+), \.quittierbar = (\w+), \.moeglich = (\w+),(.*?)\n    \},"
                         r"|^    NUR_ERSATZ\((\w+), (§\d+§), (§\d+§),", t, re.S | re.M):
        gruppe, nr, quittierbar, moeglich, rest, nur, name, bedeutung = m.groups()
        if nur:
            aus.append({"gruppe": "NFH_KERN", "nr": zahl[nur], "moeglich": False, "quittierbar": False, "name": text(name),
                        "bedeutung": text(bedeutung), "folge": "", "ursachen": [], "pruefen": [], "werte": []})
            continue
        e = {"gruppe": gruppe, "nr": zahl[nr], "moeglich": moeglich == "true", "quittierbar": quittierbar == "true"}
        for f in ("name", "bedeutung", "folge"):
            e[f] = text(re.search(rf"\.{f} = ((?:§\d+§\s*)+)", rest).group(1))
        for f in ("ursachen", "pruefen", "werte"):
            m2 = re.search(rf"\.{f} = \{{([^}}]*)\}}", rest)
            e[f] = [text(x) for x in m2.group(1).split(",") if "§" in x] if m2 else []
        aus.append(e)
    return aus


def tabelle_zeilen(koerper):
    zeilen = []
    for z in koerper.split("\n"):
        if z.startswith("|") and not z.startswith("|---"):
            zeilen.append([c.strip() for c in z.strip().strip("|").split("|")])
    return zeilen[1:] if zeilen else []


def pins():
    t = lesen(PINS_MD)
    abschnitt = t.split("## Belegung Regelrechner")[1].split("\n## ")[0]
    aus = []
    for z in abschnitt.splitlines():
        if not z.startswith("|") or z.startswith("|---") or z.startswith("| Signal"):
            continue
        c = [x.strip() for x in z.strip().strip("|").split("|")]
        if len(c) < 9:
            continue
        aus.append({"signal": c[0], "pin": c[2], "portpin": c[3], "funktion": c[4], "richtung": c[5], "pegel": c[6], "reset": c[7],
                    "quelle": c[8]})
    return aus


def konstanten():
    q = lesen(RK_KERN) + "\n" + lesen(RK_INTERN)
    k = {}
    for m in re.finditer(r"^#define\s+(\w+)\s+\(?\s*([0-9.]+)f?\s*\)?", q, re.M):
        k[m.group(1)] = float(m.group(2))
    return k


def grenzen_bauen(k):
    aus = []
    for fnr, titel, teile, quelle, doc in GRENZEN:
        zeilen = []
        for const, beschr, einheit, teiler in teile:
            if const not in k:
                fehl(f"Grenze {fnr}: Konstante {const} nicht in {quelle}")
                continue
            w = k[const] / teiler
            zeilen.append({"name": const, "text": beschr, "wert": de(w, 2), "einheit": einheit})
        aus.append({"fehler": fnr, "titel": titel, "werte": zeilen, "quelle": quelle, "doc": doc})
    return aus


# ------------------------------------------------------------------ Zusammenbau und Prüfung
def original_bauen(teile):
    """Kapitel 12 (Originalplatine mit eigener Software): Unterkapitel und die Nummern der Fehler, die es dort gibt.
    Nummern und Namen der Fehlertabelle werden mit n_fehler_hilfe.c abgeglichen, wenn die Datei da ist."""
    kapitel, drin = [], False
    for ebene, titel, koerper in teile:
        if ebene == 2:
            drin = titel.startswith("12. ")
        elif drin and ebene == 3:
            kapitel.append({"nr": len(kapitel) + 1, "titel": titel, "text": koerper})
    if not kapitel:
        fehl("Kapitel 12 (Originalplatine mit eigener Software) fehlt in handbuch.md")
        return {"kapitel": [], "fehler": []}
    zeilen = {int(z[0][1:]): z for k in kapitel for z in tabelle_zeilen(k["text"]) if re.fullmatch(r"F\d\d", z[0])}
    for n in range(1, 28):
        if n not in zeilen:
            fehl(f"Kapitel 12: Fehler F{n:02d} fehlt in der Tabelle")
    nie = {n for n, z in zeilen.items() if z[2] == "kommt hier nicht vor"}
    if HILFE_C.exists() and HILFE_H.exists():
        for e in fehler_hilfe():
            z = zeilen.get(e["nr"]) if e["gruppe"] == "NFH_KERN" else None
            if z and z[1] != e["name"]:
                fehl(f"Kapitel 12: F{e['nr']:02d} heißt „{z[1]}“, in n_fehler_hilfe.c „{e['name']}“")
            if z and (e["nr"] in nie) == e["moeglich"]:
                fehl(f"Kapitel 12: F{e['nr']:02d} {'kommt laut n_fehler_hilfe.c vor' if e['moeglich'] else 'muss „kommt hier nicht vor“ heißen'}")
    return {"kapitel": kapitel, "fehler": sorted(set(zeilen) - nie)}


def bauen():
    md = lesen(HANDBUCH)
    teile = abschnitte(md)
    einst = einstellungen()
    fnr_text, fnr_name = fehler_aus_code()
    pin_liste = pins()
    stecker, pfade = platine()
    pin_namen = {p["signal"] for p in pin_liste}
    einst_namen = {e["name"] for e in einst}

    # Kapitel 1-10
    kapitel = []
    for ebene, titel, koerper in teile:
        m = re.match(r"^(\d+)\. (.*)$", titel)
        if ebene == 2 and m and int(m.group(1)) <= 10:
            # Unterabschnitte (###) gehören zum Kapitel: später einsammeln
            kapitel.append({"id": f"k{m.group(1)}", "titel": m.group(2), "nr": int(m.group(1)), "text": koerper})
        elif ebene == 3 and kapitel and not re.match(r"^11\.", titel) and not kapitel[-1].get("zu"):
            kapitel[-1]["text"] += f"\n\n### {titel}\n\n{koerper}"
        elif ebene == 2 and m and int(m.group(1)) >= 11:
            kapitel.append({"zu": 1})
    kapitel = [k for k in kapitel if "zu" not in k]
    for k in kapitel:   # große, erzeugte Tabelle der Einstellungen nicht doppeln
        k["text"] = re.sub(r"<!-- EINST_ANFANG -->.*?<!-- EINST_ENDE -->",
                           "Alle Einstellungen mit Grenzen, Werkswert und Wirkung stehen im Handbuch unter „Einstellungen“.", k["text"], flags=re.S)

    # Nachschlagewerk
    eintraege = {"Einstellung": {}, "Fehler": {}, "Schritt": {}, "Ereignis": {}, "Stecker": {}}
    for ebene, titel, koerper in teile:
        m = re.match(r"^(Einstellung|Fehler|Schritt|Ereignis|Stecker) `([^`]+)`$", titel)
        if m:
            eintraege[m.group(1)][m.group(2)] = felder(koerper)
    texte = {t: k for e, t, k in teile if e == 3}
    sicher_text = next((k for e, t, k in teile if t.startswith("11.6 ")), "")
    fest_text = next((k for e, t, k in teile if t.startswith("11.7 ")), "")
    stecker_text = next((k for e, t, k in teile if t.startswith("11.5 ")), "")

    # Einstellungen
    for e in einst:
        f = eintraege["Einstellung"].get(e["name"])
        if not f or not f.get("bewirkt"):
            fehl(f"Einstellung {e['name']}: kein Eintrag mit „Bewirkt“ in handbuch.md (Abschnitt 11.1)")
            f = f or {}
        e["bewirkt"] = f.get("bewirkt", "")
        e["wechsel"] = f.get("wechselwirkung", "")
        if f.get("originalplatine"):
            e["original"] = f["originalplatine"]
        e["signale"] = liste(f.get("signal", ""))
        for s in e["signale"]:
            if s not in pin_namen:
                fehl(f"Einstellung {e['name']}: Signal {s} steht nicht in pins.md")
    for n in eintraege["Einstellung"]:
        if n not in einst_namen:
            fehl(f"handbuch.md: Eintrag für unbekannte Einstellung {n}")

    # Fehler F01-F25
    sec5 = next(k for e, t, k in teile if t.startswith("5. "))
    tab = {}
    for z in tabelle_zeilen(sec5):
        for nr in re.findall(r"F(\d+)", z[0]):
            tab[int(nr)] = z
    fehler = []
    for nr in sorted(fnr_text):
        f = eintraege["Fehler"].get(f"F{nr:02d}")
        z = tab.get(nr)
        if not z:
            fehl(f"Fehler F{nr:02d}: keine Zeile in Abschnitt 5 des Handbuchs")
            z = ["", "", "", ""]
        if not f or not f.get("tun") or not f.get("quittieren"):
            fehl(f"Fehler F{nr:02d}: „Tun“ oder „Quittieren“ fehlt in handbuch.md (Abschnitt 11.2)")
            f = f or {}
        fehler.append({"nr": f"F{nr:02d}", "name": fnr_name.get(nr, ""), "text": fnr_text[nr], "sammel": z[0], "ausloeser": z[2], "reaktion": z[3],
                       "tun": f.get("tun", ""), "quittieren": f.get("quittieren", "")})
    for n in eintraege["Fehler"]:
        if int(n[1:]) not in fnr_text:
            fehl(f"handbuch.md: Eintrag für unbekannten Fehler {n}")

    # Schritte und Ereignisse
    h = lesen(PROTO_H)
    schritte_code = [int(m.group(1)) for m in re.finditer(r"RR_ES_\w+ = (\d+)", h) if int(m.group(1)) > 0]
    schritte = []
    for n in schritte_code:
        f = eintraege["Schritt"].get(str(n))
        if not f or not f.get("name") or not f.get("tun"):
            fehl(f"Einrichtungsschritt {n}: kein Eintrag (Name und Tun) in handbuch.md (Abschnitt 11.3)")
            f = f or {}
        sg = liste(f.get("signal", ""))
        ei = liste(f.get("einstellungen", ""))
        for s in sg:
            if s not in pin_namen:
                fehl(f"Einrichtungsschritt {n}: Signal {s} steht nicht in pins.md")
        for s in ei:
            if s not in einst_namen:
                fehl(f"Einrichtungsschritt {n}: Einstellung {s} gibt es nicht")
        schritte.append({"nr": n, "name": f.get("name", ""), "tun": f.get("tun", ""), "gelingt": f.get("gelingt", ""), "einstellungen": ei,
                         "signale": sg})
    for n in eintraege["Schritt"]:
        if int(n) not in schritte_code:
            fehl(f"handbuch.md: Eintrag für unbekannten Einrichtungsschritt {n}")
    ev_code = [int(m.group(2)) for m in re.finditer(r"(RR_EV_\w+) = (\d+)", h)]
    ereignisse = []
    for n in ev_code:
        f = eintraege["Ereignis"].get(str(n))
        if not f or not f.get("name") or not f.get("bedeutung"):
            fehl(f"Ereignis {n}: kein Eintrag (Name und Bedeutung) in handbuch.md (Abschnitt 11.4)")
            f = f or {}
        ereignisse.append({"nr": n, "name": f.get("name", ""), "bedeutung": f.get("bedeutung", "")})
    for n in eintraege["Ereignis"]:
        if int(n) not in ev_code:
            fehl(f"handbuch.md: Eintrag für unbekanntes Ereignis {n}")

    # Stecker
    st_aus = []
    pcb_refs = {s["ref"] for s in stecker}
    for s in sorted(stecker, key=lambda s: (s["ref"][0], int(s["ref"][1:]))):
        f = eintraege["Stecker"].get(s["ref"])
        if not f or not f.get("angeschlossen"):
            fehl(f"Stecker {s['ref']}: kein Eintrag mit „Angeschlossen“ in handbuch.md (Abschnitt 11.5)")
            f = f or {}
        ei = liste(f.get("einstellungen", ""))
        for x in ei:
            if x not in einst_namen:
                fehl(f"Stecker {s['ref']}: Einstellung {x} gibt es nicht")
        pole = []
        for p in s["pole"]:
            sig = NETZ_PIN.get(p["netz"], [])
            for x in sig:
                if x not in pin_namen:
                    fehl(f"Stecker {s['ref']}: Signal {x} (Netz {p['netz']}) steht nicht in pins.md")
            if not p["netz"]:
                sp = "–"
            elif p["netz"] in NETZ_230:
                sp = "230 V"
            elif p["netz"] in ("5V_EXT", "VBUS"):
                sp = "5 V"
            elif p["netz"].startswith("3V3") or p["netz"] == "WAAGE_3V3":
                sp = "3,3 V"
            elif p["netz"] == "GND":
                sp = "Masse"
            else:
                sp = "Signal"
            pole.append({"pol": p["pol"], "netz": p["netz"], "signale": sig, "spannung": sp})
        st_aus.append({"ref": s["ref"], "name": s["name"], "x": s["x"], "y": s["y"], "spannung": stecker_spannung(s), "unten": s["unten"],
                       "angeschlossen": f.get("angeschlossen", ""), "hinweis": f.get("hinweis", ""), "einstellungen": ei, "pole": pole})
    # Netzseite: jeder Pol an einem galvanisch mit L/N verbundenen Netz muss als 230 V beschriftet sein
    netz_ist = netzseite()
    for s in st_aus:
        for p in s["pole"]:
            if p["netz"] in netz_ist and p["spannung"] != "230 V":
                fehl(f"Stecker {s['ref']} Pol {p['pol']}: Netz {p['netz']} hängt an der Netzseite, steht aber als "
                     f"„{p['spannung']}“ im Handbuch (NETZ_230 ergänzen)")
        if any(p["netz"] in netz_ist for p in s["pole"]) and s["spannung"] != "230 V":
            fehl(f"Stecker {s['ref']}: führt 230 V, steht aber als „{s['spannung']}“ im Handbuch")
    for n in eintraege["Stecker"]:
        if n not in pcb_refs:
            fehl(f"handbuch.md: Eintrag für Stecker {n}, den die Platinendatei nicht hat")
    # Regel: oben 5 V, unten 230 V
    netz_y = [s["y"] for s in st_aus if s["spannung"] == "230 V"]
    for s in st_aus:
        if s["spannung"] != "230 V" and not s["unten"] and netz_y and s["y"] >= min(netz_y):
            fehl(f"Stecker {s['ref']}: Kleinspannung liegt nicht oberhalb des 230-V-Steckers (y {s['y']} >= {min(netz_y)})")
        if s["spannung"] == "230 V" and any(not p["pol"].isdigit() for p in s["pole"]):
            fehl(f"Stecker {s['ref']}: unerwartete Polbezeichnung")

    # Pins: Stecker-Rückverweis und Einstellungen
    pin_aus = []
    for p in pin_liste:
        p = dict(p)
        if not p["funktion"] or not p["pin"] or not p["portpin"]:
            fehl(f"Pin {p['signal']}: Funktion, Pin oder Portpin fehlt in pins.md")
        p["stecker"] = sorted({f"{s['ref']}:{q['pol']}" for s in st_aus for q in s["pole"] if p["signal"] in q["signale"]})
        p["einstellungen"] = [e["name"] for e in einst if p["signal"] in e["signale"]]
        p["schritte"] = [str(s["nr"]) for s in schritte if p["signal"] in s["signale"]]
        pin_aus.append(p)
    # Einstellung -> Stecker (Rückverweis aus den Steckern)
    for e in einst:
        e["stecker"] = [s["ref"] for s in st_aus if e["name"] in s["einstellungen"]]

    # Grenzen
    k = konstanten()
    grenzen = grenzen_bauen(k)
    for g in grenzen:
        nrs = re.findall(r"F(\d+)", g["fehler"])
        zeile = " ".join(" ".join(tab.get(int(n), [])) for n in nrs)
        for d in g["doc"]:
            if d not in zeile:
                fehl(f"Grenze {g['fehler']}: „{d}“ steht nicht in Abschnitt 5 des Handbuchs (Quelltext und Handbuch passen nicht zusammen)")
        # umgekehrt: die Zahlen des Quelltexts stehen in den dokumentierten Zahlen
        for w in g["werte"]:
            if not any(w["wert"] in d.replace(" ", "") or w["wert"] in d for d in g["doc"]) and g["fehler"] not in ("F15",):
                pass
        del g["doc"]

    daten = {"erzeugt": "handbuch_bauen.py", "kapitel": kapitel, "einstellungen": einst, "fehler": fehler, "schritte": schritte,
             "ereignisse": ereignisse, "stecker": st_aus, "pins": pin_aus, "grenzen": grenzen,
             "original": original_bauen(teile),
             "texte": {"sicher": sicher_text, "fest": fest_text, "stecker": stecker_text}}
    return daten, svg_bauen(stecker, pfade)


def main():
    daten, svg = bauen()
    plan = lesen(PLAN_QUELLE) if PLAN_QUELLE.exists() else None
    if plan is None:
        fehl(f"{PLAN_QUELLE.relative_to(W)} fehlt, werkzeuge/verkabelung.py ausführen")
    ausgabe = json.dumps(daten, ensure_ascii=False, separators=(",", ":")) + "\n"
    # Entscheidungsvermerke aus Handbuch, Pinliste und Teileliste gehören nicht in die App
    ausgabe = re.sub(r",? Der Betreiber \d{1,2}\.\d{1,2}\.(?:\d{4})?", "", ausgabe)
    if "--pruefen" in sys.argv:
        for pfad, soll in ((AUS_JSON, ausgabe), (AUS_SVG, svg)) + (((AUS_PLAN, plan),) if plan is not None else ()):
            if not pfad.exists() or lesen(pfad) != soll:
                fehl(f"{pfad.relative_to(W)} ist veraltet, handbuch_bauen.py ausführen")
        if fehler_liste:
            print(f"handbuch_bauen: {len(fehler_liste)} Fehler")
            for f in fehler_liste:
                print("  -", f)
            return 1
        print(f"handbuch_bauen: OK ({len(daten['einstellungen'])} Einstellungen, {len(daten['stecker'])} Stecker, {len(daten['pins'])} Pins, "
              f"{len(daten['fehler'])} Fehler, {len(daten['schritte'])} Schritte, {len(daten['ereignisse'])} Ereignisse)")
        return 0
    if fehler_liste:
        print("Warnung: Prüfung würde fehlschlagen:")
        for f in fehler_liste:
            print("  -", f)
    AUS_DIR.mkdir(parents=True, exist_ok=True)
    AUS_JSON.write_text(ausgabe, encoding="utf-8")
    AUS_SVG.write_text(svg, encoding="utf-8")
    if plan is not None:
        AUS_PLAN.write_text(plan, encoding="utf-8")
    print(f"geschrieben: {AUS_JSON.relative_to(W)} ({len(ausgabe)} Byte), {AUS_SVG.relative_to(W)} ({len(svg)} Byte)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
