"""Mühle an der smarten Steckdose: nur die Antworten von GET/POST /api/v1/muehle (firmware/n/main/muehle.c), ohne Netz.
Die Automatik (Regeln muehle.*) rechnet der Kern in C, geprüft in firmware/n/test/muehle_test.c, hier nicht nachgebaut.
Eine Adresse, die auf .99 endet, antwortet nicht, eine auf .98 weist die Zugangsdaten ab: damit lassen sich beide Störungen
ansehen.
Die Meross-Dosen darin antworten wie die echten ohne richtige Unterschrift gar nicht und haben deshalb keinen Namen.
Anlernen: dieselben Zustände wie am Gerät, in Sekunden statt Minuten. Während „dort“ antwortet der Simulator gar nicht
(fort), wie der ESP im Netz der Steckdose. Nur hier gibt es die Aktion „sim_anlernen“ {"netze": […], "ergebnis": Code}.
Matter: Koppeln wie am Gerät, in Sekunden. Codes, die mit 1 beginnen, findet er nicht, mit 2 lehnt die Dose ab, bei 3 hat sie keinen
Platz mehr, bei 4 fehlt dem ESP Speicher."""
from __future__ import annotations

import time

TYPEN = ("meross", "shelly", "tasmota")                              # einrichten; Matter geht nur über „koppeln“
MATTER_S = (("sucht", 1.2), ("prueft", 0.8), ("traegt_ein", 1.0), ("verbindet", 1.0))
MATTER_FEHLER = {"1": "nicht_gefunden", "2": "abgelehnt", "3": "voll"}
FUNDE = [{"typ": "meross", "adresse": "192.0.2.60", "kennung": "a1b2c3", "name": ""},
         {"typ": "meross", "adresse": "192.0.2.63", "kennung": "d4e5f6", "name": ""},
         {"typ": "shelly", "adresse": "192.0.2.61", "kennung": "9F04D2", "name": "Lampe"},
         {"typ": "shelly", "adresse": "192.0.2.62", "kennung": "C9FAE7", "name": "Mühle"}]
SUCHE_S = 2.0
ANLERN_NETZE = ["Meross_SW_C3D4"]
ANLERN_S = {"sucht": 1.2, "gleich": 2.0, "dort": 4.0, "findet": 2.5}
ANLERN_REST = {"sucht": 20, "gleich": 95, "dort": 90, "findet": 150}
ANLERN_SPAET = ("nicht_gefunden", "wieder_offen", "schluessel")      # diese Fehler kommen erst zurück im Heimnetz



