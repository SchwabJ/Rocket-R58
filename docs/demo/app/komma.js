// Regeln mit Nachkommastellen (Vertrag: „nachkomma“, z. B. 18,3 g Kaffee je Bezug): Zeile und Eingabe mit Komma. Komma und
// Punkt werden angenommen. Alle anderen Regeln gehen unverändert an ui.js.
import { S, esc, zahl, api, toast } from "./app.js";
import { blatt, stepper, regelZeile as ganzeZeile, regelKlick as ganzerKlick, regelFehler } from "./ui.js";
import { t as tr } from "./sprache.js";

const SCHRITT = { "shot.dosis_doppelt_g": 0.1 };   // − und +, sonst 1; genauer: Wert antippen
const rund = (v, nk) => Math.round(v * 10 ** nk) / 10 ** nk;

/** Getippte Zahl mit Komma oder Punkt; NaN, wenn es keine ist (auch „1e3“ oder „0x10“). */
export const kommaZahl = t => /^\s*(\d+([.,]\d*)?|[.,]\d+)\s*$/.test(t) ? Number(String(t).trim().replace(",", ".")) : NaN;
/** Wert, wie er im Eingabefeld steht: mit Komma. */
export const kommaFeld = v => v == null ? "" : String(v).replace(".", ",");
/** Wert mit Einheit. Die Dosis immer mit einer Stelle („18,0 g“), andere nur, wenn sie eine haben. */
export function kommaText(id, v) {
  const d = S.rdef[id] || {}, nk = id === "shot.dosis_doppelt_g" || v % 1 ? d.nachkomma : 0;
  return `${zahl(v, nk)}${d.einheit ? "\u00a0" + d.einheit : ""}`;
}
/** Warum der getippte Wert nicht geht, sonst null. */
export function kommaFehler(d, n) {
  const [lo, hi] = d.bereich || [];
  if (!Number.isFinite(n)) return tr("Bitte eine Zahl eintragen.");
  if (Math.abs(n - rund(n, d.nachkomma)) > 1e-9) return d.nachkomma === 1 ? tr("Höchstens eine Nachkommastelle.") : tr("Höchstens {nachkomma} Nachkommastellen.", { nachkomma: d.nachkomma });
  if (lo != null && (n < lo || n > hi)) return `${tr("Möglich: {a} bis {b}", { a: zahl(lo), b: zahl(hi) })} ${d.einheit || ""}`.trim();
  return null;
}

export function regelZeile(regeln, id, titel, sub, markiert = false) {
  const d = S.rdef[id];
  // Ohne Wert zeigt ui.js „Festlegen“; der Klick darauf landet unten in regelKlick
  if (!d?.nachkomma || regeln?.[id] == null) return ganzeZeile(regeln, id, titel, sub, markiert);
  const name = titel || d.label, text = esc(kommaText(id, regeln[id]));
  const wert = `<button type="button" class="wert-tipp" data-regel="${esc(id)}" data-r="0" data-titel="${esc(name)}" aria-label="${esc(name)} ${tr("{text}, ändern", { text })}">${text}</button>`;
  return `<div class="zeile${markiert ? " markiert" : ""}"><span class="links"><span class="titel">${esc(name)}</span>${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span>
    <span class="r">${d.nachkomma > 1 ? wert : stepper(id, name, wert, false, "data-regel")}</span></div>`;   // ein Preis wird getippt, nicht gestuft
}

/** Klick auf Stepper, Wert oder „Festlegen“. Gibt die neuen Regeln zurück (oder null). */
export async function regelKlick(regeln, knopf) {
  const id = knopf.dataset.regel, d = S.rdef[id];
  if (!d?.nachkomma || !regeln) return ganzerKlick(regeln, knopf);
  const senden = n => api("/api/v1/regeln", { methode: "PUT", koerper: { [id]: n } });
  const richtung = Number(knopf.dataset.r), alt = regeln[id] ?? d.standard;
  if (!richtung || alt == null) return eingeben(id, knopf.dataset.titel, alt, senden);
  const n = rund(alt + richtung * (SCHRITT[id] || 1), d.nachkomma);
  const [lo, hi] = d.bereich || [-Infinity, Infinity];
  if (n < lo || n > hi) { toast(`${tr("Möglich: {a} bis {b}", { a: zahl(lo), b: zahl(hi) })} ${d.einheit || ""}`.trim()); return null; }
  try { return await senden(n); }
  catch (e) { toast(regelFehler(e), true); return null; }
}

/** Blatt mit einem Textfeld (Zifferntasten mit Komma). Bleibt offen, bis senden(n) gelingt; was nicht passt, steht darunter. */
function eingeben(id, titel, alt, senden) {
  const d = S.rdef[id], [lo, hi] = d.bereich || [], einheit = esc(d.einheit || ""), name = esc(titel || d.label);
  return new Promise(fertig => {
    const b = blatt(`<div class="blatt-kopf"><button data-b="zu">${tr("Abbrechen")}</button><span>${name}</span><button data-b="ok" style="font-weight:600">${tr("Sichern")}</button></div>
      <div class="liste"><label class="zeile"><span class="titel">${tr("Wert")}</span><span class="r"><input type="text" class="zahlfeld" inputmode="decimal" autocomplete="off" enterkeyhint="done"
        value="${kommaFeld(alt)}" data-wert-feld aria-label="${name}"><span class="einheit-text">${einheit}</span></span></label></div>
      <p class="f-fehler unter-liste" role="alert"></p>
      ${lo != null ? `<p class="liste-wert">${tr("Möglich: {a} bis {b}", { a: zahl(lo), b: zahl(hi) })} ${einheit}</p>` : ""}`, async (aktion, el) => {
      if (aktion === "zu") { fertig(null); return false; }
      if (aktion !== "ok") return true;
      const feld = el.querySelector("[data-wert-feld]"), n = kommaZahl(feld.value);
      const fehler = t => { el.querySelector(".f-fehler").textContent = t; feld.focus(); return true; };
      const warum = kommaFehler(d, n);
      if (warum) return fehler(warum);
      try { fertig(await senden(n)); return false; }
      catch (e) { return fehler(regelFehler(e, id)); }
    });
    const feld = b.querySelector("[data-wert-feld]");
    b.addEventListener("click", e => { if (e.target === b && !b.dataset.geaendert) fertig(null); });
    b.addEventListener("input", () => { b.querySelector(".f-fehler").textContent = ""; });
    feld.addEventListener("keydown", e => { if (e.key === "Enter") b.querySelector('[data-b="ok"]').click(); });
    setTimeout(() => { feld.focus(); feld.select(); }, 60);
  });
}
