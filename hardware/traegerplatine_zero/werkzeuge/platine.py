# -*- coding: utf-8 -*-
"""Erzeugt die Leiterplatte kicad/traegerplatine_zero.kicad_pcb aus entwurf.py (Rev. Z1, zwei Lagen).

Laeuft im KiCad-Python (pcbnew):
  /Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/Current/bin/python3 platine.py
  ... platine.py --nur-platz     (nur Umriss und Bauteile, ohne Leiterbahnen)

Ablauf wie Brueckenplatine Rev. A: Umriss -> Bauteile (Tabelle PLATZ) -> Netze aus der Schaltplan-Netzliste -> feste
Kupferstuecke (5-V-Schiene J1 <-> J2 auf B.Cu) -> Signale und Versorgung mit router.py -> Masse-Vias an den GND-Pads ->
GND-Flaechen oben und unten -> Sperrflaeche Antenne -> Massevias -> Beschriftung -> speichern. Pruefung danach mit
kicad-cli (DRC mit Schaltplanabgleich).

Lage: Das Zero (Z1) sitzt ueber zwei Lochreihen, USB-C an der Oberkante (ragt 1,23 mm ueber das Zero, 0,73 mm ueber
die Platine; das Zero liegt 2,5 mm hoeher), Keramikantenne unten links. Die Platine ist ein volles Rechteck, damit
alle 18 Stifte verloetet werden; unter und vor der Antenne liegt auf beiden Lagen eine Sperrflaeche ohne Kupfer. J1 (Maschine) links, J2 (Display) rechts oben, J3 (Sensor)
rechts unten: unbestueckte JST-XH-Footprints, Pins in Hoehe der Luecken zwischen den Stiften. Alle JLC-Bauteile oben
zwischen den Lochreihen, also unter dem Zero (Bauhoehe <= 1,35 mm, Luft bis zur Unterseite des Zero 2,5 mm). J4
(Lecksensor, XH 2-polig) links unter J1. Die Loetbruecken JP1-JP4 liegen seit J4 auf der Unterseite
zwischen den Stiftreihen (mit dem Loetkolben erreichbar, neben der Kurzanleitung); sonst hat die Unterseite keine
Bauteile. Koordinaten absolut in mm, y nach unten, Ursprung links oben.
"""
import math
import os
import sys

import pcbnew

HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HIER)
import entwurf as E  # noqa: E402
import router as RT  # noqa: E402
import projekt  # noqa: E402
from schaltplan import uid  # noqa: E402

KICAD = E.KICAD_DIR
KIFP = os.environ.get("KICAD_FOOTPRINT_DIR",
                      "/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints")

# Zero 18 x 23,5 mm. Platine 31,6 x 26,6 mm: links 6,8 mm fuer J1 und die Loetbruecken, rechts 6,8 mm fuer J2/J3
# (XH-Gehaeuse 5,75 mm, 0,55 mm Luft zum Zero), oben 0,5 mm ueber dem Zero. Volles Rechteck; die Antenne des Zero
# (x 9,78..16,78, y 21,79..23,79) liegt ueber der Sperrflaeche (ANTENNE_X/ANTENNE_Y).
BREITE = 31.6
HOEHE = 26.6
UMRISS = [(0, 0), (BREITE, 0), (BREITE, HOEHE), (0, HOEHE)]
ZX, ZY = 15.8, 12.25                   # Mitte des Zero
REIHE_L, REIHE_R = round(ZX - 7.62, 3), round(ZX + 7.62, 3)


def stift_y(i):
    """Mitte der Stiftreihe i (0 = oben am USB-C, 8 = unten an der Antenne)."""
    return round(ZY - 10.16 + 2.54 * i, 3)


# XH-Pins (Raster 2,50 mm) in Hoehe der Luecken zwischen den Stiften (Pin 1 = 5V zwischen den Stiften 5V und GND)
J_Y1 = round(stift_y(0) + 1.27, 3)          # Pin 1 von J1/J2
J3_Y1 = round(J_Y1 + 12.9, 3)               # oberer Pin von J3 (Gehaeuse 0,5 mm unter dem von J2)
J_X = 3.9                                   # Pinreihe J1; J2/J3 bei BREITE - J_X
# Kupfer zur Kante: Economic-Bestueckung ohne Nutzenrand (Einzelplatine)
RAND_SEITE = 0.3
# Antenne: Sperrflaeche (beide Lagen, keine Bahnen, Vias, Flaechen) ab ANTENNE_Y bis zur Unterkante, x 0..ANTENNE_X
ANTENNE_Y = 20.8
ANTENNE_X = 22.3
# Kunststoffstege der Stiftleisten (2,54 mm breit) liegen auf der Platine: JLC-Bauteile nur dazwischen
INNEN_L, INNEN_R = round(REIHE_L + 1.27, 3), round(REIHE_R - 1.27, 3)

