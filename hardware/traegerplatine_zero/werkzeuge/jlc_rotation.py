# -*- coding: utf-8 -*-
"""Drehungs- und Versatzkorrektur fuer die JLC-Bestueckung (CPL), je LCSC-Teil belegt.

JLC platziert jedes Teil mit seinem Footprint aus der JLC/EasyEDA-Bibliothek. Der KiCad-Footprint
kann anders gedreht sein oder einen anderen Ursprung haben. Dieses Skript holt den JLC-Footprint
zur LCSC-Nummer (Quelle: JLCEDA/EasyEDA-Bibliothek, https://lceda.cn/ und https://easyeda.com,
API lceda.cn/api/products/<LCSC>/components), ordnet die Pads ueber die Padnummern zu und bestimmt
Drehung theta (0/90/180/270) und Versatz t so, dass  p_JLC = R(theta) * p_KiCad + t  (Y nach oben).

Daraus fuer die CPL:  Rot_JLC = Rot_KiCad - theta,   Mitte_JLC = Mitte_KiCad - R(Rot_JLC) * t.

Ausgabe: fertigung/jlc_rotation_korrektur.csv (mit Restfehler je Teil).
Aufruf:  python3 jlc_rotation.py
"""
import csv
import json
import math
import os
import re
import sys
import time
import urllib.error
import urllib.request

HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HIER)
import entwurf as E  # noqa: E402

KIFP = os.environ.get("KICAD_FOOTPRINT_DIR",
                      "/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints")
PROJ_FP = os.path.join(HIER, "..", "kicad", E.LIB + ".pretty")
CACHE = os.path.join(HIER, "..", "fertigung", "jlc_footprints_cache")
ZIEL = os.path.join(HIER, "..", "fertigung", "jlc_rotation_korrektur.csv")
MIL10 = 0.254  # EasyEDA-Einheit = 10 mil


GESPERRT = []   # lceda.cn hat diesen Lauf abgewiesen (HTTP 4xx): keine weiteren Anfragen in diesem Lauf


def lceda(lcsc):
    os.makedirs(CACHE, exist_ok=True)
    p = os.path.join(CACHE, lcsc + ".json")
    if not os.path.exists(p):
        if GESPERRT:
            raise RuntimeError("lceda.cn weist Anfragen ab (%s), nur Zwischenspeicher" % GESPERRT[0])
        url = "https://lceda.cn/api/products/%s/components?version=6.4.19.5" % lcsc
        req = urllib.request.Request(url)      # Standardkennung von Python-urllib, keine Browser-Kennung
        for versuch in range(5):          # lceda.cn antwortet zeitweise langsam
            try:
                with urllib.request.urlopen(req, timeout=60) as r:
                    daten = json.load(r)
                break
            except urllib.error.HTTPError as ex:
                if 400 <= ex.code < 500:   # Abweisung: nicht wiederholen, nicht weiter anfragen
                    GESPERRT.append("HTTP %d" % ex.code)
                    raise
                if versuch == 4:
                    raise
                time.sleep(3)
            except Exception:
                if versuch == 4:
                    raise
                time.sleep(3)
        # nur die Pad-Geometrie speichern (keine Bibliotheksinhalte weitergeben)
        pk = daten["result"]["packageDetail"]
        ds = pk["dataStr"]
        sympins = {}
        for sh in daten["result"]["dataStr"]["shape"]:
            if sh.startswith("P~"):
                teile = sh.split("^^")
                nr = teile[0].split("~")[3]
                name = teile[3].split("~")[4] if len(teile) > 3 and len(teile[3].split("~")) > 4 else ""
                sympins[nr] = name
        kurz = {"titel": pk["title"], "x": ds["head"]["x"], "y": ds["head"]["y"], "sympins": sympins,
                "pads": [s for s in ds["shape"] if s.startswith("PAD~")]}
        json.dump(kurz, open(p, "w"))
        time.sleep(2.0)          # Abstand zwischen Abrufen: lceda.cn sperrt bei dichter Folge zeitweise (HTTP 418)
    return json.load(open(p))


def jlc_pads(lcsc):
    d = lceda(lcsc)
    ox, oy = float(d["x"]), float(d["y"])
    pads = []
    for s in d["pads"]:
        f = s.split("~")
        pads.append(dict(num=f[8], x=(float(f[2]) - ox) * MIL10, y=(float(f[3]) - oy) * MIL10,
                         loch=float(f[9] or 0) > 0))
    return d["titel"], pads


