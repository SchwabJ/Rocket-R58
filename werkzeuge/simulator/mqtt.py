"""MQTT: nur die Antworten von GET/POST /api/v1/mqtt (firmware/n/main/mqtt_n.c), ohne Server. Ein Server auf .99 antwortet nicht.
Themen und Nachrichten rechnet der Kern in C, geprüft in firmware/n/test/mqtt_test.c."""


class Mqtt:
    def __init__(self):
        self.leer()

    def leer(self):
        self.k = {"server": "", "port": 0, "tls": False, "benutzer": "", "basis": "rocket_a1b2c3", "praefix": "homeassistant", "discovery": True, "name": "Rocket R58"}
        self.passwort = ""

    def stand(self) -> dict:
        da = bool(self.k["server"])
        stumm = da and self.k["server"].endswith(".99")
        return {"eingerichtet": da, "verbunden": da and not stumm, **self.k, "port": self.k["port"] or (8883 if self.k["tls"] else 1883),
                "passwort_da": bool(self.passwort), "kennung": "a1b2c3", "fehler": "Server antwortet nicht" if stumm else None, "stapel_frei": None, "stapel_client_frei": None}

    def post(self, k) -> tuple[int, dict]:
        k = k if isinstance(k, dict) else {}
        if k.get("aktion") == "entfernen":
            self.leer()
            return 200, self.stand()
        if k.get("aktion") != "einrichten":
            return 400, {"fehler": "Unbekannte Aktion", "code": "eingabe"}
        neu = {f: k.get(f, w) for f, w in self.k.items()}
        if not neu["server"] or " " in neu["server"]:
            return 422, {"fehler": "Eingabe ungültig", "code": "server"}
        if not isinstance(neu["port"], int) or not 0 <= neu["port"] <= 65535:
            return 422, {"fehler": "Eingabe ungültig", "code": "port"}
        if any(neu[f] != self.k[f] for f in ("server", "port", "tls")):
            self.passwort = ""
        self.passwort = k.get("passwort") or self.passwort
        if not neu["benutzer"]:
            self.passwort = ""
        self.k = neu
        return 200, self.stand()
