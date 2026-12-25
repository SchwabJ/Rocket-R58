// Seite „Analyse“: Rohdaten der DGUS-Leitung, Seite und letzte Taste, Marken, VPs außerhalb des Protokolls, Änderungsprotokoll.
// Das Werkzeug, mit dem die Bedeutung der VPs zugeordnet wird.
import { S, $, esc, setHTML, zahl, zeitHMS, vorText, api, statusBadge, toast, w as wert, abfrageTakt } from "../app.js";
import { regelDa } from "../regel.js";
import { t as tr } from "../sprache.js";

const hex = w => w == null ? "–" : w.toString(16).toUpperCase().padStart(4, "0");

/** Die Leitung mit dem Display-Protokoll gibt es nur mit der Originalsoftware; wechselt die Software, wechselt die Seite mit. */
export default function seite() {
  let el, innere = null, leer = false;
  async function abgleich() {
    if (regelDa()) {
      innere?.abbauen(); innere = null;
      if (!leer) { leer = true; el._html = null; setHTML(el, `<div class="karte"><p class="lesetext">${tr("Rohdaten gibt es nur mit der Originalsoftware der Maschine.")}</p></div>`); }
    } else if (!innere) {
      leer = false; innere = rohdaten();
      const k = document.createElement("div");   // eigener Kasten: seine Tipp-Empfänger verschwinden mit ihm
      el._html = null; el.replaceChildren(k);
      await innere.aufbauen(k);
    }
  }
  return {
    async aufbauen(e) { el = e; await abgleich(); },
    zustand() { if (el) abgleich(); },
    abbauen() { innere?.abbauen(); innere = null; el = null; },
  };
}