def kicad_pads(fpid):
    lib, name = fpid.split(":")
    pfad = os.path.join(PROJ_FP if lib == E.LIB else os.path.join(KIFP, lib + ".pretty"), name + ".kicad_mod")
    t = open(pfad, encoding="utf-8").read()
    pads = []
    for m in re.finditer(r'\(pad "([^"]*)" (\w+) (\w+)\s*\(at ([-\d.]+) ([-\d.]+)(?: [-\d.]+)?\)', t):
        pads.append(dict(num=m.group(1), x=float(m.group(4)), y=float(m.group(5)), loch=m.group(2) == "thru_hole"))
    return pads


def mittel(pads, filt=None):
    g = {}
    for p in pads:
        if not p["num"] or (filt and not filt(p)):
            continue
        g.setdefault(p["num"], []).append((p["x"], -p["y"]))   # Y nach oben
    return {k: (sum(a for a, b in v) / len(v), sum(b for a, b in v) / len(v)) for k, v in g.items()}


def rot(x, y, deg):
    a = math.radians(deg)
    return (x * math.cos(a) - y * math.sin(a), x * math.sin(a) + y * math.cos(a))


# Projekt-Footprints mit bewusst geaendertem Landmuster: fuer den Abgleich die KiCad-Vorlage nehmen (hier keine;
# das Modul-Footprint hat dieselben Randpads 1-40 wie RF_Module:ESP32-S3-WROOM-1).
REFERENZ = {}

# Pads, die nicht in den Abgleich eingehen: Massepad 41 des Moduls (KiCad-Vorlage, eigenes Footprint und JLC
# zerlegen es verschieden; die Lage des Moduls bestimmen die 40 Randpads)
AUSSCHLUSS = {E.LIB + ":ESP32-S3-WROOM-1_JLC": {"41"}}

# Footprints mit doppelten Padnummern: JLC-Pads ueber die Pinnamen im JLC-Symbol zusammenfassen (hier keine)
GRUPPEN = {}

GEPOLT = ("Device:D", "Device:LED", "Device:D_Schottky")   # KiCad: Pin 1 = Kathode


