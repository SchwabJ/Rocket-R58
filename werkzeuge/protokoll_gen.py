#!/usr/bin/env python3
"""Erzeugt aus protokoll/protokoll.yaml die Dateien für Simulator, Web und Display.

    python3 werkzeuge/protokoll_gen.py            # prüfen und erzeugen
    python3 werkzeuge/protokoll_gen.py --pruefen  # nur prüfen
    python3 werkzeuge/protokoll_gen.py --quelle <yaml> --ziel <ordner>   # z. B. Abnahmetest an einer Kopie

Ausgabe (protokoll/erzeugt/):
    protokoll.json       echter Vertrag
    protokoll_demo.json  echter Vertrag + fiktive Belegungen aus demo_annahmen.yaml
    protokoll.h / .c     Tabellen und Konstanten für C (Display, später B/N)

Bricht mit Fehlerliste ab, wenn die YAML-Datei nicht stimmig ist. Nur PyYAML nötig.
"""
from __future__ import annotations

import copy
import json
import re
import sys
from pathlib import Path

import yaml

WURZEL = Path(__file__).resolve().parent.parent
QUELLE = WURZEL / "protokoll" / "protokoll.yaml"
DEMO = WURZEL / "protokoll" / "demo_annahmen.yaml"
ZIEL = WURZEL / "protokoll" / "erzeugt"

LINK_VERSION = 1
STATUS = ["offen", "hypothese", "wahrscheinlich", "belegt", "geplant"]
HERKUNFT = ["gemessen", "abgeleitet", "geschaetzt"]
TYPEN = ["float", "int", "bool", "enum", "text", "datetime", "objekt"]
UMRECHNUNG = ["minus1000", "minus100", "direkt", "jahr2000", "ignorieren"]
RICHTUNG = ["M→D", "D→M", "D↔M"]
QUELL_ARTEN = ["vp", "abgeleitet", "shelly", "box"]
VP_ZUSATZ = ["bit", "gleich", "ungleich", "abbildung"]
ABSICHT_WERT = [None, "bool", "int", "enum", "datetime"]
QUELLEN_ABSICHT = ["lokal", "web", "mqtt", "homekit", "matter", "zeitplan", "system"]

# Matter: feste Liste der Endpunkt-Typen. IDs aus esp-matter (esp_matter_endpoint.h, *_DEVICE_TYPE_ID)
# und connectedhomeip (zzz_generated/app-common/clusters/*/ClusterId.h, AttributeIds.h), Stand
# arduino-esp32 3.3.12. N übernimmt die Tabelle aus protokoll.json.
MATTER_TYPEN = {
    "temperatursensor": {"geraetetyp": 0x0302, "geraetetyp_name": "Temperature Sensor",
                         "cluster": 0x0402, "cluster_name": "Temperature Measurement",
                         "attribut": "MeasuredValue", "einheit": "0,01 °C (int16)",
                         "wert_typen": ["float", "int"]},
    "ein_aus": {"geraetetyp": 0x010A, "geraetetyp_name": "On/Off Plug-in Unit",
                "cluster": 0x0006, "cluster_name": "On/Off",
                "attribut": "OnOff", "einheit": "bool", "wert_typen": ["bool", "enum"]},
    "kontaktsensor": {"geraetetyp": 0x0015, "geraetetyp_name": "Contact Sensor",
                      "cluster": 0x0045, "cluster_name": "Boolean State",
                      "attribut": "StateValue", "einheit": "bool, true = geschlossen",
                      "wert_typen": ["bool", "enum"]},
    "wassermelder": {"geraetetyp": 0x0043, "geraetetyp_name": "Water Leak Detector",
                     "cluster": 0x0045, "cluster_name": "Boolean State",
                     "attribut": "StateValue", "einheit": "bool, true = Wasser erkannt",
                     "wert_typen": ["bool"]},
    # Electrical Sensor (0x0510, esp-matter ESP_MATTER_ELECTRICAL_SENSOR_DEVICE_TYPE_ID): Power Topology (Node),
    # Electrical Power Measurement 0x0090 (ActivePower in mW) und Electrical Energy Measurement 0x0091
    # (CumulativeEnergyImported in mWh). Der Wert des Endpunkts ist die Leistung in W; die Energie führt N selbst.
    "energiesensor": {"geraetetyp": 0x0510, "geraetetyp_name": "Electrical Sensor",
                      "cluster": 0x0090, "cluster_name": "Electrical Power Measurement",
                      "attribut": "ActivePower", "einheit": "mW (int64); dazu Energie in mWh (Cluster 0x0091)",
                      "wert_typen": ["float", "int"]},
}
MATTER_ENTDECKUNG = {"softap": 1 << 0, "ble": 1 << 1, "netzwerk": 1 << 2}   # SetupPayload.h
MATTER_TEST_VENDOREN = range(0xFFF1, 0xFFF5)
MATTER_ENDPUNKT_FELDER = {"id", "name", "typ", "wert", "gleich", "ein", "aus", "stufe", "geplant", "text"}

# Wartung (Abschnitt 7): Grundlage des Stands. bezuege = aus bezug.gesamt, monate = Kalendermonate.
WARTUNG_GRUNDLAGEN = {"bezuege": "bezug.gesamt", "monate": None}
WARTUNG_FELDER = {"art", "label", "grundlage", "regel", "seit", "faellig", "text"}


class Fehler(Exception):
    pass


def lade(pfad: Path):
    with pfad.open(encoding="utf-8") as f:
        return yaml.safe_load(f)


