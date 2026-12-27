"""Freiwilliges Kennwort der App (firmware/n/main/zugang.c, n_zugang.c). Im Simulator liegt es nur im RAM."""
from __future__ import annotations

import secrets

FREI = ("/api/v1/absicht", "/api/v1/marke", "/api/v1/rezepte", "/api/v1/logbuch", "/api/v1/platine/fehler/quittieren", "/api/v1/wlan/netze")
# POST absicht ist frei, diese Automatiken darin nicht (n_zugang.c nz_absicht_frei)
GESCHUETZT = ("zeitplan_aktiv", "abwesend_bis", "sperre", "bootschutz_zuruecksetzen")
KENNWORT = {"fehler": "Kennwort nötig", "code": "kennwort"}


class Zugang:
    def __init__(self):
        self.wort, self.schluessel, self.falsch = None, "", 0

    def angemeldet(self, cookie: str) -> bool:
        return self.wort is None or f"rocket_zugang={self.schluessel}" in [t.strip() for t in (cookie or "").split(";")]

    def darf(self, methode: str, pfad: str, koerper, cookie: str) -> bool:
        if self.angemeldet(cookie):
            return True
        if methode == "GET":
            return not pfad.startswith("/api/v1/matter")
        if pfad == "/api/v1/muehle":
            return isinstance(koerper, dict) and koerper.get("aktion") == "schalten"
        if pfad == "/api/v1/waage":
            return isinstance(koerper, dict) and koerper.get("aktion") in ("tara", "an", "aus")
        if pfad == "/api/v1/waage/dosis":
            return isinstance(koerper, dict) and koerper.get("aktion") in ("wiegen", "an", "siebtraeger", "siebtraeger_loeschen")
        if pfad == "/api/v1/absicht" and isinstance(koerper, dict) and koerper.get("art") in GESCHUETZT:
            return False
        return pfad in FREI or pfad.startswith(("/api/v1/rezepte/", "/api/v1/logbuch/", "/api/v1/sim"))

    def stand(self, cookie: str) -> dict:
        return {"kennwort": self.wort is not None, "angemeldet": self.angemeldet(cookie)}

    def post(self, k) -> tuple[int, dict, str | None]:
        """Status, Antwort, Cookie-Kopfzeile"""
        k = k if isinstance(k, dict) else {}
        aktion = k.get("aktion")
        if aktion not in ("anmelden", "setzen", "entfernen"):
            return 400, {"fehler": "Unbekannte Aktion", "code": "eingabe"}, None
        neu = k.get("neu") or ""
        if aktion == "setzen" and not 6 <= len(neu.encode()) <= 64:
            return 422, {"fehler": "6 bis 64 Zeichen", "code": "laenge"}, None
        if self.wort is not None and k.get("kennwort") != self.wort:
            self.falsch += 1
            return 403, {"fehler": "Kennwort falsch", "code": "falsch"}, None
        self.falsch = 0
        if aktion == "setzen":
            self.wort, self.schluessel = neu, secrets.token_hex(32)
        elif aktion == "entfernen":
            self.wort, self.schluessel = None, ""
        da = self.wort is not None
        return 200, {"kennwort": da, "angemeldet": True}, f"rocket_zugang={self.schluessel}; Path=/; Max-Age={365 * 86400 if da else 0}; HttpOnly; SameSite=Strict"
