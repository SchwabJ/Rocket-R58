"""Matter in N: Kopplungsdaten, manueller Kopplungscode, QR-Nutzlast, Endpunkte, Controller.

Referenzlogik für die spätere Firmware von N (esp-matter). Nur Standardbibliothek (Python 3.9).

Kodierung nach der Matter-Spezifikation (Core, Kapitel 5.1 Onboarding Payload). Die Feldlängen
stimmen mit connectedhomeip `src/setup_payload/SetupPayload.h` überein:

  QR-Nutzlast „MT:…“: 88 Bit, ab dem niederwertigsten Bit gepackt, dann Base38
    Version 3 · Vendor-ID 16 · Product-ID 16 · Kopplungsablauf 2 · Entdeckung 8 ·
    Discriminator 12 · Passcode 27 · Auffüllung 4
  Base38: je 3 Byte (Little Endian) → 5 Zeichen, Rest 2 Byte → 4, 1 Byte → 2; niederwertigstes
    Zeichen zuerst; Alphabet 0–9, A–Z, „-“, „.“
  Manueller Code (11 Stellen): Stück 1 (1 Ziffer) = VID/PID-Bit << 2 | obere 2 Bit des kurzen
    Discriminators; Stück 2 (5 Ziffern) = untere 2 Bit des kurzen Discriminators << 14 | Passcode
    Bit 0–13; Stück 3 (4 Ziffern) = Passcode Bit 14–26; dann Verhoeff-Prüfziffer.
    Der kurze Discriminator sind die oberen 4 der 12 Bit.

Die Regel „Endpunkt aktiv/wartet“ steht im Kopf von protokoll/protokoll.yaml.
"""
from __future__ import annotations

import absichten as absichten_mod
from vertrag import VERWERTBAR

BASE38 = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-."

# Feste DEMO-Kopplungsdaten des Simulators. Bewusst NICHT die SDK-Testwerte 3840/20202021
# (die nutzen u. a. alle Arduino-Beispiele). Ein echtes Gerät bekommt
# eigene Werte in der Werkspartition, nie diese.
DEMO_DISKRIMINATOR = 0xA58        # 2648
DEMO_PASSCODE = 41957258
MUEHLE = 12                       # N_MATTER_MUEHLE: hinter dem Sammelpunkt 11, nur mit eingerichteter Steckdose, die nicht selbst Matter kann
MAX_CONTROLLER = 5                # CONFIG_MAX_FABRICS (esp-matter, arduino-esp32 3.3.12: 5)

# Passcodes, die die Spezifikation verbietet (zu leicht zu erraten)
UNGUELTIGE_PASSCODES = frozenset([0, 11111111, 22222222, 33333333, 44444444, 55555555, 66666666,
                                  77777777, 88888888, 99999999, 12345678, 87654321])
PASSCODE_MAX = 99999998

ENTDECKUNG_BITS = {"softap": 1 << 0, "ble": 1 << 1, "netzwerk": 1 << 2}

# Verhoeff: Multiplikation in der Diedergruppe D5, Permutation, Inverse
_D = [
    [0, 1, 2, 3, 4, 5, 6, 7, 8, 9],
    [1, 2, 3, 4, 0, 6, 7, 8, 9, 5],
    [2, 3, 4, 0, 1, 7, 8, 9, 5, 6],
    [3, 4, 0, 1, 2, 8, 9, 5, 6, 7],
    [4, 0, 1, 2, 3, 9, 5, 6, 7, 8],
    [5, 9, 8, 7, 6, 0, 4, 3, 2, 1],
    [6, 5, 9, 8, 7, 1, 0, 4, 3, 2],
    [7, 6, 5, 9, 8, 2, 1, 0, 4, 3],
    [8, 7, 6, 5, 9, 3, 2, 1, 0, 4],
    [9, 8, 7, 6, 5, 4, 3, 2, 1, 0],
]
_P = [
    [0, 1, 2, 3, 4, 5, 6, 7, 8, 9],
    [1, 5, 7, 6, 2, 8, 3, 0, 9, 4],
    [5, 8, 0, 3, 7, 9, 6, 1, 4, 2],
    [8, 9, 1, 6, 0, 4, 3, 5, 2, 7],
    [9, 4, 5, 3, 1, 2, 6, 8, 7, 0],
    [4, 2, 8, 6, 5, 7, 3, 9, 0, 1],
    [2, 7, 9, 3, 8, 0, 6, 4, 1, 5],
    [7, 0, 4, 6, 9, 1, 3, 2, 5, 8],
]
_INV = [0, 4, 3, 2, 1, 5, 6, 7, 8, 9]

