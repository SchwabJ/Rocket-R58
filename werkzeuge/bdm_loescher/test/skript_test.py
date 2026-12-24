#!/usr/bin/env python3
"""bdm_loeschen.py gegen den nachgebildeten Chip, mit der eigenen Software als Testabbild. Aufruf: skript_test.py [-1] [Fall …]"""
import argparse
import contextlib
import io
import json
import os
import pathlib
import pty
import shutil
import subprocess
import sys
import tempfile

TEST = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(TEST.parent))
import abbild_esp  # noqa: E402
import bdm_loeschen as m  # noqa: E402

hal = m.abbild.hal
hal.trimm_chip = lambda _liste: "7788"  # der Abgleich gilt hier für den nachgebildeten Chip, nicht für den im Repo belegten

NUR_ERSTER = "-1" in sys.argv  # für die Gegenproben: beim ersten Fehler aufhören
UUID = "1122334455667788"
fehler, geprueft = [], 0
ORT = pathlib.Path(tempfile.mkdtemp(prefix="loescher_"))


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


def ablegen(ordner, ab, **neu):
    """Die drei Dateien des Freigabe-Baus, mit passenden Summen"""
    ordner.mkdir(exist_ok=True)
    s19 = hal.s19_text(ab)
    j = hal.beschreibung(ab, CODE, SYM, LADER, UUID[-4:]) | neu
    for name, roh in zip(hal.DATEIEN, (s19.encode(), bytes(ab[:hal.LAENGE]), json.dumps(j).encode())):
        (ordner / name).write_bytes(roh)
    return ordner


def vorbereiten():
    """Was der Freigabe-Bau erzeugen würde, mit erfundenem Trimmwert"""
    global SOLL, ABBILD, CODE, SYM, LADER
    hb = TEST / "build/fw/hal"
    if not NUR_ERSTER:  # für die Gegenproben schon gebaut
        subprocess.run(["make", "-s", "-C", str(TEST), "build/fw/hal/pruefbau.pruef", "build/marke_test", "build/loescher_host"], check=True,
                       stdout=subprocess.DEVNULL)
    CODE, SYM = hal.binde([str(p) for p in sorted(hb.glob("*.rel")) if "lader" not in p.name], str(ORT / "programm"))
    LADER = hal.binde_lader([str(hb / "lader.rel")], str(ORT / "lader"))
    ab = hal.baue(CODE, SYM, LADER, (0x57, 1))
    SOLL, ABBILD = bytes(ab), ablegen(ORT / "testabbild", ab)


def schutzprobe(chip, uuid=UUID, neu={}):
    d = ORT / f"{chip}.schutzprobe/{uuid}"
    d.mkdir(parents=True, exist_ok=True)
    werte = {"fprot": "FF", "eeprot": "87", "fclkdiv": "00"}
    j = {"uuid": uuid, "ergebnis": "GUT", "vorher": werte, "fprot": {"zu": "7F", "auf": "FF"}, "eeprot": {"zu": "07", "auf": "87"},
         "nach_einschalten": werte, "zeit": "2026-12-23T10:00:00", "werkzeug": "bdm_schutzprobe"}
    (d / "schutzprobe.json").write_text(json.dumps(j | neu))


def lauf(chip, art="aufspielen", stoerung=(), eingabe=None, uuid=UUID, weg=None, probe=True, bau=None):
    if probe and uuid:
        schutzprobe(chip, uuid)
    a = argparse.Namespace(art=art, chip=uuid, abbild=bau or ABBILD, trocken=ORT / chip, stoerung=list(stoerung))
    l = m.Lauf(a, eingabe or (lambda _: m.satz(uuid)))
    if weg:
        echt = l.oeffnen
        l.oeffnen = lambda: weg(echt())
    aus = io.StringIO()
    with contextlib.redirect_stdout(aus):
        ende = l.los()
        if l.s:
            try:
                l.s.weg.zu()
            except m.Abbruch as f:
                print("VERSTOSS", f)
                ende = 99
    if getattr(l, "riegel", None):
        l.riegel.close()
    if l.s:
        wahr(bericht(chip)["verstoesse"] == 0, f"{art} {stoerung}: Verstoß am Chip")
    return ende, aus.getvalue()


