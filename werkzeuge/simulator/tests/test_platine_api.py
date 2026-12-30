"""Originalplatine mit eigener Software: /api/v1/platine/… im Simulator gegen docs/plans/2026-12-22-api-platine.json.

Jeder Endpunkt muss in jeder Lage genau die Felder und Typen der Datei liefern. Wo null erlaubt ist, steht in NULL, mehr nicht.
"""
import json
import re
import threading
import unittest
import urllib.error
import urllib.request

import hilfe
import platine_api as pa
from kern import N
from regel import HINWEIS, Z

WURZEL = hilfe.SIM.parent.parent
API = json.loads((WURZEL / "docs/plans/2026-12-22-api-platine.json").read_text(encoding="utf-8"))
START = 1798040000000

# Felder, die null sein dürfen, mit dem Typ, den sie sonst haben (Pfad ohne Listenindex)
_SOFTWARE = {"geraet": int, "laeuft": dict, "laeuft.version": str, "laeuft.crc": str, "datei": dict, "lauf.art": str, "lauf.schritt": str,
             "lauf.prozent": int, "lauf.text": str, "lauf.fehler": str, "lauf.seit_s": int, "letztes": dict, "update.grund": str, "cnp.grund": str}
_CNP = {"chip": str, "sdid": str, "gesperrt": bool, "software": str, "schutz": dict, "text": str, "zeit": int}
_DIAGNOSE = {"laufzeit_s": int, "reset": dict, "reset.grund_text": str, "takt": dict, "takt.abweichung_promille": int, "takt.vorschlag": int,
             "display": dict, "display.seite": int, "fuehler": list, "fuehler.grad": float, "sonde": dict, "hebel": bool, "tank": str, "leck": str,
             "ausgaenge": dict, "speicher": dict}
_LERNEN = {"laeuft": dict, "kessel.grund": str, "kessel.modell": dict, "kessel.alt": list, "kessel.wartet": list}
NULL = {"GET platine/software": _SOFTWARE, "GET platine/cnp": _CNP, "GET platine/diagnose": _DIAGNOSE,
        "GET platine/fehler": {"fehler.zuletzt": int}, "GET platine/einrichtung": {"schritt": str, "schritte.text": str, "schritte.werte": dict, "schritte.geprueft.ventil_netz": str},
        "POST platine/einrichtung": {"schritt": str}, "GET platine/lernen": _LERNEN, "POST platine/lernen": _LERNEN,
        "GET platine/mini": {"version": int, "ergebnis": str}, "POST platine/mini": {"version": int, "ergebnis": str}}
LEERE_LISTE = {"noch_aktiv": 0}     # Listen, die in der Datei leer sind: Muster für ein Element
ERLAUBT = {"modus": "GET platine/software", "lauf_art": "GET platine/software", "lauf_schritt": "GET platine/software"}


def werte_aus(text: str) -> set:
    """„a | b | null“ aus den Hinweisen der Datei."""
    return {None if x.strip() == "null" else x.strip() for x in text.split("|")}


def abweichungen(soll, ist, erlaubt: dict, pfad: str = "") -> list:
    if ist is None:
        return [] if pfad in erlaubt else [f"{pfad}: null nicht erlaubt"]
    if soll is None:
        typ = erlaubt.get(pfad)
        return [] if typ and type(ist) is typ else [f"{pfad}: {type(ist).__name__}, in der Datei null"]
    if isinstance(soll, dict):
        if not isinstance(ist, dict):
            return [f"{pfad}: {type(ist).__name__} statt Objekt"]
        namen = [k for k in soll if not k.startswith("_")]
        kann = [k for k in namen if isinstance(soll[k], dict) and "_nur" in soll[k]]    # gibt es nur zeitweise
        aus = [f"{pfad}: fehlt {k}" for k in namen if k not in ist and k not in kann] + [f"{pfad}: zu viel {k}" for k in ist if k not in namen]
        for k in namen:
            if k in ist:
                aus += abweichungen(soll[k], ist[k], erlaubt, f"{pfad}.{k}".lstrip("."))
        return aus
    if isinstance(soll, list):
        if not isinstance(ist, list):
            return [f"{pfad}: {type(ist).__name__} statt Liste"]
        nach_id = {x["id"]: x for x in soll if isinstance(x, dict) and "id" in x}
        aus = [f"{pfad}: andere Schritte"] if nach_id and [x["id"] for x in ist] != list(nach_id) else []
        muster = soll or [LEERE_LISTE[pfad]]
        for x in ist:
            aus += abweichungen(nach_id.get(x["id"]) if nach_id else muster[0], x, erlaubt, pfad)
        return aus
    gleich = type(ist) is type(soll) or (isinstance(soll, float) and type(ist) is int)
    return [] if gleich else [f"{pfad}: {type(ist).__name__} statt {type(soll).__name__}"]


def kern(*lagen, platine="cn4") -> N:
    k = N(hilfe.demo(), hilfe.demo(), "3", None, 1.0, None, START, 58, None, None, platine)
    k._zustand_bauen()
    for l in lagen:
        lage(k, *(l if isinstance(l, tuple) else (l,)))
    return k


def lage(k, name, wert=None):
    status, o = k.api("POST", "/api/v1/sim", {}, {"aktion": "lage", "name": name, "wert": wert})
    assert status == 200, o


def laufen(k, sekunden):
    for _ in range(int(sekunden * 10)):
        k.tick(0.1)


def hol(k, was):
    status, o = k.api("GET", "/api/v1/platine/" + was, {}, None)
    assert status == 200, o
    return o


