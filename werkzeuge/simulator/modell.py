"""Maschinenmodell der Rocket R58 für den Simulator. ALLES FIKTIV, nur plausibel.

- Kaffeekessel klein (1200 W), Dampfkessel groß (1400 W), Raum 21 °C
- Zweipunktregelung mit Hysterese → Heizpulse, Abkühlen nach Newton
- Bezug: kaltes Wasser senkt die Kaffeetemperatur um etwa 3–4 K
- Standby: Heizungen aus. ECO (fiktiv): Dampfkessel aus. Fehler: Heizungen aus
- Uhr der Maschine geht 55 min vor (wie die echte Maschine am 07.12.2026)
- Leistung und Energie für den fiktiven Shelly, Box-Felder für die fiktive Box

Die Rohwerte entstehen NICHT hier, sondern im Kodierer (kodec.Kodierer) aus
wahrheit(); hier stehen nur die festen VPs, deren Bedeutung schon bekannt ist
(Uhr, Startkennung, Einstellungsblock, Kalender, Init-Tabelle).
"""
from __future__ import annotations

import random
from datetime import datetime, timedelta

RAUM = 21.0
C_KAFFEE = 16100.0     # J/K  (fiktiv: ~18 min von 21 °C bis Z)
C_DAMPF = 14400.0      # J/K
K_KAFFEE = 0.80        # W/K  Verlust nach Newton
K_DAMPF = 0.75         # W/K
P_KAFFEE = 1200.0      # W
P_DAMPF = 1400.0       # W
P_BEZUG_VERLUST = 3000.0   # W: kaltes Wasser im Kaffeekessel während des Bezugs
P_PUMPE = 60.0
P_ELEKTRONIK = 4.0
P_STANDBY = 1.0
UHR_VOR_S = 3300       # 55 min
START_DAUER_S = 4.0    # so lange nur Startrahmen (VP 1041) nach Netz-Ein
VP_FIKTIV_AUSSERHALB = 0x1030  # fiktiv: Zähler, der in keinem Vertrag steht (Analyse-Seite)


