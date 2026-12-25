// Seite „Sicherheitsgrenzen“ (Einstellungen › Technik und Service › Sicherheitsgrenzen): die festen Grenzen der Wächter des
// Regelrechners, nur lesbar, mit Erklärung, warum sie nicht einstellbar sind; dazu die Abschaltgrenzen der Kessel (früher auf
// „Kessel“), die sich nur absenken lassen. Die Werte kommen aus daten/handbuch.json und damit aus dem Quelltext
// des Regelrechners (handbuch_bauen.py liest rk_kern.c und rk_intern.h); sie sind nicht abgeschrieben.
import { esc, setHTML } from "../app.js";
import { I, kopfInfo } from "../ui.js";
import { regelSeite, ersatzDa, regel, fnr, hilfe, mitHilfe, einstLaden, einstAbschnitt, einstBinden, tippt, zurEinstellung } from "../regel.js";
import { hbDaten } from "../hb.js";
import { messText } from "../einheiten.js";
import { t } from "../sprache.js";

// Erklärung am Titel (app.js zeigt sie hinter dem ⓘ)
export const info = t("Die Grenzen der Wächter sind in der Software der Platine fest und lassen sich nirgends verstellen.\n")
  + t("Warum fest: Die Platine schaltet Heizung, Pumpe und Ventile allein. Ein Wächter, den man in der App oder am Display verstellen kann, schützt nicht mehr, sobald sich dort jemand irrt. Nur die Abschaltgrenzen der Kessel lassen sich absenken, nie anheben.");

const wertText = w => `${esc(w.text)} <b style="color:var(--text);font-weight:400">${esc(messText(w))}</b>`;
export default function seite() { return regelSeite(innen, undefined, { senden: true }); }

function innen() {
  let el, d = null;
  function zeichnen() {
    if (!el || !d || tippt(el)) return;
    const an = new Set((regel()?.fehler || []).map(f => fnr(f.nr)));
    // Die festen Grenzen stammen aus dem Quelltext des STM32 (Ersatzplatine) und gelten nur dort
    setHTML(el, `<div class="zwei">${ersatzDa() ? `<div><h2 style="margin-top:8px">${t("Wächter und ihre Grenzen")}</h2><div class="liste">${d.grenzen.map(g => {
        const aktiv = g.fehler.split("/").some(n => an.has(n));
        return `<div class="zeile"><span class="links"><span class="titel">${mitHilfe(`${g.fehler.split("/").join(" / ")} · ${g.titel}`, " " + hilfe("fehler-" + g.fehler.split("/")[0], g.fehler))}</span>
          <span class="sub">${g.werte.map(w => wertText(w)).join(" · ")}</span></span>
          <span class="r" style="color:${aktiv ? "var(--rot)" : "var(--leise)"}">${aktiv ? t("steht an") : ""}</span></div>`;
      }).join("")}</div></div>` : ""}
      <div>${einstAbschnitt(kopfInfo(t("Abschaltgrenzen der Kessel"), t("Sie lassen sich nur absenken, nie über den festen Wert anheben.")), ["tmax_kaffee", "tmax_dampf"], { tmax_kaffee: t("Kaffeekessel"), tmax_dampf: t("Dampfkessel") })}
      ${kopfInfo(t("Was sonst einstellbar ist"), t("Jede Einstellung nimmt die Platine nur innerhalb dieser Grenzen an."))}<div class="liste">
        ${ersatzDa() ? `<a class="zeile tipp" href="#/fuehler"><span class="links"><span class="titel">${t("Strom und Fühler")}</span><span class="sub">${t("Stromgrenze, Fühler, Drücke")}</span></span><span class="r">${I.chev}</span></a>` : ""}
        <a class="zeile tipp" href="#/wasser"><span class="links"><span class="titel">${t("Wasser und Bezug")}</span><span class="sub">${t("Füllzeit, Bezugsdauer, Pumpenschonung")}</span></span><span class="r">${I.chev}</span></a></div></div></div>`);
    zurEinstellung();
  }
  return {
    async aufbauen(e) {
      el = e;
      e.innerHTML = `<p class="lesetext leise">${t("Wird geladen …")}</p>`;
      try { d = await hbDaten(); } catch { e.innerHTML = `<div class="karte"><p class="lesetext">${t("Die Grenzen ließen sich nicht laden.")}</p></div>`; return; }
      einstBinden(el, zeichnen);
      await einstLaden();
      zeichnen();
    },
    zustand() { zeichnen(); },
  };
}
