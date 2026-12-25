"""Matter: Kopplungscodes gegen bekannte Vektoren, Vertragsabschnitt, Regel aktiv/wartet, REST
und die Fern-Ein-Sperre für Befehle aus Matter (Quelle matter, durch dieselbe Prüfung wie web).

Herkunft der Testvektoren (siehe auch werkzeuge/simulator/LIESMICH.md):
  sicher         arduino-esp32 3.3.12, libraries/Matter/README.md und examples/*/README.md
                 (lokal unter ~/Library/Arduino15): PIN 20202021, Discriminator 0xF00,
                 „Manual pairing code: 34970112332“, QR „MT:6FCJ142C00KA0648G00“
  zweite Hand    Test eines anderen Matter-Geräts, verweist auf das Matter-SDK
  ungeprüft      SDK-Unit-Test-Nutzlast und der lange Code der all-clusters-app, nicht nachgeprüft
"""
from __future__ import annotations

import copy
import importlib.util
import json
import unittest

import hilfe
import matter as m
from kern import ApiFehler, N


class Kodierung(unittest.TestCase):
    def test_verhoeff(self):
        self.assertEqual(m.verhoeff_pruefziffer("236"), "3")          # Lehrbuchbeispiel (Verhoeff 1969)
        self.assertEqual(m.verhoeff_pruefziffer("3497011233"), "2")   # Prüfziffer des SDK-Codes
        self.assertTrue(m.verhoeff_gueltig("2363"))
        self.assertTrue(m.verhoeff_gueltig("34970112332"))
        self.assertFalse(m.verhoeff_gueltig("34970112333"))
        self.assertFalse(m.verhoeff_gueltig("34907112332"))           # Nachbarn vertauscht

    def test_manueller_code_sdk_vektor(self):
        # sicher: Arduino-Matter-README, PIN 20202021, Discriminator 0xF00
        self.assertEqual(m.manueller_code(3840, 20202021), "34970112332")
        # nur die oberen 4 Bit des Discriminators gehen in den manuellen Code
        self.assertEqual(m.manueller_code(3840 + 0xFF, 20202021), "34970112332")
        self.assertEqual(m.manueller_code_lesbar("34970112332"), "3497-011-2332")

    def test_langer_code(self):
        lang = m.manueller_code(3840, 20202021, 0xFFF1, 0x8000)
        self.assertEqual(len(lang), 21)
        self.assertEqual(lang[0], "7")                                  # VID/PID-Bit gesetzt
        self.assertEqual(lang[10:20], "6552132768")
        self.assertTrue(m.verhoeff_gueltig(lang))
        # ungeprüft (all-clusters-app, PID 0x8001), nicht aus sicherer Quelle:
        self.assertEqual(m.manueller_code(3840, 20202021, 0xFFF1, 0x8001), "749701123365521327694")

    def test_qr_sicherer_vektor(self):
        # sicher: Arduino-Matter-Beispiele. VID/PID stehen dort nicht im Text; 0xFFF1/0x8005 und BLE
        # ergeben sich beim Dekodieren, PIN und Discriminator stimmen mit dem README überein.
        self.assertEqual(m.qr_nutzlast(0xFFF1, 0x8005, 3840, 20202021, 0x02), "MT:6FCJ142C00KA0648G00")
        d = m.qr_lesen("MT:6FCJ142C00KA0648G00")
        self.assertEqual((d["passcode"], d["diskriminator"], d["version"], d["ablauf"], d["auffuellung"]),
                         (20202021, 3840, 0, 0, 0))

    def test_qr_vektor_der_aufgabe(self):
        # zweite Hand: VID 0xFFF1, PID 0x8000, Discriminator 3840, PIN 20202021, BLE
        self.assertEqual(m.qr_nutzlast(0xFFF1, 0x8000, 3840, 20202021, 0x02), "MT:Y.K9042C00KA0648G00")
        # zweite Hand: all-clusters-app (PID 0x8001), Entdeckung im Netzwerk
        self.assertEqual(m.qr_nutzlast(0xFFF1, 0x8001, 3840, 20202021, 0x04), "MT:-24J0AFN00KA0648G00")

    def test_qr_aus_dem_gedaechtnis(self):
        # ungeprüft: Standard-Nutzlast der SDK-Unit-Tests (VID 12, PID 1, SoftAP, 128, 2048)
        self.assertEqual(m.qr_nutzlast(12, 1, 128, 2048, 0x01), "MT:M5L90MP500K64J00000")

    def test_rundlauf(self):
        import random
        r = random.Random(58)
        for _ in range(500):
            p = r.randint(1, m.PASSCODE_MAX)
            if not m.passcode_gueltig(p):
                continue
            werte = {"vendor_id": r.randint(0, 0xFFFF), "product_id": r.randint(0, 0xFFFF),
                     "diskriminator": r.randint(0, 0xFFF), "passcode": p, "entdeckung": r.randint(0, 255),
                     "ablauf": r.randint(0, 2)}
            text = m.qr_nutzlast(**werte)
            self.assertEqual(len(text), 22)
            d = m.qr_lesen(text)
            for k, x in werte.items():
                self.assertEqual(d[k], x, (k, text))
            code = m.manueller_code(werte["diskriminator"], p)
            self.assertEqual(len(code), 11)
            self.assertTrue(m.verhoeff_gueltig(code))
            # Passcode lässt sich aus dem manuellen Code zurückgewinnen
            self.assertEqual(int(code[1:6]) & 0x3FFF | int(code[6:10]) << 14, p)

    def test_passcode_und_diskriminator(self):
        for falsch in (0, 11111111, 99999999, 12345678, 87654321, 99999999 + 1, -1, True, "20202021"):
            self.assertFalse(m.passcode_gueltig(falsch), falsch)
            with self.assertRaises(ValueError):
                m.manueller_code(100, falsch)
        self.assertTrue(m.passcode_gueltig(20202021))
        self.assertFalse(m.diskriminator_gueltig(4096))
        with self.assertRaises(ValueError):
            m.qr_nutzlast(0xFFF1, 0x8000, 4096, 20202021)

    def test_demo_werte(self):
        # feste Demo-Werte, gültig und bewusst nicht die SDK-Testwerte
        self.assertTrue(m.passcode_gueltig(m.DEMO_PASSCODE))
        self.assertTrue(m.diskriminator_gueltig(m.DEMO_DISKRIMINATOR))
        self.assertNotEqual(m.DEMO_PASSCODE, 20202021)
        self.assertNotEqual(m.DEMO_DISKRIMINATOR, 3840)
        self.assertEqual(m.manueller_code(m.DEMO_DISKRIMINATOR, m.DEMO_PASSCODE), "24698625604")
        self.assertEqual(m.qr_nutzlast(0xFFF1, 0x8000, m.DEMO_DISKRIMINATOR, m.DEMO_PASSCODE), "MT:Y.K9042C00LJPI3QX00")

    def test_base38_fehler(self):
        for falsch in ("MT:Y.K9042C00KA0648G0", "MT:y.K9042C00KA0648G00", "Y.K9042C00KA0648G00", "MT:..............."
                       "......"):
            with self.assertRaises(ValueError):
                m.qr_lesen(falsch)


