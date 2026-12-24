#!/usr/bin/env python3
"""bdm_schutzprobe.py gegen den nachgebildeten Chip. Aufruf: skript_test.py [-1] [Fall …]"""
import argparse
import contextlib
import io
import json
import pathlib
import shutil
import subprocess
import sys
import tempfile

TEST = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(TEST.parent))
import bdm_schutzprobe as m  # noqa: E402

NUR_ERSTER = "-1" in sys.argv  # für die Gegenproben: beim ersten Fehler aufhören
UUID = "1122334455667788"
fehler, geprueft = [], 0
ORT = pathlib.Path(tempfile.mkdtemp(prefix="schutzprobe_"))


def wahr(x, text):
    global geprueft
    geprueft += 1
    if not x:
        fehler.append(text)
        print("  FEHLER", text)
        if NUR_ERSTER:
            shutil.rmtree(ORT, ignore_errors=True)
            sys.exit(1)


class Uhr:
    """Zeit ohne Warten und ein USB-Port, der dem Ablauf folgt. frueh: steckt nach 3 s noch einmal zu früh ein"""

    def __init__(self, frueh=False):
        self.t, self.da, self.weg_seit, self.frueh, self.stromlos, self.scharf = 0.0, False, 0.0, frueh, [], False

    def sleep(self, s):
        self.t += s

    def monotonic(self):
        return self.t

    def port(self):
        if self.frueh and not self.da and self.t - self.weg_seit > 3 and self.scharf:
            self.frueh = False
            self.da = True
            self.t += 0.1
            return "usb"
        if self.da:  # der Nutzer zieht ab, sobald jemand hinsieht
            self.da, self.weg_seit = False, self.t
        return None


def lauf(*stoerung, echt=True, ja="ja", bekannt=(UUID,), abbruch_bei=None, frueh=False, ordner=None):
    """echt: derselbe Ablauf wie am Gerät, nur die Leitung führt zum Modell"""
    ordner = ordner or ORT / f"lauf{geprueft}"
    uhr, fragen = Uhr(frueh), []

    def eingabe(text):
        fragen.append(text)
        if abbruch_bei and len(fragen) == abbruch_bei:
            raise KeyboardInterrupt
        if "Brücke gesteckt?" in text:
            uhr.stromlos.append(uhr.t - uhr.weg_seit)
        return ja

    l = m.Lauf(argparse.Namespace(trocken=None if echt else ordner, stoerung=list(stoerung), ablage=ordner, bekannt=set(bekannt)), eingabe)
    enden, bilder = [], []

    def oeffnen():
        l.einschalten += 1
        uhr.da = uhr.scharf = True
        return m.Trocken(list(stoerung), l.einschalten)

    def schliessen():
        if l.s:
            l.s.weg.p.stdin.close()
            enden.append(l.s.weg.p.wait(10))
            if (d := ordner / UUID / "schutzprobe.json").is_file():
                bilder.append(json.loads(d.read_text())["ergebnis"])
            l.s = None

    if echt:
        l.aufspielen = lambda: None
        l.oeffnen, l.schliessen = oeffnen, schliessen
        uhr.stromlos.clear()
    alt, aus = (m.port, m.time), io.StringIO()
    m.port, m.time = uhr.port, uhr
    try:
        with contextlib.redirect_stdout(aus):
            ende = l.los()
            l.schliessen()
    finally:
        m.port, m.time = alt
    l.text, l.uhr, l.fragen, l.bilder = aus.getvalue(), uhr, fragen, bilder
    datei = ordner / UUID / "schutzprobe.json"
    l.json = json.loads(datei.read_text()) if datei.is_file() else None
    wahr(all(e == 0 for e in enden), f"{stoerung}: Verstoß am Chip {enden}")
    return ende, l


# ------------------------------------------------------------------ Fälle


