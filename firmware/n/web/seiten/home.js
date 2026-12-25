// Unterseite „Apple Home“ (Einstellungen › Verbindungen › Apple Home): Kopplungscode als QR und Zahl, verbundene Steuerungen, Zurücksetzen.
// Erscheint unter Verbindungen nur, wenn das Gerät Matter hat. Technische Details stehen unter Entwickler › Werte und Journal.
import { esc, setHTML, vorText, api, toast, S, abfrageTakt } from "../app.js";
import { qrSvg } from "../qr.js";
import { info } from "../ui.js";
import { t } from "../sprache.js";

export default function seite() {
  let el, timer, m = null, ohne = false, qr = { text: "", svg: "" };

  function zeichnen() {
    if (!el) return;
    if (!m) { setHTML(el, `<p class="leer-satz">${ohne ? t("Dieses Gerät hat kein Apple Home.") : t("Lädt …")}</p>`); return; }
    const k = m.kopplung || {};
    if (k.qr && qr.text !== k.qr) qr = { text: k.qr, svg: qrSvg(k.qr, { ecc: "M", titel: t("Kopplungscode") }) };
    const code = k.qr ? `<div class="karte" style="text-align:center"><div style="display:inline-block;background:var(--qr-grund);padding:12px;border-radius:12px;width:204px">${qr.svg}</div>
      <div style="font-size:24px;letter-spacing:1px;margin:14px 0 4px">${esc(k.manuell_lesbar || "")}</div>
      <div class="leise" style="font-size:16px">${t("In der Home-App „Gerät hinzufügen“ wählen und den Code scannen.")}</div></div>`
      : `<div class="karte"><p class="lesetext" style="margin:0">${t("Kein Kopplungscode: {a}.", { a: esc(k.manuell_lesbar || t("unbekannt")) })}</p></div>`;
    const starten = `<div class="knopf-info" style="margin-top:16px"><button class="knopf" data-kopplung>${t("Kopplung starten")}</button>${info(t("Öffnet die Kopplung für 15 Minuten, auch für eine weitere Steuerung."), t("Kopplung starten"))}</div>`;
    const ctrl = (m.controller || []).map(c => `<div class="zeile"><span class="titel">${esc(c.name)}</span>${c.seit_ms == null ? "" : `<span class="r">${esc(vorText(c.seit_ms, S.zustand?.ms ?? Date.now()))}</span>`}</div>`).join("");
    setHTML(el, `${code}${starten}<h2>${t("Verbunden")}</h2><div class="liste">${ctrl || `<div class="zeile"><span class="leise">${t("Noch keine Steuerung")}</span></div>`}</div>
      ${m.gekoppelt ? `<div class="abstand"></div><button class="knopf gefahr" data-zuruecksetzen>${t("Verbindungen zurücksetzen")}</button>` : ""}`);
  }
  // Ohne Verbindung bleibt der letzte Stand stehen (das Band sagt es); „kein Apple Home“ nur, wenn das Gerät es selbst sagt
  async function laden() {
    try { m = await api("/api/v1/matter"); } catch (e) { if (e.status) { m = null; ohne = true; } }
    zeichnen();
  }

  return {
    async aufbauen(e) {
      el = e;
      el.addEventListener("click", async ev => {
        const kb = ev.target.closest("[data-kopplung]");
        if (kb) {
          kb.disabled = true;
          try { const r = await api("/api/v1/matter", { methode: "POST", koerper: { aktion: "kopplung_starten" } }); toast(r.text || t("Kopplung offen.")); }
          catch (e) { toast(e.message || t("Kopplung ließ sich nicht starten."), true); }
          kb.disabled = false;
          return;
        }
        if (!ev.target.closest("[data-zuruecksetzen]")) return;
        if (!confirm(t("Alle Verbindungen zu Apple Home und anderen Steuerungen trennen?"))) return;
        try { await api("/api/v1/matter", { methode: "POST", koerper: { aktion: "zuruecksetzen" } }); toast(t("Verbindungen getrennt.")); }
        catch { toast(t("Ließ sich nicht zurücksetzen."), true); }
        laden();
      });
      zeichnen();
      await laden();
      timer = abfrageTakt(laden, 10000);
    },
    abbauen() { clearInterval(timer); },
  };
}
