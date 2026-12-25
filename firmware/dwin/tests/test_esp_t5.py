"""ESP-Satz auf dem DWIN T5 (dwin_esp_t5.py, protokoll/dwin.yaml › t5).

    cd firmware/dwin/tests && python3 -m unittest test_esp_t5

Die Klassen teilen nichts und schreiben nur in eigene Wegwerf-Ordner, sie dürfen also gleichzeitig laufen, zum Beispiel
„test_esp_t5.Satz“ (baut den Satz, rund 1 min) neben den übrigen. Zahlen, Zielband und Pruefer lesen den gebauten Satz
im Projekt; dass er zur Quelle passt, prüft Satz.
"""
from __future__ import annotations

import copy
import functools
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from PIL import Image, ImageChops

HIER = Path(__file__).resolve().parent
sys.path.insert(0, str(HIER.parent))
import dwin_bau as db  # noqa: E402
import dwin_esp_t5 as esp  # noqa: E402
import dwin_pruef as dp  # noqa: E402
import dwin_t5 as t5  # noqa: E402

DSET = esp.ZIEL / "DWIN_SET"
BRAUCHT_SATZ = unittest.skipUnless(DSET.is_dir(), "der gebaute Satz liegt nicht bei")
VERSATZ = {"A": 0, "B": 20, "C": 40}


@functools.lru_cache(maxsize=None)
def _projekt() -> dict:
    """Der gebaute Satz im Projekt, einmal gelesen. Wer etwas ändert, nimmt eine Kopie."""
    return t5.t5_satz_lesen(DSET)


def _wert(zeile: str) -> str:
    return re.sub(r"\s*(/\*.*?\*/|//.*)", "", zeile).split(maxsplit=2)[2].strip()


def _tinte(unterschied: Image.Image, anteil: float) -> tuple | None:
    """Rechteck der Pixel, die sich mindestens um diesen Anteil des größten Unterschieds abheben (ohne Kantenglättung)."""
    r, g, b = unterschied.split()
    d = ImageChops.lighter(ImageChops.lighter(r, g), b)
    grenze = max(1, anteil * d.getextrema()[1])
    return d.point(lambda v: 255 if v >= grenze else 0).getbbox()


