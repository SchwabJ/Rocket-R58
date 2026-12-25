#!/usr/bin/env python3
"""matter_dose.cpp gegen eine nachgemachte Dose: koppeln, schalten, Neustart, Störungen, und Apple Home daneben.

Aufruf: pruefen.py <Ordner aus bauen.sh>. Drei Programme auf diesem Rechner: die Rocket (Matter-Gerät und Steuerung in einem),
die Dose und Apple Home. Codes sind für jeden Lauf neu gewürfelt.
"""
import os
import queue
import random
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

ZIEL = sys.argv[1]
fehler = 0


def pruefe(name, ok, zusatz=""):
    global fehler
    fehler += not ok
    print(("ok      " if ok else "FEHLER  ") + name + (f"  [{zusatz}]" if zusatz else ""), flush=True)


# Manueller Kopplungscode (Core-Spez. 5.1.4.1), Prüfziffer nach Verhoeff
D = [[0,1,2,3,4,5,6,7,8,9],[1,2,3,4,0,6,7,8,9,5],[2,3,4,0,1,7,8,9,5,6],[3,4,0,1,2,8,9,5,6,7],[4,0,1,2,3,9,5,6,7,8],
     [5,9,8,7,6,0,4,3,2,1],[6,5,9,8,7,1,0,4,3,2],[7,6,5,9,8,2,1,0,4,3],[8,7,6,5,9,3,2,1,0,4],[9,8,7,6,5,4,3,2,1,0]]
P = [[0,1,2,3,4,5,6,7,8,9],[1,5,7,6,2,8,3,0,9,4],[5,8,0,3,7,9,6,1,4,2],[8,9,1,6,0,4,3,5,2,7],[9,4,5,3,1,2,6,8,7,0],
     [4,2,8,6,5,7,3,9,0,1],[2,7,9,3,8,0,6,4,1,5],[7,0,4,6,9,1,3,2,5,8]]


def code(disk, pin):
    kurz = disk >> 8
    t = f"{kurz >> 2}{((kurz & 3) << 14) | (pin & 0x3FFF):05d}{pin >> 14:04d}"
    c = 0
    for i, z in enumerate(reversed(t)):
        c = D[c][P[(i + 1) % 8][int(z)]]
    return t + str([0, 4, 3, 2, 1, 5, 6, 7, 8, 9][c])


