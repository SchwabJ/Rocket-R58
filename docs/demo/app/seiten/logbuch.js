// Reiter „Kaffee“, Segment „Logbuch“ (früher „Bezüge“): Kennzahlen, Shotzeiten der letzten Bezüge, Bezüge pro Tag, Liste
// nach Tagen. Urteil als Wort in Farbe; jede Zeile klappt auf und zeigt die Kesselkurve während des Shots. Bezüge mit
// Logbuch-Eintrag zeigen Rezept und Bewertung und lassen sich ergänzen.
import { tZahl, abfrageTakt } from "../app.js";
import { S, esc, setHTML, zahl, uhr, WT, w, api, KLASSE_TEXT } from "../app.js";
import { linien, balken, breiteVon, seitBeginn, schnittText } from "../diagramm.js";
import { ersatzDa, einstHolen } from "../regel.js";
import { urteilJetzt } from "../ziel.js";
import { URTEIL, farbeUrteil, zielJetzt, regelHinweis, verlaufKopf, info, mitInfo, festeEinheit } from "../ui.js";
import { waageJetzt, gewichtText, shotImLogbuch, shotSchluss } from "../waage.js";
import { t as tr, locale } from "../sprache.js";

export default function seite() {
  let el, timer, liste = null, tage = null, rz = null, lb = {}, plus = {}, zielStand, tageNeu = true, wog = false;
  const kurven = {};   // nr → Gewichtskurve, false = keine
  const offen = new Set();
  const breit = () => window.innerWidth >= 900;
  function spalte(seite) {
    const b = breiteVon(el);
    if (!breit() || !seite) return b - 32;
    return Math.floor((b - 28) * (seite === "l" ? 1.25 : 1) / 2.25) - 32;
  }
  const urteil = b => b.klasse === "bezug" ? b.bewertung : null;   // bewertet N, mit dem Ziel des Rezepts von damals

  /** Bezüge seit Beginn der Aufzeichnung: als Zeile am Ende der Liste (Wert, kein Satz). */
  function fuss() {
    const g = w("bezug.gesamt");
    return g ? `<div class="liste" style="margin-top:16px"><div class="zeile"><span class="titel">${tr("Seit Beginn")}</span><span class="r">${zahl(g)} ${g === 1 ? tr("Bezug") : tr("Bezüge")}</span></div></div>` : "";
  }
  function rezeptText(b) {
    const e = lb[b.nr];
    if (!e) return "";
    const r = e.rezept_id == null ? null : rz?.rezepte?.find(x => x.id === e.rezept_id);
    const name = e.rezept_id == null ? tr("ohne Rezept") : r ? r.kurzname : tr("Rezept gelöscht");
    return [name, e.bewertung != null ? tr("{bewertung} von 5", { bewertung: e.bewertung }) : "", rz?.rezepte?.some(x => x.bestes_nr === b.nr) ? tr("Bestes") : ""].filter(Boolean).join(" · ");
  }
  function kennzahlen() {
    const k = (v, t, e = "") => `<div><b>${v == null ? "–" : zahl(v)}${v != null && e ? `<small> ${e}</small>` : ""}</b><span>${t}</span></div>`;
    // Ohne gesetzte Dosis keine Gramm-Angabe: drei Kacheln und darunter der Verweis
    const ohneDosis = S.regeln && S.regeln["shot.dosis_doppelt_g"] == null;
    const kacheln = `${k(w("bezug.heute"), tr("heute"))}${k(w("bezug.woche"), tr("7 Tage"))}${k(w("bezug.schnitt_s") != null ? Math.round(w("bezug.schnitt_s")) : null, tr("Schnitt"), "s")}`;
    return ohneDosis ? `<div class="karte"><div class="kennzahlen drei">${kacheln}</div><p class="kartenunter" style="margin:10px 0 0">${tr("Kaffee in Gramm: {a}", { a: regelHinweis(tr("Dosis")) })}</p></div>`
      : `<div class="karte kennzahlen">${kacheln}${k(w("bezug.kaffee_g_heute"), tr("Kaffee"), "g")}</div>`;
  }

  function shotzeiten() {
    const W = spalte("l") - 32;
    const shots = (liste || []).filter(b => b.klasse === "bezug").slice(-20);
    const im = shots.filter(b => urteil(b) === "ziel").length;
    const max = Math.max(45, ...shots.map(b => b.dauer_s));
    // Jeder Shot ist an seinem eigenen Ziel gemessen (Rezept von damals). Band und „Ziel … bis …“ nur, wenn das jetzige für alle galt
    const jetzt = zielJetzt(), z = jetzt && shots.every(b => urteil(b) === urteilJetzt(b.dauer_s, jetzt)) ? jetzt : null;
    const ziel = jetzt || shots.some(urteil);
    const titel = !liste ? tr("Lädt …") : !shots.length ? tr("Noch keine Shots") : ziel ? tr("{im} von {length} im Ziel", { im, length: shots.length }) : `${shots.length} ${shots.length === 1 ? tr("Shot") : tr("Shots")}`;
    const unter = shots.length ? `${shots.length === 1 ? tr("der letzte Shot") : tr("die letzten {length} Shots", { length: shots.length })}${z ? tr(", Shot-Ziel {von_s} bis {bis_s} s", { von_s: z.von_s, bis_s: z.bis_s }) : ziel ? "" : ` · ${regelHinweis(tr("Shot-Ziel"))}`}` : "";
    return `<h2>${tr("Shotzeiten")}</h2><div class="karte"><p class="kartentitel">${esc(titel)}</p>${unter ? `<p class="kartenunter">${unter}</p>` : ""}${shots.length ? balken({ w: W, h: 150, max, yt: [0, 15, 30, 45].filter(v => v <= max), ohneX: true,
      band: z ? [z.von_s, z.bis_s] : null,
      werte: shots.map(b => ({ v: b.dauer_s, farbe: urteil(b) === "ziel" ? "var(--ziel)" : "var(--leise)" })), titel: tr("Shotzeiten") }) : ""}</div>`;
  }
  function proTag() {
    const W = spalte("r") - 32;
    const alle = seitBeginn(tage), t = alle.slice(0, 14).reverse();
    if (!t.length) return `<h2>${tr("Pro Tag")}</h2><div class="karte"><p class="kartentitel">${tage ? tr("Noch keine Tage") : tr("Lädt …")}</p></div>`;
    const sieben = alle.slice(0, 7);
    const schnitt = sieben.reduce((a, x) => a + (x.bezuege || 0), 0) / Math.max(1, sieben.length);
    const max = Math.max(4, ...t.map(x => x.bezuege || 0));
    const yt = [0, Math.round(max / 2), max];
    return `<h2>${tr("Pro Tag")}</h2><div class="karte"><p class="kartentitel">${tr("{a} am Tag", { a: zahl(schnitt, schnitt % 1 ? 1 : 0) })}</p><p class="kartenunter">${schnittText(sieben.length)}</p>${balken({ w: W, h: 150, max, yt,
      werte: t.map((x, i) => ({ v: x.bezuege || 0, farbe: "var(--kupfer)", t: t.length > 8 && i % 2 ? "" : WT[new Date(x.datum + "T12:00").getDay()] })), titel: tr("Bezüge pro Tag") })}</div>`;
  }

  function kurve(b) {
    // Nur mit mindestens einem Messpunkt unter dem Soll: sonst meldete die Maschine den ganzen Bezug über das Soll
    if (!b.unter_soll) return `<div class="aufklapp"><p class="kartenunter">${tr("Temperatur nicht sichtbar")}${info(tr("Die Maschine meldete während des Bezugs nur ihr Soll, keine Messung. Die Temperatur beim Bezug ist deshalb nicht sichtbar."), tr("Temperatur beim Bezug"))}</p></div>`;
    const k = b.kurve_kaffee;
    if (!k || !k.length) return `<div class="aufklapp"><p class="kartenunter">${tr("Keine Kurve gespeichert.")}</p></div>`;
    const W = Math.min(700, breiteVon(el) - 32);
    const g = k.filter(v => v != null);
    const lo = Math.floor(Math.min(...g) - 2), hi = Math.ceil(Math.max(...g) + 2);
    const schritt = k.length > 1 ? (b.kurve_schritt_s || 1) : 1;
    const n = (k.length - 1) * schritt;
    const yt = [];
    for (let v = Math.ceil(lo / 2) * 2; v <= hi; v += hi - lo > 10 ? 4 : 2) yt.push(v);
    return `<div class="aufklapp">${linien({ w: W, h: 140, x: [0, Math.max(n, b.dauer_s)], y: [lo, hi], yt,
      xt: [[0, "0"], [b.dauer_s, `${zahl(b.dauer_s)} s`]].concat(n > b.dauer_s + 8 ? [[n, `${zahl(n)} s`]] : []),
      reihen: [{ punkte: k.map((v, i) => [i * schritt, v]), farbe: "var(--kupfer)" }], temp: true, titel: tr("Kaffeekessel") })}</div>`;
  }
  // Ersatzplatine: Gewicht, Ziel, Energie und Kosten je Bezug (Energie = Strom × 230 V Nennspannung, seit dem Neustart von N)
  function plusText(b) {
    const p = plus[b.nr];
    if (!p) return "";
    const t = [];
    if (p.netto_g != null && !lb[b.nr]?.waage) t.push(`${zahl(p.netto_g, 1)} g${p.ziel_g != null ? ` ${tr("von {a} g", { a: zahl(p.ziel_g, 1) })}` : ""}${p.stopp ? tr(" (automatisch beendet)") : ""}`);
    if (p.energie_wh != null) t.push(`${tr("{a} Wh", { a: zahl(p.energie_wh, 1) })}${p.kosten_ct ? tr(", {a} ct", { a: zahl(p.kosten_ct, p.kosten_ct < 1 ? 2 : 1) }) : ""}`);   // ein Bezug kostet Bruchteile eines Cents
    return festeEinheit(t.join(" · "));
  }
  async function kurveHolen(nr) {
    if (nr in kurven || !lb[nr]?.waage?.kurve) return;
    kurven[nr] = null;   // unterwegs
    try { kurven[nr] = await api("/api/v1/logbuch/" + nr + "/kurve"); } catch (e) { if (e.status) kurven[nr] = false; else delete kurven[nr]; }
    zeichnen();
  }
  /** Mit Waage zeigt der Shot Gewicht und Durchfluss, sonst (auch wenn das Gewicht nicht zählte) die Temperatur im Kessel. */
  function innen(b) {
    const e = lb[b.nr];
    return e?.waage?.gewicht_g != null ? shotImLogbuch(e, b.dauer_s, kurven[b.nr], Math.min(700, breiteVon(el) - 32)) : kurve(b).replace(/<\/div>$/, () => `${shotSchluss(e?.waage)}</div>`);
  }
  function zeile(b) {
    const u = urteil(b);
    const wort = u ? `<span class="w" style="color:${farbeUrteil(u)}">${esc(URTEIL[u])}</span>` : `<span class="w leise">${esc(KLASSE_TEXT[b.klasse] || b.klasse)}</span>`;
    const temp = !b.unter_soll ? tr("nicht sichtbar") : b.kaffee_start != null ? `${tZahl(b.kaffee_start)}→${tZahl(b.kaffee_min)}°` : "";
    const auf = offen.has(b.nr), rt = [rezeptText(b), gewichtText(lb[b.nr]?.waage), plusText(b)].filter(Boolean).join(" · ");
    const ergaenzen = lb[b.nr] ? `<div class="aufklapp" style="padding-top:0"><div class="knopfreihe" style="margin-top:0"><button class="knopf klein" data-ergaenzen="${b.nr}">${tr("Bewerten und Notiz")}</button></div></div>` : "";
    return `<div class="zeile tipp" data-nr="${b.nr}" role="button" tabindex="0" aria-expanded="${auf}"><div style="flex:1;min-width:0"><div class="bezugzeile"><span class="leise">${uhr(b.start_ms)}</span><span class="s">${zahl(b.dauer_s)} s</span>${wort}<span class="leise" style="text-align:right;font-size:15px">${temp}</span></div>${rt ? `<div class="leise" style="font-size:14px;margin-left:66px">${esc(rt)}</div>` : ""}</div></div>${auf ? innen(b) + ergaenzen : ""}`;
  }
  function listen() {
    if (!liste) return "";
    const sichtbar = liste.filter(b => b.klasse !== "geste").slice().reverse();
    if (!sichtbar.length) return `<h2>${tr("Liste")}</h2><p class="leer-satz">${tr("Noch kein Bezug.")}</p>`;
    const jetzt = new Date(S.zustand?.ms ?? Date.now()); jetzt.setHours(0, 0, 0, 0);
    const gruppen = new Map();
    for (const b of sichtbar) {
      const d = new Date(b.start_ms); d.setHours(0, 0, 0, 0);
      const tage = Math.round((jetzt - d) / 86400000);
      const name = tage === 0 ? tr("Heute") : tage === 1 ? tr("Gestern") : d.toLocaleDateString(locale(), { weekday: "long", day: "numeric", month: "numeric" });
      if (!gruppen.has(name)) gruppen.set(name, []);
      gruppen.get(name).push(b);
    }
    return [...gruppen].map(([name, l]) => `<h2>${esc(name)}</h2><div class="liste">${l.map(zeile).join("")}</div>`).join("");
  }

  function zeichnen() {
    if (!el) return;
    setHTML(el, verlaufKopf("logbuch") + kennzahlen() + `<div class="zwei"><div>${shotzeiten()}</div><div>${proTag()}</div></div>` + listen() + fuss());
  }

  async function laden() {
    try {
      const r = await api("/api/v1/bezuege?anzahl=200");
      liste = (r.bezuege || []).slice().sort((a, b) => a.start_ms - b.start_ms);
    } catch (e) { if (e.status) liste = liste || []; }   // ohne Verbindung bleibt „Lädt …“ stehen, nicht „Noch keine Shots“
    if (tageNeu) try { tage = (await api("/api/v1/tage?anzahl=14")).tage; tageNeu = false; } catch (e) { if (e.status) tage = tage || []; }
    if (ersatzDa()) {
      try { plus = {}; for (const e of (await api("/api/v1/regel/bezug_plus")).bezuege || []) if (e.nr != null) plus[e.nr] = e; } catch { /* bleibt */ }
    }
    // Logbuch nur für die jüngsten Bezüge (kleine Antwort; der C3 hält ohnehin nur die letzten im Speicher)
    try {
      rz = await api("/api/v1/rezepte");
      const neu = {};   // erst wenn alles da ist: ein Zustand dazwischen soll nichts wegzeichnen
      for (const e of (await api("/api/v1/logbuch?anzahl=20")).eintraege || []) neu[e.nr] = e;
      lb = neu;
      offen.forEach(kurveHolen);
    } catch { /* bleibt */ }
    zeichnen();
  }

  return {
    async aufbauen(e) {
      el = e;
      tageNeu = true;
      el.addEventListener("click", async ev => {
        const er = ev.target.closest("[data-ergaenzen]");
        if (er) {
          const e = lb[Number(er.dataset.ergaenzen)];
          if (e) (await import("./rezepte.js")).eintragBlatt(e, rz?.rezepte || [], laden);
          return;
        }
        const z = ev.target.closest("[data-nr]");
        if (!z) return;
        const nr = Number(z.dataset.nr);
        if (offen.has(nr)) offen.delete(nr); else { offen.add(nr); kurveHolen(nr); }
        zeichnen();
      });
      el.addEventListener("keydown", ev => { if ((ev.key === "Enter" || ev.key === " ") && ev.target.dataset?.nr) { ev.preventDefault(); ev.target.click(); } });
      zeichnen();
      einstHolen(zeichnen, true);
      if (!S.regeln) await api("/api/v1/regeln").catch(() => {});
      await laden();
      timer = abfrageTakt(laden, 30000);
      this._resize = () => { el._html = null; zeichnen(); };
      window.addEventListener("resize", this._resize);
    },
    zustand() {
      // Neues Ziel: N hat die Bezüge neu bewertet, die Urteile stehen in der Liste
      const stand = JSON.stringify(S.zustand?.shot_ziel ?? null);
      if (zielStand !== undefined && stand !== zielStand) laden();
      zielStand = stand;
      einstHolen(zeichnen);
      // Das Gewicht steht erst nach dem Nachtropfen im Eintrag, also nach dem Ereignis „bezug“
      const wiegt = waageJetzt()?.netto_g != null;
      if (wog && !wiegt) setTimeout(laden, 1200);
      wog = wiegt;
      zeichnen();
    },
    beiEreignis(art) { if (art === "bezug") setTimeout(laden, 500); },
    abbauen() { clearInterval(timer); window.removeEventListener("resize", this._resize); },
  };
}
