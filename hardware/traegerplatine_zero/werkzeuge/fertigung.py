# -*- coding: utf-8 -*-
"""Fertigungsdaten fuer JLCPCB aus der fertigen Traegerplatine (2 Lagen, Bestueckung nur oben, JLC Economic):
  * ERC- und DRC-Bericht (kicad-cli, DRC mit Abgleich Schaltplan <-> Platine)
  * Gerber (2 Lagen) + Bohrdaten -> fertigung/traegerplatine_zero_gerber.zip
  * BOM.csv / CPL.csv im JLC-Format. Nicht enthalten: J1, J2 (Loetpads fuer die Adern) und Z1 (das Zero mit seinen
    Lochreihen, selbst gesteckt und geloetet).
    CPL aus der kicad-cli-Positionsdatei, korrigiert mit fertigung/jlc_rotation_korrektur.csv (jlc_rotation.py)
  * Bestueckplan (PDF), Schaltplan (PDF), STEP-Modell der bestueckten Platine
Aufruf: python3 fertigung.py   (vorher: platine.py; jlc_rotation.py nur, wenn sich Teile geaendert haben)
"""
import csv
import math
import os
import shutil
import subprocess
import sys
import zipfile

HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HIER)
import entwurf as E  # noqa: E402
import jlc_rotation  # noqa: E402

CLI = os.environ.get("KICAD_CLI", "/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli")
KPY = os.environ.get("KICAD_PYTHON",
                     "/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/Current/bin/python3")
KICAD = E.KICAD_DIR
FERT = E.FERT_DIR
SCH = os.path.join(KICAD, E.PROJEKT + ".kicad_sch")
PCB = os.path.join(KICAD, E.PROJEKT + ".kicad_pcb")
LAGEN = "F.Cu,B.Cu,F.Paste,B.Paste,F.SilkS,B.SilkS,F.Mask,B.Mask,Edge.Cuts"


