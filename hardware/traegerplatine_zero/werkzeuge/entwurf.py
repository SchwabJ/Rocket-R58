# -*- coding: utf-8 -*-
"""Rocket-R58-Traegerplatine fuer das Waveshare ESP32-S3-Zero N8R8-M -- zentrale Entwurfsdaten.

Eine Quelle fuer Schaltplan, Platine, BOM, CPL und pins.md. Werkzeugkette uebernommen aus
hardware/brueckenplatine/werkzeuge (Rev. A, Stand 09.12.2026) und angepasst.

Aufgabe wie Rev. A: Die Platine sitzt in der aufgetrennten TFT-Leitung zwischen Maschine (Rocket R58, MC9S08 an 5 V)
und Display. J1 Maschine und J2 Display sind je ein unbestueckter Footprint JST XH 4-polig (2,50 mm, THT, Bohrung
1,2 mm): selbst zu loeten: wahlweise eine XH-Buchse oder die Litzen direkt ein (5V, GND, TX, RX). J3 ist der gleiche
Footprint fuer einen weiteren Sensor (5V, 3V3, GND, Signal an GPIO4 = ADC1_CH3). J4 (JST XH 2-polig, unbestueckt,
10.12.2026) ist der Anschluss fuer einen Lecksensor (zwei blanke Kontakte am Boden der Maschine): SIG ueber 10k an
GPIO5 (ADC1_CH4), Pull-up 100k von GPIO8 (Erregerpin, nur zum Messen kurz high, sonst low) an GPIO5. Statt eines aufgeloeteten
WROOM-Moduls loetet der Betreiber ein fertiges Waveshare ESP32-S3-Zero N8R8-M (Stiftleisten ab Werk) in zwei Lochreihen (Z1).
Z1, J1-J4 und die Loetbruecken JP1-JP4 sind keine JLC-Teile (nicht in BOM und CPL); alles andere bestueckt JLC.

Quelle Zero (Waveshare, abgerufen 09.12.2026):
  * Wiki https://www.waveshare.com/wiki/ESP32-S3-Zero und docs.waveshare.com/ESP32-S3-Zero
  * Schaltplan https://files.waveshare.com/wiki/ESP32-S3-Zero/ESP32-S3-Zero-Sch.pdf (Stecker P15, 18 Pins)
  * Masszeichnung ESP32-S3-Zero-2D-size.jpg (18 x 23,5 mm, Raster 2,54 mm, Reihenabstand 15,24 mm, erster Pin
    1,59 mm von der Kante), 3D-Modell ESP32-S3-Zero_v2-....stp
  Der Schaltplan (und das 3D-Modell) zeigen die Fassung mit ESP32-S3FH4R2. Fuer N8R8 (ESP32-S3-PICO-1-N8R8) gibt es
  keinen eigenen Schaltplan; Pinbelegung, Masse, Antennenlage und Versorgung sind als gleich angenommen.

Versorgung: Der 5V-Pin des Zero ist laut Schaltplan direkt VBUS der USB-C-Buchse. Eine Versorgungsweiche ist deshalb
nicht moeglich. V5_MASCH -> U2 TPS2553-1 (Strombegrenzer mit Selbsthaltung) -> V5_LIM -> D1 B5819W -> V5_ZERO.
Fuer Strombegrenzung gibt es bei JLC kein Basic-Teil (weder Lastschalter noch PTC, Suche 09.12.2026): U2 bleibt das
einzige Extended-Teil. V5_LIM versorgt auch den Sensor an J3 (Kurzschluss im Sensorkabel loest U2 aus, nicht die
5 V der Maschine).

Pegel (nur JLC-Basic-Teile): ESP -> Leitung: AO3400A als invertierender Open-Drain-Schalter, 5,1 kOhm Pull-down am
Gate, Pull-up 2,2 kOhm an V5_MASCH, 470 Ohm in Reihe; Firmware invertiert TX. Grund wie bisher: GPIO1-13 treiben beim
Einschalten 60 us Low (Datenblatt v2.2, Tab. 2-2); Low, hochohmig oder ohne 3,3 V = FET aus = Leitung in Ruhe.
Leitung -> ESP: 2N7002 als Inverter, Gate ueber 1k von der Leitung (100k Pull-down), Drain 10k nach +3V3 an den GPIO;
Firmware invertiert RX. Ohne +3V3 liegt keine Spannung am GPIO (keine Einspeisung), die Leitung sieht nur 101 kOhm.
Python 3.9-kompatibel (laeuft auch im KiCad-Python).
"""

