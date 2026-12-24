"""Mühle an der smarten Steckdose: nur die Antworten von GET/POST /api/v1/muehle (firmware/n/main/muehle.c), ohne Netz.
Die Automatik (Regeln muehle.*) rechnet der Kern in C, geprüft in firmware/n/test/muehle_test.c, hier nicht nachgebaut.
Eine Adresse, die auf .99 endet, antwortet nicht, eine auf .98 weist die Zugangsdaten ab: damit lassen sich beide Störungen
ansehen."""
import time

TYPEN = ("meross", "shelly", "tasmota")
FUNDE = [{"typ": "meross", "adresse": "192.0.2.60", "kennung": "a1b2c3", "name": ""},
         {"typ": "shelly", "adresse": "192.0.2.61", "kennung": "9F04D2", "name": "Lampe"},
         {"typ": "shelly", "adresse": "192.0.2.62", "kennung": "C9FAE7", "name": "Mühle"}]
SUCHE_S = 2.0


class Muehle:
    def __init__(self):
        self.leer()
        self.suche_ab = None
        self.funde = []

    def leer(self, typ: str = "meross"):
        self.typ, self.adresse, self.schluessel, self.benutzer, self.passwort = typ, "", "", "", ""
        self.an = False

    def eingerichtet(self) -> bool:
        return bool(self.adresse) and (self.typ != "meross" or bool(self.schluessel))

    def stand(self) -> dict:
        if self.suche_ab is not None and time.monotonic() - self.suche_ab >= SUCHE_S:
            self.suche_ab, self.funde = None, FUNDE
        da = self.eingerichtet()
        falsch = da and self.adresse.endswith(".98")
        erreichbar = da and not falsch and not self.adresse.endswith(".99")
        return {"eingerichtet": da, "erreichbar": erreichbar, "an": self.an if erreichbar else None,
                "anzeige": 0 if not da else 3 if not erreichbar else 2 if self.an else 1,
                "typ": self.typ, "adresse": self.adresse, "schluessel_da": bool(self.schluessel),
                "passwort_da": bool(self.passwort), "schluessel_falsch": falsch, "sucht": self.suche_ab is not None,
                "stapel_frei": None,
                "gefunden": [dict(f, gemerkt=f["typ"] == self.typ and f["adresse"] == self.adresse) for f in self.funde]}

    def post(self, k) -> tuple[int, dict]:
        def nein(status, text, code):
            return status, {"fehler": text, "code": code}
        k = k if isinstance(k, dict) else {}
        aktion = k.get("aktion")
        if aktion == "schalten":
            if not isinstance(k.get("an"), bool):
                return nein(400, "„an“ fehlt", "eingabe")
            if not self.eingerichtet():
                return nein(409, "Keine Steckdose eingerichtet", "nicht_eingerichtet")
            self.an = k["an"]
            return 202, {"ok": True}
        if aktion == "einrichten":
            typ = k.get("typ", self.typ)
            if typ not in TYPEN:
                return nein(422, "Eingabe ungültig", "typ")
            adresse = k.get("adresse")
            if adresse is not None:
                teile = str(adresse).split(".")
                if adresse and (len(teile) != 4 or not all(t.isdigit() and int(t) < 256 for t in teile) or teile[0] != "192"):
                    return nein(422, "Keine Adresse im eigenen Netz", "adresse")
            if typ != self.typ:
                self.leer(typ)
            if adresse is not None and adresse != self.adresse:   # andere Adresse: Zugangsdaten sind weg
                self.adresse, self.schluessel, self.benutzer, self.passwort = adresse, "", "", ""
            self.schluessel = k.get("schluessel") or self.schluessel
            self.benutzer = k.get("benutzer", self.benutzer)
            self.passwort = k.get("passwort", self.passwort)
            return 200, self.stand()
        if aktion == "suchen":
            self.suche_ab, self.funde = time.monotonic(), []
            return 202, {"ok": True}
        if aktion == "entfernen":
            self.leer()
            self.suche_ab, self.funde = None, []
            return 200, self.stand()
        return nein(400, "Unbekannte Aktion", "eingabe")
