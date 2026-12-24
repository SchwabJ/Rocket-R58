# -*- coding: utf-8 -*-
"""Gegenprobe der Bestueckdaten: legt jeden JLC-Footprint (fertigung/jlc_footprints_cache) mit Mitte und Drehung
aus fertigung/CPL.csv auf die Platine und vergleicht seine Pads mit den Pads der KiCad-Platine.
Annahme ueber JLC: CPL-Koordinaten wie in den Gerbern (Y nach oben), Drehung gegen den Uhrzeigersinn von oben.
Gleich weit entfernte Landemuster (JLC vs. KiCad) ergeben Abweichungen bis ca. 0,3 mm; eine falsche Drehung oder
ein falscher Versatz ergibt Millimeter.  Aufruf mit dem Python von KiCad (pcbnew):
  /Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/Current/bin/python3 cpl_pruefen.py
Ausgabe: fertigung/cpl_pruefung.txt, Rueckgabewert 1, wenn ein Teil die Grenze ueberschreitet.
"""
import csv
import json
import math
import os
import sys

import pcbnew

HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HIER)
import entwurf as E  # noqa: E402
import jlc_rotation as J  # noqa: E402

GRENZE_MM = 0.35       # groesste zulaessige Abweichung eines Padmittelpunkts


def main():
    board = pcbnew.LoadBoard(os.path.join(E.KICAD_DIR, E.PROJEKT + ".kicad_pcb"))
    fps = {fp.GetReference(): fp for fp in board.Footprints()}
    zeilen, schlecht = [], 0
    for z in csv.DictReader(open(os.path.join(E.FERT_DIR, "CPL.csv"), encoding="utf-8")):
        ref = z["Designator"]
        t = E.teil(ref)
        mx, my, rj = float(z["Mid X"][:-2]), float(z["Mid Y"][:-2]), float(z["Rotation"])
        d = json.load(open(os.path.join(J.CACHE, t.lcsc + ".json")))
        ox, oy = float(d["x"]), float(d["y"])
        # JLC-Pads (EasyEDA: 10 mil, Y nach unten) -> mm, Y nach oben, je Padnummer gemittelt
        jp = {}
        for s in d["pads"]:
            f = s.split("~")
            jp.setdefault(f[8], []).append(((float(f[2]) - ox) * J.MIL10, -(float(f[3]) - oy) * J.MIL10))
        # gepolte Zweipole: JLC-Padnummer ueber den Pinnamen auf die KiCad-Nummer abbilden (KiCad: 1 = Kathode)
        if t.symbol in J.GEPOLT and d.get("sympins"):
            kath = [n for n, name in d["sympins"].items() if name.upper() in ("K", "C", "CATHODE", "-")]
            anod = [n for n, name in d["sympins"].items() if name.upper() in ("A", "ANODE", "+")]
            jp = {"1": jp[kath[0]], "2": jp[anod[0]]}
        a = math.radians(rj)
        jlc = {}
        for n, pts in jp.items():
            x = sum(p[0] for p in pts) / len(pts)
            y = sum(p[1] for p in pts) / len(pts)
            jlc[n] = (mx + x * math.cos(a) - y * math.sin(a), my + x * math.sin(a) + y * math.cos(a))
        # KiCad-Pads absolut, mm, Y nach oben (wie Gerber und Positionsdatei)
        kp = {}
        for p in fps[ref].Pads():
            if not p.GetNumber() or not p.IsOnLayer(pcbnew.F_Cu):
                continue
            q = p.GetPosition()
            kp.setdefault(p.GetNumber(), []).append((pcbnew.ToMM(q.x), -pcbnew.ToMM(q.y)))
        kpm = {n: (sum(a for a, b in v) / len(v), sum(b for a, b in v) / len(v)) for n, v in kp.items()}
        gem = sorted((set(jlc) & set(kpm)) - J.AUSSCHLUSS.get(t.footprint, set()))
        abw = [(math.hypot(jlc[n][0] - kpm[n][0], jlc[n][1] - kpm[n][1]), n) for n in gem]
        groesste, pad = max(abw)
        ok = groesste <= GRENZE_MM and len(gem) >= 2
        schlecht += 0 if ok else 1
        zeilen.append("%-4s %-9s %-36s Rot %6g  Pads %2d  groesste Abweichung %.3f mm (Pad %s)  %s"
                      % (ref, t.lcsc, d["titel"][:36], rj, len(gem), groesste, pad, "ok" if ok else "FEHLER"))
    bericht = "\n".join(zeilen) + "\n\n%d Teile geprueft, %d ueber %.2f mm\n" % (len(zeilen), schlecht, GRENZE_MM)
    open(os.path.join(E.FERT_DIR, "cpl_pruefung.txt"), "w", encoding="utf-8").write(bericht)
    print(bericht)
    return 1 if schlecht else 0


if __name__ == "__main__":
    sys.exit(main())