import os as _os

_MODUL = _os.path.normpath(_os.path.join(_os.path.dirname(_os.path.abspath(__file__)), ".."))
KICAD_DIR = _os.path.join(_MODUL, "kicad")
FERT_DIR = _os.path.join(_MODUL, "fertigung")
LIB = "traegerplatine"                                   # Projektbibliothek (Symbole + Footprints)
PRETTY_DIR = _os.path.join(KICAD_DIR, LIB + ".pretty")
PROJEKT = "traegerplatine_zero"
REVISION = "Z1"
DATUM = "2026-12-09"
TITEL = "Rocket R58 Traegerplatine Z1 (ESP32-S3-Zero N8R8-M)"

NAME_OBEN = "Rocket R58 Traeger"
REV_TEXT = "Rev. Z1 · 12/2026"


class Teil(object):
    def __init__(self, ref, symbol, wert, footprint, pins, lcsc="", mpn="", hersteller="",
                 sch=(0, 0), dnp=False, beschreibung="", pcb=None, datenblatt="~", seite="F", selbst=False):
        self.ref = ref
        self.symbol = symbol          # "Bibliothek:Name"
        self.wert = wert
        self.footprint = footprint    # "Bibliothek:Name"
        self.pins = pins              # {Pinnummer: Netz oder None (= nicht verbunden)}
        self.lcsc = lcsc
        self.mpn = mpn
        self.hersteller = hersteller
        self.sch = sch                # (x, y) im Schaltplan (mm, A3), Raster 2,54 mm
        self.dnp = dnp                # nicht bestuecken
        self.beschreibung = beschreibung
        self.pcb = pcb
        self.datenblatt = datenblatt
        self.seite = seite            # nur Doku; die Lage (oben/unten) steht in platine.py, PLATZ
        self.selbst = selbst          # True: kein JLC-Teil (Loetpads, Zero)


R0402 = "Resistor_SMD:R_0402_1005Metric"
C0402 = "Capacitor_SMD:C_0402_1005Metric"
SOT23 = "Package_TO_SOT_SMD:SOT-23"
XH4L = LIB + ":JST_XH_1x04_P2.50mm_unbestueckt_L"   # Gehaeuse nach links (J1)
XH4R = LIB + ":JST_XH_1x04_P2.50mm_unbestueckt_R"   # Gehaeuse nach rechts (J2, J3)
XH2L = LIB + ":JST_XH_1x02_P2.50mm_unbestueckt_L"   # 2-polig, Gehaeuse nach links (J4 Lecksensor)
JP = LIB + ":Loetbruecke_2_offen"


def R(ref, wert, a, b, lcsc, mpn, sch, beschreibung="", hersteller="UNI-ROYAL"):
    return Teil(ref, "Device:R", wert, R0402, {"1": a, "2": b}, lcsc, mpn, hersteller, sch,
                beschreibung=beschreibung or "Widerstand 0402")


def C(ref, wert, a, b, lcsc, mpn, sch, beschreibung="", fp=C0402, hersteller="Samsung"):
    return Teil(ref, "Device:C", wert, fp, {"1": a, "2": b}, lcsc, mpn, hersteller, sch,
                beschreibung=beschreibung or "Keramikkondensator")


