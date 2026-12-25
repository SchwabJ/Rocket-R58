"""Uhr wie n_uhr.c: Quelle und Zone (Regeln uhr.quelle, uhr.zone), GET/POST /api/v1/uhr. Die Zonen stehen nur in n_uhr.c und
werden dort gelesen. Gestellt wird nur die Uhr dieser Seite (Versatz), das Modell läuft in seiner Zeit weiter."""
import re
from datetime import datetime
from pathlib import Path
from zoneinfo import ZoneInfo

QUELLE = Path(__file__).resolve().parents[2] / "firmware/n/components/n_kern/src/n_uhr.c"
_C = QUELLE.read_text(encoding="utf-8")
_TABELLE = _C[_C.index("} ZONEN[] = {"):_C.index("#define N_ZONEN")]
# je Eintrag {"posix", "Name Name " "Name"}: erst die Texte aneinanderhängen wie der Compiler
ZONEN = {n for e in re.findall(r'\{"[^"]+",\s*((?:"[^"]*"\s*)+)\}', _TABELLE) for n in "".join(re.findall(r'"([^"]*)"', e)).split()}
LANG = dict(re.findall(r'\{"(America/[^"]+)", "(America/[^"]+)"\}', _C))
GUELTIG_AB_MS = 1_735_689_600_000   # 1.1.2025 (NSP_UHR_AB_MS)


def zone(name):
    """Kurzform zum Speichern oder None (unbekannt)."""
    if not isinstance(name, str):
        return None
    name = LANG.get(name, name)
    return name if name in ZONEN else None


class Uhr:
    def __init__(self):
        self.versatz_ms = 0

    def stand(self, regeln: dict, ms: int) -> dict:
        ms += self.versatz_ms
        ok = ms >= GUELTIG_AB_MS
        z = regeln.get("uhr.zone", "Europe/Berlin")
        zeit = datetime.fromtimestamp(ms / 1000, ZoneInfo(z)).strftime("%Y-%m-%dT%H:%M") if ok else None
        return {"quelle": regeln.get("uhr.quelle", "internet"), "zone": z, "gueltig": ok, "zeit": zeit}

    def quelle(self, q: str) -> None:
        if q == "internet":
            self.versatz_ms = 0   # sofort wieder die Zeit aus dem Netz

    def post(self, regeln: dict, ms: int, koerper) -> tuple[int, dict]:
        k = koerper if isinstance(koerper, dict) else {}
        nein = lambda status, text, code: (status, {"fehler": text, "code": code})
        if ("zeit" in k) == ("ms" in k):
            return nein(400, "Entweder „zeit“ oder „ms“ angeben", "ungueltig")
        manuell, gueltig = regeln.get("uhr.quelle") == "manuell", ms + self.versatz_ms >= GUELTIG_AB_MS
        if (manuell or gueltig) if "ms" in k else not (manuell or not gueltig):
            return nein(409, "Die Uhr kommt aus dem Internet", "quelle")
        z = ZoneInfo(regeln.get("uhr.zone", "Europe/Berlin"))
        neu = None
        if "ms" in k:
            if isinstance(k["ms"], (int, float)) and not isinstance(k["ms"], bool) and 0 < k["ms"] < 3e12:
                neu = int(k["ms"])
        elif isinstance(k["zeit"], str) and re.fullmatch(r"\d{4}-\d\d-\d\dT\d\d:\d\d", k["zeit"]):
            try:
                neu = int(datetime.fromisoformat(k["zeit"]).replace(tzinfo=z).timestamp() * 1000)
            except ValueError:
                pass
        if neu is None or not 2026 <= datetime.fromtimestamp(neu / 1000, z).year <= 2037:
            return nein(400, "Ungültige Zeit (2026 bis 2037)", "ungueltig")
        self.versatz_ms = neu - ms
        return 200, self.stand(regeln, ms)
