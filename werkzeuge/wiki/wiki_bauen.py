#!/usr/bin/env python3
"""Baut aus den Dokumenten des Repos den Ordner für das GitHub-Wiki.

    python3 werkzeuge/wiki/wiki_bauen.py ZIELORDNER [--quelle EXPORTORDNER]

Was wohin kommt, steht in docs/wiki/seiten.json. Eigene Texte des Wikis liegen daneben in docs/wiki/. Alles andere bleibt, wo es
ist, und wird abschnittsweise übernommen. Die Seite der Fehlercodes entsteht aus der Fehlerhilfe des ESP.

Ohne --quelle gilt: Gibt es werkzeuge/oeffentlich/export.py, wird zuerst der öffentliche Text erzeugt (ohne PDFs und Texterkennung),
sonst ist dieses Repo die Quelle. Vor dem Veröffentlichen mit einem vollen Export als --quelle bauen.
"""
from __future__ import annotations

import json
import posixpath
import re
import shutil
import sys
import tempfile
import unicodedata
from pathlib import Path
from urllib.parse import quote

REPO = Path(__file__).resolve().parent.parent.parent
NETZ = "https://github.com/SchwabJ/Rocket-R58"
ROH = "https://raw.githubusercontent.com/SchwabJ/Rocket-R58/main/"
PLAN = "docs/wiki/seiten.json"
FEHLERHILFE = "firmware/n/components/n_kern/src/n_fehler_hilfe.c"
FEHLERNUMMERN = "firmware/gemeinsam/rr_protokoll.h"
BILD = (".png", ".jpg", ".jpeg", ".webp", ".gif", ".svg")
ZAUN = re.compile(r"^\s*(```|~~~)")


def titel(seite: str) -> str:
    """So zeigt GitHub den Dateinamen an."""
    return "Start" if seite == "Home" else seite.replace("-", " ")


# ------------------------------------------------------------------ Markdown
def anker(ueberschrift: str) -> str:
    """Anker, wie GitHub ihn aus einer Überschrift bildet."""
    t = re.sub(r"!?\[((?:[^\[\]]|\[[^\]]*\])*)\]\([^)]*\)", r"\1", ueberschrift)
    t = re.sub(r"<[^>]+>|\*|`", "", t).strip().lower()
    return re.sub(r"[^\w\- ]", "", t).replace(" ", "-")


def ueberschriften(zeilen):
    """(Zeilennummer, Ebene, Text) außerhalb von Codeblöcken."""
    code = False
    for i, z in enumerate(zeilen):
        if ZAUN.match(z):
            code = not code
        m = None if code else re.match(r"(#{1,6}) +(.*?)\s*$", z)
        if m:
            yield i, len(m[1]), m[2]


def doppelte_zaehlen(namen):
    gesehen: dict[str, int] = {}
    for n in namen:
        k = gesehen.get(n, 0)
        gesehen[n] = k + 1
        yield f"{n}-{k}" if k else n


def anker_einer_seite(text: str) -> set[str]:
    return set(doppelte_zaehlen(anker(t) for _, _, t in ueberschriften(text.split("\n"))))


class Abschnitt:
    def __init__(self, name, ebene, anfang, ende, eltern, anker_alt):
        self.name, self.ebene, self.anfang, self.ende, self.eltern, self.anker = name, ebene, anfang, ende, eltern, anker_alt


def abschnitte(zeilen) -> list[Abschnitt]:
    """Vorspann (Name leer) und jede Überschrift mit ihrem eigenen Text bis zur nächsten Überschrift."""
    kopf = list(ueberschriften(zeilen))
    aus = [Abschnitt("", 1, 0, kopf[0][0] if kopf else len(zeilen), None, "")]
    stapel: list[Abschnitt] = []
    anker_alle = doppelte_zaehlen(anker(t) for _, _, t in kopf)
    for n, ((i, ebene, text), a) in enumerate(zip(kopf, anker_alle)):
        while stapel and stapel[-1].ebene >= ebene:
            stapel.pop()
        ende = kopf[n + 1][0] if n + 1 < len(kopf) else len(zeilen)
        s = Abschnitt(text, ebene, i, ende, stapel[-1] if stapel else None, a)
        aus.append(s)
        stapel.append(s)
    return aus


# ------------------------------------------------------------------ Fehlerhilfe aus dem C-Code
C_TEXT = r'"(?:\\.|[^"\\])*"'