class Teil:
    def __init__(self, name, port, disk, ordner):
        self.name, self.port, self.disk, self.ordner = name, port, disk, f"{ordner}/{name}"
        self.pin = random.randint(20000001, 30000000)
        os.makedirs(self.ordner, exist_ok=True)
        self.code = code(disk, self.pin)
        self.start()

    def start(self):
        self.antworten = queue.Queue()
        self.log = open(f"{self.ordner}/log.txt", "ab")
        self.p = subprocess.Popen(
            [f"{ZIEL}/aus/doppelt", "--discriminator", str(self.disk), "--passcode", str(self.pin), "--secured-device-port", str(self.port),
             "--KVS", f"{self.ordner}/kvs"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(os.environ, NVS_ORDNER=f"{self.ordner}/nvs"))
        threading.Thread(target=self.lesen, args=(self.p, self.antworten), daemon=True).start()
        self.frage("lampe", 20)

    def lesen(self, p, q):
        for z in p.stdout:
            self.log.write(z)
            self.log.flush()
            if z.startswith(b"## "):
                q.put(z[3:].decode().split())

    def sende(self, t):
        self.p.stdin.write((t + "\n").encode())
        self.p.stdin.flush()

    def antwort(self, s=60):
        try:
            return self.antworten.get(timeout=s)
        except queue.Empty:
            return ["keine", "-1", "-1", "-1"]

    def frage(self, t, s=60):
        self.sende(t)
        return self.antwort(s)

    def stopp(self):
        self.p.kill()
        self.p.wait()


OK, CODE, NICHT_GEFUNDEN, ABGELEHNT, VOLL, KEINE_DOSE, NETZ, SPEICHER, LAEUFT, NICHT_GEKOPPELT = map(str, range(10))
ordner = tempfile.mkdtemp(prefix="matter_dose_", dir=ZIEL)
basis = random.randint(20000, 50000)
# Verschiedene kurze Discriminatoren (die oberen vier Bit), damit der Code nur zu einem passt
teile = []
try:
    rocket = Teil("rocket", basis, 0x1A1, ordner)
    dose = Teil("dose", basis + 1, 0x7B2, ordner)
    home = Teil("home", basis + 2, 0xCC3, ordner)
    teile = [rocket, dose, home]

    pruefe("ohne Kopplung meldet Schalten „nicht gekoppelt“", rocket.frage("ein")[1] == NICHT_GEKOPPELT)
    pruefe("falsche Prüfziffer gleich abgelehnt", rocket.frage("koppeln " + dose.code[:-1] + str((int(dose.code[-1]) + 1) % 10))[1] == CODE)

    # Apple Home steuert beide schon, bevor die Rocket kommt
    a = home.frage("koppeln " + dose.code, 160)
    pruefe("Home koppelt die Dose", a[1] == OK, " ".join(a))
    home2 = Teil("home2", basis + 3, 0xEE4, ordner)   # je Programm eine Dose, darum ein zweites „Home“ für die Rocket
    teile.append(home2)
    a = home2.frage("koppeln " + rocket.code, 160)
    pruefe("Home koppelt die Rocket", a[1] == OK, " ".join(a))
    pruefe("Home schaltet die Rocket", home2.frage("ein")[1] == OK and rocket.frage("lampe")[1:3] == ["1", "1"])

    a = rocket.frage("koppeln " + code(0x7B2, dose.pin), 160)
    pruefe("Dose ohne Kopplungsmodus: nicht gefunden", a[1] == NICHT_GEFUNDEN, " ".join(a))
    pruefe("Kopplungsmodus noch einmal geöffnet", dose.frage("fenster")[1] == "1")
    a = rocket.frage("koppeln " + code(0x7B2, dose.pin + 1), 160)
    pruefe("falscher Code: abgelehnt", a[1] in (ABGELEHNT,), " ".join(a))

    # Während die Rocket koppelt, schaltet Home sie weiter
    rocket.sende("koppeln " + dose.code)
    zeiten, gut = [], 0
    t0 = time.time()
    while rocket.antworten.empty() and time.time() - t0 < 160:
        b = home2.frage("aus" if len(zeiten) % 2 else "ein")
        gut += b[1] == OK
        zeiten.append(int(b[3]))
    a = rocket.antwort(5)
    pruefe("Rocket koppelt die Dose, die in Home bleibt", a[1] == OK, " ".join(a))
    pruefe("Home schaltet die Rocket währenddessen ohne Ausfall", zeiten and gut == len(zeiten), f"{len(zeiten)}-mal, längste {max(zeiten)} ms")
    pruefe("Fabrics der Rocket unverändert (nur Home)", rocket.frage("lampe")[2] == "1")
    pruefe("Dose kennt zwei Steuerungen", dose.frage("lampe")[2] == "2")

    for t, an in (("ein", "1"), ("aus", "0"), ("ein", "1")):
        a = rocket.frage(t)
        pruefe(f"Rocket schaltet {t}", a[1:3] == [OK, an] and dose.frage("lampe")[1] == an, a[3] + " ms")
    pruefe("Home schaltet die Dose aus", home.frage("aus")[1] == OK)
    a = rocket.frage("lesen")
    pruefe("Rocket liest „aus“", a[1:3] == [OK, "0"], a[3] + " ms")

    rocket.stopp()
    rocket.start()
    a = rocket.frage("ein")
    pruefe("nach Neustart der Rocket: schaltet ohne neue Kopplung", a[1:3] == [OK, "1"] and dose.frage("lampe")[1] == "1", a[3] + " ms")

    dose.stopp()
    a = rocket.frage("lesen")
    pruefe("Dose stromlos: Fehler statt Hänger", a[1] == NETZ, a[3] + " ms")
    dose.start()
    t0 = time.time()
    while (a := rocket.frage("lesen"))[1] != OK and time.time() - t0 < 120:
        pass
    pruefe("Dose wieder da: Verbindung kommt von selbst zurück", a[1] == OK, f"{time.time() - t0:.0f} s")
    pruefe("und schaltet", rocket.frage("ein")[1] == OK and dose.frage("lampe")[1] == "1")

    # Verspätet darf nichts mehr schalten: „ein“ ist als gescheitert gemeldet, dann bekommt die Dose wieder Strom
    rocket.frage("aus")
    time.sleep(2)   # die Lampe dimmt und sichert ihren Zustand erst danach
    dose.stopp()
    a = rocket.frage("ein")
    dose.start()
    time.sleep(25)
    pruefe("Ein nach gemeldetem Fehler kommt nicht nach", a[1] == NETZ and dose.frage("lampe")[1] == "0", a[3] + " ms")
    pruefe("neuer Befehl geht danach", rocket.frage("ein")[1] == OK and dose.frage("lampe")[1] == "1")
    dose.stopp()
    a = rocket.frage("ein")
    dose.start()
    b = rocket.frage("aus")
    pruefe("Aus gleich nach gescheitertem Ein: die Mühle bleibt aus", a[1] == NETZ and b[1] == OK and dose.frage("lampe")[1] == "0", b[3] + " ms")

    pruefe("entfernen", rocket.frage("entfernen")[0] == "entfernen")
    time.sleep(1)
    pruefe("Dose kennt nur noch Home", dose.frage("lampe")[2] == "1")
    pruefe("Rocket hat nichts mehr", rocket.frage("ein")[1] == NICHT_GEKOPPELT and os.listdir(rocket.ordner + "/nvs") == [])
    pruefe("Home schaltet die Dose weiter", home.frage("aus")[1] == OK and dose.frage("lampe")[1] == "0")

    # Abbrechen und noch einmal
    dose.frage("fenster")
    rocket.frage("anstossen " + code(0x3B2, 20202021))
    pruefe("zweite Kopplung zugleich: läuft schon", rocket.frage("anstossen " + dose.code)[1] == LAEUFT)
    rocket.frage("abbrechen")
    time.sleep(1)
    pruefe("Abbrechen räumt auf", rocket.frage("stand")[1:4] == ["6", NETZ, "0"] and os.listdir(rocket.ordner + "/nvs") == [])
    a = rocket.frage("koppeln " + dose.code, 160)
    pruefe("danach koppelt sie wieder", a[1] == OK, " ".join(a))
    pruefe("und schaltet", rocket.frage("ein")[1:3] == [OK, "1"])

    # Entfernen, während die Dose keinen Strom hat, und gleich neu koppeln: einmal mit der alten Sitzung, einmal frisch
    # gestartet, dann baut der alte Auftrag bis zur Frist noch die Verbindung auf
    for fall in ("Sitzung da", "ohne Sitzung"):
        dose.stopp()
        if fall == "ohne Sitzung":
            rocket.stopp()
            rocket.start()
        t0 = time.time()
        rocket.frage("entfernen_neben")
        time.sleep(1)
        pruefe(f"{fall}: koppeln, während abgemeldet wird: läuft schon", rocket.frage("anstossen " + dose.code)[1] == LAEUFT)
        while rocket.frage("stand")[3] != "0" and time.time() - t0 < 30:
            time.sleep(0.1)
        pruefe(f"{fall}: stumme Dose nach einem Versuch vergessen", os.listdir(rocket.ordner + "/nvs") == [], f"{time.time() - t0:.0f} s")
        dose.start()
        dose.frage("fenster")
        a = rocket.frage("koppeln " + dose.code, 160)
        pruefe(f"{fall}: koppelt sofort neu", a[1] == OK, " ".join(a))
        time.sleep(10)   # Reste des alten Auftrags dürfen der neuen Kopplung nichts tun
        pruefe(f"{fall}: die neue Kopplung bleibt",
               rocket.frage("aus")[1] == OK and rocket.frage("ein")[1:3] == [OK, "1"] and rocket.frage("stand")[3] == "1")

    eigene = open(rocket.ordner + "/log.txt", "rb").read()
    pruefe("Code der Dose steht nirgends im Protokoll der Rocket", dose.code.encode() not in eigene and not re.search(rb"\b%d\b" % dose.pin, eigene))
    abgelegt = b"".join(open(f"{rocket.ordner}/nvs/{f}", "rb").read() for f in os.listdir(rocket.ordner + "/nvs"))
    pruefe("und nicht im NVS", dose.code.encode() not in abgelegt and dose.pin.to_bytes(4, "little") not in abgelegt,
           f"{len(os.listdir(rocket.ordner + '/nvs'))} Einträge, {len(abgelegt)} Byte")
finally:
    for t in teile:
        t.stopp()
if fehler:
    print(f"{fehler} FEHLER, Protokolle: {ordner}")
    sys.exit(1)
shutil.rmtree(ordner)
print("alles in Ordnung")
