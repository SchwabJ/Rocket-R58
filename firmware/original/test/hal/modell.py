"""Chipmodell des MC9S08PA32A zum Prüfen der HAL: führt das fertige Prüfbau-Abbild ab _hal_start aus.

Rechenwerk: werkzeuge/s08/kern.py (gegen ucsim geprüft, wird hier nur importiert). Dazu Bustakte je Befehl aus dem Handbuch
(daten/takte_rm.tsv) und die Bausteine, die HAL und Lader benutzen: Watchdog, ICS, Ports, SCI0 (Display) und SCI1
(ESP), MTIM0, ADC, FTM2, FTMRH (EEPROM und Flash), CRC (16 und 32 Bit), Unterspannung.

Flash-Befehle sind erst mit flash_befehle = True erlaubt (Lader). Solange einer läuft, liefert der Flash Unsinn: Jeder Zugriff und jeder
Befehl von dort ist ein Verstoß (RM S. 93). Jeder Reset bricht ihn ab und lässt den Sektor oder die Phrase halb fertig zurück (RM S. 79);
ein Sektor, dessen Löschen abbrach, gilt bis zum nächsten vollständigen Löschen als unbrauchbar, auch wenn er FF zeigt.
Verhalten nach MC9S08PA60RM Rev. 3 und Datenblatt Rev. 4. Was dort offen bleibt, ist als Schalter ausgeführt oder am Ende
als „nicht nachgebildet“ genannt.

Regelverstöße des Programms (zweiter Schreibzugriff auf SOPT1, NVM-Zugriff während eines Befehls, fremde Register …) sammelt
`verstoesse`. Jeder Test verlangt am Ende, dass die Liste leer ist.

Nicht nachgebildet: analoges Verhalten, Rauschen, BDM, STOP/WAIT, Module, die die HAL nicht benutzt.
"""
import os
import random
import re
import sys
import zlib

HIER = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True              # nichts in werkzeuge/s08 hinterlassen
sys.path.insert(0, os.path.join(HIER, '..', '..', '..', '..', 'werkzeuge', 's08'))
from befehle import NUR_MIT_SEITEN, dekodiere  # noqa: E402
from kern import Kern, uebersetze  # noqa: E402

POR, PIN, WDOG, ILOP, ILAD, LOC, LVD = 0x82, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02


def _takte():
    t = {}
    with open(os.path.join(HIER, 'daten', 'takte_rm.tsv'), encoding='utf-8') as d:
        for z in d:
            if not z.startswith('#'):
                c, n = z.split()
                t[int(c, 16)] = int(n)
    return t


TAKTE = _takte()
UNENDLICH = 1 << 60
IEEE = 0x04C11DB7                           # CRC-32 wie zlib: Eingabe und Ausgabe je Byte gespiegelt, Ergebnis invertiert
SEKTOR = 512


class _Flash:
    def __init__(self, chip):
        self.chip = chip

    def lies(self, a):
        a &= 0xFFFF
        if a >= 0x8000:
            return self.chip.flash[a - 0x8000]
        return self.chip.ram[a] if 0x40 <= a < 0x1040 else None


class Sci:
    """Eine serielle Schnittstelle (RM S. 415-433) samt der Leitung, die von außen am Empfangspin liegt.

    Leitung: „ruhe“ (high, dazu die Bytes aus sende()), „low“ (dauernd low) oder „offen“ (Stecker ab)."""

    def __init__(self, chip, basis, takt_bit, port, bit, vektoren):
        self.chip, self.basis, self.takt_bit, self.pin, self.vektoren = chip, basis, takt_bit, (port, bit), vektoren
        self.rx = []                         # wartende Bytes (Zeit in us, Byte, Fehlerbits, Baudrate)
        self.gesendet = []                   # (us, Byte) am TX-Pin
        self.verloren = 0                    # Zeichen, die der Baustein verwarf, weil das vorige noch nicht abgeholt war
        self.max_warten = 0                  # längste Zeit vom fertigen Zeichen bis zum Lesen von D, Bustakte
        self.leitung, self.leitung_t, self.gesehen = 'ruhe', UNENDLICH, False
        # RM S. 428 f.: Nach einem Break sucht der Empfänger erst nach high wieder ein Startbit, Dauer-Low ergibt also genau einen
        # Rahmenfehler. True rechnet stattdessen mit dem Schlimmsten: ein Rahmenfehler je Zeichenzeit.
        self.low_wiederholt = False
        self.sender_tot = False              # Schieber bleibt stehen: TDRE und TC kommen nie wieder
        self.reset()

    def reset(self):
        self.r = {0: 0, 1: 4, 2: 0, 3: 0, 5: 0, 6: 0}          # BDH, BDL, C1, C2, S2, C3
        self.s1, self.s1_gelesen, self.rd, self.rd_ab = 0xC0, 0, 0, None
        self.schieber, self.puffer, self.byte = UNENDLICH, None, 0

    def laeuft(self):
        return self.chip.reg.get(0x300E, 0x7E) >> self.takt_bit & 1

    def teiler(self):
        return (self.r[0] & 0x1F) << 8 | self.r[1]

    def baud(self):
        return self.chip.f * 1e6 / (16 * self.teiler())

    def vektor(self):
        """Höchster anstehender Interrupt oder 0: Fehler vor Empfang vor Senden (RM Tab. 5-1 S. 122 f.)"""
        s, c2 = self.s1, self.r[3]
        if s & self.r[6] & 0x0F:
            return self.vektoren[0]
        if s & 0x20 and c2 & 0x20:
            return self.vektoren[1]
        if s & 0x80 and c2 & 0x80 or s & 0x40 and c2 & 0x40:
            return self.vektoren[2]
        return 0

    # Leitung von außen
    def sende(self, daten, ab_us=0.0, baud=115200.0, fehler=0):
        """Bytes von der Gegenstelle, ohne Lücke hintereinander."""
        t = max(self.chip.us() + ab_us, self.rx[-1][0] if self.rx else 0)
        for b in daten:
            t += 10e6 / baud
            self.rx.append((t, b, fehler, baud))
        self.chip._plane()

    def lege(self, leitung):
        """Pegel am Empfangspin ab jetzt."""
        self.leitung, self.gesehen = leitung, False
        self.leitung_t = UNENDLICH if leitung == 'ruhe' else self.chip.us() + 10e6 / 115200
        self.chip._plane()

    def _hochgezogen(self):
        """Pull-up wirksam? RM S. 189 f.: nicht an einem hochohmigen Pin, deshalb zählt er hier nur bei freigegebenem Eingang."""
        p, b = self.pin
        return self.chip.reg.get(0x30F0 + p, 0) >> b & 1 and self.chip.ie[p] >> b & 1

    def _leitung(self):
        self.leitung_t += 10e6 / 115200
        z = self.chip.zufall
        if self.leitung == 'offen':
            if not self._hochgezogen():
                self.empfange(z.randrange(256), z.choice((0, 2, 4, 6)), 115200.0)
        elif self.low_wiederholt or not self.gesehen:
            self.gesehen = bool(self.r[3] & 0x04)              # wer den Empfänger erst danach einschaltet, sieht den Break dann
            self.empfange(0, 2, 115200.0)

    def empfange(self, b, fehler, baud):
        if not self.r[3] & 0x04 or not self.laeuft():
            return
        ab = baud / self.baud() - 1
        if ab > 0.0390 or ab < -0.0454:                         # RM S. 432 f.
            fehler, b = fehler | 2, b ^ 0x80
        if self.s1 & 0x02:                                      # FE steht noch: Empfänger blockiert
            self.verloren += 1
            return
        if self.s1 & 0x20:
            self.s1 |= 0x08
            self.verloren += 1
            return
        self.rd = b
        self.s1 |= 0x20 | fehler
        self.rd_ab = self.chip.t

    # Senden
    def _laden(self):
        self.byte, self.puffer = self.puffer, None
        self.s1 |= 0x80
        self.schieber = UNENDLICH - 1 if self.sender_tot else self.chip.t + 160 * self.teiler()

    def faellig(self):
        """Ereignisse bis jetzt: ein Byte ist hinaus, Zeichen sind angekommen."""
        c = self.chip
        if c.t >= self.schieber:
            self.gesendet.append((c.us(), self.byte))
            if self.puffer is None:
                self.schieber = UNENDLICH
                self.s1 |= 0x40
            else:
                self._laden()
        while self.rx and c.us() >= self.rx[0][0] - 1e-6:
            self.empfange(*self.rx.pop(0)[1:])
        if c.us() >= self.leitung_t - 1e-6:
            self._leitung()

    def naechstes(self):
        us = min(self.rx[0][0] if self.rx else UNENDLICH, self.leitung_t)
        c = self.chip
        return min(self.schieber, c.t0 + (us - c.us0) * c.f if us < UNENDLICH else UNENDLICH)

    # Register
    def lies(self, n):
        if not self.laeuft():
            return 0
        if n == 4:
            self.s1_gelesen = self.s1
            return self.s1
        if n == 7:
            self.s1 &= ~(self.s1_gelesen & 0x3F) & 0xFF
            self.s1_gelesen &= 0xC0
            if self.rd_ab is not None:
                self.max_warten, self.rd_ab = max(self.max_warten, self.chip.t - self.rd_ab), None
            self.chip._irq()
            return self.rd
        return self.r[n]

    def schreibe(self, n, w):
        if not self.laeuft():
            return
        if n == 7:
            if self.s1 & self.s1_gelesen & 0x80 == 0:
                self.chip.verstoss('SCI_D (0x%04X) beschrieben, ohne TDRE gelesen zu haben' % (self.basis + 7))
            self.s1_gelesen &= 0x3F
            self.s1 &= 0x3F
            self.puffer = w
            if self.schieber == UNENDLICH:
                self._laden()
        elif n == 5:
            self.r[5] = w & 0x1E                                # Bit 7 und 6 sind Merker (mit 1 löschen), Bit 0 ist nur lesbar (S. 421 f.)
        elif n != 4:
            self.r[n] = w
        self.chip._irq()
        self.chip._plane()


