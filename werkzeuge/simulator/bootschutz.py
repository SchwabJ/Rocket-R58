"""Sicherer Modus (früher Boot-Schutz, docs/schnittstellen.md §11.3). Referenzlogik für N.

N hängt an den 5 V der Maschine. Ein Power-on (Maschine am Hauptschalter ein) und ein geplanter Neustart
(admin/neustart, OTA) zählen deshalb NICHT. Es zählen nur unerwartete Neustarts (Absturz, Watchdog,
Brownout; ESP-IDF: esp_reset_reason() = PANIC, INT_WDT, TASK_WDT, WDT, BROWNOUT).

Erreicht der Zähler `sicherheit.bootschutz_neustarts`, startet N im sicheren Modus: N bedient die Maschine
nur noch so, wie es das Original-Display täte (Anzeige und Tasten am Display laufen durch). Automationen,
Zeitpläne, Fern-Ein und Sollwerte sind aus, Web und Matter nur lesend (§7 Schritt 3a, API antwortet 423).
Die Kennungen heißen weiter bootschutz.* (Vertrag, NVS). Läuft N `sicherheit.bootschutz_fenster_min` Minuten ohne Neustart, wird der
Zähler gelöscht (die Sperre bleibt, bis jemand zurücksetzt). Gezählt wird Laufzeit, nicht Uhrzeit,
weil N beim Start noch keine Zeit aus dem Netz hat. Zähler und Sperre liegen im NVS.
"""
from __future__ import annotations


class Bootschutz:
    def __init__(self):
        self.zaehler = 0          # unerwartete Neustarts in Folge (NVS)
        self.aktiv = False        # sicherer Modus (NVS)
        self.seit_ms: int | None = None   # wann die Sperre griff (Anzeige)
        self.boot_ms = 0          # Laufzeit-Bezug: Zeitpunkt des letzten Starts (flüchtig)
        self.geaendert = False

    def laden(self, d) -> None:
        if isinstance(d, dict):
            self.zaehler = max(0, int(d.get("zaehler", 0) or 0))
            self.aktiv = bool(d.get("aktiv", False))
            self.seit_ms = d.get("seit_ms")

    def daten(self) -> dict:
        return {"zaehler": self.zaehler, "aktiv": self.aktiv, "seit_ms": self.seit_ms}

    def start(self, ms: int, unerwartet: bool, regeln: dict) -> bool:
        """Ein Start von N. Gibt True zurück, wenn die Sperre dadurch neu greift."""
        self.boot_ms = ms
        if not unerwartet:
            return False
        self.zaehler += 1
        self.geaendert = True
        if not self.aktiv and self.zaehler >= int(regeln.get("sicherheit.bootschutz_neustarts", 3)):
            self.aktiv, self.seit_ms = True, ms
            return True
        return False

    def schritt(self, ms: int, regeln: dict) -> None:
        fenster = int(regeln.get("sicherheit.bootschutz_fenster_min", 10)) * 60000
        if self.zaehler and ms - self.boot_ms >= fenster:
            self.zaehler = 0
            self.geaendert = True

    def zuruecksetzen(self) -> None:
        self.zaehler, self.aktiv, self.seit_ms = 0, False, None
        self.geaendert = True

    def sicht(self, ms: int, regeln: dict) -> dict:
        fenster = int(regeln.get("sicherheit.bootschutz_fenster_min", 10)) * 60000
        return {"aktiv": self.aktiv, "neustarts": self.zaehler,
                "grenze": int(regeln.get("sicherheit.bootschutz_neustarts", 3)),
                "fenster_min": fenster // 60000, "seit_ms": self.seit_ms,
                "laufzeit_s": max(0, (ms - self.boot_ms) // 1000),
                "stabil_in_s": (max(0, (fenster - (ms - self.boot_ms)) // 1000) if self.zaehler else None)}
