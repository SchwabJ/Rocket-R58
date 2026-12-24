# -*- coding: utf-8 -*-
"""Traegerplatine (ESP32-S3-Zero): erzeugt Schaltplan (.kicad_sch), Projektdatei, Projekt-Symbolbibliothek und Bibliothekstabellen
aus entwurf.py. Verbindungen laufen ueber kurze Leitungsstuecke mit Netzlabels bzw.
Versorgungssymbolen an jedem Pin; unbenutzte Pins bekommen ein Nicht-verbunden-Kreuz.

Aufruf:  python3 schaltplan.py
"""
import json
import os
import uuid as uuidlib

import entwurf as E
import sexp
from sexp import Sym

HIER = os.path.dirname(os.path.abspath(__file__))
KICAD = E.KICAD_DIR
KISYM = os.environ.get("KICAD_SYMBOL_DIR",
                       "/Applications/KiCad/KiCad.app/Contents/SharedSupport/symbols")
RASTER = 2.54
STUB = 2.54

_ns = uuidlib.UUID("6f1c2b8e-7d1a-4c55-9a51-0d4c3f2e9a10")


def uid(*teile):
    """Deterministische UUID (stabil ueber Neuerzeugungen)."""
    return str(uuidlib.uuid5(_ns, "/".join(str(t) for t in teile)))


# ------------------------------------------------------------------ Projekt-Symbole
def _eff(hide=False, justify=None):
    e = [Sym("effects"), [Sym("font"), [Sym("size"), 1.27, 1.27]]]
    if justify:
        e.append([Sym("justify")] + [Sym(j) for j in justify.split()])
    if hide:
        e.append([Sym("hide"), Sym("yes")])
    return e


def _prop(name, wert, x, y, hide=False, justify=None):
    return [Sym("property"), name, wert, [Sym("at"), x, y, 0], _eff(hide, justify)]


def _pin(typ, x, y, winkel, name, nummer, hidden=False, laenge=2.54):
    p = [Sym("pin"), Sym(typ), Sym("line"), [Sym("at"), x, y, winkel], [Sym("length"), laenge]]
    if hidden:
        p.append([Sym("hide"), Sym("yes")])
    p.append([Sym("name"), name, _eff()])
    p.append([Sym("number"), nummer, _eff()])
    return p


def _rechteck(x1, y1, x2, y2):
    return [Sym("rectangle"), [Sym("start"), x1, y1], [Sym("end"), x2, y2],
            [Sym("stroke"), [Sym("width"), 0.254], [Sym("type"), Sym("default")]],
            [Sym("fill"), [Sym("type"), Sym("background")]]]


def _symbol(name, ref, wert, fp, ds, beschr, grafik, pins, ref_at, val_at, pin_names_off=1.016):
    return [Sym("symbol"), name,
            [Sym("pin_names"), [Sym("offset"), pin_names_off]],
            [Sym("exclude_from_sim"), Sym("no")], [Sym("in_bom"), Sym("yes")], [Sym("on_board"), Sym("yes")],
            _prop("Reference", ref, ref_at[0], ref_at[1], justify="left"),
            _prop("Value", wert, val_at[0], val_at[1], justify="left"),
            _prop("Footprint", fp, 0, 0, hide=True),
            _prop("Datasheet", ds, 0, 0, hide=True),
            _prop("Description", beschr, 0, 0, hide=True),
            [Sym("symbol"), name + "_0_1"] + grafik,
            [Sym("symbol"), name + "_1_1"] + pins,
            [Sym("embedded_fonts"), Sym("no")]]


