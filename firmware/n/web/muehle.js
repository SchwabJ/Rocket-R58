// Mühle an der smarten Steckdose: Stand und Schalter, für die Startseite und die Seite „Mühle“ (GET/POST /api/v1/muehle).
import { esc, api, toast } from "./app.js";
import { schalter } from "./ui.js";
import { t } from "./sprache.js";

export const TYPEN = { meross: "Meross", shelly: "Shelly", tasmota: "Tasmota", matter: "Matter" };

/** null: nicht zu erfahren (keine Verbindung, ältere Firmware). */
export async function muehleLaden() {
  try { return await api("/api/v1/muehle", { timeout: 4000 }); } catch { return null; }
}
/** Zeile mit Schalter. anzeige wie am großen Display: 1 aus, 2 an, 3 die Steckdose antwortet nicht. */
export function muehleZeile(m, sub = "") {
  const gestoert = m.anzeige === 3;
  const unter = gestoert ? (m.schluessel_falsch ? t("Zugangsdaten passen nicht") : t("antwortet nicht")) : sub;
  return `<div class="zeile"><span class="links"><span class="titel">${t("Mühle")}</span>${unter ? `<span class="sub${gestoert ? " rot" : ""}">${esc(unter)}</span>` : ""}</span>
    <span class="r">${schalter(gestoert ? null : m.anzeige === 2, t("Mühle"), "data-muehle")}</span></div>`;
}
/** Klick auf den Schalter: true, wenn es einer war. Ohne bekannten Stand heißt Antippen „ein“, wie am Display. */
export async function muehleKlick(ev, m) {
  if (!ev.target.closest("[data-muehle]") || !m) return false;
  try { await api("/api/v1/muehle", { methode: "POST", koerper: { aktion: "schalten", an: m.anzeige !== 2 } }); }
  catch (e) { toast(!e.status ? t("Keine Verbindung zum Gerät.") : e.daten?.fehler || t("Ließ sich nicht schalten."), true); }
  return true;
}
