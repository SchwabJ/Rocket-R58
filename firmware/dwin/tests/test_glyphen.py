"""Laufzeittexte Zeichen für Zeichen (Basisgrafik, Typ 0x21): Bildchen-Datei, Element, Umpacken, Vorschau, Tafel im ESP.

    python3 -m unittest test_glyphen        (in firmware/dwin/tests)
"""
from __future__ import annotations

import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from PIL import Image, ImageChops

HIER = Path(__file__).resolve().parent
sys.path.insert(0, str(HIER.parent))

import dwin_bau as db  # noqa: E402
import dwin_pruef as dp  # noqa: E402
import dwin_t5 as t5  # noqa: E402
import dwin_umpacken as du  # noqa: E402
import glyphen as gl  # noqa: E402

CFG = gl.quelle_cfg()
DATEN = gl.datei_bauen(CFG)
FELD = gl.element(0x3A00)


def icon(vp=0x1000, datei=24, i=0, n=2):
    return t5.t5_var_icon(vp, 10, 10, 0, n - 1, i, datei)


class Datei(unittest.TestCase):
    def test_passt_vor_datei_24(self):
        self.assertLessEqual(len(DATEN), du.BLOCK)

    def test_alle_icons_kommen_zurueck(self):
        bilder, soll = gl.lesen(DATEN), gl.icons(CFG)
        self.assertEqual(len(bilder), 1 + 3 * 224 + sum(len(t) for t, _ in gl.EXTRA.values()))
        for i, (a, b) in enumerate(zip(bilder, soll)):
            self.assertEqual(a.size, b.size, i)
            self.assertLess(max(m for _, m in ImageChops.difference(a, b).getextrema()), 9, i)     # RGB565

    def test_transparent_fehlt_keine_tinte(self):
        """Das Display lässt Punkte in der Farbe des ersten Punkts weg. Ist der ein Hauch von Schrift, darf man das nicht sehen"""
        grund = gl.lesen(DATEN)[0].getpixel((0, 0))
        for i, b in enumerate(gl.lesen(DATEN)):
            self.assertLess(max(abs(x - y) for x, y in zip(b.getpixel((0, 0)), grund)), 13, i)

    def test_icon_0_ist_unsichtbar(self):
        im = gl.lesen(DATEN)[0]
        self.assertEqual(im.size, (1, 1))
        self.assertLess(max(abs(x - y) for x, y in zip(im.getpixel((0, 0)), db.Leinwand(CFG, 1, 1, "grund").bild().getpixel((0, 0)))), 9)

    def test_dateiname(self):
        self.assertTrue(t5.T5_DATEIEN.match(gl.NAME))
        for n in ("12_glyphen.BIN", "23_glyphen.HZK", "T5OS_V20.BIN", "DWINOS.BIN", "23_anders.BIN"):
            self.assertIsNone(t5.T5_DATEIEN.match(n), n)


class Schriftbild(unittest.TestCase):
    """Der Text aus Bildchen sieht aus wie derselbe Text im Seitenbild"""

    def test_wie_fest_gemalt(self):
        bilder = gl.lesen(DATEN)
        for t in ("Kaffee-Crema", "Äthiopien Süd ß é", "24.12. 09:08", "18 / 38,5 g", "25–30 s"):
            fest, gesetzt = db.Leinwand(CFG, 320, 40, "grund"), db.Leinwand(CFG, 320, 40, "grund").bild()
            fest.laeufe([{**gl.STILE["text"], "t": t}], 20, 28)
            for x, y, i in gl.setzen("text", t, 20, 28):
                gesetzt.paste(bilder[i], (x, y))
            a, b = fest.bild().convert("L"), gesetzt.convert("L")
            anders = sum(ImageChops.difference(a, b).getdata())
            tinte = sum(ImageChops.difference(a, db.Leinwand(CFG, 320, 40, "grund").bild().convert("L")).getdata())
            self.assertLess(anders / tinte, 0.35, t)


SATZ = HIER.parent / "rocket/B_T5_eigen/DWIN_SET"
REPO = HIER.parents[2]
FAELLE = """
static const rz_t RZ[] = {{1, 0, "Kaffee-Crema", 93, 2, 2000, 3500, 25, 30, 180, 385}, {2, 7, "Äthiopien Süd ß é", 92, 1, 0, 0, 0, 0, 0, 0},
    {3, 0, "WWWWWWWWWWWWWWWW", 88, 0, 0, 0, 10, 60, 185, 0}, {4, 0, "x", 0, 0, 0, 0, 0, 0, 0, 0}, {5, 0, "Übergroß ½ ¥ T7", 94, 2, 500, 9900, 20, 45, 200, 400},
    {6, 0, "Júlia", 90, 0, 0, 0, 0, 0, 0, 0}};
static const sh_t SH[] = {{9, 31, 12, 23, 59, 41, 93, 5}, {8, 1, 1, 0, 0, 7, 0, 0}, {7, 24, 12, 9, 8, 27, 92, 3}, {6, 11, 11, 11, 11, 30, 95, 1}};
static const fall_t FAELLE[] = {%s};
"""


