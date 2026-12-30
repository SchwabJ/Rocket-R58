"""Sondenschaltung der Originalplatine zum Chipmodell (docs/originalplatine/pins.md, „Sondenschaltung“).

Chip 13 – (R6 und D1 parallel) – K – C5 – Sonde; K – D2 – R7 – Chip 26, dort C6 und R8 gegen Masse. Gemessen sind die Verbindungen, R6, R7
und die Dioden. R8, C5 und C6 sind angenommen, die Läufe ändern sie deshalb. K hat keine eigene Kapazität.
Die Tanksonde hat dieselbe Stufe an derselben Speisung (R9 und D3, D4, R10, C8 und R11) und geht auf Chip 25, ADC-Kanal 3.
"""
import math

VDD, VD, RD = 5.0, 0.47, 1e3


class Kreis:
    def __init__(self, chip, rw=None, kanal=2, **k):
        self.c = chip
        self.rw = rw                                    # Sonde gegen Kessel in Ohm, None = trocken oder Kabel ab
        self.r6, self.r7, self.r8 = 387e3, 327e3, 2.2e6  # None = unterbrochen
        self.c5, self.c6 = 100e-9, 100e-9
        self.d1, self.c5_kurz, self.fest, self.leck = True, False, None, 0.0   # fest: Spannung, auf der Chip 26 klemmt; leck: Strom in den Pin
        self.u5 = self.u6 = 0.0
        self.alle = getattr(chip, 'kreise', [])
        if self.alle:
            self.alle[0].alle_bis_jetzt()
        self.t = chip.us()                              # beide Stufen rechnen immer bis zur selben Zeit, der Verlauf an Pin 13 wird nur einmal gelesen
        self.alle.append(self)
        chip.kreise = self.alle
        self.setze(**k)
        chip.analog[kanal] = self.lies

    def setze(self, **k):
        self.alle_bis_jetzt()
        for n, w in k.items():
            if not hasattr(self, n):
                raise AttributeError(n)
            setattr(self, n, w)

    def lies(self):
        self.alle_bis_jetzt()
        return max(0, min(4095, round(self.u6 / VDD * 4095)))

    def _k(self, v):
        """Spannung an K und Strom durch R7. Die Dioden sind Knicke, also werden ihre Zustände durchprobiert."""
        g0 = i0 = 1e-12
        if v is not None and self.r6:
            g0, i0 = g0 + 1 / self.r6, i0 + v / self.r6
        if self.rw:
            g0, i0 = g0 + 1 / self.rw, i0 + (0 if self.c5_kurz else self.u5) / self.rw
        k = 0.0
        for d1 in (False, True) if v is not None and self.d1 else (False,):
            for d2 in (False, True) if self.r7 else (False,):
                g, i = g0, i0
                if d1:
                    g, i = g + 1 / RD, i + (v + VD) / RD
                if d2:
                    g, i = g + 1 / (self.r7 + RD), i + (self.u6 + VD) / (self.r7 + RD)
                k = i / g
                if (k > (v or 0) + VD) == d1 or not (self.d1 and v is not None):
                    if (k > self.u6 + VD) == d2 or not self.r7:
                        return k, (k - self.u6 - VD) / (self.r7 + RD) if d2 else 0.0
        return k, 0.0

    def alle_bis_jetzt(self):
        jetzt = self.c.us()
        stuecke = list(self.c.ftm_abschnitte(self.t, jetzt)) if jetzt > self.t else ()
        for k in self.alle:
            k.weiter(stuecke, jetzt)

    def weiter(self, stuecke, jetzt):
        for v, us in stuecke:
            n = max(1, math.ceil(us / 25))
            dt = us / n * 1e-6
            for _ in range(n):
                k, i = self._k(None if v is None else v * VDD)
                if self.rw:
                    self.u5 += dt / (self.c5 * self.rw + dt) * (k - self.u5)
                self.u6 += dt / self.c6 * (i + self.leck - (self.u6 / self.r8 if self.r8 else 0))
                self.u6 = min(max(self.u6, 0.0), VDD)
        if self.fest is not None:
            self.u6 = self.fest
        self.t = jetzt
