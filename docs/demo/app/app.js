// Rocket R58 – Weboberfläche von N. Kern: Zustand, Verbindung (SSE mit Rückfall), Router, Formatierung, Absichten.
// Labels, Einheiten und Regeln kommen aus /api/v1/vertrag (dem Protokoll) bzw. dem Zustand.
// Die Oberfläche zeigt keine Status-Marker und keine Sperrgründe (docs/schnittstellen.md §8).
import { einheitenSetzen, einheit, istF, tWert, tZurueck, dWert, dZurueck, tStellen } from "./einheiten.js";
import { bewegungStarten } from "./bewegung.js";
import { verlaufReihenfolge, verlaufOrdnen, ziehenStarten } from "./reihenfolge.js";
import { linsenPruefen } from "./bewegung.js";
import { halten } from "./halter.js";
import { t as tr, locale, sprache, kernText, spracheMelden } from "./sprache.js";

export const S = {
  vertrag: null, zustand: null, system: null,
  wdef: {}, adef: {}, rdef: {},
  regeln: null,          // zuletzt gelesene Regeln, eine Kopie für alle Seiten (api() füllt sie, siehe regelnNeu)
  empfangen: 0,          // lokale Empfangszeit des letzten Zustands (nur für „Keine Verbindung“)
  sse: null, abfrage: null,
  schlaeft: false, neuUhr: null,   // Tab lange verdeckt (siehe „Schlaf“); geplanter neuer Versuch für den Strom
  hoerer: new Set(),     // Rückrufe bei neuem Zustand
  ereignisHoerer: new Set(),
  gesendet: new Map(),   // Absichten aus diesem Browser: id → art (für die kurze Meldung, wenn sie scheitert)
};

