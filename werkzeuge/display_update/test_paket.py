"""paket_pruefen prüft ein Aufspielpaket ohne Netz: flashen.sh, ESP, Hauptplatine, Display."""
from __future__ import annotations

import contextlib
import io
import json
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import paket_pruefen as pp

MAX_ESP = 0x370000
KENNUNG = bytes.fromhex("3254cdab")


def esp_bin(fassung: str = "0.4.21", kennung: bytes = KENNUNG, groesse: int = 200) -> bytes:
    d = bytearray(groesse)
    d[32:36] = kennung
    d[48:48 + len(fassung)] = fassung.encode()
    return bytes(d)


class PaketTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.wurzel = Path(tmp.name)

    def paket(self, name: str = "paket") -> Path:
        p = self.wurzel / name
        p.mkdir()
        return p

    def flashen(self, p: Path, inhalt: str = "#!/bin/sh\nexit 0\n") -> None:
        (p / "flashen.sh").write_text(inhalt)

    def esp(self, p: Path, version: str = "0.4.21", daten: bytes | None = None) -> None:
        o = p / f"esp_{version}"
        o.mkdir()
        (o / "rocket_n.bin").write_bytes(esp_bin(version) if daten is None else daten)

    def hauptplatine(self, p: Path, version: str = "1.8.0", json_version: str | None = None,
                     app: bytes | None = b"appdaten") -> None:
        o = p / f"hauptplatine_{version}"
        o.mkdir()
        (o / "rocket.json").write_text(json.dumps({"version": version if json_version is None else json_version}))
        if app is not None:
            (o / "rocket_app.bin").write_bytes(app)

    def display(self, p: Path, version: str = "0.9.0") -> Path:
        o = p / f"display_{version}"
        o.mkdir()
        return o


class GutESP(PaketTest):
    def test_gutes_paket_nur_esp(self):
        p = self.paket()
        self.flashen(p)
        self.esp(p)
        zeilen, code = pp.pruefe_paket(p)
        self.assertEqual(code, 0, zeilen)
        self.assertTrue(any(z.startswith("ok ESP") and "KB frei" in z for z in zeilen), zeilen)
        self.assertFalse(any(z.startswith("FEHLER") for z in zeilen), zeilen)

    def test_falsche_esp_fassung(self):
        p = self.paket()
        self.flashen(p)
        self.esp(p, daten=esp_bin("0.4.20"))
        zeilen, code = pp.pruefe_paket(p)
        self.assertEqual(code, 1)
        self.assertTrue(any(z.startswith("FEHLER ESP") and "0.4.20" in z and "0.4.21" in z for z in zeilen), zeilen)

    def test_falsche_kennung(self):
        p = self.paket()
        self.flashen(p)
        self.esp(p, daten=esp_bin(kennung=b"\x00\x00\x00\x00"))
        zeilen, code = pp.pruefe_paket(p)
        self.assertEqual(code, 1)
        self.assertTrue(any(z.startswith("FEHLER ESP") and "Kennung" in z for z in zeilen), zeilen)

    def test_genau_die_grenze_ist_ok(self):
        p = self.paket()
        self.flashen(p)
        self.esp(p, daten=esp_bin(groesse=MAX_ESP))
        zeilen, code = pp.pruefe_paket(p)
        self.assertEqual(code, 0, zeilen)
        self.assertTrue(any(z.startswith("ok ESP") and "0 KB frei" in z for z in zeilen), zeilen)

    def test_ein_byte_zu_viel(self):
        p = self.paket()
        self.flashen(p)
        self.esp(p, daten=esp_bin(groesse=MAX_ESP + 1))
        zeilen, code = pp.pruefe_paket(p)
        self.assertEqual(code, 1)
        self.assertTrue(any(z.startswith("FEHLER ESP") for z in zeilen), zeilen)


class GutHauptplatine(PaketTest):
    def test_gute_hauptplatine(self):
        p = self.paket()
        self.flashen(p)
        self.hauptplatine(p)
        zeilen, code = pp.pruefe_paket(p)
        self.assertEqual(code, 0, zeilen)
        self.assertTrue(any(z.startswith("ok Hauptplatine") for z in zeilen), zeilen)

    def test_falsche_version(self):
        p = self.paket()
        self.flashen(p)
        self.hauptplatine(p, json_version="1.7.0")
        zeilen, code = pp.pruefe_paket(p)
        self.assertEqual(code, 1)
        self.assertTrue(any(z.startswith("FEHLER Hauptplatine") and "1.7.0" in z for z in zeilen), zeilen)

    def test_rocket_app_fehlt(self):
        p = self.paket()
        self.flashen(p)
        self.hauptplatine(p, app=None)
        zeilen, code = pp.pruefe_paket(p)
        self.assertEqual(code, 1)
        self.assertTrue(any(z.startswith("FEHLER Hauptplatine") and "rocket_app.bin" in z for z in zeilen), zeilen)

    def test_rocket_app_leer(self):
        p = self.paket()
        self.flashen(p)
        self.hauptplatine(p, app=b"")
        zeilen, code = pp.pruefe_paket(p)
        self.assertEqual(code, 1)
        self.assertTrue(any(z.startswith("FEHLER Hauptplatine") and "leer" in z for z in zeilen), zeilen)