PLATZ = {
    # ---------------- Zero und Anschluesse (kein JLC-Teil)
    "Z1": (ZX, ZY, 0, "F"),
    "J1": (J_X, J_Y1, 0, "F"),
    "J2": (BREITE - J_X, J_Y1, 0, "F"),
    "J3": (BREITE - J_X, J3_Y1, 0, "F"),
    # ---------------- J4 Lecksensor links unter J1 (Gehaeuse J1 endet bei y 13,31, J4 beginnt bei 13,6; das Gehaeuse
    # ragt 0,35 mm ueber y 20,8 in die Sperrflaeche, die Pads nicht)
    "J4": (J_X, 16.2, 0, "F"),
    # ---------------- Loetbruecken unten zwischen den Stiftreihen (von hinten gesehen: P NTC / 1W 1W)
    "JP1": (20.6, 15.8, 0, "B"),
    "JP2": (17.0, 15.8, 0, "B"),
    "JP3": (20.6, 18.9, 0, "B"),
    "JP4": (17.0, 18.9, 0, "B"),
    # ---------------- Versorgung oben: D1 am Stift 5V, U2, C1, C2, R1, R2; Teiler R3/R4 rechts oben
    "D1": (12.05, 1.55, 0, "F"),
    "U2": (16.5, 1.9, 0, "F"),
    "C1": (19, 1.6, 90, "F"),
    "R1": (13.9, 3.55, 180, "F"),
    "C2": (11.5, 3.55, 180, "F"),
    "R2": (11.5, 4.65, 180, "F"),
    "R3": (21.6, 4.15, 270, "F"),
    "R4": (21.6, 6.1, 270, "F"),
    # ---------------- Maschine links: Q2 (RX, Drain an GP1), Q1 (TX, Gate an GP2)
    "R20": (10.55, 6.6, 0, "F"),
    "R12": (13.2, 6.6, 0, "F"),
    "Q2": (12.6, 9.4, 180, "F"),
    "R13": (15.2, 9.4, 90, "F"),
    "Q1": (12.6, 13.4, 0, "F"),
    "R10": (10, 13.6, 270, "F"),
    "R18": (15.25, 13.4, 90, "F"),
    "R11": (15.25, 15.7, 90, "F"),
    # ---------------- Display rechts: Q3 (TX, Gate an GP12), Q4 (RX, Drain an GP11)
    "R19": (17.3, 6.0, 0, "F"),
    "Q3": (18.9, 8.7, 180, "F"),
    "R14": (21.6, 8.1, 90, "F"),
    "R15": (16.35, 9.4, 90, "F"),
    "R16": (21.1, 11.0, 180, "F"),
    "Q4": (18.9, 13.3, 0, "F"),
    "R17": (16.35, 12.0, 90, "F"),
    "R21": (21.6, 13.6, 90, "F"),
    # ---------------- Sensor (GPIO4 = P15-12 links bei y 17,33)
    "R30": (11.5, 17.6, 180, "F"),     # SENSOR links (GPIO4), SENS_SIG rechts (Via zu den Loetbruecken)
    "R31": (11.5, 16.4, 0, "F"),       # SENSOR links, SENS_TEIL rechts (Via zu JP1)
    "R32": (19.5, 17.6, 180, "F"),     # +3V3 rechts (zu R21), SENS_NTC links (Via zu JP2)
    "R33": (19.5, 18.8, 180, "F"),     # +3V3 rechts, SENS_1W links (Via zu JP3)
    # ---------------- Lecksensor (GPIO5 = P15-11 links bei y 19,87, Erreger GPIO8 = P15-8 rechts bei y 19,87)
    "R40": (9.97, 19.0, 270, "F"),
    "R41": (11.5, 20.05, 180, "F"),
}

# JLC-Teile ausserhalb des Zero (keine mehr; bis 10.12.2026 R31 links unter J1)
LINKS = ()


def mm(v):
    return pcbnew.FromMM(v)


def pt(x, y):
    return pcbnew.VECTOR2I(mm(x), mm(y))


def lade_fp(fpid):
    lib, name = fpid.split(":")
    pfad = E.PRETTY_DIR if lib == E.LIB else os.path.join(KIFP, lib + ".pretty")
    fp = pcbnew.FootprintLoad(pfad, name)
    if fp is None:
        raise RuntimeError("Footprint fehlt: " + fpid)
    fp.SetFPID(pcbnew.LIB_ID(lib, name))
    return fp


def klasse(netz):
    for name, breite, abstand, netze in E.NETZKLASSEN:
        if netze and netz in netze:
            return name, breite, abstand
    return "Default", 0.20, 0.15


def netzliste():
    """(ref, pin) -> Netzname aus der Schaltplan-Netzliste (kicad-cli sch export netlist)."""
    import subprocess
    import tempfile
    cli = os.environ.get("KICAD_CLI", "/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli")
    tmp = tempfile.mkdtemp()
    ziel = os.path.join(tmp, "netz.net")
    subprocess.run([cli, "sch", "export", "netlist", "--format", "kicadsexpr", "-o", ziel,
                    os.path.join(KICAD, E.PROJEKT + ".kicad_sch")], check=True, stdout=subprocess.DEVNULL)
    import sexp
    baum = sexp.parse(open(ziel, encoding="utf-8").read())[0]
    os.remove(ziel)
    os.rmdir(tmp)
    out = {}
    for netz in sexp.findall(sexp.find(baum, "nets"), "net"):
        name = sexp.find(netz, "name")[1]
        for k in sexp.findall(netz, "node"):
            out[(sexp.find(k, "ref")[1], sexp.find(k, "pin")[1])] = name
    return out


def baue():
    board = pcbnew.BOARD()
    board.SetCopperLayerCount(2)
    ds = board.GetDesignSettings()
    ds.SetCopperLayerCount(2)
    ds.SetBoardThickness(mm(1.6))
    ds.m_CopperEdgeClearance = mm(0.3)
    ds.m_HoleClearance = mm(0.15)       # Untergrenze; 0,25 mm setzt die Regel in brueckenplatine.kicad_dru
    ds.m_MinThroughDrill = mm(0.3)
    ds.m_TrackMinWidth = mm(0.15)
    ds.m_ViasMinSize = mm(0.6)
    ds.m_MinClearance = mm(0.15)
    ds.m_HoleToHoleMin = mm(0.25)
    ds.m_SilkClearance = mm(0.0)

    ecken = UMRISS
    for i in range(len(ecken)):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(pt(*ecken[i]))
        s.SetEnd(pt(*ecken[(i + 1) % len(ecken)]))
        s.SetLayer(pcbnew.Edge_Cuts)
        s.SetWidth(mm(0.1))
        board.Add(s)

    # Netze: massgeblich ist die Netzliste des Schaltplans (kicad-cli), entwurf.py wird dagegen geprueft
    knoten = netzliste()
    netzobj = {}
    for name in sorted(set(knoten.values())):
        ni = pcbnew.NETINFO_ITEM(board, name)
        board.Add(ni)
        netzobj[name.lstrip("/")] = ni
    abweichung = []
    for t in E.TEILE:
        for pin, n in t.pins.items():
            soll = projekt.kinetz(n) if n else None
            ist = knoten.get((t.ref, pin))
            if soll and ist != soll:
                abweichung.append("%s.%s: Entwurf %s, Schaltplan %s" % (t.ref, pin, soll, ist))
    if abweichung:
        raise RuntimeError("Schaltplan und Entwurf weichen ab: %s" % abweichung[:10])

    fps = {}
    for t in E.TEILE:
        if t.ref not in PLATZ:
            raise RuntimeError("keine Lage fuer " + t.ref)
        x, y, rot, seite = PLATZ[t.ref]
        fp = lade_fp(t.footprint)
        fp.SetReference(t.ref)
        fp.SetValue(t.wert)
        board.Add(fp)
        fp.SetPosition(pt(x, y))
        fp.SetOrientationDegrees(rot)
        if seite == "B":
            fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_TOP_BOTTOM)
        fp.SetPath(pcbnew.KIID_PATH("/" + uid("sym", t.ref)))
        fp.SetSheetname("/")
        fp.SetSheetfile(E.PROJEKT + ".kicad_sch")
        attr = fp.GetAttributes()
        if t.selbst:
            attr |= pcbnew.FP_EXCLUDE_FROM_POS_FILES | pcbnew.FP_EXCLUDE_FROM_BOM
        fp.SetAttributes(attr)
        if t.dnp:
            fp.SetDNP(True)
        fp.SetField("Description", t.beschreibung)
        fp.SetField("Datasheet", "" if t.datenblatt == "~" else t.datenblatt)
        # gleiche Felder wie im Schaltplan (auch leer bei Loetpads/-bruecken), sonst meldet der Abgleich sie
        for feld, wert in (("LCSC", t.lcsc), ("MPN", t.mpn), ("Hersteller", t.hersteller)):
            fp.SetField(feld, wert)
            f = fp.GetField(feld)
            if f:
                f.SetVisible(False)
        for p in fp.Pads():
            name = knoten.get((t.ref, p.GetNumber()))
            if name:
                p.SetNet(netzobj[name.lstrip("/")])
        fps[t.ref] = fp
    return board, fps, netzobj


