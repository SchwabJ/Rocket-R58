#!/usr/bin/env python3
"""Verbindet den ESP mit dem MC9S08PA32A der stromlosen Platine und liest, ohne etwas zu ändern: Ist der Chip gesperrt, meldet
das Programm genau das. Ein Chip mit unserer Software ist offen und lässt sich so prüfen.

    ./bdm_lesen.py              Verbinden und lesen (Aufbau „nur Drähte“, LIESMICH.md)
    ./bdm_lesen.py --leitung    Selbsttest des Zero ohne Rocket-Platine
    ./bdm_lesen.py --trocken    ganzer Ablauf gegen den nachgebildeten Chip, ohne Gerät
    ./bdm_lesen.py --ersatzweg  Aufbau mit Bauteilen

Es wird nur gelesen. Ende: 0 gut, 2 gesperrt, 3 unklar, 4 abgebrochen.
"""
import argparse
import binascii
import datetime
import hashlib
import os
import pathlib
import select
import subprocess
import sys
import time

HIER = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HIER))
from boards import board  # noqa: E402

REPO = HIER.parent.parent
ZERO = (board("ZERO", "02:00:00:00:00:53").upper(), board("C3", "02:00:00:00:00:C3").upper())  # ESP32-S3-Zero, ESP32-C3 SuperMini; im Skript heißen beide Zero
IDF_PYTHON = sorted((pathlib.Path.home() / ".espressif/python_env").glob("idf5.*_env/bin/python"))

FLASH, FLASH_LAENGE = 0x8000, 32768
EEPROM, EEPROM_LAENGE = 0x3100, 256
BLOCK = 128
GUT, GESPERRT, UNKLAR, ABGEBROCHEN = 0, 2, 3, 4

# Zum Schluss nie unter Spannung stecken: USB ab macht Zero und Chip gemeinsam stromlos, die Brücke braucht es dafür nicht
NEUER_VERSUCH = "Neuer Versuch: 10 s warten, Kontakte prüfen, Brücke an GP10 stecken, Skript neu starten."
NEUER_VERSUCH_ERSATZWEG = "Neuer Versuch: 10 s warten, Kontakte prüfen, Skript neu starten."
SCHLUSS = "USB abziehen, erst danach etwas umstecken"
SCHLUSS_ERSATZWEG = "3,3 V von CNP 1 abziehen, dann USB abziehen, dann den Rest lösen"

MELDUNG = {
    "LEITUNG_LOW": "BKGD steigt nicht: Brücke steckt noch, oder CNP 1 (3,3 V) bzw. CNP 4 hat keinen Kontakt.",
    "LEITUNG_HIGH": "GP10 hat Verbindung zu 3,3 V. USB sofort abziehen, dann die Drähte prüfen.",
    "UNRUHIG": "BKGD bleibt nicht ruhig high: Wackelkontakt, oder der Chip startet ständig neu.",
    "KEINE_ANTWORT": "Leitung in Ordnung, aber der Chip antwortet nicht auf SYNC: CNP 4 (BKGD) und CNP 3 (GND) prüfen.",
    "SYNC_SCHWANKT": "Der Takt des Chips schwankt um mehr als erlaubt: Kontakt und Versorgung prüfen.",
    "TAKT_BEREICH": "Der Takt des Chips liegt außerhalb von 4 bis 12 MHz.",
    "ZEITFEHLER": "Der Zero kam wiederholt aus dem Takt.",
    "PEGELFEHLER": "BKGD folgt dem Zero nicht: Kontakt prüfen, Drähte kürzer als 15 cm.",
    "STATUSFEHLER": "Der Chip meldet nicht mehr C8.",
    "ZUSTAND": "Der Leser ist nicht mehr am Anfang.",
    "NEUSTART": "Der Zero hat zwischendurch neu gestartet.",
    "VERBOTEN": "Der Leser hat eine Anfrage abgelehnt.",
    "UNBEKANNT": "Leser und Skript passen nicht zusammen: Leser neu aufspielen.",
}


class Abbruch(Exception):
    def __init__(self, text, ende=ABGEBROCHEN):
        super().__init__(text)
        self.ende = ende


