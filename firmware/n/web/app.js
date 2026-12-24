// Rocket R58 – Weboberfläche von N. Kern: Zustand, Verbindung (SSE mit Rückfall), Router, Formatierung, Absichten.
// Labels, Einheiten und Regeln kommen aus /api/v1/vertrag (dem Protokoll) bzw. dem Zustand.
// Die Oberfläche zeigt keine Status-Marker und keine Sperrgründe (docs/schnittstellen.md §8).
import { einheitenSetzen, einheit, istF, tWert, tZurueck, dWert, dZurueck, tStellen, gradText } from "./einheiten.js";
import { bewegungStarten } from "./bewegung.js";
import { KAFFEE, kaffeeReihenfolge, kaffeeOrdnen, ziehenStarten } from "./reihenfolge.js";
import { linsenPruefen } from "./bewegung.js";
import { halten } from "./halter.js";

export const S = {
  vertrag: null, zustand: null, system: null,
  wdef: {}, adef: {}, rdef: {},
  regeln: null,          // zuletzt gelesene Regeln, eine Kopie für alle Seiten (api() füllt sie, siehe regelnNeu)
  empfangen: 0,          // lokale Empfangszeit des letzten Zustands (nur für „Keine Verbindung“)
  sse: null, abfrage: null,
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
  return { grad, einheit: grad ? e.replace("°C", einheit()) : e, zu: !grad ? v => v : diff ? dWert : tWert, von: !grad ? v => v : diff ? dZurueck : tZurueck };
}
export function zahl(v, nk = 0) {
  if (v === null || v === undefined || Number.isNaN(v)) return "–";
  return Number(v).toLocaleString("de-DE", { minimumFractionDigits: nk, maximumFractionDigits: nk }).replace("-", "−");   // Minuszeichen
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
export const WT = ["So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"];
export function datumKurz(ms) { const d = new Date(ms); return `${WT[d.getDay()]} ${d.getDate()}.${d.getMonth() + 1}.`; }
export function isoZuMs(iso) { if (!iso) return null; const t = Date.parse(iso); return Number.isNaN(t) ? null : t; }
export function isoHM(iso) { if (!iso) return "–"; const m = /T(\d\d):(\d\d)/.exec(iso); return m ? `${m[1]}:${m[2]}` : iso; }
/** Tag relativ zur Zeit von N: „heute“, „morgen“ oder „Mo“. */
export function tagText(ms, jetzt) {
  const a = new Date(ms), b = new Date(jetzt ?? S.zustand?.ms ?? Date.now());
  const tage = Math.round((new Date(a.getFullYear(), a.getMonth(), a.getDate()) - new Date(b.getFullYear(), b.getMonth(), b.getDate())) / 86400000);
  if (tage === 0) return "heute";
  if (tage === 1) return "morgen";
  if (tage === -1) return "gestern";
  return WT[a.getDay()];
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
  return `${Math.round(h / 24)}\u00a0Tage`;
}
export function vorText(ms, jetzt) {
  if (ms == null) return "–";
  const s = Math.max(0, (jetzt - ms) / 1000);
  if (s < 60) return "gerade eben";
  if (s < 3600) return `vor ${Math.round(s / 60)} min`;
  if (s < 86400) return `vor ${dauerText(s, true)}`;
  return datumKurz(ms) + " " + zeitHM(ms);
}

// Anzeigenamen für Aufzählungswerte. Unbekannte Werte erscheinen roh.
const ENUM_TEXT = {
  "maschine.zustand": { aus: "Aus", start: "Startet", standby: "Standby", eco: "ECO", aufheizen: "Heizt auf", bereit: "Bereit", bezug: "Bezug", fehler: "Fehler", unbekannt: "Unbekannt" },
  "bereitschaft.phase": { aus: "aus", aufheizen: "Kessel heizen auf", gruppe: "Durchwärmen", bereit: "bereit", kuehlt: "Kühlt ab" },
  "maschine.einheit": { C: "°C", F: "°F" },
  "box.freigabe": { unscharf: "nicht freigegeben", scharf: "freigegeben", unbeaufsichtigt: "unbeaufsichtigt" },
  "bezug.letzter.urteil": { kurz: "zu kurz", ziel: "im Ziel", lang: "zu lang", warnung: "zu lang" },
};
export function enumText(id, v) { return (ENUM_TEXT[id] && ENUM_TEXT[id][v]) || String(v); }
export const KLASSE_TEXT = { bezug: "Bezug", spuelen: "Spülen", geste: "Geste", reinigung: "Reinigung", wasser: "Wasser" };
export const BEWERTUNG_TEXT = ENUM_TEXT["bezug.letzter.urteil"];
export const HERKUNFT_TEXT = { gemessen: "gemessen", abgeleitet: "abgeleitet", geschaetzt: "geschätzt" };
export function statusBadge() { return ""; }

// ------------------------------------------------------------------ Temperaturunterschiede in °C
// Protokoll und API nennen Unterschiede „K“. Die App zeigt überall °C: umgesetzt wird hier, an einer Stelle,
// einmal für den ganzen Vertrag (nur unsere Kopie, die API bleibt). K1, Kp, kWh, kΩ sind keine Temperatureinheit.
const KELVIN = /(?<![A-Za-z_])K(?![A-Za-z0-9_äöüÄÖÜ])/g;
export function gradVertrag(v) {
  for (const liste of [v.werte, v.absichten, v.regeln]) for (const d of liste || []) {
    if (String(d.einheit || "").replace(KELVIN, "") !== String(d.einheit || "")) d.diff = true;   // Unterschiede rechnen in °F anders als Temperaturen
    for (const feld of ["einheit", "label", "text", "hinweis"]) if (typeof d[feld] === "string") d[feld] = d[feld].replace(KELVIN, "°C");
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
    case "bool": return v ? (opt.ja || "ja") : (opt.nein || "nein");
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
  const alt = veraltet(id) ? " alt" : "";
  // Prognosen und Schätzungen (herkunft „geschaetzt“) tragen einen kleinen Zusatz statt eines Näherungszeichens (Konzept §2)
  const gs = e.herkunft === "geschaetzt" && opt.geschaetzt !== false ? `<span class="geschaetzt">geschätzt</span>` : "";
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
    if (!r.ok) { const e = new Error(daten?.fehler || `Fehler vom Gerät (${r.status})`); e.status = r.status; e.daten = daten; throw e; }
    // Jede Antwort mit den Regeln (Lesen und Schreiben, von jeder Seite) gilt für alle Seiten, auch fürs Aussehen der App
    if (nr) regelnNeu(daten, nr);
    return daten;
  } catch (e) {
    // Abgebrochen (Zeit um) oder gar nicht erst angekommen: status 0, Text auf Deutsch (der Browser meldet Englisch)
    if (e.status === undefined) { const f = new Error("Keine Verbindung zum Gerät."); f.status = 0; throw f; }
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
  return ({ ein: "Einschalten", standby: "Standby", soll_kaffee: "Kaffee-Soll", soll_dampf: "Dampf-Soll", uhr_stellen: "Uhr stellen",
    zeitplan_aktiv: "Zeitplan", abwesend_bis: "Abwesend", wartung_erledigt: "Pflege", eco: "ECO", dampfkessel: "Dampfkessel",
    sperre: "Sperre" })[art] || S.adef[art]?.label || art;
}
/** Darf diese Firmware der Maschine etwas senden (verbindung.senden)? Ohne Sendefreigabe zeigt die App nur an: Was zur Maschine
 *  ginge (Ein, Standby, Soll, ECO, Zeitplan, Uhr stellen), erscheint nicht, sonst scheiterte jeder Tipp. */
export const darfSenden = () => S.zustand?.verbindung?.senden !== false;
/** Warum die Maschine gerade nicht annimmt, als Satz; Gründe aus n_absichten.c, alles andere bleibt „geht gerade nicht“. */
const GRUND_SATZ = { "gesperrt": "Die Bedienung ist gesperrt.", "Maschine aus": "Die Maschine ist aus.", "Fehler aktiv": "Erst den Fehler beheben.", "läuft schon": "Die Maschine läuft schon." };
function ablehnung(art, e) {
  if (e.status === 0) return "Keine Verbindung zum Gerät.";
  if (!darfSenden() && !S.adef[art]?.intern) return "Der ESP darf der Maschine noch nichts senden.";
  const g = e.daten?.fehler || "", b = S.adef[art]?.bereich;
  if (e.daten?.code === "grenze") return `${g}.`;                                    // „Die Hauptplatine nimmt 110 bis 126 °C an“
  if (e.daten?.code === "wert_ungueltig" && b) { const a = anzeigeVon(S.adef[art]); return `${absichtName(art)}: ${zahl(a.zu(b[0]))} bis ${zahl(a.zu(b[1]))} ${a.einheit}`.trim(); }
  return g.startsWith("Sicherer Modus") ? "Sicherer Modus: Bedienen nur am Display." : GRUND_SATZ[g] || `${absichtName(art)} geht gerade nicht.`;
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
      if (a.grund === "außerhalb der Grenzen") toast(`Die Hauptplatine nimmt ${tText(a.wert)} nicht an.`, true);
      else if (a.grund !== "ersetzt") toast(`${absichtName(a.art)} hat nicht geklappt.`, true);
      S.gesendet.delete(a.id);
    }
    else if (a.zustand === "erledigt") S.gesendet.delete(a.id);
  }
}
export function absichtZeile(art) {
  const l = laufendFuer(art);
  if (!l) return "";
  if (l.zustand === "ausstehend") return `<div class="fortschritt-zeile">läuft …</div>`;
  if (l.zustand === "gescheitert" && (S.zustand?.ms || 0) - l.seit_ms < 60000) return `<div class="fortschritt-zeile gescheitert">hat nicht geklappt</div>`;
  return "";
}
export function grundZeile() { return ""; }
export function ausstehend(art) { const l = laufendFuer(art); return !!(l && l.zustand === "ausstehend"); }

