"""Tests für das DWIN-Projekt.

    cd firmware/dwin/tests && python3 -m unittest test_dwin

Schneller in zwei Prozessen gleichzeitig (die Klassen teilen nichts über den Prozess hinaus):

    python3 -m unittest test_dwin.Gesamt test_dwin.Speicher test_dwin.Aussehen
    python3 -m unittest test_dwin.Ziffern test_dwin.ZiffernC test_dwin.Formate test_dwin.Fehlererkennung

Der unveränderte Satz wird je Prozess einmal gebaut (_satz) und nur gelesen; wer etwas daran kaputt macht, nimmt eine
Kopie (_kopie). Bauten mit geänderter Quelle nehmen die Icons, deren Quelle gleich geblieben ist, aus dem ersten Bau.
"""
import copy
import functools
import json
import shutil
import subprocess
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

HIER = Path(__file__).resolve().parent
sys.path.insert(0, str(HIER.parent))

import dwin_bau  # noqa: E402
import dwin_pruef  # noqa: E402


_icons_bauen, _ICONS = dwin_bau.icons_bauen, {}


def _icons_gemerkt(cfg, namen=None):
    """icons_bauen, aber je gleicher Quelle nur einmal. Orte, Tasten und Dateinummern ändern kein Icon."""
    quelle = {k: v for k, v in cfg.items() if k not in ("felder", "tasten", "dateien")}
    schluessel = json.dumps([quelle, sorted(namen) if namen is not None else None], sort_keys=True, default=repr)
    if schluessel not in _ICONS:
        _ICONS[schluessel] = _icons_bauen(cfg, namen)
    bilder, index = _ICONS[schluessel]
    return list(bilder), copy.deepcopy(index)


def setUpModule():
    ersatz = mock.patch.object(dwin_bau, "icons_bauen", _icons_gemerkt)
    ersatz.start()
    unittest.addModuleCleanup(ersatz.stop)


def _bauen(cfg=None):
    tmp = tempfile.TemporaryDirectory()
    ziel = Path(tmp.name)
    dwin_bau.bauen(ziel, ziel / "dwin.h", cfg=cfg)
    return tmp, ziel


@functools.lru_cache(maxsize=None)
def _satz() -> tuple:
    """(Ordner-Objekt, Pfad) des unveränderten Satzes, je Prozess einmal gebaut. Nur lesen."""
    return _bauen()


def _kopie(test) -> Path:
    """Eigene Kopie des unveränderten Satzes zum Kaputtmachen."""
    tmp = tempfile.TemporaryDirectory()
    test.addCleanup(tmp.cleanup)
    return Path(shutil.copytree(_satz()[1], Path(tmp.name) / "satz"))


def _eigene_datei(test, name: str) -> Path:
    tmp = tempfile.TemporaryDirectory()
    test.addCleanup(tmp.cleanup)
    return Path(tmp.name) / name