def c_wert(ausdruck: str, makros: dict) -> str:
    return "".join(makros[t] if t in makros else t[1:-1].replace('\\"', '"') for t in re.findall(C_TEXT + r"|\b[A-Z_][A-Z0-9_]*\b", ausdruck)
                   if t.startswith('"') or t in makros)


def c_eintraege(rumpf: str):
    """Die Einträge der Tabelle: an Kommas außerhalb von Klammern und Zeichenketten getrennt."""
    tiefe, anfang = 0, 0
    for m in re.finditer(C_TEXT + r"|[{}(),]", rumpf):
        z = m[0]
        if z in "{(":
            tiefe += 1
        elif z in "})":
            tiefe -= 1
        elif z == "," and tiefe == 0:
            yield rumpf[anfang:m.start()]
            anfang = m.end()
    yield rumpf[anfang:]


def fehlerhilfe(quelle: Path) -> list[dict]:
    roh = (quelle / FEHLERHILFE).read_text(encoding="utf-8")
    nummern = {n: int(w) for n, w in re.findall(r"\b(RR_F_\w+) *= *(\d+)", (quelle / FEHLERNUMMERN).read_text(encoding="utf-8"))}
    makros = {n: w[1:-1] for n, w in re.findall(r"(?m)^#define (\w+) (" + C_TEXT + r")\s*$", roh)}
    rumpf = roh.split("tabelle[] = {", 1)[1].split("\n};", 1)[0]
    rumpf = re.sub(r"(?m)^\s*//.*$|^#define (?:.*\\\n)*.*$", "", rumpf)
    aus = []
    for e in c_eintraege(rumpf):
        e = re.sub(r"^(?:\s*(?:GRUND_\w+|KOMMT_\w+|NICHT_\w+)\b)+", "", e).strip()
        m = re.search(r"NUR_ERSATZ\((\w+),\s*(" + C_TEXT + r")", e)
        if m:
            aus.append({"gruppe": "KERN", "nr": nummern[m[1]], "name": m[2][1:-1], "nie": True})
            continue
        if ".name" not in e:
            continue
        f = {"gruppe": re.search(r"\.gruppe = NFH_(\w+)", e)[1], "nie": False}
        nr = re.search(r"\.nr = (\w+)", e)[1]
        f["nr"] = nummern.get(nr, 0)
        f["moeglich"] = ".moeglich = true" in e
        for feld in ("name", "bedeutung", "folge", "moeglich_grund"):
            m = re.search(r"\." + feld + r"\s*=\s*((?:" + C_TEXT + r"\s*|[A-Z_]+\b\s*)+)", e)
            f[feld] = c_wert(m[1], makros)
        for feld in ("ursachen", "pruefen"):
            m = re.search(r"\." + feld + r"\s*=\s*\{((?:" + C_TEXT + r"|[^}\"])*)\}", e)
            f[feld] = [c_wert(t, makros) for t in c_eintraege(m[1]) if t.strip()]
        aus.append(f)
    if sum(1 for f in aus if f["gruppe"] == "KERN") < 27:
        raise SystemExit("Fehlerhilfe: weniger als 27 Fehler gelesen, der Aufbau der Quelle hat sich geändert.")
    return aus


def fehlerblock(kopf: str, f: dict) -> str:
    aus = [kopf, "", f["bedeutung"], "", f"**Wann:** {f['moeglich_grund']}", "", f"**Was passiert:** {f['folge']}", "",
           "**Mögliche Ursachen**", ""]
    aus += [f"- {u}" for u in f["ursachen"]]
    aus += ["", "**Abhilfe**", ""] + [f"{i}. {p}" for i, p in enumerate(f["pruefen"], 1)]
    return "\n".join(aus) + "\n"


def fehlerseite(quelle: Path, art: str) -> str:
    alle = fehlerhilfe(quelle)
    if art == "codes":
        teile = [fehlerblock(f"## F{f['nr']:02d} {f['name']}", f) for f in alle if f["gruppe"] == "KERN" and not f["nie"]]
        nie = [f"| F{f['nr']:02d} | {f['name']} |" for f in alle if f["gruppe"] == "KERN" and f["nie"]]
        teile.append("## Nummern, die hier nicht vorkommen\n\nDie Originalplatine kann diese Fehler nicht melden. Zeigt sie doch "
                     "einen an, prüfe in der App unter „Software“, welche Platine und Version erkannt sind.\n\n"
                     "| Nr. | Fehler |\n|---|---|\n" + "\n".join(nie) + "\n")
        return "\n".join(teile)
    gruppe = {"neustart": "GRUND", "esp": "ESP"}[art]
    return "\n".join(fehlerblock(f"### {f['name']}", f) for f in alle if f["gruppe"] == gruppe and f["moeglich"])


