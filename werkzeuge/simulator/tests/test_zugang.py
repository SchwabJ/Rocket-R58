"""Freiwilliges Kennwort: Simulator wie firmware/n, und im ESP fragt jeder Weg der API danach."""
import pathlib
import re
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import zugang  # noqa: E402

N = pathlib.Path(__file__).resolve().parents[3] / "firmware/n"


class Simulator(unittest.TestCase):
    def test_ablauf(self):
        z = zugang.Zugang()
        self.assertTrue(z.darf("PUT", "/api/v1/regeln", {}, ""))
        status, _, cookie = z.post({"aktion": "setzen", "neu": "Kaffee42"})
        self.assertEqual(status, 200)
        keks = cookie.split(";")[0]
        self.assertFalse(z.darf("PUT", "/api/v1/regeln", {}, ""))
        self.assertTrue(z.darf("PUT", "/api/v1/regeln", {}, "a=b; " + keks))
        self.assertTrue(z.darf("POST", "/api/v1/absicht", {}, ""))
        for art in ("ein", "standby", "soll_kaffee", "eco"):
            self.assertTrue(z.darf("POST", "/api/v1/absicht", {"art": art}, ""), art)
        for art in ("zeitplan_aktiv", "abwesend_bis", "sperre", "bootschutz_zuruecksetzen"):
            self.assertFalse(z.darf("POST", "/api/v1/absicht", {"art": art}, ""), art)
            self.assertTrue(z.darf("POST", "/api/v1/absicht", {"art": art}, keks), art)
        self.assertTrue(z.darf("POST", "/api/v1/muehle", {"aktion": "schalten"}, ""))
        self.assertFalse(z.darf("POST", "/api/v1/muehle", {"aktion": "einrichten"}, ""))
        self.assertFalse(z.darf("GET", "/api/v1/matter", None, ""))
        self.assertFalse(z.darf("GET", "/api/v1/matter/", None, ""))
        self.assertEqual(z.post({"aktion": "entfernen", "kennwort": "x"})[0], 403)
        self.assertEqual(z.post({"aktion": "setzen", "kennwort": "Kaffee42", "neu": "kurz"})[0], 422)
        self.assertEqual(z.post({"aktion": "setzen", "kennwort": "Kaffee42", "neu": "Espresso7"})[0], 200)
        self.assertFalse(z.darf("PUT", "/api/v1/regeln", {}, keks))
        self.assertEqual(z.post({"aktion": "entfernen", "kennwort": "Espresso7"})[0], 200)
        self.assertTrue(z.darf("PUT", "/api/v1/regeln", {}, ""))


class Esp(unittest.TestCase):
    def test_freie_wege_wie_im_simulator(self):
        c = (N / "components/n_kern/src/n_zugang.c").read_text(encoding="utf-8")
        frei = re.search(r"FREI\[\] = \{(.*?)\};", c, re.S)[1]
        self.assertEqual(tuple(re.findall(r'"([^"]+)"', frei)), zugang.FREI)

    def test_geschuetzte_absichten_wie_im_simulator(self):
        c = (N / "components/n_kern/src/n_zugang.c").read_text(encoding="utf-8")
        zu = re.search(r"ZU\[\] = \{(.*?)\};", c, re.S)[1]
        self.assertEqual(tuple(re.findall(r'"([^"]+)"', zu)), zugang.GESCHUETZT)
        web = (N / "main/web.c").read_text(encoding="utf-8")
        self.assertIn("nz_absicht_frei(", web)

    def test_jeder_weg_fragt(self):
        """Jede Funktion, die unter /api/ angemeldet ist, ruft web_erlaubt auf: Ein neuer Weg ohne Prüfung fällt hier auf"""
        n = 0
        for datei in (N / "main").glob("*.c"):
            t = datei.read_text(encoding="utf-8")
            for weg, funktion in re.findall(r'\.uri = "(/api/[^"]*)".*?\.handler = (\w+)', t):
                rumpf = re.search(rf"^static esp_err_t {funktion}\(httpd_req_t \*req\)\s*\{{(.*?)(?:^\}}|\}}$)", t, re.S | re.M)
                self.assertIsNotNone(rumpf, (datei.name, funktion))
                self.assertIn("web_erlaubt(req, ", rumpf[1], (datei.name, weg, funktion))
                n += 1
        self.assertGreaterEqual(n, 14)


if __name__ == "__main__":
    unittest.main()