class Quelle(unittest.TestCase):
    """Block t5 über dwin.yaml gelegt, ohne Bau."""

    @classmethod
    def setUpClass(cls):
        cls.cfg = db.laden()
        cls.q = esp.quelle(cls.cfg)

    def test_quelle_laesst_dwin_yaml_in_ruhe(self):
        self.assertEqual(self.cfg, db.laden())
        ohne = {k: v for k, v in self.cfg.items() if k != "t5"}
        self.assertEqual(db.header_bauen(ohne), db.header_bauen(self.cfg))   # der T5L-Satz liest den Block nie

    def test_alte_werte_behalten_ihren_index(self):
        def je_ton(cfg, satz):
            erg = {}
            for w in db.satz_werte(cfg, satz):
                erg.setdefault(w.get("ton"), []).append((w.get("name"), w.get("zahl")))
            return erg
        for n, satz in self.cfg["iconsaetze"].items():
            alt, neu = je_ton(self.cfg, satz), je_ton(self.q, self.q["iconsaetze"][n])
            if n == "ziel_marke":                    # neu mit zwei Stufen der Skala, die erste ist die bisherige
                self.assertEqual((list(alt), list(neu)), ([None], ["kurz", "lang"]))
                self.assertEqual(neu["kurz"], neu["lang"])
                alt = {"kurz": alt[None]}
            for ton, werte in alt.items():
                self.assertEqual(neu[ton][:len(werte)], werte, (n, ton))
        alt = {f["name"]: f["vp"] for f in db.felder_mit_vp(self.cfg)}
        neu = {f["name"]: f["vp"] for f in db.felder_mit_vp(self.q)}
        self.assertEqual({n: neu[n] for n in alt}, alt)
        self.assertEqual(sorted(set(neu.values()) - set(alt.values())), list(range(0x515F, 0x5166)))

    def test_werte_dazu_und_statt_gegenprobe(self):
        satz = {"werte": [{"name": "a", "t": "x"}, {"name": "b", "t": "y"}]}
        erg = esp._satz_legen(satz, {"werte_dazu": [{"name": "c", "t": "z"}], "werte_statt": {"a": {"t": "neu"}}})
        self.assertEqual([(w["name"], w["t"]) for w in erg["werte"]], [("a", "neu"), ("b", "y"), ("c", "z")])
        self.assertEqual(satz["werte"][0]["t"], "x")
        with self.assertRaisesRegex(ValueError, "gibt es schon"):
            esp._satz_legen(satz, {"werte_dazu": [{"name": "b"}]})
        with self.assertRaisesRegex(ValueError, "gibt es nicht"):
            esp._satz_legen(satz, {"werte_statt": {"c": {"t": "z"}}})

    def test_header_im_projekt_aktuell(self):
        self.assertEqual(esp.HEADER.read_text("utf-8"), esp.header_bauen(self.cfg, self.q),
                         "python3 firmware/dwin/dwin_bau.py --chip t5")

    def test_header_aendert_nur_das_noetige(self):
        alt = esp._defines(db.HEADER.read_text("utf-8"))
        text = esp.HEADER.read_text("utf-8")
        neu = esp._defines(text)
        anders = {n for n in neu if n in alt}
        ganze_zahl = {f"DW_{n}_{m}" for m in ("B0_BIS", "ANZAHL") for n in (
            "IST_B", "HEUTE_B", "LETZTER_B", "SOLL_B", "SHOT_TEMP_B", "TIMER_B", "LETZTER_SHOT_B", "NUMMER_B", "IST_TON_B")}
        self.assertEqual(anders, {"DW_SEITEN_ANZAHL", "DW_HINWEIS_ANZAHL", "DW_URTEIL_ANZAHL", "DW_URTEIL_GROSS_ANZAHL",
                                  "DW_ZIEL_MARKE_B0_BIS", "DW_ZIEL_MARKE_ANZAHL", "DW_IST_TON_B_JE_TON"} | ganze_zahl)
        for n in anders:
            self.assertIn(f"#undef {n}\n#define {n} ", text)
            self.assertNotEqual(_wert(alt[n]), _wert(neu[n]))

    @unittest.skipUnless(shutil.which("cc"), "kein C-Compiler")
    def test_header_kompiliert(self):
        with tempfile.TemporaryDirectory() as tmp:
            c = Path(tmp) / "t.c"
            c.write_text('#include "dwin_t5.h"\n_Static_assert(DW_T5 && DW_CRC && DW_SEITEN_ANZAHL == 12 && '
                         'DW_SEITEN_ANZAHL <= DW_AUSSEHEN_B_VERSATZ && DW_VP_ZIEL_WARN_B == 0x5164 && DW_VP_SKALA == 0x5165, "");\n'
                         # Regel für alle Zahlenpaare (LIESMICH.md, Änderungen in N): beide Sätze mit derselben Zeile
                         "#define B(s, n) (DW_##s##_B0_AB + (DW_##s##_B0_BIS > 9 ? (n) : (n) % 10))\n"
                         '_Static_assert(B(TIMER_B, 27) == 28 && B(NUMMER_B, 7) == 9 && B(ZIEL_ZAHL_B, 45) == 46, "");\n'
                         '_Static_assert(DW_ZIEL_MARKE_JE_TON == DW_ZIEL_MARKE_B0_AB + 51 && DW_SKALA_LANG == 1, "");\n'
                         "int main(void) { return DW_HELLIGKEIT_MAX - 63; }\n")
            r = subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-fsyntax-only", f"-I{esp.HEADER.parent}", str(c)],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)

    def test_farben_liegen_auf_rgb565(self):
        for b in (self.q, self.q["crema"], self.q["glimm"]):
            for n in b["farben"]:
                c = db.farbe({"farben": b["farben"]}, n)
                im = Image.new("RGB", (8, 8), c)
                self.assertEqual(t5.auf_565(im).tobytes(), im.tobytes(), n)
                self.assertEqual(t5.dither_weich(im).tobytes(), im.tobytes(), f"{n}: Fläche bleibt glatt")
        for n in ("grund", "kachel", "linie"):       # Klar bleibt neutral grau (gerundet wäre #1C1C1F bläulich)
            r, g, b = db.farbe(self.q, n)
            self.assertLessEqual(max(r, g, b) - min(r, g, b), 1, n)

    def test_dither_trifft_das_mittel(self):
        im = Image.new("RGB", (256, 4))
        im.putdata([(x, x, x) for _ in range(4) for x in range(256)])
        breit = im.resize((1024, 4), Image.NEAREST)          # je Wert ein Feld 4 × 4
        weich = t5.dither_weich(breit)
        self.assertEqual(t5.auf_565(weich).tobytes(), weich.tobytes())
        for x in range(256):
            for c in range(3):
                mittel = sum(weich.getpixel((4 * x + i, y))[c] for i in range(4) for y in range(4)) / 16
                self.assertLessEqual(abs(mittel - x), 0.6, (x, c))

    def test_zeitleiste_wie_die_beispiele_im_t5l_satz(self):
        je = {d["name"]: d["werte"] for d in self.cfg["demo"]}
        self.assertEqual(esp.shot_werte([18, 25, 30, 35])["zeitleiste"], je["shot"]["zeitleiste"])
        self.assertEqual(esp.shot_werte([27, 25, 30, 35])["zeitleiste"], je["ergebnis"]["zeitleiste"])
        self.assertEqual(esp.shot_werte([34, None, None, None])["zeitleiste"], je["ergebnis_ohne_ziel"]["zeitleiste"])

    def test_stufe_der_skala(self):
        """Lang, sobald Ziel bis oder zu lang ab über 40 s liegt; ohne Ziel zählt nur zu lang ab."""
        for bis, warn, stufe in ((30, 35, "kurz"), (40, 40, "kurz"), (30, None, "kurz"), (None, None, "kurz"),
                                 (41, 41, "lang"), (30, 41, "lang"), (50, 60, "lang"), (None, 45, "lang")):
            von = None if bis is None else bis - 5
            w = esp.shot_werte([12, von, bis, warn])
            self.assertEqual((esp.skala_stufe(bis, warn), w["skala"]), (stufe, stufe), (bis, warn))
            for n in ("ziel_marke_von", "ziel_marke_bis"):
                self.assertTrue(w[n].startswith(f"{stufe}:"), (bis, warn))

    def test_band_und_fuellung_mit_derselben_rundung(self):
        """Genau bei „von“ erreicht die Füllung das Band, bei „bis“ sein Ende; auch 1 s Ziel bleibt zu sehen."""
        for stufe, ende in esp.SKALA.items():
            for von in range(10, ende):
                for bis in (von + 1, min(von + 5, ende)):
                    band = lambda sek: [w % 5 for w in esp._zeitleiste(sek, von, bis, stufe)]     # noqa: E731
                    voll = lambda sek: sum(w % 10 >= 5 for w in esp._zeitleiste(sek, von, bis, stufe))   # noqa: E731
                    stellen = [i for i, z in enumerate(band(0)) if z]
                    self.assertGreaterEqual(len(stellen), 1, (stufe, von, bis))
                    self.assertEqual(stellen, list(range(stellen[0], stellen[-1] + 1)))
                    self.assertEqual(voll(von), stellen[0], (stufe, von, bis))
                    if bis > von + 1:
                        self.assertEqual(voll(bis), stellen[-1] + 1, (stufe, von, bis))
            self.assertEqual(sum(w % 10 >= 5 for w in esp._zeitleiste(ende, None, None, stufe)), 40)
            self.assertLess(sum(w % 10 >= 5 for w in esp._zeitleiste(ende - 2, None, None, stufe)), 40)

    def test_zielbereich_wie_die_regeln(self):
        """Zahlen für jedes Ziel, das die Regeln zulassen (protokoll.yaml), in jedem Aussehen."""
        regeln = db.protokoll()["regeln"]
        von, bis = regeln["shot.ziel_von_s"]["bereich"][0], regeln["shot.ziel_bis_s"]["bereich"][1]
        for k in "ABC":
            cfg = db.aussehen_cfg(self.q, k)
            for f, o, saetze in db.orte_liste(self.q, k):
                if f["name"] in ("ziel_marke_von", "ziel_marke_bis"):
                    zahlen = {w.get("zahl") for w in db.satz_werte(cfg, cfg["iconsaetze"][saetze[0]])} - {None}
                    self.assertEqual(zahlen, set(range(int(von), int(bis) + 1)), (k, saetze[0]))

    def test_texte_typografisch(self):
        def texte(o):
            if isinstance(o, dict):
                for k, v in o.items():
                    if k in ("t", "text") and isinstance(v, str):
                        yield v
                    else:
                        yield from texte(v)
            elif isinstance(o, list):
                for v in o:
                    yield from texte(v)
        for t in texte({k: v for k, v in self.q.items() if k != "_t5"}):
            self.assertNotRegex(t, r"['\"]|\.\.\.| - ", t)


