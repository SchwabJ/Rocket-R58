import unittest
from z1_probe import LAEUFE, ZEILE, urteil

OHNE, MIT = (1, 3, 0, 256, 256, 256), (1, 2, 0, 0, 0, 0)


class Urteil(unittest.TestCase):
    def pruefe(self, art, zeile, gut, wort="", n=LAEUFE):
        # Ein einziger schlechter Lauf unter guten muss reichen
        heil = OHNE if art == "ohne" else MIT
        ok, text = urteil(art, [heil] * (n - 1) + [zeile])
        self.assertEqual(ok, gut, text)
        self.assertIn(wort, text)

    def test_heil(self):
        self.pruefe("ohne", OHNE, True)
        self.pruefe("mit", MIT, True)

    def test_fehler(self):
        self.pruefe("mit", (1, 3, 0, 256, 256, 256), False, "nichts zurück")    # keine Brücke, Transistor tot
        self.pruefe("mit", (1, 0, 0, 256, 256, 256), False, "nichts zurück")    # Empfang hängt unten
        self.pruefe("mit", (1, 2, 0, 0, 0, 1), False, "1 von")                  # ein Byte bei doppelter Geschwindigkeit
        self.pruefe("mit", (0, 2, 0, 0, 0, 0), False, "5 V")
        self.pruefe("mit", (1, 2, 7, 0, 0, 0), False, "ungültig")
        self.pruefe("ohne", (1, 2, 0, 0, 0, 0), False, "verbunden")             # Zinnbrücke GP1–GP2
        self.pruefe("ohne", (1, 3, 0, 256, 255, 256), False)
        self.pruefe("ohne", (0, 3, 0, 256, 256, 256), False, "5 V")
        self.pruefe("mit", MIT, False, "nur", n=LAEUFE - 1)

    def test_zeile(self):
        z = ZEILE.search("Z1 lauf=3 5V=1 pegel=2 selbst=0 9600=0 115200=0 230400=12\r\n")
        self.assertEqual(tuple(map(int, z.groups())), (1, 2, 0, 0, 0, 12))


if __name__ == "__main__":
    unittest.main()