# JLC Basic (09.12.2026 ueber die JLC-Teilesuche geprueft, siehe fertigung/lcsc_pruefung.csv, jlc_pcba_typ.csv)
R10K = ("C25744", "0402WGF1002TCE")
R1K = ("C11702", "0402WGF1001TCE")
R100K = ("C25741", "0402WGF1003TCE")
R47K = ("C25792", "0402WGF4702TCE")
R5K1 = ("C25905", "0402WGF5101TCE")
R470 = ("C25117", "0402WGF4700TCE")
R22K = ("C25768", "0402WGF2202TCE")
R200K = ("C25764", "0402WGF2003TCE")
R33K = ("C25779", "0402WGF3302TCE")
R2K2 = ("C25879", "0402WGF2201TCE")
R4K7 = ("C25900", "0402WGF4701TCE")
C1U = ("C52923", "CL05A105KA5NQNC")        # 1 uF 25 V X5R 0402

GND = "GND"
V33 = "+3V3"            # 3V3-Ausgang des Zero (ME6217): Pull-ups RX, Sensor (J3)
V5M = "V5_MASCH"        # 5 V der Maschine (J1), zugleich Display-5V (J2)
V5L = "V5_LIM"          # nach dem Strombegrenzer U2
V5Z = "V5_ZERO"         # 5V-Pin des Zero = USB-VBUS des Zero (nach D1)

# Stiftleisten des Zero (Waveshare-Schaltplan, Stecker P15; Bild ESP32-S3-Zero_02.jpg), Draufsicht, USB-C oben.
# Linke Reihe von oben: P15-18 5V, 17 GND, 16 3V3, 15 GP1, 14 GP2, 13 GP3, 12 GP4, 11 GP5, 10 GP6
# Rechte Reihe von oben: P15-1 TX (GP43, 499 Ohm auf dem Zero), 2 RX (GP44), 3 GP13, 4 GP12, 5 GP11, 6 GP10,
#                        7 GP9, 8 GP8, 9 GP7
ZERO_PINS = [  # (P15-Pin, Name, Reihe "L"/"R", Index von oben 0..8)
    ("18", "5V", "L", 0), ("17", "GND", "L", 1), ("16", "3V3", "L", 2), ("15", "GP1", "L", 3), ("14", "GP2", "L", 4),
    ("13", "GP3", "L", 5), ("12", "GP4", "L", 6), ("11", "GP5", "L", 7), ("10", "GP6", "L", 8),
    ("1", "GP43/TX", "R", 0), ("2", "GP44/RX", "R", 1), ("3", "GP13", "R", 2), ("4", "GP12", "R", 3),
    ("5", "GP11", "R", 4), ("6", "GP10", "R", 5), ("7", "GP9", "R", 6), ("8", "GP8", "R", 7), ("9", "GP7", "R", 8),
]
# Alle 18 Stifte gehen durch die Platine und werden verloetet ("Es sollten schon alle Beinchen
# durchgehen, sonst wird es instabil"). P15-10 (GP6) und P15-9 (GP7) an der Antenne: normale durchkontaktierte Pads
# ohne Netz. Unter der Antenne liegt statt einer Aussparung eine Sperrflaeche (platine.py).
ZERO_NPTH = ()
ZERO_OHNE = ()

