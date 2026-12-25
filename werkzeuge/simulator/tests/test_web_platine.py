"""Seiten „Hauptplatine“ (platine_software, platine_aufspielen, platine_einrichtung): welche Ansicht in welcher Lage steht.
Die Zuordnung ist eine reine Funktion (firmware/n/web/platine_stand.js) und läuft hier in node, ohne Browser."""
import json
import pathlib
import re
import subprocess
import tempfile
import unittest

WURZEL = pathlib.Path(__file__).resolve().parents[3]
WEB = WURZEL / "firmware/n/web"
API = json.loads((WURZEL / "docs/plans/2026-12-22-api-platine.json").read_text(encoding="utf-8"))

KEIN_LAUF = {"art": None, "schritt": None, "prozent": None, "text": None, "fehler": None, "seit_s": None, "einschalten": False}


def sw(modus="programm", lauf=None, letztes=None, eingebaut=True, moeglich=True, **mehr):
    s = {**API["GET platine/software"]["antwort"], "modus": modus, "lauf": lauf or KEIN_LAUF, "letztes": letztes}
    s["cnp"] = {"eingebaut": eingebaut, "moeglich": moeglich, "grund": None if moeglich else "Maschine liefert Strom."}
    return {**s, **mehr}


def lauf(art, schritt, **mehr):
    return {"art": art, "schritt": schritt, "prozent": 42, "text": "läuft", "fehler": None, "seit_s": 7, "einschalten": False, **mehr}


def chip(zustand="fertig", software="rocket", zeit=100, **mehr):
    return {**API["GET platine/cnp"]["antwort"], "schutzprobe": "gut", "zustand": zustand, "software": software, "zeit": zeit, **mehr}


CHIP_LEER = {"zustand": "leer", "chip": None, "sdid": None, "gesperrt": None, "software": None, "schutz": None, "text": None, "zeit": None}


def rechne(funktion, eingaben):
    """Ruft die Funktion für jede Eingabe auf und gibt die Ergebnisse zurück."""
    code = (f"const m = await import({json.dumps((WEB / 'platine_stand.js').as_uri())});"
            f"console.log(JSON.stringify({json.dumps(eingaben)}.map(e => m.{funktion}(e) ?? null)));")
    r = subprocess.run(["node", "--input-type=module", "-e", code], capture_output=True, text=True, timeout=30)
    if r.returncode:
        raise AssertionError(r.stderr)
    return json.loads(r.stdout)


class Tabelle(unittest.TestCase):
    def pruefe(self, funktion, faelle):
        for (name, _, soll), ist in zip(faelle, rechne(funktion, [e for _, e, _ in faelle])):
            with self.subTest(name):
                self.assertEqual(soll, {k: ist.get(k) for k in soll} if isinstance(soll, dict) else ist)


class UpdateAnsicht(Tabelle):
    def test_ansichten(self):
        ab = lauf("update", "fehler", fehler="Abgebrochen")
        self.pruefe("updateAnsicht", [
            ("lädt", {"sw": None}, {"v": "laden"}),
            ("ohne Verbindung, nie geladen", {"sw": None, "getrennt": True}, {"v": "getrennt"}),
            ("ältere Firmware", {"sw": None, "fehlt": True}, {"v": "fehlt"}),
            ("stumm und Senden gesperrt, Board ohne CNP", {"sw": sw("unbekannt", eingebaut=False, geraet=None, update={"moeglich": False, "grund": "x"})}, {"v": "unbekannt"}),
            ("Rettung ging nach dem Einschalten nicht weiter", {"sw": {**sw("unbekannt"), "letztes": {"art": "update", "ok": False, "zeit": 0, "text": "Im ESP liegt jetzt eine andere Software"}}},
             {"v": "unbekannt", "fehler": "Im ESP liegt jetzt eine andere Software"}),
            ("andere Platine", {"sw": sw("unbekannt", eingebaut=False, geraet=1)}, {"v": "fehlt"}),
            ("läuft", {"sw": sw()}, {"v": "programm"}),
            ("ohne Verbindung bleibt der letzte Stand", {"sw": sw(), "getrennt": True}, {"v": "programm"}),
            ("Rockets Software", {"sw": sw("original")}, {"v": "original"}),
            ("meldet sich nicht", {"sw": sw("unbekannt")}, {"v": "unbekannt"}),
            ("meldet sich nicht, Board ohne CNP, Rettung möglich", {"sw": sw("unbekannt", eingebaut=False, geraet=None, update={"moeglich": True, "grund": None})}, {"v": "unbekannt"}),
            ("Rettung wartet, Board ohne CNP", {"sw": sw("unbekannt", lauf("update", "einstieg", einschalten=True), eingebaut=False, geraet=None)}, {"v": "einschalten"}),
            ("Rettung wartet, Maschine gerade aus", {"sw": sw("unbekannt", lauf("update", "einstieg", einschalten=True)), "getrennt": True}, {"v": "einschalten"}),
            ("gescheitert, Platine stumm", {"sw": sw("unbekannt", ab), "miterlebt": True}, {"v": "unbekannt", "fehler": "Abgebrochen"}),
            ("Update läuft", {"sw": sw("lader", lauf("update", "schreiben"))}, {"v": "lauf"}),
            ("Verbindung weg beim Update", {"sw": sw("lader", lauf("update", "schreiben")), "getrennt": True}, {"v": "lauf"}),
            ("fertig, gerade miterlebt", {"sw": sw("programm", lauf("update", "fertig")), "miterlebt": True}, {"v": "fertig"}),
            ("fertig, Stunden später geöffnet", {"sw": sw("programm", lauf("update", "fertig"))}, {"v": "programm"}),
            ("abgebrochen: Platine steht im Lader", {"sw": sw("lader", ab), "miterlebt": True}, {"v": "lader", "fehler": "Abgebrochen"}),
            ("abgebrochen, später geöffnet", {"sw": sw("lader", ab)}, {"v": "lader", "fehler": "Abgebrochen"}),
            ("im Lader ohne Vorgeschichte", {"sw": sw("lader")}, {"v": "lader", "fehler": None}),
            ("gescheitert, altes Programm läuft noch", {"sw": sw("programm", ab), "miterlebt": True}, {"v": "fehler", "fehler": "Abgebrochen"}),
            ("über CNP läuft etwas", {"sw": sw("unbekannt", lauf("cnp_aufspielen", "schreiben"))}, {"v": "cnp"}),
        ])

    def test_abbrechen_nur_beim_update(self):
        faelle = [("im Schreiben", lauf("update", "schreiben"), True), ("fertig", lauf("update", "fertig"), False),
                  ("CNP", lauf("cnp_aufspielen", "schreiben"), False), ("nichts", None, False)]
        self.pruefe("abbrechbar", [(n, sw(lauf=l), soll) for n, l, soll in faelle])