def projekt_symbole():
    syms = []
    # TPS2553-1 im WSON-6 2 x 2 mm (DRV), TI SLVS841G Tabelle 5-1: 1 OUT, 2 ILIM, 3 FAULT, 4 EN (aktiv high), 5 GND,
    # 6 IN, PowerPAD (hier Pin 7) an GND
    syms.append(_symbol(
        "TPS2553-1", "U", "TPS2553DRVR-1", "Package_SON:WSON-6-1EP_2x2mm_P0.65mm_EP1x1.6mm",
        "https://www.ti.com/lit/ds/symlink/tps2553.pdf",
        "Strombegrenzter Lastschalter 2,5-6,5 V, einstellbar 75 mA-1,7 A, Selbsthaltung (-1), Rueckstromsperre",
        [_rechteck(-7.62, 5.08, 7.62, -7.62)],
        [_pin("power_in", -10.16, 2.54, 0, "IN", "6"),
         _pin("power_in", 0, -10.16, 90, "GND", "5"),
         _pin("passive", 5.08, -10.16, 90, "EP", "7"),
         _pin("input", -10.16, -2.54, 0, "EN", "4"),
         _pin("open_collector", 10.16, 0, 180, "~{FAULT}", "3"),
         _pin("passive", 10.16, -2.54, 180, "ILIM", "2"),
         _pin("power_out", 10.16, 2.54, 180, "OUT", "1")],
        (-7.62, 6.35), (-7.62, -11.43)))
    # N-MOSFET im SOT-23 mit JLC-/Herstellerbelegung 1 G, 2 S, 3 D (AO3400A, 2N7002)
    syms.append(_symbol(
        "Q_NMOS_GSD", "Q", "Q_NMOS", "Package_TO_SOT_SMD:SOT-23", "~", "N-MOSFET, SOT-23, Pins 1 G, 2 S, 3 D",
        [_rechteck(-2.54, 2.54, 3.81, -2.54)],
        [_pin("input", -5.08, 0, 0, "G", "1"),
         _pin("passive", 2.54, -5.08, 90, "S", "2"),
         _pin("passive", 2.54, 5.08, 270, "D", "3")],
        (6.35, 1.27), (6.35, -1.27)))
    # Waveshare ESP32-S3-Zero: Pinnummern = P15 im Waveshare-Schaltplan; links die linke Stiftreihe (5V oben),
    # rechts die rechte (TX oben), jeweils in der Reihenfolge der Stifte von oben (USB-C) nach unten (Antenne)
    pins = []
    for (p, name, reihe, i) in E.ZERO_PINS:
        if p in E.ZERO_NPTH + E.ZERO_OHNE:
            continue          # GP6/GP7 an der Antenne: keine Bohrung bzw. ohne Kupfer, im Schaltplan kein Pin
        y = round(10.16 - i * 2.54, 2)
        typ = {"18": "power_in", "17": "power_in", "16": "power_out"}.get(p, "bidirectional")
        if reihe == "L":
            pins.append(_pin(typ, -15.24, y, 0, name, p))
        else:
            pins.append(_pin(typ, 15.24, y, 180, name, p))
    syms.append(_symbol(
        "ESP32-S3-Zero", "Z", "ESP32-S3-Zero-N8R8-M", E.LIB + ":Waveshare_ESP32-S3-Zero_Steckplatz",
        "https://www.waveshare.com/wiki/ESP32-S3-Zero",
        "Waveshare ESP32-S3-Zero (N8R8-M), Stiftleisten 2 x 9, 2,54 mm; 5V-Pin = USB-VBUS des Zero",
        [_rechteck(-12.7, 12.7, 12.7, -12.7)], pins, (-12.7, 13.97), (-12.7, -13.97)))
    return syms


def schreibe_projektbibliothek(syms):
    lib = [Sym("kicad_symbol_lib"), [Sym("version"), 20241209], [Sym("generator"), "traegerplatine_schaltplan"],
           [Sym("generator_version"), "1.0"]] + syms
    with open(os.path.join(KICAD, E.LIB + ".kicad_sym"), "w", encoding="utf-8") as f:
        f.write(sexp.dump(lib) + "\n")


# ------------------------------------------------------------------ Bibliotheken
_libcache = {}


def lib_laden(name):
    if name not in _libcache:
        if name == E.LIB:
            pfad = os.path.join(KICAD, E.LIB + ".kicad_sym")
        else:
            pfad = os.path.join(KISYM, name + ".kicad_sym")
        _libcache[name] = sexp.parse(open(pfad, encoding="utf-8").read())[0]
    return _libcache[name]


