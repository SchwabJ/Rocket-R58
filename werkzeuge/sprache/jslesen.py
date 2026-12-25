"""Kleiner Zerleger für das JavaScript der App: Zeichenketten, Vorlagen (mit geschachtelten ${…}), Kommentare und
reguläre Ausdrücke. Kein voller Parser; er findet Texte samt Stelle. Nur Standardbibliothek."""
from __future__ import annotations

import re


class Tok:
    """art: name | zahl | zeichen | text (Anführungszeichen) | vorlage | regex.  von/bis: Stelle im Quelltext."""
    def __init__(self, art, von, bis, wert, teile=None):
        self.art, self.von, self.bis, self.wert, self.teile = art, von, bis, wert, teile

    def __repr__(self):
        return f"Tok({self.art},{self.von},{self.wert!r})"


NAME = re.compile(r"[A-Za-z_$À-ÿ][\wÀ-ÿ$]*")
ZAHL = re.compile(r"\d[\w.]*")
VOR_REGEX = set("( , = : [ ! & | ? { } ; + - * % < > ~ ^ / => && || ?? == === != !== <= >= +=".split())
KEINE_DIVISION_NACH = {"return", "typeof", "case", "of", "in", "delete", "void", "throw", "new", "else", "do", "await", "yield"}


def zerlegen(src: str, von: int = 0, ende_klammer: bool = False):
    """Liste der Zeichen ab `von`; mit ende_klammer bis zur schließenden } der ${…}. Gibt (tokens, stelle) zurück."""
    i, n, aus, tiefe = von, len(src), [], 0
    while i < n:
        c = src[i]
        if c.isspace():
            i += 1
        elif src.startswith("//", i):
            j = src.find("\n", i)
            i = n if j < 0 else j
        elif src.startswith("/*", i):
            i = src.index("*/", i) + 2
        elif c in "\"'":
            j = i + 1
            while src[j] != c:
                j += 2 if src[j] == "\\" else 1
            aus.append(Tok("text", i, j + 1, src[i + 1:j]))
            i = j + 1
        elif c == "`":
            t = vorlage(src, i)
            aus.append(t)
            i = t.bis
        elif c == "/" and (not aus or aus[-1].art == "zeichen" and aus[-1].wert not in (")", "]", "}")
                           or aus[-1].art == "name" and aus[-1].wert in KEINE_DIVISION_NACH):
            j, klasse = i + 1, False
            while klasse or src[j] != "/":
                if src[j] == "\\":
                    j += 1
                elif src[j] == "[":
                    klasse = True
                elif src[j] == "]":
                    klasse = False
                j += 1
            j += 1
            while j < n and src[j].isalpha():
                j += 1
            aus.append(Tok("regex", i, j, src[i:j]))
            i = j
        elif (m := NAME.match(src, i)):
            aus.append(Tok("name", i, m.end(), m.group()))
            i = m.end()
        elif (m := ZAHL.match(src, i)):
            aus.append(Tok("zahl", i, m.end(), m.group()))
            i = m.end()
        else:
            for z in ("===", "!==", "...", "=>", "==", "!=", "<=", ">=", "&&", "||", "??", "?.", "++", "--", "+=", "-="):
                if src.startswith(z, i):
                    break
            else:
                z = c
            if ende_klammer:
                if z == "{":
                    tiefe += 1
                elif z == "}":
                    if tiefe == 0:
                        return aus, i
                    tiefe -= 1
            aus.append(Tok("zeichen", i, i + len(z), z))
            i += len(z)
    return aus, i


def vorlage(src: str, i: int) -> Tok:
    """`…` ab Stelle i. teile: abwechselnd ("chunk", von, bis) und ("ausdruck", von, bis, tokens) (ohne ${ })."""
    j, start, teile = i + 1, i + 1, []
    while src[j] != "`":
        if src[j] == "\\":
            j += 2
        elif src.startswith("${", j):
            teile.append(("chunk", start, j))
            toks, e = zerlegen(src, j + 2, True)
            teile.append(("ausdruck", j + 2, e, toks))
            j = start = e + 1
        else:
            j += 1
    teile.append(("chunk", start, j))
    return Tok("vorlage", i, j + 1, src[i:j + 1], teile)


def alle(tokens):
    """Alle Zeichen samt denen in ${…}, jeweils mit ihrer Liste und Stelle darin."""
    for k, t in enumerate(tokens):
        yield tokens, k, t
        if t.art == "vorlage":
            for teil in t.teile:
                if teil[0] == "ausdruck":
                    yield from alle(teil[3])


def entschluesselt(roh: str) -> str:
    """Inhalt einer Zeichenkette mit aufgelösten Fluchtzeichen."""
    def f(m):
        s = m.group(1)
        if s[0] == "u":
            return chr(int(s[1:].strip("{}"), 16))
        if s[0] == "x":
            return chr(int(s[1:], 16))
        return {"n": "\n", "t": "\t", "r": "\r", "\n": ""}.get(s, s)
    return re.sub(r"\\(u\{[0-9a-fA-F]+\}|u[0-9a-fA-F]{4}|x[0-9a-fA-F]{2}|.|\n)", f, roh, flags=re.S)