class Satz(unittest.TestCase):
    """Baut den ganzen Satz einmal und vergleicht ihn mit dem im Projekt."""

    @classmethod
    def setUpClass(cls):
        cls.b = esp.satz_bauen()

    @BRAUCHT_SATZ
    def test_projekt_aktuell(self):
        ist = {p.name: p.read_bytes() for p in DSET.iterdir() if p.is_file()}
        ab = [n for n in sorted(set(ist) | set(self.b["dateien"])) if ist.get(n) != self.b["dateien"].get(n)]
        self.assertEqual(ab, [], "python3 firmware/dwin/dwin_bau.py --chip t5")

    def test_belegung(self):
        """Blöcke 24–106 und 4 MB je ICO sind am Gerät belegt (Satz direkt an der Rocket), dazu 100 Seiten."""
        bel = self.b["belegung"]
        self.assertEqual(sorted(bel), ["A", "B", "C"])
        self.assertEqual(bel["A"]["von"], 24)
        self.assertLessEqual(bel["C"]["bis"], 106)
        for n, inhalt in self.b["dateien"].items():
            if n.endswith(".ICO"):
                self.assertLessEqual(len(inhalt), 16 * db.SEKTOR, n)
        self.assertEqual(sum(n.endswith(".bmp") for n in self.b["dateien"]), 100)
        self.assertFalse([n for n in self.b["dateien"] if n.upper().endswith((".CFG", ".ICL"))])
        self.assertLessEqual(max(self.b["elemente"].values()), esp.ELEMENTE_MAX)

    def test_zu_viele_elemente_faellt_auf(self):
        alt, esp.ELEMENTE_MAX = esp.ELEMENTE_MAX, 40
        try:
            q = db.laden()
            q["t5"]["iconsaetze"] = {n: {k: v for k, v in s.items() if k not in ("spalten", "streifen", "kacheln")}
                                     for n, s in q["t5"]["iconsaetze"].items()}
            for k in "BC":
                q["aussehen"]["saetze"][k]["da"] = False
            with self.assertRaisesRegex(ValueError, "Mehr als 40 Elemente"):
                esp.satz_bauen(q)
        finally:
            esp.ELEMENTE_MAX = alt

    def test_neue_texte_nicht_angeschnitten(self):
        """Oberste und unterste Zeile jedes neuen Icons sind Grund (höchstens geglättete Kante, in C ein Hauch Schein)."""
        for b in self.b["bauten"]:
            satz_von = {e["name"]: z["b"] for z in b["zahlen"] for e in z["elemente"]}
            for n in ("hinweis_info", "ziel_text_von", "ziel_text_bis", "ziel_zeile_von", "ziel_zeile_bis",
                      "c_ziel_von", "c_ziel_bis", "b_marke_klein", "skala", "c_skala_shot",
                      *(n for n, b_satz in satz_von.items() if b_satz == "ziel_zahl_b")):
                s = b["index"].get(n)
                if not s:
                    continue
                w, h = s["zelle"]
                grund = db.farbe(b["cfg"], b["cfg"]["iconsaetze"][satz_von.get(n, n)]["grund"])
                for i in range(s["erstes"], s["erstes"] + s["anzahl"]):
                    im = ImageChops.difference(b["icons"][i], Image.new("RGB", (w, h), grund))
                    for y in (0, h - 1):
                        rand = max(v for _, v in im.crop((0, y, w, y + 1)).getextrema())
                        self.assertLessEqual(rand, 34 if b["k"] == "C" else 24, (b["k"], n, i - s["erstes"], y))