class CnpAnsicht(Tabelle):
    """Beim Aufspielen über CNP schweigt der ESP. Ein Ausfall allein ist nie ein Fehlschlag, und nichts startet von selbst neu."""
    vor = {"cnp": 100, "letztes": 50}

    def auftrag(self, art, antwort=True, **mehr):
        return {"wo": "auftrag", "auftrag": {"art": art, "vorher": self.vor, "antwort": antwort, **mehr}}

    def test_ansichten(self):
        alt = {"art": "update", "ok": True, "zeit": 50, "text": "Version 1.0 läuft"}
        gut = {"art": "cnp_aufspielen", "ok": True, "zeit": 260, "text": "Version 1.1 ist aufgespielt und geprüft"}
        schlecht = {"art": "cnp_aufspielen", "ok": False, "zeit": 260, "text": "Verbindung zum Chip unterbrochen."}
        still = sw("unbekannt", letztes=alt)
        self.pruefe("cnpAnsicht", [
            ("lädt", {"sw": None, "merk": {}}, {"v": "laden"}),
            ("nie geladen, keine Verbindung", {"sw": None, "getrennt": True, "merk": {}}, {"v": "getrennt"}),
            ("kein CNP", {"sw": sw(eingebaut=False), "merk": {}}, {"v": "fehlt"}),
            ("ältere Firmware", {"sw": None, "fehlt": True, "merk": {}}, {"v": "fehlt"}),
            ("Anfang", {"sw": still, "cnp": CHIP_LEER, "merk": {}}, {"v": "start"}),
            # Neuer Tab oder anderes Handy: Ein halb beschriebener Chip darf nicht wie „noch nichts passiert“ aussehen
            ("gescheitert, ohne Gemerktes", {"sw": sw("unbekannt", letztes=schlecht), "cnp": CHIP_LEER, "merk": {}}, {"v": "fehler", "art": "cnp_aufspielen", "text": "Verbindung zum Chip unterbrochen."}),
            ("ausgeglichen, ohne Gemerktes", {"sw": sw("unbekannt", letztes=gut | {"text": "Bitte noch einmal aufspielen"}), "cnp": CHIP_LEER, "merk": {}}, {"v": "fertig", "text": "Bitte noch einmal aufspielen"}),
            ("gescheitert, inzwischen läuft sie", {"sw": sw("programm", letztes=schlecht), "cnp": CHIP_LEER, "merk": {}}, {"v": "start"}),
            ("geklappt, ohne Gemerktes", {"sw": sw("unbekannt", letztes=gut), "cnp": CHIP_LEER, "merk": {}}, {"v": "start"}),
            # Handgriffe: Der ESP ist dabei stromlos, das darf sie nicht unterbrechen
            ("Handgriff", {"sw": still, "merk": {"wo": "hand", "n": 2}}, {"v": "hand", "n": 2}),
            ("Handgriff ohne ESP", {"sw": still, "getrennt": True, "merk": {"wo": "hand", "n": 3}}, {"v": "hand", "n": 3}),
            ("Handgriff ohne ESP, Seite neu geladen", {"sw": None, "getrennt": True, "merk": {"wo": "hand", "n": 3}}, {"v": "hand", "n": 3}),
            ("hinter dem Messen ohne Haken", {"sw": still, "merk": {"wo": "hand", "n": 5, "haken": [0, 1, 2, 3]}}, {"v": "hand", "n": 3}),
            ("hinter dem Messen mit allen Haken", {"sw": still, "merk": {"wo": "hand", "n": 5, "haken": [0, 1, 2, 3, 4]}}, {"v": "hand", "n": 5}),
            ("bereit zum Ansehen", {"sw": still, "cnp": CHIP_LEER, "merk": {"wo": "bereit"}}, {"v": "bereit"}),
            # Die Brücke darf erst heraus, wenn der ESP die Leitung selbst hält. Vorher steht ausdrücklich „stecken lassen“ da
            ("ESP eben gestartet, Stand noch unbekannt", {"sw": still, "cnp": None, "merk": {"wo": "bruecke"}}, {"v": "bruecke", "ziehen": False}),
            ("ESP hält die Leitung noch nicht", {"sw": still, "cnp": CHIP_LEER, "merk": {"wo": "bruecke"}}, {"v": "bruecke", "ziehen": False}),
            ("ESP hält die Leitung", {"sw": still, "cnp": CHIP_LEER | {"zustand": "bruecke_ziehen"}, "merk": {"wo": "bruecke"}}, {"v": "bruecke", "ziehen": True, "knopf": True}),
            ("ESP hielt die Leitung, ist aber wieder weg", {"sw": still, "getrennt": True, "cnp": CHIP_LEER | {"zustand": "bruecke_ziehen"}, "merk": {"wo": "bruecke"}}, {"v": "bruecke", "ziehen": False}),
            ("Brücke fehlte beim Einstecken", {"sw": still, "cnp": chip("fehler", None, 7, text="Brücke fehlte."), "merk": {"wo": "bruecke"}}, {"v": "fehler", "text": "Brücke fehlte."}),
            ("nach dem Ansehen noch low: Brücke steckt noch", {"sw": still, "cnp": CHIP_LEER | {"zustand": "bruecke_ziehen", "text": "Leitung noch auf GND."}, "merk": self.auftrag("cnp_ansehen")}, {"v": "bruecke", "ziehen": True, "knopf": True, "text": "Leitung noch auf GND."}),
            ("Brücke ziehen, Seite von vorn geöffnet", {"sw": still, "cnp": CHIP_LEER | {"zustand": "bruecke_ziehen"}, "merk": {"wo": "bereit"}}, {"v": "bruecke", "ziehen": True, "knopf": True}),
            # Lauf
            ("Ansehen läuft", {"sw": sw("unbekannt", lauf("cnp_ansehen", "einstieg")), "merk": self.auftrag("cnp_ansehen")}, {"v": "lauf", "art": "cnp_ansehen", "ruht": False}),
            ("WLAN ruht beim Ansehen", {"sw": still, "getrennt": True, "merk": self.auftrag("cnp_ansehen")}, {"v": "lauf", "art": "cnp_ansehen", "ruht": True}),
            ("WLAN ruht beim Aufspielen", {"sw": still, "getrennt": True, "merk": self.auftrag("cnp_aufspielen")}, {"v": "lauf", "art": "cnp_aufspielen", "ruht": True}),
            ("Antwort auf den Start fehlt, WLAN ruht", {"sw": still, "getrennt": True, "merk": self.auftrag("cnp_aufspielen", None)}, {"v": "lauf", "ruht": True}),
            ("Lauf ohne eigenen Auftrag (anderes Handy)", {"sw": sw("unbekannt", lauf("cnp_aufspielen", "schreiben")), "merk": {}}, {"v": "lauf", "art": "cnp_aufspielen"}),
            ("wieder da, Stand noch der alte", {"sw": still, "cnp": chip(), "merk": self.auftrag("cnp_ansehen")}, {"v": "lauf", "ruht": False}),
            ("wieder da, Ergebnis des Chips noch nicht geladen", {"sw": still, "cnp": None, "merk": self.auftrag("cnp_ansehen")}, {"v": "lauf"}),
            # Ergebnis
            ("Chip gefunden", {"sw": still, "cnp": chip(zeit=200), "merk": self.auftrag("cnp_ansehen")}, {"v": "chip"}),
            ("Chip nicht gefunden", {"sw": still, "cnp": chip("fehler", None, 200, text="Kein Chip gefunden."), "merk": self.auftrag("cnp_ansehen")}, {"v": "fehler", "text": "Kein Chip gefunden."}),
            ("aufgespielt", {"sw": sw("unbekannt", letztes=gut), "cnp": chip(software="eigene", zeit=260), "merk": self.auftrag("cnp_aufspielen")}, {"v": "fertig"}),
            ("aufgespielt, Antwort auf den Start fehlte", {"sw": sw("unbekannt", letztes=gut), "cnp": chip(software="eigene", zeit=260), "merk": self.auftrag("cnp_aufspielen", None)}, {"v": "fertig"}),
            ("Aufspielen gescheitert", {"sw": sw("unbekannt", letztes=schlecht), "cnp": chip("fehler", "leer", 260), "merk": self.auftrag("cnp_aufspielen")}, {"v": "fehler", "text": "Verbindung zum Chip unterbrochen."}),
            # Nie gestartet, oder der ESP hat neu gestartet und weiß nichts mehr
            ("nie gestartet", {"sw": still, "cnp": chip(), "merk": self.auftrag("cnp_aufspielen", None)}, {"v": "offen"}),
            ("gestartet, aber seit langem nichts Neues", {"sw": still, "cnp": chip(), "geduld_um": True, "merk": self.auftrag("cnp_aufspielen")}, {"v": "neustart"}),
            ("ESP neu gestartet", {"sw": sw("unbekannt"), "cnp": CHIP_LEER, "merk": self.auftrag("cnp_aufspielen")}, {"v": "neustart"}),
            # Bestätigen geht nur mit frisch angesehenem Chip
            ("Löschen bestätigen", {"sw": still, "cnp": chip(), "merk": {"wo": "loeschen"}}, {"v": "loeschen"}),
            ("Löschen, aber der Chip ist nicht mehr bekannt", {"sw": still, "cnp": CHIP_LEER, "merk": {"wo": "loeschen"}}, {"v": "bereit"}),
            ("Chip, aber Ergebnis verloren", {"sw": still, "cnp": CHIP_LEER, "merk": {"wo": "chip"}}, {"v": "bereit"}),
            ("Zurückbau", {"sw": still, "getrennt": True, "merk": {"wo": "abbau", "n": 1}}, {"v": "abbau", "n": 1}),
        ])

    def test_verlust_nennt_nur_was_da_ist(self):
        """„Rockets Software geht verloren“ steht nur da, wenn sie auch darauf ist."""
        r = dict(zip(("rocket", "eigene", "leer", "unlesbar", None), rechne("verlust", ["rocket", "eigene", "leer", "unlesbar", None])))
        self.assertIn("Rockets Software", r["rocket"]["titel"])
        for k in ("eigene", "leer", "unlesbar", None):
            self.assertNotIn("Rocket", json.dumps(r[k], ensure_ascii=False).replace("vermutlich Rockets", ""), k)
        self.assertIn("nicht", r["unlesbar"]["titel"])

    def test_fremde_software_wird_nie_ueberschrieben(self):
        """n_cnp.h NC_SW_FREMD: offen und lesbar, also erst sichern. Der ESP löscht sie nie, die Seite bietet es nicht an."""
        self.pruefe("darfAufspielen", [("Rocket", chip(), True), ("leer", chip(software="leer"), True), ("eigene", chip(software="eigene"), True),
                                       ("unlesbar", chip(software="unlesbar"), True), ("fremd", chip(software="fremd"), False),
                                       ("unbekanntes Wort", chip(software="neu"), False), ("nicht fertig", chip("fehler"), False), ("keine Nummer", chip(chip=None), False),
                                       ("Schutzprobe offen", chip(schutzprobe="offen"), False), ("Probe an anderem Chip", chip(schutzprobe="anderer_chip"), False),
                                       ("alter ESP ohne Feld", chip(schutzprobe=None), False)])
        self.pruefe("schutzFehlt", [("gut", chip(), ""), ("offen", chip(schutzprobe="offen"), "Schutzprobe fehlt"), ("anderer", chip(schutzprobe="anderer_chip"), "Anderer Chip")])

    def test_bestaetigung(self):
        self.pruefe("bestaetigt", [
            ("genau", "ENDGÜLTIG LÖSCHEN", True), ("Leerzeichen am Rand", " ENDGÜLTIG LÖSCHEN ", True),
            ("zerlegte Umlaute", "ENDGÜLTIG LÖSCHEN", True), ("klein", "endgültig löschen", False),
            ("halb", "ENDGÜLTIG", False), ("ohne Umlaut", "ENDGULTIG LOSCHEN", False), ("leer", "", False)])
        self.assertEqual("ENDGÜLTIG LÖSCHEN", API["POST platine/cnp/aufspielen"]["anfrage"]["bestaetigung"])


