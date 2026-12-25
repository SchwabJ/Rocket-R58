// Sprache der ganzen Maschine: Einstellung „sprache“ der Hauptplatine (Einstellungen › Region oder am großen Display):
// 0 Italiano, 1 English, 2 Deutsch, 3 Français, 4 Svenska. Die App folgt ihr (zustand.sprache) und hat keine eigene zweite Einstellung. Ohne
// Hauptplatine gilt die zuletzt bekannte Sprache, sonst Deutsch.
//
// Der deutsche Text ist der Schlüssel: t("Kessel aus"), mit Platzhaltern t("vor {min} min", { min }). Fehlt eine Übersetzung,
// erscheint Deutsch. Geladen wird nur das Wörterbuch der eingestellten Sprache (daten/sprache/<code>.json, erzeugt von
// werkzeuge/sprache/sprache.py), vor allem anderen (await auf Modulebene). Bei einem Wechsel lädt die App neu.
// t() liefert reinen Text; die Wörterbücher enthalten kein < > & ", deshalb ist er in HTML und Attributen so sicher wie der
// deutsche Text. Platzhalter maskiert der Aufrufer wie bisher (esc).
import { gradText } from "./einheiten.js";

export const SPRACHEN = ["it", "en", "de", "fr", "sv"];   // Stelle = Wert der Einstellung
const LOCALE = { de: "de-DE", en: "en-GB", it: "it-IT", fr: "fr-FR", sv: "sv-SE" };
const ABLAGE = "r58.sprache";
const imBrowser = typeof document !== "undefined" && typeof localStorage !== "undefined";

let code = "de", W = {}, muster = [];
/** Eingestellte und geladene Sprache ("de", "en" …). */
export const sprache = () => code;
export const locale = () => LOCALE[code];