class Seriell:
    """USB-Konsole des Zero. Wird genau einmal geöffnet, solange die Brücke noch steckt (ein Neustart schadet da nicht)."""

    def __init__(self, port):
        import serial

        self.s = serial.Serial()
        self.s.port = port
        self.s.baudrate = 115200
        self.s.timeout = 0.05
        # macOS schaltet beim Öffnen beide Leitungen ein. RTS an und DTR aus startet den ESP neu, also zuerst RTS weg.
        self.s.dtr = True
        self.s.rts = False
        self.s.open()
        self.s.dtr = False
        self.rest = b""

    def senden(self, daten):
        self.s.write(daten)

    def zeile(self, bis):
        while b"\n" not in self.rest:
            if time.monotonic() > bis:
                return None
            self.rest += self.s.read(max(1, self.s.in_waiting))
        z, self.rest = self.rest.split(b"\n", 1)
        return z.decode("ascii", "replace").strip()

    def zu(self):
        self.s.close()


class Trocken:
    """Der Leser als Host-Programm mit nachgebildetem Chip (test/leser_host.c)."""

    def __init__(self, szenario):
        subprocess.run(["make", "-s", "-C", str(HIER / "test"), "build/leser_host"], check=True)
        self.p = subprocess.Popen(
            [str(HIER / "test/build/leser_host"), szenario], stdin=subprocess.PIPE, stdout=subprocess.PIPE
        )
        self.rest = b""

    def senden(self, daten):
        self.p.stdin.write(daten)
        self.p.stdin.flush()

    def zeile(self, bis):
        while b"\n" not in self.rest:
            wartet = bis - time.monotonic()
            if wartet <= 0 or not select.select([self.p.stdout], [], [], wartet)[0]:
                return None
            neu = os.read(self.p.stdout.fileno(), 65536)
            if not neu:
                raise Abbruch("Das Host-Programm hat sich beendet.")
            self.rest += neu
        z, self.rest = self.rest.split(b"\n", 1)
        return z.decode("ascii", "replace").strip()

    def zu(self):
        self.p.stdin.close()
        if self.p.wait(10) != 0:
            raise Abbruch("Der nachgebildete Chip hat einen verbotenen Befehl gesehen.")


def crc(text):
    return f"{binascii.crc_hqx(text.encode('ascii'), 0xFFFF):04X}"


class Leser:
    """Anfrage und Antwort mit Nummer, Startkennung, Prüfsumme und Wiederholung."""

    def __init__(self, weg, protokoll, eile=False):
        self.weg, self.protokoll, self.eile = weg, protokoll, eile
        self.nr, self.kennung, self.usb_wiederholt = 0, "00000000", 0

    def frage(self, befehl, frist=0.0, versuche=12):
        self.nr += 1
        text = f":{self.nr} {self.kennung} {befehl}"
        zeile = f"{text}*{crc(text)}"
        for versuch in range(versuche):
            self.usb_wiederholt += versuch > 0
            self.protokoll.append(zeile)
            self.weg.senden(zeile.encode("ascii") + b"\n")
            antwort = self._antwort(time.monotonic() + (0.15 if self.eile else 1.0 + frist))
            if antwort:
                return antwort
        raise Abbruch("Der Zero antwortet nicht mehr: USB-Kabel prüfen.")

    def _antwort(self, bis):
        while (z := self.weg.zeile(bis)) is not None:
            text, stern, summe = z.rpartition("*")
            if not z.startswith("=") or not stern or not text.isascii() or crc(text) != summe:
                if z:
                    self.protokoll.append(f"(verworfen) {z}")
                if z.startswith("="):
                    return None  # gestörte Antwort: sofort noch einmal fragen
                continue
            self.protokoll.append(z)
            teile = text[1:].split(" ")
            if teile[2] == "PRUEFSUMME":
                return None  # Anfrage kam gestört an: noch einmal senden
            if teile[0] != str(self.nr):
                continue
            if teile[2] == "NEUSTART":
                raise Abbruch(MELDUNG["NEUSTART"])
            werte = dict(t.split("=", 1) for t in teile[3:] if "=" in t)
            werte["ergebnis"], werte["kennung"] = teile[2], teile[1]
            return werte
        return None