def courtyard_pruefen(fps):
    boxen = []
    for ref, fp in fps.items():
        fp.BuildCourtyardCaches()
        seite = pcbnew.B_CrtYd if fp.IsFlipped() else pcbnew.F_CrtYd
        poly = fp.GetCourtyard(seite)
        if poly.OutlineCount() == 0:
            continue
        boxen.append((ref, poly, fp.IsFlipped()))
    fehler = []
    for i in range(len(boxen)):
        for j in range(i + 1, len(boxen)):
            a, b = boxen[i], boxen[j]
            if a[2] != b[2]:
                continue
            if a[1].Collide(b[1]):
                fehler.append("%s <-> %s" % (a[0], b[0]))
    # Rand: Courtyard innerhalb der Platine; keiner in der Antennen-Sperrflaeche; Bauteile nur zwischen den Stegen
    for ref, poly, _ in boxen:
        bb = poly.BBox()
        l, r, o, u = (pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetTop()),
                      pcbnew.ToMM(bb.GetBottom()))
        if ref == "Z1":
            continue
        if E.teil(ref).selbst and ref.startswith("J"):
            # unbestuecktes XH: das Kunststoffgehaeuse darf in die Sperrflaeche ragen (nur Kupfer ist verboten),
            # die Pads nicht
            u = max(pcbnew.ToMM(p.GetBoundingBox().GetBottom()) for p in fps[ref].Pads())
        if u > ANTENNE_Y and l < ANTENNE_X:
            fehler.append("%s in der Antennen-Sperrflaeche (Courtyard unten %.2f)" % (ref, u))
        if l < 0 or r > BREITE or o < 0 or u > HOEHE:
            fehler.append("%s ragt ueber den Rand" % ref)
        if not E.teil(ref).selbst and ref not in LINKS and (l < INNEN_L - 1e-6 or r > INNEN_R + 1e-6):
            fehler.append("%s unter einem Steg der Stiftleiste (x %.2f..%.2f)" % (ref, l, r))
    return fehler


def koerper_rand(fps):
    """JLC Economic (ohne Nutzenrand): Bauteile und Bahnen > 0,3 mm vom Rand (JLC PCB Assembly FAQs Part 2); hier
    mindestens 0,5 mm Pad zur Kante. Loetpads und Zero sind kein JLC-Teil."""
    out = []
    for ref, fp in fps.items():
        if E.teil(ref).selbst:
            continue
        for p in fp.Pads():
            bb = p.GetBoundingBox()
            l, r, o, u = (pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetTop()),
                          pcbnew.ToMM(bb.GetBottom()))
            d = min(l, BREITE - r, o, HOEHE - u)
            if d < 0.5 - 1e-6:
                out.append("%s.%s %.2f mm" % (ref, p.GetNumber(), d))
                break
    return out


# ------------------------------------------------------------------ Router-Anbindung
F, B = RT.F, RT.B

# Sperrflaechen fuer den Router (x0, y0, x1, y1, Lagen). Sie sperren auch Vias des Routers.
SPERREN = [
    # Antennen-Freiraum: kein Kupfer auf keiner Lage (dieselbe Flaeche steht als Sperrflaeche in der Platine)
    ((0.0, round(ANTENNE_Y - 0.3, 3), round(ANTENNE_X + 0.3, 3), HOEHE), (F, B)),
]

# Reihenfolge: Signale zuerst und nur auf F.Cu (erst im Wiederholungslauf mit Vias), dann die Versorgung.
SIGNALE = ["ILIM", "PWR_MASCH", "TX_M", "RX_M", "TX_D", "RX_D", "M_RX_Y", "M_RX", "M_TX", "M_TX_A",
           "D_RX_Y", "D_RX", "D_TX", "D_TX_A", "SENSOR", "SENS_TEIL", "SENS_NTC", "SENS_1W", "SENS_SIG",
           "LECK_SIG", "LECK", "LECK_ERR"]
# GND-Pads, die ohne eigene Via an der Flaeche haengen duerfen: U2.5 (unter U2 voll in der oberen Flaeche, daneben
# U2.4/Vias), JP1.2 (Loetbruecke unten, liegt direkt in der unteren Flaeche)
GND_OHNE_VIA_OK = {"U2.5", "JP1.2"}
# Netze an den Loetbruecken (Unterseite) brauchen von Anfang an Vias
UNTEN = {"SENSOR", "SENS_TEIL", "SENS_NTC", "SENS_1W", "SENS_SIG"}
VERSORGUNG = ["V5_ZERO", "V5_LIM", "V5_MASCH", "+3V3"]
ABSTAND_PLUS = 0.03          # Reserve des Routers auf die Netzklassen-Abstaende (Raster 0,1 mm)


