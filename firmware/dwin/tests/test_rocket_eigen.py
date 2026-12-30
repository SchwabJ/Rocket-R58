"""Satz für die eigene Software der Originalplatine (protokoll/dwin_rocket_eigen.yaml, rocket/B_T5_eigen).

    python3 -m unittest test_rocket_eigen        (in firmware/dwin/tests)

  - eins zu eins: Jede Seite aus B_T5 zeigt bei jedem Wert jeder VP dieselben Pixel, neu sind nur die beiden Zeichen im Kopf
    des Menüs und die OK-Taste auf den Fehlerseiten (Menü 4 und die Seiten 31–34 „Anzeigen“ haben eigene Tests)
  - Prüfer ohne Fehler, auch gegen den Kern des Mainboards, und zu jeder Regel eine Probe, die rot wird
  - QR-Codes: gleich wie firmware/n/web/qr.js und aus dem fertigen Seitenbild zurückgelesen
  - Fehlertexte wie firmware/n/components/n_kern/src/n_fehler_hilfe.c
Quellen anderer Zweige (n_fehler_hilfe.c, n_anzeige.h) fehlen vielleicht in diesem Stand, dann wird der Test übersprungen.
ROCKET_WURZEL=<Checkout> liest Kern, ESP und Fehlertexte von dort.
"""
from __future__ import annotations

import copy
import io
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from PIL import Image, ImageChops

HIER = Path(__file__).resolve().parent
sys.path.insert(0, str(HIER.parent))

import dwin_bau  # noqa: E402
import dwin_pruef  # noqa: E402
import dwin_rocket_bau as rb  # noqa: E402
import dwin_t5  # noqa: E402
import glyphen  # noqa: E402
import seitenbild  # noqa: E402

QUELLE = rb.PROJEKT / "protokoll" / "dwin_rocket_eigen.yaml"
WURZEL = Path(os.environ.get("ROCKET_WURZEL") or rb.PROJEKT)
GELIEFERT = HIER.parent / "rocket" / "B_T5_eigen" / "DWIN_SET"
VORLAGE = HIER.parent / "rocket" / "B_T5" / "DWIN_SET"
BRAUCHT_VORLAGE = unittest.skipUnless(VORLAGE.is_dir(), "der Vergleichssatz B_T5 liegt nicht bei")
S_FEST = (214, 155, 235, 179)      # das „s“ hinter der großen Zeit auf 3
OK_TASTE = (58, 340, 262, 400)     # Taste 60…259 × 342…397, dazu 2 px Kantenglättung rundum
# Seiten aus B_T5, auf denen absichtlich etwas anders ist (test_eins_zu_eins_wie_b_t5): das Shot-Ziel auf 3 und 99. Nur
# die Elemente dieser VPs dürfen in diesen Kästen abweichen, das Grundbild und alles andere nicht
GEWOLLT = {3: ((12, 194, 310, 366), (0x1100, 0x6000, 0x6001))}


