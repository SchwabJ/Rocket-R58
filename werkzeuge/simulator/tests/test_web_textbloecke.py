"""Keine Textblöcke auf den Seiten (Konzept §2 Grundsatz 6), statisch aus firmware/n/web gelesen.

Erklärungen, Fußnoten und Hilfesätze stehen nie sichtbar auf der Seite, sondern hinter dem Info-Symbol (ⓘ, ui.js `info`,
`mitInfo`, `kopfInfo` oder `export const info` eines Seitenmoduls für den Titel). Sichtbar bleiben Zustand, Werte, kurze
Beschriftungen, der eine Satz, was zu tun ist, Fehlermeldungen und Warnungen vor einer Aktion. Das Handbuch bleibt Lesetext.

Der Test entfernt alle Aufrufe von info/mitInfo/kopfInfo/h2i (und toast/confirm) aus dem Quelltext und zählt danach die
sichtbaren Texte in HTML-Vorlagen. Eine zurückkehrende Fußnote (Klasse fussnote, liste-fuss, wlan-fuss) macht ihn rot.
"""
import pathlib
import re
import unittest

from web_quelle import ohne_t

WEB = pathlib.Path(__file__).resolve().parents[3] / "firmware/n/web"
CSS = (WEB / "app.css").read_text(encoding="utf-8")
UI = ohne_t((WEB / "ui.js").read_text(encoding="utf-8"))
# Lesetext mit Absicht: Handbuch und seine Daten; qr.js ist reine Rechnung
LESETEXT = {"handbuch.js", "hb.js", "qr.js"}
AUFRUFE = ("info(", "mitInfo(", "kopfInfo(", "h2i(", "toast(", "confirm(", "alert(", "console.")
FUSSNOTEN = ("fussnote", "liste-fuss", "wlan-fuss")

# Bewusst sichtbar (Grund je Eintrag). Anfang des Textes reicht.
ERLAUBT = {
    "Alle Einstellungen gehen auf die Werkswerte zurück": "Rückfrage vor der Werkseinstellung (service.js)",
    "Das lässt sich nicht rückgängig machen": "Rückfrage vor der Werkseinstellung (service.js)",
    "Das Abbild aus dem ESP wird in den Regelrechner geschrieben": "Rückfrage vor dem Update des Regelrechners (service.js)",
    "An 230 V nur mit gezogenem Netzstecker arbeiten": "Warnung vor dem Schalten (inbetrieb.js)",
}


def dateien():
    return sorted(p for p in list(WEB.glob("*.js")) + list((WEB / "seiten").glob("*.js")) if p.name not in LESETEXT)


def ohne_kommentare(src: str) -> str:
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    return "\n".join(re.sub(r"(^|\s)//\s.*$", "", z) for z in src.split("\n"))


def ohne_aufrufe(src: str) -> str:
    """Ersetzt jeden Aufruf aus AUFRUFE samt Argumenten durch 0 (Klammern, Zeichenketten und ${…} werden mitgezählt)."""
    aus, i, n = [], 0, len(src)
    while i < n:
        treffer = next((a for a in AUFRUFE if src.startswith(a, i) and (i == 0 or not (src[i - 1].isalnum() or src[i - 1] in "_.$"))), None)
        if not treffer:
            aus.append(src[i])
            i += 1
            continue
        j, tiefe, stapel = i + len(treffer), 1, []
        while j < n and tiefe:
            c = src[j]
            if stapel:
                oben = stapel[-1]
                if c == "\\":
                    j += 2
                    continue
                if oben == "`" and src.startswith("${", j):
                    stapel.append("}")
                    j += 2
                    continue
                if oben == "}":
                    if c == "}":
                        stapel.pop()
                    elif c in "\"'`":
                        stapel.append(c)
                    elif c == "{":
                        stapel.append("}")
                    j += 1
                    continue
                if c == oben:
                    stapel.pop()
                j += 1
                continue
            if c in "\"'`":
                stapel.append(c)
            elif c == "(":
                tiefe += 1
            elif c == ")":
                tiefe -= 1
            j += 1
        aus.append("0")
        i = j
    return "".join(aus)