def cli(*args):
    r = subprocess.run([CLI] + list(args), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    print("  kicad-cli", args[0], args[1], "->", r.stdout.strip().splitlines()[-1] if r.stdout.strip() else "ok")
    if r.returncode != 0:
        raise SystemExit("kicad-cli Fehler: " + r.stdout)
    return r.stdout


def berichte():
    cli("sch", "erc", "--format", "report", "--severity-all", "-o", os.path.join(FERT, "erc_bericht.txt"), SCH)
    cli("pcb", "drc", "--format", "report", "--severity-all", "--schematic-parity",
        "-o", os.path.join(FERT, "drc_bericht.txt"), PCB)
    erc = open(os.path.join(FERT, "erc_bericht.txt"), encoding="utf-8").read()
    drc = open(os.path.join(FERT, "drc_bericht.txt"), encoding="utf-8").read()
    # "Footprint errors" enthaelt den Abgleich Schaltplan <-> Platine (z. B. LCSC-Feld nur im Schaltplan geaendert)
    ok = ("Errors 0  Warnings 0" in erc and "Found 0 DRC violations" in drc and "Found 0 unconnected pads" in drc
          and "Found 0 Footprint errors" in drc)
    print("  ERC/DRC fehlerfrei:", ok)
    return ok


def gerber():
    """Gerber + Bohrdaten in einen Arbeitsordner, daraus das ZIP fuer JLC; der Arbeitsordner wird wieder geloescht."""
    ordner = os.path.join(FERT, "gerber_tmp")
    if os.path.isdir(ordner):
        shutil.rmtree(ordner)
    os.makedirs(ordner)
    cli("pcb", "export", "gerbers", "--layers", LAGEN, "--subtract-soldermask", "-o", ordner + "/", PCB)
    cli("pcb", "export", "drill", "--format", "excellon", "--excellon-separate-th", "--generate-map",
        "--map-format", "gerberx2", "-o", ordner + "/", PCB)
    zipname = os.path.join(FERT, E.PROJEKT + "_gerber.zip")
    namen = sorted(os.listdir(ordner))
    with zipfile.ZipFile(zipname, "w", zipfile.ZIP_DEFLATED) as z:
        for n in namen:
            z.write(os.path.join(ordner, n), n)
    shutil.rmtree(ordner)
    print("  Gerber-ZIP:", zipname, len(namen), "Dateien:", " ".join(namen))


def jlc_bestueckt(t):
    return not (t.dnp or t.selbst or not t.lcsc)


def bom():
    gruppen = {}
    for t in E.TEILE:
        if jlc_bestueckt(t):
            gruppen.setdefault((t.lcsc, t.wert, t.footprint), []).append(t.ref)
    ziel = os.path.join(FERT, "BOM.csv")
    with open(ziel, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #", "Manufacturer Part #", "Quantity"])
        for (lcsc, wert, fp), refs in sorted(gruppen.items(), key=lambda kv: kv[1][0]):
            refs.sort(key=lambda r: (r.rstrip("0123456789"), int(r[len(r.rstrip("0123456789")):] or 0)))
            w.writerow([wert, ",".join(refs), fp.split(":")[1], lcsc, E.teil(refs[0]).mpn, len(refs)])
    print("  BOM:", ziel, len(gruppen), "Positionen,", sum(len(v) for v in gruppen.values()), "Teile")


def cpl():
    korr = jlc_rotation.laden()
    # jedes JLC-bestueckte Teil braucht einen belegten Drehungsabgleich (2-polige R/C sind symmetrisch)
    fehlt = sorted({(t.lcsc, t.footprint) for t in E.TEILE
                    if jlc_bestueckt(t) and (t.lcsc, t.footprint) not in korr
                    and not t.footprint.split(":")[1].startswith(("R_", "C_"))})
    for lcsc, fp in fehlt:
        print("  FEHLER: keine JLC-Drehung fuer %s %s -> python3 jlc_rotation.py (braucht lceda.cn)" % (lcsc, fp))
    roh = os.path.join(FERT, "positionen_kicad.csv")
    cli("pcb", "export", "pos", "--format", "csv", "--units", "mm", "--side", "both", "--exclude-dnp",
        "-o", roh, PCB)
    ziel = os.path.join(FERT, "CPL.csv")
    refs = {t.ref: t for t in E.TEILE}
    n = 0
    with open(roh, encoding="utf-8") as f, open(ziel, "w", newline="", encoding="utf-8") as g:
        w = csv.writer(g)
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        for z in csv.DictReader(f):
            t = refs.get(z["Ref"])
            if t is None or not jlc_bestueckt(t):
                continue
            x, y, rk = float(z["PosX"]), float(z["PosY"]), float(z["Rot"])
            th, tx, ty = korr.get((t.lcsc, t.footprint), (0, 0.0, 0.0))
            rj = (rk - th) % 360
            a = math.radians(rj)
            xj = x - (tx * math.cos(a) - ty * math.sin(a))
            yj = y - (tx * math.sin(a) + ty * math.cos(a))
            seite = "Top" if z["Side"].lower().startswith("top") else "Bottom"
            w.writerow([t.ref, "%.4fmm" % xj, "%.4fmm" % yj, seite, "%g" % round(rj, 3)])
            n += 1
    os.remove(roh)          # Rohdatei von kicad-cli: nicht zu JLC hochladen, deshalb nicht liegen lassen
    print("  CPL:", ziel, n, "Bauteile")
    # Gegenprobe: JLC-Footprints mit Mitte/Drehung aus der CPL auf die KiCad-Pads legen (braucht pcbnew)
    r = subprocess.run([KPY, os.path.join(HIER, "cpl_pruefen.py")], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       text=True)
    print("  CPL-Gegenprobe:", r.stdout.strip().splitlines()[-1] if r.stdout.strip() else "keine Ausgabe")
    return not fehlt and r.returncode == 0


def plaene():
    # Bestueckplan: Platine 4,2-fach vergroessert (passt auf A4 neben das Schriftfeld), Referenzen in F.Fab lesbar
    cli("pcb", "export", "pdf", "--layers", "F.Fab,F.SilkS,Edge.Cuts", "--include-border-title", "--mode-single",
        "--scale", "4.2", "-o", os.path.join(FERT, "bestueckplan_oben.pdf"), PCB)
    cli("sch", "export", "pdf", "-o", os.path.join(FERT, "schaltplan_" + E.PROJEKT + ".pdf"), SCH)
    cli("pcb", "export", "step", "--no-dnp", "--subst-models", "-f", "-o", os.path.join(FERT, E.PROJEKT + ".step"), PCB)
    # 3D-Bilder fuer die LIESMICH (bilder/), bei jedem Lauf neu, damit sie zur Platine passen
    bilder = os.path.join(E._MODUL, "bilder")
    os.makedirs(bilder, exist_ok=True)
    for seite, name in (("top", "3d_oben"), ("bottom", "3d_unten")):
        cli("pcb", "render", "--side", seite, "--quality", "high", "--background", "opaque", "-w", "1500", "-h", "1300",
            "-o", os.path.join(bilder, name + ".png"), PCB)
    cli("pcb", "render", "--side", "top", "--quality", "high", "--background", "opaque", "--rotate", "-40,0,25",
        "--perspective", "-w", "1600", "-h", "1200", "-o", os.path.join(bilder, "3d_schraeg.png"), PCB)
    # Dieselben Ansichten ohne Zero: Loetpads aller 18 Stifte, Sperrflaeche unter der Antenne und Bestueckungsdruck
    # sichtbar. Dazu eine Kopie der Platine, in der die 3D-Modelle des Zero (Modul und Stiftleisten) verborgen sind.
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        text = open(PCB, encoding="utf-8").read()
        for modell in ('(model "${KIPRJMOD}/3d/ESP32-S3-Zero_Waveshare.step"',
                       '(model "${KICAD10_3DMODEL_DIR}/Connector_PinHeader_2.54mm.3dshapes/'
                       'PinHeader_1x09_P2.54mm_Vertical.step"'):
            if modell not in text:
                raise SystemExit("Zero-Modell nicht gefunden: " + modell)
            text = text.replace(modell, modell + " (hide yes)")
        kopie = os.path.join(tmp, "ohne_zero.kicad_pcb")
        open(kopie, "w", encoding="utf-8").write(text)
        cli("pcb", "render", "--side", "top", "--quality", "high", "--background", "opaque", "-w", "1500", "-h", "1300",
            "-o", os.path.join(bilder, "3d_oben_ohne_zero.png"), kopie)
        cli("pcb", "render", "--side", "top", "--quality", "high", "--background", "opaque", "--rotate", "-40,0,25",
            "--perspective", "-w", "1600", "-h", "1200", "-o", os.path.join(bilder, "3d_schraeg_ohne_zero.png"), kopie)
        cli("pcb", "render", "--side", "bottom", "--quality", "high", "--background", "opaque", "-w", "1500", "-h",
            "1300", "-o", os.path.join(bilder, "3d_unten_ohne_zero.png"), kopie)
        # Rueckseite gross und ohne die Stifte des Zero: Kurzanleitung der Loetbruecken und Eule gut lesbar
        cli("pcb", "render", "--side", "bottom", "--quality", "high", "--background", "opaque", "--zoom", "1.1",
            "-w", "2400", "-h", "2050", "-o", os.path.join(bilder, "rueckseite.png"), kopie)


if __name__ == "__main__":
    os.makedirs(FERT, exist_ok=True)
    ok = berichte()
    gerber()
    bom()
    ok = cpl() and ok
    plaene()
    sys.exit(0 if ok else 1)