class Basis(unittest.TestCase):
    maxDiff = None

    def pruefe(self, weg, o, wo=""):
        self.assertEqual(abweichungen(API[weg]["antwort"], o, NULL.get(weg, {})), [], f"{weg} {wo}")

    def post(self, k, was, koerper, status=200):
        s, o = k.api("POST", "/api/v1/platine/" + was, {}, koerper)
        self.assertEqual(s, status, o)
        if status == 200:
            self.pruefe("POST platine/" + was, o)
        else:
            self.assertEqual({type(o[x]) for x in ("fehler", "code")}, {str})
        return o

    def alles(self, k, wo):
        for weg in API:
            if weg.startswith("GET "):
                self.pruefe(weg, hol(k, weg[12:]), wo)
        s = hol(k, "software")
        h = API["GET platine/software"]["antwort"]
        self.assertIn(s["modus"], werte_aus(h["_modus"]))
        self.assertIn(s["lauf"]["art"], werte_aus(h["_lauf_art"]))
        self.assertIn(s["lauf"]["schritt"], werte_aus(h["_lauf_schritt"]) | {None})
        c, h = hol(k, "cnp"), API["GET platine/cnp"]["antwort"]
        self.assertIn(c["zustand"], werte_aus(h["_zustand"]))
        self.assertIn(c["software"], werte_aus(h["_software"]) | {None})
        for x in hol(k, "einrichtung")["schritte"]:
            self.assertIn(x["stand"], werte_aus(API["GET platine/einrichtung"]["antwort"]["_stand"]), wo)
        f = hol(k, "fehler")
        self.assertEqual({x["zustand"] for x in f["fehler"]} - werte_aus("frei | aktiv | verriegelt"), set())
        self.assertEqual({x["art"] for x in f["verlauf"]} - werte_aus("gekommen | gegangen | quittiert"), set())


class Form(Basis):
    def test_vergleich_schlaegt_an(self):
        """Gegenprobe zum Vergleich selbst: fehlendes, überzähliges, falsches Feld und unerlaubtes null fallen auf."""
        soll = {"a": 1, "b": {"c": "x"}, "_h": "egal"}
        self.assertEqual(abweichungen(soll, {"a": 2, "b": {"c": "y"}}, {}), [])
        for ist in ({"a": 1}, {"a": 1, "b": {"c": "x"}, "d": 1}, {"a": "1", "b": {"c": "x"}}, {"a": True, "b": {"c": "x"}},
                    {"a": 1, "b": {"c": None}}, {"a": 1, "b": None}):
            self.assertNotEqual(abweichungen(soll, ist, {}), [], ist)

    def test_jede_lage(self):
        for name, (_, _, wert) in pa.LAGEN.items():
            for w in {None: [None], "nr": sorted(kern().platine_api.texte), "schritt": pa.SCHRITT_IDS}[wert]:
                k = kern((name, w))
                self.alles(k, f"{name} {w}")
                laufen(k, 1)
                self.alles(k, f"{name} {w}, 1 s später")

    def test_jeder_endpunkt_ist_da(self):
        k = kern()
        wege = [w for w in API if not w.startswith("_")]
        self.assertEqual(len(wege), 20)
        for w in wege:
            m, p = w.split(" ")
            s, o = k.api(m, "/api/v1/" + p, {}, {} if m == "POST" else None)
            self.assertNotEqual(s, 404, w)
        self.assertEqual(k.api("GET", "/api/v1/platine/gibtsnicht", {}, None)[0], 404)

    def test_ohne_originalplatine(self):
        k = kern(platine=None)
        self.assertEqual(k.api("GET", "/api/v1/platine/software", {}, None)[1]["code"], "keine_platine")

    def test_unbekannte_lage(self):
        k = kern()
        for x in ({"name": "quatsch"}, {"name": "fehler", "wert": 28}, {"name": "fehler", "wert": 3}, {"name": "fehler"}, {"name": "einrichtung", "wert": "x"}):
            self.assertEqual(k.api("POST", "/api/v1/sim", {}, {"aktion": "lage", **x})[0], 400)


