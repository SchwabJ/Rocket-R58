// Kennwort der App (freiwillig, main/zugang.c). Verlangt eine Anfrage die Anmeldung (401, code „kennwort“), fragt ein Blatt danach, und die
// Anfrage geht noch einmal hinaus. app.js und platine.js laden diese Datei erst, wenn es so weit ist.
import { blatt } from "./ui.js";
import { t } from "./sprache.js";

export const feld = (id, titel, art = "current-password", platz = "") => `<label class="zeile wlan-feld"><span class="titel">${titel}</span>
  <input id="${id}" type="password" autocomplete="${art}" maxlength="64" placeholder="${platz}"></label>`;
// Der Schlüsselbund braucht einen Benutzernamen, sonst merkt er sich das Kennwort nicht
export const BENUTZER = `<input type="text" autocomplete="username" value="Rocket" hidden readonly>`;

/** POST /api/v1/zugang. Wirft mit deutschem Text; e.code: falsch, warten, laenge … */
export async function zugang(koerper) {
  let r, d = null;
  const ab = new AbortController(), uhr = setTimeout(() => ab.abort(), 12000);
  try {
    r = await fetch("/api/v1/zugang", { method: koerper ? "POST" : "GET", signal: ab.signal, ...(koerper ? { body: JSON.stringify(koerper), headers: { "Content-Type": "application/json" } } : {}) });
    d = await r.json();
  } catch { if (!r) throw new Error(t("Keine Verbindung zum Gerät.")); } finally { clearTimeout(uhr); }
  if (!r.ok) { const e = new Error(d?.fehler || t("Fehler vom Gerät ({status})", { status: r.status })); e.code = d?.code; throw e; }
  return d;
}

let offen = null, abgelehnt = null;   // abgelehnt: Adresse der Seite, auf der abgebrochen wurde (Abfragen im Takt fragen dort nicht wieder)

/** → true, sobald dieser Browser angemeldet ist, false bei „Abbrechen“. Mehrere Anfragen zugleich teilen sich ein Blatt. */
export function anmelden(vonHand) {
  if (offen) return offen;
  if (!vonHand && abgelehnt === location.hash) return Promise.resolve(false);
  offen = new Promise(fertig => {
    let gut = false;
    const b = blatt(`<div class="blatt-kopf"><button type="button" data-b="zu">${t("Abbrechen")}</button><span class="blatt-titel">${t("Kennwort")}</span><button type="button" data-b="ok" style="font-weight:600">${t("Anmelden")}</button></div>
      <form>${BENUTZER}<div class="liste">${feld("zg-kennwort", t("Kennwort"))}</div><p class="lesetext zg-fehler" role="alert" style="min-height:1.4em;text-align:center"></p></form>`,
    async was => was === "ok" ? senden() : false);
    const senden = async () => {
      const f = b.querySelector("#zg-kennwort"), knopf = b.querySelector('[data-b="ok"]');
      knopf.disabled = true;
      try { await zugang({ aktion: "anmelden", kennwort: f.value }); gut = true; b.remove(); return false; }
      catch (e) { b.querySelector(".zg-fehler").textContent = e.message; knopf.disabled = false; f.select(); return true; }
    };
    b.querySelector("form").addEventListener("submit", e => { e.preventDefault(); senden(); });
    b.querySelector("#zg-kennwort").focus({ preventScroll: true });
    new MutationObserver((_, mo) => {
      if (b.isConnected) return;
      mo.disconnect(); offen = null; abgelehnt = gut ? null : location.hash; fertig(gut);
    }).observe(document.body, { childList: true });
  });
  return offen;
}