class Vertrag(unittest.TestCase):
    def test_abschnitt_in_beiden_vertraegen(self):
        for v in (hilfe.echt(), hilfe.demo()):
            d = v.daten["matter"]
            g = d["geraet"]
            self.assertEqual((g["vendor_id"], g["product_id"], g["test_ids"]), (0xFFF1, 0x8000, True))
            self.assertEqual(g["entdeckung_bits"], 0x02)
            ids = [e["id"] for e in d["endpunkte"]]
            self.assertEqual(len(ids), len(set(ids)))
            self.assertNotIn(0, ids)
            self.assertEqual(set(d["typen"]), {"temperatursensor", "ein_aus", "kontaktsensor", "wassermelder", "energiesensor"})
            ep = {e["name"]: e for e in d["endpunkte"]}
            self.assertEqual(ep["Kaffeekessel"]["wert"], "kessel.kaffee.ist")
            self.assertEqual(ep["Dampfkessel"]["wert"], "kessel.dampf.ist")
            self.assertEqual((ep["Bereit"]["typ"], ep["Bereit"]["wert"], ep["Bereit"]["gleich"]),
                             ("kontaktsensor", "bereitschaft.phase", "bereit"))
            ma = ep["Rocket"]
            self.assertEqual((ma["typ"], ma["stufe"], ma["wert"], ma["gleich"]), ("ein_aus", "1b", "maschine.standby", False))
            self.assertEqual((ma["ein"]["absicht"], ma["aus"]["absicht"]), ("ein", "standby"))
            self.assertTrue(ep["ECO"]["geplant"])
            en = ep["Energie"]
            self.assertEqual((en["id"], en["typ"], en["wert"]), (9, "energiesensor", "netz.leistung_w"))
            self.assertNotIn("gleich", en)
            self.assertEqual((d["typen"]["energiesensor"]["geraetetyp_hex"], d["typen"]["energiesensor"]["cluster_hex"],
                              d["typen"]["energiesensor"]["attribut"]), ("0x0510", "0x0090", "ActivePower"))
            for e in d["endpunkte"]:
                self.assertIn(e["stufe"], v.stufen)
                self.assertIn(e["wert"], v.wert)

    @unittest.skipUnless(importlib.util.find_spec("yaml"), "Generator braucht PyYAML")
    def test_generator_prueft(self):
        import sys
        sys.path.insert(0, str(hilfe.SIM.parent))
        import protokoll_gen as g
        v = g.lade(g.QUELLE)
        self.assertEqual(g.pruefe(v), [])

        def fehler(aendern):
            w = copy.deepcopy(v)
            aendern(w["matter"])
            return " | ".join(g.pruefe(w))

        self.assertIn("doppelt", fehler(lambda x: x["endpunkte"][1].update(id=1)))
        self.assertIn("Root-Node", fehler(lambda x: x["endpunkte"][0].update(id=0)))
        self.assertIn("unbekannter Wert", fehler(lambda x: x["endpunkte"][0].update(wert="kessel.tee.ist")))
        self.assertIn("unbekannter typ", fehler(lambda x: x["endpunkte"][0].update(typ="lampe")))
        self.assertIn("nicht in stufen", fehler(lambda x: x["endpunkte"][0].update(stufe="9")))
        self.assertIn("unbekannte Absicht", fehler(lambda x: x["endpunkte"][3]["ein"].update(absicht="kochen")))
        self.assertIn("erlaubt die Quelle matter nicht", fehler(lambda x: x["endpunkte"][4].update(geplant=False)))
        self.assertIn("steht nicht in den werten", fehler(lambda x: x["endpunkte"][2].update(gleich="fertig")))
        self.assertIn("unbekannte Felder", fehler(lambda x: x["endpunkte"][2].update(stuffe="1a")))
        self.assertIn("Test-ID", fehler(lambda x: x["geraet"].pop("test_ids")))
        self.assertIn("°C", fehler(lambda x: x["endpunkte"][0].update(wert="eco.an")))
        # Energiesensor: Leistung in W, kein „gleich“
        self.assertEqual(v["matter"]["endpunkte"][7]["typ"], "energiesensor")
        self.assertIn("braucht einen Wert in W", fehler(lambda x: x["endpunkte"][7].update(wert="kessel.kaffee.ist")))
        self.assertIn("gleich gibt es nur", fehler(lambda x: x["endpunkte"][7].update(gleich=True)))