def pad_form(p, netz, abst, mitte=None):
    """Kupferform eines Pads fuer den Router; bei laenglichen Pads (und den fast quadratischen Pads der ICs) die
    Ausfuehrungsrichtung nach aussen (f.aussen = (ax, ay, halbe Padlaenge))."""
    pos = p.GetPosition()
    cx, cy = pcbnew.ToMM(pos.x), pcbnew.ToMM(pos.y)
    try:
        size = p.GetSize(pcbnew.F_Cu)
    except TypeError:
        size = p.GetSize()
    w, h = pcbnew.ToMM(size.x), pcbnew.ToMM(size.y)
    rot = -math.radians(p.GetOrientationDegrees())
    lagen = set()
    if p.IsOnLayer(pcbnew.F_Cu):
        lagen.add(F)
    if p.IsOnLayer(pcbnew.B_Cu):
        lagen.add(B)
    if p.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH:
        d = pcbnew.ToMM(p.GetDrillSize().x)
        return RT.Form("kreis", {F, B}, None, 0.25, cx=cx, cy=cy, r=d / 2.0, bohr=d / 2.0)
    bohr = 0.0
    smd = p.GetAttribute() == pcbnew.PAD_ATTRIB_SMD
    if p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH:
        bohr = pcbnew.ToMM(max(p.GetDrillSize().x, p.GetDrillSize().y)) / 2.0
    form = p.GetShape(pcbnew.F_Cu) if hasattr(p, "GetShape") else None
    if form == pcbnew.PAD_SHAPE_CIRCLE:
        return RT.Form("kreis", lagen, netz, abst, cx=cx, cy=cy, r=w / 2.0, bohr=bohr, smd=smd)
    if form == pcbnew.PAD_SHAPE_OVAL and abs(w - h) > 1e-3:
        # Langloch-Pad (XH): Strecke mit halber Padbreite, damit die Bahnen nicht in den runden Ecken enden
        th = math.radians(p.GetOrientationDegrees())
        halb = abs(w - h) / 2.0
        ax, ay = (math.cos(th), -math.sin(th)) if w > h else (math.sin(th), math.cos(th))
        return RT.Form("seg", lagen, netz, abst, x1=cx - ax * halb, y1=cy - ay * halb, x2=cx + ax * halb,
                       y2=cy + ay * halb, hw=min(w, h) / 2.0, bohr=bohr, smd=smd)
    f = RT.Form("rect", lagen, netz, abst, cx=cx, cy=cy, hw=w / 2.0, hh=h / 2.0, rot=rot, bohr=bohr, smd=smd)
    if mitte is not None and not bohr:
        th = math.radians(p.GetOrientationDegrees())
        achsen = [((math.cos(th), -math.sin(th)), w / 2.0), ((math.sin(th), math.cos(th)), h / 2.0)]
        ic = p.GetParentFootprint().GetReference().startswith("U")
        if abs(w - h) > 0.1:
            (ax, ay), halb = achsen[0] if w > h else achsen[1]
        elif ic:
            # fast quadratisch (WSON): Richtung der groessten Ablage von der Bauteilmitte
            (ax, ay), halb = max(achsen, key=lambda a: abs((cx - mitte[0]) * a[0][0] + (cy - mitte[1]) * a[0][1]))
        else:
            return f
        dot = (cx - mitte[0]) * ax + (cy - mitte[1]) * ay
        if abs(dot) > 0.2:
            if dot < 0:
                ax, ay = -ax, -ay
            f.aussen = (ax, ay, halb)
    return f


def padmitte(fps, ref, nr):
    for p in fps[ref].Pads():
        if p.GetNumber() == nr:
            return (round(pcbnew.ToMM(p.GetPosition().x), 4), round(pcbnew.ToMM(p.GetPosition().y), 4))
    raise KeyError("%s.%s" % (ref, nr))


def feste_fuehrung(fps):
    """Kupfer, das der Router nicht ausdruecken soll: die 5-V-Schiene J1.1 <-> J2.1 (Display-Strom) als gerade
    Bahn 0,5 mm auf B.Cu durch die Luecken zwischen den Stiften (5V/GND links, TX/RX rechts); F.Cu bleibt fuer die
    Bauteile frei. Die anderen V5_MASCH-Pads schliesst der Router ueber Vias an die Schiene an (Anker).
    Liefert (bahnen, vias, erledigt, anker) wie Rev. A."""
    bahnen, vias, erledigt, anker = [], [], {}, {}

    def b(net, w, lage, *pk):
        for a, c in zip(pk, pk[1:]):
            bahnen.append((round(a[0], 4), round(a[1], 4), round(c[0], 4), round(c[1], 4), lage, w, net))

    j11, j21 = padmitte(fps, "J1", "1"), padmitte(fps, "J2", "4")      # J2: Pin 4 oben = 5V
    b("V5_MASCH", 0.5, B, j11, j21)
    erledigt["V5_MASCH"] = {"J2.4"}
    # GND-Pins der XH-Footprints sind durchkontaktiert und haengen an beiden Masseflaechen
    for ref, nr in (("J1", "2"), ("J2", "3"), ("J3", "2"), ("J4", "1")):
        erledigt.setdefault("GND", set()).add(ref + "." + nr)
    for x in (10.3, 14.8, 17.3, 20.3):
        anker.setdefault("V5_MASCH", []).append((x, j11[1], {B}))
    return bahnen, vias, erledigt, anker


def routing_lauf(fps, reihenfolge, mit_vias=()):
    """Ein vollstaendiger Lauf: Hindernisse, feste Fuehrung, Signale, Versorgung. GND folgt danach (Fanout)."""
    r = RT.Router(0.0, 0.0, BREITE, HOEHE, g=0.1, rand_abstand=RAND_SEITE, via_d=0.6)
    for (box, lagen) in SPERREN:
        r.sperrflaeche(*box, lagen=lagen)
    anschluss = {}   # netz -> [(Form, Lagen, Padname)]
    for ref, fp in fps.items():
        mitte = (pcbnew.ToMM(fp.GetPosition().x), pcbnew.ToMM(fp.GetPosition().y))
        for p in fp.Pads():
            if not (p.IsOnLayer(pcbnew.F_Cu) or p.IsOnLayer(pcbnew.B_Cu)) and p.GetAttribute() != pcbnew.PAD_ATTRIB_NPTH:
                continue          # reine Pastenoeffnung (Modul-Massepad): kein Hindernis
            net = p.GetNetname().lstrip("/")
            _, _, abst = klasse(net) if net else ("", 0, 0.15)
            f = pad_form(p, net if net else None, abst, mitte)
            f.name = "%s.%s" % (ref, p.GetNumber())
            r.add(f)
            if net and not net.startswith("unconnected"):
                anschluss.setdefault(net, []).append((f, set(f.lagen), f.name))
    tracks, vias = [], []
    bahnen, fvias, erledigt, anker = feste_fuehrung(fps)
    for (x1, y1, x2, y2, lage, w, net) in bahnen:
        _, _, ab = klasse(net)
        r.add(RT.Form("seg", {lage}, net, ab, x1=x1, y1=y1, x2=x2, y2=y2, hw=w / 2.0))
        tracks.append((x1, y1, x2, y2, lage, w, net))
    for (x, y, net) in fvias:
        _, _, ab = klasse(net)
        r.add(RT.Form("kreis", {F, B}, net, ab, cx=x, cy=y, r=0.3, bohr=0.15))
        vias.append((x, y, net))
    for net, weg in erledigt.items():
        anschluss[net] = [a for a in anschluss.get(net, []) if a[2] not in weg]
    for net, pkte in anker.items():
        for (x, y, lg) in pkte:
            fa = RT.Form("kreis", set(lg), net, 0.15, cx=x, cy=y, r=0.1)
            fa.name = "%s-Anker" % net
            anschluss.setdefault(net, []).append((fa, set(lg), fa.name))
    protokoll, fehlnetze = [], set()
    for net in reihenfolge:
        pads = anschluss.get(net, [])
        if len(pads) < 2:
            continue
        _, breite, abst = klasse(net)
        via_ok = net in VERSORGUNG or net in mit_vias
        ok = r.verlege(net, [(f, l) for (f, l, n) in pads], breite, abst + ABSTAND_PLUS, via_ok=via_ok,
                       protokoll=protokoll)
        if not ok:
            fehlnetze.add(net)
    return r, tracks, vias, anschluss, protokoll, fehlnetze


