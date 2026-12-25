// Seite „Sichern“ (Einstellungen › Sichern und Handbuch): alle Einstellungen des Regelrechners als JSON-Datei laden und
// eine Datei wieder einspielen. Vor dem Schreiben zeigt eine Vorschau jede Änderung. Geschrieben wird über die übliche Schnittstelle,
// der Regelrechner prüft seine Grenzen. „Nur im Standby“-Werte gehen nur im Standby; gelernte Werte nur mit ausdrücklichem Häkchen.
import { esc, setHTML, toast } from "../app.js";
import { regelSeite, einstLaden, einstFehlt, einstKennt, EINST, EINST_NAMEN, einstText, einstTitel, ruheOk, regelAnfrage, hilfe } from "../regel.js";
import { t, locale } from "../sprache.js";

const FORMAT = "rocket-r58-regel-einstellungen";
/** Gelernte Werte (entstehen in der Einrichtung): nur mit Häkchen zurückspielen. */
const GELERNT = ["kennlinie_belegt", "ntc_kaffee_r25", "ntc_kaffee_b", "ntc_dampf_r25", "ntc_dampf_b", "ntc3_r25", "ntc3_b", "leck_trocken", "hebel_oben_pegel",
  "i_heiz_kaffee_ma", "i_heiz_dampf_ma", "rate_kaffee_mk_s", "rate_dampf_mk_s", "einrichtung_fertig"];
/** Diese zuletzt schreiben, weil der Regelrechner sie gegen die anderen prüft. */
const ZULETZT = ["kennlinie_belegt", "einrichtung_fertig"];

export const info = t("Einstellungen des Regelrechners als Datei sichern und wieder einspielen, ähnlich einer Konfigurationsdatei. Vor dem Schreiben zeigt eine Vorschau jede Änderung.");

export default function seite() { return regelSeite(innen, undefined, { senden: true }); }