# ---------------------------------------------------------------- Prüfung
def pruefe(v: dict) -> list[str]:
    f: list[str] = []

    def pflicht(obj, schluessel, wo):
        for s in schluessel:
            if s not in obj:
                f.append(f"{wo}: Feld „{s}“ fehlt")

    pflicht(v, ["version", "stand", "stufen", "vps", "werte", "absichten", "seiten", "tasten", "fehler", "regeln"], "Wurzel")
    if f:
        return f

    stufen = [s["id"] for s in v["stufen"]]
    if len(set(stufen)) != len(stufen):
        f.append("stufen: doppelte id")

    # VPs: Bereiche dürfen sich nicht überschneiden
    belegt: dict[int, str] = {}
    vp_adr = set()
    for i, vp in enumerate(v["vps"]):
        wo = f"vps[{i}] {vp.get('name', '?')}"
        pflicht(vp, ["adr", "richtung", "name", "umrechnung", "status", "text"], wo)
        if vp.get("status") not in STATUS:
            f.append(f"{wo}: unbekannter status „{vp.get('status')}“")
        if vp.get("umrechnung") not in UMRECHNUNG:
            f.append(f"{wo}: unbekannte umrechnung „{vp.get('umrechnung')}“")
        if vp.get("richtung") not in RICHTUNG:
            f.append(f"{wo}: unbekannte richtung „{vp.get('richtung')}“")
        adr = vp.get("adr")
        if not isinstance(adr, int):
            f.append(f"{wo}: adr muss eine Zahl sein (0x…)")
            continue
        vp_adr.add(adr)
        for a in range(adr, adr + int(vp.get("wort", 1))):
            if a in belegt:
                f.append(f"{wo}: VP {a:04X} schon belegt durch {belegt[a]}")
            belegt[a] = vp.get("name", "?")
    namen = [vp.get("name") for vp in v["vps"]]
    for n in set(namen):
        if namen.count(n) > 1:
            f.append(f"vps: Name „{n}“ doppelt")

    def pruefe_quelle(q, wo):
        if q is None:
            return
        if not isinstance(q, dict):
            f.append(f"{wo}: quelle muss null oder ein Objekt sein")
            return
        arten = [k for k in q if k in QUELL_ARTEN]
        if len(arten) != 1:
            f.append(f"{wo}: quelle braucht genau eins von {QUELL_ARTEN}")
            return
        unbekannt = [k for k in q if k not in QUELL_ARTEN + VP_ZUSATZ]
        if unbekannt:
            f.append(f"{wo}: unbekannte Felder in quelle: {unbekannt}")
        if "vp" in q:
            if q["vp"] not in belegt:
                f.append(f"{wo}: quelle zeigt auf VP {q['vp']:04X}, die nicht in vps steht")
            zusatz = [k for k in q if k in VP_ZUSATZ]
            if len(zusatz) > 1:
                f.append(f"{wo}: nur eins von {VP_ZUSATZ} erlaubt")
            if "bit" in q and not (0 <= q["bit"] <= 15):
                f.append(f"{wo}: bit muss 0…15 sein")
        elif any(k in q for k in VP_ZUSATZ):
            f.append(f"{wo}: {VP_ZUSATZ} nur zusammen mit vp")

    ids = set()
    for i, w in enumerate(v["werte"]):
        wo = f"werte[{i}] {w.get('id', '?')}"
        pflicht(w, ["id", "typ", "quelle", "status", "label"], wo)
        if w.get("id") in ids:
            f.append(f"{wo}: id doppelt")
        ids.add(w.get("id"))
        if not re.fullmatch(r"[a-z_]+(\.[a-z_]+)+", str(w.get("id"))):
            f.append(f"{wo}: id muss „bereich.name“ in Kleinbuchstaben sein")
        if w.get("typ") not in TYPEN:
            f.append(f"{wo}: unbekannter typ „{w.get('typ')}“")
        if w.get("typ") == "enum" and not w.get("werte"):
            f.append(f"{wo}: enum braucht werte")
        if w.get("status") not in STATUS:
            f.append(f"{wo}: unbekannter status „{w.get('status')}“ (erlaubt: {STATUS})")
        if "herkunft" in w and w["herkunft"] not in HERKUNFT:
            f.append(f"{wo}: unbekannte herkunft „{w['herkunft']}“ (erlaubt: {HERKUNFT})")
        pruefe_quelle(w.get("quelle"), wo)
        if w.get("quelle") is None and w.get("status") in ("belegt", "wahrscheinlich"):
            f.append(f"{wo}: status {w['status']} ohne quelle")
        for k in w.get("kandidaten", []) or []:
            if k not in belegt:
                f.append(f"{wo}: Kandidat VP {k:04X} steht nicht in vps")
        if "bereich" in w and (len(w["bereich"]) != 2 or w["bereich"][0] > w["bereich"][1]):
            f.append(f"{wo}: bereich muss [min, max] sein")

    arten = set()
    for i, a in enumerate(v["absichten"]):
        wo = f"absichten[{i}] {a.get('art', '?')}"
        pflicht(a, ["art", "wert", "label", "stufe", "ziel", "weg", "quellen", "status"], wo)
        if a.get("art") in arten:
            f.append(f"{wo}: art doppelt")
        arten.add(a.get("art"))
        if a.get("stufe") not in stufen:
            f.append(f"{wo}: stufe „{a.get('stufe')}“ nicht in stufen")
        if a.get("wert") not in ABSICHT_WERT:
            f.append(f"{wo}: wert muss eins von {ABSICHT_WERT} sein")
        if a.get("status") not in STATUS:
            f.append(f"{wo}: unbekannter status „{a.get('status')}“")
        for q in a.get("quellen", []):
            if q not in QUELLEN_ABSICHT:
                f.append(f"{wo}: unbekannte quelle „{q}“")
        for wid in (a.get("ziel") or {}):
            if wid not in ids:
                f.append(f"{wo}: ziel nennt unbekannten Wert „{wid}“")
        for j, s in enumerate(a.get("weg") or []):
            erlaubt = {"taste", "auf_seite", "minus_taste", "wiederholen"}
            if not {"taste", "auf_seite"} <= set(s) or set(s) - erlaubt:
                f.append(f"{wo}: weg[{j}] braucht taste und auf_seite, optional minus_taste und wiederholen")
            if ("wiederholen" in s) != ("minus_taste" in s):
                f.append(f"{wo}: weg[{j}]: wiederholen und minus_taste gehören zusammen")
            if "wiederholen" in s:
                if s["wiederholen"] != "differenz":
                    f.append(f"{wo}: weg[{j}]: wiederholen kennt nur „differenz“")
                if a.get("wert") != "int" or len(a.get("ziel") or {}) != 1:
                    f.append(f"{wo}: weg[{j}]: wiederholen braucht eine int-Absicht mit genau einem Ziel")
        if sum(1 for s in (a.get("weg") or []) if "wiederholen" in s) > 1:
            f.append(f"{wo}: höchstens ein Schritt mit wiederholen")
        if a.get("kippen") and (a.get("wert") != "bool" or len(a.get("ziel") or {}) != 1):
            f.append(f"{wo}: kippen braucht eine bool-Absicht mit genau einem Ziel")
        if len(a.get("weg") or []) > 8:
            f.append(f"{wo}: weg hat mehr als 8 Schritte (Kern: NV_MAX_WEG)")
        if a.get("wert") == "int" and "bereich" not in a:
            f.append(f"{wo}: int-Absicht braucht bereich")
        if "tasten_bereich" in a:
            b, tb = a.get("bereich") or [0, 0], a["tasten_bereich"]
            if len(tb) != 2 or not b[0] <= tb[0] <= tb[1] <= b[1]:
                f.append(f"{wo}: tasten_bereich {tb} muss in bereich {b} liegen")
        if a.get("wert") == "enum" and not a.get("werte"):
            f.append(f"{wo}: enum-Absicht braucht werte")
        # N schaltet nie aus eigenem Antrieb ein: „system“ ist für ein verboten (Zeitplan bleibt erlaubt).
        if a.get("art") == "ein" and "system" in (a.get("quellen") or []):
            f.append(f"{wo}: Quelle system ist für ein verboten (N schaltet nie von selbst ein)")

    for i, w in enumerate(v.get("seitenwechsel_lokal") or []):
        if set(w) != {"von", "nach"} or not all(isinstance(w[k], int) for k in ("von", "nach")):
            f.append(f"seitenwechsel_lokal[{i}]: braucht genau von und nach (ganze Zahlen)")
    if len(v.get("seitenwechsel_lokal") or []) > 16:
        f.append("seitenwechsel_lokal: höchstens 16 Einträge (Kern: NV_MAX_SEITENWECHSEL)")

    nrn = [s.get("nr") for s in v["seiten"]]
    if len(set(nrn)) != len(nrn):
        f.append("seiten: nr doppelt")
    for s in v["seiten"] + v["tasten"] + v["fehler"]:
        if s.get("status") not in STATUS:
            f.append(f"seiten/tasten/fehler {s}: unbekannter status")
    codes = [t.get("code") for t in v["tasten"]]
    if len(set(codes)) != len(codes):
        f.append("tasten: code doppelt")

    for rid, r in v["regeln"].items():
        wo = f"regeln.{rid}"
        if "standard" not in r or "label" not in r:
            f.append(f"{wo}: standard und label nötig")
        if r.get("standard") is None:
            # null = nicht gesetzt (kein belegter Wert); nur für ganze Zahlen mit Bereich
            if not ("bereich" in r and all(isinstance(x, int) for x in r["bereich"])):
                f.append(f"{wo}: standard null nur mit ganzzahligem bereich")
        elif "bereich" in r and not (r["bereich"][0] <= r["standard"] <= r["bereich"][1]):
            f.append(f"{wo}: standard liegt außerhalb von bereich")
        # Nachkommastellen, die Eingabe und N annehmen; ohne Angabe gilt: ganze Zahl, wenn Standard bzw. Bereich ganz sind
        if "nachkomma" in r and r["nachkomma"] not in (1, 2):
            f.append(f"{wo}: nachkomma muss 1 oder 2 sein")
        if "werte" in r and r["standard"] not in r["werte"]:
            f.append(f"{wo}: standard nicht in werte")

    if "matter" in v:
        f += pruefe_matter(v["matter"], {w.get("id"): w for w in v["werte"]},
                           {a.get("art"): a for a in v["absichten"]}, stufen)
    # Standby in Stufen: die abgesenkten Sollwerte müssen in den Bereich der Absichten passen (sonst 400, §7 Schritt 7)
    for rid, art in (("leerlauf.abgesenkt_kaffee_c", "soll_kaffee"), ("leerlauf.abgesenkt_dampf_c", "soll_dampf")):
        r = v["regeln"].get(rid)
        a = next((x for x in v["absichten"] if x.get("art") == art), None)
        if r and a and a.get("bereich") and r.get("bereich") and not (
                a["bereich"][0] <= r["bereich"][0] and r["bereich"][1] <= a["bereich"][1]):
            f.append(f"regeln.{rid}: bereich {r['bereich']} muss in den Bereich der Absicht {art} {a['bereich']} passen")
    if "wartung" in v:
        f += pruefe_wartung(v["wartung"], {w.get("id"): w for w in v["werte"]},
                            {a.get("art"): a for a in v["absichten"]}, v["regeln"])
    return f