function rohdaten() {
  let el, timer, weg = false, d = null, filter = "alle", suche = "";

  function wertText(z) {
    if (z.roh == null) return `<span class="leer">${tr("nie empfangen")}</span>`;
    if (z.umrechnung === "ignorieren") return `<span class="leer">${tr("ignoriert")}</span>`;
    const w = Array.isArray(z.wert) ? z.wert.join(" ") : z.wert;
    // VP 1011/1012 im Band um das Soll: die Maschine meldet den Sollwert, keine Messung
    const kessel = /1011$/i.test(z.adr) ? "kaffee" : /1012$/i.test(z.adr) ? "dampf" : null;
    const amSoll = kessel && wert(`kessel.${kessel}.am_soll`) === true ? ` <span class="unterzeile">${tr("am Soll, keine Messung")}</span>` : "";
    return `<span class="mono">${esc(w)}</span>${z.umrechnung && z.umrechnung !== "direkt" ? ` <span class="unterzeile">(${esc(z.umrechnung)})</span>` : ""}${amSoll}`;
  }
  function bedeutung(z) {
    const teile = z.werte.map(x => {
      let v;
      if (x.status === "hypothese") v = `${esc(x.roh ?? "–")} ?`;
      else if (x.status === "offen" || x.status === "geplant") v = "–";
      else v = esc(x.wert === true ? tr("ja") : x.wert === false ? tr("nein") : x.wert ?? "–");
      return `<div><span class="unterzeile">${esc(x.label)}</span> <b>${v}</b> ${statusBadge(x.status)}</div>`;
    });
    if (z.kandidat_fuer?.length) teile.push(`<div class="unterzeile">${tr("Kandidat für: {a}", { a: z.kandidat_fuer.map(i => esc(S.wdef[i]?.label || i)).join(", ") })}</div>`);
    return teile.join("") || `<span class="leer">–</span>`;
  }
  function gefiltert() {
    if (!d) return [];
    const jetzt = d.ms;
    return d.vps.filter(z => {
      if (filter === "vertrag" && !z.im_vertrag) return false;
      if (filter === "ausserhalb" && z.im_vertrag) return false;
      if (filter === "geaendert" && !(z.geaendert_ms && jetzt - z.geaendert_ms < 60000)) return false;
      if (filter === "offen" && !(z.status === "offen" || z.status === "hypothese")) return false;
      if (suche) { const s = suche.toLowerCase(); if (!(`${z.adr} ${z.name || ""} ${z.text || ""}`.toLowerCase().includes(s))) return false; }
      return true;
    });
  }
  function tabelle() {
    const l = gefiltert();
    const jetzt = d.ms;
    const frisch = z => z.geaendert_ms && jetzt - z.geaendert_ms < 3000 && z.aenderungen > 1;
    const tab = `<div class="tabelle-huelle nur-breit"><table><thead><tr><th>${tr("VP")}</th><th>${tr("Name")}</th><th>${tr("Rohwort hex")}</th><th>${tr("dez")}</th><th>${tr("gedeutet")}</th><th>${tr("Bedeutung")}</th><th>${tr("Änderungen")}</th><th>${tr("geändert")}</th></tr></thead><tbody>
      ${l.map(z => `<tr class="${frisch(z) ? "frisch" : ""} ${z.im_vertrag ? "" : "nicht-vertrag"}"><td class="mono"><b>${esc(z.adr)}</b>${z.roh && z.roh.length > 1 ? `<span class="unterzeile"> ×${z.roh.length}</span>` : ""}</td>
        <td>${z.name ? esc(z.name) : `<span class="dampf">${tr("unbekannt")}</span>`}${z.text ? `<br><span class="unterzeile">${esc(z.text)}</span>` : ""}</td>
        <td class="mono">${z.roh ? esc(z.roh.map(hex).join(" ")) : "–"}</td><td class="mono">${z.roh ? esc(z.roh.join(" ")) : "–"}</td><td>${wertText(z)}</td><td>${bedeutung(z)}</td>
        <td class="mono">${zahl(z.aenderungen)}</td><td class="unterzeile">${z.geaendert_ms ? esc(vorText(z.geaendert_ms, jetzt)) : "–"}</td></tr>`).join("")}</tbody></table></div>`;
    const karten = `<div class="karten nur-mobil">${l.map(z => `<div class="karte" style="${frisch(z) ? "background:var(--frisch)" : ""}${z.im_vertrag ? "" : ";box-shadow:inset 3px 0 0 var(--dampf)"}">
        <div class="k-kopf"><span><b class="mono">${tr("VP {a}", { a: esc(z.adr) })}</b> ${z.name ? esc(z.name) : `<span class="dampf">${tr("unbekannt")}</span>`}</span>${z.status ? statusBadge(z.status) : ""}</div>
        <dl class="k-zeilen"><dt>${tr("Rohwort")}</dt><dd class="mono">${z.roh ? esc(z.roh.map(hex).join(" ")) + " · " + esc(z.roh.join(" ")) : tr("nie empfangen")}</dd>
        <dt>${tr("gedeutet")}</dt><dd>${wertText(z)}</dd><dt>${tr("Bedeutung")}</dt><dd>${bedeutung(z)}</dd>
        <dt>${tr("Änderungen")}</dt><dd>${zahl(z.aenderungen)}${z.geaendert_ms ? ` · ${esc(vorText(z.geaendert_ms, jetzt))}` : ""}</dd></dl></div>`).join("")}</div>`;
    return (l.length ? tab + karten : `<div class="leerhinweis">${tr("Keine VPs für diesen Filter.")}</div>`);
  }
  function ausserhalb() {
    const l = d.vps.filter(z => !z.im_vertrag);
    if (!l.length) return `<div class="leerhinweis">${tr("Keine")}</div>`;
    return `<div class="liste">${l.map(z => `<div class="zeile"><span class="mono" style="width:56px"><b>${esc(z.adr)}</b></span><div class="links"><div class="mono">${esc(z.roh.map(hex).join(" "))} · ${esc(z.roh.join(" "))}</div>
      <div class="unter">${tr("{a} Änderungen", { a: zahl(z.aenderungen) })}${z.geaendert_ms ? ` · ${tr("zuletzt {a}", { a: esc(vorText(z.geaendert_ms, d.ms)) })}` : ""}</div></div></div>`).join("")}</div>`;
  }
  function protokoll() {
    const l = d.protokoll || [];
    if (!l.length) return `<div class="leerhinweis">${tr("Noch keine Änderungen.")}</div>`;
    return `<div class="liste journal">${l.slice(0, 120).map(p => p.marke
      ? `<div class="zeile"><span class="zeit">${esc(zeitHMS(p.ms))}</span><span class="leise">${tr("Marke")}</span><div class="links"><b>${esc(p.marke)}</b></div></div>`
      : `<div class="zeile"><span class="zeit">${esc(zeitHMS(p.ms))}</span><span class="mono" style="width:48px">${esc(p.adr)}</span><div class="links mono">${hex(p.alt)} → <b>${hex(p.neu)}</b> <span class="unterzeile">(${p.alt} → ${p.neu})</span></div></div>`).join("")}</div>`;
  }
  function kopf() {
    const seiten = Object.fromEntries((S.vertrag.seiten || []).map(s => [s.nr, s]));
    const tasten = Object.fromEntries((S.vertrag.tasten || []).map(t => [t.code, t]));
    const s = d.seite, t = d.letzte_taste;
    const sn = seiten[s];
    return `<div class="kennzahlen">
      <div class="kz"><div class="k-label">${tr("Seite am Original")}</div><div class="k-wert">${s == null ? "–" : zahl(s)}</div><div class="unterzeile">${sn ? `${esc(sn.name)} ${statusBadge(sn.status)}` : s == null ? "" : tr("unbekannte Seite")}</div></div>
      <div class="kz"><div class="k-label">${tr("Letzte Taste")}</div><div class="k-wert">${t ? zahl(t.code) : "–"}</div><div class="unterzeile">${t ? `${esc(tasten[t.code]?.wirkung || tr("unbekannte Taste"))} · ${tr("auf Seite {a}", { a: esc(t.seite ?? "–") })} · ${esc(vorText(t.ms, d.ms))}` : tr("noch keine Taste gesehen")}</div></div>
      <div class="kz"><div class="k-label">${tr("VPs empfangen")}</div><div class="k-wert">${zahl(d.vps.filter(z => z.roh).length)}</div><div class="unterzeile">${tr("davon {a} unbekannt", { a: zahl(d.vps.filter(z => !z.im_vertrag).length) })}</div></div></div>`;
  }

  async function laden() {
    try { d = await api("/api/v1/rohdaten"); zeichnen(); } catch (e) { setHTML($("#a-tab", el), `<div class="leerhinweis">${tr("Nicht ladbar: {a}", { a: esc(e.message) })}</div>`); }
  }
  function zeichnen() {
    if (!d) return;
    setHTML($("#a-kopf", el), kopf());
    setHTML($("#a-tab", el), tabelle());
    setHTML($("#a-aus", el), ausserhalb());
    setHTML($("#a-prot", el), protokoll());
  }

  return {
    async aufbauen(x) {
      el = x;
      el.innerHTML = `<div class="raster r2">
        <section class="kachel voll"><h2>${tr("Leitung jetzt")}</h2><div id="a-kopf"></div>
          <div class="trenner"></div>
          <form id="a-marke" class="eingabe-reihe" autocomplete="off"><input type="text" id="a-marke-text" maxlength="120" placeholder="${tr("Marke, z. B. „ECO an“")}" aria-label="${tr("Text der Marke")}"><button class="knopf primaer" type="submit">${tr("Marke setzen")}</button></form></section>
        <section class="kachel voll"><div class="oben-leiste"><h2 style="margin:0">${tr("Rohdaten")}</h2>
          <div class="segment eng">${[["alle", tr("Alle")], ["geaendert", tr("Geändert")], ["vertrag", tr("Bekannt")], ["ausserhalb", tr("Unbekannt")]].map(([k, t]) => `<button data-filter="${k}" class="${k === filter ? "aktiv" : ""}">${t}</button>`).join("")}</div></div>
          <input type="text" id="a-suche" placeholder="${tr("Suchen: VP, Name, Text")}" aria-label="${tr("Rohdaten durchsuchen")}" style="margin-bottom:10px">
          <div id="a-tab"><div class="leerhinweis">${tr("Lädt …")}</div></div></section>
        <section class="kachel"><h2>${tr("Unbekannte Adressen")}</h2><div id="a-aus"></div></section>
        <section class="kachel"><h2>${tr("Änderungen und Marken")}</h2><div id="a-prot"></div></section>
      </div>`;
      el.addEventListener("click", ev => {
        const f = ev.target.closest("[data-filter]");
        if (f) { filter = f.dataset.filter; el.querySelectorAll("[data-filter]").forEach(b => b.classList.toggle("aktiv", b === f)); zeichnen(); }
      });
      $("#a-suche", el).addEventListener("input", ev => { suche = ev.target.value.trim(); zeichnen(); });
      $("#a-marke", el).addEventListener("submit", async ev => {
        ev.preventDefault();
        const t = $("#a-marke-text", el).value.trim() || tr("Marke");
        try { await api("/api/v1/marke", { methode: "POST", koerper: { text: t } }); toast(tr("Marke „{t}“ gesetzt", { t })); $("#a-marke-text", el).value = ""; laden(); }
        catch (e) { toast(e.message, true); }
      });
      await laden();
      if (!weg) timer = abfrageTakt(laden, 1000);
    },
    abbauen() { weg = true; clearInterval(timer); },
  };
}