/** FNV-1a über die UTF-8-Bytes, die oberen 30 Bit, sechs Stellen zur Basis 36: der Schlüssel in daten/sprache/schluessel.json. */
export function kurz(s) {
  let h = 0x811c9dc5;
  for (const b of new TextEncoder().encode(s)) h = Math.imul(h ^ b, 0x01000193) >>> 0;
  return (h >>> 2).toString(36).padStart(6, "0");
}
// Zweite Sicherung neben der Prüfung des Werkzeugs: Aus dem Wörterbuch kann nie Markup entstehen
const harmlos = s => String(s).replace(/</g, "‹").replace(/>/g, "›").replace(/&/g, "+").replace(/"/g, "”").replace(/`/g, "’");
const einsetzen = (s, werte) => !werte ? s : s.replace(/\{(\w+)\}/g, (alles, n) => Object.hasOwn(werte, n) ? String(werte[n]) : alles);
const nachschlagen = s => { const x = W[kurz(s)]; return x === undefined ? null : x; };

/** Übersetzung eines Textes der App. */
export function t(deutsch, werte) {
  return einsetzen(code === "de" ? deutsch : nachschlagen(deutsch) ?? deutsch, werte);
}
/** Mehrzahl: tn(n, "{n} Bezug", "{n} Bezüge"). Französisch zählt auch 0 als Einzahl. */
export function tn(n, eins, viele, werte) {
  const einzahl = code === "fr" ? Math.abs(n) < 2 : Math.abs(n) === 1;
  return t(einzahl ? eins : viele, { n: zahlText(n), ...werte });
}

// ------------------------------------------------------------------ Zahlen, Datum, Uhrzeit
export const zahlText = (v, nk) => Number(v).toLocaleString(LOCALE[code], nk == null ? {} : { minimumFractionDigits: nk, maximumFractionDigits: nk }).replace("-", "−");
export const datumText = (d, form) => new Date(d).toLocaleDateString(LOCALE[code], form);
export const zeitText = (d, form = { hour: "numeric", minute: "2-digit" }) => new Date(d).toLocaleTimeString(LOCALE[code], form);

// ------------------------------------------------------------------ Sätze vom ESP
// Der ESP schreibt Deutsch. Übersetzt wird nur die Anzeige (nie die Antwort selbst, der Code vergleicht deutsche Texte):
// erst der ganze Satz, dann mit Zahlen als {0}, {1} …, dann die Muster mit Namen ({s0} …).
const ZAHL = /(?<![A-Za-z0-9_])[-−]?\d+(?:[.,]\d+)?/g;
const komma = z => code === "en" ? z.replace(",", ".") : z.replace(".", ",");
function satz(s, tiefe) {
  let x = nachschlagen(s);
  if (x != null) return x;
  const zahlen = [], norm = s.replace(ZAHL, z => `{${zahlen.push(z) - 1}}`);
  if (zahlen.length && (x = nachschlagen(norm)) != null) return x.replace(/\{(\d+)\}/g, (a, i) => i < zahlen.length ? komma(zahlen[i]) : a);
  if (tiefe < 2) for (const [re, namen, ziel] of muster) {
    const m = re.exec(s);
    if (m) return ziel.replace(/\{s(\d)\}/g, (a, i) => { const k = namen.indexOf(i); return k < 0 ? a : satz(m[k + 1], tiefe + 1) ?? m[k + 1]; });
  }
  return null;
}
/** Satz vom ESP (Fehlerhilfe, Meldung, Journal, Vertrag, Ablehnung) in der Sprache und der Temperatureinheit der App. */
export function kernText(s) {
  if (typeof s !== "string" || !s) return s;
  let u = gradText(s);   // erst umrechnen: Unterschiede erkennt einheiten.js an deutschen Wörtern
  if (code === "de") return u;
  const f = u.includes("°F");
  if (f) u = u.replaceAll("°F", "°C");
  const x = satz(u, 0) ?? u;
  return f ? x.replaceAll("°C", "°F") : x;
}

// ------------------------------------------------------------------ Laden und Folgen
async function holen(url, ms = 6000) {
  const ab = new AbortController(), uhr = setTimeout(() => ab.abort(), ms);
  try {
    const r = await fetch(url, { signal: ab.signal });
    // Auch die Ablehnung zu Ende lesen: Ein liegengelassener Körper hält auf dem ESP eine Verbindung besetzt
    if (!r.ok) { await r.text().catch(() => {}); throw Object.assign(new Error(`HTTP ${r.status}`), { status: r.status }); }
    return await r.json();
  } finally { clearTimeout(uhr); }
}
/** Wörterbuch übernehmen: { _t: { Prüfwert: Übersetzung }, _m: [[deutsches Muster, Übersetzung] …] }. */
export function woerterbuch(sprachcode, daten) {
  code = LOCALE[sprachcode] ? sprachcode : "de";
  W = {}; muster = [];
  for (const [k, v] of Object.entries(daten?._t || {})) if (typeof v === "string") W[k] = harmlos(v);
  for (const [de, ziel] of daten?._m || []) {
    const namen = [];
    const re = de.split(/\{s(\d)\}/).map((teil, i) => i % 2 ? (namen.push(teil), "(.+?)") : teil.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")).join("");
    muster.push([new RegExp(`^${re}$`), namen, harmlos(ziel)]);
  }
}
const pfad = c => new URL(`./daten/sprache/${c}.json`, import.meta.url).href;
/** Schlüsselliste und Übersetzungen holen und zusammensetzen; scheitert, wenn beide nicht zum selben Stand gehören. */
async function woerterHolen(c) {
  const [s, w] = await Promise.all([holen(pfad("schluessel")), holen(pfad(c))]);
  if (s.v !== w.v) throw new Error("Wörterbuch passt nicht zur Schlüsselliste");
  const t = {};
  w.t.forEach((v, i) => { t[s.k.slice(6 * i, 6 * i + 6)] = v; });
  return { _t: t, _m: w._m };
}
async function laden(c) {
  if (c === "de") { woerterbuch("de"); return true; }
  try { woerterbuch(c, await woerterHolen(c)); return true; } catch { return false; }
}

// Seiten, auf denen ein Neuladen etwas unterbräche (Aufspielen, Einrichtung, Service): Dort wartet der Wechsel, bis man sie verlässt
const BESCHAEFTIGT = /^#\/(platine-software|platine-aufspielen|platine-einrichtung|platine-service|einrichtung|inbetrieb|service)\b/;
let ziel = null, pause = 0, holt = false;
function wechseln() {
  if (ziel === null || ziel === code || BESCHAEFTIGT.test(location.hash) || document.querySelector(".blatt-grund")) return;
  location.reload();
}
/** Aus jedem Zustand (app.js): zustand.sprache ist "de", "en" … oder null (unbekannt, dann bleibt die zuletzt bekannte).
 *  Kein eigener Abruf: Die Sprache kommt mit dem Zustand, auch wenn am großen Display umgestellt wird. */
export async function spracheMelden(c) {
  if (!imBrowser || !LOCALE[c] || holt) return;
  if (c === ziel || c === code) { ziel = c; merken(c); wechseln(); return; }
  if (Date.now() < pause) return;
  holt = true;
  try {
    // Erst laden, dann merken: Ohne Wörterbuch bliebe die App nach dem Neuladen deutsch und lüde endlos neu
    if (c !== "de") await woerterHolen(c);
    if (merken(c)) { ziel = c; wechseln(); }   // ohne Speicher gälte nach dem Neuladen Deutsch: dann nicht neu laden
  } catch { pause = Date.now() + 60000; } finally { holt = false; }
}
function merken(c) { try { localStorage.setItem(ABLAGE, c); return true; } catch { return false; } }

if (imBrowser) {
  let gemerkt = "de";
  try { gemerkt = localStorage.getItem(ABLAGE) || "de"; } catch { /* ohne Speicher Deutsch */ }
  await laden(LOCALE[gemerkt] ? gemerkt : "de");
  document.documentElement.lang = code;
  window.addEventListener("hashchange", () => wechseln());
}