class Einrichtung(Tabelle):
    def test_ein_schritt_und_nie_von_selbst_weiter(self):
        d = API["GET platine/einrichtung"]["antwort"]
        fertig = {**d, "fertig": True, "schritt": None}
        self.pruefe("einrichtungAnsicht", [
            ("lädt", {"d": None}, {"v": "laden"}),
            ("Anfang: der Schritt des ESP", {"d": d}, {"v": "schritt", "id": "display", "nr": 2}),
            ("bleibt stehen, auch wenn der ESP weiter ist", {"d": d, "ort": "takt"}, {"v": "schritt", "id": "takt", "nr": 1}),
            ("bleibt auch am Ende stehen", {"d": fertig, "ort": "heizen"}, {"v": "schritt", "id": "heizen", "nr": 7}),
            ("alles fertig", {"d": fertig}, {"v": "fertig"}),
            ("Übersicht", {"d": d, "ort": "liste"}, {"v": "liste"}),
            ("unbekannter Schritt", {"d": d, "ort": "gibtsnicht"}, {"v": "schritt", "id": "display"}),
        ])

    def test_umstecken_nur_stromlos(self):
        """CN7 und CN8 kommen nur bei gezogenem Netzstecker auf die Platine. Beweis ist die Laufzeit der Hauptplatine."""
        code = (f"const m = await import({json.dumps((WEB / 'platine_stand.js').as_uri())});"
                "const x = { laufzeit_s: 600, um: 1e6 }; console.log(JSON.stringify([[x, 640, 1040e3], [x, 12, 1120e3], [x, null, 1120e3], [null, 12, 1120e3], "
                "[{ laufzeit_s: 5, um: 1e6 }, 8, 1003e3], [{ laufzeit_s: 5, um: 1e6 }, 6, 1090e3]].map(a => m.neuEingeschaltet(...a))));")
        r = subprocess.run(["node", "--input-type=module", "-e", code], capture_output=True, text=True, timeout=30)
        self.assertEqual([False, True, False, False, False, True], json.loads(r.stdout), r.stderr)