def esp_worte(faelle: list[dict]) -> list[dict[int, int]]:
    """Die Worte, die n_shots.c je Fall ans Display schreibt (derselbe Rahmen wie in werkzeuge/demo/test)"""
    zeilen = [", ".join(f".{k} = {v}" for k, v in {"ziel_von": 25, "ziel_bis": 30, "standard": 1, "aktiv": 1, "rz": "RZ", "n_rz": 6, "sh": "SH",
                                                    "n_sh": 4, "feld": "{23, 48, 25, 12, 2026}", **f}.items()) for f in faelle]
    with tempfile.TemporaryDirectory() as t:
        (Path(t) / "faelle.h").write_text(FAELLE % ", ".join(f"{{{z}}}" for z in zeilen))
        kern = REPO / "firmware/n/components/n_kern"
        subprocess.run(["cc", "-std=c11", "-Wall", "-I", t, "-I", kern / "include", kern / "src/n_shots.c", REPO / "werkzeuge/demo/test/nsh_rahmen.c",
                        "-o", f"{t}/rahmen"], check=True)
        aus = subprocess.run([f"{t}/rahmen"], check=True, capture_output=True, text=True).stdout
    erg = [{} for _ in faelle]
    for z in aus.splitlines():
        i, vp, w = map(int, z.split())
        erg[i][vp] = w
    return erg


def hoechstens(a: Image.Image, b: Image.Image) -> int:
    return max(m for _, m in ImageChops.difference(a, b).getextrema())


class Leiste(unittest.TestCase):
    """Die Leiste der Hauptseite, wie das Display sie zeichnet: Satz und Worte des ESP zusammen. Einmal lagen am Gerät beide
    Leisten übereinander („Jetzt habe ich wieder die doppelte Bar unten“): Icons der Basisgrafik decken nichts zu"""
    @classmethod
    def setUpClass(cls):
        cls.satz = t5.t5_satz_lesen(SATZ)
        n = len(gl.LEISTE_SPRACHEN)
        cls.worte = esp_worte([{"sprache": s, "taste": an} for an in (1, 0) for s in range(n)] +
                              [{"sprache": s, "taste": 1, "gesenkt": 1} for s in range(n)])

    def seite(self, sprache, worte, brett=None):
        """Hauptseite mit den Worten des ESP; brett: Sprache der Hauptplatine (VP 1100)"""
        leiste = {vp: w for vp, w in worte.items() if 0x3D00 <= vp < 0x3D20}
        return t5.rendern(self.satz, 2, {0x1100: sprache if brett is None else brett, **leiste})

    def test_vier_reiter_ohne_rest_der_eingebauten(self):
        for s, name in enumerate(gl.LEISTE_SPRACHEN):
            soll = gl._leiste_malen(CFG, name, zip(gl.LEISTE, gl.LEISTE_MITTEN))
            for brett in range(len(gl.LEISTE_SPRACHEN)):             # auch, solange die Sprachen kurz auseinander sind
                self.assertLess(hoechstens(self.seite(s, self.worte[s], brett).crop((0, 416, 320, 480)), soll), 9, (name, brett))

    def test_abgesenkt_stehen_power_und_aufwaermen_nebeneinander(self):
        """Links „Ein/Aus“ (10, macht die Hauptplatine), rechts golden „Aufwärmen“ (242), die Leiste bleibt. Der Text passt in jeder Sprache"""
        n = len(gl.LEISTE_SPRACHEN)
        for s, name in enumerate(gl.LEISTE_SPRACHEN):
            a = self.seite(s, self.worte[2 * n + s])
            self.assertLess(hoechstens(a.crop((20, 348, 300, 404)), gl._haupt_reihe(CFG, name, "Aufwärmen")), 9, name)
            self.assertLess(hoechstens(a.crop((0, 416, 320, 480)), self.seite(s, self.worte[s]).crop((0, 416, 320, 480))), 9, name)
            gold, power = a.getpixel((130, 376)), a.getpixel((32, 376))
            self.assertTrue(gold[0] > 200 and gold[2] < 120 and power[0] < 120, (name, gold, power))
        tasten = {t["code"]: t["rechteck"] for t in self.satz["tasten"] if t["seite"] == 2 and t["code"] in (10, 242)}
        self.assertEqual({c: tuple(r) for c, r in tasten.items()}, {10: (16, 342, 109, 411), 242: (110, 342, 303, 411)})

    def test_darueber_aendert_sich_nichts(self):
        for s, name in enumerate(gl.LEISTE_SPRACHEN):
            self.assertEqual(hoechstens(self.seite(s, self.worte[s]).crop((0, 0, 320, 416)), self.seite(s, {}).crop((0, 0, 320, 416))), 0, name)

    def test_grund_und_trennlinie_wie_eingebaut(self):
        for s, name in enumerate(gl.LEISTE_SPRACHEN):
            a, b = self.seite(s, self.worte[s]), self.seite(s, {})
            for kasten in ((0, 416, 320, 424), (0, 475, 320, 480), (0, 416, 3, 480)):       # über, unter und neben den Reitern
                self.assertEqual(hoechstens(a.crop(kasten), b.crop(kasten)), 0, (name, kasten))

    def test_eingebaute_leiste_genau_so_gemalt(self):
        for s, name in enumerate(gl.LEISTE_SPRACHEN):
            soll = gl._leiste_malen(CFG, name, [(gl.LEISTE[i], x) for i, x in gl.LEISTE_ALT.items()])
            self.assertLess(hoechstens(self.seite(s, {}).crop((0, 416, 320, 480)), soll), 9, name)

    def test_taste_aus_ist_wie_ohne_esp(self):
        for s, name in enumerate(gl.LEISTE_SPRACHEN):
            self.assertEqual(hoechstens(self.seite(s, self.worte[len(gl.LEISTE_SPRACHEN) + s]), self.seite(s, {})), 0, name)

    def test_gleiche_abstaende_in_jeder_sprache(self):
        """„Die Abstände der Menübar unten passen nicht“"""
        for n, s in enumerate(gl.LEISTE_SPRACHEN):
            im = self.seite(n, self.worte[n]).crop((0, 416, 320, 480))
            tinte = ImageChops.difference(im, Image.new("RGB", im.size, im.getpixel((0, 8)))).convert("L").point(lambda v: 255 * (v > 24))
            for i in range(4):
                l, _, r, _ = tinte.crop((80 * i, 37, 80 * i + 80, 64)).getbbox()
                self.assertTrue(4 <= l and r <= 76, (s, i, l, r))
                self.assertAlmostEqual((l + r) / 2, 40, delta=1.5, msg=(s, i))

    def test_eingebaute_leiste_ist_die_der_seite_2(self):
        g = db.laden(HIER.parents[2] / "protokoll/dwin_rocket.yaml")["t5"]["galerie"]["bausteine"]
        for i, (tab, symbol) in {0: ("g_tab_maschine", "cup"), 2: ("g_tab_soll", "thermo"), 3: ("g_tab_menue", "menue")}.items():
            zeichen, wort = g[tab]
            self.assertEqual((zeichen["symbol"], zeichen["x"] + 13, zeichen["y"]), (symbol, gl.LEISTE_ALT[i], 425))
            self.assertEqual((wort["text"], wort["x"], wort["y"], wort["g"]), (gl.LEISTE[i][1], gl.LEISTE_ALT[i], 467, 14))