def pruefe_wartung(liste, werte: dict, absichten: dict, regeln: dict) -> list[str]:
    """Abschnitt wartung: Arten = Werte der Absicht wartung_erledigt, Regeln und Werte vorhanden,
    Status der Rückspül-Werte = Status von bezug.gesamt."""
    f: list[str] = []
    if not isinstance(liste, list):
        return ["wartung: muss eine Liste sein"]
    a = absichten.get("wartung_erledigt")
    if a is None:
        return ["wartung: braucht die Absicht wartung_erledigt"]
    if a.get("wert") != "enum" or not a.get("intern"):
        f.append("absichten wartung_erledigt: muss wert enum und intern: true haben")
    arten = []
    for i, e in enumerate(liste):
        wo = f"wartung[{i}] {e.get('art', '?') if isinstance(e, dict) else '?'}"
        if not isinstance(e, dict):
            f.append(f"{wo}: muss ein Objekt sein")
            continue
        for s in ("art", "label", "grundlage", "regel", "seit", "faellig"):
            if s not in e:
                f.append(f"{wo}: Feld „{s}“ fehlt")
        fremd = sorted(set(e) - WARTUNG_FELDER)
        if fremd:
            f.append(f"{wo}: unbekannte Felder {fremd}")
        arten.append(e.get("art"))
        if e.get("grundlage") not in WARTUNG_GRUNDLAGEN:
            f.append(f"{wo}: grundlage muss eins von {list(WARTUNG_GRUNDLAGEN)} sein")
        r = regeln.get(e.get("regel"))
        if r is None:
            f.append(f"{wo}: unbekannte Regel „{e.get('regel')}“")
        elif not ((isinstance(r.get("standard"), int) or r.get("standard") is None) and r.get("bereich")
                  and r["bereich"][0] == 0):
            f.append(f"{wo}: Regel {e.get('regel')} braucht eine ganze Zahl mit Bereich ab 0 (0 = aus)")
        for feld, typ in (("seit", "int"), ("faellig", "bool")):
            w = werte.get(e.get(feld))
            if w is None:
                f.append(f"{wo}: {feld}: unbekannter Wert „{e.get(feld)}“")
            elif w.get("typ") != typ:
                f.append(f"{wo}: {feld}: Wert {w['id']} muss typ {typ} haben")
            elif (w.get("quelle") or {}).get("abgeleitet") != "wartung":
                f.append(f"{wo}: {feld}: Wert {w['id']} braucht quelle {{abgeleitet: wartung}}")
            basis = WARTUNG_GRUNDLAGEN.get(e.get("grundlage"))
            if w is not None and basis and basis in werte and w.get("status") != werte[basis].get("status"):
                f.append(f"{wo}: {feld}: Status von {w['id']} ({w.get('status')}) muss gleich dem von {basis} "
                         f"({werte[basis].get('status')}) sein")
    if len(set(arten)) != len(arten):
        f.append("wartung: art doppelt")
    if sorted(map(str, arten)) != sorted(map(str, a.get("werte") or [])):
        f.append(f"wartung: Arten {arten} müssen genau die Werte der Absicht wartung_erledigt sein ({a.get('werte')})")
    return f


