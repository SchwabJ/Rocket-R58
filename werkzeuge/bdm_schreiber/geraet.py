"""Was der Löscher (../bdm_loescher) vom Schreiber braucht: Meldungen, Stand auf der Platte und das Host-Programm mit
nachgebildetem Chip. Der Schreibbefehl selbst steckt im C-Kern (kern/)."""
import fcntl
import json
import os
import pathlib
import sys

HIER = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HIER.parent / "bdm_leser"))
import bdm_lesen as leser  # noqa: E402
from bdm_lesen import Abbruch  # noqa: E402

MELDUNG = {
    **leser.MELDUNG,
    "LEITUNG": "Die Verbindung zum Chip ist gestört.",
    "KENNUNG": "Die Chipnummer passt nicht.",
    "TAKT": "Der Teiler für den Flash-Takt ließ sich nicht einstellen.",
    "SCHUTZ": "Der Flash ist gegen Schreiben geschützt, und der Schutz lässt sich nicht aufheben.",
    "RUECKLESEN": "Der Chip zeigt einen anderen Befehl, als gesendet wurde. Nicht gestartet.",
    "ZWEIFEL": "Unklar, ob ein Befehl angekommen ist.",
    "FLASHFEHLER": "Der Chip meldet einen Fehler beim Löschen oder Programmieren.",
    "HAENGT": "Der Chip wird mit einem Befehl nicht fertig.",
    "VERGLEICH": "Zurückgelesen steht etwas anderes im Speicher.",
    "NEUSTART": "Der Zero hat zwischendurch neu gestartet.",
    "ZUSTAND": "Der Schreiber oder der Chip ist dafür gerade nicht bereit.",
}


class StromWeg(Abbruch):
    """Der Zero ist nicht mehr da, und mit ihm die Versorgung des Chips."""


class Stand:
    """Was auf dem Chip steht und was gerade geschrieben wird. Wird vor jedem Schritt sicher abgelegt."""

    def __init__(self, ordner, trocken=False):
        self.trocken = trocken
        self.datei = ordner / "stand.json"
        self.d = json.loads(self.datei.read_text()) if self.datei.exists() else None

    def speichern(self, **neu):
        self.d = {**(self.d or {}), **neu}
        weg = self.datei.with_suffix(".neu")
        with open(weg, "w") as f:
            json.dump(self.d, f)
            f.flush()
            if not self.trocken:  # bis auf die Platte, nicht nur in ihren Zwischenspeicher
                fcntl.fcntl(f.fileno(), fcntl.F_FULLFSYNC)
        os.replace(weg, self.datei)

    @property
    def unfertig(self):
        return bool(self.d) and not self.d.get("fertig", True)


class Trocken(leser.Trocken):
    """Ein Host-Programm mit nachgebildetem Chip. Der Erbe startet es und legt es in self.p ab."""

    def zeile(self, bis):
        try:
            return super().zeile(bis)
        except Abbruch:
            raise StromWeg("Der nachgebildete Chip hat keinen Strom mehr.") from None

    def zu(self):
        try:
            self.p.stdin.close()
        except OSError:
            pass
        if self.p.wait(20) == 70:
            raise Abbruch("Der nachgebildete Chip hat einen Verstoß gesehen.")
