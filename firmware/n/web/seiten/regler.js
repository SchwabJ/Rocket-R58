// Seite „Regler“ (Einstellungen › Technik und Service › Regler): je Kessel live Soll, Ist, Stellgröße und die Anteile P, I, D und
// Vorsteuerung als Verlauf der letzten Minuten, die Reglerwerte Kp, Ki, Kd (aus der früheren Seite „Kessel“), dazu die
// Selbstabstimmung mit Fortschritt, Ergebnis (alte und neue Werte nebeneinander) und „Alte Werte zurück“, Vorsteuerung und die
// gelernten Aufheizraten. Die Anteile meldet der Regelrechner im ROH (2 × je s); der Verlauf entsteht im Browser, solange die Seite offen ist.
import { dText, abfrageTakt } from "../app.js";
import { einheit, dWert } from "../einheiten.js";
import { esc, setHTML, api, toast, darfSenden } from "../app.js";
import { info, kopfInfo, nurAnzeige, schalter } from "../ui.js";
import { platineApi } from "../platine.js";
import { linien, breiteVon } from "../diagramm.js";
import { regelSeite, ersatzDa, originalDa, regel, leseZeile, befehl, einstLaden, EINST, einstSetzen, einstText, ruheOk, zustandNr, grad, amp, hilfe, mitHilfe, einstAbschnitt, einstBinden, tippt, zurEinstellung } from "../regel.js";
import { t as tr, kernText, locale } from "../sprache.js";

const KESSEL = [["kaffee", tr("Kaffeekessel")], ["dampf", tr("Dampfkessel")]];
const FENSTER = [[120, "2 min"], [300, "5 min"], [900, "15 min"]];
const FARBE = { p: "var(--reihe-kuehl)", i: "var(--kupfer)", d: "var(--ziel)", vor: "var(--violett)", stell: "var(--text)", soll: "var(--ziel)", ist: "var(--kupfer)" };
const NAME = { p: "P", i: "I", d: "D", vor: tr("Vorsteuerung") };
const kurz = v => Number(v).toLocaleString(locale(), { maximumFractionDigits: 3 });
const zahl = (v, nk = 1) => v == null ? "–" : Number(v).toLocaleString(locale(), { maximumFractionDigits: nk, minimumFractionDigits: nk }).replace("-", "−");
const mmss = s => `${Math.floor(s / 60)}:${String(Math.floor(s % 60)).padStart(2, "0")}`;
const WERT = { kp: ["Kp", 1000, "%/°C"], ki: ["Ki", 1000, "%/(°C·s)"], kd: ["Kd", 1000, "%·s/°C"] };

export default function seite() { return regelSeite(innen); }