class AusgaengeStand(Tabelle):
    def test_haken(self):
        """Voller Kessel: Das Kesselventil lässt sich nicht schalten. Ohne den Haken vom ESP käme niemand über diesen Schritt hinaus."""
        g = lambda netz, kessel, pumpe: {"geprueft": {"ventil_netz": netz, "ventil_kessel": kessel, "pumpe": pumpe}}
        self.pruefe("ausgaengeStand", [
            ("neu", g("offen", "offen", "offen"), [["ventil_netz", False], ["ventil_kessel", False], ["pumpe", False]]),
            ("Kessel voll", g("geprueft", "voll", "geprueft"), [["ventil_netz", True], ["ventil_kessel", True], ["pumpe", True]]),
            ("Tank: kein Festwasserventil", g(None, "voll", "offen"), [["ventil_kessel", True], ["pumpe", False]]),
            ("ältere Firmware", {}, []),
        ])


class Zuordnung(Tabelle):
    def test_karte_je_heizung(self):
        """Am Ende nennt die Firmware nur „dampf“, nach einem Abbruch gar nichts (n_api_platine.c, get_einrichtung). „geprüft“ gibt es nur, wenn die Probe bestanden ist."""
        k = lambda kaffee, dampf: {"kaffee_k": kaffee, "dampf_k": dampf}
        f = lambda stand, laeuft=None, **proben: {"stand": stand, "laeuft": laeuft, "proben": proben}
        self.pruefe("probenStand", [
            ("noch nichts", f("offen"), ["offen", "offen"]),
            ("Kaffee läuft, Rauschen am anderen", f("laeuft", "kaffee", kaffee=k(0.0, 0.1)), ["läuft", "offen"]),
            ("Dampf läuft, Kaffee war gut", f("laeuft", "dampf", kaffee=k(2.1, 0.1), dampf=k(0, 0)), ["gemessen", "läuft"]),
            ("bestanden", f("fertig", kaffee=k(2.1, 0.1), dampf=k(0.1, 1.4)), ["geprüft", "geprüft"]),
            ("Kaffeeheizung tot", f("fehler", kaffee=k(0.0, 0.1), dampf=k(0.1, 1.4)), ["ohne Wirkung", "gemessen"]),
            ("Dampfheizung tot", f("fehler", kaffee=k(2.1, 0.1), dampf=k(0.1, 0.0)), ["gemessen", "ohne Wirkung"]),
            ("gekreuzt", f("fehler", kaffee=k(0.1, 2.1), dampf=k(1.4, 0.1)), ["falsch", "falsch"]),
            ("nach dem Neuladen", f("fehler", dampf=k(0.1, 1.4)), ["offen", "gemessen"]),
        ])

    def test_abbruch_zeigt_keine_alten_werte(self):
        """Fehlt „werte“ nach dem Fehlschlag, wurde nicht zu Ende gemessen: Die gemerkten Karten fallen weg."""
        q = (WEB / "seiten/platine_einrichtung.js").read_text(encoding="utf-8")
        self.assertRegex(q, r'\["offen", "fehler"\]\.includes\(schritt\("zuordnung"\)\?\.stand\)\) probe = \{\}')


