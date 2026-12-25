// Unterseite „Strom“ (Verlauf › Strom): Leistung jetzt, heute / 7 Tage / Monat, Balken je Tag mit Aufteilung und, sobald ein
// Strompreis eingetragen ist, die Kosten. Auf der Originalplatine sind alle Zahlen geschätzt (keine Strommessung): Stellgröße
// jeder Heizung × Heizleistung, dazu Pumpe und Ruheverbrauch (n_logik.c). Ältere Stände ohne „tage“ zeigen nur die Zahlen.
import { S, esc, setHTML, zahl, WT, api, abfrageTakt } from "../app.js";
import { info, mitInfo } from "../ui.js";
import { regelZeile, regelKlick } from "../komma.js";
import { originalDa } from "../regel.js";
import { breiteVon } from "../diagramm.js";
import { t as tr } from "../sprache.js";

const TEILE = [["auf", tr("Aufheizen"), "var(--kupfer)"], ["warm", tr("Warmhalten"), "color-mix(in srgb, var(--kupfer) 38%, transparent)"],
  ["bezug", tr("Bezüge"), "var(--crema)"]];
const HERKUNFT = {
  geschaetzt: tr("Die Hauptplatine misst keinen Strom. Gerechnet wird aus der Stellgröße jeder Heizung und ihrer Leistung, dazu die Pumpe und der Ruheverbrauch. Die Werte unten lassen sich anpassen."),
  abgeleitet: tr("Gemessener Gesamtstrom × 230 V. Die Netzspannung wird nicht gemessen."),
  gemessen: tr("Vom Zähler gemeldet."),
};
const AUFTEILUNG_INFO = tr("Aufheizen: vom Einschalten bis die Maschine durchgewärmt ist. Bezüge: während Wasser durch die Gruppe läuft. Warmhalten: alles andere, auch der Ruheverbrauch.");

/** kWh eines Tages je Teil; null, wenn der Tag keine Aufteilung hat. */
const teile = t => t.kwh == null || t.aufheizen_kwh == null || t.bezug_kwh == null ? null
  : { auf: t.aufheizen_kwh, bezug: t.bezug_kwh, warm: Math.max(0, t.kwh - t.aufheizen_kwh - t.bezug_kwh) };

