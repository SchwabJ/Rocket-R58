// Tauschformat der Rezepte (seiten/rezepte.js): ausgeben, einlesen, planen. Ohne DOM, damit es ohne Browser prüfbar ist.
// Eingelesenes ist fremd: Jedes Rezept wird aus einer festen Feldliste neu aufgebaut, Unbekanntes fällt weg.
import { t } from "./sprache.js";
export const FORMAT = "espresso-rezepte", VERSION = 1;
export const GRENZE = 128 * 1024, HOECHSTENS = 100;   // Bytes je Datei, Rezepte je Datei

const TEXTE = { kurzname: 16, bohne: 40, roester: 40, roestdatum: 10, getraenk: 24, mahlgrad: 16, notiz: 120 };
const GRAMM = ["dosis_g", "ausbeute_g"];
const GANZ = { kaffee_soll: [40, 100], dampf_soll: [40, 126] };   // wie der Kern (n_rezepte.c)
const PAAR = ["ziel_von_s", "ziel_bis_s"];
const VORBR = { vorbruehen_ms: [500, 8000], vorbruehen_pause_ms: [500, 10000] };
const ENDE = ["aus", "gewicht", "verhaeltnis", "zeit", "zuerst"];
const FELDER = [...Object.keys(TEXTE), ...GRAMM, ...PAAR, ...Object.keys(GANZ), "vorbruehen_an", ...Object.keys(VORBR), "ende_art", "ende_s"];

const objekt = x => x !== null && typeof x === "object" && !Array.isArray(x);
const ganz = (x, lo, hi) => Number.isInteger(x) && x >= lo && x <= hi;
const gramm = x => typeof x === "number" && x > 0 && x <= 6553.5 && Math.abs(x * 10 - Math.round(x * 10)) < 1e-6;
const datumOk = s => /^\d{4}-\d\d-\d\d$/.test(s) && !Number.isNaN(Date.parse(s)) && new Date(s).toISOString().startsWith(s);
function textOk(x, feld) {
  if (typeof x !== "string" || [...x].length > TEXTE[feld]) return false;
  if ((feld === "notiz" ? /[\u0000-\u0009\u000b-\u001f\u007f]/ : /[\u0000-\u001f\u007f]/).test(x)) return false;
  return feld !== "roestdatum" || datumOk(x);
}

/** Ein fremdes Objekt → { rezept, ausgelassen }; rezept null ohne brauchbaren Kurznamen. */
function pruefen(q) {
  if (!objekt(q)) return { rezept: null, ausgelassen: 0 };
  const hat = k => Object.hasOwn(q, k) && q[k] !== null && q[k] !== "";
  if (!hat("kurzname") || !textOk(q.kurzname, "kurzname") || !q.kurzname.trim()) return { rezept: null, ausgelassen: 0 };
  const r = {};
  let ausgelassen = 0;
  for (const k of Object.keys(TEXTE)) if (hat(k)) { if (textOk(q[k], k)) r[k] = q[k]; else ausgelassen++; }
  for (const k of GRAMM) if (hat(k)) { if (gramm(q[k])) r[k] = q[k]; else ausgelassen++; }
  for (const [k, [lo, hi]] of Object.entries(GANZ)) if (hat(k)) { if (ganz(q[k], lo, hi)) r[k] = q[k]; else ausgelassen++; }
  if (PAAR.some(hat)) {
    const [v, b] = PAAR.map(k => q[k]);
    if (ganz(v, 10, 60) && ganz(b, 10, 60) && v < b) { r.ziel_von_s = v; r.ziel_bis_s = b; } else ausgelassen++;
  }
  if (hat("vorbruehen_an")) {
    const zeiten = Object.entries(VORBR).every(([k, [lo, hi]]) => ganz(q[k], lo, hi));
    if (q.vorbruehen_an === false) r.vorbruehen_an = false;
    else if (q.vorbruehen_an === true && zeiten) { r.vorbruehen_an = true; for (const k in VORBR) r[k] = q[k]; }
    else ausgelassen++;
  }
  if (hat("ende_art")) { if (ENDE.includes(q.ende_art)) r.ende_art = q.ende_art; else ausgelassen++; }
  if (hat("ende_s")) { if (ganz(q.ende_s, 3, 180)) r.ende_s = q.ende_s; else ausgelassen++; }
  return { rezept: r, ausgelassen };
}

