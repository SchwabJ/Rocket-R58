#!/usr/bin/env python3
"""Bestimmt den Trimmwert (H1) für 18,432 MHz am MC9S08PA32A der stromlosen Rocket-Platine, auch am gesperrten Chip,
über den Abgleich auf dem ESP32-C3 SuperMini. Rockets Software bleibt unberührt.

    ./bdm_abgleich.py

Schreibt nur in die Register ICS_C3 und ICS_C4, beide flüchtig. Am Ende steht der Anfangswert wieder drin, nach dem
Ausschalten ohnehin. Trägt nichts in pins.def ein, sondern legt Protokoll und Beleg ab und zeigt die fertige Zeile.
--trocken spielt alles am nachgebildeten Chip durch.
Ende: 0 gut, 3 unklar, 4 abgebrochen. Am echten Chip nur bewusst einsetzen.
"""
import argparse
import datetime
import os
import pathlib
import subprocess
import sys
import time

HIER = pathlib.Path(__file__).resolve().parent
REPO = HIER.parent.parent
sys.path.insert(0, str(HIER.parent / "bdm_leser"))
import bdm_lesen as leser  # noqa: E402
from bdm_lesen import ABGEBROCHEN, GUT, UNKLAR, Abbruch, kurz  # noqa: E402
from boards import board  # noqa: E402

C3 = board("C3", "02:00:00:00:00:C3").upper()  # der einzige ESP für dieses Werkzeug, eigenes Board: werkzeuge/boards.eigen
CPU_MHZ = 160
ZIEL_MHZ = 9.216  # Bustakt mit Teiler 2, ohne ihn 18,432 MHz (firmware/original/LIESMICH.md, „Takt und Baudrate“)
SOLL = 128 * CPU_MHZ / ZIEL_MHZ  # CPU-Takte für eine SYNC-Antwort
TRIMM_MAX = 511
DARUEBER = 0.01  # so weit hinter dem Ziel endet das Durchfahren
SUCHEN, MESSEN, RUNDEN, KANDIDATEN = 32, 128, 3, 3
GRENZE = 0.002  # mehr Restabweichung verträgt der Flash-Takt nicht
STREUUNG = 0.001  # so nah müssen die Runden beieinander liegen
BELEG = "docs/originalplatine/h1-taktabgleich.md"

MELDUNG = {
    **leser.MELDUNG,
    "VERBOTEN": "Der Abgleich hat eine Anfrage abgelehnt.",
    "ZUSTAND": "Der Abgleich ist dafür gerade nicht bereit, oder der Chip läuft.",
    "STARTWERT": "Die Taktregister stehen nicht wie nach dem Einschalten.",
    "RUECKLESEN": "Ein Register nimmt den Wert nicht an oder liest sich verschieden.",
    "KEIN_LOCK": "Der Takt des Chips rastet nicht ein.",
    "ZU_SCHNELL": "Der Chip liefe über 20 MHz, der vorige Wert steht wieder drin.",
}


def de(wert, stellen, form=""):
    return f"{wert:{form}.{stellen}f}".replace(".", ",")


def mhz(takte):
    return 128 * CPU_MHZ / takte


def prozent(takte):
    """Abweichung des Takts vom Ziel, plus heißt zu schnell"""
    return (SOLL / takte - 1) * 100


def register(trimm):
    return f"ICSTRM=0x{trimm >> 1:02X} FTRIM=0x{trimm & 1:02X}"


def port():
    from serial.tools import list_ports

    return next((p.device for p in list_ports.comports() if (p.serial_number or "").upper() == C3), None)


