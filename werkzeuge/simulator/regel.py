"""Nachbildung der Regel-Schnittstelle der Ersatzplatine (/api/v1/regel) für den Simulator (Schalter --regel).

Ein eigenes, einfaches Modell des Regelrechners (STM32): Zustände, Kessel, Einrichtung in 10 Schritten, Fehler, Ausgänge,
Einstellungen mit Grenzen (gelesen aus firmware/gemeinsam/rr_einst.h), Aufträge (202 mit Job-Nummer) und Ereignisse.
Es hängt nicht am Maschinenmodell des Simulators. Antwortformen wie firmware/n/components/n_kern/src/n_regel_api.c.
Nur für die Weboberfläche gedacht, keine Regelgüte.
"""
from __future__ import annotations

import importlib.util
import math
import re
import time
from pathlib import Path

WURZEL = Path(__file__).resolve().parents[2]
ZUSTAENDE = ["Start", "Selbsttest", "Einrichtung", "Standby", "Füllen", "Aufheizen", "Bereit", "Bezug", "Spülen", "Entkalken",
             "Eco", "Service", "Fehler"]
Z = {n.lower().replace("ü", "ue"): i for i, n in enumerate(ZUSTAENDE)}
SCHRITTE = ["–", "Anschlüsse prüfen", "Fühler kalt erkennen", "Siedepunkt messen", "Gegenprobe Manometer", "Dampfkessel füllen",
            "Kaffeekessel entlüften", "Heizströme messen", "Erstes Aufheizen", "Regler abstimmen", "Fertig"]
SCHRITT_NAME = ["keiner", "anschluesse", "ntc_kalt", "ntc_sieden", "manometer", "fuellen", "entlueften", "heizstrom", "aufheizen",
                "abstimmen", "fertig"]
AUSGANG = ["pumpe", "fuellventil", "festwasser", "tankventil", "ssr_kaffee", "ssr_dampf", "lebenszeichen", "status_led"]
EINGANG = ["hebel", "fuse_ext", "fuse_licht", "freigabe", "strom"]
# Zustände mit Netz hinter dem Hauptrelais (wie rk_kern.c hr_bedarf): Betrieb; Einrichtung nur in Schritten mit Last (nicht 2, 10)
BETRIEB = {4, 5, 6, 7, 8, 9, 10}
ERG = {0: "ok", 1: "abgelehnt", 2: "unbekannt", 3: "falscher Zustand", 4: "außerhalb der Grenzen", 5: "Fehler aktiv",
       6: "Ursache besteht noch", 7: "keine Kennlinie", 8: "Speichern fehlgeschlagen", 9: "Netzschalter der Maschine ist aus",
       99: "keine Antwort vom Regelrechner"}
HTTP = {0: 200, 4: 422, 2: 400, 8: 500, 99: 503}
ALLES_AUS = {4, 5, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 21, 22, 23, 24, 26, 27}
RUHE = {2, 3, 11, 12}
HINWEIS = {19, 21, 25}            # Originalplatine: verriegeln nicht, nichts geht aus (or_waechter.c)



_MUSTER = None


def diagnose_muster():
    """Antworten von /regel/diagnose, /regel/waage, /regel/bezug_plus, /mini/* aus dem echten Kern (Host-Test)."""
    global _MUSTER
    if _MUSTER is None:
        import json, os
        with open(os.path.join(os.path.dirname(__file__), "daten", "diagnose_muster.json"), encoding="utf-8") as f:
            _MUSTER = json.load(f)["antworten"]
    return _MUSTER

class Fehler(Exception):
    def __init__(self, status, text, code):
        self.status, self.text, self.code = status, text, code


def _einstellungen():
    # rr_einst.h mit eingesetzten Defines (Stromgrenze aus dem F3-Nennstrom), dieselbe Funktion wie für das Handbuch
    spec = importlib.util.spec_from_file_location("einst_tabelle", WURZEL / "firmware/gemeinsam/werkzeuge/einst_tabelle.py")
    et = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(et)
    t = et.einst_text()
    out = []
    for m in re.finditer(r'X\(RR_E_\w+,\s*"(\w+)",\s*(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*"([^"]*)",\s*(\d)\)', t):
        n, mi, ma, w, e, s = m.groups()
        out.append({"name": n, "min": int(mi), "max": int(ma), "werk": int(w), "einheit": e, "sicher": s == "1"})
    return out


def _originalplatine_kennt():
    """Einstellungen, die der Kern der Originalplatine führt (OR_W_LISTE, OR_L_LISTE und OR_B_LISTE in or_intern.h), auf alle anderen antwortet
    er mit RR_UNBEKANNT. takt_korrektur gehört dazu (Gesamtplan, „Takt bei 5 V“), ebenso das Vorbrühen (ab Hauptplatine 1.12)."""
    h = (WURZEL / "firmware/gemeinsam/rr_einst.h").read_text(encoding="utf-8")
    k = (WURZEL / "firmware/original/kern/or_intern.h").read_text(encoding="utf-8")
    listen = "".join(re.search(rf"#define {n}\(X\)((?:.*\\\n)*.*)", k).group(1) for n in ("OR_W_LISTE", "OR_L_LISTE", "OR_B_LISTE"))
    kurz = set(re.findall(r"X\((\w+)\)", listen))
    namen = dict(re.findall(r'X\(RR_E_(\w+),\s*"(\w+)"', h))
    fehlt = {x for x in kurz if x not in namen}
    if fehlt:
        raise ValueError("or_intern.h nennt Einstellungen, die rr_einst.h nicht kennt: " + ", ".join(sorted(fehlt)))
    return {namen[x] for x in kurz} | {"takt_korrektur", "vorbruehen_an", "vorbruehen_ms", "vorbruehen_pause_ms"}


def _fehlertexte():
    h = (WURZEL / "firmware/gemeinsam/rr_protokoll.h").read_text(encoding="utf-8")
    c = (WURZEL / "firmware/gemeinsam/rr_protokoll.c").read_text(encoding="utf-8")
    nr = {k: int(v) for k, v in re.findall(r"RR_F_(\w+) = (\d+)", h)}
    return {nr[k]: t for k, t in re.findall(r'case RR_F_(\w+): return "([^"]*)"', c) if k in nr}


