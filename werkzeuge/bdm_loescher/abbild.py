"""Was auf den Chip kommt und ob er gelöscht werden darf: Freigabe-Bau, EEPROM mit Füllmarke, Ergebnis der Schutzprobe.
Eine Quelle für bdm_loeschen.py (ESP32-C3 am Mac) und abbild_esp.py (Webinterface am ESP32-S3)."""
import json
import os
import pathlib
import subprocess
import sys

HIER = pathlib.Path(__file__).resolve().parent
REPO = HIER.parent.parent
ORIGINAL = REPO / "firmware/original"
sys.path.insert(0, str(HIER.parent / "bdm_schreiber"))
sys.path.insert(0, str(ORIGINAL / "hal"))
import importlib.util  # noqa: E402

import pins  # noqa: E402
from geraet import Abbruch  # noqa: E402

_s = importlib.util.spec_from_file_location("hal_abbild", ORIGINAL / "hal/abbild.py")  # heißt dort auch „abbild“
hal = importlib.util.module_from_spec(_s)
_s.loader.exec_module(hal)

FLASH, FLASH_LAENGE, EEPROM_LAENGE = 0x8000, 32768, 256
RING, PLAETZE, FOLGE, VOLL = 192, 32, 16, 3  # firmware/original/kern/or_einst.c
FREIGABE = ORIGINAL / "bau/freigabe"
SCHUTZPROBE = REPO / "chip_protokolle/schutzprobe"


def eeprom_abbild():
    """Kopien der Einstellungen leer (es gelten die Werkswerte), Füllmarke „voll“ an allen Plätzen: Der Dampfkessel ist voll.
    Mit leerem Ring erlaubte die eigene Software die lange Erstfüllung."""
    ring = b"".join(bytes([f, (~f & 0xFF) ^ VOLL]) for f in range(FOLGE, FOLGE + PLAETZE))
    return b"\xff" * RING + ring


def abbild_laden(ordner):
    """Die drei Dateien des Freigabe-Baus, gegeneinander geprüft: (32 KB lückenlos, Beschreibung). Aufgefüllt wird nichts: Der
    Lader hat im Chip keine eigene Prüfsumme, ein Loch fiele nie mehr auf."""
    try:
        ab, j = hal.lies_freigabe(str(ordner))
        if len(j["trimm_chip"]) != 4:
            raise ValueError("es fehlt, für welchen Chip der Taktabgleich gilt")
    except (OSError, ValueError, KeyError, TypeError, hal.BauFehler) as f:
        raise Abbruch(f"Abbild {ordner} abgelehnt: {f}") from None
    return bytes(ab), j


def freigabe():
    """Der Freigabe-Bau, frisch gebaut. Ein liegengebliebener von früher zählt nicht."""
    liste = pins.Liste()
    fehlt = pins.pruefe(liste) + pins.fehlende(liste)
    if fehlt:
        raise Abbruch(f"Es gibt keinen Freigabe-Bau, {len(fehlt)} Punkte fehlen in firmware/original/hal/pins.def:\n   " + "\n   ".join(fehlt))
    b = subprocess.run(["make", "-j8", "-C", str(ORIGINAL), "freigabe"], capture_output=True, text=True, env={"OR_PROZESSE": "4", **os.environ})
    if b.returncode:
        raise Abbruch(f"Der Freigabe-Bau ist gescheitert:\n{(b.stdout + b.stderr)[-1500:]}")
    return abbild_laden(FREIGABE)


def chip_passt(j, uuid):
    if not uuid.endswith(j["trimm_chip"]):
        raise Abbruch(f"Der Taktabgleich im Abbild gilt nur für den Chip …{j['trimm_chip']}, nicht für …{uuid[-4:]}. Es wurde nichts verändert.")


def schutzprobe_verlangen(uuid, ordner=SCHUTZPROBE):
    """Bricht das Löschen selbst ab, lässt sich der Chip nur retten, wenn sein Schutz über BDM aufhebbar ist. Ohne diesen Nachweis
    für genau diesen Chip (werkzeuge/bdm_schutzprobe) wird nicht gelöscht."""
    datei = pathlib.Path(ordner) / uuid / "schutzprobe.json"
    try:
        j = json.loads(datei.read_text())
        vor, nach, fprot, eeprot = j["vorher"], j["nach_einschalten"], j["fprot"], j["eeprot"]
        gut = (j["uuid"] == uuid and j["ergebnis"] == "GUT" and not j.get("trocken") and j["werkzeug"] == "bdm_schutzprobe"
               and fprot["zu"] == "7F" and eeprot["zu"] == "07" and int(fprot["auf"], 16) & 0xA4 == 0xA4 and int(eeprot["auf"], 16) & 0x80
               and all(nach[r] == vor[r] for r in ("fprot", "eeprot", "fclkdiv")))
    except (OSError, ValueError, KeyError, TypeError):
        gut = False
    if not gut:
        raise Abbruch(f"Für den Chip {uuid} gibt es kein gutes Ergebnis der Schutzprobe (werkzeuge/bdm_schutzprobe). Es wird nicht gelöscht.")


def schutzprobe_chips(ordner=SCHUTZPROBE):
    """Alle Chips mit gutem Ergebnis."""
    aus = []
    for d in sorted(pathlib.Path(ordner).glob("*/schutzprobe.json")):
        try:
            schutzprobe_verlangen(d.parent.name, ordner)
            aus.append(d.parent.name)
        except Abbruch:
            pass
    return aus
