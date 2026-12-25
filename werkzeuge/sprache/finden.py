"""Findet die sichtbaren Texte in einer JavaScript-Datei der App: Zeichenketten und die Textläufe und lesbaren Attribute
in HTML-Vorlagen. Nur Standardbibliothek. Gebraucht von sprache.py (deutsche Texte, die nicht durch t() laufen)."""
from __future__ import annotations

import json
import re

import jslesen as J

EINHEIT = {"g","s","ms","min","h","W","kW","kWh","mA","A","V","Hz","bar","mbar","psi","µs","Ω","kg","l","ml","px","C","F","K","Rocket","R","ESP","WLAN","MQTT","ECO","OK","PID","LED","USB","NTC","SSR","MAC","IP","Apple","Home","Matter","Siri","Kp","Ki","Kd"}
ATTR = re.compile(r"""\b(aria-label|title|placeholder|data-info|data-titel|alt)=(["'])((?:(?!\2).)*)\2""", re.S)
TAG = re.compile(r"""<(?:!|/)?[a-zA-Z](?:[^<>"']|"[^"]*"|'[^']*')*>""", re.S)
MARKUP = re.compile(r"^\s*(I\.|SYMBOL\.|ICON|DREH\b|ZURUECK\b|BUCH\b)|`|\b(schalter|stepper|rezeptMarke|fehltHier|kopfInfo|mitInfo|info|hilfe|regelZeile|einstZeile|zeile|liste)\(")
WORT = re.compile(r"[A-Za-zÄÖÜäöüß]{2,}")

def woerter(s):
    s = re.sub(r"\x01\d+\x02|&\w+;|\\u\w{4}|\\n", " ", s)
    return [w for w in WORT.findall(s) if w not in EINHEIT]

class E:
    def __init__(s, von, bis, text, ausdr, art, ganz_ersetzen):
        s.von, s.bis, s.text, s.ausdr, s.art, s.ganz = von, bis, text, ausdr, art, ganz_ersetzen
        s.an = True

def namen(ausdr):
    out, belegt = [], {}
    for i, (a, b, src) in enumerate(ausdr):
        m = re.fullmatch(r"(?:\w+\.)*([a-zA-Z_]\w*)", src.strip())
        n = m.group(1) if m else "abcdefgh"[i]
        k = n; j = 2
        while k in belegt: k = f"{n}{j}"; j += 1
        belegt[k] = 1; out.append(k)
    return out

def vstring(src, tok):
    """Virtueller Text einer Vorlage: Stücke roh, Ausdrücke als \x01nr\x02; dazu je Zeichen die Quellstelle."""
    v, pos, ex = [], [], []
    for teil in tok.teile:
        if teil[0] == "chunk":
            for k in range(teil[1], teil[2]):
                v.append(src[k]); pos.append(k)
        else:
            a, b = teil[1], teil[2]
            m = f"\x01{len(ex)}\x02"
            ex.append((a, b, src[a:b]))
            for ch in m:
                v.append(ch); pos.append(None)
    return "".join(v), pos, ex

def quell(pos, ex, v, i, ende=False):
    # Quellstelle zum virtuellen Index i
    if ende:
        j = i - 1
        if v[j] == "\x02":
            nr = int(re.search(r"\x01(\d+)\x02$", v[:j+1]).group(1)); return ex[nr][1] + 1
        return pos[j] + 1
    if v[i] == "\x01":
        nr = int(re.match(r"\x01(\d+)\x02", v[i:]).group(1)); return ex[nr][0] - 2
    return pos[i]

def laeufe(v, ex):
    """(von, bis, art) im virtuellen Text: Textläufe außerhalb der Tags und Werte lesbarer Attribute."""
    out, letzte = [], 0
    tags = [(m.start(), m.end()) for m in TAG.finditer(v)]
    # Bruchstück, das mitten in einem Tag beginnt oder endet
    for m in ATTR.finditer(v):
        out.append((m.start(3), m.end(3), "attr"))
    text = list(v)
    for a, b in tags:
        for k in range(a, b): text[k] = "\x00"
    for m in ATTR.finditer(v):
        for k in range(m.start(), m.end()): text[k] = "\x00"
    text = "".join(text)
    text = re.sub(r"""[\w-]+=(["'])(?:(?!\1)[^\x00])*\1""", lambda m: "\x00" * len(m.group()), text)
    text = re.sub(r"""<[a-zA-Z][^\x00>]*$""", lambda m: "\x00" * len(m.group()), text)
    for m in re.finditer(r"[^\x00]+", text):
        out.append((m.start(), m.end(), "text"))
    return out