// ------------------------------------------------------------------ Aussehen der App
// A = Klar, B = Crema, C = Glimmlicht. Steht als data-aussehen an <html>; app.css setzt daraus alle Farben, Flächen,
// Rundungen, Schriften und Abstände. Gespeichert ist der Wert in N (gleich auf jedem Handy); localStorage hält nur den
// zuletzt gesehenen Wert, damit index.html ihn vor dem Laden setzt und nichts flackert.
export const AUSSEHEN = { A: "Klar", B: "Crema", C: "Glimmlicht" };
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
  el.textContent = gradText(text);   // Sätze vom ESP kommen in °C
  el.className = "zeigen" + (fehler ? " fehler" : "");
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { el.className = ""; }, 3200);
}

// ------------------------------------------------------------------ Verbindung
let zielStand = null;
function zustandNeu(z) {
  S.zustand = z;
  // Gerät ohne Uhr: einmal die Zeit des Browsers schicken.
  if (z?.ms && z.ms < 1577836800000 && !S.uhrGeschickt) {
    S.uhrGeschickt = true;
    fetch("/geraet/uhr", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ ms: Date.now() }) }).catch(() => {});
  }
  S.empfangen = Date.now();
  einheitenPruefen();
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
  es.onerror = () => { if (!offen || es.readyState === EventSource.CLOSED) { es.close(); abfrageStarten(); setTimeout(sseVerbinden, 5000); } };
}
function abfrageStarten() {
  if (S.abfrage) return;
  const los = async () => { try { zustandNeu(await api("/api/v1/zustand", { timeout: 2500 })); } catch { /* Band zeigt es */ } };
  los();
  let n = 0;
  // Ohne Ereignisstrom meldet niemand geänderte Regeln (etwa „°C °F“ am Display): alle 10 s nachladen
  S.abfrage = setInterval(() => { los(); if (++n % 10 === 0 && S.regeln) aussehenLaden(); }, 1000);
}
function abfrageStoppen() { if (S.abfrage) { clearInterval(S.abfrage); S.abfrage = null; } }
document.addEventListener("visibilitychange", () => {
  if (document.visibilityState !== "visible") return;
  if (Date.now() - S.empfangen > 3000) sseVerbinden();
  if (S.vertrag) aussehenLaden();
});