# GPIO-Plan (Quelle fuer pins.md): (P15-Pin, GPIO, Netz, Richtung, Bemerkung)
GPIO = [
    ("15", 1, "RX_M", "Eingang", "UART Maschine RX, INVERTIERT: J1 TX (TX0 der Maschine, gruen) -> 1k -> Gate Q2 "
                                 "2N7002 (100k Pull-down); Drain an GPIO1 mit 10k nach +3V3"),
    ("14", 2, "TX_M", "Ausgang", "UART Maschine TX, INVERTIERT: GPIO2 -> Gate Q1 AO3400A (5k1 Pull-down); Drain "
                                 "2k2 nach 5 V -> 470 R -> J1 RX (RX0 der Maschine, weiss)"),
    ("4", 12, "TX_D", "Ausgang", "UART Display TX, INVERTIERT: GPIO12 -> Q3 AO3400A -> 2k2 nach 5 V -> 470 R -> J2 RX"),
    ("5", 11, "RX_D", "Eingang", "UART Display RX, INVERTIERT: J2 TX (TX des Displays, weiss) -> 1k -> Q4 2N7002 -> "
                                 "GPIO11 (10k nach +3V3)"),
    ("3", 13, "PWR_MASCH", "Eingang", "Teiler 100k/200k aus V5_MASCH: 1 = Maschine hat 5 V (3,33 V bei 5,0 V)"),
    ("11", 5, "LECK", "Eingang (ADC1_CH4)", "Lecksensor J4: J4 SIG -> 10k (R40) -> GPIO5; 100k (R41) von GPIO8 an "
                                          "GPIO5. Trocken 3,3 V, nass (Wasser zwischen SIG und GND) darunter"),
    ("8", 8, "LECK_ERR", "Ausgang", "Erregerpin Lecksensor: zum Messen kurz high (3,3 V ueber 100k R41 und 10k R40 "
                                    "an J4 SIG), sonst low, damit an den Kontakten keine Gleichspannung liegt"),
    ("12", 4, "SENSOR", "Eingang (ADC1_CH3)", "Sensor J3: J3 SIG -> 22k -> GPIO4; Loetbruecken waehlen Teiler 22k/33k "
                                              "(JP1, Drucksensor 0,5-4,5 V), 10k nach 3,3 V (JP2, NTC) oder 4,7k nach "
                                              "3,3 V mit Bruecke ueber 22k (JP3 + JP4, DS18B20)"),
]
GPIO_NETZ = {p: n for (p, g, n, r, b) in GPIO}

_zero = {p: None for (p, _n, _r, _i) in ZERO_PINS if p not in ZERO_NPTH + ZERO_OHNE}   # P15-9/10: kein Pin
_zero.update({"18": V5Z, "17": GND, "16": V33})
_zero.update(GPIO_NETZ)


def Q(ref, wert, g, s, d, lcsc, mpn, hersteller, sch, beschreibung, datenblatt):
    return Teil(ref, LIB + ":Q_NMOS_GSD", wert, SOT23, {"1": g, "2": s, "3": d}, lcsc, mpn, hersteller, sch,
                beschreibung=beschreibung, datenblatt=datenblatt)


def J(ref, wert, pins, sch, beschreibung, fp):
    return Teil(ref, "Connector_Generic:Conn_01x%02d" % len(pins), wert, fp, pins, sch=sch, selbst=True,
                beschreibung=beschreibung)


def Bruecke(ref, a, b, sch, beschreibung):
    return Teil(ref, "Jumper:SolderJumper_2_Open", "offen", JP, {"1": a, "2": b}, sch=sch, selbst=True,
                beschreibung=beschreibung)


AO3400 = ("C20917", "AO3400A", "Alpha & Omega Semicon", "https://www.aosmd.com/res/datasheets/AO3400A.pdf")
N7002 = ("C8545", "2N7002", "Changjiang Electronics Tech (CJ)", "https://www.lcsc.com/product-detail/C8545.html")

