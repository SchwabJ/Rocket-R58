// Bausteine der geführten Seiten „Hauptplatine“ (Software, Aufspielen, Einrichtung): große Zustandszeichen, Ring, Schrittleiste.
import { esc } from "./app.js";
import { mitInfo } from "./ui.js";
import { t as tr, locale } from "./sprache.js";

const P = 'fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"';
export const HAKEN = `<svg viewBox="0 0 24 24" ${P}><path d="M5.5 12.6l4.3 4.3 8.7-9.6"/></svg>`;
const FORM = {
  gut: HAKEN,
  fehler: `<svg viewBox="0 0 24 24" ${P}><path d="M7 7l10 10M17 7L7 17"/></svg>`,
  achtung: `<svg viewBox="0 0 24 24" ${P}><path d="M12 6v7.5M12 17.6v.1"/></svg>`,
  chip: `<svg viewBox="0 0 24 24" ${P} stroke-width="1.8"><rect x="7" y="7" width="10" height="10" rx="1.5"/><path d="M10 4v3M14 4v3M10 17v3M14 17v3M4 10h3M4 14h3M17 10h3M17 14h3"/></svg>`,
  stumm: `<svg viewBox="0 0 24 24" ${P}><path d="M7 12h10"/></svg>`,
};
/** Großes rundes Zeichen: gut (grün), fehler (rot), achtung (Kupfer), chip (Kupfer), stumm (grau), warte (dreht). */
export const zeichen = art => `<div class="hp-zeichen ${art}">${art === "warte" ? '<span class="dreh" aria-label="" + tr("läuft") + ""></span>' : FORM[art]}</div>`;

const R = 88, U = 2 * Math.PI * R;
/** Fortschrittsring. prozent 0…100 mit Zahl in der Mitte; null = Fortschritt unbekannt: Der Bogen kreist, mitte steht darin. */
export function ring(prozent, mitte = "") {
  const a = prozent == null ? .22 : Math.max(0, Math.min(100, prozent)) / 100;
  return `<div class="hp-ring${prozent == null ? " kreist" : ""}" role="progressbar" aria-valuemin="0" aria-valuemax="100"${prozent == null ? "" : ` aria-valuenow="${Math.round(prozent)}"`}>
    <svg viewBox="0 0 200 200" aria-hidden="true"><circle cx="100" cy="100" r="${R}" class="spur"/><circle cx="100" cy="100" r="${R}" class="bogen" stroke-dasharray="${(a * U).toFixed(1)} ${U.toFixed(1)}"/></svg>
    <span class="hp-ring-mitte">${prozent == null ? esc(mitte) : `${Math.round(prozent)}<small>%</small>`}</span></div>`;
}

/** Schritte eines Ablaufs untereinander: erledigt, gerade dran, noch offen. schritte: [[id, Titel]], jetzt: id. */
export function ablauf(schritte, jetzt) {
  const n = schritte.findIndex(([id]) => id === jetzt);
  return `<ol class="hp-ablauf">${schritte.map(([, t], i) => `<li class="${i < n ? "da" : i === n ? "dran" : ""}"${i === n ? ' aria-current="step"' : ""}><i aria-hidden="true"></i>${esc(t)}</li>`).join("")}</ol>`;
}

/** Leiste oben: Schritt n (ab 0) von m. */
export const leiste = (n, m, wort = tr("Schritt")) => `<div class="hp-leiste" role="img" aria-label="${wort} ${tr("{a} von {m}", { a: n + 1, m })}">${Array.from({ length: m }, (_, i) => `<i class="${i < n ? "da" : i === n ? "dran" : ""}"></i>`).join("")}</div>
  <p class="hp-nr">${wort} ${tr("{a} von {m}", { a: n + 1, m })}</p>`;

/** Kopf eines Schritts: großer Titel, höchstens eine kurze Zeile darunter, Erklärung hinter dem ⓘ. */
export const kopf = (titel, unter, erkl) => `<div class="hp-kopf"><p class="hp-titel">${erkl ? mitInfo(titel, erkl) : esc(titel)}</p>${unter ? `<p class="hp-unter">${esc(unter)}</p>` : ""}</div>`;
/** Mittige Meldung: Zeichen, Titel, eine Zeile. */
export const meldung = (art, titel, unter, erkl) => `<div class="hp-meldung">${zeichen(art)}<p class="hp-titel">${erkl ? mitInfo(titel, erkl) : esc(titel)}</p>${unter ? `<p class="hp-unter">${esc(unter)}</p>` : ""}</div>`;
/** Kleine Statuszeile mit Punkt: gut | warte | achtung | aus. */
export const pille = (art, text) => `<p class="hp-pille ${art}" role="status"><i aria-hidden="true"></i>${esc(text)}</p>`;
/** Uhrzeit oder Datum zu einem Zeitstempel der API in s; ohne gestellte Uhr (ESP eben gestartet) nichts. */
export function wann(s) {
  if (!s || s < 1577836800) return "";
  const d = new Date(s * 1000), heute = new Date().toDateString() === d.toDateString();
  return heute ? d.toLocaleTimeString(locale(), { hour: "numeric", minute: "2-digit" }) : d.toLocaleDateString(locale(), { day: "numeric", month: "numeric", year: "numeric" });
}
