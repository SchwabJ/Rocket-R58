"""Lässt unsere eigene Software im nachgebauten Chip laufen, verstellt einen Eingang nach dem anderen und hält fest, welche Pins
schalten. Aufruf über firmware/original/test/hal/probelauf_eigen.py (make probelauf). Grenzen des Nachbaus: LIESMICH.md.
"""
import itertools
import os
import random
import sys
from concurrent.futures import ThreadPoolExecutor

HIER = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HIER)
sys.path.append(os.path.join(HIER, '..', '..', 'firmware', 'original', 'hal'))

import pins as hal                                  # noqa: E402
import register as reg                              # noqa: E402
from nachbau import Nachbau                         # noqa: E402

PASST, GEGEN, OFFEN = 'passt', '**widerspricht**', 'offen'
RAND = (0, 4095)                                    # Kurzschluss, Unterbrechung
STUFEN = (0, 700, 1400, 2100, 2800, 3700, 4095)     # ADC, 12 Bit. Mit 3,3 kOhm Vorwiderstand liegen 96 °C bei etwa 2100
KURVE = range(0, 4096, 128)
ZEITEN = 6000, 1500, 2500                           # ms: Start, Ruhe davor, nach dem Reiz
SCHWELLE = 0.02                                     # Änderung der Einschaltdauer, die als Schalten zählt
UHR = ('PTA3', 'PTA2')
FEHLER_VP, SEITE_VP = 0x1015, 0x1001
TEMPERATUR_VP = {'NTC_KAFFEE': 0x1011, 'NTC_DAMPF': 0x1012}   # springt mit dem Soll 1103 bzw. 1104


def folgt(werte):
    """Kurve eines Fühlers: läuft nur in eine Richtung und nimmt mehr als fünf Werte an"""
    d = [b - a for a, b in zip(werte, werte[1:])]
    return len(set(werte)) > 5 and (min(d) >= 0 or max(d) <= 0)