# ------------------------------------------------------------------ Bau
class Bau:
    def __init__(self, quelle: Path):
        self.quelle = quelle
        self.plan = json.loads((quelle / PLAN).read_text(encoding="utf-8"))
        self.dateien: dict[str, tuple[list[str], list[Abschnitt]]] = {}
        teile = [t for s in self.plan["seiten"].values() for t in s["teile"]]
        self.belegt = set()          # (Datei, Abschnittsname), die der Plan ausdrücklich nennt
        for e in teile + self.plan["nicht"]:
            if "a" in e:
                self.lesen(e["q"])
                self.finde(e["q"], e["a"])
                self.belegt.add((e["q"], e["a"]))
        self.genutzt: dict[str, set[int]] = {}
        self.anker_neu: dict[tuple[str, str], tuple[str, str]] = {}
        self.datei_neu: dict[str, str] = dict(self.plan["dateiziel"])

    def lesen(self, datei):
        if datei not in self.dateien:
            zeilen = unicodedata.normalize("NFC", (self.quelle / datei).read_text(encoding="utf-8")).split("\n")
            self.dateien[datei] = (zeilen, abschnitte(zeilen))
        return self.dateien[datei]

    def finde(self, datei, name) -> Abschnitt:
        treffer = [s for s in self.dateien[datei][1] if s.name == name]
        if len(treffer) != 1:
            raise SystemExit(f"{PLAN}: Abschnitt {name!r} in {datei}: {len(treffer)} Treffer")
        return treffer[0]

    def mit_kindern(self, datei, s: Abschnitt) -> list[Abschnitt]:
        """Der Abschnitt und alle Unterabschnitte, die der Plan nicht selbst nennt. Vorspann und Haupttitel stehen für sich."""
        if s.ebene == 1:
            return [s]
        aus = [s]
        for k in self.dateien[datei][1]:
            if k.eltern in aus and (datei, k.name) not in self.belegt:
                aus.append(k)
        return aus

    def pruefe_abdeckung(self) -> list[str]:
        offen = []
        for datei in self.plan["quellen"]:
            zeilen, alle = self.lesen(datei)
            for s in alle:
                v = s
                while v and (datei, v.name) not in self.belegt and v.eltern and v.eltern.ebene > 1:
                    v = v.eltern
                leer = s.name == "" and not "".join(zeilen[s.anfang:s.ende]).strip()
                if not leer and (datei, v.name) not in self.belegt:
                    offen.append(f"nicht zugeordnet: {datei}: {s.name or '(Vorspann)'}")
        self.seiten_bauen()
        for datei, genutzt in self.genutzt.items():
            zeilen = self.dateien[datei][0]
            teile = [t for s in self.plan["seiten"].values() for t in s["teile"] if t.get("q") == datei and "a" in t]
            for t in teile:
                for s in self.mit_kindern(datei, self.finde(datei, t["a"])):
                    for i in range(s.anfang + (s.name != ""), s.ende):
                        z = zeilen[i]
                        if i in genutzt or not z.strip() or any(e["q"] == datei and re.search(e["muster"], z) for e in self.plan["zeilen_weg"]):
                            continue
                        offen.append(f"Zeile fehlt im Wiki: {datei}:{i + 1}: {z[:70]}")
        return sorted(set(offen))

    def teil(self, seite: str, t: dict) -> str:
        if "fehler" in t:
            return fehlerseite(self.quelle, t["fehler"])
        datei = t["q"]
        zeilen, _ = self.lesen(datei)
        if "a" not in t:                                   # eigener Text des Wikis, ganz
            return self.verweise(datei, seite, "\n".join(zeilen))
        start = self.finde(datei, t["a"])
        teile = self.mit_kindern(datei, start)
        nummern = [i for s in teile for i in range(s.anfang + (s.name != ""), s.ende)]
        koepfe = {s.anfang: s for s in teile[1:]}
        nummern = sorted(nummern + list(koepfe))
        if "von" in t:
            ab = next((n for n, i in enumerate(nummern) if re.search(t["von"], zeilen[i])), None)
            if ab is None:
                raise SystemExit(f"{PLAN}: {datei}: {t['a']}: „von“ {t['von']!r} trifft nicht")
            nummern = nummern[ab:]
        if "bis" in t:
            ab = next((n for n, i in enumerate(nummern) if re.search(t["bis"], zeilen[i])), None)
            if ab is None:
                raise SystemExit(f"{PLAN}: {datei}: {t['a']}: „bis“ {t['bis']!r} trifft nicht")
            nummern = nummern[:ab]
        for name in ("nur", "ohne"):
            if name in t:
                passt = [i for i in nummern if bool(re.search(t[name], zeilen[i])) == (name == "nur")]
                if len(passt) in (0, len(nummern)):
                    raise SystemExit(f"{PLAN}: {datei}: {t['a']}: „{name}“ {t[name]!r} ändert nichts oder lässt nichts übrig")
                nummern = passt
        self.genutzt.setdefault(datei, set()).update(nummern)

        eigener = t.get("titel")
        schub = start.ebene - (1 if eigener == "" else 2)
        aus = []
        if start.ebene > 1 or eigener:
            kopf = start.name if eigener is None else eigener
            if kopf:
                aus += [f"## {kopf}", ""]
            if start.name:
                self.anker_neu.setdefault((datei, start.anker), (seite, anker(kopf)))
        else:
            self.anker_neu.setdefault((datei, start.anker), (seite, ""))
        code = False
        for i in nummern:
            if i in koepfe:
                s = koepfe[i]
                aus.append("#" * max(2, s.ebene - schub) + " " + s.name)
                self.anker_neu.setdefault((datei, s.anker), (seite, anker(s.name)))
                continue
            aus.append(zeilen[i])
        return self.verweise(datei, seite, "\n".join(aus))

    def verweise(self, datei: str, seite: str, text: str) -> str:
        """Merkt Herkunft an jedem Verweis; aufgelöst wird erst, wenn alle Seiten stehen."""
        def marke(ziel: str) -> str:
            return ziel if re.match(r"(?!wiki:)[a-z][a-z0-9+.-]*:", ziel, re.I) else f"\x00{datei}\x00{ziel}\x00"

        aus, code = [], False
        for z in text.split("\n"):
            if ZAUN.match(z):
                code = not code
            elif not code:
                stuecke = re.split(r"(`[^`\n]*`)", z)
                for n in range(0, len(stuecke), 2):
                    s = re.sub(r"(\]\()([^)\s]+)((?:\s+\"[^\"]*\")?\))", lambda m: m[1] + marke(m[2]) + m[3], stuecke[n])
                    stuecke[n] = re.sub(r"(\b(?:src|srcset|href)=\")([^\"]+)(\")", lambda m: m[1] + marke(m[2]) + m[3], s)
                z = "".join(stuecke)
            aus.append(z)
        return "\n".join(aus)

    def ziel(self, datei: str, verweis: str, seite: str) -> str:
        def intern(s: str, a: str) -> str:
            if s == seite and a:
                return "#" + a
            return s + ("#" + a if a else "")

        if verweis.startswith("wiki:"):
            s, _, a = verweis[5:].partition("#")
            return intern(s, a)
        pfad, _, a = verweis.partition("#")
        pfad = posixpath.normpath(posixpath.join(posixpath.dirname(datei), pfad.replace("%20", " "))) if pfad else datei
        if a and (pfad, a) in self.anker_neu:
            return intern(*self.anker_neu[(pfad, a)])
        if not a and pfad in self.datei_neu:
            return intern(self.datei_neu[pfad], "")
        if not (self.quelle / pfad).exists():
            raise SystemExit(f"{datei}: Verweis ins Leere: {verweis}")
        if pfad.lower().endswith(BILD):
            return ROH + quote(pfad)
        art = "tree" if (self.quelle / pfad).is_dir() else "blob"
        return f"{NETZ}/{art}/main/{quote('' if pfad == '.' else pfad)}" + ("#" + a if a else "")

    def seiten_bauen(self) -> dict[str, str]:
        self.anker_neu.clear()
        self.genutzt.clear()
        roh = {}
        for seite, s in self.plan["seiten"].items():
            bloecke = [self.teil(seite, t).strip("\n") for t in s["teile"]]
            roh[seite] = "\n\n".join([s["satz"], *bloecke])
        seiten = {}
        for seite, text in roh.items():
            text = re.sub("\x00([^\x00]*)\x00([^\x00]*)\x00", lambda m: self.ziel(m[1], m[2], seite), text)
            # „[aufsetzen.md](…)“ heißt im Wiki wie die Seite
            text = re.sub(r"\[[\w/]+\.md\]\(([^)#:]+)(#[^)]*)?\)", lambda m: f"[{titel(m[1])}]({m[1]}{m[2] or ''})"
                          if m[1] in self.plan["seiten"] else m[0], text)
            weiter = self.plan["seiten"][seite]["weiter"]
            seiten[seite] = re.sub(r"\n{3,}", "\n\n", text).rstrip() + f"\n\n---\n**Weiter mit:** [{titel(weiter)}]({weiter})\n"
        leiste = []
        for gruppe in self.plan["gruppen"]:
            leiste += [f"**{gruppe['name']}**", ""]
            for eintrag in gruppe["seiten"]:
                name = self.plan["seiten"][eintrag].get("leiste", titel(eintrag))
                leiste.append(f"- [{name}]({eintrag})")
            leiste.append("")
        seiten["_Sidebar"] = "\n".join(leiste)
        seiten["_Footer"] = (f"Privates Projekt von SchwabJ, ohne Verbindung zu Rocket Espresso. Nutzung auf eigene Gefahr. "
                             f"Software: [PolyForm Noncommercial 1.0.0]({NETZ}/blob/main/LICENSE). Platinen, Doku und Bilder: "
                             f"[CC BY-NC-SA 4.0]({NETZ}/blob/main/LICENSE-CC-BY-NC-SA-4.0). [Projekt auf GitHub]({NETZ})\n")
        return seiten


