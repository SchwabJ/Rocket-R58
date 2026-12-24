# -*- coding: utf-8 -*-
"""Erzeugt die Projekt-Footprints in kicad/traegerplatine.pretty.

JST_XH_1x04_P2.50mm_unbestueckt_L / _R
    Footprint JST XH, 4-polig, Raster 2,50 mm, stehend (B4B-XH-A), Pins untereinander (Lage von Pin 1 siehe unten). Wird nicht
    bestueckt (kein JLC-Teil): selbst zu loeten: wahlweise eine XH-Buchse oder Litzen direkt ein. Bohrung 1,2 mm (XH-Stift
    0,64 mm quadratisch, Diagonale 0,9 mm; Litze 0,5 mm2 etwa 0,9-1,0 mm), Pad 2,4 x 1,9 mm (quer x laengs), Pad 1
    eckig. Gehaeuse 12,4 x 5,75 mm wie der KiCad-Footprint JST_XH_B4B-XH-A_1x04_P2.50mm_Vertical: 2,45 mm ueber die
    aeusseren Pins hinaus, quer 2,35 mm auf der einen und 3,4 mm auf der anderen Seite der Pinreihe. Beide Varianten
    sind DREHUNGEN des KiCad-Footprints (eine Buchse laesst sich drehen, nicht spiegeln): _L Gehaeuse 3,4 mm nach
    links, Pin 1 oben; _R Gehaeuse 3,4 mm nach rechts, Pin 1 UNTEN. Ursprung jeweils am oberen Pin (_L Pin 1,
    _R Pin 4). Bestueckungsdruck: Gehaeuseumriss, Dreieck an Pin 1.
JST_XH_1x02_P2.50mm_unbestueckt_L
    Dasselbe 2-polig (B2B-XH-A, Gehaeuse 7,4 x 5,75 mm) fuer J4 (Lecksensor), Pin 1 oben.
Loetbruecke_2_offen
    Zwei Pads 1,0 x 1,5 mm, Spalt 0,3 mm, ohne Paste (wie KiCad SolderJumper-2_P1.3mm_Open, aber mit einfachen
    Padformen): ab Werk offen, mit einem Loettropfen schliessen.
Waveshare_ESP32-S3-Zero_Steckplatz
    2 x 9 Bohrungen 1,0 mm (Pad 1,5 mm) im Raster 2,54 mm, Reihenabstand 15,24 mm, fuer die ab Werk eingeloeteten
    Stiftleisten des ESP32-S3-Zero-M (Waveshare-Masszeichnung ESP32-S3-Zero-2D-size.jpg). Padnummern = Pinnummern von
    P15 im Waveshare-Schaltplan. Alle 18 Bohrungen durchkontaktiert und verloetet, auch P15-9/10 (GP7/GP6) an der
    Antenne (dort ohne Netz).
    Ursprung = Mitte des Zero, USB-C oben (-y). Kein JLC-Teil. 3D: Waveshare-Modell (kicad/3d/) 2,5 mm ueber der
    Platine (Abstandshalter der Stiftleiste) und zwei KiCad-Stiftleisten 1x09.
"""
import os

HIER = os.path.dirname(os.path.abspath(__file__))
PRETTY = os.path.join(HIER, "..", "kicad", "traegerplatine.pretty")
KIFP = os.environ.get("KICAD_FOOTPRINT_DIR",
                      "/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints")


def _linie(x1, y1, x2, y2, lage, breite):
    return ('\t(fp_line (start %g %g) (end %g %g) (stroke (width %g) (type solid)) (layer "%s"))\n'
            % (x1, y1, x2, y2, breite, lage))


def _rechteck(x1, y1, x2, y2, lage, breite):
    return "".join(_linie(*a, lage, breite) for a in
                   [(x1, y1, x2, y1), (x2, y1, x2, y2), (x2, y2, x1, y2), (x1, y2, x1, y1)])


def _kopf(name, descr, tags, attr):
    return ['(footprint "%s"\n' % name,
            '\t(version 20241229)\n\t(generator "traegerplatine_footprints")\n\t(layer "F.Cu")\n',
            '\t(descr "%s")\n' % descr, '\t(tags "%s")\n' % tags,
            '\t(property "Reference" "REF**" (at 0 -3.2 0) (layer "F.Fab") (effects (font (size 0.6 0.6) (thickness 0.1))))\n',
            '\t(property "Value" "%s" (at 0 3.2 0) (layer "F.Fab") (effects (font (size 0.6 0.6) (thickness 0.1))))\n' % name,
            '\t(attr %s)\n' % attr]


