"""Minimaler S-Ausdruck-Parser/Schreiber fuer KiCad-Dateien."""
import re

TOKEN = re.compile(r'\s*(?:(\()|(\))|("(?:[^"\\]|\\.)*")|([^\s()"]+))', re.S)


class Sym(str):
    """Atom (unquoted)."""


def parse(text):
    pos = 0
    stack = [[]]
    n = len(text)
    while True:
        m = TOKEN.match(text, pos)
        if not m or m.end() == pos:
            if text[pos:].strip():
                raise ValueError("Parsefehler bei %d: %r" % (pos, text[pos:pos + 40]))
            break
        pos = m.end()
        if m.group(1):
            stack.append([])
        elif m.group(2):
            lst = stack.pop()
            stack[-1].append(lst)
        elif m.group(3) is not None:
            s = m.group(3)[1:-1]
            s = s.replace('\\"', '"').replace('\\\\', '\\')
            stack[-1].append(s)  # plain str = quoted string
        else:
            stack[-1].append(Sym(m.group(4)))
        if pos >= n:
            break
    return stack[0]


def quote(s):
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'


def dump(x, ind=0):
    if isinstance(x, list):
        if not x:
            return "()"
        # kurze Listen in einer Zeile
        simple = all(not isinstance(e, list) for e in x)
        if simple:
            return "(" + " ".join(dump(e) for e in x) + ")"
        out = "(" + dump(x[0])
        i = 1
        while i < len(x) and not isinstance(x[i], list):
            out += " " + dump(x[i])
            i += 1
        for e in x[i:]:
            out += "\n" + "\t" * (ind + 1) + dump(e, ind + 1)
        out += "\n" + "\t" * ind + ")"
        return out
    if isinstance(x, Sym):
        return str(x)
    if isinstance(x, (int, float)):
        return fmt(x)
    return quote(x)


def fmt(v):
    if isinstance(v, int):
        return str(v)
    s = "%.4f" % v
    s = s.rstrip("0").rstrip(".")
    if s in ("-0", ""):
        s = "0"
    return s


def find(lst, key):
    for e in lst:
        if isinstance(e, list) and e and e[0] == key:
            return e
    return None


def findall(lst, key):
    return [e for e in lst if isinstance(e, list) and e and e[0] == key]