class Ausgeglichen(unittest.TestCase):
    def test_satz_der_firmware_wird_erkannt(self):
        """Ein ausgeglichenes Bit heißt: noch einmal aufspielen. Das darf nicht hinter ⓘ verschwinden."""
        c = (WURZEL / "firmware/n/components/n_cnp/n_cnp_lauf.c").read_text(encoding="utf-8")
        satz = re.search(r'schwach \? "([^"]+)"', c).group(1)
        self.assertEqual([True, False, False], rechne("ausgeglichen", ["Version 1.0 ist im Chip, Byte für Byte geprüft." + satz, "Version 1.0 ist im Chip, Byte für Byte geprüft.", None]))


# Die echte Seite in node: nur app.js, ui.js und platine.js sind ersetzt. Ein Tipp auf einen gesperrten Knopf kommt trotzdem an,
# damit sich zeigt, dass die Seite selbst prüft und nicht nur „disabled“ setzt.
ATTRAPPEN = {
    "app.js": "export const esc = s => String(s ?? ''); export const setHTML = (el, h) => { el.innerHTML = h; }; export const toast = () => {};",
    "ui.js": "export const mitInfo = t => t;",
    "platine.js": "export const P = { getrennt: true, software: null, fehlt: false }; export const platineApi = async (m) => m === 'GET' ? globalThis.CHIP : {};"
                  "export const platineLaden = async () => {}; export const takten = f => { globalThis.LADEN = f; return { gleich() {}, aus() {} }; };",
}
SPIEL = """
const lager = new Map(Object.entries(START));
globalThis.sessionStorage = { getItem: k => lager.get(k) ?? null, setItem: (k, v) => lager.set(k, v) };
globalThis.document = { body: { classList: { toggle() {}, remove() {} } } };
globalThis.window = { scrollTo() {} };
const seite = (await import("./seiten/platine_aufspielen.js")).default();
const tun = {}, el = { innerHTML: "", addEventListener: (a, f) => { tun[a] = f; }, querySelector: () => null };
seite.aufbauen(el);
if (CHIP) {
  const { P } = await import("./platine.js");
  globalThis.CHIP = CHIP; P.getrennt = false; P.software = { modus: "unbekannt", cnp: { eingebaut: true, moeglich: true }, lauf: {} };
  await globalThis.LADEN();
}
const tipp = (t, i) => tun.click({ target: { closest: s => s === "[data-t]" ? { dataset: { t, i } } : null } });
const bild = () => ({ merk: JSON.parse(lager.get("r58.cnp") || "{}"), html: el.innerHTML,
  titel: (el.innerHTML.match(/class="hp-titel">([^<]*)/) || [])[1],
  weiter: /data-t="weiter" *>/.test(el.innerHTML), haken: (el.innerHTML.match(/aria-checked="true"/g) || []).length });
const aus = [];
for (const [t, i] of TIPPS) { if (t) tipp(t, i); aus.push(bild()); }
seite.abbauen();
console.log(JSON.stringify(aus));
"""


