# -*- coding: utf-8 -*-
"""Kleiner Raster-Autorouter (A*, 2 Signallagen F/B, Durchkontaktierungen), reines Python 3.9.

Freerouting ist nicht installiert (und darf nicht geladen werden); daher dieses Werkzeug.
Arbeitsweise:
  * Hindernisse = Kupfer anderer Netze (Pads, Bahnen, Vias), Platinenrand, Bohrungen.
  * Je Netz wird das Raster neu belegt: Zelle gesperrt, wenn der Abstand von der
    Bahnmitte zum fremden Kupfer < Abstand + halbe Bahnbreite ist (exakte Abstandsrechnung).
  * Mehrpolige Netze wachsen als Baum: jeweils der naechste Anschluss wird an den
    bestehenden Baum angeschlossen.
Die Pruefung der fertigen Platine macht anschliessend die KiCad-DRC (kicad-cli).
"""
import heapq
import math

F, B = 0, 1
RICHT = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]


class Form(object):
    """Kupferform: 'seg' (Strecke mit halber Breite), 'rect' (gedrehtes Rechteck), 'kreis'."""

    def __init__(self, art, lagen, netz, klasse_abstand, **kw):
        self.art = art
        self.lagen = lagen            # Menge {F, B}
        self.netz = netz              # Netzname oder None (Bohrung/Rand)
        self.ab = klasse_abstand      # Mindestabstand dieser Form (Netzklasse)
        self.__dict__.update(kw)
        if art == "seg":
            r = self.hw
            self.bbox = (min(self.x1, self.x2) - r, min(self.y1, self.y2) - r,
                         max(self.x1, self.x2) + r, max(self.y1, self.y2) + r)
        elif art == "rect":
            c, s = abs(math.cos(self.rot)), abs(math.sin(self.rot))
            ex = self.hw * c + self.hh * s
            ey = self.hw * s + self.hh * c
            self.bbox = (self.cx - ex, self.cy - ey, self.cx + ex, self.cy + ey)
        else:
            self.bbox = (self.cx - self.r, self.cy - self.r, self.cx + self.r, self.cy + self.r)

    def abstand(self, px, py):
        if self.art == "seg":
            dx, dy = self.x2 - self.x1, self.y2 - self.y1
            l2 = dx * dx + dy * dy
            if l2 <= 1e-12:
                t = 0.0
            else:
                t = max(0.0, min(1.0, ((px - self.x1) * dx + (py - self.y1) * dy) / l2))
            qx, qy = self.x1 + t * dx, self.y1 + t * dy
            return math.hypot(px - qx, py - qy) - self.hw
        if self.art == "rect":
            dx, dy = px - self.cx, py - self.cy
            c, s = math.cos(self.rot), math.sin(self.rot)
            lx = dx * c + dy * s
            ly = -dx * s + dy * c
            ax = max(abs(lx) - self.hw, 0.0)
            ay = max(abs(ly) - self.hh, 0.0)
            return math.hypot(ax, ay)
        return math.hypot(px - self.cx, py - self.cy) - self.r


