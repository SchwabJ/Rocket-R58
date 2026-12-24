"""Daten über Neustarts (daten_speicher.py, wie n_speicher.c): sichern, laden, Lücke, kaputte Datei, Versionen.
Den Vergleich mit dem C-Kern (Flash im Prüfstand) macht firmware/n/test/vergleich.py."""
import json
import tempfile
import unittest
from pathlib import Path

import hilfe
import daten_speicher  # noqa: E402 (Pfad aus hilfe)
from kern import N
from replay import Replay

SYNTH = str(hilfe.DATEN / "usb_2026-12-10_060000_synth.log")


def kern(daten, replay=None, start_ms=None):
    return N(hilfe.echt(), hilfe.demo(), "1a", None, 1.0, replay or Replay(SYNTH), start_ms, 58, daten)


def takt(n, ms):
    n.ms = ms
    n._geplante(ms)
    n._verarbeiten(ms)
    n._plaene_ausfuehren(ms)
    n._automatik(ms)


def bis_drei_bezuege(n):
    ms = n.ms - n.ms % 1000 + 1000
    while len(n.logik.bezuege) < 3:
        takt(n, ms)
        ms += 1000
    for _ in range(30):              # Erholung des letzten Bezugs
        takt(n, ms)
        ms += 1000
    return ms


def lesen(n, pfad, **q):
    return n.api("GET", "/api/v1/" + pfad, {k: str(v) for k, v in q.items()}, None, "web")[1]