class Update(Basis):
    def test_gelingt(self):
        k = kern("standby")
        self.assertEqual(hol(k, "software")["laeuft"]["version"], "1.0")
        self.post(k, "software/aktualisieren", {"quelle": "mitgeliefert"})
        gesehen, prozent = [], -1
        for _ in range(200):
            k.tick(0.1)
            l = hol(k, "software")["lauf"]
            self.assertGreaterEqual(l["prozent"], prozent)
            prozent = l["prozent"]
            if not gesehen or gesehen[-1] != l["schritt"]:
                gesehen.append(l["schritt"])
                self.alles(k, l["schritt"])
            if l["schritt"] in ("schreiben", "pruefen"):
                self.assertEqual(hol(k, "software")["modus"], "lader")
                self.assertFalse(k.zustand_web["regel"]["verbunden"])
        self.assertEqual(gesehen, ["vorbereiten", "einstieg", "loeschen", "schreiben", "pruefen", "starten", "fertig"])
        s = hol(k, "software")
        self.assertEqual((s["modus"], s["laeuft"]["version"], s["letztes"]["ok"], s["mitgeliefert"]["neuer"]), ("programm", "1.1", True, False))
        self.assertEqual(s["laeuft"]["crc"], s["mitgeliefert"]["crc"])
        self.assertEqual(k.zustand_web["regel"]["stm32"]["firmware"], "1.1")   # /regel sagt dasselbe
        self.assertEqual(hol(k, "diagnose")["reset"]["ursache"], 4)

    def test_bricht_ab_und_gelingt_dann(self):
        k = kern("update_bricht_ab")
        self.post(k, "software/aktualisieren", {"quelle": "mitgeliefert"})
        laufen(k, 20)
        s = hol(k, "software")
        self.assertEqual((s["modus"], s["laeuft"]), ("lader", None))
        self.assertEqual((s["lauf"]["schritt"], s["letztes"]["ok"], s["update"]["moeglich"]), ("fehler", False, True))
        self.assertTrue(s["lauf"]["fehler"])
        self.post(k, "software/aktualisieren", {"quelle": "mitgeliefert"})
        laufen(k, 20)
        self.assertEqual(hol(k, "software")["modus"], "programm")

    def test_rettung(self):
        """Stumme Platine: Der ESP wartet, bis jemand aus- und einschaltet. Er hört auch wieder auf."""
        k = kern("leitung_weg")
        self.post(k, "software/aktualisieren", {"quelle": "mitgeliefert"})
        laufen(k, 30)
        s = hol(k, "software")
        self.assertEqual((s["modus"], s["lauf"]["schritt"], s["lauf"]["einschalten"]), ("unbekannt", "einstieg", True))
        lage(k, "einschalten")
        laufen(k, 20)
        s = hol(k, "software")
        self.assertEqual((s["modus"], s["laeuft"]["version"], s["lauf"]["einschalten"]), ("programm", "1.1", False))
        k = kern("leitung_weg")
        self.post(k, "software/aktualisieren", {"quelle": "mitgeliefert"})
        laufen(k, 2)
        self.post(k, "software/abbrechen", {})
        self.assertEqual(hol(k, "software")["modus"], "unbekannt")   # abgebrochen heißt hier: Es ist nichts passiert
        self.post(k, "software/aktualisieren", {"quelle": "mitgeliefert"})
        laufen(k, 181)
        s = hol(k, "software")
        self.assertEqual((s["modus"], s["lauf"]["schritt"], s["lauf"]["einschalten"]), ("unbekannt", "fehler", False))

    def test_im_lader_mit_ganzem_programm(self):
        """Vor dem Löschen abgebrochen: Das Programm ist noch da und startet nach Aus- und Einschalten."""
        s = hol(kern("lader_ganz"), "software")
        self.assertEqual((s["modus"], s["laeuft"]["version"]), ("lader", "1.0"))

    def test_wichtigster_fehler(self):
        """Gleiche Rangfolge wie wichtigster() in n_regel_kern.c: F10, F11, F04, F05, F08, F09, sonst die kleinste Nummer."""
        k = kern(("fehler", 1), ("fehler", 13), ("fehler", 5), ("fehler", 11))
        self.assertEqual(k.zustand_web["werte"]["fehler.nummer"]["wert"], 11)
        k = kern(("fehler", 13), ("fehler", 1))
        self.assertEqual(k.zustand_web["werte"]["fehler.nummer"]["wert"], 1)

    def test_nicht_bei_heissem_fehler(self):
        """F04, F05, F10, F11: Der Regelkern lehnt den Lader ab (H6). GET sagt das vorher, mit denselben Sätzen wie der ESP (n_lader.c)."""
        for nr in (4, 5, 10, 11):
            k = kern(("fehler", nr))
            u = hol(k, "software")["update"]
            self.assertFalse(u["moeglich"], nr)
            self.assertTrue(u["grund"].startswith(f"Fehler F{nr:02d}: "), u["grund"])
            self.assertEqual(self.post(k, "software/aktualisieren", {"quelle": "mitgeliefert"}, 409)["fehler"], u["grund"])
            c = (WURZEL / "firmware/n/components/n_kern/src/n_lader.c").read_text(encoding="utf-8")
            self.assertIn(f'"{u["grund"]}"', c)
        self.assertTrue(hol(kern(("fehler", 1)), "software")["update"]["moeglich"])   # Gegenprobe

    def test_abbrechen(self):
        k = kern("standby")
        self.post(k, "software/abbrechen", {}, 409)
        self.post(k, "software/aktualisieren", {"quelle": "mitgeliefert"})
        laufen(k, 6)
        self.post(k, "software/abbrechen", {})
        s = hol(k, "software")
        self.assertEqual((s["modus"], s["lauf"]["schritt"], s["lauf"]["fehler"], s["letztes"]["ok"]), ("lader", "fehler", "Abgebrochen", False))
        laufen(k, 20)
        self.assertEqual(hol(k, "software")["modus"], "lader")
        self.post(k, "software/aktualisieren", {"quelle": "mitgeliefert"})
        laufen(k, 20)
        self.assertEqual(hol(k, "software")["laeuft"]["version"], "1.1")
        k = kern("cnp_laeuft")
        self.post(k, "software/abbrechen", {}, 409)

    def test_gruende(self):
        for l, text in (("original", "CNP"), ("bereit", "Standby"), ("update_laeuft", "läuft")):
            k = kern(l)
            u = hol(k, "software")["update"]
            self.assertFalse(u["moeglich"], l)
            self.assertIn(text, u["grund"], l)
            self.assertEqual(self.post(k, "software/aktualisieren", {"quelle": "mitgeliefert"}, 409)["fehler"], u["grund"])
        for l in ("standby", "lader", "leitung_weg", ("fehler", 1)):
            self.assertTrue(hol(kern(l), "software")["update"]["moeglich"], l)
        k = kern("standby")
        self.post(k, "software/aktualisieren", {"quelle": "x"}, 400)
        self.post(k, "software/aktualisieren", {"quelle": "datei"}, 409)

    def test_datei(self):
        k = kern("standby")
        gut = pa.abbild_bauen("1.2")
        i = self.post(k, "software/datei", {"roh": gut, "name": "C:\\x\\rocket_app.bin"})
        self.assertEqual((i["name"], i["version"], i["bytes"]), ("rocket_app.bin", "1.2", len(gut)))
        self.assertEqual(hol(k, "software")["datei"], i)
        self.post(k, "software/aktualisieren", {"quelle": "datei"})
        laufen(k, 20)
        self.assertEqual(hol(k, "software")["laeuft"]["version"], "1.2")
        for schlecht in (b"", b"x" * 100, gut[:-4], gut[:-1] + b"\0", b"S0" + gut[2:], gut + b"\0\0\0\0", pa.abbild_bauen("1.2", 30724)):
            self.assertIn(k.api("POST", "/api/v1/platine/software/datei", {}, {"roh": schlecht, "name": "a"})[0], (400, 422), len(schlecht))

    def test_kopf_wie_in_der_hal(self):
        h = (WURZEL / "firmware/original/hal/hal_konst.h").read_text(encoding="utf-8")
        d = {a: int(b, 0) for a, b in re.findall(r"#define (HAL_\w+) (0x[0-9A-Fa-f]+|\d+)\b", h)}
        self.assertEqual((d["HAL_KOPF"], d["HAL_K_CRC"], d["HAL_K_LAENGE"], d["HAL_K_VERSION"], d["HAL_K_START"], d["HAL_K_AUFBAU"], d["HAL_K_CODE"],
                          d["HAL_LADER"]), (pa.KOPF, 4, 8, 10, 12, 14, pa.KOPF_LEN, pa.KOPF + pa.GROESSE_MAX))
        self.assertIn(f"„{pa.KENNUNG.decode()}“", h)