def rahmen(daten):
    """[(Befehl, VP, Wörter)] der DWIN-Rahmen in einem Bytestrom"""
    aus, i = [], 0
    while i + 6 <= len(daten):
        if daten[i:i + 2] != b'\x5a\xa5' or i + 3 + daten[i + 2] > len(daten):
            i += 1
            continue
        l, b = daten[i + 2], daten[i + 3]
        aus.append((b, daten[i + 4] << 8 | daten[i + 5], (l - 5) // 2 if b == 0x82 else daten[i + 6]))
        i += 3 + l
    return aus


class Probelauf:
    def __init__(self, flash, eeprom=None, *, vorher=None, grundzustaende=120, faeden=None, zeiten=ZEITEN, netz=None):
        self.flash, self.eeprom, self.vorher = bytes(flash), eeprom, vorher
        self.start_ms, self.ruhe_ms, self.reiz_ms = zeiten
        self.netz = netz                            # (Port, halbe Periode in µs): Netztakt an diesem Pin
        self.anzahl, self.faeden = grundzustaende, faeden or max(2, (os.cpu_count() or 4) - 2)
        self.erster = self._start({}, {})
        self.haengt = self._haengt(self.erster.kopie())
        self._eingaenge()

    # -- Läufe ------------------------------------------------------------------------------------
    def _start(self, digital, analog):
        n = Nachbau(self.flash, self.eeprom)
        n.anzeige()
        n.uhr_pins(*UHR)
        for i, w in enumerate((0x00, 0x30, 0x08, 0x02, 0x22, 0x12, 0x26)):      # Uhr im Baustein: 08:30:00, 22.12.26, falls DS1307-artig
            n.uhr[i] = w
        for k in range(16):
            n.analog[k] = analog.get(k, 2100)
        for p, w in digital.items():
            n.eingang(p, w)
        if self.netz:
            n.generator(0, *self.netz)
        if self.vorher:
            self.vorher(n)
        return n.lauf(self.start_ms, resets=20)

    def _haengt(self, n):
        """Liest das Hauptprogramm nur noch in einer kleinen Schleife ein Register? (Register, Codestelle) oder None"""
        n.stat_neu()
        n.zugriffe()
        n.lauf(300, resets=1)
        haupt, _ = n.besucht()
        if n.zahlen()['resets'] > 2:
            _, grund, stelle = n.resets()[-1]
            return 'nichts, sie startet immer neu (%s)' % grund, stelle
        if len(haupt) > 24:
            return None
        les = [(z[0], a, z[2]) for a, z in n.zugriffe().items() if any(abs(z[2] - h) < 8 for h in haupt)]
        if not les:
            return ('keins', min(haupt)) if haupt else None
        _, a, stelle = max(les)
        return reg.name(a) or '0x%04X' % a, stelle

    def _eingaenge(self):
        r, z = self.erster.register(), self.erster.zugriffe(leeren=False)
        sopt = z.get(0x3004)
        fest = set(UHR) | {'PTA4', 'PTA5'}
        for k in range(3):
            if z.get(0x3083 + 8 * k, (0, 0))[1]:
                fest |= set(reg.SCI_PIN[k])
        self.sopt = bool(sopt and sopt[1])
        self.kanaele = [k for k in sorted(self.erster.adc()) if k < 16]
        self.digital = sorted(p for p in r['ie'] - r['da'] - fest if p not in {reg.ADC_PIN[k] for k in self.kanaele})
        self.ausgaenge = sorted(r['da'] - set(UHR))
        self.frei = r['frei']
        self.flanken = self.erster.flankeneingaenge()

    def _messen(self, n, ms):
        n.stat_neu()
        n.lauf(ms, resets=5)
        s = n.stat()
        return {p: s.get(p, (0.0, 0)) for p in self.ausgaenge}, n.vp[FEHLER_VP], n.vp[SEITE_VP], n.besucht()

    def _grundzustand(self, werte):
        digital = dict(zip(self.digital, werte))
        analog = dict(zip(self.kanaele, werte[len(self.digital):]))
        n = self._start(digital, analog)
        vor = self._messen(n, self.ruhe_ms)
        aus = []
        for i, name in enumerate(self.digital + self.kanaele):
            for neu in ((1 - werte[i],) if i < len(self.digital) else [s for s in STUFEN if s != werte[i]]):
                k = n.kopie()
                if i < len(self.digital):
                    k.eingang(name, neu)
                else:
                    k.analog[name] = neu
                k.lauf(300, resets=5)                       # Entprellen, Mittelwert
                nach = self._messen(k, self.reiz_ms)
                aus.append((name, werte[i], neu, vor, nach))
        return werte, vor, aus

    def laufe(self):
        alle = [(0, 1)] * len(self.digital) + [STUFEN] * len(self.kanaele)
        zahl = 1
        for x in alle:
            zahl *= len(x)
        if zahl <= self.anzahl:
            auswahl = list(itertools.product(*alle))
        else:
            z = random.Random(58)
            auswahl = list({tuple(z.choice(x) for x in alle) for _ in range(self.anzahl)})
        self.moeglich, self.gelaufen = zahl, len(auswahl)
        with ThreadPoolExecutor(self.faeden) as t:
            self.ergebnis = list(t.map(self._grundzustand, auswahl))
        self._wirkung()
        self._kurve()
        return self

    def _kurve(self):
        """Kanal -> {VP: [Wert je Stufe aus KURVE]}, nur für VPs, die dem Kanal folgen"""
        def wert(kx):
            n = self.erster.kopie()
            n.analog[kx[0]] = kx[1]
            return n.lauf(2 * self.reiz_ms, resets=5).variablen()
        self.kurve = {}
        with ThreadPoolExecutor(self.faeden) as t:
            for k in self.kanaele:
                v = list(t.map(wert, [(k, x) for x in KURVE]))
                w = {a: [z[a] for z in v] for a in sorted(set.intersection(*map(set, v)))}
                self.kurve[k] = {a: x for a, x in w.items() if folgt(x)}

    # -- Auswertung -------------------------------------------------------------------------------
    def _wirkung(self):
        """(Ausgang, Eingang) -> {(neuer Wert des Eingangs, neuer Pegel des Ausgangs): Zahl}; dazu die Zahl der Versuche je Eingang"""
        self.wirkung, self.versuche, self.fehler, self.neu_code = {}, {}, {}, {}
        for _, _, reize in self.ergebnis:
            for name, alt, neu, vor, nach in reize:
                if nach[1] != vor[1]:
                    self.fehler.setdefault(name, set()).add((vor[1], nach[1]))
                if not isinstance(name, str) and (alt in RAND or neu in RAND):
                    continue                                # Fühlerfehler schaltet ab: sagt nichts darüber, wer hier regelt
                self.versuche[name] = self.versuche.get(name, 0) + 1
                for p in self.ausgaenge:
                    d = nach[0][p][0] - vor[0][p][0]
                    if abs(d) > SCHWELLE:
                        w = self.wirkung.setdefault((p, name), {})
                        k = (neu, neu > alt, d > 0)
                        w[k] = w.get(k, 0) + 1
                        self.neu_code.setdefault((p, name), set()).update((nach[3][0] | nach[3][1]) - vor[3][0] - vor[3][1])

    def richtung(self, ausgang, eingang):
        """+1: höherer Eingang zieht den Ausgang hoch, -1: umgekehrt, 0: keine oder widersprüchliche Wirkung. Dazu die Zahl der Fälle."""
        w = self.wirkung.get((ausgang, eingang), {})
        gleich = sum(n for (_, rauf, hoch), n in w.items() if rauf == hoch)
        gegen = sum(w.values()) - gleich
        if not w:
            return 0, 0
        return (1 if gleich > 4 * gegen else -1 if gegen > 4 * gleich else 0), gleich + gegen

    def last_an(self, p, eingang):
        """Bei welchem Eingangspegel ist die Last an? pins.def sagt, ob der Pin high- oder low-aktiv ist."""
        r, n = self.richtung(p.port, eingang)
        return None if not r else int((r > 0) == (p.aktiv == 'high'))

    def anteil_an(self, port):
        """In wie vielen Grundzuständen steht der Pin überwiegend auf 1?"""
        return sum(vor[0][port][0] > 0.5 for _, vor, _ in self.ergebnis)

    def abgleich(self, liste=None):
        """[(Punkt, Pin, Urteil, Befund)] gegen unsere Pinliste"""
        liste = liste or hal.Liste()
        port = {p.name: p for p in liste.pins if p.eindeutig}
        kanal = {v: k for k, v in reg.ADC_PIN.items()}
        aus, laste = [], {n: p for n, p in port.items() if p.richtung == 'AUS' and p.benutzt}
        hebel, pumpe = port['HEBEL'], port['PUMPE']
        fuehler = {n: kanal.get(port[n].port) for n in ('NTC_KAFFEE', 'NTC_DAMPF')}

        def wirkt(p):
            t = []
            for e in self.digital + self.kanaele:
                r, n = self.richtung(p.port, e)
                if n:
                    t.append((n, '%s: %s (%d von %d)' % (self.ename(e), {1: 'höher → 1', -1: 'höher → 0', 0: 'wechselnd'}[r], n, self.versuche[e])))
            return '; '.join(x for _, x in sorted(t, reverse=True)[:4]) or 'schaltet auf keinen Eingang'

        for name, p in laste.items():
            if p.port not in self.ausgaenge:
                aus.append((name, p.pin, OFFEN, 'kein Ausgang im Lauf'))
                continue
            u = OFFEN
            am_hebel = self.richtung(p.port, hebel.port)[1] > 0
            if name.startswith('SSR_'):
                f, soll = self.fuehrt(p.port, fuehler), 'NTC' + name[3:]
                gemeint = self.zeigt(soll)
                gemeint = fuehler[soll] if gemeint is None else gemeint
                u = OFFEN if f is None else PASST if f == gemeint else GEGEN
            elif name in ('PUMPE', 'EV_R'):
                u = PASST if am_hebel else GEGEN if self.wirkung and self.reagiert(hebel.port) else OFFEN
            elif name == 'EV_C':
                u = GEGEN if am_hebel else PASST if self.reagiert_auf(p.port, 'sonde') else OFFEN
            aus.append((name, p.pin, u, wirkt(p)))
        for name, k in fuehler.items():
            anzeige, ssr = self.zeigt(name), laste['SSR' + name[3:]].port
            f = self.fuehrt(ssr, fuehler) if anzeige is None else anzeige
            u = OFFEN if f is None else PASST if f == k else GEGEN
            aus.append((name, port[name].pin, u, 'nicht gewandelt' if k not in self.kanaele else
                        'VP %04X am Display folgt %s' % (TEMPERATUR_VP[name], self.ename(anzeige)) if anzeige is not None else
                        '%s regelt nach %s' % (self.pname(ssr, liste), self.ename(f)) if f is not None else 'weder Anzeige noch Heizung eindeutig'))
        an = self.last_an(pumpe, hebel.port)
        geschaltet = [p for p in self.ausgaenge if self.richtung(p, hebel.port)[1] * 10 >= self.versuche.get(hebel.port, 1)]
        aus.append(('HEBEL', hebel.pin, PASST if geschaltet else OFFEN, 'schaltet ' + (', '.join(self.pname(p, liste) for p in geschaltet) or 'nichts')))
        aus.append(('HEBEL_PEGEL', 'H2', OFFEN if an is None else PASST, 'keine eindeutige Wirkung auf PUMPE' if an is None else
                    'Pumpe läuft bei **%d**, also `aktiv=%s`' % (an, ('low', 'high')[an])))
        return aus

    def zeigt(self, name):
        """ADC-Kanal, dem die angezeigte Temperatur dieses Kessels folgt, oder None"""
        k = [k for k, vps in self.kurve.items() if TEMPERATUR_VP[name] in vps]
        return k[0] if len(k) == 1 else None

    def fuehrt(self, ausgang, fuehler):
        """Kanal, nach dem dieser Ausgang regelt: nur in einer Richtung. Der andere Fühler sperrt höchstens, das geht in beide."""
        n = {k: self.richtung(ausgang, k) for k in fuehler.values() if k is not None}
        n = {k: z for k, (r, z) in n.items() if r}
        beste = sorted(n, key=n.get, reverse=True)
        return None if not beste or len(beste) > 1 and n[beste[0]] <= 2 * n[beste[1]] else beste[0]

    def reagiert(self, eingang):
        return any(e == eingang for _, e in self.wirkung)

    def reagiert_auf(self, port, art):
        sonden = {'PTA6', 'PTA7'}
        return any(p == port and (e in sonden or reg.ADC_PIN.get(e) in sonden) for p, e in self.wirkung)

    @staticmethod
    def ename(e):
        return e if isinstance(e, str) else 'ADC %d (%s)' % (e, reg.ADC_PIN[e])

    @staticmethod
    def pname(port, liste):
        n = next((p.name for p in liste.pins if port in p.port.split('/')), None)
        return '%s (%s)' % (port, n) if n else port
