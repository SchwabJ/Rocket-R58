#!/usr/bin/env python3
"""Nachbildung von /api/v1/platine/… (eigene Software auf der Originalplatine): Update über CN4, Aufspielen über CNP, Diagnose,
Fehler, Service, Takt und Einrichtung.

Maßgeblich für Felder und Typen ist docs/plans/2026-12-22-api-platine.json (geprüft in tests/test_platine_api.py). Was /regel
schon weiß (Zustand, Temperaturen, Ausgänge, Fehler, takt_korrektur, Version), kommt aus derselben Regel, damit sich beide Wege
nie widersprechen. Die Lagen (LAGEN) stellt man über --lage, POST /api/v1/sim {"aktion": "lage", …} oder die Seite /sim.

    python3 werkzeuge/simulator/platine_api.py rocket_app.bin 1.2      schreibt ein gültiges Beispielabbild zum Hochladen
"""
from __future__ import annotations

import importlib.util
import re
import struct
import sys
import time
import zlib
from pathlib import Path

from regel import WURZEL, Z, Fehler

BESTAETIGUNG = "ENDGÜLTIG LÖSCHEN"
CHIP = "3F2A91C07B5D0E11"
LADER = 1                      # Version des Laders
MITGELIEFERT = "1.1"           # Abbild, das in der ESP-Software steckt

# Kopf des Programms (hal_konst.h, HAL_K_*): Kennung, CRC-32 ab Byte 8, Länge, Version, Start, Aufbau
KOPF = 0x8000
KENNUNG = b"R58H"
GROESSE_MAX = 0xF800 - KOPF
KOPF_LEN = 40

URSACHE = {1: "Netz eingeschaltet", 2: "Reset-Anschluss", 3: "Watchdog oder Störung", 4: "Neustart auf Befehl", 5: "Unterspannung"}

# Name in der API -> Bit in rr_ausgang_t
AUSGANG = {"ssr_kaffee": 4, "ssr_dampf": 5, "pumpe": 0, "ventil_kessel": 1, "ventil_netz": 2}
PRUEFEN = ("pumpe", "ventil_kessel", "ventil_netz")          # im Schritt „Ausgänge“; die Heizungen prüft der Schritt danach
HEIZ_MAX_C = 90.0              # Heizungen im Service nur darunter und mit nasser Kesselsonde (Gesamtplan, „Zuordnungsprobe“)

SCHRITTE = [("verbindung", "Verbindung zur Platine"), ("takt", "Takt abgleichen"), ("display", "Display"),
            ("fuehler", "Temperaturfühler"), ("wasser", "Tank, Sonde und Hebel"), ("ausgaenge", "Ausgänge"),
            ("zuordnung", "Heizungen zuordnen"), ("heizen", "Erstes Aufheizen")]
SCHRITT_IDS = [s for s, _ in SCHRITTE]
PFLICHT = ("fuehler", "wasser", "ausgaenge", "zuordnung")   # nicht zu überspringen; erst alle vier geben das Heizen frei
TAKT_GUT = 5                   # bis zu dieser Abweichung in Promille gilt der Takt als gut (Annahme, n_takt nennt keine Grenze)
KESSEL = {"kaffee": "Kaffee", "dampf": "Dampf"}

# Zuordnungsprobe: je Heizung 10 s heizen, dann nachsehen, welcher Fühler gestiegen ist (Zeiten hier gekürzt)
PROBE_HEIZEN_S, PROBE_WARTEN_S = 10.0, 5.0
PROBE_K = {"kaffee": 2.1, "dampf": 1.4}                      # Anstieg nach Heizen und Warten, wenn alles stimmt
PROBE_TEXT = {"richtig": None,                               # wie zuordnung_text in n_api_platine.c
              "vertauscht": "Fühler oder Heizungen sind vertauscht. Netzstecker ziehen und entweder CN1 mit CN2 oder CN7 mit CN8 tauschen, nicht beides",
              "kaffee_tot": "Heizung Kaffee ohne Wirkung. Stecker CN8, SSR und Sicherheitsthermostat prüfen",
              "dampf_tot": "Heizung Dampf ohne Wirkung. Stecker CN7, SSR und Sicherheitsthermostat prüfen"}

# Abläufe: Schritt, Dauer in s, Text. Die Prozente laufen über den ganzen Ablauf.
ABLAUF = {
    "update": [("vorbereiten", 1.0, "Software wird geprüft"), ("einstieg", 2.0, "Platine wechselt in den Lader"),
               ("loeschen", 1.5, "Altes Programm wird gelöscht"), ("schreiben", 8.0, "Programm wird übertragen"),
               ("pruefen", 1.0, "Programm wird geprüft"), ("starten", 2.0, "Neue Software startet")],
    "cnp_ansehen": [("einstieg", 1.5, "Chip wird gesucht"), ("bruecke", 8.0, "Jetzt die Drahtbrücke zwischen GND und GP10 ziehen"), ("pruefen", 1.0, "Chip wird gelesen")],
    "cnp_aufspielen": [("vorbereiten", 1.5, "Software wird geprüft"), ("einstieg", 1.0, "Chip wird angehalten"),
                       ("loeschen", 1.5, "Chip wird gelöscht"), ("schreiben", 6.0, "Software wird aufgespielt"),
                       ("pruefen", 2.5, "Chip wird geprüft")],
}
# „bruecke“ ist nach außen kein eigener Schritt: Der Lauf steht in „einstieg“, GET platine/cnp meldet bruecke_ziehen
OHNE_WLAN = ("einstieg", "loeschen", "schreiben", "pruefen")   # beim Aufspielen über CNP antwortet der ESP hier nicht

# Lagen für Startparameter, POST /api/v1/sim und die Seite /sim: Name -> (Gruppe, Text, Wert)
LAGEN = {
    "eigen": ("Platine", "Eigene Software läuft", None),
    "original": ("Platine", "Rockets Software läuft", None),
    "lader": ("Platine", "Platine steht im Lader", None),
    "lader_ganz": ("Platine", "Platine steht im Lader, das Programm ist noch da", None),
    "leitung_weg": ("Platine", "Leitung weg", None),
    "aktuell": ("Update", "Neueste Version läuft schon", None),
    "update_gelingt": ("Update", "Nächstes Update gelingt", None),
    "update_bricht_ab": ("Update", "Nächstes Update bricht ab", None),
    "einschalten": ("Update", "Maschine aus- und wieder einschalten (stumme Platine)", None),
    "update_laeuft": ("Update", "Update steht bei der Hälfte", None),
    "cnp_strom": ("CNP", "Maschine liefert Strom", None),
    "cnp_nicht_da": ("CNP", "Am Tisch, nichts angeschlossen", None),
    "cnp_gesperrt": ("CNP", "Am Tisch, Chip mit Rockets Software", None),
    "cnp_leer": ("CNP", "Am Tisch, leerer Chip", None),
    "cnp_eigene": ("CNP", "Am Tisch, Chip mit eigener Software", None),
    "schutz_offen": ("CNP", "Schutzprobe fehlt", None),
    "schutz_anderer": ("CNP", "Schutzprobe galt einem anderen Chip", None),
    "schutz_gut": ("CNP", "Schutzprobe bestanden", None),
    "cnp_gelingt": ("CNP", "Nächstes Aufspielen gelingt", None),
    "cnp_ausgeglichen": ("CNP", "Nächstes Aufspielen gelingt, der Chip gleicht ein Bit aus", None),
    "cnp_bricht_ab": ("CNP", "Nächstes Aufspielen bricht ab", None),
    "cnp_esp_neustart": ("CNP", "Nächstes Aufspielen: ESP startet mittendrin neu", None),
    "cnp_laeuft": ("CNP", "Aufspielen steht bei der Hälfte", None),
    "display_da": ("Display und Takt", "Display antwortet", None),
    "display_stumm": ("Display und Takt", "Display stumm", None),
    "takt_gut": ("Display und Takt", "Takt passt", None),
    "takt_daneben": ("Display und Takt", "Takt 2,4 % daneben", None),
    "takt_misst": ("Display und Takt", "Takt wird noch gemessen", None),
    "standby": ("Zustand", "Standby", None),
    "bereit": ("Zustand", "Bereit", None),
    "service": ("Zustand", "Service an", None),
    "pause_dampf": ("Zustand", "Dampfheizung pausiert (Fühlerkontrolle)", None),
    "pause_kaffee": ("Zustand", "Kaffeeheizung pausiert (Fühlerkontrolle)", None),
    "pause_aus": ("Zustand", "Pause vorbei", None),
    "fehler": ("Fehler", "Fehler auslösen", "nr"),
    "fehler_weg": ("Fehler", "Ursache behoben, noch zu quittieren", None),
    "fehler_aus": ("Fehler", "Alle Fehler löschen", None),
    "einrichtung": ("Einrichtung", "Einrichtung ab Schritt", "schritt"),
    "eingerichtet": ("Einrichtung", "Einrichtung abgeschlossen", None),
    "zuordnung_richtig": ("Zuordnung", "Probe findet alles richtig", None),
    "zuordnung_vertauscht": ("Zuordnung", "Heizungen vertauscht", None),
    "zuordnung_tut_nichts": ("Zuordnung", "Dampfheizung tut nichts", None),
    "zuordnung_kaffee_tut_nichts": ("Zuordnung", "Kaffeeheizung tut nichts", None),
    "zuordnung_zu_heiss": ("Zuordnung", "Kessel zu heiß für die Probe", None),
}