class SciNurSenden(Sci):
    """SCI2 = Shot-Timer (TxD2 = PTD7): ein Sender, der nach TE = 0 nur das Zeichen im Schieber zu Ende sendet und dann den Pin freigibt (RM S. 419)."""

    def reset(self):
        super().reset()
        self.treibt = getattr(self, 'treibt', [])    # [ab us, bis us]: so lange hält der Baustein den Pin fest
        self.offen = None
        self.verschluckt = 0                         # Bytes, die beim Abschalten noch vor dem Schieber warteten

    def vektor(self):
        if self.r[3] & 0xF7:
            self.chip.verstoss('SCI2_C2 = 0x%02X: Nur der Sender darf an sein' % self.r[3])
        return 0

    def _frei(self):
        if self.offen is not None and not self.r[3] & 0x08 and self.schieber == UNENDLICH:
            self.treibt.append((self.offen, self.chip.us()))
            self.offen = None

    def faellig(self):
        if self.chip.t < self.schieber:
            return
        if self.byte is not None:
            self.gesendet.append((self.chip.us(), self.byte, self.baud()))
        self.schieber, self.byte = UNENDLICH, None
        if self.puffer is not None and self.r[3] & 0x08:
            self._laden()
        elif self.puffer is not None:                        # TE = 0: Zu Ende geht nur, was schon im Schieber ist (RM S. 419, 426)
            self.puffer, self.verschluckt = None, self.verschluckt + 1
            self.s1 |= 0x80
        self._frei()

    def schreibe(self, n, w):
        alt = self.r[3]
        if n == 7 and not alt & 0x08:
            self.chip.verstoss('SCI2_D beschrieben, ohne dass der Sender an ist')
        if n == 7 and self.puffer is not None:
            self.chip.verstoss('SCI2_D überschrieben, bevor das Byte hinaus war')
        if n == 3 and w & 0x08 and not alt & 0x08 and self.laeuft():
            self.offen = self.chip.us() if self.offen is None else self.offen
            if self.schieber == UNENDLICH:                   # TE 0 -> 1 reiht ein Idle-Zeichen ein (RM S. 426)
                self.byte, self.schieber = None, self.chip.t + 160 * self.teiler()
        super().schreibe(n, w)
        self._frei()


