#!/usr/bin/env python3
"""Packt den Freigabe-Bau für die ESP-Firmware: Kopf, 32 KB Flash, 256 Byte EEPROM (Aufbau: firmware/n/…/n_cnp.c, nc_abbild_lesen).
Aufruf: abbild_esp.py [FREIGABE-ORDNER] ZIEL. Ohne Freigabe-Bau gibt es keine Datei, dann kann das Webinterface nur ansehen."""
import binascii
import pathlib
import sys

import abbild
from geraet import Abbruch


def packen(ordner):
    flash, j = abbild.abbild_laden(ordner)
    daten = flash + abbild.eeprom_abbild()
    kopf = b"R58C\0\1" + binascii.crc_hqx(daten, 0xFFFF).to_bytes(2, "big") + j["version"].encode().ljust(12, b"\0")[:12]
    kopf += j["crc"].encode().ljust(9, b"\0") + j["trimm_chip"].encode().ljust(5, b"\0")
    return kopf.ljust(64, b"\0") + daten


if __name__ == "__main__":
    ziel = pathlib.Path(sys.argv[-1])
    try:
        ziel.write_bytes(packen(pathlib.Path(sys.argv[1]) if len(sys.argv) > 2 else abbild.FREIGABE))
    except Abbruch as f:
        ziel.unlink(missing_ok=True)
        sys.exit(str(f))