def spiele(tipps, merk=None, chip=None):
    """Tippt die Folge [(data-t, data-i)] auf die Seite und gibt nach jedem Tipp den Stand zurück."""
    with tempfile.TemporaryDirectory() as d:
        z = pathlib.Path(d)
        (z / "seiten").mkdir()
        for n in ("platine_stand.js", "platine_teile.js", "platine_bilder.js", "seiten/platine_aufspielen.js", "sprache.js", "einheiten.js"):
            (z / n).write_text((WEB / n).read_text(encoding="utf-8"), encoding="utf-8")
        for n, q in ATTRAPPEN.items():
            (z / n).write_text(q, encoding="utf-8")
        (z / "package.json").write_text('{"type": "module"}')
        start = {"r58.cnp": json.dumps(merk)} if merk else {}
        (z / "spiel.js").write_text(f"const START = {json.dumps(start)}, TIPPS = {json.dumps(tipps)}, CHIP = {json.dumps(chip)};\n{SPIEL}", encoding="utf-8")
        r = subprocess.run(["node", str(z / "spiel.js")], capture_output=True, text=True, timeout=30)
        if r.returncode:
            raise AssertionError(r.stderr)
        return json.loads(r.stdout)


class Messen(unittest.TestCase):
    """Vertauschte Drähte am CNP-Kabel können den Chip zerstören: Erst fünfmal messen, dann Brücke, dann USB."""
    ZUM_MESSEN = [("anleitung-start", None), ("weiter", None), ("weiter", None), ("weiter", None)]
    ALLE = [("haken", str(i)) for i in range(5)]

    def test_reihenfolge(self):
        r = spiele(self.ZUM_MESSEN + self.ALLE + [("weiter", None)] * 4)
        titel = [x["titel"] for x in r[:4]] + [x["titel"] for x in r[-4:]]
        self.assertEqual(["Netzstecker ziehen", "Alle Stecker abziehen", "Drei Drähte an CNP", "Fünfmal messen",
                          "Brücke von GND auf 10", "Piept es?", "USB einstecken"], titel[:7])
        self.assertEqual("bruecke", r[-1]["merk"]["wo"])
        for t in ("3V3 ↔ CN4 Pin 1", "GND ↔ CN4 Pin 4", "10 ↔ Chip-Pin 44", "3V3 ↔ CN4 Pin 4", "5V ↔ CN4 Pin 1"):
            self.assertIn(t, r[3]["html"])
        self.assertEqual(5, r[3]["html"].count('role="checkbox"'))
        self.assertEqual(3, r[3]["html"].count(">piept<"))
        self.assertEqual(2, r[3]["html"].count(">bleibt still<"))

    def test_ohne_alle_fuenf_nicht_weiter(self):
        for fehlt in range(5):
            with self.subTest(fehlt=fehlt):
                vier = [h for i, h in enumerate(self.ALLE) if i != fehlt]
                r = spiele(self.ZUM_MESSEN + vier + [("weiter", None)])
                self.assertFalse(r[-2]["weiter"])
                self.assertEqual(("Fünfmal messen", 4), (r[-1]["titel"], r[-1]["haken"]))
        r = spiele(self.ZUM_MESSEN + self.ALLE)
        self.assertTrue(r[-1]["weiter"])

    def test_haken_verfallen_beim_zurueckgehen(self):
        fertig = self.ZUM_MESSEN + self.ALLE
        for name, zurueck in (("vom Messen", [("zurueck", None), ("weiter", None)]),
                              ("von der Brücke", [("weiter", None), ("zurueck", None)]),
                              ("von Messung 6 und wieder vor", [("weiter", None), ("weiter", None), ("zurueck", None), ("weiter", None)]),
                              ("Drähte neu stecken", [("anleitung", None), ("weiter", None)])):
            with self.subTest(name):
                r = spiele(fertig + zurueck)[-1]
                self.assertEqual(("Fünfmal messen", 0, False), (r["titel"], r["haken"], r["weiter"]))

    def test_alter_merker_kommt_nicht_am_messen_vorbei(self):
        for n in (4, 5, 6):
            with self.subTest(n=n):
                r = spiele([(None, None), ("weiter", None)], {"wo": "hand", "n": n})
                self.assertEqual(["Fünfmal messen"] * 2, [x["titel"] for x in r])
        self.assertEqual("Fünfmal messen", spiele([("bereit", None)])[-1]["titel"])

    def test_haken_halten_ueber_das_neuladen(self):
        merk = spiele(self.ZUM_MESSEN + self.ALLE[:3])[-1]["merk"]
        self.assertEqual(3, spiele([(None, None)], merk)[0]["haken"])

    def test_kontrolle_vor_dem_einbauen(self):
        """Ablauf 4.8: Nach dem Aufspielen erst stromlos, wieder messen, dann den Chip noch einmal ansehen."""
        hin = [("kontrolle", None), ("weiter", None)]
        r = spiele(hin + [("weiter", None)], {"wo": "auftrag"})
        self.assertEqual(["Fünfmal messen"] * 2, [x["titel"] for x in r[-2:]], "ohne Haken bleibt auch die Kontrolle beim Messen")
        r = spiele(hin + self.ALLE + [("weiter", None)] * 4, {"wo": "auftrag"})
        titel = [x["titel"] for x in r[:2]] + [x["titel"] for x in r[-4:-1]]
        self.assertEqual(["USB ab, 10 Sekunden warten", "Fünfmal messen", "Brücke von GND auf 10", "Piept es?", "USB einstecken"], titel)
        self.assertEqual("bruecke", r[-1]["merk"]["wo"])
        self.assertTrue(r[-1]["merk"]["kontrolle"])

    def test_einbauen_nur_nach_bestandener_kontrolle(self):
        mit = {"wo": "chip", "kontrolle": {"wo": "auftrag"}}
        ohne = {"wo": "chip"}
        eigene = chip(software="eigene", gesperrt=False)
        for name, merk, c, da, nicht in (("Kontrolle bestanden", mit, eigene, "abbau", "kontrolle"),
                                         ("eigene ohne Kontrolle", ohne, eigene, "kontrolle", "abbau"),
                                         ("eigene ohne Kontrolle und Schutzprobe", ohne, eigene | {"schutzprobe": "offen"}, "kontrolle", "abbau"),
                                         ("Kontrolle, Chip leer", mit, chip(software="leer", gesperrt=False), "loeschen", "abbau"),
                                         ("Kontrolle, noch Rockets", mit, chip(software="rocket", gesperrt=True), "loeschen", "abbau")):
            with self.subTest(name):
                html = spiele([(None, None)], merk, c)[0]["html"]
                self.assertIn(f'data-t="{da}"', html)
                self.assertNotIn(f'data-t="{nicht}"', html)
                self.assertNotIn("Schutzprobe fehlt", html)

    def test_neues_schreiben_verlangt_neue_kontrolle(self):
        q = (WEB / "seiten/platine_aufspielen.js").read_text(encoding="utf-8")
        self.assertIn('kontrolle: art === "cnp_ansehen" ? merk.kontrolle : undefined', q)

    def test_rueckbau_mit_fuenf_volt(self):
        r = spiele([("weiter", None), ("weiter", None), ("weiter", None), ("haken", "0"), ("haken", "1"), ("weiter", None),
                    ("weiter", None), (None, None)], {"wo": "abbau", "n": 0})
        self.assertEqual(["Litzen an CN4 und Z1", "Litze für 5 V", "Litze für 5 V"], [x["titel"] for x in r[:3]])
        self.assertEqual("Probe am Tisch", r[5]["titel"])
        r = spiele([("weiter", None), ("haken", "0"), ("weiter", None)], {"wo": "abbau", "n": 4})
        self.assertEqual(["5-V-Litze wieder ab", "5-V-Litze wieder ab", "Platine einbauen"], [x["titel"] for x in r])