def fall_ausgang():
    for f in range(3):
        for e in range(3):
            ende, l = lauf(f"fprot={f}", f"eeprot={e}")
            soll = {(0, 0): "GUT", (1, 0): "FPROT_BLEIBT", (0, 1): "EEPROT_BLEIBT", (1, 1): "BEIDE_BLEIBEN"}.get((f, e), "KEIN_ERGEBNIS")
            wahr(ende == {"GUT": 0, "KEIN_ERGEBNIS": 3}.get(soll, 2) and l.json["ergebnis"] == soll, f"{f}{e}: {ende} {l.json}")
            wahr(l.json["uuid"] == UUID and l.json["nach_einschalten"] == m.VORHER and "trocken" not in l.json, f"{f}{e}: Datei")
            wahr("./melden.py" in l.text, f"{f}{e}: Der Zero gäbe mit einem früheren GUT weiter frei, ohne dass es jemand erfährt")
            wahr(l.bilder[0] == "KEIN_ERGEBNIS", f"{f}{e}: vor dem zweiten Einschalten steht schon {l.bilder[0]}")
            wort = [("aufhebbar", "nicht aufhebbar")[x] for x in (f, e)] if 2 not in (f, e) else ["kein Ergebnis"] * 2
            wahr([l.json["fprot"]["urteil"], l.json["eeprot"]["urteil"]] == wort, f"{f}{e}: {l.json}")
    ende, l = lauf("usb=1")
    wahr(ende == 0 and l.json["ergebnis"] == "GUT", f"gestörtes USB: {ende}")
    wahr(len(l.fragen) == 6 and l.uhr.stromlos == [x for x in l.uhr.stromlos if x >= 10], f"{l.fragen} {l.uhr.stromlos}")
    wahr(l.json["nur_gelesen"] == {"spmsc1": "1C", "spmsc2": "00", "sopt1": "0C"}, "nur gelesen")
    wahr(m.urteile({"fprot_zu": "7F", "fprot_auf": "DF", "eeprot_zu": "07", "eeprot_auf": "87"})[1] == "KEIN_ERGEBNIS", "krummer Wert")


def fall_abbruch():
    for stoerung, text, geschrieben in (
        (("offen=1",), "steht nicht wie erwartet", False), (("1:zu=1",), "steht nicht wie erwartet", False),
        (("ohne_bruecke=1",), "BKGD war beim Einschalten nicht gehalten", False), (("leser=1",), "läuft nicht die Schutzprobe", False),
        (("mac=1",), "nicht der ESP32-C3", False), (("neustart=3",), "neu gestartet", True), (("chip=1",), "kennt der Abgleich nicht", False),
        (("1:ausfall=200",), "ABBRUCH", True), (("2:zu=1",), "steht der Schutz anders als vorher", True), (("2:chip=1",), "anderer Chip", True),
        (("2:grund=3",), "nicht stromlos", True), (("2:kennung=1",), "nicht stromlos", True), (("2:ohne_bruecke=1",), "nicht gehalten", True),
    ):
        ende, l = lauf(*stoerung)
        wahr(ende in (3, 4) and text in l.text and "ERGEBNIS: " not in l.text, f"{stoerung}: Ende {ende} {l.text[-250:]}")
        wahr(("./melden.py" in l.text) == geschrieben, f"{stoerung}: Hinweis auf melden.py")
        wahr((l.json is not None) == geschrieben and (l.json or {"ergebnis": "KEIN_ERGEBNIS"})["ergebnis"] == "KEIN_ERGEBNIS", f"{stoerung}: {l.json}")
    ende, l = lauf(ja="nein")
    wahr(ende == 4 and l.json is None and "Nicht gestartet" in l.text, "ohne Ja gestartet")
    ordner = ORT / "alt"
    lauf(ordner=ordner)
    for n in range(1, 6):  # Strg+C an jeder Frage. Ein altes GUT bleibt nur, solange nichts neu geschrieben wurde
        ende, l = lauf(abbruch_bei=n, ordner=ordner)
        wahr(ende == 4 and "Abgebrochen" in l.text and l.json["ergebnis"] == ("GUT" if n < 4 else "KEIN_ERGEBNIS"), f"Strg+C an Frage {n}: {ende} {l.json}")
        lauf(ordner=ordner)


def fall_stromlos():
    ende, l = lauf(frueh=True)
    wahr(ende == 0 and "Zu früh eingesteckt" in l.text and l.uhr.stromlos[-1] >= 10, f"zu früh eingesteckt: {ende} {l.uhr.stromlos}")


def fall_trocken():
    b = subprocess.run([sys.executable, str(TEST.parent / "bdm_schutzprobe.py"), "--trocken", str(ORT / "aufruf")], capture_output=True, text=True)
    j = json.loads((ORT / "aufruf" / UUID / "schutzprobe.json").read_text())
    wahr(b.returncode == 0 and j.get("trocken") is True, f"Aufruf {b.stdout[-200:]} {b.stderr[-200:]}")
    wahr("TROCKENLAUF" in next((ORT / "aufruf" / UUID).glob("*.txt")).read_text(), "Protokoll des Trockenlaufs")


FAELLE = {n[5:]: f for n, f in list(globals().items()) if n.startswith("fall_")}
try:
    if not NUR_ERSTER:
        subprocess.run(["make", "-s", "-C", str(TEST), "build/probe_host"], check=True)
    for n in [x for x in sys.argv[1:] if x != "-1"] or list(FAELLE):
        vorher = len(fehler)
        FAELLE[n]()
        print("ROT " if len(fehler) > vorher else "gut ", n)
finally:
    shutil.rmtree(ORT, ignore_errors=True)
print(f"Skript: {geprueft} Prüfungen, {len(fehler)} Fehler")
sys.exit(bool(fehler))
