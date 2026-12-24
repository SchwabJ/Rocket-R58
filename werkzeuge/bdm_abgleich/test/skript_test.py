#!/usr/bin/env python3
"""bdm_abgleich.py gegen den nachgebildeten Chip. Maßstab ist der wahre Takt des Modells. Aufruf: skript_test.py [-1] [Fall …]"""
import argparse
import contextlib
import io
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

TEST = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(TEST.parent))
import bdm_abgleich as m  # noqa: E402

sys.path.insert(0, str(m.REPO / "firmware/original/hal"))
import pins  # noqa: E402

NUR_ERSTER = "-1" in sys.argv  # für die Gegenproben: beim ersten Fehler aufhören
UUID = "1122334455667788"
ZIEL = 9.216e6
fehler, geprueft = [], 0
ORT = pathlib.Path(tempfile.mkdtemp(prefix="abgleich_"))


def wahr(x, text):
    global geprueft
    geprueft += 1
    if not x:
        fehler.append(text)
        if len(fehler) < 30:
            print("  FEHLER", text)
        if NUR_ERSTER:
            shutil.rmtree(ORT, ignore_errors=True)
            sys.exit(1)


class Weg(m.leser.Trocken):
    """Host-Programm, das am Ende den wahren Takt je Trimmwert nach stderr schreibt"""

    def __init__(self, stoerung):
        self.p = subprocess.Popen([str(TEST / "build/abgleich_host"), "bericht=1", *stoerung], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.rest = b""

    def zu(self):
        self.p.stdin.close()
        zeilen = self.p.stderr.read().decode().splitlines()
        self.kurve = {int(z.split()[0]): float(z.split()[1]) for z in zeilen if not z.startswith("ende")}
        _, self.trimm, self.dco, self.starts = (int(float(x)) if x != "ende" else x for x in zeilen[-1].split())
        self.ende = self.p.wait(10)


def lauf(*stoerung, echt=False, eingabe=lambda _: ""):
    """echt: derselbe Ablauf wie am Gerät, nur die Leitung führt zum Modell"""
    ordner = ORT / f"lauf{geprueft}"
    l = m.Lauf(argparse.Namespace(trocken=None if echt else ordner, stoerung=list(stoerung), ablage=ordner), eingabe)
    weg = Weg(stoerung)
    l.oeffnen = lambda: weg
    aus, alt = io.StringIO(), m.port
    m.port = lambda: None
    try:
        with contextlib.redirect_stdout(aus):
            ende = l.los()
    finally:
        m.port = alt
    weg.zu()
    l.text, l.weg, l.ordner_test = aus.getvalue(), weg, ordner
    wahr(weg.ende == 0 and weg.starts == 0, f"{stoerung}: Verstoß am Chip")
    wahr(weg.dco < 19.5e6, f"{stoerung}: DCO bis {weg.dco}")
    return ende, l


# ------------------------------------------------------------------ Fälle


def gut(*stoerung, genau=0.0004):
    ende, l = lauf(*stoerung)
    wahr(ende == m.GUT and l.ergebnis, f"{stoerung}: Ende {ende} {l.text[-300:]}")
    if not l.ergebnis:
        return
    t = l.ergebnis[0]
    ist = abs(l.weg.kurve[t] / ZIEL - 1)
    bester = min(abs(f / ZIEL - 1) for f in l.weg.kurve.values())
    wahr(ist <= 0.002 + genau, f"{stoerung}: {t} liegt wirklich {ist:.3%} daneben")
    wahr(ist <= bester + genau, f"{stoerung}: {t} liegt {ist:.3%} daneben, möglich wären {bester:.3%}")
    wahr(abs(m.mhz(l.ergebnis[1]) * 1e6 / l.weg.kurve[t] - 1) <= genau, f"{stoerung}: Takt falsch gemeldet")
    wahr(l.weg.trimm == 256, f"{stoerung}: Anfangswert nicht zurück")


def fall_gut():
    for takt in ("8.0e6", "8.456e6", "8.9e6", "9.216e6", "9.7e6"):
        for schritt in ("0.002", "0.004"):
            gut(f"takt={takt}", f"schritt={schritt}", "phase=3")
    for sprung in ("0.007", "-0.007"):  # an 80→7F läuft die Kurve rückwärts oder macht einen Satz
        gut("takt=8.456e6", f"sprung={sprung}")
        gut("takt=9.1e6", "schritt=0.003", f"sprung={sprung}")
    gut("fein=0.3", "schritt=0.003")
    gut("zittern=0.001", genau=0.0008)
    gut("offen=1")
    gut("usb=1")


def fall_abbruch():
    for stoerung, text in (
        (("takt=8e6", "schritt=0.0002"), "nicht erreichbar"),
        (("kein_lock=1",), "rastet nicht ein"),
        (("ohne_bruecke=1",), "Abgleich ist dafür gerade nicht bereit"),
        (("leser=1",), "läuft nicht der Abgleich"),
        (("tick=1",), "nicht mit 160 MHz"),
        (("neustart=20",), "neu gestartet"),
        (("wandern=0.0002",), "Runden weichen voneinander ab"),
        (("starr=1",), "streuen die Antworten nicht"),
        (("starr=1", "takt=9.216e6"), "streuen die Antworten nicht"),
        (("schritt=0.012", "fein=0.5", "takt=8.7e6"), "daneben, erlaubt sind 0,2 %"),
    ):
        ende, l = lauf(*stoerung, echt=True)
        wahr(ende in (m.UNKLAR, m.ABGEBROCHEN) and text in l.text, f"{stoerung}: Ende {ende} {l.text[-250:]}")
        wahr(not l.ergebnis and "WERT H1" not in l.text and not list(l.ordner_test.rglob("*.md")), f"{stoerung}: trotzdem ein Ergebnis")

    def weg(_):
        raise KeyboardInterrupt

    ende, l = lauf(echt=True, eingabe=weg)
    wahr(ende == m.ABGEBROCHEN and "Abgebrochen" in l.text, "Strg+C")


def fall_beleg():
    ende, l = lauf(echt=True)
    zeile = next((z for z in l.text.splitlines() if z.startswith("WERT H1")), "")
    beleg = l.ordner_test / UUID / "h1-taktabgleich.md"
    wahr(ende == m.GUT and beleg.is_file(), "Beleg fehlt")
    text = beleg.read_text()
    wahr(m.register(l.ergebnis[0]) in text and m.register(l.ergebnis[0]) in zeile, "Trimmwert in Beleg und Zeile")
    wahr(UUID not in text and UUID[-4:] in text and "5 V" in text, "Inhalt des Belegs")
    wahr(not re.search(r"\d\.\d+ (MHz|%)", text + l.text), "Dezimalpunkt statt Komma")
    # Die Zeile muss so, wie sie dasteht, in pins.def passen
    tafel = pathlib.Path(pins.PINS_DEF).read_text()
    neu = re.sub(r"(?m)^WERT H1 .*$", zeile.replace(f"beleg={m.BELEG}", f"beleg={beleg}"), tafel)
    wahr(neu != tafel, "Zeile nicht ersetzt")
    (ORT / "pins.def").write_text(neu)
    liste = pins.Liste(str(ORT / "pins.def"))
    t = l.ergebnis[0]
    wahr(pins.trimm(liste) == (t >> 1, t & 1), "pins.py liest den Trimmwert anders")
    wahr(not [x for x in pins.pruefe(liste) + pins.fehlende(liste) if "H1" in x], f"pins.py lehnt ab: {pins.pruefe(liste)}")
    protokoll = next(p for p in (l.ordner_test / UUID).glob("*.txt")).read_text()
    wahr("Rohdaten" in protokoll and "PUNKT 256 32" in protokoll and "TROCKENLAUF" not in protokoll, "Protokoll")


def fall_trocken():
    ende, l = lauf()
    protokoll = next((l.ordner_test / UUID).glob("*.txt")).read_text()
    wahr(ende == m.GUT and "TROCKENLAUF, KEINE MESSUNG" in protokoll, "Protokoll des Trockenlaufs")
    wahr("WERT H1" not in l.text and not list(l.ordner_test.rglob("*.md")), "der Trockenlauf darf keinen Beleg erzeugen")
    b = subprocess.run([sys.executable, str(TEST.parent / "bdm_abgleich.py"), "--trocken", str(ORT / "aufruf")], capture_output=True, text=True)
    wahr(b.returncode == 0 and "Trockenlauf: kein Beleg" in b.stdout, f"Aufruf {b.stdout[-200:]} {b.stderr[-200:]}")


FAELLE = {n[5:]: f for n, f in list(globals().items()) if n.startswith("fall_")}
try:
    if not NUR_ERSTER:
        subprocess.run(["make", "-s", "-C", str(TEST), "build/abgleich_host"], check=True)
    namen = [x for x in sys.argv[1:] if x != "-1"] or list(FAELLE)
    for n in namen:
        vorher = len(fehler)
        FAELLE[n]()
        print("ROT " if len(fehler) > vorher else "gut ", n)
finally:
    shutil.rmtree(ORT, ignore_errors=True)
print(f"Skript: {geprueft} Prüfungen, {len(fehler)} Fehler")
sys.exit(bool(fehler))