function innen() {
  let el, roh = null, fenster = 300, hole = false, lern = null;
  const reihe = { kaffee: [], dampf: [] };   // {t (s), soll, ist, stell, p, i, d, vor}
  const timer = [];
  let t0 = Date.now();

  function aufnehmen() {
    const r = regel();
    if (!roh?.pid || !r) return;
    const t = (Date.now() - t0) / 1000;
    for (const [k] of KESSEL) {
      const p = roh.pid[k];
      if (!p) continue;
      reihe[k].push({ t, soll: r.soll_wirksam?.[k] ?? null, ist: r.temperatur?.[k] ?? null, stell: r.stell_prozent?.[k] ?? null, p: p.p, i: p.i, d: p.d, vor: p.vor });
    }
    for (const k of Object.keys(reihe)) { const l = reihe[k]; while (l.length && t - l[0].t > 905) l.shift(); }
  }

  function diagramme(k) {
    const l = reihe[k], w = breiteVon(el.querySelector(".zwei > div") || el) - 32, jetzt = (Date.now() - t0) / 1000;
    const von = jetzt - fenster, pts = l.filter(x => x.t >= von);
    const xt = (w < 340 ? [0, .5, 1] : [0, .25, .5, .75, 1]).map(f => [von + f * fenster, f === 1 ? tr("jetzt") : `−${mmss(fenster * (1 - f))}`]);
    const reiheVon = f => pts.map(x => [x.t, x[f]]);
    const ts = pts.flatMap(x => [x.soll, x.ist]).filter(v => v != null);
    let lo = ts.length ? Math.min(...ts) : 20, hi = ts.length ? Math.max(...ts) : 100;
    const rand = Math.max(1, (hi - lo) * .15);
    lo = Math.floor(lo - rand); hi = Math.ceil(hi + rand);
    // höchstens etwa fünf Gitterlinien, sonst stehen die Zahlen dicht an dicht
    const schritt = [1, 2, 5, 10, 20, 25, 50].find(x => (hi - lo) / x <= 5) || 50;
    const yt = []; for (let v = Math.ceil(lo / schritt) * schritt; v <= hi; v += schritt) yt.push(v);
    const temp = linien({ w, h: 190, x: [von, jetzt], y: [lo, hi], yt, xt, temp: true, titel: tr("Soll und Ist"), leer: pts.length ? "" : tr("noch keine Werte"),
      reihen: [{ punkte: reiheVon("soll"), farbe: FARBE.soll, strich: "5 4", breite: 1.8 }, { punkte: reiheVon("ist"), farbe: FARBE.ist, breite: 2.4, punkt: true }] });
    const an = pts.flatMap(x => [x.p, x.i, x.d, x.vor, x.stell]).filter(v => v != null);
    const alo = Math.min(0, Math.floor(Math.min(...(an.length ? an : [0])) / 10) * 10), ahi = Math.max(100, Math.ceil(Math.max(...(an.length ? an : [100])) / 10) * 10);
    const yt2 = []; for (let v = alo; v <= ahi; v += (ahi - alo) > 120 ? 50 : 25) yt2.push(v);
    const anteile = linien({ w, h: 190, x: [von, jetzt], y: [alo, ahi], yt: yt2, xt, titel: tr("Anteile des Reglers in Prozent"), leer: pts.length ? "" : tr("noch keine Werte"),
      reihen: [{ punkte: reiheVon("stell"), farbe: FARBE.stell, breite: 2.6 }, ...["p", "i", "d", "vor"].map(f => ({ punkte: reiheVon(f), farbe: FARBE[f], breite: 1.8 }))] });
    return { temp, anteile };
  }

  const legende = () => `<p class="kartenunter" style="margin:6px 0 0">${[["stell", tr("Stellgröße")], ["p", "P"], ["i", "I"], ["d", "D"], ["vor", tr("Vorsteuerung")]].map(([f, t]) =>
    `<span style="display:inline-flex;align-items:center;gap:5px;margin-right:12px"><svg width="14" height="4" aria-hidden="true"><rect width="14" height="4" rx="2" fill="${FARBE[f]}"/></svg>${t}</span>`).join("")}</p>`;

  function werteTabelle(k, abst) {
    const alt = abst?.alt;
    if (!alt) return "";
    const neu = ["kp", "ki", "kd"].map(n => EINST.map[`${k}_${n}`]?.wert);
    const zeilen = ["kp", "ki", "kd"].map((n, i) => {
      const [t, teil, einh] = WERT[n];
      const f = v => v == null ? "–" : `${kurz(v / teil)} ${einh}`;
      const gleich = neu[i] === alt[i];
      return `<tr><td>${t}</td><td>${f(alt[i])}</td><td${gleich ? "" : ' style="color:var(--kupfer)"'}>${f(neu[i])}</td></tr>`;
    }).join("");
    return `<div class="tabelle-rolle"><table class="hb-tabelle"><thead><tr><th></th><th>${tr("Vorher")}</th><th>${tr("Jetzt")}</th></tr></thead><tbody>${zeilen}</tbody></table></div>`;
  }

  function abstimmung(k, titel) {
    const a = roh?.abstimmung, r = regel()?.abstimmung?.[k], laeuft = a?.kessel === k, stand = r?.stand || "keine";
    const erkl = tr("Läuft in Bereit oder Aufheizen, höchstens 40 Minuten, endet bei Bezug, Standby oder Abbrechen. Das Ergebnis berechnet der Regelrechner (Relaisversuch, Regel nach Tyreus-Luyben).");
    let o = `<div class="karte"><p class="kartentitel">${mitHilfe(tr("Selbstabstimmung {titel}", { titel }), " " + hilfe("kap-4", tr("Regler und Selbstabstimmung")) + info(erkl, tr("Selbstabstimmung")))}</p>`;
    if (laeuft) {
      const f = Math.min(1, (a.zyklus + 0) / a.zyklen);
      o += `<p class="lesetext" style="margin-bottom:4px">${tr("Zyklus {zyklus} von {zyklen}", { zyklus: a.zyklus, zyklen: a.zyklen })}</p>
        <div class="fuellung" role="progressbar" aria-valuemin="0" aria-valuemax="${a.zyklen}" aria-valuenow="${a.zyklus}"><div style="width:${(f * 100).toFixed(0)}%;background:var(--kupfer)"></div></div>
        <div class="rohgitter"><div>${tr("Amplitude")}<b>${a.amplitude_k ? dText(a.amplitude_k, 2) : "–"}</b></div><div>${tr("Periode")}<b>${a.periode_s ? zahl(a.periode_s, 1) + " s" : tr("noch offen")}</b></div>
        <div>${tr("Restzeit")}<b>${tr("höchstens {a}", { a: mmss(a.rest_s) })}</b></div><div>${tr("Zustand")}<b>${tr("läuft")}</b></div></div>
        <div class="knopfreihe"><button class="knopf klein gefahr" data-abbruch>${tr("Abbrechen")}</button></div>`;
    } else {
      const fertig = stand === "fertig", abg = stand === "abgebrochen", lauf = stand === "laeuft";
      o += `<p class="kartenunter">${lauf ? tr("Läuft, aber ohne Fortschritt vom Regelrechner") : fertig ? tr("Abgeschlossen, neue Werte eingetragen") : abg ? tr("Abgebrochen, alte Werte gelten") : tr("Noch nicht gestartet")}</p>`;
      if (fertig || abg) o += werteTabelle(k, r);
      const zurueck = fertig && r?.alt;
      o += `<div class="knopfreihe"><button class="knopf klein haupt" data-start="${k}">${fertig || abg ? tr("Erneut abstimmen") : tr("Abstimmung starten")}</button>
        ${zurueck ? `<button class="knopf klein" data-zurueck="${k}" ${ruheOk() ? "" : "disabled"}>${tr("Alte Werte zurück")}</button>` : ""}</div>
        ${zurueck && !ruheOk() ? `<p class="kartenunter" style="margin:8px 0 0">${tr("Zurück nur im Standby")}</p>` : ""}`;
    }
    return o + `</div>`;
  }

  // ---------------------------------------------------------------- Originalplatine: Der ESP lernt (platine/lernen)
  const SCHRITT = { ruhe: tr("Wartet auf ruhige Temperatur"), messen: tr("Misst den Kessel"), rechnen: tr("Berechnet die Werte"), eintragen: tr("Trägt die Werte ein"), pruefen: tr("Prüft die neuen Werte") };
  const LERN_INFO = tr("Beim Anlernen senkt die Maschine die Temperatur um wenige Grad, heizt wieder auf und misst dabei, wie stark und wie schnell der Kessel reagiert. Daraus berechnet sie Kp, Ki und Kd. Zum Eintragen geht sie kurz in den Standby und schaltet sich selbst wieder ein. Schwingt die Temperatur danach, gelten wieder die alten Werte.\nJe Kessel dauert das etwa 5 bis 10 Minuten. Hebel, Standby oder eine neue Solltemperatur brechen ab.");
  const AUTO_INFO = tr("Die Maschine wertet jedes Aufheizen aus. Passen drei zusammen und weichen die Werte deutlich ab, führt sie den Regler beim nächsten Standby in kleinen Schritten nach. Aus jedem Bezug ab 15 Sekunden lernt sie, wie viel sie beim Öffnen des Hebels zusätzlich heizt.");

  function lernKarte() {
    if (!lern) return "";
    const l = lern.laeuft, name = KESSEL.find(([k]) => k === l?.kessel)?.[1];
    return `${kopfInfo(tr("Anlernen"), LERN_INFO)}<div class="liste"><div class="zeile"><span class="links"><span class="titel">${tr("Automatisch lernen")}${info(AUTO_INFO, tr("Automatisch lernen"))}</span></span><span class="r">${schalter(lern.auto, tr("Automatisch lernen"), "data-lern-auto")}</span></div></div>
      <div class="karte" style="margin-top:12px">${l ? `<p class="kartentitel">${name}</p><p class="kartenunter">${SCHRITT[l.schritt] || ""}</p>
        <div class="fuellung" role="progressbar" aria-label="${tr("Anlernen {name}", { name })}" aria-valuemin="0" aria-valuemax="100" aria-valuenow="${l.prozent}"><div style="width:${l.prozent}%;background:var(--kupfer)"></div></div>
        <div class="knopfreihe"><button class="knopf klein gefahr" data-lern="abbrechen" ${l.schritt === "eintragen" ? "disabled" : ""}>${tr("Abbrechen")}</button></div>`
      : `<div class="knopfreihe" style="margin-top:0"><button class="knopf klein haupt" data-lern="starten" data-kessel="beide">${tr("Beide anlernen")}</button>${KESSEL.map(([k, t]) => `<button class="knopf klein" data-lern="starten" data-kessel="${k}">${t}</button>`).join("")}</div>`}</div>`;
  }

  function gelernt(k) {
    const x = lern?.kessel?.find(y => y.id === k);
    if (!x) return "";
    const stand = x.wartet ? tr("Neue Werte gelten ab dem nächsten Standby") : x.stand === "fertig" ? tr("Angelernt") : x.stand === "abgebrochen" ? kernText(x.grund) : tr("Noch nicht angelernt");
    const m = x.modell;
    return `<div class="karte"><p class="kartentitel">${tr("Gemessener Kessel")}${info(tr("Heiztempo bei voller Leistung, Verzug bis die Wärme am Fühler ankommt, und die Leistung, die der Kessel zum Halten braucht."), tr("Gemessener Kessel"))}</p><p class="kartenunter">${esc(stand || "")}</p>
      ${m ? `<div class="rohgitter" style="grid-template-columns:repeat(3,1fr)"><div>${tr("Heiztempo")}<b>${zahl(dWert(m.tempo), 2)} ${einheit()}/s</b></div><div>${tr("Verzug")}<b>${zahl(m.verzug_s)} s</b></div><div>${tr("Halten")}<b>${zahl(m.halten_prozent)} %</b></div></div>` : ""}
      ${x.alt && !x.wartet ? werteTabelle(k, x) : ""}
      ${x.alt ? `<div class="knopfreihe"><button class="knopf klein" data-lern="zurueck" data-kessel="${k}" ${lern.laeuft ? "disabled" : ""}>${tr("Alte Werte zurück")}</button></div>` : ""}</div>`;
  }

  async function lernLaden() {
    if (!originalDa()) return;
    try { lern = await platineApi("GET", "lernen"); } catch { /* bleibt */ }
  }
  async function lernSenden(koerper) {
    try { lern = await platineApi("POST", "lernen", koerper); } catch (e) { toast(e.message, true); }
    zeichnen();
  }

  function kesselKarte(k, titel) {
    const r = regel(), l = reihe[k], x = l[l.length - 1] || {};
    const soll = r?.soll_wirksam?.[k], ist = r?.temperatur?.[k], stell = r?.stell_prozent?.[k];
    const { temp, anteile } = diagramme(k);
    const teile = ["p", "i", "d", "vor"].map(f => `<div><span style="color:${FARBE[f]}">${NAME[f]}</span><b>${zahl(x[f])} %</b></div>`).join("");
    return `${kopfInfo(titel, tr("Verlauf seit dem Öffnen der Seite. P = Kp × (Soll − Ist), I gleicht bleibende Abweichung aus, D bremst schnelle Änderungen, Vorsteuerung hebt die Leistung beim Bezug an. Die Summe ist die Stellgröße (0 bis 100 %)."))}<div class="karte">
      <div class="rohgitter" style="grid-template-columns:repeat(3,1fr);margin-top:0"><div>${tr("Soll")}<b>${grad(soll)}</b></div><div>${tr("Ist")}<b>${grad(ist)}</b></div><div>${tr("Stellgröße")}<b>${stell == null ? "–" : zahl(stell, 0) + " %"}</b></div></div>
      <div class="diagrammflaeche">${temp}</div>
      <div class="rohgitter" style="grid-template-columns:repeat(2,1fr);margin-bottom:0">${teile}</div>
      <div class="diagrammflaeche">${anteile}</div>${legende()}
    </div>${darfSenden() ? werte(k) + (ersatzDa() ? abstimmung(k, titel) : gelernt(k)) : ""}`;
  }
  // Reglerwerte in Klartext: P-Anteil wirkt auf die Abweichung, I-Anteil auf ihre Dauer, D-Anteil auf ihre Änderung
  const werte = k => `${einstAbschnitt("<h2>" + tr("Reglerwerte") + "</h2>", [`${k}_kp`, `${k}_ki`, `${k}_kd`], { [`${k}_kp`]: tr("P-Anteil (Kp)"), [`${k}_ki`]: tr("I-Anteil (Ki)"), [`${k}_kd`]: tr("D-Anteil (Kd)") })}
    <div class="abstand"></div>`;

  function zeichnen() {
    if (!el || tippt(el)) return;
    setHTML(el, `${darfSenden() && originalDa() ? lernKarte() + `<div class="abstand"></div>` : ""}<div class="segment" role="group" aria-label="${tr("Zeitfenster")}">${FENSTER.map(([s, t]) => `<button data-fenster="${s}" class="${s === fenster ? "an" : ""}">${t}</button>`).join("")}</div>
      <div class="zwei"><div>${kesselKarte(...KESSEL[0])}</div><div>${kesselKarte(...KESSEL[1])}</div></div>
      ${!darfSenden() ? nurAnzeige() : `<div class="zwei"><div>${einstAbschnitt(kopfInfo(tr("Allgemein"), tr("Die Vorsteuerung hebt die Heizleistung beim Bezug an, bevor die Temperatur fällt.")), ["vorsteuerung_prozent"])}</div>
      <div>${einstAbschnitt("<h2>" + tr("Gelernte Aufheizraten") + "</h2>", ["rate_kaffee_mk_s", "rate_dampf_mk_s"], { rate_kaffee_mk_s: tr("Kaffeekessel"), rate_dampf_mk_s: tr("Dampfkessel") })}</div></div>`}
      <div class="liste" style="margin-top:16px">${leseZeile(tr("Zustand"), regel()?.zustand?.text || "–")}${ersatzDa() ? leseZeile(tr("Gesamtstrom"), amp(regel()?.strom_ma?.maschine), regel()?.flags?.stromgrenze ? tr("Lastverteilung drosselt") : "") : ""}</div>`);
    zurEinstellung();
  }

  async function laden() {
    if (hole) return;
    hole = true;
    try { roh = await api("/api/v1/regel/roh"); aufnehmen(); zeichnen(); } catch { /* bleibt */ } finally { hole = false; }
  }

  async function zurueckSpielen(k) {
    const a = regel()?.abstimmung?.[k]?.alt;
    if (!a) return;
    const namen = ["kp", "ki", "kd"].map(n => `${k}_${n}`);
    let ok = 0;
    for (let i = 0; i < 3; i++) if (await einstSetzen(namen[i], a[i])) ok++;
    if (ok === 3) toast(tr("Alte Reglerwerte sind wieder eingetragen."));
    await einstLaden();
    zeichnen();
  }

  return {
    async aufbauen(e) {
      el = e;
      await einstLaden();
      einstBinden(el, zeichnen);
      el.addEventListener("click", async ev => {
        const f = ev.target.closest("[data-fenster]");
        if (f) { fenster = Number(f.dataset.fenster); zeichnen(); return; }
        const s = ev.target.closest("[data-start]");
        if (s && !s.disabled) { s.disabled = true; await befehl({ befehl: "abstimmen", kessel: s.dataset.start }, { zustand409: tr("Die Selbstabstimmung geht nur in Bereit oder Aufheizen.") }); laden(); return; }
        if (ev.target.closest("[data-abbruch]")) { await befehl({ befehl: "abbruch" }); laden(); return; }
        if (ev.target.closest("[data-lern-auto]")) { lernSenden({ aktion: "auto", an: !lern.auto }); return; }
        const n = ev.target.closest("[data-lern]");
        if (n && !n.disabled) { n.disabled = true; await lernSenden({ aktion: n.dataset.lern, ...(n.dataset.kessel && { kessel: n.dataset.kessel }) }); return; }
        const z = ev.target.closest("[data-zurueck]");
        if (z && !z.disabled) { z.disabled = true; await zurueckSpielen(z.dataset.zurueck); }
      });
      await Promise.all([laden(), lernLaden()]);
      zeichnen();
      timer.push(abfrageTakt(laden, 500), abfrageTakt(einstLaden, 5000), abfrageTakt(lernLaden, 2000));
    },
    zustand() { /* gezeichnet wird mit jedem ROH (2 × je s) */ },
    abbauen() { timer.forEach(clearInterval); },
  };
}