def lib_symbol(lib_id):
    """Liefert das (flachgeklopfte) Symbol mit Namen 'lib:name' fuer lib_symbols."""
    lib, name = lib_id.split(":")
    L = lib_laden(lib)
    roh = None
    for s in sexp.findall(L, "symbol"):
        if s[1] == name:
            roh = s
            break
    if roh is None:
        raise KeyError(lib_id)
    ext = sexp.find(roh, "extends")
    if ext:
        eltern = None
        for s in sexp.findall(L, "symbol"):
            if s[1] == ext[1]:
                eltern = s
        basis = [x for x in eltern]
        # Eigenschaften des Kinds ueberschreiben die der Eltern
        kind_props = {p[1]: p for p in sexp.findall(roh, "property")}
        neu = []
        for e in basis:
            if isinstance(e, list) and e and e[0] == "property" and e[1] in kind_props:
                neu.append(kind_props.pop(e[1]))
            elif isinstance(e, list) and e and e[0] == "symbol":
                unter = list(e)
                unter[1] = unter[1].replace(ext[1] + "_", name + "_", 1)
                neu.append(unter)
            else:
                neu.append(e)
        # restliche Kind-Eigenschaften vor den Untersymbolen einfuegen
        pos = max(i for i, e in enumerate(neu) if isinstance(e, list) and e and e[0] == "property") + 1
        for p in kind_props.values():
            neu.insert(pos, p)
            pos += 1
        roh = neu
    sym = list(roh)
    sym[1] = lib_id
    return sym


def pins_von(sym):
    """[(nummer, name, typ, x, y, winkel)] aller Pins (Einheit 1 und gemeinsame)."""
    out = []
    for unter in sexp.findall(sym, "symbol"):
        for p in sexp.findall(unter, "pin"):
            at = sexp.find(p, "at")
            versteckt = any(isinstance(e, list) and e and e[0] == "hide" for e in p)
            out.append((sexp.find(p, "number")[1], sexp.find(p, "name")[1], str(p[1]),
                        float(at[1]), float(at[2]), int(float(at[3])), versteckt))
    return out


# ------------------------------------------------------------------ Geometrie
def rund(v):
    return round(v * 100) / 100.0


def pin_ort(sx, sy, px, py):
    """Symbol ohne Drehung: Bibliothek (Y oben) -> Schaltplan (Y unten)."""
    return rund(sx + px), rund(sy - py)


RICHTUNG = {0: (-1, 0), 90: (0, 1), 180: (1, 0), 270: (0, -1)}  # Pin-Winkel -> Richtung nach aussen (Bildschirm)


