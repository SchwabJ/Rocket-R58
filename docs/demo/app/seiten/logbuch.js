// Reiter „Kaffee“, Segment „Logbuch“ (früher „Bezüge“): Kennzahlen, Shotzeiten der letzten Bezüge, Bezüge pro Tag, Liste
// nach Tagen. Urteil als Wort in Farbe; jede Zeile klappt auf und zeigt die Kesselkurve während des Shots. Bezüge mit
// Logbuch-Eintrag zeigen Rezept und Bewertung und lassen sich ergänzen.
import { tZahl } from "../app.js";
import { S, esc, setHTML, zahl, uhr, WT, w, api, KLASSE_TEXT } from "../app.js";
import { linien, balken, breiteVon, seitBeginn, schnittText } from "../diagramm.js";
import { ersatzDa, einstHolen, vorbruehenKurz } from "../regel.js";
import { urteilJetzt } from "../ziel.js";
import { URTEIL, farbeUrteil, zielJetzt, regelHinweis, kaffeeKopf, info, mitInfo, festeEinheit } from "../ui.js";

export default function seite() {
  let el, timer, liste = null, tage = null, rz = null, lb = {}, plus = {}, zielStand, tageNeu = true;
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
    return g ? `<div class="liste" style="margin-top:16px"><div class="zeile"><span class="titel">Seit Beginn</span><span class="r">${zahl(g)} ${g === 1 ? "Bezug" : "Bezüge"}</span></div></div>` : "";
  }
  function rezeptText(b) {
    const e = lb[b.nr];
    if (!e) return "";
    const r = e.rezept_id == null ? null : rz?.rezepte?.find(x => x.id === e.rezept_id);
    const name = e.rezept_id == null ? "ohne Rezept" : r ? r.kurzname : "Rezept gelöscht";
    return [name, e.bewertung != null ? `${e.bewertung} von 5` : "", rz?.rezepte?.some(x => x.bestes_nr === b.nr) ? "bestes" : ""].filter(Boolean).join(" · ");
  }
  function kennzahlen() {
    const k = (v, t, e = "") => `<div><b>${v == null ? "–" : zahl(v)}${v != null && e ? `<small> ${e}</small>` : ""}</b><span>${t}</span></div>`;
    // Ohne gesetzte Dosis keine Gramm-Angabe: drei Kacheln und darunter der Verweis
    const ohneDosis = S.regeln && S.regeln["shot.dosis_doppelt_g"] == null;
    const kacheln = `${k(w("bezug.heute"), "heute")}${k(w("bezug.woche"), "7 Tage")}${k(w("bezug.schnitt_s") != null ? Math.round(w("bezug.schnitt_s")) : null, "Schnitt", "s")}`;
    return ohneDosis ? `<div class="karte"><div class="kennzahlen drei">${kacheln}</div><p class="kartenunter" style="margin:10px 0 0">Kaffee in Gramm: ${regelHinweis("Dosis")}</p></div>`
      : `<div class="karte kennzahlen">${kacheln}${k(w("bezug.kaffee_g_heute"), "Kaffee", "g")}</div>`;
  }

  function shotzeiten() {
    const W = spalte("l") - 32;
    const shots = (liste || []).filter(b => b.klasse === "bezug").slice(-20);
    const im = shots.filter(b => urteil(b) === "ziel").length;
    const max = Math.max(45, ...shots.map(b => b.dauer_s));
    // Jeder Shot ist an seinem eigenen Ziel gemessen (Rezept von damals). Band und „Ziel … bis …“ nur, wenn das jetzige für alle galt
    const jetzt = zielJetzt(), z = jetzt && shots.every(b => urteil(b) === urteilJetzt(b.dauer_s, jetzt)) ? jetzt : null;
    const ziel = jetzt || shots.some(urteil);
    const titel = !liste ? "Lädt …" : !shots.length ? "Noch keine Shots" : ziel ? `${im} von ${shots.length} im Ziel` : `${shots.length} ${shots.length === 1 ? "Shot" : "Shots"}`;
    const unter = shots.length ? `${shots.length === 1 ? "der letzte Shot" : `die letzten ${shots.length} Shots`}${z ? `, Ziel ${z.von_s} bis ${z.bis_s} s` : ziel ? "" : ` · ${regelHinweis("Zielfenster")}`}` : "";
    return `<h2>Shotzeiten</h2><div class="karte"><p class="kartentitel">${esc(titel)}</p>${unter ? `<p class="kartenunter">${unter}</p>` : ""}${shots.length ? balken({ w: W, h: 150, max, yt: [0, 15, 30, 45].filter(v => v <= max), ohneX: true,
      band: z ? [z.von_s, z.bis_s] : null,
      werte: shots.map(b => ({ v: b.dauer_s, farbe: urteil(b) === "ziel" ? "var(--ziel)" : "var(--leise)" })), titel: "Shotzeiten" }) : ""}</div>`;
  }
  function proTag() {
    const W = spalte("r") - 32;
    const alle = seitBeginn(tage), t = alle.slice(0, 14).reverse();
    if (!t.length) return `<h2>Pro Tag</h2><div class="karte"><p class="kartentitel">${tage ? "Noch keine Tage" : "Lädt …"}</p></div>`;
    const sieben = alle.slice(0, 7);
    const schnitt = sieben.reduce((a, x) => a + (x.bezuege || 0), 0) / Math.max(1, sieben.length);
    const max = Math.max(4, ...t.map(x => x.bezuege || 0));
    const yt = [0, Math.round(max / 2), max];
    return `<h2>Pro Tag</h2><div class="karte"><p class="kartentitel">${zahl(schnitt, schnitt % 1 ? 1 : 0)} am Tag</p><p class="kartenunter">${schnittText(sieben.length)}</p>${balken({ w: W, h: 150, max, yt,
      werte: t.map((x, i) => ({ v: x.bezuege || 0, farbe: "var(--kupfer)", t: t.length > 8 && i % 2 ? "" : WT[new Date(x.datum + "T12:00").getDay()] })), titel: "Bezüge pro Tag" })}</div>`;
  }

  function kurve(b) {
    // Nur mit mindestens einem Messpunkt unter dem Soll: sonst meldete die Maschine den ganzen Bezug über das Soll
    if (!b.unter_soll) return `<div class="aufklapp"><p class="kartenunter">Temperatur nicht sichtbar${info("Die Maschine meldete während des Bezugs nur ihr Soll, keine Messung. Die Temperatur beim Bezug ist deshalb nicht sichtbar.", "Temperatur beim Bezug")}</p></div>`;
    const k = b.kurve_kaffee;
    if (!k || !k.length) return `<div class="aufklapp"><p class="kartenunter">Keine Kurve gespeichert.</p></div>`;
    const W = Math.min(700, breiteVon(el) - 32);
    const g = k.filter(v => v != null);
    const lo = Math.floor(Math.min(...g) - 2), hi = Math.ceil(Math.max(...g) + 2);
    const schritt = k.length > 1 ? (b.kurve_schritt_s || 1) : 1;
    const n = (k.length - 1) * schritt;
    const yt = [];
    for (let v = Math.ceil(lo / 2) * 2; v <= hi; v += hi - lo > 10 ? 4 : 2) yt.push(v);
    return `<div class="aufklapp">${linien({ w: W, h: 140, x: [0, Math.max(n, b.dauer_s)], y: [lo, hi], yt,
      xt: [[0, "0"], [b.dauer_s, `${zahl(b.dauer_s)} s`]].concat(n > b.dauer_s + 8 ? [[n, `${zahl(n)} s`]] : []),
      reihen: [{ punkte: k.map((v, i) => [i * schritt, v]), farbe: "var(--kupfer)" }], temp: true, titel: "Kaffeekessel" })}</div>`;
  }
  // Ersatzplatine: Gewicht, Ziel, Energie und Kosten je Bezug (Energie = Strom × 230 V Nennspannung, seit dem Neustart von N)
  function plusText(b) {
    const p = plus[b.nr];
    if (!p) return "";
    const t = [];
    if (p.netto_g != null) t.push(`${zahl(p.netto_g, 1)} g${p.ziel_g != null ? ` von ${zahl(p.ziel_g, 1)} g` : ""}${p.stopp ? " (automatisch beendet)" : ""}`);
    if (p.energie_wh != null) t.push(`${zahl(p.energie_wh, 1)} Wh${p.kosten_ct ? `, ${zahl(p.kosten_ct, p.kosten_ct < 1 ? 2 : 1)} ct` : ""}`);   // ein Bezug kostet Bruchteile eines Cents
    return festeEinheit(t.join(" · "));
  }
  function zeile(b) {
    const u = urteil(b);
    const wort = u ? `<span class="w" style="color:${farbeUrteil(u)}">${esc(URTEIL[u])}</span>` : `<span class="w leise">${esc(KLASSE_TEXT[b.klasse] || b.klasse)}</span>`;
    const temp = !b.unter_soll ? "nicht sichtbar" : b.kaffee_start != null ? `${tZahl(b.kaffee_start)}→${tZahl(b.kaffee_min)}°` : "";
    const auf = offen.has(b.nr), rt = [rezeptText(b), plusText(b)].filter(Boolean).join(" · ");
    const ergaenzen = lb[b.nr] ? `<div class="aufklapp" style="padding-top:0"><div class="knopfreihe" style="margin-top:0"><button class="knopf klein" data-ergaenzen="${b.nr}">ergänzen</button></div></div>` : "";
    return `<div class="zeile tipp" data-nr="${b.nr}" role="button" tabindex="0" aria-expanded="${auf}"><div style="flex:1;min-width:0"><div class="bezugzeile"><span class="leise">${uhr(b.start_ms)}</span><span class="s">${zahl(b.dauer_s)} s</span>${wort}<span class="leise" style="text-align:right;font-size:15px">${temp}</span></div>${rt ? `<div class="leise" style="font-size:14px;margin-left:66px">${esc(rt)}</div>` : ""}</div></div>${auf ? kurve(b) + ergaenzen : ""}`;
  }
  function listen() {
    if (!liste) return "";
    const sichtbar = liste.filter(b => b.klasse !== "geste").slice().reverse();
    if (!sichtbar.length) return `<h2>Liste</h2><p class="leer-satz">Noch kein Bezug.</p>`;
    const jetzt = new Date(S.zustand?.ms ?? Date.now()); jetzt.setHours(0, 0, 0, 0);
    const gruppen = new Map();
    for (const b of sichtbar) {
      const d = new Date(b.start_ms); d.setHours(0, 0, 0, 0);
      const tage = Math.round((jetzt - d) / 86400000);
      const name = tage === 0 ? "Heute" : tage === 1 ? "Gestern" : d.toLocaleDateString("de-DE", { weekday: "long", day: "numeric", month: "numeric" });
      if (!gruppen.has(name)) gruppen.set(name, []);
      gruppen.get(name).push(b);
    }
    return [...gruppen].map(([name, l]) => `<h2>${esc(name)}</h2><div class="liste">${l.map(zeile).join("")}</div>`).join("");
  }

  function zeichnen() {
    if (!el) return;
    setHTML(el, kaffeeKopf("logbuch", vorbruehenKurz()) + `<div class="abstand"></div>` + kennzahlen() + `<div class="zwei"><div>${shotzeiten()}</div><div>${proTag()}</div></div>` + listen() + fuss());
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
        if (offen.has(nr)) offen.delete(nr); else offen.add(nr);
        zeichnen();
      });
      el.addEventListener("keydown", ev => { if ((ev.key === "Enter" || ev.key === " ") && ev.target.dataset?.nr) { ev.preventDefault(); ev.target.click(); } });
      zeichnen();
      einstHolen(zeichnen, true);
      if (!S.regeln) await api("/api/v1/regeln").catch(() => {});
      await laden();
      timer = setInterval(laden, 30000);
      this._resize = () => { el._html = null; zeichnen(); };
      window.addEventListener("resize", this._resize);
    },
    zustand() {
      // Neues Ziel: N hat die Bezüge neu bewertet, die Urteile stehen in der Liste
      const stand = JSON.stringify(S.zustand?.shot_ziel ?? null);
      if (zielStand !== undefined && stand !== zielStand) laden();
      zielStand = stand;
      einstHolen(zeichnen);
      zeichnen();
    },
    beiEreignis(art) { if (art === "bezug") setTimeout(laden, 500); },
    abbauen() { clearInterval(timer); window.removeEventListener("resize", this._resize); },
  };
}