# ------------------------------------------------------------------ Abbild
def _version_zahl(v: str) -> int:
    a, b = v.split(".")
    return int(a) << 8 | int(b)


def abbild_bauen(version: str, groesse: int = 29184) -> bytes:
    """Gültiges Beispielabbild (Bytes ab 0x8000 samt Kopf). Der Inhalt ist kein lauffähiges Programm."""
    v = _version_zahl(version)
    kopf = struct.pack(">HHHH", groesse, v, KOPF + KOPF_LEN, 1)
    rest = kopf + bytes((i * 7 + v) & 0xFF for i in range(groesse - 16))
    return KENNUNG + struct.pack(">I", zlib.crc32(rest)) + rest


def abbild_lesen(roh: bytes) -> dict:
    """Prüft ein Abbild wie der ESP vor dem Übertragen. Fehler 422 mit Grund auf Deutsch."""
    def nein(text):
        raise Fehler(422, text, "abbild")
    if len(roh) < KOPF_LEN or roh[:4] != KENNUNG:
        nein("Das ist keine Software für die Originalplatine")
    crc, laenge, version, start, aufbau = struct.unpack(">IHHHH", roh[4:16])
    if len(roh) > GROESSE_MAX:
        nein(f"Datei zu groß: {len(roh)} von höchstens {GROESSE_MAX} Byte")
    if aufbau != 1 or laenge % 4 or laenge != len(roh) or not KOPF + KOPF_LEN <= start < KOPF + laenge:
        nein("Datei unvollständig oder falscher Aufbau")
    if zlib.crc32(roh[8:]) != crc:
        nein("Datei beschädigt, die Prüfsumme stimmt nicht")
    return {"version": f"{version >> 8}.{version & 255}", "crc": f"{crc:08X}", "bytes": len(roh)}


# ------------------------------------------------------------------ Fehlertexte
HEISS = ((10, "Fehler F10: SSR Kaffeekessel klebt. Netzstecker ziehen"),
         (11, "Fehler F11: SSR Dampfkessel klebt. Netzstecker ziehen"),
         (4, "Fehler F04: Kaffeekessel zu heiß. Erst beheben und quittieren"),
         (5, "Fehler F05: Dampfkessel zu heiß. Erst beheben und quittieren"))


def fehler_texte() -> dict:
    """Texte aus n_fehler_hilfe.c, derselben Tabelle wie im ESP: {Gruppe: {Nummer: Eintrag}}, nur was auf dieser Platine vorkommt."""
    pfad = WURZEL / "firmware/gemeinsam/werkzeuge/handbuch_bauen.py"
    spec = importlib.util.spec_from_file_location("handbuch_bauen", pfad)
    hb = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(hb)
    aus: dict = {"NFH_KERN": {}, "NFH_GRUND": {}, "NFH_ESP": {}}
    for e in hb.fehler_hilfe():
        if e["moeglich"]:
            aus[e["gruppe"]][e["nr"]] = {k: e[k] for k in ("name", "bedeutung", "folge", "ursachen", "pruefen", "quittierbar", "werte")}
    return aus


# Anlernen: Messwerte und Reglerwerte wie an der Maschine, Schritte mit ihrem Ende in Sekunden
LERN_WERTE = {"kaffee": ({"tempo": 0.59, "verzug_s": 8.0, "halten_prozent": 10.4}, (13500, 270, 60000)),
              "dampf": ({"tempo": 0.42, "verzug_s": 4.0, "halten_prozent": 6.2}, (35000, 900, 84000))}
MINI_DAUER_S = 330.0
LERN_SCHRITTE = [(40, "ruhe"), (300, "messen"), (310, "rechnen"), (320, "eintragen"), (500, "pruefen")]


def _zahl(x, n=1):
    return f"{x:.{n}f}".replace(".", ",").replace("-", "−")


