#!/usr/bin/env python3
"""Löscht den gesperrten MC9S08PA32A der stromlosen Rocket-Platine und schreibt in derselben Sitzung die eigene Software,
über den Löscher auf dem ESP32-C3 SuperMini. ROCKETS SOFTWARE IST DANACH ENDGÜLTIG WEG, eine Sicherung gibt es nicht.

    ./bdm_loeschen.py ansehen              nur lesen: Sperre, Chipnummer, Schutz. Verändert nichts
    ./bdm_loeschen.py pruefen [ABBILD]     nur das Abbild prüfen, ohne Gerät. Ohne ABBILD: der Freigabe-Bau
    ./bdm_loeschen.py aufspielen CHIPNUMMER    löschen und schreiben, Chipnummer aus „ansehen“
    ./bdm_loeschen.py kontrolle CHIPNUMMER     nach dem Neueinschalten: offen und Inhalt richtig? Nur lesen

Auf den echten Chip kommt nur der Freigabe-Bau aus firmware/original, und den gibt es erst, wenn dort keine Messung mehr
fehlt. --trocken CHIPDATEI spielt alles am nachgebildeten Chip durch, nur dort ist ein anderes ABBILD möglich.
Ende: 0 gut, 3 unklar, 4 abgebrochen. Am echten Chip nur bewusst einsetzen.
"""
import argparse
import datetime
import fcntl
import hashlib
import os
import pathlib
import re
import signal
import subprocess
import sys
import time
import unicodedata

HIER = pathlib.Path(__file__).resolve().parent
REPO = HIER.parent.parent
for p in (HIER.parent / "bdm_leser", HIER.parent / "bdm_schreiber", HIER):
    sys.path.insert(0, str(p))
import abbild  # noqa: E402
import geraet  # noqa: E402
from bdm_lesen import ABGEBROCHEN, GUT, UNKLAR  # noqa: E402
from geraet import Abbruch, StromWeg, leser  # noqa: E402
from boards import board  # noqa: E402

C3 = board("C3", "02:00:00:00:00:C3").upper()  # der einzige ESP für dieses Werkzeug, eigenes Board: werkzeuge/boards.eigen
FLASH, FLASH_LAENGE, EEPROM_LAENGE, SEKTOR, BLOCK, TEILE = 0x8000, 32768, 256, 512, 128, 65
DURCHGAENGE = 5

MELDUNG = {
    **geraet.MELDUNG,
    "KENNUNG": "Die Chipnummer passt nicht.",
    "VERBOTEN": "Der Löscher hat eine Anfrage abgelehnt.",
    "SCHUTZ": "Flash oder EEPROM sind gegen Löschen geschützt, und der Schutz lässt sich nicht aufheben.",
    "ZUSTAND": "Der Löscher oder der Chip ist dafür gerade nicht bereit.",
}
VORPROBE = {
    "REGISTER": "Der Chip nimmt die Einstellungen für Spannungswarnung oder RESET-Pin nicht an.",
    "SPANNUNG": "Der Chip meldet zu wenig Spannung (nötig sind 2,7 V, verlangt über 2,72–2,88 V). Drähte und USB-Anschluss prüfen.",
}
RESET = ("Der Chip steht nicht mehr im Hintergrundmodus. USB abziehen, 10 s warten, Brücke stecken, neu einsteigen. "
         "Stecken lassen hilft hier nicht.")
RESETFEHLER = ("Der Chip kam ganz geschützt hoch und ließ den Schutz nicht aufheben. Nicht aufgeben: Halb gelöschte Zellen lesen sich bei jedem "
               "Einschalten anders. USB ab, 10 s warten, mit Brücke neu einsteigen, mindestens zehnmal.")
LAGE = {
    "GESPERRT": "gesperrt",
    "RESETFEHLER": "gesperrt und ganz geschützt, der Chip meldet einen Fehler beim Einschalten",
    "OFFEN": "offen",
    "OFFEN_BIS_AUS": "offen, aber nur bis zum nächsten Ausschalten",
}


# ------------------------------------------------------------------ Verbindung


class Trocken(geraet.Trocken):
    """Der Löscher als Host-Programm mit nachgebildetem Chip (test/loescher_host.c)."""

    def __init__(self, chip, stoerung):
        subprocess.run(["make", "-s", "-C", str(HIER / "test"), "build/loescher_host"], check=True, stderr=subprocess.DEVNULL)
        self.p = subprocess.Popen(
            [str(HIER / "test/build/loescher_host"), str(chip), *stoerung], stdin=subprocess.PIPE, stdout=subprocess.PIPE
        )
        self.rest = b""


