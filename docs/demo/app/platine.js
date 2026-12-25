// Hauptplatine mit eigener Software (geraet = 2): Abfragen, Verfügbarkeit und die Halte-Taste für alle Seiten „Hauptplatine“
// (platine_software, platine_aufspielen, platine_einrichtung, platine_fehler, platine_diagnose, platine_service).
// API: docs/plans/2026-12-22-api-platine.json, alles unter /api/v1/platine/.
import { S, esc, toast, mitKennwort } from "./app.js";
import { halter, halteAktiv } from "./halten.js";
import { t as tr } from "./sprache.js";
export { halteAktiv };

// ------------------------------------------------------------------ Abfragen
/** Anfrage an /api/v1/platine/<pfad>. koerper als JSON oder roh (Blob, ArrayBuffer) mit opt.kopf. Wirft Error mit .status
 *  (0 = keine Verbindung) und dem deutschen Text des Geräts. opt: { timeout, signal, keepalive, roh, kopf }. */
export const platineApi = (methode, pfad, koerper, opt = {}) => mitKennwort(() => anfragen(methode, pfad, koerper, opt), methode !== "GET");
async function anfragen(methode, pfad, koerper, opt) {
  const init = { method: methode, headers: { ...opt.kopf }, keepalive: !!opt.keepalive };
  if (opt.roh !== undefined) init.body = opt.roh;
  else if (koerper !== undefined) { init.body = JSON.stringify(koerper); init.headers["Content-Type"] = "application/json"; }
  const ab = new AbortController(), halt = () => ab.abort();
  const uhr = setTimeout(halt, opt.timeout || 5000);
  if (opt.signal) { if (opt.signal.aborted) halt(); else opt.signal.addEventListener("abort", halt); }
  init.signal = ab.signal;
  try {
    const r = await fetch("/api/v1/platine/" + pfad, init);
    let daten = null;
    try { daten = await r.json(); } catch (e) { if (ab.signal.aborted) throw e; }   // mitten in der Antwort abgerissen
    if (!r.ok) { const e = new Error(daten?.fehler || tr("Fehler vom Gerät ({status})", { status: r.status })); e.status = r.status; e.daten = daten; throw e; }
    return daten;
  } catch (e) {
    if (e.status === undefined) { const f = new Error(tr("Keine Verbindung zum Gerät.")); f.status = 0; throw f; }
    throw e;
  } finally { clearTimeout(uhr); opt.signal?.removeEventListener("abort", halt); }
}

/** Ruft f immer wieder auf, nie zwei zugleich, ms nach dem Ende des letzten Laufs; ruht, solange die Seite verdeckt ist.
 *  ms: Zahl oder Funktion. → { aus(), gleich() } */
export function takten(f, ms) {
  let aus = false, uhr = null, laeuft = false, nochmal = false;
  const los = async () => {
    uhr = null;
    if (aus || laeuft) { nochmal = laeuft; return; }
    laeuft = true;
    if (!document.hidden) { try { await f(); } catch (e) { if (e.status === undefined) console.error(e); } }
    laeuft = false;
    if (aus) return;
    uhr = setTimeout(los, nochmal ? 0 : typeof ms === "function" ? ms() : ms);
    nochmal = false;
  };
  const gleich = () => { clearTimeout(uhr); los(); };
  const sichtbar = () => { if (!document.hidden) gleich(); };
  document.addEventListener("visibilitychange", sichtbar);
  los();
  return { gleich, aus() { aus = true; clearTimeout(uhr); document.removeEventListener("visibilitychange", sichtbar); } };
}

// ------------------------------------------------------------------ Was für eine Platine ist da?
/** Letzter Stand von GET platine/software. Nur 404 heißt „gibt es hier nicht“; ohne Verbindung bleibt der letzte Stand stehen. */
export const P = { software: null, fehlt: false, getrennt: false };
let laedt = null;
export function platineLaden(timeout = 2500) {
  laedt ||= platineApi("GET", "software", undefined, { timeout }).then(d => {
    P.software = d; P.fehlt = P.getrennt = false;
  }, e => {
    if (e.status === 404) { P.software = null; P.fehlt = true; P.getrennt = false; } else P.getrennt = true;
  }).then(() => { laedt = null; return P.software; });
  return laedt;
}
const eigene = () => S.zustand?.regel?.geraet === "originalplatine";
/** Hauptplatine, die mit eigener Software läuft oder laufen kann (auch vor dem ersten Aufspielen und im Lader). */
export const platineDa = () => eigene() || P.software?.geraet === 2;
/** Eigene Software auf der Hauptplatine: Programm oder Lader. */
export const platineEigen = () => eigene() || ["programm", "lader"].includes(P.software?.modus);
/** Anschluss CNP zum ersten Aufspielen am Tisch ist eingebaut. */
export const cnpDa = () => P.software?.cnp?.eingebaut === true;

// ------------------------------------------------------------------ Halten-zum-Schalten
export const AUSGANG = { pumpe: tr("Pumpe"), ventil_kessel: tr("Kesselventil"), ventil_netz: tr("Festwasserventil"), ssr_kaffee: tr("Heizung Kaffee"), ssr_dampf: tr("Heizung Dampf") };
const HALTE_TEXT = { aus: tr("Halten"), wartet: tr("Schaltet …"), an: tr("An"), endet: tr("Schaltet ab …"), abgelehnt: tr("Halten"), unbestaetigt: tr("Aus nicht bestätigt") };
const sek = ms => `${Math.ceil(ms / 1000)}\u00a0s`;

/** Taste zum Halten. Sie gehört in einen eigenen Bereich, den Livewerte nicht neu zeichnen: Den Zustand schreibt halteBinden
 *  selbst hinein. Nach eigenem Neuzeichnen auffrischen() aufrufen. */