// ------------------------------------------------------------------ Hilfen
export const $ = (sel, el = document) => el.querySelector(sel);
export function esc(s) {
  return String(s ?? "").replace(/[&<>"']/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
}
// Solange ein Finger auf einem Bereich liegt, wird dieser Bereich nicht neu gezeichnet: Sonst verschwindet der Knopf zwischen
// Drücken und Loslassen, und der Tipp geht verloren (schnelle − und +, während gerade ein neuer Zustand kommt).
let gedrueckt = null, druckUhr = null;
const spaeter = new Map();
export function setHTML(el, html) {
  if (!el) return;
  spaeter.delete(el);
  if (el._html === html) return;
  if (gedrueckt && el.contains(gedrueckt)) { spaeter.set(el, html); return; }
  el.innerHTML = html; el._html = html;
}
function losgelassen(ms) {
  clearTimeout(druckUhr);
  druckUhr = setTimeout(() => { gedrueckt = null; for (const [el, html] of [...spaeter]) setHTML(el, html); }, ms);
}
document.addEventListener("pointerdown", e => { clearTimeout(druckUhr); gedrueckt = e.target; }, true);
document.addEventListener("click", () => { gedrueckt = null; losgelassen(0); }, true);   // der Klick selbst darf sofort zeichnen
document.addEventListener("pointerup", () => losgelassen(400), true);                    // losgelassen ohne Klick (gewischt)
document.addEventListener("pointercancel", () => losgelassen(0), true);
export const tZahl = (c, nk = 0) => zahl(tWert(c), tStellen(nk));
/** Temperatur (absolut, aus °C) mit Einheit in der gewählten Einheit. */
export const tText = (c, nk = 0) => `${tZahl(c, nk)}\u00a0${einheit()}`;
/** Temperaturunterschied mit Einheit. */
export const dText = (d, nk = 0) => `${zahl(dWert(d), nk)}\u00a0${einheit()}`;
/** Ein Eintrag des Vertrags (Wert, Absicht, Regel) in der Anzeige: ist er in °C, rechnet er um. d.diff: ein Unterschied. */
export function anzeigeVon(d) {
  const e = d?.einheit || "", grad = e.startsWith("°C"), diff = !!d?.diff || e.includes("/");
  return { grad, einheit: grad ? e.replace("°C", einheit()) : kernText(e), zu: !grad ? v => v : diff ? dWert : tWert, von: !grad ? v => v : diff ? dZurueck : tZurueck };
}
export function zahl(v, nk = 0) {
  if (v === null || v === undefined || Number.isNaN(v)) return "–";
  return Number(v).toLocaleString(locale(), { minimumFractionDigits: nk, maximumFractionDigits: nk }).replace("-", "−");   // Minuszeichen
}
const p2 = n => String(n).padStart(2, "0");
export function zeitHM(ms) { if (ms == null) return "–"; const d = new Date(ms); return `${p2(d.getHours())}:${p2(d.getMinutes())}`; }
export function zeitHMS(ms) { if (ms == null) return "–"; const d = new Date(ms); return `${p2(d.getHours())}:${p2(d.getMinutes())}:${p2(d.getSeconds())}`; }
/** Uhrzeit wie gesprochen: „6:43“ (ohne führende Null). ms oder ISO-Text (Ortszeit von N). */
export function uhr(x) {
  if (x == null) return "–";
  if (typeof x === "string") { const m = /(?:T|^)(\d\d):(\d\d)/.exec(x); return m ? `${Number(m[1])}:${m[2]}` : x; }
  const d = new Date(x); return `${d.getHours()}:${p2(d.getMinutes())}`;
}
export const WT = [tr("So"), tr("Mo"), tr("Di"), tr("Mi"), tr("Do"), tr("Fr"), tr("Sa")];
export function datumKurz(ms) { const d = new Date(ms); return `${WT[d.getDay()]} ${sprache() === "de" ? `${d.getDate()}.${d.getMonth() + 1}.` : d.toLocaleDateString(locale(), { day: "numeric", month: "numeric" })}`; }
export function isoZuMs(iso) { if (!iso) return null; const t = Date.parse(iso); return Number.isNaN(t) ? null : t; }
export function isoHM(iso) { if (!iso) return "–"; const m = /T(\d\d):(\d\d)/.exec(iso); return m ? `${m[1]}:${m[2]}` : iso; }
/** Tag relativ zur Zeit von N: „heute“, „morgen“ oder „Mo“. */
export function tagText(ms, jetzt) {
  const a = new Date(ms), b = new Date(jetzt ?? S.zustand?.ms ?? Date.now());
  const tage = Math.round((new Date(a.getFullYear(), a.getMonth(), a.getDate()) - new Date(b.getFullYear(), b.getMonth(), b.getDate())) / 86400000);
  if (tage === 0) return tr("heute");
  if (tage === 1) return tr("morgen");
  if (tage === -1) return tr("gestern");
  return WT[a.getDay()];
}
/** Was der Zeitplan gerade tut: {text, kurz}. Zeile auf Maschine und unter Einstellungen */
export function zeitplanStand() {
  const p = w("plan.naechster"), a = S.zustand?.absichten, gross = t => t ? t[0].toUpperCase() + t.slice(1) : t;
  if (!S.zustand) return { text: "", kurz: "" };
  if (a?.abwesend_bis?.aktuell) return { text: tr("Pausiert"), kurz: tr("Pausiert") };
  if (a?.zeitplan_aktiv?.aktuell === false) return { text: tr("Plan aus"), kurz: tr("Plan aus") };
  if (!p) return { text: tr("Kein Plan"), kurz: tr("Kein Plan") };
  const termin = `${gross(tagText(p.ms, S.zustand.ms))} ${uhr(p.zeit)}`;
  return { text: p.art === "ein" && p.bereit_um ? `${gross(tagText(p.ms, S.zustand.ms))}, ${tr("bereit um")} ${uhr(p.bereit_um)}` : termin, kurz: termin };
}
export function dauerText(s, kurz = false) {
  if (s == null) return "–";
  s = Math.max(0, Math.round(s));
  // Zahl und Einheit mit geschütztem Leerzeichen: sie brechen nie getrennt um
  if (s < 60) return `${s}\u00a0s`;
  const m = Math.round(s / 60);
  if (m < 60) return `${m}\u00a0min`;
  const h = Math.floor(m / 60), r = m % 60;
  if (h < 48 || kurz) return r ? `${h}\u00a0h ${r}\u00a0min` : `${h}\u00a0h`;
  return tr("{a}\u00a0Tage", { a: Math.round(h / 24) });
}
export function vorText(ms, jetzt) {
  if (ms == null) return "–";
  const s = Math.max(0, (jetzt - ms) / 1000);
  if (s < 60) return tr("gerade eben");
  if (s < 3600) return tr("vor {a} min", { a: Math.round(s / 60) });
  if (s < 86400) return tr("vor {a}", { a: dauerText(s, true) });
  return datumKurz(ms) + " " + zeitHM(ms);
}

// Anzeigenamen für Aufzählungswerte. Unbekannte Werte erscheinen roh.
const ENUM_TEXT = {
  "maschine.zustand": { aus: tr("Aus"), start: tr("Startet"), standby: tr("Standby"), eco: "ECO", aufheizen: tr("Heizt auf"), bereit: tr("Bereit"), bezug: tr("Bezug"), fehler: tr("Fehler"), unbekannt: tr("Unbekannt") },
  "bereitschaft.phase": { aus: tr("aus"), aufheizen: tr("Kessel heizen auf"), gruppe: tr("Durchwärmen"), bereit: tr("bereit"), kuehlt: tr("Kühlt ab") },
  "maschine.einheit": { C: "°C", F: "°F" },
  "box.freigabe": { unscharf: tr("nicht freigegeben"), scharf: tr("freigegeben"), unbeaufsichtigt: tr("unbeaufsichtigt") },
  "bezug.letzter.urteil": { kurz: tr("zu kurz"), ziel: tr("im Ziel"), lang: tr("zu lang"), warnung: tr("zu lang") },
};
export function enumText(id, v) { return (ENUM_TEXT[id] && ENUM_TEXT[id][v]) || kernText(String(v)); }
export const KLASSE_TEXT = { bezug: tr("Bezug"), spuelen: tr("Spülen"), geste: tr("Geste"), reinigung: tr("Reinigung"), wasser: tr("Wasser") };
export const BEWERTUNG_TEXT = ENUM_TEXT["bezug.letzter.urteil"];
export const HERKUNFT_TEXT = { gemessen: tr("gemessen"), abgeleitet: tr("abgeleitet"), geschaetzt: tr("geschätzt") };
export function statusBadge() { return ""; }

// ------------------------------------------------------------------ Temperaturunterschiede in °C
// Protokoll und API nennen Unterschiede „K“. Die App zeigt überall °C: umgesetzt wird hier, an einer Stelle,
// einmal für den ganzen Vertrag (nur unsere Kopie, die API bleibt). K1, Kp, kWh, kΩ sind keine Temperatureinheit.
const KELVIN = /(?<![A-Za-z_])K(?![A-Za-z0-9_äöüÄÖÜ])/g;
export function gradVertrag(v) {
  for (const liste of [v.werte, v.absichten, v.regeln]) for (const d of liste || []) {
    if (String(d.einheit || "").replace(KELVIN, "") !== String(d.einheit || "")) d.diff = true;   // Unterschiede rechnen in °F anders als Temperaturen
    for (const feld of ["einheit", "label", "text", "hinweis"]) if (typeof d[feld] === "string") d[feld] = d[feld].replace(KELVIN, "°C");
    for (const feld of ["label", "text", "hinweis"]) if (typeof d[feld] === "string") d[feld] = tr(d[feld]);   // Vertragstexte in der Sprache der App
  }
}

// ------------------------------------------------------------------ Werte
export function eintrag(id) { return S.zustand?.werte?.[id] || { wert: null, status: S.wdef[id]?.status || "offen", herkunft: null, ms: null }; }
export function nutzbar(id) { const e = eintrag(id); return (e.status === "belegt" || e.status === "wahrscheinlich") && e.wert !== null && e.wert !== undefined; }
export function w(id) { const e = eintrag(id); return (e.status === "belegt" || e.status === "wahrscheinlich") ? e.wert : null; }
export function veraltet(id) {
  const e = eintrag(id);
  return e.herkunft === "gemessen" && e.ms != null && S.zustand && (S.zustand.ms - e.ms > 3000);
}
export function hinweisVon() { return ""; }
// Wert als Text ohne HTML
export function formatWert(id, v, opt = {}) {
  const d = S.wdef[id] || {};
  if (v === null || v === undefined) return "–";
  switch (d.typ) {
    case "float": return zahl(anzeigeVon(d).zu(v), anzeigeVon(d).grad && !d.diff ? tStellen(opt.nk ?? 0) : opt.nk ?? 0);
    case "int": return (d.einheit === "s" && opt.dauer !== false) ? dauerText(v) : zahl(anzeigeVon(d).zu(v), 0);
    case "bool": return v ? (opt.ja || tr("ja")) : (opt.nein || tr("nein"));
    case "enum": return enumText(id, v);
    case "datetime": return opt.datum ? String(v).replace("T", " ").slice(0, 16) : isoHM(v);
    case "objekt": return "…";
    default: return String(v);
  }
}
// Wert als HTML: Zahl mit Einheit, ohne Wert ein schlichtes „–“, Schätzwerte mit „geschätzt“
export function wertHTML(id, opt = {}) {
  const e = eintrag(id), d = S.wdef[id] || {};
  const leerStatus = e.status === "hypothese" || e.status === "offen" || e.status === "geplant";
  if (leerStatus || e.wert === null || e.wert === undefined) return `<span class="leer">–</span>`;
  const t = formatWert(id, e.wert, opt);
  const einheit = opt.einheit === false ? "" : (d.typ === "int" && d.einheit === "s" && opt.dauer !== false) ? "" : anzeigeVon(d).einheit;
  const alt = veraltet(id) ? tr(" alt") : "";
  // Prognosen und Schätzungen (herkunft „geschaetzt“) tragen einen kleinen Zusatz statt eines Näherungszeichens (Konzept §2)
  const gs = e.herkunft === "geschaetzt" && opt.geschaetzt !== false ? `<span class="geschaetzt">${tr("geschätzt")}</span>` : "";
  return `<span class="wertspan${alt}">${esc(t)}${einheit ? `<span class="einheit">${esc(einheit)}</span>` : ""}${gs}</span>`;
}
export function label(id) { return S.wdef[id]?.label || id; }

// ------------------------------------------------------------------ API
let regelNr = 0, regelStand = 0;
/** Antwort auf /api/v1/regeln übernehmen. nr: Reihenfolge der Anfragen; eine überholte Antwort dreht nichts zurück. */
function regelnNeu(daten, nr) {
  if (!daten || typeof daten !== "object" || nr < regelStand) return;
  regelStand = nr;
  const neu = JSON.stringify(S.regeln) !== JSON.stringify(daten);
  S.regeln = daten;
  aussehenSetzen(daten["web.aussehen"]);
  if (!einheitenPruefen() && neu && S.zustand) benachrichtigen();
}
/** Einheiten aus Regeln und Zustand; beide kommen beim Start in beliebiger Reihenfolge. true: umgestellt, die Seite ist neu gebaut. */
function einheitenPruefen() {
  if (!S.regeln) return false;
  // Zeigt Rockets Software selbst °F, kommen die Temperaturen schon so an: dann nicht noch einmal umrechnen
  const schonF = S.zustand?.werte?.["maschine.einheit"]?.wert === "F";
  if (!einheitenSetzen(schonF ? "C" : S.regeln["anzeige.temperatur"], S.regeln["anzeige.druck"])) return false;
  einheitenNeu();
  return true;
}
/** Verlangt das Gerät das Kennwort (web/zugang.js), kommt erst die Anmeldung, dann geht die Anfrage noch einmal hinaus. */
export async function mitKennwort(anfrage, vonHand) {
  try { return await anfrage(); } catch (e) {
    if (e.status !== 401 || !await (await import("./zugang.js")).anmelden(vonHand)) throw e;
    return anfrage();
  }
}
/** opt.still: nie nach dem Kennwort fragen (Angaben, die eine Seite nur nebenbei zeigt). */
export const api = (pfad, opt = {}) => opt.still ? anfragen(pfad, opt) : mitKennwort(() => anfragen(pfad, opt), (opt.methode || "GET") !== "GET");
async function anfragen(pfad, opt) {
  const nr = pfad === "/api/v1/regeln" ? ++regelNr : 0;
  const init = { method: opt.methode || "GET", headers: {} };
  if (opt.koerper !== undefined) { init.body = JSON.stringify(opt.koerper); init.headers["Content-Type"] = "application/json"; }
  const ctrl = new AbortController();
  const t = setTimeout(() => ctrl.abort(), opt.timeout || 8000);
  init.signal = ctrl.signal;
  try {
    const r = await fetch(pfad, init);
    let daten = null;
    try { daten = await r.json(); } catch { daten = null; }
    if (!r.ok) { const e = new Error(daten?.fehler || tr("Fehler vom Gerät ({status})", { status: r.status })); e.status = r.status; e.daten = daten; throw e; }
    // Jede Antwort mit den Regeln (Lesen und Schreiben, von jeder Seite) gilt für alle Seiten, auch fürs Aussehen der App
    if (nr) regelnNeu(daten, nr);
    return daten;
  } catch (e) {
    // Abgebrochen (Zeit um) oder gar nicht erst angekommen: status 0, Text auf Deutsch (der Browser meldet Englisch)
    if (e.status === undefined) { const f = new Error(tr("Keine Verbindung zum Gerät.")); f.status = 0; throw f; }
    throw e;
  } finally { clearTimeout(t); }
}

// ------------------------------------------------------------------ Absichten (nie optimistisch)
// Der Kern meldet weiter „verfuegbar“ und „grund“. Die Oberfläche zeigt keinen Sperrgrund: Was gebaut ist,
// lässt sich drücken. Lehnt N ab oder scheitert die Absicht, kommt eine kurze Meldung in Alltagssprache.
export function absicht(art) { return S.zustand?.absichten?.[art] || { verfuegbar: false }; }
/** [von, bis] eines Sollwerts, wie ihn die Maschine gerade annimmt. Ältere ESP melden das nicht: dann der Bereich im Vertrag. */
export const sollBereich = art => absicht(art).bereich || S.adef[art]?.bereich || null;
export function laufendFuer(art) {
  const l = (S.zustand?.laufend || []).filter(a => a.art === art);
  return l.length ? l[l.length - 1] : null;
}
export function absichtName(art) {
  return ({ ein: tr("Einschalten"), standby: tr("Standby"), soll_kaffee: tr("Kaffee-Soll"), soll_dampf: tr("Dampf-Soll"), uhr_stellen: tr("Uhr stellen"),
    zeitplan_aktiv: tr("Zeitplan"), abwesend_bis: tr("Abwesend"), wartung_erledigt: tr("Pflege"), eco: "ECO", dampfkessel: tr("Dampfkessel"),
    sperre: tr("Sperre") })[art] || S.adef[art]?.label || art;
}
/** Darf diese Firmware der Maschine etwas senden (verbindung.senden)? Ohne Sendefreigabe zeigt die App nur an: Was zur Maschine
 *  ginge (Ein, Standby, Soll, ECO, Zeitplan, Uhr stellen), erscheint nicht, sonst scheiterte jeder Tipp. */
export const darfSenden = () => S.zustand?.verbindung?.senden !== false;
/** Warum die Maschine gerade nicht annimmt, als Satz; Gründe aus n_absichten.c, alles andere bleibt „geht gerade nicht“. */
const GRUND_SATZ = { "gesperrt": tr("Die Bedienung ist gesperrt."), "Maschine aus": tr("Die Maschine ist aus."), "Fehler aktiv": tr("Erst den Fehler beheben."), "läuft schon": tr("Die Maschine läuft schon.") };
function ablehnung(art, e) {
  if (e.status === 0) return tr("Keine Verbindung zum Gerät.");
  if (!darfSenden() && !S.adef[art]?.intern) return tr("Der ESP darf der Maschine noch nichts senden.");
  const g = e.daten?.fehler || "", b = S.adef[art]?.bereich;
  if (e.daten?.code === "grenze") return `${g}.`;                                    // „Die Hauptplatine nimmt 110 bis 126 °C an“
  if (e.daten?.code === "wert_ungueltig" && b) { const a = anzeigeVon(S.adef[art]); return `${tr("{a}: {b} bis {c}", { a: absichtName(art), b: zahl(a.zu(b[0])), c: zahl(a.zu(b[1])) })} ${a.einheit}`.trim(); }
  return g.startsWith("Sicherer Modus") ? tr("Sicherer Modus: Bedienen nur am Display.") : GRUND_SATZ[g] || tr("{a} geht gerade nicht.", { a: absichtName(art) });
}
export async function absichtSenden(art, wert) {
  try {
    const r = await api("/api/v1/absicht", { methode: "POST", koerper: { art, wert } });
    if (r?.id != null) S.gesendet.set(r.id, art);
    return r;
  } catch (e) {
    toast(ablehnung(art, e), true);
    benachrichtigen();
    return null;
  }
}
function absichtenPruefen() {
  for (const a of (S.zustand?.laufend || [])) {
    if (!S.gesendet.has(a.id)) continue;
    if (a.zustand === "gescheitert") {
      // „ersetzt“: ein neuerer Wert ist schon unterwegs. „außerhalb der Grenzen“: Die Hauptplatine hat ihn erst beim Schreiben abgelehnt
      if (a.grund === "außerhalb der Grenzen") toast(tr("Die Hauptplatine nimmt {a} nicht an.", { a: tText(a.wert) }), true);
      else if (a.grund !== "ersetzt") toast(tr("{a} hat nicht geklappt.", { a: absichtName(a.art) }), true);
      S.gesendet.delete(a.id);
    }
    else if (a.zustand === "erledigt") S.gesendet.delete(a.id);
  }
}
export function absichtZeile(art) {
  const l = laufendFuer(art);
  if (!l) return "";
  if (l.zustand === "ausstehend") return `<div class="fortschritt-zeile">${tr("läuft …")}</div>`;
  if (l.zustand === "gescheitert" && (S.zustand?.ms || 0) - l.seit_ms < 60000) return `<div class="fortschritt-zeile gescheitert">${tr("hat nicht geklappt")}</div>`;
  return "";
}
export function grundZeile() { return ""; }
export function ausstehend(art) { const l = laufendFuer(art); return !!(l && l.zustand === "ausstehend"); }

// ------------------------------------------------------------------ Aussehen der App
// A = Klar, B = Crema, C = Glimmlicht. Steht als data-aussehen an <html>; app.css setzt daraus alle Farben, Flächen,
// Rundungen, Schriften und Abstände. Gespeichert ist der Wert in N (gleich auf jedem Handy); localStorage hält nur den
// zuletzt gesehenen Wert, damit index.html ihn vor dem Laden setzt und nichts flackert.
export const AUSSEHEN = { A: tr("Klar"), B: tr("Crema"), C: tr("Glimmlicht") };
export const aussehen = () => { const a = document.documentElement.dataset.aussehen; return AUSSEHEN[a] ? a : "B"; };
export function aussehenSetzen(a) {
  if (!AUSSEHEN[a]) return;
  try { localStorage.setItem("r58.aussehen2", a); } catch { /* ohne Speicher gilt es bis zum Neuladen */ }
  const neu = document.documentElement.dataset.aussehen !== a;
  document.documentElement.dataset.aussehen = a;
  const tc = document.querySelector('meta[name="theme-color"]');
  const grund = getComputedStyle(document.documentElement).getPropertyValue("--grund").trim();
  if (tc && grund) tc.content = grund;
  if (!neu) return;
  benachrichtigen();   // Seiten zeichnen neu; Bausteine, die je Aussehen anderes HTML liefern (ui.js), greifen sofort
}
async function aussehenLaden() { try { await api("/api/v1/regeln", { timeout: 4000 }); } catch { /* bleibt beim letzten Wert */ } }

// ------------------------------------------------------------------ Meldung (Toast)
let toastTimer = null;
export function toast(text, fehler = false) {
  const el = $("#toast");
  el.textContent = kernText(text);   // Sätze vom ESP kommen in °C
  el.className = "zeigen" + (fehler ? " fehler" : "");
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { el.className = ""; }, 3200);
}

// ------------------------------------------------------------------ Verbindung
let zielStand = null;
function zustandNeu(z) {
  S.zustand = z;
  S.empfangen = Date.now();
  einheitenPruefen();
  spracheMelden(z?.sprache);
  // Ohne Ereignisstrom meldet niemand geänderte Regeln: Ein neues Shot-Ziel im Zustand holt sie nach
  const ziel = JSON.stringify(z?.shot_ziel ?? null);
  if (S.abfrage && S.regeln && ziel !== zielStand) aussehenLaden();
  zielStand = ziel;
  absichtenPruefen();
  benachrichtigen();
}
export function benachrichtigen() {
  for (const f of S.hoerer) { try { f(S.zustand); } catch (e) { console.error(e); } }
  baenderZeichnen();
}
function sseVerbinden() {
  if (S.schlaeft) return;
  clearTimeout(S.neuUhr);
  if (!("EventSource" in window)) { abfrageStarten(); return; }
  try { S.sse?.close(); } catch { /* egal */ }
  const es = new EventSource("/api/v1/ereignisse");
  S.sse = es;
  let offen = false;
  es.addEventListener("zustand", ev => { offen = true; abfrageStoppen(); zustandNeu(JSON.parse(ev.data)); });
  for (const art of ["absicht", "bezug", "meldung", "journal"]) {
    es.addEventListener(art, ev => { const d = JSON.parse(ev.data); for (const f of S.ereignisHoerer) { try { f(art, d); } catch (e) { console.error(e); } } });
  }
  // Reißt der Strom ab, verbindet der Browser selbst neu. Lehnt der ESP das ab (alle Plätze belegt), gibt er für immer auf (CLOSED)
  es.onerror = () => { if (!S.schlaeft && (!offen || es.readyState === EventSource.CLOSED)) { es.close(); abfrageStarten(); clearTimeout(S.neuUhr); S.neuUhr = setTimeout(sseVerbinden, 5000); } };
}
function abfrageStarten() {
  if (S.abfrage || S.schlaeft) return;
  const los = async () => { try { zustandNeu(await api("/api/v1/zustand", { timeout: 2500 })); } catch { /* Band zeigt es */ } };
  los();
  let n = 0;
  // Ohne Ereignisstrom meldet niemand geänderte Regeln (etwa „°C °F“ am Display): alle 10 s nachladen
  S.abfrage = setInterval(() => { los(); if (++n % 10 === 0 && S.regeln) aussehenLaden(); }, 1000);
}
function abfrageStoppen() { if (S.abfrage) { clearInterval(S.abfrage); S.abfrage = null; } }

// Schlaf: Ein vergessener Tab hält sonst den Ereignisstrom offen (rund 36 KB/s, der ESP hat nur 3 Plätze) oder fragt jede
// Sekunde. Nach 60 s am Stück verdeckt und beim Verlassen der Seite ist Ruhe, beim Zurückkommen geht es sofort weiter.
let schlafUhr = null, warVerbunden = false;
function einschlafen() {
  clearTimeout(schlafUhr); schlafUhr = null;
  if (S.schlaeft) return;
  warVerbunden ||= Date.now() - S.empfangen <= 3000;
  S.schlaeft = true;
  clearTimeout(S.neuUhr);
  S.sse?.close(); S.sse = null;
  abfrageStoppen();
}
const schlafenLegen = () => { schlafUhr ??= setTimeout(() => { schlafUhr = null; if (document.hidden) einschlafen(); }, 60000); };
function aufwachen() {
  clearTimeout(schlafUhr); schlafUhr = null;
  if (!S.schlaeft) return false;
  // War die Verbindung beim Einschlafen gut, gilt der Stand noch 3 s: sonst blitzt „Keine Verbindung“ auf
  if (warVerbunden) S.empfangen = Date.now();
  warVerbunden = S.schlaeft = false;
  // Ein Bezugsende kann im Schlaf gekommen sein: Seiten mit Bezügen laden nach (Regeln holt aussehenLaden)
  for (const f of S.ereignisHoerer) { try { f("bezug", {}); } catch (e) { console.error(e); } }
  if (S.zustand) benachrichtigen();
  if (S.vertrag) { sseVerbinden(); aussehenLaden(); uhrMelden(); }   // ohne Vertrag verbindet start()
  return true;
}
document.addEventListener("visibilitychange", () => {
  // Der Stand beim Verdecken: Das iPhone friert die Seite samt Uhr ein, beim Zurückkommen wäre er immer alt
  if (document.hidden) { warVerbunden = Date.now() - S.empfangen <= 3000; schlafenLegen(); return; }
  if (Date.now() - S.empfangen > 3000) einschlafen();   // Strom steht: wie nach dem Schlaf neu verbinden
  if (!aufwachen() && S.vertrag) aussehenLaden();
});
window.addEventListener("pagehide", einschlafen);
window.addEventListener("pageshow", () => { if (!document.hidden) aufwachen(); else if (S.schlaeft) schlafenLegen(); });
if (document.hidden) schlafenLegen();   // schon im Hintergrund geöffnet: dafür meldet der Browser nichts

/** setInterval für Seiten, die den ESP fragen: ruht im verdeckten Tab und holt Versäumtes binnen 1 s nach. */
export function abfrageTakt(f, ms) {
  let zuletzt = Date.now();
  return setInterval(() => { if (!document.hidden && Date.now() - zuletzt >= ms - 200) { zuletzt = Date.now(); f(); } }, Math.min(ms, 1000));
}

// Trägerplatine an CN4: Das Display hängt direkt an der Originalplatine, am ESP gibt es keins (leitung.bruecke.betrieb)
export const ohneDisplay = () => S.system?.leitung?.bruecke?.betrieb === "cn4";
// Die Maschine hat seit dem Start von N noch nie gemeldet (z. B. der ESP steckt noch nicht zwischen Display und Hauptplatine)
export const nieVerbunden = () => S.zustand?.verbindung?.maschine === "still" && S.zustand?.verbindung?.alter_ms == null;

// ------------------------------------------------------------------ Bänder
const GEFAHR = { 4: tr("Kaffeekessel zu heiß"), 5: tr("Dampfkessel zu heiß"), 10: tr("Kaffeeheizung schaltet nicht ab"), 11: tr("Dampfheizung schaltet nicht ab") };
// regel.leitung der Originalplatine, „ok“ sagt nichts
const LEITUNG = { still: tr("Hauptplatine meldet sich nicht"), einseitig: tr("Hauptplatine hört den ESP nicht"), version: tr("ESP und Hauptplatine passen nicht zusammen"),
  lader: tr("Hauptplatine wartet auf Software"), update: tr("Hauptplatine wird aktualisiert") };
const HINWEIS = { diag_heiz_kaffee: tr("Heizstrom Kaffee weicht ab"), diag_heiz_dampf: tr("Heizstrom Dampf weicht ab"), diag_nullpunkt: tr("Stromsensor wird ungenau"),
  diag_neustarts: tr("Unerwartete Neustarts"), diag_fehler: tr("Wiederkehrender Fehler"),
  diag_fuellventil: tr("Füllventil prüfen"), diag_nachfuellen: tr("Wassersonde prüfen"), diag_zulauf: tr("Wasserzufuhr prüfen") };
// Weggeklickt gilt einen Tag (so lange zählt die Diagnose) und nur für dieselben Fehler; ein neuer Fehler zeigt sich wieder
const WEG = "r58.hinweise", TAG_MS = 86400000;
let weg = {};
try { weg = JSON.parse(localStorage.getItem(WEG)) || {}; } catch { /* leer */ }
const hinweisSchluessel = m => [m.id, ...(String(m.text || "").match(/F\d\d/g) || [])].join(" ");
document.addEventListener("click", e => {
  const b = e.target.closest?.("[data-hinweis-weg]");
  if (!b) return;
  e.preventDefault();
  const jetzt = Date.now();
  weg = Object.fromEntries(Object.entries(weg).filter(([, t]) => jetzt - t < TAG_MS));
  weg[b.dataset.hinweisWeg] = jetzt;
  try { localStorage.setItem(WEG, JSON.stringify(weg)); } catch { /* gilt bis zum Neuladen */ }
  baenderZeichnen();
});
const hinweisBand = (s, ziel, text, weiter) => `<div class="band hinweis"><a href="${ziel}"><span class="band-text">${text}</span><span class="band-weiter">${weiter}</span></a>`
  + `<button type="button" class="band-weg" data-hinweis-weg="${esc(s)}" aria-label="${tr("Hinweis ausblenden")}"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" aria-hidden="true"><path d="M7 7l10 10M17 7L7 17"/></svg></button></div>`;
function baenderZeichnen() {
  const z = S.zustand;
  const teile = [];
  const alter = S.empfangen ? (Date.now() - S.empfangen) / 1000 : null;
  const getrennt = !S.schlaeft && (alter === null || alter > 3);
  document.body.classList.toggle("getrennt", getrennt && !!S.zustand);
  // Klebt ein Schalter oder ist ein Kessel zu heiß (F04, F05, F10, F11), steht das oben fest auf jeder Seite
  const heiss = (z?.regel?.fehler || []).filter(f => GEFAHR[f.nr] && (f.aktiv || f.verriegelt));
  if (heiss.length) teile.push(`<a class="band gefahr" role="alert" href="#/fehler?nr=${heiss[0].nr}"><span class="band-text"><b>${tr("Netzstecker ziehen")}</b>${esc(GEFAHR[heiss[0].nr])}</span><span class="band-weiter">›</span></a>`);
  const platine = z?.regel?.geraet === "originalplatine", leitung = platine ? z.regel.leitung : null;
  const sagtSelbst = ["platine-software", "platine-aufspielen"].includes(seiteJetzt());
  if (getrennt) teile.push(`<div class="band getrennt">${alter === null ? tr("Verbinde …") : tr("Keine Verbindung")}</div>`);
  // „Maschine“ und die Seiten zum Aufspielen nennen den Grund schon selbst; „einseitig“ und „version“ stehen dennoch überall
  else if (LEITUNG[leitung] && !(["still", "lader", "update"].includes(leitung) && (sagtSelbst || seiteJetzt() === "maschine")))
    teile.push(`<div class="band warnung">${LEITUNG[leitung]}</div>`);
  else if (z?.verbindung?.maschine === "still" && !platine && !sagtSelbst && !(nieVerbunden() && seiteJetzt() === "maschine"))
    teile.push(`<div class="band">${nieVerbunden() ? tr("Noch keine Verbindung zur Maschine") : tr("Maschine meldet sich nicht")}</div>`);
  if (S.vertrag?.art === "demo") teile.push(`<div class="band">${tr("Demo-Werte")}</div>`);
  // Auf „Maschine“ steht der Fehler schon groß in der Fehlerkarte, das Band würde ihn nur wiederholen.
  const fehlerkarte = ["maschine", "jetzt", "live"].includes(seiteJetzt()) && w("maschine.zustand") === "fehler";
  for (const m of (z?.meldungen || [])) {
    if (m.stufe === "stoerung" && fehlerkarte) continue;
    // Sicherer Modus: kurz sagen, was los ist, und direkt zum Beenden führen (der lange Text steht unter Admin)
    if (m.id === "bootschutz") {
      const n = (/(\d+)-mal/.exec(m.text || "") || [])[1];
      teile.push(`<a class="band warnung" href="#/admin"><span class="band-text"><b>${tr("Sicherer Modus")}</b>${n ? `${tr("{a} Abstürze in Folge", { a: esc(n) })} · ` : ""}${tr("Bedienen nur am Display")}</span><span class="band-weiter">${tr("Beenden ›")}</span></a>`);
      continue;
    }
    // Akku der Waage: eine Zeile auf „Maschine“, weggeklickt für einen Tag wie die Hinweise der Diagnose
    if (m.id === "waage_akku" || m.id === "waage_akku_tasse") {
      const s = hinweisSchluessel(m);
      if (seiteJetzt() === "maschine" && !(Date.now() - weg[s] < TAG_MS)) teile.push(hinweisBand(s, m.id === "waage_akku" ? "#/waage-siebtraeger" : "#/waage", kernText(m.text), tr("Waage ›")));
      continue;
    }
    // Hinweise der Diagnose: eine Zeile, nur auf „Maschine“; der Text steht unter Diagnose
    if (HINWEIS[m.id] && platine) {
      const s = hinweisSchluessel(m);
      if (seiteJetzt() === "maschine" && !(Date.now() - weg[s] < TAG_MS)) teile.push(hinweisBand(s, "#/platine-diagnose", HINWEIS[m.id], tr("Diagnose ›")));
      continue;
    }
    if (m.stufe === "stoerung" || m.stufe === "warnung") teile.push(`<div class="band ${esc(m.stufe)}">${esc(kernText(m.text))}</div>`);
  }
  setHTML($("#baender"), teile.join(""));
}
setInterval(baenderZeichnen, 500);

// ------------------------------------------------------------------ Navigation und Router
// Vier Reiter nach Häufigkeit: Maschine (täglich), Kaffee (täglich),
// Verlauf (wöchentlich), Einstellungen (gelegentlich). Jede Seite hat genau einen Ort (§3.2): oben im Reiter (reiter) oder
// als Unterseite (eltern). „kaffee“ ist keine eigene Seite, sondern das linke Segment (Rezepte oder Logbuch, reihenfolge.js).
const P = 'fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"';
const ICON = {
  maschine: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M12 3c.8 3.2 5 5 5 10a5 5 0 0 1-10 0c0-2.4 1.5-4 2.4-4.8.1 1.6.9 2.6 1.8 2.8C11.4 8 11 5.6 12 3z"/></svg>`,
  kaffee: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M4 10h12v4a5 5 0 0 1-5 5H9a5 5 0 0 1-5-5z"/><path d="M16 11.5h1.5a2.5 2.5 0 0 1 0 5H16"/><path d="M8 3.5v3M12 3.5v3"/></svg>`,
  verlauf: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M3 17l5-6 4 3 5-7 4 4"/><path d="M3 21h18"/></svg>`,
  einstellungen: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M4 7h16M4 17h16"/><circle cx="9" cy="7" r="2.2" fill="var(--grund)"/><circle cx="15" cy="17" r="2.2" fill="var(--grund)"/></svg>`,
};
const ZURUECK = `<svg viewBox="0 0 12 20" ${P} stroke-width="2.4" aria-hidden="true"><path d="M10 2 2 10l8 8"/></svg>`;
const einst = art => () => import("./seiten/einst.js").then(m => ({ default: () => m.seite(art) }));
const regelEinst = art => () => import("./seiten/regel_einst.js").then(m => ({ default: () => m.seite(art) }));
const gruppe = art => () => import("./seiten/gruppe.js").then(m => ({ default: () => m.seite(art) }));
export const REITER = [
  { id: "maschine", titel: tr("Maschine") }, { id: "kaffee", titel: tr("Kaffee") },
  { id: "verlauf", titel: tr("Verlauf") }, { id: "einstellungen", titel: tr("Einstellungen") },
];
export const SEITEN = [
  // Oben in einem Reiter (ohne Zurück)
  { id: "maschine", titel: tr("Maschine"), reiter: "maschine", modul: () => import("./seiten/maschine.js") },
  { id: "rezepte", titel: tr("Kaffee"), reiter: "kaffee", modul: () => import("./seiten/rezepte.js") },
  { id: "logbuch", titel: tr("Bezüge"), reiter: "verlauf", modul: () => import("./seiten/logbuch.js") },
  { id: "heizung", titel: tr("Heizung"), reiter: "verlauf", modul: () => import("./seiten/heizung.js") },
  { id: "einstellungen", titel: tr("Einstellungen"), reiter: "einstellungen", modul: () => import("./seiten/einstellungen.js") },
  // Verlauf › …
  { id: "strom", titel: tr("Strom"), eltern: "heizung", modul: () => import("./seiten/strom.js") },
  // Maschine › …
  { id: "zeitplan", titel: tr("Zeitplan"), eltern: "maschine", auch: "einstellungen", modul: () => import("./seiten/zeitplan.js") },
  // Kaffee › …
  { id: "shot", titel: tr("Shot-Ziel"), eltern: "rezepte", modul: einst("shot") },
  { id: "vorbruehen", titel: tr("Vorbrühen"), eltern: "rezepte", modul: () => import("./seiten/vorbruehen.js") },
  { id: "ende", titel: tr("Ende des Bezugs"), eltern: "rezepte", modul: () => import("./seiten/ende.js") },
  // Einstellungen › …
  { id: "aussehen", titel: tr("Aussehen"), eltern: "einstellungen", modul: einst("aussehen") },
  { id: "region", titel: tr("Region"), eltern: "einstellungen", modul: einst("region") },
  { id: "temperaturen", titel: tr("Temperaturen und Eco"), eltern: "einstellungen", modul: () => import("./seiten/temperaturen.js") },
  { id: "wasser", titel: tr("Wasser und Bezug"), eltern: "einstellungen", modul: regelEinst("wasser") },
  { id: "an-der-maschine", titel: tr("Geräte"), eltern: "einstellungen", modul: gruppe("an-der-maschine") },
  { id: "erinnerungen", titel: tr("Erinnerungen"), eltern: "einstellungen", modul: einst("erinnerungen") },
  { id: "verbindungen", titel: tr("Verbindungen"), eltern: "einstellungen", modul: gruppe("verbindungen") },
  { id: "technik-service", titel: tr("Technik und Service"), eltern: "einstellungen", modul: gruppe("technik-service") },
  { id: "sichern-handbuch", titel: tr("Sichern und Handbuch"), eltern: "einstellungen", modul: gruppe("sichern-handbuch") },
  // Einstellungen › Geräte › …
  { id: "anzeige", titel: tr("Großes Display"), eltern: "an-der-maschine", modul: einst("anzeige") },
  { id: "licht", titel: tr("Unterbodenlicht"), eltern: "an-der-maschine", modul: einst("licht") },
  { id: "toene", titel: tr("Töne"), eltern: "an-der-maschine", modul: einst("toene") },
  { id: "mini", titel: tr("Kleines Display"), eltern: "an-der-maschine", modul: einst("mini") },
  { id: "status-led", titel: tr("Status-LED"), eltern: "an-der-maschine", modul: einst("status-led") },
  { id: "muehle", titel: tr("Mühle"), eltern: "an-der-maschine", modul: () => import("./seiten/muehle.js") },
  { id: "waage", titel: tr("Waage unter der Tasse"), eltern: "an-der-maschine", modul: () => import("./seiten/waage.js") },
  { id: "waage-siebtraeger", titel: tr("Waage für den Siebträger"), eltern: "an-der-maschine", modul: () => import("./seiten/waage.js").then(m => ({ default: () => m.default(2) })) },
  // Einstellungen › Verbindungen › …
  { id: "home", titel: "Apple Home", eltern: "verbindungen", modul: () => import("./seiten/home.js") },
  { id: "wlan", titel: tr("WLAN"), eltern: "verbindungen", modul: () => import("./seiten/wlan.js") },
  { id: "mqtt", titel: "MQTT", eltern: "verbindungen", modul: () => import("./seiten/mqtt.js") },
  { id: "zugang", titel: tr("Kennwort"), eltern: "verbindungen", modul: () => import("./seiten/zugang.js") },
  { id: "system", titel: tr("System"), eltern: "verbindungen", modul: () => import("./seiten/system.js") },
  // Einstellungen › Technik und Service › … (Ersatzplatine: nur nutzbar, wenn der Zustand den Block „regel“ enthält)
  { id: "fuehler", titel: tr("Strom und Fühler"), eltern: "technik-service", modul: regelEinst("fuehler") },
  { id: "regler", titel: tr("Regler"), eltern: "technik-service", modul: () => import("./seiten/regler.js") },
  { id: "sicherheit", titel: tr("Sicherheitsgrenzen"), eltern: "technik-service", modul: () => import("./seiten/sicherheit.js") },
  { id: "anschluesse", titel: tr("Anschlüsse"), eltern: "technik-service", modul: () => import("./seiten/anschluesse.js") },
  { id: "diagnose", titel: tr("Diagnose"), eltern: "technik-service", modul: () => import("./seiten/diagnose.js") },
  { id: "service", titel: tr("Service"), eltern: "technik-service", modul: () => import("./seiten/service.js") },
  { id: "inbetrieb", titel: tr("Inbetriebnahme"), eltern: "technik-service", modul: () => import("./seiten/inbetrieb.js") },
  { id: "einrichtung", titel: tr("Einrichtung"), eltern: "technik-service", modul: () => import("./seiten/einrichtung.js") },
  // … › Hauptplatine: eigene Software auf der Originalplatine (geraet = 2)
  { id: "fehler", titel: tr("Fehler"), eltern: "technik-service", modul: () => import("./seiten/platine_fehler.js") },
  { id: "platine-diagnose", titel: tr("Diagnose"), eltern: "technik-service", modul: () => import("./seiten/platine_diagnose.js") },
  { id: "platine-service", titel: tr("Service"), eltern: "technik-service", modul: () => import("./seiten/platine_service.js") },
  { id: "platine-software", titel: tr("Software der Hauptplatine"), eltern: "technik-service", modul: () => import("./seiten/platine_software.js") },
  { id: "platine-aufspielen", titel: tr("Erstes Aufspielen"), eltern: "platine-software", modul: () => import("./seiten/platine_aufspielen.js") },
  { id: "platine-einrichtung", titel: tr("Hauptplatine einrichten"), eltern: "technik-service", modul: () => import("./seiten/platine_einrichtung.js") },
  { id: "entwickler", titel: tr("Entwickler"), eltern: "technik-service", modul: gruppe("entwickler") },
  // Einstellungen › Technik und Service › Entwickler › …
  { id: "analyse", titel: tr("Analyse"), eltern: "entwickler", modul: () => import("./seiten/analyse.js") },
  { id: "technik", titel: tr("Werte und Journal"), eltern: "entwickler", modul: () => import("./seiten/technik.js") },
  { id: "regeln", titel: tr("Alle Regeln"), eltern: "entwickler", modul: () => import("./seiten/regeln.js") },
  { id: "admin", titel: tr("Admin"), eltern: "entwickler", modul: () => import("./seiten/admin.js") },
  // Einstellungen › Sichern und Handbuch › …
  { id: "sichern", titel: tr("Einstellungen sichern"), eltern: "sichern-handbuch", modul: () => import("./seiten/sichern.js") },
  { id: "handbuch", titel: tr("Handbuch"), eltern: "sichern-handbuch", modul: () => import("./seiten/handbuch.js") },
];
// Alte Adressen (Lesezeichen) leiten auf den neuen Ort weiter; der Teil nach „?“ bleibt erhalten.
export const ALT = { jetzt: "maschine", live: "maschine", bezuege: "logbuch", plaene: "zeitplan", mehr: "einstellungen",
  kessel: "temperaturen", energie: "strom", kaffee: "rezepte" };

const seiteVon = id => SEITEN.find(s => s.id === id);
function reiterVon(id) {
  if (id === "verlauf") return id;
  let d = seiteVon(id);
  for (let i = 0; d && !d.reiter && i < 8; i++) d = seiteVon(d.eltern);
  return d?.reiter || "maschine";
}
/** Ziel des Zurück-Pfeils: die Elternseite, oder „auch“, wenn man von dort kam. */
function zurueckVon(def) {
  // Auf der Originalplatine gibt es kein Handbuch, „Einstellungen sichern“ steht dort direkt in den Einstellungen
  const ohneBuch = def.id === "sichern" && (S.zustand?.regel?.geraet ?? "ersatzplatine") !== "ersatzplatine";
  const e = seiteVon(ohneBuch ? "einstellungen" : def.eltern);
  return { href: `#/${e.id}`, titel: e.titel };
}
function navZeichnen(aktiv) {
  const r = reiterVon(aktiv);
  const nav = $("#reiter");
  if (!nav.firstElementChild) {
    nav.innerHTML = `<div class="marke">Rocket R58</div>` + REITER.map(({ id, titel }) => `<a href="#/${id}">${ICON[id]}<span>${esc(titel)}</span></a>`).join("");
  }
  // Nur die Markierung umsetzen: Die Leiste bleibt stehen, die Linse gleitet vom alten zum neuen Reiter (bewegung.js)
  for (const a of nav.querySelectorAll("a")) {
    const an = a.getAttribute("href") === "#/" + r;
    a.classList.toggle("an", an);
    if (an) a.setAttribute("aria-current", "page"); else a.removeAttribute("aria-current");
  }
  linsenPruefen();
}
/** Aktuelle Seite ohne Teil nach „?“. */
export const seiteJetzt = () => (location.hash.replace(/^#\/?/, "").split("?")[0]) || "maschine";

// Die Seiten der Reiter bleiben nach dem ersten Besuch erhalten (halter.js): mit letztem Stand und eigenem Bildlauf.
// Unterseiten (Formulare, Service, Update) werden wie bisher jedes Mal neu gebaut.
const gehalten = new Map(), bildlauf = new Map();
const ruhig = matchMedia("(prefers-reduced-motion: reduce)");
let aktuelleSeite = null, angezeigt = null, routenNr = 0;
/** Kurz einblenden, beim Wechsel des Reiters (nie von ganz leer; ohne transform, sonst hingen feste Elemente mit). */
function einblenden(el) {
  if (!ruhig.matches) el.animate([{ opacity: .55 }, { opacity: 1 }], { duration: 160, easing: "ease-out" });
}
/** Nach dem ersten Bild die Module der Reiter holen, eines nach dem anderen: Der ESP hat nur wenige Verbindungen. */
async function vorladen() {
  for (const def of SEITEN.filter(s => s.reiter)) {
    await new Promise(r => setTimeout(r, 300));
    try { await def.modul(); } catch { return; }   // ohne Verbindung: kommt beim ersten Besuch
  }
}
async function route() {
  const nr = ++routenNr;
  let id = seiteJetzt();
  const rest = location.hash.includes("?") ? location.hash.slice(location.hash.indexOf("?")) : "";
  // Einstellung aus der alten Seite „Kessel“: dorthin, wo sie heute bedient wird (Regler, Sicherheitsgrenzen …)
  if (id === "kessel") {
    const m = /[?&]e=([^&]+)/.exec(rest);
    if (m) {
      let name = "";
      try { name = decodeURIComponent(m[1]); } catch { /* bleibt leer */ }
      const ziel = name ? (await import("./regel.js")).einstLink(name) : "";
      if (nr !== routenNr) return;
      if (ziel) { location.replace(ziel); return; }
    }
  }
  if (ALT[id]) { location.replace("#/" + ALT[id] + rest); return; }
  if (id === "verlauf") { location.replace("#/" + verlaufReihenfolge()[0]); return; }
  const vorher = angezeigt;
  if (vorher) { bildlauf.set(vorher, window.scrollY); angezeigt = null; }
  if (aktuelleSeite?.halter) aktuelleSeite.halter.verlassen();
  else if (aktuelleSeite?.abbauen) { try { aktuelleSeite.abbauen(); } catch (e) { console.error(e); } }
  if (aktuelleSeite?.hoerer) S.hoerer.delete(aktuelleSeite.hoerer);
  if (aktuelleSeite?.ereignis) S.ereignisHoerer.delete(aktuelleSeite.ereignis);
  aktuelleSeite = null;
  document.querySelectorAll(".blatt-grund").forEach(b => b.remove());
  const inhalt = $("#inhalt");
  inhalt._html = null;
  const def = seiteVon(id) || SEITEN[0];
  id = def.id;
  navZeichnen(id);
  document.title = `${def.titel} · Rocket R58`;
  const wechsel = vorher && reiterVon(vorher) !== reiterVon(id);
  const anmelden = seite => {
    if (seite.zustand) { seite.hoerer = z => seite.zustand(z); S.hoerer.add(seite.hoerer); if (S.zustand) seite.zustand(S.zustand); }
    if (seite.beiEreignis) { seite.ereignis = (a, d) => seite.beiEreignis(a, d); S.ereignisHoerer.add(seite.ereignis); }
  };
  const misslungen = e => {
    console.error(e);
    gehalten.delete(id);
    if (nr === routenNr) inhalt.innerHTML = `<h1>${esc(def.titel)}</h1><div class="karte"><p class="lesetext">${tr("Die Seite ließ sich nicht laden.")}</p></div>`;
  };
  try {
    let h = gehalten.get(id), mod = null;
    if (!h) {
      mod = await def.modul();
      if (nr !== routenNr) return;
    }
    const seite = h ? h.seite : mod.default();
    // Jede Seite bekommt ein frisches Element: Hörer der vorigen Seite verschwinden mit ihm.
    let huelle = document.createElement("div");
    if (def.reiter) {
      // Reiter: ohne Warten anzeigen. Die Seite zeichnet ihren Stand sofort, Bildlauf und Live-Werte stehen mit dem ersten Bild
      if (!h) {
        h = halten(seite);
        seite.halter = h;
        gehalten.set(id, h);
      }
      huelle = h.huelle(huelle);
      inhalt.replaceChildren(huelle);
      aktuelleSeite = seite;
      angezeigt = id;
      const fertig = h.betreten(huelle);
      verlaufOrdnen(huelle);
      anmelden(seite);
      inhalt.focus({ preventScroll: true });
      window.scrollTo(0, bildlauf.get(id) || 0);
      if (wechsel) einblenden(inhalt);
      await fertig;
      return;
    }
    aktuelleSeite = seite;
    if (def.eltern) {
      const z = mod.zurueck?.() || zurueckVon(def.auch === vorher && vorher ? { eltern: def.auch } : def);   // das Handbuch hat eigene Ebenen (Abschnitt, Eintrag)
      // Erklärt eine Seite sich selbst (export const info im Seitenmodul), steht das hinter dem ⓘ am Titel, nie als Text darunter
      const erkl = typeof mod.info === "string" ? mod.info : "";
      const titel = erkl ? (await import("./ui.js")).mitInfo(def.titel, erkl) : esc(def.titel);
      if (nr !== routenNr) return;
      inhalt.innerHTML = `<a class="zurueck" href="${z.href}">${ZURUECK}${esc(z.titel)}</a><h1>${titel}</h1>`;
      inhalt.appendChild(huelle);
    } else inhalt.replaceChildren(huelle);
    inhalt.focus({ preventScroll: true });
    window.scrollTo(0, 0);   // vor dem Aufbau: wer schon scrollt, während die Seite lädt, wird nicht zurückgeworfen
    if (wechsel) einblenden(inhalt);
    await seite.aufbauen(huelle);
    if (nr !== routenNr) { if (seite.abbauen) { try { seite.abbauen(); } catch (e) { console.error(e); } } return; }
    anmelden(seite);
  } catch (e) {
    misslungen(e);
  }
}

ziehenStarten();   // „Bezüge | Heizung“ durch Halten und Ziehen umordnen

/** Andere Einheit: die offene Seite neu aufbauen, gehaltene verwerfen (sie haben noch die alten Zahlen im Bild). */
function einheitenNeu() {
  gehalten.clear();
  if (aktuelleSeite) route();
}

// Uhr (nur bei Quelle „Internet“): Die Zeitzone meldet die App beim Öffnen, wenn sie abweicht. Hat der ESP noch nie eine
// Uhrzeit bekommen (kein Internet), bekommt er die des Handys; die aus dem Netz geht später vor. Still: nie nach dem Kennwort fragen
async function uhrMelden() {
  if (!S.rdef["uhr.quelle"]) return;
  try {
    const u = await api("/api/v1/uhr", { still: true });
    if (u.quelle !== "internet") return;
    // Zwei lange Namen kürzt der ESP (America/Argentina/…): hier ebenso, sonst meldete sich die Zone bei jedem Öffnen
    const zone = Intl.DateTimeFormat().resolvedOptions().timeZone?.replace(/\/(Argentina|Indiana)\//, "/");
    if (zone && zone !== u.zone) await api("/api/v1/regeln", { methode: "PUT", koerper: { "uhr.zone": zone }, still: true }).catch(() => {});
    if (!u.gueltig) await api("/api/v1/uhr", { methode: "POST", koerper: { ms: Date.now() }, still: true });
  } catch { /* nächstes Öffnen */ }
}

async function start() {
  if (S.schlaeft) { setTimeout(start, 1000); return; }
  navZeichnen(seiteJetzt());
  bewegungStarten();   // Glas und Bewegung (P14): gleitende Linsen, Blätter
  try {
    S.vertrag = await api("/api/v1/vertrag");
    gradVertrag(S.vertrag);
    for (const d of S.vertrag.werte) S.wdef[d.id] = d;
    for (const a of S.vertrag.absichten) S.adef[a.art] = a;
    for (const r of S.vertrag.regeln) S.rdef[r.id] = r;
  } catch {
    $("#inhalt").innerHTML = `<h1>${tr("Keine Verbindung")}</h1><p class="unter-titel">${tr("Neuer Versuch in 3 s …")}</p>`;
    setTimeout(start, 3000);
    return;
  }
  try { S.system = await api("/api/v1/system"); } catch { S.system = null; }
  aussehenLaden();
  uhrMelden();
  // Geänderte Regeln (auch von einem anderen Handy oder am Display) melden sich als Journal-Ereignis „regeln“
  S.ereignisHoerer.add((art, d) => { if (art === "journal" && d?.art === "regeln") aussehenLaden(); });
  sseVerbinden();
  history.scrollRestoration = "manual";   // den Bildlauf merkt sich die App je Reiter selbst
  // Tipp auf den aktiven Reiter: auf seiner Hauptseite nach oben; von einer Unterseite führt der Verweis selbst dorthin
  $("#reiter").addEventListener("click", e => {
    const a = e.target.closest("a.an");
    if (!a || e.metaKey || e.ctrlKey || e.shiftKey || !seiteVon(seiteJetzt())?.reiter) return;
    e.preventDefault();
    window.scrollTo({ top: 0, behavior: ruhig.matches ? "auto" : "smooth" });
  });
  window.addEventListener("hashchange", route);
  route().finally(vorladen);
}
start();