class Router(object):
    def __init__(self, x0, y0, x1, y1, g=0.1, rand_abstand=0.3, via_d=0.6, via_kosten=2.5):
        self.x0, self.y0, self.g = x0, y0, g
        self.nx = int(math.ceil((x1 - x0) / g)) + 1
        self.ny = int(math.ceil((y1 - y0) / g)) + 1
        self.formen = []
        self.rand = (x0, y0, x1, y1)
        self.rand_abstand = rand_abstand
        self.via_r = via_d / 2.0
        self.via_bohr = 0.15      # Bohrradius der Vias (0,3 mm)
        self.via_kosten = via_kosten
        self.sperr = []               # zusaetzliche Sperrflaechen (x0,y0,x1,y1,lagen)
        self.ergebnis = {}            # netz -> {"seg": [...], "via": [...]}

    # ---------------------------------------------------------------- Raster
    def zelle(self, x, y):
        return int(round((x - self.x0) / self.g)), int(round((y - self.y0) / self.g))

    def ort(self, ix, iy):
        return self.x0 + ix * self.g, self.y0 + iy * self.g

    def add(self, form):
        self.formen.append(form)

    def sperrflaeche(self, x0, y0, x1, y1, lagen=(F, B)):
        self.sperr.append((x0, y0, x1, y1, set(lagen)))

    STRENG = 0.06   # Zusatzabstand fuer Diagonalschritte (Rasterfehler an Ecken)
    VIA_PAD = 0.17  # Via-Kante zu SMD-Pad-Kante, auch im eigenen Netz (DRC-Regel 0,15 mm + Reserve)

    def belegen(self, netz, abstand, halbbreite):
        """Liefert [gesperrt_F, gesperrt_B, via_gesperrt, streng_F, streng_B] als bytearray."""
        nx, ny, g = self.nx, self.ny, self.g
        res = [bytearray(nx * ny), bytearray(nx * ny), bytearray(nx * ny),
               bytearray(nx * ny), bytearray(nx * ny)]
        # Platinenrand
        X0, Y0, X1, Y1 = self.rand
        for idx, infl in ((0, self.rand_abstand + halbbreite), (2, self.rand_abstand + self.via_r)):
            arr = res[idx]
            for iy in range(ny):
                y = self.y0 + iy * g
                for ix in range(nx):
                    x = self.x0 + ix * g
                    if x - X0 < infl or X1 - x < infl or y - Y0 < infl or Y1 - y < infl:
                        arr[iy * nx + ix] = 1
        res[1][:] = res[0]
        res[3][:] = res[0]
        res[4][:] = res[0]
        for (sx0, sy0, sx1, sy1, lagen) in self.sperr:
            ix0, iy0 = self.zelle(sx0, sy0)
            ix1, iy1 = self.zelle(sx1, sy1)
            for iy in range(max(0, iy0), min(ny, iy1 + 1)):
                for ix in range(max(0, ix0), min(nx, ix1 + 1)):
                    i = iy * nx + ix
                    for l in lagen:
                        res[l][i] = 1
                        res[3 + l][i] = 1
                    res[2][i] = 1
        st = self.STRENG
        for f in self.formen:
            if f.netz == netz and netz is not None:
                if getattr(f, "smd", False):
                    # keine Via in oder an einem SMD-Pad des eigenen Netzes
                    self._sperre_via(res[2], f, self.VIA_PAD + self.via_r)
                continue
            ab = max(abstand, f.ab)
            for lage_idx, infl in ((F, ab + halbbreite), (B, ab + halbbreite), (2, ab + self.via_r)):
                if lage_idx in (F, B) and lage_idx not in f.lagen:
                    continue
                arr = res[lage_idx]
                strikt = res[3 + lage_idx] if lage_idx in (F, B) else None
                aussen = infl + (st if strikt is not None else 0.0)
                bx0, by0, bx1, by1 = f.bbox
                ix0 = max(0, int(math.floor((bx0 - aussen - self.x0) / g)))
                ix1 = min(nx - 1, int(math.ceil((bx1 + aussen - self.x0) / g)))
                iy0 = max(0, int(math.floor((by0 - aussen - self.y0) / g)))
                iy1 = min(ny - 1, int(math.ceil((by1 + aussen - self.y0) / g)))
                for iy in range(iy0, iy1 + 1):
                    y = self.y0 + iy * g
                    basis = iy * nx
                    for ix in range(ix0, ix1 + 1):
                        i = basis + ix
                        if arr[i] and (strikt is None or strikt[i]):
                            continue
                        d = f.abstand(self.x0 + ix * g, y)
                        if d < infl:
                            arr[i] = 1
                            if strikt is not None:
                                strikt[i] = 1
                        elif strikt is not None and d < aussen:
                            strikt[i] = 1
        return res

    def _sperre_via(self, arr, f, infl):
        nx, g = self.nx, self.g
        bx0, by0, bx1, by1 = f.bbox
        ix0 = max(0, int(math.floor((bx0 - infl - self.x0) / g)))
        ix1 = min(nx - 1, int(math.ceil((bx1 + infl - self.x0) / g)))
        iy0 = max(0, int(math.floor((by0 - infl - self.y0) / g)))
        iy1 = min(self.ny - 1, int(math.ceil((by1 + infl - self.y0) / g)))
        for iy in range(iy0, iy1 + 1):
            y = self.y0 + iy * g
            for ix in range(ix0, ix1 + 1):
                if f.abstand(self.x0 + ix * g, y) < infl:
                    arr[iy * nx + ix] = 1

    def am_rand(self, x, y, hw, lage=None):
        """Rand oder Sperrflaeche. Mit lage nur die Sperrflaechen, die diese Lage sperren (eine reine
        B.Cu-Sperre darf eine Ausfuehrung auf F.Cu nicht abbrechen)."""
        X0, Y0, X1, Y1 = self.rand
        m = self.rand_abstand + hw
        if x - X0 < m or X1 - x < m or y - Y0 < m or Y1 - y < m:
            return True
        for (sx0, sy0, sx1, sy1, lagen) in self.sperr:      # Sperrflaechen gelten wie der Rand
            if lage is not None and lage not in lagen:
                continue
            if sx0 - m <= x <= sx1 + m and sy0 - m <= y <= sy1 + m:
                return True
        return False

    # ---------------------------------------------------------------- Suche
    def suche(self, quellen, ziele, ziel_mitte, gesperrt, via_ok=True, max_schritte=900000):
        """A* von Quellzellen {(ix,iy,l)} zu Zielzellen {(ix,iy,l)}."""
        nx = self.nx
        g = self.g
        zx, zy = ziel_mitte
        frei_f, frei_b, via_g, streng_f, streng_b = gesperrt

        def h(ix, iy):
            dx = abs(ix - zx)
            dy = abs(iy - zy)
            return (max(dx, dy) + 0.414 * min(dx, dy)) * g

        offen = []
        kosten = {}
        herkunft = {}
        for (ix, iy, l) in quellen:
            k = (ix, iy, l, 8)
            kosten[k] = 0.0
            heapq.heappush(offen, (h(ix, iy), 0.0, k))
        schritte = 0
        while offen:
            f_, c, k = heapq.heappop(offen)
            if c > kosten.get(k, 1e18) + 1e-9:
                continue
            ix, iy, l, d = k
            if (ix, iy, l) in ziele:
                pfad = [(ix, iy, l)]
                while k in herkunft:
                    k = herkunft[k]
                    pfad.append((k[0], k[1], k[2]))
                pfad.reverse()
                return pfad
            schritte += 1
            if schritte > max_schritte:
                return None
            arr = frei_f if l == F else frei_b
            strg = streng_f if l == F else streng_b
            for nd, (dx, dy) in enumerate(RICHT):
                jx, jy = ix + dx, iy + dy
                if jx < 0 or jy < 0 or jx >= nx or jy >= self.ny:
                    continue
                j = jy * nx + jx
                if arr[j] and (jx, jy, l) not in ziele:
                    continue
                if dx and dy:
                    # Diagonale nur mit strengerem Abstand an Start, Ziel und beiden Nachbarn
                    if (jx, jy, l) not in ziele:
                        if strg[j] or strg[iy * nx + ix] or arr[iy * nx + jx] or arr[jy * nx + ix]:
                            continue
                    schritt = 1.4142 * g
                else:
                    schritt = g
                if d != 8 and d != nd:
                    diff = min((nd - d) % 8, (d - nd) % 8)
                    schritt += 0.08 * diff + (0.5 if diff > 2 else 0.0)
                if l == B:
                    schritt *= 1.15   # Oberseite bevorzugen
                nk = (jx, jy, l, nd)
                nc = c + schritt
                if nc < kosten.get(nk, 1e18) - 1e-9:
                    kosten[nk] = nc
                    herkunft[nk] = k
                    heapq.heappush(offen, (nc + h(jx, jy), nc, nk))
            if via_ok and not via_g[iy * nx + ix]:
                ol = B if l == F else F
                oarr = frei_b if ol == B else frei_f
                if not oarr[iy * nx + ix]:
                    nk = (ix, iy, ol, 8)
                    nc = c + self.via_kosten
                    if nc < kosten.get(nk, 1e18) - 1e-9:
                        kosten[nk] = nc
                        herkunft[nk] = k
                        heapq.heappush(offen, (nc + h(ix, iy), nc, nk))
        return None

    # ---------------------------------------------------------------- Netz verlegen
    def pad_zellen(self, form, lagen):
        """Zellen, deren Mitte innerhalb der Padflaeche liegt (mit kleiner Reserve)."""
        out = set()
        bx0, by0, bx1, by1 = form.bbox
        ix0, iy0 = self.zelle(bx0, by0)
        ix1, iy1 = self.zelle(bx1, by1)
        for iy in range(iy0, iy1 + 1):
            for ix in range(ix0, ix1 + 1):
                x, y = self.ort(ix, iy)
                if form.abstand(x, y) <= -0.02 if form.art == "kreis" else form.abstand(x, y) <= 0.0:
                    for l in lagen:
                        out.add((ix, iy, l))
        if not out:  # sehr kleines Pad: naechste Zelle
            ix, iy = self.zelle((bx0 + bx1) / 2, (by0 + by1) / 2)
            for l in lagen:
                out.add((ix, iy, l))
        return out

    STICH_HW = (0.125, 0.1)   # schmalere Ausfuehrung aus Feinraster-Pads, wenn die volle Breite nicht passt

    def stich(self, netz, form, hw, abstand):
        """Ausfuehrung aus einem Feinraster-Pad: exakt auf der Padachse nach aussen bis zu einem Rasterpunkt.
        Die Ausfuehrung darf schmaler als die Netzbreite sein (Halsverengung am Pad), ihr Ende muss aber fuer die
        volle Breite frei sein. Liefert (Zielzelle, [Segmente (x1, y1, x2, y2, Lage, Breite)]) oder None."""
        a = getattr(form, "aussen", None)
        if not a:
            return None
        ax, ay, halb = a
        cx = (form.bbox[0] + form.bbox[2]) / 2.0
        cy = (form.bbox[1] + form.bbox[3]) / 2.0
        for hs in (hw,) + tuple(h for h in self.STICH_HW if h < hw - 1e-9):
            for extra in (0.35, 0.5, 0.7, 0.9, 1.2, 1.5):
                ex, ey = cx + ax * (halb + extra), cy + ay * (halb + extra)
                if self.am_rand(ex, ey, hw, F):
                    break         # Ausfuehrung waere im Randstreifen -> naechste Breite bzw. Pad direkt anfahren
                if not self.seg_frei(netz, cx, cy, ex, ey, hs, F, abstand, schritte=24):
                    continue
                gx, gy = self.zelle(ex, ey)
                px, py = self.ort(gx, gy)
                if self.am_rand(px, py, hw, F):
                    break
                if not self.seg_frei(netz, ex, ey, px, py, hw, F, abstand, schritte=4):
                    continue
                if not self.seg_frei(netz, px, py, px, py, hw, F, abstand, schritte=1):
                    continue      # Ende nicht frei fuer die volle Breite -> laenger
                segs = []
                if abs(px - ex) > 1e-6 or abs(py - ey) > 1e-6:
                    segs.append((round(px, 4), round(py, 4), round(ex, 4), round(ey, 4), F, 2 * hw))
                segs.append((round(ex, 4), round(ey, 4), round(cx, 4), round(cy, 4), F, 2 * hs))
                return ((gx, gy, F), segs)
        return None

    def verlege(self, netz, anschluesse, breite, abstand, via_ok=True, protokoll=None):
        """anschluesse: Liste (Form, Lagen). Liefert True, wenn alles verbunden wurde."""
        hw = breite / 2.0
        gesperrt = self.belegen(netz, abstand, hw)
        rest = list(anschluesse)
        # Start: Anschluss, der am weitesten links oben liegt -> deterministisch
        rest.sort(key=lambda a: (a[0].bbox[0], a[0].bbox[1]))
        segs, vias = [], []
        stiche = {}
        for (f, l) in rest:
            if F in l and len(l) == 1:
                s = self.stich(netz, f, hw, abstand)
                if s:
                    stiche[id(f)] = s

        def zellen(a):
            s = stiche.get(id(a[0]))
            if s:
                return {s[0]}
            return set(self.pad_zellen(a[0], a[1]))

        erster = rest.pop(0)
        baum = zellen(erster)
        if id(erster[0]) in stiche:
            segs += stiche[id(erster[0])][1]
        ok = True
        while rest:
            # naechsten Anschluss waehlen (kleinster Abstand zum Baum)
            def dist(a):
                cx = (a[0].bbox[0] + a[0].bbox[2]) / 2
                cy = (a[0].bbox[1] + a[0].bbox[3]) / 2
                ix, iy = self.zelle(cx, cy)
                return min(abs(ix - b[0]) + abs(iy - b[1]) for b in baum)
            rest.sort(key=dist)
            ziel = rest.pop(0)
            zz = zellen(ziel)
            cx = (ziel[0].bbox[0] + ziel[0].bbox[2]) / 2
            cy = (ziel[0].bbox[1] + ziel[0].bbox[3]) / 2
            zm = self.zelle(cx, cy)
            if id(ziel[0]) in stiche:
                zm = stiche[id(ziel[0])][0][:2]
            # Pad-Innenzellen beider Enden immer begehbar machen
            for (ix, iy, l) in zz | baum:
                gesperrt[l][iy * self.nx + ix] = 0
            pfad = self.suche(baum, zz, zm, gesperrt, via_ok)
            if pfad is None:
                ok = False
                if protokoll is not None:
                    protokoll.append("%s: keine Verbindung zu %s" % (netz, getattr(ziel[0], "name", "?")))
                continue
            neu_s, neu_v = self.pfad_zu_kupfer(pfad, hw)
            segs += [s + (breite,) for s in neu_s]
            vias += neu_v
            if id(ziel[0]) in stiche:
                segs += stiche[id(ziel[0])][1]
            for p in pfad:
                baum.add(p)
            baum |= zz
            # neues Kupfer sofort als Hindernis eintragen (fuer andere Netze)
        for (x1, y1, x2, y2, l, w) in segs:
            self.add(Form("seg", {l}, netz, abstand, x1=x1, y1=y1, x2=x2, y2=y2, hw=w / 2.0))
        for (x, y) in vias:
            self.add(Form("kreis", {F, B}, netz, abstand, cx=x, cy=y, r=self.via_r, bohr=self.via_bohr))
        e = self.ergebnis.setdefault(netz, {"seg": [], "via": []})
        e["seg"] += [(s[:5], s[5]) for s in segs]
        e["via"] += vias
        return ok

    def pfad_zu_kupfer(self, pfad, hw):
        segs, vias = [], []
        if len(pfad) < 2:
            return segs, vias
        start = pfad[0]
        richtung = None
        for i in range(1, len(pfad)):
            a, b = pfad[i - 1], pfad[i]
            if a[2] != b[2]:
                # Lagenwechsel: Segment bis a abschliessen, Via setzen
                if (start[0], start[1]) != (a[0], a[1]):
                    segs.append(self._seg(start, a))
                vias.append(self.ort(a[0], a[1]))
                start = b
                richtung = None
                continue
            r = (b[0] - a[0], b[1] - a[1])
            if richtung is None:
                richtung = r
            elif r != richtung:
                segs.append(self._seg(start, a))
                start = a
                richtung = r
        last = pfad[-1]
        if (start[0], start[1]) != (last[0], last[1]):
            segs.append(self._seg(start, last))
        return segs, vias

    def _seg(self, a, b):
        x1, y1 = self.ort(a[0], a[1])
        x2, y2 = self.ort(b[0], b[1])
        return (round(x1, 4), round(y1, 4), round(x2, 4), round(y2, 4), a[2])

    def via_frei(self, netz, x, y, abstand):
        """Pruefen, ob eine Via (Netz) an (x,y) Platz hat."""
        X0, Y0, X1, Y1 = self.rand
        if x - X0 < self.rand_abstand + self.via_r or X1 - x < self.rand_abstand + self.via_r or \
                y - Y0 < self.rand_abstand + self.via_r or Y1 - y < self.rand_abstand + self.via_r:
            return False
        for (sx0, sy0, sx1, sy1, lagen) in self.sperr:
            if sx0 - self.via_r <= x <= sx1 + self.via_r and sy0 - self.via_r <= y <= sy1 + self.via_r:
                return False
        for f in self.formen:
            bohr = getattr(f, "bohr", 0.0)
            if bohr > 0.0:
                # Bohrabstand (auch zu Bohrungen desselben Netzes): >= 0,26 mm Rand zu Rand
                bx = (f.bbox[0] + f.bbox[2]) / 2.0
                by = (f.bbox[1] + f.bbox[3]) / 2.0
                if math.hypot(x - bx, y - by) - bohr - self.via_bohr < 0.26:
                    return False
            if f.netz == netz and netz is not None:
                if getattr(f, "smd", False) and f.abstand(x, y) < self.VIA_PAD + self.via_r:
                    return False      # keine Via im SMD-Pad, auch im eigenen Netz
                continue
            ab = max(abstand, f.ab)
            if f.bbox[0] - ab - self.via_r > x or f.bbox[2] + ab + self.via_r < x or \
                    f.bbox[1] - ab - self.via_r > y or f.bbox[3] + ab + self.via_r < y:
                continue
            if f.abstand(x, y) < ab + self.via_r:
                return False
        return True

    def seg_frei(self, netz, x1, y1, x2, y2, hw, lage, abstand, schritte=12):
        for i in range(schritte + 1):
            t = i / float(schritte)
            x, y = x1 + t * (x2 - x1), y1 + t * (y2 - y1)
            for f in self.formen:
                if (f.netz == netz and netz is not None) or lage not in f.lagen:
                    continue
                ab = max(abstand, f.ab)
                if f.bbox[0] - ab - hw > x or f.bbox[2] + ab + hw < x or \
                        f.bbox[1] - ab - hw > y or f.bbox[3] + ab + hw < y:
                    continue
                if f.abstand(x, y) < ab + hw:
                    return False
        return True