// Trägerplatine an CN4: Das Display hängt direkt an der Originalplatine, am ESP gibt es keins (leitung.bruecke.betrieb)
export const ohneDisplay = () => S.system?.leitung?.bruecke?.betrieb === "cn4";
// Die Maschine hat seit dem Start von N noch nie gemeldet (z. B. der ESP steckt noch nicht zwischen Display und Hauptplatine)
export const nieVerbunden = () => S.zustand?.verbindung?.maschine === "still" && S.zustand?.verbindung?.alter_ms == null;

// ------------------------------------------------------------------ Bänder
const GEFAHR = { 4: "Kaffeekessel zu heiß", 5: "Dampfkessel zu heiß", 10: "Kaffeeheizung schaltet nicht ab", 11: "Dampfheizung schaltet nicht ab" };
// regel.leitung der Originalplatine, „ok“ sagt nichts
const LEITUNG = { still: "Hauptplatine meldet sich nicht", einseitig: "Hauptplatine hört den ESP nicht", version: "ESP und Hauptplatine passen nicht zusammen",
  lader: "Hauptplatine wartet auf Software", update: "Hauptplatine wird aktualisiert" };
const HINWEIS = { diag_heiz_kaffee: "Heizstrom Kaffee weicht ab", diag_heiz_dampf: "Heizstrom Dampf weicht ab", diag_nullpunkt: "Stromsensor wird ungenau",
  diag_neustarts: "Unerwartete Neustarts", diag_fehler: "Wiederkehrender Fehler",
  diag_fuellventil: "Füllventil prüfen", diag_nachfuellen: "Wassersonde prüfen", diag_zulauf: "Wasserzufuhr prüfen" };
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
function baenderZeichnen() {
  const z = S.zustand;
  const teile = [];
  const alter = S.empfangen ? (Date.now() - S.empfangen) / 1000 : null;
  const getrennt = alter === null || alter > 3;
  document.body.classList.toggle("getrennt", getrennt && !!S.zustand);
  // Klebt ein Schalter oder ist ein Kessel zu heiß (F04, F05, F10, F11), steht das oben fest auf jeder Seite
  const heiss = (z?.regel?.fehler || []).filter(f => GEFAHR[f.nr] && (f.aktiv || f.verriegelt));
  if (heiss.length) teile.push(`<a class="band gefahr" role="alert" href="#/fehler?nr=${heiss[0].nr}"><span class="band-text"><b>Netzstecker ziehen</b>${esc(GEFAHR[heiss[0].nr])}</span><span class="band-weiter">›</span></a>`);
  const platine = z?.regel?.geraet === "originalplatine", leitung = platine ? z.regel.leitung : null;
  const sagtSelbst = ["platine-software", "platine-aufspielen"].includes(seiteJetzt());
  if (getrennt) teile.push(`<div class="band getrennt">${alter === null ? "Verbinde …" : "Keine Verbindung"}</div>`);
  // „Maschine“ und die Seiten zum Aufspielen nennen den Grund schon selbst; „einseitig“ und „version“ stehen dennoch überall
  else if (LEITUNG[leitung] && !(["still", "lader", "update"].includes(leitung) && (sagtSelbst || seiteJetzt() === "maschine")))
    teile.push(`<div class="band warnung">${LEITUNG[leitung]}</div>`);
  else if (z?.verbindung?.maschine === "still" && !platine && !sagtSelbst && !(nieVerbunden() && seiteJetzt() === "maschine"))
    teile.push(`<div class="band">${nieVerbunden() ? "Noch keine Verbindung zur Maschine" : "Maschine meldet sich nicht"}</div>`);
  if (S.vertrag?.art === "demo") teile.push(`<div class="band">Demo-Werte</div>`);
  // Auf „Maschine“ steht der Fehler schon groß in der Fehlerkarte, das Band würde ihn nur wiederholen.
  const fehlerkarte = ["maschine", "jetzt", "live"].includes(seiteJetzt()) && w("maschine.zustand") === "fehler";
  for (const m of (z?.meldungen || [])) {
    if (m.stufe === "stoerung" && fehlerkarte) continue;
    // Sicherer Modus: kurz sagen, was los ist, und direkt zum Beenden führen (der lange Text steht unter Admin)
    if (m.id === "bootschutz") {
      const n = (/(\d+)-mal/.exec(m.text || "") || [])[1];
      teile.push(`<a class="band warnung" href="#/admin"><span class="band-text"><b>Sicherer Modus</b>${n ? `${esc(n)} Abstürze in Folge · ` : ""}Bedienen nur am Display</span><span class="band-weiter">Beenden ›</span></a>`);
      continue;
    }
    // Hinweise der Diagnose: eine Zeile, nur auf „Maschine“; der Text steht unter Diagnose
    if (HINWEIS[m.id] && platine) {
      const s = hinweisSchluessel(m);
      if (seiteJetzt() === "maschine" && !(Date.now() - weg[s] < TAG_MS)) teile.push(`<div class="band hinweis"><a href="#/platine-diagnose"><span class="band-text">${HINWEIS[m.id]}</span><span class="band-weiter">Diagnose ›</span></a>`
        + `<button type="button" class="band-weg" data-hinweis-weg="${esc(s)}" aria-label="Hinweis ausblenden"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" aria-hidden="true"><path d="M7 7l10 10M17 7L7 17"/></svg></button></div>`);
      continue;
    }
    if (m.stufe === "stoerung" || m.stufe === "warnung") teile.push(`<div class="band ${esc(m.stufe)}">${esc(gradText(m.text))}</div>`);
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
  { id: "maschine", titel: "Maschine" }, { id: "kaffee", titel: "Kaffee" },
  { id: "verlauf", titel: "Verlauf" }, { id: "einstellungen", titel: "Einstellungen" },
];
export const SEITEN = [
  // Oben in einem Reiter (ohne Zurück)
  { id: "maschine", titel: "Maschine", reiter: "maschine", modul: () => import("./seiten/maschine.js") },
  { id: "rezepte", titel: "Rezepte", reiter: "kaffee", modul: () => import("./seiten/rezepte.js") },
  { id: "logbuch", titel: "Logbuch", reiter: "kaffee", modul: () => import("./seiten/logbuch.js") },
  { id: "verlauf", titel: "Verlauf", reiter: "verlauf", modul: () => import("./seiten/verlauf.js") },
  { id: "einstellungen", titel: "Einstellungen", reiter: "einstellungen", modul: () => import("./seiten/einstellungen.js") },
  // Verlauf › …
  { id: "strom", titel: "Strom", eltern: "verlauf", modul: () => import("./seiten/strom.js") },
  // Maschine › …
  { id: "zeitplan", titel: "Zeitplan", eltern: "maschine", modul: () => import("./seiten/zeitplan.js") },
  // Kaffee › …
  { id: "shot", titel: "Zielfenster und Waage", ohneWaage: "Zielfenster", eltern: "kaffee", modul: einst("shot") },
  { id: "vorbruehen", titel: "Vorbrühen", eltern: "kaffee", modul: () => import("./seiten/vorbruehen.js") },
  // Einstellungen › …
  { id: "aussehen", titel: "Aussehen", eltern: "einstellungen", modul: einst("aussehen") },
  { id: "region", titel: "Region", eltern: "einstellungen", modul: einst("region") },
  { id: "temperaturen", titel: "Temperaturen und Eco", eltern: "einstellungen", modul: () => import("./seiten/temperaturen.js") },
  { id: "wasser", titel: "Wasser und Bezug", eltern: "einstellungen", modul: regelEinst("wasser") },
  { id: "an-der-maschine", titel: "An der Maschine", eltern: "einstellungen", modul: gruppe("an-der-maschine") },
  { id: "erinnerungen", titel: "Erinnerungen", eltern: "einstellungen", modul: einst("erinnerungen") },
  { id: "verbindungen", titel: "Verbindungen", eltern: "einstellungen", modul: gruppe("verbindungen") },
  { id: "technik-service", titel: "Technik und Service", eltern: "einstellungen", modul: gruppe("technik-service") },
  { id: "sichern-handbuch", titel: "Sichern und Handbuch", eltern: "einstellungen", modul: gruppe("sichern-handbuch") },
  // Einstellungen › An der Maschine › …
  { id: "anzeige", titel: "Display", eltern: "an-der-maschine", modul: einst("anzeige") },
  { id: "licht", titel: "Unterbodenlicht", eltern: "an-der-maschine", modul: einst("licht") },
  { id: "toene", titel: "Töne", eltern: "an-der-maschine", modul: einst("toene") },
  { id: "mini", titel: "Kleines Display", eltern: "an-der-maschine", modul: einst("mini") },
  { id: "muehle", titel: "Mühle", eltern: "an-der-maschine", modul: () => import("./seiten/muehle.js") },
  // Einstellungen › Verbindungen › …
  { id: "home", titel: "Apple Home", eltern: "verbindungen", modul: () => import("./seiten/home.js") },
  { id: "wlan", titel: "WLAN", eltern: "verbindungen", modul: () => import("./seiten/wlan.js") },
  { id: "mqtt", titel: "MQTT", eltern: "verbindungen", modul: () => import("./seiten/mqtt.js") },
  { id: "zugang", titel: "Kennwort", eltern: "verbindungen", modul: () => import("./seiten/zugang.js") },
  { id: "system", titel: "System", eltern: "verbindungen", modul: () => import("./seiten/system.js") },
  // Einstellungen › Technik und Service › … (Ersatzplatine: nur nutzbar, wenn der Zustand den Block „regel“ enthält)
  { id: "fuehler", titel: "Strom und Fühler", eltern: "technik-service", modul: regelEinst("fuehler") },
  { id: "regler", titel: "Regler", eltern: "technik-service", modul: () => import("./seiten/regler.js") },
  { id: "sicherheit", titel: "Sicherheitsgrenzen", eltern: "technik-service", modul: () => import("./seiten/sicherheit.js") },
  { id: "anschluesse", titel: "Anschlüsse", eltern: "technik-service", modul: () => import("./seiten/anschluesse.js") },
  { id: "diagnose", titel: "Diagnose", eltern: "technik-service", modul: () => import("./seiten/diagnose.js") },
  { id: "service", titel: "Service", eltern: "technik-service", modul: () => import("./seiten/service.js") },
  { id: "inbetrieb", titel: "Inbetriebnahme", eltern: "technik-service", modul: () => import("./seiten/inbetrieb.js") },
  { id: "einrichtung", titel: "Einrichtung", eltern: "technik-service", modul: () => import("./seiten/einrichtung.js") },
  // … › Hauptplatine: eigene Software auf der Originalplatine (geraet = 2)
  { id: "fehler", titel: "Fehler", eltern: "technik-service", modul: () => import("./seiten/platine_fehler.js") },
  { id: "platine-diagnose", titel: "Diagnose", eltern: "technik-service", modul: () => import("./seiten/platine_diagnose.js") },
  { id: "platine-service", titel: "Service", eltern: "technik-service", modul: () => import("./seiten/platine_service.js") },
  { id: "platine-software", titel: "Software der Hauptplatine", eltern: "technik-service", modul: () => import("./seiten/platine_software.js") },
  { id: "platine-aufspielen", titel: "Erstes Aufspielen", eltern: "platine-software", modul: () => import("./seiten/platine_aufspielen.js") },
  { id: "platine-einrichtung", titel: "Hauptplatine einrichten", eltern: "technik-service", modul: () => import("./seiten/platine_einrichtung.js") },
  { id: "entwickler", titel: "Entwickler", eltern: "technik-service", modul: gruppe("entwickler") },
  // Einstellungen › Technik und Service › Entwickler › …
  { id: "analyse", titel: "Analyse", eltern: "entwickler", modul: () => import("./seiten/analyse.js") },
  { id: "technik", titel: "Werte und Journal", eltern: "entwickler", modul: () => import("./seiten/technik.js") },
  { id: "regeln", titel: "Alle Regeln", eltern: "entwickler", modul: () => import("./seiten/regeln.js") },
  { id: "admin", titel: "Admin", eltern: "entwickler", modul: () => import("./seiten/admin.js") },
  // Einstellungen › Sichern und Handbuch › …
  { id: "sichern", titel: "Einstellungen sichern", eltern: "sichern-handbuch", modul: () => import("./seiten/sichern.js") },
  { id: "handbuch", titel: "Handbuch", eltern: "sichern-handbuch", modul: () => import("./seiten/handbuch.js") },
];
// Alte Adressen (Lesezeichen) leiten auf den neuen Ort weiter; der Teil nach „?“ bleibt erhalten.
export const ALT = { jetzt: "maschine", live: "maschine", bezuege: "logbuch", plaene: "zeitplan", mehr: "einstellungen",
  kessel: "temperaturen", energie: "strom" };

const seiteVon = id => SEITEN.find(s => s.id === id);
/** Titel der Seite; eine Waage gibt es nur an der Ersatzplatine. */
const titelVon = def => def.ohneWaage && !(S.zustand?.regel && (S.zustand.regel.geraet ?? "ersatzplatine") === "ersatzplatine") ? def.ohneWaage : def.titel;
function reiterVon(id) {
  if (id === "kaffee") return "kaffee";
  let d = seiteVon(id);
  for (let i = 0; d && !d.reiter && i < 8; i++) d = d.eltern === "kaffee" ? { reiter: "kaffee" } : seiteVon(d.eltern);
  return d?.reiter || "maschine";
}
/** Ziel des Zurück-Pfeils: die Elternseite, bei „kaffee“ das linke Segment unter dem Namen des Reiters. */
function zurueckVon(def) {
  if (def.eltern === "kaffee") return { href: "#/kaffee", titel: "Kaffee" };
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
  if (id === "kaffee") { location.replace("#/" + kaffeeReihenfolge()[0]); return; }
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
  document.title = `${titelVon(def)} · Rocket R58`;
  const wechsel = vorher && reiterVon(vorher) !== reiterVon(id);
  const anmelden = seite => {
    if (seite.zustand) { seite.hoerer = z => seite.zustand(z); S.hoerer.add(seite.hoerer); if (S.zustand) seite.zustand(S.zustand); }
    if (seite.beiEreignis) { seite.ereignis = (a, d) => seite.beiEreignis(a, d); S.ereignisHoerer.add(seite.ereignis); }
  };
  const misslungen = e => {
    console.error(e);
    gehalten.delete(id);
    if (nr === routenNr) inhalt.innerHTML = `<h1>${esc(def.titel)}</h1><div class="karte"><p class="lesetext">Die Seite ließ sich nicht laden.</p></div>`;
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
      kaffeeOrdnen(huelle);
      anmelden(seite);
      inhalt.focus({ preventScroll: true });
      window.scrollTo(0, bildlauf.get(id) || 0);
      if (wechsel) einblenden(inhalt);
      await fertig;
      return;
    }
    aktuelleSeite = seite;
    if (def.eltern) {
      const z = mod.zurueck?.() || zurueckVon(def);   // das Handbuch hat eigene Ebenen (Abschnitt, Eintrag)
      // Erklärt eine Seite sich selbst (export const info im Seitenmodul), steht das hinter dem ⓘ am Titel, nie als Text darunter
      const erkl = typeof mod.info === "string" ? mod.info : "";
      const titel = erkl ? (await import("./ui.js")).mitInfo(titelVon(def), erkl) : esc(titelVon(def));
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

ziehenStarten();   // „Rezepte | Logbuch“ durch Halten und Ziehen umordnen

/** Andere Einheit: die offene Seite neu aufbauen, gehaltene verwerfen (sie haben noch die alten Zahlen im Bild). */
function einheitenNeu() {
  gehalten.clear();
  if (aktuelleSeite) route();
}

async function start() {
  navZeichnen(seiteJetzt());
  bewegungStarten();   // Glas und Bewegung (P14): gleitende Linsen, Blätter
  try {
    S.vertrag = await api("/api/v1/vertrag");
    gradVertrag(S.vertrag);
    for (const d of S.vertrag.werte) S.wdef[d.id] = d;
    for (const a of S.vertrag.absichten) S.adef[a.art] = a;
    for (const r of S.vertrag.regeln) S.rdef[r.id] = r;
  } catch {
    $("#inhalt").innerHTML = `<h1>Keine Verbindung</h1><p class="unter-titel">Neuer Versuch in 3 s …</p>`;
    setTimeout(start, 3000);
    return;
  }
  try { S.system = await api("/api/v1/system"); } catch { S.system = null; }
  aussehenLaden();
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
