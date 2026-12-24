#!/usr/bin/env python3
"""Meldet das Ergebnis der Schutzprobe an den Zero. Ohne ein gutes löscht er den Chip nicht, ein schlechtes nimmt ein früheres gutes zurück.

    ./melden.py                     an http://rocket.local
    ./melden.py --esp 192.168.4.1   an diese Adresse

Geprüft wird die Datei der Schutzprobe so streng wie vor dem Löschen am Mac (bdm_loescher/abbild.py). Liegen gute Ergebnisse
für mehrere Chips da, wird nichts gemeldet. Ende: 0 gutes Ergebnis angekommen, sonst 1.
"""
import argparse
import datetime
import json
import pathlib
import sys
import urllib.error
import urllib.request

HIER = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HIER.parent / "bdm_loescher"))
from abbild import SCHUTZPROBE, schutzprobe_chips  # noqa: E402


def senden(esp, chip, ergebnis, zeit):
    koerper = json.dumps({"chip": chip, "ergebnis": ergebnis, "zeit": int(zeit.timestamp())}).encode()
    return urllib.request.Request(f"http://{esp}/api/v1/platine/cnp/schutzprobe", koerper, {"Content-Type": "application/json"}, method="POST")


def zeitpunkt(datei):
    zeit = datetime.datetime.fromisoformat(datei["zeit"])
    if zeit.tzinfo is None:
        raise ValueError
    return zeit


def schlechte_melden(esp, ordner):
    """Eine wiederholte Probe überschreibt ihre Datei. Fällt sie schlecht aus, muss der Zero sein früheres GUT vergessen."""
    n = 0
    for d in sorted(pathlib.Path(ordner).glob("*/schutzprobe.json")):
        try:
            j = json.loads(d.read_text())
            if j["uuid"] != d.parent.name or j["ergebnis"] == "GUT" or j.get("trocken") or j["werkzeug"] != "bdm_schutzprobe":
                continue
            anfrage = senden(esp, j["uuid"], str(j["ergebnis"]), zeitpunkt(j))
        except (OSError, ValueError, KeyError, TypeError):
            continue
        try:
            with urllib.request.urlopen(anfrage, timeout=10):
                code = None
        except urllib.error.HTTPError as f:           # 409 „schutzprobe“ ist hier die richtige Antwort: angekommen, gibt nichts frei
            try:
                code = json.loads(f.read())["code"]
            except (ValueError, KeyError, TypeError):
                code = None
        except (OSError, ValueError) as f:
            sys.exit(f"Das schlechte Ergebnis für {j['uuid']} ist nicht angekommen: {f}. Über den Zero nicht aufspielen.")
        if code != "schutzprobe":
            sys.exit(f"Das schlechte Ergebnis für {j['uuid']} hat der Zero nicht angenommen. Über den Zero nicht aufspielen.")
        n += 1
    return n


def melden(esp, ordner):
    """Text für den Bildschirm. SystemExit, wenn es nicht angekommen ist."""
    schlecht = schlechte_melden(esp, ordner)
    chips = schutzprobe_chips(ordner)
    if not chips and schlecht:
        sys.exit("Schlechtes Ergebnis gemeldet. Der Zero gibt diesen Chip nicht zum Löschen frei.")
    if len(chips) != 1:
        sys.exit(f"Es muss genau ein gutes Ergebnis der Schutzprobe geben, in {ordner} sind es {len(chips)}. Nichts gemeldet.")
    try:
        zeit = zeitpunkt(json.loads((pathlib.Path(ordner) / chips[0] / "schutzprobe.json").read_text()))
    except (OSError, ValueError, KeyError, TypeError):
        sys.exit("In der Datei der Schutzprobe fehlt die Zeit. Nichts gemeldet.")
    try:
        with urllib.request.urlopen(senden(esp, chips[0], "GUT", zeit), timeout=10) as r:
            a = json.loads(r.read())
    except urllib.error.HTTPError as f:
        try:
            grund = json.loads(f.read())["fehler"]
        except (ValueError, KeyError, TypeError):
            grund = f"Status {f.code}"
        sys.exit(f"Der Zero hat das Ergebnis abgelehnt: {grund}")
    except (OSError, ValueError) as f:
        sys.exit(f"Der Zero antwortet nicht wie erwartet: {f}")
    if not isinstance(a, dict) or a.get("ok") is not True:
        sys.exit(f"Der Zero antwortet nicht wie erwartet: {a}")
    if a.get("schutzprobe") == "gut":
        return f"Angekommen. Der Zero kennt den Chip {chips[0]} und gibt ihn zum Aufspielen frei."
    if a.get("schutzprobe") == "offen":
        return f"Angekommen und gespeichert. Es gilt, sobald der Zero den Chip {chips[0]} angesehen hat."
    sys.exit(f"Am Zero steckt ein anderer Chip als bei der Schutzprobe ({chips[0]}). Nicht aufspielen.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter, allow_abbrev=False)
    p.add_argument("--esp", default="rocket.local", help="Adresse des Zero")
    p.add_argument("--ordner", type=pathlib.Path, default=SCHUTZPROBE, help="Ablage der Schutzprobe")
    a = p.parse_args()
    print(melden(a.esp, a.ordner))