@BRAUCHT_SATZ
class Zielband(unittest.TestCase):
    """Zielband, Linien, Zahlen und Text folgen den Werten, die N schickt. Gelesen aus dem gebauten Satz."""

    ZIELE = ((20, 25), (25, 30), (30, 35), (22, 36), (39, 40), (45, 50), (30, 47), (58, 60))

    @classmethod
    def setUpClass(cls):
        cls.q = esp.quelle()
        cls.satz = _projekt()
        cls.vp = {f["name"]: f["vp"] for f in db.felder_mit_vp(cls.q)}

    def _bild(self, k, seite, shot, stufe=None):
        """Seite mit den Werten, die N schreibt: Zielmarke = Stufe · 52 + (leer, 10, 11, …), Zahlen = Index der 0 + n."""
        werte = esp.shot_werte(shot)
        lang = {"kurz": 0, "lang": 1}[stufe or werte["skala"]]
        _, von, bis, warn = shot
        band = werte["ziel_info"] == "leer"
        vps = {self.vp["zeitleiste"] + i: v for i, v in enumerate(werte["zeitleiste"])}
        vps[self.vp["skala"]] = lang
        for n, z in (("ziel_marke_von", von), ("ziel_marke_bis", bis)):
            vps[self.vp[n]] = 52 * lang + (z - 9 if band else 0)
        for n, z in (("von", von), ("bis", bis), ("warn", warn)):
            vps[self.vp[f"ziel_{n}_b"]] = 0 if z is None else z + 1
        return t5.rendern(self.satz, VERSATZ[k] + seite, vps)

    @staticmethod
    def _stelle(sek, bis, warn=0):
        return round(sek * 40 / (60 if max(bis, warn) > 40 else 40))

    def _gruen(self, k, im, kasten):
        """Spalten und Zeilen im Kasten, in denen die Farbe „bereit“ vorkommt."""
        farben = self.q["farben"] if k == "A" else self.q["crema"]["farben"]
        ziel = db.farbe({"farben": farben}, "bereit")
        px = im.load()
        x0, y0, x1, y1 = kasten
        treffer = [(x, y) for y in range(y0, y1) for x in range(x0, x1)
                   if max(abs(a - b) for a, b in zip(px[x, y], ziel)) <= 12]
        return sorted({x for x, _ in treffer}), sorted({y for _, y in treffer})

    def test_leiste_in_klar(self):
        for seite, y in ((5, 311), (11, 80)):
            for von, bis in self.ZIELE:
                for warn in (bis, 60):
                    xs, _ = self._gruen("A", self._bild("A", seite, [0, von, bis, warn]), (20, y, 300, y + 22))
                    soll = [20 + 7 * self._stelle(s, bis, warn) for s in (von, bis)]
                    self.assertEqual([xs[0], xs[-1] + 1], soll, (seite, von, bis, warn))
            xs, _ = self._gruen("A", self._bild("A", seite, [0, None, None, None]), (20, y, 300, y + 22))
            self.assertEqual(xs, [])

    def test_linien_in_der_tasse(self):
        for seite, oben, ende, reihe in ((5, 224, 22, 4), (11, 60, 18, 3)):
            unten = oben + 2 * ende + 38 * reihe
            for von, bis in self.ZIELE:
                im = self._bild("B", seite, [0, von, bis, bis])
                _, ys = self._gruen("B", im, (60, oben + 3, 260, unten - 3))
                # Grenze unter der Sekunde s; das letzte Stück reicht bis zum Rand der Tasse
                kante = lambda s: (oben + 2 if self._stelle(s, bis) == 40        # noqa: E731
                                   else unten - ende - reihe * (self._stelle(s, bis) - 1))
                if bis in (40, 60):                                      # Linie am Rand der Tasse, nur die Zahl prüfen
                    ys = [kante(bis), kante(bis) + 1, kante(von) - 2, kante(von) - 1]
                self.assertEqual(ys, [kante(bis), kante(bis) + 1, kante(von) - 2, kante(von) - 1], (seite, von, bis))
                for x0, n in ((10, von), (282, bis)):                    # Zahl daneben, mittig auf ihrer Linie
                    _, ys = self._gruen("B", im, (x0, oben - 8, x0 + 24, unten))
                    self.assertLessEqual(abs((ys[0] + ys[-1]) / 2 - kante(n)), 1.5, (seite, n))

    def test_segmente_in_glimmlicht(self):
        for seite, y in ((5, 268), (11, 60)):
            grund = self._bild("C", seite, [0, None, None, None])
            for von, bis in self.ZIELE:
                kasten = (17, y, 303, y + 24)
                ab = ImageChops.difference(self._bild("C", seite, [0, von, bis, bis]).crop(kasten), grund.crop(kasten))
                box = ab.convert("L").point(lambda v: 255 if v > 24 else 0).getbbox()      # ohne geglättete Kanten
                self.assertEqual((box[0] + 17, box[2] + 17 + 3), tuple(21 + 7 * self._stelle(s, bis) for s in (von, bis)),
                                 (seite, von, bis))

    def test_text_auf_shot(self):
        """„Ziel 20–25 s“ mittig unter den Sekunden, für jedes Ziel anders, ohne Ziel „Kein Zielfenster“."""
        for k, y in (("A", 262), ("B", 190)):
            grund = db.farbe({"farben": self.q["farben"] if k == "A" else self.q["crema"]["farben"]}, "grund")
            bilder = set()
            for shot in ([0, None, None, None], *([0, v, b, b] for v, b in (*self.ZIELE, (10, 11), (41, 51), (59, 60)))):
                im = self._bild(k, 5, shot).crop((12, y, 308, y + 22))
                box = _tinte(ImageChops.difference(im, Image.new("RGB", im.size, grund)), 0.35)
                self.assertLessEqual(abs(12 + (box[0] + box[2]) / 2 - 160), 1, (k, shot))
                bilder.add(im.tobytes())
            self.assertEqual(len(bilder), 1 + len(self.ZIELE) + 3, k)

    def test_ziel_ueber_40_s_braucht_die_lange_skala(self):
        """Gegenprobe: Ziel 45–50 s mit der kurzen Skala zeigt an der Tasse keine Zahl, mit der langen beide."""
        for seite, y0, y1 in ((5, 216, 424), (11, 52, 214)):
            kurz, lang = (self._bild("B", seite, [0, 45, 50, 60], s) for s in ("kurz", "lang"))
            for x0 in (10, 282):
                self.assertEqual(self._gruen("B", kurz, (x0, y0, x0 + 28, y1)), ([], []))
                self.assertNotEqual(self._gruen("B", lang, (x0, y0, x0 + 28, y1)), ([], []))

    def test_beschriftung_der_skala(self):
        """Klar und Glimmlicht: 10 · 20 · 30 · 40 s oder 15 · 30 · 45 · 60 s, sonst ändert sich auf der Seite nichts."""
        for k, seite, y0, y1 in (("A", 5, 338, 356), ("A", 11, 107, 125), ("C", 5, 300, 320), ("C", 11, 92, 112)):
            im = [t5.rendern(self.satz, VERSATZ[k] + seite, {self.vp["skala"]: w}) for w in (0, 1)]
            box = ImageChops.difference(*im).getbbox()
            self.assertTrue(78 <= box[0] and y0 <= box[1] and box[3] <= y1 and box[2] <= 301, (k, seite, box))
            self.assertGreater(box[2] - box[0], 180, (k, seite))
        for seite in (5, 11):
            self.assertNotIn(self.vp["skala"], {e["vp"] for e in self.satz["elemente"][VERSATZ["B"] + seite]})

    def test_ziel_in_glimmlicht_beginnt_unter_dem_wort(self):
        """„25–30“ und „–“ beginnen für jedes Ziel an der linken Kante von „ZIEL“."""
        wort = None
        for von, bis in [(None, None), *((v, min(60, v + d)) for v in range(10, 60) for d in (1, 5))]:
            im = self._bild("C", 5, [0, von, bis, bis])
            kante = lambda y0, y1: im.crop((0, y0, 160, y1)).convert("L").point(    # noqa: E731
                lambda v: 255 if v > 90 else 0).getbbox()[0]
            wort = wort or kante(350, 366)
            self.assertLessEqual(abs(kante(376, 434) - wort), 1, (von, bis))

    def test_zahlen_der_seite_shot_ziel(self):
        """Jede Zeile zeigt ihren Wert: ändert sich nur einer, ändert sich nur diese Zeile."""
        for k in "ABC":
            basis = self._bild(k, 11, [None, None, None, 40])
            orte = {z["feld"]: z["ort"]["y"] for z in self.q["_zahlen"][k] if 11 in z["ort"]["seiten"]}
            for n, shot in (("warn", [None, None, None, 39]), ("von", [None, 25, None, 40]), ("bis", [None, None, 30, 40])):
                box = ImageChops.difference(basis, self._bild(k, 11, shot)).getbbox()
                self.assertIsNotNone(box, (k, n))
                self.assertGreaterEqual(box[1], orte[f"ziel_{n}_b"], (k, n))
                self.assertLess(box[3], orte[f"ziel_{n}_b"] + 65, (k, n))
                self.assertLess(box[2], 145, (k, n))