class Chip(Kern):
    # f_int bei passendem Trimmwert: 36,000 kHz x 512 = 18,432 MHz. Schrittweite je Trimmschritt nur zum Nachbilden der Richtung.
    def __init__(self, flash, erlaubt, *, lpo_hz=1000.0, fehltakt=0.0, trimm=(0x57, 1), eeprom=None, samen=1,
                 srs=POR, nvm_byte='lo', flash_befehle=False, vorspann=None, uuid=b'\x20\x15\x37\x50\x4C\x47\xFF\x4C'):
        super().__init__(_Flash(self))
        self.flash = bytearray(flash)
        self.erlaubt = erlaubt               # Adressen, die die HAL laut hal_reg.h anfassen darf
        self.lpo_hz, self.fehltakt, self.trimm_soll = lpo_hz, fehltakt, trimm
        self.eeprom = bytearray(eeprom if eeprom is not None else b'\xff' * 256)
        self.nvm_byte = nvm_byte
        self.flash_befehle = flash_befehle   # Darf das Programm den Flash löschen und beschreiben? Nur der Lader
        self.vorspann = vorspann             # Startadresse eines Programms, das ohne Lader läuft: siehe _uebergeben()
        self.uuid = bytes(uuid)
        self.belegt = False                  # Flash-Befehl läuft: Der Flash ist nicht lesbar
        self.unfertig = set()                # Sektoren, deren Löschen abgebrochen wurde
        self.nvm_liste = []                  # jeder gestartete NVM-Befehl: (us, Befehl, Adresse, FSTAT-Fehler beim Start)
        self.flash_ab = None                 # Anfang des laufenden Flash-Befehls, Bustakte
        self.crc32_falsch = False            # der Baustein spiegelt nicht, wie das Handbuch es sagt
        self._gemerkt, self._ram_befehle = {}, {}
        self.zufall = random.Random(samen)
        self.haken = {}
        self.verstoesse, self.resets, self.log = [], [], []
        self.protokoll = False               # True: jeder Registerzugriff (Schreiben) landet in log
        self.t = 0                           # Bustakte seit Anfang, über alle Resets
        self.us0, self.t0, self.f = 0.0, 0, 8.0
        self.analog = {0: 2000, 1: 2100, 23: 958, 29: 4095, 30: 0}   # ADC-Kanal -> Wert (Zahl oder Funktion)
        self.adc_tot = self.fll_tot = self.nvm_tot = self.takt_tot = False
        self.nvm_fehler = None               # 'mgstat', 'klebt' (Löschen unvollständig) oder 'kippt' (Programmieren falsch)
        # SCI0 = Display (RxD0 = PTB0), SCI1 = ESP (RxD1 = PTC6, RM S. 51). Takt: SCG_C3 Bit 4 und 5 (S. 225)
        self.anz = Sci(self, 0x3080, 4, 1, 0, (0xFFD0, 0xFFCE, 0xFFCC))
        self.esp = Sci(self, 0x3088, 5, 2, 6, (0xFFCA, 0xFFC8, 0xFFC6))
        self.scis = self.anz, self.esp
        self.mini = SciNurSenden(self, 0x3090, 6, 3, 6, (0, 0, 0))    # Takt: SCG_C3 Bit 6. Hat keinen Interrupt
        self.pegel = {}                      # letzter Zustand der Pins
        self.pinlog = []                     # (us, {(Port, Bit): Pegel})
        self.fuettern = []                   # Zeitpunkte gültiger Auffrischungen
        self.max_i = 0                       # längste Zeit mit gesperrten Interrupts nach dem ersten CLI, Bustakte
        self.kette_ab = None                 # Interrupts ohne Pause dazwischen: längste Kette und Summe, Bustakte
        self.max_kette = self.summe_kette = 0
        self.stopp_bei_reset = False
        self.max_fuetter_abstand = 0.0
        self.halt = False
        self.ereignis_zahl, self.leer, self.leer_dauer, self.lauf_ende = 0, (0, -1), 0, UNENDLICH
        self.port = bytearray(8)
        self.ram[0x40:0x1040] = bytes(self.zufall.randrange(256) for _ in range(0x1000))
        self.schritte = 0
        self.ftm_log = []                    # (ab us, C4V oder None = Pin hochohmig, Periode us, Takte je us) für ftm_abschnitte()
        self.ftm_tot = False
        self.reset(srs, zaehlen=False)

    # ---------------------------------------------------------------- Zeit
    def us(self):
        return self.us0 + (self.t - self.t0) / self.f

    def _neuer_takt(self, f):
        self.us0, self.t0, self.f = self.us(), self.t, f
        if f > 20.0:
            self.verstoss('Bustakt %.2f MHz über 20 MHz' % f)
        self._plane()

    def verstoss(self, text):
        if len(self.verstoesse) < 50:
            self.verstoesse.append('%.1f us, PC 0x%04X: %s' % (self.us(), self.pc, text))

    # ---------------------------------------------------------------- Reset
    def reset(self, srs, zaehlen=True):
        if zaehlen:
            self.resets.append((self.us(), srs, self.ram[0x1030], self.ram[0x1033]))
            self._nvm_abbruch()
        self.srs = srs
        self.i, self.sp, self.pc = 1, 0xFF, self.flash[0x7FFE] << 8 | self.flash[0x7FFF]
        self.h = 0
        self.a, self.x = self.zufall.randrange(256), self.zufall.randrange(256)
        self.reg = {0x3004: 0x0C}            # SOPT1: BKGDPE und RSTPE (RM S. 145)
        self.port = bytearray(8)
        self.oe = bytearray(8)
        self.ie = bytearray(8)
        self.min_sp = 0xFFFF                 # tiefster Stapel des Hauptprogramms, ohne Interrupts
        self.isr = 0
        self.i_ab, self.war_offen, self.kette_ab = None, False, None
        self.halt = self.halt or (zaehlen and self.stopp_bei_reset)
        # Watchdog
        self.wd = {'cs1': 0x80, 'cs2': 0x01, 'toval': 4, 'geschrieben': set(), 'folge': 0, 'zeit': 0}
        self.wd_start = self.us()
        self.wd_konf_bis = self.t + 128
        self.wd_fest = False
        # ICS
        self.c1, self.c2, self.c3, self.c4, self.lols = 0x04, 0x20, 0x80, 0, 0
        self.lock_ab = 0
        for s in (*self.scis, self.mini):
            s.reset()
        # MTIM0
        self.mt_sc, self.mt_clk, self.mt_mod, self.mt_tof, self.mt_gelesen = 0x10, 0, 0, 0, False
        self.mt_naechst = UNENDLICH
        # ADC
        self.ad = {0x11: 0, 0x12: 0, 0x13: 0, 0x30AC: 0, 0x30AD: 0}
        self.ad_sc1, self.ad_coco, self.ad_wert, self.ad_fertig = 0x1F, 0, 0, UNENDLICH
        # FTM2, nur Kanal 4 (Pin 13) und die Sperre von Kanal 5 (Pin 12, Status-LED)
        self.ftm = {'sc': 0, 'mod': 0, 'c4sc': 0, 'c4v': 0, 'c5sc': 0}
        self.ftm_halb = {'mod': {}, 'c4v': {}}
        self.ftm_ab, self.ftm_tof, self.ftm_gelesen = self.t, 0, None
        self.ftm_log.append((self.us(), None, 0, 0))
        # NVM
        self.nv = {'clk': 0, 'ix': 0, 'stat': 0x80, 'prot': self.flash[0xFF7C - 0x8000], 'eeprot': self.flash[0xFF7D - 0x8000] & 0x87,
                   'ccob': [[0, 0] for _ in range(8)]}
        self.nv_fertig = UNENDLICH
        self.nv_tut = None
        # CRC
        self.crc, self.crc_ctrl, self.crc_poly = 0xFFFF, 0, 0x1021
        self.einmal = set()
        self.spmsc1, self.spmsc2 = 0x1C, 0
        self.us0, self.t0 = self.us(), self.t
        self.f = self._bus()
        self.irq = False
        self._pins()
        if self.vorspann is not None:
            self._uebergeben(self.vorspann)
        self._plane()

    def netz_aus_ein(self, ram_bleibt=False):
        """Strom weg und wieder da, mitten in dem, was gerade läuft. Das RAM ist danach meist Zufall, muss es aber nicht sein."""
        self._nvm_abbruch()
        if not ram_bleibt:
            self.ram[0x40:0x1040] = self.zufall.randbytes(0x1000) if hasattr(self.zufall, 'randbytes') \
                else bytes(self.zufall.randrange(256) for _ in range(0x1000))
        self.reset(POR)

    def spannung(self, volt):
        """Versorgung fällt auf diesen Wert. LVD-Reset, wenn er eingeschaltet ist: Schwellen DS Tab. 4, der ungünstigere Wert."""
        if self.spmsc1 & 0x14 == 0x14 and volt < (4.2 if self.spmsc2 & 0x40 else 2.56):
            self.reset(LVD)

    def _uebergeben(self, start):
        """Vorspann: derselbe Zustand, wie ihn der Lader dem Programm übergibt (lader/LIESMICH.md, „Übergabe“), nur ohne Laufzeit."""
        k = _konstanten()
        for a, w in ((0x3034, k['HAL_WDOG_FRIST'] >> 8), (0x3035, k['HAL_WDOG_FRIST'] & 0xFF), (0x3031, k['HAL_WDOG_CS2']),
                     (0x3030, k['HAL_WDOG_CS1'])):
            self._wdog(a, w)
        self.wd_konf_bis, self.wd_fest = UNENDLICH, True
        self.einmal.add(0x3004)
        self.reg[0x3004] = k['HAL_SOPT1']
        for p in range(8):
            self.port[p], self.oe[p] = k['HAL_PT%s_SICHER' % 'ABCDEFGH'[p]], k['HAL_PT%s_AUS' % 'ABCDEFGH'[p]]
        self._pins()
        self.t += 400000                                        # rund 45 ms: Einrasten und Prüfsumme des Laders
        tafel = self.flash[k['HAL_LADER_TAFEL'] - 0x8000:][:2]
        c3, c4 = self.trimm_soll if tafel == b'\xff\xff' else tafel
        self._ics(0x303A, c3)
        self._ics(0x303B, c4)
        self.lock_ab, self.lols = self.us(), 1
        self.wd_start = self.us()
        self.pc = start

    # ---------------------------------------------------------------- ICS
    def _dco(self):
        soll = self.trimm_soll[0] * 2 + self.trimm_soll[1]
        # Werkswert nach dem Reset (0x80, ungetrimmt): rund 31,25 kHz. Danach 0,174 % je Halbschritt, größer = langsamer: Mittel aus
        # 59 Punkten am Chip der Maschine (docs/originalplatine/h1-taktabgleich.md)
        if not self.abgeglichen:
            return 31.25 * 0.512
        ist = self.c3 * 2 + (self.c4 & 1)
        return 36.0 * 0.512 * (1 + 0.00174 * (soll - ist)) * (1 + self.fehltakt)

    @property
    def abgeglichen(self):
        return 0x303A in self.reg

    def _bus(self):
        return self._dco() / (1 << (self.c2 >> 5))

    def _lock(self):
        return self.us() >= self.lock_ab and not self.fll_tot

    # ---------------------------------------------------------------- Ports
    def _pins(self):
        neu = {}
        for p in range(8):
            for b in range(8):
                if self.oe[p] >> b & 1:
                    neu[p, b] = self.port[p] >> b & 1
        if neu != self.pegel:
            self.pegel = neu
            self.pinlog.append((self.us(), dict(neu)))

    # ---------------------------------------------------------------- Interrupts
    def _irq(self):
        v = 0xFFD8 if self.mt_tof and self.mt_sc & 0x40 else self.anz.vektor() or self.esp.vektor()
        self.irq_vektor = v
        self.irq = bool(v)

    # Rang laut RM Tab. 5-1: höhere Adresse geht vor. MTIM0 (FFD8) liegt über SCI0 und dieses über SCI1, deshalb die Reihenfolge oben.

    # ---------------------------------------------------------------- Ereignisse
    def _wd_ende(self):
        """Ablauf des Watchdogs in Bustakten."""
        cs1, cs2, toval = (self.wd['cs1'], self.wd['cs2'], self.wd['toval']) if self.wd_fest else (0x80, 1, 4)
        if not cs1 & 0x80:
            return UNENDLICH
        if cs2 & 3 != 1:
            self.verstoss('Watchdog läuft nicht vom LPO')
        us = self.wd_start + toval * 1e6 / self.lpo_hz * (256 if cs2 & 0x10 else 1)
        return self.t0 + (us - self.us0) * self.f

    def _plane(self):
        self.wd_t = self._wd_ende()
        self.naechstes = min(self.wd_t, self.mt_naechst, self.ad_fertig, self.nv_fertig, self.anz.naechstes(),
                             self.esp.naechstes(), self.mini.naechstes(), self.wd_konf_bis)

    def ereignisse(self):
        t = self.t
        self.ereignis_zahl += 1
        if t >= self.wd_konf_bis:
            self.wd_konf_bis = UNENDLICH
            if {'toval', 'cs1', 'cs2'} <= self.wd['geschrieben']:
                self.wd_fest = True
                self.wd_start = self.us()
            else:
                self.verstoss('Watchdog nicht binnen 128 Bustakten eingestellt')
        if t >= self.wd_t and self.wd_konf_bis == UNENDLICH:
            self._plane()
            if t >= self.wd_t:
                self.reset(WDOG)
                return
        if t >= self.mt_naechst:
            self.mt_tof = 1
            self.mt_naechst += (self.mt_mod + 1) << (self.mt_clk & 15)
        if t >= self.ad_fertig:
            self.ad_fertig = UNENDLICH
            self.ad_coco = 0x80
            self.ad_wert = self._analog(self.ad_sc1 & 0x1F)
        if t >= self.nv_fertig:
            self._nvm_ende()
        for s in (*self.scis, self.mini):
            s.faellig()
        self._irq()
        self._plane()

    # ---------------------------------------------------------------- ESP-Leitung unter kurzem Namen: Die meisten Läufe brauchen nur sie
    def baud(self):
        return self.esp.baud()

    def sende(self, *a, **k):
        self.esp.sende(*a, **k)

    @property
    def gesendet(self):
        return self.esp.gesendet

    @property
    def rx(self):
        return self.esp.rx

    # ---------------------------------------------------------------- ADC
    def _analog(self, k):
        if k < 16 and not (self.ad[0x30AD] << 8 | self.ad[0x30AC]) >> k & 1:
            self.verstoss('ADC-Kanal %d ohne APCTL' % k)
            return 0
        if k == 23 and not self.spmsc1 & 1:
            return 0
        w = self.analog.get(k, 0)
        return w() if callable(w) else w

    def _adc_start(self, w):
        self.ad_sc1, self.ad_coco = w & 0x7F, 0
        self.ad_fertig = UNENDLICH
        if w & 0x1F == 0x1F or self.adc_tot:
            return
        sc3 = self.ad[0x12]
        teiler = (1, 2, 4, 8)[sc3 >> 5 & 3] * (2 if sc3 & 3 == 1 else 1)
        adck = self.f / teiler
        if sc3 & 3 > 1 or not 0.4 <= adck <= 4.0:
            self.verstoss('ADC-Takt %.2f MHz außerhalb 0,4..4 MHz' % adck)
        if sc3 & 0x0C != 0x08:
            self.verstoss('ADC nicht auf 12 Bit')
        self.ad_fertig = self.t + int((45 if sc3 & 0x10 else 25) * teiler) + 5

    # ---------------------------------------------------------------- FTM2 (RM S. 304-355), FTMEN = 0: Zähltakt ist der halbe Bustakt
    def _ftm_laeuft(self):
        return self.ftm['sc'] & 0x18 == 0x08 and not self.ftm_tot

    def _ftm_runden(self):
        """Überläufe seit ftm_ab."""
        return (self.t - self.ftm_ab) // (2 * (self.ftm['mod'] + 1) << (self.ftm['sc'] & 7)) if self._ftm_laeuft() else 0

    def _ftm_neu(self, ab_t):
        """Neuer Verlauf an Pin 13 ab dem Bustakt ab_t."""
        f = self.ftm
        takt = self.f / 2 / (1 << (f['sc'] & 7))
        us = self.us0 + (ab_t - self.t0) / self.f
        an = f['c4sc'] & 0x0C and f['c4sc'] & 0x20
        self.ftm_log.append((us, f['c4v'] if an and self._ftm_laeuft() else None, (f['mod'] + 1) / takt, takt))

    def ftm_halt(self):
        """Zähler bleibt stehen (nur für Tests), der Pin behält low."""
        self.ftm_tof = self._ftm_runden() or self.ftm_tof
        self.ftm_tot = True
        self.ftm_log.append((self.us(), 0, 200.0, self.f / 2))

    def _ftm_lesen(self, a):
        f = self.ftm
        if a == 0x30C0:
            n = self._ftm_runden()
            tof = n > self.ftm_tof
            self.ftm_gelesen = n if tof else None
            return tof << 7 | f['sc']
        return {0x30C3: f['mod'] >> 8, 0x30C4: f['mod'] & 0xFF, 0x30D1: f['c4sc'], 0x30D2: f['c4v'] >> 8, 0x30D3: f['c4v'] & 0xFF,
                0x30D4: f['c5sc']}[a]

    def _ftm_schreiben(self, a, w):
        f, lief = self.ftm, self._ftm_laeuft()
        if a == 0x30C0:
            if w & 0x60:
                self.verstoss('FTM2 mit Interrupt oder mittenzentriert')
            if not w & 0x80 and self.ftm_gelesen is not None:
                self.ftm_tof = self.ftm_gelesen          # ein Überlauf nach dem Lesen bleibt stehen (S. 305)
            self.ftm_gelesen = None
            self.ftm_halb['mod'] = {}
            alt, f['sc'] = f['sc'], w & 0x1F
            if alt != f['sc']:
                self.ftm_ab, self.ftm_tof = self.t, 0
                self._ftm_neu(self.t)
        elif a in (0x30D1, 0x30D4):
            name = 'c4sc' if a == 0x30D1 else 'c5sc'
            if name == 'c4sc':
                self.ftm_halb['c4v'] = {}
            if w & 0x40:
                self.verstoss('FTM2 mit Kanalinterrupt')
            if name == 'c5sc' and w & 0x0C:
                self.verstoss('FTM2 Kanal 5 steuert die Status-LED')
            alt, f[name] = f[name], w & 0x3C
            if alt != f[name]:
                self._ftm_neu(self.t)
        else:
            name = 'mod' if a in (0x30C3, 0x30C4) else 'c4v'
            halb = self.ftm_halb[name]
            halb[a in (0x30C3, 0x30D2)] = w
            if len(halb) == 2:
                neu = halb[True] << 8 | halb[False]
                self.ftm_halb[name] = {}
                if neu == f[name]:
                    return
                ab = self.t                              # steht der Zähler, gilt der Wert sofort, sonst ab dem nächsten Überlauf (S. 354 f.)
                if lief:
                    p = 2 * (f['mod'] + 1) << (f['sc'] & 7)
                    ab = self.ftm_ab + (self._ftm_runden() + 1) * p
                    if name == 'mod':
                        self.verstoss('FTM2: Periode im Lauf geändert')
                f[name] = neu
                self._ftm_neu(ab)

    def ftm_abschnitte(self, von, bis):
        """Verlauf an Pin 13 zwischen zwei Zeiten in us: (1, 0 oder None = hochohmig, Dauer in us)."""
        log = self.ftm_log
        while len(log) > 1 and log[1][0] <= von:
            log.pop(0)
        for i, (ab, c4v, periode, takt) in enumerate(log):
            ende = min(bis, log[i + 1][0] if i + 1 < len(log) else bis)
            t = max(von, ab)
            if t >= ende:
                continue
            hoch = 0 if not c4v else min(periode, c4v / takt)
            if c4v is None or hoch in (0, periode):
                yield None if c4v is None else int(hoch > 0), ende - t
                continue
            while t < ende - 1e-6:
                lage = (t - ab) % periode
                if periode - lage < 1e-6:
                    lage = 0.0
                an = lage < hoch - 1e-6
                stueck = min(ende - t, (hoch if an else periode) - lage)
                yield int(an), stueck
                t += stueck

    # ---------------------------------------------------------------- NVM
    def _nvm_schreibe(self, a, w):
        n = self.nv
        if not n['stat'] & 0x80:
            self.verstoss('NVM-Register 0x%04X während eines Befehls beschrieben' % a)
            return
        if a == 0x3020:
            if n['clk'] & 0x40:
                self.verstoss('FCLKDIV nach dem Sperren beschrieben')
            else:
                n['clk'] = w & 0x7F | 0x80
        elif a == 0x3022:
            n['ix'] = w & 7
        elif a == 0x3028:
            self._fprot(w)
        elif a == 0x3029:                                       # nur mehr Schutz, nie weniger (RM S. 115)
            if n['eeprot'] & 0x80:
                n['eeprot'] = w & 0x87
            elif not w & 0x80:
                n['eeprot'] = max(n['eeprot'] & 7, w & 7)
        elif a in (0x302A, 0x302B):
            n['ccob'][n['ix']][a - 0x302A] = w
        elif a == 0x3026:
            n['stat'] &= ~(w & 0x30) & 0xFF
            if w & 0x80:
                self._nvm_befehl()

    def _fprot(self, w):
        """Schutz lässt sich nur verschärfen (RM Tab. 4-13 S. 88), die Größen nur ändern, solange ihr Bereich abgeschaltet ist (S. 114)."""
        n, alt = self.nv, self.nv['prot']
        von, nach = ((x >> 5 & 4) | (x >> 4 & 2) | (x >> 2 & 1) for x in (alt, w))      # FPOPEN, FPHDIS, FPLDIS = Nummer des Szenarios
        if nach not in ((0, 1, 2, 3), (1, 3), (2, 3), (3,), (3, 4), (2, 3, 4, 5), (1, 3, 4, 6), range(8))[von]:
            return
        fest = (0 if alt & 0x20 else 0x18) | (0 if alt & 4 else 3)
        n['prot'] = (w & ~fest | alt & fest) & 0xFF | 0x40

    def _nvm_befehl(self):
        n = self.nv
        if n['stat'] & 0x30:
            self.verstoss('NVM-Befehl trotz stehender Fehlermerker')
            return
        befehl, hoch = n['ccob'][0]
        adr = n['ccob'][1][0] << 8 | n['ccob'][1][1]
        n['stat'] &= 0x7C
        fclk = self.f / ((n['clk'] & 0x3F) + 1)
        if not 0.8 <= fclk <= 1.05:
            self.verstoss('NVM-Takt %.3f MHz außerhalb 0,8..1,05 MHz' % fclk)
        flash = befehl in (0x06, 0x0A)
        ix = {0x06: (3, 5), 0x0A: (1,), 0x11: (2, 3, 4, 5), 0x12: (1,)}.get(befehl, ())
        if flash and self.flash_befehle:
            gut = adr >= 0x8000 and not adr & 3 and not (befehl == 6 and n['ix'] == 5 and adr & 7)
        else:                                                   # auch Löschen von allem, Entsperren, Program once …: nie erlaubt
            gut = not flash and 0x3100 <= adr <= 0x31FF
        if not n['clk'] & 0x80 or hoch or not gut or n['ix'] not in ix:
            n['stat'] |= 0xA0
            self.verstoss('NVM-Befehl %02X an %02X%04X abgelehnt (IX %d)' % (befehl, hoch, adr, n['ix']))
            return
        if self._geschuetzt(befehl, adr):
            n['stat'] |= 0x90
            self.nvm_liste.append((self.us(), befehl, adr, 0x10))
            return
        self.nvm_liste.append((self.us(), befehl, adr, 0))
        if befehl == 0x06:
            daten = [b for w in n['ccob'][2:n['ix'] + 1] for b in w]            # Wort 0 oben = niedrigste Adresse (RM Tab. 4-28)
            dauer = (68 / fclk * self.f + 1397) if len(daten) == 4 else (122 / fclk * self.f + 2128)
        elif befehl == 0x0A:
            daten, dauer = None, 20015 / fclk * self.f + 868
        else:
            i = 0 if self.nvm_byte == 'hi' else 1
            daten = [n['ccob'][2 + k][i] for k in range(n['ix'] - 1)] if befehl == 0x11 else None
            dauer = (5015 / fclk * self.f + 756) if befehl == 0x12 else (47 * len(daten) / fclk * self.f + 622 + 749 * len(daten))
        self.nv_tut = (befehl, adr if flash else adr - 0x3100, daten)
        self.nv_ab, self.nv_dauer = self.t, int(dauer)
        self.nv_fertig = UNENDLICH if self.nvm_tot else self.t + int(dauer)
        if flash:
            self.belegt = True
            self._gemerkt = dict(self.speicher)                 # Nächster Befehl aus dem Flash geht jetzt durch _befehl() und fällt auf
            self.speicher.clear()

    def _geschuetzt(self, befehl, adr):
        if befehl in (0x11, 0x12):                              # DPOPEN = 0 schützt (DPS + 1) x 32 Byte ab 0x3100 (RM S. 88 f.)
            e = self.nv['eeprot']
            return not e & 0x80 and adr < 0x3100 + ((e & 7) + 1) * 32
        p = self.nv['prot']                                     # RM Tab. 4-12, 4-14, 4-15
        oben = not p & 0x20 and adr >= 0x10000 - (0x800 << (p >> 3 & 3))
        unten = not p & 4 and adr < 0x8000 + (0x400 << (p & 3))
        return (oben or unten) == bool(p & 0x80)

    def _flash_frei(self, von, n):
        """Flash-Befehl vorbei: übersetzte Befehle zurück, außer aus dem geänderten Bereich."""
        self.belegt = False
        self.speicher.update({pc: e for pc, e in self._gemerkt.items() if not von - 3 <= pc < von + n})
        self._gemerkt = {}

    def _phrase_pruefen(self, a):
        p = a & 0xFFF8
        if a // SEKTOR in self.unfertig:
            self.verstoss('Sektor 0x%04X beschrieben, dessen Löschen abgebrochen war' % (a & 0xFE00))
        if self.flash[p - 0x8000:p - 0x7FF8] != b'\xff' * 8:    # RM S. 97: Die ganze Phrase muss gelöscht sein
            self.verstoss('Phrase 0x%04X ohne Löschen beschrieben' % p)

    def _nvm_ende(self):
        befehl, a, daten = self.nv_tut
        self.nv_fertig, self.nv_tut = UNENDLICH, None
        self.nv['stat'] |= 0x80
        if befehl == 0x0A:
            a &= 0xFE00
            self.flash[a - 0x8000:a - 0x8000 + SEKTOR] = b'\xff' * SEKTOR
            self.unfertig.discard(a // SEKTOR)
            self._flash_frei(a, SEKTOR)
        elif befehl == 0x06:
            self._phrase_pruefen(a)
            for k, b in enumerate(daten):
                self.flash[a - 0x8000 + k] &= b
            self._flash_frei(a, len(daten))
        elif befehl == 0x12:
            self.eeprom[a & 0xFE], self.eeprom[a | 1] = 0xFF, 0xFF
        else:
            for k, b in enumerate(daten):
                if self.eeprom[a + k] != 0xFF:
                    self.verstoss('EEPROM 0x%02X ohne Löschen beschrieben' % (a + k))
                self.eeprom[a + k] &= b
        if self.nvm_fehler == 'mgstat':
            self.nv['stat'] |= 2
        elif self.nvm_fehler == ('klebt' if befehl in (0x12, 0x0A) else 'kippt'):
            if befehl in (0x06, 0x0A):
                self.flash[a - 0x8000] ^= 0x10
            else:
                self.eeprom[a] ^= 0x10

    def _nvm_abbruch(self):
        """Reset oder Stromausfall während eines Befehls: Inhalt halb fertig, je nachdem, wie weit er war (RM S. 79)."""
        if self.nv_tut is None:
            return
        befehl, a, daten = self.nv_tut
        self.nv_tut, self.nv_fertig = None, UNENDLICH
        z, anteil = self.zufall, min(1.0, max(0.0, (self.t - self.nv_ab) / self.nv_dauer))
        art = z.choice(('misch', 'misch', 'alt', 'neu'))        # Zellen kippen einzeln, noch gar nicht oder scheinbar schon alle

        def halb(alt, neu):
            if art != 'misch':
                return alt if art == 'alt' else neu
            maske = sum((z.random() < anteil) << i for i in range(8))
            return alt & ~maske & 0xFF | neu & maske
        if befehl in (0x06, 0x0A):
            if befehl == 0x0A:
                a, daten = a & 0xFE00, b'\xff' * SEKTOR
                self.unfertig.add(a // SEKTOR)
            i = a - 0x8000
            self.flash[i:i + len(daten)] = bytes(halb(x, x & y if befehl == 6 else y) for x, y in zip(self.flash[i:i + len(daten)], daten))
            self._flash_frei(a, len(daten))
        else:
            if befehl == 0x12:
                a, daten = a & 0xFE, b'\xff\xff'
            for k, b in enumerate(daten):
                self.eeprom[a + k] = halb(self.eeprom[a + k], b)

    # ---------------------------------------------------------------- Speicher
    def lese(self, a):
        a &= 0xFFFF
        if a >= 0x8000:
            if self.belegt:
                self.verstoss('Flash 0x%04X während eines Flash-Befehls gelesen' % a)
                return self.zufall.randrange(256)
            return self.flash[a - 0x8000]
        if 0x40 <= a < 0x1040:
            return self.ram[a]
        if 0x3100 <= a < 0x3200:
            if not self.nv['stat'] & 0x80:
                self.verstoss('EEPROM während eines NVM-Befehls gelesen')
                return 0xFF
            return self.eeprom[a - 0x3100]
        if a < 0x40 or 0x3000 <= a < 0x3100:
            return self._reg_lesen(a)
        self.nach_befehl = ILAD
        return 0

    def schreibe(self, a, w):
        a &= 0xFFFF
        if 0x40 <= a < 0x1040:
            self.ram[a] = w
        elif a < 0x40 or 0x3000 <= a < 0x3100:
            self._reg_schreiben(a, w)
        elif a >= 0x8000 or 0x3100 <= a < 0x3200:
            self.verstoss('Schreibzugriff auf 0x%04X im NVM-Bereich' % a)
        else:
            self.nach_befehl = ILAD

    def unterbrich(self, vektor):
        self.isr = 1
        self.ereignis_zahl += 1
        super().unterbrich(vektor)

    def _reg_lesen(self, a):
        if a not in self.erlaubt:
            self.verstoss('fremdes Register 0x%04X gelesen' % a)
        if a < 8:
            ein = self.ie[a] & ~self.oe[a]
            aus = 0
            for b in range(8):
                if ein >> b & 1:
                    p = self.aussen(a, b)
                    if p is None:                      # offen: nur der Pull-up hält ihn, sonst gilt der schlechtere Wert
                        p = self.reg.get(0x30F0 + a, 0) >> b & 1
                    aus |= (p & 1) << b
            return self.port[a] & ~ein & 0xFF | aus
        if a == 0x10:
            return self.ad_coco | self.ad_sc1
        if a == 0x14:
            return self.ad_wert >> 8
        if a == 0x15:
            self.ad_coco = 0
            return self.ad_wert & 0xFF
        if a in self.ad:
            return self.ad[a]
        if a == 0x18:
            self.mt_gelesen = bool(self.mt_tof)
            return self.mt_tof << 7 | self.mt_sc
        if a == 0x19:
            return self.mt_clk
        if a == 0x1A:
            return self._mtim_stand()
        if a == 0x1B:
            return self.mt_mod
        if a == 0x3000:
            return self.srs & 0xFE
        if 0x3030 <= a <= 0x3035:
            return self._wdog_lesen(a)
        if 0x30F8 <= a <= 0x30FF:
            return self.uuid[a - 0x30F8]
        if 0x3020 <= a <= 0x302C:
            n = self.nv
            return {0x3020: n['clk'], 0x3021: self.flash[0x7F7F], 0x3022: n['ix'], 0x3026: n['stat'], 0x3028: n['prot'], 0x3029: n['eeprot'],
                    0x302A: n['ccob'][n['ix']][0], 0x302B: n['ccob'][n['ix']][1]}.get(a, 0)
        if a == 0x3038:
            return self.c1
        if a == 0x3039:
            return self.c2
        if a == 0x303A:
            return self.c3
        if a == 0x303B:
            return self.c4
        if a == 0x303C:
            return self.lols << 7 | (0x40 if self._lock() else 0) | 0x10
        if 0x3060 <= a <= 0x3068:
            return self._crc_lesen(a)
        if 0x3080 <= a <= 0x308F:
            return self.scis[a >> 3 & 1].lies(a & 7)
        if 0x3090 <= a <= 0x3097:
            return self.mini.lies(a & 7)
        if a == 0x300E:
            return self.reg.get(a, 0x7E)
        if 0x30C0 <= a <= 0x30E9:
            return self._ftm_lesen(a)
        if 0x30B0 <= a <= 0x30B7:
            return self.oe[a - 0x30B0]
        if 0x30B8 <= a <= 0x30BF:
            return self.ie[a - 0x30B8]
        return self.reg.get(a, 0)

    def aussen(self, port, bit):
        """Pegel, den die Außenwelt an einen Eingang legt, None = nichts angeschlossen. Tests überschreiben das."""
        return 1

    def _reg_schreiben(self, a, w):
        if a not in self.erlaubt and a != 0x3033 and a != 0x3035:      # zweites Byte der 16-Bit-Register
            self.verstoss('fremdes Register 0x%04X mit 0x%02X beschrieben' % (a, w))
        if self.protokoll:
            self.log.append((self.t, a, w))
        if a < 8:
            self.port[a] = w
            self._pins()
        elif a == 0x10:
            self._adc_start(w)
            self._plane()
        elif a in self.ad:
            self.ad[a] = w
        elif 0x18 <= a <= 0x1B:
            self._mtim(a, w)
        elif a in (0x3004, 0x3040, 0x3041):
            if a in self.einmal:
                self.verstoss('einmal schreibbares Register 0x%04X zweimal beschrieben' % a)
            self.einmal.add(a)
            self.reg[a] = w
            if a == 0x3040:
                self.spmsc1 = w
            elif a == 0x3041:
                self.spmsc2 = w
            elif w & 0x0C != 0x0C or w & 1:
                self.verstoss('SOPT1 = 0x%02X sperrt BDM oder RESET oder erlaubt STOP' % w)
        elif 0x3020 <= a <= 0x302C:
            self._nvm_schreibe(a, w)
            self._plane()
        elif 0x3030 <= a <= 0x3037:
            self._wdog(a, w)
        elif 0x3038 <= a <= 0x303E:
            self._ics(a, w)
        elif 0x3060 <= a <= 0x3068:
            self._crc(a, w)
        elif 0x3080 <= a <= 0x308F:
            self.scis[a >> 3 & 1].schreibe(a & 7, w)
        elif 0x3090 <= a <= 0x3097:
            self.mini.schreibe(a & 7, w)
            self.mini.vektor()
        elif a == 0x300E:
            self._takte_der_bausteine(w & 0x7E)
        elif 0x30C0 <= a <= 0x30E9:
            self._ftm_schreiben(a, w)
        elif 0x30B0 <= a <= 0x30B7:
            self.oe[a - 0x30B0] = w
            self._pins()
        elif 0x30B8 <= a <= 0x30BF:
            self.ie[a - 0x30B8] = w
        else:
            self.reg[a] = w

    def _mtim(self, a, w):
        if a == 0x18:
            if w & 0x40 and self.mt_tof and not (self.mt_gelesen and not w & 0x80) and not w & 0x20:
                self.verstoss('TOIE bei stehendem TOF gesetzt')
            if self.mt_gelesen and not w & 0x80 or w & 0x20:
                self.mt_tof = 0
            self.mt_gelesen = False
            lief = not self.mt_sc & 0x10
            self.mt_sc = w & 0x50
            if w & 0x10:
                self.mt_naechst = UNENDLICH
            elif not lief or w & 0x20:
                self.mt_naechst = self.t + ((self.mt_mod + 1) << (self.mt_clk & 15))
        elif a == 0x19:
            self.mt_clk = w
        elif a == 0x1B:
            self.mt_mod, self.mt_tof = w, 0
            if not self.mt_sc & 0x10:
                self.mt_naechst = self.t + ((w + 1) << (self.mt_clk & 15))
        if self.takt_tot:
            self.mt_naechst = UNENDLICH
        self._irq()
        self._plane()

    def _mtim_stand(self):
        if self.mt_naechst >= UNENDLICH:
            return 0
        rest = self.mt_naechst - self.t                         # Takte bis zum Überlauf
        return max(0, self.mt_mod - (rest - 1 >> (self.mt_clk & 15))) & 0xFF

    def _wdog_lesen(self, a):
        g = self.wd
        if a in (0x3032, 0x3033):
            n = int((self.us() - self.wd_start) * self.lpo_hz / 1e6)
            return n >> 8 & 0xFF if a == 0x3032 else n & 0xFF
        return {0x3030: g['cs1'], 0x3031: g['cs2'], 0x3034: g['toval'] >> 8, 0x3035: g['toval'] & 0xFF}[a]

    def _wdog(self, a, w):
        g = self.wd
        if a in (0x3032, 0x3033):
            soll = ((0x3032, 0xA6), (0x3033, 0x02), (0x3032, 0xB4), (0x3033, 0x80))[g['folge']]
            if (a, w) != soll or (g['folge'] >= 2 and self.t - g['zeit'] > 16) or self.wd_konf_bis != UNENDLICH:
                self.verstoss('Watchdog falsch bedient')
                self.nach_befehl = WDOG
                return
            g['folge'] += 1
            if g['folge'] == 2:
                g['zeit'] = self.t
            elif g['folge'] == 4:
                if not self.i:
                    self.verstoss('Watchdog mit offenen Interrupts bedient')
                g['folge'] = 0
                if self.fuettern:
                    self.max_fuetter_abstand = max(self.max_fuetter_abstand, self.us() - self.wd_start)
                self.fuettern.append(self.us())
                self.wd_start = self.us()
                self._plane()
            return
        name = {0x3030: 'cs1', 0x3031: 'cs2', 0x3034: 'toval', 0x3035: 'toval', 0x3036: 'win', 0x3037: 'win'}[a]
        if a not in (0x3035, 0x3037) and name in g['geschrieben']:
            self.verstoss('Watchdog-Register 0x%04X zweimal beschrieben' % a)
            return
        g['geschrieben'].add(name)
        if a == 0x3034:
            g['toval'] = w << 8
        elif a == 0x3035:
            g['toval'] |= w
            if not g['toval']:
                self.verstoss('TOVAL = 0')
        else:
            g[name] = w

    def _ics(self, a, w):
        if a == 0x3038:
            self.c1 = w
        elif a == 0x3039:
            self.c2 = w
            self._neuer_takt(self._bus())
        elif a in (0x303A, 0x303B):
            if a == 0x303A:
                self.c3 = w
            else:
                self.c4 = w
            self.reg[a] = w
            self.lock_ab = self.us() + 2000                 # DS Tab. 12: höchstens 2 ms
            self.lols = 1                                   # beim Abgleich rastet die FLL aus
            self._neuer_takt(self._bus())
        elif a == 0x303C and w & 0x80:
            self.lols = 0

    def _crc(self, a, w):
        lage = {0x3060: 24, 0x3061: 16, 0x3062: 8, 0x3063: 0, 0x3064: 24, 0x3065: 16, 0x3066: 8, 0x3067: 0}.get(a)
        if a == 0x3068:
            self.crc_ctrl = w
        elif a >= 0x3064:
            self.crc_poly = self.crc_poly & ~(0xFF << lage) | w << lage
        elif self.crc_ctrl & 2:
            w = _SPIEGEL[w] if self.crc_ctrl >> 6 == 1 else w
            self.crc = self.crc & ~(0xFF << lage) | w << lage
        elif a == 0x3063:
            if self.crc_ctrl == 0x55 and self.crc_poly == IEEE:
                b = w if self.crc32_falsch else _SPIEGEL[w]
                self.crc = (self.crc << 8 & 0xFFFFFFFF) ^ _CRC32[self.crc >> 24 ^ b]
                return
            if self.crc_poly & 0xFFFF != 0x1021 or self.crc_ctrl:
                self.verstoss('CRC-Baustein weder auf CCITT noch auf CRC-32 gestellt')
            self.crc = self.crc & 0xFFFF0000 | (self.crc << 8 & 0xFF00) ^ _CRC[self.crc >> 8 & 0xFF ^ w]

    def _crc_lesen(self, a):
        if a == 0x3068:
            return self.crc_ctrl
        if a >= 0x3064:
            return self.crc_poly >> 8 * (0x3067 - a) & 0xFF
        w = self.crc >> 8 * (0x3063 - a) & 0xFF
        if self.crc_ctrl & 4:
            w ^= 0xFF
        return _SPIEGEL[w] if self.crc_ctrl >> 4 & 3 == 1 and not self.crc32_falsch else w

    def _takte_der_bausteine(self, w):
        """SCG_C3: Ohne Takt steht der Baustein, danach muss er neu eingestellt werden (RM S. 224)."""
        self.reg[0x300E] = w
        for s in (*self.scis, self.mini):
            if not s.laeuft():
                s.reset()
        self._irq()
        self._plane()

    # ---------------------------------------------------------------- Lauf
    def _befehl(self, pc):
        if pc < 0x8000:
            return self._ram_befehl(pc)
        if self.belegt:                     # Der Kern holt Unsinn und läuft irgendwohin: hier ein sofortiger Reset
            self.verstoss('Befehl aus dem Flash geholt, während ein Flash-Befehl läuft')
            return self._ungueltig(pc)
        f = dekodiere(self.ab.lies, pc)
        if f is None or f.code in NUR_MIT_SEITEN or f.name in ('STOP', 'BGND'):
            e = self._ungueltig(pc)
        else:
            tu = uebersetze(f)
            h = self.haken.get(pc)
            if h:
                def mit_haken(k, tu=tu, h=h):
                    h(k)
                    tu(k)
                e = (mit_haken, f.ende & 0xFFFF, TAKTE[f.code])
            else:
                if f.name == 'RTI':
                    def rti(k, tu=tu):
                        tu(k)
                        k.isr = 0
                    tu = rti
                e = (tu, f.ende & 0xFFFF, TAKTE[f.code])
        self.speicher[pc] = e
        return e

    @staticmethod
    def _ungueltig(pc):
        def falsch(k):
            k.nach_befehl = ILOP
        return falsch, pc, 1

    def _ram_befehl(self, pc):
        """Code im RAM: nie über self.speicher, denn er kann sich ändern. Übersetzt wird neu, sobald ein Byte anders ist."""
        roh, e = self._ram_befehle.get(pc, (None, None))
        if roh is None or self.ram[pc:pc + len(roh)] != roh:
            f = dekodiere(self.ab.lies, pc) if 0x40 <= pc < 0x1040 else None
            if f is None or f.code in NUR_MIT_SEITEN or f.name in ('STOP', 'BGND') or f.ende > 0x1040:
                return self._ungueltig(pc)
            tu, h = uebersetze(f), self.haken.get(pc)
            if h:
                def mit_haken(k, tu=tu, h=h):
                    h(k)
                    tu(k)
                e = (mit_haken, f.ende, TAKTE[f.code])
            else:
                e = (tu, f.ende, TAKTE[f.code])
            self._ram_befehle[pc] = bytes(self.ram[pc:f.ende]), e
        return e

    def hake(self, pc, f):
        self.haken[pc] = f
        self.speicher.pop(pc, None)
        self._ram_befehle.pop(pc, None)

    def kippe(self, a, maske=1):
        self.flash[a - 0x8000] ^= maske
        self.speicher.clear()

    # Vier Warteschleifen werden übersprungen, immer in ganzen Durchläufen und nur, solange kein Ereignis dazwischen liegt.
    # Das Ergebnis ist taktgenau dasselbe (Test t_abkuerzung), der Lauf rund viermal so schnell.
    def _runden(self, dauer, hoechstens=UNENDLICH):
        return max(0, min(int(min(self.naechstes, self.lauf_ende) - self.t) // dauer - 1, hoechstens))

    def leerlauf(self, von, bis):
        """Haken an hal_jetzt(): Die Hauptschleife wartet auf den nächsten Takt (Aufruf aus von..bis)."""
        if self.i or not von <= self.ram[self.sp + 1] << 8 | self.ram[self.sp + 2] < bis:
            return
        t, zahl = self.leer
        dauer = self.t - t
        if zahl == self.ereignis_zahl and 0 < dauer < 1000 and not self.irq:
            self.t += dauer * self._runden(dauer)
        self.leer = self.t, self.ereignis_zahl

    def warte_adc(self):
        """Haken am Kopf der Abfrageschleife in wandle(): je Durchlauf 11 Takte, A zählt herunter."""
        if not self.ad_coco and not self.irq:
            n = self._runden(11, self.a - 2)
            self.a -= n
            self.t += 11 * n

    def sicher_schleife(self, dauer):
        """Haken am Kopf der Endlosschleife in hal_sicher(): schreibt immer dieselben Pegel."""
        self.t += dauer * self._runden(dauer)

    def crc_stueck(self, zeiger, bis):
        """Haken an hal_crc_stueck(): alle Byte bis auf das letzte, je 18 Takte."""
        a = self.ram[zeiger] << 8 | self.ram[zeiger + 1]
        n = (self.ram[bis] << 8 | self.ram[bis + 1]) - a - 1
        if self.irq or n < 1 or a < 0x8000 or self.crc_ctrl or self.crc_poly != 0x1021 or min(self.naechstes, self.lauf_ende) - self.t < 18 * n + 40:
            return
        c = self.crc & 0xFFFF
        for b in self.flash[a - 0x8000:a - 0x8000 + n]:
            c = (c << 8 & 0xFF00) ^ _CRC[c >> 8 ^ b]
        self.crc, a = c, a + n
        self.ram[zeiger], self.ram[zeiger + 1] = a >> 8, a & 0xFF
        self.t += 18 * n

    def crc32_stueck(self, bis, dauer):
        """Haken am Kopf der CRC-32-Schleife des Laders (H:X läuft bis vor die Adresse in bis), dauer Takte je Byte. Höchstens bis vor das
        letzte Byte jeder Seite: Danach bedient die Schleife den Watchdog."""
        a = self.h << 8 | self.x
        n = min((self.ram[bis] << 8 | self.ram[bis + 1]) - a - 1, 255 - self.x, int(min(self.naechstes, self.lauf_ende) - self.t - 40) // dauer)
        if n < 1 or a < 0x8000 or self.belegt or self.crc_ctrl != 0x55 or self.crc_poly != IEEE or self.crc32_falsch:
            return
        self.crc = int.from_bytes(((~zlib.crc32(self.flash[a - 0x8000:a - 0x8000 + n], _gespiegelt(self.crc) ^ 0xFFFFFFFF)) & 0xFFFFFFFF)
                                  .to_bytes(4, 'little').translate(_SPIEGEL), 'big')
        self.h, self.x = a + n >> 8, a + n & 0xFF
        self.t += dauer * n

    def crc32_hand_stueck(self, crc, bis, dauer, je_eins):
        """Haken am Kopf der Schleife, die dieselbe CRC-32 ohne Baustein rechnet: Zwischenstand gespiegelt ab crc, höchstes Byte zuerst.
        dauer Takte je Byte und je_eins dazu für jedes herausgeschobene Bit, das 1 ist."""
        a = self.h << 8 | self.x
        n = min((self.ram[bis] << 8 | self.ram[bis + 1]) - a - 1, 255 - self.x)
        c, ende, t = int.from_bytes(self.ram[crc:crc + 4], 'big'), min(self.naechstes, self.lauf_ende) - 40 - dauer - 8 * je_eins, self.t
        if self.belegt or a < 0x8000:
            return
        for b in self.flash[a - 0x8000:a - 0x8000 + n]:
            if t >= ende:
                break
            i = (c ^ b) & 0xFF
            c = c >> 8 ^ _HAND[i][0]
            t += dauer + _HAND[i][1] * je_eins
            a += 1
        self.ram[crc:crc + 4] = c.to_bytes(4, 'big')
        self.h, self.x, self.t = a >> 8, a & 0xFF, t

    def lader_wartet(self):
        """Haken am Kopf der Hauptschleife des Laders: Zwei gleich lange Runden ohne Ereignis, dann ändert auch die nächste nichts, außer
        dass sie den Watchdog bedient."""
        t, zahl = self.leer
        dauer = self.t - t
        if zahl == self.ereignis_zahl and dauer == self.leer_dauer and 0 < dauer < 400:
            wd, self.wd_t = self.wd_t, UNENDLICH
            ziel = min(self.mt_naechst, self.nv_fertig, self.lauf_ende, *(s.naechstes() for s in self.scis))
            self.wd_t = wd
            n = max(0, int(ziel - self.t) // dauer - 1)
            if n:
                self.t += dauer * n
                self.wd_start += dauer * n / self.f
                self.fuettern[-1] += dauer * n / self.f
                self._plane()
        self.leer, self.leer_dauer = (self.t, self.ereignis_zahl), dauer if zahl == self.ereignis_zahl else 0

    def warte_flash(self, zaehler):
        """Haken am Kopf der Warteschleife im RAM: Sie bedient nur den Watchdog, fragt CCIF ab und zählt zaehler (2 Byte) herunter."""
        t, zahl = self.leer
        dauer = self.t - t
        if self.belegt and zahl == self.ereignis_zahl and 0 < dauer < 200 and self.fuettern and self.fuettern[-1] > self.us() - 100:
            rest = (self.ram[zaehler] << 8 | self.ram[zaehler + 1]) - 2
            wd, self.wd_t = self.wd_t, UNENDLICH                # wird in jeder Runde bedient
            n = max(0, min(int(min(self.nv_fertig, self.lauf_ende, *(s.naechstes() for s in self.scis), self.mt_naechst) - self.t) // dauer - 1, rest))
            self.wd_t = wd
            if n:
                rest += 2 - n
                self.ram[zaehler], self.ram[zaehler + 1] = rest >> 8, rest & 0xFF
                self.t += dauer * n
                self.wd_start += dauer * n / self.f
                self.fuettern[-1] += dauer * n / self.f
                self._plane()
        self.leer = self.t, self.ereignis_zahl

    nach_befehl = 0

    def laufe(self, ms):
        """Läuft ms Millisekunden (echte Zeit) oder bis self.halt."""
        ziel = self.us() + ms * 1000.0
        self.halt = False
        speicher = self.speicher
        n = 0
        while not self.halt and self.us() < ziel:
            f = self.f
            ende = self.lauf_ende = self.t + int((ziel - self.us()) * f) + 1
            while self.t < ende and self.f == f and not self.halt:
                pc = self.pc
                e = speicher.get(pc) or self._befehl(pc)
                self.pc = e[1]
                e[0](self)
                n += 1
                self.t += e[2]
                if self.nach_befehl:
                    grund, self.nach_befehl = self.nach_befehl, 0
                    self.reset(grund)
                if self.t >= self.naechstes:
                    self.ereignisse()
                if 0x100 < self.sp < self.min_sp and not self.isr:
                    self.min_sp = self.sp
                if self.i:
                    if self.i_ab is None and self.war_offen:
                        self.i_ab = self.t - e[2]
                    continue
                if self.i_ab is not None:
                    self.max_i = max(self.max_i, self.t - self.i_ab)
                    self.i_ab = None
                self.war_offen = True
                if self.irq:
                    self.i_ab = self.t
                    if self.kette_ab is None:
                        self.kette_ab = self.t
                    self.unterbrich(self.irq_vektor)
                    self.t += 11
                elif self.kette_ab is not None:
                    self.max_kette = max(self.max_kette, self.t - self.kette_ab)
                    self.summe_kette += self.t - self.kette_ab
                    self.kette_ab = None
        self.schritte += n
        return self

    def rufe(self, adr, a=0, x=0, h=0, grenze=100000):
        """Ruft eine Funktion direkt auf und liefert (Bustakte, A, X)."""
        self.a, self.x, self.h = a, x, h
        t = self.t
        ruecksprung = 0x7FF0
        self.push(ruecksprung & 0xFF)
        self.push(ruecksprung >> 8)
        self.pc = adr
        while self.pc != ruecksprung:
            pc = self.pc
            e = self.speicher.get(pc) or self._befehl(pc)
            self.pc = e[1]
            e[0](self)
            self.t += e[2]
            if self.t >= self.naechstes:
                self.ereignisse()
            if self.t - t > grenze:
                raise RuntimeError('Funktion 0x%04X kehrt nicht zurück' % adr)
        return self.t - t, self.a, self.x


def _crc_tabelle():
    aus = []
    for b in range(256):
        c = b << 8
        for _ in range(8):
            c = (c << 1 ^ 0x1021 if c & 0x8000 else c << 1) & 0xFFFF
        aus.append(c)
    return aus


def _crc32_tabelle():
    aus = []
    for b in range(256):
        c = b << 24
        for _ in range(8):
            c = (c << 1 ^ IEEE if c & 0x80000000 else c << 1) & 0xFFFFFFFF
        aus.append(c)
    return aus


def _hand_tabelle():
    """CRC-32 von rechts gerechnet: (Rest, Zahl der Einsen, die herausfallen) je unterem Byte."""
    aus = []
    for i in range(256):
        c, n = i, 0
        for _ in range(8):
            n += c & 1
            c = c >> 1 ^ (0xEDB88320 if c & 1 else 0)
        aus.append((c, n))
    return aus


def _gespiegelt(w):
    return int.from_bytes(w.to_bytes(4, 'big').translate(_SPIEGEL), 'little')


def _konstanten():
    """Werte aus hal_konst.h und die Pins aus pins.def, wie sie Lader und HAL bekommen. Nur für den Vorspann."""
    global _werte
    if _werte is None:
        sys.path.insert(0, os.path.join(HIER, '..', '..', 'hal'))
        import pins
        with open(os.path.join(HIER, '..', '..', 'hal', 'hal_konst.h'), encoding='utf-8') as d:
            _werte = {n: int(w, 0) for n, w in re.findall(r'^#define (\w+) (0x[0-9A-Fa-f]+|\d+)\b', d.read(), re.M)}
        for p in pins.Liste().pins:
            if p.benutzt and p.richtung == 'AUS':
                for name, w in (('AUS', p.maske), ('SICHER', p.maske if p.sicher == '1' else 0)):
                    n = 'HAL_PT%s_%s' % (p.p, name)
                    _werte[n] = _werte.get(n, 0) | w
        for p in 'ABCDEFGH':
            _werte.setdefault('HAL_PT%s_AUS' % p, 0)
            _werte.setdefault('HAL_PT%s_SICHER' % p, 0)
    return _werte


_werte = None
_CRC, _CRC32, _HAND = _crc_tabelle(), _crc32_tabelle(), _hand_tabelle()
_SPIEGEL = bytes(int('{:08b}'.format(b)[::-1], 2) for b in range(256))