class Gesamt(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ziel = _satz()[1]
        cls.dset = cls.ziel / "DWIN_SET"

    def test_pruefung_ohne_fehler(self):
        p = dwin_pruef.pruefen(self.dset, dwin_bau.YAML)
        self.assertEqual(p.fehler, [])

    def test_dateien_vollstaendig(self):
        namen = {d.name for d in self.dset.iterdir()}
        self.assertEqual(namen, {"13TouchFile.bin", "14ShowFile.bin", "22_Config.bin", "T5LCFG.CFG",
                                 "32.ICL", "48.ICL", "52.ICL", "57.ICL"})

    def test_header_kompiliert_und_passt(self):
        h = (self.ziel / "dwin.h").read_text()
        cfg = dwin_bau.laden()
        self.assertIn(f"#define DW_VP_TASTE 0x{cfg['vp']['taste']:04X}", h)
        for s in cfg["seiten"]:
            self.assertIn(f"#define DW_SEITE_{s['name'].upper()} {s['id']}", h)
        for t in cfg["tasten"]:
            self.assertIn(f"#define DW_TASTE_{t['name'].upper()} 0x{t['code']:04X}", h)
        c = _eigene_datei(self, "t.c")
        c.write_text('#include "dwin.h"\nint main(void){return DW_SEITE_MASCHINE + DW_VP_UHR_HH + DW_IST_A_B0_AB;}\n')
        r = subprocess.run(["cc", "-Wall", "-Werror", "-fsyntax-only", "-I", str(self.ziel), str(c)],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_header_im_projekt_aktuell(self):
        """protokoll/erzeugt/dwin.h muss zu dwin.yaml passen (sonst dwin_bau.py laufen lassen)."""
        erzeugt = dwin_bau.HEADER
        self.assertTrue(erzeugt.is_file(), "protokoll/erzeugt/dwin.h fehlt")
        self.assertEqual(erzeugt.read_text(), (self.ziel / "dwin.h").read_text())

    def test_vp_folgen_ohne_luecke(self):
        cfg = dwin_bau.laden()
        felder = dwin_bau.felder_mit_vp(cfg)
        self.assertEqual(felder[0]["vp"], cfg["vp"]["felder_ab"])
        for a, b in zip(felder, felder[1:]):
            self.assertEqual(b["vp"], a["vp"] + a["stellen"])
        self.assertLess(felder[-1]["vp"] + felder[-1]["stellen"], 0x10000)
        self.assertNotIn(cfg["vp"]["taste"], range(felder[0]["vp"], felder[-1]["vp"] + felder[-1]["stellen"]))

    def test_anfangswerte(self):
        cfg = dwin_bau.laden()
        d = (self.dset / "22_Config.bin").read_bytes()
        for f in dwin_bau.felder_mit_vp(cfg):
            for i in range(f["stellen"]):
                vp = f["vp"] + i
                self.assertEqual(struct.unpack(">H", d[vp * 2:vp * 2 + 2])[0], dwin_bau.start_wert(f, i), f["name"])

    def test_demo_werte_im_bereich(self):
        cfg = dwin_bau.laden()
        _, index = dwin_bau.icons_bauen(cfg)
        felder = {f["name"]: f for f in cfg["felder"]}
        seiten = {s["name"] for s in cfg["seiten"]}
        for d in cfg["demo"]:
            self.assertIn(d["seite"], seiten, d["name"])
            for name, w in {**cfg.get("demo_grund", {}), **d.get("werte", {})}.items():
                f = felder[name]
                liste = w if isinstance(w, list) else [w] * f["stellen"]
                self.assertEqual(len(liste), f["stellen"], name)
                for x in liste:
                    self.assertLess(dwin_bau.wert_index(cfg, index, f["satz"], x), index[f["satz"]]["anzahl"], name)
        self.assertEqual({d["seite"] for d in cfg["demo"]}, seiten, "jede Seite braucht ein Vorschaubild")


class Ziffern(unittest.TestCase):
    """Befund D3: Zwei Icons an fester Kante ergeben dasselbe Bild wie ein durchgehender Schriftsatz."""

    PAARE = [("ist_a", "ist_b", [93, 74, 101, 124, 8]), ("soll_a", "soll_b", [93, 100, 124]),
             ("heute_a", "heute_b", [12, 0]), ("letzter_a", "letzter_b", [27, 5]),
             ("shot_temp_a", "shot_temp_b", [91, 139]), ("timer_a", "timer_b", [18, 7]),
             ("letzter_shot_a", "letzter_shot_b", [27]), ("nummer_a", "nummer_b", [17, 42])]
    # Aussehen B „Crema“ (eigene Sätze im Block crema)
    PAARE_B = [("b_ist_k_a", "b_ist_k_b", [93, 74, 101, 139, 8]), ("b_ist_d_a", "b_ist_d_b", [124, 41, 101, 8]),
               ("soll_a", "soll_b", [93, 100, 124]), ("timer_a", "timer_b", [18, 7, 40]),
               ("letzter_shot_a", "letzter_shot_b", [27, 9]), ("shot_temp_a", "shot_temp_b", [91, 139]),
               ("b_sb_kaffee_a", "b_sb_b_kaffee", [38, 8, 124]), ("b_sb_dampf_a", "b_sb_b_dampf", [41, 124]),
               ("nummer_a", "nummer_b", [17, 42])]

    def _werte(self, cfg, satz):
        return {(w["name"] if w.get("name") else w["zahl"]): w for w in dwin_bau.satz_werte(cfg, satz)}

    def test_paare_ohne_luecke(self):
        self._paare(dwin_bau.laden(), self.PAARE)

    def test_paare_ohne_luecke_b(self):
        self._paare(dwin_bau.aussehen_cfg(dwin_bau.laden(), "B"), self.PAARE_B)

    def _paare(self, cfg, paare):
        from PIL import Image, ImageChops
        saetze = cfg["iconsaetze"]
        for a, b, zahlen in paare:
            sa, sb = saetze[a], saetze[b]
            self.assertEqual(sa["ausrichtung"], "rechts", a)
            self.assertEqual(sa["x"], sa["zelle"][0], f"{a}: Kante muss am rechten Zellrand liegen")
            self.assertEqual((sb["ausrichtung"], sb["x"]), ("links", 0), b)
            self.assertEqual(sa["grundlinie"], sb["grundlinie"], a)
            wa_alle, wb_alle = self._werte(cfg, sa), self._werte(cfg, sb)
            for z in zahlen:
                vorne, letzte = divmod(z, 10)
                wa, wb = wa_alle[vorne] if vorne else wa_alle.get("leer"), wb_alle[letzte]
                ia, ib = dwin_bau.icon_text(cfg, sa, wa), dwin_bau.icon_text(cfg, sb, wb)
                paar = Image.new("RGB", (ia.width + ib.width, ia.height))
                paar.paste(ia, (0, 0))
                paar.paste(ib, (ia.width, 0))
                la = [dwin_bau._lauf(sa.get("stil"), l) for l in (wa.get("lauf") or [{"t": wa.get("t", "")}])]
                lb = [dwin_bau._lauf(sb.get("stil"), l) for l in (wb.get("lauf") or [{"t": wb["t"]}])]
                lw = dwin_bau.Leinwand(cfg, paar.width, paar.height, sa["grund"])
                lw.laeufe(la + lb, sa["x"] - dwin_bau.Leinwand.lauf_breite(la), sa["grundlinie"], "l")
                d = ImageChops.difference(paar, lw.bild().convert("RGB")).convert("L")
                # Die zwei Spalten an der Kante dürfen abweichen (Kantenglättung zweier Glyphen in einem Pixel)
                links = d.crop((0, 0, ia.width - 2, d.height)).getextrema()[1]
                rechts = d.crop((ia.width + 2, 0, d.width, d.height)).getextrema()[1]
                self.assertLessEqual(max(links, rechts), 16, f"{a}/{b} bei {z}: Ziffern verschoben")


class ZiffernC(unittest.TestCase):
    """Aussehen C „Glimmlicht“: Zahlenpaare an fester Kante, mit Schein. Die Ziffern selbst stehen wie im
    durchgehenden Schriftsatz; der Schein läuft über die Kante ohne Sprung (auch bei einstelligen Zahlen)."""

    PAARE = [("ist_ton_a", "ist_ton_b", [93, 74, 101, 139, 8]), ("c_d_a", "c_d_b", [101, 38, 124, 8]),
             ("c_sk_a", "c_sk_b", [93, 100]), ("c_sd_a", "c_sd_b", [124, 118]), ("timer_a", "timer_b", [18, 7, 40]),
             ("letzter_shot_a", "letzter_shot_b", [27, 9]), ("shot_temp_a", "shot_temp_b", [91, 139]),
             ("c_ist_a", "c_ist_b", [93, 124]), ("nummer_a", "nummer_b", [17, 42]),
             ("c_sbk_a", "c_sbk_b", [38, 124]), ("c_sbd_a", "c_sbd_b", [41, 124])]

    def test_paare(self):
        from PIL import Image
        cfg = dwin_bau.aussehen_cfg(dwin_bau.laden(), "C")
        saetze = cfg["iconsaetze"]
        for a, b, zahlen in self.PAARE:
            sa, sb = saetze[a], saetze[b]
            self.assertEqual(sa.get("x"), sa["zelle"][0], f"{a}: Kante muss am rechten Zellrand liegen")
            self.assertEqual(sb.get("x", 0), 0, b)
            self.assertNotEqual(sb.get("ausrichtung", "links"), "rechts", b)
            self.assertEqual((sa["grundlinie"], sa["zelle"][1]), (sb["grundlinie"], sb["zelle"][1]), a)
            ton = (sa.get("toene") or [None])[0]

            def werte(s):
                return {(w["name"] if w.get("name") else w["zahl"]): w for w in dwin_bau.satz_werte(cfg, s)
                        if w.get("ton") in (None, ton)}
            wa_alle, wb_alle = werte(sa), werte(sb)
            for z in zahlen:
                vorne, letzte = divmod(z, 10)
                wa, wb = wa_alle[vorne] if vorne else wa_alle.get("leer"), wb_alle[letzte]
                ia = dwin_bau.icon_text(cfg, sa, wa).convert("RGB")
                ib = dwin_bau.icon_text(cfg, sb, wb).convert("RGB")
                paar = Image.new("RGB", (ia.width + ib.width, ia.height))
                paar.paste(ia, (0, 0))
                paar.paste(ib, (ia.width, 0))
                # Bezug: beide Läufe durchgehend, ohne Schein
                la = [dwin_bau._lauf(sa.get("stil"), r) for r in dwin_bau._text_laeufe(cfg, sa, wa) or []]
                lb = [dwin_bau._lauf(sb.get("stil"), r) for r in dwin_bau._text_laeufe(cfg, sb, wb) or []]
                lw = dwin_bau.Leinwand(cfg, paar.width, paar.height, sa["grund"])
                lw.laeufe(la + lb, sa["x"] - dwin_bau.Leinwand.lauf_breite(la), sa["grundlinie"], "l")
                bezug, ist = list(lw.bild().convert("L").getdata()), list(paar.convert("L").getdata())
                hell, dunkel = max(bezug), min(bezug)
                # Ziffern an derselben Stelle: Kern im Bezug ist im Paar hell, und das Paar hat keinen Kern woanders
                self.assertFalse(any(r >= 0.9 * hell and q < 0.8 * r for r, q in zip(bezug, ist)), f"{a} bei {z}")
                self.assertFalse(any(q >= 0.97 * hell and r < 0.5 * hell for r, q in zip(bezug, ist)), f"{a} bei {z}")
                # Kante: in Zeilen ohne Ziffer nahe der Kante kein Sprung im Schein (zweite Differenz ≤ 6)
                x, w = ia.width, paar.width
                for y in range(paar.height):
                    if any(bezug[y * w + x + k] > dunkel + 2 for k in range(-3, 3)):
                        continue
                    q = [ist[y * w + x + k] for k in (-2, -1, 0, 1)]
                    sprung = abs((q[2] - q[1]) - ((q[1] - q[0]) + (q[3] - q[2])) / 2)
                    self.assertLessEqual(sprung, 6, f"{a}/{b} bei {z}, Zeile {y}: Sprung im Schein an der Kante")


class Formate(unittest.TestCase):
    def test_icl_eintrag_ausrichtung_und_rueckweg(self):
        from PIL import Image
        for groesse in ((16, 24), (33, 17), (320, 480)):
            im = Image.new("RGB", groesse, (200, 30, 60))
            e = dwin_bau.icl_eintrag(im)
            w, h, kl, dl = struct.unpack(">HHHI", e[:10])
            self.assertEqual((w, h), groesse)
            self.assertEqual((10 + kl) % 4, 0)
            self.assertEqual(dl % 4, 0)
            self.assertEqual(len(e), 10 + kl + dl)
            jpeg = dwin_pruef._jpeg_wiederherstellen(e[10:10 + kl], e[10 + kl:])
            import io
            self.assertEqual(Image.open(io.BytesIO(jpeg)).size, groesse)

    def test_crc_modbus_bekannter_wert(self):
        # Standard-Prüfwert der CRC-16/MODBUS für "123456789"
        self.assertEqual(dwin_bau.crc16_modbus(b"123456789"), 0x4B37)

    def test_baudrate_115200(self):
        cfg = dwin_bau.laden()
        b = dwin_bau.t5lcfg_bauen(cfg)
        self.assertEqual(b[0x0A:0x0C], b"\x00\x1c")

    def test_taste_eintrag(self):
        e = dwin_bau.taste_eintrag(3, [16, 128, 79, 167], 0x5000, 0x0301)
        self.assertEqual(len(e), 32)
        self.assertEqual(e[0:2], b"\x00\x03")
        self.assertEqual(e[14:17], b"\xfe\x05\xfe")
        self.assertEqual(e[17:19], b"\x50\x00")
        self.assertEqual(e[20:22], b"\x03\x01")


class Fehlererkennung(unittest.TestCase):
    """Der Prüfer muss kaputte Projekte erkennen."""

    def _mit(self, aendern):
        cfg = copy.deepcopy(dwin_bau.laden())
        aendern(cfg)
        tmp, ziel = _bauen(cfg)
        self.addCleanup(tmp.cleanup)
        return dwin_pruef.pruefen(ziel / "DWIN_SET")

    def test_icon_ueber_den_rand(self):
        p = self._mit(lambda c: c["felder"][0]["orte"][0].update(y=470))
        self.assertTrue(any("ragt über" in f for f in p.fehler), p.fehler)

    def test_icons_ueberlappen(self):
        p = self._mit(lambda c: c["felder"][1]["orte"][0].update(x=[8], y=4))
        self.assertTrue(any("überlappen" in f for f in p.fehler), p.fehler)

    def test_tasten_ueberlappen(self):
        def a(c):
            c["tasten"][1]["rechteck"] = [40, 420, 120, 470]
        p = self._mit(a)
        self.assertTrue(any("Tasten" in f and "überlappen" in f for f in p.fehler), p.fehler)

    def test_crc_kaputt(self):
        ziel = _kopie(self)
        datei = ziel / "DWIN_SET" / "48.ICL"
        d = bytearray(datei.read_bytes())
        d[-20] ^= 0xFF
        datei.write_bytes(bytes(d))
        p = dwin_pruef.pruefen(ziel / "DWIN_SET")
        self.assertTrue(any("CRC16" in f for f in p.fehler), p.fehler)

    def test_yaml_abweichung(self):
        ziel = _kopie(self)
        cfg = copy.deepcopy(dwin_bau.laden())
        cfg["tasten"].append({"name": "neu", "code": 0x0999, "seiten": [4], "rechteck": [0, 300, 10, 310]})
        y = ziel / "anders.yaml"
        import yaml
        y.write_text(yaml.safe_dump(cfg, allow_unicode=True))
        p = dwin_pruef.pruefen(ziel / "DWIN_SET", y)
        self.assertTrue(any("Tasten weichen" in f for f in p.fehler), p.fehler)

    def test_flash_ueberschneidung(self):
        # Icons absichtlich auf Sektor 13 legen, dort liegt 13TouchFile.bin
        p = self._mit(lambda c: c["dateien"].update(icons=13))
        self.assertTrue(any("überschreibt" in f for f in p.fehler), p.fehler)


class Aussehen(unittest.TestCase):
    """Seitensätze je Aussehen (dwin.yaml › aussehen, Regel anzeige.aussehen)."""

    def test_header_versaetze(self):
        ziel = _satz()[1]
        h = (ziel / "dwin.h").read_text()
        cfg = dwin_bau.laden()
        for i, k in enumerate("ABC"):
            s = cfg["aussehen"]["saetze"][k]
            self.assertEqual(s["versatz"], 20 * i)
            self.assertIn(f"#define DW_AUSSEHEN_{k}_VERSATZ {20 * i}", h)
            self.assertIn(f"#define DW_AUSSEHEN_{k}_DA {int(s['da'])}", h)

    def test_ungueltige_saetze(self):
        for aendern in (lambda a: a["saetze"]["A"].update(da=False),
                        lambda a: a["saetze"]["B"].update(versatz=9),
                        lambda a: a["saetze"].pop("C"),
                        lambda a: a.update(regel="web.aussehen")):
            cfg = copy.deepcopy(dwin_bau.laden())
            aendern(cfg["aussehen"])
            with self.assertRaises(ValueError):
                dwin_bau.aussehen_pruefen(cfg)

    def test_satz_da_ohne_bau(self):
        # „da: true“ ohne Block (Seitenbilder und Icons) darf nicht durchgehen
        cfg = copy.deepcopy(dwin_bau.laden())
        cfg["aussehen"]["saetze"]["C"].pop("block")
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(ValueError):
            dwin_bau.bauen(Path(tmp), None, cfg=cfg)

    def test_pruefer_zaehlt_seitensaetze(self):
        # Gebaut ohne C, die YAML sagt aber „C da“: dann fehlen die Seitenbilder 40–50
        cfg = copy.deepcopy(dwin_bau.laden())
        cfg["aussehen"]["saetze"]["C"]["da"] = False
        tmp, ziel = _bauen(cfg)
        self.addCleanup(tmp.cleanup)
        self.assertFalse((ziel / "DWIN_SET" / "57.ICL").exists())
        p = dwin_pruef.pruefen(ziel / "DWIN_SET", dwin_bau.YAML)
        self.assertTrue(any("Seitenbilder" in f and str(40 + len(cfg["seiten"])) in f for f in p.fehler), p.fehler)

    def test_b_seiten_und_tasten(self):
        # B belegt die Bilder 20–30 mit denselben Tastencodes wie A, alle Icons kommen aus 52.ICL (auch die Uhren)
        ziel = _satz()[1]
        cfg = dwin_bau.laden()
        p = dwin_pruef.Pruefung()
        seiten = dwin_pruef.show_lesen(ziel / "DWIN_SET" / "14ShowFile.bin", p)
        tasten = dwin_pruef.touch_lesen(ziel / "DWIN_SET" / "13TouchFile.bin", p)
        felder = {f["vp"] + i for f in dwin_bau.felder_mit_vp(cfg) for i in range(f["stellen"])}
        for s in cfg["seiten"]:
            a = {t["code"] for t in tasten if t["seite"] == s["id"]}
            b = {t["code"] for t in tasten if t["seite"] == 20 + s["id"]}
            self.assertEqual(a, b, s["name"])
            libs_b = {e["lib"] for e in seiten.get(20 + s["id"], [])}
            self.assertLessEqual(libs_b, {52}, s["name"])
            self.assertLessEqual({e["vp"] for e in seiten.get(20 + s["id"], [])}, felder, s["name"])

    def test_b_ohne_naht(self):
        # Kein Icon von B steht auf fremdem Grund: rund um jedes Icon hat das Seitenbild den Grund des Icons
        # (früher lag unter den Uhr-Icons von A der A-Grund, sichtbar als Band oben auf allen B-Seiten)
        cfg = dwin_bau.laden()
        b = dwin_bau.aussehen_bauen(cfg, "B")
        for feld, ort, saetze in b["orte"]:
            for i, (x, y) in enumerate(dwin_bau.ort_stellen(feld, ort)):
                satz = b["cfg"]["iconsaetze"][saetze[i]]
                soll = dwin_bau.farbe(b["cfg"], satz["grund"])
                w, h = satz["zelle"]
                for sid in ort["seiten"]:
                    for p in ((x - 1, y - 1), (x + w, y - 1), (x - 1, y + h), (x + w, y + h)):
                        if 0 <= p[0] < 320 and 0 <= p[1] < 480:
                            ist = b["seiten"][sid].getpixel(p)[:3]
                            self.assertLessEqual(max(abs(u - v) for u, v in zip(ist, soll)), 3,
                                                 f"{feld['name']} Seite {sid} bei {p}: {ist} statt {soll}")

    def test_aus_a_gibt_es_nicht_mehr(self):
        for k, blk in (("B", "crema"), ("C", "glimm")):
            cfg = copy.deepcopy(dwin_bau.laden())
            cfg[blk]["orte"]["uhr_hh"] = [{"seiten": [1], "x": [16], "y": 14, "aus_a": True}]
            with self.assertRaisesRegex(ValueError, "aus_a"):
                dwin_bau.aussehen_bauen(cfg, k)

    def test_speicherblock_beim_bau(self):
        cfg = dwin_bau.laden()
        with self.assertRaisesRegex(ValueError, "reicht nur bis 56"):
            dwin_bau.speicher_pruefen(cfg, {"52.ICL": bytes(5 * 256 * 1024 + 1)})
        dwin_bau.speicher_pruefen(cfg, {"52.ICL": bytes(5 * 256 * 1024)})
        with self.assertRaisesRegex(ValueError, "reicht nur bis 61"):
            dwin_bau.speicher_pruefen(cfg, {"57.ICL": bytes(5 * 256 * 1024 + 1)})
        dwin_bau.speicher_pruefen(cfg, {"57.ICL": bytes(5 * 256 * 1024)})

    def test_c_seiten_und_tasten(self):
        # C belegt die Bilder 40–50 mit denselben Tastencodes wie A; alle Icons kommen aus 57.ICL, nie aus 48.ICL
        ziel = _satz()[1]
        cfg = dwin_bau.laden()
        self.assertTrue(cfg["aussehen"]["saetze"]["C"]["da"])
        p = dwin_pruef.Pruefung()
        seiten = dwin_pruef.show_lesen(ziel / "DWIN_SET" / "14ShowFile.bin", p)
        tasten = dwin_pruef.touch_lesen(ziel / "DWIN_SET" / "13TouchFile.bin", p)
        felder = {f["vp"] + i for f in dwin_bau.felder_mit_vp(cfg) for i in range(f["stellen"])}
        for s in cfg["seiten"]:
            a = {t["code"] for t in tasten if t["seite"] == s["id"]}
            c = {t["code"] for t in tasten if t["seite"] == 40 + s["id"]}
            self.assertEqual(a, c, s["name"])
            self.assertLessEqual({e["lib"] for e in seiten.get(40 + s["id"], [])}, {57}, s["name"])
            self.assertLessEqual({e["vp"] for e in seiten.get(40 + s["id"], [])}, felder, s["name"])

    def test_c_ohne_naht(self):
        # Kein Icon von C steht auf fremdem Grund (wie test_b_ohne_naht)
        cfg = dwin_bau.laden()
        c = dwin_bau.aussehen_bauen(cfg, "C")
        for feld, ort, saetze in c["orte"]:
            for i, (x, y) in enumerate(dwin_bau.ort_stellen(feld, ort)):
                satz = c["cfg"]["iconsaetze"][saetze[i]]
                soll = dwin_bau.farbe(c["cfg"], satz["grund"])
                w, h = satz["zelle"]
                for sid in ort["seiten"]:
                    for p in ((x - 1, y - 1), (x + w, y - 1), (x - 1, y + h), (x + w, y + h)):
                        if 0 <= p[0] < 320 and 0 <= p[1] < 480:
                            ist = c["seiten"][sid].getpixel(p)[:3]
                            self.assertLessEqual(max(abs(u - v) for u, v in zip(ist, soll)), 3,
                                                 f"{feld['name']} Seite {sid} bei {p}: {ist} statt {soll}")

    def test_c_stunden_wie_minuten(self):
        # `wie`: Stunden zeigen auf die ersten 25 Bilder der Minuten (Strich, 0–23), kein eigenes Bild
        cfg = dwin_bau.aussehen_cfg(dwin_bau.laden(), "C")
        _, index = dwin_bau.icons_bauen(cfg)
        for hh, mm in (("uhr_hh", "uhr_mm"), ("sb_hh", "sb_mm")):
            self.assertEqual(index[hh]["erstes"], index[mm]["erstes"], hh)
            self.assertEqual(index[hh]["anzahl"], 25, hh)
            schluessel = [[(w.get("name"), w.get("zahl")) for w in index[n]["werte"]] for n in (hh, mm)]
            self.assertEqual(schluessel[0], schluessel[1][:25], hh)


class Speicher(unittest.TestCase):
    """Feste Blöcke (dwin.yaml › speicher) und DWIN_SET gesamt ≤ 4 MB."""

    @classmethod
    def setUpClass(cls):
        cls.ziel = _satz()[1]

    def _yaml(self, aendern):
        import yaml
        cfg = copy.deepcopy(dwin_bau.laden())
        aendern(cfg)
        y = _eigene_datei(self, "speicher.yaml")
        y.write_text(yaml.safe_dump(cfg, allow_unicode=True))
        return dwin_pruef.pruefen(self.ziel / "DWIN_SET", y)

    def test_bloecke_eingehalten(self):
        self.assertEqual(self._yaml(lambda c: None).fehler, [])

    def test_icl_zu_gross_fuer_block(self):
        # 48.ICL braucht mehr als einen Sektor (256 KB): Block 48–48 reicht nicht
        p = self._yaml(lambda c: c["speicher"].update(icons=[48, 48]))
        self.assertTrue(any("reicht nur bis 48" in f for f in p.fehler), p.fehler)

    def test_fremde_datei_im_block(self):
        # Block der Seitenbilder bis 50 gezogen: dann liegt 48.ICL darin
        p = self._yaml(lambda c: c["speicher"].update(seitenbilder=[32, 50]))
        self.assertTrue(any("liegt im Block seitenbilder" in f for f in p.fehler), p.fehler)
        self.assertTrue(any("überschneiden sich" in f for f in p.fehler), p.fehler)

    def test_gesamtgroesse(self):
        p = self._yaml(lambda c: c["speicher"].update(gesamt_max=1_000_000))
        self.assertTrue(any("dwin.yaml erlaubt 1000000" in f for f in p.fehler), p.fehler)

    def test_gesamtgroesse_ohne_yaml(self):
        alt = dwin_pruef.GESAMT_MAX
        dwin_pruef.GESAMT_MAX = 1_000_000
        try:
            p = dwin_pruef.pruefen(self.ziel / "DWIN_SET")
        finally:
            dwin_pruef.GESAMT_MAX = alt
        self.assertTrue(any("höchstens 1000000" in f for f in p.fehler), p.fehler)


if __name__ == "__main__":
    unittest.main()
