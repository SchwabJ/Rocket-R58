# -*- coding: utf-8 -*-
"""Liest fuer jede LCSC-Nummer den JLC-Eintrag "PCBA Type" (Economic+Standard / Standard Only)
und "Assembly Type" von der oeffentlichen JLC-Teileseite (jlcpcb.com/partdetail/...).
Ausgabe: Tabelle auf stdout und fertigung/jlc_pcba_typ.csv.  Aufruf: python3 jlc_pcba_typ.py [C...]
"""
import csv
import datetime
import json
import os
import re
import sys
import time
import urllib.request

HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HIER)
import entwurf as E  # noqa: E402

API = "https://jlcpcb.com/api/overseas-pcb-order/v1/shoppingCart/smtGood/selectSmtComponentList"
ZIEL = os.path.join(E.FERT_DIR, "jlc_pcba_typ.csv")   # Variante ueber DD_VARIANTE


def suffix(c):
    body = json.dumps({"keyword": c, "currentPage": 1, "pageSize": 3}).encode()
    req = urllib.request.Request(API, data=body, headers={"Content-Type": "application/json"})
    for it in json.load(urllib.request.urlopen(req, timeout=40))["data"]["componentPageInfo"]["list"]:
        if it["componentCode"] == c:
            return it["urlSuffix"], it.get("componentModelEn", "")
    return None, ""


def feld(html, name):
    text = re.sub(r"<[^>]+>", "\n", html)
    zeilen = [z.strip() for z in text.splitlines() if z.strip()]
    for i, z in enumerate(zeilen):
        if z == name and i + 1 < len(zeilen):
            return zeilen[i + 1]
    return "?"


def pruefe(c):
    suf, modell = suffix(c)
    if not suf:
        return modell, "?", "?"
    url = "https://jlcpcb.com/partdetail/" + suf
    html = urllib.request.urlopen(urllib.request.Request(url), timeout=40).read().decode("utf-8", "ignore")
    return modell, feld(html, "PCBA Type"), feld(html, "Assembly Type")


if __name__ == "__main__":
    nummern = sys.argv[1:] or sorted({t.lcsc for t in E.TEILE if t.lcsc}, key=lambda x: int(x[1:]))
    zeilen = []
    for c in nummern:
        modell, typ, art = pruefe(c)
        refs = " ".join(t.ref for t in E.TEILE if t.lcsc == c)
        print("%-10s %-24s %-24s %-14s %s" % (c, modell[:24], typ, art, refs))
        zeilen.append({"LCSC": c, "Teil": modell, "PCBA Type (JLC)": typ, "Assembly Type": art, "Referenzen": refs,
                       "Geprueft am": datetime.date.today().isoformat()})
        time.sleep(0.5)
    if not sys.argv[1:]:
        with open(ZIEL, "w", newline="", encoding="utf-8") as f:
            w = csv.DictWriter(f, fieldnames=list(zeilen[0].keys()))
            w.writeheader()
            w.writerows(zeilen)
