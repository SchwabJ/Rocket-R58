// Reiter „Verlauf“, Hälfte „Heizung“: Temperaturen über 1 h oder 48 h mit Bezügen als Band, Erholung als zweites Band und der Heizspur
// des Kaffeekessels; dazu Aufheizzeiten, Laufzeit pro Tag und der Weg zur Seite „Strom“.
import { tText, abfrageTakt } from "../app.js";
import { S, esc, setHTML, zahl, uhr, WT, dauerText, w, api } from "../app.js";
import { I, verlaufKopf } from "../ui.js";
import { linien, balken, breiteVon, tempTicks, ersterWert, amSollReihen, AM_SOLL_LEGENDE, kurvenTitel, seitBeginn, schnittText } from "../diagramm.js";
import { t as tr } from "../sprache.js";

const IDS = ["kessel.kaffee.ist", "kessel.dampf.ist", "kessel.kaffee.soll", "kessel.dampf.soll", "kessel.kaffee.heizt",
  "kessel.kaffee.am_soll", "kessel.dampf.am_soll"];

export default function seite() {
  let el, timer, bereich = "1h", daten = null, bezuege = [], aufh = null, tage = null, strom = null, aufhFrisch = false, tageFrisch = false;
  const breit = () => window.innerWidth >= 900;
  function spalte(seite) {
    const b = breiteVon(el);
    if (!breit() || !seite) return b - 32;
    return Math.floor((b - 28) * (seite === "l" ? 1.25 : 1) / 2.25) - 32;
  }

  function temperaturKarte() {
    const W = spalte() - 32, H = 230;
    if (!daten) return `<div class="karte"><p class="kartentitel">${tr("Lädt …")}</p><p class="kartenunter">&nbsp;</p><div style="height:${H}px"></div></div>`;
    const r = daten.reihen, sch = daten.schritt_ms, n = Math.max(1, r["kessel.kaffee.ist"]?.length || 0);
    const i0 = Math.min(n - 1, ersterWert(r["kessel.kaffee.ist"], r["kessel.dampf.ist"]));   // vorne leere Zeit weglassen
    const a = daten.start_ms + i0 * sch, e = daten.start_ms + (n - 1) * sch;
    const pk = (r["kessel.kaffee.ist"] || []).map((v, i) => [daten.start_ms + i * sch, v]).slice(i0);
    const pd = (r["kessel.dampf.ist"] || []).map((v, i) => [daten.start_ms + i * sch, v]).slice(i0);
    const alle = pk.concat(pd).map(p => p[1]).filter(v => v != null);
    const ks = w("kessel.kaffee.soll"), ds = w("kessel.dampf.soll");
    const lo = alle.length ? Math.max(0, Math.min(85, Math.floor((Math.min(...alle) - 5) / 10) * 10)) : 20;
    const hi = Math.max(130, alle.length ? Math.ceil(Math.max(...alle) / 10) * 10 : 130);
    // Bezüge als Band, die Erholung danach als zweites Band
    const baender = [], shots = bezuege.filter(b => b.klasse === "bezug" && b.start_ms + b.dauer_s * 1000 >= a);
    for (const b of shots) {
      const ende = b.start_ms + b.dauer_s * 1000;
      baender.push({ von: b.start_ms, bis: ende, farbe: "var(--bezugband)" });
      if (b.unter_soll && b.erholung_s) baender.push({ von: ende, bis: ende + b.erholung_s * 1000, farbe: "var(--erholband)" });
    }
    const spanneMin = (e - a) / 60000;
    const xt = [];
    if (spanneMin > 120) {
      const d = new Date(a); d.setHours(24, 0, 0, 0);
      for (let t = d.getTime(); t < e - 3 * 3600000; t += 86400000) xt.push([t, WT[new Date(t).getDay()]]);
      xt.push([e, tr("jetzt")]);
    } else {
      if (spanneMin < 2) xt.push([a, `−${Math.round(spanneMin * 60)} s`], [e, tr("jetzt")]);
      else xt.push([a, `−${Math.round(spanneMin)} min`], [a + (e - a) / 2, `−${Math.round(spanneMin / 2)}`], [e, tr("jetzt")]);
    }
    const heiz = r["kessel.kaffee.heizt"];
    const kw = pk.map(p => p[1]).filter(v => v != null);
    const titel = kw.length ? kurvenTitel(kw) : tr("Keine Werte");
    const breite = spanneMin > 120 ? 1.6 : 2.2;
    const rk = amSollReihen(pk, (r["kessel.kaffee.am_soll"] || []).slice(i0), "var(--kupfer)", breite);
    const rd = amSollReihen(pd, (r["kessel.dampf.am_soll"] || []).slice(i0), "var(--dampf)", breite);
    const zeitraum = spanneMin >= 2800 ? tr("48 Stunden") : spanneMin >= 55 && spanneMin <= 65 ? tr("letzte Stunde") : spanneMin > 120 ? tr("letzte {a} h", { a: Math.round(spanneMin / 60) }) : spanneMin < 1.5 ? tr("letzte Minute") : tr("letzte {a} min", { a: Math.round(spanneMin) });
    const unter = `${zeitraum} · ${shots.length ? `${shots.length} ${shots.length === 1 ? tr("Shot") : tr("Shots")}` : tr("kein Shot")}`;
    return `<div class="karte"><p class="kartentitel">${esc(titel)}</p><p class="kartenunter">${esc(unter)}</p>` + linien({
      w: W, h: H, x: [a, e], y: [lo, hi], yt: tempTicks(lo, hi, [ks, ds]).filter(v => v === ks || v === ds || v % 20 === 0), xt,
      linienY: [{ y: ks, farbe: "var(--kupfer)" }, { y: ds, farbe: "var(--dampf)" }].filter(x => x.y != null), baender,
      spur: heiz ? { punkte: heiz.map((v, i) => [daten.start_ms + i * sch, v == null ? 0 : Number(v)]).slice(i0), farbe: "var(--kupfer)" } : null,
      reihen: rk.reihen.concat(rd.reihen),
      temp: true, titel: tr("Temperaturen"), leer: alle.length ? "" : tr("keine Werte in diesem Zeitraum") }) + (rk.hat || rd.hat ? AM_SOLL_LEGENDE : "") + `</div>`;
  }

  function aufheizKarte() {
    const W = spalte("l") - 32;
    if (!aufh) return `<h2>${tr("Aufheizen")}</h2><div class="karte"><p class="kartentitel">${tr("Lädt …")}</p></div>`;
    const kalt = aufh.mittel_kalt_s, warm = aufh.mittel_warm_s, ue = aufh.ueblich;
    const titel = kalt ? tr("Kaltstart dauert {a}", { a: dauerText(kalt) }) : tr("Noch kein Kaltstart");
    const unter = [kalt ? tr("bis bereit, im Mittel") : "", warm ? tr("Warmstart {a}", { a: dauerText(warm) }) : ""].filter(Boolean).join(" · ");
    let h = `<h2>${tr("Aufheizen")}</h2><div class="karte"><p class="kartentitel">${esc(titel)}</p>${unter ? `<p class="kartenunter">${esc(unter)}</p>` : ""}`;
    if (ue) {
      const sch = ue.schritt_s / 60, n = (ue.kaffee.length - 1) * sch;
      const ks = w("kessel.kaffee.soll"), ds = w("kessel.dampf.soll");   // Sollmarken nur, wenn gemeldet (keine Ersatzwerte)
      const st = [5, 10, 15, 20, 30, 60].find(x => Math.max(10, n) / x <= 3) || 60;
      const xmax = Math.ceil(Math.max(10, n) / st) * st;
      const xt = [[0, tr("Ein")]];
      for (let m = st; m <= xmax; m += st) xt.push([m, m === xmax ? `${m} min` : String(m)]);
      const letzte = (aufh.aufheizungen || []).find(x => x.art === "kalt" && !x.abgebrochen);
      const reihen = [{ punkte: ue.dampf.map((v, i) => [i * sch, v]), farbe: "var(--dampf)" }, { punkte: ue.kaffee.map((v, i) => [i * sch, v]), farbe: "var(--kupfer)" }];
      if (letzte) reihen.unshift({ punkte: letzte.kaffee.map((v, i) => [i * letzte.schritt_ms / 60000, v]).filter(p => p[0] <= xmax), farbe: "var(--leise)", strich: "4 4", breite: 1.4, etikett: tr("zuletzt") });
      h += linien({ w: W, h: 170, x: [0, xmax], y: [20, 130], yt: [20, 60, ks, ds].filter(x => x != null), xt, reihen, temp: true, marken: [ks, ds], titel: tr("Übliche Aufheizkurve") });
    }
    const l = (aufh.aufheizungen || []).slice(0, 5);
    if (l.length) h += `<div class="liste" style="margin:12px -16px -16px;border-radius:0 0 14px 14px">${l.map(x => `<div class="zeile"><span class="links"><span class="titel">${esc(`${WT[new Date(x.start_ms).getDay()]} ${new Date(x.start_ms).getDate()}.${new Date(x.start_ms).getMonth() + 1}.`)} ${uhr(x.start_ms)}</span><span class="sub">${tr("{a} ab {b}", { a: x.art === "kalt" ? tr("Kaltstart") : tr("Warmstart"), b: tText(x.start_temp) })}</span></span><span class="r">${x.abgebrochen ? tr("abgebrochen") : x.bis_bereit_s ? dauerText(x.bis_bereit_s) : tr("läuft")}</span></div>`).join("")}</div>`;
    return h + `</div>`;
  }

  function tageKarte() {
    const W = spalte("r") - 32;
    const t = seitBeginn(tage).slice(0, 14).reverse();
    if (!t.length) return `<h2>${tr("Pro Tag")}</h2><div class="karte"><p class="kartentitel">${tage ? tr("Noch keine Tage") : tr("Lädt …")}</p></div>`;
    const h = t.map(x => (x.laufzeit_min || 0) / 60);
    const schnitt = h.reduce((a, b) => a + b, 0) / h.length;
    const max = Math.max(4, Math.ceil(Math.max(...h) / 4) * 4);
    return `<h2>${tr("Pro Tag")}</h2><div class="karte"><p class="kartentitel">${schnitt < 1 ? `${Math.round(schnitt * 60)} min` : `${zahl(schnitt, 1)} h`} ${tr("am Tag an")}</p><p class="kartenunter">${schnittText(t.length)}</p>${balken({ w: W, h: 150, max, yt: [0, max / 2, max],
      werte: t.map((x, i) => ({ v: (x.laufzeit_min || 0) / 60, farbe: "var(--kupfer)", t: t.length > 8 && i % 2 ? "" : WT[new Date(x.datum + "T12:00").getDay()] })), titel: tr("Laufzeit pro Tag") })}</div>`;
  }

  // Einstieg in die Seite „Strom“: aktuelle Leistung und heutiger Verbrauch
  function stromZeile() {
    if (!strom?.herkunft) return "";
    const heute = strom.heute_kwh == null ? "" : tr("heute {a}\u00a0kWh{b}", { a: zahl(strom.heute_kwh, 2), b: strom.herkunft === "geschaetzt" ? tr(", geschätzt") : "" });
    return `<div class="liste" style="margin-top:12px"><a class="zeile tipp" href="#/strom"><span class="links"><span class="titel">${tr("Strom")}</span><span class="sub">${heute}</span></span><span class="r">${strom.leistung_w == null ? "" : `${zahl(Math.round(strom.leistung_w))}\u00a0W`}${I.chev}</span></a></div>`;
  }

  function zeichnen() {
    if (!el) return;
    const seg = `<div class="segment zeitraum" data-leiste="zeitraum" role="group" aria-label="${tr("Zeitraum")}">${[["1h", tr("1 Stunde")], ["48h", tr("48 Stunden")]].map(([k, t]) => `<button data-bereich="${k}" class="${bereich === k ? "an" : ""}" aria-pressed="${bereich === k}">${t}</button>`).join("")}</div>`;
    setHTML(el, `${verlaufKopf("heizung")}${seg}${temperaturKarte()}${stromZeile()}<div class="zwei"><div>${aufheizKarte()}</div><div>${tageKarte()}</div></div>`);
  }

  async function laden() {
    try { daten = await api(`/api/v1/verlauf?bereich=${bereich}&werte=${IDS.join(",")}`); } catch { /* Band */ }
    zeichnen();   // die Kurve steht mit der ersten Antwort da, der Rest folgt
    try { bezuege = ((await api("/api/v1/bezuege?anzahl=200")).bezuege || []); } catch { /* bleibt */ }
    // Ändern sich selten: einmal je Besuch, bis sie da sind (nach einem Verbindungsverlust also später)
    if (!aufhFrisch) try { aufh = await api("/api/v1/aufheizungen?anzahl=10"); aufhFrisch = true; } catch (e) { if (e.status) aufh ||= {}; }
    if (!tageFrisch) try { tage = (await api("/api/v1/tage?anzahl=14")).tage; tageFrisch = true; } catch (e) { if (e.status) tage ||= []; }
    try { strom = await api("/api/v1/energie"); } catch { /* bleibt */ }
    zeichnen();
  }

  return {
    async aufbauen(e) {
      el = e;
      aufhFrisch = tageFrisch = false;
      el.addEventListener("click", ev => {
        const b = ev.target.closest("[data-bereich]");
        if (b && b.dataset.bereich !== bereich) { bereich = b.dataset.bereich; daten = null; zeichnen(); laden(); }
      });
      zeichnen();
      await laden();
      timer = abfrageTakt(laden, 10000);
      this._resize = () => { el._html = null; zeichnen(); };
      window.addEventListener("resize", this._resize);
    },
    abbauen() { clearInterval(timer); window.removeEventListener("resize", this._resize); },
  };
}
