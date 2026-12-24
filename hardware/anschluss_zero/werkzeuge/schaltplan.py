# -*- coding: utf-8 -*-
"""Erzeugt je Schaltung einen KiCad-Schaltplan aus netze.py, prueft ihn mit dem ERC und vergleicht die
Netzliste, die KiCad daraus liest, mit netze.py.

    python3 hardware/anschluss_zero/werkzeuge/schaltplan.py

Zeichenfunktionen (Blatt) kommen aus hardware/traegerplatine_zero/werkzeuge/schaltplan.py.
"""
import importlib.util
import json
import pathlib
import subprocess
import sys
import tempfile

HIER = pathlib.Path(__file__).resolve().parent
ZIEL = HIER.parent / "kicad"
Z1 = HIER.parent.parent / "traegerplatine_zero" / "werkzeuge"
CLI = "/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli"
sys.path[:0] = [str(HIER), str(Z1)]
sys.dont_write_bytecode = True

import entwurf as E            # noqa: E402  (Einstellungen von Z1, hier umgebogen)
import sexp                    # noqa: E402
from sexp import Sym           # noqa: E402
import netze                   # noqa: E402

_spec = importlib.util.spec_from_file_location("schaltplan_z1", Z1 / "schaltplan.py")
S = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(S)


class Teil:
    def __init__(self, ref, symbol, wert, pins):
        self.ref, self.symbol, self.wert, self.pins = ref, symbol, wert, pins


def stecker(name, wert, pins):
    hoch = 2.54 * len(pins) / 2 + 1.27
    return S._symbol(name, "J", wert, "", "~", wert, [S._rechteck(-15.24, hoch, 7.62, -hoch)],
                     [S._pin("passive", 10.16, round((len(pins) - 1) * 1.27 - i * 2.54, 2), 180, n, nr)
                      for i, (nr, n) in enumerate(pins)], (-15.24, hoch + 1.27), (-15.24, -hoch - 2.54))


def symbole():
    links = [(14, "VCC", "power_in"), (1, "1A", "input"), (3, "2A", "input"), (5, "3A", "input"), (9, "4A", "input"), (11, "5A", "input"),
             (13, "6A", "input")]
    rechts = [(2, "1Y", "output"), (4, "2Y", "output"), (6, "3Y", "output"), (8, "4Y", "output"), (10, "5Y", "output"),
              (12, "6Y", "output"), (7, "GND", "power_in")]
    ic = S._symbol("74HCT14_DIP", "U", "CD74HCT14E", "", "https://www.ti.com/lit/ds/symlink/cd74hct14.pdf",
                   "Sechs Inverter mit Schmitt-Trigger, TTL-Eingaenge, DIP-14", [S._rechteck(-7.62, 17.78, 7.62, -17.78)],
                   [S._pin(t, -10.16, 15.24 - i * 5.08, 0, n, str(nr)) for i, (nr, n, t) in enumerate(links)]
                   + [S._pin(t, 10.16, 15.24 - i * 5.08, 180, n, str(nr)) for i, (nr, n, t) in enumerate(rechts)],
                   (-7.62, 19.05), (-7.62, -20.32))
    zero = [s for s in S.projekt_symbole() if s[1] == "ESP32-S3-Zero"][0]
    # 5V und GND sind hier Verbraucher bzw. (Kabel K2) Quelle: passiv, damit der ERC beide Richtungen zulaesst
    for u in sexp.findall(zero, "symbol"):
        for p in sexp.findall(u, "pin"):
            if sexp.find(p, "number")[1] in ("16", "17", "18"):
                p[1] = Sym("passive")
    return [stecker("CN4_Originalplatine", "CN4 SERIAL",
                    [("1", "5V"), ("2", "TX Chip (36)"), ("3", "RX Chip (37)"), ("4", "GND")]),
            stecker("CNP_Originalplatine", "CNP", [("1", "5V-Schiene"), ("2", "RESET"), ("3", "GND"), ("4", "BKGD")]),
            stecker("Z1_J1", "J1", [("1", "5V"), ("2", "GND"), ("3", "TX"), ("4", "RX")]), ic, zero]


