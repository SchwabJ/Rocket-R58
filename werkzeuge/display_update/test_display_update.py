"""Display-Update gegen ein nachgebautes T5 hinter einem nachgebauten ESP, mit Störungen auf Leitung und WLAN."""
import contextlib
import http.server
import io
import random
import re
import struct
import sys
import tempfile
import threading
import unittest
from pathlib import Path
from unittest import mock
from urllib.parse import parse_qs, urlparse

sys.path.insert(0, str(Path(__file__).resolve().parent))
import display_update as u
import jpeg_symbole as js
import glyphen
import dwin_umpacken as du


class T5:
    """RAM, Schriftspeicher, Seitenbilder. Aufträge wie im DWIN-Handbuch für das T5 (UID1)"""

    def __init__(self, satz):
        self.ram = bytearray(0x20000)
        self.flash = dict(u.bloecke(satz))
        self.seiten, self.puffer, self.neustarts, self.arbeit, self.gezeigt = {}, b"", 0, 0, None

    def rein(self, d: bytes) -> bytes:
        self.puffer += d
        aus = b""
        while True:
            i = self.puffer.find(b"\x5a\xa5")
            if i < 0:
                self.puffer = self.puffer[-1:] if self.puffer[-1:] == b"\x5a" else b""
                return aus
            self.puffer = self.puffer[i:]
            if len(self.puffer) < 3 or len(self.puffer) < 3 + self.puffer[2]:
                return aus
            f, self.puffer = self.puffer[3:3 + self.puffer[2]], self.puffer[3 + self.puffer[2]:]
            if len(f) > 4 and u.crc(f[:-2]) == f[-2:]:
                aus += self.rahmen(f[:-2])

    def rahmen(self, f):
        vp = struct.unpack(">H", f[1:3])[0]
        if f[0] == 0x83:
            if self.arbeit and vp in (0xAA, 0xA6):
                self.arbeit -= 1
                if not self.arbeit:
                    self.ausfuehren()
            return u.rahmen(f[:4] + self.ram[2 * vp:2 * (vp + f[3])])
        self.ram[2 * vp:2 * vp + len(f) - 3] = f[3:]
        if vp == 4 and f[3:] == bytes.fromhex("55aa5aa5"):
            self.ram[:] = bytes(0x20000)
            self.neustarts += 1
            return b""
        if vp == 0x84:
            self.gezeigt = f[6]
        if vp in (0xAA, 0xA6) and f[3] == 0x5A:
            self.arbeit = 2
        return u.rahmen(b"\x82OK")

    def ausfuehren(self):
        a = self.ram[2 * 0xAA:2 * 0xAA + 12]
        if a[0] == 0x5A:
            if a[1] == 2:
                nr, ab, eins = struct.unpack(">HHH", a[2:8])
                assert eins == 1 and not any(a[8:])
                self.flash[nr] = bytes(self.ram[2 * ab:2 * ab + u.BLOCK])
            else:
                assert a[1] == 1 and a[2] >= 0x40
                wort, ziel, n = int.from_bytes(a[3:6], "big"), *struct.unpack(">HH", a[6:10])
                b = self.flash.get(a[2] * 8 + wort // 0x4000, bytes(u.BLOCK))
                self.ram[2 * ziel:2 * ziel + 2 * n] = b[:2 * n]
            self.ram[2 * 0xAA] = 0
        a = self.ram[2 * 0xA6:2 * 0xA6 + 8]
        if a[0] == 0x5A:
            assert a[1] == 2
            ab, nr = struct.unpack(">HH", a[2:6])
            j = bytes(self.ram[2 * ab:2 * ab + 65536])
            self.seiten[nr] = j[:j.index(b"\xff\xd9") + 2]
            self.ram[2 * 0xA6] = 0


class Verfaelscht(T5):
    """Quittiert jeden Rahmen, aber im Puffer steht vor diesem Block die ersten Male ein falsches Byte"""

    def __init__(self, satz, block, male):
        super().__init__(satz)
        self.block, self.male, self.versuche = block, male, 0

    def rahmen(self, f):
        aus = super().rahmen(f)
        vp = struct.unpack(">H", f[1:3])[0]
        anfang = {23 * 8: Update.SCHRIFT[:64], 14 * 8: b"\x14DGUS_2"}[self.block]
        if f[0] == 0x82 and vp == u.PUFFER and f[3:].startswith(anfang):
            self.versuche += 1
            if self.versuche <= self.male:
                self.ram[2 * vp + 5] ^= 1
        return aus


class Dienst:
    def __init__(self, t5, stoerung=0.0, saat=1):
        self.t5, self.zufall, self.stoerung = t5, random.Random(saat), stoerung
        self.anfragen, self.ende, self.absturz_ab, self.antwort = 0, 0, None, None
        dienst = self

        class H(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a): pass

            def do_POST(self):
                d = self.rfile.read(int(self.headers.get("Content-Length", 0)))
                q = {k: int(v[0]) for k, v in parse_qs(urlparse(self.path).query).items()}
                dienst.anfragen += 1
                assert len(d) <= 40000 and q.get("erwartet", 0) <= 4096
                if dienst.absturz_ab and dienst.anfragen >= dienst.absturz_ab:
                    self.connection.close()
                    return
                if dienst.antwort:
                    st, aus = dienst.antwort
                else:
                    if not d:
                        dienst.ende += 1
                    st, aus = 200, b""
                    for i in range(0, len(d), 124):          # wie die Hauptplatine, Nachricht für Nachricht
                        n = d[i:i + 124]
                        z = dienst.zufall.random()
                        if z < dienst.stoerung / 2:
                            continue                          # verloren
                        if z < dienst.stoerung:
                            k = dienst.zufall.randrange(len(n))
                            n = n[:k] + bytes([n[k] ^ 0x40]) + n[k + 1:]
                        aus += dienst.t5.rein(n)
                    if dienst.zufall.random() < dienst.stoerung * 5:
                        self.connection.close()               # Antwort geht im WLAN verloren
                        return
                self.send_response(st)
                self.send_header("Content-Length", str(len(aus)))
                self.end_headers()
                self.wfile.write(aus)
        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def display(self, geduld=3.0):
        return u.Display(u.Esp("127.0.0.1", self.server.server_address[1], geduld, 0.02), sagen=lambda *_: None)

    def zu(self):
        self.server.shutdown()
        self.server.server_close()


def icon(w, h, wert):
    return w, h, struct.pack(">H", wert) * (w * h)


def show(elemente):
    b = bytearray(16)
    b[:7] = b"\x14DGUS_2"
    b[8:10] = struct.pack(">H", 0)
    b += bytes([len(elemente), 0]) + struct.pack(">H", 20)
    for vp, n, datei, i in elemente:
        e = bytearray(32)
        e[:6] = b"\x5a\0\xff\xff\0\x08"
        e[6:22] = struct.pack(">7HBB", vp, 10, 10, 0, n - 1, i, i + n - 1, datei, 1)
        b += e
    return bytes(b) + b"\xff" * 32


def bmp(farbe):
    import io
    from PIL import Image
    a = io.BytesIO()
    Image.new("RGB", (320, 480), farbe).save(a, "BMP")
    return a.getvalue()


ZIFFERN = [icon(100, 200, 100 + i) for i in range(10)]
NEUE = [icon(120, 200, 900 + i) for i in range(4)]
ALT = {"13TouchFile.bin": b"\x13" * 900, "14ShowFile.bin": show([(0x1000, 10, 24, 0)]), "22_Config.bin": bytes(131076),
       "24_x.ICO": du.ico_bauen(ZIFFERN), "00_a.bmp": bmp((22, 13, 8)), "04_m.bmp": bmp((22, 13, 8))}
# der Bau hat die Ziffern verschoben und davor neue Icons gelegt
NEU = {**ALT, "13TouchFile.bin": b"\x13" * 950, "14ShowFile.bin": show([(0x1000, 10, 24, 4), (0x2000, 4, 24, 0)]),
       "24_x.ICO": du.ico_bauen(NEUE + ZIFFERN), "04_m.bmp": bmp((40, 30, 20))}


class Symbole(unittest.TestCase):
    """Der JPEG-Entpacker des Displays verliest seltene Symbole, danach ist der Rest des Bildes verschoben und bunt (24. und)"""
    SATZ = u.WURZEL / "firmware/dwin/rocket/B_T5_eigen/DWIN_SET"

    def bmp(self, nr: int) -> bytes:
        return next(self.SATZ.glob(f"{nr:02d}_*.bmp")).read_bytes()

    def test_countdown_war_am_glas_kaputt(self):
        """Seite 98 brach im Block (5, 1) ab: genau dort steht das erste „12 Nullen, dann 5 Bit“ """
        s = js.symbole(u.jpeg_roh(self.bmp(98)))
        self.assertEqual(next(x[2] for x in s if x[:2] == (0, 0xC5)), (5, 1))
        self.assertNotIn((0, 0xC5), js.BELEGT)
        self.assertNotIn((1, 0xC3), js.BELEGT)                       # Seite 50, Zeile 88

    def test_jedes_seitenbild_nur_mit_belegten_symbolen(self):
        from PIL import Image, ImageChops   # noqa: PLC0415
        geaendert = 0
        for f in sorted(self.SATZ.glob("*.bmp")):
            j, e = u.jpeg_roh(f.read_bytes()), u.jpeg(f.read_bytes())
            self.assertLessEqual({x[:2] for x in js.symbole(e)}, js.BELEGT, f.name)
            if {x[:2] for x in js.symbole(j)} <= js.BELEGT:
                self.assertEqual(e, j, f.name)                       # sonst Byte für Byte wie bisher
                continue
            geaendert += 1
            a, b = (Image.open(io.BytesIO(x)).convert("RGB") for x in (j, e))
            self.assertLessEqual(max(m for _, m in ImageChops.difference(a, b).getextrema()), 16, f.name)
        self.assertGreater(geaendert, 5)

    def test_der_esp_kennt_dieselben_symbole(self):
        quelle = (u.WURZEL / "firmware/n/components/n_kern/src/n_seitenbild.c").read_text()
        zahlen = [int(x, 16) for x in re.findall(r"0x[0-9A-F]+", re.search(r"BELEGT\[2\]\[16\] = \{(.*?)\};", quelle, re.S).group(1))]
        self.assertEqual(zahlen, [sum(1 << s for s in range(16) if (a, r << 4 | s) in js.BELEGT) for a in (0, 1) for r in range(16)])


class Update(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        for name, s in (("alt", ALT), ("neu", NEU)):
            (self.tmp / name).mkdir()
            for n, b in s.items():
                (self.tmp / name / n).write_bytes(b)
        self.ziel = du.umpacken(self.tmp / "alt", self.tmp / "neu")
        self.dienste = []

    def tearDown(self):
        import shutil
        for d in self.dienste:
            d.zu()
        shutil.rmtree(self.tmp)

    def dienst(self, *a, **k):
        self.dienste.append(Dienst(*a, **k))
        return self.dienste[-1]

    def stand(self):
        return u.Stand(self.tmp / "stand.json", u.kennung(self.ziel))

    def fertig(self, t5):
        for k, b in u.bloecke(self.ziel).items():
            if b != b"\xff" * u.BLOCK:
                self.assertEqual(t5.flash.get(k), b, f"Block {k}")
        self.assertEqual(list(t5.seiten), [4])
        self.assertTrue(t5.seiten[4].startswith(b"\xff\xd8") and t5.seiten[4].endswith(b"\xff\xd9"))

    def test_umpacken_laesst_alte_icons_liegen(self):
        self.assertEqual(self.ziel["24_x.ICO"], ALT["24_x.ICO"])
        self.assertGreater(du.pruefen(self.tmp / "neu", self.ziel), 0)
        icons, seiten, tabellen = u.planen(ALT, self.ziel)
        self.assertTrue(icons and all(k // 8 >= 27 for k, _ in icons))
        self.assertEqual([k for k, _ in seiten], [4])
        self.assertEqual([k // 8 for k, _ in tabellen], [14, 13])

    def test_umpacken_verlaengert_die_letzte_datei_wenn_keine_neue_passt(self):
        bis, du.BIS = du.BIS, 27             # Block 24–26 belegt, in Block 27 ist für eine neue Datei samt Index kein Platz
        try:
            ziel = du.umpacken(self.tmp / "alt", self.tmp / "neu")
        finally:
            du.BIS = bis
        self.assertEqual([n for n in ziel if n.endswith(".ICO")], ["24_x.ICO"])
        alt, lang = ALT["24_x.ICO"], ziel["24_x.ICO"]
        self.assertGreater(len(lang), len(alt))
        self.assertEqual(lang[du.KOPF:len(alt)], alt[du.KOPF:])                       # Daten bleiben liegen
        self.assertEqual(lang[:8 * len(ZIFFERN)], alt[:8 * len(ZIFFERN)])             # ihre Einträge auch
        self.assertEqual(du.ico_lesen(lang)[:len(ZIFFERN)], ZIFFERN)
        self.assertGreater(du.pruefen(self.tmp / "neu", ziel), 0)

    def test_umpacken_raeumt_die_datei_mit_dem_wenigsten_gebrauchten(self):
        voll = [(8, 8, bytes([i % 251, i // 251]) * 64) for i in range(1, 2001)]    # braucht der neue Satz nicht
        bis, du.BIS, grenze, du.DATEI_MAX = du.BIS, 28, du.DATEI_MAX, len(du.ico_bauen(voll))
        (self.tmp / "alt" / "27_x.ICO").write_bytes(du.ico_bauen(voll))
        (self.tmp / "alt" / "24_x.ICO").write_bytes(ALT["24_x.ICO"] + b"\0" * (du.DATEI_MAX - len(ALT["24_x.ICO"])))
        try:
            with self.assertRaises(du.KeinPlatz):
                du._umpacken(self.tmp / "alt", self.tmp / "neu", du.dateien_lesen(self.tmp / "alt"))
            ziel = du.umpacken(self.tmp / "alt", self.tmp / "neu")
        finally:
            du.BIS, du.DATEI_MAX = bis, grenze
        self.assertEqual(ziel["24_x.ICO"], (self.tmp / "alt" / "24_x.ICO").read_bytes())      # Gebrauchtes bleibt liegen
        self.assertFalse(set(du.ico_lesen(ziel["27_x.ICO"])) & set(voll))
        self.assertGreater(du.pruefen(self.tmp / "neu", ziel), 0)

    def test_umpacken_haengt_nur_eintraege_an_wenn_alle_bilder_schon_da_sind(self):
        # dieselben Bilder in neuer Folge (Soll-Balken mit neuer Skala): neue Einträge im Index, kein neues Pixel
        folge = [ZIFFERN[0], ZIFFERN[0], ZIFFERN[5], ZIFFERN[9]]
        ordner = self.tmp / "umsortiert"
        ordner.mkdir()
        for n, b in {**ALT, "14ShowFile.bin": show([(0x2000, len(folge), 24, 0)]), "24_x.ICO": du.ico_bauen(folge)}.items():
            (ordner / n).write_bytes(b)
        ziel = du.umpacken(self.tmp / "alt", ordner)
        self.assertEqual([n for n in ziel if n.endswith(".ICO")], ["24_x.ICO"])
        alt, neu = ALT["24_x.ICO"], ziel["24_x.ICO"]
        self.assertEqual(len(neu), len(alt))
        self.assertEqual(neu[du.KOPF:], alt[du.KOPF:])
        self.assertEqual(neu[:8 * len(ZIFFERN)], alt[:8 * len(ZIFFERN)])
        self.assertEqual(du.ico_lesen(neu)[len(ZIFFERN):], folge)
        self.assertGreater(du.pruefen(ordner, ziel), 0)
        t5 = T5(ALT)                                       # Datei 24 liest das Display nicht zurück: flashen läuft trotzdem durch
        u.flashen(self.dienst(t5).display(), ALT, ziel, u.Stand(self.tmp / "stand2.json", u.kennung(ziel)), sagen=lambda *_: None)
        for k, b in u.bloecke(ziel).items():
            if b != b"\xff" * u.BLOCK:
                self.assertEqual(t5.flash.get(k), b, f"Block {k}")

    def test_umpacken_prueft_bilder(self):
        falsch = dict(self.ziel)
        n = next(n for n in falsch if n.endswith(".ICO") and n not in ALT)
        falsch[n] = falsch[n][:-1] + bytes([falsch[n][-1] ^ 1])
        with self.assertRaises(ValueError):
            du.pruefen(self.tmp / "neu", falsch)

    def test_noch_einmal_dasselbe_ist_nichts(self):
        self.assertEqual(u.planen(self.ziel, self.ziel), ([], [], []))

    def test_glatter_lauf(self):
        t5 = T5(ALT)
        s = self.dienst(t5)
        u.flashen(s.display(), ALT, self.ziel, self.stand(), sagen=lambda *_: None)
        self.fertig(t5)
        self.assertEqual((t5.neustarts, s.ende, t5.gezeigt), (1, 1, u.SEITE_UPDATE))

    def test_grosses_seitenbild_geht_in_stuecken(self):
        """Ein Bild über 40.000 Byte passt in keine Anfrage an den ESP (Seite „Wartung“ mit 59 KB)"""
        import random
        from PIL import Image
        import io
        im, a = Image.new("RGB", (320, 480), (22, 13, 8)), io.BytesIO()
        im.paste(Image.frombytes("RGB", (190, 190), random.Random(1).randbytes(3 * 190 * 190)), (32, 32))
        im.save(a, "BMP")
        soll = u.jpeg(a.getvalue())
        self.assertGreater(len(soll), 40000)
        t5 = T5(ALT)
        self.dienst(t5).display().seite_schreiben(4, soll)
        self.assertEqual(t5.seiten[4], soll)
        self.assertLessEqual({x[:2] for x in js.symbole(t5.seiten[4])}, js.BELEGT)

    def test_gestoerte_leitung(self):
        for saat in range(4):
            t5 = T5(ALT)
            s = self.dienst(t5, stoerung=0.002, saat=saat)
            d = s.display(10)
            (self.tmp / "stand.json").unlink(missing_ok=True)
            u.flashen(d, ALT, self.ziel, self.stand(), sagen=lambda *_: None)
            self.fertig(t5)
            self.assertGreater(d.wiederholt, 0)

    def test_abbruch_laesst_den_alten_satz_heil_und_geht_weiter(self):
        t5 = T5(ALT)
        s = self.dienst(t5)
        s.absturz_ab = 600
        with self.assertRaises(u.Fehler):
            u.flashen(s.display(0.1), ALT, self.ziel, self.stand(), sagen=lambda *_: None)
        for k, b in u.bloecke(ALT).items():
            self.assertEqual(t5.flash[k], b, f"alter Block {k}")
        stand = self.stand()
        self.assertTrue(stand.ist("probe") and len(stand.fertig) > 1)
        s.absturz_ab, vor = None, s.anfragen
        u.flashen(s.display(), ALT, self.ziel, stand, sagen=lambda *_: None)
        self.fertig(t5)
        self.assertGreater(vor, 0)

    def test_falsche_adresse_faellt_an_der_probe_auf(self):
        class Anders(T5):                    # ein Display, das die Blocknummer anders liest
            def ausfuehren(self):
                if self.ram[2 * 0xAA] == 0x5A and self.ram[2 * 0xAA + 1] == 2:
                    self.ram[2 * 0xAA + 2:2 * 0xAA + 4] = struct.pack(">H", 0x7FF)
                super().ausfuehren()
        t5 = Anders(ALT)
        with self.assertRaisesRegex(u.Fehler, "Probeblock"):
            u.flashen(self.dienst(t5).display(), ALT, self.ziel, self.stand(), sagen=lambda *_: None)
        for k, b in u.bloecke(ALT).items():
            self.assertEqual(t5.flash[k], b)

    def test_anderer_satz_auf_dem_display(self):
        # Übertragen wird nur der Unterschied. Liegt etwas anderes auf dem Display als angenommen, darf nichts geschrieben werden
        bilder = [icon(200, 200, 100 + i) for i in range(12)]
        alt = {**ALT, "72_x.ICO": du.ico_bauen(bilder)}
        ziel = {**self.ziel, "72_x.ICO": alt["72_x.ICO"]}
        t5 = T5({**alt, "72_x.ICO": du.ico_bauen(bilder[::-1])})
        vorher = dict(t5.flash)
        with self.assertRaisesRegex(u.Fehler, "anderer Satz"):
            u.flashen(self.dienst(t5).display(), alt, ziel, self.stand(), sagen=lambda *_: None)
        self.assertEqual((t5.flash, t5.seiten, t5.gezeigt), (vorher, {}, None))
        t5 = T5(alt)
        u.flashen(self.dienst(t5).display(), alt, ziel, self.stand(), sagen=lambda *_: None)
        self.assertEqual(t5.neustarts, 1)

    def test_nicht_in_standby(self):
        s = self.dienst(T5(ALT))
        s.antwort = 409, '{"fehler": "Erst die Maschine in Standby schalten", "code": "nicht_standby"}'.encode()
        with self.assertRaisesRegex(u.Fehler, "Standby"):
            u.flashen(s.display(), ALT, self.ziel, self.stand(), sagen=lambda *_: None)
        self.assertEqual(s.anfragen, 1)

    def test_rahmen(self):
        f = u.schreiben(0x8000, bytes(2 * u.WORTE))
        self.assertEqual(len(f), 124)
        self.assertEqual(u.zerlegen(b"\x5a\x5a\xa5\x05\x82OK" + b"xx" + u.rahmen(b"\x82OK") + u.lesen(0x0F, 1)), [b"\x82OK", b"\x83\0\x0f\x01"])

    # ------------------------------------------------ Zeichen, Tabelle
    SCHRIFT = bytes(range(256)) * 48

    def mit_schrift(self, **anders):
        """Der Satz ALT mit einer Basisgrafik mehr und ihren Zeichen"""
        feld = glyphen.element(0x3A00)
        sh = bytearray(ALT["14ShowFile.bin"])
        sh[16] += 1
        return {**ALT, "14ShowFile.bin": bytes(sh[:-32]) + feld + b"\xff" * 32, "23_glyphen.BIN": self.SCHRIFT, **anders}

    def test_schrift_geht_vor_den_tabellen_in_block_23(self):
        icons, seiten, tabellen = u.planen(ALT, self.mit_schrift())
        self.assertEqual(([k for k, _ in icons], seiten, [k for k, _ in tabellen]), ([23 * 8], [], [14 * 8]))
        t5 = T5(ALT)
        u.flashen(self.dienst(t5).display(), ALT, self.mit_schrift(), self.stand(), sagen=lambda *_: None)
        self.assertEqual(t5.flash[23 * 8], self.SCHRIFT.ljust(u.BLOCK, b"\xff"))
        self.assertEqual(t5.neustarts, 1)

    def test_schrift_kommt_erst_beim_zweiten_mal_richtig_an(self):
        t5 = Verfaelscht(ALT, block=23 * 8, male=1)
        d = self.dienst(t5).display()
        d.block_schreiben(23 * 8, self.SCHRIFT, geprueft=True)
        self.assertEqual(t5.flash[23 * 8], self.SCHRIFT.ljust(u.BLOCK, b"\xff"))
        self.assertEqual(d.wiederholt, 1)

    def test_falsche_schrift_wird_nie_geschrieben(self):
        t5 = Verfaelscht(ALT, block=23 * 8, male=99)
        with self.assertRaisesRegex(u.Fehler, "Block 184 kommt nicht richtig"):
            u.flashen(self.dienst(t5).display(), ALT, self.mit_schrift(), self.stand(), sagen=lambda *_: None)
        self.assertNotIn(23 * 8, t5.flash)
        for k, b in u.bloecke(ALT).items():
            self.assertEqual(t5.flash[k], b, f"alter Block {k}")
        self.assertEqual((t5.neustarts, t5.versuche), (0, 3))

    def test_tabelle_tauscht_nur_14_und_schrift(self):
        t5 = T5(ALT)
        s = self.dienst(t5)
        ergebnis = u.tabelle_tauschen(s.display(), ALT, self.mit_schrift(), sagen=lambda *_: None)
        soll = u.bloecke(self.mit_schrift())
        self.assertEqual({k for k, b in t5.flash.items() if u.bloecke(ALT).get(k) != b}, {14 * 8, 23 * 8})
        self.assertEqual((t5.flash[14 * 8], t5.flash[23 * 8]), (soll[14 * 8], soll[23 * 8]))
        self.assertEqual((t5.seiten, t5.neustarts, s.ende), ({}, 1, 1))
        self.assertEqual(ergebnis, self.mit_schrift())
        # zurück: Die Schrift bleibt liegen und steht deshalb weiter im Satz des Displays
        zurueck = u.tabelle_tauschen(s.display(), ergebnis, ALT, sagen=lambda *_: None)
        self.assertEqual(t5.flash[14 * 8], u.bloecke(ALT)[14 * 8])
        self.assertEqual(zurueck, {**ALT, "23_glyphen.BIN": self.SCHRIFT})

    def test_tabelle_lehnt_alles_andere_ab(self):
        t5 = T5(ALT)
        vorher = dict(t5.flash)
        for name, anders in (("Taste", {"13TouchFile.bin": b"\x13" * 901}), ("Seite", {"04_m.bmp": bmp((1, 2, 3))}),
                             ("Icons", {"40_y.ICO": du.ico_bauen(NEUE)}), ("Startwerte", {"22_Config.bin": b"\1" * 131076})):
            with self.subTest(name), self.assertRaisesRegex(u.Fehler, "flashen"):
                u.tabelle_tauschen(self.dienst(t5).display(), ALT, self.mit_schrift(**anders), sagen=lambda *_: None)
        with self.assertRaisesRegex(u.Fehler, "nichts"):
            u.tabelle_tauschen(self.dienst(t5).display(), ALT, ALT, sagen=lambda *_: None)
        self.assertEqual((t5.flash, t5.neustarts, sum(d.anfragen for d in self.dienste)), (vorher, 0, 0))

    def test_tabelle_prueft_erst_den_satz_auf_dem_display(self):
        bilder = [icon(200, 200, 100 + i) for i in range(12)]
        alt = {**ALT, "72_x.ICO": du.ico_bauen(bilder)}
        t5 = T5({**alt, "72_x.ICO": du.ico_bauen(bilder[::-1])})
        vorher = dict(t5.flash)
        with self.assertRaisesRegex(u.Fehler, "anderer Satz"):
            u.tabelle_tauschen(self.dienst(t5).display(), alt, self.mit_schrift(**{"72_x.ICO": alt["72_x.ICO"]}), sagen=lambda *_: None)
        self.assertEqual(t5.flash, vorher)

    def test_falsche_tabelle_wird_nie_geschrieben(self):
        t5 = Verfaelscht(ALT, block=14 * 8, male=99)
        with self.assertRaisesRegex(u.Fehler, "Block 112 kommt nicht richtig"):
            u.tabelle_tauschen(self.dienst(t5).display(), ALT, self.mit_schrift(), sagen=lambda *_: None)
        self.assertEqual((t5.flash[14 * 8], t5.neustarts), (u.bloecke(ALT)[14 * 8], 0))

    def test_gestoerte_leitung_bei_der_tabelle(self):
        for saat in range(3):
            t5 = T5(ALT)
            u.tabelle_tauschen(self.dienst(t5, stoerung=0.002, saat=saat).display(10), ALT, self.mit_schrift(), sagen=lambda *_: None)
            for k in (14 * 8, 23 * 8):
                self.assertEqual(t5.flash[k], u.bloecke(self.mit_schrift())[k])

    def test_getauschte_bloecke_gelten_nicht_mehr_als_erledigt(self):
        """flashen A, tabelle mit anderer Schrift, wieder flashen A: Der Merkzettel von A darf die Schrift nicht überspringen"""
        t5, a = T5(ALT), self.mit_schrift()
        stand = u.Stand(self.tmp / "stand.json", u.kennung(a))
        u.flashen(self.dienst(t5).display(), ALT, a, stand, sagen=lambda *_: None)
        auf = u.tabelle_tauschen(self.dienst(t5).display(), a, self.mit_schrift(**{"23_glyphen.BIN": self.SCHRIFT[::-1], "14ShowFile.bin": ALT["14ShowFile.bin"]}),
                                 self.tmp / "stand.json", sagen=lambda *_: None)
        self.assertTrue(u.Stand(self.tmp / "stand.json", u.kennung(a)).ist("probe"))      # der Rest des Merkzettels bleibt
        u.flashen(self.dienst(t5).display(), auf, a, u.Stand(self.tmp / "stand.json", u.kennung(a)), sagen=lambda *_: None)
        self.assertEqual(t5.flash[23 * 8], u.bloecke(a)[23 * 8])

    def test_ablage_ist_danach_der_satz_des_displays(self):
        ablage = self.tmp / "ablage"
        u.ablegen(ablage, ALT)
        (ablage / "99_alt.bmp").write_bytes(b"x")
        u.ablegen(ablage, self.mit_schrift())
        self.assertEqual({f.name: f.read_bytes() for f in ablage.iterdir()}, self.mit_schrift())

    def test_befehle(self):
        """Die ganze Kommandozeile: tabelle legt den neuen Stand ab, plan schreibt nichts"""
        t5 = T5(ALT)
        s = self.dienst(t5)
        esp = u.Esp("127.0.0.1", s.server.server_address[1], 3, 0.02)
        ablage, neu = self.tmp / "ablage", self.tmp / "mit"
        u.ablegen(ablage, ALT)
        u.ablegen(neu, self.mit_schrift())

        def ruf(*a):
            aus = io.StringIO()
            with mock.patch.object(u, "Esp", lambda *_: esp), mock.patch.object(u, "__file__", str(self.tmp / "x.py")), \
                    mock.patch.object(sys, "argv", ["x", *map(str, a)]), contextlib.redirect_stdout(aus), contextlib.redirect_stderr(aus):
                return u.main(), aus.getvalue()
        self.assertEqual(ruf("plan", ablage, neu)[0], 0)
        self.assertEqual((s.anfragen, t5.neustarts), (0, 0))
        self.assertEqual(ruf("tabelle", ablage, neu, "--ablage", ablage)[0], 0)
        self.assertEqual({f.name: f.read_bytes() for f in ablage.iterdir()}, self.mit_schrift())
        vorher = s.anfragen
        st, aus = ruf("tabelle", ablage, neu, "--ablage", ablage)
        self.assertEqual((st, s.anfragen), (1, vorher + 1))                    # nichts zu tun, nur der Roh-Modus wird beendet
        self.assertIn("nichts zu tauschen", aus)

    def test_der_esp_wartet_nach_einer_absage(self):
        """Am echten ESP ist das WLAN schwach, da wartet der eine Sekunde. Im Test darf es schneller"""
        s = self.dienst(T5(ALT))
        s.antwort = 503, b'{"fehler": "Die Leitung ist belegt"}'
        for pause in (0.02, None):
            esp = u.Esp("127.0.0.1", s.server.server_address[1], 3) if pause is None \
                else u.Esp("127.0.0.1", s.server.server_address[1], 3, pause)
            male = []
            with mock.patch.object(u.time, "sleep", male.append), self.assertRaises(u.Fehler):
                esp.roh(b"")
            self.assertEqual(male, [(pause if pause is not None else 1)] * u.VERSUCHE, f"pause {pause}")

    def test_main_schreibt_jede_zeile_sofort(self):
        """Wer ein laufendes Update in einer Datei mitliest, soll nicht minutenlang nichts sehen"""
        class Aus:
            def __init__(self):
                self.male = []

            def reconfigure(self, **k):
                self.male.append(k)

        aus = Aus()
        with mock.patch.object(sys, "argv", ["display_update.py", "plan"]), mock.patch.object(sys, "stdout", aus), \
                contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            u.main()
        self.assertEqual(aus.male, [{"line_buffering": True}])

    def test_geschuetzter_bereich(self):
        with self.assertRaises(u.Fehler):
            u.planen(ALT, {**ALT, "12_x.ICO": du.ico_bauen(NEUE)})
        for name in ("0_x.BIN", "11_x.BIN", "12_x.BIN", "21_x.BIN"):
            with self.subTest(name), self.assertRaises(u.Fehler):
                u.planen(ALT, {**ALT, name: b"x" * 100})


if __name__ == "__main__":
    unittest.main()