class Muehle:
    def __init__(self):
        self.leer()
        self.suche_ab = None
        self.funde = []
        self.anl = {"zustand": "aus", "fehler": None, "netze": [], "vorgemerkt": False, "art": ""}
        self.anl_ab, self.anl_netze, self.anl_ergebnis = 0.0, ANLERN_NETZE, None

        self.mt_ab, self.mt_code, self.mt_fehler, self.mt_messung = None, "", None, None

    def matter_takt(self) -> str | None:
        """Schritt der laufenden Kopplung, None = keine"""
        if self.mt_ab is None:
            return None
        t, ende = time.monotonic() - self.mt_ab, MATTER_FEHLER.get(self.mt_code[:1])
        for schritt, dauer in MATTER_S:
            if t < dauer:
                return schritt
            t -= dauer
            if ende and (schritt == "sucht") == (ende == "nicht_gefunden"):
                self.mt_ab, self.mt_code, self.mt_fehler = None, "", ende
                return None
        self.mt_ab, self.mt_code = None, ""
        self.leer("matter")
        self.name, self.gekoppelt = "Tapo P110M", True
        self.mt_messung = {"frei_vorher": 78000, "block_vorher": 31000, "frei_tiefstwert": 52000, "stapel_frei": 3200}
        return None

    def matter_stand(self) -> dict:
        schritt = self.matter_takt()
        return {"laeuft": schritt is not None, "schritt": schritt, "fehler": self.mt_fehler, "messung": self.mt_messung}

    def anlernen_takt(self):
        """Eine Phase nach der anderen, auch wenn dazwischen niemand gefragt hat"""
        a = self.anl
        while a["zustand"] in ANLERN_S and time.monotonic() - self.anl_ab >= ANLERN_S[a["zustand"]]:
            self.anl_ab += ANLERN_S[a["zustand"]]
            z, e = a["zustand"], self.anl_ergebnis
            if z == "sucht" and not self.anl_ziel:
                a.update(zustand="fehler", fehler="keine_dose")
            elif z == "sucht" and len(self.anl_ziel) > 1:
                a.update(zustand="wahl", netze=self.anl_ziel)
            elif z == "sucht":
                a["zustand"] = "gleich"
            elif z == "gleich":
                a["zustand"] = "dort"
            elif z == "dort" and e and e not in ANLERN_SPAET:
                a.update(zustand="fehler", fehler=e)
            elif z == "dort":
                a.update(zustand="findet", vorgemerkt=True, art="mss210")
            elif e:
                a.update(zustand="fehler", fehler=e)
            else:
                a.update(zustand="fertig", vorgemerkt=False)
                self.leer()
                self.adresse, self.schluessel = "192.0.2.63", "neuerSchluesselVomEsp"

    def fort(self) -> bool:
        self.anlernen_takt()
        return self.anl["zustand"] == "dort"

    def anlernen_stand(self) -> dict:
        self.anlernen_takt()
        z = self.anl["zustand"]
        return dict(self.anl, rest_s=max(1, int(ANLERN_REST[z] - (time.monotonic() - self.anl_ab))) if z in ANLERN_REST else 0)

    def fund(self, f: dict) -> dict:
        gemerkt = f["typ"] == self.typ and f["adresse"] == self.adresse
        return dict(f, gemerkt=gemerkt, name=f["name"] or (self.name if gemerkt else ""))

    def leer(self, typ: str = "meross"):
        self.typ, self.adresse, self.schluessel, self.benutzer, self.passwort = typ, "", "", "", ""
        self.name = ""
        self.gekoppelt = False
        self.an = False

    def eingerichtet(self) -> bool:
        if self.typ == "matter":
            return self.gekoppelt
        return bool(self.adresse) and (self.typ != "meross" or bool(self.schluessel))

    def stand(self) -> dict:
        self.anlernen_takt()
        matter = self.matter_stand()
        if self.suche_ab is not None and time.monotonic() - self.suche_ab >= SUCHE_S:
            self.suche_ab, self.funde = None, FUNDE
        da = self.eingerichtet()
        falsch = da and self.adresse.endswith(".98")
        erreichbar = da and not falsch and not self.adresse.endswith(".99")
        return {"eingerichtet": da, "erreichbar": erreichbar, "an": self.an if erreichbar else None,
                "anzeige": 0 if not da else 3 if not erreichbar else 2 if self.an else 1,
                "typ": self.typ, "adresse": self.adresse, "name": self.name, "schluessel_da": bool(self.schluessel),
                "passwort_da": bool(self.passwort), "schluessel_falsch": falsch, "sucht": self.suche_ab is not None,
                "stapel_frei": None, "matter": matter,
                "gefunden": [self.fund(f) for f in self.funde], "anlernen": self.anlernen_stand()}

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
                self.name = ""
            self.schluessel = k.get("schluessel") or self.schluessel
            self.benutzer = k.get("benutzer", self.benutzer)
            self.passwort = k.get("passwort", self.passwort)
            return 200, self.stand()
        if aktion == "koppeln":
            code = k.get("code")
            if not isinstance(code, str) or not code or len(code) != 11 or not code.isdigit():
                return nein(422, "Der Kopplungscode stimmt nicht", "code")
            if self.matter_takt() or self.anlernen_stand()["zustand"] in ANLERN_S:
                return nein(409, "Es läuft schon eine Kopplung", "laeuft")
            if self.typ == "matter" and self.eingerichtet():
                return nein(409, "Erst die eingerichtete Steckdose entfernen", "schon")
            if code[0] == "4":
                return nein(503, "Kein Speicher", "speicher")
            self.mt_ab, self.mt_code, self.mt_fehler, self.mt_messung = time.monotonic(), code, None, None
            return 202, {"ok": True}
        if aktion == "koppeln_abbrechen":
            self.mt_ab, self.mt_code, self.mt_fehler = None, "", None
            return 202, {"ok": True}
        if aktion == "suchen":
            self.suche_ab = time.monotonic()   # bekannte Treffer bleiben stehen
            return 202, {"ok": True}
        if aktion == "sim_anlernen":
            self.anl_netze, self.anl_ergebnis = k.get("netze", ANLERN_NETZE), k.get("ergebnis")
            return 202, {"ok": True}
        if aktion in ("anlernen", "anlernen_suchen"):
            netz = k.get("netz")
            if self.anlernen_stand()["zustand"] in ANLERN_S:
                return nein(409, "Das Anlernen läuft schon", "laeuft")
            if aktion == "anlernen_suchen" and not self.anl["vorgemerkt"]:
                return nein(409, "Keine angelernte Steckdose vorgemerkt", "nichts")
            if netz is not None and (not isinstance(netz, str) or not netz.startswith("Meross_") or not 7 < len(netz) < 33):
                return nein(422, "Der Name beginnt mit Meross_", "eingabe")
            self.anl_ziel = [netz] if netz else list(self.anl_netze)
            self.anl.update(zustand="sucht" if aktion == "anlernen" else "findet", fehler=None, netze=[], art="")
            self.anl_ab = time.monotonic()
            return 202, {"ok": True}
        if aktion == "anlernen_abbrechen":
            if self.anlernen_stand()["zustand"] not in ("dort", "findet"):
                self.anl.update(zustand="aus", fehler=None, netze=[])
            return 202, {"ok": True}
        if aktion == "entfernen":
            self.leer()
            self.suche_ab = self.mt_ab = self.mt_fehler = None
            self.anl.update(zustand="aus", fehler=None, netze=[], vorgemerkt=False)
            return 200, self.stand()
        return nein(400, "Unbekannte Aktion", "eingabe")
