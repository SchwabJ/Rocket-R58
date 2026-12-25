"""Quelltext der Web-App ohne die Übersetzungshülle: aus ${tr("Text")} wird Text, aus tr("Text") wird "Text". Die Texttests prüfen
damit weiter, was auf Deutsch auf der Seite steht (der deutsche Text ist der Schlüssel, web/sprache.js). Dass nichts an t()
vorbeiläuft und jede Sprache vollständig ist, prüft test_web_sprache.py."""
import pathlib
import re
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / "sprache"))
import jslesen as J   # noqa: E402


def _aufruf(src):
    """Der letzte (innerste) Aufruf t("…") / tr("…"): (von, bis, Literal, {Name: Ausdruck}) oder None."""
    toks, _ = J.zerlegen(src)
    treffer = None
    for liste, k, t in J.alle(toks):
        if t.art != "name" or t.wert not in ("t", "tr") or k + 2 >= len(liste) or liste[k + 1].wert != "(" or liste[k + 2].art != "text":
            continue
        if k and liste[k - 1].wert in (".", "function"):
            continue
        tiefe, teile, start = 0, [], None
        for x in liste[k + 1:]:
            w = x.wert if x.art == "zeichen" else None
            if w in ("(", "[", "{"):
                tiefe += 1
                if w == "{" and tiefe == 2 and start is None:
                    start = x.bis
            elif w in (")", "]", "}"):
                tiefe -= 1
                if w == "}" and tiefe == 1 and start is not None:
                    teile.append(src[start:x.von]); start = None
                if not tiefe:
                    break
            elif w == "," and tiefe == 2 and start is not None:
                teile.append(src[start:x.von]); start = x.bis
        werte = {}
        for teil in teile:
            name, _, ausdruck = teil.strip().partition(":")
            if name:
                werte[name.strip()] = ausdruck.strip() or name.strip()
        if treffer is None or t.von > treffer[0]:
            treffer = (t.von, x.bis, src[liste[k + 2].von:liste[k + 2].bis], werte)
    return treffer


def ohne_t(src: str) -> str:
    while (a := _aufruf(src)):
        von, bis, literal, werte = a
        inhalt = literal[1:-1]
        einsetzen = lambda s: re.sub(r"\{(\w+)\}", lambda m: "${%s}" % werte[m[1]] if m[1] in werte else m[0], s)
        if src[von - 2:von] == "${" and src[bis:bis + 1] == "}":
            von, bis, neu = von - 2, bis + 1, einsetzen(inhalt.replace('\\"', '"'))
        elif werte:
            neu = "`" + einsetzen(inhalt.replace('\\"', '"')) + "`"
        else:
            neu = literal
        src = src[:von] + neu + src[bis:]
    # Aus '… ' + "Text" + ' …' wieder eine Zeichenkette machen
    return re.sub(r"""(['"]) \+ "((?:[^"'\\]|\\.)*)" \+ \1""", r"\2", src)