def bericht(chip):
    return {k: int(v) for k, v in (x.split("=") for x in (ORT / f"{chip}.bericht").read_text().split())}


def flash(chip):
    return (ORT / chip).read_bytes()[:32768]


def eeprom(chip):
    return (ORT / chip).read_bytes()[32768:33024]


def richtig(chip, was):
    wahr(flash(chip) == SOLL and eeprom(chip) == m.abbild.eeprom_abbild() and not any((ORT / chip).read_bytes()[33024:]), f"{was}: Inhalt falsch")


def rocket():
    """Der gesperrte Chip, wie loescher_host ihn anlegt"""
    f = bytearray((i * 7 ^ i >> 5 ^ 0x5A) & 0xFF for i in range(32768))
    f[0x7F70:0x7F7F] = b"\xff" * 15
    f[0x7F7F] = 0xFC
    return bytes(f)


def ablehnung(was, f, text):
    try:
        f()
    except m.Abbruch as e:
        wahr(text in str(e), f"{was}: „{text}“ fehlt in „{str(e)[:200]}“")
        return
    wahr(False, f"{was}: nicht abgelehnt")


# ------------------------------------------------------------------ Fälle


def fall_abbild():
    wahr(m.abbild.abbild_laden(ABBILD)[0] == SOLL, "wie im Bau")

    def anders(name, aendern=None, **neu):
        o = ablegen(ORT / f"x{name}", bytearray(SOLL), **neu)
        if aendern:
            datei = o / hal.DATEIEN[0]
            datei.write_text(aendern(datei.read_text()))
        return lambda: m.abbild.abbild_laden(o)

    def byte(a, w):
        ab = bytearray(SOLL)
        ab[a - 0x8000] = w
        return lambda _: hal.s19_text(ab)

    ablehnung("Lücke", anders("a", lambda t: t.replace(t.split("\n")[700] + "\n", "")), "nicht genau")
    ablehnung("ohne Ende", anders("b", lambda t: t.rsplit("S9", 1)[0]), "Ende fehlt")
    for n, (was, a, w) in enumerate((("Programm verändert", 0x8100, SOLL[0x100] ^ 1), ("Lader verändert", 0xF900, SOLL[0x7900] ^ 1), ("gesperrt", 0xFF7F, 0xFF),
                                     ("geschützt", 0xFF7C, 0x7F), ("ohne Resetvektor", 0xFFFE, 0xFF), ("Tafel verändert", 0xFFAC, 0x58))):
        ablehnung(was, anders(f"c{n}", byte(a, w)), "abgelehnt")
    ablehnung("Prüfsumme des Laders", anders("d", lader_teil={"anfang": "0xF800", "laenge": 2048, "crc": "00000000", "sha256": ""}), "passt nicht zu den Abbildern")
    ablehnung("Chip fehlt", anders("e", trimm_chip=""), "passt nicht zu den Abbildern")
    ablehnung("ohne Dateien", lambda: m.abbild.abbild_laden(ORT / "gibtsnicht"), "abgelehnt")
    p = abbild_esp.packen(ABBILD)  # für den ESP32-S3, gelesen von firmware/n/components/n_kern/src/n_cnp.c
    wahr(len(p) == 64 + 32768 + 256 and p[:6] == b"R58C\0\1" and int.from_bytes(p[6:8], "big") == m.leser.binascii.crc_hqx(p[64:], 0xFFFF)
         and p[64:32832] == SOLL and p[32832:] == m.abbild.eeprom_abbild() and p[29:34] == b"7788\0" and p[19] == p[28] == 0, "Abbild für den ESP32-S3")
    # Die Füllmarke, gelesen vom echten Kern der eigenen Software
    for name, inhalt, soll in (("voll", m.abbild.eeprom_abbild(), "marke=3 soll=3 verriegelt=0 aktiv=0 ee_fehler=0"), ("leer", b"\xff" * 256, "marke=0 soll=0")):
        (ORT / "ee").write_bytes(inhalt)
        aus = subprocess.run([str(TEST / "build/marke_test"), str(ORT / "ee")], capture_output=True, text=True).stdout
        wahr(aus.startswith(soll), f"Füllmarke {name}: {aus}")