function innen() {
  let el, datei = null, mitGelernt = false, bericht = null, laeuft = false;

  function zeilen() {
    if (!datei) return [];
    const aus = [];
    for (const [n, wert] of Object.entries(datei.einstellungen)) {
      const e = EINST.map[n];
      let z = { n, neu: wert, alt: e?.wert, status: "aendern" };
      if (!EINST_NAMEN.includes(n) || !e || einstFehlt(n)) z.status = "unbekannt";
      else if (!Number.isInteger(wert)) z.status = "ungueltig";
      else if (wert === e.wert) z.status = "gleich";
      else if (wert < e.min || wert > e.max) z.status = "grenzen";
      else if (GELERNT.includes(n) && !mitGelernt) z.status = "gelernt";
      else if (e.sicher && !ruheOk()) z.status = "standby";
      aus.push(z);
    }
    return aus;
  }
  const TEXT = { aendern: t("wird geschrieben"), gleich: t("gleich"), unbekannt: t("gibt es nicht"), ungueltig: t("kein ganzer Wert"), grenzen: t("außerhalb der Grenzen"), gelernt: t("gelernter Wert, Häkchen nötig"), standby: t("nur im Standby") };

  function karteSichern() {
    // Ohne Sendefreigabe kann N die Einstellungen der eigenen Software nicht lesen: dann gibt es nichts zu sichern
    const n = EINST_NAMEN.filter(einstKennt).length;
    return `<h2>${t("Sichern")}</h2><div class="liste"><div class="zeile gestapelt"><span class="links"><span class="titel">${t("Alle Einstellungen herunterladen")}</span>
      <span class="sub">${n ? t("{n} Werte, auch die gelernten", { n }) : t("noch nicht gelesen")}</span></span>
      <span class="r"><button class="knopf klein haupt" data-sichern ${n ? "" : "disabled"}>${t("Herunterladen")}</button></span></div></div>`;
  }
  function karteEinspielen() {
    const z = zeilen(), aender = z.filter(x => x.status === "aendern"), zeigen = z.filter(x => x.status !== "gleich");
    let o = `<h2>${t("Wiederherstellen")}</h2><div class="liste"><div class="zeile gestapelt"><span class="links"><span class="titel">${t("Datei wählen")}</span>
      <span class="sub">${datei ? esc(datei.name) + (datei.erzeugt ? t(" · gesichert ") + esc(new Date(datei.erzeugt).toLocaleString(locale())) : "") : t("Eine zuvor gesicherte Datei")}</span></span>
      <span class="r"><label class="knopf klein" style="cursor:pointer">${t("Datei öffnen")}<input type="file" accept=".json,application/json" data-datei hidden></label></span></div></div>`;
    if (!datei) return o;
    o += `<div class="liste" style="margin-top:8px"><div class="zeile"><span class="links"><span class="titel">${t("Gelernte Werte mit zurückspielen")}</span>
      <span class="sub">${t("Kennlinien, Heizströme, Hebel, Lecksensor")}</span></span>
      <span class="r"><input type="checkbox" data-gelernt ${mitGelernt ? "checked" : ""} aria-label="${t("Gelernte Werte mit zurückspielen")}"></span></div></div>`;
    if (!ruheOk()) o += `<p class="liste-wert">${t("Nicht im Standby: „nur im Standby“-Werte warten")}</p>`;
    o += `<h2>${t("Vorschau")}</h2>`;
    o += zeigen.length ? `<div class="liste">${zeigen.map(x => `<div class="zeile"><span class="links"><span class="titel">${esc(einstTitel(x.n))}${EINST.map[x.n] ? hilfe("einst-" + x.n, x.n) : ""}</span>
      <span class="sub">${esc(x.n)} · ${esc(TEXT[x.status])}</span></span>
      <span class="r" style="color:${x.status === "aendern" ? "var(--text)" : "var(--leise)"}">${x.alt != null && einstKennt(x.n) ? esc(einstText(x.n, x.alt)) : "–"} → ${einstKennt(x.n) ? esc(einstText(x.n, x.neu)) : esc(String(x.neu))}</span></div>`).join("")}</div>`
      : `<p class="leer-satz">${t("Nichts zu ändern.")}</p>`;
    o += `<div class="knopfreihe" style="margin-top:12px"><button class="knopf klein haupt" data-einspielen ${aender.length && !laeuft ? "" : "disabled"}>${aender.length} ${t("{a} übernehmen", { a: aender.length === 1 ? t("Änderung") : t("Änderungen") })}</button>
      <button class="knopf klein" data-verwerfen>${t("Verwerfen")}</button></div>`;
    if (bericht) o += `<div class="karte" style="margin-top:12px"><p class="kartentitel">${t("{ok} übernommen", { ok: bericht.ok })}${bericht.fehl.length ? t(", {length} abgelehnt", { length: bericht.fehl.length }) : ""}</p>${bericht.fehl.map(f => `<p class="kartenunter" style="margin:4px 0">${esc(einstTitel(f.n))}: ${esc(f.text)}</p>`).join("")}</div>`;
    return o;
  }
  function zeichnen() {
    if (!el) return;
    setHTML(el, `<div class="zwei"><div>${karteSichern()}</div><div>${karteEinspielen()}</div></div>`);
  }

  function herunterladen() {
    const werte = {};
    for (const n of EINST_NAMEN) if (einstKennt(n)) werte[n] = EINST.map[n].wert;
    const inhalt = { format: FORMAT, version: 1, erzeugt: new Date().toISOString(), einstellungen: werte };
    const a = document.createElement("a");
    a.href = URL.createObjectURL(new Blob([JSON.stringify(inhalt, null, 2) + "\n"], { type: "application/json" }));
    a.download = `rocket-r58-einstellungen-${new Date().toISOString().slice(0, 10)}.json`;
    document.body.appendChild(a); a.click(); a.remove();
    setTimeout(() => URL.revokeObjectURL(a.href), 2000);
  }
  async function lesen(f) {
    try {
      const j = JSON.parse(await f.text());
      if (j?.format !== FORMAT || typeof j.einstellungen !== "object" || j.einstellungen === null) throw new Error();
      datei = { name: f.name, erzeugt: j.erzeugt, einstellungen: j.einstellungen };
      bericht = null;
    } catch { datei = null; toast(t("Das ist keine Sicherung der Einstellungen."), true); }
    zeichnen();
  }
  async function einspielen() {
    laeuft = true; bericht = null; zeichnen();
    const l = zeilen().filter(x => x.status === "aendern").sort((a, b) => ZULETZT.includes(a.n) - ZULETZT.includes(b.n));
    const b = { ok: 0, fehl: [] };
    for (const x of l) {
      try { await regelAnfrage("PUT", `/einstellungen/${x.n}`, { wert: x.neu }); b.ok++; }
      catch (e) { b.fehl.push({ n: x.n, text: e.message }); }
    }
    await einstLaden();
    laeuft = false; bericht = b; zeichnen();
  }

  return {
    async aufbauen(e) {
      el = e;
      await einstLaden();
      el.addEventListener("click", ev => {
        if (ev.target.closest("[data-sichern]")) herunterladen();
        else if (ev.target.closest("[data-einspielen]") && !laeuft) einspielen();
        else if (ev.target.closest("[data-verwerfen]")) { datei = null; bericht = null; zeichnen(); }
      });
      el.addEventListener("change", ev => {
        if (ev.target.matches("[data-datei]") && ev.target.files[0]) lesen(ev.target.files[0]);
        else if (ev.target.matches("[data-gelernt]")) { mitGelernt = ev.target.checked; zeichnen(); }
      });
      zeichnen();
    },
    zustand() { if (!laeuft) zeichnen(); },
  };
}
