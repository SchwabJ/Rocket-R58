#!/usr/bin/env python3
"""DWIN-Seite von N gegen protokoll/dwin.yaml prüfen.

Aufruf: dwin_pruefen.py [--chip t5] <dwin_test> <dwin.yaml> <protokoll.json> <protokoll_demo.json>
Mit --chip t5 gilt der Satz für den DWIN T5 (dwin_esp_t5.quelle(): Block t5 über dwin.yaml gelegt), und der Prüfling muss mit
CONFIG_N_DWIN_T5=1 übersetzt sein.

Liest die YAML selbst (nicht die erzeugten Header) und ruft den C-Prüfling dwin_test mit allen Tastencodes der YAML auf.
Jede Ausgabe von N an das DWIN wird streng zerlegt:
  - Rahmen 5A A5 <len> 82|83, Länge stimmt; T5L ohne CRC, T5 mit CRC16/Modbus;
  - geschrieben werden nur Feld-VPs, vp.taste (nur 0), system.seite_wechseln (5A01, Seiten-ID) und
    system.helligkeit (zwei Wörter, aktiv = Ruhe je 0–100, Ruhezeit > 0; T5: Stufe 0–63 und 00,
    dann 0000; mindestens hell und gedimmt kommen vor);
    gelesen nur vp.taste und system.seite_aktuell;
  - jeder Wert ist kleiner als die Icon-Zahl seines Satzes (gezählt wie dwin_bau.py: benannte Werte, dann Bereiche);
  - jede Seiten-ID der YAML wird in mindestens einem Szenario gesetzt, jedes Feld geschrieben;
  - jeder Tastencode der YAML gilt im Prüfling als behandelt;
  - der Zustand der Maschine zeigt die passende Zustandspille (Name des Werts in pille_l);
  - Kaffee mit Ton (Aussehen C): kaffee_ton_a/_b = Ton · Werte je Ton + kaffee_ist_a/_b, Glut genau bei Pille
    „heizt“ oder „fast“.
n_dwin.c greift auf Icons nur über die Namen im erzeugten Header zu; die Namen, die es braucht, prüft hier der Abschnitt NAMEN.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import yaml

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "dwin"))
import dwin_bau  # noqa: E402  (Werte je Satz genau wie beim Bau des DWIN-Projekts)
import dwin_esp_t5  # noqa: E402

# Zustand der Maschine → erlaubte Namen in pille_l (Phase „gruppe“ zeigt „Fast bereit“)
ZUSTAND_PILLE = {"aus": {"aus"}, "start": {"start"}, "standby": {"standby"}, "eco": {"eco"},
                 "aufheizen": {"heizt", "fast"}, "bereit": {"bereit", "fast"}, "bezug": {"bezug"},
                 "fehler": {"fehler"}, "unbekannt": {"unbekannt"}, "-": {"unbekannt"}}
# Namen, die n_dwin.c je Satz benutzt (DW_<SATZ>_<NAME>); fehlt einer, bricht schon der Build, hier steht es lesbar
NAMEN = {
    "pille_l": ["unbekannt", "start", "aus", "standby", "eco", "heizt", "fast", "bereit", "bezug", "fehler"],
    "pille_r": ["leer_grau", "leer_heizt", "leer_bereit", "leer_bezug", "leer_fehler", "min15", "min20", "min25",
                "min30", "ueber30"],
    "haupttaste": ["einschalten", "standby", "einschalten_aus", "standby_aus", "schaltet_ein", "geht_standby",
                   "gesperrt", "bedienung", "maschine_aus", "weg", "laeuft", "gescheitert"],
    "hinweis": ["leer", "bereich_kaffee", "bereich_dampf", "ausstehend", "gesperrt", "bedienung", "sicher",
                "maschine_aus", "weg", "laeuft", "gescheitert", "unbekannt", "spaeter"],
    "schalter": ["aus", "an", "unbekannt", "gesperrt"],
    "wartung": ["ok", "rueckspuelen", "filter", "entkalken", "strich", "festlegen"],
    "erledigt": ["leer", "frei", "aus"],
    "aussehen": ["a", "b", "c"],
    "urteil": ["leer", "im_ziel", "zu_kurz", "zu_lang", "ohne"],
    "urteil_gross": ["leer", "im_ziel", "zu_kurz", "zu_lang", "ohne"],
    "sb_hinweis": ["einschalten", "wecken"],
    "soll_skala": ["strich"],
    "ziel_marke": ["leer"],
}
# Dazu auf dem T5 (Seite „Shot-Ziel“, „zu lang“ in Rot)
NAMEN_T5 = {
    "hinweis": ["ziel_mit", "ziel_grenze", "ziel_app", "ziel_rezept"],
    "urteil": ["zu_lang_rot"],
    "urteil_gross": ["zu_lang_rot"],
    "ziel_zahl_a": ["leer"],
    "ziel_zahl_b": ["strich"],
}


def main(argv):
    t5 = argv[1:3] == ["--chip", "t5"]
    if t5:
        argv = argv[:1] + argv[3:]
    if len(argv) != 5:
        print(__doc__)
        return 2
    prog, yml, vertrag, demo = argv[1:5]
    with open(yml, encoding="utf-8") as f:
        cfg = yaml.safe_load(f)
    if t5:
        cfg = dwin_esp_t5.quelle(cfg)
    fehler = []

    saetze = cfg["iconsaetze"]

    anzahlen = {name: len(dwin_bau.satz_werte(cfg, satz)) for name, satz in saetze.items()}

    def anzahl(satz):
        return anzahlen[satz]

    for satz, namen in [*NAMEN.items(), *(NAMEN_T5.items() if t5 else ())]:
        ist = {w.get("name") for w in dwin_bau.satz_werte(cfg, saetze[satz])}
        fehlt = [n for n in namen if n not in ist]
        if fehlt:
            fehler.append(f"Satz {satz}: n_dwin.c braucht die Werte {fehlt}")
    pille = [w.get("name") for w in dwin_bau.satz_werte(cfg, saetze["pille_l"])]
    # Kaffee mit Ton: je Ton ein Block mit den Werten von ist_a bzw. ist_b
    je_ton = {"a": anzahl("ist_a"), "b": anzahl("ist_b")}
    glut = saetze["ist_ton_a"]["toene"].index("glut")
    if saetze["ist_ton_b"]["toene"] != saetze["ist_ton_a"]["toene"]:
        fehler.append("ist_ton_a und ist_ton_b haben verschiedene Töne")
    if anzahl("ist_ton_a") != len(saetze["ist_ton_a"]["toene"]) * je_ton["a"] or \
            anzahl("ist_ton_b") != len(saetze["ist_ton_b"]["toene"]) * je_ton["b"]:
        fehler.append("ist_ton_a/_b: je Ton genau die Werte von ist_a/_b")

    # Adressen aus der YAML
    feld_vp = {}
    adr = cfg["vp"]["felder_ab"]
    for feld in cfg["felder"]:
        for stelle in range(feld["stellen"]):
            feld_vp[adr] = (feld["name"], feld["satz"], stelle)
            adr += 1
    seiten = {s["id"]: s["name"] for s in cfg["seiten"]}
    # Seitensätze je Aussehen (dwin.yaml › aussehen): erlaubt ist Seite id im Satz A und versatz + id in jedem Satz,
    # der da ist. „gesetzt“ zählt die Seite im Satz (id), egal in welchem Satz.
    versaetze = [s["versatz"] for s in (cfg.get("aussehen") or {}).get("saetze", {"A": {"versatz": 0, "da": True}}).values()
                 if s.get("da")]
    im_satz = {v + sid: sid for v in versaetze for sid in seiten}
    tasten = {t["code"]: t["name"] for t in cfg["tasten"]}
    vp_taste = cfg["vp"]["taste"]
    seite_wechseln = cfg["system"]["seite_wechseln"]
    seite_aktuell = cfg["system"]["seite_aktuell"]
    vp_helligkeit = cfg["system"]["helligkeit"]
    hell_max = cfg["_t5"]["helligkeit_max"] if t5 else 100

    # Prüfling mit allen Tastencodes der YAML
    with tempfile.TemporaryDirectory() as tmp:
        aus = os.path.join(tmp, "dwin_aus.txt")
        env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0")
        r = subprocess.run([prog, vertrag, demo, aus] + [f"0x{c:04X}" for c in tasten], capture_output=True,
                           text=True, env=env)
        sys.stdout.write("".join(z + "\n" for z in r.stdout.splitlines() if not z.startswith("Szenario")))
        if r.returncode != 0:
            fehler.append(f"dwin_test endet mit {r.returncode}: {r.stderr.strip()[:300]}")
        try:
            with open(aus, encoding="utf-8") as f:
                zeilen = f.read().splitlines()
        except OSError:
            zeilen = []

    n_rahmen = n_woerter = n_ton = 0
    gesetzt, geschrieben, behandelt, helligkeiten = set(), set(), {}, set()
    stand = {}   # zuletzt geschriebener Wert je Feld (Stelle 0)
    szenario = "?"

    def falsch(text):
        if len(fehler) < 40:
            fehler.append(f"[{szenario}] {text}")

    for z in zeilen:
        art, _, rest = z.partition(" ")
        if art == "S":
            szenario = rest
        elif art == "T":
            code, status = rest.split()
            behandelt[int(code, 16)] = status
        elif art == "Z":
            zu, phase, icon = rest.split()
            ist = pille[int(icon)] if int(icon) < len(pille) else None
            if ist not in ZUSTAND_PILLE.get(zu, set()):
                falsch(f"Zustand {zu} (Phase {phase}) zeigt Pille „{ist}“, erwartet {sorted(ZUSTAND_PILLE.get(zu, []))}")
        elif art == "A":
            b = bytes(int(x, 16) for x in rest.split())
            i = 0
            while i < len(b):
                if len(b) - i < 4 or b[i] != 0x5A or b[i + 1] != 0xA5:
                    falsch(f"kein Rahmenkopf 5A A5 bei Byte {i}: {b[i:i + 8].hex(' ')}")
                    break
                ln = b[i + 2]
                fr = b[i:i + 3 + ln]
                if len(fr) != 3 + ln:
                    falsch(f"Rahmen zu kurz: {fr.hex(' ')}")
                    break
                roh = fr
                if t5:
                    if ln < 5 or dwin_bau.crc16_modbus(fr[3:-2]) != fr[-2] | fr[-1] << 8:
                        falsch(f"CRC falsch: {fr.hex(' ')}")
                        break
                    fr = fr[:-2]
                laenge = len(fr) - 3   # ohne CRC
                n_rahmen += 1
                cmd, a = fr[3], fr[4] << 8 | fr[5]
                if cmd == 0x82:
                    if laenge < 5 or (laenge - 3) % 2:
                        falsch(f"Schreibrahmen mit falscher Länge: {fr.hex(' ')}")
                    worte = [fr[6 + 2 * k] << 8 | fr[7 + 2 * k] for k in range((laenge - 3) // 2)]
                    if a == seite_wechseln:
                        if len(worte) != 2 or worte[0] != 0x5A01 or worte[1] not in im_satz:
                            falsch(f"Seitenwechsel ungültig: {fr.hex(' ')}")
                        else:
                            gesetzt.add(im_satz[worte[1]])
                    elif a == vp_taste:
                        if worte != [0]:
                            falsch(f"VP taste nur auf 0 setzen: {fr.hex(' ')}")
                    elif a == vp_helligkeit:
                        aktiv, ruhe = (worte[0] >> 8, worte[0] & 0xFF) if worte else (-1, -1)
                        if t5:
                            if len(worte) != 2 or not 0 <= aktiv <= hell_max or ruhe or worte[1]:
                                falsch(f"Helligkeit ungültig (Stufe 0–{hell_max} und 00, dann 0000): {fr.hex(' ')}")
                            else:
                                helligkeiten.add(aktiv)
                        elif len(worte) != 2 or not 0 <= aktiv <= 100 or ruhe != aktiv or worte[1] == 0:
                            falsch(f"Helligkeit ungültig (2 Wörter, aktiv = Ruhe 0–100, Ruhezeit > 0): {fr.hex(' ')}")
                        else:
                            helligkeiten.add(aktiv)
                    else:
                        for k, w in enumerate(worte):
                            n_woerter += 1
                            f = feld_vp.get(a + k)
                            if not f:
                                falsch(f"VP 0x{a + k:04X} gibt es im DWIN-Projekt nicht")
                                continue
                            name, satz, stelle = f
                            geschrieben.add(name)
                            stand[name] = w
                            if w >= anzahl(satz):
                                falsch(f"{name}[{stelle}] = {w}, Satz {satz} hat nur {anzahl(satz)} Icons")
                        ton_felder = ("pille_l", "kaffee_ist_a", "kaffee_ist_b", "kaffee_ton_a", "kaffee_ton_b")
                        if all(n in stand for n in ton_felder):
                            n_ton += 1
                            heizt = stand["pille_l"] < len(pille) and pille[stand["pille_l"]] in ("heizt", "fast")
                            soll = glut if heizt else 1 - glut
                            erwartet = (soll * je_ton["a"] + stand["kaffee_ist_a"],
                                        soll * je_ton["b"] + stand["kaffee_ist_b"])
                            if (stand["kaffee_ton_a"], stand["kaffee_ton_b"]) != erwartet:
                                falsch(f"Kaffee mit Ton passt nicht: Pille {stand['pille_l']}, ist "
                                       f"{stand['kaffee_ist_a']}/{stand['kaffee_ist_b']}, Ton "
                                       f"{stand['kaffee_ton_a']}/{stand['kaffee_ton_b']}")
                elif cmd == 0x83:
                    if laenge != 4 or a not in (vp_taste, seite_aktuell) or fr[6] != 1:
                        falsch(f"Leserahmen unzulässig: {fr.hex(' ')}")
                else:
                    falsch(f"Befehl 0x{cmd:02X} unzulässig: {fr.hex(' ')}")
                i += len(roh)

    for sid, name in sorted(seiten.items()):
        if sid not in gesetzt:
            fehler.append(f"Seite {sid} ({name}) setzt N in keinem Szenario")
    for f in cfg["felder"]:
        if f["name"] not in geschrieben:
            fehler.append(f"Feld {f['name']} schreibt N nie")
    if not n_ton:
        fehler.append("Kaffee mit Ton: nie geprüft (Felder nicht geschrieben)")
    if len(helligkeiten) < 2:
        fehler.append(f"Helligkeit: nur {sorted(helligkeiten)} geschrieben, erwartet hell und gedimmt")
    for code, name in sorted(tasten.items()):
        if behandelt.get(code) != "behandelt":
            fehler.append(f"Taste {name} (0x{code:04X}) behandelt N nicht ({behandelt.get(code, 'fehlt')})")

    print(f"DWIN {'T5' if t5 else 'T5L'} gegen dwin.yaml: {n_rahmen} Rahmen, {n_woerter} Feldwerte, Seiten {sorted(gesetzt)}, "
          f"Helligkeit {sorted(helligkeiten)}, "
          f"{sum(1 for s in behandelt.values() if s == 'behandelt')}/{len(tasten)} Tasten behandelt")
    for t in fehler:
        print("  FEHLER", t)
    print("DWIN-Prüfung:", "FEHLER" if fehler else "ok")
    return 1 if fehler else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