class Rezepttasten(unittest.TestCase):
    """„Rezept“ (31): Der Zustand steht auf der Taste, die man drückt, als deckende Kopie von einer nie gezeigten Seite. „Als Standard
    setzen funktioniert nicht … Doch, es funktioniert. Es wird nur doof angezeigt“"""
    FAELLE = ((dict(aktiv=2, standard=2), ()), (dict(aktiv=1, standard=2), ("aktiv",)), (dict(aktiv=2, standard=1), ("standard",)),
              (dict(aktiv=1, standard=1), ("aktiv", "standard")), (dict(aktiv=0, standard=1), ("standard",)),
              (dict(aktiv=1, standard=2, anw=2), ("wartet",)),
              (dict(aktiv=1, standard=1, anw=1), ("aktiv", "standard")), (dict(aktiv=1, standard=1, anw=4), ("standard",)))

    @classmethod
    def setUpClass(cls):
        cls.satz = t5.t5_satz_lesen(SATZ)
        cls.worte = iter(esp_worte([{"rezept": 1, "sprache": s, **f} for s in range(5) for f, _ in cls.FAELLE]))
        cls.bilder = {(s, i): (t5.rendern(cls.satz, 31, {**w, 0x1100: s}), t5.rendern(cls.satz, 31, {**w, 0x1100: s, **dict.fromkeys(range(0x3D60, 0x3D78), 0)}))
                      for s in range(5) for i in range(len(cls.FAELLE)) for w in [next(cls.worte)]}

    def test_jede_taste_zeigt_ihren_zustand(self):
        for (s, i), (mit, ohne) in self.bilder.items():
            offen = {0, 1, 2}
            for z in self.FAELLE[i][1]:
                symbol, wort, reihe, _ = gl.KNOEPFE[z]
                y = gl.KNOPF_Y[reihe]
                soll = gl._knopf_malen(CFG, gl.LEISTE_SPRACHEN[s], z)
                self.assertLess(hoechstens(mit.crop((0, y, 320, y + gl.KNOPF_H)), soll), 9, (s, i, z))
                offen.remove(reihe)
            for reihe in offen:
                kasten = (0, gl.KNOPF_Y[reihe], 320, gl.KNOPF_Y[reihe] + gl.KNOPF_H)
                self.assertEqual(hoechstens(mit.crop(kasten), ohne.crop(kasten)), 0, (s, i, reihe))
            self.assertEqual(hoechstens(mit.crop((0, 0, 320, 310)), ohne.crop((0, 0, 320, 310))), 0, (s, i))        # darüber ändert sich nichts

    def test_nichts_von_der_taste_darunter(self):
        """Der Streifen deckt die eingebaute Taste ganz: rundum bleibt der Grund, nirgends ein Rest des Rands"""
        grund = self.satz["seitenbilder"][31].getpixel((2, 306))
        for z, (_, _, reihe, _) in gl.KNOEPFE.items():
            y = gl.KNOPF_Y[reihe]
            for kasten in ((0, y, 320, y + 1), (0, y + gl.KNOPF_H - 1, 320, y + gl.KNOPF_H), (0, y, 18, y + gl.KNOPF_H), (302, y, 320, y + gl.KNOPF_H)):
                im = self.satz["seitenbilder"][31].crop(kasten)
                self.assertLess(hoechstens(im, Image.new("RGB", im.size, grund)), 9, (z, kasten))

    def test_passt_und_steht_mittig(self):
        for z in gl.KNOEPFE:
            for s in gl.LEISTE_SPRACHEN:
                im = gl._knopf_malen(CFG, s, z).crop((46, 6, 274, 46))
                l, o, r, u = ImageChops.difference(im, Image.new("RGB", im.size, im.getpixel((114, 0)))).convert("L").point(lambda v: 255 * (v > 24)).getbbox()
                self.assertTrue(l >= 4 and r <= 224, (z, s, l, r))
                self.assertAlmostEqual((l + r) / 2, 114, delta=2, msg=(z, s))

    def test_eine_schreibweise(self):
        """Taste, Liste und App nennen dasselbe gleich"""
        quelle = (REPO / "firmware/n/components/n_kern/src/n_shots.c").read_text()
        self.assertIn('[W_AKTIV] = {%s}' % ", ".join(f'"{gl.wort(CFG, "Aktiv", s)}"' for s in gl.LEISTE_SPRACHEN), quelle)
        app = (REPO / "firmware/n/web/seiten/rezepte.js").read_text()
        for w in ("Aktiv", "Standard", "Verwenden"):     # „Als Standard“ ist in der App der Schalter „Standard“
            self.assertIn(f'tr("{w}")', app)


