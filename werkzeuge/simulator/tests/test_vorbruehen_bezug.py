"""Bezug mit Vorbrühen im Simulator wie die Hauptplatine ab 1.12: Die Zeit bleibt 0, bis Pumpe und Pause zu Ende sind."""
import unittest

from test_platine_api import kern, laufen


def zustand(k):
    status, o = k.api("GET", "/api/v1/zustand", {}, None)
    assert status == 200, o
    return o


def bezug(k, dauer_s):
    status, o = k.api("POST", "/api/v1/sim", {}, {"aktion": "bezug", "dauer_s": dauer_s})
    assert status == 200, o


class Vorbruehen(unittest.TestCase):
    def setUp(self):
        self.k = kern("bereit", platine="eigen")
        self.k.platine_regel.einst.update(vorbruehen_an=1, vorbruehen_ms=2000, vorbruehen_pause_ms=3000)
        laufen(self.k, 1)

    def stand(self):
        z = zustand(self.k)
        return z["regel"]["bezug"]["vorbrueht"], z["werte"]["bezug.dauer_s"]["wert"]

    def letzter(self):
        return zustand(self.k)["werte"]["bezug.letzter"]["wert"]

    def test_zeit_erst_nach_der_pause(self):
        bezug(self.k, 30)
        laufen(self.k, 3)
        self.assertEqual(self.stand(), (True, 0))
        self.assertEqual(zustand(self.k)["regel"]["zustand"]["text"], "Bezug")
        laufen(self.k, 5)
        vorbrueht, s = self.stand()
        self.assertFalse(vorbrueht)
        self.assertTrue(3 <= s <= 4, s)
        laufen(self.k, 30)
        self.assertEqual(zustand(self.k)["regel"]["zustand"]["text"], "Bereit")
        b = self.letzter()
        self.assertEqual((b["klasse"], round(b["dauer_s"])), ("bezug", 25))

    def test_hebel_im_vorbruehen_wieder_unten(self):
        bezug(self.k, 4)
        laufen(self.k, 12)
        b = self.k.logik.bezuege[-1]   # eine Geste ist kein „letzter Bezug“
        self.assertEqual((b["klasse"], b["dauer_s"]), ("geste", 0))
        self.assertFalse(self.stand()[0])

    def test_ohne_vorbruehen_wie_bisher(self):
        self.k.platine_regel.einst["vorbruehen_an"] = 0
        bezug(self.k, 30)
        laufen(self.k, 3)
        vorbrueht, s = self.stand()
        self.assertFalse(vorbrueht)
        self.assertTrue(3 <= s <= 4, s)


if __name__ == "__main__":
    unittest.main()