# ------------------------------------------------------------------ Schaltplan
class Blatt(object):
    def __init__(self):
        self.punkte = {}      # Verbindungspunkt -> Netz (Kollisionspruefung)
        self.segmente = []    # (a, b, Netz)
        self.items = []
        self.libsyms = {}
        self.pwr = 0
        self.flg = 0
        self.root = uid("blatt", E.PROJEKT)

    def lib(self, lib_id):
        if lib_id not in self.libsyms:
            self.libsyms[lib_id] = lib_symbol(lib_id)
        return self.libsyms[lib_id]

    def wire(self, a, b):
        self.items.append([Sym("wire"), [Sym("pts"), [Sym("xy"), a[0], a[1]], [Sym("xy"), b[0], b[1]]],
                           [Sym("stroke"), [Sym("width"), 0], [Sym("type"), Sym("default")]],
                           [Sym("uuid"), uid("wire", a, b)]])

    def label(self, name, p, winkel):
        just = "left bottom" if winkel in (0, 90) else "right bottom"
        self.items.append([Sym("label"), name, [Sym("at"), p[0], p[1], winkel],
                           [Sym("fields_autoplaced"), Sym("yes")],
                           _eff(justify=just), [Sym("uuid"), uid("label", name, p)]])

    def nc(self, p):
        self.items.append([Sym("no_connect"), [Sym("at"), p[0], p[1]], [Sym("uuid"), uid("nc", p)]])

    def text(self, t, p, groesse=2.0, fett=False):
        font = [Sym("font"), [Sym("size"), groesse, groesse]]
        if fett:
            font.append([Sym("thickness"), round(groesse * 0.2, 3)])
            font.append([Sym("bold"), Sym("yes")])
        self.items.append([Sym("text"), t, [Sym("exclude_from_sim"), Sym("no")], [Sym("at"), p[0], p[1], 0],
                           [Sym("effects"), font, [Sym("justify"), Sym("left"), Sym("bottom")]],
                           [Sym("uuid"), uid("text", t[:40], p)]])

    def symbol(self, lib_id, ref, wert, p, winkel=0, fp="", ds="~", beschr="", felder=None, dnp=False,
               in_bom=True, on_board=True, ref_off=None, val_off=None, hide_ref=False, hide_val=False):
        sym = self.lib(lib_id)
        props = {pr[1]: pr for pr in sexp.findall(sym, "property")}

        zweipol = lib_id in ("Device:R", "Device:C", "Device:L", "Device:FerriteBead")
        if zweipol and ref_off is None:
            ref_off, val_off = (2.54, 1.27), (2.54, -1.27)

        def prop(name, wert, off, hide=False):
            just = "left" if (zweipol and name in ("Reference", "Value")) else None
            if off is None:
                if name in props:
                    at = sexp.find(props[name], "at")
                    off = (float(at[1]), float(at[2]))
                else:
                    off = (0, 0)
            x, y = pin_ort(p[0], p[1], off[0], off[1]) if winkel == 0 else (p[0], p[1])
            return [Sym("property"), name, wert, [Sym("at"), x, y, 0], _eff(hide=hide, justify=just)]

        su = uid("sym", ref)
        inst = [Sym("symbol"), [Sym("lib_id"), lib_id], [Sym("at"), p[0], p[1], winkel], [Sym("unit"), 1],
                [Sym("exclude_from_sim"), Sym("no")], [Sym("in_bom"), Sym("yes") if in_bom else Sym("no")],
                [Sym("on_board"), Sym("yes") if on_board else Sym("no")],
                [Sym("dnp"), Sym("yes") if dnp else Sym("no")], [Sym("uuid"), su],
                prop("Reference", ref, ref_off, hide_ref),
                prop("Value", wert, val_off, hide_val),
                prop("Footprint", fp, (0, 0), True),
                prop("Datasheet", ds, (0, 0), True),
                prop("Description", beschr, (0, 0), True)]
        for k, v in (felder or []):
            inst.append(prop(k, v, (0, 0), True))
        nummern = sorted(set(pp[0] for pp in pins_von(sym)), key=lambda s: (len(s), s))
        for n in nummern:
            inst.append([Sym("pin"), n, [Sym("uuid"), uid("pin", ref, n)]])
        inst.append([Sym("instances"), [Sym("project"), E.PROJEKT,
                                        [Sym("path"), "/" + self.root, [Sym("reference"), ref], [Sym("unit"), 1]]]])
        self.items.append(inst)
        return su

    def power(self, lib_id, p, richtung):
        """Versorgungssymbol so drehen, dass es von der Leitung weg zeigt."""
        self.pwr += 1
        if lib_id == "power:GND":
            winkel = {(0, 1): 0, (1, 0): 90, (0, -1): 180, (-1, 0): 270}[richtung]
        else:
            winkel = {(0, -1): 0, (-1, 0): 90, (0, 1): 180, (1, 0): 270}[richtung]
        name = lib_id.split(":")[1]
        self.symbol(lib_id, "#PWR%03d" % self.pwr, name, p, winkel, ref_off=(0, 0), val_off=(0, 0),
                    hide_ref=True, hide_val=False)

    def pwr_flag(self, p, netz):
        self.flg += 1
        self.symbol("power:PWR_FLAG", "#FLG%02d" % self.flg, "PWR_FLAG", p, 0, hide_ref=True)
        q = (p[0], rund(p[1] + STUB))
        self.wire(p, q)
        if netz == "GND":
            self.power("power:GND", q, (0, 1))
        elif netz == "+3V3":
            self.power("power:+3V3", q, (0, 1))
        else:
            self.label(netz, q, 270)

    def anschliessen(self, teil, p_sym):
        sym = self.lib(teil.symbol)
        gesehen = {}
        for nr, name, typ, px, py, w, versteckt in pins_von(sym):
            pp = pin_ort(p_sym[0], p_sym[1], px, py)
            netz = teil.pins.get(nr, "FEHLT")
            if netz == "FEHLT":
                raise ValueError("%s Pin %s ohne Netzangabe" % (teil.ref, nr))
            if versteckt and typ == "no_connect" and netz is None:
                continue          # verdeckte NC-Pins brauchen kein Kreuz
            if pp in gesehen:
                if gesehen[pp] != netz:
                    raise ValueError("%s: gestapelte Pins mit verschiedenen Netzen" % teil.ref)
                continue
            gesehen[pp] = netz
            self.merke(pp, netz if netz else "NC:%s:%s" % (teil.ref, nr))
            if netz is None:
                self.nc(pp)
                continue
            d = RICHTUNG[w]
            # Versorgungssymbole an waagerechten Pins weiter aussen: ihr senkrechter Text ueberdeckt sonst die
            # Labels der Nachbarpins (Raster 2,54 mm)
            lang = ({"GND": STUB * 5, "+3V3": STUB * 9}.get(netz, STUB) if d[1] == 0 else STUB)
            ende = (rund(pp[0] + d[0] * lang), rund(pp[1] + d[1] * lang))
            self.merke(ende, netz)
            self.segmente.append((pp, ende, netz))
            self.wire(pp, ende)
            if netz == "GND":
                self.power("power:GND", ende, d)
            elif netz == "+3V3":
                self.power("power:+3V3", ende, d)
            else:
                lw = {(1, 0): 0, (-1, 0): 180, (0, -1): 90, (0, 1): 270}[d]
                self.label(netz, ende, lw)

    def merke(self, p, netz):
        alt = self.punkte.get(p)
        if alt is not None and alt != netz:
            raise ValueError("Kollision bei %s: %s / %s" % (p, alt, netz))
        self.punkte[p] = netz

    def pruefe_segmente(self):
        for a, b, netz in self.segmente:
            for p, n in self.punkte.items():
                if n == netz or p in (a, b):
                    continue
                if min(a[0], b[0]) - 0.01 <= p[0] <= max(a[0], b[0]) + 0.01 and \
                        min(a[1], b[1]) - 0.01 <= p[1] <= max(a[1], b[1]) + 0.01:
                    raise ValueError("Leitung %s-%s (%s) beruehrt %s (%s)" % (a, b, netz, p, n))

    def schreiben(self, pfad):
        kopf = [Sym("kicad_sch"), [Sym("version"), 20250114], [Sym("generator"), "eeschema"],
                [Sym("generator_version"), "9.0"], [Sym("uuid"), self.root], [Sym("paper"), "A3"],
                [Sym("title_block"),
                 [Sym("title"), E.TITEL],
                 [Sym("date"), E.DATUM], [Sym("rev"), E.REVISION],
                 [Sym("company"), "Rocket-R58"],
                 [Sym("comment"), 1, "Erzeugt aus werkzeuge/entwurf.py (schaltplan.py)"],
                 [Sym("comment"), 2, "GPIO-Plan: hardware/traegerplatine_zero/pins.md"]],
                [Sym("lib_symbols")] + [self.libsyms[k] for k in sorted(self.libsyms)]]
        doc = kopf + self.items + [[Sym("sheet_instances"), [Sym("path"), "/", [Sym("page"), "1"]]],
                                   [Sym("embedded_fonts"), Sym("no")]]
        with open(pfad, "w", encoding="utf-8") as f:
            f.write(sexp.dump(doc) + "\n")