def qr_lesen(m: list[list[bool]]) -> str:
    """Text eines QR-Codes Version 2, Fehlerkorrektur M, Byte-Modus (ISO/IEC 18004): Formatfeld, Maske, Datenworte in
    Schlangenlinie. Ein Block mit 28 Datenworten, deshalb keine Verschachtelung. Fehler werden nicht korrigiert."""
    n = 25
    assert len(m) == n and all(len(z) == n for z in m)
    fmt = [m[8][i] for i in (0, 1, 2, 3, 4, 5, 7, 8)] + [m[i][8] for i in (7, 5, 4, 3, 2, 1, 0)]
    wert = int("".join("1" if b else "0" for b in fmt), 2) ^ 0b101010000010010
    assert wert >> 13 == 0, "nicht Fehlerkorrektur M"
    maske = [lambda y, x: (y + x) % 2 == 0, lambda y, x: y % 2 == 0, lambda y, x: x % 3 == 0, lambda y, x: (y + x) % 3 == 0,
             lambda y, x: (y // 2 + x // 3) % 2 == 0, lambda y, x: y * x % 2 + y * x % 3 == 0,
             lambda y, x: (y * x % 2 + y * x % 3) % 2 == 0, lambda y, x: ((y + x) % 2 + y * x % 3) % 2 == 0][wert >> 10 & 7]

    def belegt(y: int, x: int) -> bool:
        ecken = (y < 9 and x < 9) or (y < 9 and x >= n - 8) or (y >= n - 8 and x < 9)
        return ecken or y == 6 or x == 6 or (16 <= y <= 20 and 16 <= x <= 20)
    bits, hoch = [], True
    for rechts in (24, 22, 20, 18, 16, 14, 12, 10, 8, 5, 3, 1):
        for y in (range(n - 1, -1, -1) if hoch else range(n)):
            bits += [m[y][x] ^ maske(y, x) for x in (rechts, rechts - 1) if not belegt(y, x)]
        hoch = not hoch
    worte = [int("".join("1" if b else "0" for b in bits[i:i + 8]), 2) for i in range(0, 8 * 28, 8)]
    strom = "".join(f"{w:08b}" for w in worte)
    assert strom[:4] == "0100", "nicht Byte-Modus"
    laenge = int(strom[4:12], 2)
    return bytes(int(strom[12 + 8 * i:20 + 8 * i], 2) for i in range(laenge)).decode()


class RocketEigen(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.r = dwin_bau.laden(QUELLE)
        cls.b = rb.t5_bauen("B", 0, Path(cls.tmp.name) / "eigen", QUELLE, vorschau=False)
        cls.dset = Path(cls.tmp.name) / "eigen" / "DWIN_SET"
        cls.satz = rb.t5_satz_lesen(cls.dset)
        cls.kern = dwin_pruef.kern_lesen(WURZEL)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    # ------------------------------------------------------------ Satz
    def test_pruefer_ohne_fehler(self):
        for dset in (self.dset, GELIEFERT):
            p = dwin_pruef.pruefen(dset, QUELLE, wurzel=WURZEL)
            self.assertEqual(p.fehler, [], dset)

    def test_geliefert_ist_aktuell(self):
        self.assertEqual(sorted(f.name for f in GELIEFERT.iterdir()), sorted(f.name for f in self.dset.iterdir()))
        for f in self.dset.iterdir():
            self.assertEqual(f.read_bytes(), (GELIEFERT / f.name).read_bytes(),
                             f"{f.name}: dwin_bau.py --quelle protokoll/dwin_rocket_eigen.yaml --chip t5 neu laufen lassen")

    def test_beide_leser_gleich(self):
        self.assertEqual(self.r, dwin_pruef.yaml_lesen(QUELLE))

    @BRAUCHT_VORLAGE
    def test_eins_zu_eins_wie_b_t5(self):
        alt = rb.t5_satz_lesen(VORLAGE)
        neu_ids = {s["id"] for s in self.r["t5"]["galerie"]["seiten"]} - {s["id"] for s in dwin_bau.laden(rb.QUELLE)["t5"]["galerie"]["seiten"]}
        self.assertEqual(neu_ids, {25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 51, 52, 53, 54, 55, 56, 57, 58, 59, 88, 60, 81, *(60 + n for n in self.kern["fehler"] if n != 12)})
        # wie im Prüfer: was weder B_T5 noch der Zusatz belegt, ist Auffangseite
        belegt = {s["id"] for s in [*self.r["seiten"], *self.r["t5"]["galerie"]["seiten"]]}
        verglichen = 0
        # 99 rückt zusammen für die Zeile „Ende des Bezugs“ (test_ende_des_bezugs), das „s“ auf 3 steht jetzt im Seitenbild statt in einem
        # Icon (test_bezug_ohne_waage_unveraendert). 4 hat andere Zeilen (test_menue_*), 5–7 Pfeil und Titel statt Leiste (test_heizkessel_nur_verschoben), 54 ist hier eine Frage.
        # 2 ist für die großen Tasten zusammengerückt (test_hauptseite_*)
        for sid in sorted(set(range(100)) - neu_ids - {2, 4, 5, 6, 7, 54, 99}):
            darf = OK_TASTE if sid not in belegt else {3: S_FEST}.get(sid)
            if sid in glyphen.QUELLSEITEN:             # tragen Leisten und Tasten zum Kopieren, gezeigt werden sie nie (test_glyphen)
                self.assertNotIn(sid, belegt)
                continue

            def gleich(a: Image.Image, b: Image.Image, was):
                diff = ImageChops.difference(a, b)
                if darf:
                    diff.paste((0, 0, 0), darf)
                self.assertIsNone(diff.getbbox(), (sid, was))
            # Gewollt anders, nur in diesen Kästen: ein Shot-Ziel für Display, App und Rezept (auf 3
            # vom ESP statt 25–30 fest im Display). Die Leiste der Hauptseite mit der Taste „Shots“ steht in eigenen VPs
            kasten, anders = GEWOLLT.get(sid, (None, ()))

            def ohne(im: Image.Image, vp: int) -> Image.Image:
                if vp not in anders:
                    return im
                im = im.copy()
                im.paste((0, 0, 0), kasten)
                return im
            gleich(alt["seitenbilder"][sid], self.satz["seitenbilder"][sid], "Grund")
            je_vp: dict[int, set] = {}
            for satz in (alt, self.satz):
                for el in satz["elemente"].get(sid, []):
                    if el["typ"] == 0x21:               # Basisgrafik (die Leiste): nur eigene, hat keine Werte (test_glyphen)
                        continue
                    je_vp.setdefault(el["vp"], set()).update(range(el["v_min"], el["v_max"] + 1))
            for vp, werte in je_vp.items():
                # Mühle, Waage, Durchwärmen, Countdown und Shot-Ziel: nur eigene
                if vp in (0x303D, 0x305A, *range(0x3041, 0x3047), 0x3120, 0x3121, 0x3122, *range(0x39F0, 0x39F6)):
                    continue
                # nur die Elemente dieser VP auf dem Grund: Elemente verschiedener VPs überdecken sich nicht (Prüfer)
                nur = [{**s, "elemente": {sid: [e for e in s["elemente"].get(sid, []) if e["vp"] == vp]}} for s in (alt, self.satz)]
                for w in sorted(werte):
                    bilder = [rb.rendern(x, sid, {vp: w}) for x in nur]
                    # Gewollt anders: das Textfeld „Bereich …“ unter dem Kaffee-Soll, 40–100 statt 40–98
                    for e in self.b["liste"]:
                        if (e["seite"], e["vp"], e["satz"]) == (sid, vp, "g_bereich_kaffee"):
                            bw, bh = self.b["cfg"]["iconsaetze"][e["satz"]]["zelle"]
                            for bild in bilder:
                                bild.paste((0, 0, 0), (e["x"], e["y"], e["x"] + bw, e["y"] + bh))
                    # ebenso der Balken darüber: voll erst bei 100 °C (test_kaffee_balken_bis_100)
                    if vp == 0x1103 and sid in (5, 6):
                        for bild in bilder:
                            bild.paste((0, 0, 0), (28, 206, 292, 230))
                    gleich(ohne(bilder[0], vp), ohne(bilder[1], vp), (hex(vp), w))
                    verglichen += 1
        self.assertGreater(verglichen, 3000)
        # Startwerte gleich, neu ist keiner; Tasten von B_T5 alle noch da
        # Dazu kommt nur die Kennung, an der der ESP seinen Satz erkennt (test_kennung). Sie steht in VPs, die kein Element und keine Taste nutzt
        vp = seitenbild.VP_KENNUNG * 2
        self.assertEqual(alt["c22"][vp:vp + 4], bytes(4))
        self.assertEqual(self.satz["c22"][vp:vp + 4], self.b["kennung"].to_bytes(4, "big"))
        # und die Ziffern des Shot-Ziels, solange kein ESP schreibt: 25 und 30 (je Ziffer + 1), sonst stünde dort nichts
        neu_c22 = bytearray(self.satz["c22"])
        ziel = 0x39F2 * 2
        self.assertEqual(bytes(neu_c22[ziel:ziel + 8]), b"".join(w.to_bytes(2, "big") for w in (3, 6, 4, 1)))
        neu_c22[ziel:ziel + 8] = bytes(8)
        neu_c22[vp:vp + 4] = bytes(4)
        self.assertEqual(alt["c22"], bytes(neu_c22))
        self.assertFalse({seitenbild.VP_KENNUNG, seitenbild.VP_KENNUNG + 1} & {e["vp"] for els in self.satz["elemente"].values() for e in els})
        tasten = [{tuple(sorted(t.items(), key=str)) for t in s["tasten"] if t["seite"] not in neu_ids | {4, 5, 6, 7, 54}} for s in (alt, self.satz)]
        # Seite 2: Ein/Aus ist schmaler (daneben liegt die Mühle), Soll und Menü rücken für „Shots“ zusammen. Seite 99 ist
        # jetzt „Rezept“: sieben Zeilen, je − und + an den ESP (228–241), jede Fläche mindestens 48 hoch und 80 breit, keine
        # überlappt; der Pfeil führt zum Rezept (31) zurück statt ins Menü
        ersetzt = {t for t in tasten[0] - tasten[1] if (dict(t)["seite"], dict(t)["code"]) in ((2, 10), (2, 1), (2, 2), (2, 4), (99, 1), (99, -1), (99, 4))}
        self.assertEqual(len(ersetzt), 10)                     # die Fläche des Kaffee-Solls ist zweigeteilt, rechts oben liegt „Aufheizen“ (104)
        rechtecke = {t["code"]: tuple(t["rechteck"]) for t in self.satz["tasten"] if t["seite"] == 99 and t["code"] >= 200}
        self.assertEqual(rechtecke, {228 + 2 * z + p: (228 if p else 136, 96 + 48 * z, 319 if p else 227, 143 + 48 * z) for z in range(7) for p in (0, 1)})
        self.assertLessEqual(tasten[0] - ersetzt, tasten[1])
        dazu = {(dict(t)["seite"], dict(t)["code"]) for t in tasten[1] - tasten[0]}
        self.assertEqual(dazu, {(2, 10), (2, 242), (2, 104), (2, 2), (2, 103), (2, 144), (2, 145), (2, 1), (2, 4), (2, 180)} | {(99, c) for c in (31, 58, *range(228, 242))} | {(3, c) for c in (216, 217, 218)} | {(s, 32) for s in (10, 18, 19, 20)} | {(s, 48) for s in range(100) if s not in belegt})

    # ------------------------------------------------------------ Eine Regel für alle Seiten („da fehlt noch Continuity“)
    def test_pfeil_titel_keine_leiste(self):
        """Die Leiste gibt es nur auf der Hauptseite. Jede andere Seite hat oben links den Pfeil und oben mittig den Titel, unten keine
        Leiste und oben keine Uhr. Ausnahmen nur hier, mit Grund"""
        ohne_pfeil = {0: "Start", 1: "Standby", 2: "Hauptseite", 3: "Bezug", 8: "„Kopiert“, geht von selbst", 38: "Tastensperre: Ausweg ist dreimal tippen",
                      54: "Frage mit Ja und Nein", 88: "Update, danach antwortet niemand"}
        ohne_titel = {23: "Rockets Seitenmenü, der Kern zeigt es nie", 60: "Einrichtung offen", 81: "Einrichtung offen"}
        belegt = {s["id"] for s in [*self.r["seiten"], *self.r["t5"]["galerie"]["seiten"]]}
        stoerung = {60 + n for n in self.kern["fehler"]}
        self.assertNotIn("23", re.findall(r"gehe\((\w+)\)", (WURZEL / "firmware/original/kern/or_anzeige.c").read_text()))
        pfeil = self.satz["seitenbilder"][11].crop((0, 0, 50, 63))
        geprueft = 0
        for sid in range(100):
            im = self.satz["seitenbilder"][sid]
            if sid != 2:
                kante = im.crop((0, 412, 320, 480)).convert("L")
                zeile = [list(kante.crop((0, y, 320, y + 1)).getdata()) for y in range(68)]
                linie = [y for y in range(1, 68) if min(b - a for a, b in zip(zeile[y - 1], zeile[y])) >= 4]      # heller über die ganze Breite
                self.assertEqual(linie, [], (sid, "Trennlinie einer Leiste"))
            if sid not in (1, 2):               # Standby glüht unten
                self.assertLess(max(abs(a - b) for a, b in zip(im.getpixel((1, 478)), im.getpixel((1, 410)))), 9, (sid, "Grund einer Leiste"))
            if sid in ohne_pfeil or sid in glyphen.QUELLSEITEN:        # Quellseiten zeigt nie jemand
                continue
            tasten = [(tuple(t["rechteck"])) for t in self.satz["tasten"] if t["seite"] == sid and t["rechteck"][1] < 64]
            self.assertIn((0, 0, 99, 63), tasten, (sid, "Pfeiltaste"))
            self.assertFalse(any(r != (0, 0, 99, 63) and r[0] < 100 for r in tasten), (sid, "zweite Taste am Pfeil", tasten))
            if im.getpixel((2, 2)) == self.satz["seitenbilder"][11].getpixel((2, 2)):       # auf Rot (Störung) ist nur der Grund anders
                self.assertIsNone(ImageChops.difference(im.crop((0, 0, 50, 63)), pfeil).getbbox(), (sid, "Pfeil"))
            self.assertFalse({e["vp"] for e in self.satz["elemente"].get(sid, []) if e["typ"] == 0 and e["y"] < 40} & {0x1019, 0x101A}, (sid, "Uhr"))
            if sid in ohne_titel or sid in stoerung or sid not in belegt:
                continue
            for sprache in range(5):
                kopf = rb.rendern(self.satz, sid, {0x1100: sprache}).crop((50, 18, 226 if sid in (4, 10, 18, 19, 20) else 300, 50))
                tinte = ImageChops.difference(kopf, Image.new("RGB", kopf.size, kopf.getpixel((0, 0)))).convert("L").point(lambda v: 255 * (v > 40)).getbbox()
                self.assertIsNotNone(tinte, (sid, sprache, "Titel fehlt"))
                self.assertAlmostEqual(50 + (tinte[0] + tinte[2]) / 2, 160, delta=3, msg=(sid, sprache, "Titel"))
            geprueft += 1
        self.assertGreater(geprueft, 30)

    @BRAUCHT_VORLAGE
    def test_heizkessel_nur_verschoben(self):
        """5–7: dieselben Werte und Tasten wie in B_T5, die Schalter nur an anderer Höhe. Weg sind Uhr und Leiste samt „Menü“ """
        alt = rb.t5_satz_lesen(VORLAGE)
        weg = {0x1105: 48, 0x1010: (32, 48)}
        for sid in (5, 6, 7):
            self.assertGreaterEqual(min(t["rechteck"][1] for t in self.satz["tasten"] if t["seite"] == sid and t["code"] != 47), 64, sid)
            je = [{} for _ in range(2)]
            for d, satz in zip(je, (alt, self.satz)):
                for e in satz["elemente"][sid]:
                    if e["vp"] != 0x1100:
                        d.setdefault(e["vp"], []).append((e["x"], e["y"], satz["icons"][e["lib"]][e["icon_min"]].size))
            self.assertEqual(set(je[0]) - set(je[1]), {0x1019, 0x101A}, sid)
            self.assertLessEqual(set(je[1]), set(je[0]), sid)
            for vp, d in weg.items():
                if vp not in je[1]:
                    continue
                orte = [{(x, g): y for x, y, g in j[vp]} for j in je]
                self.assertEqual(set(orte[0]), set(orte[1]), (sid, hex(vp)))
                for k, y in orte[0].items():
                    self.assertIn(orte[1][k] - y, d if isinstance(d, tuple) else (d,), (sid, hex(vp), k))
            codes = [{t["code"]: tuple(t["rechteck"]) for t in satz["tasten"] if t["seite"] == sid and t["vp"] == 0x1000} for satz in (alt, self.satz)]
            self.assertEqual(set(codes[0]), set(codes[1]), sid)
            self.assertEqual((codes[0][47], codes[1][47]), ((0, 416, 105, 479), (0, 0, 99, 63)))
            self.assertEqual({t["code"] for t in alt["tasten"] if t["seite"] == sid and t["vp"] != 0x1000}, {4})      # „Menü“ in der Leiste
            self.assertFalse([t for t in self.satz["tasten"] if t["seite"] == sid and t["vp"] != 0x1000])

    def test_kein_ausweg_fehlt(self):
        for sid in {s["id"] for s in self.b["r"]["seiten"]} - {0, 3, 8, 88}:
            self.assertTrue(any(t["seite"] == sid for t in self.satz["tasten"]), sid)

    # ------------------------------------------------------------ Felder des ESP
    def test_zahlen_mit_punkten(self):
        kette = {k["name"]: k for k in self.r["eigen"]["ketten"]}
        # Beispiel aus n_anzeige.h: „10.0.0.5“ = 6, 11, 17, 27, 33, 43, 49, 50, 0 …
        self.assertEqual([rb.kette_worte(kette["adresse"], "10.0.0.5").get(0x3000 + i, 0) for i in range(9)], [6, 11, 17, 27, 33, 43, 49, 50, 0])
        ink = dwin_bau.farbe(self.b["cfg"], "grund")
        for name, seite, texte in (("adresse", 25, ("1.1.1.1", "192.168.178.45", "255.255.255.255", "10.0.0.5")),
                                   ("version_platine", 53, ("1.0", "12.10", "255.255")), ("version_modul", 53, ("0.1.0", "10.20.30"))):
            k = kette[name]
            leer = rb.rendern(self.satz, seite, {})
            for t in texte:
                bild = rb.rendern(self.satz, seite, rb.kette_worte(k, t))
                box = ImageChops.difference(leer, bild).getbbox()
                breit = sum(5 if c == "." else 11 for c in t)
                self.assertGreaterEqual(box[0], k["rechts"] - breit, t)
                self.assertLessEqual(box[2], k["rechts"], t)
                self.assertGreater(box[2] - box[0], breit - 14, t)
        self.assertEqual(rb.auf_565(Image.new("RGB", (1, 1), ink)).getpixel((0, 0)), leer.getpixel((1, 100)))

    def test_leer_ohne_esp(self):
        # Vor der ersten Nachricht des ESP steht nichts Falsches: 0 zeigt kein Bild, auch nicht „0“ oder einen Balken
        for vp in (*range(0x3000, 0x3015), *range(0x3020, 0x3030), *range(0x3031, 0x303C), *range(0x3041, 0x304C),
                   *range(0x3051, 0x3054), *range(0x3818, 0x3824), *range(0x383D, 0x3848)):   # Auswahlen (0x303E, 0x3055): leere Kreise bei 0
            if vp != 0x3014:
                self.assertFalse(any(e["vp"] == vp and e["v_min"] <= 0 for els in self.satz["elemente"].values() for e in els), hex(vp))
        self.assertEqual({rb.anfangswert(self.satz, vp) for vp in (*range(0x3000, 0x3059), *range(0x3800, 0x3849))}, {0})

    def test_empfang_und_fehlernummer_verschieden(self):
        for seite, vp, werte in ((25, 0x3014, range(5)), (53, 0x3030, range(32)), (53, 0x303C, range(2)), (27, 0x3010, range(17))):
            self.assertEqual(len({rb.rendern(self.satz, seite, {vp: w}).tobytes() for w in werte}), len(werte), hex(vp))

    # ------------------------------------------------------------ QR
    def matrix(self, sid: int, y: int) -> list[list[bool]]:
        im = self.satz["seitenbilder"][sid]
        dunkel = rb.auf_565(Image.new("RGB", (1, 1), dwin_bau.farbe(self.b["cfg"], "grund"))).getpixel((0, 0))
        hell = rb.auf_565(Image.new("RGB", (1, 1), dwin_bau.farbe(self.b["cfg"], "text"))).getpixel((0, 0))
        # vier Module Ruhezone rundum, jedes Modul 6 × 6 gleiche Pixel
        ruhe = im.crop((85 - 24, y - 24, 85 + 174, y + 174))
        ruhe.paste(hell, (24, 24, 174, 174))
        ruhe.paste(hell, (0, 0, 20, 20)), ruhe.paste(hell, (178, 0, 198, 20))          # runde Ecken der Karte
        ruhe.paste(hell, (0, 178, 20, 198)), ruhe.paste(hell, (178, 178, 198, 198))

        # RGB565 mit Dithering und ein Pixel Kantensaum vom Verkleinern: bis 40 Stufen um die Farbe zählt als dieselbe
        # (hell und dunkel liegen über 200 auseinander)
        def nah(f: tuple, soll: tuple) -> bool:
            return max(abs(a - b) for a, b in zip(f, soll)) <= 40
        self.assertEqual([f for f in set(ruhe.getdata()) if not nah(f, hell)], [])
        erg = []
        for j in range(25):
            erg.append([])
            for i in range(25):
                f = set(im.crop((85 + 6 * i, y + 6 * j, 91 + 6 * i, y + 6 + 6 * j)).getdata())
                dunkle, helle = all(nah(p, dunkel) for p in f), all(nah(p, hell) for p in f)
                self.assertNotEqual(dunkle, helle, (i, j, f))
                erg[-1].append(dunkle)
        return erg

    def test_qr_aus_dem_seitenbild_gelesen(self):
        self.assertEqual(qr_lesen(self.matrix(25, 101)), "http://rocket.local")

    @unittest.skipUnless(shutil.which("node"), "node fehlt")
    def test_qr_wie_im_web(self):
        for name, q in self.r["eigen"]["qr"].items():
            js = (f"import {{ qrMatrix }} from {str(rb.PROJEKT / 'firmware/n/web/qr.js')!r};"
                  f"console.log(qrMatrix({q['text']!r}, {{ecc: 'M'}}).module.map(z => z.map(b => b ? '#' : '.').join('')).join('\\n'))")
            aus = subprocess.run(["node", "--input-type=module", "-e", js], capture_output=True, text=True, check=True).stdout
            self.assertEqual(aus.split(), q["matrix"], name)

    def test_adressen_wie_die_firmware(self):
        sdk = (rb.PROJEKT / "firmware/n/sdkconfig.defaults").read_text(encoding="utf-8") if (rb.PROJEKT / "firmware/n/sdkconfig.defaults").is_file() else ""
        kconfig = "\n".join(f.read_text(encoding="utf-8") for f in (rb.PROJEKT / "firmware/n").glob("**/Kconfig.projbuild"))
        m = re.search(r'CONFIG_N_HOSTNAME="(\w+)"', sdk) or re.search(r'config N_HOSTNAME\b.*?default "(\w+)"', kconfig, re.S)
        self.assertEqual(m.group(1), "rocket")

    # ------------------------------------------------------------ Texte
    def test_fehlertexte_wie_im_web(self):
        pfad = WURZEL / "firmware/n/components/n_kern/src/n_fehler_hilfe.c"
        if not pfad.is_file():
            self.skipTest("n_fehler_hilfe.c fehlt in diesem Stand")
        c = pfad.read_text(encoding="utf-8")
        texte = {}
        for eintrag in re.split(r"\n    \{\n", c):
            m = re.search(r"\.nr = (RR_F_\w+),", eintrag)
            if m and ".titel" in eintrag:
                texte[self.kern["nummern"][m.group(1)]] = [re.findall(r'"([^"]*)"', re.search(rf"\.{k} = \{{(.*?)\}},", eintrag, re.S).group(1))
                                                           for k in ("titel", "handlung")]
        seiten = {s["id"]: s for s in self.r["t5"]["galerie"]["seiten"]}
        for n in self.kern["fehler"] - {12}:
            s = seiten[60 + n]
            if s.get("meldung"):
                ist = [s["meldung"]["titel"]["de"], s["meldung"]["tun"]["de"]]
            else:
                t = [o["text"] for o in s["elemente"] if "text" in o]
                ist = [t[:2], t[2:3]]
            self.assertEqual(ist, texte[n], n)

    def test_seite_60_und_81_gleich(self):
        for v in range(5):
            self.assertEqual(*(rb.rendern(self.satz, s, {0x1100: v}).tobytes() for s in (60, 81)))
        self.assertEqual(*({(t["vp"], t["code"], t["rechteck"]) for t in self.satz["tasten"] if t["seite"] == s} for s in (60, 81)))

    # ------------------------------------------------------------ Dampfkessel aus, Frage auf 54
    ZEILE = (17, 306, 222, 332)     # Soll-Zeile: bei Dampf aus leer
    SCHILD = (97, 208, 224, 234)    # Schild „AUS“ rechts neben „DAMPF“, links der Dampf-Säule (ab x 228)

    def haupt(self, sprache: int = 2, **werte) -> Image.Image:
        vps = {0x1100: sprache, 0x1010: 0, 0x1012: 1124, 0x1104: 123, 0x1105: 1}
        vps.update({int(k[1:], 16): v for k, v in werte.items()})
        return rb.rendern(self.satz, 2, vps)

    def inhalt(self, im: Image.Image, box: tuple, ab: int = 0) -> tuple | None:
        """Umriss von allem, was in box nicht Grund ist; ab > 0 übergeht den kaum sichtbaren Saum der Kantenglättung."""
        a = im.crop(box)
        d = ImageChops.difference(a, Image.new("RGB", a.size, im.getpixel((5, 300))))
        return d.point(lambda v: 255 if v > ab else 0).getbbox()

    def test_dampf_an_zeigt_soll_und_kein_schild(self):
        for v in range(5):
            im = self.haupt(v)
            self.assertIsNone(self.inhalt(im, self.SCHILD), v)
            self.assertIsNotNone(self.inhalt(im, (17, 306, 67, 330)), v)                          # „Soll“
            self.assertNotEqual(im.tobytes(), self.haupt(v, x1104=124).tobytes(), v)

    def test_dampf_aus_zeigt_schild_und_leere_zeile(self):
        schilder, abstaende = set(), []
        for v in range(5):
            im = self.haupt(v, x1105=0, x1104=0)
            for soll in (123, 110, 126, 250):                     # alte Hauptplatine schickt den Sollwert weiter
                self.assertEqual(im.tobytes(), self.haupt(v, x1105=0, x1104=soll).tobytes(), (v, soll))
            self.assertIsNone(self.inhalt(im, self.ZEILE), v)
            box = self.inhalt(im, self.SCHILD, 16)
            self.assertIsNotNone(box, v)
            self.assertIn(box[0] + self.SCHILD[0], (98, 99, 100), v)                    # feste linke Kante
            self.assertIn(box[3] - box[1], (20, 21), v)                             # hoch wie ECO
            self.assertLessEqual(self.SCHILD[0] + box[2], 200, v)
            abstaende.append(self.SCHILD[0] + box[0] - (20 + self.inhalt(im, (20, 208, 97, 234))[2]))   # hinter der Überschrift
            schilder.add(im.crop(self.SCHILD).tobytes())
            self.assertNotEqual(im.tobytes(), self.haupt(v, x1105=0, x1104=0, x1012=1110).tobytes(), v)  # Ist bleibt
        self.assertEqual(len(schilder), 5)
        self.assertGreaterEqual(min(abstaende), 6, abstaende)
        self.assertLessEqual(max(abstaende), 32, abstaende)

    def test_tipp_auf_dampf_auch_bei_kessel_aus(self):
        # ein Tastenfeld hängt an keiner VP: Es gilt immer, über der ganzen Dampf-Hälfte samt der Zeile „Aus“
        t = [t for t in self.satz["tasten"] if t["seite"] == 2 and (t["vp"], t["code"]) == (0x1000, 2)]
        self.assertEqual(len(t), 1)
        x0, y0, x1, y1 = t[0]["rechteck"]
        for x, y in ((30, 318), (160, 318), (60, 250), (260, 250)):
            self.assertTrue(x0 <= x <= x1 and y0 <= y <= y1, (x, y))

    # ------------------------------------------------------------ Soll-Bereiche: Kaffee 40–100 °C, Dampf 40–126 °C
    def soll_bild(self, satzname: str, text: str) -> bytes:
        """Das Icon eines Satzes, frisch gezeichnet für genau diesen Text, in RGB565 wie im ICO."""
        satz = self.b["cfg"]["iconsaetze"][satzname]
        muster = next(w for w in self.b["index"][satzname]["werte"] if w.get("zahl") == 100 or w.get("name") == "c")
        wert = {**{k: v for k, v in muster.items() if k != "lauf"}, "t": text}
        return rb.auf_565(rb.ARTEN[satz.get("art", "text")](self.b["cfg"], satz, wert).convert("RGB")).tobytes()

    def ausschnitt(self, seite: int, satzname: str, vps: dict) -> bytes:
        ort = next(e for e in self.b["liste"] if e["seite"] == seite and e["satz"] == satzname)
        w, h = self.b["cfg"]["iconsaetze"][satzname]["zelle"]
        return rb.rendern(self.satz, seite, vps).crop((ort["x"], ort["y"], ort["x"] + w, ort["y"] + h)).tobytes()

    def test_jeder_sollwert_hat_bild_mit_zahl_und_einheit(self):
        # wie der Kern (or_anzeige.c › grad): °F abgeschnitten, °C gerundet
        kern = lambda c, f: c * 100 // 10 * 9 // 50 + 32 if f else c        # noqa: E731
        for c_bis, vp, seiten in ((100, 0x1103, (5, 6)), (126, 0x1104, (7,))):
            for f, einheit in ((0, "°C"), (1, "°F")):
                for c in range(40, c_bis + 1):
                    n = kern(c, f)
                    vps = {0x1100: 2, 0x1105: 1, 0x1010: f, vp: n}
                    for seite in seiten:
                        self.assertEqual(self.ausschnitt(seite, "g_soll_gross", vps), self.soll_bild("g_soll_gross", str(n)),
                                         (seite, n, einheit))
                        self.assertEqual(self.ausschnitt(seite, "g_einheit_gross", vps),
                                         self.soll_bild("g_einheit_gross", einheit), (seite, n, einheit))
                    if vp == 0x1103:        # Hauptseite, Kaffee: Zahl und Einheit in einem Bild
                        self.assertEqual(self.ausschnitt(2, "g_soll_klein", vps), self.soll_bild("g_soll_klein", f"{n} {einheit}"),
                                         (n, einheit))
                    else:
                        self.assertEqual(self.ausschnitt(2, "g_soll_klein_dampf", vps),
                                         self.soll_bild("g_soll_klein_dampf", str(n)), (n, einheit))
                        self.assertEqual(self.ausschnitt(2, "g_einheit_klein", vps), self.soll_bild("g_einheit_klein", einheit),
                                         (n, einheit))

    def test_soll_ausserhalb_ist_strich(self):
        for seite, vp, satzname in ((5, 0x1103, "g_soll_gross"), (7, 0x1104, "g_soll_gross"), (2, 0x1104, "g_soll_klein_dampf")):
            strich = self.ausschnitt(seite, satzname, {0x1105: 1, vp: 299})
            for v in (0, 39, 260):
                self.assertEqual(self.ausschnitt(seite, satzname, {0x1105: 1, vp: v}), strich, (seite, v))
            self.assertNotEqual(self.ausschnitt(seite, satzname, {0x1105: 1, vp: 40}), strich, seite)

    def test_balken_und_bereichstext(self):
        def balken(seite: int, v: int) -> bytes:
            vp = 0x1104 if seite == 7 else 0x1103
            return rb.rendern(self.satz, seite, {vp: v}).crop((28, 238, 292, 258)).tobytes()
        for seite, von, bis in ((5, 40, 100), (5, 104, 212), (7, 40, 126), (7, 127, 258)):
            mitte = (von + bis) // 2
            self.assertEqual(len({balken(seite, v) for v in (von, mitte, bis - 3, bis)}), 4, (seite, von, bis))
        self.assertNotEqual(balken(5, 98), balken(5, 100))       # voll erst bei 100 °C
        self.assertEqual(balken(5, 100), balken(5, 212))
        self.assertEqual(balken(7, 126), balken(7, 258))
        # Dampf 104–126 gibt es in beiden Einheiten: Der Balken folgt nur VP 1104 und zeigt die °C-Lage
        self.assertEqual(len({balken(7, v) for v in (103, 104, 110, 126)}), 4)
        saetze = self.r["t5"]["galerie"]["iconsaetze"]
        self.assertEqual([w["t"] for w in saetze["g_bereich_kaffee"]["werte"]], ["40–100 °C", "104–212 °F"])
        self.assertEqual([w["t"] for w in saetze["g_bereich_dampf"]["werte"]], ["40–126 °C", "104–259 °F"])

    # ------------------------------------------------------------ Waage und Mühle in der Kopfzeile der Hauptseite, „Ein/Aus“ und „Start“ unten
    def test_muehle_und_waage_vier_zustaende(self):
        for vp, (a, z) in ((0x303D, (163, 228)), (0x305A, (100, 163))):
            for durch in (0, 5):                                                                  # die Flamme liegt unter der Waage
                box = (a, 0, z, 47)
                bilder = [rb.rendern(self.satz, 2, {vp: w, 0x1016: 1, 0x1101: 1, 0x3041: durch}) for w in range(4)]
                self.assertEqual(len({b.crop(box).tobytes() for b in bilder}), 4)
                if durch or vp == 0x303D:
                    self.assertIsNone(self.inhalt(bilder[0], box))                                # nicht eingerichtet
                for b in bilder[1:]:
                    x0, y0, x1, y1 = self.inhalt(b, box, 16)
                    self.assertGreaterEqual(min(y1 - y0 - 30, x1 - x0 - 48), 0)                   # ein Knopf, kein Schild
                aussen = lambda b: (b.crop((0, 0, a, 47)).tobytes(), b.crop((z, 0, 320, 480)).tobytes())  # noqa: B023, E731
                self.assertEqual(len({aussen(b) for b in bilder}), 1)                             # Nachbarn unberührt

    def test_kopfzeile_gleichmaessig(self):
        bild = rb.rendern(self.satz, 2, {0x303D: 1, 0x305A: 1, 0x3041: 5, 0x1101: 1, 0x101A: 114, 0x1019: 128})
        kaesten = [(x0 + b, y0, x1 + b, y1) for b, e in ((0, 100), (100, 163), (163, 228), (228, 320)) for x0, y0, x1, y1 in [self.inhalt(bild, (b, 0, e, 47), 16)]]
        abstand = [b[0] - a[2] for a, b in zip(kaesten, kaesten[1:])]           # Uhr, Waage, Mühle, ECO
        self.assertLessEqual(abs(abstand[0] - abstand[2]), 2, abstand)          # das Paar steht mittig zwischen Uhr und ECO
        self.assertTrue(16 <= abstand[1] <= abstand[0], abstand)
        self.assertEqual((kaesten[1][2] - kaesten[1][0], kaesten[1][1::2]), (kaesten[2][2] - kaesten[2][0], kaesten[2][1::2]))

    def test_hauptseite_grosse_tasten(self):
        """„Ein/Aus“ mittig im Bild, „Ein/Aus“ und „Start“ als Reihe zum Kopieren darüber. Die Reihe deckt es ganz zu, nichts
        darüber ragt hinein, und jede Taste liegt ganz auf ihrer Fläche"""
        X, Y, B, H = glyphen.HAUPT_X, glyphen.HAUPT_Y, glyphen.HAUPT_B, glyphen.HAUPT_H
        tasten = {t["code"]: t["rechteck"] for t in self.satz["tasten"] if t["seite"] == 2}
        aus, start = tasten[10], tasten[242]
        self.assertEqual(aus[2] + 1, start[0])
        self.assertGreaterEqual(min(aus[2] - aus[0], start[2] - start[0], aus[3] - aus[1], start[3] - start[1]), 64)
        for sprache in range(5):
            im = rb.rendern(self.satz, 2, {0x1100: sprache, 0x1105: 1, 0x1104: 123, 0x1103: 94, 0x1011: 1094, 0x1012: 1124, 0x3041: 3})
            x0, y0, x1, y1 = self.inhalt(im, (0, 340, 320, 415), 16)
            self.assertLessEqual(abs(x0 + x1 - 320), 2)
            self.assertTrue(X <= x0 and x1 <= X + B and Y <= y0 + 340 and y1 + 340 <= Y + H, (sprache, x0, y0, x1, y1))
            self.assertTrue(aus[0] <= x0 < x1 <= start[2])                       # beide Flächen zusammen, 242 schaltet dort auch aus
            seite, y = glyphen.HAUPT_ORT[sprache]
            reihe = im.copy()
            reihe.paste(self.satz["seitenbilder"][seite].convert("RGB").crop((X, y, X + B, y + H)), (X, Y))
            links, rechts = self.inhalt(reihe, (X, Y, X + 90, Y + H), 16), self.inhalt(reihe, (X + 90, Y, X + B, Y + H), 16)
            self.assertTrue(aus[0] <= X + links[0] and X + links[2] <= aus[2] and start[0] <= X + 90 + rechts[0] and X + 90 + rechts[2] <= start[2], sprache)
            self.assertGreaterEqual(min(links[3] - links[1], rechts[3] - rechts[1]), 52)

    def test_muehle_und_standby_tasten(self):
        tasten = {(t["code"]): t["rechteck"] for t in self.satz["tasten"] if t["seite"] == 2 and t["rechteck"][1] < 48}
        self.assertEqual(sorted(tasten), [103, 144])
        self.assertLess(tasten[144][2], tasten[103][0])
        self.assertTrue(self.kern["taste_esp"](144) and 144 not in self.kern["tasten"] and self.kern["vp_esp"](0x305A, 1))
        self.assertGreaterEqual(min(t[2] - t[0] for t in tasten.values()), 44)
        self.assertTrue(self.kern["taste_esp"](103) and 103 not in self.kern["tasten"])
        self.assertTrue(self.kern["vp_esp"](0x303D, 1))

    # ------------------------------------------------------------ Durchwärmen
    def durch(self, zustand: int, zeit: str = "", **mehr) -> Image.Image:
        werte = {0x3041: zustand, **{0x3042 + i: {":": 12, " ": 0}.get(c) if c in ": " else int(c) + 1 for i, c in enumerate(zeit)}}
        return rb.rendern(self.satz, 2, {0x1100: 2, 0x1105: 1, **werte, **{int(k[1:], 16): v for k, v in mehr.items()}})

    def rechts(self, bild: Image.Image, nichts: Image.Image) -> tuple:
        return ImageChops.difference(bild, nichts).crop((108, 51, 320, 85)).point(lambda v: 255 if v > 16 else 0).getbbox()

    def test_aufwaermen_hauptseite(self):
        nichts = self.durch(0)
        self.assertEqual(self.durch(1).tobytes(), nichts.tobytes())
        bilder = {"durch": self.durch(2, "10:00"), "fertig": self.durch(3), "18": self.durch(4, "18"),
                  "7": self.durch(4, " 7"), "offen": self.durch(5)}
        self.assertEqual(len({b.tobytes() for b in [nichts, *bilder.values()]}), 6)
        for name, bild in bilder.items():
            x0, y0, x1, y1 = self.rechts(bild, nichts)
            self.assertTrue(x0 + 108 >= 214 and 292 <= x1 + 108 <= 300 and 53 <= y0 + 51 and y1 + 51 <= 83, (name, x0, x1))
        self.assertNotEqual(self.durch(2, "10:00").tobytes(), self.durch(2, "09:59").tobytes())
        # „min“ dicht hinter der Zahl: zwischen letzter Ziffer und Wort höchstens 8 px, nichts berührt sich
        for zeit in ("18", " 7", "99"):
            a = self.durch(4, zeit).crop((246, 53, 300, 83))
            spalten = [x for x in range(54) if any(sum(a.getpixel((x, y))) > 200 for y in range(30))]
            luecken = [b - c - 1 for c, b in zip(spalten, spalten[1:]) if b - c > 1]
            self.assertTrue(luecken and 3 <= max(luecken) <= 10, (zeit, luecken))

    def test_flamme_im_kopf_nur_ohne_esp(self):
        box = (96, 8, 134, 44)
        for zustand in range(6):
            im = rb.rendern(self.satz, 2, {0x3041: zustand, 0x1016: 1})
            self.assertEqual(self.inhalt(im, box, 16) is not None, zustand == 0, zustand)
        self.assertIsNotNone(self.inhalt(rb.rendern(self.satz, 3, {0x3041: 4, 0x1016: 1}), box, 16))    # Bezug bleibt

    def test_durchwaermen_verdeckt_nichts(self):
        # auch bei °F und dreistellig: was die Zeile neu zeichnet, war vorher Grund
        for mehr in ({}, {"x1010": 1, "x1011": 199, "x1012": 251, "x1103": 208, "x1104": 251}):
            ohne = self.durch(0, **mehr)
            for bild in (self.durch(2, "59:59", **mehr), self.durch(3, **mehr), self.durch(4, "99", **mehr), self.durch(5, **mehr)):
                self.assertIsNone(self.inhalt(ohne, ImageChops.difference(bild, ohne).getbbox(), 16), mehr)

    # ------------------------------------------------------------ Menü mit der Zeile „Aufheizen“
    # (Name, Code) der neun Zeilen von oben nach unten. Vorbrühen steht nur im Rezept
    MENUE = [("Heizkessel", 1), ("Aufheizen", 104), ("Shots", 178), ("ECO", 9), ("Kalender", 26),
             ("Wassereinlauf", None), ("Geräte", 55), ("Region", 34), ("Wartung", 150)]

    def test_kaffee_balken_bis_100(self):
        """40–100 °C bzw. 104–212 °F, voll erst am Ende. Gezeigt werden nur Füllstände der Skala 40–98 bzw. 104–208: Die
        liegen schon auf dem Display, sonst passt der Satz beim Update über den ESP nicht mehr hinein."""
        satz = self.b["cfg"]["iconsaetze"]["g_balken_kaffee"]
        for von, bis, alt in ((40, 100, 59), (104, 212, 105)):
            anteile = [rb._pegel_anteil(satz, {"zahl": n}) for n in range(von, bis + 1)]
            self.assertEqual(anteile, sorted(anteile))
            self.assertEqual((anteile[-1], max(anteile[:-1]) < 1), (1.0, True))
            for n, a in zip(range(von, bis + 1), anteile):
                self.assertAlmostEqual(a, (n - von + 1) / (bis - von + 1), delta=0.75 / alt, msg=n)
                self.assertAlmostEqual(a * alt, round(a * alt), msg=n)
        self.assertEqual(rb._pegel_anteil(satz, {"zahl": 39}), 0.0)

    def test_menue_zeilen(self):
        tasten = [t for t in self.satz["tasten"] if t["seite"] == 4]
        zeilen = sorted((t for t in tasten if t["rechteck"][0] == 0 and t["rechteck"][1] >= 64), key=lambda t: t["rechteck"][1])
        self.assertEqual([tuple(t["rechteck"][1::2]) for t in zeilen], [(y, y + 44) for y in range(64, 469, 45)])   # lückenlos
        for t, (name, code) in zip(zeilen, self.MENUE):
            if code is not None:
                self.assertEqual(t["code"], code, name)
        self.assertEqual(tuple(zeilen[1]["rechteck"]), (0, 109, 319, 153))
        self.assertFalse([t for t in self.satz["tasten"] if t["folgeseite"] == 50])
        self.assertEqual({t["seite"] for t in self.satz["tasten"] if 162 <= (t["code"] or 0) <= 164}, {59})     # „Dosis“
        self.assertEqual({t["seite"] for t in self.satz["tasten"] if t["code"] == 161}, {58})                  # „Brew Ratio“
        self.assertEqual({t["seite"] for t in self.satz["tasten"] if t["code"] == 160}, {31})                  # „Löschen“
        for i, a in enumerate(tasten):
            x0, y0, x1, y1 = a["rechteck"]
            self.assertGreaterEqual(min(x1 - x0, y1 - y0) + 1, 44, a)
            for b in tasten[i + 1:]:
                u0, v0, u1, v1 = b["rechteck"]
                self.assertFalse(x0 <= u1 and u0 <= x1 and y0 <= v1 and v0 <= y1, (a["rechteck"], b["rechteck"]))
        oben = {t["code"]: tuple(t["rechteck"]) for t in tasten if t["rechteck"][1] == 0}
        self.assertEqual(oben, {2: (0, 0, 99, 63), 100: (212, 0, 263, 63), 101: (264, 0, 319, 63)})   # Pfeil wieder ganz
        self.assertTrue(self.kern["taste_esp"](104) and 104 not in self.kern["tasten"])

    def menue(self, sprache: int = 2, **mehr) -> Image.Image:
        werte = {0x1100: sprache, 0x1101: 1, 0x1102: 0, 0x39F0: 0, 0x39F1: 0, 0x39F2: 3, 0x39F3: 5, 0x39F4: 4, 0x39F5: 1,
                 **{int(k[1:], 16): v for k, v in mehr.items()}}
        return rb.rendern(self.satz, 4, werte)

    def test_menue_aufheizen_zeile(self):
        zeile, muehle, wert = (0, 109, 320, 152), (188, 109, 218, 152), (218, 109, 280, 152)
        kopf = lambda im: im.crop((60, 0, 180, 63))                                       # noqa: E731
        ohne = self.menue()
        self.assertIsNone(self.inhalt(ohne, muehle, 16))                                   # ohne ESP nur Text und Pfeil
        self.assertIsNone(self.inhalt(ohne, wert, 16))
        self.assertIsNotNone(self.inhalt(ohne, (20, 109, 44, 152), 16))                    # Flamme
        self.assertIsNotNone(self.inhalt(ohne, (280, 109, 302, 152), 16))                  # Pfeil rechts
        self.assertEqual(kopf(self.menue(x3041=2, x303D=2, x303F=110)).tobytes(), kopf(ohne).tobytes())   # Kopf ohne Zeichen
        self.assertEqual(len({self.menue(x303F=v).crop(wert).tobytes() for v in (0, *range(100, 161))}), 62)
        stand = {v: self.menue(x303D=v, x303F=160) for v in range(4)}
        self.assertIsNone(self.inhalt(stand[0], muehle, 16))
        self.assertNotEqual(stand[1].crop(muehle).tobytes(), stand[2].crop(muehle).tobytes())
        for v in (1, 2, 3):
            box = self.inhalt(stand[v], muehle, 16)
            self.assertIsNotNone(box)
            self.assertLess(muehle[0] + box[2], wert[0] + self.inhalt(stand[v], wert, 16)[0] - 3)    # Luft zur Zahl
        # je Sprache: die Schrift der Zeile endet vor dem Mühlen-Zeichen
        for sprache in range(5):
            box = self.inhalt(self.menue(sprache), (54, 109, 280, 152), 16)
            zeichen = muehle[0] + self.inhalt(stand[1], muehle, 16)[0]                      # linke Kante der Mühle selbst
            self.assertLessEqual(54 + box[2], zeichen - 6, sprache)
        self.assertEqual(len({stand[1].crop(zeile).tobytes(), stand[2].crop(zeile).tobytes(), ohne.crop(zeile).tobytes()}), 3)

    def test_menue_werte_wandern_mit(self):
        ruhe = self.menue()
        for mehr, box in (({"x1101": 0}, (240, 199, 310, 244)), ({"x1102": 1}, (240, 244, 310, 289))):
            diff = ImageChops.difference(self.menue(**mehr), ruhe).getbbox()
            self.assertIsNotNone(diff, mehr)
            self.assertTrue(box[0] <= diff[0] and box[1] <= diff[1] and diff[2] <= box[2] and diff[3] <= box[3], (mehr, diff))
        self.assertIsNone(ImageChops.difference(self.menue(x39f3=9), ruhe).getbbox())      # „Shots“ zeigt keine Zeit

    def test_aufheizen_seiten(self):
        for seite, codes in ((29, [55, 103, 105, 106, 107, 110, 111, 200]), (30, [102, 108, 109])):
            tasten = [(t["code"], tuple(t["rechteck"])) for t in self.satz["tasten"] if t["seite"] == seite]
            self.assertEqual(sorted(c for c, _ in tasten), codes)
            for i, (code, (x0, y0, x1, y1)) in enumerate(tasten):
                self.assertGreaterEqual(min(x1 - x0, y1 - y0) + 1, 44, code)
                for _, (a0, b0, a1, b1) in tasten[i + 1:]:
                    self.assertFalse(x0 <= a1 and a0 <= x1 and y0 <= b1 and b0 <= y1, (seite, code))
        # Durchwärmen: 0 leer, 100 + Minuten jede Zahl eigen
        bild = lambda v: rb.rendern(self.satz, 30, {0x303F: v}).crop((194, 78, 262, 102)).tobytes()  # noqa: E731
        self.assertEqual(len({bild(v) for v in (0, *range(100, 161))}), 62)
        self.assertEqual(bild(99), bild(0))
        self.assertEqual([t["folgeseite"] for t in self.satz["tasten"] if t["seite"] == 29 and t["rechteck"][1] == 0], [55])
        bild = lambda box, **w: rb.rendern(self.satz, 29, {int(k[1:], 16): v for k, v in w.items()}).crop(box).tobytes()  # noqa: E731
        # Einschalten: je Wert genau die eigene Zeile gefüllt, bei 0 keine
        zeilen = [(270, y, 306, y + 36) for y in (146, 190, 234, 278)]
        leer = [bild(z, x303E=0) for z in zeilen]
        for wahl in (1, 2, 3, 4):
            self.assertEqual([bild(z, x303E=wahl) != l for z, l in zip(zeilen, leer)], [i == wahl - 1 for i in range(4)], wahl)
        self.assertNotEqual(bild((248, 359, 300, 389), x3040=0), bild((248, 359, 300, 389), x3040=1))
        # Mahlempfehlung: bei der Mühle statt beim großen Display
        self.assertNotEqual(bild((248, 437, 300, 467), x305B=0), bild((248, 437, 300, 467), x305B=1))
        self.assertEqual(len({bild((248, 71, 300, 101), x303D=v) for v in range(4)}), 4)

    def test_geraete_waage_und_muehle(self):
        """Beide Schalter auf „Geräte“ zeigen vier Stände, jeder nur in seiner Zeile, ohne Gerät bleibt der Platz leer"""
        bild = lambda **w: rb.rendern(self.satz, 55, {int(k[1:], 16): v for k, v in w.items()})  # noqa: E731
        leer = bild()
        for vp, box in (("x305A", (248, 217, 300, 247)), ("x303D", (248, 265, 300, 295))):
            self.assertEqual(len({bild(**{vp: v}).crop(box).tobytes() for v in range(4)}), 4, vp)
            self.assertIsNone(self.inhalt(leer, box, 16), vp)
            for v in (1, 2, 3):
                x0, y0, x1, y1 = ImageChops.difference(bild(**{vp: v}), leer).getbbox()
                self.assertTrue(box[0] <= x0 and box[1] <= y0 and x1 <= box[2] and y1 <= box[3], (vp, v))

    # ------------------------------------------------------------ „Neues Rezept“ unter der Liste von „Shots“ (26)
    def test_neues_rezept(self):
        """Die Taste steht im Seitenbild, in jeder Sprache ganz im Rahmen; der ESP deckt sie mit einer Kopie leerer Fläche ganz zu"""
        t = [t for t in self.satz["tasten"] if t["seite"] == 26 and t["code"] == 179]
        self.assertEqual([tuple(x["rechteck"]) for x in t], [(0, 428, 319, 479)])
        self.assertTrue(self.kern["taste_esp"](179) and 179 not in self.kern["tasten"])
        for a in (x["rechteck"] for x in self.satz["tasten"] if x["seite"] == 26 and x["code"] != 179):
            self.assertLess(a[3], 434, a)
        reihe = [e["vp"] for e in self.satz["elemente"][26]]
        self.assertLess(reihe.index(0x3D80), reihe.index(0x3A00))                # die Meldung liegt über der leeren Fläche
        texte = set()
        for sprache in range(5):
            bild = Image.open(io.BytesIO(self.b["sprachseiten"][26][1][sprache])).convert("RGB")
            box = self.inhalt(bild, (44, 442, 276, 470), 60)
            self.assertIsNotNone(box, sprache)
            self.assertTrue(box[0] >= 8 and box[2] <= 224 and abs((box[0] + box[2]) / 2 - 116) <= 2, (sprache, box))
            texte.add(bild.crop((44, 442, 276, 470)).tobytes())
        self.assertEqual(len(texte), 5)
        zu = rb.rendern(self.satz, 26, {0x1100: 2, **{0x3D80 + i: w for i, w in enumerate((0x0006, 1, 47, 0, 0, 319, 45, 0, 434, 0xFF00))}})
        self.assertIsNone(self.inhalt(zu, (0, 434, 320, 480), 16))
        self.assertEqual(zu.crop((0, 0, 320, 434)).tobytes(), rb.rendern(self.satz, 26, {0x1100: 2}).crop((0, 0, 320, 434)).tobytes())

    # ------------------------------------------------------------ „Löschen“ neben „Bearbeiten“ auf „Rezept“ (31)
    def test_rezept_loeschen(self):
        """Beide Wörter in jeder Sprache ganz in ihrer Taste. Zum Nachfragen deckt der ESP nur die Schrift zu, ohne Rezept die ganze Taste"""
        t = {t.get("code") or t.get("folgeseite"): tuple(t["rechteck"]) for t in self.satz["tasten"] if t["seite"] == 31}
        self.assertEqual((t[160], t[99]), ((160, 416, 319, 463), (0, 416, 159, 463)))
        self.assertTrue(self.kern["taste_esp"](160) and 160 not in self.kern["tasten"])
        reihe = [e["vp"] for e in self.satz["elemente"][31]]
        self.assertLess(reihe.index(0x3D60), reihe.index(0x3B40))                # „Wirklich?“ liegt über der leeren Fläche
        loeschen = set()
        for sprache in range(5):
            bild = Image.open(io.BytesIO(self.b["sprachseiten"][31][1][sprache])).convert("RGB")
            for x0 in (20, 164):
                box = self.inhalt(bild, (x0 + 8, 424, x0 + 128, 454), 60)
                self.assertIsNotNone(box, (sprache, x0))
                self.assertTrue(box[0] >= 5 and box[2] <= 115 and abs((box[0] + box[2]) / 2 - 60) <= 2, (sprache, x0, box))
            loeschen.add(bild.crop((178, 425, 286, 453)).tobytes())
        self.assertEqual(len(loeschen), 5)
        ohne = rb.rendern(self.satz, 31, {0x1100: 2})
        frage = rb.rendern(self.satz, 31, {0x1100: 2, **{0x3D60 + i: w for i, w in enumerate((0x0006, 1, 47, 0, 0, 107, 27, 178, 425, 0xFF00))}})
        self.assertIsNone(self.inhalt(frage, (176, 422, 288, 456), 16))
        x0, y0, x1, y1 = ImageChops.difference(ohne, frage).getbbox()
        self.assertTrue(x0 >= 178 and y0 >= 425 and x1 <= 286 and y1 <= 453, (x0, y0, x1, y1))
        weg = rb.rendern(self.satz, 31, {0x1100: 2, **{0x3D60 + i: w for i, w in enumerate((0x0006, 1, 47, 0, 0, 159, 47, 160, 416, 0xFF00))}})
        self.assertIsNone(self.inhalt(weg, (160, 416, 320, 480), 16))
        self.assertEqual(weg.crop((0, 0, 160, 480)).tobytes(), ohne.crop((0, 0, 160, 480)).tobytes())

    # ------------------------------------------------------------ „Geräte“ und „Region“: Menü ohne Helligkeit, Seiten 31–34
    # 11 und 51 bzw. 31 sind Folgeseiten: Dort wechselt das Display selbst
    # 55, 32, 52, 34 wechselt das Display selbst (Code = Zielseite), der Pfeil ebenso
    SEITEN_CODES = {55: [4, 29, 32, 51, 52, 103, 115, 116, 117, 118, 144], 32: [55, 119, 120, 121, 122, 123, 124, 174, 197],
                    52: [55, *range(125, 136)], 34: [4, 11, 57, 142, 143], 51: [55, *range(136, 142)]}
    # „Uhrzeit“ (57): Quelle, dann je Zeile − und +
    SEITEN_CODES[57] = [34, *range(204, 216)]
    # „Ende des Bezugs“ (58): von „Rezept“ (99) und zurück dorthin
    SEITEN_CODES[58] = [99, 161, *range(219, 227)]
    # „Dosis“ (59): von „Rezept“ (31, Zeile „Menge“) und zurück
    SEITEN_CODES[59] = [31, 162, 163, 164, 228, 229]
    KOPF = {59: "Dosis", 58: "Ende des Bezugs", 57: "Uhrzeit", 55: "Geräte", 32: "Großes Display", 52: "Kleines Display", 34: "Region", 51: "Status-LED"}

    def test_menue_ohne_helligkeit_und_sprache(self):
        for els in self.satz["elemente"].values():
            self.assertFalse([e for e in els if e["vp"] == 0x0082])
        self.assertFalse([t for t in self.satz["tasten"] if t["vp"] == 0x0082])
        menue = [t for t in self.satz["tasten"] if t["seite"] == 4]
        self.assertFalse([t for t in menue if t["folgeseite"] == 11])
        self.assertTrue({34, 55} <= {t["code"] for t in menue})
        self.assertEqual(rb.rendern(self.satz, 4, {0x0082: 0x0A00}).tobytes(), rb.rendern(self.satz, 4, {0x0082: 0x3F00}).tobytes())
        texte = {t["text"] for t in self.b["texte"] if t["seite"] == 4}
        self.assertTrue({"Region", "Shots"} <= texte)
        self.assertIn(4, self.b["sprachseiten"])              # „Geräte“ steht im Seitenbild, für neue Text-Icons ist kein Platz
        self.assertFalse(texte & {"Helligkeit", "Sprache", "Anzeigen", "Rezepte"})

    def test_anzeigen_seiten_tasten(self):
        namen = {s["id"]: s for s in self.r["t5"]["galerie"]["seiten"]}
        for seite, codes in self.SEITEN_CODES.items():
            self.assertEqual(namen[seite]["kopf"], self.KOPF[seite])
            tasten = [t for t in self.satz["tasten"] if t["seite"] == seite]
            # „Sprache“ (34), „Status-LED“ (31) und der Pfeil auf 51 wechseln selbst (Folgeseite), alles andere sind Codes in VP 1000
            self.assertEqual(sorted(t["code"] for t in tasten), codes, seite)
            self.assertTrue(all(t["vp"] == (0x1001 if t["folgeseite"] else 0x1000) for t in tasten), seite)
            for i, a in enumerate(tasten):
                x0, y0, x1, y1 = a["rechteck"]
                self.assertTrue(0 <= x0 <= x1 <= 319 and 0 <= y0 <= y1 <= 479, a["rechteck"])
                self.assertGreaterEqual(min(x1 - x0, y1 - y0) + 1, 40 if seite == 52 else 44, a["rechteck"])
                for b in tasten[i + 1:]:
                    u0, v0, u1, v1 = b["rechteck"]
                    self.assertFalse(x0 <= u1 and u0 <= x1 and y0 <= v1 and v0 <= y1, (seite, a["rechteck"], b["rechteck"]))
        # − und + teilen die rechte Hälfte: 136–227 und 228–319, immer paarweise in einer Zeile
        paare = {(seite, code) for seite, codes in ((55, (115, 117)), (32, (119, 121, 123)), (52, (130, 132, 134)), (58, (223, 225)), (59, (228,))) for code in codes}
        je = {(t["seite"], t["code"]): t["rechteck"] for t in self.satz["tasten"]}
        for seite, code in paare:
            minus, plus = je[(seite, code)], je[(seite, code + 1)]
            self.assertEqual((minus[0], minus[2], plus[0], plus[2]), (136, 227, 228, 319), (seite, code))
            self.assertEqual((minus[1], minus[3]), (plus[1], plus[3]), (seite, code))
        zurueck = {55: 4, 32: 55, 52: 55, 34: 4, 51: 55, 58: 99, 59: 31, 29: 55}
        for seite, ziel in zurueck.items():
            self.assertEqual([tuple(t["rechteck"]) for t in self.satz["tasten"] if t["seite"] == seite and t["folgeseite"] == ziel],
                             [(0, 0, 99, 63)], seite)
        self.assertTrue(all(self.kern["taste_esp"](c) and c not in self.kern["tasten"] for c in range(111, 144)))

    @BRAUCHT_VORLAGE
    def test_bezug_ohne_waage_unveraendert(self):
        """Solange der ESP die Felder der Waage leer lässt, sieht Seite 3 in jeder Sprache aus wie im Satz B_T5 (bis auf das Shot-Ziel)"""
        alt = rb.t5_satz_lesen(VORLAGE)
        ohne = {**self.satz, "elemente": {3: [e for e in self.satz["elemente"][3] if e["vp"] in (0x1100, 0x101E, 0x1011)]}}
        frueher = {**alt, "elemente": {3: [e for e in alt["elemente"][3] if e["vp"] in (0x1100, 0x101E, 0x1011)]}}
        for s in range(5):
            for zeit in (1000, 1007, 1027, 1099):
                w = {0x1100: s, 0x101E: zeit, 0x1011: 1093}
                diff = ImageChops.difference(rb.rendern(ohne, 3, w), rb.rendern(frueher, 3, w))
                diff.paste((0, 0, 0), GEWOLLT[3][0])
                self.assertIsNone(diff.getbbox(), (s, zeit))

    def test_ende_des_bezugs(self):
        """Die Zeile steht auf „Rezept“, im Menü kommt keine dazu; die Wahl füllt genau ihre Zeile"""
        dorthin = [(t["seite"], tuple(t["rechteck"])) for t in self.satz["tasten"] if t["folgeseite"] == 58]
        self.assertEqual(dorthin, [(99, (0, 432, 319, 479))])
        zeilen = [(270, y, 306, y + 36) for y in (70, 118, 166, 214, 262)]
        reihe = (1, 2, 5, 3, 4)                # Von Hand, Gewicht, Brew Ratio, Zeit, Was zuerst eintritt
        codes = sorted((t["rechteck"][1], t["code"]) for t in self.satz["tasten"] if t["seite"] == 58 and t["code"] in (161, 219, 220, 221, 222))
        self.assertEqual(codes, list(zip((64, 112, 160, 208, 256), (219, 220, 161, 221, 222))))
        bild = lambda v: rb.rendern(self.satz, 58, {0x3F1D: v})  # noqa: E731
        for wahl in range(6):
            self.assertEqual([bild(wahl).crop(z).tobytes() != bild(0).crop(z).tobytes() for z in zeilen], [i == wahl for i in reihe], wahl)

    def test_bezug_mit_waage_tasten_und_budget(self):
        """Seite 3: 216 „Automatik“, 217 −, 218 + in der untersten Reihe, höchstens 64 Elemente; die Kopien liegen über allem anderen"""
        tasten = {t["code"]: t["rechteck"] for t in self.satz["tasten"] if t["seite"] == 3 and t["code"] >= 216}
        self.assertEqual(sorted(tasten), [216, 217, 218])
        for x0, y0, x1, y1 in tasten.values():
            self.assertTrue(y0 >= 404 and x1 <= 319 and y1 <= 479 and min(x1 - x0, y1 - y0) + 1 >= 48, (x0, y0, x1, y1))
        r = sorted(tasten.values(), key=lambda q: q[0])
        self.assertTrue(all(a[2] < b[0] for a, b in zip(r, r[1:])))
        els = self.satz["elemente"][3]
        self.assertLessEqual(len(els), 64)
        self.assertEqual([e["vp"] for e in els[-2:]], [0x3E00, 0x3E40])

    def kasten(self, seite: int, vp: int, werte) -> list[bytes]:
        """Seitenbilder je Wert, die Werte müssen sich nur an den Elementen dieser VP unterscheiden."""
        return [rb.rendern(self.satz, seite, {vp: w}).tobytes() for w in werte]

    def test_anzeigen_werte(self):
        # NANZ_K_HALBE: 48 Uhrzeiten, NANZ_K_FUENFTEL: 21 Prozent bzw. 13 Sekunden, NANZ_K_DREI: 1–3, Schalter 0/1; 0 = leer
        for seite, vp, werte in ((55, 0x3047, range(100, 148)), (55, 0x3048, range(100, 148)),
                                 *((32, vp, range(100, 121)) for vp in (0x3049, 0x304A, 0x304B)),
                                 (52, 0x3051, range(100, 113)), (52, 0x3052, range(100, 121)), (52, 0x3053, range(100, 121))):
            bilder = self.kasten(seite, vp, (0, *werte))
            self.assertEqual(len(set(bilder)), len(werte) + 1, (seite, hex(vp)))
            for daneben in (99, max(werte) + 1):
                self.assertEqual(self.kasten(seite, vp, [daneben])[0], bilder[0], (seite, hex(vp), daneben))
        for seite, vp in ((52, 0x304C), (52, 0x304D), (52, 0x304E), (52, 0x304F), (52, 0x3050), (32, 0x3059), (29, 0x305B), (51, 0x3054), (51, 0x3056), (51, 0x3057)):
            self.assertEqual(len(set(self.kasten(seite, vp, (0, 1)))), 2, hex(vp))
        self.assertEqual(len(set(self.kasten(51, 0x3055, (0, 1, 2, 3)))), 4)
        self.assertEqual(len(set(self.kasten(34, 0x3058, (0, 1, 2)))), 3)          # keine Marke, °C, °F

    def test_anzeigen_zeigt_alle_felder(self):
        soll = {55: {0x303D, 0x305A, 0x3047, 0x3048, 0x3DA0, 0x3DB0}, 32: {0x3049, 0x304A, 0x304B, 0x3059}, 29: {0x303D, 0x303E, 0x3040, 0x305B}, 52: set(range(0x304C, 0x3054)), 34: {0x3058}, 51: set(range(0x3054, 0x3058)),
                57: {0x3D20, 0x3D46, 0x3D47}, 58: {0x3EC0, 0x3F00, 0x3F1D}, 59: {0x3C40, 0x3D90}, 99: {0x3F20}}
        for seite, vps in soll.items():
            self.assertEqual({e["vp"] for e in self.satz["elemente"][seite]} - {0x1100}, vps, seite)
        self.assertEqual(self.r["eigen"]["esp_vps"], [[0x3000, 0x317F], [0x3800, 0x3848], [0x3900, 0x3FF3]])

    def test_qr_zeichnet_das_display(self):
        # Typ 0x25 zuletzt auf seiner Seite: Liest ihn das Display nicht, steht alles andere trotzdem da
        for seite, vp in ((27, 0x3800), (37, 0x3830)):
            els = self.satz["elemente"][seite]
            self.assertEqual([(e["typ"], e["vp"]) for e in els if e["typ"] != 0], [(0x25, vp)], seite)
            self.assertEqual(els[-1]["typ"], 0x25, seite)
        el = dwin_bau.qr_element(0x3800, 70, 120, 4)
        self.assertEqual(el, bytes.fromhex("5a25ffff000438000046007800 04".replace(" ", "")) + bytes(18))
        with self.assertRaises(ValueError):
            dwin_bau.qr_element(0x3800, 0, 0, 8)

    def test_tastensperre_nur_temperaturen(self):
        self.assertEqual({e["vp"] for e in self.satz["elemente"][38]} - {0x1100}, {0x1011, 0x1012})
        tasten = {(t["code"], tuple(t["rechteck"])) for t in self.satz["tasten"] if t["seite"] == 38}
        self.assertEqual(tasten, {(170, (0, 360, 319, 479)), (171, (0, 0, 319, 359))})

    # ------------------------------------------------------------ Wartung (35), Rückspülen (36), Countdown auf 3
    def wartung(self, seite: int, werte: dict) -> Image.Image:
        return rb.rendern(self.satz, seite, {0x1100: 2, **werte})

    def test_wartung_tasten_und_budget(self):
        codes = {s: sorted(t["code"] for t in self.satz["tasten"] if t["seite"] == s) for s in (35, 36)}
        self.assertEqual(codes, {35: list(range(151, 159)), 36: [158, 227]})
        for s in (35, 36):
            tasten = [t["rechteck"] for t in self.satz["tasten"] if t["seite"] == s]
            for i, (x0, y0, x1, y1) in enumerate(tasten):
                self.assertGreaterEqual(min(x1 - x0, y1 - y0) + 1, 44)
                for u0, v0, u1, v1 in tasten[i + 1:]:
                    self.assertFalse(x0 <= u1 and u0 <= x1 and y0 <= v1 and v0 <= y1, (s, i))
        wartung = lambda s: [e for e in self.satz["elemente"][s] if 0x3100 <= e["vp"] < 0x3180]      # noqa: E731
        self.assertEqual({s: len(wartung(s)) for s in (3, 35, 36)}, {3: 3, 35: 36, 36: 3})
        self.assertLessEqual(len(self.satz["elemente"][3]), 64)

    def test_sicher_ist_verdeckt_bis_gefragt(self):
        for zeile, y in enumerate((72, 178, 284)):
            frage = 0x3108 + 10 * zeile
            box = (218, y + 50, 296, y + 84)
            zu = self.wartung(35, {frage: 1}).crop(box)
            self.assertEqual(len(zu.getcolors(4096)), 1, zeile)                                    # nichts zu sehen
            self.assertGreater(len(self.wartung(35, {frage: 2}).crop(box).getcolors(4096)), 1, zeile)

    def test_wartung_werte_und_faellig(self):
        rest = {0x3112: 1, 0x3113: 1, 0x311C: 1, 0x311D: 1}                               # Zeilen 2 und 3 ohne Intervall
        leer = self.wartung(35, {0x3108: 1, 0x3109: 2, **rest})
        voll = self.wartung(35, {**rb.wartung_worte(0, 999, 9999, faellig=True), **rest})
        kasten = ImageChops.difference(voll, leer).getbbox()
        self.assertTrue(kasten[0] >= 85 and kasten[2] <= 214 and kasten[1] >= 127 and kasten[3] <= 149, kasten)
        ohne = self.wartung(35, {**rb.wartung_worte(0, 999, 9999), **rest})
        stoppuhr = ImageChops.difference(voll, ohne).getbbox()
        self.assertTrue(stoppuhr[0] >= 188 and stoppuhr[2] <= 214, stoppuhr)

    def test_ohne_intervall_kein_schraegstrich(self):
        for zeile, y in enumerate((72, 178, 284)):
            box = (119, y + 55, 141, y + 77)
            ohne = self.wartung(35, {0x3109 + 10 * zeile: 1}).crop(box)
            self.assertEqual(len(ohne.getcolors(4096)), 1, zeile)
            self.assertGreater(len(self.wartung(35, {0x3109 + 10 * zeile: 2}).crop(box).getcolors(4096)), 1, zeile)

    def test_rueckspuelen_zustaende(self):
        """Vor dem Start nur die Zähler, alles andere kommt als Kopie (test_glyphen.py)"""
        bilder = [self.wartung(36, w).tobytes() for w in ({}, {0x3126: 1, 0x3128: 1}, {0x3126: 3, 0x3128: 1}, {0x3126: 1, 0x3128: 3})]
        self.assertEqual(len(set(bilder)), len(bilder))
        leer = self.wartung(36, {})
        for kasten in ((0, 60, 320, 280), (0, 400, 320, 480)):
            self.assertEqual(len(leer.crop(kasten).getcolors(4096)), 1, kasten)

    def test_countdown_auf_der_bezugsseite(self):
        ruhe = self.wartung(3, {})
        an = self.wartung(3, {0x3120: 2, 0x3121: 2, 0x3122: 1})
        kasten = ImageChops.difference(an, ruhe).getbbox()
        self.assertTrue(kasten[1] >= 440 and kasten[0] >= 120 and kasten[2] <= 200, kasten)

    def test_anzeigen_texte_lassen_die_knoepfe_heil(self):
        # Die runden − und + stehen im Seitenbild: Kein Text (in keiner Sprache) deckt sie zu
        for seite in (55, 32, 52):
            knoepfe = [(t["rechteck"][0] + 20, t["rechteck"][1], 40) for t in self.satz["tasten"]
                       if t["seite"] == seite and 115 <= t["code"] <= 135 and t["rechteck"][0] == 136]
            self.assertTrue(knoepfe)
            bilder = [rb.rendern(self.satz, seite, {0x1100: v}) for v in range(5)]
            for x, y, b in knoepfe:
                self.assertEqual(len({im.crop((x, y, x + b, y + 40)).tobytes() for im in bilder}), 1, (seite, x, y))

    def test_umbau_entferne(self):
        basis = {"a": [{"n": 1}, {"n": 2}, {"n": 3}]}
        zusatz = {**basis, "eigen": {"umbau": [{"wo": ["a"], "entferne": [{"n": 1}, {"n": 3}]}]}}
        self.assertEqual(dwin_bau.umbauen(zusatz)["a"], [{"n": 2}])
        self.assertRaises(ValueError, dwin_bau.umbauen, {**basis, "eigen": {"umbau": [{"wo": ["a"], "entferne": [{"n": 1}, {"n": 9}]}]}})

    def test_seite_54_fragt(self):
        t = sorted((t["vp"], t["code"], tuple(t["rechteck"])) for t in self.satz["tasten"] if t["seite"] == 54)
        self.assertEqual(t, [(0x1000, 48, (160, 332, 307, 407)), (0x1000, 49, (12, 332, 159, 407))])   # Ja rechts, Nein links
        self.assertNotIn(49, self.kern_alt_codes())
        bilder = [rb.rendern(self.satz, 54, {0x1100: v}) for v in range(5)]
        self.assertEqual(len({b.tobytes() for b in bilder}), 5)
        for b in bilder:
            self.assertEqual(len(b.crop((0, 0, 100, 64)).getcolors(4096)), 1)                      # kein Pfeil
            self.assertNotEqual(b.getpixel((30, 370)), b.getpixel((280, 370)))                      # Umriss | gefüllt

    def kern_alt_codes(self) -> set:
        """Codes des Satzes außerhalb von Seite 54: 49 ist allein die Antwort „Nein“."""
        return {t["code"] for t in self.satz["tasten"] if t["seite"] != 54 and t["vp"] == 0x1000}

    # ------------------------------------------------------------ Proben: jede Regel des Prüfers wird rot
    def pruefer(self, dateien: dict | None = None, yaml: str | None = None, kern: tuple | None = None, proto: tuple | None = None) -> str:
        """Fehler des Prüfers mit ausgetauschten Dateien, geänderter Quelle oder geändertem Kern."""
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp) / "DWIN_SET"
            d.mkdir()
            for f in self.dset.iterdir():
                if f.name in (dateien or {}):
                    (d / f.name).write_bytes(dateien[f.name])
                else:
                    (d / f.name).symlink_to(f)
            quelle = QUELLE
            if yaml:
                (Path(tmp) / "dwin_rocket.yaml").symlink_to(rb.QUELLE)
                quelle = Path(tmp) / "eigen.yaml"
                quelle.write_text(yaml, encoding="utf-8")
            wurzel = Path(tmp) / "wurzel"
            shutil.copytree(WURZEL / "firmware/original/kern", wurzel / "firmware/original/kern")
            (wurzel / "firmware/gemeinsam").mkdir(parents=True)
            for ziel, aendern in (("firmware/original/kern/or_anzeige.c", kern), ("firmware/gemeinsam/rr_protokoll.h", proto)):
                text = (WURZEL / ziel).read_text(encoding="utf-8")
                if aendern:
                    self.assertIn(aendern[0], text)
                    text = text.replace(*aendern)
                (wurzel / ziel).write_text(text, encoding="utf-8")
            return "\n".join(dwin_pruef.pruefen(d, quelle, wurzel=wurzel).fehler)

    def test_probe_sprachbilder_passen_nicht(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp) / "DWIN_SET"
            shutil.copytree(self.dset, d)
            for datei, ort, wort in (("22_Config.bin", seitenbild.VP_KENNUNG * 2, "Kennung im Satz"),
                                     (next(d.glob("35_*.bmp")).name, 200000, "Seite 35: das deutsche Bild")):
                b = bytearray((d / datei).read_bytes())
                b[ort:ort + 900 if ort == 200000 else ort + 1] = bytes(900 if ort == 200000 else 1)
                (d / datei).write_bytes(b)
                self.assertIn(wort, "\n".join(dwin_pruef.pruefen(d, QUELLE, wurzel=WURZEL).fehler))

    def test_probe_kern_weicht_ab(self):
        self.assertEqual(self.pruefer(), "")
        for alt, neu, wort in (("case 13:", "case 113:", "Code 13 kennt weder der Kern noch der ESP"),
                               ("#define S_DATUM 12", "#define S_DATUM 41", "Seite 41 zeigt der Kern"),
                               ("rahmen(0x82, 0x1200)", "rahmen(0x82, 0x1300)", "VP 0x1200 schreibt weder der Kern noch der ESP"),
                               ("#define S_FUELLZEIT 54", "#define S_FUELLZEIT 53", "weichen vom Kern ab"),
                               ("RR_F_PUMPE_PAUSE", "RR_F_NTC_3", "Seite 63 zeigt der Kern")):
            self.assertIn(wort, self.pruefer(kern=(alt, neu)), alt)
        for alt, neu, wort in (("|| t >= 100", "", "Code 100 kennt weder der Kern noch der ESP"),
                               ("(vp >= 0x3000 &&", "(vp >= 0x3800 &&", "VP 0x3000 schreibt weder der Kern noch der ESP"),
                               ("(s >= 24 && s <= 38)", "(s >= 30 && s <= 38)", "auf den Seiten [25], die er nicht zeigen darf"),
                               ("#define RR_SEITE_OHNE_ESP 39", "#define RR_SEITE_OHNE_ESP 40", "Seite 40 zeigt der Kern")):
            self.assertIn(wort, self.pruefer(proto=(alt, neu)), alt)
        # Seite, die das Display selbst wechselt (Status-LED): ohne Eintrag darf dort kein Feld des ESP stehen, mit Eintrag
        # braucht sie den Weg hin und zurück
        text = QUELLE.read_text(encoding="utf-8")
        self.assertIn("auf den Seiten [99], die er nicht zeigen darf", self.pruefer(yaml=text.replace("57, 58, 59, 99]", "57, 58, 59]")))
        self.assertIn("auf den Seiten [51], die er nicht zeigen darf", self.pruefer(yaml=text.replace("esp_selbst: [51, 52, 53, 55, 57, 58, 59, 99]", "esp_selbst: []")))
        self.assertIn("Seite 38: das Display wechselt nicht selbst", self.pruefer(yaml=text.replace("esp_selbst: [51, 52, 53, 55, 57, 58, 59, 99]", "esp_selbst: [51, 52, 53, 55, 57, 58, 59, 99, 38]")))

    def test_probe_seite_fuer_unmoeglichen_fehler(self):
        with tempfile.TemporaryDirectory() as tmp:
            wurzel = Path(tmp)
            shutil.copytree(WURZEL / "firmware/original/kern", wurzel / "firmware/original/kern")
            shutil.copytree(WURZEL / "firmware/gemeinsam", wurzel / "firmware/gemeinsam")
            for f in (wurzel / "firmware/original/kern").glob("*.c"):
                f.write_text(f.read_text(encoding="utf-8").replace("RR_F_SONDE", "RR_F_WASSERMANGEL"), encoding="utf-8")
            self.assertIn("Seiten [73]: diesen Fehler meldet der Kern nicht", "\n".join(dwin_pruef.pruefen(self.dset, QUELLE, wurzel=wurzel).fehler))

    def test_probe_tasten(self):
        roh = (self.dset / "13TouchFile.bin").read_bytes()

        def taste(seite: int, code: int) -> bytes:
            t = [roh[i:i + 32] for i in range(0, len(roh) - 2, 32)             # Eintrag wie dwin_pruef.touch_lesen
                 if roh[i:i + 2] == seite.to_bytes(2, "big") and roh[i + 14:i + 16] == b"\xfe\x05"
                 and roh[i + 20:i + 22] == code.to_bytes(2, "big")]
            self.assertEqual(len(t), 1, (seite, code))
            return t[0]
        ok61, wlan = taste(61, 48), taste(4, 100)
        fall = {"OK fehlt": (ok61, ok61[:20] + b"\0\x31" + ok61[22:], "OK-Taste (Code 48)"),
                "Code unbekannt": (wlan, wlan[:20] + b"\0\x32" + wlan[22:], "Code 50 kennt weder der Kern noch der ESP"),
                "Taste auf 88": (wlan, b"\0\x58" + wlan[2:], "Seite 88: während des Updates antwortet niemand"),
                "Code auf 39": (wlan, b"\0\x27" + wlan[2:], "Seite 39: Code 100, dort antwortet niemand darauf")}
        for name, (alt, neu, wort) in fall.items():
            self.assertEqual(roh.count(alt), 1, name)
            self.assertIn(wort, self.pruefer({"13TouchFile.bin": roh.replace(alt, neu)}), name)

    def test_probe_abdeckung_unter_dem_wort(self):
        # Abdeckung und Sprach-Icon „Aus“ in 14ShowFile.bin vertauscht: Die Abdeckung läge unten, „Aus“ stünde immer da
        els = self.satz["elemente"][2]
        deck = next(e for e in els if (e["vp"], e["v_min"]) == (0x1105, 1))
        wort = next(e for e in els if e["vp"] == 0x1100 and e["x"] >= 90 and 200 < e["y"] < 215)
        roh = (self.dset / "14ShowFile.bin").read_bytes()
        a, b = (dwin_t5.t5_var_icon(e["vp"], e["x"], e["y"], e["v_min"], e["v_max"], e["icon_min"], e["lib"]) for e in (wort, deck))
        self.assertEqual((roh.count(a), roh.count(b)), (1, 1))
        vertauscht = roh.replace(a, b"@" * len(a)).replace(b, a).replace(b"@" * len(a), b)
        self.assertIn("Seite 2: Icons VP 0x1100 und 0x1105 überlappen", self.pruefer({"14ShowFile.bin": vertauscht}))

    def test_probe_frage(self):
        roh = (self.dset / "13TouchFile.bin").read_bytes()

        def taste(code: int) -> bytes:
            t = [roh[i:i + 32] for i in range(0, len(roh) - 2, 32)
                 if roh[i:i + 2] == (54).to_bytes(2, "big") and roh[i + 20:i + 22] == code.to_bytes(2, "big")]
            self.assertEqual(len(t), 1, code)
            return t[0]
        ja, nein = taste(48), taste(49)

        def mit(t: bytes, code: int) -> bytes:
            return t[:20] + code.to_bytes(2, "big") + t[22:]
        for name, neu in (("Nein fehlt", roh.replace(nein, mit(nein, 100))),
                          ("vertauscht", roh.replace(ja, mit(ja, 49)).replace(nein, mit(nein, 48)))):
            self.assertIn("Seite 54: Frage braucht genau Nein", self.pruefer({"13TouchFile.bin": neu}), name)

    def test_probe_zeichen_verrutscht(self):
        roh = bytearray((self.dset / "14ShowFile.bin").read_bytes())
        n, ab = roh[16 + 4 * 25], int.from_bytes(roh[18 + 4 * 25:20 + 4 * 25], "big")
        platz = next(ab + 32 * i for i in range(n) if roh[ab + 32 * i + 6:ab + 32 * i + 8] == b"\x30\x05")
        roh[platz + 9] ^= 1                                                                # x um 1 px
        self.assertRegex(self.pruefer({"14ShowFile.bin": bytes(roh)}), "Kette adresse: .* steht nicht lückenlos")

    def test_probe_text_am_warnzeichen(self):
        roh = bytearray((self.dset / "14ShowFile.bin").read_bytes())
        ab = int.from_bytes(roh[18 + 4 * 61:20 + 4 * 61], "big")                # erster Eintrag der Seite 61: Titel
        roh[ab + 10:ab + 12] = (148).to_bytes(2, "big")                          # y in das Warnzeichen hinein
        self.assertRegex(self.pruefer({"14ShowFile.bin": bytes(roh)}), "Seite 61: Text .* am Warnzeichen")

    # ------------------------------------------------------------ Feste Texte in fünf Sprachen
    SPRACHEN = ["it", "en", "de", "fr", "sv"]            # Reihenfolge der Einstellung „sprache“, so liegen sie im ESP

    def test_feste_seiten_in_jeder_sprache(self):
        self.assertEqual(rb._sprachen(self.r["t5"]["sprache"]), self.SPRACHEN)
        seiten = self.b["sprachseiten"]
        self.assertGreaterEqual(set(seiten), {4, 26, 27, 32, 35, 36, 37, 38})
        for sid, (grund, bilder) in seiten.items():
            bild = [Image.open(io.BytesIO(b)).convert("RGB") for b in bilder]
            self.assertEqual(bild[2].tobytes(), self.satz["seitenbilder"][sid].tobytes(), f"Seite {sid}: Deutsch wie im Satz")
            for s, b in zip(self.SPRACHEN, bild):
                if s != "de":
                    self.assertIsNotNone(ImageChops.difference(b, bild[2]).getbbox(), (sid, s))
        # Jeder Text dieser Seiten hat vier Übersetzungen oder steht als Name in der Tabelle („gleich“)
        sp = self.r["t5"]["sprache"]
        for sid, seite in {x["id"]: x for x in self.r["t5"]["galerie"]["seiten"]}.items():
            for op in rb.t5_seite_ops(self.b["cfg"], seite, sid)[0] if sid in seiten else ():
                if op.get("fest"):
                    for t in rb._op_texte(op):
                        if rb._buchstaben(t):
                            self.assertIn(t, sp["texte"], sid)
                            if sp["texte"][t] != "gleich":
                                self.assertEqual(set(sp["texte"][t]), set(self.SPRACHEN) - {"de"}, t)

    def test_datei_fuer_den_esp_ist_aktuell(self):
        d = seitenbild.DATEI.read_bytes()
        da = seitenbild.lesen(d)
        self.assertEqual(sorted(da), sorted(self.b["sprachseiten"]))
        self.assertEqual(int.from_bytes(d[12:16], "little"), self.b["kennung"])
        for sid, (_, bilder) in self.b["sprachseiten"].items():
            j = [seitenbild.du.jpeg(b) for b in bilder]
            self.assertEqual(da[sid][:2], ([len(x) for x in j], [seitenbild.zlib.crc32(x) for x in j]),
                             f"Seite {sid}: dwin_bau.py --quelle protokoll/dwin_rocket_eigen.yaml --chip t5 neu laufen lassen")
        # nichts geändert: dieselbe Datei
        self.assertEqual(seitenbild.bauen(self.b["sprachseiten"], self.b["kennung"], d), d)

    def test_datei_fuer_den_esp_laesst_platz(self):
        # App-Bereich 3.604.480 Byte. ESP 0.4.20 lässt mit 454 KB Seitenbildern 75 KB frei, seit das Protokoll gepackt und die Software der
        # Hauptplatine nur einmal eingebettet ist. An dieser Grenze bleiben noch rund 39 KB, eine Seite braucht bis zu 28 KB
        self.assertLess(seitenbild.DATEI.stat().st_size, 490_000)

    def test_kennung(self):
        dateien, liste, index = self.b["dateien"], self.b["liste"], self.b["index"]
        seiten = sorted(self.b["sprachseiten"])

        def kennung(d=dateien, li=liste):
            return rb.t5_kennung(seiten, d, li, index)
        self.assertEqual(kennung(), self.b["kennung"])
        name = next(n for n in dateien if n.startswith("35_"))
        self.assertNotEqual(kennung({**dateien, name: dateien[name][:-1] + b"\x01"}), self.b["kennung"], "anderes Bild")
        andere = next(n for n in dateien if n.startswith("02_"))
        self.assertEqual(kennung({**dateien, andere: b""}), self.b["kennung"], "Seite ohne festen Text")
        i = next(i for i, el in enumerate(liste) if el["seite"] == 35)
        self.assertNotEqual(kennung(li=[*liste[:i], {**liste[i], "x": liste[i]["x"] + 1}, *liste[i + 1:]]), self.b["kennung"], "Icon verschoben")

    def fest(self, elemente, liste=(), texte=None) -> str:
        sp = self.b["cfg"]["_sprache"]
        cfg = {**self.b["cfg"], "_sprache": {**sp, "texte": {**sp["texte"], **(texte or {})}}}
        return "\n".join(rb.t5_fest_ueberdeckt(cfg, {35: {"elemente": elemente}}, list(liste), {"s": {"zelle": (20, 20)}}))

    def test_probe_fester_text(self):
        t = {"text": "Wartung", "x": 20, "y": 200, "g": 17, "f": "text", "fest": True}
        self.assertEqual(self.fest([t]), "")
        self.assertEqual(self.fest([t], [{"seite": 35, "x": 200, "y": 190, "satz": "s"}]), "")
        self.assertIn("deckt den festen Text", self.fest([t], [{"seite": 35, "x": 40, "y": 190, "satz": "s"}]))
        self.assertEqual(self.fest([t], [{"seite": 34, "x": 40, "y": 190, "satz": "s"}]), "")
        lang = {"Wartung": {"en": "Maintenance and descaling of the machine", "it": "x", "fr": "x", "sv": "x"}}
        self.assertRegex(self.fest([t], texte=lang), r"^T5 Seite 35 \(en\): .*läuft über den Rand")
        self.assertIn("überlappen", self.fest([t, {**t, "x": 60}]))
        self.assertIn("(fr)", self.fest([t, {**t, "text": "Weiter", "x": 120}], texte={
            "Wartung": {"en": "x", "it": "x", "fr": "Entretien complet", "sv": "x"}, "Weiter": {k: "x" for k in ("en", "it", "fr", "sv")}}))
        with self.assertRaises((KeyError, ValueError)):
            self.fest([{**t, "text": "Nie übersetzt"}])

    def test_probe_grenze_und_ergaenzen(self):
        text = QUELLE.read_text(encoding="utf-8")
        self.assertIn("am Gerät belegt sind Block 90", self.pruefer(yaml=text.replace("belegt: {block: 106", "belegt: {block: 90")))
        self.assertRaises(ValueError, self.pruefer, yaml=text.replace("\neigen:\n", "\nseiten_bis: 98\n\neigen:\n"))

    def test_probe_bau(self):
        # Zeile zu breit, ungleich viele Zeilen, Kette länger als ihre Worte: Der Bau bricht ab
        def bau(aendern) -> str:
            r = copy.deepcopy(self.r)
            r["iconsaetze"].update({k: r["t5"]["galerie"]["iconsaetze"][k] for k in ("esp_ziffer", "esp_punkt", "esp_zeit_ziffer", "esp_zeit_punkt")})
            aendern(r)
            cfg = {**self.b["cfg"], "_eigen": r["eigen"]}
            try:
                rb.ketten_felder(r)
                rb._meldung_ops(cfg, next(s for s in r["t5"]["galerie"]["seiten"] if s["id"] == 61))
            except ValueError as e:
                return str(e)
            return ""

        def meldung(r):
            return next(s for s in r["t5"]["galerie"]["seiten"] if s["id"] == 61)["meldung"]
        self.assertEqual(bau(lambda r: None), "")
        self.assertIn("px breit", bau(lambda r: meldung(r)["tun"]["fr"].__setitem__(0, "Eine viel zu lange Zeile für das Display")))
        self.assertIn("gleich viele", bau(lambda r: meldung(r)["tun"]["sv"].pop()))
        self.assertIn("passt nicht in 14 Worte", bau(lambda r: r["eigen"]["ketten"][0].update(worte=14)))


class FestImBild(unittest.TestCase):
    """fest: True am Text, an der Menüzeile oder als kopf_fest: deutsch ins Seitenbild, ohne Icon und Übersetzung."""

    def test_kein_sprachtext(self):
        self.assertTrue(rb._ist_sprachtext({"text": "Wartung"}))
        self.assertFalse(rb._ist_sprachtext({"text": "Wartung", "fest": True}))
        self.assertFalse(rb._ist_sprachtext({"block": "Wartung", "fest": True}))

    def test_reihe_und_kopf_geben_fest_weiter(self):
        ops = rb._reihe_ops({"reihe": 60, "text": "Wartung", "fest": True, "weiter": True})
        self.assertEqual([o.get("fest") for o in ops if "text" in o], [True])
        self.assertNotIn("fest", rb._reihe_ops({"reihe": 60, "text": "Wartung"})[0])
        cfg = {"_seiten": [], "_bausteine": {}, "_auffang": {"elemente": []}}
        ops, _ = rb.t5_seite_ops(cfg, {"kopf": "Wartung", "kopf_fest": True, "elemente": []}, 35)
        self.assertEqual([o["fest"] for o in ops if "text" in o], [True])


if __name__ == "__main__":
    unittest.main()