def gnd_fanout(r, anschluss, tracks, vias):
    """Je GND-Pad eine kurze Bahn auf eine Via (B.Cu-Flaeche); Modul-Massepad 41 nur ueber die Flaechen."""
    fehler = []

    def via_suchen(f, lage):
        cx = (f.bbox[0] + f.bbox[2]) / 2.0
        cy = (f.bbox[1] + f.bbox[3]) / 2.0
        for rad in (0.6, 0.75, 0.9, 1.1, 1.3, 1.6, 1.9, 2.2, 2.6, 3.0):
            for k in range(32):
                a = 2 * math.pi * k / 32.0
                vx = round((cx + rad * math.cos(a)) / 0.05) * 0.05
                vy = round((cy + rad * math.sin(a)) / 0.05) * 0.05
                if not r.via_frei("GND", vx, vy, 0.18):
                    continue
                if not r.seg_frei("GND", cx, cy, vx, vy, 0.15, lage, 0.18, schritte=24):
                    continue
                return (vx, vy, cx, cy)
        return None

    for (f, lagen, name) in anschluss.get("GND", []):
        lage = F if F in lagen else B
        res = via_suchen(f, lage)
        if res is None:
            fehler.append(name)
            continue
        vx, vy, cx, cy = res
        r.add(RT.Form("kreis", {F, B}, "GND", 0.15, cx=vx, cy=vy, r=0.3, bohr=0.15))
        r.add(RT.Form("seg", {lage}, "GND", 0.15, x1=cx, y1=cy, x2=vx, y2=vy, hw=0.15))
        vias.append((vx, vy, "GND"))
        tracks.append((round(cx, 4), round(cy, 4), vx, vy, lage, 0.3, "GND"))
    return fehler


def main():
    board, fps, netzobj = baue()
    kollisionen = courtyard_pruefen(fps)
    print("Platine %.1f x %.1f mm" % (BREITE, HOEHE))
    print("Courtyard-Probleme:", kollisionen if kollisionen else "keine")
    print("Naeher als 2,5 mm am Rand:", koerper_rand(fps) or "keine")
    ziel = os.path.join(KICAD, E.PROJEKT + ".kicad_pcb")
    if "--nur-platz" in sys.argv:
        for ref, fp in fps.items():
            fp.Reference().SetLayer(pcbnew.F_Fab)
            fp.Reference().SetTextSize(pcbnew.VECTOR2I(mm(0.45), mm(0.45)))
            fp.Reference().SetTextThickness(mm(0.07))
            fp.Value().SetVisible(False)
        board.Save(ziel)
        projekt.schreiben()
        return 0

    import random
    import time
    grund = SIGNALE + VERSORGUNG
    reihenfolge = list(grund)
    mit_vias = set(UNTEN)
    schwierig = []
    gnd_fehler = None
    letzter = int(os.environ.get("BP_VERSUCHE", "8"))
    for versuch in range(1, letzter + 1):
        t0 = time.time()
        r, tracks, vias, anschluss, protokoll, fehlnetze = routing_lauf(fps, reihenfolge, mit_vias)
        print("Versuch %d (%.0f s): nicht verlegt %s" % (versuch, time.time() - t0, sorted(fehlnetze)))
        sys.stdout.flush()
        if not fehlnetze:
            # Alles verlegt: jedes GND-Pad oben braucht seine eigene Via, sonst kann es mit einer abgeschnittenen
            # Teilflaeche allein bleiben (R17.2 zwischen D_RX_Y, M_TX_A und V5_MASCH)
            gnd_fehler = gnd_fanout(r, anschluss, tracks, vias)
            rest = sorted(set(gnd_fehler) - GND_OHNE_VIA_OK)
            if not rest or versuch == letzter:
                break
            print("  GND-Pads ohne Via %s: neue Reihenfolge" % rest)
            gnd_fehler = None
            random.Random(100 + versuch).shuffle(reihenfolge)
            continue
        for n in sorted(fehlnetze):
            if n in SIGNALE and n in mit_vias:
                pass
            elif n in SIGNALE and versuch >= 2:
                mit_vias.add(n)              # Signal scheitert wiederholt auf F.Cu allein: Vias erlauben
            if n in schwierig:
                schwierig.remove(n)
            schwierig.insert(0, n)
        frueher = [n for n in schwierig if n not in fehlnetze]
        if versuch >= 4:
            random.Random(versuch).shuffle(frueher)
        vorn = [n for n in schwierig if n in fehlnetze] + frueher
        reihenfolge = vorn + [n for n in grund if n not in vorn]
    if protokoll:
        print("Nicht verlegt:", protokoll)
    if gnd_fehler is None:
        gnd_fehler = gnd_fanout(r, anschluss, tracks, vias)
    print("GND-Pads ohne eigene Via (ueber die Flaeche angebunden):", gnd_fehler or "keine")
    return schreiben(board, fps, netzobj, r, tracks, vias, ziel, protokoll)