class Modell:
    def __init__(self, ms: int, rng: random.Random | None = None):
        self.rng = rng or random.Random(58)
        self.netz = True
        self.standby = False
        self.eco = False
        self.dampf_schalter = True
        self.soll_k = 96
        self.soll_d = 124
        self.t_k = RAUM
        self.t_d = RAUM
        self.heiz_k = False
        self.heiz_d = False
        self.fehler = 0
        self.bezug_start_ms: int | None = None
        self.bezug_ende_ms: int | None = None
        # Echte Maschine: Seite 3 bleibt nach dem Bezug etwa 5 s stehen, der
        # Shot-Timer behält seinen letzten Wert. Der Demo-Vertrag kennt beides nicht (0).
        self.nachlauf_ms = 0
        self.letzte_shot_s = 0
        self.vorbrueh_ms = 0             # Vorbrühen der eigenen Software: Pumpe und Pause zusammen, 0 = aus (setzt kern.py)
        self.ohne_antwort = False        # niemand antwortet der Platine (leitung.c ohne Sendefreigabe): nur Startrahmen
        self.start_bis_ms: int | None = None
        self.abriss_bis_ms: int | None = None
        self.uhr_vor_s = UHR_VOR_S
        self.seite = 2
        self.leistung = 0.0
        self.energie_heute_wh = 0.0
        self.energie_tag = datetime.fromtimestamp(ms / 1000).date()
        self.pumpenzaehler = 0
        self.puffer = 0x992E
        # Taste am Original-Display: Code steht kurz in VP 0x1000 (Maschine quittiert mit 0)
        self.taste_code = 0
        self.taste_bis_ms: int | None = None
        # fiktive Box
        self.box = {"modus": "PASSIV", "freigabe": "unscharf",
                    "latch": False, "gesperrt": False, "original_schalter": False}

    # ------------------------------------------------------------ Bedienung
    def netz_ein(self, ms: int) -> None:
        if not self.netz:
            self.netz = True
            self.standby = False
            self.start_bis_ms = ms + int(START_DAUER_S * 1000)

    def netz_aus(self) -> None:
        self.netz = False
        self.bezug_start_ms = None
        self.heiz_k = self.heiz_d = False

    def ein(self, ms: int) -> None:
        """Aus Standby oder ECO wecken; vom Netz-Aus aus wie Netz-Ein."""
        if not self.netz:
            self.netz_ein(ms)
        self.standby = False
        self.eco = False
        self.seite = 2

    def in_standby(self) -> None:
        if self.netz:
            self.standby = True
            self.bezug_start_ms = None

    def taste(self, ms: int, code: int) -> None:
        """Jemand drückt am Original-Display eine Taste (nur der Code auf der Leitung, ohne Wirkung)."""
        self.taste_code = int(code) & 0xFFFF
        self.taste_bis_ms = ms + 1500

    def bezug_starten(self, ms: int, dauer_s: float) -> bool:
        if not self.netz or self.standby or self.bezug_start_ms is not None:
            return False
        self.bezug_start_ms = ms
        self.bezug_ende_ms = ms + int(dauer_s * 1000)
        self.pumpenzaehler += 1
        return True

    def sendet(self, ms: int) -> str | None:
        """None = keine Rahmen; "start" = nur Startrahmen; "ok" = normaler Takt."""
        if not self.netz:
            return None
        if self.abriss_bis_ms is not None:
            if ms < self.abriss_bis_ms:
                return None
            self.abriss_bis_ms = None
        if self.ohne_antwort:
            return "start"
        if self.start_bis_ms is not None:
            if ms < self.start_bis_ms:
                return "start"
            self.start_bis_ms = None
        return "ok"

    # ------------------------------------------------------------ Physik
    def schritt(self, ms: int, dt: float) -> None:
        if dt <= 0:
            return
        if self.bezug_start_ms is not None and ms >= self.bezug_ende_ms:
            self.bezug_start_ms = None
        bezug = self.bezug_start_ms is not None
        darf = self.netz and not self.standby and self.fehler == 0 and self.start_bis_ms is None
        if darf:
            if self.t_k <= self.soll_k - 1.0:
                self.heiz_k = True
            elif self.t_k >= self.soll_k + 0.4:
                self.heiz_k = False
            if self.dampf_schalter:
                if self.t_d <= self.soll_d - 1.5:
                    self.heiz_d = True
                elif self.t_d >= self.soll_d + 0.5:
                    self.heiz_d = False
            else:
                self.heiz_d = False
        else:
            self.heiz_k = self.heiz_d = False
        p_k = P_KAFFEE if self.heiz_k else 0.0
        p_d = P_DAMPF if self.heiz_d else 0.0
        verlust_k = K_KAFFEE * (self.t_k - RAUM) + (P_BEZUG_VERLUST if bezug else 0.0)
        verlust_d = K_DAMPF * (self.t_d - RAUM) + (250.0 if bezug else 0.0)
        self.t_k += (p_k - verlust_k) * dt / C_KAFFEE
        self.t_d += (p_d - verlust_d) * dt / C_DAMPF
        self.t_k = max(self.t_k, RAUM - 1.0)
        self.t_d = max(self.t_d, RAUM - 1.0)
        grund = 0.0 if not self.netz else (P_STANDBY if self.standby else P_ELEKTRONIK)
        self.leistung = p_k + p_d + (P_PUMPE if bezug else 0.0) + grund
        tag = datetime.fromtimestamp(ms / 1000).date()
        if tag != self.energie_tag:
            self.energie_tag = tag
            self.energie_heute_wh = 0.0
        self.energie_heute_wh += self.leistung * dt / 3600.0

    # ------------------------------------------------------------ Ausgabe
    def vorbrueht(self, ms: int) -> bool:
        return self.bezug_start_ms is not None and ms - self.bezug_start_ms < self.vorbrueh_ms

    def shot_s(self, ms: int) -> int:
        if self.bezug_start_ms is None:
            return self.letzte_shot_s if self.nachlauf_ms else 0
        if self.vorbrueht(ms):           # wie die Hauptplatine ab 1.12: Die Zeit beginnt nach der Pause
            self.letzte_shot_s = 0
            return 0
        self.letzte_shot_s = int((ms - self.bezug_start_ms - self.vorbrueh_ms) / 1000) + 1
        return self.letzte_shot_s

    @staticmethod
    def _gemeldet(t: float, soll) -> int:
        """Was die Maschine in VP 1011/1012 meldet: unter dem Soll die Messung, im Band um das Soll genau das Soll
       . Wie breit das Band ist, ist nicht belegt; das Modell meldet
        nur das eigene Überschwingen (Soll bis Soll + 1 K) als Soll, damit es nie „über Soll“ meldet, was die
        Maschine nie getan hat."""
        r = round(t)
        return int(soll) if soll is not None and soll <= r <= soll + 1 else r

    def wahrheit(self, ms: int) -> dict:
        """Die Wahrheit des Modells je Wert-ID. Der Kodierer legt sie nach protokoll_demo.json ab."""
        uhr = self.uhr(ms)
        return {
            "kessel.kaffee.ist": self._gemeldet(self.t_k, self.soll_k),
            "kessel.dampf.ist": self._gemeldet(self.t_d, self.soll_d),
            "kessel.kaffee.soll": self.soll_k,
            "kessel.dampf.soll": self.soll_d,
            "kessel.kaffee.heizt": self.heiz_k,
            "kessel.dampf.heizt": self.heiz_d,
            "kessel.dampf.an": self.dampf_schalter,   # die ECO-Einstellung (VP 1101) schaltet den Dampfkessel nicht ab
            "eco.an": self.eco,
            "eco.einstellung": self.eco,
            "maschine.standby": self.standby,
            "maschine.wasser_niedrig": False,
            "kalender_rocket.an": False,
            "maschine.einheit": "C",
            "bezug.laeuft": self.bezug_start_ms is not None or (
                self.nachlauf_ms > 0 and not self.standby and self.bezug_ende_ms is not None and ms < self.bezug_ende_ms + self.nachlauf_ms),
            "bezug.dauer_s": self.shot_s(ms),
            "fehler.nummer": self.fehler,
            "maschine.seite": 54 if self.fehler else self.seite,
            "maschine.wochentag": (uhr.weekday() + 1) % 7 + 1,  # Sonntag = 1
        }

    def extern(self, ms: int) -> dict:
        """Fiktiver Shelly und fiktive Box (Quellen {shelly: …} / {box: …})."""
        return {
            "shelly": {"apower": round(self.leistung, 1), "aenergy": round(self.energie_heute_wh / 1000.0, 3),
                       "output": True},
            "shelly_ms": ms,
            "box": dict(self.box),
            "box_ms": ms,
        }

    def uhr(self, ms: int) -> datetime:
        return datetime.fromtimestamp(ms / 1000 + self.uhr_vor_s)

    def basis_vps(self, ms: int, art: str) -> dict:
        """Feste VPs mit bekannter Bedeutung. art = "start" → nur Startkennung."""
        if art == "start":
            return {0x1041: 0x0001, 0x1042: 0x0005}
        u = self.uhr(ms)
        seite = 54 if self.fehler else self.seite
        self.puffer = (self.puffer * 1103515245 + 12345) & 0xFFFF if self.rng.random() < 0.05 else self.puffer
        b = {
            0x0082: 0x3F00, 0x0083: 0x0000,
            0x0084: 0x5A01, 0x0085: seite,
            0x1000: self.taste_code if (self.taste_bis_ms and ms < self.taste_bis_ms) else 0, 0x1001: seite, 0x1002: 0,
            0x1010: 0, 0x1013: self.puffer, 0x1014: 124, 0x1015: self.fehler,
            0x1016: 0, 0x1017: 1, 0x1018: (u.weekday() + 1) % 7 + 1,
            0x1019: u.minute + 100, 0x101A: u.hour + 100, 0x101B: u.day + 100,
            0x101C: u.month + 100, 0x101D: u.year - 2000, 0x101E: 1000,
            0x1100: 2, 0x1101: int(self.eco), 0x1102: 0, 0x1103: self.soll_k, 0x1104: self.soll_d,
            0x1105: 1, 0x1106: 1, 0x1107: 2, 0x1108: 6, 0x1109: 7,
            0x1110: 2, 0x1111: 1, 0x1112: 0,
            0x1200: u.day + 100, 0x1201: u.month + 100, 0x1202: u.year - 2000,
            0x1203: u.hour + 100, 0x1204: u.minute + 100,
            VP_FIKTIV_AUSSERHALB: self.pumpenzaehler,
        }
        for i, w in enumerate([108, 100, 110, 100, 114, 100, 116, 100]):
            b[0x1113 + i] = w
        return b

    def init_tabelle(self) -> dict:
        return {0x2000 + i: i for i in range(52)}

    # ------------------------------------------------------------ Szenarien
    def szenario(self, name: str, ms: int) -> bool:
        self.bezug_start_ms = None
        self.abriss_bis_ms = None
        self.start_bis_ms = None
        self.fehler = 0
        self.eco = False
        self.standby = False
        self.netz = True
        self.dampf_schalter = True
        if name == "kalt":
            self.t_k = self.t_d = RAUM
            self.netz = False
        elif name == "aufheizen":
            self.t_k, self.t_d = 58.0, 64.0
        elif name in ("bereit", "bezug"):
            self.t_k, self.t_d = float(self.soll_k), float(self.soll_d)
            if name == "bezug":
                self.bezug_starten(ms, 27)
        elif name == "fehler":
            self.t_k, self.t_d = 80.0, 60.0
            self.fehler = 1
        elif name == "standby":
            self.t_k, self.t_d = 70.0, 75.0
            self.standby = True
        elif name == "aus":
            self.netz = False
        else:
            return False
        return True