def fall_freigabe():
    """Zum echten Chip führt nur der frische Freigabe-Bau, und den gibt es nicht, solange eine Messung fehlt."""
    ab, gerufen = m.abbild, []
    echt = ab.subprocess, ab.pins.fehlende, ab.pins.pruefe
    ab.subprocess = argparse.Namespace(run=lambda *a, **k: gerufen.append(a) or argparse.Namespace(returncode=1, stdout="", stderr="x"))
    try:
        ab.pins.fehlende = lambda _: ["H1"]
        ablehnung("Messung fehlt", ab.freigabe, "fehlen in firmware/original/hal/pins.def")
        ab.pins.fehlende, ab.pins.pruefe = lambda _: [], lambda _: ["Fehler in der Liste"]
        ablehnung("Liste falsch", ab.freigabe, "Fehler in der Liste")
        wahr(not gerufen, "Bau trotz fehlender Messung")
        ab.pins.pruefe = lambda _: []
        ablehnung("Bau scheitert", ab.freigabe, "gescheitert")  # ein alter Bau zählt nicht
    finally:
        ab.subprocess, ab.pins.fehlende, ab.pins.pruefe = echt


def fall_schutzprobe():
    """Ohne gutes Ergebnis für genau diesen Chip beginnt nichts, nicht einmal die Verbindung."""
    werte = {"fprot": "FF", "eeprot": "87", "fclkdiv": "00"}
    schlecht = ({"ergebnis": "FPROT_BLEIBT"}, {"ergebnis": "KEIN_ERGEBNIS", "nach_einschalten": None}, {"uuid": "1122334455667789"}, {"trocken": True},
                {"fprot": {"zu": "FF", "auf": "FF"}}, {"fprot": {"zu": "7F", "auf": "7F"}}, {"eeprot": {"zu": "87", "auf": "87"}}, {"eeprot": {"zu": "07", "auf": "07"}},
                {"nach_einschalten": None}, {"nach_einschalten": werte | {"fprot": "7F"}})
    for i, neu in enumerate((None, *schlecht)):
        if neu:
            schutzprobe(f"q{i}", neu=neu)
        ende, aus = lauf(f"q{i}", probe=False)
        wahr(ende == 4 and "Es wird nicht gelöscht" in aus and not (ORT / f"q{i}").exists(), f"Schutzprobe {neu}: {ende} {aus[-200:]}")
    schutzprobe("gut")
    schutzprobe("gut", "1122334455667789", {"ergebnis": "EEPROT_BLEIBT"})
    wahr(m.abbild.schutzprobe_chips(ORT / "gut.schutzprobe") == [UUID], "Liste der geprüften Chips")
    ende, aus = lauf("tr", uuid="1122334455667789")
    wahr(ende == 4 and "Taktabgleich" in aus and not (ORT / "tr").exists(), "Taktabgleich eines anderen Chips")


