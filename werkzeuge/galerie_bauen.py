#!/usr/bin/env python3
"""Baut die Mock-Galerie aller Display- und Web-Seiten: docs/galerie/index.html.

    python3 werkzeuge/galerie_bauen.py              # Galerie aus vorhandenen Bildern bauen
    python3 werkzeuge/galerie_bauen.py --web demo3  # vorher Web-Screenshots der Einträge mit modus demo3
                                                    # (Simulator muss passend auf 127.0.0.1:8058 laufen,
                                                    #  z. B. sim.py --demo --stufe 3)

Quellen:
  firmware/display/bilder/*.png + szenen.json   Display (Kopflos-Modus der LVGL-Software)
  docs/galerie/web_seiten.json                  Liste der Web-Seiten mit Titel und Beschreibung
                                                ("abschnitt": "kern" = gehört in den Kerntest, nicht ins Web-Kapitel)
  docs/galerie/kerntest.json                    Vorher/Nachher-Paare zum Beweis „nur Daten nachtragen“
Ergebnis:
  docs/galerie/index.html + docs/galerie/bilder/{display,web_handy,web_desktop,kern}/*.png
"""
from __future__ import annotations

import html
import json
import shutil
import subprocess
import sys
import time
from pathlib import Path

WURZEL = Path(__file__).resolve().parent.parent
GAL = WURZEL / "docs" / "galerie"
DISPLAY_QUELLE = WURZEL / "firmware" / "display" / "bilder"
CHROME = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
import os
SIM = os.environ.get("GALERIE_SIM", "http://127.0.0.1:8058")


