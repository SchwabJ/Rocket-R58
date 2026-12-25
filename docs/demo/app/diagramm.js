// Schlichte SVG-Diagramme ohne Bibliothek (nach dem Prototyp docs/ui_prototyp/web.html). Text 14 px (app.css).
import { esc, w, uhr, zahl, tZahl, tText } from "./app.js";
import { istF, tWert } from "./einheiten.js";
import { info } from "./ui.js";
import { t as tr } from "./sprache.js";

/** Tageswerte (neueste zuerst) ab dem ersten Tag mit Daten: Tage vor Beginn der Aufzeichnung kommen als Nullen und drückten den Schnitt. */
export function seitBeginn(tage) {
  const l = tage || [];
  let n = l.length;
  while (n && !l[n - 1].laufzeit_min && !l[n - 1].bezuege && !l[n - 1].spuelen && !l[n - 1].reinigung) n--;
  return l.slice(0, n);
}
/** Unterzeile zum Tagesschnitt. */
export const schnittText = n => n === 1 ? tr("seit heute") : tr("Schnitt der letzten {n} Tage", { n });

/** Nutzbare Breite eines Elements (mindestens 260 px). */
export function breiteVon(el) { return Math.max(260, Math.floor(el?.clientWidth || el?.parentElement?.clientWidth || 320)); }

/**
 * Liniendiagramm.
 * o = { w, h, x: [min, max], y: [min, max], yt: [Zahlen], xt: [[x, Text]],
 *       baender: [{von, bis, farbe}], linienY: [{y, farbe}],
 *       reihen: [{punkte: [[x, y|null]], farbe, strich, breite, deckkraft, punkt, rechts}],
 *       rechts: {y: [min, max], yt: [Texte]}  – zweite Achse für Reihen mit rechts, ihre Texte stehen auf Höhe des Gitters yt,
 *       spur: {punkte: [[x, 0|1]], farbe}  – dünne Heizspur unter der Kurve,
 *       titel, leer,
 *       temp: true – y sind °C; bei °F werden Werte, Bereich und Gitter umgerechnet (marken: y-Werte, die das Gitter nennt) }
 */
