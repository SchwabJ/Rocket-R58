#!/usr/bin/env python3
"""Schutzprobe am gesperrten MC9S08PA32A der stromlosen Rocket-Platine: Lassen sich FPROT und EEPROT über BDM lockern,
nachdem sie verschärft wurden? Ohne Ergebnis wird nicht gelöscht.

    ./bdm_schutzprobe.py

Schreibt nur in diese zwei Register, beide sind nach dem Ausschalten wie vorher. Das Skript sagt jeden Schritt an.
--trocken spielt alles am nachgebildeten Chip durch.
Ende: 0 aufhebbar, 2 nicht aufhebbar, 3 kein Ergebnis, 4 abgebrochen. Am echten Chip nur bewusst einsetzen.
"""
import argparse
import datetime
import json
import os
import pathlib
import subprocess
import sys
import time

HIER = pathlib.Path(__file__).resolve().parent
REPO = HIER.parent.parent
sys.path[:0] = [str(HIER.parent / "bdm_leser"), str(HIER.parent / "bdm_abgleich")]
import bdm_abgleich as abgleich  # noqa: E402
import bdm_lesen as leser  # noqa: E402
from bdm_abgleich import C3, port  # noqa: E402
from bdm_lesen import ABGEBROCHEN, GUT, UNKLAR, Abbruch, kurz  # noqa: E402

BLEIBT = 2
STROMLOS_S = 10
VORHER = {"fprot": "FF", "eeprot": "87", "fclkdiv": "00"}
ZU, AUF = {"fprot": "7F", "eeprot": "07"}, {"fprot": "FF", "eeprot": "87"}

MELDUNG = {
    **leser.MELDUNG,
    "ZUSTAND": "Die Schutzprobe ist dafür nicht bereit. BKGD war beim Einschalten nicht gehalten, oder sie lief schon.",
    "CHIP": "Die Chipnummer passt nicht, es wurde nichts geschrieben.",
    "VORPRUEFUNG": "Der Chip steht nicht wie erwartet (gesperrt, FPROT FF, EEPROT 87, FCLKDIV 00), es wurde nichts geschrieben.",
    "ZEUGE": "Der Chip hatte mittendrin einen Reset: Drähte an CNP 1 und 3 prüfen.",
    "NACHBAR": "Ein Schreibbefehl kam verfälscht an, nach dem Ausschalten ist das weg.",
}


def urteile(w):
    """Je Register und zusammen, nach K1. Kam auch nur eine Verschärfung nicht an, beweist das Lockern nichts."""
    wort = {"fprot": "kein Ergebnis", "eeprot": "kein Ergebnis"}
    if all(w[f"{r}_zu"] == ZU[r] for r in wort):
        for r in wort:
            wort[r] = {AUF[r]: "aufhebbar", ZU[r]: "nicht aufhebbar"}.get(w[f"{r}_auf"], "kein Ergebnis")
    if "kein Ergebnis" in wort.values():
        return wort, "KEIN_ERGEBNIS"
    bleibt = [r for r in wort if wort[r] == "nicht aufhebbar"]
    return wort, {0: "GUT", 1: f"{''.join(bleibt).upper()}_BLEIBT", 2: "BEIDE_BLEIBEN"}[len(bleibt)]