def paare(hexa):
    return [hexa[i : i + 2] for i in range(0, len(hexa), 2)]


def kurz(hexa):
    """Mehrfach gelesene Werte: einer, wenn alle gleich sind, sonst alle."""
    w = paare(hexa)
    return w[0] if w and len(set(w)) == 1 else " ".join(w) or "–"


def s19(bereiche):
    zeilen = []

    def satz(art, adresse, daten):
        k = bytes([len(daten) + 3]) + adresse.to_bytes(2, "big") + daten
        zeilen.append(f"S{art}{k.hex().upper()}{~sum(k) & 0xFF:02X}")

    satz(0, 0, b"MC9S08PA32A")
    for anfang, daten in bereiche:
        for i in range(0, len(daten), 32):
            satz(1, anfang + i, daten[i : i + 32])
    satz(9, 0, b"")
    return "\n".join(zeilen) + "\n"


def s19_lesen(text):
    speicher = {}
    for z in text.split():
        roh = bytes.fromhex(z[2:])
        if roh[0] != len(roh) - 1 or sum(roh) & 0xFF != 0xFF:
            raise ValueError(f"Prüfsumme in {z}")
        if z[1] == "1":
            a = int.from_bytes(roh[1:3], "big")
            speicher.update({a + i: b for i, b in enumerate(roh[3:-1])})
    return speicher


def pruefen(flash, eeprom, befund, register, ende):
    """Gibt (Fehler, Hinweise, Angaben) zurück. Ein Fehler heißt: Der Abbild gilt nicht."""
    fehler, hinweise = [], []
    reset = int.from_bytes(flash[0x7FFE:], "big")
    leer, null = flash.count(0xFF) / len(flash), flash.count(0) / len(flash)
    if not 0x8000 <= reset < 0xFFB0:
        fehler.append(f"Resetvektor {reset:04X} zeigt nicht in den Flash")
    if leer > 0.99 or null > 0.99:
        fehler.append(f"Flash fast nur {'FF' if leer > 0.5 else '00'}")
    fsec, nv = int(paare(befund["fsec"])[0], 16), flash[0x7F7F]
    if (fsec ^ nv) & 0xC3:
        fehler.append(f"FSEC im Abbild {nv:02X}, im Register {fsec:02X}")
    elif fsec != nv:
        hinweise.append(f"FSEC im Abbild {nv:02X}, im Register {fsec:02X}: nur reservierte Bits, ohne Bedeutung")
    for name, soll in (("fclkdiv", "00"), ("fstat", "80"), ("bdcscr", "C8")):
        if set(paare(ende[name])) != {soll}:
            fehler.append(f"{name.upper()} am Ende {kurz(ende[name])} statt {soll}")
    ferstat = [int(x, 16) for x in paare(ende["ferstat"])]
    if any(x & 0x02 for x in ferstat):
        fehler.append(f"FERSTAT {kurz(ende['ferstat'])}: Lesefehler im Flash, vom Chip nicht korrigierbar")
    elif any(ferstat):
        hinweise.append(f"FERSTAT {kurz(ende['ferstat'])}: Der Chip hat einen Einzelbitfehler selbst korrigiert")
    vektoren = [int.from_bytes(flash[i : i + 2], "big") for i in range(0x7FB0, 0x8000, 2)]
    schlecht = [f"{0xFFB0 + 2 * i:04X}={v:04X}" for i, v in enumerate(vektoren) if v < 0x8000]
    if schlecht:
        hinweise.append("Vektoren außerhalb des Flash: " + " ".join(schlecht))
    for name, adresse, r in (("FPROT", 0x7F7C, "r3028"), ("EEPROT", 0x7F7D, "r3029"), ("FOPT", 0x7F7E, "r302C")):
        if int(paare(register[r])[0], 16) != flash[adresse]:
            hinweise.append(f"{name} im Abbild {flash[adresse]:02X}, im Register {kurz(register[r])}")
    if len(set(eeprom)) == 1:
        hinweise.append(f"EEPROM enthält nur {eeprom[0]:02X}")
    angaben = f"Resetvektor {reset:04X}, FF-Anteil {leer:.0%}, FSEC {nv:02X}"
    return fehler, hinweise, angaben