def fall_ablauf():
    ende, aus = lauf("a", "ansehen", uuid=None)
    b = bericht("a")
    wahr(ende == 0 and UUID in aus and "gesperrt" in aus and "FSEC FC  FPROT FF  EEPROT 87" in aus, f"ansehen: {aus}")
    wahr(b["schreibbefehle"] == b["starts"] == 0 and flash("a") == rocket(), "ansehen hat etwas verändert")
    ende, aus = lauf("a", "kontrolle")
    wahr(ende == 4 and "nie beschrieben" in aus, "kontrolle vor dem Schreiben")
    ende, aus = lauf("a")
    wahr(ende == 0 and "Byte für Byte" in aus, f"aufspielen: {aus[-600:]}")
    j = json.loads((ABBILD / hal.DATEIEN[2]).read_text())
    wahr(f"Version {j['version']}, Prüfsumme {j['crc']}" in aus, "zeigt nicht Version und Prüfsumme aus rocket.json")
    wahr(bericht("a")["alles"] == 1, "mehr als einmal gelöscht")
    richtig("a", "aufspielen")
    ende, aus = lauf("a", "kontrolle")
    wahr(ende == 0 and "nach dem Einschalten offen" in aus and bericht("a")["schreibbefehle"] <= 4, f"kontrolle: {aus[-300:]}")
    # Noch einmal aufspielen geht, der Chip trägt ja nur Eigenes
    ende, aus = lauf("a", stoerung=["still=1"])
    wahr(ende == 0, f"zweites Mal: {aus[-300:]}")
    richtig("a", "zweites Mal")
    # Scheitert ein neuer Versuch vor dem Löschen, bleibt auch die Ablage beim alten Stand: „kontrolle“ vergleicht damit
    datei = ORT / f"a.loeschen/{UUID}/soll_flash.bin"
    alt = datei.read_bytes()
    datei.write_bytes(b"alter Stand")
    ende, aus = lauf("a", stoerung=["spannung=275"])
    wahr(ende != 0 and "unverändert" in aus and datei.read_bytes() == b"alter Stand", f"Ablage geändert, obwohl nichts gelöscht wurde: {aus[-300:]}")
    datei.write_bytes(alt)
    # Ein früheres Schreiben blieb unfertig und der Schutz lässt sich jetzt nicht aufheben: Nur Aus- und Einschalten hilft
    stand = ORT / f"a.loeschen/{UUID}/stand.json"
    alt = stand.read_text()
    stand.write_text(json.dumps(json.loads(alt) | {"fertig": False}))
    ende, aus = lauf("a", stoerung=["geschuetzt=1"])
    wahr(ende != 0 and "mindestens zehnmal" in aus and "stecken lassen und denselben" not in aus, f"geschützt nach Abbruch: {aus[-600:]}")
    stand.write_text(json.dumps(json.loads(alt) | {"fertig": False}))
    ende, aus = lauf("a", stoerung=["spannung=275"])
    wahr(ende != 0 and "Drähte" in aus and "stecken lassen und denselben" not in aus, f"Spannung nach Abbruch: {aus[-600:]}")
    stand.write_text(alt)
    # Die Platte ist voll: Nichts wird gelöscht, und der alte Stand gilt weiter
    echt = m.Lauf.ablegen
    for dauernd in (False, True):  # einmal, und so, dass auch das Zurücklegen scheitert
        voll = [True]

        def ablegen(selbst, name, inhalt):
            if name == "soll_eeprom.bin" and voll:
                if not dauernd:
                    voll.clear()
                raise OSError("Platte voll")
            echt(selbst, name, inhalt)
        m.Lauf.ablegen = ablegen
        try:
            ende, aus = lauf("a")
        finally:
            m.Lauf.ablegen = echt
        wahr(ende != 0 and "unverändert" in aus and "KEIN VOLLSTÄNDIGES" not in aus and bericht("a")["starts"] == 0 and json.loads(stand.read_text())["fertig"], f"Platte voll, dauernd {dauernd}: {aus[-600:]}")
        stand.write_text(alt)


def fall_usb():
    for s in (["usb=1"], ["usb=1", "still=1", "phase=3"]):
        chip = "u" + str(len(s))
        ende, aus = lauf(chip, stoerung=s)
        wahr(ende == 0 and bericht(chip)["alles"] == 1, f"{s}: {aus[-400:]}")
        richtig(chip, str(s))