def schreiben(board, fps, netzobj, r, tracks, vias, ziel, fehler):
    lagen_map = {F: pcbnew.F_Cu, B: pcbnew.B_Cu}
    alle = list(tracks)
    for net, e in r.ergebnis.items():
        for ((x1, y1, x2, y2, lage), w) in e["seg"]:
            alle.append((x1, y1, x2, y2, lage, w, net))
    for (x1, y1, x2, y2, lage, w, net) in alle:
        t = pcbnew.PCB_TRACK(board)
        t.SetStart(pt(x1, y1))
        t.SetEnd(pt(x2, y2))
        t.SetWidth(mm(w))
        t.SetLayer(lagen_map[lage])
        t.SetNet(netzobj[net])
        board.Add(t)
    via_liste = {}
    for (vx, vy, net) in vias:
        via_liste[(round(vx, 3), round(vy, 3))] = net
    for net, e in r.ergebnis.items():
        for (vx, vy) in e["via"]:
            via_liste[(round(vx, 3), round(vy, 3))] = net
    strecken = {}
    for (x1, y1, x2, y2, lage, w, net) in alle:
        strecken.setdefault((net, lage), []).append((x1, y1, x2, y2))

    def auf_strecke(px, py, s):
        x1, y1, x2, y2 = s
        dx, dy = x2 - x1, y2 - y1
        l2 = dx * dx + dy * dy
        k = 0.0 if l2 == 0 else max(0.0, min(1.0, ((px - x1) * dx + (py - y1) * dy) / l2))
        return math.hypot(px - (x1 + k * dx), py - (y1 + k * dy)) < 0.08

    for (vx, vy), net in sorted(via_liste.items()):
        if net != "GND":      # nur GND hat eine Flaeche; jede andere Via braucht Bahnen auf beiden Lagen
            beide = all(any(auf_strecke(vx, vy, s) for s in strecken.get((net, l), ())) for l in (F, B))
            if not beide:
                print("Via ohne Anschluss auf beiden Lagen weggelassen:", net, vx, vy)
                continue
        v = pcbnew.PCB_VIA(board)
        v.SetPosition(pt(vx, vy))
        v.SetWidth(mm(0.6))
        v.SetDrill(mm(0.3))
        v.SetNet(netzobj[net])
        board.Add(v)

    def zone(lage):
        z = pcbnew.ZONE(board)
        z.SetLayer(lage)
        z.SetNet(netzobj["GND"])
        z.SetAssignedPriority(0)
        z.SetLocalClearance(mm(0.2))
        z.SetMinThickness(mm(0.2))
        z.SetThermalReliefGap(mm(0.25))
        z.SetThermalReliefSpokeWidth(mm(0.3))
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THT_THERMAL)
        ol = z.Outline()
        ol.NewOutline()
        for (x, y) in ((RAND_SEITE, 0.3), (BREITE - RAND_SEITE, 0.3), (BREITE - RAND_SEITE, HOEHE - 0.3),
                       (ANTENNE_X, HOEHE - 0.3), (ANTENNE_X, ANTENNE_Y), (RAND_SEITE, ANTENNE_Y)):
            ol.Append(mm(x), mm(y))
        board.Add(z)
    zone(pcbnew.F_Cu)
    zone(pcbnew.B_Cu)

    # Massevias: Raster 2 mm, wo frei (nicht in Sperrflaechen ausser unter dem Modul)
    n = 0
    y = 1.0
    # nicht in ein GND-Pad setzen (via_frei erlaubt dasselbe Netz; 10.12.2026 lagen zwei Vias im Pad J4.1)
    gnd_pads = [p for f in fps.values() for p in f.Pads() if p.GetNetname() == "GND"]

    def auf_pad(x, y):
        return any(p.HitTest(pt(x, y), mm(0.35)) for p in gnd_pads)

    while y < HOEHE - 0.6:
        x = 1.0
        while x < BREITE - 0.6:
            if r.via_frei("GND", x, y, 0.25) and not auf_pad(x, y):
                v = pcbnew.PCB_VIA(board)
                v.SetPosition(pt(x, y))
                v.SetWidth(mm(0.6))
                v.SetDrill(mm(0.3))
                v.SetNet(netzobj["GND"])
                board.Add(v)
                r.add(RT.Form("kreis", {F, B}, "GND", 0.15, cx=x, cy=y, r=0.3, bohr=0.15))
                n += 1
            x += 2.0
        y += 2.0
    print("Massevias im Raster:", n)

    beschriftung(board, fps)
    tb = board.GetTitleBlock()
    tb.SetTitle("Traegerplatine Z1 - Bestueckplan oben")
    tb.SetRevision("Z1")
    tb.SetDate("2026-12-09")
    tb.SetCompany("Rocket-R58")
    tb.SetComment(0, "31,6 x 26,6 mm, 2 Lagen, 1,6 mm, HASL bleifrei; von Hand: Z1, J1-J4, JP1-JP4 (unten)")
    tb.SetComment(1, "Erzeugt aus werkzeuge/entwurf.py (platine.py)")
    board.SetTitleBlock(tb)
    # Handloetstellen (alle bedrahteten Pads: J1-J4, Stifte des Zero) ueber Waermefallen an die Masse, damit der
    # Loetkolben sie erwaermen kann; SMD-Pads voll (Reflow): Flaecheneinstellung "THT thermal" (siehe zone()).
    # Ausnahme J3 Pin 2 (GND des Sensors): Die Bahnen zu Pin 1 (unten) und Pin 3 laufen links und rechts dicht am Pin
    # vorbei, fuer zwei Speichen ist kein Platz. Der Pin haengt deshalb voll an beiden Masseflaechen (beim Einloeten
    # etwas laenger heizen).
    for p in fps["J3"].Pads():
        if p.GetNumber() == "2":
            p.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
    antennen_sperre(board)
    filler = pcbnew.ZONE_FILLER(board)
    filler.Fill(board.Zones())
    inseln = inseln_ohne_via(board)
    print("GND-Teilflaechen ohne Via:", inseln or "keine")
    board.Save(ziel)
    projekt.schreiben()
    print("gespeichert:", ziel)
    return 0 if not (fehler or inseln) else 1