// Diagramm in °F: Kurven ungerundet umrechnen, Gitter in runden Fahrenheit-Schritten, Sollmarken bleiben benannt
function inFahrenheit(o) {
  const f = c => c == null ? c : c * 9 / 5 + 32;
  const punkte = l => l.map(([x, y]) => [x, f(y)]);
  const y = o.y.map(f);
  const marken = (o.marken || (o.linienY || []).map(l => l.y)).filter(v => v != null).map(tWert);
  return { ...o, y, yt: gitter(y[0], y[1], marken, [10, 20, 50, 100]), linienY: (o.linienY || []).map(l => ({ ...l, y: f(l.y) })),
    reihen: (o.reihen || []).map(r => ({ ...r, punkte: punkte(r.punkte) })) };
}
function gitter(lo, hi, extra, schritte) {
  const schritt = schritte.find(s => (hi - lo) / s <= 5) || schritte[schritte.length - 1];
  const t = [];
  for (let v = Math.ceil(lo / schritt) * schritt; v <= hi; v += schritt) t.push(v);
  for (const e of extra) if (e >= lo && e <= hi && !t.includes(e)) {
    for (let i = t.length - 1; i >= 0; i--) if (Math.abs(t[i] - e) < schritt * .45) t.splice(i, 1);
    t.push(e);
  }
  return t.sort((a, b) => a - b);
}
export function linien(o) {
  if (o.temp && istF()) o = inFahrenheit(o);
  const W = o.w, H = o.h || 180, L = 36, R = o.rechts ? 30 : 10, T = 10;
  const spurH = o.spur ? 10 : 0;
  const B = 24 + spurH;
  const [x0, x1] = o.x, [y0, y1] = o.y;
  const px = x => L + (x - x0) / ((x1 - x0) || 1) * (W - L - R);
  const py = y => T + (1 - (y - y0) / ((y1 - y0) || 1)) * (H - T - B);
  const [r0, r1] = o.rechts?.y || o.y, pr = y => T + (1 - (y - r0) / ((r1 - r0) || 1)) * (H - T - B);
  const U = H - B;
  let s = `<svg class="diagramm" viewBox="0 0 ${W} ${H}" width="${W}" height="${H}" role="img" aria-label="${esc(o.titel || tr("Diagramm"))}">`;
  for (const b of (o.baender || [])) {
    const a = Math.max(L, px(b.von)), e = Math.min(W - R, px(b.bis));
    if (e > a) s += `<rect x="${a.toFixed(1)}" y="${T}" width="${Math.max(1.5, e - a).toFixed(1)}" height="${U - T}" fill="${b.farbe}"/>`;
  }
  for (const v of (o.yt || [])) {
    const y = py(v);
    s += `<line x1="${L}" x2="${W - R}" y1="${y.toFixed(1)}" y2="${y.toFixed(1)}" stroke="var(--linie)" stroke-width="1"/><text x="${L - 6}" y="${(y + 5).toFixed(1)}" text-anchor="end">${esc(v)}</text>`;
  }
  (o.rechts?.yt || []).forEach((t, i) => { s += `<text x="${W}" y="${(py(o.yt[i]) + 5).toFixed(1)}" text-anchor="end">${esc(t)}</text>`; });
  for (const [v, t] of (o.xt || [])) {
    const x = px(v), anker = x < L + 24 ? "start" : x > W - R - 24 ? "end" : "middle";
    s += `<text x="${x.toFixed(1)}" y="${H - 5}" text-anchor="${anker}">${esc(t)}</text>`;
  }
  for (const l of (o.linienY || [])) {
    if (l.y < y0 || l.y > y1) continue;
    s += `<line x1="${L}" x2="${W - R}" y1="${py(l.y).toFixed(1)}" y2="${py(l.y).toFixed(1)}" stroke="${l.farbe}" stroke-width="1" stroke-dasharray="3 3" opacity=".8"/>`;
  }
  for (const r of (o.reihen || [])) {
    let d = "", offen = false, letzter = null;
    const [u, o1, hoch] = r.rechts ? [r0, r1, pr] : [y0, y1, py];
    for (const [x, y] of r.punkte) {
      if (y == null || Number.isNaN(y)) { offen = false; continue; }
      const yy = Math.max(u, Math.min(o1, y));
      d += `${offen ? "L" : "M"}${px(x).toFixed(1)},${hoch(yy).toFixed(1)}`;
      offen = true; letzter = [x, yy];
    }
    if (!d) continue;
    s += `<path d="${d}" fill="none" stroke="${r.farbe}" stroke-width="${r.breite || 2.2}" stroke-linejoin="round" stroke-linecap="round"${r.strich ? ` stroke-dasharray="${r.strich}"` : ""} opacity="${r.deckkraft ?? 1}"/>`;
    if (r.punkt && letzter) s += `<circle cx="${px(letzter[0]).toFixed(1)}" cy="${hoch(letzter[1]).toFixed(1)}" r="4.5" fill="${r.farbe}" stroke="var(--flaeche)" stroke-width="2"/>`;
  }
  if (o.spur) {
    const y = U + 4;
    s += `<rect x="${L}" y="${y}" width="${W - L - R}" height="5" rx="2.5" fill="var(--spur)"/>`;
    const p = o.spur.punkte;
    for (let i = 0; i < p.length; i++) {
      if (!(p[i][1] >= 0.5)) continue;
      let j = i; while (j + 1 < p.length && p[j + 1][1] >= 0.5) j++;
      const a = px(p[i][0]), e = px(j + 1 < p.length ? p[j + 1][0] : p[j][0]);
      s += `<rect x="${a.toFixed(1)}" y="${y}" width="${Math.max(2, e - a).toFixed(1)}" height="5" rx="2.5" fill="${o.spur.farbe}"/>`;
      i = j;
    }
  }
  if (o.leer) s += `<text x="${(L + W - R) / 2}" y="${(T + U) / 2}" text-anchor="middle">${esc(o.leer)}</text>`;
  return s + `</svg>`;
}

/**
 * Balken. o = { w, h, max, yt, band: [von, bis], werte: [{v, farbe, t}], ohneX }
 */
export function balken(o) {
  const W = o.w, H = o.h || 140, L = 30, T = 8, B = o.ohneX ? 6 : 24;
  const n = Math.max(1, o.werte.length), bw = (W - L) / n, py = v => T + (1 - Math.min(v, o.max) / o.max) * (H - T - B);
  let s = `<svg class="diagramm" viewBox="0 0 ${W} ${H}" width="${W}" height="${H}" role="img" aria-label="${esc(o.titel || tr("Balken"))}">`;
  if (o.band) s += `<rect x="${L}" y="${py(o.band[1]).toFixed(1)}" width="${W - L}" height="${(py(o.band[0]) - py(o.band[1])).toFixed(1)}" fill="var(--zielband)"/>`;
  for (const v of (o.yt || [])) s += `<line x1="${L}" x2="${W}" y1="${py(v).toFixed(1)}" y2="${py(v).toFixed(1)}" stroke="var(--linie)"/><text x="${L - 6}" y="${(py(v) + 5).toFixed(1)}" text-anchor="end">${esc(v)}</text>`;
  o.werte.forEach((w, i) => {
    const bb = Math.min(28, bw * .62), x = L + i * bw + (bw - bb) / 2;
    if (w.v > 0) s += `<rect x="${x.toFixed(1)}" y="${py(w.v).toFixed(1)}" width="${bb.toFixed(1)}" height="${Math.max(0, H - B - py(w.v)).toFixed(1)}" rx="3" fill="${w.farbe}"/>`;
    if (w.t && !o.ohneX && (bw >= 46 || i % 2 === 0)) s += `<text x="${(x + bb / 2).toFixed(1)}" y="${H - 5}" text-anchor="middle">${esc(w.t)}</text>`;
  });
  if (o.leer) s += `<text x="${(L + W) / 2}" y="${(T + H - B) / 2}" text-anchor="middle">${esc(o.leer)}</text>`;
  return s + `</svg>`;
}