class PlatineApi:
    def __init__(self, kern):
        self.kern = kern
        texte = fehler_texte()
        self.texte = {**texte["NFH_KERN"], **texte["NFH_ESP"]}
        self.gruende = {n: x["name"] for n, x in texte["NFH_GRUND"].items()}
        self.mitgeliefert = abbild_bauen(MITGELIEFERT)
        self.datei = None                  # (name, bytes)
        self.lader_ganz = False            # im Lader liegt noch ein vollständiges Programm
        self.lauf = None                   # laufender oder letzter Ablauf, siehe _starten; bleibt nach fertig/fehler stehen
        self.letztes = None
        self.update_ausgang = "gelingt"    # gelingt | bricht_ab | haelt
        self.cnp_ausgang = "gelingt"       # dazu esp_neustart
        self.tisch = False                 # True = Platine liegt am Tisch, Netzstecker gezogen
        self.chip = "rocket"               # was an CNP hängt: None, rocket, eigene, leer, unlesbar
        self.cnp = self._cnp_leer()
        self.schutzprobe = "gut"           # setzt sonst jemand von außen: offen | gut | anderer_chip
        self.display_da = True
        self.display_rahmen = 45678
        self.takt_roh = 3                  # Abweichung des Chips ohne Korrektur in Promille
        self.takt_wirkt = 0                # takt_korrektur, die beim letzten Start galt
        self.takt_seit = -600.0            # Laufzeit der Regel, seit der gemessen wird
        self.verlauf: list = []
        self.zaehler: dict = {}            # Fehler -> [zuletzt, anzahl]
        self.masken = (set(), set())       # aktive und verriegelte Fehler beim letzten Takt
        self.esp_fehler: set = set()       # von Hand gestellte Fehler, die nur der ESP sieht
        self.reset = {"ursache": 1, "grund": 0, "zahl": 0}
        self.neustarts = 0                 # so viele Neustarts der Regel sind schon berücksichtigt
        self.schritte = {s: "fertig" for s in SCHRITT_IDS}
        self.geschaltet: set = set()
        self.zuordnung = "richtig"         # richtig | vertauscht | dampf_tot | kaffee_tot
        self.probe = None                  # laufende oder letzte Zuordnungsprobe: {heizung, t, werte, fehler}
        self.mini = {"version": 2, "laeuft": False, "prozent": 0, "wiederholt": 0, "pause_ms": 0, "kern_ms": 0, "ergebnis": None}   # Update des kleinen Displays (n_mini.c)
        self.mini_s = 0.0
        self.lern_auto = True
        self.lern = None                   # laufendes Anlernen: {offen: [ids], kessel, t}
        self.lern_kessel = {i: {"stand": "keine", "grund": None, "modell": None, "alt": None, "wartet": None, "aufheizen_gelernt": 0} for i in LERN_WERTE}
        r = self.regel
        r.firmware = "1.0"
        r.bild_crc = int(abbild_lesen(abbild_bauen("1.0"))["crc"], 16)

    @property
    def regel(self):
        return self.kern.platine_regel

    @property
    def zeit(self) -> int:
        return int(self.kern.ms / 1000)

    def _verbunden(self) -> bool:
        return self.kern.platine == "eigen" and not self.tisch and not self._laeuft("update")

    def _lage(self) -> str:
        if self.tisch:
            return "still"
        return "update" if self._laeuft("update") else {"lader": "lader", "nichts": "still"}.get(self.kern.platine, "ok")

    def zustand_text(self) -> str | None:
        """maschine.zustand aus dem STATUS der Hauptplatine. Danach entscheidet der ESP auch, welche Absicht gerade geht."""
        if self._lage() != "ok":
            return "aus"
        return {0: "start", 1: "start", 3: "standby", 5: "aufheizen", 6: "bereit", 7: "bezug", 10: "eco", 12: "fehler"}.get(self.regel.zustand)

    def zustand_angleichen(self, basis: dict) -> None:
        """Wie der ESP (nrk_schritt, n_logik): Werte und Zustand kommen vom STATUS der Hauptplatine, ohne STATUS gibt es keine."""
        lage = self._lage()
        d = basis["regel"]
        d["leitung"] = lage
        werte = dict(basis["werte"])
        def setze(name, wert):
            werte[name] = {**werte.get(name, {}), "wert": wert, "status": "belegt"}
        if lage != "ok":
            basis["verbindung"] = {**basis["verbindung"], "maschine": "still"}
            setze("maschine.zustand", "aus")
            setze("fehler.nummer", None)
            for k in ("kaffee", "dampf"):
                setze(f"kessel.{k}.ist", None)
                setze(f"kessel.{k}.am_soll", None)
        else:
            nr = d["zustand"]["nr"]
            z = self.zustand_text()
            if z:
                setze("maschine.zustand", z)
            aktiv = [f["nr"] for f in d.get("fehler") or []]
            setze("fehler.nummer", next((n for n in (10, 11, 4, 5, 8, 9) if n in aktiv), min(aktiv)) if nr == 12 and aktiv else 0)   # wichtigster() in n_regel_kern.c
            for k in ("kaffee", "dampf"):
                setze(f"kessel.{k}.ist", d["temperatur"][k])
        basis["werte"] = werte

    def _laeuft(self, *arten) -> bool:
        return self.lauf is not None and self.lauf["schritt"] not in ("fertig", "fehler") and (not arten or self.lauf["art"] in arten)

    @staticmethod
    def _cnp_leer() -> dict:
        return {"zustand": "leer", "chip": None, "sdid": None, "gesperrt": None, "software": None, "schutz": None, "text": None, "zeit": None}

    # ------------------------------------------------------------------ Takt
    def tick(self, dt: float) -> None:
        r = self.regel
        da = self._verbunden()
        r.verbunden = da
        if r.neustarts != self.neustarts:                  # Neustart über /regel/befehl
            self.neustarts = r.neustarts
            self._neustart(4)
        if self.display_da and da:
            self.display_rahmen += int(dt * 10)
        if not r.einst["kennlinie_belegt"] and all(self.schritte[s] == "fertig" for s in PFLICHT):   # Werkseinstellung
            self.einrichtung_ab("fuehler")
        r.f21()
        neu = self._fehler()
        if neu != self.masken:
            self._verlauf_nachtragen(neu)
        if self._laeuft():
            self._ablauf(dt)
        if self._probe_laeuft():
            self._probe_takt(dt)
        if self.lern:
            self._lern_takt(dt)
        if self.mini["laeuft"]:
            self.mini_s += dt
            self.mini["prozent"] = min(100, int(self.mini_s / MINI_DAUER_S * 100))
            if self.mini["prozent"] == 100:
                self.mini.update(laeuft=False, ergebnis="gesendet")

    def _fehler(self) -> tuple:
        """(aktiv, verriegelt) als Mengen: was die Platine meldet und was nur der ESP sieht (101 bis 107)."""
        r, m = self.regel, self._modus()
        aktiv, verr = ({n for n in self.texte if n < 32 and x >> n & 1} for x in (r.fehler_aktiv, r.fehler_verr))
        if m != "programm":
            aktiv, verr = set(), set()
        t = self._takt()
        aktiv |= self.esp_fehler | {n for n, x in {
            101: m == "unbekannt", 102: m == "lader" and not self._laeuft("update"), 103: m == "original",
            104: m == "programm" and not self.kern.darf_senden, 105: m == "programm" and not self.display_da,
            106: m == "programm" and t["vorschlag"] is not None and abs(t["abweichung_promille"]) > TAKT_GUT}.items() if x}
        return aktiv, verr

    def _verlauf_nachtragen(self, neu) -> None:
        (alt_a, alt_v), (a, v) = self.masken, neu
        for nr in sorted(alt_a | alt_v | a | v):
            arten = []
            if nr in a | v and (nr not in alt_a | alt_v or nr in a - alt_a):
                arten.append("gekommen")
                z = self.zaehler.setdefault(nr, [0, 0])
                z[0], z[1] = self.zeit, z[1] + 1
            if nr in alt_a - a:
                arten.append("gegangen")
            if nr in alt_v - v:
                arten.append("quittiert")
            self.verlauf += [{"zeit": self.zeit, "nr": nr, "art": x} for x in arten]
        del self.verlauf[:-32]
        self.masken = neu

    def _starten(self, art: str, quelle: bytes | None = None) -> None:
        schritt, _, text = ABLAUF[art][0]
        self.bruecke = False
        self.lauf = {"art": art, "schritt": schritt, "t": 0.0, "quelle": quelle, "fehler": None, "text": text, "prozent": 0,
                     "wartet": art == "update" and self._modus() == "unbekannt"}

    def _ablauf(self, dt: float) -> None:
        l = self.lauf
        if l["wartet"]:                                    # P_RETTEN in n_lader.c, dort 180 s
            l["t"] += dt
            l.update(schritt="einstieg", prozent=1, text="Die Platine antwortet nicht. Maschine ausschalten, 10 Sekunden warten und wieder einschalten")
            if l["t"] >= 180:
                self._ende("Die Platine hat sich nach dem Einschalten nicht gemeldet")
            return
        plan = ABLAUF[l["art"]]
        gesamt = sum(d for _, d, _ in plan)
        ausgang = {"update": self.update_ausgang, "cnp_aufspielen": self.cnp_ausgang}.get(l["art"], "gelingt")
        halb = gesamt / 2                                  # liegt bei beiden Abläufen im Schreiben
        t = l["t"] + dt
        if ausgang == "haelt":
            t = min(t, halb)
        l["t"], rest = t, t
        for schritt, dauer, text in plan:
            if rest < dauer:
                break
            rest -= dauer
        else:
            self._ende(None)
            return
        l.update(schritt=schritt, text=text, prozent=min(99, int(100 * t / gesamt)))
        nr = [s for s, _, _ in plan].index(schritt)
        self.bruecke = schritt == "bruecke"
        if self.bruecke:
            l["schritt"] = "einstieg"
        if l["art"] == "cnp_aufspielen" and schritt in OHNE_WLAN and ausgang != "haelt":
            self.kern.n_pause_bis = time.time() + 0.5      # der ESP schaltet dabei das WLAN ab
        if nr >= 2:                                        # ab dem Löschen gibt es kein altes Programm mehr
            if l["art"] == "update":
                self.kern.platine = "lader"
            elif l["art"] == "cnp_aufspielen":
                self.chip = "leer"
        if ausgang == "esp_neustart" and t >= halb:        # der ESP weiß danach von nichts mehr
            self.lauf = self.letztes = None
            self.cnp, self.cnp_ausgang = self._cnp_leer(), "gelingt"
            self.kern.n_pause_bis = time.time() + 5.0
            return
        if ausgang == "bricht_ab" and t >= halb:
            self._ende("Verbindung zur Platine unterbrochen. Sie wartet im Lader, das Update lässt sich wiederholen."
                       if l["art"] == "update" else
                       "Verbindung zum Chip unterbrochen. Kabel an CNP prüfen und das Aufspielen wiederholen.")

    def _ende(self, fehler: str | None) -> None:
        l, art = self.lauf, self.lauf["art"]
        if fehler is None and art == "cnp_ansehen":
            fehler = self._cnp_lesen()
        if fehler is None and art != "cnp_ansehen":
            i = abbild_lesen(l["quelle"])
            self.regel.firmware, self.regel.bild_crc = i["version"], int(i["crc"], 16)
            if art == "update":
                self.kern.platine = "eigen"
            else:
                self.chip = "eigene"
                self._cnp_lesen()
                self.einrichtung_ab("verbindung")          # ein gelöschter Chip hat keine Einstellungen mehr
            self._neustart(4 if art == "update" else 1)
        if fehler and art == "update":
            self.update_ausgang = "gelingt"
        if fehler and art == "cnp_aufspielen":
            self.cnp.update(zustand="fehler", software="leer" if self.chip == "leer" else self.cnp["software"], text=fehler, zeit=self.zeit)
        text = fehler or {"update": f"Version {self.regel.firmware} läuft", "cnp_ansehen": self.cnp["text"],
                          "cnp_aufspielen": f"Version {self.regel.firmware} ist im Chip, Byte für Byte geprüft."
                          + (" Ein einzelnes Bit musste der Chip dabei ausgleichen: noch einmal aufspielen." if self.cnp_ausgang == "ausgeglichen" else "")}[art]
        l.update(schritt="fehler" if fehler else "fertig", fehler=fehler, text=text, wartet=False)
        if not fehler:
            l["prozent"] = 100
        if art == "cnp_aufspielen":
            self.cnp_ausgang = "gelingt"
        self.letztes = {"art": art, "ok": not fehler, "zeit": self.zeit, "text": text}

    def _neustart(self, ursache: int, grund: int = 0) -> None:
        r = self.regel
        r.t = 0.0
        r.service_seit.clear()
        r.aus = 0
        if r.zustand != Z["fehler"]:
            r._zustand_setzen(Z["standby"])
        self.takt_wirkt, self.takt_seit = r.einst["takt_korrektur"], 0.0
        self.reset = {"ursache": ursache, "grund": grund, "zahl": self.reset["zahl"] + bool(grund)}

    # ------------------------------------------------------------------ Lagen
    def einrichtung_ab(self, schritt: str | None) -> None:
        """Alles vor dem Schritt ist erledigt, ab ihm offen. None = alles erledigt."""
        i = SCHRITT_IDS.index(schritt) if schritt else len(SCHRITT_IDS)
        self.schritte = {x: "fertig" if n < i else None for n, x in enumerate(SCHRITT_IDS)}
        self.geschaltet = set(PRUEFEN) if self.schritte["ausgaenge"] else set()
        self.probe = None
        self._freigabe()

    def lage(self, name: str, wert=None) -> str:
        """Stellt eine Lage aus LAGEN her und gibt ihren Text zurück."""
        if name not in LAGEN:
            raise Fehler(400, "Lage: " + ", ".join(LAGEN), "ungueltig")
        k, r = self.kern, self.regel
        if name == "einschalten":
            if self.lauf and self.lauf["wartet"]:
                self.lauf.update(wartet=False, t=3.0)      # im Fenster nach dem Einschalten gefangen: weiter mit dem Löschen
                k.platine = "lader"
                self.tick(0.0)
            return LAGEN[name][1]
        gruppe = LAGEN[name][0]
        self.lader_ganz = name == "lader_ganz"
        vormerkung = name in ("update_gelingt", "update_bricht_ab", "cnp_gelingt", "cnp_ausgeglichen", "cnp_bricht_ab", "cnp_esp_neustart") or name.startswith("schutz_")   # ändert keinen Zustand am Tisch
        if name == "fehler" and (isinstance(wert, bool) or wert not in self.texte):
            raise Fehler(400, "wert: " + ", ".join(map(str, sorted(self.texte))) + " (andere gibt es auf dieser Platine nicht)", "ungueltig")
        if name == "einrichtung" and (wert or "verbindung") not in SCHRITT_IDS:
            raise Fehler(400, "wert: " + ", ".join(SCHRITT_IDS), "ungueltig")
        if gruppe == "CNP" and not vormerkung:
            self.tisch = name != "cnp_strom"
            self.lauf = None
            self.cnp, self.cnp_ausgang = self._cnp_leer(), "gelingt"
            if self.tisch:
                self.chip = {"cnp_nicht_da": None, "cnp_leer": "leer", "cnp_eigene": "eigene"}.get(name, "rocket")
        elif not vormerkung:
            self.tisch = False
            if gruppe in ("Platine", "Update"):
                self.lauf = None
            if gruppe == "Platine":
                k._platine_setzen({"leitung_weg": "nichts", "lader_ganz": "lader"}.get(name, name))
            elif k.platine != "eigen":                     # die übrigen Lagen gibt es nur mit laufender eigener Software
                self.lauf = None
                k._platine_setzen("eigen")
        if name in ("update_gelingt", "update_bricht_ab", "update_laeuft") and r.zustand not in (Z["fehler"], Z["standby"]):
            r._zustand_setzen(Z["standby"])                # sonst ließe sich das Update gar nicht starten
        if name == "aktuell":
            i = abbild_lesen(self.mitgeliefert)
            r.firmware, r.bild_crc = i["version"], int(i["crc"], 16)
        elif name in ("update_gelingt", "update_bricht_ab"):
            self.update_ausgang = name[7:]
        elif name == "update_laeuft":
            self.update_ausgang = "haelt"
            self._starten("update", self.mitgeliefert)
            self._ablauf(60.0)
        elif name.startswith("schutz_"):
            self.schutzprobe = {"schutz_offen": "offen", "schutz_anderer": "anderer_chip"}.get(name, "gut")
        elif name in ("cnp_gelingt", "cnp_ausgeglichen", "cnp_bricht_ab", "cnp_esp_neustart"):
            self.cnp_ausgang = name[4:]
        elif name == "cnp_laeuft":
            self._cnp_lesen()
            self.cnp_ausgang = "haelt"
            self._starten("cnp_aufspielen", self.mitgeliefert)
            self._ablauf(60.0)
        elif name in ("display_da", "display_stumm"):
            self.display_da = name == "display_da"
        elif name.startswith("takt_"):
            self.takt_roh = 24 if name == "takt_daneben" else 3
            self.takt_wirkt = r.einst["takt_korrektur"] = 0
            self.takt_seit = r.t - (20.0 if name == "takt_misst" else 600.0)
        elif name in ("pause_dampf", "pause_kaffee"):
            i = int(name == "pause_dampf")
            r.kaffee, r.dampf = r.einst["soll_kaffee"] / 100, r.einst["soll_dampf"] / 100
            r._zustand_setzen(Z["bereit"])
            if i:
                r.dampf -= 3.6
            else:
                r.kaffee -= 0.6
            r.pause = [i == 0, i == 1]
            r.pausen[i] += 1
        elif name == "pause_aus":
            r.pause = [False, False]
        elif name == "bereit":
            r.kaffee, r.dampf = r.einst["soll_kaffee"] / 100, r.einst["soll_dampf"] / 100
            r._zustand_setzen(Z["bereit"])
        elif name in ("standby", "service"):
            r._zustand_setzen(Z[name])
        elif name == "fehler":
            if wert == 21:
                self.einrichtung_ab("fuehler")
            elif wert > 100:
                self._esp_fehler_stellen(wert)
            else:
                r._fehler_setzen(wert, True)
            if wert == 20:
                self.reset = {"ursache": 3, "grund": 4, "zahl": self.reset["zahl"] + 1}
        elif name == "fehler_weg":
            r.fehler_aktiv = 0
            self.esp_fehler.clear()
        elif name == "fehler_aus":
            self.esp_fehler.clear()
            r._sim({"fehler": 0})
        elif name == "einrichtung":
            self.einrichtung_ab(wert or "verbindung")
            r.kaffee = r.dampf = 23.4                      # kalte Maschine
            r._zustand_setzen(Z["standby"])
        elif name == "eingerichtet":
            self.einrichtung_ab(None)
        elif gruppe == "Zuordnung":
            self.einrichtung_ab("zuordnung")
            self.zuordnung = {"zuordnung_vertauscht": "vertauscht", "zuordnung_tut_nichts": "dampf_tot", "zuordnung_kaffee_tut_nichts": "kaffee_tot"}.get(name, "richtig")
            r.kaffee, r.dampf = (93.4, 118.0) if name == "zuordnung_zu_heiss" else (23.4, 23.1)
            r._zustand_setzen(Z["standby"])
        self.tick(0.0)
        return LAGEN[name][1] + (f" {wert}" if wert else "")

    def _esp_fehler_stellen(self, nr: int) -> None:
        """Wo es eine Lage dazu gibt, entsteht der Fehler aus ihr. Übrig bleiben 104 und 107."""
        lage = {101: "leitung_weg", 102: "lader", 103: "original", 105: "display_stumm", 106: "takt_daneben"}.get(nr)
        if lage:
            self.lage(lage)
        else:
            self.esp_fehler.add(nr)

    def lagen_json(self) -> dict:
        return {"lagen": [{"name": n, "gruppe": g, "text": t, "wert": w} for n, (g, t, w) in LAGEN.items()],
                "schritte": [{"id": s, "titel": t} for s, t in SCHRITTE],
                "fehler": [{"nr": n, "name": x["name"]} for n, x in sorted(self.texte.items())]}

    # ------------------------------------------------------------------ Software
    def _modus(self) -> str:
        p = self.kern.platine
        if self.tisch or p == "nichts":
            return "unbekannt"
        return {"eigen": "programm"}.get(p, p)

    def _update_grund(self) -> str | None:
        """None = Update möglich, sonst der Grund."""
        if self._laeuft():
            return "Es läuft schon etwas"
        m = self._modus()
        if m == "original":
            return "Rockets Software läuft. Das erste Aufspielen geht nur über CNP am Tisch."
        if m == "programm" and self.regel.zustand not in (Z["standby"], Z["fehler"]):
            return "Nur im Standby"
        if not self.kern.darf_senden:
            return "Senden an die Maschine ist nicht freigegeben"
        return self._heisser_fehler() if m == "programm" else None

    def _heisser_fehler(self) -> str | None:
        """F04, F05, F10, F11: nicht in den Lader (H6). Sätze und Reihenfolge wie heisser_fehler() in n_lader.c."""
        bits = self.regel.fehler_aktiv | self.regel.fehler_verr
        return next((t for nr, t in HEISS if bits >> nr & 1), None)

    def _cnp_grund(self) -> str | None:
        if self._laeuft():
            return "Es läuft schon etwas"
        return None if self.tisch else "Maschine liefert Strom. Aufspielen nur am Tisch mit gezogenem Netzstecker."

    def _software(self) -> dict:
        m, r = self._modus(), self.regel
        eigen = m == "programm"
        mit = abbild_lesen(self.mitgeliefert)
        l = self.lauf
        grund, cnp = self._update_grund(), self._cnp_grund()
        return {
            "geraet": 2 if m in ("programm", "lader") else None,
            "verbunden": m in ("programm", "lader"),
            "modus": m,
            "laeuft": {"version": r.firmware, "crc": f"{r.bild_crc:08X}", "lader": LADER} if eigen or m == "lader" and self.lader_ganz else None,
            "mitgeliefert": {"version": mit["version"], "crc": mit["crc"],
                             "neuer": not eigen or _version_zahl(mit["version"]) > _version_zahl(r.firmware)},
            "datei": {"name": self.datei[0], **abbild_lesen(self.datei[1])} if self.datei else None,
            "lauf": {"art": l["art"], "schritt": l["schritt"], "prozent": l["prozent"], "text": l["text"], "fehler": l["fehler"],
                     "seit_s": int(l["t"]), "einschalten": l["wartet"]}
            if l else {"art": None, "schritt": None, "prozent": None, "text": None, "fehler": None, "seit_s": None, "einschalten": False},
            "letztes": self.letztes,
            "update": {"moeglich": grund is None, "grund": grund},
            "cnp": {"eingebaut": True, "moeglich": cnp is None, "grund": cnp},
        }

    def _hochladen(self, k) -> dict:
        if not isinstance(k, dict) or not isinstance(k.get("roh"), bytes) or not k["roh"]:
            raise Fehler(400, "Datei fehlt", "datei")
        i = abbild_lesen(k["roh"])
        name = re.sub(r"[\x00-\x1f\x7f]", "", str(k.get("name") or "").replace("\\", "/").rsplit("/", 1)[-1])[:63]
        self.datei = (name or "rocket_app.bin", k["roh"])
        return {"name": self.datei[0], **i}

    def _aktualisieren(self, k) -> dict:
        q = (k or {}).get("quelle")
        if q not in ("mitgeliefert", "datei"):
            raise Fehler(400, "quelle: mitgeliefert oder datei", "quelle")
        if q == "datei" and not self.datei:
            raise Fehler(409, "Noch keine Datei hochgeladen", "keine_datei")
        grund = self._update_grund()
        if grund:
            raise Fehler(409, grund, "nicht_moeglich")
        self._starten("update", self.mitgeliefert if q == "mitgeliefert" else self.datei[1])
        return {"gestartet": True}

    def _abbrechen(self) -> dict:
        """Nur ein Update. Ist die Platine schon im Lader, bleibt sie dort und wartet auf ein neues Update."""
        if self._laeuft("cnp_ansehen", "cnp_aufspielen"):
            raise Fehler(409, "Das Aufspielen über CNP lässt sich nicht abbrechen", "cnp")
        if not self._laeuft("update"):
            raise Fehler(409, "Es läuft kein Update", "kein_update")
        if self.lauf["schritt"] != "vorbereiten" and not self.lauf["wartet"]:   # P_RETTEN: Die Platine blieb stumm
            self.kern.platine = "lader"
        self._ende("Abgebrochen")
        return {"abgebrochen": True}

    # ------------------------------------------------------------------ CNP
    def _cnp_lesen(self) -> str | None:
        """Füllt GET platine/cnp nach dem, was am Tisch hängt. Gibt den Fehlertext zurück, wenn kein Chip antwortet."""
        if self.chip is None:
            self.cnp = {**self._cnp_leer(), "zustand": "fehler", "zeit": self.zeit,
                        "text": "Kein Chip gefunden. Kabel an CNP prüfen, dann noch einmal versuchen."}
            return self.cnp["text"]
        text = {"rocket": "Chip gefunden und gesperrt. Rockets Software ist darauf und nicht lesbar.",
                "eigene": "Chip gefunden. Eigene Software ist darauf.",
                "leer": "Chip gefunden, er ist leer.",
                "unlesbar": "Chip gefunden, sein Inhalt ist nicht zu erkennen."}[self.chip]
        zu = self.chip == "rocket"
        self.cnp = {"zustand": "fertig", "chip": CHIP, "sdid": "0x0060", "gesperrt": zu, "software": self.chip,
                    "schutz": {"fsec": "FC" if zu else "FE", "fprot": "FF", "eeprot": "87" if zu else "FF"},
                    "text": text, "zeit": self.zeit}
        return None

    def _cnp_json(self) -> dict:
        if self._laeuft("cnp_ansehen", "cnp_aufspielen"):
            return {**self.cnp, "schutzprobe": self.schutzprobe, "zustand": "bruecke_ziehen" if self.bruecke else "laeuft", "text": self.lauf["text"]}
        return {**self.cnp, "schutzprobe": self.schutzprobe}

    def _schutzprobe(self, k) -> dict:
        """Ergebnis aus werkzeuge/bdm_schutzprobe, vom Rechner gemeldet. Gemerkt wird nur „GUT“ für den angesehenen Chip."""
        if not isinstance(k, dict) or k.get("ergebnis") != "GUT" or not k.get("chip"):
            raise Fehler(422, "chip und ergebnis „GUT“ erwartet", "schutzprobe")
        self.schutzprobe = "gut" if k["chip"] == self.cnp["chip"] else "anderer_chip"
        return {"schutzprobe": self.schutzprobe}

    def _cnp_start(self, art: str, k) -> dict:
        grund = self._cnp_grund()
        if grund:
            raise Fehler(409, grund, "nicht_moeglich")
        if art == "cnp_aufspielen":
            if not isinstance(k, dict) or k.get("bestaetigung") != BESTAETIGUNG:
                raise Fehler(422, f"Zum Bestätigen „{BESTAETIGUNG}“ eintippen", "bestaetigung")
            if not self.cnp["chip"]:
                raise Fehler(409, "Erst den Chip ansehen", "chip_unbekannt")
            if k.get("chip") != self.cnp["chip"]:
                raise Fehler(409, "Das ist ein anderer Chip als beim Ansehen", "chip_anders")
            if self.schutzprobe != "gut":
                raise Fehler(409, "Anderer Chip" if self.schutzprobe == "anderer_chip" else "Schutzprobe fehlt", "schutzprobe")
        else:
            self.cnp = self._cnp_leer()
        self._starten(art, self.mitgeliefert)
        return {"gestartet": True}

    # ------------------------------------------------------------------ Diagnose
    def _takt(self) -> dict:
        r = self.regel
        s = max(0, int(r.t - self.takt_seit))
        korr = r.einst["takt_korrektur"]
        abw = self.takt_roh + self.takt_wirkt
        offen = korr != self.takt_wirkt                    # geschrieben, wirkt erst nach dem Neustart (n_takt.h, korr_offen)
        return {"abweichung_promille": abw if s >= 10 else None, "gemessen_s": min(600, s), "korrektur": korr,
                "vorschlag": max(-30, min(30, self.takt_wirkt - abw)) if s >= 120 and not offen else None,
                "neustart_noetig": offen}

    def _fuehler_json(self) -> list:
        r, aus = self.regel, []
        for i, name in enumerate(KESSEL):
            weg = r.fehler_aktiv >> (1 + i) & 1
            grad = (r.kaffee, r.dampf)[i]
            w = r._ntc(grad, i)
            aus.append({"name": name, "roh": 65520 if weg else int(65520 * w / (w + 4700)), "grad": None if weg else round(grad, 1),
                        "text": "offen oder Kurzschluss" if weg else "in Ordnung"})
        return aus

    def _sonde(self) -> str:
        return "unbekannt" if self.regel.fehler_aktiv >> 13 & 1 else "trocken" if self.regel.fehler_aktiv >> 12 & 1 else "nass"

    def _tank(self) -> str:
        if self.regel.einst["wasserquelle"] != 1 and not self.regel.fehler_aktiv >> 19 & 1:
            return "Festwasser"
        return "leer" if self.regel.fehler_aktiv >> 19 & 1 else "voll"

    def _diagnose(self) -> dict:
        r, da = self.regel, self._verbunden()
        esp = {"verbunden": da and 104 not in self.masken[0], "rahmen": int(r.t * 10), "fehler": 2, "crc": 0}
        if not da:
            return {"laufzeit_s": None, "reset": None, "takt": None, "esp": esp, "display": None, "fuehler": None, "sonde": None,
                    "hebel": None, "tank": None, "leck": None, "ausgaenge": None, "speicher": None}
        g = self.reset["grund"]
        return {"laufzeit_s": int(r.t),
                "reset": {"ursache": self.reset["ursache"], "text": URSACHE[self.reset["ursache"]], "grund": g, "grund_text": self.gruende.get(g) if g else None,
                          "zahl": self.reset["zahl"]},
                "takt": self._takt(), "esp": esp,
                "display": {"verbunden": self.display_da, "rahmen": self.display_rahmen, "fehler": 0 if self.display_da else 3,
                            "seite": self._seite() if self.display_da else None},
                "fuehler": self._fuehler_json(),
                "sonde": {"zustand": self._sonde(), "roh": [812, 790]},
                "hebel": bool(r.hebel_oben_sim), "tank": self._tank(), "leck": self.regel.json()["sonden"]["leck"],
                "ausgaenge": {n: bool(r.aus >> b & 1) for n, b in AUSGANG.items()},
                "speicher": {"stapel_frei": 420, "takt_max_us": 5200}}

    def _seite(self) -> int:
        """Seite am Display (Gesamtplan, „Seiten am Display“): Fehler gehen vor, ohne bestandene Einrichtung steht 60."""
        r = self.regel
        if self.masken[1]:
            nr = min(self.masken[1])
            return 54 if nr == 12 else 60 + nr
        if not r.einst["kennlinie_belegt"]:
            return 60
        if r.zustand in (Z["aufheizen"], Z["bereit"], Z["eco"]) and self.masken[0] & {19, 25}:   # Hinweise, nur im Betrieb
            return 60 + min(self.masken[0] & {19, 25})
        return 1 if r.zustand in (Z["standby"], Z["service"]) else 3 if r.zustand == Z["bezug"] else 2

    # ------------------------------------------------------------------ Fehler
    def _fehler_json(self) -> dict:
        """quittierbar sagt, ob der Fehler überhaupt eine Quittierung braucht. Ob sie gerade geht, sagt zustand (verriegelt)."""
        aus = []
        aktiv, verr = self._fehler()
        for nr, t in sorted(self.texte.items()):
            zuletzt, anzahl = self.zaehler.get(nr, (None, 0))
            aus.append({"nr": nr, **t, "zustand": "aktiv" if nr in aktiv else "verriegelt" if nr in verr else "frei", "zuletzt": zuletzt,
                        "anzahl": anzahl})
        return {"fehler": aus, "verlauf": list(reversed(self.verlauf))}

    def _quittieren(self, k) -> dict:
        """0 = alle, deren Ursache weg ist. Hinweise (F19, F21, F25) und die Fehler des ESP gehen von selbst."""
        nr = (k or {}).get("nr")
        if isinstance(nr, bool) or not isinstance(nr, int) or nr != 0 and nr not in self.texte:
            raise Fehler(422, "nr: 0 für alle oder eine Nummer aus GET platine/fehler", "nr")
        self._senden_pruefen()
        aktiv, verr = self._fehler()
        for n in verr - aktiv if nr == 0 else {nr} & verr - aktiv:
            self.regel._befehl("quittieren", {"fehler": n})
        self.tick(0.0)
        aktiv, verr = self._fehler()
        offen = sorted(verr if nr == 0 else {nr} & (aktiv | verr))
        return {"quittiert": not offen, "noch_aktiv": offen}

    # ------------------------------------------------------------------ Service, Takt
    def _senden_pruefen(self) -> None:
        if not self.kern.darf_senden:
            raise Fehler(409, "Senden an die Maschine ist nicht freigegeben", "sendefreigabe")
        if not self._verbunden():
            raise Fehler(503, "Platine meldet sich nicht", "nicht_verbunden")
        if 104 in self.esp_fehler:
            raise Fehler(503, "Platine hört den ESP nicht", "nicht_verbunden")

    def _fern(self, an: bool) -> None:
        if an and not self.regel.fern_ein:
            raise Fehler(403, "Fern-Ein nicht freigegeben", "fern_ein")

    def _service(self, k) -> dict:
        an = (k or {}).get("an")
        if not isinstance(an, bool):
            raise Fehler(400, "an fehlt (true oder false)", "an")
        self._senden_pruefen()
        self._fern(an)
        r = self.regel
        if an and r.zustand != Z["service"]:
            if r.zustand != Z["standby"]:
                raise Fehler(409, "Nur im Standby", "nicht_standby")
            r._befehl("service", {"an": True})
        elif not an and r.zustand == Z["service"]:
            r._befehl("service", {"an": False})
            if self._probe_laeuft():
                self._probe_ende("Abgebrochen, Service ausgeschaltet")
        return {"an": an}

    def _heizen_grund(self) -> str | None:
        """Warum eine Heizung im Service gerade nicht darf, sonst None."""
        r = self.regel
        if self._sonde() != "nass":
            return "Dampfkessel ist nicht voll"
        for name, t in (("Kaffeekessel", r.kaffee), ("Dampfkessel", r.dampf)):
            if t >= HEIZ_MAX_C:
                return f"{name} hat {_zahl(t)} °C, erst unter {HEIZ_MAX_C:.0f} °C abkühlen lassen"
        return None

    def _ausgang(self, k) -> dict:
        k = k or {}
        name, an = k.get("ausgang"), k.get("an")
        if name not in AUSGANG:
            raise Fehler(422, "ausgang: " + ", ".join(AUSGANG), "ausgang")
        if not isinstance(an, bool):
            raise Fehler(400, "an fehlt (true oder false)", "an")
        self._senden_pruefen()
        self._fern(an)
        r = self.regel
        if self._probe_laeuft():
            raise Fehler(409, "Die Zuordnungsprobe läuft", "probe")
        if an and r.zustand == Z["service"]:               # sperre() in or_service.c
            tank, grund = r.einst["wasserquelle"] == 1, None
            if r.hebel_oben_sim and name != "pumpe":
                grund = "Der Hebel steht oben. Erst nach unten legen"
            elif name == "ventil_netz" and tank:
                grund = "Ein anderer Ausgang läuft, oder das Ventil passt nicht zur eingestellten Wasserquelle"
            elif tank and self._tank() == "leer" and not name.startswith("ssr"):
                grund = "Der Tank ist leer"
            elif name == "ventil_kessel" and self._sonde() == "nass":
                grund = "Der Kessel ist voll. Das Ventil lässt sich jetzt nicht prüfen"
                self.geschaltet |= {name, "voll"}          # zählt im Schritt „Ausgänge“ als erledigt (n_api_platine.c)
            if grund:
                raise Fehler(409, grund, "abgelehnt")
        if an and r.zustand == Z["service"] and name.startswith("ssr"):
            grund = self._heizen_grund()
            if grund:
                raise Fehler(409, grund, "abgelehnt")
            if r.heiz_pause > 0:
                raise Fehler(409, f"Heizung macht noch {int(r.heiz_pause) + 1} s Pause", "abgelehnt")
        if r._befehl("ausgang", {"ausgang": AUSGANG[name], "an": an}):
            raise Fehler(409, "Erst den Service einschalten", "kein_service")
        if an:
            self.geschaltet.add(name)
        return {"ausgang": name, "an": an, "rest_ms": int(r.service_grenze_s(AUSGANG[name]) * 1000) if an else 0}

    def _takt_setzen(self, k) -> dict:
        if (k or {}).get("uebernehmen") is not True:
            raise Fehler(400, "uebernehmen: true", "uebernehmen")
        self._senden_pruefen()
        v = self._takt()["vorschlag"]
        if v is None:
            raise Fehler(409, "Noch nicht lange genug gemessen", "misst")
        if self.regel.zustand not in (Z["standby"], Z["service"], Z["fehler"]):
            raise Fehler(409, "Nur im Standby", "nicht_standby")
        self.regel.einst["takt_korrektur"] = v
        return {"korrektur": v, "neustart_noetig": v != self.takt_wirkt}

    # ------------------------------------------------------------------ Selbstlernender Regler (n_lernen_ablauf.c), hier nur der Ablauf
    def _lernen_json(self) -> dict:
        l = self.lern
        lauf = None
        if l:
            schritt = next(s for bis, s in LERN_SCHRITTE if l["t"] < bis)
            lauf = {"kessel": l["kessel"], "schritt": schritt, "prozent": min(99, int(l["t"] / LERN_SCHRITTE[-1][0] * 100))}
        return {"auto": self.lern_auto, "laeuft": lauf, "kessel": [{"id": i, **x} for i, x in self.lern_kessel.items()]}

    def _pid(self, kessel: str, werte=None) -> list:
        namen = [f"{kessel}_{n}" for n in ("kp", "ki", "kd")]
        alt = [self.regel.einst[n] for n in namen]
        if werte:
            self.regel.einst.update(zip(namen, werte))
        return alt

    def _lern_ende(self, grund: str) -> None:
        for i in self.lern["offen"]:
            self.lern_kessel[i].update(stand="abgebrochen", grund=grund)
        self.lern = None

    def _lern_takt(self, dt: float) -> None:
        l, r = self.lern, self.regel
        if r.zustand not in (Z["aufheizen"], Z["bereit"], Z["fuellen"]):
            self._lern_ende("Maschine wurde ausgeschaltet" if r.zustand == Z["standby"] else "Hebel wurde bewegt")
            return
        l["t"] += dt
        if l["t"] < LERN_SCHRITTE[-1][0]:
            return
        i = l["offen"].pop(0)
        modell, pid = LERN_WERTE[i]
        self.lern_kessel[i] = {"stand": "fertig", "grund": None, "modell": dict(modell), "alt": self._pid(i, pid), "wartet": None, "aufheizen_gelernt": 0}
        if l["offen"]:
            l.update(kessel=l["offen"][0], t=0.0)
        else:
            self.lern = None

    def _lernen(self, k) -> dict:
        k = k or {}
        was, kessel = k.get("aktion"), k.get("kessel")
        if was == "abbrechen":
            if self.lern:
                self._lern_ende("Abgebrochen")
            return self._lernen_json()
        if was == "auto":
            if not isinstance(k.get("an"), bool):
                raise Fehler(400, "an: true oder false", "an")
            self.lern_auto = k["an"]
            return self._lernen_json()
        if was not in ("starten", "zurueck"):
            raise Fehler(400, "aktion: starten, abbrechen, zurueck oder auto", "aktion")
        if kessel not in (*LERN_WERTE, "beide"):
            raise Fehler(400, "kessel: kaffee, dampf oder beide", "kessel")
        if self.lern:
            raise Fehler(409, "Das Anlernen läuft schon", "laeuft")
        self._senden_pruefen()
        self._fern(True)
        welche = list(LERN_WERTE) if kessel == "beide" else [kessel]
        if was == "starten":
            if self.regel.zustand not in (Z["aufheizen"], Z["bereit"], Z["fuellen"]):
                raise Fehler(409, "Erst die Maschine einschalten", "nicht_ein")
            self.lern = {"offen": welche, "kessel": welche[0], "t": 0.0}
            return self._lernen_json()
        if any(self.lern_kessel[i]["alt"] is None for i in welche):
            raise Fehler(409, "Es gibt keine älteren Werte", "keine_alten")
        for i in welche:
            self._pid(i, self.lern_kessel[i]["alt"])
            self.lern_kessel[i].update(stand="keine", modell=None, alt=None, wartet=None)
        return self._lernen_json()

    # ------------------------------------------------------------------ Update des kleinen Displays (n_mini.c)
    def _mini(self, k) -> dict:
        was = (k or {}).get("aktion")
        if was == "abbrechen":
            if self.mini["laeuft"]:
                self.mini.update(laeuft=False, ergebnis="abgebrochen")
            return dict(self.mini)
        if was != "starten":
            raise Fehler(400, "aktion: starten oder abbrechen", "aktion")
        if self.mini["laeuft"]:
            raise Fehler(409, "Das Update läuft schon", "laeuft")
        self._senden_pruefen()
        if self.regel.zustand != Z["standby"]:
            raise Fehler(409, "Erst die Maschine in Standby schalten", "nicht_standby")
        self.mini_s = 0.0
        self.mini.update(laeuft=True, prozent=0, ergebnis=None)
        return dict(self.mini)

    # ------------------------------------------------------------------ Einrichtung
    def _freigabe(self) -> None:
        self.regel.einst["kennlinie_belegt"] = int(all(self.schritte[s] == "fertig" for s in PFLICHT))

    def _probe_laeuft(self) -> bool:
        return self.probe is not None and self.probe["laeuft"]

    def _probe_starten(self) -> None:
        r = self.regel
        self._senden_pruefen()
        self._fern(True)
        if self._probe_laeuft():
            raise Fehler(409, "Die Probe läuft schon", "laeuft")
        if any(self.schritte[s] is None for s in PFLICHT[:3]):
            raise Fehler(409, "Erst Fühler, Wasser und Ausgänge prüfen", "reihenfolge")
        if r.zustand not in (Z["standby"], Z["service"]):
            raise Fehler(409, "Nur im Standby", "nicht_standby")
        grund = self._heizen_grund()
        if grund:
            raise Fehler(409, grund, "abgelehnt")
        r._zustand_setzen(Z["service"])
        self.schritte["zuordnung"] = None
        self._freigabe()
        self.probe = {"laeuft": True, "heizung": "kaffee", "t": 0.0, "k": {"kaffee": 0.0, "dampf": 0.0}, "fehler": None, "gemessen": False, "beide": {}}

    def _probe_takt(self, dt: float) -> None:
        p, r = self.probe, self.regel
        if not self._verbunden() or r.zustand != Z["service"]:
            self._probe_ende("Abgebrochen, bitte noch einmal starten")
            return
        h, anderer = p["heizung"], "dampf" if p["heizung"] == "kaffee" else "kaffee"
        p["t"] += dt
        dauer = PROBE_HEIZEN_S + PROBE_WARTEN_S
        anteil = min(1.0, p["t"] / dauer)
        warm = anderer if self.zuordnung == "vertauscht" else None if self.zuordnung == h + "_tot" else h
        for x in KESSEL:
            neu = (PROBE_K[h] if x == warm else 0.1) * anteil
            setattr(r, x, getattr(r, x) + max(0.0, neu - p["k"][x]))
            p["k"][x] = neu
        bit = 1 << AUSGANG["ssr_" + h]
        r.aus = r.aus & 0xC0 | (bit if p["t"] < PROBE_HEIZEN_S else 0)
        if anteil < 1.0:
            return
        p["beide"][h] = dict(p["k"])
        if h == "kaffee":                                   # beide laufen immer, bewertet wird am Ende (probe_bewerten)
            p.update(heizung="dampf", t=0.0, k={"kaffee": 0.0, "dampf": 0.0})
        else:
            self._probe_ende(PROBE_TEXT[self.zuordnung], gemessen=True)

    def _probe_ende(self, fehler: str | None, gemessen: bool = False) -> None:
        self.probe.update(laeuft=False, fehler=fehler, gemessen=gemessen)
        self.regel.aus &= 0xC0
        if self.regel.zustand == Z["service"]:
            self.regel._zustand_setzen(Z["standby"])
        if fehler is None:
            self.schritte["zuordnung"] = "fertig"
            self._freigabe()

    def _stand(self, s: str) -> tuple:
        """(lässt sich als fertig bestätigen, Stand bis dahin, Text) für einen Schritt."""
        r, da = self.regel, self._verbunden()
        if s == "verbindung":
            if da:
                return True, "fertig", f"Eigene Software {r.firmware} meldet sich"
            return False, "fehler" if self._modus() in ("lader", "original") else "offen", {
                "lader": "Platine steht im Lader, erst Software aufspielen",
                "original": "Rockets Software läuft noch"}.get(self._modus(), "Platine meldet sich nicht")
        if not da:
            return False, "offen", None
        if s == "takt":
            t = self._takt()
            if t["gemessen_s"] < 120:
                return False, "laeuft", f"Noch {120 - t['gemessen_s']} s messen"
            if t["vorschlag"] is None:
                return False, "offen", "Korrektur gespeichert, gilt nach dem Neustart"
            a = t["abweichung_promille"]
            return abs(a) <= TAKT_GUT, "fertig" if abs(a) <= TAKT_GUT else "offen", f"Abweichung {_zahl(a / 10)} %"
        if s == "display":
            return self.display_da, "offen", f"Display antwortet, Seite {self._seite()}" if self.display_da else "Display meldet sich nicht"
        if s == "fuehler":
            f = self._fuehler_json()
            kaputt = [KESSEL[x["name"]] + "fühler" for x in f if x["grad"] is None]
            if kaputt:
                return False, "fehler", " und ".join(kaputt) + " ohne Wert"
            return True, "offen", f"Kaffee {_zahl(f[0]['grad'])} °C, Dampf {_zahl(f[1]['grad'])} °C"
        if s == "wasser":
            gut = self._sonde() == "nass" and self._tank() != "leer"
            return gut, "offen" if gut else "fehler", f"{t if (t := self._tank()) == 'Festwasser' else 'Tank ' + t}, Sonde {self._sonde()}, Hebel {'oben' if r.hebel_oben_sim else 'unten'}"
        if s == "ausgaenge":
            da = [x for x in self._geprueft().values() if x]
            n = len(da) - da.count("offen")
            return n == len(da), "offen", f"{n} von {len(da)} geprüft"
        if s == "zuordnung":
            if self._probe_laeuft():
                return False, "laeuft", f"{KESSEL[self.probe['heizung']]}heizung wird geprüft"
            if self.probe and self.probe["fehler"]:
                return False, "fehler", self.probe["fehler"]
            return False, "offen", self._heizen_grund()
        if r.fehler_verr:
            return False, "fehler", "Fehler steht an, erst quittieren"
        return r.zustand == Z["bereit"], "laeuft" if r.zustand in (Z["fuellen"], Z["aufheizen"]) else "offen", \
            f"Kaffee {_zahl(r.kaffee)} °C, Dampf {_zahl(r.dampf)} °C"

    def _geprueft(self) -> dict:
        tank = self.regel.einst["wasserquelle"] == 1
        return {a: None if tank and a == "ventil_netz" else "offen" if a not in self.geschaltet
                else "voll" if a == "ventil_kessel" and "voll" in self.geschaltet else "geprueft" for a in PRUEFEN}

    def _einrichtung(self) -> dict:
        aus, offen = [], None
        for s, titel in SCHRITTE:
            fest = self.schritte[s]
            _, stand, text = self._stand(s)
            if fest == "uebersprungen":
                stand, text = "fertig", "Übersprungen"
            elif fest == "fertig" and s != "verbindung":
                stand, text = "fertig", text if s == "takt" and stand == "fertig" else "In Ordnung"
            elif stand != "fertig" and offen is not None:   # weiter hinten: noch nicht dran
                stand, text = "offen", None
            if stand != "fertig" and offen is None:
                offen = s
            e = {"id": s, "titel": titel, "stand": stand, "text": text}
            if s == "ausgaenge":
                e["geprueft"] = self._geprueft()
            if s == "zuordnung":
                p = self.probe
                e["werte"] = {"heizung": p["heizung"], "kaffee_k": round(p["k"]["kaffee"], 1), "dampf_k": round(p["k"]["dampf"], 1)} if p and (p["laeuft"] or p["gemessen"]) else None
                if e["werte"] and not p["laeuft"]:
                    e["werte"]["beide"] = {h: {x + "_k": round(p["beide"][h][x], 1) for x in KESSEL} for h in KESSEL}
            aus.append(e)
        return {"fertig": offen is None, "schritt": offen, "schritte": aus}

    def _einrichten(self, k) -> dict:
        k = k or {}
        s, e = k.get("schritt"), k.get("ergebnis")
        if s not in SCHRITT_IDS:
            raise Fehler(422, "schritt: " + ", ".join(SCHRITT_IDS), "schritt")
        if e not in ("starten", "fertig", "ueberspringen", "neu") or e == "starten" and s != "zuordnung":
            raise Fehler(422, "ergebnis: fertig, ueberspringen, neu oder starten (nur zuordnung)", "ergebnis")
        if e == "starten":
            self._probe_starten()
        elif e == "neu":                                    # ab hier noch einmal, die Freigabe zum Heizen fällt weg
            self._senden_pruefen()
            if self._probe_laeuft():
                self._probe_ende("Abgebrochen")
            i = SCHRITT_IDS.index(s)
            for x in SCHRITT_IDS[i:]:
                self.schritte[x] = None
            if i <= SCHRITT_IDS.index("ausgaenge"):
                self.geschaltet.clear()
            self.probe = None
            self.regel.einst["kennlinie_belegt"] = 0
            if s == "heizen":                               # nur das Aufheizen wiederholen: Die vier Prüfungen gelten noch
                self._freigabe()
            elif self.regel.zustand in (Z["fuellen"], Z["aufheizen"], Z["bereit"], Z["eco"]):
                self.regel._zustand_setzen(Z["standby"])
        elif e == "ueberspringen":
            if s == "verbindung" or s in PFLICHT:
                raise Fehler(409, "Dieser Schritt lässt sich nicht überspringen", "pflicht")
            self.schritte[s] = "uebersprungen"
        elif self.schritte[s] != "fertig":
            if s == "ausgaenge" and k.get("wasser_kommt") is not True:
                raise Fehler(409, "Erst bestätigen, dass Wasser aus der Brühgruppe kommt", "wasser_kommt")
            if s == "ausgaenge" and k.get("pumpe_still") is not True:
                raise Fehler(409, "Erst bestätigen, dass die Pumpe nach dem Loslassen verstummt", "pumpe_still")
            gut, _, text = self._stand(s)
            if not gut:
                raise Fehler(409, text or ("Erst die Probe starten" if s == "zuordnung" else "Platine meldet sich nicht"), "nicht_fertig")
            self.schritte[s] = "fertig"
            self._freigabe()
        return {"schritt": self._einrichtung()["schritt"]}

    # ------------------------------------------------------------------ API
    def _anzeige_roh(self) -> dict:
        """Roh-Modus des großen Displays: Der Simulator hat keins, er nimmt die Bytes nur an (wie der ESP im Standby oder Fehler)."""
        if self.regel.zustand not in (Z["standby"], Z["fehler"]):
            raise Fehler(409, "Erst die Maschine in Standby schalten", "nicht_standby")
        return {}

    def api(self, methode: str, r: str, k, quelle: str):
        """r = Pfad ab „platine/“. Gibt (status, objekt) zurück."""
        try:
            if methode != "GET" and self.kern.sperre and quelle != "lokal":
                raise Fehler(423, "Bedienung aus der Ferne gesperrt", "gesperrt")
            f = {"GET software": lambda: self._software(),
                 "POST software/datei": lambda: self._hochladen(k),
                 "POST anzeige/roh": lambda: self._anzeige_roh(),
                 "POST software/aktualisieren": lambda: self._aktualisieren(k),
                 "POST software/abbrechen": lambda: self._abbrechen(),
                 "GET cnp": lambda: self._cnp_json(),
                 "POST cnp/ansehen": lambda: self._cnp_start("cnp_ansehen", k),
                 "POST cnp/aufspielen": lambda: self._cnp_start("cnp_aufspielen", k),
                 "POST cnp/schutzprobe": lambda: self._schutzprobe(k),
                 "GET diagnose": lambda: self._diagnose(),
                 "GET fehler": lambda: self._fehler_json(),
                 "POST fehler/quittieren": lambda: self._quittieren(k),
                 "POST service": lambda: self._service(k),
                 "POST service/ausgang": lambda: self._ausgang(k),
                 "POST takt": lambda: self._takt_setzen(k),
                 "GET lernen": lambda: self._lernen_json(),
                 "POST lernen": lambda: self._lernen(k),
                 "GET mini": lambda: dict(self.mini),
                 "POST mini": lambda: self._mini(k),
                 "GET einrichtung": lambda: self._einrichtung(),
                 "POST einrichtung": lambda: self._einrichten(k)}.get(f"{methode} {r[8:]}")
            if f is None:
                raise Fehler(404, "unbekannter Pfad", "pfad")
            return 200, f()
        except Fehler as e:
            return e.status, {"fehler": e.text, "code": e.code}


if __name__ == "__main__":
    if len(sys.argv) != 3 or not re.fullmatch(r"\d{1,2}\.\d{1,3}", sys.argv[2]):
        sys.exit("Aufruf: platine_api.py <ziel.bin> <version, z. B. 1.2>")
    Path(sys.argv[1]).write_bytes(abbild_bauen(sys.argv[2]))
    print(f"{sys.argv[1]}: {abbild_lesen(Path(sys.argv[1]).read_bytes())}")