def werte_aus(v, **aenderung) -> dict:
    """Werte wie im Zustand: Status aus dem Vertrag, wert None, einzelne überschrieben."""
    w = {x["id"]: {"wert": None, "status": x["status"]} for x in v.werte}
    for wid, e in aenderung.items():
        w[wid.replace("__", ".")] = e
    return w


class Regel(unittest.TestCase):
    """Regel aktiv/wartet aus dem Kopf von protokoll.yaml."""

    def lage(self, v, stufe, werte):
        mt = m.Matter(v)
        return {e["name"]: (e["zustand"], e["grund"]) for e in mt.endpunkte(stufe, werte, lambda art: (True, None))}

    def test_echt_stufe_1a(self):
        v = hilfe.echt()
        l = self.lage(v, "1a", werte_aus(v))
        self.assertEqual(l["Kaffeekessel"], ("aktiv", None))
        self.assertEqual(l["Dampfkessel"], ("aktiv", None))
        self.assertEqual(l["Bereit"], ("aktiv", None))
        # Keine Stufen-Sperre mehr: Wege für ein und standby sind bekannt, also auch in 1a aktiv
        self.assertEqual(l["Rocket"], ("aktiv", None))
        self.assertTrue(l["ECO"][1].startswith("geplant"))
        self.assertTrue(l["Kaffeekessel heizt"][1].startswith("geplant"))
        # Energie: Leistung ist am Original (Shelly) nur geplant → wartet; mit der Ersatzplatine bindet N den Wert an
        self.assertEqual(l["Energie"][0], "wartet")
        self.assertTrue(l["Energie"][1].startswith("Leistung"), l["Energie"][1])

    def test_echt_stufe_1b_wert_unbekannt(self):
        v = hilfe.echt()
        w = werte_aus(v, maschine__standby={"wert": None, "status": "offen"})
        self.assertEqual(self.lage(v, "1b", w)["Rocket"], ("wartet", "Standby: noch unbekannt"))

    def test_echt_stufe_1b_aktiv(self):
        # Standby = Seite 1, Wege für ein (Taste 11) und standby (Taste 10)
        v = hilfe.echt()
        self.assertEqual(self.lage(v, "1b", werte_aus(v))["Rocket"], ("aktiv", None))

    def test_absicht_grundsaetzlich_noetig(self):
        # Standby wäre zur Laufzeit belegt, aber der Weg für „ein“ fehlt (hier entfernt)
        v = copy.deepcopy(hilfe.echt())                # Cache nicht verändern
        for a in v.absichten.values() if isinstance(v.absichten, dict) else v.absichten:
            if a["art"] == "ein":
                a["weg_vollstaendig"] = False
        w = werte_aus(v, maschine__standby={"wert": True, "status": "wahrscheinlich"})
        zustand, grund = self.lage(v, "1b", w)["Rocket"]
        self.assertEqual(zustand, "wartet")
        self.assertTrue(grund.startswith("Einschalten: Weg noch unbekannt"), grund)

    def test_demo_stufe_1b_aktiv(self):
        v = hilfe.demo()
        self.assertEqual(self.lage(v, "1b", werte_aus(v))["Rocket"], ("aktiv", None))

    def test_null_wert_bleibt_aktiv(self):
        # Maschine aus: Werte null, Status unverändert → Endpunkt bleibt aktiv und meldet unbekannt
        v = hilfe.demo()
        mt = m.Matter(v)
        eps = {e["name"]: e for e in mt.endpunkte("3", werte_aus(v), lambda art: (True, None))}
        self.assertEqual(eps["Kaffeekessel"]["zustand"], "aktiv")
        self.assertIsNone(eps["Kaffeekessel"]["matter_wert"])

    def test_matter_werte(self):
        v = hilfe.demo()
        w = werte_aus(v, kessel__kaffee__ist={"wert": 93.24, "status": "wahrscheinlich"},
                      bereitschaft__phase={"wert": "bereit", "status": "wahrscheinlich"},
                      maschine__standby={"wert": False, "status": "wahrscheinlich"})
        eps = {e["name"]: e for e in m.Matter(v).endpunkte("3", w, lambda art: (True, None))}
        self.assertEqual(eps["Kaffeekessel"]["matter_wert"], 9324)       # 0,01 °C
        self.assertIs(eps["Bereit"]["matter_wert"], True)                 # geschlossen = bereit
        self.assertIs(eps["Rocket"]["matter_wert"], True)               # an = nicht im Standby
        self.assertIsNone(eps["Energie"]["matter_wert"])                  # kein Wert, Status geplant
        self.assertNotIn("gleich", eps["Energie"])
        w["netz.leistung_w"] = {"wert": 1380.5, "status": "belegt"}
        eps = {e["name"]: e for e in m.Matter(v).endpunkte("3", w, lambda art: (True, None))}
        self.assertEqual(eps["Energie"]["matter_wert"], 1380500)          # ActivePower in mW
        self.assertEqual(eps["Energie"]["zustand"], "aktiv")
        self.assertEqual(eps["Energie"]["einheit"], "W")
        w["bereitschaft.phase"] = {"wert": "gruppe", "status": "wahrscheinlich"}
        w["maschine.standby"] = {"wert": True, "status": "wahrscheinlich"}
        eps = {e["name"]: e for e in m.Matter(v).endpunkte("3", w, lambda art: (True, None))}
        self.assertIs(eps["Bereit"]["matter_wert"], False)
        self.assertIs(eps["Rocket"]["matter_wert"], False)
        # hypothese/offen: kein Wert, auch wenn N einen Rohwert hätte
        w["kessel.kaffee.ist"] = {"wert": 93.2, "status": "hypothese"}
        eps = {e["name"]: e for e in m.Matter(v).endpunkte("3", w, lambda art: (True, None))}
        self.assertIsNone(eps["Kaffeekessel"]["wert"])
        self.assertEqual(eps["Kaffeekessel"]["zustand"], "wartet")

    def test_controller(self):
        mt = m.Matter(hilfe.demo())
        self.assertEqual(mt.kurz(), {"gekoppelt": False, "controller": 0})
        a = mt.koppeln_simulieren(1)
        b = mt.koppeln_simulieren(2)
        self.assertEqual((a["fabric_index"], a["label"], b["fabric_index"], b["label"]), (1, "Apple Home", 2, "Google Home"))
        self.assertEqual(mt.kurz(), {"gekoppelt": True, "controller": 2})
        for i in range(3):
            mt.koppeln_simulieren(3 + i)
        with self.assertRaises(ValueError):
            mt.koppeln_simulieren(9)
        self.assertEqual(mt.zuruecksetzen(), 5)
        self.assertEqual(mt.kurz(), {"gekoppelt": False, "controller": 0})
        self.assertEqual(mt.koppeln_simulieren(10)["fabric_index"], 6)    # Fabric-Index zählt weiter

    def test_name_der_steuerung(self):
        """Apple Home setzt kein Label: Dann benennt die Herstellernummer (CSA DCL) die Steuerung, sonst die Nummer."""
        faelle = [("", 4937, "Apple Home"), ("", 4996, "iCloud-Schlüsselbund"), ("", 24582, "Google Home"),
                  ("", 4631, "Amazon Alexa"), ("", 4362, "Samsung SmartThings"), ("", 4939, "Home Assistant"),
                  ("Küche", 4937, "Küche"), ("", 0xFFF1, "Controller 8"), ("", None, "Controller 9")]
        for i, (label, vendor, name) in enumerate(faelle, 1):
            self.assertEqual(m.controller_name({"fabric_index": i, "label": label, "vendor_id": vendor}), name)
        mt = m.Matter(hilfe.demo())
        mt.koppeln_simulieren(1)
        info = mt.info("3", {}, lambda art: (False, None))
        self.assertEqual((info["controller"][0]["name"], info["controller"][0]["label"]), ("Apple Home", "Apple Home"))


