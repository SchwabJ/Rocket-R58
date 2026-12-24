# -*- coding: utf-8 -*-
"""Einzige Quelle der drei Schaltungen: Teile und Netze. schaltplan.py und bilder.py lesen von hier.

Pinnummern des Zero = P15 im Waveshare-Schaltplan (wie hardware/traegerplatine_zero/werkzeuge/entwurf.py).
Pins der Originalplatine: docs/originalplatine/pins.md. J1 von Z1: hardware/traegerplatine_zero/pins.md.
"""
ZERO = {"5V": "18", "GND": "17", "3V3": "16", "GP1": "15", "GP2": "14", "GP3": "13", "GP4": "12", "GP5": "11",
        "GP6": "10", "GP7": "9", "GP8": "8", "GP9": "7", "GP10": "6", "GP11": "5", "GP12": "4", "GP13": "3",
        "RX": "2", "TX": "1"}


def zero(**belegt):
    return {nr: belegt.get("P" + name) for name, nr in ZERO.items()}


CN4 = {"1": "V5_MASCH", "2": "CHIP_TX", "3": "CHIP_RX", "4": "GND"}

# (Bezeichner, Symbol, Wert, {Pin: Netz}, (x, y) im Schaltplan)
SCHALTUNGEN = {
    "variante_a": ("Variante A: CN4 an Traegerplatine Z1 (Kabel K1)", [
        ("CN4", "Anschluss:CN4_Originalplatine", "CN4 SERIAL", CN4, (63.5, 76.2)),
        ("Z1", "Anschluss:Z1_J1", "Traegerplatine Z1, J1",
         {"1": "V5_MASCH", "2": "GND", "3": "CHIP_TX", "4": "CHIP_RX"}, (165.1, 76.2)),
    ]),
    "variante_b": ("Variante B: CN4 ueber 74HCT14 an den Zero, ohne Z1", [
        ("CN4", "Anschluss:CN4_Originalplatine", "CN4 SERIAL", CN4, (50.8, 60.96)),
        ("U1", "Anschluss:74HCT14_DIP", "CD74HCT14E",
         {"14": "V5_MASCH", "7": "GND", "1": "TX_EIN", "2": "TX_AUS", "3": "CHIP_TX", "4": "RX_AUS",
          "5": "GND", "9": "GND", "11": "GND", "13": "GND", "6": None, "8": None, "10": None, "12": None},
         (152.4, 76.2)),
        ("Z2", "Anschluss:ESP32-S3-Zero", "ESP32-S3-Zero N8R8",
         zero(P5V="V5_ZERO", PGND="GND", PGP1="ESP_RX", PGP2="ESP_TX", PGP13="MASCHINE_AN"), (269.24, 76.2)),
        ("D1", "Device:D_Schottky", "1N5819", {"2": "V5_MASCH", "1": "V5_ZERO"}, (50.8, 114.3)),
        ("C1", "Device:C", "100n", {"1": "V5_MASCH", "2": "GND"}, (88.9, 121.92)),
        ("R1", "Device:R", "1k", {"1": "ESP_TX", "2": "TX_EIN"}, (114.3, 121.92)),
        ("R2", "Device:R", "100k", {"1": "TX_EIN", "2": "GND"}, (139.7, 121.92)),
        ("R3", "Device:R", "470", {"1": "TX_AUS", "2": "CHIP_RX"}, (165.1, 121.92)),
        ("R4", "Device:R", "100k", {"1": "V5_MASCH", "2": "CHIP_TX"}, (190.5, 121.92)),
        ("R5", "Device:R", "2k2", {"1": "RX_AUS", "2": "ESP_RX"}, (215.9, 121.92)),
        ("R6", "Device:R", "3k3", {"1": "ESP_RX", "2": "GND"}, (241.3, 121.92)),
        ("R7", "Device:R", "2k2", {"1": "V5_MASCH", "2": "MASCHINE_AN"}, (266.7, 121.92)),
        ("R8", "Device:R", "3k3", {"1": "MASCHINE_AN", "2": "GND"}, (292.1, 121.92)),
    ]),
    "kabel_cnp": ("Kabel K2: Zero an CNP, drei Draehte und eine Bruecke", [
        ("CNP", "Anschluss:CNP_Originalplatine", "CNP",
         {"1": "V3V3", "2": None, "3": "GND", "4": "BKGD"}, (50.8, 60.96)),
        ("Z2", "Anschluss:ESP32-S3-Zero", "ESP32-S3-Zero N8R8",
         zero(P3V3="V3V3", PGND="GND", PGP10="BKGD"), (215.9, 71.12)),
        ("JP1", "Jumper:Jumper_2_Open", "Bruecke", {"1": "BKGD", "2": "GND"}, (139.7, 121.92)),
    ]),
}

HINWEISE = {
    "variante_a": ["Reihenfolge an beiden Enden verschieden: CN4 1-2-3-4 geht an J1 1-3-4-2.",
                   "Beide Enden anloeten, keine Buchse an J1. Pegel, Diode und Strombegrenzer sitzen auf Z1."],
    "variante_b": ["Gleiche Pins und gleiche Polung wie Z1: Firmware-Board Traegerplatine Z1 unveraendert.",
                   "U1 und der Teiler R7/R8 haengen vor D1 an den 5 V der Maschine, nicht am USB.",
                   "Kein 74HC14: erkennt 3,3 V nicht sicher."],
    "kabel_cnp": ["Platine ohne jeden anderen Stecker, kein Kabel an CN4. CNP 2 (RESET) bleibt frei.",
                  "Vor dem USB: Piepser-Pruefung (LIESMICH 5): 3V3 an CN4 1, GND an CN4 4, GPIO10 an Chip-Pin 44.",
                  "Reihenfolge: stecken, Piepser, Bruecke, USB."],
}


def netzliste(name):
    """{Netz: {(Teil, Pin), ...}}"""
    n = {}
    for ref, _s, _w, pins, _p in SCHALTUNGEN[name][1]:
        for pin, netz in pins.items():
            if netz:
                n.setdefault(netz, set()).add((ref, pin))
    return n
