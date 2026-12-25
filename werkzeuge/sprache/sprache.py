#!/usr/bin/env python3
"""Übersetzungen der Weboberfläche (Deutsch ist der Schlüssel). Nur Standardbibliothek.

  python3 werkzeuge/sprache/sprache.py sammeln   Texte des Kerns neu lesen (texte/kern.json), Zahlen nennen
  python3 werkzeuge/sprache/sprache.py offen     fehlende Texte je Sprache nach texte/offen_<sprache>.json
  python3 werkzeuge/sprache/sprache.py bauen     texte/<sprache>.json → firmware/n/web/daten/sprache/<sprache>.json
  python3 werkzeuge/sprache/sprache.py pruefen   fehlend, verwaist, deutsche Texte ohne t(), Platzhalter, Bau aktuell

Quellen: t("…"), tr("…") und tn(n, "…", "…") in firmware/n/web, die Sätze des ESP (C-Quellen und protokoll.json) und
texte/vorbereitet.json (Texte aus Dateien, die noch nicht auf t() umgestellt sind). Ausgeliefert werden statt der deutschen
Schlüssel kurze Prüfwerte (wie kurz() in web/sprache.js) in einer gemeinsamen schluessel.json; nur Muster mit Namen (_m)
behalten den deutschen Text."""
from __future__ import annotations

import gzip
import json
import pathlib
import re
import sys

sys.dont_write_bytecode = True
HIER = pathlib.Path(__file__).resolve().parent
WURZEL = HIER.parents[1]
sys.path.insert(0, str(HIER))
import finden   # noqa: E402
import jslesen as J   # noqa: E402

WEB = WURZEL / "firmware/n/web"
TEXTE = HIER / "texte"
ZIEL = WEB / "daten/sprache"
SPRACHEN = ("en", "it", "fr", "sv")
RUF = ("t", "tr", "tx")
NICHT_UEBERSETZEN = ("sprache.js",)


def lies(p: pathlib.Path, sonst):
    return json.loads(p.read_text(encoding="utf-8")) if p.exists() else sonst


def schreib(p: pathlib.Path, daten):
    p.write_text(json.dumps(daten, ensure_ascii=False, indent=1, sort_keys=isinstance(daten, dict)) + "\n", encoding="utf-8")


def js_dateien():
    return [p for p in sorted(WEB.glob("*.js")) + sorted(WEB.glob("seiten/*.js")) if p.name not in NICHT_UEBERSETZEN]


def aufrufe(src: str):
    """Schlüssel aller t()/tn()-Aufrufe und die Stellen ihrer Zeichenketten."""
    toks, _ = J.zerlegen(src)
    schluessel, stellen = [], set()
    for liste, k, t in J.alle(toks):
        if t.art != "name" or k + 2 >= len(liste) or liste[k + 1].wert != "(" or (k and liste[k - 1].wert in (".", "function")):
            continue
        if t.wert in RUF and liste[k + 2].art == "text":
            schluessel.append(J.entschluesselt(liste[k + 2].wert)); stellen.add(liste[k + 2].von)
        elif t.wert == "tn":
            tiefe = 0
            for x in liste[k + 2:]:
                if x.art == "zeichen" and x.wert in "([{":
                    tiefe += 1
                elif x.art == "zeichen" and x.wert in ")]}":
                    if not tiefe:
                        break
                    tiefe -= 1
                elif x.art == "text" and not tiefe:
                    schluessel.append(J.entschluesselt(x.wert)); stellen.add(x.von)
    return schluessel, stellen


def app_texte():
    aus = {}
    for p in js_dateien():
        for s in aufrufe(p.read_text(encoding="utf-8"))[0]:
            aus.setdefault(s, p.name)
    return aus