def pruefe_matter(m, werte: dict, absichten: dict, stufen: list) -> list[str]:
    """Abschnitt matter: Gerät, Endpunkte (IDs, Typen, Werte, Absichten, Stufen)."""
    f: list[str] = []
    if not isinstance(m, dict):
        return ["matter: muss ein Objekt sein"]
    for s in ("stand", "geraet", "endpunkte"):
        if s not in m:
            f.append(f"matter: Feld „{s}“ fehlt")
    g = m.get("geraet") or {}
    for s in ("name", "vendor_id", "product_id", "entdeckung"):
        if s not in g:
            f.append(f"matter.geraet: Feld „{s}“ fehlt")
    for s in ("vendor_id", "product_id"):
        x = g.get(s)
        if s in g and (not isinstance(x, int) or isinstance(x, bool) or not 0 <= x <= 0xFFFF):
            f.append(f"matter.geraet.{s}: muss 0…0xFFFF sein")
    if g.get("vendor_id") in MATTER_TEST_VENDOREN and g.get("test_ids") is not True:
        f.append("matter.geraet: vendor_id ist eine Test-ID, dann muss test_ids: true dastehen")
    ent = g.get("entdeckung")
    if "entdeckung" in g and (not isinstance(ent, list) or not ent or any(e not in MATTER_ENTDECKUNG for e in ent)):
        f.append(f"matter.geraet.entdeckung: Liste aus {list(MATTER_ENTDECKUNG)}")
    eps = m.get("endpunkte") or []
    if not isinstance(eps, list):
        return f + ["matter.endpunkte: muss eine Liste sein"]
    ids, namen = set(), set()
    for i, e in enumerate(eps):
        wo = f"matter.endpunkte[{i}] {e.get('name', '?') if isinstance(e, dict) else '?'}"
        if not isinstance(e, dict):
            f.append(f"{wo}: muss ein Objekt sein")
            continue
        for s in ("id", "name", "typ", "wert", "stufe"):
            if s not in e:
                f.append(f"{wo}: Feld „{s}“ fehlt")
        fremd = sorted(set(e) - MATTER_ENDPUNKT_FELDER)
        if fremd:
            f.append(f"{wo}: unbekannte Felder {fremd}")
        eid = e.get("id")
        if not isinstance(eid, int) or isinstance(eid, bool) or not 1 <= eid <= 65534:
            f.append(f"{wo}: id muss 1…65534 sein (0 ist der Root-Node)")
        elif eid in ids:
            f.append(f"{wo}: id {eid} doppelt")
        ids.add(eid)
        if e.get("name") in namen:
            f.append(f"{wo}: name doppelt")
        namen.add(e.get("name"))
        typ = e.get("typ")
        if typ not in MATTER_TYPEN:
            f.append(f"{wo}: unbekannter typ „{typ}“ (erlaubt: {list(MATTER_TYPEN)})")
        if e.get("stufe") not in stufen:
            f.append(f"{wo}: stufe „{e.get('stufe')}“ nicht in stufen")
        if "geplant" in e and not isinstance(e["geplant"], bool):
            f.append(f"{wo}: geplant muss true oder false sein")
        geplant = e.get("geplant") is True
        w = werte.get(e.get("wert"))
        if w is None:
            f.append(f"{wo}: unbekannter Wert „{e.get('wert')}“")
        elif typ in MATTER_TYPEN:
            if w.get("typ") not in MATTER_TYPEN[typ]["wert_typen"]:
                f.append(f"{wo}: Wert {w['id']} hat typ {w.get('typ')}, {typ} braucht {MATTER_TYPEN[typ]['wert_typen']}")
            if typ in ("temperatursensor", "energiesensor"):
                einheit = "°C" if typ == "temperatursensor" else "W"
                if w.get("einheit") != einheit:
                    f.append(f"{wo}: {typ} braucht einen Wert in {einheit}")
                if "gleich" in e:
                    f.append(f"{wo}: gleich gibt es nur bei ein_aus, kontaktsensor und wassermelder")
            elif w.get("typ") == "enum":
                if e.get("gleich") not in (w.get("werte") or []):
                    f.append(f"{wo}: gleich „{e.get('gleich')}“ steht nicht in den werten von {w['id']}")
            elif w.get("typ") == "bool" and "gleich" in e and not isinstance(e["gleich"], bool):
                f.append(f"{wo}: gleich muss bei bool true oder false sein")
        if typ == "ein_aus":
            for richtung in ("ein", "aus"):
                b = e.get(richtung)
                if not isinstance(b, dict) or "absicht" not in b:
                    f.append(f"{wo}: {richtung} braucht {{absicht: …}}")
                    continue
                if set(b) - {"absicht", "wert"}:
                    f.append(f"{wo}: {richtung}: nur absicht und wert erlaubt")
                a = absichten.get(b["absicht"])
                if a is None:
                    f.append(f"{wo}: {richtung}: unbekannte Absicht „{b['absicht']}“")
                    continue
                if a.get("wert") is None and "wert" in b:
                    f.append(f"{wo}: {richtung}: Absicht {a['art']} nimmt keinen Wert")
                if a.get("wert") == "bool" and not isinstance(b.get("wert"), bool):
                    f.append(f"{wo}: {richtung}: Absicht {a['art']} braucht wert true oder false")
                if a.get("wert") not in (None, "bool"):
                    f.append(f"{wo}: {richtung}: Absicht {a['art']} hat Wert {a.get('wert')}, für ein_aus geht nur ohne Wert oder bool")
                if not geplant and "matter" not in (a.get("quellen") or []):
                    f.append(f"{wo}: {richtung}: Absicht {a['art']} erlaubt die Quelle matter nicht")
        else:
            for richtung in ("ein", "aus"):
                if richtung in e:
                    f.append(f"{wo}: {richtung} gibt es nur bei ein_aus")
    return f