def antennen_sperre(board):
    """Sperrflaeche (Regelbereich) an der Keramikantenne des Zero: beide Kupferlagen, keine Bahnen, Vias und
    Flaechen von ANTENNE_Y bis zur Unterkante und von links bis ANTENNE_X (Antenne x 9,78..16,78, y 21,79..23,79: oben 1 mm, rechts 5,5 mm Zugabe, links und unten bis zur
    Kante). Erlaubt sind nur Pads: das Pad von GP6 (P15-10, ohne Netz) liegt darin. Die DRC meldet
    jedes Kupfer darin."""
    z = pcbnew.ZONE(board)
    z.SetIsRuleArea(True)
    z.SetDoNotAllowTracks(True)
    z.SetDoNotAllowVias(True)
    z.SetDoNotAllowZoneFills(True)
    z.SetDoNotAllowPads(False)
    z.SetDoNotAllowFootprints(False)
    ls = pcbnew.LSET()
    ls.AddLayer(pcbnew.F_Cu)
    ls.AddLayer(pcbnew.B_Cu)
    z.SetLayerSet(ls)
    z.SetZoneName("Antenne Zero")
    ol = z.Outline()
    ol.NewOutline()
    for (x, y) in ((0, ANTENNE_Y), (ANTENNE_X, ANTENNE_Y), (ANTENNE_X, HOEHE), (0, HOEHE)):
        ol.Append(mm(x), mm(y))
    board.Add(z)


def inseln_ohne_via(board):
    """Jede Teilflaeche der GND-Flaechen braucht mindestens eine GND-Via (sonst haengt sie nur an ihren Pads und
    ist von der Masse getrennt: im ersten Lauf das Pad JP1.2). Liefert [(Lage, x0, y0, x1, y1, Pads)]."""
    vias = [t.GetPosition() for t in board.GetTracks()
            if t.GetClass() == "PCB_VIA" and t.GetNetname() == "GND"]
    pads = [(f.GetReference() + "." + p.GetNumber(), p.GetPosition()) for f in board.Footprints()
            for p in f.Pads() if p.GetNetname() == "GND"]
    fehlt = []
    for z in board.Zones():
        if z.GetNetname() != "GND":
            continue
        lage = z.GetLayer()
        gefuellt = z.GetFilledPolysList(lage)
        for i in range(gefuellt.OutlineCount()):
            poly = pcbnew.SHAPE_POLY_SET()
            poly.AddOutline(gefuellt.Outline(i))
            if any(poly.Contains(v) for v in vias):
                continue
            bb = gefuellt.Outline(i).BBox()
            fehlt.append((board.GetLayerName(lage), round(pcbnew.ToMM(bb.GetLeft()), 2), round(pcbnew.ToMM(bb.GetTop()), 2),
                          round(pcbnew.ToMM(bb.GetRight()), 2), round(pcbnew.ToMM(bb.GetBottom()), 2),
                          [n for (n, pos) in pads if poly.Contains(pos)]))
    return fehlt


# Beschriftung der Anschluesse: Namen aus Sicht des jeweiligen Geraets (an diesem Pin endet dessen Ader), neben dem
# Pin innerhalb des Gehaeuseumrisses (J1 links der Pins, J2/J3 rechts). Pin 1 markiert das Dreieck im Footprint.
PAD_TEXT = {"J1": {"1": "5V", "2": "GND", "3": "TX", "4": "RX"},
            "J2": {"4": "5V", "3": "GND", "2": "RX", "1": "TX"},
            "J3": {"4": "3V3", "3": "SIG", "2": "GND", "1": "5V"},
            "J4": {"1": "GND", "2": "SIG"}}
JP_TEXT = {"JP1": "P", "JP2": "NTC", "JP3": "1W", "JP4": "1W"}


def beschriftung(board, fps):
    """Siebdruck (JLC: Schrift >= 0,8 mm hoch, Strich 0,15 mm). Referenzen nur in der Fab-Lage (Bestueckplan)."""
    for ref, fp in fps.items():
        rt = fp.Reference()
        fab = pcbnew.B_Fab if fp.IsFlipped() else pcbnew.F_Fab
        rt.SetLayer(fab)
        if not ref.startswith(("Z", "J")) or ref.startswith("JP"):
            rt.SetPosition(fp.GetPosition())          # Referenz mittig auf dem Teil (Bestueckplan eindeutig)
            senkrecht = round(fp.GetOrientationDegrees()) % 180 == 90
            rt.SetTextAngleDegrees(90 if senkrecht else 0)
            rt.SetTextSize(pcbnew.VECTOR2I(mm(0.4), mm(0.4)))
            rt.SetTextThickness(mm(0.06))
        for g in list(fp.GraphicalItems()):           # Fab-Texte der Bibliothek (${REFERENCE}) weg, sonst doppelt
            if g.GetLayer() == fab and g.GetClass() in ("PTEXT", "PCB_TEXT"):
                fp.Remove(g)
        rt.SetTextSize(pcbnew.VECTOR2I(mm(0.45), mm(0.45)))
        rt.SetTextThickness(mm(0.07))
        fp.Value().SetVisible(False)
        for g in list(fp.GraphicalItems()):          # Siebdruck ausserhalb der Platine weg
            if g.GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS):
                bb = g.GetBoundingBox()
                l, r = pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetRight())
                u = pcbnew.ToMM(bb.GetBottom())
                unten = HOEHE - 0.15
                if u > unten or r > BREITE - 0.15 or l < 0.15 or pcbnew.ToMM(bb.GetTop()) < 0.15:
                    fp.Remove(g)

    def text(s, x, y, h, lage=pcbnew.F_SilkS, links=False, drehung=0, breite=None):
        tx = pcbnew.PCB_TEXT(board)
        tx.SetText(s)
        tx.SetLayer(lage)
        tx.SetTextSize(pcbnew.VECTOR2I(mm(breite or h), mm(h)))
        tx.SetTextThickness(mm(0.15))
        tx.SetPosition(pt(x, y))
        if drehung:
            tx.SetTextAngleDegrees(drehung)
        if links:
            tx.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_LEFT)
        if lage == pcbnew.B_SilkS:
            tx.SetMirrored(True)
        board.Add(tx)
        return tx

    for ref, namen in PAD_TEXT.items():
        dx = -2.35 if ref in ("J1", "J4") else 2.35
        for nr, s in namen.items():
            x, y = padmitte(fps, ref, nr)
            text(s, round(x + dx, 3), y, 0.8, breite=0.6)
            # Unterseite: gleiche Belegung (unter einer eingeloeteten XH-Buchse ist die Oberseite verdeckt)
            text(s, round(x + dx, 3), y, 0.8, lage=pcbnew.B_SilkS, breite=0.6)
    # Namen senkrecht zwischen Pins und Zero
    text("MASCHINE", J_X + 1.85, J_Y1 + 3.75, 0.8, drehung=90, breite=0.65)
    text("DISPLAY", BREITE - J_X - 1.85, J_Y1 + 3.75, 0.8, drehung=90, breite=0.65)
    text("SENSOR", BREITE - J_X - 1.85, J3_Y1 + 3.75, 0.8, drehung=90, breite=0.65)
    text("LECK", J_X + 1.85, 17.45, 0.8, drehung=90, breite=0.65)
    # Unterseite (gespiegelt, von hinten lesbar): unter J1 und J4 dieselbe Belegung, neben J4 "NASS"
    text("NASS", J_X + 1.85, 17.45, 0.8, lage=pcbnew.B_SilkS, drehung=90, breite=0.65)
    # Loetbruecken (Unterseite): Kuerzel ueber der Bruecke
    for ref, s in JP_TEXT.items():
        x, y = PLATZ[ref][0], PLATZ[ref][1]
        text(s, x, round(y - 1.5, 3), 0.7, lage=pcbnew.B_SilkS, breite=0.6)
    # Kurzanleitung direkt unter den Loetbruecken zwischen den Stiftreihen (bis in die Sperrflaeche: Siebdruck dort
    # erlaubt, nur Kupfer nicht). Schrift 0,9 mm hoch, Strich 0,15 mm (JLC: >= 0,8 mm / 0,15 mm).
    for i, s in enumerate(ANLEITUNG):
        text(s, ANL_X, round(ANL_Y0 + ANL_ABST * i, 3), 0.9, lage=pcbnew.B_SilkS, breite=0.6)
    # Name, Revision, Aufbau links unter J4 (in der Sperrflaeche, nur Siebdruck)
    for i, s in enumerate(("ROCKET R58", "TRÄGER Z1", "12/2026", "USB-C OBEN")):
        text(s, 3.8, round(21.75 + 1.35 * i, 3), 0.8, lage=pcbnew.B_SilkS, breite=0.55)
    eule(board, ZX, EULE_Y)