# ------------------------------------------------------------------ Sätze des ESP
LIT = r'"(?:[^"\\\n]|\\.)*"'
ZAHL = re.compile(r"(?<![A-Za-z0-9_])[-−]?\d+(?:[.,]\d+)?")   # wie ZAHL in web/sprache.js
FORMAT = re.compile(r"%[-+ #0]*[\d*]*(?:\.[\d*]+)?(?:hh|h|ll|l|z)?([diufFgxXsc]|%)|%\"\s*PRI[a-z]\d+")
C_DATEIEN_OHNE = re.compile(r"n_(dwin|anzeige|mini|dgus|vertrag)")   # Texte der Displays und der Prüfung beim Bauen, nicht der App
HTTP = re.compile(r"^(\{0\} [A-Z]|Host$|Origin$)")


def normal(s: str) -> str:
    """printf-Satz → Schlüssel: Zahlen als {0}, {1} …, Zeichenketten (%s) als {s0}, {s1} …"""
    s_nr = iter(range(10))

    def f(m):
        a = m.group(1)
        if a == "%":
            return "%"
        return f"\x01{next(s_nr)}\x02" if a in ("s", "c") else "\x03"
    s = FORMAT.sub(f, s)
    n = iter(range(40))
    s = re.sub(r"\x03|" + ZAHL.pattern + r"(?![\x02])", lambda m: f"\x04{next(n)}\x05" if m.group() == "\x03" or m.group()[-1].isdigit() else m.group(), s) \
        if "\x03" in s or ZAHL.search(s) else s
    return s.replace("\x01", "{s").replace("\x02", "}").replace("\x04", "{").replace("\x05", "}")


def ist_satz(t: str) -> bool:
    if not re.search(r"[A-Za-zÄÖÜäöüß]{2,}", t) or re.match(r"^(/|https?:|\{|<|#|--|[a-z_]+[=:/])", t):
        return False
    if re.fullmatch(r"[\w.\-/ ]*[_/][\w.\-/ ]*", t) or '":' in t:
        return False
    return bool(re.search(r"[äöüÄÖÜß]", t) or re.search(r"[A-Za-zäöü]{2,} [A-Za-zäöü„(]{2,}", t) or re.fullmatch(r"[A-ZÄÖÜ][a-zäöüß]{2,}( %\w+)?", t))


def c_texte():
    dateien = [p for p in sorted((WURZEL / "firmware/n/components/n_kern/src").glob("*.c")) if not C_DATEIEN_OHNE.match(p.name)]
    dateien += sorted((WURZEL / "firmware/n/main").glob("*.c*")) + [WURZEL / "firmware/gemeinsam/rr_protokoll.c"]
    aus = {}
    for p in dateien:
        s = re.sub(r"/\*.*?\*/", "", p.read_text(encoding="utf-8"), flags=re.S)
        s = "\n".join(re.sub(r"(^|\s)//.*$", "", z) for z in s.split("\n"))
        s = re.sub(r"const char \*const \w+\[\w*\]\[5\] = \{.*?\n\};", "", s, flags=re.S)   # Worttabellen des Displays, schon in fünf Sprachen
        for m in re.finditer(rf"{LIT}(?:\s*{LIT})*", s):
            zeile = s[s.rfind("\n", 0, m.start()) + 1:m.start()]
            anweisung = s[max(s.rfind(";", 0, m.start()), s.rfind("{", 0, m.start())) + 1:m.start()]
            if re.search(r"ESP_LOG|ESP_GOTO|ESP_RETURN|ESP_EARLY|static_assert|assert\(", anweisung) or zeile.lstrip().startswith("#include"):
                continue
            t = "".join(x[1:-1] for x in re.findall(LIT, m.group())).replace('\\"', '"').replace("\\n", "\n")
            if ist_satz(t) and not HTTP.match(normal(t)) and " HTTP/1." not in t:   # HTTP-Anfragen sind keine Texte
                aus.setdefault(normal(t), p.name)
    return aus