# ---------------------------------------------------------------- Aufbereitung
def herkunft_von(w: dict) -> str | None:
    if "herkunft" in w:
        return w["herkunft"]
    q = w.get("quelle")
    if q is None:
        return None
    if "abgeleitet" in q:
        return "abgeleitet"
    return "gemessen"


def quelle_text(q) -> str | None:
    if q is None:
        return None
    if "vp" in q:
        t = f"VP {q['vp']:04X}"
        if "bit" in q:
            t += f" Bit {q['bit']}"
        if "gleich" in q:
            t += f" = {q['gleich']}"
        if "ungleich" in q:
            t += f" ≠ {q['ungleich']}"
        if "abbildung" in q:
            t += " (Abbildung)"
        return t
    if "abgeleitet" in q:
        return f"Regel {q['abgeleitet']}"
    if "shelly" in q:
        return f"Shelly {q['shelly']}"
    if "box" in q:
        return f"Box {q['box']}"
    return None


def hinweis_von(w: dict) -> str:
    st = w["status"]
    if st == "offen":
        k = w.get("kandidaten")
        return "noch unbekannt" + (f" (Kandidaten VP {', '.join(f'{x:04X}' for x in k)})" if k else "")
    if st == "hypothese":
        return "Hypothese, noch nicht belegt"
    if st == "geplant":
        q = w.get("quelle") or {}
        if "shelly" in q:
            return "kommt mit der Messsteckdose"
        if "box" in q:
            return "kommt mit der Box"
        return "kommt später"
    if st == "wahrscheinlich":
        return "wahrscheinlich, gezielter Beleg fehlt"
    return "belegt"