/** Text der Datei für diese Rezepte (aus GET rezepte): ohne Nummern, ohne Leeres. */
export function ausgeben(rezepte) {
  const liste = rezepte.map(r => Object.fromEntries(FELDER.filter(k => r[k] != null).map(k => [k, r[k]])));
  return JSON.stringify({ format: FORMAT, version: VERSION, rezepte: liste }, null, 1);
}

export function dateiname(rezepte) {
  if (rezepte.length !== 1) return "rezepte.json";
  const n = String(rezepte[0].kurzname ?? "").replace(/[^\p{L}\p{N}]+/gu, "-").replace(/^-+|-+$/g, "");
  return t("{a}.rezept.json", { a: n || "rezept" });
}

export const zuGross = bytes => bytes > GRENZE;
export const GROSS_TEXT = t("Zu groß: höchstens {a} KB.", { a: GRENZE / 1024 });

/** { rezepte, uebersprungen, ausgelassen } oder { fehler } mit einem verständlichen Satz. */
export function einlesen(text) {
  if (zuGross(new TextEncoder().encode(text).length)) return { fehler: GROSS_TEXT };
  let d;
  try { d = JSON.parse(text); } catch { return { fehler: t("Das ist keine Rezeptdatei (kein lesbares JSON).") }; }
  if (!objekt(d) || d.format !== FORMAT || !Array.isArray(d.rezepte)) return { fehler: t("Das ist keine Rezeptdatei.") };
  if (d.version !== VERSION) return { fehler: d.version > VERSION ? t("Die Datei ist aus einer neueren Version.") : t("Die Datei ist aus einer unbekannten Version.") };
  if (d.rezepte.length > HOECHSTENS) return { fehler: t("Zu viele Rezepte in einer Datei (höchstens {HOECHSTENS}).", { HOECHSTENS }) };
  const rezepte = [];
  let uebersprungen = 0, ausgelassen = 0;
  for (const q of d.rezepte) {
    const p = pruefen(q);
    if (p.rezept) rezepte.push(p.rezept); else uebersprungen++;
    ausgelassen += p.ausgelassen;
  }
  if (!rezepte.length) return { fehler: t("In der Datei ist kein brauchbares Rezept.") };
  return { rezepte, uebersprungen, ausgelassen };
}

const inhalt = r => JSON.stringify(FELDER.slice(1).map(k => r[k] ?? null));
const kurz = (name, zusatz) => [...name].slice(0, TEXTE.kurzname - zusatz.length).join("").trimEnd() + zusatz;

/** Was kommt hinzu? Nichts wird überschrieben: Gleiches (Name und Inhalt) fällt weg, gleicher Name mit anderem Inhalt
 *  bekommt „ (2)“. → { neu, gleich: [Namen], zuviel } */
export function planen(neue, vorhanden, max) {
  const alle = [...vorhanden], neu = [], gleich = [];
  let zuviel = 0;
  for (const r of neue) {
    const gleicherName = x => x.kurzname === r.kurzname || /\s\(\d+\)$/.test(x.kurzname) && x.kurzname === kurz(r.kurzname, x.kurzname.match(/\s\(\d+\)$/)[0]);
    if (alle.some(x => gleicherName(x) && inhalt(x) === inhalt(r))) { gleich.push(r.kurzname); continue; }
    if (alle.length >= max) { zuviel++; continue; }
    let name = r.kurzname;
    for (let n = 2; alle.some(x => x.kurzname === name); n++) name = kurz(r.kurzname, ` (${n})`);
    const x = { ...r, kurzname: name };
    alle.push(x);
    neu.push(x);
  }
  return { neu, gleich, zuviel };
}
