#!/usr/bin/env python3
"""Schreibt die Tabelle aller Einstellungen aus rr_einst.h ins Handbuch.

Die Tabelle steht in docs/handbuch.md zwischen <!-- EINST_ANFANG --> und <!-- EINST_ENDE -->.
Aufruf ohne Argument schreibt, mit --pruefen meldet es nur, ob das Handbuch aktuell ist (Exit 1, wenn nicht).
"""
import pathlib
import re
import sys

WURZEL = pathlib.Path(__file__).resolve().parents[3]
QUELLE = WURZEL / "firmware/gemeinsam/rr_einst.h"
ZIEL = WURZEL / "docs/handbuch.md"
ANFANG, ENDE = "<!-- EINST_ANFANG -->", "<!-- EINST_ENDE -->"

ZEILE = re.compile(r'X\((RR_E_\w+),\s*"([^"]+)",\s*(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*"([^"]*)",\s*([01])\)')
DEFINE = re.compile(r"^#define (RR_[A-Z0-9_]+) (\(?[A-Z0-9_ ()*/+-]+\)?)\s*(?://.*)?$", re.M)


def einst_text() -> str:
    """rr_einst.h mit eingesetzten Zahlen-Defines (z. B. RR_STROM_GRENZE_MA aus RR_F3_NENN_MA), damit ZEILE nur Zahlen sieht.
    Erlaubt sind ganze Zahlen, + - * / (ganzzahlig wie in C, nur positive Werte) und Klammern."""
    text = QUELLE.read_text(encoding="utf-8")
    werte: dict[str, int] = {}
    for name, ausdruck in DEFINE.findall(text):
        for n, w in werte.items():
            ausdruck = re.sub(rf"\b{n}\b", str(w), ausdruck)
        if re.fullmatch(r"[0-9 ()*/+-]+", ausdruck):
            werte[name] = int(eval(ausdruck.replace("/", "//"), {"__builtins__": {}}))   # nur Ziffern und Operatoren
    zeilen = text.splitlines()
    for i, z in enumerate(zeilen):
        if z.startswith("#define"):
            continue
        for n, w in werte.items():
            z = re.sub(rf"\b{n}\b", str(w), z)
        zeilen[i] = z
    return "\n".join(zeilen) + "\n"
GRUPPE = re.compile(r"/\*\s*(.+?)\s*\*/")


def zahl(w: int, teiler: int) -> str:
    if teiler == 1:
        return f"{w:,}".replace(",", ".")
    s = f"{w / teiler:.2f}".rstrip("0").rstrip(".")
    return s.replace(".", ",")


def lesbar(w: int, einheit: str) -> str:
    """Wert in Anzeigeeinheit: 0,01 °C -> °C, 0,01 K -> °C, 0,01 % -> %, sonst wie gespeichert."""
    for roh, anzeige in (("0,01 °C", "°C"), ("0,01 K", "°C"), ("0,01 % Hub", "% Hub")):
        if einheit.startswith(roh):
            return f"{zahl(w, 100)} {anzeige}"
    if einheit == "bool" or einheit.startswith("bool "):
        return "an" if w else "aus"
    return zahl(w, 1)


def einheit_text(einheit: str) -> str:
    """Spalte „Einheit“ fürs Handbuch: Temperaturunterschiede in °C statt K, der B-Wert ohne Einheit.
    rr_einst.h und die API bleiben, wie sie sind."""
    if einheit == "K":
        return ""
    einheit = einheit.replace("mK/s", "0,001 °C/s").split(", Werk:")[0]   # Herkunft des Werkswerts gehört nicht in die Spalte
    return re.sub(r"(?<![A-Za-z])K(?![A-Za-z0-9])", "°C", einheit)


def tabelle() -> str:
    text = einst_text()
    zeilen = ["| Name | Bereich | Werk | Einheit | Ändern |", "|---|---|---|---|---|"]
    n = 0
    for z in text.splitlines():
        g = GRUPPE.search(z)
        if g and "X(" not in z:
            zeilen.append(f"| **{g.group(1)}** | | | | |")
            continue
        m = ZEILE.search(z)
        if not m:
            continue
        _, name, lo, hi, werk, einheit, sicher = m.groups()
        lo, hi, werk = int(lo), int(hi), int(werk)
        bereich = f"{lesbar(lo, einheit)} … {lesbar(hi, einheit)}" if lo != hi else lesbar(lo, einheit)
        aendern = "nur im Standby" if sicher == "1" else "jederzeit"
        spalte = einheit_text(einheit) or "–"
        zeilen.append(f"| `{name}` | {bereich} | {lesbar(werk, einheit)} | {spalte} | {aendern} |")
        n += 1
    return f"{n} Einstellungen, erzeugt aus `firmware/gemeinsam/rr_einst.h` mit `firmware/gemeinsam/werkzeuge/einst_tabelle.py`.\n\n" + "\n".join(zeilen)


def main() -> int:
    alt = ZIEL.read_text(encoding="utf-8")
    a, e = alt.index(ANFANG) + len(ANFANG), alt.index(ENDE)
    neu = alt[:a] + "\n" + tabelle() + "\n" + alt[e:]
    if "--pruefen" in sys.argv:
        if neu != alt:
            print("handbuch.md: Einstellungstabelle veraltet, einst_tabelle.py ausführen")
            return 1
        print("handbuch.md: Einstellungstabelle aktuell")
        return 0
    ZIEL.write_text(neu, encoding="utf-8")
    print("handbuch.md: Einstellungstabelle geschrieben")
    return 0


if __name__ == "__main__":
    sys.exit(main())