TEXTE = [
    ((15.24, 30.48), "Anschluesse J1, J2 (JST XH 4-polig, unbestueckt)", True),
    ((15.24, 35.56), "Maschinenende an J1 (Pin 1 oben), Displayende an J2 (Pin 1 unten). Gruen an J1 TX und J2 RX, weiss an J1 RX und J2 TX.", False),
    ((15.24, 139.7), "Versorgung des Zero: U2 (Strombegrenzer) -> D1 -> 5V-Pin des Zero (= USB-VBUS)", True),
    ((15.24, 144.78), "Display-5V/GND laufen direkt von J1 nach J2. D1 sperrt USB -> Maschine.", False),
    ((15.24, 148.59), "Teiler R3/R4 an GPIO13: 1 = Maschine hat 5 V.", False),
    ((241.3, 50.8), "Waveshare ESP32-S3-Zero N8R8-M", True),
    ((241.3, 55.88), "von Hand geloetet, kein JLC-Teil", False),
    ((317.5, 30.48), "Pegelwandler Maschine (MC9S08, 5 V)", True),
    ((317.5, 144.78), "Pegelwandler Display (DWIN, 5 V)", True),
    ((195.58, 152.4), "Sensor J3 (GPIO4 = ADC1_CH3)", True),
    ((195.58, 157.48), "Loetbruecken ab Werk offen: JP1 Druck 0,5-4,5 V, JP2 NTC, JP3+JP4 DS18B20. J3: 1 5V, 2 GND, 3 SIG, 4 3V3", False),
    ((60.96, 218.44), "Lecksensor J4 (GPIO5 = ADC1_CH4, Erreger GPIO8)", True),
    ((60.96, 223.52), "GPIO8 nur zum Messen high (100k an J4 SIG), sonst low. Trocken ~3,3 V, nass < 2,8 V.", False),
    ((15.24, 254.0), "Hinweise", True),
    ((15.24, 259.08), "1. Maschine: TX = GPIO2 (Firmware invertiert) -> Q1 AO3400A (Open Drain, 2k2 nach 5 V) -> 470 R -> J1 RX.", False),
    ((15.24, 262.89), "   RX = GPIO1 <- Q2 2N7002 (Firmware invertiert, 10k nach 3,3 V) <- 1k <- J1 TX.", False),
    ((15.24, 266.7), "2. Display: TX = GPIO12 -> Q3 -> 470 R -> J2 RX; RX = GPIO11 <- Q4 <- 1k <- J2 TX. 115200 8N1, beide Richtungen invertiert.", False),
    ((15.24, 270.51), "3. GPIO1-13 treiben beim Einschalten 60 us Low (Datenblatt Tab. 2-2): am Gate von Q1/Q3 heisst Low 'aus', die Leitung bleibt in Ruhe.", False),
    ((15.24, 274.32), "4. Ohne +3V3 sind Q1/Q3 aus (Leitung 5 V) und am GPIO von Q2/Q4 liegt keine Spannung. LED = GPIO21, BOOT = GPIO0 (auf dem Zero).", False),
]