# ---------------------------------------------------------------- Tagesablauf
def tagesablauf(tag: datetime, rng: random.Random) -> list:
    """Typischer Tag (fiktiv): Liste (Zeitpunkt, Aktion, Dauer) für den Vorlauf."""
    t0 = datetime(tag.year, tag.month, tag.day)
    werktag = tag.weekday() < 5
    e = []

    def at(h, m, aktion, dauer=None, s=0):
        e.append((t0 + timedelta(hours=h, minutes=m, seconds=s), aktion, dauer))

    def zufall(d, spanne=2.5):
        return round(max(1.0, d + rng.uniform(-spanne, spanne)), 1)

    if werktag:
        at(6, 30 + rng.randint(-5, 5), "netz_ein")
        at(7, 8, "bezug", zufall(4, 0.5))           # Spülen
        at(7, 10, "bezug", zufall(27))
        at(7, 14, "bezug", zufall(28))
        at(7, 40, "bezug", 0.6)                     # Geste
        at(7, 41, "bezug", zufall(26))
        if tag.day % 2 == 0:                        # Reinigung: 3 × 10 s in 3 min
            at(9, 30, "bezug", 10)
            at(9, 31, "bezug", 10)
            at(9, 32, "bezug", 11)
        if tag.day % 3 == 0:
            at(9, 40, "bezug", 75)                  # Wasser
        at(10, 0, "standby")
        at(12, 20, "ein")                           # Warmstart
        at(12, 50, "bezug", zufall(25))
        at(12, 52, "bezug", zufall(5, 0.5))         # Spülen
        at(13, 30, "standby")
        at(17, 40, "ein")
        at(18, 25, "bezug", zufall(29))
        at(19, 5, "bezug", zufall(37, 1))           # lang
        at(20, 30, "netz_aus")
    else:
        at(8, 15 + rng.randint(-10, 10), "netz_ein")
        at(9, 0, "bezug", zufall(4, 0.5))
        at(9, 2, "bezug", zufall(27))
        at(9, 6, "bezug", zufall(30))
        at(10, 30, "bezug", zufall(22))
        at(11, 0, "bezug", 0.5)
        at(11, 1, "bezug", zufall(28))
        at(11, 30, "bezug", 10)
        at(11, 31, "bezug", 9)
        at(11, 32, "bezug", 10)
        at(11, 45, "bezug", 70)
        at(12, 30, "standby")
        at(15, 0, "ein")
        at(15, 40, "bezug", zufall(27))
        at(16, 30, "netz_aus")
    return e