def korrektur(fpid, lcsc, symbol=""):
    titel, ep = jlc_pads(lcsc)
    kp = kicad_pads(REFERENZ.get(fpid, fpid))
    km, em = mittel(kp), mittel(ep)
    hinweise = []
    if fpid in GRUPPEN:
        sp = lceda(lcsc).get("sympins", {})
        zu = GRUPPEN[fpid]
        neu = {}
        for p in ep:
            name = sp.get(p["num"], "")
            if name in zu:
                neu.setdefault(zu[name], []).append((p["x"], -p["y"]))
        em = {k: (sum(a for a, b in v) / len(v), sum(b for a, b in v) / len(v)) for k, v in neu.items()}
        hinweise.append("JLC-Pads ueber Pinnamen %s gruppiert" % "/".join(sorted(zu)))
    if symbol in GEPOLT:
        # Polung nicht ueber die Padnummer, sondern ueber den Pinnamen im JLC-Symbol zuordnen
        sp = lceda(lcsc).get("sympins", {})
        kath = [n for n, name in sp.items() if name.upper() in ("K", "C", "CATHODE", "-")]
        anod = [n for n, name in sp.items() if name.upper() in ("A", "ANODE", "+")]
        if len(kath) == 1 and len(anod) == 1:
            if kath[0] != "1":
                em = {"1": em[kath[0]], "2": em[anod[0]]}
                hinweise.append("JLC-Pad %s = Kathode (Pinname im JLC-Symbol) -> Polung ueber Pinnamen zugeordnet" % kath[0])
            else:
                hinweise.append("Polung geprueft: JLC-Pad 1 = Kathode")
        else:
            hinweise.append("POLUNG UNGEPRUEFT (Pinnamen %s)" % sp)
    gem = sorted((set(km) & set(em)) - AUSSCHLUSS.get(fpid, set()))
    best = None
    for th in (0, 90, 180, 270):
        d = []
        for n in gem:
            rx, ry = rot(km[n][0], km[n][1], th)
            d.append((em[n][0] - rx, em[n][1] - ry))
        tx = sum(a for a, b in d) / len(d)
        ty = sum(b for a, b in d) / len(d)
        rest = math.sqrt(sum((a - tx) ** 2 + (b - ty) ** 2 for a, b in d) / len(d))
        if best is None or rest < best[1]:
            best = [th, rest, tx, ty]
    # Versatz aus der Mitte des Padrahmens statt aus dem Mittelwert: bei 3 + 2 Pins (SOT-23-5, SC-70-5) und
    # verschiedenem Reihenabstand von KiCad- und JLC-Landemuster verschiebt der Mittelwert die Mitte scheinbar
    th = best[0]
    kr = [rot(km[n][0], km[n][1], th) for n in gem]
    er = [em[n] for n in gem]
    best[2] = (min(a for a, b in er) + max(a for a, b in er)) / 2 - (min(a for a, b in kr) + max(a for a, b in kr)) / 2
    best[3] = (min(b for a, b in er) + max(b for a, b in er)) / 2 - (min(b for a, b in kr) + max(b for a, b in kr)) / 2
    best[1] = math.sqrt(sum((e[0] - k[0] - best[2]) ** 2 + (e[1] - k[1] - best[3]) ** 2 for e, k in zip(er, kr)) / len(gem))
    hinweis = ""
    kl = [(p["x"], -p["y"]) for p in kp if p["loch"] and p["num"] == "SH"]
    el = [(p["x"], -p["y"]) for p in ep if p["loch"]]
    if "USB_C" in fpid and kl and el:
        # Versatz aus den Gehaeuse-Haltestiften (THT), da die SMD-Pads unterschiedlich lang sind
        # (nur bei Buchsen mit durchgesteckten Haltestiften; die USB4110 ist ganz SMD -> Abgleich ueber alle Pads)
        kx, ky = sum(a for a, b in kl) / len(kl), sum(b for a, b in kl) / len(kl)
        ex, ey = sum(a for a, b in el) / len(el), sum(b for a, b in el) / len(el)
        rx, ry = rot(kx, ky, best[0])
        best[2], best[3] = ex - rx, ey - ry
        hinweis = "Versatz aus den 4 Haltestiften bestimmt (SMD-Padlaengen verschieden)"
    if fpid in REFERENZ:
        hinweise.append("Abgleich ueber die KiCad-Vorlage %s (Handloet-Pads nur verlaengert)" % REFERENZ[fpid])
    hinweis = "; ".join([h for h in [hinweis] + hinweise if h])
    return dict(titel=titel, theta=best[0], rest=best[1], tx=best[2], ty=best[3], paare=len(gem), hinweis=hinweis)


def tabelle():
    zeilen = []
    gesehen = set()
    for t in E.TEILE:
        if t.dnp or not t.lcsc or t.ref.startswith("TP"):
            continue
        key = (t.lcsc, t.footprint)
        if key in gesehen:
            continue
        gesehen.add(key)
        try:
            k = korrektur(t.footprint, t.lcsc, t.symbol)
        except Exception as ex:          # Abruf gescheitert: Zeile fehlt -> fertigung.py meldet das Teil als FEHLER
            fehlt = "2-polig, symmetrisch" if t.footprint.split(":")[1].startswith(("R_", "C_")) else "FEHLT"
            print("%-10s %-45s kein JLC-Footprint (%s): %s" % (t.lcsc, t.footprint[:45], fehlt, ex))
            continue
        zeilen.append(dict(LCSC=t.lcsc, MPN=t.mpn, Footprint=t.footprint, JLC_Footprint=k["titel"],
                           Drehung_theta=k["theta"], Versatz_x_mm="%.3f" % k["tx"], Versatz_y_mm="%.3f" % k["ty"],
                           Pads_verglichen=k["paare"], Restfehler_mm="%.3f" % k["rest"], Hinweis=k["hinweis"]))
    with open(ZIEL, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(zeilen[0].keys()))
        w.writeheader()
        w.writerows(zeilen)
    return zeilen


def laden():
    out = {}
    with open(ZIEL, encoding="utf-8") as f:
        for z in csv.DictReader(f):
            out[(z["LCSC"], z["Footprint"])] = (int(z["Drehung_theta"]), float(z["Versatz_x_mm"]), float(z["Versatz_y_mm"]))
    return out


if __name__ == "__main__":
    for z in tabelle():
        print("%-10s %-45s theta=%3d t=(%s,%s) rest=%s n=%s %s" % (z["LCSC"], z["Footprint"][:45], z["Drehung_theta"],
              z["Versatz_x_mm"], z["Versatz_y_mm"], z["Restfehler_mm"], z["Pads_verglichen"], z["Hinweis"]))