def fall_sperren():
    """Alles, was vor dem Löschen aufhören muss: Der Chip bleibt, wie er war."""
    faelle = (
        ("falscher Satz", {"eingabe": lambda _: "ja"}, "Nicht bestätigt"),
        ("ähnlicher Satz", {"eingabe": lambda _: f"Ich überschreibe den Chip {UUID[-4:]} mit meinem eigenen Programm."}, "Nicht bestätigt"),
        ("falsche Nummer", {"uuid": "AA22334455667788"}, "Falscher Chip"),
        ("anderer Chip", {"stoerung": ["fremd=1"]}, "Falscher Chip"),
        ("Leser auf dem ESP", {"stoerung": ["leser=1"]}, "nicht der Löscher"),
        ("ohne Brücke", {"stoerung": ["ohne_bruecke=1"]}, "Keine sichere Verbindung"),
        ("zu wenig Spannung", {"stoerung": ["spannung=275"]}, "zu wenig Spannung"),
        ("geschützt", {"stoerung": ["geschuetzt=1"]}, "der Chip ist unverändert"),
    )
    for i, (was, wie, text) in enumerate(faelle):
        chip = f"s{i}"
        ende, aus = lauf(chip, **wie)
        b = bericht(chip)
        erwartet = bytearray(rocket())
        if was == "geschützt":
            erwartet[0x7F7C] = 0x7F
        wahr(ende in (3, 4) and text in aus, f"{was}: {aus[-300:]}")
        wahr(not (ORT / f"{chip}.loeschen/{UUID}/stand.json").exists(), f"{was}: gilt als beschrieben")
        wahr(b["starts"] == 0 and flash(chip) == erwartet and "KEIN VOLLSTÄNDIGES" not in aus, f"{was}: Chip verändert")
    # Ein offener Chip, den nicht dieses Werkzeug geöffnet hat, ist lesbar und wird nicht gelöscht
    offen = bytearray(rocket())
    offen[0x7F7F] = 0xFE
    (ORT / "o").write_bytes(offen + bytes(256) + bytes(8192 + 128))
    ende, aus = lauf("o")
    wahr(ende == 4 and "auslesen und sichern" in aus and flash("o") == offen and bericht("o")["starts"] == 0, f"offener Chip: {aus[-300:]}")
    # Offen, aber mit unserer Software (der ESP32-S3 hat sie aufgespielt) oder ohne Resetvektor (dort abgebrochen): Rettung muss gehen
    halb = bytearray(offen)
    halb[0x7FFE:] = b"\xff\xff"
    for name, inhalt in (("unseres", SOLL), ("halb", halb)):
        (ORT / name).write_bytes(bytes(inhalt) + bytes(256) + bytes(8192 + 128))
        ende, aus = lauf(name)
        wahr(ende == 0, f"Rettung ohne Ablage, {name}: {aus[-300:]}")
        richtig(name, f"Rettung ohne Ablage, {name}")


def fall_esp():
    for n, p in ((1, 1), (2, 1), (30, 0), (4000, 2)):
        chip = f"e{n}"
        ende, aus = lauf(chip, stoerung=[f"esp_start={n}", f"esp_phase={p}"])
        wahr(ende == 0 and bericht(chip)["neustarts"] == 1, f"ESP-Neustart bei {n}: {aus[-400:]}")
        richtig(chip, f"ESP-Neustart bei {n}")
    for s in (["prog_fehler=40"], ["loesch_fehler=1"], ["prog_still=3000"]):
        chip = "f" + s[0][:6]
        ende, aus = lauf(chip, stoerung=s)
        wahr(ende == 0, f"{s}: {aus[-400:]}")
        richtig(chip, str(s))


def fall_strom():
    for n, p in ((1, 1), (2, 1), (700, 1), (4000, 2)):
        chip = f"p{n}"
        ende, aus = lauf(chip, stoerung=[f"strom_start={n}", f"strom_phase={p}"])
        wahr(ende in (3, 4) and "KEIN VOLLSTÄNDIGES PROGRAMM" in aus and "ans Netz" in aus, f"Strom weg bei {n}: {aus[-400:]}")
        wahr(flash(chip) != SOLL, f"Strom weg bei {n}: trotzdem fertig")
        ende, aus = lauf(chip, "kontrolle")
        wahr(ende == 3 and "unfertig" in aus, f"kontrolle nach Stromausfall: {aus}")
        if n == 700:  # Ablage beschädigt: Dann zählt sie nicht, es wird neu gebaut
            datei = ORT / f"{chip}.loeschen/{UUID}/soll_flash.bin"
            heil = datei.read_bytes()
            datei.write_bytes(bytes([heil[0] ^ 1]) + heil[1:])
            ende, aus = lauf(chip, bau=ORT / "gibtsnicht")
            wahr(ende == 4 and "abgelehnt" in aus, f"beschädigte Ablage benutzt: {aus[-300:]}")
            datei.write_bytes(heil)
        ende, aus = lauf(chip, bau=ORT / "gibtsnicht")  # der Wiederanlauf braucht keinen neuen Bau
        wahr(ende == 0 and "demselben Abbild" in aus, f"zweiter Anlauf nach {n}: {aus[-400:]}")
        richtig(chip, f"zweiter Anlauf nach {n}")
        ende, aus = lauf(chip, "kontrolle")
        wahr(ende == 0, f"kontrolle nach dem zweiten Anlauf: {aus}")


