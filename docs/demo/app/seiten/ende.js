// Unterseite „Ende des Bezugs“ (Kaffee › Ende des Bezugs): womit ein Bezug ohne Rezept endet (Regeln shot.ende_art, shot.ausbeute_g,
// shot.ende_s). Ein aktives Rezept bestimmt das allein, dann steht hier nur der Weg dorthin.
import { S, api, esc, setHTML } from "../app.js";
import { kopfInfo, I, rezeptName } from "../ui.js";
import { regelZeile, regelKlick } from "../komma.js";
import { geraeteBinden } from "../geraete.js";
import { regelDa, fehltHier } from "../regel.js";
import { ENDE, ENDE_INFO, endeArten, endeText, merken, waageDa, waageJetzt } from "../waage.js";
import { t as tr } from "../sprache.js";

export const info = ENDE_INFO;
const INFO_ZIEL = tr("Gewicht ist, was im Becher ankommen soll. Sobald ein Rezept aktiv ist, gelten nur dessen Werte.\nDas Shot-Ziel bewertet den Shot, die Zeit hier beendet ihn.");

export default function seite() {
  let el, rezept = null;
  function zeichnen() {
    if (!el) return;
    if (!regelDa()) { setHTML(el, fehltHier(regelDa)); return; }
    const r = S.regeln;
    if (!r || !S.rdef["shot.ende_art"]) { setHTML(el, ""); return; }
    if (rezept) {
      const wg = waageJetzt(), e = wg?.ende;
      setHTML(el, `<div class="liste"><a class="zeile tipp" href="#/rezepte"><span class="links"><span class="titel">${tr("Aktives Rezept")}</span>
        <span class="sub">${esc([rezeptName(rezept), e && e.art !== "aus" ? endeText(e.art, wg.ziel_g, e.zeit_s) : ""].filter(Boolean).join(" · "))}</span></span><span class="r">${I.chev}</span></a></div>`);
      return;
    }
    const art = r["shot.ende_art"], zeit = art === "zeit" || art === "zuerst", gewicht = waageDa() || art === "gewicht" || art === "zuerst";
    const zeile = a => `<button type="button" class="zeile tipp wlan-netz" data-regel-setzen="shot.ende_art" data-wert="${a}" aria-pressed="${a === art}"><span class="links"><span class="titel">${ENDE[a]}</span></span><span class="r kupfer">${a === art ? "✓" : ""}</span></button>`;
    setHTML(el, `<div class="eng"><div class="liste">${endeArten(art).map(zeile).join("")}</div>
      ${gewicht || zeit ? `${kopfInfo(tr("Ziel"), INFO_ZIEL)}<div class="liste waage-ziel">${gewicht ? regelZeile(r, "shot.ausbeute_g", tr("Gewicht")) : ""}${zeit ? regelZeile(r, "shot.ende_s", tr("Zeit")) : ""}</div>` : ""}</div>`);
  }
  return {
    async aufbauen(e) {
      el = e;
      geraeteBinden(el, r => { merken(r); zeichnen(); });
      el.addEventListener("click", async ev => {
        const st = ev.target.closest("[data-regel]"), r = st && await regelKlick(S.regeln, st);
        if (r) { merken(r); zeichnen(); }
      });
      if (!S.regeln) await api("/api/v1/regeln").catch(() => {});
      try { const r = await api("/api/v1/rezepte"); rezept = r.rezepte.find(x => x.id === r.aktiv) || null; } catch { /* ohne Rezept */ }
      zeichnen();
    },
    zustand() { zeichnen(); },
    abbauen() { el = null; },
  };
}