def vertrag_texte():
    d = json.loads((WURZEL / "protokoll/erzeugt/protokoll.json").read_text(encoding="utf-8"))
    aus = {}

    def lauf(x):
        if isinstance(x, dict):
            for k, v in x.items():
                if k in ("label", "text", "hinweis") and isinstance(v, str) and re.search(r"[A-Za-zÄÖÜäöü]{2,}", v):
                    # wie gradVertrag in app.js: Unterschiede stehen in der App in °C
                    aus.setdefault(normal(re.sub(r"(?<![A-Za-z_])K(?![A-Za-z0-9_äöüÄÖÜ])", "°C", v)), "protokoll.json")
                else:
                    lauf(v)
        elif isinstance(x, list):
            for v in x:
                lauf(v)
    for k in ("werte", "absichten", "regeln", "stufen", "wartung", "fehler"):
        lauf(d.get(k))
    return aus


def kern_texte():
    weg = set(lies(TEXTE / "kern_ohne.json", []))
    return {k: v for k, v in {**c_texte(), **vertrag_texte()}.items() if k not in weg}


def alle_schluessel():
    aus = dict(app_texte())
    for k, v in lies(TEXTE / "kern.json", {}).items():
        aus.setdefault(k, v)
    for k, v in lies(TEXTE / "vorbereitet.json", {}).items():
        aus.setdefault(k, v)
    return aus


# ------------------------------------------------------------------ Wörterbuch bauen
def kurz(s: str) -> str:
    """Wie kurz() in web/sprache.js: FNV-1a, die oberen 30 Bit, sechs Stellen zur Basis 36."""
    h = 0x811C9DC5
    for b in s.encode("utf-8"):
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    h >>= 2
    z, aus = "0123456789abcdefghijklmnopqrstuvwxyz", ""
    for _ in range(6):
        h, r = divmod(h, 36)
        aus = z[r] + aus
    return aus


def kompakt(daten) -> str:
    return json.dumps(daten, ensure_ascii=False, separators=(",", ":")) + "\n"


def gebaut(schluessel) -> dict:
    """Die ausgelieferten Dateien: schluessel.json (Prüfwerte, für alle Sprachen dieselben, deshalb nur einmal) und je
    Sprache die Übersetzungen in derselben Reihenfolge. Sortiert nach Quelldatei, so packt Verwandtes besser.
    v bindet beide aneinander: Passt es nicht (alter Zwischenspeicher), bleibt die App deutsch."""
    reihe = sorted((k for k in schluessel if not re.search(r"\{s\d\}", k)), key=lambda k: (schluessel[k], k))
    werte = "".join(kurz(k) for k in reihe)
    v = kurz(werte)
    aus = {"schluessel.json": kompakt({"v": v, "k": werte})}
    for s in SPRACHEN:
        quelle = lies(TEXTE / f"{s}.json", {})
        # die längsten Muster zuerst: das genauere gewinnt
        muster = sorted(([k, quelle[k]] for k in sorted(schluessel) if k in quelle and re.search(r"\{s\d\}", k)),
                        key=lambda m: -len(re.sub(r"\{s\d\}", "", m[0])))
        # 0 = keine Übersetzung oder gleich wie Deutsch: der Schlüssel selbst erscheint
        aus[f"{s}.json"] = kompakt({"v": v, "t": [quelle[k] if quelle.get(k, k) != k else 0 for k in reihe], "_m": muster})
    return aus


# ------------------------------------------------------------------ Prüfen
VERBOTEN = re.compile(r'[<>&"`]')
PLATZ = re.compile(r"\{\w+\}")


def deutsch_ohne_t():
    ausnahmen = set(lies(TEXTE / "ausnahmen.json", []))
    vorbereitet = lies(TEXTE / "gesperrt.json", [])
    aus = []
    for p in js_dateien():
        name = p.relative_to(WEB).as_posix()
        if name in vorbereitet:
            continue
        src = p.read_text(encoding="utf-8")
        stellen = aufrufe(src)[1]
        for e in finden.einheiten(src):
            if e.an and e.von not in stellen and f"{name}|{e.text}" not in ausnahmen:
                aus.append(f"{name}:{src.count(chr(10), 0, e.von) + 1} {e.text!r}")
    return aus


