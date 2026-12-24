"""ESP-Satz für den DWIN T5: dieselbe Quelle wie der T5L-Satz, protokoll/dwin.yaml, dazu der
Block t5. Aufruf: python3 firmware/dwin/dwin_bau.py --chip t5

  firmware/dwin/T5/DWIN_SET/        13TouchFile.bin, 14ShowFile.bin, 22_Config.bin, <id>_<seite>.bmp, <block>_esp_<A|B|C>.ICO
  protokoll/erzeugt/dwin_t5.h       schließt dwin.h ein und nennt nur, was auf dem T5 dazukommt oder anders ist
  Dazu eine Vorschau je Aussehen und Kontaktbogen, aus den gebauten Dateien gelesen

Alle drei Aussehen liegen in einem Satz, umgeschaltet wie beim T5L über die Seite (Versatz 0, 20, 40). Es gibt keine CFG:
Was sie beim T5L einstellt, steht in LIESMICH.md, „ESP-Satz auf dem T5“. Die Dateiformate liegen in dwin_t5.py.
"""
from __future__ import annotations

import copy
import re
from pathlib import Path

import dwin_bau as db
import dwin_t5 as t5
import dwin_zahl as dz

ZIEL = db.HIER / "T5"
HEADER = db.PROJEKT / "protokoll" / "erzeugt" / "dwin_t5.h"
VORSCHAU = db.PROJEKT / "docs" / "oberflaeche" / "2026-12-22-esp-t5"
ELEMENTE_MAX = 60           # je Seite; 64 nennt der DGUS-Leitfaden, vier bleiben frei
SKALA = {"kurz": 40, "lang": 60}    # Stufen der Zeitleiste: Sekunden auf 40 Stellen


# ---------------------------------------------------------------- Quelle: dwin.yaml und Block t5 zusammenlegen