GLAS_H = 196


class BezugMitWaage(unittest.TestCase):
    """Seite 3 mit den Worten des ESP: Zeit und Gewicht nebeneinander, das Glas nach Gewicht, unten „Automatik“ und − +"""
    LAUF = {".da": 1, ".bereit": 1, ".misst": 1, ".tasten": 1, ".art": 1, ".zeit_s": 24, ".netto_dg": 264, ".ziel_dg": 300, ".dosis_dg": 150}
    FAELLE = ({}, {".netto_dg": 888, ".zeit_s": 188, ".ziel_dg": 285}, {".netto_dg": 1200, ".ziel_dg": 2000}, {".ziel_dg": 0}, {".tasten": 0}, {".da": 0, ".bereit": 0, ".misst": 0},
              {".hand": 1}, {".misst": 0}, {".ziel_dg": 444}, {".ziel_dg": 2000})

    @classmethod
    def setUpClass(cls):
        cls.satz = t5.t5_satz_lesen(SATZ)
        worte = iter(esp_worte([{"sprache": s, "bezug": 1, "waage": "{%s}" % ", ".join(f"{k} = {v}" for k, v in {**cls.LAUF, **f}.items())}
                                for s in range(5) for f in cls.FAELLE]))
        cls.worte = {(s, i): {**next(worte), 0x1100: s} for s in range(5) for i in range(len(cls.FAELLE))}

    def malen(self, s, i, **mehr):
        return t5.rendern(self.satz, 3, {**self.worte[s, i], **{int(k[1:], 16): v for k, v in mehr.items()}})

    def test_nichts_vom_bezug_ohne_waage_scheint_durch(self):
        """Die eingebaute Uhr zählt darunter weiter: Unter der Zeile „Bezug läuft“ darf man davon nichts sehen"""
        for s in range(5):
            for i in (0, 1, 2, 4, 6, 7):
                a, b = (self.malen(s, i, x101E=n).crop((0, 80, 320, 480)) for n in (1003, 1088))
                self.assertEqual(hoechstens(a, b), 0, (s, i))

    def test_ohne_zielgewicht_zaehlt_das_glas_weiter(self):
        a, b = (self.malen(2, 3, x101E=n) for n in (1003, 1028))
        self.assertGreater(hoechstens(a.crop((0, 210, 320, 420)), b.crop((0, 210, 320, 420))), 50)
        self.assertEqual(hoechstens(a.crop((0, 80, 320, 142)), b.crop((0, 80, 320, 142))), 0)

    def test_ohne_waage_wie_bisher(self):
        for s in range(5):
            leer = {0x1100: s, 0x101E: 1012}
            nur_ziel = {vp: w for vp, w in self.worte[s, 5].items() if not 0x3E00 <= vp < 0x3F00}
            self.assertEqual(hoechstens(self.malen(s, 5, x101E=1012), t5.rendern(self.satz, 3, {**nur_ziel, **leer})), 0, s)

    def test_glas_steht_im_verhaeltnis_zum_ziel(self):
        def kante(im):
            return next(y for y in range(gl.GLAS_Y + 4, gl.GLAS_Y + GLAS_H) if im.getpixel((200, y))[0] > 180 and im.getpixel((200, y + 2))[0] > 180)
        unten = gl.GLAS_Y + GLAS_H - 2
        self.assertAlmostEqual(unten - kante(self.malen(2, 0)), 264 / 300 * (unten - gl.GLAS_LINIE), delta=2)
        self.assertAlmostEqual(unten - kante(self.malen(2, 2)), 1200 / 2000 * (unten - gl.GLAS_LINIE), delta=2)
        self.assertLessEqual(kante(self.malen(2, 1)), gl.GLAS_Y + 5)             # weit über dem Ziel: voll, nicht darüber hinaus

    def test_nichts_stoesst_an(self):
        for (s, i), w in self.worte.items():
            im = t5.rendern(self.satz, 3, w)
            grund = im.getpixel((2, 150))
            tinte = ImageChops.difference(im, Image.new("RGB", im.size, grund)).convert("L").point(lambda v: 255 * (v > 24))
            self.assertIsNone(tinte.crop((312, 80, 320, 480)).getbbox(), (s, i))     # 8 px Luft zum Rand
            if i in (0, 1, 2, 6, 8, 9):          # Zahl zwischen − und +: rundum Luft
                l, _, r, _ = tinte.crop((194, 430, 262, 470)).getbbox()
                self.assertTrue(l >= 3 and r <= 65, (s, i, l, r))
                sek, gramm = w[0x3E42 + 3 * 3], min(w[0x3E42 + 3 * k] for k in range(4, 8) if w[0x3E44 + 3 * k])
                self.assertGreaterEqual(gramm - sek - 14, 8, (s, i))             # Zeit und Gewicht bleiben getrennt