def kern(stufe="3", demo=True) -> N:
    n = N(hilfe.demo() if demo else hilfe.echt(), hilfe.demo(), stufe, None, 1.0, None, None, 58)
    n.vorlauf(0)
    n.tick(0.25)
    return n


def ticken_bis(n: N, bedingung, schritte=200) -> bool:
    for _ in range(schritte):
        if bedingung():
            return True
        n.tick(0.25)
    return bedingung()


class Kern(unittest.TestCase):
    def test_kopplung_starten_auch_im_sicheren_modus(self):
        n = kern()
        st, r = n.api("POST", "/api/v1/matter", {}, {"aktion": "kopplung_starten"}, "web")
        self.assertEqual((st, r["ok"], r["offen_s"]), (200, True, 900))
        n.bootschutz.aktiv = True
        st, r = n.api("POST", "/api/v1/matter", {}, {"aktion": "kopplung_starten"}, "web")
        self.assertEqual(st, 200)                                          # steuert die Maschine nicht
        st, r = n.api("POST", "/api/v1/matter", {}, {"aktion": "zuruecksetzen"}, "web")
        self.assertEqual(st, 423)                                          # Zurücksetzen bleibt gesperrt

    def test_zustand_block_und_rest(self):
        n = kern()
        self.assertEqual(n.zustand_web["matter"], {"gekoppelt": False, "controller": 0})
        self.assertEqual(n.zustand_lokal["matter"], {"gekoppelt": False, "controller": 0})   # Display-Leitung
        st, d = n.api("GET", "/api/v1/matter", {}, None, "web")
        self.assertEqual(st, 200)
        self.assertEqual((d["gekoppelt"], d["kopplungsbereit"], d["controller"]), (False, True, []))
        self.assertEqual(d["kopplung"]["manuell"], "24698625604")
        self.assertEqual(d["kopplung"]["manuell_lesbar"], "2469-862-5604")
        self.assertEqual(d["kopplung"]["qr"], "MT:Y.K9042C00LJPI3QX00")
        self.assertTrue(d["kopplung"]["demo"])
        # 7 (Wartung) und 10 (Gefahr) sind entfallen und werden nicht neu vergeben, 8 und 9 gibt es nur auf der Ersatzplatine
        self.assertEqual([e["id"] for e in d["endpunkte"]], [1, 2, 3, 4, 5, 6, 8, 9])
        json.dumps(d)                                                      # serialisierbar
        # „Mühle“ (12) kommt und geht mit der Steckdose, die anderen Nummern bleiben
        n.muehle.post({"aktion": "einrichten", "typ": "shelly", "adresse": "192.0.2.62"})
        n.muehle.post({"aktion": "schalten", "an": True})
        ep = n.api("GET", "/api/v1/matter", {}, None, "web")[1]["endpunkte"]
        self.assertEqual([e["id"] for e in ep], [1, 2, 3, 4, 5, 6, 8, 9, 12])
        self.assertEqual((ep[-1]["name"], ep[-1]["matter_wert"], ep[-1]["zustand"]), ("Mühle", True, "aktiv"))
        self.assertEqual(n.matter_befehl(12, False)[0], 202)
        self.assertFalse(n.muehle.stand()["an"])
        # Sicherer Modus: Matter schaltet auch die Mühle nicht, gezeigt wird weiter der wirkliche Stand
        n.bootschutz.aktiv = True
        with self.assertRaises(ApiFehler) as f:
            n.matter_befehl(12, True)
        self.assertEqual((f.exception.status, f.exception.code), (423, "sicherer_modus"))
        self.assertFalse(n.muehle.stand()["an"])
        self.assertIs(n.matter_info()["endpunkte"][-1]["matter_wert"], False)
        n.bootschutz.aktiv = False
        self.assertEqual(n.matter_befehl(12, True)[0], 202)
        self.assertTrue(n.muehle.stand()["an"])
        n.muehle.post({"aktion": "einrichten", "typ": "shelly", "adresse": "192.0.2.99"})
        e = n.matter_info()["endpunkte"][-1]
        self.assertEqual((e["matter_wert"], e["zustand"], e["grund"]), (None, "wartet", "antwortet nicht"))
        n.muehle.post({"aktion": "entfernen"})
        self.assertEqual([e["id"] for e in n.matter_info()["endpunkte"]], [1, 2, 3, 4, 5, 6, 8, 9])
        # Eine Matter-Steckdose hängt schon selbst in Apple Home: kein zweites Gerät
        self.assertEqual(n.matter.muehle({**n.muehle.stand(), "eingerichtet": True, "typ": "matter"}), [])
        self.assertEqual(len(n.matter.muehle({**n.muehle.stand(), "eingerichtet": True, "typ": "meross"})), 1)
        st, r = n.api("POST", "/api/v1/matter", {}, {"aktion": "koppeln_simulieren"}, "web")
        self.assertEqual(st, 200)
        self.assertEqual(n.zustand_web["matter"], {"gekoppelt": True, "controller": 1})
        st, r = n.api("POST", "/api/v1/matter", {}, {"aktion": "zuruecksetzen"}, "web")
        self.assertEqual((st, r["entfernt"]), (200, 1))
        self.assertEqual(n.zustand_web["matter"]["gekoppelt"], False)
        self.assertTrue(any(j["art"] == "matter" for j in n.journal_liste))
        st, r = n.api("POST", "/api/v1/matter", {}, {"aktion": "gibtsnicht"}, "web")
        self.assertEqual(st, 400)

    def test_ohne_matter_im_vertrag(self):
        v = copy.deepcopy(hilfe.demo().daten)
        del v["matter"]
        import vertrag as vertrag_mod
        n = N(vertrag_mod.Vertrag(v), hilfe.demo(), "3", None, 1.0, None, None, 58)
        n.vorlauf(0)
        n.tick(0.25)
        self.assertNotIn("matter", n.zustand_web)
        self.assertEqual(n.api("GET", "/api/v1/matter", {}, None, "web")[0], 404)

    def test_ein_ueber_matter(self):
        # Fern-Ein „frei“: Ein vom Controller geht ohne Freigabe am Gerät
        n = kern("3")
        n.api("POST", "/api/v1/matter", {}, {"aktion": "koppeln_simulieren"}, "web")
        n.api("POST", "/api/v1/sim", {}, {"aktion": "szenario", "name": "standby"}, "web")
        self.assertTrue(ticken_bis(n, lambda: n.werte["maschine.zustand"]["wert"] == "standby"))
        self.assertEqual(n.regeln["fern_ein.modus"], "frei")
        st, r = n.api("POST", "/api/v1/matter", {}, {"aktion": "befehl_simulieren", "endpunkt": 4, "an": True}, "web")
        self.assertEqual((st, r["zustand"]), (202, "ausstehend"))
        self.assertEqual([x["quelle"] for x in n.abs.laufend(n.ms) if x["art"] == "ein"], ["matter"])
        # Bestätigt wird nur durch Beobachtung: die Maschine verlässt Standby
        self.assertTrue(ticken_bis(n, lambda: n.werte["maschine.zustand"]["wert"] != "standby"))

    def test_ein_ueber_matter_gesperrt(self):
        n = kern("3")
        n.api("POST", "/api/v1/matter", {}, {"aktion": "koppeln_simulieren"}, "web")
        n.api("POST", "/api/v1/sim", {}, {"aktion": "szenario", "name": "standby"}, "web")
        self.assertTrue(ticken_bis(n, lambda: n.werte["maschine.zustand"]["wert"] == "standby"))
        # Sperre hält auch Matter auf
        n.sperre = True
        n.tick(0.25)
        st, r = n.api("POST", "/api/v1/matter", {}, {"aktion": "befehl_simulieren", "endpunkt": 4, "an": True}, "web")
        self.assertEqual((st, r["fehler"], r["code"]), (409, "gesperrt", "nicht_verfuegbar"))
        self.assertEqual([x for x in n.abs.laufend(n.ms) if x["art"] == "ein"], [])
        n.sperre = False
        # Modus A (Option) ohne Freigabe „scharf“ am Gerät: gesperrt
        n.regeln["fern_ein.modus"] = "A"
        n.tick(0.25)
        st, r = n.api("POST", "/api/v1/matter", {}, {"aktion": "befehl_simulieren", "endpunkt": 4, "an": True}, "web")
        self.assertEqual((st, r["fehler"]), (409, "Fern-Ein nicht freigegeben (am Gerät freigeben)"))
        # Der Ein/Aus-Zustand in Matter bleibt „aus“, nichts wurde optimistisch umgestellt
        ep = {e["id"]: e for e in n.matter_info()["endpunkte"]}
        self.assertIs(ep[4]["matter_wert"], False)
        self.assertFalse(ep[4]["befehle"]["ein"]["verfuegbar"])
        self.assertEqual(ep[4]["befehle"]["ein"]["grund"], "Fern-Ein nicht freigegeben (am Gerät freigeben)")
        # Ein vom Display (lokal) ginge – der Unterschied liegt nur in der Quelle
        self.assertEqual(n.api("POST", "/api/v1/absicht", {}, {"art": "ein"}, "lokal")[0], 202)

    def test_web_kann_quelle_nicht_setzen(self):
        n = kern("3")
        n.api("POST", "/api/v1/sim", {}, {"aktion": "szenario", "name": "standby"}, "web")
        self.assertTrue(ticken_bis(n, lambda: n.werte["maschine.zustand"]["wert"] == "standby"))
        # Unter Modus A ist der Unterschied zwischen web und lokal sichtbar
        n.regeln["fern_ein.modus"] = "A"
        st, r = n.api("POST", "/api/v1/absicht", {}, {"art": "ein", "quelle": "lokal"}, "web")
        self.assertEqual((st, r["fehler"]), (409, "Fern-Ein nicht freigegeben (am Gerät freigeben)"))

    def test_standby_ueber_matter_wird_bestaetigt(self):
        n = kern("3")
        n.api("POST", "/api/v1/matter", {}, {"aktion": "koppeln_simulieren"}, "web")
        n.api("POST", "/api/v1/sim", {}, {"aktion": "szenario", "name": "bereit"}, "web")
        self.assertTrue(ticken_bis(n, lambda: n.werte["maschine.zustand"]["wert"] in ("bereit", "aufheizen")))
        st, r = n.api("POST", "/api/v1/matter", {}, {"aktion": "befehl_simulieren", "endpunkt": 4, "an": False}, "web")
        self.assertEqual(st, 202, r)
        e = n.abs.finden(r["id"])
        self.assertEqual((e["art"], e["quelle"], e["zustand"]), ("standby", "matter", "ausstehend"))
        self.assertTrue(ticken_bis(n, lambda: n.abs.finden(r["id"])["zustand"] != "ausstehend"))
        self.assertEqual(n.abs.finden(r["id"])["zustand"], "erledigt")
        ep = {e["id"]: e for e in n.matter_info()["endpunkte"]}
        self.assertIs(ep[4]["matter_wert"], False)
        self.assertTrue(any("von matter" in j["text"] for j in n.journal_liste))

    def test_befehl_fehlerfaelle(self):
        n = kern("3")
        befehl = lambda **k: n.api("POST", "/api/v1/matter", {}, dict(aktion="befehl_simulieren", **k), "web")
        self.assertEqual(befehl(endpunkt=4, an=True)[0], 409)               # kein Controller gekoppelt
        n.api("POST", "/api/v1/matter", {}, {"aktion": "koppeln_simulieren"}, "web")
        self.assertEqual(befehl(endpunkt=1, an=True)[0], 400)               # Temperatursensor
        self.assertEqual(befehl(endpunkt=99, an=True)[0], 404)
        self.assertEqual(befehl(endpunkt=4, an="ja")[0], 400)
        st, r = befehl(endpunkt=5, an=True)                                  # ECO ist geplant
        self.assertEqual(st, 409)
        self.assertTrue(r["fehler"].startswith("Endpunkt ECO wartet: geplant"), r)
        n1 = kern("1a", demo=False)
        n1.api("POST", "/api/v1/matter", {}, {"aktion": "koppeln_simulieren"}, "web")
        st, r = n1.api("POST", "/api/v1/matter", {}, {"aktion": "befehl_simulieren", "endpunkt": 4, "an": False}, "web")
        # Stufe 1a sperrt nichts mehr: Standby über Matter wird angenommen (Weg bekannt)
        self.assertEqual(st, 202, r)
        self.assertEqual(n1.abs.finden(r["id"])["art"], "standby")


if __name__ == "__main__":
    unittest.main()