class Trocken(leser.Trocken):
    """Der Abgleich als Host-Programm mit nachgebildetem Chip (test/abgleich_host.c)."""

    def __init__(self, stoerung):
        subprocess.run(["make", "-s", "-C", str(HIER / "test"), "build/abgleich_host"], check=True, stderr=subprocess.DEVNULL)
        self.p = subprocess.Popen([str(HIER / "test/build/abgleich_host"), *stoerung], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.rest = b""


class Lauf:
    def __init__(self, a, eingabe=input):
        self.a, self.eingabe = a, eingabe
        self.roh, self.kopf, self.nr = [], [], 0
        self.s = self.ordner = self.ergebnis = None
        self.starr = set()  # Stufen, an denen alle Antworten gleich lang waren

    def sagen(self, was, text):
        self.nr += 1
        self.dazu(f"{self.nr:2} {was:<12} {text}", "")

    def dazu(self, text, vor="   "):
        print(vor + text, flush=True)
        self.kopf.append(vor + text)

    def enter(self, text):
        if self.a.trocken:
            print(f"   → {text} [Trockenlauf: weiter]", flush=True)
        else:
            self.eingabe(f"   → {text} [Enter] ")

    # ---------------------------------------------------------- Verbindung

    def oeffnen(self):
        if self.a.trocken:
            return Trocken(self.a.stoerung)
        bis = time.monotonic() + 60
        while time.monotonic() < bis:
            if p := port():
                time.sleep(1.0)
                return leser.Seriell(p)
            time.sleep(0.3)
        raise Abbruch(f"Kein ESP32-C3 mit der Kennung {C3} am USB gefunden.")

    def aufbau(self):
        print("Rocket: Netzstecker gezogen, alle anderen Stecker ab. USB am ESP32-C3 abgezogen.")
        if not self.a.trocken and port() is not None:
            print("   Der ESP32-C3 hängt noch am USB. Erst abziehen.", flush=True)
            while port() is not None:
                time.sleep(0.3)
        print("   3V3 → CNP 1    GND → CNP 3    GPIO10 → CNP 4    Brücke GPIO10 → GND")
        self.enter("Drei Drähte gesteckt, Kontrollen aus Anleitung gemacht, Brücke gesteckt?")
        print("   Jetzt USB direkt am Mac einstecken, ohne Hub. Ab hier nicht mehr anfassen.")

    @staticmethod
    def grund(w):
        text = MELDUNG.get(w["ergebnis"], w["ergebnis"])
        return MELDUNG.get(w.get("bdm", ""), text) if w["ergebnis"] == "LEITUNG" else text

    def verbinden(self):
        self.aufbau()
        self.s = leser.Leser(self.oeffnen(), self.roh, self.a.trocken)
        h = self.s.frage("HALLO", versuche=15)
        self.s.kennung = h["kennung"]
        if h.get("version") != "T1":
            raise Abbruch("Auf dem ESP32-C3 läuft nicht der Abgleich. Aufspielen: ./aufspielen.sh abgleich")
        if h.get("takt") != str(CPU_MHZ):
            raise Abbruch(f"Der ESP32-C3 läuft nicht mit {CPU_MHZ} MHz, die Messung wäre falsch.")
        self.enter("Brücke an GPIO10 herausziehen, die drei Drähte bleiben stecken")
        while True:
            f = self.s.frage("VERBINDEN", 5.0)
            if f.get("bdm") != "LEITUNG_LOW" or self.a.trocken:
                break
            self.dazu(MELDUNG["LEITUNG_LOW"])
            self.enter("Brücke noch drin: herausziehen, dann Enter. Schon draußen: Strg+C, nichts unter Spannung umstecken")
        if f["ergebnis"] != "OK":
            raise Abbruch(f"Keine sichere Verbindung: {self.grund(f)}", UNKLAR)
        self.sagen("Verbindung", f"bewiesen, Chip {f['uuid']}, {f['urteil'].lower()}")
        self.dazu(f"FSEC {kurz(f['fsec'])}  FPROT {f['fprot']}  EEPROT {f['eeprot']}  ICS_C1–C4, S {f['ics']}")
        return f

    # ---------------------------------------------------------- Messen

    def punkt(self, trimm, n):
        w = self.s.frage(f"PUNKT {trimm} {n}", 5.0)
        if w["ergebnis"] != "OK":
            raise Abbruch(f"Messung bei {register(trimm)}: {self.grund(w)}", UNKLAR)
        if w["min"] == w["max"]:
            self.starr.add(trimm)
        return int(w["summe"]) / int(w["n"])

    def durchfahren(self, anfang):
        """Stufe um Stufe vom Anfangswert bis hinter das Ziel. Halbieren ginge schneller, verlässt sich aber darauf, dass die
        Kurve überall gleichmäßig läuft. An Übergängen wie 80→7F muss sie das nicht."""
        kurve = {anfang: self.punkt(anfang, SUCHEN)}
        self.sagen("Anfang", f"{register(anfang)}: Bustakt {de(mhz(kurve[anfang]), 3)} MHz, gesucht {de(ZIEL_MHZ, 3)} MHz")
        zu_langsam = kurve[anfang] > SOLL
        t = anfang
        while (kurve[t] > SOLL * (1 - DARUEBER)) if zu_langsam else (kurve[t] < SOLL * (1 + DARUEBER)):
            t += -1 if zu_langsam else 1
            if not 0 <= t <= TRIMM_MAX:
                raise Abbruch(f"{de(ZIEL_MHZ, 3)} MHz sind an diesem Chip nicht erreichbar, Ende bei {de(mhz(kurve[min(max(t, 0), TRIMM_MAX)]), 3)} MHz.", UNKLAR)
            kurve[t] = self.punkt(t, SUCHEN)
        self.sagen("Durchfahren", f"{len(kurve)} Stufen bis {register(t)}: {de(mhz(kurve[t]), 3)} MHz")
        # Die Messschleife rastert mit 8 von 2222 Takten. Genauer ist das Mittel nur, wenn die Antworten zufällig ins Raster fallen.
        # Dann sind 32 gleiche selten (rund 6 % der Stufen). Sind sie die Regel, stimmen auch die Runden überein und beweisen nichts.
        if 2 * len(self.starr) > len(kurve):
            raise Abbruch(f"An {len(self.starr)} von {len(kurve)} Stufen streuen die Antworten nicht, der Messfehler kann dann 0,4 % erreichen.", UNKLAR)
        return kurve

    def entscheiden(self, kurve):
        """Die besten Stufen mehrmals neu anfahren und länger messen. Erst wenn die Runden übereinstimmen, zählt das Ergebnis."""
        wahl = sorted(sorted(kurve, key=lambda t: abs(kurve[t] - SOLL))[:KANDIDATEN])
        runden = {t: [] for t in wahl}
        for _ in range(RUNDEN):
            for t in wahl:
                runden[t].append(self.punkt(t, MESSEN))
        for t, r in runden.items():
            self.dazu(f"{register(t)}: {de(mhz(sum(r) / RUNDEN), 4)} MHz, {de(prozent(sum(r) / RUNDEN), 2, '+')} % (Runden {' / '.join(de(x, 2) for x in r)})")
        if any(max(r) - min(r) > SOLL * STREUUNG for r in runden.values()):
            raise Abbruch("Die Runden weichen voneinander ab: Kontakt prüfen, Chip und Raum ruhen lassen, noch einmal.", UNKLAR)
        bester = min(wahl, key=lambda t: abs(sum(runden[t]) - RUNDEN * SOLL))
        takte = sum(runden[bester]) / RUNDEN
        if abs(prozent(takte)) > GRENZE * 100:
            raise Abbruch(f"Die beste Stufe {register(bester)} liegt {de(prozent(takte), 2, '+')} % daneben, erlaubt sind {de(GRENZE * 100, 1)} %.", UNKLAR)
        self.sagen("Ergebnis", f"{register(bester)}: ohne Teiler {de(2 * mhz(takte), 3)} MHz, {de(prozent(takte), 2, '+')} %")
        return bester, takte

    def abgleichen(self):
        f = self.verbinden()
        self.uuid = f["uuid"]
        self.ordner = self.a.ablage / self.uuid
        self.ordner.mkdir(parents=True, exist_ok=True)
        kurve = self.durchfahren(int(f["trimm"]))
        bester, takte = self.entscheiden(kurve)
        w = self.s.frage("ENDE", 8.0)
        if w["ergebnis"] != "OK":
            raise Abbruch(f"Der Anfangswert ließ sich nicht zurückschreiben: {self.grund(w)} Er gilt nach dem Ausschalten wieder.", UNKLAR)
        self.sagen("Ende", "Anfangswert steht wieder im Chip, am Flash wurde nichts verändert")
        self.ergebnis = bester, takte

    # ---------------------------------------------------------- Ablage

    def ablegen(self, name, text):
        (self.ordner / name).write_text(text)
        if (self.ordner / name).read_text() != text:
            raise Abbruch(f"{name} ließ sich nicht richtig speichern.")

    def beleg(self, protokoll):
        """Was ins Repo gehört, weil pins.py für H1 einen Beleg verlangt"""
        bester, takte = self.ergebnis
        return "\n".join([
            "# H1 Taktabgleich", "",
            f"Gemessen am {datetime.date.today():%d.%m.%Y} mit `werkzeuge/bdm_abgleich`. Gilt nur für den Chip mit der Endung {self.uuid[-4:]}.", "",
            "| Größe | Wert |", "|---|---|",
            f"| Trimmwert | `{register(bester)}` |",
            f"| Takt damit | {de(2 * mhz(takte), 3)} MHz, {de(prozent(takte), 2, '+')} % vom Ziel 18,432 MHz |",
            f"| Mittel der SYNC-Antwort | {de(takte, 2)} CPU-Takte bei {CPU_MHZ} MHz, Ziel {de(SOLL, 2)} |",
            "| Versorgung | 3V3 des ESP32-C3 an CNP 1, Spannung nicht gemessen |",
            "| Temperatur | nicht gemessen |", "",
            "**Offen:** Die Maschine läuft mit 5 V. Den Takt dort noch messen (`werkzeuge/bdm_abgleich/LIESMICH.md`, „Genauigkeit“).", "",
            f"Protokoll: `{protokoll}`", ""])

    def ausgeben(self, schluss):
        if not self.ordner:
            return
        name = datetime.datetime.now().strftime("%Y-%m-%d_%H%M%S_%f.txt")
        trocken = " – TROCKENLAUF, KEINE MESSUNG" if self.a.trocken else ""
        self.ablegen(name, "\n".join([f"BDM-Abgleich MC9S08PA32A{trocken}", f"Ergebnis: {schluss}", "", *self.kopf, "", "Rohdaten", *self.roh, ""]))
        print(f"Protokoll: {self.ordner / name}")
        if not self.ergebnis:
            return
        if self.a.trocken:
            print("Trockenlauf: kein Beleg, keine Zeile für pins.def.")
            return
        self.ablegen("h1-taktabgleich.md", self.beleg(f"chip_protokolle/abgleich/…/{name}"))
        print(f"Beleg: {self.ordner / 'h1-taktabgleich.md'}, gehört nach {BELEG}")
        print("Zeile für firmware/original/hal/pins.def:")
        print(f"WERT H1  TAKTABGLEICH       G       {register(self.ergebnis[0])} beleg={BELEG}")

    def los(self):
        try:
            self.abgleichen()
            ende, text = GUT, "gut"
        except (Abbruch, OSError) as f:
            ende, text = (f.ende if isinstance(f, Abbruch) else ABGEBROCHEN), str(f)
            print(f"\nABBRUCH: {text}", flush=True)
        except (KeyboardInterrupt, EOFError):
            ende, text = ABGEBROCHEN, "abgebrochen"
            print("\nAbgebrochen.", flush=True)
        try:
            self.ausgeben(text)
        except (Abbruch, OSError) as f:
            print(f"Nicht gespeichert: {f}")
            ende = ABGEBROCHEN
        if self.s:
            try:
                self.enter("USB abziehen, erst danach etwas umstecken. Damit ist jeder Trimmwert wieder weg")
            except (KeyboardInterrupt, EOFError):
                print()
        return ende


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter, allow_abbrev=False)
    p.add_argument("--trocken", type=pathlib.Path, metavar="ORDNER", help="nachgebildeter Chip statt des ESP32-C3, Protokoll in den ORDNER")
    p.add_argument("--stoerung", action="append", default=[], help="nur mit --trocken: name=wert aus test/abgleich_host.c")
    a = p.parse_args()
    if a.stoerung and not a.trocken:
        p.error("--stoerung gibt es nur mit --trocken")
    a.ablage = a.trocken or REPO / "chip_protokolle/abgleich"
    if not a.trocken:
        try:
            import serial  # noqa: F401
        except ImportError:
            if leser.IDF_PYTHON and "/.espressif/" not in sys.executable:
                py = str(leser.IDF_PYTHON[-1])
                os.execv(py, [py, str(HIER / "bdm_abgleich.py"), *sys.argv[1:]])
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