def spuel_worte(faelle: list[tuple]) -> list[dict[int, int]]:
    """Die Worte aus n_anzeige_wartung.c je (Seite, Sprache, Stand, Züge, Hebel, Zehntelsekunden)"""
    kern, gem = REPO / "firmware/n/components/n_kern", REPO / "firmware/gemeinsam"
    with tempfile.TemporaryDirectory() as t:
        subprocess.run(["cc", "-std=gnu11", "-Wall", "-I", kern / "include", "-I", gem, REPO / "werkzeuge/demo/test/spuel_rahmen.c",
                        *(kern / "src" / f"{n}.c" for n in ("n_anzeige", "n_anzeige_info", "n_anzeige_wartung", "n_shots")), gem / "rr_protokoll.c",
                        "-o", f"{t}/rahmen"], check=True)
        aus = subprocess.run([f"{t}/rahmen"], input="\n".join(" ".join(map(str, f)) for f in faelle), check=True, capture_output=True, text=True).stdout
    erg = [{} for _ in faelle]
    for z in aus.splitlines():
        i, vp, w = map(int, z.split())
        erg[i][vp] = w
    return erg


class Rueckspuelen(unittest.TestCase):
    """Seite 36 und ihre Kopie über 3 und 2 mit den Worten des ESP: immer dieselbe Ansicht mit einer Anweisung und höchstens einer Zahl, in
    fünf Sprachen („die zwei Zahlen laufen entgegengesetzt zueinander“)"""
    AUS, VOR, AN, SIEB, FERTIG = range(5)
    # Name: Stand, Züge, Hebel, Zehntelsekunden seit Hebel oder Ende; Anweisung, Zahl, Taste auf 36
    FAELLE = {"vor Start": ((AUS, 0, 0, -1), None, 0, "Start"), "wartet": ((VOR, 0, 0, -1), None, 0, None), "hoch": ((AN, 0, 0, -1), "hoch", 0, None),
              **{f"spülen {n}": ((2, 2, 1, 105 - 10 * n), "spuelen", n, None) for n in range(1, 11)}, "bei 0": ((AN, 2, 1, 110), "runter", 0, None),
              **{f"pause {n}": ((2, 3, 0, 105 - 10 * n), "pause", n, None) for n in range(1, 11)}, "sieb": ((SIEB, 5, 0, 20), "sieb", 0, "Weiter"),
              "klar": ((AN, 8, 1, 35), "spuelen", 7, None), "fertig": ((FERTIG, 10, 0, 20), "fertig", 0, None)}

    @classmethod
    def setUpClass(cls):
        import dwin_rocket_bau as rb   # noqa: PLC0415
        satz = t5.t5_satz_lesen(SATZ)
        # Das Seitenbild von 36 schreibt der ESP in der eingestellten Sprache ins Display, die Kopie bringt es so mit
        seite = next(s for s in CFG["_seiten"] if s["id"] == 36)
        je_sprache = rb.t5_sprachseiten(CFG, {36: seite})[36][1]
        cls.satz = [{**satz, "seitenbilder": {**dict(enumerate(satz["seitenbilder"])), 36: t5.auf_565(im)}} for im in je_sprache]
        worte = iter(spuel_worte([(seite, s, *f[0]) for s in range(5) for seite in (36, 3, 2) for f in cls.FAELLE.values()]))
        cls.worte = {(s, seite, n): {**next(worte), 0x1100: s} for s in range(5) for seite in (36, 3, 2) for n in cls.FAELLE}

    def malen(self, s, name, seite=36, **mehr):
        return t5.rendern(self.satz[s], seite, {**self.worte[s, seite, name], **{int(k[1:], 16): v for k, v in mehr.items()}})

    def test_genau_eine_anweisung_und_ihre_taste(self):
        for s, sprache in enumerate(gl.LEISTE_SPRACHEN):
            for name, (_, was, zahl, taste) in self.FAELLE.items():
                im = self.malen(s, name)
                if was:
                    symbol, text = gl.SPUEL[was]
                    self.assertLess(hoechstens(im.crop((0, 224, 320, 272)), gl._spuel_text(CFG, text, sprache)), 9, (sprache, name))
                    soll = Image.new("RGB", (320, 160), im.getpixel((2, 70)))
                    soll.paste(gl._spuel_zahl(CFG, zahl), (80, 32)) if zahl else soll.paste(gl._spuel_bild(CFG, symbol), (0, 0))
                    self.assertLess(hoechstens(im.crop((0, 64, 320, 224)), soll), 9, (sprache, name))
                else:
                    self.assertEqual(len(im.crop((0, 64, 320, 280)).getcolors(4096)), 1, (sprache, name))
                if taste:
                    self.assertLess(hoechstens(im.crop((0, 410, 320, 458)), gl._spuel_knopf(CFG, taste, sprache)), 9, (sprache, name))
                else:
                    self.assertEqual(len(im.crop((0, 400, 320, 480)).getcolors(4096)), 1, (sprache, name))

    def test_bezugsseite_und_hauptseite_sehen_aus_wie_36(self):
        """Punkt für Punkt, samt Titel und beiden Zählern. Zeit, Ziel, Glas, Temperaturen und Leiste darunter scheinen nirgends durch"""
        for s, sprache in enumerate(gl.LEISTE_SPRACHEN):
            for name in self.FAELLE:
                if name in ("vor Start", "wartet", "hoch"):
                    continue
                soll = self.malen(s, name)
                if name == "sieb":                # die Taste „Weiter“ erscheint erst, wo sie auch wirkt
                    soll.paste(soll.getpixel((2, 400)), (0, 400, 320, 480))
                for seite in (3, 2):
                    for unten in ({"x101E": 1003, "x1016": 1}, {"x101E": 1028, "x1016": 1, "x1011": 1093, "x1012": 1124}):
                        self.assertLess(hoechstens(self.malen(s, name, seite, **unten), soll), 9, (sprache, name, seite))

    def test_nichts_liegt_ueber_der_ansicht(self):
        """Das Display malt in der Reihenfolge der Elemente: Nach der Kopie darf auf 2 und 3 höchstens noch das leere Gewicht kommen"""
        for seite, vp, danach in ((2, 0x3D00, set()), (3, 0x3E00, {0x3E40})):
            vps = [e["vp"] for e in self.satz[0]["elemente"][seite]]
            self.assertLessEqual(set(vps[vps.index(vp) + 1:]), danach, seite)

    def test_texte_mittig_mit_rand(self):
        for sprache in gl.LEISTE_SPRACHEN:
            for bild in [gl._spuel_text(CFG, t, sprache) for _, t in gl.SPUEL.values()] + [gl._spuel_knopf(CFG, t, sprache) for t in gl.SPUEL_KNOEPFE]:
                grund = Image.new("RGB", bild.size, bild.getpixel((0, 0)))
                l, o, r, u = ImageChops.difference(bild, grund).convert("L").point(lambda v: 255 * (v > 24)).getbbox()
                self.assertTrue(l >= 12 and bild.width - r >= 12 and o >= 1 and u <= bild.height - 1, (sprache, l, o, r, u))
                self.assertAlmostEqual((l + r) / 2, bild.width / 2, delta=3)

    def test_zahlen_gross_und_mittig(self):
        for n in range(1, 11):
            im = gl._spuel_zahl(CFG, n)
            l, o, r, u = ImageChops.difference(im, Image.new("RGB", im.size, im.getpixel((0, 0)))).convert("L").point(lambda v: 255 * (v > 24)).getbbox()
            self.assertTrue(u - o >= 75 and o > 0 and u < im.height and abs((l + r) / 2 - im.width / 2) < 6, (n, l, o, r, u))