def sichtbar(p: pathlib.Path) -> str:
    return ohne_aufrufe(ohne_kommentare(ohne_t(p.read_text(encoding="utf-8"))))


def vorlagen(src: str):
    """Inhalt jeder Vorlage (`…`) und jeder Zeichenkette mit HTML, ${…} durch \0 ersetzt; verschachtelte Vorlagen einzeln."""
    aus, i, n = [], 0, len(src)

    def vorlage(j):
        teil = []
        while j < n and src[j] != "`":
            if src[j] == "\\":
                teil.append(src[j:j + 2])
                j += 2
            elif src.startswith("${", j):
                teil.append("\0")
                j = ausdruck(j + 2)
            else:
                teil.append(src[j])
                j += 1
        aus.append("".join(teil))
        return j + 1

    def ausdruck(j):
        tiefe = 1
        while j < n and tiefe:
            c = src[j]
            if c == "`":
                j = vorlage(j + 1)
                continue
            if c in "\"'":
                k = j + 1
                while k < n and src[k] != c:
                    k += 2 if src[k] == "\\" else 1
                aus.append(src[j + 1:k])
                j = k + 1
                continue
            tiefe += c == "{"
            tiefe -= c == "}"
            j += 1
        return j

    while i < n:
        c = src[i]
        if c == "`":
            i = vorlage(i + 1)
        elif c in "\"'":
            k = i + 1
            while k < n and src[k] not in (c, "\n"):
                k += 2 if src[k] == "\\" else 1
            aus.append(src[i + 1:k])
            i = k + 1
        elif c == "/" and i + 1 < n and src[i + 1] not in "/*" and re.search(r"[(,=:!&|?;{}\[]\s*$", src[max(0, i - 20):i]):
            k = i + 1   # Regex-Literal überspringen
            while k < n and src[k] not in "/\n":
                k += 2 if src[k] == "\\" else 1
            i = k + 1
        else:
            i += 1
    return aus


def textlaeufe(src: str):
    """Feste Texte zwischen > und < in Vorlagen, wie sie auf der Seite stehen (Platzhalter zählen nicht als Wort)."""
    for v in vorlagen(src):
        for m in re.finditer(r">([^<>]+)<", v):
            t = " ".join(m.group(1).replace("\0", " ").split())
            if t and not re.fullmatch(r"[\W\d]*", t):
                yield t


def saetze(t: str) -> int:
    return len(re.findall(r"[.!?…](\s|$)", t))