def main():
    os.makedirs(KICAD, exist_ok=True)
    syms = projekt_symbole()
    schreibe_projektbibliothek(syms)
    b = Blatt()
    for t in E.TEILE:
        felder = [("LCSC", t.lcsc), ("MPN", t.mpn), ("Hersteller", t.hersteller)]
        b.symbol(t.symbol, t.ref, t.wert, t.sch, 0, fp=t.footprint, ds=t.datenblatt, beschr=t.beschreibung,
                 felder=felder, dnp=t.dnp, in_bom=not t.selbst)
        b.anschliessen(t, t.sch)
    # Versorgungs-Flags (ERC: Netze ohne treibenden Ausgang)
    b.pwr_flag((22.86, 228.6), "GND")
    b.pwr_flag((33.02, 228.6), "V5_MASCH")
    b.pwr_flag((43.18, 228.6), "V5_ZERO")
    for p, t, fett in TEXTE:
        b.text(t, p, 2.54 if fett else 1.778, fett)
    b.pruefe_segmente()
    b.schreiben(os.path.join(KICAD, E.PROJEKT + ".kicad_sch"))

    # Bibliothekstabellen: Projektbibliothek + benutzte KiCad-Standardbibliotheken
    # (damit kicad-cli ohne globale Tabellen arbeitet)
    symlibs = sorted(set(k.split(":")[0] for k in b.libsyms) - {E.LIB})
    fplibs = sorted(set(t.footprint.split(":")[0] for t in E.TEILE) - {E.LIB})
    with open(os.path.join(KICAD, "sym-lib-table"), "w") as f:
        f.write('(sym_lib_table\n  (version 7)\n  (lib (name "%s")(type "KiCad")'
                '(uri "${KIPRJMOD}/%s.kicad_sym")(options "")(descr "Projektsymbole"))\n' % (E.LIB, E.LIB))
        for n in symlibs:
            f.write('  (lib (name "%s")(type "KiCad")(uri "${KICAD10_SYMBOL_DIR}/%s.kicad_sym")'
                    '(options "")(descr "KiCad-Standard"))\n' % (n, n))
        f.write(')\n')
    with open(os.path.join(KICAD, "fp-lib-table"), "w") as f:
        f.write('(fp_lib_table\n  (version 7)\n  (lib (name "%s")(type "KiCad")'
                '(uri "${KIPRJMOD}/%s.pretty")(options "")(descr "Projekt-Footprints"))\n' % (E.LIB, E.LIB))
        for n in fplibs:
            f.write('  (lib (name "%s")(type "KiCad")(uri "${KICAD10_FOOTPRINT_DIR}/%s.pretty")'
                    '(options "")(descr "KiCad-Standard"))\n' % (n, n))
        f.write(')\n')
    # Projektdatei mit Netzklassen
    import projekt
    projekt.schreiben(b.root)
    print("Schaltplan geschrieben:", len(E.TEILE), "Teile,", len(b.libsyms), "Bibliothekssymbole")


if __name__ == "__main__":
    main()