class Cnp(Basis):
    def aufspielen(self, k, status=200, **kw):
        return self.post(k, "cnp/aufspielen", {"chip": pa.CHIP, "bestaetigung": pa.BESTAETIGUNG, **kw}, status)

    def test_ansehen_je_chip(self):
        for l, chip, gesperrt in (("cnp_gesperrt", "rocket", True), ("cnp_leer", "leer", False), ("cnp_eigene", "eigene", False)):
            k = kern(l)
            self.assertEqual(hol(k, "cnp")["zustand"], "leer")
            self.post(k, "cnp/ansehen", {})
            laufen(k, 0.5)
            self.assertEqual(hol(k, "cnp")["zustand"], "laeuft")
            laufen(k, 1.5)
            self.assertEqual((hol(k, "cnp")["zustand"], hol(k, "software")["lauf"]["schritt"]), ("bruecke_ziehen", "einstieg"))
            self.alles(k, "Brücke")
            laufen(k, 10)
            c = hol(k, "cnp")
            self.assertEqual((c["zustand"], c["software"], c["gesperrt"], c["chip"]), ("fertig", chip, gesperrt, pa.CHIP))
        k = kern("cnp_nicht_da")
        self.post(k, "cnp/ansehen", {})
        laufen(k, 12)
        self.assertEqual((hol(k, "cnp")["zustand"], hol(k, "cnp")["chip"], hol(k, "software")["lauf"]["schritt"]), ("fehler", None, "fehler"))
        self.aufspielen(k, 409)

    def test_nur_am_tisch(self):
        for l in ("eigen", "original", "leitung_weg", "cnp_strom"):
            k = kern(l)
            self.assertFalse(hol(k, "software")["cnp"]["moeglich"], l)
            self.post(k, "cnp/ansehen", {}, 409)
            self.aufspielen(k, 409)

    def test_sperren_vor_dem_loeschen(self):
        k = kern("cnp_gesperrt")
        self.aufspielen(k, 409)                                  # erst ansehen
        self.post(k, "cnp/ansehen", {})
        laufen(k, 12)
        for falsch in ("", "endgültig löschen", "ja", None, True):
            self.aufspielen(k, 422, bestaetigung=falsch)
        self.aufspielen(k, 409, chip="0000000000000000")
        self.assertEqual(k.platine_api.chip, "rocket")

    def test_aufspielen_mit_wlan_pause(self):
        k = kern("cnp_gesperrt")
        self.post(k, "cnp/ansehen", {})
        laufen(k, 12)
        self.aufspielen(k)
        laufen(k, 1)
        self.assertEqual(k.n_pause_bis, 0.0)                     # die Antwort kommt noch durch
        laufen(k, 4)
        self.assertGreater(k.n_pause_bis, 0)
        laufen(k, 15)                                            # läuft während der Pause weiter
        s, c = hol(k, "software"), hol(k, "cnp")
        self.assertEqual((s["lauf"]["schritt"], s["letztes"]["ok"], c["software"], c["gesperrt"]), ("fertig", True, "eigene", False))
        lage(k, "eigen")                                         # eingebaut: Einrichtung beginnt von vorn, Heizen gesperrt
        self.assertEqual(hol(k, "software")["laeuft"]["version"], "1.1")
        self.assertFalse(hol(k, "einrichtung")["fertig"])
        self.assertEqual(k.platine_regel.einst["kennlinie_belegt"], 0)

    def test_esp_startet_beim_aufspielen_neu(self):
        k = kern("cnp_gesperrt", "cnp_esp_neustart")
        self.post(k, "cnp/ansehen", {})
        laufen(k, 12)
        self.aufspielen(k)
        laufen(k, 20)
        s, c = hol(k, "software"), hol(k, "cnp")
        self.assertEqual((s["lauf"]["art"], s["letztes"], c["zustand"], c["chip"]), (None, None, "leer", None))
        self.aufspielen(k, 409)                                  # erst wieder ansehen
        self.post(k, "cnp/ansehen", {})
        laufen(k, 12)
        self.assertEqual(hol(k, "cnp")["software"], "leer")
        self.aufspielen(k)
        laufen(k, 20)
        self.assertTrue(hol(k, "software")["letztes"]["ok"])

    def test_abbruch_laesst_sich_wiederholen(self):
        k = kern("cnp_gesperrt", "cnp_bricht_ab")
        self.post(k, "cnp/ansehen", {})
        laufen(k, 12)
        self.aufspielen(k)
        laufen(k, 20)
        s = hol(k, "software")
        self.assertEqual((s["lauf"]["schritt"], s["letztes"]["ok"], s["cnp"]["moeglich"], hol(k, "cnp")["software"]), ("fehler", False, True, "leer"))
        self.aufspielen(k)
        laufen(k, 20)
        self.assertTrue(hol(k, "software")["letztes"]["ok"])