def _lab(rgb) -> tuple[float, float, float]:
    r, g, b = [v / 3294.6 if v <= 10.31 else ((v / 255 + 0.055) / 1.055) ** 2.4 for v in rgb]
    f = lambda q: q ** (1 / 3) if q > 0.008856 else 7.787 * q + 16 / 116     # noqa: E731
    x, y, z = (f((0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047), f(0.2126 * r + 0.7152 * g + 0.0722 * b),
               f((0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883))
    return 116 * y - 16, 500 * (x - y), 200 * (y - z)


def farbe_565(rgb) -> tuple[int, int, int]:
    """Die RGB565-Farbe, die am ähnlichsten aussieht (Lab-Abstand über die Nachbarstufen je Kanal). Einzeln gerundet
    kippt ein dunkler Ton leicht (fehler_grund #3E2626 wird #422429, sichtbar violetter)."""
    r, g, b = rgb
    nah = lambda v, n: {int(v * n / 255), min(n, int(v * n / 255) + 1)}      # noqa: E731
    ziel = _lab(rgb)
    alle = [(t5.voll5(x), t5.voll6(y), t5.voll5(z)) for x in nah(r, 31) for y in nah(g, 63) for z in nah(b, 31)]
    return min(sorted(alle), key=lambda c: sum((p - q) ** 2 for p, q in zip(ziel, _lab(c))))


def _farben_565(farben: dict) -> dict:
    return {n: "#%02X%02X%02X" % farbe_565(db.farbe({"farben": farben}, n)) for n in farben}


def _satz_legen(basis: dict, neu: dict, werte: list | None = None) -> dict:
    """Icon-Satz `basis` mit den Schlüsseln von `neu` (stil zusammengeführt). werte_dazu hängt Werte hinten an (die Indizes
    der alten bleiben), werte_statt ersetzt Schlüssel einzelner Werte nach Name. werte: geltende Werte, wenn sie nicht in
    basis stehen (Satz eines Aussehens, der die Werte von A übernimmt)."""
    neu = copy.deepcopy(neu)
    dazu, statt = neu.pop("werte_dazu", None), neu.pop("werte_statt", None)
    erg = {**copy.deepcopy(basis), **neu}
    if isinstance(basis.get("stil"), dict) and isinstance(neu.get("stil"), dict):
        erg["stil"] = {**basis["stil"], **neu["stil"]}
    if dazu or statt:
        alte = copy.deepcopy(erg.get("werte") or werte or [])
        namen = [w["name"] for w in alte]
        for n, w in (statt or {}).items():
            if n not in namen:
                raise ValueError(f"werte_statt: Wert {n} gibt es nicht")
            alte[namen.index(n)].update(w)
        for w in dazu or []:
            if w["name"] in namen:
                raise ValueError(f"werte_dazu: Wert {w['name']} gibt es schon")
        erg["werte"] = alte + (dazu or [])
    return erg


def _orte_legen(orte: dict, neu: dict):
    """<feld>: ersetzt die Orte, <feld>_dazu: hängt welche an."""
    for n, o in neu.items():
        feld = n.removesuffix("_dazu")
        orte[feld] = copy.deepcopy(o) if feld == n else orte[feld] + copy.deepcopy(o)


def skala_stufe(bis, warn) -> str:
    """Stufe der Skala: lang, sobald Ziel bis oder zu lang ab über 40 s liegt."""
    return "lang" if max(bis or 0, warn or 0) > SKALA["kurz"] else "kurz"


def _zeitleiste(sek, von, bis, stufe: str = "kurz") -> list[int]:
    """Werte der 40 Stellen wie N sie schreibt (n_dwin.c › zeitleiste). stelle(s) = Stellen links von Sekunde s, für Band,
    Füllung und Zielmarken dieselbe Rundung; ein Band ist mindestens eine Stelle breit."""
    stelle = lambda s: round(s * 40 / SKALA[stufe])      # noqa: E731
    band = von is not None and bis is not None and bis > von
    zv, zb = (stelle(von), max(stelle(bis), stelle(von) + 1)) if band else (0, 0)
    voll = 0 if sek is None else stelle(sek)
    erg = []
    for i in range(40):
        ziel = 0
        if zv <= i < zb:
            ziel = 4 if zb - zv == 1 else 1 if i == zv else 3 if i == zb - 1 else 2
        erg.append((0 if i == 0 else 2 if i == 39 else 1) * 10 + (5 if i < voll else 0) + ziel)
    return erg


def _paar(n, strich="strich"):
    return ("leer", strich) if n is None else (n // 10 or "leer", n % 10)


def shot_werte(shot: list) -> dict:
    """demo › shot: [Sekunden, von, bis, zu lang ab] als Werte der Felder."""
    sek, von, bis, warn = shot
    band = von is not None and bis is not None and bis > von
    stufe = skala_stufe(bis if band else None, warn)
    erg = {"zeitleiste": _zeitleiste(sek, von, bis, stufe), "skala": stufe, "ziel_info": "leer" if band else "ohne",
           "ziel_marke_von": f"{stufe}:{von if band else 'leer'}", "ziel_marke_bis": f"{stufe}:{bis if band else 'leer'}"}
    for name, n in (("von", von), ("bis", bis), ("warn", warn)):
        erg[f"ziel_{name}_a"], erg[f"ziel_{name}_b"] = _paar(n)
    return erg


def _demo_legen(cfg: dict, neu: list[dict]):
    je = {d["name"]: d for d in cfg["demo"]}
    for d in copy.deepcopy(neu):
        werte = {**(shot_werte(d["shot"]) if "shot" in d else {}), **d.get("werte", {})}
        if d["name"] in je:
            je[d["name"]]["werte"] = {**je[d["name"]]["werte"], **werte}
        else:
            cfg["demo"].append({"name": d["name"], "seite": d["seite"], "werte": werte})


def _ohne_texte(hintergrund: dict, weg: dict):
    """hintergrund_weg: diese Texte zeigt im T5-Satz ein Feld."""
    for seite, texte in weg.items():
        ops = hintergrund[seite]
        fehlt = [x for x in texte if sum(o.get("text") == x for o in ops) != 1]
        if fehlt:
            raise ValueError(f"hintergrund_weg: {seite} hat {fehlt} nicht genau einmal")
        hintergrund[seite] = [o for o in ops if o.get("text") not in texte]


def _zahlen_legen(orte: dict, zahlen: dict, saetze: dict) -> list[dict]:
    """Zahlenpaare eines Aussehens: <feld>_a und <feld>_b haben keinen eigenen Ort mehr, stattdessen die Orte aus zahlen."""
    erg = []
    for n, liste in zahlen.items():
        orte[f"{n}_a"], orte[f"{n}_b"] = [], []
        for o in liste:
            s = o.get("satz", saetze[f"{n}_b"].removesuffix("_b"))
            a, b = s if isinstance(s, list) else (f"{s}_a", f"{s}_b")
            erg.append({"feld": f"{n}_b", "ort": o, "a": a, "b": b})
    return erg


def quelle(cfg: dict | None = None) -> dict:
    """dwin.yaml mit dem Block t5 darübergelegt: dieselbe Form wie dwin.yaml, dwin_bau.py arbeitet damit unverändert.
    Bestehende Werte, Felder und Tasten behalten Index, VP und Code, Neues kommt hinten dazu. Der Block selbst liegt unter
    `_t5`. Farben sind auf RGB565 gelegt (farbe_565), Flächen bleiben beim Dithern dadurch glatt."""
    cfg = copy.deepcopy(cfg or db.laden())
    t = cfg.pop("t5")
    cfg["_t5"] = t
    bloecke = {n: cfg[n] for n in ("crema", "glimm")}
    je_feld = {f["name"]: f for f in cfg["felder"]}
    for b in bloecke.values():                       # „wie_a“ meint die Orte des T5L-Satzes, nicht die geänderten
        for n, o in b["orte"].items():
            if o == "wie_a":
                b["orte"][n] = copy.deepcopy(je_feld[n]["orte"])

    saetze = cfg["iconsaetze"]
    for n, o in t["iconsaetze"].items():
        saetze[n] = _satz_legen(saetze[o["erbt"]] if "erbt" in o else saetze.get(n, {}),
                                {k: v for k, v in o.items() if k != "erbt"})
    orte = {n: f["orte"] for n, f in je_feld.items()}
    _orte_legen(orte, t["orte"])
    for n, f in je_feld.items():
        f["orte"] = orte[n]
    cfg["felder"] += t["felder"]
    cfg["seiten"] += t["seiten"]
    cfg["hintergrund"].update(t["hintergrund"])
    _ohne_texte(cfg["hintergrund"], t["hintergrund_weg"])
    je_satz = {f["name"]: f["satz"] for f in cfg["felder"]}
    orte = {f["name"]: f["orte"] for f in cfg["felder"]}
    cfg["_zahlen"] = {"A": _zahlen_legen(orte, t["zahlen"], je_satz)}
    for f in cfg["felder"]:
        f["orte"] = orte[f["name"]]
    je_taste = {x["name"]: x for x in cfg["tasten"]}
    for x in t["tasten"]:
        if x["name"] in je_taste:
            je_taste[x["name"]]["rechteck"] = x["rechteck"]
        else:
            cfg["tasten"].append({**x, "code": je_taste[x["wie"]]["code"]} if "wie" in x else x)

    for n, b in bloecke.items():
        neu = t[n]
        for name, o in neu.get("iconsaetze", {}).items():
            eigene = b["iconsaetze"]
            if "erbt_block" in o:
                von = o["erbt_block"]
                basis = {**eigene[von], "erbt": eigene[von].get("erbt", von if von in saetze else None)}
                basis = {k: v for k, v in basis.items() if v is not None}
            else:
                basis = eigene.get(name, {})
            a = saetze.get(o.get("erbt", basis.get("erbt", name)), {})
            eigene[name] = _satz_legen(basis, {k: v for k, v in o.items() if k != "erbt_block"}, a.get("werte"))
        _orte_legen(b["orte"], neu.get("orte", {}))
        b["hintergrund"].update(neu.get("hintergrund", {}))
        _ohne_texte(b["hintergrund"], neu.get("hintergrund_weg", {}))
        k = next(k for k, s in cfg["aussehen"]["saetze"].items() if s.get("block") == n)
        cfg["_zahlen"][k] = _zahlen_legen(b["orte"], neu["zahlen"], je_satz)
        b["tasten"] = {**(b.get("tasten") or {}), **neu.get("tasten", {})}
        b["demo"] = {**(b.get("demo") or {}), **neu.get("demo", {})}
        b["weich"] = neu.get("weich", False)
        b["farben"] = _farben_565(b["farben"])
    cfg["farben"] = _farben_565({**cfg["farben"], **t["farben"]})
    _demo_legen(cfg, t["demo"])
    return cfg


# ---------------------------------------------------------------- Header für N


def _defines(text: str) -> dict[str, str]:
    return {re.split(r"[ (]", z, maxsplit=2)[1]: z for z in text.splitlines() if z.startswith("#define ")}


def _ohne_kommentar(zeile: str) -> str:
    return zeile.split("  /*")[0]


def header_bauen(cfg: dict, q: dict) -> str:
    """Unterschied des T5-Satzes zu dwin.h: neue Namen als #define, geänderte Werte mit #undef davor."""
    alt = _defines(db.header_bauen(cfg))
    # Ohne Tasten mit fremdem Code und ohne Sätze, die nur anders zeigen, was ein Feld schon schreibt (satz am Ort)
    schreibt = set(cfg["iconsaetze"]) | {f["satz"] for f in q["felder"]}
    ohne = {**q, "tasten": [t for t in q["tasten"] if "wie" not in t],
            "iconsaetze": {n: s for n, s in q["iconsaetze"].items() if n in schreibt}}
    neu = _defines(db.header_bauen(ohne))
    fehlt = sorted(set(alt) - set(neu))
    if fehlt:
        raise ValueError(f"dwin_t5.h: Namen aus dwin.h fehlen im T5-Satz: {fehlt}")
    t = q["_t5"]
    z = ["/* Erzeugt aus protokoll/dwin.yaml (Block t5) von firmware/dwin/dwin_bau.py --chip t5. Nicht von Hand ändern.",
         " * Satz für den DWIN T5 (firmware/dwin/T5). Alles, was hier nicht steht, gilt aus dwin.h. */",
         "#pragma once", "", '#include "dwin.h"', "",
         "/* Ohne CFG: Die Original-CFG bleibt im Display */",
         "#define DW_T5 1",
         f"#define DW_CRC {int(t['crc'])}  /* jeder Rahmen mit CRC16/Modbus, in beide Richtungen */",
         "#define DW_TASTEN_ABFRAGEN 1  /* das Display meldet nichts von sich aus */",
         f"#define DW_HELLIGKEIT_MAX {t['helligkeit_max']}  /* DW_VP_HELLIGKEIT: <0–{t['helligkeit_max']}> 00, dann 0000 */", ""]
    geaendert = [n for n in neu if n in alt and _ohne_kommentar(neu[n]) != _ohne_kommentar(alt[n])]
    z.append("/* Geändert gegenüber dwin.h */")
    for n in geaendert:
        z += [f"#undef {n}", neu[n]]
    z += ["", "/* Neu */"]
    z += [neu[n] for n in neu if n not in alt]
    return "\n".join(z) + "\n"


# ---------------------------------------------------------------- Satz bauen


def _zahlen_bauen(q: dict, b: dict):
    """Elemente aller Zahlen des Aussehens (dwin_zahl) als eigene Sätze hinten an b: b["zahlen"] nennt Feld, Seiten und
    Elemente, Icons und Index stehen bei den übrigen."""
    felder = {f["name"]: f for f in db.felder_mit_vp(q)}
    cfg = b["cfg"] = {**b["cfg"], "iconsaetze": dict(b["cfg"]["iconsaetze"])}
    b["zahlen"] = []
    for i, z in enumerate(q["_zahlen"][b["k"]]):
        feld = felder[z["feld"]]
        db._gleiche_werte(q, cfg, b["k"], [(feld, z["ort"], [z["b"]])])
        elemente = dz.zahl_elemente(cfg, z["a"], z["b"], z["ort"], z["ort"]["y"], f"{z['feld']}.{i}")
        for e in elemente:
            cfg["iconsaetze"][e["name"]] = e["satz"]
            b["index"][e["name"]] = {"erstes": len(b["icons"]), "anzahl": len(e["bilder"]), "zelle": e["bilder"][0].size}
            b["icons"] += e["bilder"]
        b["zahlen"].append({**z, "vp": feld["vp"], "elemente": elemente})


def aussehen_bauen(q: dict, k: str) -> dict:
    """Aussehen k wie beim T5L gezeichnet; Verläufe und Leuchtschein (weich) gedithert."""
    b = db.aussehen_bauen(q, k)
    _zahlen_bauen(q, b)
    alles = (b["cfg"].get("_block") or {}).get("weich", False)
    for n, s in b["index"].items():
        if alles or b["cfg"]["iconsaetze"][n].get("weich"):
            for i in range(s["erstes"], s["erstes"] + s["anzahl"]):
                b["icons"][i] = t5.dither_weich(b["icons"][i])
    if alles:
        b["seiten"] = {i: t5.dither_weich(im) for i, im in b["seiten"].items()}
    return b


def _liste(b: dict) -> list[dict]:
    """Anzeige-Elemente eines Aussehens für elemente_bauen."""
    erg = []
    for feld, ort, saetze in b["orte"]:
        for seite in ort["seiten"]:
            for i, (x, y) in enumerate(db.ort_stellen(feld, ort)):
                s = b["index"][saetze[i]]
                erg.append({"seite": b["versatz"] + seite, "vp": feld["vp"] + i, "x": x, "y": y, "satz": saetze[i],
                            "icon_min": s["erstes"], "v_min": 0, "v_max": s["anzahl"] - 1})
    for z in b["zahlen"]:
        for seite in z["ort"]["seiten"]:
            for e in z["elemente"]:
                s = b["index"][e["name"]]
                erg.append({"seite": b["versatz"] + seite, "vp": z["vp"], "x": e["x"], "y": e["y"], "satz": e["name"],
                            "icon_min": s["erstes"], "v_min": e["v_min"], "v_max": e["v_min"] + s["anzahl"] - 1})
    return erg


def satz_bauen(cfg: dict | None = None) -> dict:
    """Alle Dateien des T5-Satzes im Speicher; dazu Quelle, Aussehen und Belegung."""
    q = quelle(cfg)
    db.quelle_pruefen(q)
    t = q["_t5"]
    bauten = [aussehen_bauen(q, k) for k in db.AUSSEHEN if q["aussehen"]["saetze"][k]["da"]]
    seiten_ids = range(t["seiten_bis"] + 1)
    je_seite: dict[int, list[bytes]] = {i: [] for i in seiten_ids}
    ico: dict[str, bytes] = {}
    belegung = {}
    ab = t["ico_ab"]
    for b in bauten:
        kacheln, kachel_index = t5.kacheln_bauen(b["cfg"], b["index"], b["icons"])
        gruppen = [(erstes, b["index"][n]["anzahl"]) for n, teile in kachel_index.items() for *_, erstes in teile]
        platz, dateien = t5.ico_packen(kacheln, gruppen, ab, t["ico_bloecke_max"])
        for sid, elemente in t5.elemente_bauen(_liste(b), b["index"], kachel_index, platz, seiten_ids).items():
            je_seite[sid] += elemente
        byte = 0
        von = ab
        for nr, bilder in dateien:
            inhalt = ico[f"{nr}_esp_{b['k']}.ICO"] = t5.ico_bauen(bilder)
            byte += len(inhalt)
            ab = nr + -(-len(inhalt) // db.SEKTOR)
        belegung[b["k"]] = {"von": von, "bis": ab - 1, "byte": byte, "icons": len(b["icons"]), "kacheln": len(kacheln)}
    voll = {sid: len(e) for sid, e in je_seite.items() if len(e) > ELEMENTE_MAX}
    if voll:
        raise ValueError(f"Mehr als {ELEMENTE_MAX} Elemente auf Seite {voll}")
    bilder = {b["versatz"] + i: (q["seiten"][i]["name"], im) for b in bauten for i, im in b["seiten"].items()}
    dateien = {"13TouchFile.bin": db.touch_bauen(q, bauten), "14ShowFile.bin": db.show_datei(je_seite),
               "22_Config.bin": db.config_bauen(q)}
    for sid in seiten_ids:
        name, im = bilder.get(sid, ("frei", bilder[0][1]))
        dateien[f"{sid:02d}_{name}.bmp"] = t5.bmp_bytes(im)
    return {"dateien": {**dateien, **ico}, "quelle": q, "bauten": bauten, "belegung": belegung,
            "elemente": {sid: len(e) for sid, e in je_seite.items() if e}}


def demo_vps(b: dict, q: dict, d: dict) -> dict[int, int]:
    """VP-Werte eines Beispiels: Anfangswerte, darüber demo_grund, das Beispiel und die Ergänzungen des Aussehens."""
    werte = {**q.get("demo_grund", {}), **d["werte"], **b["demo"].get(d["name"], {})}
    seite = next(s["id"] for s in q["seiten"] if s["name"] == d["seite"])
    vps = {}
    for feld, ort, saetze in b["orte"]:
        w = werte.get(feld["name"])
        if seite not in ort["seiten"] or w is None:
            continue
        w = w if isinstance(w, (list, tuple)) else [w] * feld["stellen"]
        for i in range(feld["stellen"]):
            vps[feld["vp"] + i] = db.wert_index(b["cfg"], b["index"], saetze[i], w[i])
    for z in b["zahlen"]:
        if seite in z["ort"]["seiten"] and z["feld"] in werte:
            vps[z["vp"]] = dz.zahl_wert(b["cfg"], z["b"], werte[z["feld"][:-1] + "a"], werte[z["feld"]])
    return vps


def vorschau(b: dict, ziel: Path):
    """Beispiele je Aussehen aus den gebauten Dateien (dwin_t5 › t5_satz_lesen), dazu ein Kontaktbogen je Aussehen."""
    q = b["quelle"]
    satz = t5.t5_satz_lesen(b["ordner"])
    if satz["fehler"]:
        raise ValueError(f"Satz nicht lesbar: {satz['fehler'][:3]}")
    ziel.mkdir(parents=True, exist_ok=True)
    for alt in ziel.glob("*.png"):
        alt.unlink()
    ids = {s["name"]: s["id"] for s in q["seiten"]}
    for a in b["bauten"]:
        bilder = []
        for nr, d in enumerate(q["demo"], 1):
            im = t5.rendern(satz, a["versatz"] + ids[d["seite"]], demo_vps(a, q, d))
            im.save(ziel / f"{a['k'].lower()}_{nr:02d}_{d['name']}.png")
            bilder.append((d["name"], im))
        if {d["seite"] for d in q["demo"]} != set(ids):
            raise ValueError("demo: nicht jede Seite hat ein Beispiel")
        t5.kontaktbogen(bilder, f"ESP-Satz T5 · Aussehen {a['k']}", ziel / f"kontaktbogen_{a['k']}.png")


def bauen(ziel: Path = ZIEL, header: Path | None = HEADER, cfg: dict | None = None, bilder: Path | None = VORSCHAU) -> dict:
    cfg = cfg or db.laden()
    b = satz_bauen(cfg)
    t5.schreiben(b, ziel)
    b["ordner"] = ziel / "DWIN_SET"
    if bilder:
        vorschau(b, bilder)
    if header:
        header.write_text(header_bauen(cfg, b["quelle"]), encoding="utf-8")
    return b


def main(ziel: Path | None = None, header: Path | None = None, ohne_header: bool = False) -> int:
    """Nach firmware/dwin/T5 mit Vorschau in docs/oberflaeche; mit --ziel Satz und Vorschau in diesen Ordner."""
    b = bauen(ziel or ZIEL, None if ohne_header else header or HEADER, bilder=ziel / "vorschau" if ziel else VORSCHAU)
    for k, s in b["belegung"].items():
        print(f"Aussehen {k}: Blöcke {s['von']}–{s['bis']}, {s['byte']} Byte, {s['icons']} Icons in {s['kacheln']} Kacheln")
    print(f"Elemente je Seite höchstens {max(b['elemente'].values())}, gesamt {sum(b['elemente'].values())}")
    print(f"DWIN_SET gesamt {sum(len(i) for i in b['dateien'].values())} Byte in {len(b['dateien'])} Dateien")
    return 0