/**
 * Temperaturkurve in Messung (Linie) und „am Soll“ (breites, blasses Band) teilen. Im Band um das Soll meldet die
 * Maschine den Sollwert statt einer Messung. am: Reihe
 * kessel.*.am_soll (1 s: true/false/null, Minute: Anteil 0…1); eine Minute zählt nur mit Anteil 0 als Messung.
 * Gibt die Reihen für linien() zurück und ob ein Abschnitt am Soll vorkommt.
 */
export function amSollReihen(punkte, am, farbe, breite) {
  const an = i => { const a = am?.[i]; return a === true || (typeof a === "number" && a > 0); };
  const fest = [], soll = [];
  let hat = false;
  for (let i = 0; i < punkte.length; i++) {
    const [x, y] = punkte[i];
    const s = an(i);
    hat ||= s && y != null;
    fest.push([x, s ? null : y]);
    // Übergänge verbinden: der gestrichelte Abschnitt beginnt und endet am Nachbarpunkt
    soll.push([x, s || (i > 0 && an(i - 1)) || (i + 1 < punkte.length && an(i + 1)) ? y : null]);
  }
  const r = [{ punkte: fest, farbe, breite }];
  if (hat) r.push({ punkte: soll, farbe, breite: 8, deckkraft: .35 });
  return { reihen: r, hat };
}
/** Titel der Temperaturkarte (Jetzt, Verlauf). kw: Kaffeewerte im Diagramm. Kein „stabil“ mehr: Im Band um das
 *  Soll misst die Maschine nicht, sie meldet das Soll. */
export function kurvenTitel(kw) {
  const k = w("kessel.kaffee.am_soll") === true ? w("kessel.kaffee.am_soll_seit") : null;
  const d = w("kessel.dampf.am_soll") === true ? w("kessel.dampf.am_soll_seit") : null;
  if (k && (d || w("kessel.dampf.an") === false)) return tr("Am Soll seit {a}", { a: uhr(d && d > k ? d : k) });
  if (k) return tr("Kaffee am Soll seit {a}", { a: uhr(k) });
  const lo = Math.min(...kw), hi = Math.max(...kw);
  return lo === hi ? tr("Kaffee {a}", { a: tText(lo) }) : tr("Kaffee {a} bis {b}", { a: tZahl(lo), b: tText(hi) });
}
export const AM_SOLL_LEGENDE = `<p class="kartenunter" style="margin:6px 0 0"><svg width="24" height="8" aria-hidden="true" style="vertical-align:middle;margin-right:6px"><line x1="4" x2="20" y1="4" y2="4" stroke="var(--leise)" stroke-width="8" stroke-linecap="round" opacity=".5"/></svg>${tr("am Soll")}${info(tr("Am Soll meldet die Maschine nur den Sollwert, keine genaue Temperatur."), tr("Am Soll"))}</p>`;

/** Schöne Gitterwerte für Temperaturen: Soll-Werte bevorzugt. */
export function tempTicks(lo, hi, extra = []) {
  const t = [];
  const schritt = hi - lo > 60 ? 40 : hi - lo > 25 ? 10 : 5;
  for (let v = Math.ceil(lo / schritt) * schritt; v <= hi; v += schritt) t.push(v);
  for (const e of extra) if (e != null && e >= lo && e <= hi && !t.some(x => Math.abs(x - e) < schritt * .45)) t.push(e);
  return t.sort((a, b) => a - b);
}

/** Index des ersten Zeitpunkts, an dem eine der Reihen einen Wert hat (vorne leere Zeit abschneiden, z. B. nach
 *  einem Neustart von N). Ohne Werte 0. */
export function ersterWert(...reihen) {
  let i0 = Infinity;
  for (const r of reihen) {
    const i = (r || []).findIndex(v => v != null);
    if (i >= 0) i0 = Math.min(i0, i);
  }
  return i0 === Infinity ? 0 : i0;
}