class FehlerUndService(Basis):
    def test_jeder_fehler(self):
        alle = [n for n in range(1, 28) if n not in (3, 15, 16, 17, 18, 23, 24, 26, 27)] + list(range(101, 108))
        for nr in alle:
            if nr in HINWEIS or nr > 100:
                continue
            k = kern("bereit", ("fehler", nr))
            f = {x["nr"]: x for x in hol(k, "fehler")["fehler"]}
            self.assertEqual(list(f), alle)
            self.assertEqual((f[nr]["zustand"], f[nr]["quittierbar"], f[nr]["anzahl"]), ("aktiv", True, 1), nr)
            self.assertEqual(k.platine_regel.zustand, Z["fehler"], nr)
            self.assertEqual([x["nr"] for x in k.api("GET", "/api/v1/regel", {}, None)[1]["fehler"]], [nr])
            self.assertEqual(self.post(k, "fehler/quittieren", {"nr": nr}), {"quittiert": False, "noch_aktiv": [nr]})
            lage(k, "fehler_weg")
            f = {x["nr"]: x for x in hol(k, "fehler")["fehler"]}[nr]
            self.assertEqual((f["zustand"], f["quittierbar"], f["zuletzt"]), ("verriegelt", True, START // 1000))
            self.assertEqual(self.post(k, "fehler/quittieren", {"nr": nr}), {"quittiert": True, "noch_aktiv": []})
            self.assertEqual([x["art"] for x in hol(k, "fehler")["verlauf"]], ["quittiert", "gegangen", "gekommen"])
            self.assertEqual(k.platine_regel.zustand, Z["standby"])

    def test_hinweise_verriegeln_nicht(self):
        """F19, F21 und F25 schalten nichts ab und gehen von selbst (or_waechter.c), ebenso alles, was nur der ESP sieht."""
        for nr in [*HINWEIS, *range(101, 108)]:
            k = kern("bereit", ("fehler", nr))
            f = {x["nr"]: x for x in hol(k, "fehler")["fehler"]}[nr]
            self.assertEqual((f["zustand"], f["quittierbar"]), ("aktiv", False), nr)
            self.assertEqual(k.platine_regel.fehler_verr, 0)
            self.assertNotEqual(k.platine_regel.zustand, Z["fehler"])
            if nr == 21:
                self.assertEqual(hol(k, "diagnose")["display"]["seite"], 60)
                lage(k, "eingerichtet")
            elif nr < 100:
                self.assertEqual(hol(k, "diagnose")["display"]["seite"], 60 + nr)
                lage(k, "fehler_weg")
            else:
                for l in ("fehler_weg", "eigen", "display_da", "takt_gut"):
                    lage(k, l)
            self.assertEqual({x["nr"] for x in hol(k, "fehler")["fehler"] if x["zustand"] != "frei"}, set(), nr)

    def test_alle_quittieren(self):
        k = kern(("fehler", 1), ("fehler", 13), "fehler_weg", ("fehler", 5))
        self.assertEqual(self.post(k, "fehler/quittieren", {"nr": 0}), {"quittiert": False, "noch_aktiv": [5]})
        for falsch in (28, 3, -1, "1", None, True):
            self.post(k, "fehler/quittieren", {"nr": falsch}, 422)

    def test_service_nur_im_standby_und_mit_zeitgrenze(self):
        k = kern("bereit")
        self.post(k, "service", {"an": True}, 409)
        self.post(k, "service/ausgang", {"ausgang": "pumpe", "an": True}, 409)
        lage(k, "standby")
        self.post(k, "service", {"an": 1}, 400)
        self.post(k, "service", {"an": True})
        self.assertEqual(k.platine_regel.zustand, Z["service"])
        k.platine_regel.kaffee = k.platine_regel.dampf = 24.0
        for a in pa.AUSGANG:
            if a == "ventil_kessel":                       # der Kessel ist voll
                continue
            o = self.post(k, "service/ausgang", {"ausgang": a, "an": True})
            an = hol(k, "diagnose")["ausgaenge"]
            self.assertEqual([n for n, x in an.items() if x], [a])   # jeder einzeln
            laufen(k, o["rest_ms"] / 1000 - 0.3)
            self.assertTrue(hol(k, "diagnose")["ausgaenge"][a])
            laufen(k, 1)
            self.assertFalse(hol(k, "diagnose")["ausgaenge"][a])
        self.post(k, "service/ausgang", {"ausgang": "lampe", "an": True}, 422)
        self.post(k, "service", {"an": False})
        self.assertEqual(k.platine_regel.zustand, Z["standby"])

    def test_heizung_nur_kalt_und_nass(self):
        k = kern("service")
        k.platine_regel.kaffee, k.platine_regel.dampf = 24.0, 95.0
        self.assertIn("95,0 °C", self.post(k, "service/ausgang", {"ausgang": "ssr_kaffee", "an": True}, 409)["fehler"])
        self.post(k, "service/ausgang", {"ausgang": "pumpe", "an": True})

    def test_sperren_wie_im_kern(self):
        """sperre() in or_service.c: Hebel, Tank, volle Sonde und das Ventil der anderen Wasserquelle."""
        def sagt(k, a, text):
            self.assertIn(text, self.post(k, "service/ausgang", {"ausgang": a, "an": True}, 409)["fehler"])
        k = kern("service")
        k.platine_regel.kaffee = k.platine_regel.dampf = 24.0
        sagt(k, "ventil_kessel", "voll")
        self.post(k, "service/ausgang", {"ausgang": "ventil_netz", "an": True})
        k.platine_regel.einst["wasserquelle"] = 1
        sagt(k, "ventil_netz", "Wasserquelle")
        k.platine_regel.hebel_oben_sim = True
        for a in ("ventil_kessel", "ventil_netz", "ssr_kaffee"):
            sagt(k, a, "Hebel")
        self.post(k, "service/ausgang", {"ausgang": "pumpe", "an": True})   # die Pumpe darf

    def test_heizung_macht_pause(self):
        """Durch Wiederholen erneuerbar, aber höchstens 10 s am Stück, dann 50 s Pause."""
        k = kern("service")
        k.platine_regel.kaffee = k.platine_regel.dampf = 24.0
        for _ in range(10):
            self.post(k, "service/ausgang", {"ausgang": "ssr_dampf", "an": True})
            laufen(k, 1.1)
            if k.platine_regel.heiz_pause:
                break
        self.assertFalse(hol(k, "diagnose")["ausgaenge"]["ssr_dampf"])
        self.assertIn("Pause", self.post(k, "service/ausgang", {"ausgang": "ssr_dampf", "an": True}, 409)["fehler"])
        laufen(k, 51)
        self.post(k, "service/ausgang", {"ausgang": "ssr_dampf", "an": True})

    def test_eco_wie_rocket(self):
        """90 min nach dem letzten Bezug Standby, nur daraus weckt der Hebel (hoch, dann runter)."""
        def hebel(k):
            for oben in (True, False):
                k.platine_regel.hebel_oben_sim = oben
                laufen(k, 1)
        k = kern("bereit")
        r = k.platine_regel
        self.assertEqual((r.einst["eco_an"], r.einst["eco_nach_min"]), (0, 90))
        r.einst["eco_an"] = 1
        for _ in range(89):
            r.tick(60)
        self.assertEqual(r.zustand, Z["bereit"])
        for _ in range(2):
            r.tick(60)
        self.assertEqual(r.zustand, Z["standby"])
        hebel(k)
        self.assertEqual(r.zustand, Z["aufheizen"])
        k.api("POST", "/api/v1/regel/befehl", {}, {"befehl": "standby"})
        hebel(k)
        self.assertEqual(r.zustand, Z["standby"])                # von Hand gewählt: bleibt aus

    def test_ohne_verbindung(self):
        k = kern("leitung_weg")
        d = hol(k, "diagnose")
        self.assertFalse(d["esp"]["verbunden"])
        self.assertEqual({x for n, x in d.items() if n != "esp"} , {None})
        for was, koerper in (("service", {"an": True}), ("service/ausgang", {"ausgang": "pumpe", "an": True}), ("takt", {"uebernehmen": True}),
                             ("fehler/quittieren", {"nr": 0})):
            self.post(k, was, koerper, 503)

    def test_gesperrt_und_ohne_freigabe(self):
        k = kern("standby")
        k.sperre = True
        self.post(k, "service", {"an": True}, 423)
        k.sperre = False
        k.darf_senden = False
        self.post(k, "service", {"an": True}, 409)

    def test_display_stumm(self):
        self.assertFalse(hol(kern("display_stumm"), "diagnose")["display"]["verbunden"])
        self.assertTrue(hol(kern("display_da"), "diagnose")["display"]["verbunden"])


class Takt(Basis):
    def test_uebernehmen(self):
        k = kern("standby", "takt_daneben")
        t = hol(k, "diagnose")["takt"]
        self.assertEqual((t["abweichung_promille"], t["vorschlag"], t["korrektur"]), (24, -24, 0))
        self.post(k, "takt", {}, 400)
        self.assertEqual(self.post(k, "takt", {"uebernehmen": True}), {"korrektur": -24, "neustart_noetig": True})
        self.assertEqual(k.api("GET", "/api/v1/regel/einstellungen/takt_korrektur", {}, None)[1]["wert"], -24)
        self.assertIsNone(hol(k, "diagnose")["takt"]["vorschlag"])   # wirkt erst nach dem Neustart
        self.assertEqual(k.api("POST", "/api/v1/regel/befehl", {}, {"befehl": "neustart"})[0], 202)
        self.assertEqual(k.platine_regel.fehler_verr, 0)            # F20 nur nach Watchdog oder Unterspannung
        laufen(k, 130)
        t = hol(k, "diagnose")["takt"]
        self.assertEqual((t["abweichung_promille"], t["vorschlag"]), (0, -24))

    def test_noch_nicht_gemessen(self):
        k = kern("standby", "takt_misst")
        self.assertIsNone(hol(k, "diagnose")["takt"]["vorschlag"])
        self.post(k, "takt", {"uebernehmen": True}, 409)


class Lernen(Basis):
    def test_beide_kessel(self):
        k = kern("bereit")
        alt = k.platine_api._pid("kaffee")
        o = self.post(k, "lernen", {"aktion": "starten", "kessel": "beide"})
        self.assertEqual("kaffee", o["laeuft"]["kessel"])
        self.post(k, "lernen", {"aktion": "starten", "kessel": "dampf"}, 409)
        schritte = []
        for _ in range(60):
            laufen(k, 20)
            l = hol(k, "lernen")["laeuft"]
            if not l:
                break
            schritte.append((l["kessel"], l["schritt"]))
        self.assertEqual({"ruhe", "messen", "pruefen"} - {s for _, s in schritte}, set())
        self.assertEqual({"kaffee", "dampf"}, {i for i, _ in schritte})
        o = hol(k, "lernen")
        self.assertEqual(["fertig", "fertig"], [x["stand"] for x in o["kessel"]])
        self.assertEqual(alt, o["kessel"][0]["alt"])
        self.assertNotEqual(alt, k.platine_api._pid("kaffee"))
        self.post(k, "lernen", {"aktion": "zurueck", "kessel": "kaffee"})
        self.assertEqual(alt, k.platine_api._pid("kaffee"))
        self.post(k, "lernen", {"aktion": "zurueck", "kessel": "kaffee"}, 409)

    def test_abbrechen_und_ablehnen(self):
        k = kern("bereit")
        self.post(k, "lernen", {"aktion": "starten", "kessel": "dampf"})
        o = self.post(k, "lernen", {"aktion": "abbrechen"})
        self.assertEqual((None, "abgebrochen", "Abgebrochen"), (o["laeuft"], o["kessel"][1]["stand"], o["kessel"][1]["grund"]))
        self.assertFalse(self.post(k, "lernen", {"aktion": "auto", "an": False})["auto"])
        for koerper in ({}, {"aktion": "auto"}, {"aktion": "starten"}, {"aktion": "starten", "kessel": "tank"}):
            self.post(k, "lernen", koerper, 400)
        self.post(kern("standby"), "lernen", {"aktion": "starten", "kessel": "beide"}, 409)

    def test_kleines_display_aktualisieren(self):
        self.post(kern("bereit"), "mini", {"aktion": "starten"}, 409)
        k = kern("standby")
        self.post(k, "mini", {"aktion": "los"}, 400)
        self.assertFalse(hol(k, "mini")["laeuft"])
        self.assertTrue(self.post(k, "mini", {"aktion": "starten"})["laeuft"])
        self.post(k, "mini", {"aktion": "starten"}, 409)
        for _ in range(400):
            laufen(k, 1)
            if not hol(k, "mini")["laeuft"]:
                break
        o = hol(k, "mini")
        self.assertEqual((o["laeuft"], o["prozent"], o["ergebnis"]), (False, 100, "gesendet"))
        self.post(k, "mini", {"aktion": "starten"})
        self.assertEqual(self.post(k, "mini", {"aktion": "abbrechen"})["ergebnis"], "abgebrochen")


class Einrichtung(Basis):
    def stand(self, k, s):
        return {x["id"]: x for x in hol(k, "einrichtung")["schritte"]}[s]

    def test_ganz_durch(self):
        k = kern(("einrichtung", "verbindung"))
        geh = lambda s, e="fertig", status=200, wasser=True: self.post(k, "einrichtung", {"schritt": s, "ergebnis": e, **({"wasser_kommt": True, "pumpe_still": True} if wasser and s == "ausgaenge" else {})}, status)
        self.assertEqual(k.api("POST", "/api/v1/regel/befehl", {}, {"befehl": "ein"})[0], 202)
        self.assertEqual(k.platine_regel.zustand, Z["standby"])   # noch gesperrt
        self.assertEqual(hol(k, "einrichtung")["schritt"], "display")   # Verbindung und Takt stimmen von selbst
        self.assertEqual(geh("display"), {"schritt": "fuehler"})
        self.assertEqual(geh("fuehler"), {"schritt": "wasser"})
        self.assertEqual(geh("wasser"), {"schritt": "ausgaenge"})
        geh("ausgaenge", status=409)
        self.post(k, "service", {"an": True})
        for a in pa.PRUEFEN:                                     # die Heizungen erst im nächsten Schritt
            geh("ausgaenge", status=409)
            self.post(k, "service/ausgang", {"ausgang": a, "an": True}, 409 if a == "ventil_kessel" else 200)   # voll: nicht prüfbar, zählt trotzdem
        self.assertEqual(self.stand(k, "ausgaenge")["geprueft"], {"pumpe": "geprueft", "ventil_kessel": "voll", "ventil_netz": "geprueft"})
        self.post(k, "service", {"an": False})
        self.assertEqual(geh("ausgaenge", status=409, wasser=False)["code"], "wasser_kommt")
        self.assertEqual(self.post(k, "einrichtung", {"schritt": "ausgaenge", "ergebnis": "fertig", "wasser_kommt": True}, 409)["code"], "pumpe_still")
        self.assertEqual(geh("ausgaenge"), {"schritt": "zuordnung"})
        geh("zuordnung", status=409)
        self.assertEqual(k.platine_regel.einst["kennlinie_belegt"], 0)
        geh("zuordnung", "starten")
        laufen(k, 5)
        self.assertEqual((self.stand(k, "zuordnung")["stand"], self.stand(k, "zuordnung")["werte"]["heizung"]), ("laeuft", "kaffee"))
        self.assertTrue(hol(k, "diagnose")["ausgaenge"]["ssr_kaffee"])
        laufen(k, 30)
        self.assertEqual(self.stand(k, "zuordnung")["stand"], "fertig")
        self.assertEqual(k.platine_regel.einst["kennlinie_belegt"], 1)
        self.assertEqual(hol(k, "einrichtung")["schritt"], "heizen")
        geh("heizen", status=409)
        k.api("POST", "/api/v1/regel/befehl", {}, {"befehl": "ein"})
        laufen(k, 2)
        self.assertEqual(self.stand(k, "heizen")["stand"], "laeuft")
        lage(k, "bereit")
        self.assertEqual(geh("heizen"), {"schritt": None})
        self.assertTrue(hol(k, "einrichtung")["fertig"])

    def test_ueberspringen(self):
        k = kern("display_stumm", ("einrichtung", "display"))
        self.post(k, "einrichtung", {"schritt": "display", "ergebnis": "fertig"}, 409)
        self.assertEqual(self.post(k, "einrichtung", {"schritt": "display", "ergebnis": "ueberspringen"}), {"schritt": "fuehler"})
        for s in ("verbindung", *pa.PFLICHT):
            self.post(k, "einrichtung", {"schritt": s, "ergebnis": "ueberspringen"}, 409)
        for falsch in ({"schritt": "x", "ergebnis": "neu"}, {"schritt": "takt", "ergebnis": "starten"}, {"schritt": "takt"}, {}):
            self.post(k, "einrichtung", falsch, 422)

    def test_neu_nimmt_die_freigabe_zurueck(self):
        k = kern("eingerichtet", "bereit")
        self.assertTrue(hol(k, "einrichtung")["fertig"])
        self.post(k, "einrichtung", {"schritt": "heizen", "ergebnis": "neu"})
        self.assertEqual(k.platine_regel.einst["kennlinie_belegt"], 1)
        self.assertEqual(self.post(k, "einrichtung", {"schritt": "wasser", "ergebnis": "neu"}), {"schritt": "wasser"})
        self.assertEqual((k.platine_regel.einst["kennlinie_belegt"], k.platine_regel.zustand), (0, Z["standby"]))
        self.assertEqual(hol(k, "diagnose")["display"]["seite"], 60)

    def test_werkseinstellung_oeffnet_die_einrichtung(self):
        k = kern("eingerichtet", "standby")
        self.assertEqual(k.api("POST", "/api/v1/regel/befehl", {}, {"befehl": "werkseinstellung", "bestaetigt": True})[0], 202)
        laufen(k, 1)
        self.assertEqual((hol(k, "einrichtung")["schritt"], hol(k, "diagnose")["display"]["seite"]), ("fuehler", 60))

    def test_zuordnung(self):
        for l, wort in (("zuordnung_vertauscht", "sind vertauscht"), ("zuordnung_tut_nichts", "Heizung Dampf ohne Wirkung"),
                        ("zuordnung_kaffee_tut_nichts", "Heizung Kaffee ohne Wirkung")):
            k = kern(l)
            self.post(k, "einrichtung", {"schritt": "zuordnung", "ergebnis": "starten"})
            for _ in range(8):
                laufen(k, 5)
                self.alles(k, l)
            z = self.stand(k, "zuordnung")
            self.assertEqual(z["stand"], "fehler")
            self.assertIn(wort, z["text"])
            self.assertEqual({h: set(z["werte"]["beide"][h]) for h in ("kaffee", "dampf")}, {h: {"kaffee_k", "dampf_k"} for h in ("kaffee", "dampf")})
            self.assertEqual(z["werte"]["heizung"], "dampf")    # wie get_einrichtung: beide laufen immer, am Ende steht die letzte
            self.assertEqual((k.platine_regel.einst["kennlinie_belegt"], k.platine_regel.zustand, k.platine_regel.aus & 0x3F), (0, Z["standby"], 0))
        k = kern("zuordnung_richtig")                           # Abbruch mittendrin: kein Messwert bleibt stehen
        self.post(k, "einrichtung", {"schritt": "zuordnung", "ergebnis": "starten"})
        laufen(k, 2)
        self.assertEqual(self.stand(k, "zuordnung")["werte"]["heizung"], "kaffee")
        lage(k, "leitung_weg")
        laufen(k, 2)
        lage(k, "eigen")
        z = self.stand(k, "zuordnung")
        self.assertEqual((z["stand"], z["werte"]), ("fehler", None))
        k = kern("zuordnung_zu_heiss")
        self.assertIn("93,4 °C", self.stand(k, "zuordnung")["text"])
        self.post(k, "einrichtung", {"schritt": "zuordnung", "ergebnis": "starten"}, 409)

    def test_erstes_aufheizen_schaltet_die_hauptplatine(self):
        """Ein und Standby gehen nach dem Zustand der Hauptplatine, nicht nach dem Modell der Maschine mit Rockets Software."""
        k = kern("eingerichtet", "standby")
        k.werte["maschine.zustand"] = {"wert": "bereit", "status": "belegt"}
        self.assertEqual(k.api("POST", "/api/v1/absicht", {}, {"art": "ein"})[0], 202)
        laufen(k, 5)
        self.assertIn(k.platine_regel.zustand, (Z["aufheizen"], Z["bereit"]))
        self.assertEqual(k.api("POST", "/api/v1/absicht", {}, {"art": "ein"})[0], 409)
        self.assertEqual(k.api("POST", "/api/v1/absicht", {}, {"art": "standby"})[0], 202)
        laufen(k, 5)
        self.assertEqual(k.platine_regel.zustand, Z["standby"])

    def test_schritte_wie_in_der_datei(self):
        self.assertEqual([(x["id"], x["titel"]) for x in API["GET platine/einrichtung"]["antwort"]["schritte"]], pa.SCHRITTE)


class UeberHttp(unittest.TestCase):
    """Rohbytes und Kopfzeile gehen nur über den Server, nicht über kern.api."""

    def setUp(self):
        from server import starten
        self.k = kern("standby")
        self.srv = starten(self.k, WURZEL / "firmware/n/web", 0)
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        self.url = f"http://127.0.0.1:{self.srv.server_address[1]}"

    def tearDown(self):
        self.srv.shutdown()
        self.srv.server_close()

    def hol(self, pfad, daten=None, kopf=()):
        try:
            with urllib.request.urlopen(urllib.request.Request(self.url + pfad, daten, dict(kopf)), timeout=5) as r:
                return r.status, r.read()
        except urllib.error.HTTPError as e:
            return e.code, e.read()

    def test_hochladen(self):
        s, o = self.hol("/api/v1/platine/software/datei", pa.abbild_bauen("1.2"), {"X-Dateiname": "M%C3%BChle.bin"})
        self.assertEqual((s, json.loads(o)["name"], json.loads(o)["version"]), (200, "Mühle.bin", "1.2"))
        self.assertEqual(self.hol("/api/v1/platine/software/datei", b"Unsinn")[0], 422)

    def test_bedienseite(self):
        s, o = self.hol("/sim")
        self.assertEqual(s, 200)
        self.assertIn("/api/v1/sim/lagen", o.decode())
        d = json.loads(self.hol("/api/v1/sim/lagen")[1])
        self.assertEqual([x["name"] for x in d["lagen"]], list(pa.LAGEN))


if __name__ == "__main__":
    unittest.main()