def absicht_vollstaendig(a: dict) -> bool:
    if a.get("intern"):
        return a["status"] in ("belegt", "wahrscheinlich")
    weg = a.get("weg")
    return bool(weg) and all(s["taste"] is not None for s in weg) and a["status"] in ("belegt", "wahrscheinlich")


def aufbereiten(v: dict, art: str) -> dict:
    out = {
        "version": v["version"],
        "stand": str(v["stand"]),
        "art": art,
        "link_version": LINK_VERSION,
        "status_stufen": STATUS,
        "herkunft_arten": HERKUNFT,
        "leitung": v.get("leitung", {}),
        "stufen": v["stufen"],
        "vps": [],
        "werte": [],
        "absichten": [],
        "seiten": v["seiten"],
        "seitenwechsel_lokal": v.get("seitenwechsel_lokal", []),
        "tasten": v["tasten"],
        "fehler": v["fehler"],
        "regeln": [],
    }
    for vp in v["vps"]:
        e = dict(vp)
        e["wort"] = int(vp.get("wort", 1))
        e["adr_hex"] = f"{vp['adr']:04X}"
        out["vps"].append(e)
    for w in v["werte"]:
        e = dict(w)
        q = w.get("quelle")
        if q and "abbildung" in q:
            q = dict(q)
            q["abbildung"] = {str(k): val for k, val in q["abbildung"].items()}
            e["quelle"] = q
        e["herkunft"] = herkunft_von(w)
        e["quelle_text"] = quelle_text(w.get("quelle"))
        e["hinweis"] = hinweis_von(w)
        if "kandidaten" in w:
            e["kandidaten_hex"] = [f"{k:04X}" for k in w["kandidaten"]]
        out["werte"].append(e)
    for a in v["absichten"]:
        e = dict(a)
        e.setdefault("intern", False)
        e["weg_vollstaendig"] = absicht_vollstaendig(a)
        out["absichten"].append(e)
    for rid, r in v["regeln"].items():
        e = {"id": rid, **r}
        e.setdefault("nur_lesen", False)
        out["regeln"].append(e)
    if "matter" in v:
        out["matter"] = matter_aufbereiten(v["matter"], {w["id"]: w for w in v["werte"]})
    if "wartung" in v:
        out["wartung"] = [{"art": e["art"], "label": e["label"], "grundlage": e["grundlage"], "regel": e["regel"],
                           "seit": e["seit"], "faellig": e["faellig"], "text": e.get("text")} for e in v["wartung"]]
    return out


def matter_aufbereiten(m: dict, werte: dict) -> dict:
    g = dict(m["geraet"])
    g.setdefault("hersteller", None)
    g["test_ids"] = bool(g.get("test_ids", False))
    g["vendor_id_hex"] = f"0x{g['vendor_id']:04X}"
    g["product_id_hex"] = f"0x{g['product_id']:04X}"
    g["entdeckung_bits"] = sum(MATTER_ENTDECKUNG[x] for x in g["entdeckung"])
    typen = {}
    for name, t in MATTER_TYPEN.items():
        typen[name] = {k: x for k, x in t.items() if k != "wert_typen"}
        typen[name]["geraetetyp_hex"] = f"0x{t['geraetetyp']:04X}"
        typen[name]["cluster_hex"] = f"0x{t['cluster']:04X}"
    eps = []
    for e in m["endpunkte"]:
        x = {"id": e["id"], "name": e["name"], "typ": e["typ"], "wert": e["wert"], "stufe": str(e["stufe"]),
             "geplant": bool(e.get("geplant", False)), "text": e.get("text")}
        if e["typ"] not in ("temperatursensor", "energiesensor"):
            x["gleich"] = e.get("gleich", True) if werte[e["wert"]]["typ"] == "bool" else e["gleich"]
        if e["typ"] == "ein_aus":
            for richtung in ("ein", "aus"):
                x[richtung] = {"absicht": e[richtung]["absicht"], "wert": e[richtung].get("wert")}
        eps.append(x)
    return {"stand": str(m["stand"]), "geraet": g, "typen": typen, "endpunkte": eps}


def demo_mischen(v: dict, d: dict) -> dict:
    m = copy.deepcopy(v)
    werte = {w["id"]: w for w in m["werte"]}
    for wid, aend in (d.get("werte") or {}).items():
        if wid not in werte:
            raise Fehler(f"demo_annahmen.yaml: unbekannter Wert „{wid}“")
        werte[wid].update(aend)
    absichten = {a["art"]: a for a in m["absichten"]}
    for art, aend in (d.get("absichten") or {}).items():
        if art not in absichten:
            raise Fehler(f"demo_annahmen.yaml: unbekannte Absicht „{art}“")
        absichten[art].update(aend)
    return m


# ---------------------------------------------------------------- C
def c_name(s: str) -> str:
    return re.sub(r"[^A-Z0-9]", "_", s.upper())


def c_str(s) -> str:
    if s is None:
        return "NULL"
    return json.dumps(str(s), ensure_ascii=False)