@BRAUCHT_SATZ
class Zahlen(unittest.TestCase):
    """Lage jeder Zahl, gemessen am gebauten Satz: linksbündig an der Kante der Beschriftung, sonst mittig oder an einer
    festen rechten Kante, für „–“ und alle Zahlen mit 1, 2 und 3 Stellen, in jedem Aussehen höchstens 1 px daneben."""

    MITTE = {("A", 8, "kaffee_ist_b"): 83, ("A", 8, "dampf_ist_b"): 237,       # Karten 12–154 und 166–308
             ("B", 8, "kaffee_ist_b"): 88, ("B", 8, "dampf_ist_b"): 232}       # unter Tasse 62–114 und Röhre 172–292
    # Beschriftung im Seitenbild, an deren Tinte die Zahl beginnt oder endet
    WORT = {("A", 11, "ziel_von_b"): (20, 152, 150, 172), ("A", 11, "ziel_bis_b"): (20, 244, 150, 264),
            ("A", 11, "ziel_warn_b"): (20, 336, 150, 356),
            ("B", 1, "kaffee_ist_b"): (10, 98, 150, 114), ("B", 1, "dampf_ist_b"): (10, 270, 150, 286),
            ("B", 11, "ziel_von_b"): (10, 232, 150, 246), ("B", 11, "ziel_bis_b"): (10, 303, 150, 317),
            ("B", 11, "ziel_warn_b"): (10, 374, 150, 388),
            ("C", 1, "dampf_ist_b"): (10, 246, 150, 262), ("C", 8, "kaffee_ist_b"): (10, 282, 150, 298),
            ("C", 8, "dampf_ist_b"): (170, 282, 319, 298), ("C", 5, "letzter_shot_b"): (170, 350, 319, 366),
            ("C", 11, "ziel_von_b"): (10, 136, 150, 152), ("C", 11, "ziel_bis_b"): (10, 234, 150, 250),
            ("C", 11, "ziel_warn_b"): (10, 332, 150, 348)}
    # Ohne Einheit und laufend: Die Stelle der letzten Ziffer bleibt stehen, die schmale „1“ und die breite „4“ füllen sie
    # nicht gleich. Gemessen wird deshalb das Mittel der Zehner-Reihe ohne die „1“; auf der Seite Ergebnis steht die Zeit
    # still, dort sind 11, 21, 31, 41 und 51 (eins_bis) für sich ausgerichtet und einzeln gemessen
    LAUFEND = {("C", "timer_b")}

    @classmethod
    def setUpClass(cls):
        cls.q = esp.quelle()
        cls.vp = {f["name"]: f["vp"] for f in db.felder_mit_vp(cls.q)}

    def _bild(self, satz, seite, vp, wert):
        """Unterschied zum Seitenbild, wenn nur diese VP etwas zeigt."""
        grund = satz["seitenbilder"][seite]
        im = grund.copy()
        for e in satz["elemente"][seite]:
            if e["vp"] == vp and e["v_min"] <= wert <= e["v_max"]:
                im.paste(satz["icons"][e["lib"]][e["icon_min"] + wert - e["v_min"]], (e["x"], e["y"]))
        return ImageChops.difference(im, grund)

    def _orte(self):
        for k in "ABC":
            cfg = db.aussehen_cfg(self.q, k)
            for z in self.q["_zahlen"][k]:
                werte = db.satz_werte(cfg, cfg["iconsaetze"][z["b"]])
                for seite in z["ort"]["seiten"]:
                    yield k, seite, z, werte

    def _abweichungen(self, satz, k, seite, z, werte) -> tuple[list, set]:
        """(mehr als 1 px daneben, geprüfte Stellenzahlen; 0 = „–“)."""
        art = next(a for a in ("links", "mitte", "rechts") if a in z["ort"])
        schluessel = (k, seite, z["feld"])
        if art == "mitte":
            soll = self.MITTE.get(schluessel, 160)
        elif schluessel in self.WORT:
            wort = satz["seitenbilder"][VERSATZ[k] + seite].crop(self.WORT[schluessel])
            box = _tinte(ImageChops.difference(wort, Image.new("RGB", wort.size, wort.getpixel((0, 0)))), 0.5)
            soll = self.WORT[schluessel][0] + box[0 if art == "links" else 2]
        else:
            soll = z["ort"][art]
        reihen: dict = {}
        for wert, w in enumerate(werte):
            n = w.get("zahl")
            if n is None and w["name"] != "strich" or n is not None and n < z["ort"].get("von", 0):
                continue
            box = _tinte(self._bild(satz, VERSATZ[k] + seite, self.vp[z["feld"]], wert), 0.5 if k == "C" else 0.35)
            ist = {"links": box[0], "rechts": box[2], "mitte": (box[0] + box[2]) / 2}[art]
            schl = (w.get("ton"), n)
            if (k, z["feld"]) in self.LAUFEND and n is not None and n > 9:
                if n % 10 != 1:
                    schl = (w.get("ton"), f"{n // 10}x")
                elif n > z["ort"].get("eins_bis", 0):
                    continue
            reihen.setdefault(schl, []).append(ist - soll)
        ab = [(schl, round(sum(v) / len(v), 2)) for schl, v in reihen.items() if abs(sum(v) / len(v)) > 1]
        return ab, {0 if n is None else len(str(n)) for _, n in reihen}

    def test_jede_zahl_an_ihrem_platz(self):
        gesehen: dict = {}
        for k, seite, z, werte in self._orte():
            ab, stellen = self._abweichungen(_projekt(), k, seite, z, werte)
            self.assertEqual(ab, [], (k, seite, z["feld"]))
            gesehen[k, seite, z["feld"]] = stellen
        for (k, seite, feld), stellen in gesehen.items():
            soll = {"soll_b": {0, 2, 3}, "ziel_von_b": {0, 2}, "ziel_bis_b": {0, 2}, "ziel_warn_b": {0, 2}}.get(
                feld, {0, 1, 2, 3} if feld in ("kaffee_ist_b", "dampf_ist_b", "kaffee_ton_b", "shot_temp_b") else {0, 1, 2})
            self.assertEqual(stellen, soll, (k, seite, feld))
        self.assertEqual({k for k, *_ in gesehen}, set("ABC"))
        # Jede linksbündige Zahl mit einem Wort darüber ist auch dagegen gemessen
        self.assertLessEqual(set(self.WORT), set(gesehen))

    def test_verschobene_zahl_faellt_auf(self):
        """Gegenprobe: zwei Pixel weiter rechts, für jeden Platz; und eine einzelne falsche Kante."""
        satz = dict(_projekt())
        satz["elemente"] = {s: [dict(e) for e in els] for s, els in satz["elemente"].items()}
        for els in satz["elemente"].values():
            for e in els:
                e["x"] += 2
        for k, seite, z, werte in self._orte():
            self.assertTrue(self._abweichungen(satz, k, seite, z, werte)[0], (k, seite, z["feld"]))
        satz = dict(_projekt())                              # nur die Zwanziger der Shot-Zeit 6 px daneben
        satz["elemente"] = {s: [dict(e) for e in els] for s, els in satz["elemente"].items()}
        for e in satz["elemente"][5]:
            if e["vp"] == self.vp["timer_b"] and e["v_min"] == 21:
                e["x"] += 6
        for k, seite, z, werte in self._orte():
            if (k, seite, z["feld"]) == ("A", 5, "timer_b"):
                ab = {n for (_, n), _ in self._abweichungen(satz, k, seite, z, werte)[0]}
                self.assertEqual(ab, set(range(20, 100)))

    def test_laufende_zeit_huepft_nicht(self):
        """Innerhalb eines Zehners stehen die erste Ziffer und die Einheit still (Aussehen C ohne Einheit: erste Ziffer)."""
        for k in "ABC":
            for zehner in range(10, 100, 10):
                boxen = [_tinte(self._bild(_projekt(), VERSATZ[k] + 5, self.vp["timer_b"], 1 + zehner + i),
                                     0.5 if k == "C" else 0.35) for i in range(10)]
                self.assertEqual(len({b[0] for b in boxen}), 1, (k, zehner))
                if k != "C":
                    self.assertEqual(len({b[2] for b in boxen}), 1, (k, zehner))

    def _luecken(self, k, seite, feld, wert) -> list[int]:
        """Breite der leeren Spalten in der Zahl samt Einheit, von links nach rechts, ab 2 px."""
        d = self._bild(_projekt(), VERSATZ[k] + seite, self.vp[feld], wert)
        d = d.crop(_tinte(d, 0.35)).convert("L").point(lambda v: 255 if v >= 60 else 0)
        leer = "".join(" " if d.crop((x, 0, x + 1, d.height)).getbbox() is None else "#" for x in range(d.width))
        return [len(s) for s in re.findall(r" {2,}", leer)]

    def _abstand(self, k, seite, feld, wert) -> int:
        """Lücke zwischen letzter Ziffer und Einheit; dahinter kommt bei großer Schrift nur noch die von „°“ zu „C“."""
        return max(self._luecken(k, seite, feld, wert)[-2:])

    def test_einheit_direkt_hinter_der_zahl(self):
        """Was steht, steht dicht: „°C“ und „s“ folgen auf jede Ziffer im Abstand der Schrift, auch auf die schmale „1“ (so
        weit wie bei der einzelnen „1“, bei Soll 91 °C). Alle Orte in A und B; in C sind die Ziffern der Schrift selbst gleich
        breit. Nur die laufende Zeit hält ihre Einheit fest."""
        bereich = {("timer_b", 6): range(60), ("soll_b", 2): range(90, 101), ("soll_b", 3): range(117, 127)}
        orte = 0
        for k, seite, z, werte in self._orte():
            feld = z["feld"]
            if k == "C" or (feld, seite) == ("timer_b", 5) or feld == "nummer_b":            # die Nummer hat keine Einheit
                continue
            zahlen = {w["zahl"]: i for i, w in enumerate(werte) if w.get("zahl") is not None}
            eins = (self._abstand(k, 2, feld, zahlen[91]) if feld == "soll_b" else
                    self._abstand(k, seite, feld, zahlen[11 if feld.startswith("ziel_") else 1]))
            for n in bereich.get((feld, seite), range(z["ort"].get("von", 0), max(zahlen) + 1)):
                self.assertLessEqual(self._abstand(k, seite, feld, zahlen[n]), eins + 1, (k, seite, feld, n))
                if feld == "soll_b":                                     # auch zwischen den Ziffern, „117“ nicht „1 1 7“
                    self.assertLessEqual(max(self._luecken(k, seite, feld, zahlen[n])), eins + 1, (k, seite, n))
            orte += 1
        self.assertGreaterEqual(orte, 28)
        self.assertGreater(self._abstand("A", 5, "timer_b", 1 + 31), self._abstand("A", 6, "timer_b", 1 + 31) + 10)
        self.assertGreater(self._abstand("A", 2, "soll_b", 1 + 111), self._abstand("A", 2, "soll_b", 1 + 91) + 5)

    def test_einstellbare_sollwerte_einzeln(self):
        """Dicht gesetzt sind genau die Sollwerte, die sich einstellen lassen (soll_k › bereiche, aus protokoll.yaml)."""
        for k in "AB":
            orte = {z["ort"]["seiten"][0]: z["ort"]["einzeln"] for z in self.q["_zahlen"][k] if z["feld"] == "soll_b"}
            self.assertEqual([orte[2], orte[3]], self.q["iconsaetze"]["soll_k"]["bereiche"], k)

    def test_grad_bleibt_weg_vom_kessel(self):
        """Crema: „°C“ endet mindestens 16 px vor dem Kessel (Rand bei x 196), auch dreistellig, und beginnt hinter der Zahl."""
        satz = _projekt()
        kessel = satz["seitenbilder"][21]
        rand = min(e["x"] for e in satz["elemente"][21] if e["vp"] == self.vp["kaffee_balken"])
        self.assertEqual((rand, kessel.size), (196, (320, 480)))
        for n in range(140):
            box = _tinte(self._bild(satz, 21, self.vp["kaffee_ist_b"], 1 + n), 0.35)
            self.assertLessEqual(box[2], rand - 16, n)

    def test_kein_schein_neben_einzelner_ziffer(self):
        """Glimmlicht: Neben „–“ und einer einzelnen Ziffer ist nur ihr eigener Schein, links so weit wie rechts."""
        for feld, seite in (("timer_b", 5), ("kaffee_ton_b", 1), ("letzter_shot_b", 5)):
            for wert in range(11):
                d = self._bild(_projekt(), 40 + seite, self.vp[feld], wert)
                innen, aussen = _tinte(d, 0.5), _tinte(d, 0.1)
                links, rechts = innen[0] - aussen[0], aussen[2] - innen[2]
                self.assertLessEqual(max(links, rechts), 3 if wert == 0 else 26, (feld, wert))
                if feld == "timer_b":                        # die anderen haben rechts ein Grad oder den Rand der Zelle
                    self.assertLessEqual(abs(links - rechts), 8, (feld, wert))


