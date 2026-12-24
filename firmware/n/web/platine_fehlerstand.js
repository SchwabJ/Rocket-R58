// Fehler der Hauptplatine, wie GET platine/fehler sie meldet: ein Stand für die Startseite, die Seite „Fehler“ und die Diagnose,
// dazu die Zeilen, die zu einem Fehler führen, und die Leeransichten der drei Seiten.
import { S, esc, ohneDisplay } from "./app.js";
import { I } from "./ui.js";
import { regel } from "./regel.js";
import { platineApi, platineEigen } from "./platine.js";
import { fehlerGruppen, fehlerFarbe, kuerzel, bestehtWort } from "./platine_diag.js";

/** Letzte Antwort. Nur 404 heißt „gibt es hier nicht“; bei allen anderen Fehlern bleibt der letzte Stand stehen. */
export const F = { fehler: null, verlauf: [], fehlt: false, meldung: "", getrennt: false };
let laedt = null;
export function fehlerLaden() {
  laedt ||= platineApi("GET", "fehler").then(d => {
    Object.assign(F, { fehler: d?.fehler || [], verlauf: d?.verlauf || [], fehlt: false, meldung: "", getrennt: false });
  }, e => Object.assign(F, e.status === 404 ? { fehler: null, verlauf: [], fehlt: true } : { meldung: e.message, getrennt: e.status === 0 }))
    .then(() => { laedt = null; });
  return laedt;
}
/** Eigene Software auf der Originalplatine, oder der ESP hängt schon an CN4 und müsste sie dort hören. */
export const platineSeiten = () => platineEigen() || ohneDisplay();

export const ampel = (stand, wort = "") => `<i class="pd-ampel ${stand}"${wort ? ` role="img" aria-label="${esc(wort)}"` : ' aria-hidden="true"'}></i>`;
export const farbWort = { rot: "Störung", gelb: "Hinweis", gut: "in Ordnung", neutral: "" };
/** Zeile, die zu einem Fehler führt. sub: kurzer Text darunter. */
export const fehlerZeile = (f, sub, farbe = fehlerFarbe(f)) => `<a class="zeile tipp" href="#/fehler?nr=${Number(f.nr)}">${ampel(farbe, farbWort[farbe])}<span class="links"><span class="titel">${esc(f.name)}</span>
  ${sub ? `<span class="sub">${sub}</span>` : ""}</span><span class="r">${I.chev}</span></a>`;

const EINRICHTUNG = 21;   // F21: kein Schaden, es fehlt nur die Einrichtung. Dorthin geht es ohne Umweg
/** Karten für die Startseite: höchstens drei Fehler, jeder führt mit einem Tipp zu seiner Seite. "" ohne Fehler. */
export function fehlerHinweis() {
  if (!platineSeiten() || F.fehlt) return "";
  // Der Zustand kommt jede Sekunde, die Texte erst mit GET platine/fehler: So lange genügt der Name aus dem Zustand
  const l = F.fehler ? fehlerGruppen(F.fehler).aktiv : (regel()?.fehler || []).map(f => ({ nr: f.nr, name: f.text, zustand: f.aktiv ? "aktiv" : "verriegelt", quittierbar: !!f.verriegelt }));
  if (!l.length) return "";
  const zeile = f => f.nr === EINRICHTUNG
    ? `<a class="zeile tipp" href="#/platine-einrichtung">${ampel("gelb")}<span class="links"><span class="titel">Einrichtung fortsetzen</span><span class="sub">heizt erst danach</span></span><span class="r">${I.chev}</span></a>`
    : fehlerZeile(f, [kuerzel(f.nr), f.zustand === "aktiv" ? bestehtWort(f.nr) : "jetzt quittieren"].filter(Boolean).join(" · "));
  const mehr = l.length > 3 ? `<a class="zeile tipp" href="#/fehler"><span class="links"><span class="titel">Alle ${l.length} Fehler</span></span><span class="r">${I.chev}</span></a>` : "";
  return `<div class="liste pd-melder" role="alert">${l.slice(0, l.length > 3 ? 2 : 3).map(zeile).join("")}${mehr}</div>`;
}
/** Ändert sich die Fehlerliste im Zustand, sofort neu laden statt auf den nächsten Takt zu warten. */
export const fehlerMarke = () => JSON.stringify((regel()?.fehler || []).map(f => [f.nr, f.aktiv, f.verriegelt])) + (S.zustand?.verbindung?.maschine ?? "");

const FORM = { warte: '<span class="dreh" aria-label="lädt"></span>', gut: '<path d="M5.5 12.6l4.3 4.3 8.7-9.6"/>', stumm: '<path d="M7 12h10"/>', rot: '<path d="M7 7l10 10M17 7L7 17"/>' };
/** Mittige Ansicht für „lädt“, „nichts da“, „keine Verbindung“. */
export const leer = (art, titel, unter = "") => `<div class="pd-leer ${art}"><div class="pd-zeichen">${art === "warte" ? FORM.warte
  : `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${FORM[art]}</svg>`}</div>
  <p class="pd-gross">${esc(titel)}</p>${unter ? `<p class="pd-unter">${esc(unter)}</p>` : ""}</div>`;
export const fehltPlatine = () => leer("stumm", "Gibt es hier nicht", "Nur mit eigener Software auf der Originalplatine");
/** Zeitpunkt aus Unix-Sekunden: „heute 14:32“, „gestern 9:05“, „19.12. 14:32“; ohne gestellte Uhr leer. */
export function wann(s) {
  if (!s || s < 1577836800) return "";   // vor 2020: die Uhr des ESP war noch nicht gestellt
  const d = new Date(s * 1000), tag = x => new Date(x.getFullYear(), x.getMonth(), x.getDate()).getTime();
  const n = Math.round((tag(new Date()) - tag(d)) / 86400000), uhr = d.toLocaleTimeString("de-DE", { hour: "numeric", minute: "2-digit" });
  return n === 0 ? `heute ${uhr}` : n === 1 ? `gestern ${uhr}` : `${d.getDate()}.${d.getMonth() + 1}. ${uhr}`;
}