class NichtsZugedeckt(unittest.TestCase):
    """Kein Text des ESP verlässt sich darauf, dass ein Zeichen etwas unter sich zudeckt: Transparent und deckend gezeichnet sieht
    jede Seite gleich aus"""
    def test_alle_seiten(self):
        satz = t5.t5_satz_lesen(SATZ)
        faelle, was = [], []
        for s in range(len(gl.LEISTE_SPRACHEN)):
            for f in ({"rezept": 1, "shot": 9}, {"blatt": 1, "rezept": 2, "shot": 8, "manuell": 1, "fahrenheit": 1}, {"verlauf": 1, "rezept": 3, "shot": 7},
                      {"rezept": 5, "shot": 6, "meldung": 1, "aktiv": 5, "standard": 5}, {"rezept": 4, "shot": 7, "meldung": 2, "n_rz": 0}, {"rezept": 6, "verlauf": 1, "n_sh": 0, "meldung": 2, "aktiv": 0},
                      {"rezept": 1, "anw": 4, "shot": 9}):
                waage = {".da": 1, ".bereit": 1, ".misst": 1, ".tasten": 1, ".art": 1, ".zeit_s": 24 + s, ".netto_dg": 264, ".ziel_dg": 300 if len(f) % 2 else 1000, ".dosis_dg": 150,
                         ".ende_art": 3, ".ende_dg": 285, ".ende_s": 30, ".hand": s % 2}
                faelle.append({"sprache": s, "taste": 1, "stellen": '{{185, 385, 25, 30, 93, 2500, 3500}, %d, "%s", false}' % (len(faelle) % 4, "Kaffee-Crema" if s % 2 else ""), "bezug": 1 + s % 2, "waage": "{%s}" % ", ".join(f"{k} = {v}" for k, v in waage.items()), **f})
                was.append((gl.LEISTE_SPRACHEN[s], f))
        gezeigt = dict.fromkeys((3, 26, 31, 33, 57, 58, 99), 0)
        deckend = lambda icon: Image.new("L", icon.size, 255)          # noqa: E731
        for worte, name in zip(esp_worte(faelle), was):
            hand = name[1].get("manuell", 0)
            worte = {**worte, 0x1100: gl.LEISTE_SPRACHEN.index(name[0]), 0x3D46: 2 if hand else 1, 0x3D47: hand}
            for seite in gezeigt:
                wie_geraet = t5.rendern(satz, seite, worte)
                with mock.patch.object(t5, "transparent", deckend):
                    self.assertLess(hoechstens(wie_geraet, t5.rendern(satz, seite, worte)), 13, (seite, name))
                gezeigt[seite] += ImageChops.difference(wie_geraet, t5.rendern(satz, seite, {0x1100: worte[0x1100]})).getbbox() is not None
        self.assertTrue(all(n > 25 for n in gezeigt.values()), gezeigt)