def xh_1x04(seite, n=4):
    """seite "L": Gehaeuse 3,4 mm nach -x (links), "R": nach +x. n Pins (4: J1-J3, 2: J4)."""
    name = "JST_XH_1x%02d_P2.50mm_unbestueckt_%s" % (n, seite)
    aussen, innen = 3.4, 2.35
    x0, x1 = (-aussen, innen) if seite == "L" else (-innen, aussen)
    y0, y1 = -2.45, (n - 1) * 2.5 + 2.45
    s = _kopf(name, "JST XH %d-polig 2,50 mm stehend (B%dB-XH-A), unbestueckt: XH-Buchse oder Litzen 0,5 mm2 "
                    "direkt einloeten; Bohrung 1,2 mm" % (n, n), "JST XH unbestueckt",
              "through_hole exclude_from_pos_files exclude_from_bom")
    s.append(_rechteck(x0, y0, x1, y1, "F.Fab", 0.1))
    s.append(_rechteck(x0 - 0.12, y0 - 0.12, x1 + 0.12, y1 + 0.12, "F.SilkS", 0.15))
    s.append(_rechteck(x0 - 0.1, y0 - 0.1, x1 + 0.1, y1 + 0.1, "F.CrtYd", 0.05))
    # Dreieck an Pin 1, zeigt auf Pin 1 (innerhalb des Gehaeuseumrisses): _L ueber Pin 1 (oben), _R unter Pin 1
    if seite == "L":
        s.append('\t(fp_poly (pts (xy -0.45 -1.95) (xy 0.45 -1.95) (xy 0 -1.3)) (stroke (width 0.1) (type solid)) '
                 '(fill yes) (layer "F.SilkS"))\n')
    else:
        u = (n - 1) * 2.5
        s.append('\t(fp_poly (pts (xy -0.45 %g) (xy 0.45 %g) (xy 0 %g)) (stroke (width 0.1) (type solid)) '
                 '(fill yes) (layer "F.SilkS"))\n' % (u + 1.95, u + 1.95, u + 1.3))
    for i in range(n):
        nr = i + 1 if seite == "L" else n - i          # _R: Pin 1 unten
        form = "rect" if nr == 1 else "oval"
        s.append('\t(pad "%d" thru_hole %s (at 0 %g) (size 2.4 1.9) (drill 1.2) (layers "*.Cu" "*.Mask"))\n'
                 % (nr, form, i * 2.5))
    s.append(')\n')
    open(os.path.join(PRETTY, name + ".kicad_mod"), "w", encoding="utf-8").write("".join(s))


def loetbruecke():
    name = "Loetbruecke_2_offen"
    s = _kopf(name, "Loetbruecke 2 Pads 1,0 x 1,5 mm, Spalt 0,3 mm, ab Werk offen, ohne Paste", "solder jumper",
              "smd exclude_from_pos_files exclude_from_bom allow_soldermask_bridges")
    s.append(_rechteck(-1.15, -0.75, 1.15, 0.75, "F.Fab", 0.1))
    s.append(_rechteck(-1.4, -1.0, 1.4, 1.0, "F.CrtYd", 0.05))
    for nr, x in (("1", -0.65), ("2", 0.65)):
        s.append('\t(pad "%s" smd roundrect (at %g 0) (size 1.0 1.5) (layers "F.Cu" "F.Mask") '
                 '(roundrect_rratio 0.2))\n' % (nr, x))
    s.append(')\n')
    open(os.path.join(PRETTY, name + ".kicad_mod"), "w", encoding="utf-8").write("".join(s))


ZERO_STEP = "${KIPRJMOD}/3d/ESP32-S3-Zero_Waveshare.step"
HEADER_STEP = "${KICAD10_3DMODEL_DIR}/Connector_PinHeader_2.54mm.3dshapes/PinHeader_1x09_P2.54mm_Vertical.step"
ABSTAND_Z = 2.5      # Kunststoffsteg der Stiftleiste: Unterseite des Zero ueber der Traegerplatine (Annahme)