# ------------------------------------------------------------------ Ablauf
def fundpruefung(seiten: dict[str, str]) -> None:
    """Jede fertige Seite samt Dateiname durch die Prüfung des Exports. Bei einem Fund wird nichts geschrieben.

    Im öffentlichen Repo gibt es export.py nicht; dort ist alles, was gelesen wird, schon geprüft und öffentlich.
    """
    ordner = REPO / "werkzeuge/oeffentlich"
    if not (ordner / "export.py").is_file():
        return
    sys.path.insert(0, str(ordner))
    import export
    funde = [f for n, t in seiten.items() for f in export.pruefen(f"{n}.md (Dateiname)", n) + export.pruefen(f"{n}.md", t)]
    if funde:
        raise SystemExit(f"Fundprüfung: {len(funde)} Fundstellen, nichts geschrieben:\n  " + "\n  ".join(funde[:50]))


def oeffentlicher_text(ziel: Path) -> None:
    """Dieselben Regeln wie export.py, nur ohne neu gezeichnete PDFs und ohne Texterkennung. Bilder bleiben Verweise aufs Repo."""
    sys.path.insert(0, str(REPO / "werkzeuge/oeffentlich"))
    import export
    quellen = set(export.quelldateien())
    ordner = {"."} | {"/".join(p.split("/")[:i]) for p in quellen for i in range(1, p.count("/") + 1)}
    fehler: list[str] = []
    for pfad in quellen:
        roh = (REPO / pfad).read_bytes()
        (ziel / pfad).parent.mkdir(parents=True, exist_ok=True)
        if pfad not in export.PDFS and export.ist_text(pfad, roh):
            text = export.bereinigt(pfad, None, fehler)
            if pfad.endswith((".md", "docs/index.html")):
                text = export.verweise_loesen(pfad, text, lambda z: z in quellen or z in ordner, lambda z: (REPO / z).exists(), [], [])
            roh = text.encode("utf-8", "surrogateescape")
        (ziel / pfad).write_bytes(roh)
    if fehler:
        raise SystemExit("\n".join(fehler))