class Textbloecke(unittest.TestCase):
    def test_keine_fussnoten(self):
        """Fußnoten-Klassen kommen nicht zurück, weder im Quelltext noch im CSS."""
        for p in dateien():
            s = sichtbar(p)
            for k in FUSSNOTEN:
                self.assertIsNone(re.search(rf'class="[^"]*\b{k}\b', s), f"{p.name}: Fußnote ({k}) gehört hinter ⓘ")
        for k in FUSSNOTEN:
            self.assertNotRegex(CSS, rf"\.{k}\b", f"app.css: Klasse .{k} gibt es nicht mehr")

    def test_keine_textbloecke(self):
        """Kein sichtbarer Text mit 12 Wörtern oder mehr und keiner mit zwei Sätzen, außer Rückfragen und Warnungen."""
        funde = []
        for p in dateien():
            for t in textlaeufe(sichtbar(p)):
                if any(t.startswith(a) for a in ERLAUBT):
                    continue
                if len(t.split()) >= 12 or saetze(t) >= 2:
                    funde.append(f"{p.name}: {t[:90]}")
        self.assertEqual(funde, [], "Textblock außerhalb ⓘ:\n" + "\n".join(funde))

    def test_unterzeilen_kurz(self):
        """Unterzeilen (class="sub" und sub: "…") höchstens 7 Wörter."""
        funde = []
        for p in dateien():
            s = sichtbar(p)
            for m in re.finditer(r'class="sub">([^<$`]+)<|\bsub: "([^"]+)"', s):
                t = (m.group(1) or m.group(2)).strip()
                if len(t.split()) > 7:
                    funde.append(f"{p.name}: {t}")
        self.assertEqual(funde, [], "Unterzeile zu lang:\n" + "\n".join(funde))

    def test_unter_titel_kurz(self):
        """Ein fester Text unter dem Titel ist höchstens ein Zustand, kein Satz zur Seite (der gehört an das ⓘ des Titels)."""
        for p in dateien():
            for m in re.finditer(r'class="unter-titel"[^>]*>([^<$`]+)<', sichtbar(p)):
                self.assertLessEqual(len(m.group(1).split()), 6, f"{p.name}: {m.group(1)}")

    def test_erlaubte_gibt_es(self):
        """Jede Ausnahme steht noch im Quelltext (sonst gehört sie aus der Liste)."""
        alles = "\n".join(t for p in dateien() for t in textlaeufe(sichtbar(p)))
        for a in ERLAUBT:
            self.assertIn(a, alles)

    # Beispiele
    def test_maschine_getrennt(self):
        s = sichtbar(WEB / "seiten/maschine.js")
        self.assertIn("noch keine Daten von der Maschine", s)
        self.assertNotIn("nie-verbunden", s)
        self.assertNotIn("Der ESP hat von der Maschine", s, "Satz zum ESP gehört hinter das ⓘ")
        self.assertIn("Der ESP hat von der Maschine", ohne_t((WEB / "seiten/maschine.js").read_text(encoding="utf-8")))

    def test_rezepte(self):
        roh = ohne_t((WEB / "seiten/rezepte.js").read_text(encoding="utf-8"))
        self.assertIn('<p class="leer-satz">Noch kein Rezept.</p>', roh)
        self.assertIn('mitInfo("Rezepte"', roh)
        alles = " ".join(textlaeufe(sichtbar(WEB / "seiten/rezepte.js")))
        self.assertNotIn("älteste Eintrag", alles)
        self.assertNotIn("Rezepten", alles)

    def test_admin(self):
        s = sichtbar(WEB / "seiten/admin.js")
        self.assertIn("Neustarts in Folge", s)
        self.assertIn("nicht gekoppelt", s)
        for satz in ("Automationen, Zeitpläne", "Zurücksetzen entfernt alle Controller", "Nach ${", "Eine Änderung wirkt"):
            self.assertNotIn(satz, s, f"admin.js: „{satz}“ gehört hinter das ⓘ")

    # Baustein
    def test_baustein_info(self):
        self.assertRegex(UI, r'export function info\(text, titel = ""\)')
        self.assertIn('data-info="${esc(kernText(text))}"', UI, "Text im data-Attribut immer escapen")
        self.assertIn('aria-label="Erklärung', UI)
        self.assertRegex(UI, r'document\.addEventListener\("click", e => \{\s*const k = e\.target\.closest\?\.\("\[data-info\]"\)')
        self.assertIn("blatt(", UI[UI.index("function infoOeffnen"):UI.index("function infoOeffnen") + 1200])
        self.assertIn("Fertig", UI[UI.index("function infoOeffnen"):UI.index("function infoOeffnen") + 1200])

    def test_tastflaeche(self):
        """ⓘ: 18 px Zeichen plus 2 × 13 px Polster = 44 px Tastfläche, Farbe gedämpft."""
        b = re.search(r"\n\.info \{([^}]*)\}", CSS).group(1)
        self.assertIn("box-sizing: content-box", b)
        self.assertRegex(b, r"width: 18px")
        self.assertRegex(b, r"padding: 13px")
        self.assertIn("var(--leise)", b)

    def test_seitentitel_info(self):
        """Seiten mit eigener Erklärung exportieren sie, app.js setzt sie als ⓘ an den Titel."""
        app = ohne_t((WEB / "app.js").read_text(encoding="utf-8"))
        self.assertIn('typeof mod.info === "string"', app)
        for s in ("sicherheit", "anschluesse", "sichern", "inbetrieb"):
            self.assertRegex(ohne_t((WEB / f"seiten/{s}.js").read_text(encoding="utf-8")), r"export const info = ", s)


if __name__ == "__main__":
    unittest.main()