def zero_steckplatz():
    import entwurf as E
    s = ['(footprint "Waveshare_ESP32-S3-Zero_Steckplatz"\n',
         '\t(version 20241229)\n\t(generator "traegerplatine_footprints")\n\t(layer "F.Cu")\n',
         '\t(descr "Waveshare ESP32-S3-Zero(-M): 2 x 9 Bohrungen 1,0 mm, Raster 2,54 mm, Reihenabstand 15,24 mm; '
         'alle 18 durchkontaktiert; Umriss 18 x 23,5 mm")\n',
         '\t(tags "Waveshare ESP32-S3-Zero")\n',
         '\t(property "Reference" "REF**" (at 0 -6 0) (layer "F.Fab") (effects (font (size 0.8 0.8) (thickness 0.12))))\n',
         '\t(property "Value" "ESP32-S3-Zero" (at 0 -4.5 0) (layer "F.Fab") (effects (font (size 0.8 0.8) (thickness 0.12))))\n',
         '\t(attr through_hole exclude_from_pos_files exclude_from_bom)\n']
    # Umriss Zero (Fab) und Courtyard (mit USB-C-Ueberstand 1,23 mm laut 3D-Modell)
    s.append(_rechteck(-9.0, -11.75, 9.0, 11.75, "F.Fab", 0.1))
    s.append(_rechteck(-4.47, -12.98, 4.47, -11.75, "F.Fab", 0.1))          # USB-C-Gehaeuse ueber die Kante
    s.append(_rechteck(-6.02, 9.54, 0.98, 11.54, "F.Fab", 0.1))             # Keramikantenne (3D-Modell, "C3")
    # Courtyard nur unter den Kunststoffstegen der Stiftleisten (2,5 mm breit): Zwischen den Reihen sitzen Bauteile
    # unter dem Zero (bis 2,5 mm hoch: Luft zur Unterseite des Zero, Annahme Steg 2,5 mm)
    for x in (-7.62, 7.62):
        s.append(_rechteck(x - 1.27, -11.75, x + 1.27, 11.75, "F.CrtYd", 0.05))
    for (p, name, reihe, i) in E.ZERO_PINS:
        x = -7.62 if reihe == "L" else 7.62
        y = round(-10.16 + i * 2.54, 3)
        if p in E.ZERO_OHNE:
            continue
        if p in E.ZERO_NPTH:
            s.append('\t(pad "" np_thru_hole circle (at %g %g) (size 1.2 1.2) (drill 1.2) (layers "*.Cu" "*.Mask") (clearance 0.35))\n'
                     % (x, y))
        else:
            form = "rect" if p == "18" else "circle"
            s.append('\t(pad "%s" thru_hole %s (at %g %g) (size 1.5 1.5) (drill 1.0) (layers "*.Cu" "*.Mask"))\n'
                     % (p, form, x, y))
    # 3D: Waveshare-Modell (Ursprung Ecke links an der Antennenkante, y zum USB-C, Oberseite der Zero-Platine bei z 0)
    s.append('\t(model "%s" (offset (xyz -9 -11.75 %g)) (scale (xyz 1 1 1)) (rotate (xyz 0 0 0)))\n'
             % (ZERO_STEP, ABSTAND_Z + 1.6))
    for x in (-7.62, 7.62):
        s.append('\t(model "%s" (offset (xyz %g -10.16 2.54)) (scale (xyz 1 1 1)) (rotate (xyz 180 0 0)))\n'
                 % (HEADER_STEP, x))
    s.append(')\n')
    open(os.path.join(PRETTY, "Waveshare_ESP32-S3-Zero_Steckplatz.kicad_mod"), "w", encoding="utf-8").write("".join(s))


if __name__ == "__main__":
    os.makedirs(PRETTY, exist_ok=True)
    for alt in ("Loetpads_1x04_P2.54_SMD.kicad_mod",):
        if os.path.exists(os.path.join(PRETTY, alt)):
            os.remove(os.path.join(PRETTY, alt))
    xh_1x04("L")
    xh_1x04("R")
    xh_1x04("L", 2)
    loetbruecke()
    zero_steckplatz()
    print("Footprints geschrieben:", PRETTY)
