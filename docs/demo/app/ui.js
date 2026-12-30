// Bausteine der Oberfläche: Zeichen, Bausteine je Aussehen, Schalter, Stepper, Blatt, Regel-Zeilen.
import { tZahl, tText, anzeigeVon } from "./app.js";
import { einheit } from "./einheiten.js";
import { verlaufReihenfolge } from "./reihenfolge.js";
import { S, esc, zahl, api, toast, laufendFuer, aussehen, BEWERTUNG_TEXT } from "./app.js";
import { ZIEL_REGELN, ZIEL_NAMEN, zielText } from "./ziel.js";
import { t as tr, kernText, sprache } from "./sprache.js";

const P = 'fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"';
export const I = {
  flamme: `<svg class="flamme" viewBox="0 0 24 24" fill="currentColor" aria-label="${tr("heizt")}"><path d="M12 2c1 4 6 6 6 12a6 6 0 0 1-12 0c0-3 2-5 3-6 0 2 1 3 2 3 0-4-1-6 1-9z"/></svg>`,
  power: `<svg viewBox="0 0 24 24" ${P} stroke-width="2.2" aria-hidden="true"><path d="M12 3v8"/><path d="M6.3 7a8 8 0 1 0 11.4 0"/></svg>`,
  mond: `<svg viewBox="0 0 24 24" ${P} stroke-width="2" aria-hidden="true"><path d="M20 14.5A8 8 0 1 1 9.5 4a6.5 6.5 0 0 0 10.5 10.5z"/></svg>`,
  chev: `<svg class="chev" viewBox="0 0 9 15" ${P} stroke-width="2" aria-hidden="true"><path d="M1.5 1.5l6 6-6 6"/></svg>`,
  minus: `<svg viewBox="0 0 24 24" ${P} stroke-width="2.2" aria-hidden="true"><path d="M5 12h14"/></svg>`,
  plus: `<svg viewBox="0 0 24 24" ${P} stroke-width="2.2" aria-hidden="true"><path d="M12 5v14M5 12h14"/></svg>`,
};
/** Symbole der Einstellungs-Gruppen (Entwurf A_app_einstellungen.png). */
export const SYMBOL = {
  thermo: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M10 14.5V5a2 2 0 0 1 4 0v9.5a4 4 0 1 1-4 0z"/><path d="M12 8v8"/></svg>`,
  tropfen: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M12 3c3.2 4 6 7 6 10.5a6 6 0 0 1-12 0C6 10 8.8 7 12 3z"/></svg>`,
  display: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><rect x="3.5" y="5" width="17" height="11.5" rx="2"/><path d="M9 20h6"/></svg>`,
  glocke: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M6 16.5V11a6 6 0 0 1 12 0v5.5l1.5 2h-15zM10 20.5h4"/></svg>`,
  welt: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><circle cx="12" cy="12" r="8.5"/><path d="M3.5 12h17M12 3.5c2.4 2.3 3.6 5.2 3.6 8.5s-1.2 6.2-3.6 8.5c-2.4-2.3-3.6-5.2-3.6-8.5S9.6 5.8 12 3.5z"/></svg>`,
  haus: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M4 11l8-7 8 7M6 9.5V20h12V9.5"/></svg>`,
  zahnrad: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><circle cx="12" cy="12" r="3.2"/><path d="M12 3v3M12 18v3M3 12h3M18 12h3M5.6 5.6l2.1 2.1M16.3 16.3l2.1 2.1M5.6 18.4l2.1-2.1M16.3 7.7l2.1-2.1"/></svg>`,
  kiste: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M4 8l8-4 8 4v8l-8 4-8-4zM4 8l8 4 8-4M12 12v8"/></svg>`,
  palette: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M12 3.5a8.5 8.5 0 1 0 0 17c1.2 0 1.8-.8 1.8-1.7 0-1.1-.9-1.4-.9-2.4 0-.9.7-1.6 1.7-1.6h2.1a3.8 3.8 0 0 0 3.8-3.8C20.5 7 16.7 3.5 12 3.5z"/><circle cx="7.8" cy="11.5" r="1.1"/><circle cx="10.5" cy="7.6" r="1.1"/><circle cx="15" cy="7.8" r="1.1"/></svg>`,
  muehle: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M11.5 7.5V3h6M7.5 11.5a4.5 4.5 0 0 1 9 0M4 11.5h16M5.5 11.5v10h13v-10M10 16.5h4"/></svg>`,
  klein: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><rect x="5" y="8" width="14" height="8" rx="1.8"/><path d="M8 12h4"/></svg>`,
  led: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M8.5 15v-4a3.5 3.5 0 0 1 7 0v4zM10.5 15v5M13.5 15v4M12 3v1.8M5.6 5.6l1.3 1.3M18.4 5.6l-1.3 1.3"/></svg>`,
  licht: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M5 7h14M8 11l-2 6M12 11v7M16 11l2 6"/></svg>`,
  ton: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M4 9.5v5h3.5L12 18.5v-13L7.5 9.5zM15.5 9a4.5 4.5 0 0 1 0 6M18 6.5a8 8 0 0 1 0 11"/></svg>`,
  waage: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><path d="M4 5h16M12 5v4M6.2 9h11.6l2 11.5H4.2zM12 16.2l1.8-2.4M8.3 16.2a3.7 3.7 0 0 1 7.4 0"/></svg>`,
  kalender: `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><rect x="4" y="5.5" width="16" height="14" rx="2"/><path d="M4 10h16M8.5 3.5v4M15.5 3.5v4"/></svg>`,
};
export const DREH = `<span class="dreh" aria-label="${tr("läuft")}"></span>`;

// Text und Farbe eines Shots, in allen Anzeigen gleich (LVGL: ansicht.c, DWIN: n_dwin.c): zu kurz und zu lang gelb, ab
// „zu lang ab“ rot. Bewertet wird nur im Kern; Ziel und Urteil kommen aus dem Zustand (Block „shot_ziel“).
export const URTEIL = BEWERTUNG_TEXT;
export const farbeUrteil = u => u === "ziel" ? "var(--ziel)" : u === "warnung" ? "var(--rot)" : "var(--heizt)";
/** Ziel, das gerade gilt (im Bezug: das des laufenden), und das des letzten Shots. null: keins, dann keine Wertung, kein Band. */
export const zielJetzt = () => S.zustand?.shot_ziel?.jetzt || null;
export const zielLetzter = () => S.zustand?.shot_ziel?.letzter || null;
/** Verweis auf die Seite, auf der ein ab Werk nicht gesetzter Wert festgelegt wird. */
// „Set shot target“: Auf Englisch, Italienisch und Schwedisch steht das Wort mitten im Satz
const mitten = s => ["en", "it", "sv"].includes(sprache()) ? s.charAt(0).toLowerCase() + s.slice(1) : s;
export const regelHinweis = (was = "", ziel = "#/shot") => `<a class="regel-hinweis" href="${ziel}">${tr("{a}festlegen", { a: was ? mitten(esc(was)) + " " : "" })}</a>`;
/** Teile der Kurzzeile eines Rezepts aus den gesetzten Feldern („18 g in“, „36 g aus“, „27–30 s“, „94 °C“); leere fehlen. */
export function rezeptTeile(rz) {
  const g = v => `${zahl(v, v % 1 ? 1 : 0)}\u00a0g`;
  const t = [];
  if (rz.dosis_g != null) t.push(tr("{a} rein", { a: g(rz.dosis_g) }));
  if (rz.ausbeute_g != null) t.push(tr("{a} raus", { a: g(rz.ausbeute_g) }));
  if (rz.ziel_von_s != null) t.push(`${rz.ziel_von_s}–${rz.ziel_bis_s}\u00a0s`);
  if (rz.kaffee_soll != null) t.push(tText(rz.kaffee_soll));
  if (rz.dampf_soll != null) t.push(tr("Dampf {a}", { a: tText(rz.dampf_soll) }));
  return t;
}
export const rezeptZeile = rz => rezeptTeile(rz).join(" · ");
export const rezeptName = rz => [rz.kurzname, rz.getraenk].filter(Boolean).join(" · ");
/** Kopf des Reiters „Verlauf“: Titel und die Hälften Bezüge | Heizung. */
export function verlaufKopf(aktiv) {
  const seg = (id, t) => `<a href="#/${id}" draggable="false" class="${aktiv === id ? "an" : ""}"${aktiv === id ? ' aria-current="page"' : ""}>${t}</a>`;
  const haelften = { logbuch: seg("logbuch", tr("Bezüge")), heizung: seg("heizung", tr("Heizung")) };
  return `<h1>${tr("Verlauf")}</h1><nav class="segment" data-leiste="verlauf" aria-label="${tr("Verlauf")}">${verlaufReihenfolge().map(id => haelften[id]).join("")}</nav>`;
}

// ------------------------------------------------------------------ Bausteine je Aussehen (web.aussehen)
// Was sich zwischen Klar (A), Crema (B) und Glimmlicht (C) nur in Farbe, Fläche und Schrift unterscheidet, regelt app.css
// über Variablen. Wo eine Richtung eigenes HTML braucht (B: Glas mit Füllstand und Dampfröhre, C: Leuchtbalken aus Segmenten),
// liefert sie hier ihren Baustein. Fehlt er, gilt der von A. Die Seiten rufen nur die Funktionen unten auf.
// B (Crema) nimmt für fortschritt und shotSaeulen das HTML von A; Farbe und Form setzt app.css unter „Aussehen B“.
// C (Glimmlicht) nimmt Zustandspunkt und Rezeptmarke von A.
const anteil = x => Math.max(0, Math.min(1, x));
export const BAUSTEIN = {
  A: {
    /** Zustandspunkt vor dem großen Zustand auf „Maschine“. farbe: CSS-Farbe (Variable). */
    zustandPunkt: farbe => `<span class="punkt" style="--p:${farbe}" aria-hidden="true"></span>`,
    /** Dünner Fortschrittsbalken (0…1); null: kein Balken (kein erfundener Wert). */
    fortschritt: (a, farbe) => a == null ? "" : `<div class="fuellung"><i style="width:${(anteil(a) * 100).toFixed(1)}%;background:${farbe}"></i></div>`,
    /** Eine Spalte der Temperaturkarte: Name, große Zahl mit °C, Unterzeile (HTML), Balken bis Soll. */
    kesselBlock: o => `<div class="temp"><div class="name" style="color:${o.farbe}">${esc(o.name)}${o.heizt ? " " + I.flamme : ""}</div>`
      + (o.aus ? `<div class="aus">${tr("Kessel aus")}</div>` : `<div class="zahl">${o.wert == null ? "–" : tZahl(o.wert)}${o.wert == null ? "" : `<small>${einheit()}</small>`}</div>`)
      + `<div class="soll">${o.unter || "&nbsp;"}</div>` + (o.aus ? "" : baustein("fortschritt", o.anteil, o.farbe)) + `</div>`,
    /** Säulen der letzten Shots mit Zielband. werte: [{v, letzt}], v null = noch kein Shot (leerer Platz), band: [von, bis] oder null, max: Skala oben in s,
     *  urteil: Bewertung des letzten Shots (nur C färbt danach). */
    shotSaeulen: o => {
      const H = 60, y = v => anteil(v / o.max) * H;
      const zone = o.band ? `<div class="zone" style="bottom:${y(o.band[0]).toFixed(1)}px;height:${Math.max(2, y(o.band[1]) - y(o.band[0])).toFixed(1)}px"></div>` : "";
      return `<div class="saeulen" role="img" aria-label="${esc(o.titel || "")}">${zone}${o.werte.map(w => w.v == null ? `<i class="leer"></i>` : `<i class="${w.letzt ? "letzt" : ""}" style="height:${Math.max(2, y(w.v)).toFixed(1)}px"></i>`).join("")}</div>`;
    },
    /** Zeitleiste im Shot: Spur 0 bis max s, Zielfeld, Marke bei der Sekunde und Skala darunter (SVG, Breite W). */
    shotLeiste: o => {
      const W = o.W, p = v => Math.min(1, v / o.max) * W;
      const ticks = []; for (let v = 0; v <= o.max; v += 10) ticks.push(v);
      return `<svg class="diagramm" viewBox="0 -18 ${W} 66" width="${W}" height="66" aria-hidden="true">
        ${o.ziel ? `<rect x="${p(o.von).toFixed(1)}" y="0" width="${(p(o.bis) - p(o.von)).toFixed(1)}" height="26" rx="4" fill="var(--zielband)"/>
        <text x="${((p(o.von) + p(o.bis)) / 2).toFixed(1)}" y="-5" text-anchor="middle" style="fill:var(--ziel)">${tr("Ziel")}</text>` : ""}
        <rect x="0" y="10" width="${W}" height="6" rx="3" fill="var(--spur)"/>
        <rect x="0" y="10" width="${p(o.s).toFixed(1)}" height="6" rx="3" fill="${o.farbe}"/>
        <rect x="${(p(o.s) - 3).toFixed(1)}" y="2" width="6" height="22" rx="3" fill="${o.farbe}" stroke="var(--flaeche)" stroke-width="3" paint-order="stroke"/>
        ${ticks.map(v => `<text x="${p(v).toFixed(1)}" y="44" text-anchor="${v === 0 ? "start" : v >= o.max ? "end" : "middle"}">${v}</text>`).join("")}
      </svg>`;
    },
    /** Großes Soll im Blatt „Soll ändern“: Name, Zahl (zahlHTML) und die Zeile mit Ist und Bereich (infoHTML). */
    sollGross: o => `<div class="soll-gross"><p class="soll-name">${tr("{a}-Soll", { a: esc(o.name) })}</p>
        ${o.zahlHTML}
        <p class="soll-info">${o.laeuft ? DREH + " " : ""}${o.infoHTML || "&nbsp;"}</p></div>`,
    /** Marke vor dem Rezeptnamen: in A keine. */
    rezeptMarke: () => "",
    /** Überschrift einer Gruppe auf der Seite „Einstellungen“: in A keine (Gruppen sind Kacheln mit Abstand). */
    gruppenKopf: () => "",
    /** Zeile „Zeitplan“ auf Maschine mit dem nächsten Termin rechts. */
    zeitplanZeile: o => `<div class="liste zeitplan"><a class="zeile tipp" href="${esc(o.href)}"><span class="links"><span class="titel">${tr("Zeitplan")}</span></span><span class="r"><span class="nw">${esc(o.text)}</span>${I.chev}</span></a></div>`,
  },
  B: {
    // Crema (Konzept §4 B, Entwurf B_app_start.png): kein Punkt, der Zustand färbt den großen Titel (app.css, data-z)
    zustandPunkt: () => "",
    /** Kesselkarte: Kaffee mit Zahl links und Glas rechts (Füllung = Anteil bis Soll, Crema-Kante oben), Dampf mit liegender
     *  Röhre in Milchschaum und dem Soll darunter. Die Zahl steht nie im Glas, nie auf der Füllkante (Konzept §2). */
    kesselBlock: o => {
      const name = `<div class="name" style="color:${o.farbe}">${esc(o.name)}${o.heizt ? " " + I.flamme : ""}</div>`;
      const zahlT = o.aus ? `<div class="aus">${tr("Kessel aus")}</div>`
        : `<div class="zahl">${o.wert == null ? "–" : tZahl(o.wert)}${o.wert == null ? "" : `<small>${einheit()}</small>`}</div>`;
      const a = o.aus || o.anteil == null ? 0 : anteil(o.anteil);
      const pz = (a * 100).toFixed(1);
      const unter = `<div class="soll">${o.unter || "&nbsp;"}</div>`;
      if (o.art === "dampf")
        return `<div class="temp crema-dampf"><div class="links">${name}${zahlT}</div><div class="rechts">`
          + `<div class="roehre" aria-hidden="true">${a > 0 ? `<i style="width:${pz}%"></i>` : ""}</div>${unter}</div></div>`;
      return `<div class="temp crema-kaffee"><div class="links">${name}${zahlT}${unter}</div>`
        + `<div class="glas" aria-hidden="true">${a > 0 ? `<i style="height:${pz}%"></i>` : ""}</div></div>`;
    },
    /** Shot-Leiste als liegendes Glas 0 bis max s: Füllung bis zur Sekunde, gestricheltes Zielband, die Zahlen außerhalb. */
    shotLeiste: o => {
      const p = v => (anteil(v / o.max) * 100).toFixed(2);
      const ticks = []; for (let v = 0; v <= o.max; v += 10) ticks.push(v);
      const band = o.ziel ? `<div class="band-ziel" style="left:${p(o.von)}%;width:${(p(o.bis) - p(o.von)).toFixed(2)}%"></div>` : "";
      const oben = o.ziel ? `<span style="left:${p(o.von)}%">${zahl(o.von)}</span><span style="left:${p(o.bis)}%">${zahl(o.bis)}</span>` : "";
      return `<div class="shot-glas" aria-hidden="true"><div class="shot-oben">${oben}</div>
        <div class="glas liegend">${band}${o.s > 0 ? `<i style="width:${p(o.s)}%"></i>` : ""}</div>
        <div class="shot-unten">${ticks.map(v => `<span style="left:${p(v)}%">${v}</span>`).join("")}</div></div>`;
    },
    /** Soll im Blatt „Soll ändern“: Name, große Zahl, darunter die Röhre über den Bereich (z. B. 40–98) als Skala,
     *  Bereichsgrenzen und Ist außerhalb der Röhre. Ohne bekannten Bereich keine Röhre. */
    sollGross: o => {
      if (!o.bereich) return BAUSTEIN.A.sollGross(o);
      const [lo, hi] = o.bereich, a = o.wert == null ? 0 : anteil((o.wert - lo) / Math.max(1e-6, hi - lo));
      return `<div class="soll-gross ${o.kessel}"><p class="soll-name">${tr("{a}-Soll", { a: esc(o.name) })}</p>${o.zahlHTML}
        <div class="roehre soll-roehre" aria-hidden="true">${a > 0 ? `<i style="width:${(a * 100).toFixed(1)}%"></i>` : ""}</div>
        <div class="soll-skala"><span>${tZahl(lo)}</span><span class="mitte">${o.laeuft ? DREH + " " : ""}${o.mitte || "&nbsp;"}</span><span>${tZahl(hi)}</span></div></div>`;
    },
    /** Rund-Medaillon mit dem Anfangsbuchstaben des Rezepts (Entwurf B_app_rezepte.png). */
    rezeptMarke: name => `<span class="medaillon" aria-hidden="true">${esc((String(name || "").trim()[0] || "·").toUpperCase())}</span>`,
    /** Zeitplan als Pille neben Ein/Standby: Kalender und der nächste Termin, sonst kurz der Stand. */
    zeitplanZeile: o => `<a class="pille" href="${esc(o.href)}" aria-label="${tr("Zeitplan: {a}", { a: esc(o.text) })}">${SYMBOL.kalender}<span class="nw">${esc(o.kurz || o.text)}</span></a>`,
  },
  C: {
    // Glimmlicht (Konzept §4 C, Entwurf C_app_start.png): keine Kacheln, Leuchtbalken aus Segmenten (3 px Abstand),
    // Leuchtziffern mit Glow (app.css unter „Aussehen C“). Den Zustandspunkt zeichnet das HTML von A, app.css lässt ihn leuchten.
    /** Fortschritt als Leuchtbalken (28 Segmente, ganze Segmente an); null: kein Balken. */
    fortschritt: (a, farbe) => a == null ? "" : leuchtbalken(28, a, farbe),
    /** Kaffee: große Leuchtziffern, darunter „KAFFEE · SOLL 93 °C“ und der Leuchtbalken bis zum Soll. Dampf: Zahl links,
     *  rechts „Heute“ mit der Zahl der Bezüge. Ziffern in Glut, solange der Kessel weit unter dem Soll heizt, sonst in der
     *  Farbe des Kessels (Konzept §4 C: heizt = Glut, bereit = Bernstein). */
    kesselBlock: o => {
      const glut = !o.aus && o.heizt && o.anteil != null && o.anteil < 0.95;
      const farbe = glut ? "var(--heizt)" : o.farbe;
      const zahlT = o.aus ? `<div class="aus">${tr("Kessel aus")}</div>`
        : `<div class="zahl">${o.wert == null ? "–" : tZahl(o.wert)}${o.wert == null ? "" : "<small>°</small>"}</div>`;
      const flamme = o.heizt && !o.aus ? " " + I.flamme : "";
      if (o.art === "dampf") {
        const heute = o.heute == null ? "" : `<div class="rechts"><div class="name">${tr("Heute")}</div><div class="zahl">${zahl(o.heute)}</div>`
          + `<div class="soll">${o.heute === 1 ? tr("Bezug") : tr("Bezüge")}</div></div>`;
        return `<div class="temp glimm-dampf" style="--z:${farbe}"><div class="links"><div class="name">${esc(o.name)}${flamme}</div>${zahlT}`
          + `<div class="soll">${o.unter || "&nbsp;"}</div></div>${heute}</div>`;
      }
      return `<div class="temp glimm-kaffee" style="--z:${farbe}">${zahlT}<div class="name"><span>${esc(o.name)}</span>`
        + `${o.unter ? `<span aria-hidden="true">·</span><span>${o.unter}</span>` : ""}${flamme}</div>`
        + (o.aus ? "" : leuchtbalken(28, o.anteil, farbe)) + `</div>`;
    },
    /** Letzte Shots als Leuchtsäulen (22 Zellen je Säule); Zellen im Shot-Ziel glimmen grün, die letzte Säule leuchtet
     *  grün, wenn sie im Ziel lag, sonst in Weißglut. */
    shotSaeulen: o => {
      const H = 22, zellen = v => Math.round(anteil(v / o.max) * H);
      const zone = o.band ? [Math.round(o.band[0] / o.max * H), Math.max(Math.round(o.band[0] / o.max * H) + 1, Math.round(o.band[1] / o.max * H))] : null;
      const spalten = o.werte.map(w => {
        const n = zellen(w.v), imZiel = o.urteil === "ziel";
        let h = "";
        for (let r = 0; r < H; r++) h += `<i${r < n ? ' class="an"' : zone && r >= zone[0] && r < zone[1] ? ' class="zone"' : ""}></i>`;
        return `<div class="${w.letzt ? (imZiel ? "ziel" : "letzt") : ""}">${h}</div>`;
      });
      return `<div class="led-saeulen" role="img" aria-label="${esc(o.titel || "")}">${spalten.join("")}</div>`;
    },
    /** Shot läuft: Leuchtbalken 0 bis max s, an bis zur Sekunde, Zielsegmente grün umrandet, Skala darunter. */
    shotLeiste: o => {
      const n = Math.min(40, Math.max(24, Math.round(o.max))), je = o.max / n;
      let h = "";
      for (let k = 0; k < n; k++) {
        const mitte = (k + 0.5) * je, an = k < Math.floor(o.s / je + 1e-6), z = o.ziel && mitte >= o.von && mitte <= o.bis;
        h += `<i class="${[an ? "an" : "", z ? "zone" : ""].join(" ").trim()}"></i>`;
      }
      const p = v => (anteil(v / o.max) * 100).toFixed(2);
      const ticks = []; for (let v = 0; v <= o.max; v += 10) ticks.push(v);
      return `<div class="glimm-shot" aria-hidden="true"><div class="led" style="--l:var(--kupfer)">${h}</div>
        <div class="glimm-skala">${ticks.map(v => `<span style="left:${p(v)}%">${v}</span>`).join("")}</div></div>`;
    },
    /** Soll im Blatt „Soll ändern“: Beschriftung, große Leuchtziffern, Leuchtbalken über den Bereich (ein Segment je Grad),
     *  darunter Bereichsgrenzen und Ist. Ohne bekannten Bereich wie A. */
    sollGross: o => {
      if (!o.bereich) return BAUSTEIN.A.sollGross(o);
      const [lo, hi] = o.bereich, n = Math.max(2, Math.min(40, Math.round(hi - lo) + 1));
      const a = o.wert == null ? null : (o.wert - lo) / Math.max(1e-6, hi - lo) * (n - 1) / n + 1 / n;
      return `<div class="soll-gross ${o.kessel}"><p class="soll-name">${tr("{a}-Soll", { a: esc(o.name) })}</p>${o.zahlHTML}
        ${leuchtbalken(n, a, o.kessel === "dampf" ? "var(--dampf)" : "var(--kupfer)")}
        <div class="soll-skala"><span>${tZahl(lo)}</span><span class="mitte">${o.laeuft ? DREH + " " : ""}${o.mitte || "&nbsp;"}</span><span>${tZahl(hi)}</span></div></div>`;
    },
    /** Zeitplan als Rahmen-Taste neben Ein/Standby (gleiches HTML wie Crema, Form aus app.css). */
    zeitplanZeile: o => BAUSTEIN.B.zeitplanZeile(o),
    /** Gruppen der Einstellungen tragen eine Beschriftung in Versalien (Entwurf C_app_einstellungen.png). */
    gruppenKopf: t => `<h2>${esc(t)}</h2>`,
  },
};
/** Leuchtbalken aus n Segmenten; a (0…1) schaltet ganze Segmente an, null: alle aus. farbe: CSS-Farbe (Variable). */
function leuchtbalken(n, a, farbe) {
  const an = a == null ? 0 : Math.round(anteil(a) * n);
  let h = "";
  for (let k = 0; k < n; k++) h += k < an ? '<i class="an"></i>' : "<i></i>";
  return `<div class="led" style="--l:${farbe}" aria-hidden="true">${h}</div>`;
}
function baustein(name, ...arg) { return (BAUSTEIN[aussehen()]?.[name] || BAUSTEIN.A[name])(...arg); }
export const zustandPunkt = farbe => baustein("zustandPunkt", farbe);
export const fortschritt = (a, farbe) => baustein("fortschritt", a, farbe);
export const kesselBlock = o => baustein("kesselBlock", o);
export const shotSaeulen = o => baustein("shotSaeulen", o);
export const shotLeiste = o => baustein("shotLeiste", o);
export const sollGross = o => baustein("sollGross", o);
export const rezeptMarke = name => baustein("rezeptMarke", name);
export const zeitplanZeile = o => baustein("zeitplanZeile", o);
export const gruppenKopf = t => baustein("gruppenKopf", t);

/** Breite eines Zahlenfelds nach der längsten möglichen Zahl (Ziffern sind tabellarisch, 17 px): nichts wird abgeschnitten. */
export const feldBreite = (...werte) => `style="width:${Math.max(56, Math.round(20 + 10.5 * Math.max(...werte.map(v => String(v ?? "").length))))}px"`;

/** Schalter (48 px Tastfläche). daten: Attribute als Text, z. B. 'data-tat="eco"'. */
// an = null: Stellung unbekannt. Der Schalter zeigt dann keine Stellung (Knopf in der Mitte, Spur grau), nie „aus“.
export function schalter(an, titel, daten, laeuft = false) {
  const klasse = an === true ? "an" : an == null ? "offen" : "";
  const aria = an === true ? "true" : an == null ? "mixed" : "false";
  return `${laeuft ? DREH : ""}<button class="schalter ${klasse}" role="switch" aria-checked="${aria}" aria-label="${esc(titel)}" ${daten} ${laeuft ? "disabled" : ""}></button>`;
}
export function stepper(name, titel, wertText, laeuft = false, daten = "data-stepper") {
  return `<span class="wertfeld">${laeuft ? DREH : ""}${wertText}</span>
    <span class="stepper"><button ${daten}="${esc(name)}" data-r="-1" aria-label="${tr("{a} weniger", { a: esc(titel) })}">−</button><button ${daten}="${esc(name)}" data-r="1" aria-label="${tr("{a} mehr", { a: esc(titel) })}">+</button></span>`;
}

/** Blatt (Sheet) von unten bzw. mittig ab 900 px. beiKlick(aktion, blattElement) für Elemente mit data-b. */
export function blatt(innen, beiKlick) {
  const b = document.createElement("div");
  b.className = "blatt-grund";
  b.innerHTML = `<div class="blatt" role="dialog" aria-modal="true">${innen}</div>`;
  b.addEventListener("click", async e => {
    if (e.target === b) { if (!b.dataset.geaendert) b.remove(); return; }   // mit Eingaben schließt nur „Abbrechen“
    const z = e.target.closest("[data-b]");
    if (!z) return;
    const bleibt = beiKlick ? await beiKlick(z.dataset.b, b, z) : false;
    if (z.dataset.b === "zu" || bleibt === false) b.remove();
  });
  document.body.appendChild(b);
  return b;
}

// ------------------------------------------------------------------ Erklärung hinter ⓘ (Konzept §2 Grundsatz 6)
// Erklärungen, Fußnoten und Hilfesätze stehen nie sichtbar auf der Seite, sondern hinter einem kleinen ⓘ. Antippen öffnet ein
// Blatt mit Titel und Text, „Fertig“ oder Tippen daneben schließt es. Der Text steht im data-Attribut (esc), ist immer reiner
// Text (kein HTML) und wird beim Öffnen noch einmal maskiert. Geklickt wird zentral (ein Hörer am document, Erfassungsphase):
// So geht es auf jeder Seite ohne eigenen Code, und Zeile, Karte oder Blatt darunter reagieren nicht mit.
// Nie in <a> oder <label> setzen (verschachtelte Bedienelemente); dort gehört das ⓘ an die Überschrift.
const INFO_SVG = `<svg viewBox="0 0 24 24" ${P} aria-hidden="true"><circle cx="12" cy="12" r="9"/><path d="M12 11v5.6M12 7.7v.1"/></svg>`;
/** Kleines ⓘ, das text (reiner Text, Absätze mit \n) im Blatt zeigt; titel steht oben im Blatt. */
export function info(text, titel = "") {
  const was = kernText(titel);
  return `<button type="button" class="info" data-info="${esc(kernText(text))}"${was ? ` data-info-titel="${esc(was)}"` : ""} aria-haspopup="dialog" aria-label="${tr("Erklärung{a}", { a: was ? ": " + esc(was) : "" })}">${INFO_SVG}</button>`;
}
/** Titel (reiner Text) mit ⓘ dahinter: das letzte Wort und das Zeichen brechen nie getrennt um. */
export function mitInfo(titel, text, infoTitel = titel) {
  const t = String(titel), q = info(text, infoTitel), i = t.lastIndexOf(" ");
  return i < 0 ? `<span class="nw">${esc(t)}${q}</span>` : `${esc(t.slice(0, i + 1))}<span class="nw">${esc(t.slice(i + 1))}${q}</span>`;
}
/** Abschnittsüberschrift mit ⓘ. */
/** Ohne Sendefreigabe (app.js darfSenden) an der Stelle der Bedienung: sagt, dass die App nur zeigt; der Grund hinter dem ⓘ. */
export const nurAnzeige = () => `<p class="nur-anzeige">${tr("Nur Anzeige")}${info(tr("Der ESP darf der Maschine noch nichts senden (keine Sendefreigabe). Er liest nur mit.\nEinschalten, Standby, Soll, ECO und Zeitplan gehen von hier aus erst, wenn das Senden freigegeben ist."), tr("Nur Anzeige"))}</p>`;
export const kopfInfo = (titel, text) => `<h2><span>${mitInfo(titel, text)}</span></h2>`;   // ein Element: .kachel > h2 ist flex
/** Zahl und Einheit brechen nie getrennt um. */
export const festeEinheit = t => kernText(String(t ?? "")).replace(/(\d) (°C|°F|bar|psi|mbar|g|s|ms|min|h|mm|A|V|mV|W|Wh|Ω|kΩ|ct|Byte|%)(?![\wäöüß])/g, "$1\u00a0$2");
function infoOeffnen(knopf) {
  const absaetze = String(knopf.dataset.info || "").split(/\n+/).filter(Boolean).map(t => `<p>${esc(festeEinheit(t))}</p>`).join("");
  const b = blatt(`<div class="blatt-kopf"><span class="blatt-platz"></span><span class="blatt-titel">${esc(knopf.dataset.infoTitel || tr("Erklärung"))}</span>`
    + `<button data-b="zu" style="font-weight:600">${tr("Fertig")}</button></div><div class="info-text">${absaetze}</div>`);
  b.classList.add("info-blatt");
  b.querySelector(".blatt").setAttribute("aria-label", knopf.dataset.infoTitel || tr("Erklärung"));
  b.querySelector('[data-b="zu"]').focus({ preventScroll: true });
  // Nach dem Schließen zurück zum ⓘ, sofern es noch auf der Seite steht
  new MutationObserver((_, mo) => { if (!b.isConnected) { mo.disconnect(); if (knopf.isConnected) knopf.focus({ preventScroll: true }); } })
    .observe(document.body, { childList: true });
}
document.addEventListener("click", e => {
  const k = e.target.closest?.("[data-info]");
  if (!k) return;
  e.preventDefault();
  e.stopPropagation();
  infoOeffnen(k);
}, true);
document.addEventListener("keydown", e => {
  if (e.key !== "Escape") return;
  const offen = [...document.querySelectorAll(".blatt-grund.info-blatt:not(.geht)")].pop();
  if (offen) offen.remove();
});

// ------------------------------------------------------------------ Regeln (PUT /api/v1/regeln) als Zeilen mit Stepper
const SCHRITT = { "shot.ende_notgrenze_s": 5, "heizung.kaffee_w": 50, "heizung.dampf_w": 50, "leerlauf.absenken_nach_min": 5, "leerlauf.standby_nach_min": 5, "anzeige.helligkeit_tag": 5, "anzeige.helligkeit_nacht": 5, "anzeige.helligkeit_standby": 5,
  "wartung.rueckspuelen_bezuege": 10, "anzeige.bezug_rueckkehr_s": 5, "muehle.nachlauf_s": 5,
  "licht.helligkeit_tag": 5, "licht.helligkeit_nacht": 5, "licht.bezug_plus": 5, "summer.lautstaerke": 5, "summer.lautstaerke_nacht": 5,
  "mini.halten_s": 5, "bereitschaft.n_min": 5, "mini.helligkeit_tag": 5, "mini.helligkeit_nacht": 5, "wartung.entkalken_liter": 50, "wartung.filter_liter": 50,
  "diagnose.warn_heizstrom_prozent": 5, "diagnose.warn_nullpunkt_mv": 10, "diagnose.warn_neustarts_stunden": 6, "diagnose.warn_fehler_stunden": 6, "diagnose.warn_nachfuellen_ml": 50 };
export function regelText(id, v) {
  const d = S.rdef[id] || {};
  if (v == null) return d.bereich && d.standard == null ? tr("nicht gesetzt") : "–";
  if (v === 0 && id === "wartung.haerte_dh") return tr("nicht gesetzt");
  if (v === 0 && /^wartung\.|absenken|(standby|aus)_nach|^licht\.helligkeit_nacht$|notgrenze|schoner/.test(id)) return tr("aus");
  const a = anzeigeVon(d);
  const e = d.einheit === "Liter" ? tr("Liter") : d.einheit === "Bezüge" ? (v === 1 ? tr("Bezug") : tr("Bezüge")) : d.einheit === "Monate" ? (v === 1 ? tr("Monat") : tr("Monate")) : a.einheit;
  return `${zahl(a.zu(v))}${e ? " " + e : ""}`;
}
/** Zeile mit Titel, Untertitel und Stepper für eine Regel. markiert: kurz hervorgehoben (ein anderer Tipp hat sie geändert). */
export function regelZeile(regeln, id, titel, sub, markiert = false) {
  if (!S.rdef[id] || !regeln) return "";
  // Ab Werk nicht gesetzt: kein Stepper mit erfundenem Startwert, sondern der Weg zu „Regeln“
  if (regeln[id] == null && S.rdef[id].standard == null)
    return `<div class="zeile"><span class="links"><span class="titel">${esc(titel || S.rdef[id].label)}</span>${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span>
    <span class="r"><button class="knopf klein" data-regel="${esc(id)}" data-r="0" data-titel="${esc(titel || S.rdef[id].label)}">${tr("Festlegen")}</button></span></div>`;
  return `<div class="zeile${markiert ? " markiert" : ""}"><span class="links"><span class="titel">${esc(titel || S.rdef[id].label)}</span>${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span>
    <span class="r">${stepper(id, titel || S.rdef[id].label, esc(regelText(id, regeln[id])), false, "data-regel")}</span></div>`;
}
/** Warum eine Regel nicht gespeichert wurde: der Grund von N am Feld mit dessen Namen, sonst sein Satz oder „Keine Verbindung“. */
export function regelFehler(e, ohneName = "") {
  if (!e?.status) return tr("Keine Verbindung zum Gerät.");
  const name = id => ZIEL_NAMEN[ZIEL_REGELN.indexOf(id)] || S.rdef[id]?.label || id;
  const felder = Object.entries(e.daten?.felder || {}).map(([id, t]) => id === ohneName ? t[0].toUpperCase() + t.slice(1) : `${name(id)}: ${t}`);
  return felder.join(" · ") || e.daten?.fehler || tr("Ließ sich nicht speichern.");
}
/** Klick auf einen Regel-Stepper: Wert ändern und speichern. Gibt die neuen Regeln zurück (oder null). */
export async function regelKlick(regeln, knopf) {
  const id = knopf.dataset.regel, d = S.rdef[id];
  if (!d || !regeln) return null;
  // Erster Wert: eintippen statt eines erfundenen Startwerts, so genau, wie es dasteht (zwei Nachkommastellen, z. B. 29,95 ct)
  const senden = n => api("/api/v1/regeln", { methode: "PUT", koerper: { [id]: n } });
  if (regeln[id] == null && d.standard == null) return wertFragen(id, knopf.dataset.titel, n => senden(Math.round(n * 100) / 100));
  const n = (regeln[id] ?? d.standard) + Number(knopf.dataset.r) * (SCHRITT[id] || 1);
  const [lo, hi] = d.bereich || [-Infinity, Infinity];
  if (n < lo || n > hi) { toast(tr("Möglich: {a} bis {b}", { a: zahl(anzeigeVon(d).zu(lo)), b: regelText(id, hi) })); return null; }
  try { return await senden(Math.round(n * 10) / 10); }   // Fließkomma-Rest weg
  catch (e) { toast(regelFehler(e), true); return null; }
}

/** Blatt mit einem Zahlenfeld für den ersten Wert einer Regel. Es bleibt offen, bis senden(n) gelingt; was nicht passt, steht
 *  am Feld. Gibt die Antwort von senden zurück oder null (abgebrochen). */
function wertFragen(id, titel, senden) {
  const d = S.rdef[id] || {}, [lo, hi] = d.bereich || [];
  const an = anzeigeVon(d), einheit = esc(an.einheit);
  const grenzen = () => `${tr("Möglich: {a} bis {b}", { a: zahl(an.zu(lo)), b: zahl(an.zu(hi)) })} ${an.einheit}`.trim();
  // Ganze Zahl wie in N (n_vertrag.c): aus dem Standard, bei Standard null aus dem Bereich
  const ganz = d.standard != null ? Number.isInteger(d.standard) : (d.bereich || [0.5]).every(Number.isInteger);
  return new Promise(fertig => {
    const b = blatt(`<div class="blatt-kopf"><button data-b="zu">${tr("Abbrechen")}</button><span>${esc(titel || d.label || id)}</span><button data-b="ok" style="font-weight:600">${tr("Sichern")}</button></div>
      <div class="liste"><label class="zeile"><span class="titel">${tr("Wert")}</span><span class="r"><input type="number" class="zahlfeld" inputmode="${ganz ? "numeric" : "decimal"}" step="${ganz ? 1 : "any"}"
        ${lo != null ? `min="${an.zu(lo)}" max="${an.zu(hi)}"` : ""} data-wert-feld aria-label="${esc(titel || d.label || id)}"><span class="einheit-text">${einheit}</span></span></label></div>
      <p class="f-fehler unter-liste" role="alert"></p>
      ${lo != null ? `<p class="liste-wert">${esc(grenzen())}</p>` : ""}`, async (aktion, el) => {
      if (aktion === "zu") { fertig(null); return false; }
      if (aktion !== "ok") return true;
      const feld = String(el.querySelector("[data-wert-feld]").value).trim(), getippt = Number(feld.replace(",", "."));
      const fehler = t => { el.querySelector(".f-fehler").textContent = t; el.querySelector("[data-wert-feld]").focus(); return true; };
      if (!feld || !Number.isFinite(getippt)) return fehler(tr("Bitte eine Zahl eintragen."));
      const n = ganz && an.grad ? Math.round(an.von(getippt)) : an.von(getippt);
      if (lo != null && (n < lo || n > hi)) return fehler(grenzen());
      if (ganz && !Number.isInteger(n)) return fehler(tr("Bitte eine ganze Zahl eintragen."));
      try { fertig(await senden(n)); return false; }
      catch (e) { return fehler(regelFehler(e, id)); }
    });
    b.addEventListener("click", e => { if (e.target === b && !b.dataset.geaendert) fertig(null); });
    b.addEventListener("input", () => { b.querySelector(".f-fehler").textContent = ""; });
    b.querySelector("[data-wert-feld]").addEventListener("keydown", e => { if (e.key === "Enter") b.querySelector('[data-b="ok"]').click(); });
    setTimeout(() => b.querySelector("[data-wert-feld]").focus(), 60);
  });
}

/** Läuft für diese Absicht gerade ein Befehl? */
export const laeuftNoch = art => laufendFuer(art)?.zustand === "ausstehend";
