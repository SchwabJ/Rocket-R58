# -*- coding: utf-8 -*-
"""Schreibt Netzklassen und DRC-Grenzen in die KiCad-Projektdatei (Format KiCad 10).

Wird nach schaltplan.py und nach platine.py aufgerufen: pcbnew.BOARD.Save() ueberschreibt die
Projektdatei mit Standardwerten, deshalb hier zentral nachziehen.
"""
import json
import os

import entwurf as E

HIER = os.path.dirname(os.path.abspath(__file__))
PRO = os.path.join(E.KICAD_DIR, E.PROJEKT + ".kicad_pro")


def kinetz(n):
    """Netzname so, wie KiCad ihn aus dem Schaltplan bildet (lokale Labels: '/NAME')."""
    return n if n in ("GND", "+3V3") else "/" + n


def klasse_json(name, breite, abstand, prio):
    return {"bus_width": 12, "clearance": abstand, "diff_pair_gap": 0.2, "diff_pair_via_gap": 0.25,
            "diff_pair_width": 0.2, "line_style": 0, "microvia_diameter": 0.3, "microvia_drill": 0.1,
            "name": name, "pcb_color": "rgba(0, 0, 0, 0.000)", "priority": prio,
            "schematic_color": "rgba(0, 0, 0, 0.000)", "track_width": breite, "tuning_profile": "",
            "via_diameter": 0.6, "via_drill": 0.3, "wire_width": 6}


def schreiben(sheet_uuid=None):
    pro = {}
    if os.path.exists(PRO):
        try:
            pro = json.load(open(PRO))
        except ValueError:
            pro = {}
    pro.setdefault("meta", {"filename": E.PROJEKT + ".kicad_pro", "version": 3})
    klassen, muster = [], []
    for i, (name, breite, abstand, netze) in enumerate(E.NETZKLASSEN):
        klassen.append(klasse_json(name, breite, abstand, 2147483647 if name == "Default" else i))
        for n in (netze or []):
            muster.append({"netclass": name, "pattern": kinetz(n)})
    pro["net_settings"] = {"classes": klassen, "meta": {"version": 5}, "net_colors": None,
                           "netclass_assignments": None, "netclass_patterns": muster}
    ds = pro.setdefault("board", {}).setdefault("design_settings", {})
    regeln = ds.setdefault("rules", {})
    regeln.update({"min_clearance": 0.15, "min_copper_edge_clearance": 0.3, "min_hole_clearance": 0.15,
                   "min_hole_to_hole": 0.25, "min_through_hole_diameter": 0.3, "min_track_width": 0.15,
                   "min_via_annular_width": 0.13, "min_via_diameter": 0.6, "min_silk_clearance": 0.0,
                   "min_text_height": 0.6, "min_text_thickness": 0.08})
    if sheet_uuid:
        pro["sheets"] = [[sheet_uuid, "Root"]]
    pro.setdefault("libraries", {"pinned_footprint_libs": [], "pinned_symbol_libs": []})
    with open(PRO, "w") as f:
        json.dump(pro, f, indent=2)
    with open(DRU, "w") as f:
        f.write(REGELN)


DRU = os.path.join(E.KICAD_DIR, E.PROJEKT + ".kicad_dru")
# Eigene DRC-Regeln: Bohrabstand 0,25 mm (JLC). Die Grenze in den Board-Einstellungen wirkt als Untergrenze.
REGELN = """(version 1)
(rule "Bohrabstand 0,25 mm"
  (constraint hole_clearance (min 0.25mm)))
"""


if __name__ == "__main__":
    schreiben()
    print("Projektdatei aktualisiert:", PRO)
