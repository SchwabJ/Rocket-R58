"""Gemeinsame Hilfen der Simulator-Tests: Pfade, Verträge, Regeln."""
from __future__ import annotations

import sys
from pathlib import Path

sys.dont_write_bytecode = True
HIER = Path(__file__).resolve().parent
SIM = HIER.parent
for p in (str(SIM), str(SIM.parent)):
    if p not in sys.path:
        sys.path.insert(0, p)

import vertrag as vertrag_mod  # noqa: E402

DATEN = HIER / "daten"

_cache = {}


def echt():
    if "echt" not in _cache:
        _cache["echt"] = vertrag_mod.laden(vertrag_mod.PFAD_ECHT)
    return _cache["echt"]


def demo():
    if "demo" not in _cache:
        _cache["demo"] = vertrag_mod.laden(vertrag_mod.PFAD_DEMO)
    return _cache["demo"]


def mini_vertrag(werte: list, vps: list) -> "vertrag_mod.Vertrag":
    """Kleinster gültiger Vertrag für gezielte Dekodier-Tests."""
    return vertrag_mod.Vertrag({
        "art": "test", "werte": werte, "absichten": [], "regeln": [],
        "stufen": [{"id": "1a", "label": "nur lesen"}], "vps": vps,
    })