class Regel:
    def __init__(self, start: str = "standby", faktor: float = 1.0, geraet: str = "ersatzplatine"):
        self.senden = True                 # False = N ohne Sendefreigabe: kein HALLO, keine Einstellungen, Befehle 409
        self.geraet = geraet               # Kennung aus HALLO_ANTWORT: ersatzplatine oder originalplatine
        self.original = geraet != "ersatzplatine"
        self.alles_aus = set(range(1, 28)) - HINWEIS if self.original else ALLES_AUS   # or_kern.c: jeder verriegelte Fehler schaltet alles aus
        self.firmware = "0.9"
        self.neustarts = 0                 # Neustarts auf Befehl, für platine_api.py
        self.info = _einstellungen()
        self.kennt = _originalplatine_kennt() if self.original else {e["name"] for e in self.info}
        self.fehlertext = _fehlertexte()
        if self.original:                  # ECO wie bei Rocket: 90 min (Gesamtplan, „ECO auf der Originalplatine“)
            self.info = [dict(e, werk=90) if e["name"] == "eco_nach_min" else e for e in self.info]
        self.einst = {e["name"]: e["werk"] for e in self.info}
        self.eco_ruhe = self.ruhe = 0.0    # s seit dem letzten Bezug und seit der letzten Bedienung (nur Originalplatine)
        self.weckbar = False               # Standby kam von ECO: Hebel hoch und runter schaltet wieder ein
        self.hebel_alt = False
        self.heiz_s = self.heiz_pause = 0.0   # Service: Heizung höchstens 10 s, danach 50 s Pause
        self.sim_faktor = faktor
        self.t = 20.0                      # Laufzeit des Regelrechners in s
        self.verbunden = True
        self.fern_ein = True
        self.zustand = Z["standby"]
        self.schritt = 0
        self.phase = 0
        self.schritt_seit = 0.0
        self.hebel_unten = None
        self.kaffee, self.dampf, self.platine = 24.0, 24.0, 27.0
        self.stell = [0, 0]
        # Eingriffe der Originalplatine wie n_eingriff.c: was gerade pausiert und die Zähler [Kaffee, Dampf]
        self.pause = [False, False]
        self.pausen, self.pulse, self.startproben = [0, 0], [0, 0], 0
        self.aus = 0                       # Bits Ausgänge
        self.service_seit = {}
        self.fehler_aktiv = 0
        self.fehler_verr = 0
        self.ereignisse: list = []
        self.ev_n = 0
        self.jobs: dict = {}
        self.job_n = 0
        self.strom_ma = 0                  # Gesamtstrom (U14), 0 bei offenem Hauptrelais
        self.schalter = True               # Netzschalter der Maschine (Signal über Optokoppler)
        self.eco = False
        self.ablauf_bis = 0.0
        self.at = None                     # (kessel, start, bis)
        self.at_stand = ["keine", "keine"]  # je Kessel: keine, laeuft, fertig, abgebrochen (wie nrk_json)
        self.at_alt = [None, None]          # Kp, Ki, Kd ×1000 vor dem Start (im echten System im Netzrechner gemerkt)
        self.at_schritt = 0                 # Einrichtungsschritt 9: 1 = Kaffeekessel läuft, 2 = Dampfkessel läuft
        self.ist_alt = [24.0, 24.0]
        self.dtemp = [0.0, 0.0]
        self.update = {"prozent": -1, "text": None, "angefordert": False}
        self.hebel_roh = 0
        self.leck_roh = 31200
        self.pumpe_s = 0
        self.tara = 0
        self.bild_crc = 0x3A9F51C2
        self.abbild_crc = 0x3A9F51C2
        self.einst["leck_an"] = 0
        if start == "einrichtung":
            self.einst.update(kennlinie_belegt=0, einrichtung_fertig=0)
            self.zustand = Z["einrichtung"]
        else:
            self._eingerichtet()
            self.kaffee, self.dampf = 93.0, 122.0
            if start == "bereit":
                self.zustand = Z["bereit"]
            elif start == "fehler":
                self._fehler_setzen(14, aktiv=False)
        self._ereignis(1, self.zustand, 0, 0)

    # ------------------------------------------------------------------ Hilfen
    def _eingerichtet(self):
        self.einst.update(ntc_kaffee_r25=47000, ntc_kaffee_b=3950, ntc_dampf_r25=47000, ntc_dampf_b=3950, kennlinie_belegt=1,
                          einrichtung_fertig=1, i_heiz_kaffee_ma=5200, i_heiz_dampf_ma=6100, hebel_oben_pegel=2)

    def _ereignis(self, art, a, b, c):
        self.ev_n += 1
        self.ereignisse.append({"nr": self.ev_n, "art": art, "laufzeit_ms": int(self.t * 1000), "a": a, "b": b, "c": c})
        del self.ereignisse[:-16]

    def _zustand_setzen(self, z):
        if z != self.zustand:
            self._ereignis(1, z, self.zustand, 0)
            self.zustand = z

    def _fehler_setzen(self, nr, aktiv=True):
        if self.original and nr in HINWEIS:   # nur aktiv, solange die Ursache besteht (or_waechter.c, or_ursachen)
            self.fehler_aktiv = self.fehler_aktiv & ~(1 << nr) | bool(aktiv) << nr
            return
        self.fehler_verr |= 1 << nr
        if aktiv:
            self.fehler_aktiv |= 1 << nr
        else:
            self.fehler_aktiv &= ~(1 << nr)
        self._ereignis(2, nr, 1, 0)
        if nr in self.alles_aus:
            self.stell = [0, 0]
            self._zustand_setzen(Z["fehler"])

    def service_grenze_s(self, a):
        """So lange bleibt ein Ausgang im Service höchstens an. Originalplatine: Heizung 2 s, sonst 5 s je Befehl, erneuerbar."""
        return 30 if not self.original else 2 if a in (4, 5) else 5

    def _original_takt(self, dt):
        """ECO, Auto-Standby, Wecken am Hebel und Heizpause im Service, wie im Kern der Originalplatine."""
        self.f21()
        z, hebel = self.zustand, bool(self.hebel_oben_sim)
        im_betrieb = z in (Z["fuellen"], Z["aufheizen"], Z["bereit"], Z["bezug"], Z["eco"])
        self.ruhe += dt
        self.eco_ruhe = 0.0 if z == Z["bezug"] or not im_betrieb else self.eco_ruhe + dt
        if hebel != self.hebel_alt:
            self.ruhe = 0.0
            if self.weckbar and not hebel and z == Z["standby"] and self.einst["kennlinie_belegt"]:
                self._zustand_setzen(Z["aufheizen"])
        self.hebel_alt = hebel
        if im_betrieb and z != Z["bezug"]:
            if self.einst["eco_an"] and self.eco_ruhe >= self.einst["eco_nach_min"] * 60 and self.ruhe >= 60:
                self._zustand_setzen(Z["standby"])
                self.weckbar = True
            elif self.einst["auto_standby_min"] and self.ruhe >= self.einst["auto_standby_min"] * 60:
                self._zustand_setzen(Z["standby"])
        elif z != Z["standby"]:
            self.weckbar = False
        self.heiz_pause = max(0.0, self.heiz_pause - dt)
        if z == Z["service"] and self.aus & 0x30:
            self.heiz_s += dt
            if self.heiz_s >= 10:
                self.aus &= ~0x30
                self.heiz_s, self.heiz_pause = 0.0, 50.0

    def f21(self):
        """Originalplatine: F21 steht, solange die Einrichtung nicht bestanden ist."""
        if self.original:
            self._fehler_setzen(21, not self.einst["kennlinie_belegt"])

    def _soll(self):
        d = self.einst["eco_absenkung"] / 100 if self.zustand == Z["eco"] else 0
        return self.einst["soll_kaffee"] / 100 - d, self.einst["soll_dampf"] / 100 - d

    def _fertig(self, nr, b, c):
        self._ereignis(6, nr, b, c)
        self.schritt = 0
        self.phase = 0

    def _ntc(self, t, k):
        r25 = self.einst.get("ntc_kaffee_r25" if k == 0 else "ntc_dampf_r25") or 47000
        b = self.einst.get("ntc_kaffee_b" if k == 0 else "ntc_dampf_b") or 3950
        return int(r25 * math.exp(b * (1 / (t + 273.15) - 1 / 298.15)))

    # ------------------------------------------------------------------ Takt
    def tick(self, dt: float):
        dt *= self.sim_faktor
        self.t += dt
        if self.original:
            self._original_takt(dt)
        z = self.zustand
        ziel = [24.0, 24.0]
        heizen = False
        if z in (Z["aufheizen"], Z["bereit"], Z["bezug"], Z["eco"], Z["spuelen"], Z["entkalken"]):
            ziel = list(self._soll())
            if self.einst["dampf_an"] == 0:
                ziel[1] = 24.0
            heizen = True
        if z == Z["einrichtung"] and self.schritt in (3, 4, 8, 9) and (self.phase >= 1 or self.schritt in (8, 9)):
            ziel = [60.0 if self.schritt == 8 else 93.0, {3: 100.0, 4: 120.0, 8: 90.0, 9: 122.0}[self.schritt]]
            heizen = True
        rk, rd = 0.33 * dt * 1.0, 0.16 * dt * 1.0
        for i, (t, zl, r) in enumerate(((self.kaffee, ziel[0], rk), (self.dampf, ziel[1], rd))):
            if heizen and t < zl:
                t = min(zl, t + r * 3)
            else:
                t = max(zl, t - 0.01 * dt * (t - 24) / 20 - 0.002 * dt)
            if i == 0:
                self.kaffee = t
            else:
                self.dampf = t
        self.stell = [0, 0]
        if heizen:
            self.stell = [100 if self.kaffee < ziel[0] - 0.3 else 12, 100 if self.dampf < ziel[1] - 0.3 and self.einst["dampf_an"] else 8]
        self.stell = [0 if p else s for s, p in zip(self.stell, self.pause)]
        self.platine = 27 + (self.kaffee - 24) * 0.04
        if z == Z["aufheizen"] and self.kaffee >= ziel[0] - 0.5 and (self.dampf >= ziel[1] - 0.5 or not self.einst["dampf_an"]):
            self._zustand_setzen(Z["bereit"])
        if z in (Z["spuelen"], Z["entkalken"]) and self.t >= self.ablauf_bis:
            self._zustand_setzen(Z["aufheizen"] if z == Z["spuelen"] else Z["standby"])
        self.aus = (self.aus & ~0x30) | (0x10 if self.stell[0] >= 100 else 0) | (0x20 if self.stell[1] >= 100 else 0) if z != Z["service"] else self.aus
        # Lastverteilung wie im Kern: ohne gelernte Heizströme oder zusammen über der Stromgrenze keine Überlappung,
        # der Kaffeekessel hat Vorrang
        ik, idd = self.einst["i_heiz_kaffee_ma"], self.einst["i_heiz_dampf_ma"]
        self.stromgrenze = z != Z["service"] and self.aus & 0x30 == 0x30 and \
            (not ik or not idd or 400 + ik + idd > self.einst["strom_max_ma"])
        if self.stromgrenze:
            self.aus &= ~0x20
        for a, seit in list(self.service_seit.items()):
            if self.t - seit > self.service_grenze_s(a):
                self.aus &= ~(1 << a)
                del self.service_seit[a]
        self.strom_ma = (400 + (5200 if self.aus & 0x10 else 0) + (6100 if self.aus & 0x20 else 0)) if self.hauptrelais() else 0
        for i, v in enumerate((self.kaffee, self.dampf)):
            self.dtemp[i] = (v - self.ist_alt[i]) / dt if dt > 0 else 0.0
            self.ist_alt[i] = v
        if self.at and self.t >= self.at[2]:
            self._at_fertig(self.at[0])
            self.at = None
        self._einrichtung_takt()
        if self.update["prozent"] >= 0:
            self.update["prozent"] = min(100, self.update["prozent"] + int(dt * 18) + 1)
            self.update["text"] = "schreibt" if self.update["prozent"] < 100 else "fertig"
            if self.update["prozent"] >= 100:
                self.update["angefordert"] = False
                self.bild_crc = self.abbild_crc
                self.update["prozent"] = -1
        self.hebel_roh = 1 if self.hebel_oben_sim else 0

    hebel_oben_sim = False
    vorbrueht = False
    _vor_bezug = None

    def bezug_modell(self, laeuft: bool):
        """Zieht das nachgebildete Modell einen Shot, steht auch die Hauptplatine im Zustand Bezug (und danach wieder wie davor)."""
        if laeuft and self.zustand in (Z["bereit"], Z["aufheizen"], Z["eco"]):
            self._vor_bezug = Z["aufheizen"] if self.zustand == Z["eco"] else self.zustand
            self._zustand_setzen(Z["bezug"])
        elif not laeuft and self._vor_bezug is not None:
            if self.zustand == Z["bezug"]:
                self._zustand_setzen(self._vor_bezug)
            self._vor_bezug = None

    def hauptrelais(self):
        """Hauptrelais zu (Netz hinter K6): Netzschalter ein und ein Zustand mit Last (wie hr_bedarf im Kern)."""
        if not self.schalter:
            return False
        z = self.zustand
        return (z in BETRIEB or self.at is not None or (z == Z["einrichtung"] and self.schritt not in (0, 2, 10)) or
                (z == Z["service"] and bool(self.aus & 0x3F)))

    def _netz_json(self):
        hr = self.hauptrelais()
        return {"schalter": self.schalter, "hauptrelais_soll": hr, "hauptrelais_ist": hr, "lasten_frei": hr}

    def _at_merken(self, i):
        """Reglerwerte vor dem Start merken (der Netzrechner tut das, siehe n_regel_at_merken)."""
        k = ("kaffee", "dampf")[i]
        self.at_alt[i] = [self.einst[f"{k}_kp"], self.einst[f"{k}_ki"], self.einst[f"{k}_kd"]]
        self.at_stand[i] = "laeuft"

    def _at_fertig(self, i):
        k = ("kaffee", "dampf")[i]
        # neue Werte: etwas anders als die alten, damit der Vergleich sichtbar ist
        alt = self.at_alt[i] or [self.einst[f"{k}_kp"], self.einst[f"{k}_ki"], self.einst[f"{k}_kd"]]
        neu = [int(alt[0] * 0.93) + 12, max(1, int(alt[1] * 0.9) + 3), int(alt[2] * 0.95) + 100]
        self.einst[f"{k}_kp"], self.einst[f"{k}_ki"], self.einst[f"{k}_kd"] = neu
        self.at_stand[i] = "fertig"
        self._ereignis(7, i, neu[0], neu[1])

    def _pid(self):
        """Anteile je Kessel in % (vereinfacht: Summe = Stellgröße, D aus der Temperaturänderung, Vorsteuerung nur beim Bezug)."""
        aus = {}
        soll = self._soll()
        ist = (self.kaffee, self.dampf)
        for i, k in enumerate(("kaffee", "dampf")):
            kp, kd = self.einst[f"{k}_kp"] / 1000.0, self.einst[f"{k}_kd"] / 1000.0
            stell = float(self.stell[i])
            vor = float(self.einst["vorsteuerung_prozent"]) if i == 0 and self.zustand == Z["bezug"] else 0.0
            p = max(-100.0, min(100.0, kp * (soll[i] - ist[i])))
            d = max(-100.0, min(100.0, -kd * self.dtemp[i])) + 0.0
            if abs(d) < 0.05:
                d = 0.0
            ii = max(0.0, min(100.0, stell - p - d - vor))
            aus[k] = {"p": round(p, 1) + 0.0, "i": round(ii, 1), "d": round(d, 1) + 0.0, "vor": round(vor, 1)}
        return aus

    def _abstimmung_roh(self):
        if not self.at:
            return {"kessel": None, "zyklus": 0, "zyklen": 3, "amplitude_k": 0.0, "periode_s": 0.0, "rest_s": 0}
        i, start, bis = self.at
        f = min(0.999, (self.t - start) / max(1.0, bis - start))
        zyk = int(f * 3)
        return {"kessel": ("kaffee", "dampf")[i], "zyklus": zyk, "zyklen": 3,
                "amplitude_k": round(0.6 + 0.35 * min(zyk + f * 3 - zyk, 3) / 3 + 0.4 * f, 2) if f > 0.05 else 0.0,
                "periode_s": round(35.0 + 4.0 * f, 1) if zyk >= 1 else 0.0, "rest_s": int(2400 - (self.t - start))}

    def _einrichtung_takt(self):
        s, dt = self.schritt, self.t - self.schritt_seit
        if s == 2 and dt > 3:
            self.einst.update(ntc_kaffee_r25=47000, ntc_dampf_r25=47000)
            self._fertig(2, 0, 47000)
        elif s == 3 and self.phase == 1 and dt > 8:
            self.einst.update(ntc_kaffee_b=3950, ntc_dampf_b=3950)
            self._fertig(3, 0, 3950)
        elif s == 4 and self.phase == 1 and dt > 4:
            self.phase, self.schritt_seit = 2, self.t      # im Band, 30 s halten (hier verkürzt)
        elif s == 4 and self.phase == 2 and dt > 4:
            self.phase = 3
        elif s == 5 and dt > 4:
            self._fertig(5, 0, 0)
        elif s == 7 and dt > 16:
            self.einst.update(i_heiz_kaffee_ma=5200, i_heiz_dampf_ma=6100)
            self._fertig(7, 0, 14000)
        elif s == 8 and dt > 10:
            self.einst.update(rate_kaffee_mk_s=330, rate_dampf_mk_s=160)
            self._fertig(8, 0, 330)
        elif s == 9 and not self.at_schritt:
            self.at_schritt = 1
            for i in (0, 1):
                self._at_merken(i)
            self.at = (0, self.t, self.t + 24)
        elif s == 9 and self.at is None and self.at_schritt == 1:
            self.at_schritt = 2
            self.at = (1, self.t, self.t + 24)
        elif s == 9 and self.at is None and self.at_schritt == 2:
            self.at_schritt = 0
            self._fertig(9, 0, 0)

    # ------------------------------------------------------------------ JSON
    def _t(self, v):
        return None if v is None else round(v, 2)

    def _fehlerliste(self):
        out = []
        for n in range(1, 28):
            if (self.fehler_aktiv | self.fehler_verr) >> n & 1:
                out.append({"nr": n, "text": self.fehlertext.get(n, "Unbekannter Fehler"), "aktiv": bool(self.fehler_aktiv >> n & 1),
                            "verriegelt": bool(self.fehler_verr >> n & 1)})
        return out

    def _druck(self):
        return [int(max(0, (self.dampf - 100) * 40)) if self.einst["druck1_bereich_mbar"] else None, None, None]

    def json(self):
        d = self._json()
        if self.geraet != "ersatzplatine":   # Originalplatine: ohne Strommessung, Drücke, Platinenfühler, Signale der Netzseite
            d["strom_ma"] = {"maschine": None}
            d["druck_mbar"] = [None, None, None]
            d["temperatur"]["platine"] = None
            tank = self.einst["wasserquelle"] == 1   # eine Sonde: im Tank oder als Lecksensor (or_kern.c, sonden_100ms)
            leck = self.einst["leck_an"] and not tank
            d["sonden"].update(tank=d["sonden"]["tank"] if tank else "aus",
                               leck="aus" if not leck else "nass" if self.fehler_aktiv >> 14 & 1 else "trocken")
            d["netz"] = {x: False for x in d["netz"]}
        if not self.senden:   # ohne HALLO: nur, was STATUS und EREIGNIS von selbst liefern
            d.update(stufe="verbindet", einstellungen_komplett=False, einstellungen_gelesen=0)
            d["stm32"] = {"hallo": False, "update_prozent": -1, "update_text": None}
        return d

    def _json(self):
        e = self.einst
        soll = self._soll()
        flags = {"kennlinie": bool(e["kennlinie_belegt"]), "einrichtung_offen": not e["einrichtung_fertig"], "verbindung": True,
                 "service": self.zustand == Z["service"], "stromgrenze": bool(getattr(self, "stromgrenze", False)), "selbsttest_ok": True}
        d = {"geraet": self.geraet, "senden": self.senden, "verbunden": self.verbunden, "stufe": "bereit" if self.verbunden else "verbindet", "status_alter_ms": 80,
             "einstellungen_komplett": True, "einstellungen_gelesen": len(self.kennt), "einstellungen_gesamt": len(self.info),
             "stm32": {"hallo": True, "firmware": self.firmware, "bild_crc": self.bild_crc, "reset_ursache": 1, "einstellungen_version": 1,
                       "protokoll": 1, "update_prozent": self.update["prozent"], "update_text": self.update["text"]},
             "zaehler": {"rahmen_gut": int(self.t * 10), "crc_fehler": 0, "laengen_fehler": 0, "versions_fehler": 0,
                         "status": int(self.t * 10), "hallos": 1, "verluste": 0, "antworten": self.job_n, "zeitueberschreitungen": 0,
                         "fremde": 0, "doppelte": 0},
             "zustand": {"nr": self.zustand, "text": ZUSTAENDE[self.zustand]},
             "schritt": {"nr": self.schritt, "text": SCHRITTE[self.schritt]}, "flags": flags,
             "temperatur": {"kaffee": self._t(self.kaffee), "dampf": self._t(self.dampf), "ntc3": None, "platine": self._t(self.platine)},
             "soll_wirksam": {"kaffee": self._t(soll[0]), "dampf": self._t(soll[1])},
             "stell_prozent": {"kaffee": self.stell[0], "dampf": self.stell[1]},
             "ausgaenge": {n: bool(self.aus >> i & 1) for i, n in enumerate(AUSGANG)},
             "eingaenge": {"hebel": bool(self.hebel_roh), "fuse_ext": True, "fuse_licht": True, "freigabe": True, "strom": True},
             "netz": self._netz_json(),
             "sonden": {"kessel": "nass", "tank": "nass", "leck": "trocken" if e["leck_an"] else "aus"},
             "druck_mbar": self._druck(),
             "strom_ma": {"maschine": self.strom_ma}, "bezug": {"dauer_s": 0.0, "vorbrueht": self.vorbrueht, "ml": 0.0, "gramm": None},
             "v5_mv": 5010, "frei_mv": 4980, "pumpe_s": self.pumpe_s, "pumpe_pwm": self._pumpe_pwm(), "fehler": self._fehlerliste(),
             "abstimmung": {k: {"stand": self.at_stand[i], "alt": self.at_alt[i]} for i, k in enumerate(("kaffee", "dampf"))}}
        if self.original:
            paar = lambda w: {"kaffee": w[0], "dampf": w[1]}
            d["eingriffe"] = {"pause": paar(self.pause), "pausen": paar(self.pausen), "pulse": paar(self.pulse), "startproben": self.startproben}
        return d

    def es_phase(self):
        """Phase im laufenden Schritt wie rk_einricht.c (siehe protokoll/regel_protokoll.md); außerhalb 0."""
        s, dt = self.schritt, self.t - self.schritt_seit
        if s in (3, 4):
            return self.phase
        if s == 7:
            return 0 if dt < 2 else 1 if dt < 8 else 2 if dt < 10 else 3
        if s == 8:
            return 0 if dt < 1 else 1
        if s == 9:
            return 0 if dt < 1 else 1 if dt < 6 else 2
        return 0

    def roh(self):
        return {"da": True, "alter_ms": 210, "r_ntc_ohm": [self._ntc(self.kaffee, 0), self._ntc(self.dampf, 1), 4294967295],
                "r_platine_ohm": self._ntc(self.platine, 0), "sonde_hub": [6200, 5900], "leck_promille": 1000,
                "druck_mv": [int(500 + max(0, (self.dampf - 100)) * 20), 0, 0], "vdda_mv": 3296, "strom_ma": self.strom_ma,
                "strom_mitte_mv": 1503, "fluss_impulse": 0, "waage_roh": None, "hebel_roh": self.hebel_roh, "leck_roh": self.leck_roh, "es_phase": self.es_phase(),
                "pid": self._pid(), "abstimmung": self._abstimmung_roh()}

    def status(self):
        j = self.json()
        return {"da": True, "alter_ms": 80, "anzahl": int(self.t * 10), "laufzeit_ms": int(self.t * 1000), "zustand": self.zustand,
                "zustand_text": j["zustand"]["text"], "schritt": self.schritt, "schritt_text": SCHRITTE[self.schritt],
                "fehler_aktiv": self.fehler_aktiv, "fehler_verriegelt": self.fehler_verr, "t_kaffee": j["temperatur"]["kaffee"],
                "t_dampf": j["temperatur"]["dampf"], "stell_kaffee": self.stell[0], "stell_dampf": self.stell[1],
                "ausgaenge": self.aus, "druck_mbar": j["druck_mbar"], "fehler": j["fehler"]}

    def _einst_json(self, i):
        e = self.info[i]
        gelesen = self.senden and e["name"] in self.kennt   # Unbekanntes bleibt ungelesen, wie in n_regel.c
        return {"schluessel": i, "name": e["name"], "wert": self.einst[e["name"]] if gelesen else None, "min": e["min"], "max": e["max"], "werk": e["werk"],
                "einheit": e["einheit"], "sicher": e["sicher"], "gelesen": gelesen}

    def stm32(self):
        return {"hallo": True, "laeuft": {"firmware": self.firmware, "bild_crc": self.bild_crc},
                "abbild": {"groesse": 41872, "crc": self.abbild_crc, "abweichend": self.bild_crc != self.abbild_crc},
                "update_prozent": self.update["prozent"], "update_text": self.update["text"], "update_angefordert": self.update["angefordert"]}

    # ------------------------------------------------------------------ Aufträge
    def _job(self, art, **kw):
        self.job_n += 1
        self.jobs[self.job_n] = dict(kw, art=art, job=self.job_n, real=time.time() + 0.4)
        for k in sorted(self.jobs)[:-8]:
            del self.jobs[k]
        return 202, {"job": self.job_n, "ok": None, "ergebnis": "wartet auf den Regelrechner"}

    def _job_antwort(self, nr):
        j = self.jobs.get(nr)
        if not j:
            raise Fehler(404, "Auftrag unbekannt oder schon verdrängt", "nicht_gefunden")
        if time.time() < j["real"]:
            return 202, {"job": nr, "ok": None, "ergebnis": "wartet auf den Regelrechner"}
        erg = j["erg"]
        o = {"job": nr, "ok": erg == 0, "code": erg, "ergebnis": ERG[erg]}
        if j["art"] == "befehl":
            o.update(befehl=j["befehl"], arg=j["arg"])
        else:
            o.update(name=j["name"], gewuenscht=j["arg"], wert=j["wert"], min=j["min"], max=j["max"], einheit=j["einheit"])
        return HTTP.get(erg, 409), o

    # ------------------------------------------------------------------ Befehle
    def _pumpe_pwm(self):
        """Steuerwert der Pumpe in % (rr_status_t.pumpe_pwm): None = PWM-Modus aus (0xFF), sonst 0 ohne Pumpe, 100 bei laufender Pumpe."""
        if not self.einst["pumpe_pwm_modus"]:
            return None
        return int(self.einst["pumpe_bezug_prozent"]) if self.aus & 1 else 0

    def _befehl(self, b, k):
        z = self.zustand
        self.ruhe = 0.0
        if b in ("standby", "service", "neustart", "ein"):
            self.weckbar = False
        if self.original and b in ("spuelen", "entkalken", "einrichtung", "eingabe", "tara", "abstimmen"):
            return 2                       # gibt es auf der Originalplatine nicht (or_befehl)
        if b == "bezug_stop":   # nur im laufenden Bezug (RR_B_BEZUG_STOP): Pumpe aus, bis der Hebel wieder unten ist
            if z != Z["bezug"]:
                return 3
            self.aus &= ~1
            return 0
        if b in ("ein", "entkalken") and not self.schalter:
            return 9
        if b == "ein":
            if self.fehler_verr & sum(1 << n for n in self.alles_aus):
                return 5
            if not self.einst["kennlinie_belegt"]:
                return 7
            if z in (Z["standby"], Z["eco"]):
                self._zustand_setzen(Z["aufheizen"])
                return 0
            return 3
        if b == "standby":
            if z in (Z["einrichtung"], Z["fehler"]):
                return 3
            self.schritt = 0
            self._zustand_setzen(Z["standby"])
            return 0
        if b == "eco":
            if k.get("an", True):
                if z != Z["bereit"]:
                    return 3
                self._zustand_setzen(Z["eco"])
            elif z == Z["eco"]:
                self._zustand_setzen(Z["aufheizen"])
            return 0
        if b == "quittieren":
            nr = k.get("fehler")
            maske = self.fehler_verr if nr is None else (1 << nr) & self.fehler_verr
            if not maske:
                return 0 if nr is None else 1
            if maske & self.fehler_aktiv:
                return 6
            for n in range(1, 28):
                if maske >> n & 1:
                    self._ereignis(2, n, 0, 0)
            self.fehler_verr &= ~maske
            if z == Z["fehler"] and not (self.fehler_verr & sum(1 << n for n in self.alles_aus)):
                self._zustand_setzen(Z["standby"] if self.original or self.einst["kennlinie_belegt"] else Z["einrichtung"])
            return 0
        if b in ("spuelen", "entkalken"):
            if z not in (Z["standby"], Z["bereit"], Z["aufheizen"]):
                return 3
            self.ablauf_bis = self.t + (25 if b == "spuelen" else 60)
            self._zustand_setzen(Z["spuelen"] if b == "spuelen" else Z["entkalken"])
            return 0
        if b == "abbruch":
            if self.schritt:
                self._fertig(self.schritt, 1, 0)
            elif z in (Z["spuelen"], Z["entkalken"]):
                self._zustand_setzen(Z["standby"])
            for i in (0, 1):
                if self.at_stand[i] == "laeuft":
                    self.at_stand[i] = "abgebrochen"
            self.at = None
            self.at_schritt = 0
            return 0
        if b == "einrichtung":
            return self._einr_start(k["schritt"])
        if b == "eingabe":
            return self._eingabe(k["wert"])
        if b == "service":
            if k.get("an", True):
                if z not in ((Z["standby"], Z["service"]) if self.original else RUHE) or \
                        z == Z["fehler"] and self.fehler_verr & sum(1 << n for n in self.alles_aus):
                    return 3
                self.schritt = 0
                self._zustand_setzen(Z["service"])
            elif z == Z["service"]:
                self.aus &= 0xC0
                self._zustand_setzen(Z["standby"])
            else:
                return 3
            return 0
        if b == "ausgang":
            if z != Z["service"]:
                return 3
            a = k["ausgang"]
            a = AUSGANG.index(a) if isinstance(a, str) else a
            if a in (6, 7):
                return 1
            if self.original and a not in (0, 1, 2, 4, 5):
                return 1
            if k.get("an") and a in (4, 5) and not self.einst["kennlinie_belegt"] and not self.original:   # dort die Zuordnungsprobe
                return 7
            if k.get("an") and not self.schalter:
                return 9
            if k.get("an") and self.original and a in (4, 5) and self.heiz_pause > 0:
                return 1
            if k.get("an"):
                if self.original:          # jeder Ausgang einzeln
                    self.aus &= 0xC0
                    self.service_seit.clear()
                self.aus |= 1 << a
                self.service_seit[a] = self.t
            else:
                self.aus &= ~(1 << a)
                self.service_seit.pop(a, None)
            return 0
        if b == "tara":
            self.tara = 1
            return 1   # keine Waage
        if b == "abstimmen":
            if z not in (Z["bereit"], Z["aufheizen"]):
                return 3
            i = 0 if k["kessel"] in ("kaffee", 0) else 1
            self._at_merken(i)
            self.at = (i, self.t, self.t + 45)
            return 0
        if b == "neustart":
            if z not in RUHE:
                return 3
            self.t = 5.0
            self.neustarts += 1
            self._ereignis(2, 20, 1, 0)
            if not self.original:              # dort nur nach Watchdog oder Unterspannung (or_kern.c, or_init)
                self.fehler_verr |= 1 << 20
            return 0
        if b == "werkseinstellung":
            if z not in RUHE or z == Z["service"]:
                return 3
            for e in self.info:
                self.einst[e["name"]] = e["werk"]
            self.schritt = 0
            self._zustand_setzen(z if z == Z["fehler"] else Z["standby"] if self.original else Z["einrichtung"])
            return 0
        return 2

    def _einr_start(self, s):
        if self.schritt:
            return 3
        if self.zustand not in RUHE and not (s == 10):
            return 3
        e = self.einst
        if s not in (1, 2, 10) and not self.schalter:   # Schritte mit Last brauchen den Netzschalter (Schritt 1 prüft ihn)
            return 9
        if s == 2 and self.t > 300:
            return 1
        if s == 3 and not e["ntc_kaffee_r25"]:
            return 1
        if s in (4, 7, 8, 9, 10) and not e["kennlinie_belegt"] and s != 4:
            return 7
        if s == 10:
            if not e["hebel_oben_pegel"]:
                return 1
            e["einrichtung_fertig"] = 1
            self._ereignis(6, 10, 0, 0)
            self._zustand_setzen(Z["aufheizen"])
            return 0
        if s == 8 and self.kaffee > 38:
            return 1
        if s == 4:
            e["kennlinie_belegt"] = 0
        if self.zustand != Z["einrichtung"] and self.zustand != Z["service"]:
            self._zustand_setzen(Z["einrichtung"])
        self.schritt, self.phase, self.schritt_seit, self.hebel_unten = s, 0, self.t, None
        if s == 5:
            pass
        return 0

    def _eingabe(self, v):
        s, e = self.schritt, self.einst
        if s == 1:
            if v == 3:
                if not e["leck_an"]:
                    return 1
                e["leck_trocken"] = self.leck_roh
                self._ereignis(8, 4, self.hebel_roh, self.leck_roh)
                return 0
            if v == 1:
                self.hebel_unten = self.hebel_roh
                self._ereignis(8, 1, self.hebel_roh, 0)
                return 0
            if v == 2:
                if self.hebel_unten is None:
                    return 3
                if self.hebel_roh == self.hebel_unten:
                    self._ereignis(8, 3, self.hebel_roh, 0)
                    return 1
                e["hebel_oben_pegel"] = 2 if self.hebel_roh else 1
                self._ereignis(8, 2, self.hebel_roh, e["hebel_oben_pegel"])
                self._fertig(1, 0, e["hebel_oben_pegel"])
                return 0
            return 1
        if s == 3 and self.phase == 0 and v == 1:
            self.phase, self.schritt_seit = 1, self.t
            return 0
        if s == 4:
            if self.phase == 0 and v == 1:
                self.phase, self.schritt_seit = 1, self.t
                return 0
            if self.phase == 3:
                if abs(v - 1000) > 200:
                    self._fertig(4, 4, 0)
                    e["ntc_kaffee_r25"] = e["ntc_dampf_r25"] = 0
                else:
                    e["kennlinie_belegt"] = 1
                    self._fertig(4, 0, v - 1000)
                return 0
            return 3
        if s == 6 and v == 1:
            self._fertig(6, 0, int(self.t - self.schritt_seit))
            return 0
        return 3

    # ------------------------------------------------------------------ API
    def api(self, methode, r, q, k, quelle, kern):
        """r = Pfad ab „regel“. Gibt (status, objekt) zurück."""
        p = r[6:] if len(r) > 5 else ""
        try:
            return self._api(methode, p, k, quelle, kern)
        except Fehler as f:
            return f.status, {"fehler": f.text, "code": f.code}

    def _api(self, m, p, k, quelle, kern):
        if m != "GET" and kern.sperre and quelle != "lokal":
            raise Fehler(423, "gesperrt", "gesperrt")
        if p == "sim" and m == "POST":
            return self._sim(k or {})
        if m == "GET":
            if not p:
                return 200, self.json()
            if p == "status":
                return 200, self.status()
            if p == "roh":
                return 200, self.roh()
            if p == "einstellungen":
                return 200, {"komplett": self.senden, "gelesen": len(self.kennt) if self.senden else 0, "gesamt": len(self.info),
                             "einstellungen": [self._einst_json(i) for i in range(len(self.info))]}
            if p.startswith("einstellungen/"):
                for i, e in enumerate(self.info):
                    if e["name"] == p[14:]:
                        return 200, self._einst_json(i)
                raise Fehler(404, "Einstellung unbekannt", "nicht_gefunden")
            if p.startswith("job/"):
                try:
                    return self._job_antwort(int(p[4:]))
                except ValueError:
                    raise Fehler(404, "Auftrag unbekannt", "nicht_gefunden")
            if p == "ereignisse":
                return 200, {"anzahl": self.ev_n, "ereignisse": list(self.ereignisse)}
            if p == "stm32" and self.geraet == "ersatzplatine":
                return 200, self.stm32()
            if p == "stm32":
                raise Fehler(404, "keine Ersatzplatine: kein STM32", "kein_stm32")
            if p in ("diagnose", "waage", "bezug_plus"):   # Musterdaten aus dem echten Kern (daten/diagnose_muster.json)
                d = diagnose_muster()["regel/" + p]
                if p == "diagnose" and self.geraet != "ersatzplatine":   # ohne Strommessung gibt es die Warnungen dazu nicht
                    d = {**d, "warnungen": [{**w, "text": w["text"].replace(", Handbuch und Diagnose zeigen den Weg", "")}
                                            for w in d["warnungen"] if w["id"] in ("diag_neustarts", "diag_fehler", "diag_fuellventil", "diag_nachfuellen", "diag_zulauf")],
                         "fehler": [f for f in d["fehler"] if f["nr"] != 14 or self.einst["leck_an"]]}
                return 200, d
            raise Fehler(404, "unbekannter Pfad", "pfad")
        if not self.senden and (m == "PUT" or p == "befehl"):
            raise Fehler(409, "Senden an die Maschine ist nicht freigegeben", "sendefreigabe")
        if m == "PUT" and p.startswith("einstellungen/"):
            return self._put(p[14:], k)
        if m == "POST" and p == "diagnose/messfahrt":
            if (k or {}).get("aktion") not in ("start", "stopp", "verwerfen"):
                raise Fehler(400, "aktion: start, stopp oder verwerfen", "aktion")
            return 200, {"ok": True, "text": "Simulator: Messfahrt wird nicht gerechnet, Anzeige zeigt Musterdaten"}
        if m == "POST" and p == "befehl":
            return self._post(k, quelle)
        if m == "POST" and p == "stm32/update" and self.geraet != "ersatzplatine":
            raise Fehler(404, "keine Ersatzplatine: kein STM32", "kein_stm32")
        if m == "POST" and p == "stm32/update":
            if self.update["prozent"] >= 0 or self.update["angefordert"]:
                raise Fehler(409, "Update läuft schon oder ist angefordert", "laeuft")
            if self.zustand not in (Z["standby"], Z["einrichtung"], Z["fehler"]) and not (k or {}).get("erzwingen"):
                raise Fehler(409, "Update nur im Standby (erzwingen=true setzt den Regelrechner dafür trotzdem zurück)", "nicht_standby")
            self.abbild_crc = 0x3A9F51C3 if self.bild_crc == 0x3A9F51C2 else 0x3A9F51C2
            self.update.update(prozent=0, text="startet", angefordert=True)
            return 202, {"ok": True, "text": "Update angefordert, Stand unter GET /api/v1/regel/stm32"}
        raise Fehler(404, "unbekannter Pfad", "pfad")

    def _put(self, name, k):
        idx = next((i for i, e in enumerate(self.info) if e["name"] == name), None)
        if idx is None:
            raise Fehler(404, "Einstellung unbekannt", "nicht_gefunden")
        w = (k or {}).get("wert")
        if isinstance(w, bool) or not isinstance(w, (int, float)) or w != int(w):
            raise Fehler(400, "wert muss eine ganze Zahl sein", "wert")
        e, w = self.info[idx], int(w)
        if not e["min"] <= w <= e["max"]:
            raise Fehler(422, f"Wert außerhalb {e['min']}…{e['max']} {e['einheit']}", "grenze")
        if not self.verbunden:
            raise Fehler(503, "Regelrechner nicht verbunden", "nicht_verbunden")
        erg = 0
        if name not in self.kennt:
            erg = 2
        elif e["sicher"] and (self.zustand not in RUHE or self.schritt):
            erg = 3
        else:
            self.einst[name] = w
        st, o = self._job("einst", erg=erg, name=name, arg=w, wert=self.einst[name], min=e["min"], max=e["max"], einheit=e["einheit"])
        return st, o

    def _post(self, k, quelle):
        b = (k or {}).get("befehl")
        if not isinstance(b, str):
            raise Fehler(400, "befehl fehlt", "befehl")
        if b not in ("ein standby eco quittieren spuelen entkalken abbruch einrichtung eingabe service ausgang tara abstimmen "
                     "neustart werkseinstellung bezug_stop").split():
            raise Fehler(400, "befehl unbekannt", "befehl")
        if b == "quittieren" and "fehler" in k and not 1 <= k["fehler"] <= 27:
            raise Fehler(422, "fehler: Nummer 1…27", "fehler")
        if b == "ausgang" and not (k.get("ausgang") in AUSGANG or isinstance(k.get("ausgang"), int)):
            raise Fehler(422, "ausgang unbekannt", "ausgang")
        if b == "einrichtung" and not (isinstance(k.get("schritt"), int) and 1 <= k["schritt"] <= 10):
            if k.get("schritt") in SCHRITT_NAME[1:]:
                k["schritt"] = SCHRITT_NAME.index(k["schritt"])
            else:
                raise Fehler(422, "schritt unbekannt", "schritt")
        if b == "eingabe" and not isinstance(k.get("wert"), int):
            raise Fehler(400, "wert fehlt (ganze Zahl, z. B. Manometer in mbar)", "wert")
        if b == "abstimmen" and k.get("kessel") not in ("kaffee", "dampf", 0, 1):
            raise Fehler(422, "kessel muss kaffee oder dampf sein", "kessel")
        if b == "werkseinstellung" and k.get("bestaetigt") is not True:
            raise Fehler(422, "Werkseinstellung löscht die Kennlinien: bestaetigt=true nötig", "bestaetigung")
        startet = b in ("ein", "spuelen", "entkalken", "einrichtung", "eingabe", "abstimmen") or (b == "eco" and not k.get("an", True)) \
            or (b == "service" and k.get("an", True)) or (b == "ausgang" and k.get("an"))
        if startet and not self.fern_ein:
            raise Fehler(403, "Fern-Ein nicht freigegeben", "fern_ein")
        if not self.verbunden:
            raise Fehler(503, "Regelrechner nicht verbunden", "nicht_verbunden")
        erg = self._befehl(b, k)
        return self._job("befehl", erg=erg, befehl=b, arg=0)

    def _sim(self, k):
        """Steuerung nur im Simulator: {fehler: n, aktiv: bool} | {zustand: name} | {fern_ein: bool} | {verbunden: bool} | {hebel: bool}
        | {schalter: bool} (Netzschalter der Maschine: aus = Standby, Lasten aus; ein = Start wie das Original)."""
        if "fehler" in k:
            if k["fehler"] == 0:
                self.fehler_aktiv = self.fehler_verr = 0
                if self.zustand == Z["fehler"]:
                    self._zustand_setzen(Z["standby"])
            else:
                self._fehler_setzen(int(k["fehler"]), bool(k.get("aktiv", True)))
        if "zustand" in k:
            self._zustand_setzen(Z[k["zustand"]])
        for n in ("fern_ein", "verbunden"):
            if n in k:
                setattr(self, n, bool(k[n]))
        if "hebel" in k:
            self.hebel_oben_sim = bool(k["hebel"])
        if "schalter" in k:
            an = bool(k["schalter"])
            if not an and self.schalter:
                if self.schritt not in (0, 1, 2, 10):   # wie schritt_braucht_schalter im Kern: Anschlüsse prüft den Schalter selbst
                    self._fertig(self.schritt, 9, 0)
                if self.zustand in BETRIEB:
                    self._zustand_setzen(Z["standby"])
                if self.zustand == Z["service"]:
                    self.aus &= 0xC0
                self.at = None
            elif an and not self.schalter and self.zustand == Z["standby"] and self.einst["kennlinie_belegt"] and \
                    not self.fehler_verr & sum(1 << n for n in self.alles_aus):
                self._zustand_setzen(Z["aufheizen"])
            self.schalter = an
        if "leck_an" in k:
            self.einst["leck_an"] = int(bool(k["leck_an"]))
        return 200, {"ok": True}