def fall_scheitert():
    ende, aus = lauf("r", stoerung=["reset_start=5"])
    wahr(ende == 3 and "neu einsteigen" in aus and "nicht mehr im Hintergrundmodus" in aus and "Durchgang 2" not in aus
         and "stecken lassen und denselben" not in aus, f"Reset unter Spannung: {aus[-500:]}")
    ende, aus = lauf("n", stoerung=["sperre_bleibt=1"])
    wahr(ende == 3 and "In 5 Durchgängen nicht gelungen" in aus and "KEIN VOLLSTÄNDIGES" in aus and "Byte für Byte" not in aus, f"bleibt gesperrt: {aus[-500:]}")
    wahr("USB abziehen, erst danach" not in aus, "rät zum Abziehen, obwohl der Chip unfertig ist")

    class Verdreht:
        """Beim Zurücklesen kippt ein Bit: Es darf nie „gut“ heißen."""

        def __init__(self, echt):
            self.echt, self.crc = echt, m.leser.crc

        def senden(self, d):
            self.echt.senden(d)

        def zeile(self, bis):
            z = self.echt.zeile(bis)
            if z and " daten=" in z:
                text = z.rpartition("*")[0]
                text = text[:-1] + ("0" if text[-1] != "0" else "1")
                z = f"{text}*{self.crc(text)}"
            return z

        def zu(self):
            self.echt.zu()

    ende, aus = lauf("v", weg=Verdreht)
    wahr(ende == 3 and "Zurückgelesen steht etwas anderes" in aus, f"Zurücklesen: {aus[-300:]}")


def terminal(*args):
    """Das Skript wie von Hand in einem Terminal. Eingaben gibt es keine."""
    pid, fd = pty.fork()
    if pid == 0:
        os.execv(sys.executable, [sys.executable, str(TEST.parent / "bdm_loeschen.py"), *args])
    aus = b""
    with contextlib.suppress(OSError):
        while t := os.read(fd, 4096):
            aus += t
    return os.waitstatus_to_exitcode(os.waitpid(pid, 0)[1]), aus.decode()


def fall_terminal():
    skript = str(TEST.parent / "bdm_loeschen.py")
    r = subprocess.run([sys.executable, skript, "aufspielen", UUID, str(ABBILD), "--trocken", str(ORT / "t")], stdin=subprocess.DEVNULL, capture_output=True, text=True)
    wahr(r.returncode == 4 and "nur von Hand" in r.stdout and not (ORT / "t").exists(), "ohne Terminal")
    for args, text in ((["aufspielen", UUID, str(ABBILD)], "nur der Freigabe-Bau"), (["aufspielen"], "CHIPNUMMER fehlt"), (["aufspielen", "1234"], "CHIPNUMMER fehlt"),
                       (["ansehen", "x"], "zu viele"), (["aufspielen", UUID, "--trock", "x"], "unrecognized"), (["ansehen", "--stoerung", "usb=1"], "nur mit")):
        ende, aus = terminal(*args)
        wahr(ende == 2 and text in aus, f"{args}: {ende} {aus[-200:]}")


FAELLE = {n[5:]: f for n, f in list(globals().items()) if n.startswith("fall_")}
gewaehlt = [x for x in sys.argv[1:] if x != "-1"] or list(FAELLE)
try:
    vorbereiten()
    for name in gewaehlt:
        vorher = len(fehler)
        FAELLE[name]()
        print(f"{'gut' if len(fehler) == vorher else 'ROT'}  Skript, {name}", flush=True)
finally:
    shutil.rmtree(ORT, ignore_errors=True)
print(f"Skript: {geprueft} Prüfungen, {len(fehler)} Fehler")
sys.exit(bool(fehler))