@unittest.skipUnless(shutil.which("bash"), "bash fehlt")
class FlashenSH(PaketTest):
    def test_syntaxfehler(self):
        p = self.paket()
        self.flashen(p, "if ; then\nfi\n")
        self.esp(p)
        zeilen, code = pp.pruefe_paket(p)
        self.assertEqual(code, 1)
        self.assertTrue(any(z.startswith("FEHLER flashen.sh") for z in zeilen), zeilen)

    def test_fehlt(self):
        p = self.paket()
        self.esp(p)
        zeilen, code = pp.pruefe_paket(p)
        self.assertEqual(code, 1)
        self.assertTrue(any(z.startswith("FEHLER flashen.sh") and "fehlt" in z for z in zeilen), zeilen)


class LeeresPaket(PaketTest):
    def test_ganz_leer(self):
        p = self.paket()
        zeilen, code = pp.pruefe_paket(p)
        self.assertEqual(code, 1)
        self.assertTrue(any(z.startswith("FEHLER") and "Paket" in z for z in zeilen), zeilen)

    def test_nur_sicherung_zaehlt_nicht(self):
        p = self.paket()
        (p / "display_vorher").mkdir()
        (p / "vorher").mkdir()
        zeilen, code = pp.pruefe_paket(p)
        self.assertEqual(code, 1)
        self.assertTrue(any(z.startswith("FEHLER") and "Paket" in z for z in zeilen), zeilen)


class Display(PaketTest):
    def test_display_ohne_display_arg(self):
        p = self.paket()
        self.flashen(p)
        self.display(p)
        zeilen, code = pp.pruefe_paket(p)
        self.assertEqual(code, 1)
        self.assertTrue(any(z.startswith("FEHLER Display") and "ungeprüft" in z for z in zeilen), zeilen)

    def test_display_mit_display_arg_passt(self):
        p = self.paket()
        self.flashen(p)
        o = self.display(p)
        alt = self.wurzel / "alt"
        alt.mkdir()
        icons, seiten, tabellen = [(24, b"x")], [(50, b"x"), (51, b"x")], [(104, b"x")]
        umpacken = mock.Mock(return_value={})
        with mock.patch.object(pp.u, "satz_lesen", return_value={}), \
             mock.patch.object(pp.du, "umpacken", umpacken), \
             mock.patch.object(pp.du, "pruefen", return_value=5), \
             mock.patch.object(pp.u, "planen", return_value=(icons, seiten, tabellen)):
            zeilen, code = pp.pruefe_paket(p, alt)
        self.assertEqual(code, 0, zeilen)
        self.assertTrue(any(z.startswith("ok Display") and "2 Blöcke" in z and "2 Seiten" in z for z in zeilen), zeilen)
        umpacken.assert_called_once_with(alt, o)

    def test_display_umpacken_ohne_platz(self):
        p = self.paket()
        self.flashen(p)
        self.display(p)
        alt = self.wurzel / "alt"
        alt.mkdir()
        with mock.patch.object(pp.u, "satz_lesen", return_value={}), \
             mock.patch.object(pp.du, "umpacken", side_effect=ValueError("kein Platz")):
            zeilen, code = pp.pruefe_paket(p, alt)
        self.assertEqual(code, 1)
        self.assertTrue(any(z.startswith("FEHLER Display") and "kein Platz" in z for z in zeilen), zeilen)


class Aufruf(PaketTest):
    def test_main_ende_0(self):
        p = self.paket()
        self.flashen(p)
        self.esp(p)
        aus = io.StringIO()
        with contextlib.redirect_stdout(aus):
            code = pp.main([str(p)])
        self.assertEqual(code, 0)
        self.assertIn("ok ESP", aus.getvalue())

    def test_main_ende_1(self):
        p = self.paket()
        aus = io.StringIO()
        with contextlib.redirect_stdout(aus):
            code = pp.main([str(p)])
        self.assertEqual(code, 1)
        self.assertIn("FEHLER", aus.getvalue())


if __name__ == "__main__":
    unittest.main()