def stuecke(v, a, b, ex, art):
    """Lauf an Markup-Ausdrücken, Trennpunkten und Entitäten teilen, Ränder stutzen."""
    teil = v[a:b]
    grenzen = []
    for m in re.finditer(r"\x01(\d+)\x02", teil):
        if MARKUP.search(ex[int(m.group(1))][2]): grenzen.append((m.start(), m.end()))
    for m in re.finditer(r"&\w+;|\s·\s|\n\s*\n", teil):
        grenzen.append((m.start(), m.end()))
    grenzen.sort(); p = 0; st = []
    for g0, g1 in grenzen:
        st.append((p, g0)); p = g1
    st.append((p, len(teil)))
    for x, y in st:
        x += a; y += a
        while True:
            alt = (x, y)
            while x < y and v[x] in " \n\t·|/→": x += 1
            while y > x and v[y-1] in " \n\t·|/→": y -= 1
            if v[x:y].startswith("\\n"): x += 2
            if v[x:y].endswith("\\n"): y -= 2
            # Ausdruck am Rand ohne Bezug zum Satz (durch Zeilenumbruch oder Klebung an nichts) entfernen
            m = re.match(r"\x01\d+\x02(?=\s*\x01|\s*\n)", v[x:y])
            if m: x += m.end()
            m = re.search(r"(?:\x02|\n)\s*(\x01\d+\x02)$", v[x:y])
            if m: y = x + m.start(1)
            if (x, y) == alt: break
        if y > x and woerter(v[x:y]): yield x, y

def vorlage_einheiten(src, tok):
    v, pos, ex = vstring(src, tok)
    for a, b, art in laeufe(v, ex):
        for x, y in stuecke(v, a, b, ex, art):
            seg = v[x:y]; au = []
            def f(m):
                au.append(ex[int(m.group(1))]); return f"\x03{len(au)-1}\x03"
            roh = re.sub(r"\x01(\d+)\x02", f, seg)
            txt = J.entschluesselt(roh)
            txt = re.sub(r"\s*\n\s*", " ", txt)
            nn = namen(au)
            txt = re.sub("\x03(\\d+)\x03", lambda m: "{" + nn[int(m.group(1))] + "}", txt)
            ganz = x == 0 and y == len(v) and art == "text"
            yield E(quell(pos, ex, v, x), quell(pos, ex, v, y, True), txt, list(zip(nn, au)), "vorlage", ganz)

NICHT_VOR = {"===", "!==", "==", "!=", "case"}
NICHT_FN = {"querySelector","querySelectorAll","$","closest","matches","getElementById","getAttribute","setAttribute","removeAttribute","addEventListener","removeEventListener","createElement","createElementNS","includes","startsWith","endsWith","indexOf","split","join","getItem","setItem","removeItem","add","remove","toggle","contains","has","get","set","delete","matchMedia","getPropertyValue","setProperty","RegExp","fetch","import","test","match","api","platineApi","regelAnfrage","hasAttribute","replaceAll","replace","localeCompare","toLocaleString","log","error","warn"}

def aufruf(toks, k):
    tiefe = 0
    for j in range(k - 1, -1, -1):
        t = toks[j]
        if t.art == "zeichen":
            if t.wert in ")]}": tiefe += 1
            elif t.wert in "([{":
                if tiefe == 0:
                    if t.wert == "(" and j and toks[j-1].art == "name": return toks[j-1].wert, sum(1 for x in toks[j+1:k] if x.wert == ",")
                    return None, 0
                tiefe -= 1
    return None, 0

def zeichen_einheit(src, toks, k):
    t = toks[k]; s = J.entschluesselt(t.wert)
    if "<" in s:
        return None
    if not woerter(s): return False
    if re.match(r"^(#|/|\.|\[|var\(|https?:|data-|--|r58\.|image/|application/|text/)", s): return False
    if re.fullmatch(r"[a-z0-9_.:\-/]+", s): schwach = True
    elif re.fullmatch(r"[A-Z0-9_]+", s): schwach = True
    elif re.match(r"^[a-z][a-zA-Z0-9_-]*( [a-z][a-zA-Z0-9_-]*)*$", s) and not re.search("[äöü]", s): schwach = True
    elif re.search(r'(^| )[\w-]+="|^M[\d .]|^[a-z-]+:[^ ]', s): return False
    else: schwach = False
    vor = toks[k-1].wert if k else ""
    nach = toks[k+1].wert if k + 1 < len(toks) else ""
    if vor in NICHT_VOR or nach in NICHT_VOR: return False
    if vor == "from" or vor == "import": return False
    if nach == ":" and vor in ("{", ",", ""): return False
    if vor == "[" and nach == "]" and k >= 2 and (toks[k-2].art == "name" or toks[k-2].wert in ")]"): return False
    fn, argnr = aufruf(toks, k)
    if fn in NICHT_FN and argnr == 0 and vor in ("(", ","): return False
    if fn in ("setAttribute",) and argnr == 0: return False
    return "schwach" if schwach else "stark"

def einheiten(src):
    toks, _ = J.zerlegen(src)
    out = []
    for liste, k, tok in J.alle(toks):
        if tok.art == "vorlage":
            out.extend(vorlage_einheiten(src, tok))
        elif tok.art == "text":
            r = zeichen_einheit(src, liste, k)
            if r is None:   # HTML in einer Zeichenkette
                v = tok.wert
                for a, b, art in laeufe(v, []):
                    for x, y in stuecke(v, a, b, [], art):
                        e = E(tok.von + 1 + x, tok.von + 1 + y, J.entschluesselt(v[x:y]), [], "html-zeichenkette", False)
                        e.quote = src[tok.von]; out.append(e)
            elif r:
                e = E(tok.von, tok.bis, J.entschluesselt(tok.wert), [], "zeichenkette" if r == "stark" else "schwach", True)
                e.an = r == "stark"; out.append(e)
    out.sort(key=lambda e: (e.von, -e.bis))
    return out