def main(argumente: list[str]) -> int:
    quelle = None
    if "--quelle" in argumente:
        i = argumente.index("--quelle")
        quelle = Path(argumente[i + 1]).resolve()
        del argumente[i:i + 2]
    if len(argumente) != 1:
        print(__doc__)
        return 2
    ziel = Path(argumente[0]).resolve()
    if ziel.exists() and any(ziel.iterdir()) and not (ziel / ".git").exists():
        raise SystemExit(f"{ziel} ist nicht leer und kein Klon des Wikis.")
    with tempfile.TemporaryDirectory() as t:
        if quelle is None:
            if (REPO / "werkzeuge/oeffentlich/export.py").is_file():
                quelle = Path(t)
                oeffentlicher_text(quelle)
            else:
                quelle = REPO
        seiten = Bau(quelle).seiten_bauen()
    fundpruefung(seiten)
    ziel.mkdir(parents=True, exist_ok=True)
    for name, text in seiten.items():
        (ziel / f"{name}.md").write_text(text, encoding="utf-8")
    fremd = sorted(p.name for p in ziel.glob("*.md") if p.stem not in seiten)
    print(f"Wiki: {len(seiten)} Dateien nach {ziel}")
    if fremd:
        print("Liegt dort, gehört aber nicht zum Plan: " + ", ".join(fremd))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