TEILE = [
    # ---------------- Anschluesse: unbestueckte JST-XH-Footprints (kein JLC-Teil)
    J("J1", "Maschine", {"1": V5M, "2": GND, "3": "M_TX", "4": "M_RX"}, (25.4, 53.34),
      "JST XH 4-polig unbestueckt, links (Maschinenseite der TFT-Leitung), Pin 1 oben: 1 5V (rot), 2 GND (schwarz), "
      "3 TX = TX0 der Maschine (gruen, M->D), 4 RX = RX0 der Maschine (weiss, D->M)", XH4L),
    J("J2", "Display", {"4": V5M, "3": GND, "2": "D_RX", "1": "D_TX"}, (25.4, 91.44),
      "JST XH 4-polig unbestueckt, rechts oben (Displayseite), Pin 1 UNTEN (Gehaeuse nach rechts, wie eine "
      "gedrehte Buchse sitzt), von oben: 4 5V (rot), 3 GND (schwarz), 2 RX = RX des Displays (gruen), "
      "1 TX = TX des Displays (weiss)", XH4R),
    J("J3", "Sensor", {"1": V5L, "2": GND, "3": "SENS_SIG", "4": V33}, (215.9, 205.74),
      "JST XH 4-polig unbestueckt, rechts unten, Pin 1 unten: 1 5V (hinter U2), 2 GND, 3 Signal (Druck, NTC oder "
      "1-Wire), 4 3V3. 5V liegt nur neben GND; Drucksensor an 1-3, DS18B20 an 2-4", XH4R),
    J("J4", "Leck", {"1": GND, "2": "LECK_SIG"}, (76.2, 233.68),
      "JST XH 2-polig unbestueckt, links unter J1, Pin 1 oben: 1 GND, 2 SIG. Lecksensor: zwei blanke Kontakte bzw. "
      "Kammstreifen am Boden der Maschine; Wasser leitet zwischen SIG und GND", XH2L),

    # ---------------- Waveshare ESP32-S3-Zero N8R8-M
    Teil("Z1", LIB + ":ESP32-S3-Zero", "ESP32-S3-Zero-N8R8-M", LIB + ":Waveshare_ESP32-S3-Zero_Steckplatz",
         _zero, sch=(279.4, 86.36), selbst=True,
         beschreibung="Waveshare ESP32-S3-Zero N8R8-M (SKU 33549): 2 x 9 Stifte 2,54 mm, Reihenabstand 15,24 mm; "
                      "nicht von JLC bestueckt",
         datenblatt="https://www.waveshare.com/wiki/ESP32-S3-Zero"),

    # ---------------- Versorgung des Zero: Strombegrenzer U2, Schottky D1
    C("C1", "1u", V5M, GND, C1U[0], C1U[1], (50.8, 167.64), "Eingang U2 (TI: >= 0,1 uF direkt am IN)"),
    Teil("U2", LIB + ":TPS2553-1", "TPS2553DRVR-1", "Package_SON:WSON-6-1EP_2x2mm_P0.65mm_EP1x1.6mm",
         {"1": V5L, "2": "ILIM", "3": None, "4": V5M, "5": GND, "6": V5M, "7": GND},
         "C411878", "TPS2553DRVR-1", "Texas Instruments", sch=(81.28, 162.56),
         beschreibung="Strombegrenzer 2,5-6,5 V, 85 mOhm, Selbsthaltung (-1): ab 505-616 mA (RILIM 47k) aus "
                      "bis zum Neustart der Maschine; sperrt bei OUT > IN",
         datenblatt="https://www.ti.com/lit/ds/symlink/tps2553.pdf"),
    R("R1", "47k", "ILIM", GND, R47K[0], R47K[1], (101.6, 182.88),
      "RILIM: Grenzstrom 505-616 mA (TI SLVS841G, Gl. 1-3), wie Rev. A"),
    C("C2", "1u", V5L, GND, C1U[0], C1U[1], (114.3, 167.64), "Ausgang U2"),
    R("R2", "10k", V5L, GND, R10K[0], R10K[1], (124.46, 167.64),
      "Entlaedt V5_LIM: Sperrstrom von D1 laedt V5_LIM nicht auf (sonst Rueckspannung an U2 beim Einschalten)"),
    Teil("D1", "Device:D_Schottky", "B5819W", "Diode_SMD:D_SOD-123", {"1": V5Z, "2": V5L},
         "C8598", "B5819W SL", "Changjiang Electronics Tech (CJ)", sch=(144.78, 167.64),
         beschreibung="Schottky 40 V / 1 A: V5_LIM -> 5V-Pin des Zero (= USB-VBUS des Zero); sperrt USB -> Maschine",
         datenblatt="https://www.lcsc.com/product-detail/C8598.html"),
    R("R3", "100k", V5M, "PWR_MASCH", R100K[0], R100K[1], (172.72, 162.56),
      "Teiler oben: 3,33 V bei 5,0 V; hochohmig (66 kOhm), damit ohne 3,3 V kaum Strom in GPIO13 fliesst"),
    R("R4", "200k", "PWR_MASCH", GND, R200K[0], R200K[1], (172.72, 205.74), "Teiler unten"),

    # ---------------- Pegelwandler Maschine
    Q("Q1", "AO3400A", "TX_M", GND, "M_RX_Y", AO3400[0], AO3400[1], AO3400[2], (355.6, 60.96),
      "ESP -> Maschine RX0: N-MOSFET als invertierender Open-Drain-Schalter (VGS(th) <= 1,45 V, "
      "RDS(on) <= 48 mOhm bei 2,5 V); High-Pegel 5 V ueber R18; Firmware invertiert TX", AO3400[3]),
    R("R10", "5k1", "TX_M", GND, R5K1[0], R5K1[1], (330.2, 76.2),
      "Gate-Pull-down: GPIO hochohmig oder low = Q1 aus = Leitung in Ruhe (haelt auch gegen einen schwachen "
      "internen Pull-up)"),
    R("R18", "2k2", "M_RX_Y", V5M, R2K2[0], R2K2[1], (396.24, 50.8),
      "Pull-up nach 5 V der Maschine: Ruhepegel auch ohne +3V3; Maschine aus = 0 V, keine Rueckspeisung. 2,2 kOhm "
      "statt 5,1 kOhm wegen der Ausgangskapazitaet des AO3400A (bis ca. 440 pF bei kleiner U_DS)"),
    R("R11", "470", "M_RX_Y", "M_RX", R470[0], R470[1], (383.54, 76.2),
      "Reihenwiderstand zur Maschine (Strombegrenzung bei Kurzschluss nach 5 V)"),
    Q("Q2", "2N7002", "M_TX_A", GND, "RX_M", N7002[0], N7002[1], N7002[2], (355.6, 111.76),
      "Maschine TX0 -> ESP: N-MOSFET als Inverter (Gate aus der 5-V-Leitung, VGS(th) 1,0-2,5 V); Firmware "
      "invertiert RX", N7002[3]),
    R("R12", "1k", "M_TX", "M_TX_A", R1K[0], R1K[1], (330.2, 101.6), "Reihenwiderstand von der Maschine (Gate-Schutz)"),
    R("R13", "100k", "M_TX_A", GND, R100K[0], R100K[1], (340.36, 132.08),
      "Gate-Pull-down: offene Leitung = FET aus = GPIO high (invertiert: Dauer-Low)"),
    R("R20", "10k", V33, "RX_M", R10K[0], R10K[1], (378.46, 101.6),
      "Drain-Pull-up an 3,3 V: ohne +3V3 keine Spannung am GPIO"),

    # ---------------- Pegelwandler Display
    Q("Q3", "AO3400A", "TX_D", GND, "D_RX_Y", AO3400[0], AO3400[1], AO3400[2], (355.6, 167.64),
      "ESP -> Display RX: wie Q1, High-Pegel 5 V ueber R19", AO3400[3]),
    R("R14", "5k1", "TX_D", GND, R5K1[0], R5K1[1], (330.2, 182.88),
      "Gate-Pull-down: GPIO hochohmig oder low = Q3 aus = Leitung in Ruhe"),
    R("R19", "2k2", V5M, "D_RX_Y", R2K2[0], R2K2[1], (396.24, 157.48),
      "Pull-up nach 5 V der Maschine: Ruhepegel zum Display auch ohne +3V3"),
    R("R15", "470", "D_RX_Y", "D_RX", R470[0], R470[1], (383.54, 182.88), "Reihenwiderstand zum Display"),
    Q("Q4", "2N7002", "D_TX_A", GND, "RX_D", N7002[0], N7002[1], N7002[2], (355.6, 218.44),
      "Display TX -> ESP: wie Q2", N7002[3]),
    R("R16", "1k", "D_TX", "D_TX_A", R1K[0], R1K[1], (330.2, 208.28), "Reihenwiderstand vom Display (Gate-Schutz)"),
    R("R17", "100k", "D_TX_A", GND, R100K[0], R100K[1], (340.36, 238.76),
      "Gate-Pull-down: offene Leitung = FET aus"),
    R("R21", "10k", V33, "RX_D", R10K[0], R10K[1], (378.46, 208.28), "Drain-Pull-up an 3,3 V"),

    # ---------------- Sensoranschluss J3 (ADC1: GPIO4), Auswahl ueber Loetbruecken (ab Werk alle offen)
    R("R30", "22k", "SENS_SIG", "SENSOR", R22K[0], R22K[1], (233.68, 182.88),
      "Reihenwiderstand J3 -> GPIO4 (Schutz: 5 V am Eingang = etwa 64 uA in die Schutzdiode); oberer Teil des "
      "Teilers"),
    R("R31", "33k", "SENSOR", "SENS_TEIL", R33K[0], R33K[1], (248.92, 198.12),
      "Teiler unten (mit JP1): 0,5-4,5 V -> 0,30-2,70 V, 5,0 V -> 3,00 V (ADC1 bei 12 dB: 0-2,9 V, Datenblatt "
      "Tab. 5-6)"),
    Bruecke("JP1", "SENS_TEIL", GND, (226.06, 228.6), "Drucksensor 0,5-4,5 V: Teiler 22k/33k einschalten"),
    R("R32", "10k", V33, "SENS_NTC", R10K[0], R10K[1], (264.16, 182.88), "Pull-up fuer NTC (mit JP2)"),
    Bruecke("JP2", "SENS_NTC", "SENS_SIG", (271.78, 228.6), "NTC: 10k nach 3,3 V an J3 Signal"),
    R("R33", "4k7", V33, "SENS_1W", R4K7[0], R4K7[1], (279.4, 182.88), "Pull-up fuer 1-Wire (mit JP3)"),
    Bruecke("JP3", "SENS_1W", "SENS_SIG", (226.06, 243.84), "DS18B20/1-Wire: 4,7k nach 3,3 V an J3 Signal"),
    Bruecke("JP4", "SENS_SIG", "SENSOR", (271.78, 243.84),
            "DS18B20/1-Wire: ueberbrueckt R30 (GPIO4 treibt die 1-Wire-Leitung direkt)"),

    # ---------------- Lecksensor J4 (ADC1: GPIO5), Erregung ueber GPIO8 (nur zum Messen high)
    R("R40", "10k", "LECK_SIG", "LECK", R10K[0], R10K[1], (106.68, 233.68),
      "Reihenwiderstand J4 -> GPIO5 (Schutz gegen Stoerungen und Fremdspannung am Kabel: 5 V = 0,17 mA in die "
      "Schutzdiode); am ADC fliesst kein Strom, der Wert geht nicht in die Messung ein"),
    R("R41", "100k", "LECK_ERR", "LECK", R100K[0], R100K[1], (132.08, 233.68),
      "Pull-up vom Erregerpin GPIO8 an GPIO5 (ueber R40 an J4 SIG): U = 3,3 V * (Rw + 10k) / (Rw + 110k); trocken "
      "3,3 V (ADC voll), Wasser 300k -> 2,47 V, 100k -> 1,73 V, 10k -> 0,55 V; Schwelle 2,8 V = nass unter etwa "
      "550 kOhm. GPIO8 low: Kontakte auf 0 V"),
]

# Netzklassen: (Name, Leiterbahnbreite mm, Abstand mm, Netze)
NETZKLASSEN = [
    ("Default", 0.20, 0.15, None),
    ("Versorgung", 0.50, 0.20, [V5M]),          # Display-Strom (ca. 0,2-0,3 A) + Zero
    ("ESP5V", 0.40, 0.20, [V5L, V5Z]),
    ("Leistung3V3", 0.30, 0.15, [V33]),
]


def teil(ref):
    for t in TEILE:
        if t.ref == ref:
            return t
    raise KeyError(ref)


def netze():
    """Netz -> Liste (ref, pin)."""
    n = {}
    for t in TEILE:
        for p, net in t.pins.items():
            if net:
                n.setdefault(net, []).append((t.ref, p))
    return n