def port():
    from serial.tools import list_ports

    return next((p.device for p in list_ports.comports() if (p.serial_number or "").upper() == C3), None)


def satz(uuid):
    return f"Ich lösche Rockets Software auf dem Chip {uuid[-4:]} endgültig."


class Unveraendert(Abbruch):
    """Der Chip hat den ersten Löschbefehl nicht ausgeführt, er trägt noch alles wie vorher."""


class Fehlschlag(Exception):
    """Ein Schritt nach Löschbeginn ist gescheitert, der Chip hat noch Strom: alles noch einmal von vorn."""


class Lauf:
    def __init__(self, a, eingabe=input, weg=None):
        self.a, self.eingabe, self.weg = a, eingabe, weg
        self.trocken = a.trocken is not None
        self.uuid = (a.chip or "").upper()
        self.roh, self.kopf, self.nr = [], [], 0
        self.s = self.ordner = self.stand = None
        self.lage = None
        self.unfertig = self.neu_einsteigen = False
        self.begonnen = False  # ab hier trägt der Chip nichts Vollständiges mehr

    # ---------------------------------------------------------- Ausgabe

    def sagen(self, was, text):
        self.nr += 1
        z = f"{self.nr:2} {was:<12} {text}"
        print(z, flush=True)
        self.kopf.append(z)

    def dazu(self, text):
        print(f"   {text}", flush=True)
        self.kopf.append(f"   {text}")

    def enter(self, text):
        if self.trocken:
            print(f"   → {text} [Trockenlauf: weiter]", flush=True)
        else:
            self.eingabe(f"   → {text} [Enter] ")

    def fortschritt(self, was, n, von):
        if sys.stdout.isatty():
            print("\r" + " " * 50 + "\r" if was is None else f"\r   {was}: {n * 100 // von:3} % ", end="", flush=True)

    # ---------------------------------------------------------- Ablage

    def ablage(self, uuid):
        basis = pathlib.Path(f"{self.a.trocken}.loeschen") if self.trocken else REPO / "chip_protokolle/loeschen"
        self.ordner = basis / uuid
        self.ordner.mkdir(parents=True, exist_ok=True)
        self.riegel = open(self.ordner / "sperre", "w")
        try:
            fcntl.flock(self.riegel, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            self.ordner = None
            raise Abbruch("Das Skript läuft schon in einem anderen Fenster.") from None
        self.stand = geraet.Stand(self.ordner, self.trocken)

    def ablegen(self, name, inhalt):
        (self.ordner / name).write_bytes(inhalt)
        if (self.ordner / name).read_bytes() != inhalt:
            raise Abbruch(f"{name} ließ sich nicht richtig speichern.")

    # ---------------------------------------------------------- Verbindung

    def oeffnen(self):
        if self.weg:
            return self.weg
        if self.trocken:
            return Trocken(self.a.trocken, self.a.stoerung)
        bis = time.monotonic() + 60
        while time.monotonic() < bis:
            if p := port():
                time.sleep(1.0)
                return leser.Seriell(p)
            time.sleep(0.3)
        raise StromWeg(f"Kein ESP32-C3 mit der Kennung {C3} am USB gefunden.")

    def hallo(self):
        h = self.s.frage("HALLO", versuche=15)
        self.s.kennung = h["kennung"]
        if h.get("version") != "L2":
            raise Abbruch("Auf dem ESP32-C3 läuft nicht der Löscher. Aufspielen: ./aufspielen.sh loescher")
        return h

    def aufbau(self):
        steckt = not self.trocken and port() is not None
        if steckt and self.stand and self.stand.unfertig:
            self.dazu("Das letzte Schreiben blieb unfertig und der ESP32-C3 hängt noch am USB: Es geht ohne Umstecken weiter.")
            return False
        print("Rocket: Netzstecker gezogen, alle anderen Stecker ab. USB am ESP32-C3 abgezogen.")
        if steckt:
            print("   Der ESP32-C3 hängt noch am USB. Erst abziehen.", flush=True)
            while port() is not None:
                time.sleep(0.3)
        print("   3V3 → CNP 1    GND → CNP 3    GPIO10 → CNP 4    Brücke GPIO10 → GND")
        self.enter("CNP 2 abgedeckt, drei Drähte gesteckt, Kontrollen aus Anleitung gemacht, Brücke gesteckt?")
        print("   Jetzt USB direkt am Mac einstecken, ohne Hub. Ab hier nicht mehr anfassen, Deckel des Mac offen lassen.")
        return True

    def anschliessen(self):
        bruecke = self.aufbau()
        self.s = leser.Leser(self.oeffnen(), self.roh, self.trocken)
        self.hallo()
        if bruecke:
            self.enter("Brücke an GPIO10 herausziehen, die drei Drähte bleiben stecken")
        while True:
            f = self.s.frage("VERBINDEN", 5.0)
            if f["ergebnis"] != "LEITUNG_LOW" or self.trocken:
                break
            self.dazu(MELDUNG["LEITUNG_LOW"])
            self.enter("Brücke noch drin: herausziehen, dann Enter. Schon draußen: Strg+C, nichts unter Spannung umstecken")
        if f["ergebnis"] != "OK" or f["lage"] not in LAGE:
            text = MELDUNG.get(f["ergebnis"], f["ergebnis"]) if f["ergebnis"] != "OK" else "Der Chip läuft oder ist nicht der erwartete."
            if self.stand and self.stand.unfertig:
                self.dazu(RESET)
            raise Abbruch(f"Keine sichere Verbindung: {text} USB abziehen, 10 s warten, mit Brücke neu einsteigen.", UNKLAR)
        self.sagen("Verbindung", f"bewiesen, Chip {f['uuid']}: {LAGE[f['lage']]}")
        return f

    @staticmethod
    def grund(w):
        text = MELDUNG.get(w["ergebnis"], w["ergebnis"])
        text = VORPROBE.get(w.get("vorprobe", ""), text)
        if w["ergebnis"] == "LEITUNG":
            text += " " + MELDUNG.get(w.get("bdm", ""), "")
        return f"{text} (bei {w.get('bei', '–')}, FSTAT {w.get('fstat', '–')})"

    # ---------------------------------------------------------- Ansehen

    def ansehen(self):
        f = self.anschliessen()
        self.uuid = f["uuid"]
        self.ablage(self.uuid)
        self.sagen("Register", f"FSEC {f['fsec'][:2]}  FPROT {f['fprot']}  EEPROT {f['eeprot']}  FSTAT {f['fstat'][:2]}  SRS {f['srs'][:2]}")
        frei = int(f["fprot"], 16) & 0xA4 == 0xA4 and int(f["eeprot"], 16) & 0x80
        self.dazu("Nichts ist geschützt, Löschen wäre möglich." if frei else
                  "Flash oder EEPROM sind geschützt. Löschen geht nur, wenn sich der Schutz aufheben lässt, sonst lehnt der Chip es ab.")
        self.dazu(f"Am Chip wurde nichts verändert. Chipnummer für „aufspielen“: {self.uuid}")

    # ---------------------------------------------------------- Löschen und Schreiben

    def frage(self, befehl, frist=1.0):
        w = self.s.frage(befehl, frist)
        if w["ergebnis"] != "OK":
            raise Fehlschlag(f"{befehl.split()[0]}: {w.get('grund', '-')} {self.grund(w)}")
        return w

    def abbild_senden(self):
        for v in range(0, len(self.alles), BLOCK):
            self.frage(f"DATEN {v:04X} {self.alles[v : v + BLOCK].hex().upper()}")
        self.frage(f"ABBILD {self.summe:04X}")

    def bestaetigen(self):
        soll = satz(self.uuid)
        print("Rockets Software lässt sich danach nicht wiederherstellen, es gibt keine Sicherung.")
        print("Zum Löschen diesen Satz genau so eintippen, alles andere bricht ab:")
        print(f"   {soll}")
        if unicodedata.normalize("NFC", self.eingabe("   > ")).strip() != soll:
            raise Abbruch("Nicht bestätigt, es wurde nichts verändert.")

    def durchgang(self, erster):
        """Löschen bis Resetvektor. Jeder Fehler wirft Fehlschlag, dann beginnt alles wieder beim Löschen."""
        anfang = time.monotonic()
        w = self.s.frage(f"LOESCHEN {self.uuid} {self.summe:04X}", 15.0)
        if w["ergebnis"] != "OK":
            # Nach einem abgebrochenen Löschen hilft nur Aus- und Einschalten. Ist der Chip noch warm, meldet er nur „gesperrt“
            if w["ergebnis"] == "SCHUTZ" and (self.lage == "RESETFEHLER" or not erster or self.unfertig) and not self.neu_einsteigen:
                self.neu_einsteigen = True
                self.dazu(RESETFEHLER)
            elif w.get("vorprobe") in VORPROBE and self.unfertig and not self.neu_einsteigen:
                self.neu_einsteigen = True
                self.dazu("USB ab, Drähte und Anschluss prüfen, 10 s warten, Piepser wiederholen, mit Brücke neu einsteigen.")
            if erster and w.get("loeschungen") == "0":  # nur beim ersten Mal sicher: Der ESP zählt nach einem Neustart neu
                raise Unveraendert(f"Nicht gelöscht, der Chip ist unverändert: {self.grund(w)}", UNKLAR)
            raise Fehlschlag(f"LOESCHEN: {self.grund(w)}")
        self.sagen("Gelöscht", f"und entsperrt, auch nach dem Ausschalten ({w['loeschungen']}-mal gelöscht)")
        self.dazu(f"Spannung am Chip: vorher über Warnstufe {w['stufe']} von 4, beim Löschen " + ("EINGEBROCHEN" if w["einbruch"] == "1" else "stabil"))
        schritte = [f"FLASH {a:04X}" for a in range(FLASH, 0x10000, SEKTOR)] + ["EEPROM"] + [f"VERGLEICH {i}" for i in range(TEILE)] + ["EINSTIEG"]
        for i, b in enumerate(schritte):
            self.frage(b, 8.0)
            self.fortschritt("Schreiben" if i <= 64 else "Vergleich", i + 1, len(schritte))
        self.fortschritt(None, 0, 1)
        self.sagen("Geschrieben", f"Flash, EEPROM, zuletzt der Resetvektor ({time.monotonic() - anfang:.0f} s)")
        flash, eeprom = self.lesen()
        if flash != self.soll or eeprom != self.ee:
            raise Fehlschlag("Zurückgelesen steht etwas anderes im Chip.")
        self.abschluss()

    def lesen(self):
        aus = []
        for bereich, laenge in (("F", FLASH_LAENGE), ("E", EEPROM_LAENGE)):
            puffer = b""
            for v in range(0, laenge, BLOCK):
                puffer += bytes.fromhex(self.frage(f"BLOCK {bereich} {v:04X} {BLOCK}")["daten"])
                self.fortschritt("Zurücklesen", v, laenge)
            aus.append(puffer)
        self.fortschritt(None, 0, 1)
        return aus

    def abschluss(self):
        w = self.frage("ABSCHLUSS")
        if int(w["ferstat"], 16) & 2 or w["fstat"] != "80" or w["bdcscr"] != "C8" or w["nvfsec"] != "FE":
            raise Fehlschlag(f"Abschluss unklar: FSTAT {w['fstat']}, FERSTAT {w['ferstat']}, FF7F {w['nvfsec']}")
        if int(w["ferstat"], 16) & 1:
            self.dazu("Hinweis: Der Chip hat beim Zurücklesen ein einzelnes Bit korrigiert. Der Inhalt stimmt, die Zelle hat aber keine Reserve mehr. Noch einmal aufspielen.")

    def neu_verbinden(self):
        """Der Chip hat noch Strom. Auch der ESP kann inzwischen neu gestartet haben, deshalb alles noch einmal hinüber."""
        self.hallo()
        f = self.s.frage("VERBINDEN", 5.0)
        if f["ergebnis"] == "STATUSFEHLER":
            raise Abbruch(RESET, UNKLAR)
        if f["ergebnis"] != "OK" or f["lage"] not in LAGE:
            raise Fehlschlag(f"VERBINDEN: {MELDUNG.get(f['ergebnis'], f['ergebnis'])}")
        if f["uuid"] != self.uuid:
            raise Fehlschlag("Die Chipnummer liest sich anders.")
        self.lage = f["lage"]
        self.abbild_senden()

    def abgelegtes(self):
        """Blieb das letzte Schreiben unfertig, geht es mit genau demselben Abbild weiter: Ein neuer Bau dauert Minuten, und
        scheiterte er, bliebe der Chip halb beschrieben. Die Dateien zählen nur, wenn sie zur Summe in stand.json passen."""
        if not self.stand.unfertig or "beschreibung" not in self.stand.d:
            return None
        try:
            soll, ee = ((self.ordner / n).read_bytes() for n in ("soll_flash.bin", "soll_eeprom.bin"))
        except OSError:
            return None
        if len(soll) != FLASH_LAENGE or hashlib.sha256(soll + ee).hexdigest() != self.stand.d["abbild"]:
            return None
        return soll, ee, self.stand.d["beschreibung"]

    def traegt_unseres(self):
        """Offener Chip ohne Eintrag hier (etwa vom ESP32-S3 beschrieben): Er trägt unseren Kopf, oder der Resetvektor fehlt, den
        alle Werkzeuge zuletzt schreiben. Beides heißt: Fremde Software geht hier nicht verloren."""
        try:
            kopf, schluss = (bytes.fromhex(self.frage(f"BLOCK F {v:04X} {BLOCK}")["daten"]) for v in (0, FLASH_LAENGE - BLOCK))
        except Fehlschlag as g:
            raise Abbruch(f"Der offene Chip ließ sich nicht lesen: {g} Es wurde nichts verändert.", UNKLAR) from None
        return kopf[:4] == b"R58H" or schluss[-2:] == b"\xff\xff"

    def aufspielen(self):
        abbild.schutzprobe_verlangen(self.uuid, *([f"{self.a.trocken}.schutzprobe"] if self.trocken else []))
        self.ablage(self.uuid)
        if ablage := self.abgelegtes():
            self.soll, self.ee, beschreibung = ablage
            self.dazu("Das letzte Schreiben blieb unfertig: Es geht mit demselben Abbild weiter.")
        else:
            if not self.trocken:
                self.dazu("Das Abbild wird frisch gebaut und geprüft. Das dauert einige Minuten, noch nichts anstecken.")
            self.soll, beschreibung = abbild.abbild_laden(self.a.abbild) if self.trocken else abbild.freigabe()
            self.ee = abbild.eeprom_abbild()
        abbild.chip_passt(beschreibung, self.uuid)
        self.alles = self.soll + self.ee
        self.summe = leser.binascii.crc_hqx(self.alles, 0xFFFF)
        self.sagen("Abbild", f"Version {beschreibung['version']}, Prüfsumme {beschreibung['crc']}, vollständig, Füllmarke „voll“")
        self.kopf.append(f"   Start {self.soll[0x7FFE:].hex().upper()}, Summe der Übertragung {self.summe:04X}")
        f = self.anschliessen()
        if f["uuid"] != self.uuid:
            raise Abbruch(f"Falscher Chip: angeschlossen ist {f['uuid']}. Es wurde nichts verändert.")
        self.lage = f["lage"]
        if f["lage"].startswith("OFFEN") and not self.stand.d and not self.traegt_unseres():
            raise Abbruch("Der Chip ist offen, und nicht durch dieses Werkzeug. Dann lässt er sich erst auslesen und sichern "
                          "(werkzeuge/bdm_leser), hier wird er nicht gelöscht.")
        try:
            self.abbild_senden()
        except Fehlschlag as g:
            raise Abbruch(f"{g} Es wurde nichts verändert.", UNKLAR) from None
        self.sagen("Übertragen", "das ganze Abbild liegt geprüft im ESP32-C3")
        self.bestaetigen()
        self.unfertig, dateien = self.stand.unfertig, {n: (self.ordner / n).read_bytes() for n in ("soll_flash.bin", "soll_eeprom.bin") if (self.ordner / n).exists()}
        if not self.trocken:  # der Mac darf jetzt nicht einschlafen, er versorgt den Chip
            subprocess.Popen(["/usr/bin/caffeinate", "-dims", "-w", str(os.getpid())])

        def weiter(nr, _):
            if nr == signal.SIGHUP:  # das Fenster ging zu: ohne Ausgabe zu Ende schreiben, sonst bräche der nächste print ab
                sys.stdout = open(os.devnull, "w")
            print("\n   Läuft zu Ende, USB stecken lassen …", flush=True)

        vorher = {n: signal.signal(n, weiter) for n in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)}
        try:
            alt = self.stand.d
            self.stand.speichern(uuid=self.uuid, zeit=datetime.datetime.now().isoformat(timespec="seconds"),
                                 abbild=hashlib.sha256(self.alles).hexdigest(), fertig=False,  # zuerst auf die Platte
                                 beschreibung={k: beschreibung[k] for k in ("version", "crc", "trimm_chip")})
            self.begonnen = True
            for n in range(1, DURCHGAENGE + 1):
                try:
                    if n > 1:
                        self.neu_verbinden()
                    else:  # erst nach stand.json: Bricht es dazwischen ab, gilt das Schreiben als unfertig
                        try:
                            self.ablegen("soll_flash.bin", self.soll)
                            self.ablegen("soll_eeprom.bin", self.ee)
                        except (OSError, Abbruch) as g:
                            raise Unveraendert(f"Der Mac speichert nicht ({g}). Nichts gelöscht, der Chip ist unverändert.") from None
                    self.durchgang(n == 1)
                    break
                except Unveraendert:
                    self.stand.d, self.begonnen = alt, bool(alt) and not alt["fertig"]
                    if alt:  # zuerst der Stand, er sagt später, was der Chip trägt
                        self.stand.speichern()
                    else:
                        self.stand.datei.unlink()
                    for name, inhalt in dateien.items():
                        try:
                            self.ablegen(name, inhalt)
                        except (OSError, Abbruch) as g:
                            self.dazu(f"{name} ließ sich nicht zurücklegen ({g}). Vor einer Kontrolle neu aufspielen.")
                    raise
                except StromWeg:
                    raise
                except OSError as g:
                    raise StromWeg(f"USB weg: {g}") from None
                except (Fehlschlag, Abbruch) as g:
                    self.fortschritt(None, 0, 1)
                    if str(g) == RESET:
                        raise
                    self.dazu(f"Durchgang {n}: {g}")
            else:
                raise Abbruch(f"In {DURCHGAENGE} Durchgängen nicht gelungen.", UNKLAR)
            self.stand.speichern(fertig=True)
            self.begonnen = False
            self.sagen("Vergleich", "Flash und EEPROM stimmen Byte für Byte, der Chip ist offen")
        finally:
            for n, f in vorher.items():
                signal.signal(n, f)

    def kontrolle(self):
        self.ablage(self.uuid)
        if not self.stand.d:
            raise Abbruch("Dieser Chip wurde hier nie beschrieben.")
        if self.stand.unfertig:
            raise Abbruch("Das letzte Schreiben ist unfertig. Noch einmal „aufspielen“.", UNKLAR)
        f = self.anschliessen()
        if f["uuid"] != self.uuid:
            raise Abbruch(f"Falscher Chip: angeschlossen ist {f['uuid']}.")
        if f["warm"] != "0":
            raise Abbruch("Der Chip war seit dem Schreiben nicht stromlos. USB abziehen, 10 s warten, noch einmal.")
        if f["lage"] != "OFFEN":
            raise Abbruch(f"Der Chip ist nach dem Einschalten {LAGE[f['lage']]}.", UNKLAR)
        try:
            flash, eeprom = self.lesen()
            self.abschluss()
        except Fehlschlag as g:
            raise Abbruch(str(g), UNKLAR) from None
        if flash != (self.ordner / "soll_flash.bin").read_bytes():
            raise Abbruch("Der Flash weicht ab.", UNKLAR)
        if eeprom != (self.ordner / "soll_eeprom.bin").read_bytes():
            self.dazu("Hinweis: Das EEPROM ist anders als geschrieben. Richtig, wenn die eigene Software inzwischen lief.")
        self.sagen("Kontrolle", "Chip ist nach dem Einschalten offen und trägt das geschriebene Programm")

    # ---------------------------------------------------------- Ende

    def protokoll(self, schluss):
        if not self.ordner:
            return
        name = datetime.datetime.now().strftime(f"%Y-%m-%d_%H%M%S_%f_{self.a.art}.txt")
        text = ["BDM-Löscher MC9S08PA32A" + (" – TROCKENLAUF" if self.trocken else ""), f"Ergebnis: {schluss}", ""]
        self.ablegen(name, ("\n".join(text + self.kopf + ["", "Rohdaten"] + self.roh) + "\n").encode())
        print(f"Protokoll: {self.ordner / name}", flush=True)

    def nach_abbruch(self, grund=""):
        if not self.begonnen:
            return
        self.dazu("DER CHIP TRÄGT KEIN VOLLSTÄNDIGES PROGRAMM. Die Maschine so nie ans Netz.")
        self.dazu("Danach denselben Aufruf wiederholen." if grund == RESET or self.neu_einsteigen else
                  "Alles stecken lassen und denselben Aufruf wiederholen. War der Strom schon weg: mit Brücke neu einsteigen.")

    def los(self):
        try:
            if self.a.art == "pruefen":
                flash, j = abbild.abbild_laden(self.a.abbild) if self.a.abbild else abbild.freigabe()
                self.sagen("Abbild", f"in Ordnung, Version {j['version']}, Prüfsumme {j['crc']}, Start {flash[0x7FFE:].hex().upper()}")
                return GUT
            {"ansehen": self.ansehen, "aufspielen": self.aufspielen, "kontrolle": self.kontrolle}[self.a.art]()
            ende, text = GUT, "gut"
        except (Abbruch, OSError) as f:
            ende, text = (f.ende if isinstance(f, Abbruch) else ABGEBROCHEN), str(f)
            print(f"\nABBRUCH: {text}", flush=True)
            self.kopf.append(f"ABBRUCH: {text}")
            self.nach_abbruch(text)
        except (KeyboardInterrupt, EOFError):
            print("\nAbgebrochen.", flush=True)
            ende, text = ABGEBROCHEN, "abgebrochen"
            self.nach_abbruch()
        try:
            self.protokoll(text)
        except (Abbruch, OSError) as f:
            print(f"Protokoll nicht gespeichert: {f}")
        if self.s and not self.begonnen:
            try:
                self.enter("USB abziehen, erst danach etwas umstecken")
            except (KeyboardInterrupt, EOFError):
                print()
        if ende == GUT and self.a.art == "aufspielen":
            print("Danach 10 s warten und mit „kontrolle“ prüfen, ob der Chip nach dem Einschalten offen ist.")
        return ende


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter, allow_abbrev=False)
    p.add_argument("art", choices=("ansehen", "pruefen", "aufspielen", "kontrolle"))
    p.add_argument("rest", nargs="*", metavar="CHIPNUMMER | ABBILD")
    p.add_argument("--trocken", type=pathlib.Path, metavar="CHIPDATEI", help="nachgebildeter Chip statt des ESP32-C3")
    p.add_argument("--stoerung", action="append", default=[], help="nur mit --trocken: name=wert aus test/loescher_host.c")
    a = p.parse_args()
    a.chip = a.rest.pop(0) if a.art in ("aufspielen", "kontrolle") and a.rest else None
    a.abbild = pathlib.Path(a.rest.pop(0)) if a.rest and (a.art == "pruefen" or (a.art == "aufspielen" and a.trocken)) else None
    if a.rest:
        p.error("zu viele Angaben. Auf den echten Chip kommt nur der Freigabe-Bau, ein ABBILD gibt es nur mit --trocken")
    if a.art in ("aufspielen", "kontrolle") and not re.fullmatch(r"[0-9A-Fa-f]{16}", a.chip or ""):
        p.error("CHIPNUMMER fehlt: 16 Zeichen aus „ansehen“")
    if a.art == "aufspielen" and a.trocken and not a.abbild:
        p.error("mit --trocken gehört ein ABBILD dazu")
    if a.stoerung and not a.trocken:
        p.error("--stoerung gibt es nur mit --trocken")
    if a.art == "aufspielen" and not (sys.stdin.isatty() and sys.stdout.isatty()):
        print("ABBRUCH: Löschen geht nur von Hand im Terminal, nicht aus einem Skript.")
        return ABGEBROCHEN
    if a.trocken is None and a.art != "pruefen":
        try:
            import serial  # noqa: F401
        except ImportError:
            if leser.IDF_PYTHON and "/.espressif/" not in sys.executable:
                py = str(leser.IDF_PYTHON[-1])
                os.execv(py, [py, str(HIER / "bdm_loeschen.py"), *sys.argv[1:]])
            sys.exit("pyserial fehlt. Mit dem Python der ESP-IDF starten: ~/.espressif/python_env/…/bin/python")
    lauf = Lauf(a)
    ende = lauf.los()
    if lauf.s:
        try:
            lauf.s.weg.zu()
        except Abbruch as f:
            print(f"ABBRUCH: {f}")
            ende = ABGEBROCHEN
        except OSError:
            pass  # USB ist schon ab
    return ende


if __name__ == "__main__":
    sys.exit(main())