export default function seite() {
  let el, timer, e = null, regeln = null;

  const kwh = v => v == null ? "–" : zahl(v, v < 10 ? 2 : 1);
  const euro = v => v == null || e.preis_ct_kwh == null ? "" : `${zahl(v * e.preis_ct_kwh / 100, 2)}\u00a0€`;

  function jetzt() {
    const wort = e.herkunft === "geschaetzt" ? `<span class="strom-wort">${tr("geschätzt")}</span>` : "";
    const w = e.leistung_w == null ? "–" : zahl(Math.round(e.leistung_w));
    return `<div class="karte strom-jetzt"><p class="kartenunter" style="margin:0">${tr("Jetzt")}${info(HERKUNFT[e.herkunft] || "", tr("Woher die Zahl kommt"))}</p>
      <p class="strom-watt"><b>${w}</b>${e.leistung_w == null ? "" : "<small>W</small>"}${wort}</p></div>`;
  }
  function summen() {
    const k = (v, t) => `<div><b>${kwh(v)}${v == null ? "" : "<small> kWh</small>"}</b><span>${t}</span>${euro(v) ? `<span class="strom-euro">${euro(v)}</span>` : ""}</div>`;
    return `<div class="karte"><div class="kennzahlen drei strom-summen">${k(e.heute_kwh, tr("heute"))}${k(e.woche_kwh, tr("7 Tage"))}${k(e.monat_kwh, tr("diesen Monat"))}</div></div>`;
  }
  function balkenBild(tage) {
    const W = Math.max(240, Math.min(648, breiteVon(el) - 32) - 32), H = 176, oben = 22, unten = 22;
    const max = Math.max(0.1, ...tage.map(t => t.kwh || 0)), bw = W / tage.length, b = Math.min(30, bw * .6);
    const hoehe = v => v / max * (H - oben - unten);
    let s = `<svg class="diagramm" viewBox="0 0 ${W} ${H}" width="${W}" height="${H}" role="img" aria-label="${tr("Verbrauch je Tag in kWh")}">
      <line x1="0" x2="${W}" y1="${H - unten}" y2="${H - unten}" stroke="var(--linie)"/>`;
    tage.forEach((t, i) => {
      const x = i * bw + (bw - b) / 2, mitte = (i * bw + bw / 2).toFixed(1), heute = i === tage.length - 1;
      let y = H - unten;
      const tl = teile(t);
      const stapel = tl ? TEILE.map(([k, , f]) => [tl[k], f]) : [[t.kwh || 0, "color-mix(in srgb, var(--kupfer) 65%, transparent)"]];
      const gesamt = hoehe(t.kwh || 0);
      if (gesamt > 0.5) {
        s += `<clipPath id="sb${i}"><rect x="${x.toFixed(1)}" y="${(y - gesamt).toFixed(1)}" width="${b.toFixed(1)}" height="${(gesamt + 6).toFixed(1)}" rx="6"/></clipPath>
          <clipPath id="su${i}"><rect x="0" y="0" width="${W}" height="${y}"/></clipPath><g clip-path="url(#su${i})"><g clip-path="url(#sb${i})">`;
        for (const [v, f] of stapel) {
          const h = hoehe(v);
          if (h > 0) s += `<rect x="${x.toFixed(1)}" y="${(y - h).toFixed(1)}" width="${b.toFixed(1)}" height="${(h + .4).toFixed(1)}" fill="${f}"/>`;
          y -= h;
        }
        s += `</g></g>`;
      }
      if (t.kwh != null) s += `<text x="${mitte}" y="${(H - unten - gesamt - 6).toFixed(1)}" text-anchor="middle">${zahl(t.kwh, t.kwh < 10 ? 1 : 0)}</text>`;
      s += `<text x="${mitte}" y="${H - 5}" text-anchor="middle"${heute ? ` style="fill:var(--text);font-weight:700"` : ""}>${heute ? tr("Heute") : esc(WT[new Date(t.datum + "T12:00").getDay()])}</text>`;
    });
    return s + `</svg>`;
  }
  function verlauf() {
    const tage = e.tage || [];
    if (!tage.some(t => t.kwh != null)) return "";
    const summe = { auf: 0, warm: 0, bezug: 0 };
    let mit = 0;
    for (const t of tage) {
      const tl = teile(t);
      if (tl) { mit++; for (const k in summe) summe[k] += tl[k]; }
    }
    const alle = summe.auf + summe.warm + summe.bezug;
    // Ganze Prozente, die zusammen 100 ergeben: die größten Reste werden aufgerundet
    const genau = TEILE.map(([k]) => alle > 0 ? summe[k] / alle * 100 : 0), ganz = genau.map(Math.floor);
    genau.map((v, i) => [v - ganz[i], i]).sort((a, b) => b[0] - a[0]).slice(0, alle > 0 ? 100 - ganz.reduce((a, b) => a + b, 0) : 0)
      .forEach(([, i]) => ganz[i]++);
    const punkt = f => `<span class="strom-punkt" style="background:${f}"></span>`;
    const liste = alle > 0 ? `<div class="strom-teile">${TEILE.map(([k, name, f], i) => `<div class="strom-teil">${punkt(f)}<span>${name}</span><span class="leise">${ganz[i]}\u00a0%</span><b>${kwh(summe[k])} kWh</b></div>`).join("")}</div>` : "";
    return `<h2><span>${mitInfo(tr("Letzte 7 Tage"), AUFTEILUNG_INFO, tr("Aufteilung"))}</span></h2><div class="karte">${balkenBild(tage)}${liste}</div>`;
  }
  function einstellungen() {
    if (!regeln) return "";
    const schaetz = e.herkunft === "geschaetzt" && originalDa()
      ? [["heizung.kaffee_w", tr("Heizung Kaffee")], ["heizung.dampf_w", tr("Heizung Dampf")], ["energie.pumpe_w", tr("Pumpe")], ["energie.grundlast_w", tr("Ruheverbrauch")]]
        .map(([id, t]) => regelZeile(regeln, id, t)).join("") : "";
    const preis = regelZeile(regeln, "energie.preis_ct_kwh", tr("Strompreis"));
    return (preis ? `<h2>${tr("Kosten")}</h2><div class="liste">${preis}</div>` : "") + (schaetz ? `<h2>${tr("Schätzwerte")}</h2><div class="liste">${schaetz}</div>` : "");
  }

  function zeichnen() {
    if (!el) return;
    if (!e) { setHTML(el, `<p class="leer-satz">${tr("Lädt …")}</p>`); return; }
    if (!e.herkunft) { setHTML(el, `<p class="leer-satz">${tr("Noch keine Werte zum Stromverbrauch.")}</p>`); return; }
    setHTML(el, jetzt() + `<div class="abstand"></div>` + summen() + verlauf() + einstellungen());
  }
  async function laden() {
    try { e = await api("/api/v1/energie"); } catch { /* Band */ }
    try { regeln = await api("/api/v1/regeln"); } catch { /* bleibt */ }
    zeichnen();
  }

  return {
    async aufbauen(x) {
      el = x;
      el.addEventListener("click", async ev => {
        const rg = ev.target.closest("[data-regel]");
        if (rg) { const r = await regelKlick(regeln, rg); if (r) { regeln = r; await laden(); } }
      });
      zeichnen();
      await laden();
      timer = abfrageTakt(laden, 5000);
      this._resize = () => { el._html = null; zeichnen(); };
      window.addEventListener("resize", this._resize);
    },
    abbauen() { clearInterval(timer); window.removeEventListener("resize", this._resize); },
  };
}
