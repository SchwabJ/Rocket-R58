"""Uhr: Quelle „internet“ oder „manuell“ und Zeitzone (firmware/n/components/n_kern/include/n_uhr.h). Der Simulator prüft wie
der ESP und liest die Zonen aus n_uhr.c. Die App meldet die Zone beim Öffnen von selbst."""
import re
import unittest

import hilfe
from kern import N

START = 1_798_110_000_000   # 12:00 in Berlin
WEB = hilfe.SIM.parents[1] / "firmware/n/web"


def kern(start=START) -> N:
    k = N(hilfe.echt(), hilfe.echt(), "1a", None, 1.0, None, start, 58)
    k._zustand_bauen()
    return k


def api(k, methode, weg, koerper=None):
    return k.api(methode, "/api/v1/" + weg, {}, koerper)


class Uhr(unittest.TestCase):
    def test_vorgabe(self):
        st, a = api(kern(), "GET", "uhr")
        self.assertEqual(200, st)
        self.assertEqual(["internet", "Europe/Berlin", True, "2026-12-24T12:00"], [a["quelle"], a["zone"], a["gueltig"], a["zeit"]])

    def test_zone(self):
        k = kern()
        self.assertEqual(200, api(k, "PUT", "regeln", {"uhr.zone": "Europe/London"})[0])
        self.assertEqual("2026-12-24T11:00", api(k, "GET", "uhr")[1]["zeit"])
        st, a = api(k, "PUT", "regeln", {"uhr.zone": "Mars/Olympus"})
        self.assertEqual((400, "unbekannte Zeitzone"), (st, a["felder"]["uhr.zone"]))
        self.assertEqual("Europe/London", api(k, "GET", "uhr")[1]["zone"])
        self.assertEqual("America/Buenos_Aires", api(k, "PUT", "regeln", {"uhr.zone": "America/Argentina/Buenos_Aires"})[1]["uhr.zone"])
        self.assertEqual(200, api(k, "POST", "admin/sicherung", {"regeln": {"uhr.zone": "Mars/Olympus"}})[0])
        self.assertEqual("America/Buenos_Aires", api(k, "GET", "uhr")[1]["zone"])

    def test_von_hand_nur_bei_manuell(self):
        k = kern()
        self.assertEqual(409, api(k, "POST", "uhr", {"zeit": "2027-03-05T07:08"})[0])
        self.assertEqual(409, api(k, "POST", "uhr", {"ms": START})[0])
        api(k, "PUT", "regeln", {"uhr.quelle": "manuell"})
        for falsch in ({}, {"zeit": "2027-02-29T10:00"}, {"zeit": "2025-12-31T23:59"}, {"zeit": "2038-01-01T00:00"}, {"zeit": "2027-01-01 10:00"}):
            self.assertEqual(400, api(k, "POST", "uhr", falsch)[0], falsch)
        st, a = api(k, "POST", "uhr", {"zeit": "2027-03-05T07:08"})
        self.assertEqual((200, "2027-03-05T07:08"), (st, a["zeit"]))
        self.assertEqual("2027-03-05T07:08", api(k, "GET", "uhr")[1]["zeit"])
        api(k, "PUT", "regeln", {"uhr.quelle": "internet"})
        self.assertEqual("2026-12-24T12:00", api(k, "GET", "uhr")[1]["zeit"])   # sofort wieder die Zeit aus dem Netz

    def test_handy_nur_ohne_zeit(self):
        k = kern(5000)
        self.assertEqual((False, None), tuple(api(k, "GET", "uhr")[1][f] for f in ("gueltig", "zeit")))
        st, a = api(k, "POST", "uhr", {"ms": START})
        self.assertEqual((200, "2026-12-24T12:00"), (st, a["zeit"]))


class App(unittest.TestCase):
    def test_zone_und_handyzeit_beim_oeffnen(self):
        q = (WEB / "app.js").read_text(encoding="utf-8")
        f = re.search(r"async function uhrMelden.*?\n}\n", q, re.S)
        self.assertIsNotNone(f)
        f = f[0]
        self.assertIn('u.quelle !== "internet"', f)
        self.assertEqual(f.count("api("), f.count("still: true"), "von selbst nie nach dem Kennwort fragen")
        self.assertNotIn("/geraet/uhr", q)

    def test_region_hat_die_uhrzeit(self):
        q = (WEB / "seiten/einst.js").read_text(encoding="utf-8")
        for teil in ('"uhr.quelle"', 'tr("Internet")', 'tr("Manuell")', "data-uhr-stellen", 'kopfInfo(tr("Uhrzeit")'):
            self.assertIn(teil, q)


if __name__ == "__main__":
    unittest.main()
