"""Statische Prüfung der neuen Seiten der Ersatzplatine: Parameter aus der Adresse (location.hash) und Dateiinhalte sind
Eingaben von außen und dürfen nie ungeprüft in HTML landen (DOM-XSS)."""
import pathlib
import re
import unittest

WEB = pathlib.Path(__file__).resolve().parents[3] / "firmware/n/web"


class AdressParameter(unittest.TestCase):
    def test_handbuch_abschnitt_nur_aus_der_liste(self):
        t = (WEB / "seiten/handbuch.js").read_text(encoding="utf-8")
        self.assertIn("abschnitte().some(a => a[0] === sq)", t)
        # kein href mit ungeprüftem Parameter
        for m in re.finditer(r'href="[^"]*\$\{([^}]+)\}', t):
            if m.group(1) == "lk":   # einstLink() kodiert selbst
                continue
            self.assertIn("encodeURIComponent", m.group(0), m.group(0))

    def test_hash_wird_nirgends_als_html_ausgegeben(self):
        for name in ("seiten/handbuch.js", "regel.js", "seiten/anschluesse.js", "seiten/sichern.js", "seiten/regler.js", "seiten/sicherheit.js"):
            t = (WEB / name).read_text(encoding="utf-8")
            for m in re.finditer(r"[^\n]*location\.hash[^\n]*", t):
                z = m.group(0)
                self.assertNotRegex(z, r"innerHTML|insertAdjacentHTML|setHTML", f"{name}: {z.strip()}")

    def test_dateiinhalt_der_sicherung_nur_escaped(self):
        t = (WEB / "seiten/sichern.js").read_text(encoding="utf-8")
        # Name, Zeitstempel, Werte und Fehlertexte stammen aus der Datei beziehungsweise Antworten: immer durch esc()
        for muster in ("esc(datei.name)", "esc(new Date(datei.erzeugt)", "esc(String(x.neu))", "esc(x.n)", "esc(f.text)"):
            self.assertIn(muster, t, muster)
        self.assertNotIn("innerHTML = datei", t)


if __name__ == "__main__":
    unittest.main()