class Tafel(unittest.TestCase):
    def test_grau_reicht_fuer_die_woerter(self):
        """Was n_shots.c grau setzt, sind Ziffern, Datum, das Wort vor dem Namen, „Ohne Rezept“, das Ende auf 99 der Stand auf „Dosis“ und die kleine Zeile bei Brew Ratio"""
        import re
        quelle = (HIER.parents[1] / "n/components/n_kern/src/n_shots.c").read_text()
        for name in ("GESPEICHERT", "ZIEL", "OHNE_REZEPT", "VON_HAND", "GEWICHT", "ZEIT", "BEIDES", "VOLL", "LAUT_REZEPT", "KEINE_ZWEITE", "VERBINDET", "NICHT_DA", "WAAGE_AUS",
                     "AUFSTELLEN", "FUELLEN", "ERST_LEER", "PASST_NICHT", "UNRUHIG", "ERST_VERWENDEN", "LEER_LASSEN", "LEEREN", "WIEDER_AUF", "NACHMAHLEN", "WENIGER", "MENGE_REZEPT", "TAMPERN", "KAFFEE"):
            woerter = re.search(r"\[W_%s\] = \{(.*?)\}" % name, quelle).group(1)
            self.assertLessEqual(set(re.sub(r'[", ]', "", woerter)), {gl.zeichen(c) for c in gl.NUR_GRAU}, name)
        self.assertEqual(len(re.findall(r"NSH_GRAU", quelle)), 19, "neue graue Texte: NUR_GRAU prüfen")

    def test_tafel_im_esp_ist_aktuell(self):
        e = subprocess.run([sys.executable, "-B", str(HIER.parent / "glyphen.py"), "--pruefen"], capture_output=True, text=True, check=False)
        self.assertEqual(e.returncode, 0, e.stderr)


