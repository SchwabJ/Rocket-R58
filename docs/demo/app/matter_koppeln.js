// Matter-Steckdose der Mühle koppeln (POST /api/v1/muehle „koppeln“): Feld für den Kopplungscode, Verlauf und Fehler, gezeigt auf der
// Seite Mühle. Der ESP koppelt selbst (main/matter_dose.cpp), die Steckdose bleibt dabei in Apple Home.
import { esc } from "./app.js";
import { kopfInfo, DREH } from "./ui.js";
import { t as tr } from "./sprache.js";

const INFO = () => tr("Apple Home: Steckdose öffnen, unten auf das Zahnrad tippen und „Kopplungsmodus aktivieren“ wählen. Den Code, der dort erscheint, hier eintragen. Andere Apps für Matter haben dafür einen ähnlichen Punkt.\nDie Steckdose bleibt, wo sie ist. Die Rocket kommt als weitere Steuerung dazu und schaltet sie direkt im WLAN, ohne Internet und ohne Konto.\nDer Code wird nicht gespeichert. „Steckdose entfernen“ meldet die Rocket dort wieder ab.");

const FEHLER = {
  code: () => tr("Der Kopplungscode stimmt nicht. Er hat 11 Ziffern."),
  nicht_gefunden: () => tr("Keine passende Steckdose gefunden. Ist der Kopplungsmodus noch an?"),
  abgelehnt: () => tr("Die Steckdose nimmt den Code nicht an. Bitte den Kopplungsmodus neu aktivieren."),
  voll: () => tr("Die Steckdose nimmt keine weitere Steuerung an."),
  keine_dose: () => tr("Dieses Gerät lässt sich nicht schalten."),
  verbindung: () => tr("Die Steckdose antwortet nicht. Bitte noch einmal."),
  speicher: () => tr("Gerade zu wenig Speicher. Bitte gleich noch einmal."),
  laeuft: () => tr("Es läuft schon eine Kopplung."),
  belegt: () => tr("Gerade nicht möglich. Erst Bezug oder Update beenden."),
  wlan: () => tr("Der ESP muss dafür in deinem WLAN sein."),
  schon: () => tr("Erst die eingerichtete Steckdose entfernen."),
  netz: () => tr("Keine Verbindung zum Gerät."),
};
export const matterFehler = code => code ? (FEHLER[code] || FEHLER.verbindung)() : "";

/** Nur die Ziffern, wenn es ein manueller Kopplungscode mit richtiger Prüfziffer ist (Verhoeff, Matter Core 5.1.4.1), sonst "". */
export function kopplungscode(text) {
  const z = String(text).replace(/[\s\-–]/g, "");
  if (!/^\d{11}$/.test(z)) return "";
  const mal = (a, b) => a < 5 ? (b < 5 ? (a + b) % 5 : 5 + (a + b) % 5) : b < 5 ? 5 + (a - b) % 5 : (a - b + 5) % 5;   // Diedergruppe D5
  const tausch = [1, 5, 7, 6, 2, 8, 3, 0, 9, 4];
  let c = 0;
  [...z].reverse().forEach((s, i) => {
    let v = Number(s);
    for (let k = 0; k < i % 8; k++) v = tausch[v];
    c = mal(c, v);
  });
  return c ? "" : z;
}

const SCHRITTE = ["sucht", "prueft", "traegt_ein", "verbindet"];
const zeile = (titel, stand) => `<div class="zeile"><span class="links"><span class="titel${stand ? "" : " leise"}">${titel}</span></span><span class="r kupfer">${stand === 1 ? DREH : stand === 2 ? "✓" : ""}</span></div>`;

/** Solange der ESP koppelt: wo er gerade ist. */
export function matterVerlauf(schritt) {
  const i = Math.max(0, SCHRITTE.indexOf(schritt));
  return `<div class="liste">${[tr("Steckdose suchen"), tr("Code prüfen"), tr("Einrichten"), tr("Verbinden")].map((n, k) => zeile(n, k < i ? 2 : k === i ? 1 : 0)).join("")}</div>
    <div class="wlan-knoepfe"><button type="button" class="wlan-textknopf" data-koppeln-abbrechen>${tr("Abbrechen")}</button></div>`;
}

/** wert: der eben abgelehnte Code, damit ihn niemand noch einmal tippen muss. Er steht nur im Speicher der Seite. */
export const matterFormular = (fehler, wert) => `${kopfInfo(tr("Kopplungscode"), INFO())}<div class="liste"><label class="zeile wlan-feld"><span class="titel">${tr("Code")}</span>
    <input id="m-code" type="text" inputmode="numeric" autocomplete="off" autocapitalize="off" autocorrect="off" spellcheck="false" maxlength="20" placeholder="0000-000-0000" value="${esc(wert)}"></label></div>
  <p class="form-hinweis" role="alert">${esc(matterFehler(fehler))}</p>
  <div class="wlan-knoepfe"><button type="button" class="knopf haupt" data-koppeln>${tr("Koppeln")}</button></div>`;
