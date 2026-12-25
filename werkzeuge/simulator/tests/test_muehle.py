"""Mühle: Zugangsdaten bei neuer Adresse (Simulator wie firmware/n) und die Haken, die main/web.c aufruft."""
import pathlib
import re
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import muehle  # noqa: E402

MAIN = pathlib.Path(__file__).resolve().parents[3] / "firmware/n/main"


class NeueAdresse(unittest.TestCase):
    def eingerichtet(self):
        m = muehle.Muehle()
        m.post({"aktion": "einrichten", "typ": "shelly", "adresse": "192.0.2.61", "benutzer": "a", "passwort": "b"})
        return m

    def test_zugangsdaten_weg(self):
        m = self.eingerichtet()
        _, s = m.post({"aktion": "einrichten", "typ": "shelly", "adresse": "192.0.2.99"})
        self.assertFalse(s["passwort_da"])
        self.assertEqual((m.benutzer, m.passwort, m.schluessel), ("", "", ""))

    def test_gleiche_adresse_behaelt_sie(self):
        _, s = self.eingerichtet().post({"aktion": "einrichten", "typ": "shelly", "adresse": "192.0.2.61"})
        self.assertTrue(s["passwort_da"])


class Meross(unittest.TestCase):
    def test_ohne_schluessel_nicht_eingerichtet(self):
        s, r = muehle.Muehle().post({"aktion": "einrichten", "typ": "meross", "adresse": "192.0.2.63"})
        self.assertEqual((200, False), (s, r["eingerichtet"]))

    def test_keine_anmeldung_mehr(self):
        m = muehle.Muehle()
        self.assertEqual(400, m.post({"aktion": "konto", "email": "a@b", "passwort": "x"})[0])
        self.assertNotIn("konto", m.stand())


class Haken(unittest.TestCase):
    def test_je_haken_eine_starke_fassung(self):
        web = (MAIN / "web.c").read_text(encoding="utf-8")
        for name in ("web_zusatz", "muehle_web", "waage_web", "mqtt_web"):
            stark = [p.name for p in MAIN.glob("*.c")
                     if re.search(rf"^void {name}\(httpd_handle_t", p.read_text(encoding="utf-8"), re.M)]
            self.assertEqual(len(stark), 1, (name, stark))
            self.assertRegex(web, rf"__attribute__\(\(weak\)\) void {name}\(")
            self.assertRegex(web, rf"\n    {name}\(s_server\);")


if __name__ == "__main__":
    unittest.main()