def kicad_netze(datei):
    with tempfile.TemporaryDirectory() as t:
        aus = pathlib.Path(t, "n.net")
        subprocess.run([CLI, "sch", "export", "netlist", "-o", str(aus), str(datei)], check=True, capture_output=True)
        wurzel = sexp.parse(aus.read_text())[0]
    n = {}
    for netz in sexp.findall(sexp.find(wurzel, "nets"), "net"):
        name = sexp.find(netz, "name")[1].lstrip("/")
        if name.startswith("unconnected-"):
            continue
        n[name] = {(sexp.find(k, "ref")[1], sexp.find(k, "pin")[1]) for k in sexp.findall(netz, "node")}
    return n


def main():
    ZIEL.mkdir(exist_ok=True)
    E.LIB, E.DATUM, E.REVISION, S.KICAD = "Anschluss", "2026-12-22", "1", str(ZIEL)
    S.schreibe_projektbibliothek(symbole())
    (ZIEL / "sym-lib-table").write_text('(sym_lib_table\n  (version 7)\n' + "".join(
        f'  (lib (name "{n}")(type "KiCad")(uri "{u}/{n}.kicad_sym")(options "")(descr ""))\n'
        for n, u in (("Anschluss", "${KIPRJMOD}"), ("Device", "${KICAD10_SYMBOL_DIR}"), ("Jumper", "${KICAD10_SYMBOL_DIR}"),
                     ("power", "${KICAD10_SYMBOL_DIR}"))) + ")\n")
    fehler = 0
    for name, (titel, teile) in netze.SCHALTUNGEN.items():
        E.PROJEKT, E.TITEL = name, titel
        b = S.Blatt()
        for ref, symbol, wert, pins, ort in teile:
            b.symbol(symbol, ref, wert, ort)
            b.anschliessen(Teil(ref, symbol, wert, pins), ort)
        b.pwr_flag((25.4, 160.02), "GND")
        if name == "variante_b":
            b.pwr_flag((38.1, 160.02), "V5_MASCH")
        b.text(titel, (25.4, 30.48), 3.5, True)
        for i, h in enumerate(netze.HINWEISE[name]):
            b.text(h, (63.5, 160.02 + 6 * i), 2.5)
        b.pruefe_segmente()
        datei = ZIEL / f"{name}.kicad_sch"
        b.schreiben(str(datei))
        datei.write_text(datei.read_text().replace("werkzeuge/entwurf.py (schaltplan.py)", "werkzeuge/netze.py (schaltplan.py)")
                         .replace("GPIO-Plan: hardware/traegerplatine_zero/pins.md", "Verdrahtung: hardware/anschluss_zero/LIESMICH.md"))
        pro = ZIEL / f"{name}.kicad_pro"
        pro.write_text(json.dumps({"meta": {"filename": pro.name, "version": 3}, "sheets": [[b.root, "Root"]]}, indent=2) + "\n")
        with tempfile.TemporaryDirectory() as t:
            aus = pathlib.Path(t, "erc.json")
            subprocess.run([CLI, "sch", "erc", "--format", "json", "--severity-all", "-o", str(aus), str(datei)],
                           check=True, capture_output=True)
            erc = [v for bl in json.loads(aus.read_text())["sheets"] for v in bl["violations"]]
        gleich = kicad_netze(datei) == netze.netzliste(name)
        print(f"{name}: {len(teile)} Teile, {len(netze.netzliste(name))} Netze, ERC {len(erc)} Meldungen, "
              f"Netzliste {'gleich' if gleich else 'VERSCHIEDEN'}")
        for v in erc:
            print("   ", v["severity"], v["type"], v["description"], [i["description"] for i in v["items"]])
        fehler += len(erc) + (not gleich)
    for f in ZIEL.glob("*.kicad_prl"):      # Fensterzustand von KiCad, gehoert nicht ins Repo
        f.unlink()
    return 1 if fehler else 0


if __name__ == "__main__":
    sys.exit(main())