# Kurzanleitung Sensor J3 (Zeilen von oben nach unten), unter den Loetbruecken
ANLEITUNG = ("SENSOR J3: NUR EINE", "P = DRUCK 0,5-4,5 V", "NTC = 10k GEGEN GND",
             "1W+1W = DS18B20, 3V3", "OFFEN = KEIN SENSOR")
ANL_X, ANL_Y0, ANL_ABST = 15.75, 20.6, 1.2
EULE_Y = 5.2          # Mitte der Eule (Koerper), oben zwischen den Stiftreihen, ueber den Loetbruecken
EULE_STRICH = 0.2     # mm, JLC-Minimum 0,15 mm


def eule(board, cx, cy):
    """Eule auf B.SilkS: schielende Kulleraugen, Espressotasse in den Fluegeln, darunter "UHU BRÜHT". Etwa 8 x 10,7 mm
    (ohne Schrift), Linien 0,2 mm. Koordinaten relativ zur Koerpermitte; die Eule ist bis auf Pupillen und
    Tassenhenkel symmetrisch, das Spiegeln der Unterseite stoert also nicht."""
    def p(x, y):
        return pt(round(cx + x, 3), round(cy + y, 3))

    def linie(punkte, geschlossen=False):
        pk = list(punkte) + ([punkte[0]] if geschlossen else [])
        for (x1, y1), (x2, y2) in zip(pk, pk[1:]):
            s = pcbnew.PCB_SHAPE(board)
            s.SetShape(pcbnew.SHAPE_T_SEGMENT)
            s.SetStart(p(x1, y1))
            s.SetEnd(p(x2, y2))
            s.SetWidth(mm(EULE_STRICH))
            s.SetLayer(pcbnew.B_SilkS)
            board.Add(s)

    def kreis(x, y, r, voll=False):
        s = pcbnew.PCB_SHAPE(board)
        s.SetShape(pcbnew.SHAPE_T_CIRCLE)
        s.SetCenter(p(x, y))
        s.SetEnd(p(x + r, y))
        s.SetWidth(mm(EULE_STRICH))
        s.SetFilled(voll)
        s.SetLayer(pcbnew.B_SilkS)
        board.Add(s)

    rx, ry, ky = 4.0, 4.3, 1.0                       # Koerper: Ellipse um (0, ky)
    linie([(rx * math.cos(a * math.pi / 24), ky + ry * math.sin(a * math.pi / 24)) for a in range(48)], True)
    for sx in (-1, 1):                               # Federohren
        linie([(sx * 2.8, -2.07), (sx * 3.3, -4.6), (sx * 1.4, -3.03)])
    for sx in (-1, 1):                               # Kulleraugen
        kreis(sx * 1.5, -1.3, 1.25)
    kreis(-0.95, -1.05, 0.42, voll=True)            # Pupillen: beide zur Nase, verschieden hoch
    kreis(0.95, -1.6, 0.42, voll=True)
    linie([(-0.35, -0.2), (0.35, -0.2), (0, 0.6)], True)            # Schnabel
    linie([(-1.3, 2.0), (1.3, 2.0), (1.0, 3.7), (-1.0, 3.7)], True)  # Tasse
    linie([(1.22, 2.45), (1.8, 2.5), (1.75, 3.05), (1.1, 3.2)])      # Henkel
    linie([(-1.9, 4.1), (1.9, 4.1)])                                 # Untertasse
    for sx in (-1, 1):                                               # Dampf
        linie([(sx * 0.6, 1.75), (sx * 0.85, 1.45), (sx * 0.6, 1.15), (sx * 0.85, 0.85)])
    linie([(-3.4, -0.2), (-3.1, 1.6), (-2.35, 2.55), (-1.5, 2.8)])  # Fluegel links an die Tasse
    linie([(3.4, -0.2), (3.1, 1.6), (2.5, 2.45), (2.05, 2.7)])      # Fluegel rechts an den Henkel
    for sx in (-1, 1):                                               # Fuesse: je drei Krallen
        for dx in (-0.4, 0, 0.4):
            linie([(sx * 1.3 + dx, 5.3), (sx * 1.3 + dx, 5.95)])
    tx = pcbnew.PCB_TEXT(board)
    tx.SetText("UHU BRÜHT")
    tx.SetLayer(pcbnew.B_SilkS)
    tx.SetTextSize(pcbnew.VECTOR2I(mm(0.75), mm(1.0)))
    tx.SetTextThickness(mm(0.16))
    tx.SetPosition(p(0, 7.35))
    tx.SetMirrored(True)
    board.Add(tx)


if __name__ == "__main__":
    sys.exit(main())