class Speicher(unittest.TestCase):
    """Kacheln und Dateien: gleiche Bilder nur einmal, jedes Element in einer Datei (dwin_t5.py)."""

    @staticmethod
    def _bilder():
        """Vier Bilder: oben überall gleich, unten links vier verschiedene, unten rechts zwei."""
        erg = []
        for i in range(4):
            im = Image.new("RGB", (40, 60), (8, 8, 8))
            im.paste((40 * i + 40, 0, 0), (0, 30, 20, 60))
            im.paste((0, 80 * (i % 2) + 80, 0), (20, 30, 40, 60))
            erg.append(im)
        return erg

    def test_schnitte_an_der_besten_stelle(self):
        bilder = self._bilder()
        kacheln = t5.kacheln_legen(bilder, 3)
        self.assertEqual(sorted(kacheln), [(0, 0, 40, 30), (0, 30, 20, 60), (20, 30, 40, 60)])
        einzeln = lambda ks: sum((c - a) * (d - b) * len({im.crop((a, b, c, d)).tobytes() for im in bilder})   # noqa: E731
                                 for a, b, c, d in ks)
        self.assertLess(einzeln(kacheln), einzeln(t5.kacheln_legen(bilder, 2)))
        self.assertLess(einzeln(t5.kacheln_legen(bilder, 2)), einzeln([(0, 0, 40, 60)]))

    def test_kacheln_decken_jedes_bild_genau_einmal(self):
        for n in (1, 2, 5, 9):
            flaeche = Image.new("L", (40, 60), 0)
            for a, b, c, d in t5.kacheln_legen(self._bilder(), n):
                self.assertIsNone(flaeche.crop((a, b, c, d)).getbbox())
                flaeche.paste(1, (a, b, c, d))
            self.assertEqual(flaeche.getextrema(), (1, 1), n)

    def test_packen_haelt_elemente_und_gleiche_bilder_zusammen(self):
        """Zwei Gruppen mit denselben Bildern landen in derselben Datei, auch wenn eine große dazwischen steht."""
        bild = lambda i, gruen: Image.new("RGB", (200, 200), (12 * i, gruen, 0))            # noqa: E731 – 80 000 Byte
        bilder = [bild(i, g) for g in (0, 100, 0) for i in range(20)]
        gruppen = [(0, 20), (20, 20), (40, 20)]
        platz, dateien = t5.ico_packen(bilder, gruppen, 24, 9)
        self.assertEqual([nr for nr, _ in dateien], [24, 32])
        self.assertEqual(platz[0][0], platz[40][0])
        for a, n in gruppen:
            self.assertEqual(platz[a:a + n], [(platz[a][0], platz[a][1] + i) for i in range(n)])
        inhalt = dict(dateien)
        for i, (nr, icon) in enumerate(platz):
            self.assertIs(inhalt[nr][icon], bilder[i])
        for nr, liste in dateien:
            self.assertLessEqual(len(t5.ico_bauen(liste)), 8 * db.SEKTOR)
        with self.assertRaisesRegex(ValueError, "passt in keine Datei"):
            t5.ico_packen(bilder, gruppen, 24, 4)
        with self.assertRaisesRegex(ValueError, "erlaubt sind"):
            t5.ico_packen(bilder, gruppen, 115, 9)
        with self.assertRaisesRegex(ValueError, "nicht alle Kacheln"):
            t5.ico_packen(bilder, gruppen[:2], 24, 9)

    @BRAUCHT_SATZ
    def test_satz_endet_vor_block_107(self):
        dateien = sorted((int(d.name.split("_")[0]), d.stat().st_size) for d in DSET.glob("*.ICO"))
        self.assertEqual(dateien[0][0], 24)
        for (a, g), (b, _) in zip(dateien, dateien[1:]):
            self.assertLessEqual(a + -(-g // db.SEKTOR), b)
        self.assertLessEqual(dateien[-1][0] + -(-dateien[-1][1] // db.SEKTOR) - 1, 106)
        self.assertTrue(all(g <= 16 * db.SEKTOR for _, g in dateien))


@BRAUCHT_SATZ
class Pruefer(unittest.TestCase):
    """dwin_pruef.py am T5-Satz: ohne Fehler, und jede Gegenprobe fällt auf. Die Kopie besteht aus Verweisen."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="esp_t5_"))
        self.addCleanup(shutil.rmtree, self.tmp)
        for p in DSET.iterdir():
            os.symlink(p, self.tmp / p.name)

    def _ersetzen(self, name: str, inhalt: bytes):
        (self.tmp / name).unlink(missing_ok=True)
        (self.tmp / name).write_bytes(inhalt)

    def _fehler(self, yaml: Path = db.YAML) -> str:
        return "\n".join(dp.pruefen(self.tmp, yaml).fehler)

    def _tasten(self) -> list[bytes]:
        roh = (DSET / "13TouchFile.bin").read_bytes()
        return [roh[i:i + 32] for i in range(0, len(roh) - 2, 32)]

    def _mit_tasten(self, eintraege: list[bytes]) -> str:
        self._ersetzen("13TouchFile.bin", b"".join(eintraege) + b"\xff\xff")
        return self._fehler()

    @staticmethod
    def _seite(e: bytes) -> int:
        return struct.unpack(">H", e[:2])[0]

    def test_ohne_fehler(self):
        self.assertEqual(self._fehler(), "")

    def test_taste_fehlt(self):
        weg = [e for e in self._tasten() if self._seite(e) != 31]
        text = self._mit_tasten(weg)
        self.assertIn("Seite 31 (B ziel): keine Taste", text)
        self.assertIn("Tasten weichen von dwin.yaml › t5 ab", text)

    def test_falscher_code(self):
        e = self._tasten()
        e[0] = e[0][:20] + b"\x09\x99" + e[0][22:]
        self.assertIn("Tasten weichen", self._mit_tasten(e))

    def test_zu_kleine_taste(self):
        e = self._tasten()
        x0, y0, x1, _ = struct.unpack(">HHHH", e[0][2:10])
        e[0] = e[0][:2] + struct.pack(">HHHH", x0, y0, x1, y0 + 42) + e[0][10:]
        self.assertIn("mindestens 44", self._mit_tasten(e))

    def test_folgeseite(self):
        e = self._tasten()
        e[0] = e[0][:10] + struct.pack(">H", 2) + e[0][12:]
        self.assertIn("ohne Folgeseite", self._mit_tasten(e))

    def test_anzeige_fehlt(self):
        """Die Elemente der Zielzahl „von“ zeigen eine andere VP."""
        roh = bytearray((DSET / "14ShowFile.bin").read_bytes())
        stellen = [i for i in range(db.SHOW_DATEN_AB, len(roh) - 32, 32) if roh[i + 6:i + 8] == b"\x51\x60"]
        self.assertTrue(stellen)
        for i in stellen:
            roh[i + 6:i + 8] = b"\x51\x70"
        self._ersetzen("14ShowFile.bin", bytes(roh))
        self.assertIn("VPs weichen von dwin.yaml › t5 ab", self._fehler())

    def _show(self, aendern) -> str:
        """14ShowFile mit geänderten Elementen: aendern(Seite, Element) → neue Felder {x, v_min, v_max} oder None."""
        roh = bytearray((DSET / "14ShowFile.bin").read_bytes())
        p = dp.Pruefung()
        seiten = dp.show_lesen(DSET / "14ShowFile.bin", p, laenge=8)
        self.assertEqual(p.fehler, [])
        stellen = iter(i for i in range(db.SHOW_DATEN_AB, len(roh) - 31, 32) if roh[i] == 0x5A)
        for sid in sorted(seiten):
            for e in seiten[sid]:
                i = next(stellen)
                self.assertEqual(struct.unpack(">H", roh[i + 6:i + 8])[0], e["vp"])
                neu = aendern(sid, e) or {}
                for feld, dort in (("x", 8), ("v_min", 12), ("v_max", 14)):
                    if feld in neu:
                        self.assertEqual(struct.unpack(">H", roh[i + dort:i + dort + 2])[0], e[feld])
                        roh[i + dort:i + dort + 2] = struct.pack(">H", neu[feld])
        self._ersetzen("14ShowFile.bin", bytes(roh))
        return self._fehler()

    def test_luecke_in_den_werten(self):
        """Der Shot-Zeit fehlt auf allen Seiten der Wert für 10 s: Die Zahl verschwände."""
        vp = {f["name"]: f["vp"] for f in db.felder_mit_vp(esp.quelle())}["timer_b"]
        text = self._show(lambda sid, e: {"v_min": 12} if e["vp"] == vp and e["v_min"] == 11 else None)
        self.assertIn(f"VP {vp:#06x}: Werte ohne Icon zwischen [(0, 10), (12, 100)]", text)

    def test_zwei_plaetze_gleichzeitig(self):
        """Dieselbe VP darf an zwei Plätzen liegen, die sich überdecken, aber nie für denselben Wert."""
        vp = {f["name"]: f["vp"] for f in db.felder_mit_vp(esp.quelle())}["timer_b"]
        text = self._show(lambda sid, e: {"v_min": 5} if e["vp"] == vp and e["v_min"] == 11 else None)
        self.assertIn(f"Icons VP {vp:#06x} und {vp:#06x} überlappen", text)

    def test_zu_viele_elemente(self):
        alt, dp.T5_ELEMENTE_ESP = dp.T5_ELEMENTE_ESP, 59
        try:
            self.assertRegex(self._fehler(), r"Seite \d+: 60 Elemente, der ESP-Satz hat höchstens 59")
        finally:
            dp.T5_ELEMENTE_ESP = alt

    def test_fremde_dateien(self):
        self._ersetzen("T5LCFG.CFG", b"T5LC1")
        self._ersetzen("32.ICL", b"DGUS_3")
        text = self._fehler()
        self.assertIn("keine CFG in den T5-Satz", text)
        self.assertIn("ICL ist ein T5L-Format", text)

    def test_ico_im_geschuetzten_bereich(self):
        klein = min(DSET.glob("*.ICO"), key=lambda p: p.stat().st_size)
        os.symlink(klein, self.tmp / "20_fremd.ICO")
        os.symlink(klein, self.tmp / "126_fremd.ICO")
        text = self._fehler()
        self.assertIn("Block 20 ist geschützt", text)
        self.assertIn("Block 128 liegt im Audio-Bereich", text)

    def test_seite_fehlt(self):
        next(self.tmp.glob("51_*.bmp")).unlink()
        self.assertIn("nicht lückenlos", self._fehler())

    def test_andere_quelle_faellt_auf(self):
        """Eine Taste, die nur in der YAML verschoben ist, passt nicht mehr zum Satz."""
        import yaml
        q = copy.deepcopy(db.laden())
        q["t5"]["crema"]["tasten"]["ziel_von_plus"] = [230, 226, 306, 295]
        pfad = self.tmp.parent / f"{self.tmp.name}.yaml"
        self.addCleanup(pfad.unlink)
        pfad.write_text(yaml.safe_dump(q, allow_unicode=True), encoding="utf-8")
        self.assertIn("Tasten weichen", self._fehler(pfad))


if __name__ == "__main__":
    unittest.main()