def erzeuge_c(p: dict) -> tuple[str, str]:
    kopf = "/* ERZEUGT von werkzeuge/protokoll_gen.py aus protokoll/protokoll.yaml – nicht von Hand ändern. */\n"
    h = [kopf, "#pragma once", "#include <stdint.h>", "#include <stdbool.h>", ""]
    h += [f"#define RP_VERTRAG_VERSION {p['version']}", f'#define RP_VERTRAG_STAND "{p["stand"]}"',
          f"#define RP_LINK_VERSION {p['link_version']}", ""]
    h.append("typedef enum { " + ", ".join(f"RP_ST_{c_name(s)}" for s in STATUS) + ", RP_ST_ANZAHL } rp_status_t;")
    h.append("typedef enum { " + ", ".join(f"RP_HK_{c_name(s)}" for s in HERKUNFT) + ", RP_HK_KEINE } rp_herkunft_t;")
    h.append("typedef enum { " + ", ".join(f"RP_T_{c_name(s)}" for s in TYPEN) + " } rp_typ_t;")
    h += ["",
          "typedef struct {",
          "    const char *id;          /* Schlüssel in zustand.werte */",
          "    const char *label;",
          "    const char *einheit;     /* NULL = ohne */",
          "    rp_typ_t typ;",
          "    rp_status_t status;      /* Stand beim Übersetzen; zur Laufzeit gilt der Status aus dem Zustand */",
          "    const char *const *enum_werte;",
          "    uint8_t enum_n;",
          "    int16_t min, max;        /* bereich, sonst 0/0 */",
          "} rp_wert_def_t;", ""]
    h.append("typedef enum {")
    for w in p["werte"]:
        h.append(f"    RP_W_{c_name(w['id'])},")
    h += ["    RP_W_ANZAHL", "} rp_wert_t;", ""]
    h += ["typedef struct {",
          "    const char *art;",
          "    const char *label;",
          "    const char *stufe;",
          "    const char *einheit;",
          "    const char *wert_typ;    /* NULL, \"bool\", \"int\", \"enum\", \"datetime\" */",
          "    int16_t min, max, schritt;",
          "    bool nur_lokal;",
          "    bool intern;",
          "} rp_absicht_def_t;", ""]
    h.append("typedef enum {")
    for a in p["absichten"]:
        h.append(f"    RP_A_{c_name(a['art'])},")
    h += ["    RP_A_ANZAHL", "} rp_absicht_t;", ""]
    h += ["extern const char *const rp_status_namen[RP_ST_ANZAHL];",
          "extern const rp_wert_def_t rp_werte[RP_W_ANZAHL];",
          "extern const rp_absicht_def_t rp_absichten[RP_A_ANZAHL];",
          "rp_status_t rp_status_aus_text(const char *s);  /* unbekannt → RP_ST_OFFEN */",
          "rp_herkunft_t rp_herkunft_aus_text(const char *s);",
          "rp_wert_t rp_wert_suchen(const char *id);       /* unbekannt → RP_W_ANZAHL */",
          "rp_absicht_t rp_absicht_suchen(const char *art); /* unbekannt → RP_A_ANZAHL */", ""]
    h.append("/* Regeln: Standardwerte (zur Laufzeit gelten die Werte von N) */")
    for r in p["regeln"]:
        st = r["standard"]
        if st is None:
            h.append(f"#define RP_REGEL_{c_name(r['id'])} NAN  /* nicht gesetzt */")
        elif isinstance(st, (int, float)) and not isinstance(st, bool):
            h.append(f"#define RP_REGEL_{c_name(r['id'])} {st}")
        else:
            h.append(f'#define RP_REGEL_{c_name(r["id"])} "{st}"')
    h += ["", "/* Fehler der Maschine (Fehlerseiten der Original-Oberfläche) */",
          "typedef struct {",
          "    uint16_t nummer;",
          "    const char *titel;       /* kurz, Endbenutzer-Sprache */",
          "    const char *text;        /* was passiert ist */",
          "    const char *tun;         /* was zu tun ist; NULL = ohne */",
          "    uint8_t seite;           /* DGUS-Seite der Fehlermeldung */",
          "    rp_status_t status;",
          "} rp_fehler_def_t;",
          f"#define RP_FEHLER_ANZAHL {len(p['fehler'])}",
          "extern const rp_fehler_def_t rp_fehler[];",
          "const rp_fehler_def_t *rp_fehler_suchen(int nummer); /* unbekannt → NULL */"]
    h += ["", "/* Rohvariablen (DGUS-VP-Adressen) */"]
    for vp in p["vps"]:
        h.append(f"#define RP_VP_{c_name(vp['name'])} 0x{vp['adr']:04X}  /* {vp['status']} */")
    h += ["", "/* Tastencodes der Original-Oberfläche */"]
    for t in p["tasten"]:
        h.append(f"#define RP_TASTE_{t['code']} {t['code']}  /* {t['wirkung']} ({t['status']}) */")
    h.append("")

    c = [kopf, '#include "protokoll.h"', "#include <string.h>", ""]
    c.append("const char *const rp_status_namen[RP_ST_ANZAHL] = {" + ", ".join(c_str(s) for s in STATUS) + "};")
    for w in p["werte"]:
        if w["typ"] == "enum":
            c.append(f"static const char *const ew_{c_name(w['id']).lower()}[] = {{" + ", ".join(c_str(x) for x in w["werte"]) + "};")
    c += ["", "const rp_wert_def_t rp_werte[RP_W_ANZAHL] = {"]
    for w in p["werte"]:
        ew = f"ew_{c_name(w['id']).lower()}" if w["typ"] == "enum" else "NULL"
        n = len(w["werte"]) if w["typ"] == "enum" else 0
        lo, hi = (w.get("bereich") or [0, 0])
        c.append(f"    [RP_W_{c_name(w['id'])}] = {{{c_str(w['id'])}, {c_str(w['label'])}, {c_str(w.get('einheit'))}, "
                 f"RP_T_{c_name(w['typ'])}, RP_ST_{c_name(w['status'])}, {ew}, {n}, {lo}, {hi}}},")
    c += ["};", "", "const rp_absicht_def_t rp_absichten[RP_A_ANZAHL] = {"]
    for a in p["absichten"]:
        lo, hi = (a.get("bereich") or [0, 0])
        nur_lokal = "true" if a["quellen"] == ["lokal"] else "false"
        c.append(f"    [RP_A_{c_name(a['art'])}] = {{{c_str(a['art'])}, {c_str(a['label'])}, {c_str(a['stufe'])}, "
                 f"{c_str(a.get('einheit'))}, {c_str(a['wert'])}, {lo}, {hi}, {a.get('schritt', 0)}, {nur_lokal}, "
                 f"{'true' if a.get('intern') else 'false'}}},")
    c += ["};", "", "const rp_fehler_def_t rp_fehler[] = {"]
    for f in p["fehler"]:
        c.append(f"    {{{f['nummer']}, {c_str(f.get('titel'))}, {c_str(f.get('text'))}, {c_str(f.get('tun'))}, {f.get('seite', 0)}, "
                 f"RP_ST_{c_name(f.get('status', 'offen'))}}},")
    if not p["fehler"]:
        c.append("    {0, NULL, NULL, NULL, 0, RP_ST_OFFEN},  /* Platzhalter, RP_FEHLER_ANZAHL = 0 */")
    c += ["};", "",
          "const rp_fehler_def_t *rp_fehler_suchen(int nummer) {",
          "    for (int i = 0; i < RP_FEHLER_ANZAHL; i++) if (rp_fehler[i].nummer == nummer) return &rp_fehler[i];",
          "    return NULL;",
          "}", ""]
    c += ["rp_status_t rp_status_aus_text(const char *s) {",
          "    if (!s) return RP_ST_OFFEN;",
          "    for (int i = 0; i < RP_ST_ANZAHL; i++) if (strcmp(s, rp_status_namen[i]) == 0) return (rp_status_t)i;",
          "    return RP_ST_OFFEN;",
          "}", "",
          "rp_herkunft_t rp_herkunft_aus_text(const char *s) {",
          "    if (!s) return RP_HK_KEINE;"]
    for x in HERKUNFT:
        c.append(f'    if (strcmp(s, "{x}") == 0) return RP_HK_{c_name(x)};')
    c += ["    return RP_HK_KEINE;", "}", "",
          "rp_wert_t rp_wert_suchen(const char *id) {",
          "    if (!id) return RP_W_ANZAHL;",
          "    for (int i = 0; i < RP_W_ANZAHL; i++) if (strcmp(id, rp_werte[i].id) == 0) return (rp_wert_t)i;",
          "    return RP_W_ANZAHL;",
          "}", "",
          "rp_absicht_t rp_absicht_suchen(const char *art) {",
          "    if (!art) return RP_A_ANZAHL;",
          "    for (int i = 0; i < RP_A_ANZAHL; i++) if (strcmp(art, rp_absichten[i].art) == 0) return (rp_absicht_t)i;",
          "    return RP_A_ANZAHL;",
          "}", ""]
    return "\n".join(h), "\n".join(c)


