"""Display-Update gegen ein nachgebautes T5 hinter einem nachgebauten ESP, mit Störungen auf Leitung und WLAN."""
import http.server
import random
import struct
import sys
import tempfile
import threading
import unittest
from pathlib import Path
from urllib.parse import parse_qs, urlparse

sys.path.insert(0, str(Path(__file__).resolve().parent))
import display_update as u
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
        return u.Display(u.Esp("127.0.0.1", self.server.server_address[1], geduld), sagen=lambda *_: None)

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
        im.paste(Image.frombytes("RGB", (128, 128), random.Random(1).randbytes(3 * 128 * 128)), (40, 40))
        im.save(a, "BMP")
        soll = u.jpeg(a.getvalue())
        self.assertGreater(len(soll), 40000)
        t5 = T5(ALT)
        self.dienst(t5).display().seite_schreiben(4, soll)
        self.assertEqual(t5.seiten[4], soll)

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
        s.absturz_ab = 180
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

    def test_geschuetzter_bereich(self):
        with self.assertRaises(u.Fehler):
            u.planen(ALT, {**ALT, "12_x.ICO": du.ico_bauen(NEUE)})


if __name__ == "__main__":
    unittest.main()
