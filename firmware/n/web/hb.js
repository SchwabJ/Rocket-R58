// Handbuch, gemeinsame Bausteine (lädt erst, wenn eine Seite sie braucht): Daten (daten/handbuch.json, erzeugt von
// firmware/gemeinsam/werkzeuge/handbuch_bauen.py), Text mit Verweisen, kleines Markdown.
import { esc } from "./app.js";
import { originalDa } from "./regel.js";
import { t } from "./sprache.js";

let zwischen = null, namen = null;
/** daten/handbuch.json laden und merken. */
export function hbDaten() {
  if (!zwischen) zwischen = fetch("daten/handbuch.json").then(r => { if (!r.ok) throw new Error(t("Handbuch nicht geladen")); return r.json(); })
    .then(d => { namen = { einst: new Set(d.einstellungen.map(e => e.name)), stecker: new Set(d.stecker.map(s => s.ref)), fehler: new Set(d.fehler.map(f => f.nr)), original: new Set(d.original?.fehler || []) }; return d; })
    .catch(e => { zwischen = null; throw e; });
  return zwischen;
}
export const hbLink = (id, text, klasse = "") => `<a class="${klasse}" href="#/handbuch?e=${encodeURIComponent(id)}">${esc(text)}</a>`;

/** Fließtext mit Auszeichnung: `Code` (Einstellungsnamen werden Verweise), **fett**, Steckernamen (X5, J1) und Fehlernummern (F06) als Verweise. */
export function txt(s) {
  return esc(s || "").replace(/`([^`]+)`|\*\*(.+?)\*\*|\b([XJ]\d{1,2})\b|\bF(\d\d)\b/g, (m, code, fett, st, f) => {
    if (code) return namen?.einst.has(code) ? hbLink("einst-" + code, code, "code") : `<code>${code}</code>`;
    if (fett) return `<b>${fett}</b>`;
    // Originalplatine: keine Stecker und Pins der Ersatzplatine, Fehler haben ihre eigene Seite
    if (originalDa()) return f && namen?.original.has(Number(f)) ? `<a href="#/fehler?nr=${Number(f)}">F${f}</a>` : m;
    if (st) return namen?.stecker.has(st) ? hbLink("stecker-" + st, st) : m;
    if (f) return namen?.fehler.has("F" + f) ? hbLink("fehler-F" + f, "F" + f) : m;
    return m;
  });
}

/** Markdown-Teilmenge: Überschriften (###, ####), Listen, Tabellen, Absätze. */
export function md(text) {
  const z = (text || "").split("\n");
  let o = "", art = null, absatz = [];
  const zu = () => { if (absatz.length) { o += `<p class="lesetext">${txt(absatz.join(" "))}</p>`; absatz = []; } if (art) { o += `</${art}>`; art = null; } };
  for (let i = 0; i < z.length; i++) {
    const l = z[i];
    if (!l.trim() || l.startsWith("<!--")) { zu(); continue; }
    let m;
    if ((m = /^(#{3,4}) (.*)$/.exec(l))) { zu(); o += `<h3>${txt(m[2])}</h3>`; continue; }
    if (l.startsWith("|")) {
      zu();
      const zeilen = [];
      while (i < z.length && z[i].startsWith("|")) { if (!/^\|[-| ]+\|$/.test(z[i])) zeilen.push(z[i].trim().replace(/^\||\|$/g, "").split("|").map(c => c.trim())); i++; }
      i--;
      o += `<div class="tabelle-rolle"><table class="hb-tabelle"><thead><tr>${zeilen[0].map(c => `<th>${txt(c)}</th>`).join("")}</tr></thead><tbody>${
        zeilen.slice(1).map(r => `<tr>${r.map(c => `<td>${txt(c)}</td>`).join("")}</tr>`).join("")}</tbody></table></div>`;
      continue;
    }
    if ((m = /^(-|\d+\.) (.*)$/.exec(l))) {
      const neu = m[1] === "-" ? "ul" : "ol";
      if (absatz.length) zu();
      if (art !== neu) { if (art) o += `</${art}>`; o += `<${neu} class="hb-liste">`; art = neu; }
      o += `<li>${txt(m[2])}</li>`;
      continue;
    }
    if (art) { o += `</${art}>`; art = null; }
    absatz.push(l.replace(/^> ?/, ""));
  }
  zu();
  return o;
}