class Merken(unittest.TestCase):
    def test_nach_den_ausgaengen_beginnt_das_umstecken_neu(self):
        """Eine Merke aus einem früheren Durchgang hielte einen alten Neustart für den Netz-Aus von jetzt."""
        alt = {"umstecken": {"laufzeit_s": 41, "um": 1}, "gesteckt": True}
        code = (f"const m = await import({json.dumps((WEB / 'platine_stand.js').as_uri())});"
                f"console.log(JSON.stringify(['ausgaenge', 'wasser', 'zuordnung'].map(id => m.merkeNach({json.dumps(alt)}, id))));")
        r = subprocess.run(["node", "--input-type=module", "-e", code], capture_output=True, text=True, timeout=30)
        self.assertEqual([{}, alt, alt], json.loads(r.stdout or "null"), r.stderr)

    def test_cnp_zeigt_kein_starten(self):
        """Am Tisch liegen nur 3,3 V an, dort startet der Chip nicht. n_cnp_lauf.c meldet den Schritt nie."""
        q = (WEB / "platine_stand.js").read_text(encoding="utf-8")
        self.assertNotIn("starten", re.search(r"CNP_SCHRITTE = (.*?);", q, re.S).group(1))


class Dateiname(unittest.TestCase):
    def test_kopfzeile_vertraegt_jeden_namen(self):
        """fetch lehnt in Kopfzeilen alles außerhalb von Latin-1 ab, macOS liefert Umlaute zerlegt."""
        r = rechne("dateiname", ["rocket_app.bin", "Rocket für Öl 1.2.bin", "日本.bin", "a\nb.bin", ""])
        self.assertEqual("rocket_app.bin", r[0])
        self.assertEqual("Rocket fuer Oel 1.2.bin", r[1])
        for n in r:
            self.assertRegex(n, r"^[\x20-\x7e]+$")