class Trocken(leser.Trocken):
    """Die Schutzprobe als Host-Programm mit nachgebildetem Chip (test/probe_host.c). Störung „2:name=wert“ gilt nur beim
    zweiten Einschalten, „1:“ nur beim ersten."""

    def __init__(self, stoerung, nr):
        subprocess.run(["make", "-s", "-C", str(HIER / "test"), "build/probe_host"], check=True, stderr=subprocess.DEVNULL)
        werte = [s[2:] if s[:2] in ("1:", "2:") else s for s in stoerung if s[:2] not in ("1:", "2:") or s[0] == str(nr)]
        self.p = subprocess.Popen([str(HIER / "test/build/probe_host"), f"kennung={nr}", f"c3={C3}", *werte], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.rest = b""


class Lauf(abgleich.Lauf):  # Ausgabe, Enter und Ablage wie beim Abgleich
    def __init__(self, a, eingabe=input):
        super().__init__(a, eingabe)
        self.einschalten, self.datei = 0, None

    # ---------------------------------------------------------- USB

    def warten(self, da):
        while not self.a.trocken and (port() is not None) != da:
            time.sleep(0.2)

    def oeffnen(self):
        self.einschalten += 1
        if self.a.trocken:
            return Trocken(self.a.stoerung, self.einschalten)
        bis = time.monotonic() + 60
        while time.monotonic() < bis:
            if p := port():
                time.sleep(1.0)
                return leser.Seriell(p)
            time.sleep(0.3)
        raise Abbruch(f"Kein ESP32-C3 mit der Kennung {C3} am USB gefunden.")

    def schliessen(self):
        if self.s:
            try:
                self.s.weg.zu()
            except OSError:
                pass  # USB ist schon ab
            self.s = None

    def hallo(self):
        self.s = leser.Leser(self.oeffnen(), self.roh, self.a.trocken)
        h = self.s.frage("HALLO", versuche=15)
        self.s.kennung = h["kennung"]
        if h.get("mac") != C3:
            raise Abbruch(f"Das ist nicht der ESP32-C3 mit der Kennung {C3}.")
        if h.get("version") != "S1" or h.get("takt") != "160":
            raise Abbruch("Auf dem ESP32-C3 läuft nicht die Schutzprobe.")
        return h

    # ---------------------------------------------------------- Schritte

    def aufspielen(self):
        self.enter("Rocket-Platine ganz getrennt, nur der ESP32-C3 am USB?")
        if self.a.trocken:
            return
        try:
            self.hallo()
        except Abbruch as f:
            if port() is None:
                raise
            self.schliessen()
            print(f"   {f} Wird aufgespielt.", flush=True)
            if subprocess.run([str(HIER / "aufspielen.sh"), "probe"]).returncode:
                raise Abbruch("Aufspielen gescheitert.") from f
        self.schliessen()

    def aufbau(self):
        print("   USB abziehen.", flush=True)
        self.warten(False)
        print("   Rocket: Netzstecker gezogen, alle anderen Stecker ab.")
        print("   3V3 → CNP 1    GND → CNP 3    GPIO10 → CNP 4    Brücke GPIO10 → GND")
        self.enter("Alles gesteckt?")
        print("   USB einstecken.", flush=True)

    def verbinden(self):
        h = self.hallo()
        self.enter("Brücke an GPIO10 herausziehen, die drei Drähte bleiben stecken")
        while True:
            f = self.s.frage("VERBINDEN", 5.0)
            if f.get("bdm") != "LEITUNG_LOW" or self.a.trocken:
                break
            self.dazu(MELDUNG["LEITUNG_LOW"])
            self.enter("Brücke noch drin: herausziehen, dann Enter. Schon draußen: Strg+C")
        return h, f

    @staticmethod
    def grund(w):
        text = MELDUNG.get(w["ergebnis"], w["ergebnis"])
        return MELDUNG.get(w.get("bdm", ""), text) if w["ergebnis"] == "LEITUNG" else text

    @staticmethod
    def schutz(f):
        return {r: kurz(f.get(r, "")) for r in VORHER}

    def vorpruefung(self):
        h, f = self.verbinden()
        self.kennung = h["kennung"]
        if "uuid" in f:
            self.dazu("Gelesen: " + "  ".join(f"{r.upper()} {w}" for r, w in self.schutz(f).items()))
        if f["ergebnis"] != "OK" or self.schutz(f) != VORHER or kurz(f["bdcscr"]) != "C8" or f["urteil"] != "GESPERRT":
            raise Abbruch(self.grund(f), UNKLAR)
        self.uuid = f["uuid"]
        if self.uuid not in self.a.bekannt:
            raise Abbruch("Diese Chipnummer kennt der Abgleich nicht (chip_protokolle/abgleich). Es wurde nichts geschrieben.")
        self.sagen("Vorprüfung", "gesperrt, Schutz und Chipnummer wie erwartet")
        self.gelesen = {r: f[r] for r in ("spmsc1", "spmsc2", "sopt1")}
        self.dazu("Nur gelesen: " + "  ".join(f"{r.upper()} {w}" for r, w in self.gelesen.items()))

    def festhalten(self, ergebnis, **teile):
        """Die Datei, die das Aufspielen verlangt (bdm_loescher). GUT steht erst nach dem zweiten Einschalten darin."""
        inhalt = {"uuid": self.uuid, "ergebnis": ergebnis, "vorher": VORHER, "fprot": None, "eeprot": None, "nach_einschalten": None,
                  "nur_gelesen": self.gelesen, "zeit": datetime.datetime.now().astimezone().isoformat(timespec="seconds"),
                  "werkzeug": "bdm_schutzprobe", **teile}
        if self.a.trocken:
            inhalt["trocken"] = True
        self.ablegen("schutzprobe.json", json.dumps(inhalt, ensure_ascii=False, indent=1) + "\n")
        self.datei = self.ordner / "schutzprobe.json"

    def probe(self):
        self.ordner = self.a.ablage / self.uuid
        if not self.a.trocken and self.eingabe("   → Probe jetzt starten? [ja] ").strip().lower() != "ja":
            raise Abbruch("Nicht gestartet, es wurde nichts geschrieben.")
        self.ordner.mkdir(parents=True, exist_ok=True)
        self.festhalten("KEIN_ERGEBNIS")
        w = self.s.frage(f"PROBE {self.uuid}", 5.0)
        if w["ergebnis"] != "OK":
            raise Abbruch(self.grund(w), UNKLAR)
        self.wort, gesamt = urteile(w)
        for r in self.wort:
            self.sagen(r.upper(), f"{self.wort[r]} (verschärft {w[f'{r}_zu']}, gelockert {w[f'{r}_auf']})")
        self.werte = {r: {"zu": w[f"{r}_zu"], "auf": w[f"{r}_auf"], "urteil": self.wort[r]} for r in self.wort}
        self.festhalten("KEIN_ERGEBNIS", **self.werte)
        return gesamt

    def stromlos(self):
        self.schliessen()
        print("   USB abziehen, die drei Drähte bleiben stecken.", flush=True)
        self.warten(False)
        print(f"   Brücke GPIO10 → GND wieder stecken. {STROMLOS_S} s stromlos lassen.", flush=True)
        ab = time.monotonic()
        while not self.a.trocken and time.monotonic() - ab < STROMLOS_S:
            if port() is not None:
                print("   Zu früh eingesteckt. Noch einmal abziehen.", flush=True)
                self.warten(False)
                ab = time.monotonic()
            time.sleep(0.2)
        self.enter("Brücke gesteckt?")
        print("   USB einstecken.", flush=True)

    def nachsehen(self, gesamt):
        """Nach gelungenem Lockern stehen FF und 87 schon vorher da. Dass wirklich Strom weg war, zeigt erst der ESP."""
        h, f = self.verbinden()
        if h["kennung"] == self.kennung or h.get("grund") != "1":
            raise Abbruch("Der ESP32-C3 war nicht stromlos.", UNKLAR)
        if "uuid" not in f:
            raise Abbruch(self.grund(f), UNKLAR)
        if f["uuid"] != self.uuid:
            raise Abbruch("Das ist ein anderer Chip als vorhin.", UNKLAR)
        jetzt = self.schutz(f)
        if f["ergebnis"] != "OK" or jetzt != VORHER:
            self.festhalten("KEIN_ERGEBNIS", **self.werte, nach_einschalten=jetzt)
            raise Abbruch(f"Nach dem Einschalten steht der Schutz anders als vorher: {jetzt}. Nicht löschen, melden.", UNKLAR)
        self.s.frage("ENDE")
        self.sagen("Danach", "FPROT FF, EEPROT 87, FCLKDIV 00, alles wie vorher")
        self.festhalten(gesamt, **self.werte, nach_einschalten=jetzt)

    # ---------------------------------------------------------- Ablauf

    def ausgeben(self, schluss):
        if not self.ordner or not self.ordner.is_dir():
            return
        name = datetime.datetime.now().strftime("%Y-%m-%d_%H%M%S_%f.txt")
        trocken = " – TROCKENLAUF, KEINE MESSUNG" if self.a.trocken else ""
        self.ablegen(name, "\n".join([f"BDM-Schutzprobe MC9S08PA32A{trocken}", f"Ergebnis: {schluss}", "", *self.kopf, "", "Rohdaten", *self.roh, ""]))
        print(f"Protokoll: {self.ordner / name}")

    def los(self):
        try:
            self.aufspielen()
            self.aufbau()
            self.vorpruefung()
            gesamt = self.probe()
            self.stromlos()
            self.nachsehen(gesamt)
            ende, text = {"GUT": (GUT, "aufhebbar"), "KEIN_ERGEBNIS": (UNKLAR, "kein Ergebnis, Löschen bleibt gesperrt")}.get(
                gesamt, (BLEIBT, "nicht aufhebbar, Löschen bleibt gesperrt"))
            print(f"\nERGEBNIS: {text}", flush=True)
        except (Abbruch, OSError) as f:
            ende, text = (f.ende if isinstance(f, Abbruch) else ABGEBROCHEN), f"kein Ergebnis. {f}"
            print(f"\nABBRUCH: {f}\nKein Ergebnis, Löschen bleibt gesperrt.", flush=True)
        except (KeyboardInterrupt, EOFError):
            ende, text = ABGEBROCHEN, "abgebrochen, kein Ergebnis"
            print("\nAbgebrochen, kein Ergebnis.", flush=True)
        try:
            self.ausgeben(text)
        except (Abbruch, OSError) as f:
            print(f"Nicht gespeichert: {f}")
            ende = ABGEBROCHEN
        if self.datei and not self.a.trocken:
            print("Sobald der Zero im WLAN ist: ./melden.py starten, auch nach einem schlechten Ergebnis. Bis dahin gilt dort das vorige.", flush=True)
        try:
            self.enter("USB abziehen, erst danach etwas umstecken")
        except (KeyboardInterrupt, EOFError):
            print()
        return ende


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter, allow_abbrev=False)
    p.add_argument("--trocken", type=pathlib.Path, metavar="ORDNER", help="nachgebildeter Chip statt des ESP32-C3, Ablage im ORDNER")
    p.add_argument("--stoerung", action="append", default=[], help="nur mit --trocken: name=wert aus test/probe_host.c")
    a = p.parse_args()
    if a.stoerung and not a.trocken:
        p.error("--stoerung gibt es nur mit --trocken")
    a.ablage = a.trocken or REPO / "chip_protokolle/schutzprobe"
    bekannt = REPO / "chip_protokolle/abgleich"
    a.bekannt = {"1122334455667788"} if a.trocken else {x.name for x in bekannt.iterdir()} if bekannt.is_dir() else set()
    if not a.trocken:
        if not a.bekannt:
            sys.exit(f"{bekannt} fehlt: Das Skript muss im Hauptordner des Projekts laufen, dort liegt die Chipnummer aus dem Abgleich.")
        try:
            import serial  # noqa: F401
        except ImportError:
            if leser.IDF_PYTHON and "/.espressif/" not in sys.executable:
                py = str(leser.IDF_PYTHON[-1])
                os.execv(py, [py, str(HIER / "bdm_schutzprobe.py"), *sys.argv[1:]])
            sys.exit("pyserial fehlt. Mit dem Python der ESP-IDF starten: ~/.espressif/python_env/…/bin/python")
    lauf = Lauf(a)
    ende = lauf.los()
    try:
        lauf.schliessen()
    except Abbruch as f:
        print(f"ABBRUCH: {f}")
        ende = ABGEBROCHEN
    return ende


if __name__ == "__main__":
    sys.exit(main())