export const halteTaste = (ausgang, titel = AUSGANG[ausgang] || ausgang, gesperrt = false) =>
  `<button type="button" class="halten" data-halten="${esc(ausgang)}" data-phase="aus" ${gesperrt ? "disabled" : ""}><i class="halten-rest" aria-hidden="true"></i><span class="halten-titel">${esc(titel)}</span><span class="halten-stand" aria-live="polite">${HALTE_TEXT.aus}</span></button>`;

// Verdecken, Schließen und Zurückkommen gelten für die eine gehaltene Taste, auch wenn ihre Seite schon abgebaut ist (AUS offen).
let gehalten = null;
document.addEventListener("visibilitychange", () => { if (document.hidden) gehalten?.verlassen(); else gehalten?.zurueck(); });
window.addEventListener("pagehide", () => gehalten?.verlassen());
window.addEventListener("pageshow", () => gehalten?.zurueck());
window.addEventListener("blur", () => gehalten?.loslassen());
window.addEventListener("hashchange", () => gehalten?.loslassen());

/**
 * Bindet alle Halte-Tasten unter el. beiStand(ausgang, { phase, rest_ms, text }) meldet jede Änderung (Phasen: halten.js).
 * → { auffrischen(), abbauen() }. abbauen lässt los und schaltet ab; das AUS läuft danach weiter, bis es bestätigt ist.
 */
export function halteBinden(el, { beiStand = () => {}, senden } = {}) {
  const schicken = senden || ((ausgang, an, opt) => platineApi("POST", "service/ausgang", { ausgang, an }, { timeout: 3000, ...opt }));
  const staende = new Map();
  let finger = null, spanne = 0, knopf = null;   // knopf: die gedrückte Taste selbst, nicht ihre Nachfolgerin nach einem Neuzeichnen
  const taste = a => el.querySelector(`[data-halten="${CSS.escape(a)}"]`);
  function malen(ausgang) {
    const b = taste(ausgang), s = staende.get(ausgang);
    if (!b || !s) return;
    b.dataset.phase = s.phase;
    const t = s.phase === "an" && s.rest_ms != null ? `${tr("An")} · ${sek(s.rest_ms)}` : HALTE_TEXT[s.phase];
    const st = b.querySelector(".halten-stand");
    if (st.textContent !== t) st.textContent = t;
    b.style.setProperty("--rest", s.phase === "an" && spanne ? (s.rest_ms / spanne).toFixed(3) : "0");
  }
  function melden(ausgang, s) {
    const vor = staende.get(ausgang)?.phase;
    staende.set(ausgang, s);
    if (s.phase === "an" && vor !== "an") spanne = s.rest_ms || 0;
    malen(ausgang);
    if (s.phase !== vor) {
      if (s.phase === "abgelehnt" && s.text) toast(s.text, true);
      if (s.phase === "unbestaetigt") toast(s.rest_ms ? tr("Aus ist nicht bestätigt. Die Hauptplatine schaltet in {a} selbst ab.", { a: sek(s.rest_ms) }) : tr("Aus ist nicht bestätigt. Im Zweifel die Maschine am Netzschalter ausschalten."), true);
      if (!halteAktiv()) gehalten = null;
    }
    beiStand(ausgang, s);
    // Ist die Taste beim Halten verschwunden (Seite neu gezeichnet), käme kein Loslassen mehr an
    if ((s.phase === "an" || s.phase === "wartet") && !knopf?.isConnected) h(ausgang).loslassen();
  }
  const alle = new Map();
  const h = ausgang => {
    if (!alle.has(ausgang)) alle.set(ausgang, halter({ senden: (an, opt) => schicken(ausgang, an, opt), melden: s => melden(ausgang, s) }));
    return alle.get(ausgang);
  };
  function druecken(b) {
    if (!b || b.disabled) return false;
    const x = h(b.dataset.halten);
    if (halteAktiv()) return false;   // zweiter Finger, oder das AUS davor ist noch offen
    gehalten = x; knopf = b;
    return x.druecken();
  }
  const los = () => { finger = null; gehalten?.loslassen(); };
  const hoerer = {
    pointerdown: e => {
      const b = e.target.closest?.("[data-halten]");
      if (!b || e.button !== 0) return;
      if (finger === null && druecken(b)) { finger = e.pointerId; try { b.setPointerCapture(e.pointerId); } catch { /* Finger schon weg */ } }
    },
    pointerup: e => { if (e.pointerId === finger) los(); },
    pointercancel: e => { if (e.pointerId === finger) los(); },
    lostpointercapture: e => { if (e.pointerId === finger) los(); },
    contextmenu: e => { if (e.target.closest?.("[data-halten]")) e.preventDefault(); },
    keydown: e => {
      const b = e.target.closest?.("[data-halten]");
      if (!b || (e.key !== " " && e.key !== "Enter")) return;
      e.preventDefault();
      if (!e.repeat && finger === null && druecken(b)) finger = "taste";
    },
    keyup: e => { if (finger === "taste" && (e.key === " " || e.key === "Enter")) { e.preventDefault(); los(); } },
    focusout: () => { if (finger === "taste") los(); },
  };
  // Loslassen auch dann hören, wenn die Taste inzwischen ersetzt wurde: Der Browser meldet es dann am Dokument statt unter el
  const ENDE = ["pointerup", "pointercancel", "lostpointercapture"];
  for (const [art, f] of Object.entries(hoerer)) (ENDE.includes(art) ? document : el).addEventListener(art, f);
  return {
    auffrischen() { for (const a of staende.keys()) malen(a); },
    abbauen() { for (const [art, f] of Object.entries(hoerer)) (ENDE.includes(art) ? document : el).removeEventListener(art, f); if (finger !== null) los(); },
  };
}