# Felder der QR-Nutzlast in Packreihenfolge (Name, Bits)
QR_FELDER = (("version", 3), ("vendor_id", 16), ("product_id", 16), ("ablauf", 2),
             ("entdeckung", 8), ("diskriminator", 12), ("passcode", 27), ("auffuellung", 4))


# ====================================================================== Kodierung
def verhoeff_pruefziffer(ziffern: str) -> str:
    c = 0
    for i, z in enumerate(reversed(ziffern)):
        c = _D[c][_P[(i + 1) % 8][int(z)]]
    return str(_INV[c])


def verhoeff_gueltig(ziffern_mit_pruefziffer: str) -> bool:
    c = 0
    for i, z in enumerate(reversed(ziffern_mit_pruefziffer)):
        c = _D[c][_P[i % 8][int(z)]]
    return c == 0


def passcode_gueltig(p) -> bool:
    return isinstance(p, int) and not isinstance(p, bool) and 1 <= p <= PASSCODE_MAX and p not in UNGUELTIGE_PASSCODES


def diskriminator_gueltig(d) -> bool:
    return isinstance(d, int) and not isinstance(d, bool) and 0 <= d <= 0xFFF


def _pruefen(diskriminator: int, passcode: int) -> None:
    if not diskriminator_gueltig(diskriminator):
        raise ValueError("Discriminator muss 0…4095 (12 Bit) sein")
    if not passcode_gueltig(passcode):
        raise ValueError("Passcode ungültig (1…99999998, nicht 11111111, 12345678 usw.)")


def manueller_code(diskriminator: int, passcode: int, vendor_id: int | None = None,
                   product_id: int | None = None) -> str:
    """11-stelliger Kopplungscode; mit vendor_id und product_id die 21-stellige Form."""
    _pruefen(diskriminator, passcode)
    kurz = (diskriminator >> 8) & 0xF
    lang = vendor_id is not None
    if lang and product_id is None:
        raise ValueError("21-stelliger Code braucht vendor_id und product_id")
    s1 = ((1 if lang else 0) << 2) | (kurz >> 2)
    s2 = ((kurz & 0x3) << 14) | (passcode & 0x3FFF)
    s3 = passcode >> 14
    text = f"{s1}{s2:05d}{s3:04d}"
    if lang:
        text += f"{vendor_id:05d}{product_id:05d}"
    return text + verhoeff_pruefziffer(text)


def manueller_code_lesbar(code: str) -> str:
    """Gruppiert wie in den Home-Apps: 11 Stellen 4-3-4, 21 Stellen 4-3-4-5-5."""
    if len(code) == 11:
        return f"{code[:4]}-{code[4:7]}-{code[7:]}"
    if len(code) == 21:
        return f"{code[:4]}-{code[4:7]}-{code[7:11]}-{code[11:16]}-{code[16:]}"
    return code


def base38(daten: bytes) -> str:
    aus = []
    for i in range(0, len(daten), 3):
        teil = daten[i:i + 3]
        v = int.from_bytes(teil, "little")
        for _ in range({1: 2, 2: 4, 3: 5}[len(teil)]):
            aus.append(BASE38[v % 38])
            v //= 38
    return "".join(aus)