class DatenSpeicher(unittest.TestCase):
    def test_ohne_pfad_keine_datei(self):
        with tempfile.TemporaryDirectory() as d:
            n = kern(None)
            bis_drei_bezuege(n)
            n.api("POST", "/api/v1/admin/neustart", {}, None, "web")
            self.assertEqual(list(Path(d).iterdir()), [])
            self.assertFalse(n.daten.geladen)

    def test_neustart_behaelt_bezuege_tage_verlauf_mit_luecke(self):
        with tempfile.TemporaryDirectory() as d:
            pfad = Path(d) / "daten.json"
            n = kern(pfad)
            ms = bis_drei_bezuege(n)
            vorher = {p: lesen(n, p, anzahl=5) for p in ("bezuege", "aufheizungen", "tage")}
            n.api("POST", "/api/v1/admin/neustart", {}, None, "web")
            d0 = json.loads(pfad.read_text())
            self.assertEqual(d0["format"], daten_speicher.FORMAT)
            self.assertEqual(d0["pruefsumme"], daten_speicher.pruefsumme(d0["inhalt"]))
            # 5 min später neu, ohne Rahmen der Maschine
            neu = ms + 300000
            rp = Replay(SYNTH)
            rp.ereignisse = []
            m = kern(pfad, rp, neu)
            for p in ("bezuege", "aufheizungen", "tage"):
                self.assertEqual(lesen(m, p, anzahl=5), vorher[p], p)
            self.assertEqual(m.logik.nr, n.logik.nr)
            self.assertEqual(m.logik.gesamt, n.logik.gesamt)
            self.assertTrue(any("Gespeicherte Daten geladen (Bezüge 3" in e["text"] for e in m.journal_liste))
            takt(m, neu)
            v = lesen(m, "verlauf", bereich="48h", werte="kessel.kaffee.ist")
            r, m0 = v["reihen"]["kessel.kaffee.ist"], v["start_ms"] // 60000
            alt_min = (ms - 1000) // 60000
            self.assertIsNotNone(r[alt_min - 1 - m0], "letzte abgeschlossene Minute vor dem Neustart fehlt")
            self.assertTrue(all(w is None for w in r[alt_min - m0:]), "Neustart-Lücke ist nicht leer")
            # 1 h (Sekunden) beginnt leer
            s = lesen(m, "verlauf", bereich="1h", werte="kessel.kaffee.ist")["reihen"]["kessel.kaffee.ist"]
            self.assertTrue(all(w is None for w in s))

    def test_stromausfall_nur_was_gesichert_war(self):
        with tempfile.TemporaryDirectory() as d:
            pfad = Path(d) / "daten.json"
            n = kern(pfad)
            bis_drei_bezuege(n)
            # Bezüge sind beim Ereignis gesichert, der Verlauf nur alle 10 min
            inhalt = json.loads(pfad.read_text())["inhalt"]
            self.assertEqual(len(inhalt["bezuege"]), 3)
            self.assertLessEqual(inhalt["verlauf"]["bis"], n.verlauf.m_akt)
            self.assertGreaterEqual(inhalt["verlauf"]["bis"] * 60000, n.ms - daten_speicher.VERLAUF_MS - 60000)
            self.assertEqual(inhalt["bezuege"], json.loads(json.dumps(list(n.logik.bezuege))), "Bezüge nicht aktuell")

    def test_tageszaehler_aus_der_bezugsliste(self):
        """Wie nl_tage_nachrechnen in N: überschriebene Tageswerte werden aus der Bezugsliste angehoben, nie addiert."""
        with tempfile.TemporaryDirectory() as d:
            pfad = Path(d) / "daten.json"
            n = kern(pfad)
            ms = bis_drei_bezuege(n)
            n.api("POST", "/api/v1/admin/neustart", {}, None, "web")
            vorher = {t: dict(v) for t, v in n.logik.tage.items()}
            gesamt = n.logik.gesamt
            datei = json.loads(pfad.read_text())
            datei["inhalt"]["tage"] = {"nr": n.logik.nr, "gesamt": 0, "tage": {}}
            datei["pruefsumme"] = daten_speicher.pruefsumme(datei["inhalt"])
            pfad.write_text(json.dumps(datei))
            for runde in range(2):
                rp = Replay(SYNTH)
                rp.ereignisse = []
                m = kern(pfad, rp, ms + 300000 + runde * 60000)
                for tag, t in vorher.items():
                    for feld in ("bezuege", "spuelen", "reinigung", "wasser"):
                        self.assertEqual(m.logik.tage[tag][feld], t[feld], (runde, tag, feld))
                self.assertEqual(m.logik.gesamt, gesamt)
                m.api("POST", "/api/v1/admin/neustart", {}, None, "web")

    def test_kaputt_oder_fremd_beginnt_leer(self):
        faelle = {
            "Müll": b"\x00\xff garbage {",
            "abgeschnitten": None,
            "Prüfsumme": None,
            "Format": None,
        }
        with tempfile.TemporaryDirectory() as d:
            gut = Path(d) / "gut.json"
            n = kern(gut)
            bis_drei_bezuege(n)
            n.api("POST", "/api/v1/admin/neustart", {}, None, "web")
            text = gut.read_text()
            for name in faelle:
                pfad = Path(d) / f"{name}.json"
                if name == "Müll":
                    pfad.write_bytes(faelle[name])
                elif name == "abgeschnitten":
                    pfad.write_text(text[: len(text) // 2])
                elif name == "Prüfsumme":
                    x = json.loads(text)
                    x["inhalt"]["tage"]["gesamt"] += 1
                    pfad.write_text(json.dumps(x))
                else:
                    x = json.loads(text)
                    x["format"] = daten_speicher.FORMAT + 1
                    pfad.write_text(json.dumps(x))
                m = kern(pfad, start_ms=n.ms + 60000)
                self.assertEqual(len(m.logik.bezuege), 0, name)
                self.assertEqual(m.logik.tage, {}, name)
                self.assertTrue(any("Gespeicherte Daten unlesbar" in e["text"] for e in m.journal_liste), name)
                # die Datei ist danach wieder lesbar (leer)
                y = json.loads(pfad.read_text())
                self.assertEqual(y["pruefsumme"], daten_speicher.pruefsumme(y["inhalt"]), name)


if __name__ == "__main__":
    unittest.main()