# ---------------------------------------------------------------- Hauptteil
def _option(name: str, standard: Path) -> Path:
    if name in sys.argv:
        i = sys.argv.index(name)
        if i + 1 < len(sys.argv):
            return Path(sys.argv[i + 1]).resolve()
    return standard


def main() -> int:
    global ZIEL
    nur_pruefen = "--pruefen" in sys.argv
    quelle = _option("--quelle", QUELLE)
    ZIEL = _option("--ziel", ZIEL)
    v = lade(quelle)
    fehler = pruefe(v)
    if fehler:
        print(f"{quelle.name} hat {len(fehler)} Fehler:", file=sys.stderr)
        for x in fehler:
            print("  - " + x, file=sys.stderr)
        return 1
    d = lade(DEMO) if DEMO.exists() else {}
    try:
        vd = demo_mischen(v, d)
    except Fehler as e:
        print(e, file=sys.stderr)
        return 1
    fehler_demo = pruefe(vd)
    if fehler_demo:
        print("Demo-Vertrag (protokoll.yaml + demo_annahmen.yaml) hat Fehler:", file=sys.stderr)
        for x in fehler_demo:
            print("  - " + x, file=sys.stderr)
        return 1
    echt = aufbereiten(v, "echt")
    demo = aufbereiten(vd, "demo")
    zaehl = {s: sum(1 for w in echt["werte"] if w["status"] == s) for s in STATUS}
    print(f"protokoll.yaml ok: {len(echt['vps'])} VPs, {len(echt['werte'])} Werte "
          f"({', '.join(f'{k} {n}' for k, n in zaehl.items())}), {len(echt['absichten'])} Absichten"
          + (f", {len(echt['matter']['endpunkte'])} Matter-Endpunkte" if "matter" in echt else "")
          + (f", {len(echt['wartung'])} Wartungen" if "wartung" in echt else ""))
    if nur_pruefen:
        return 0
    ZIEL.mkdir(parents=True, exist_ok=True)
    (ZIEL / "protokoll.json").write_text(json.dumps(echt, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    (ZIEL / "protokoll_demo.json").write_text(json.dumps(demo, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    h, c = erzeuge_c(echt)
    (ZIEL / "protokoll.h").write_text(h, encoding="utf-8")
    (ZIEL / "protokoll.c").write_text(c, encoding="utf-8")
    print(f"geschrieben nach {ZIEL}/: protokoll.json, protokoll_demo.json, protokoll.h, protokoll.c")
    return 0


if __name__ == "__main__":
    sys.exit(main())