def base38_lesen(text: str) -> bytes:
    aus = bytearray()
    i = 0
    while i < len(text):
        n = min(5, len(text) - i)
        if n not in (2, 4, 5):
            raise ValueError("Base38: unvollständiges Stück")
        v = 0
        for z in reversed(text[i:i + n]):
            k = BASE38.find(z)
            if k < 0:
                raise ValueError(f"Base38: Zeichen „{z}“ ungültig")
            v = v * 38 + k
        nbytes = {2: 1, 4: 2, 5: 3}[n]
        if v >= 1 << (8 * nbytes):
            raise ValueError("Base38: Wert zu groß")
        aus += v.to_bytes(nbytes, "little")
        i += n
    return bytes(aus)


def qr_nutzlast(vendor_id: int, product_id: int, diskriminator: int, passcode: int,
                entdeckung: int = ENTDECKUNG_BITS["ble"], ablauf: int = 0, version: int = 0) -> str:
    """„MT:…“ für den QR-Code (Standardablauf: Gerät ist nach dem Einschalten kopplungsbereit)."""
    _pruefen(diskriminator, passcode)
    werte = {"version": version, "vendor_id": vendor_id, "product_id": product_id, "ablauf": ablauf,
             "entdeckung": entdeckung, "diskriminator": diskriminator, "passcode": passcode, "auffuellung": 0}
    zahl, pos = 0, 0
    for name, bits in QR_FELDER:
        x = werte[name]
        if not 0 <= x < (1 << bits):
            raise ValueError(f"{name} passt nicht in {bits} Bit")
        zahl |= x << pos
        pos += bits
    return "MT:" + base38(zahl.to_bytes(pos // 8, "little"))


def qr_lesen(text: str) -> dict:
    """Gegenstück zu qr_nutzlast (für Tests und die Analyse)."""
    if not text.startswith("MT:"):
        raise ValueError("Präfix MT: fehlt")
    daten = base38_lesen(text[3:])
    if len(daten) != 11:
        raise ValueError("Nutzlast muss 11 Byte haben (ohne Zusatzdaten)")
    zahl = int.from_bytes(daten, "little")
    aus, pos = {}, 0
    for name, bits in QR_FELDER:
        aus[name] = (zahl >> pos) & ((1 << bits) - 1)
        pos += bits
    return aus


# ====================================================================== Zustand in N
SIM_CONTROLLER = ["Apple Home", "Google Home", "Home Assistant", "SmartThings", "Alexa"]

# Herstellernummern der Steuerungen (CSA Distributed Compliance Ledger, on.dcl.csa-iot.org/dcl/vendorinfo/vendors)
STEUERUNGEN = {0x1349: "Apple Home", 0x1384: "iCloud-Schlüsselbund", 0x6006: "Google Home", 0x1217: "Amazon Alexa",
               0x110A: "Samsung SmartThings", 0x134B: "Home Assistant"}


def controller_name(c: dict) -> str:
    """Name einer Steuerung für die Oberflächen: Label, sonst Firma nach Herstellernummer, sonst die Nummer."""
    return c.get("label") or STEUERUNGEN.get(c.get("vendor_id")) or f"Controller {c['fabric_index']}"


WERT_HINWEIS = {"offen": "noch unbekannt", "hypothese": "noch nicht belegt"}


class Matter:
    """Matter-Teil von N: Kopplung, Controller (Fabrics), Endpunkte nach dem Vertrag."""

    def __init__(self, vertrag, diskriminator: int = DEMO_DISKRIMINATOR, passcode: int = DEMO_PASSCODE,
                 demo_kopplungsdaten: bool = True):
        _pruefen(diskriminator, passcode)
        self.v = vertrag
        self.d = vertrag.daten.get("matter")      # None, wenn der Vertrag keinen Matter-Abschnitt hat
        self.diskriminator = diskriminator
        self.passcode = passcode
        self.demo_kopplungsdaten = demo_kopplungsdaten
        self.controller: list[dict] = []
        self.naechster_fabric = 1

    @property
    def vorhanden(self) -> bool:
        return self.d is not None

    @property
    def gekoppelt(self) -> bool:
        return bool(self.controller)

    def kurz(self) -> dict:
        """Block `matter` im Zustand (§2): klein, für Display und Kopfzeilen."""
        return {"gekoppelt": self.gekoppelt, "controller": len(self.controller)}

    def endpunkt(self, eid: int) -> dict | None:
        for e in (self.d or {}).get("endpunkte", []):
            if e["id"] == eid:
                return e
        return None

    # ------------------------------------------------------------ Codes
    def kopplung(self) -> dict:
        g = self.d["geraet"]
        bits = g.get("entdeckung_bits")
        if bits is None:
            bits = sum(ENTDECKUNG_BITS[x] for x in g.get("entdeckung", ["ble"]))
        manuell = manueller_code(self.diskriminator, self.passcode)
        return {"manuell": manuell, "manuell_lesbar": manueller_code_lesbar(manuell),
                "qr": qr_nutzlast(g["vendor_id"], g["product_id"], self.diskriminator, self.passcode, bits),
                "diskriminator": self.diskriminator, "passcode": self.passcode,
                "entdeckung": list(g.get("entdeckung", [])), "demo": self.demo_kopplungsdaten}

    # ------------------------------------------------------------ Controller
    def koppeln_simulieren(self, ms: int, label: str | None = None) -> dict:
        if len(self.controller) >= MAX_CONTROLLER:
            raise ValueError(f"höchstens {MAX_CONTROLLER} Steuerungen")
        if not label:
            frei = [n for n in SIM_CONTROLLER if n not in {c["label"] for c in self.controller}]
            label = frei[0] if frei else f"Steuerung {self.naechster_fabric}"
        c = {"fabric_index": self.naechster_fabric, "label": str(label)[:32], "vendor_id": None, "seit_ms": ms}
        self.naechster_fabric += 1
        self.controller.append(c)
        return c

    def zuruecksetzen(self) -> int:
        """Alle Fabrics entfernen. Danach ist das Gerät wieder kopplungsbereit (echter N: Factory-Reset
        der Matter-Daten, WLAN und Einstellungen bleiben)."""
        n = len(self.controller)
        self.controller = []
        return n

    # ------------------------------------------------------------ Endpunkte
    def _wert_grund(self, wid: str, status: str | None) -> str:
        label = self.v.wert.get(wid, {}).get("label", wid)
        if status == "geplant":
            return f"{label}: {self.v.wert.get(wid, {}).get('hinweis') or 'kommt später'}"
        return f"{label}: {WERT_HINWEIS.get(status, 'Status ' + str(status))}"

    def lage(self, e: dict, stufe: str, werte: dict) -> tuple[bool, str | None]:
        """Regel aktiv/wartet (Kopf von protokoll.yaml): geplant, Status des Werts,
        bei ein_aus die Absichten grundsätzlich (§7 Quelle und Weg, Quelle matter). Keine Stufen-Sperre."""
        if e.get("geplant"):
            return False, "geplant" + (f": {e['text']}" if e.get("text") else "")
        status = (werte.get(e["wert"]) or {}).get("status")
        if status not in VERWERTBAR:
            return False, self._wert_grund(e["wert"], status)
        if e["typ"] == "ein_aus":
            for richtung in ("ein", "aus"):
                art = e[richtung]["absicht"]
                ok, grund = absichten_mod.grundsaetzlich(self.v, art, "matter", stufe)
                if not ok:
                    label = self.v.absicht.get(art, {}).get("label", art)
                    return False, f"{label}: {grund}"
        return True, None

    @staticmethod
    def matter_wert(e: dict, wert):
        """Wert, wie ihn der Endpunkt in Matter meldet: Temperatur in 0,01 °C, Energiesensor Leistung in mW, sonst bool.
        Die Gesamtenergie (mWh) des Energiesensors führt nur die Firmware (n_diag.c, Zähler über Neustarts, Quelle ist der
        Regelrechner); der Simulator hat dafür keine Quelle."""
        if wert is None:
            return None
        if e["typ"] == "temperatursensor":
            return int(round(float(wert) * 100))
        if e["typ"] == "energiesensor":
            return int(round(float(wert) * 1000))
        return wert == e.get("gleich", True)

    def endpunkte(self, stufe: str, werte: dict, befehl_pruefen) -> list:
        """Alle Endpunkte mit aktuellem Wert, aktiv/wartet und Grund.
        befehl_pruefen(art) → (verfügbar, Grund) für Quelle matter in der Lage im Moment (§7 komplett)."""
        aus = []
        typen = self.d.get("typen", {})
        for e in self.d.get("endpunkte", []):
            w = werte.get(e["wert"]) or {}
            status = w.get("status")
            wert = w.get("wert") if status in VERWERTBAR else None
            aktiv, grund = self.lage(e, stufe, werte)
            t = typen.get(e["typ"], {})
            x = {"id": e["id"], "name": e["name"], "typ": e["typ"], "stufe": e["stufe"], "geplant": e.get("geplant", False),
                 "geraetetyp": t.get("geraetetyp_hex"), "geraetetyp_name": t.get("geraetetyp_name"),
                 "cluster": t.get("cluster_hex"), "cluster_name": t.get("cluster_name"), "attribut": t.get("attribut"),
                 "wert_id": e["wert"], "wert_status": status, "wert": wert,
                 "einheit": self.v.wert.get(e["wert"], {}).get("einheit"),
                 "matter_wert": self.matter_wert(e, wert),
                 "zustand": "aktiv" if aktiv else "wartet", "grund": grund, "text": e.get("text")}
            if e["typ"] not in ("temperatursensor", "energiesensor"):
                x["gleich"] = e.get("gleich")
            if e["typ"] == "ein_aus" and not e.get("geplant"):
                x["befehle"] = {}
                for richtung in ("ein", "aus"):
                    art = e[richtung]["absicht"]
                    ok, g = befehl_pruefen(art)
                    x["befehle"][richtung] = {"absicht": art, "wert": e[richtung].get("wert"), "verfuegbar": ok, "grund": g}
            aus.append(x)
        return aus

    def muehle(self, m: dict) -> list:
        """Endpunkt „Mühle“ aus dem Stand der Steckdose (muehle.py), wie n_matter.c."""
        if not m["eingerichtet"] or m["typ"] == "matter":      # eine Matter-Steckdose hängt schon selbst in Apple Home
            return []
        t, da = self.d.get("typen", {}).get("ein_aus", {}), m["erreichbar"]
        return [{"id": MUEHLE, "name": "Mühle", "typ": "ein_aus", "stufe": None, "geplant": False,
                 "geraetetyp": t.get("geraetetyp_hex"), "geraetetyp_name": t.get("geraetetyp_name"),
                 "cluster": t.get("cluster_hex"), "cluster_name": t.get("cluster_name"), "attribut": t.get("attribut"),
                 "wert_id": "muehle", "wert_status": "belegt", "wert": m["an"], "matter_wert": m["an"], "einheit": None,
                 "zustand": "aktiv" if da else "wartet", "grund": None if da else "antwortet nicht", "text": None, "gleich": True}]

    def info(self, stufe: str, werte: dict, befehl_pruefen, simulator: bool = True, muehle: dict | None = None) -> dict:
        """Antwort für GET /api/v1/matter."""
        return {"stand": self.d.get("stand"), "simulator": simulator,
                "gekoppelt": self.gekoppelt, "kopplungsbereit": not self.gekoppelt,
                "controller_anzahl": len(self.controller), "max_controller": MAX_CONTROLLER,
                "geraet": self.d["geraet"], "kopplung": self.kopplung(),
                "controller": [dict(c, name=controller_name(c)) for c in self.controller],
                "endpunkte": self.endpunkte(stufe, werte, befehl_pruefen) + (self.muehle(muehle) if muehle else [])}