def lade_json(p: Path, standard):
    try:
        return json.loads(p.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return standard


def sim_post(pfad: str, koerper: dict) -> None:
    import urllib.request
    req = urllib.request.Request(SIM + pfad, data=json.dumps(koerper).encode(), method="POST",
                                 headers={"Content-Type": "application/json"})
    try:
        urllib.request.urlopen(req, timeout=5).read()
    except Exception as e:  # noqa: BLE001 – Galerie soll trotzdem weiterlaufen
        print(f"  Hinweis: POST {pfad} {koerper}: {e}")


def web_screenshots(seiten: list[dict], modus: str) -> None:
    # Chrome kopflos über das DevTools-Protokoll (werkzeuge/web_screenshot.mjs): echte Handy-Breite,
    # ganze Seitenhöhe, wartet fest statt auf Netzruhe (SSE bleibt offen).
    seiten = [s for s in seiten if s.get("modus", "demo3") == modus]
    arten = (("web_handy", "390", "844", "2", "1"), ("web_desktop", "1280", "800", "1", "0"))
    for art, *_ in arten:
        (GAL / "bilder" / art).mkdir(parents=True, exist_ok=True)
    for s in seiten:
        for v in s.get("vorher", []):
            sim_post(v["pfad"], v.get("koerper", {}))
        if s.get("warten_s"):
            time.sleep(s["warten_s"])
        for art, breite, hoehe, skal, mobil in arten:
            if art in s.get("ohne", []):
                continue
            datei = GAL / "bilder" / art / f"{s['datei']}.png"
            cmd = ["node", str(WURZEL / "werkzeuge" / "web_screenshot.mjs"), f"{SIM}/{s['pfad']}", str(datei),
                   breite, hoehe, skal, mobil, str(s.get("laden_ms", 4000))]
            r = subprocess.run(cmd, check=False, capture_output=True, text=True, timeout=90)
            print(("ok    " if r.returncode == 0 else "FEHLT ") + str(datei.relative_to(WURZEL)) + (" " + r.stderr.strip() if r.returncode else ""))


def karte(gruppe: str, i: int, bild: str, titel: str, text: str, breit: bool) -> str:
    return (f'<figure class="karte{" breit" if breit else ""}" id="{gruppe}-{i}">'
            f'<div class="rahmen"><img loading="lazy" src="{html.escape(bild)}" alt="{html.escape(titel)}"></div>'
            f'<figcaption><b>{html.escape(titel)}</b><span>{html.escape(text)}</span></figcaption></figure>')


def abschnitt(gid: str, titel: str, einleitung: str, eintraege: list[tuple[str, str, str]], breit: bool = False) -> str:
    if not eintraege:
        return (f'<section class="band" id="{gid}"><h2>{html.escape(titel)}</h2>'
                f'<p class="leer">Noch keine Bilder vorhanden.</p></section>')
    karten = "".join(karte(gid, i, b, t, x, breit) for i, (b, t, x) in enumerate(eintraege))
    index = "".join(f'<a href="#{gid}-{i}" data-ziel="{gid}-{i}">{html.escape(t)}</a>' for i, (_, t, _) in enumerate(eintraege))
    return (f'<section class="band" id="{gid}"><div class="kopf"><h2>{html.escape(titel)}</h2>'
            f'<p>{html.escape(einleitung)}</p></div>'
            f'<div class="index scroll">{index}</div>'
            f'<div class="leiste"><button class="zur" aria-label="zurück">‹</button>'
            f'<div class="karussell" tabindex="0">{karten}</div>'
            f'<button class="vor" aria-label="weiter">›</button></div></section>')


def kern_abschnitt(k: dict) -> str:
    if not k.get("paare"):
        return ""
    paare = []
    for i, pa in enumerate(k["paare"]):
        bilder = "".join(
            f'<div class="seite"><span class="marke{" neu" if art == "nachher" else ""}">{art}</span>'
            f'<div class="rahmen"><img loading="lazy" src="{html.escape(pa[art])}" alt="{html.escape(pa["titel"])} {art}"></div></div>'
            for art in ("vorher", "nachher") if (GAL / pa[art]).exists())
        paare.append(f'<figure class="paar" id="kern-{i}"><div class="zwei">{bilder}</div>'
                     f'<figcaption><b>{html.escape(pa["titel"])}</b><span>{html.escape(pa.get("text", ""))}</span></figcaption></figure>')
    return (f'<section class="band kern" id="kern"><div class="kopf"><h2>Kerntest: ein Wert nachgetragen</h2>'
            f'<p>{html.escape(k.get("einleitung", ""))}</p></div>'
            f'<pre class="diff">{html.escape(k.get("aenderung", ""))}</pre>'
            f'<div class="paare">{"".join(paare)}</div></section>')


def baue() -> None:
    (GAL / "bilder" / "display").mkdir(parents=True, exist_ok=True)
    # Display: Bilder übernehmen
    szenen = lade_json(DISPLAY_QUELLE / "szenen.json", [])
    if not szenen:
        szenen = [{"datei": p.name, "titel": p.stem, "beschreibung": ""} for p in sorted(DISPLAY_QUELLE.glob("*.png"))]
    disp = []
    for s in szenen:
        q = DISPLAY_QUELLE / s["datei"]
        if q.exists():
            shutil.copy2(q, GAL / "bilder" / "display" / q.name)
            disp.append((f"bilder/display/{q.name}", s.get("titel", q.stem), s.get("beschreibung", "")))
    seiten = lade_json(GAL / "web_seiten.json", [])
    handy, desktop = [], []
    for s in seiten:
        if s.get("abschnitt") == "kern":
            continue
        for liste, art in ((handy, "web_handy"), (desktop, "web_desktop")):
            p = GAL / "bilder" / art / f"{s['datei']}.png"
            if p.exists():
                liste.append((f"bilder/{art}/{p.name}", s["titel"], s.get("beschreibung", "")))
    offen = lade_json(GAL / "offen.json", [])
    offen_html = "".join(f"<li><b>{html.escape(o['punkt'])}</b> {html.escape(o['text'])}</li>" for o in offen)
    vorlage = (GAL / "vorlage.html").read_text(encoding="utf-8")
    seite = (vorlage
             .replace("<!--STAND-->", html.escape(time.strftime("%d.%m.%Y, %H:%M")))
             .replace("<!--ZAHLEN-->", f"{len(disp)} Display-Bilder · {len(handy)} Web-Seiten am Handy · {len(desktop)} am Desktop")
             .replace("<!--DISPLAY-->", abschnitt("display", "Eigenes Display", "320 × 480, Hochformat. Gerendert von der echten LVGL-Software im Kopflos-Modus. Werte aus dem Demo-Vertrag, wo nicht anders vermerkt.", disp))
             .replace("<!--HANDY-->", abschnitt("handy", "Web-Oberfläche am Handy", "390 px breit, so wie am iPhone. Gerendert aus dem Simulator von N.", handy))
             .replace("<!--DESKTOP-->", abschnitt("desktop", "Web-Oberfläche am Rechner", "1280 px breit, mit Seitenleiste.", desktop, breit=True))
             .replace("<!--KERN-->", kern_abschnitt(lade_json(GAL / "kerntest.json", {})))
             .replace("<!--OFFEN-->", offen_html))
    (GAL / "index.html").write_text(seite, encoding="utf-8")
    print(f"Galerie: {GAL.relative_to(WURZEL)}/index.html ({len(disp)} Display, {len(handy)} Handy, {len(desktop)} Desktop)")


if __name__ == "__main__":
    if "--web" in sys.argv:
        i = sys.argv.index("--web")
        web_screenshots(lade_json(GAL / "web_seiten.json", []), sys.argv[i + 1] if i + 1 < len(sys.argv) else "demo3")
    baue()