def pruefen():
    fehler = []
    schluessel = alle_schluessel()
    pruefwerte = {}
    for k in schluessel:
        if pruefwerte.setdefault(kurz(k), k) != k:
            fehler.append(f"gleicher Prüfwert: {k!r} und {pruefwerte[kurz(k)]!r}")
    if lies(TEXTE / "kern.json", {}) != kern_texte():
        fehler.append("texte/kern.json ist veraltet: sprache.py sammeln")
    gleich = lies(TEXTE / "gleich.json", {})   # je Sprache: Wörter, die dort wirklich so heißen (Namen, Einheiten, Lehnwörter)
    for s in SPRACHEN:
        q = lies(TEXTE / f"{s}.json", {})
        fehler += [f"{s}: fehlt {k!r} ({schluessel[k]})" for k in schluessel if k not in q]
        fehler += [f"{s}: verwaist {k!r}" for k in q if k not in schluessel]
        for k, v in q.items():
            if VERBOTEN.search(v):
                fehler.append(f"{s}: Zeichen {VERBOTEN.search(v).group()!r} in {v!r}")
            if sorted(PLATZ.findall(k)) != sorted(PLATZ.findall(v)):
                fehler.append(f"{s}: Platzhalter {k!r} → {v!r}")
            if k not in gleich.get(s, []):
                if v == k and re.search(r"[A-Za-zÄÖÜäöüß]{3,}", PLATZ.sub("", k)):
                    fehler.append(f"{s}: unverändert deutsch? {k!r} (gewollt gleich: texte/gleich.json)")
                elif re.search(r"[üÜß]", v):
                    fehler.append(f"{s}: deutsches Wort in der Übersetzung? {v!r}")
    for name, inhalt in gebaut(schluessel).items():
        if not (ZIEL / name).exists() or (ZIEL / name).read_text(encoding="utf-8") != inhalt:
            fehler.append(f"daten/sprache/{name} ist veraltet: sprache.py bauen")
    fehler += [f"ohne t(): {x}" for x in deutsch_ohne_t()]
    return fehler


def groessen():
    return {s: len(gzip.compress((ZIEL / f"{s}.json").read_bytes(), 9, mtime=0)) for s in ("schluessel",) + SPRACHEN if (ZIEL / f"{s}.json").exists()}


def main(args):
    TEXTE.mkdir(exist_ok=True)
    befehl = args[0] if args else "pruefen"
    if befehl == "sammeln":
        schreib(TEXTE / "kern.json", kern_texte())
        app, kern, vor = app_texte(), lies(TEXTE / "kern.json", {}), lies(TEXTE / "vorbereitet.json", {})
        print(f"App (t): {len(app)}   ESP: {len(kern)}   vorbereitet: {len(vor)}   zusammen: {len(alle_schluessel())}")
    elif befehl == "offen":
        schluessel = alle_schluessel()
        for s in SPRACHEN:
            q = lies(TEXTE / f"{s}.json", {})
            offen = [k for k in schluessel if k not in q]
            schreib(TEXTE / f"offen_{s}.json", offen)
            print(s, len(offen))
    elif befehl == "bauen":
        ZIEL.mkdir(exist_ok=True)
        for name, inhalt in gebaut(alle_schluessel()).items():
            (ZIEL / name).write_text(inhalt, encoding="utf-8")
        g = groessen()
        print("gepackt:", g, "zusammen", sum(g.values()))
    elif befehl == "pruefen":
        fehler = pruefen()
        print("\n".join(fehler[:80]) or "in Ordnung", f"\n{len(fehler)} Befunde")
        return 1 if fehler else 0
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
