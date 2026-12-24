# -*- coding: utf-8 -*-
"""Prueft alle LCSC-Nummern der BOM (und des Kabels) online: Hersteller-Teilenummer, Gehaeuse,
Lager, JLC-Bibliothek (Basic / Extended / Preferred Extended) und Staffelpreise.

Quellen: JLCPCB-Teilesuche (jlcpcb.com/api/.../selectSmtComponentList) und LCSC-Produktdaten
(wmsc.lcsc.com/ftps/wm/product/detail). Ausgabe: fertigung/lcsc_pruefung.csv (mit Datum).
Aufruf: python3 lcsc_pruefen.py
"""
import csv
import datetime
import json
import os
import sys
import time
import urllib.request

HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HIER)
import entwurf as E  # noqa: E402

ZIEL = os.path.join(E.FERT_DIR, "lcsc_pruefung.csv")
JLC = "https://jlcpcb.com/api/overseas-pcb-order/v1/shoppingCart/smtGood/selectSmtComponentList"
KABEL = []          # Traegerplatine: keine Kabelteile (Adern werden direkt an J1/J2 geloetet)


def jlc(c):
    body = json.dumps({"keyword": c, "currentPage": 1, "pageSize": 5}).encode()
    req = urllib.request.Request(JLC, data=body, headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=40) as r:
        d = json.load(r)
    for it in (d.get("data") or {}).get("componentPageInfo", {}).get("list") or []:
        if it["componentCode"] == c:
            return it
    return None


def lcsc(c):
    url = "https://wmsc.lcsc.com/ftps/wm/product/detail?productCode=" + c
    with urllib.request.urlopen(urllib.request.Request(url), timeout=40) as r:
        return json.load(r).get("result") or {}


PLATINEN = 5


def lager_reicht(j, bedarf):
    """JLC-Lager gegen den Bedarf; Zuschlag fuer den Bestueckungsausschuss (JLC legt bei Kleinteilen Teile drauf)."""
    if not j:
        return "?"
    return "ja" if int(j.get("stockCount") or 0) >= bedarf + max(20, bedarf) else "NEIN"


def preis(it, menge):
    p = None
    for s in it.get("componentPrices") or []:
        if s["startNumber"] <= menge and (s["endNumber"] == -1 or menge <= s["endNumber"]):
            p = s["productPrice"]
    return p if p is not None else (it.get("componentPrices") or [{}])[-1].get("productPrice")


def main():
    eintraege = {}
    for t in E.TEILE:
        if not t.lcsc:
            continue
        e = eintraege.setdefault(t.lcsc, {"mpn": t.mpn, "refs": [], "dnp": []})
        (e["dnp"] if t.dnp else e["refs"]).append(t.ref)
    for c, mpn in KABEL:  # noqa: B007
        eintraege.setdefault(c, {"mpn": mpn, "refs": ["Kabel"], "dnp": []})
    heute = datetime.date.today().isoformat()
    zeilen = []
    lcsc_fehler = []
    for c in sorted(eintraege, key=lambda x: int(x[1:])):
        e = eintraege[c]
        try:
            j = jlc(c) or {}
        except Exception as ex:   # Netzfehler protokollieren
            j = {}
            print("Fehler JLC", c, ex)
        try:
            l = lcsc(c)
        except Exception as ex:   # LCSC-Shop weist Skripte zeitweise ab (403); JLC-Lager reicht fuer die Bestueckung
            l = {}
            if not lcsc_fehler:
                print("LCSC-Produktdaten nicht abrufbar (%s) -> nur JLC-Daten" % ex)
            lcsc_fehler.append(c)
        typ = {"base": "Basic", "expand": "Extended"}.get(j.get("componentLibraryType"), "?")
        if j.get("preferredComponentFlag"):
            typ = "Preferred Extended"
        modell = l.get("productModel") or j.get("componentModelEn") or ""
        passt = "ja" if e["mpn"].replace("-", "").upper() in modell.replace("-", "").upper() else "PRUEFEN"
        zeilen.append({
            "LCSC": c, "Hersteller-Teilenummer (LCSC)": modell, "Erwartet (entwurf.py)": e["mpn"], "passt": passt,
            "Hersteller": l.get("brandNameEn") or j.get("componentBrandEn") or "",
            "Gehaeuse": l.get("encapStandard") or j.get("componentSpecificationEn") or "",
            "JLC-Bibliothek": typ, "Lager JLC": j.get("stockCount", ""), "Lager LCSC": l.get("stockNumber", ""),
            "Preis 10 USD": preis(j, 10) if j else "", "Preis 100 USD": preis(j, 100) if j else "",
            "Preis 1000 USD": preis(j, 1000) if j else "",
            "Staffeln JLC (ab:USD)": " ".join("%d:%s" % (s["startNumber"], s["productPrice"])
                                              for s in (j.get("componentPrices") or [])) if j else "",
            "Bestueckt": " ".join(e["refs"]), "Nicht bestueckt (DNP)": " ".join(e["dnp"]),
            "Bedarf %d Platinen" % PLATINEN: len(e["refs"]) * PLATINEN,
            "Lager reicht": lager_reicht(j, len(e["refs"]) * PLATINEN), "Geprueft am": heute,
        })
        time.sleep(0.4)
    with open(ZIEL, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(zeilen[0].keys()))
        w.writeheader()
        w.writerows(zeilen)
    for z in zeilen:
        print("%-10s %-24s %-8s %-19s JLC %-8s reicht %-5s %s" % (z["LCSC"], z["Hersteller-Teilenummer (LCSC)"][:24],
              z["passt"], z["JLC-Bibliothek"], z["Lager JLC"], z["Lager reicht"], z["Bestueckt"]))
    print("geschrieben:", ZIEL)


if __name__ == "__main__":
    main()