class Quelltext(unittest.TestCase):
    def test_aufspielen_und_ansehen_nie_von_selbst(self):
        """Die beiden Aufträge an CNP stehen je genau einmal im Quelltext, hinter einem Tipp, nie in einer Schleife oder Wiederholung."""
        q = (WEB / "seiten/platine_aufspielen.js").read_text(encoding="utf-8")
        self.assertEqual(1, len(re.findall(r'"cnp/aufspielen"', q)))
        self.assertEqual(1, len(re.findall(r'"cnp/ansehen"', q)))

    def test_quittieren_sagt_ueberall_was_noch_ansteht(self):
        """„quittiert: false, noch_aktiv: […]“ kommt mit Status 200. Wer es nicht auswertet, meldet nichts oder das Falsche."""
        for seite in ("platine_fehler", "platine_einrichtung"):
            q = (WEB / f"seiten/{seite}.js").read_text(encoding="utf-8")
            self.assertRegex(q, r"import \{[^}]*quittAntwort[^}]*\} from \"../platine_diag.js\"", seite)
            self.assertRegex(q, r"quittAntwort\((r\.)?noch", seite)

    def test_loslassen_zaehlt_auch_nach_dem_neuzeichnen(self):
        """Wird die gehaltene Taste ersetzt, kommt pointerup am Dokument an, nicht mehr unter ihr. Es zählt die gedrückte Taste."""
        q = (WEB / "platine.js").read_text(encoding="utf-8")
        self.assertIn("!knopf?.isConnected", q)
        self.assertRegex(q, r'ENDE = \["pointerup", "pointercancel", "lostpointercapture"\]')
        self.assertRegex(q, r"ENDE\.includes\(art\) \? document : el\)\.addEventListener")

    def test_uebergehen_nur_wo_es_erlaubt_ist(self):
        """fuehler, wasser, ausgaenge und zuordnung haben keinen Knopf „Überspringen“ (API, _regeln)."""
        q = (WEB / "platine_stand.js").read_text(encoding="utf-8")
        frei = set(re.findall(r'"(\w+)"', re.search(r"UEBERSPRINGBAR = \[(.*?)\]", q).group(1)))
        self.assertEqual({"takt", "display", "heizen"}, frei)


if __name__ == "__main__":
    unittest.main()