def zero_port():
    from serial.tools import list_ports

    return next((p.device for p in list_ports.comports() if (p.serial_number or "").upper() in ZERO), None)


class Lauf:
    def __init__(self, a):
        self.a, self.schritt, self.roh, self.kopf = a, 0, [], []
        self.durchgaenge, self.leser = [], None

    # ---------------------------------------------------------- Ausgabe

    def sagen(self, was, text):
        self.schritt += 1
        z = f"{self.schritt:2} {was:<12} {text}"
        print(z, flush=True)
        self.kopf.append(z)

    def dazu(self, text):
        print(f"   {text}", flush=True)
        self.kopf.append(f"   {text}")

    def enter(self, text):
        if self.a.trocken:
            print(f"   → {text} [Trockenlauf: weiter]", flush=True)
            return
        input(f"   → {text} [Enter] ")

    # ---------------------------------------------------------- Verbindung zum Zero

    def zero_oeffnen(self):
        if self.a.trocken:
            return Trocken(self.a.szenario)
        bis = time.monotonic() + self.a.warten
        while time.monotonic() < bis:
            if port := zero_port():
                time.sleep(1.0)
                self.sagen("Zero", f"gefunden an {port}")
                return Seriell(port)
            time.sleep(0.3)
        raise Abbruch(f"Kein Zero mit der Kennung {' oder '.join(ZERO)} am USB gefunden.")

    def hallo(self):
        self.leser = Leser(self.zero_oeffnen(), self.roh, self.a.trocken)
        h = self.leser.frage("HALLO", versuche=15)
        self.leser.kennung = h["kennung"]
        if h.get("version") != "1":
            raise Abbruch(MELDUNG["UNBEKANNT"])
        if h["zustand"] != "HALTEN":
            raise Abbruch(f"Der Leser steht noch auf {h['zustand']} vom letzten Mal.")
        self.sagen("Leser", f"bereit, hält BKGD an GP{h['pin']} auf low (Neustartgrund {h['grund']})")
        return h

    # ---------------------------------------------------------- Selbsttest

    def leitung(self):
        print("Selbsttest des Zero. Kein Draht zur Rocket-Platine!")
        self.enter("Rocket-Platine nicht verbunden, USB eingesteckt?")
        self.hallo()
        gut = True
        for frage, soll, name in (
            ("Brücke an GP10 herausziehen", ("0", "1", "0"), "Pin frei"),
            ("Brücke an GP10 einstecken", ("0", "0", "0"), "Brücke"),
        ):
            self.enter(frage)
            w = self.leser.frage("LEITUNG")
            ist = (w["pulldown"], w["pullup"], w["getrieben"])
            ok = w["ergebnis"] == "OK" and ist == soll
            gut &= ok
            self.sagen(name, "in Ordnung" if ok else f"falsch, gelesen {'/'.join(ist)}, erwartet {'/'.join(soll)}")
        print("Aufbau am Zero in Ordnung." if gut else "Nicht weitermachen: Steckplatz von GP10 und Brücke prüfen.")
        return GUT if gut else UNKLAR

    # ---------------------------------------------------------- Auslesen

    def aufbau(self):
        if self.a.steckt:
            print("Der Zero steckt schon am USB und hält BKGD seit dem Einstecken auf low.")
        elif self.a.ersatzweg:
            print("Aufbau mit Bauteilen. Rocket: Netzstecker gezogen, alle anderen Stecker ab.")
            print("   CNP 1 bleibt noch offen. USB einstecken.")
        else:
            print("Aufbau „nur Drähte“. Rocket: Netzstecker gezogen, alle anderen Stecker ab. USB am Zero abgezogen.")
            if not self.a.trocken and zero_port():
                print("   Der Zero hängt noch am USB. Erst abziehen, sonst wird unter Spannung gesteckt.", flush=True)
                while zero_port():
                    time.sleep(0.3)
            print("   3V3 → CNP 1    GND → CNP 3    GP10 → CNP 4    Brücke GP10 → GND")
            self.enter("Drei Drähte und Brücke gesteckt, beide Piepser stimmen?")
            print("   Jetzt USB einstecken.")

    def verbinden(self):
        h = self.hallo()
        if h["startpegel"] != "0":
            raise Abbruch("BKGD war beim Einschalten nicht low: Die Brücke fehlte oder war zu früh draußen, der Chip ist normal gestartet.")
        if self.a.ersatzweg:
            self.enter("3,3 V an CNP 1 stecken und messen: CNP 1 gegen CNP 3 mindestens 3,0 V?")
        else:
            self.enter("Brücke an GP10 herausziehen, die drei Drähte bleiben stecken")
        while True:
            f = self.leser.frage("VERBINDEN", 4.0)
            if f["ergebnis"] != "LEITUNG_LOW" or f["sync"] or self.a.trocken:
                break
            self.dazu(MELDUNG["LEITUNG_LOW"])
            if self.a.ersatzweg:
                self.enter("Geprüft, noch einmal versuchen? (Abbruch mit Strg+C)")
            else:
                self.enter("Brücke noch drin: herausziehen, dann Enter. Schon draußen: Strg+C, nichts unter Spannung umstecken")
        sync = [int(x) for x in f["sync"].split(",") if x]
        if sync:
            mhz = [128 * int(h.get("takt", 240)) / x for x in sync]
            f["mhz"] = f"{sum(mhz) / len(mhz):.2f}"
            self.sagen("SYNC", f"{len(sync)} Antworten, {f['mhz']} MHz ({min(mhz):.2f}–{max(mhz):.2f})")
        werte = (
            f"BDCSCR {kurz(f['bdcscr'])}, SDID {kurz(f['sdidh'])} {kurz(f['sdidl'])}, SRS {kurz(f['srs'])}, "
            f"FCLKDIV {kurz(f['fclkdiv'])}, FSTAT {kurz(f['fstat'])}, FSEC {kurz(f['fsec'])}, 0xFF7F {kurz(f['nvfsec'])}"
        )
        urteil = f["urteil"]
        if urteil == "LAEUFT":
            self.dazu(werte)
            raise Abbruch("Status 00: Die Originalsoftware läuft, oder der Chip antwortet nicht. Einstieg misslungen.")
        if f["ergebnis"] != "OK":
            self.dazu(werte)
            raise Abbruch(f"{f['ergebnis']}: {MELDUNG.get(f['ergebnis'], '')}")
        if urteil == "KEIN_URTEIL":
            self.dazu(werte)
            raise Abbruch("Die Kennung passt nicht oder wechselt: kein Urteil über die Sperre.", UNKLAR)
        self.sagen("Verbindung", f"bewiesen (BDCSCR C8, SDID 0040, SRS {kurz(f['srs'])}, je 16-mal gleich)")
        if urteil == "GESPERRT":
            self.sagen("Sperre", f"FSEC {kurz(f['fsec'])}: GESPERRT")
            raise Abbruch("Der Chip ist gesperrt. Hier ist Schluss, es wurde nichts verändert.", GESPERRT)
        if urteil != "OFFEN":
            self.dazu(werte)
            grund = "Fehler beim Reset des Chips" if urteil == "RESETFEHLER" else "Zustand passt nicht zusammen"
            raise Abbruch(f"{grund}: kein Abbild.", UNKLAR)
        self.sagen("Sperre", f"FSEC {kurz(f['fsec'])}: offen")
        return f

    def durchgang(self, nr):
        anfang, daten, wiederholt = time.monotonic(), {}, 0
        for bereich, laenge in (("F", FLASH_LAENGE), ("E", EEPROM_LAENGE)):
            puffer = bytearray()
            for versatz in range(0, laenge, BLOCK):
                w = self.leser.frage(f"BLOCK {bereich} {versatz:04X} {BLOCK}", 1.0)
                if w["ergebnis"] != "OK":
                    raise Abbruch(
                        f"Durchgang {nr}, {'Flash' if bereich == 'F' else 'EEPROM'} ab Versatz {versatz:04X}: "
                        f"{MELDUNG.get(w['ergebnis'], w['ergebnis'])} (Status {w.get('status', '–')})",
                        UNKLAR,
                    )
                teil = bytes.fromhex(w["daten"])
                if len(teil) != BLOCK:
                    raise Abbruch("Block mit falscher Länge.", UNKLAR)
                puffer += teil
                wiederholt = int(w["wiederholt"])
                if sys.stdout.isatty():
                    print(f"\r   Durchgang {nr}: {len(puffer) * 100 // laenge:3} % ", end="", flush=True)
            daten[bereich] = bytes(puffer)
        if sys.stdout.isatty():
            print("\r" + " " * 40 + "\r", end="")
        self.durchgaenge.append((daten["F"], daten["E"]))
        self.sagen(
            f"Durchgang {nr}",
            f"Flash {FLASH_LAENGE} Byte, EEPROM {EEPROM_LAENGE} Byte ({time.monotonic() - anfang:.0f} s, "
            f"{wiederholt} Befehle wiederholt)",
        )

    def auslesen(self):
        self.aufbau()
        befund = self.verbinden()
        self.durchgang(1)
        self.durchgang(2)
        register = self.leser.frage("REGISTER", 1.0)
        ende = self.leser.frage("ABSCHLUSS", 1.0)
        for name, w in (("Register", register), ("Abschluss", ende)):
            if w["ergebnis"] != "OK":
                raise Abbruch(f"{name}: {MELDUNG.get(w['ergebnis'], w['ergebnis'])} (Status {w['status']})", UNKLAR)
        uuid = "".join(paare(register[f"r30{x:02X}"])[0] for x in range(0xF8, 0x100))
        self.sagen("Register", f"gelesen, Chipnummer {uuid}")
        self.kopf += [f"   {k[1:]} {kurz(v)}" for k, v in register.items() if k.startswith("r3")]

        (flash, eeprom), (flash2, eeprom2) = self.durchgaenge
        anders = [
            f"{anfang + i:04X}: {x:02X}/{y:02X}"
            for anfang, a, b in ((FLASH, flash, flash2), (EEPROM, eeprom, eeprom2))
            for i, (x, y) in enumerate(zip(a, b))
            if x != y
        ]
        if anders:
            self.sagen("Vergleich", f"{len(anders)} Byte verschieden: {', '.join(anders[:6])}")
            self.kopf += [f"   {x}" for x in anders]
            raise Abbruch("Die zwei Durchgänge sind verschieden: kein gültiger Abbild.", UNKLAR)
        self.sagen("Vergleich", "beide Durchgänge gleich")
        fehler, hinweise, angaben = pruefen(flash, eeprom, befund, register, ende)
        self.sagen("Prüfung", angaben)
        for x in fehler:
            self.dazu(f"FEHLER {x}")
        for x in hinweise:
            self.dazu(f"Hinweis: {x}")
        if fehler:
            raise Abbruch("Der Abbild ist nicht plausibel.", UNKLAR)
        return flash, eeprom

    # ---------------------------------------------------------- Speichern

    def speichern(self, dateien, zusatz, schluss):
        basis = self.a.ziel or (HIER / "test/build/trocken" if self.a.trocken else REPO / "chip_protokolle")
        name = ("TROCKEN_" if self.a.trocken else "") + datetime.datetime.now().strftime("%Y-%m-%d_%H%M%S") + zusatz
        ordner, n = pathlib.Path(basis) / name, 1
        while ordner.exists():
            n += 1
            ordner = pathlib.Path(basis) / f"{name}_{n}"
        ordner.mkdir(parents=True)
        kopf = ["BDM-Abbild MC9S08PA32A" + (" – TROCKENLAUF, nachgebildeter Chip" if self.a.trocken else "")]
        kopf += [f"Zeit {datetime.datetime.now().isoformat(timespec='seconds')}", f"Ergebnis: {schluss}", ""]
        usb = self.leser.usb_wiederholt if self.leser else 0
        rest = ["", f"USB-Wiederholungen: {usb}", "", "Rohdaten (: Anfrage, = Antwort)"]
        dateien = dict(dateien)
        dateien["protokoll.txt"] = ("\n".join(kopf + self.kopf + rest + self.roh) + "\n").encode()
        for n, inhalt in dateien.items():
            (ordner / n).write_bytes(inhalt)
            if (ordner / n).read_bytes() != inhalt:
                raise Abbruch(f"{n} ließ sich nicht richtig speichern.")
        summen = "".join(f"{hashlib.sha256(i).hexdigest()}  {n}\n" for n, i in sorted(dateien.items()))
        (ordner / "SHA256SUMS").write_text(summen)
        return ordner

    def abbruch_speichern(self, text, ende):
        dateien = {}
        if ende != GESPERRT:
            for i, (f, e) in enumerate(self.durchgaenge, 1):
                dateien[f"durchgang{i}_flash.bin"], dateien[f"durchgang{i}_eeprom.bin"] = f, e
        return self.speichern(dateien, "_GESPERRT" if ende == GESPERRT else "_UNKLAR", text)

    def los(self):
        try:
            if self.a.leitung:
                return self.leitung()
            flash, eeprom = self.auslesen()
            text = s19([(EEPROM, eeprom), (FLASH, flash)])
            speicher = s19_lesen(text)
            if bytes(speicher[a] for a in range(FLASH, 0x10000)) != flash or len(speicher) != 32768 + 256:
                raise Abbruch("Die S19-Datei stimmt nicht mit dem Abbild überein.")
            dateien = {"flash.bin": flash, "eeprom.bin": eeprom, "original.s19": text.encode()}
            self.sagen("Gespeichert", str(self.speichern(dateien, "", "gut")))
            ende = GUT
        except (Abbruch, OSError) as f:
            ende = f.ende if isinstance(f, Abbruch) else ABGEBROCHEN
            text = str(f) if isinstance(f, Abbruch) else f"USB oder Datei: {f}"
            print(f"\nABBRUCH: {text}", flush=True)
            if self.roh and not self.a.leitung:
                try:
                    print(f"Protokoll: {self.abbruch_speichern(text, ende)}")
                except (Abbruch, OSError) as g:
                    print(f"Protokoll nicht gespeichert: {g}")
        except (KeyboardInterrupt, EOFError):
            print("\nAbgebrochen.", flush=True)
            ende = ABGEBROCHEN
        if self.a.leitung:
            return ende
        # Port erst schließen, wenn BKGD gehalten oder der Chip stromlos ist: Beim Schließen kann der Zero neu starten
        try:
            self.enter(SCHLUSS_ERSATZWEG if self.a.ersatzweg else SCHLUSS)
        except (KeyboardInterrupt, EOFError):
            print()
        if ende in (UNKLAR, ABGEBROCHEN):
            print(NEUER_VERSUCH_ERSATZWEG if self.a.ersatzweg else NEUER_VERSUCH)
        return ende


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    art = p.add_mutually_exclusive_group()
    art.add_argument("--trocken", action="store_true", help="ohne Gerät gegen den nachgebildeten Chip")
    art.add_argument("--ersatzweg", action="store_true", help="Aufbau mit Bauteilen statt nur Drähten")
    p.add_argument("--leitung", action="store_true", help="Selbsttest des Zero ohne Rocket-Platine")
    p.add_argument("--szenario", default="offen", help="nur mit --trocken, Liste in test/leser_host.c")
    p.add_argument("--steckt", action="store_true", help="Zero wurde schon mit Brücke eingesteckt, gleich verbinden")
    p.add_argument("--warten", type=int, default=60, help="so viele Sekunden auf den Zero am USB warten")
    p.add_argument("--ziel", type=pathlib.Path, help="anderer Ablageordner")
    a = p.parse_args()
    if not a.trocken:
        try:
            import serial  # noqa: F401
        except ImportError:
            if IDF_PYTHON and "/.espressif/" not in sys.executable:
                os.execv(IDF_PYTHON[-1], [str(IDF_PYTHON[-1]), str(HIER / "bdm_lesen.py"), *sys.argv[1:]])
            sys.exit("pyserial fehlt. Mit dem Python der ESP-IDF starten: ~/.espressif/python_env/…/bin/python")
    lauf = Lauf(a)
    ende = lauf.los()
    if lauf.leser:
        try:
            lauf.leser.weg.zu()
        except Abbruch as f:
            print(f"ABBRUCH: {f}")
            ende = ABGEBROCHEN
        except OSError:
            pass  # USB ist schon ab
    return ende


if __name__ == "__main__":
    sys.exit(main())