class Umpacken(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.alt, self.neu = (Path(self.tmp.name) / n for n in ("alt", "neu"))
        bild = lambda i: (20, 20, struct.pack(">H", i) * 400)     # noqa: E731
        self.satz(self.alt, [icon()], [bild(1), bild(2)], b"alt")
        self.satz(self.neu, [icon(0x1001), icon(0x1000, i=2), FELD], [bild(8), bild(9), bild(1), bild(2)], DATEN)

    def satz(self, ordner, elemente, bilder, zeichen=None):
        ordner.mkdir()
        (ordner / "14ShowFile.bin").write_bytes(db.show_datei({0: elemente}))
        (ordner / "24_x.ICO").write_bytes(du.ico_bauen(bilder))
        if zeichen:
            (ordner / gl.NAME).write_bytes(zeichen)

    def test_zeichen_bleiben(self):
        erg = du.umpacken(self.alt, self.neu)
        self.assertEqual(du.pruefen(self.neu, erg), 2)
        self.assertIn(FELD, erg["14ShowFile.bin"])
        self.assertEqual(erg[gl.NAME], DATEN)

    def test_andere_zeichen_fallen_auf(self):
        erg = du.umpacken(self.alt, self.neu)
        for falsch in ({**erg, gl.NAME: DATEN[:-1] + b"\x01"}, {k: v for k, v in erg.items() if k != gl.NAME}):
            with self.assertRaisesRegex(ValueError, "Zeichen"):
                du.pruefen(self.neu, falsch)

    def test_grafik_ohne_datei(self):
        (self.neu / gl.NAME).unlink()
        with self.assertRaisesRegex(ValueError, "Zeichen"):
            du.pruefen(self.neu, du.umpacken(self.alt, self.neu))

    def test_icons_auf_dem_platz_der_zeichen(self):
        erg = du.umpacken(self.alt, self.neu)
        erg["23_y.ICO"] = bytes(du.BLOCK)
        with self.assertRaisesRegex(ValueError, "überschneiden"):
            du.pruefen(self.neu, erg)

    def test_luecke_vor_der_naechsten_datei_wird_genutzt(self):
        """Sind die letzten Blöcke voll, kommt Neues hinter eine frühere Datei, soweit vor der nächsten Platz ist"""
        voll = [(250, 250, struct.pack(">H", 100 + i) * 62500) for i in range(1)]
        (self.alt / "126_x.ICO").write_bytes(du.ico_bauen(voll + [(250, 200, struct.pack(">H", 99) * 50000)]))
        (self.neu / "24_x.ICO").write_bytes(du.ico_bauen([(200, 200, struct.pack(">H", i) * 40000) for i in (8, 9)] + [(20, 20, struct.pack(">H", i) * 400) for i in (1, 2)]))
        erg = du.umpacken(self.alt, self.neu)
        self.assertEqual(du.pruefen(self.neu, erg), 2)
        self.assertEqual(erg["126_x.ICO"], (self.alt / "126_x.ICO").read_bytes())
        self.assertGreater(len(erg["24_x.ICO"]), len((self.alt / "24_x.ICO").read_bytes()))

    def test_fremder_typ_faellt_weiter_auf(self):
        (self.neu / "14ShowFile.bin").write_bytes(db.show_datei({0: [icon(0x1001), b"\x5a\x12" + FELD[2:]]}))
        with self.assertRaisesRegex(ValueError, "kein variables Icon"):
            du.umpacken(self.alt, self.neu)


class Vorschau(unittest.TestCase):
    def satz(self):
        p = dp.Pruefung()
        with tempfile.TemporaryDirectory() as t:
            f = Path(t) / "14ShowFile.bin"
            f.write_bytes(db.show_datei({0: [FELD]}))
            el = dp.show_lesen(f, p, laenge=8)
        self.assertEqual(p.fehler, [])
        return {"seitenbilder": [Image.new("RGB", (320, 480), "red")], "elemente": el, "icons": {}, "glyphen": gl.lesen(DATEN), "c22": bytes(0x20000)}

    def malen(self, *worte):
        return t5.rendern(self.satz(), 0, {0x3A00 + i: w for i, w in enumerate(worte)})

    def test_setzt_zeichen(self):
        i = 1 + ord("M") - 0x20
        im = self.malen(0x1707, 2, 100, 50, i, 0, 0, 0)
        self.assertEqual(ImageChops.difference(im, Image.new("RGB", (320, 480), "red")).crop((1, 1, 320, 480)).getbbox(),
                         (99, 49, 99 + gl.lesen(DATEN)[i].width, 49 + gl.lesen(DATEN)[i].height))

    def test_nichts_ohne_befehl(self):
        self.assertIsNone(ImageChops.difference(self.malen(0, 0, 5, 5, 40), Image.new("RGB", (320, 480), "red")).getbbox())


if __name__ == "__main__":
    unittest.main()
