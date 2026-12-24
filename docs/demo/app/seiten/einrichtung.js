// Seite „Einrichtung“ (Technik und Service › Einrichtung, nur Ersatzplatine; solange offen als Banner auf Maschine): Assistent durch die 10 Schritte der Inbetriebnahme.
// Je Schritt Handlungsanweisung, Start, Bestätigungen, Live-Rohwerte (2 × je s) und das Ergebnis aus den Ereignissen.
import { gradText, mbarText, istPsi, pZurueck } from "../einheiten.js";
import { esc, setHTML, api, toast } from "../app.js";
import { info } from "../ui.js";
import { regelSeite, ersatzDa, regel, schrittNr, zustandNr, befehl, einstLaden, EINST, SCHRITT, ohm, amp, grad, ereignisText, hilfe, ventilName, netzText } from "../regel.js";

// Je Schritt: kurz = der eine Satz, was zu tun ist (sichtbar); warnung = was vor dem Schritt schützt (sichtbar);
// text = die ganze Anleitung, hinter dem ⓘ am Titel (Konzept §2 Grundsatz 6).
const SCHRITTE = [
  { nr: 1, kurz: "Netzschalter aus und wieder ein, dann Hebel unten und oben bestätigen.", text: ["Netzschalter der Maschine aus: unten steht „Netzschalter aus“ und „Hauptrelais offen“.",
      "Netzschalter ein: unten steht „Netzschalter ein“, das Hauptrelais zieht an und meldet „zu“.",
      "Mit Lecksensor (Einstellung „Lecksensor“ an): „Lecksensor ist trocken“ bestätigen, solange darunter nichts nass ist.",
      "Hebel unten lassen und „Hebel ist jetzt unten“ bestätigen.",
      "Hebel hoch und „Hebel ist jetzt oben“ bestätigen. Damit endet der Schritt, Hebel danach wieder runter."],
    knoepfe: [["Lecksensor ist trocken", 3], ["Hebel ist jetzt unten", 1], ["Hebel ist jetzt oben", 2]], roh: "anschluss" },
  { nr: 2, kurz: "Nichts tun, die Maschine muss ganz kalt sein.", text: "Nichts tun. Die Maschine muss vollständig auf Raumtemperatur abgekühlt sein, und der Schritt läuft nur in den ersten 5 Minuten nach dem Einstecken. Der Netzschalter allein genügt nicht, die Platine bleibt am Netz. Hat die Maschine zuvor geheizt: Netzstecker ziehen, abkühlen lassen, einstecken und wiederholen.", roh: "kalt" },
  { nr: 3, kurz: "Dampfhahn ganz öffnen, dann bestätigen.", warnung: "Tuch darunter, der Dampf kommt aus dem Rohr: Gesicht und Hände weg.",
    text: "Dampfhahn ganz öffnen (Tuch darunter, der Dampf kommt aus dem Rohr, Gesicht und Hände weg), dann „Dampfhahn ist offen“ bestätigen. Der Schritt dauert bis zu 20 Minuten.",
    knoepfe: [["Dampfhahn ist offen", 1, [0]]], roh: "kessel" },
  { nr: 4, kurz: "Dampfhahn schließen und bestätigen, später den Manometerwert eingeben.", text: "Dampfhahn schließen und „Dampfhahn ist zu“ bestätigen. Die Maschine heizt den Dampfkessel auf 120 °C. Steht er 30 s im Band, den Kesseldruck vom Manometer in mbar eingeben.",
    knoepfe: [["Dampfhahn ist zu", 1, [0]]], mbar: true, roh: "kessel" },
  { nr: 5, kurz: "Nichts tun, der Dampfkessel füllt sich.", text: () => `Nichts tun. Der Dampfkessel füllt über das ${ventilName()} und das Füllventil, bis die Sonde nass meldet. Netzschalter muss ein sein.`, roh: "sonde" },
  { nr: 6, kurz: "Hebel hoch, bis das Wasser luftfrei läuft, dann runter und bestätigen.", text: () => `Hebel hoch, bis das Wasser gleichmäßig und ohne Luft aus der Gruppe läuft (Pumpe und ${ventilName()}). Hebel runter, dann bestätigen.`,
    knoepfe: [["Wasser kommt luftfrei", 1]], roh: "sonde" },
  { nr: 7, kurz: "Start drücken, die Maschine misst die Heizströme.", warnung: "Vorher den Netzstecker ziehen (der Netzschalter allein trennt die Platine nicht) und die SSR-Stecker anstecken: SSR KAFFEE braun an A1+, schwarz an A2−; SSR DAMPF weiß an A1+, schwarz an A2−. Dann einstecken, Netzschalter ein und den Schritt starten.",
    text: "Die Maschine schaltet jede Heizung 10 s allein und misst den Stromsprung.", roh: "strom" },
  { nr: 8, kurz: "Nichts tun, beide Kessel heizen auf.", text: "Nichts tun. Beide Kessel heizen aus kaltem Zustand, die Maschine lernt die Aufheizraten. Startet nicht, wenn der Kaffeekessel schon über 38 °C hat.", roh: "kessel" },
  { nr: 9, kurz: "Nichts tun, Hebel unten lassen.", text: "Nichts tun, Hebel unten lassen. Die Maschine stimmt den Regler jedes Kessels ab. Ein Bezug oder Standby bricht den Schritt ab.", roh: "kessel" },
  { nr: 10, kurz: "Abschließen nimmt die Maschine in Betrieb.", text: "Abschließen speichert alles und nimmt die Maschine in Betrieb. Danach heizt sie auf und ist bald bereit.", roh: "" },
];

// Was gerade passiert, je Schritt und Phase (Phase aus GET /regel/roh, es_phase)
const LAGE = {
  3: ["Wartet auf die Bestätigung: Dampfhahn öffnen.", "Der Dampfkessel füllt und heizt, die Maschine wartet auf das Siedeplateau …"],
  4: ["Wartet auf die Bestätigung: Dampfhahn schließen.", "Dampfkessel heizt auf 120 °C …", "Dampfkessel steht im Band, die Maschine hält ihn noch 30 s …", "Bitte jetzt den Manometerwert eingeben."],
  7: ["Ruhestrom wird gemessen …", "Der Kaffeekessel heizt allein, sein Strom wird gemessen …", "Kurze Pause …", "Der Dampfkessel heizt allein, sein Strom wird gemessen …"],
  8: ["Prüft, ob beide Kessel kalt sind …", "Beide Kessel heizen, die Aufheizraten werden gemessen …"],
  9: ["Startet die Abstimmung des Kaffeekessels …", "Der Kaffeekessel wird abgestimmt …", "Der Dampfkessel wird abgestimmt …"],
};

function ergebnisText(nr, x) {
  const { b, c } = x;
  if (b === 0) {
    switch (nr) {
      case 1: return `Gelungen, Hebel oben ist ${c === 2 ? "hoch" : "niedrig"}`;
      case 2: return `Gelungen, Fühler ${ohm(c)} bei 25 °C`;
      case 3: return `Gelungen, B-Wert ${c}`;
      case 4: return `Gelungen, Abweichung ${mbarText(c)}`;
      case 6: return `Gelungen nach ${c} s`;
      case 7: return `Gelungen, zusammen ${amp(c)}`;
      case 8: return `Gelungen, ${(c / 1000).toLocaleString("de-DE", { maximumFractionDigits: 2 })} °C/s`;
      default: return "Gelungen";
    }
  }
  switch (nr) {
    case 1: return "Nicht gelungen: Pegel oben und unten gleich, Mikroschalter oder Verdrahtung prüfen";
    case 2: return c < 0 ? `Mehrdeutig (${-c} Kandidaten), der nächste Schritt entscheidet` : "Nicht gelungen";
    case 3: return b === 4 ? "Nicht gelungen: Wert unplausibel" : "Nicht gelungen: kein Siedeplateau, Dampfhahn offen?";
    case 4: return "Nicht gelungen: Kennlinie verworfen, zurück zu „Siedepunkt messen“";
    case 7: return c === 0 ? "Nicht gelungen: Gesamtstrom nicht plausibel (Stromsensor U14)" : c === 1 ? "Nicht gelungen: Kaffeekessel schon warm" : "Nicht gelungen: Dampfkessel schon warm";
    case 8: return "Nicht gelungen: Kessel schon warm oder Zeit überschritten";
    default: return "Nicht gelungen";
  }
}

export default function seite() { return regelSeite(innen, ersatzDa); }

function innen() {
  let el, wahl = null, ereignisse = [], roh = null, gestartet = {}, mbar = "";
  const timer = [];

  const ergebnis = nr => { for (let i = ereignisse.length - 1; i >= 0; i--) { const x = ereignisse[i]; if (x.art === 6 && x.a === nr) return x; } return null; };
  const aktiv = () => schrittNr();
  const phase = () => (roh?.da && roh.es_phase != null ? roh.es_phase : null);
  function gespeichert(nr) {
    const e = EINST.map;
    if (nr === 1) return e.hebel_oben_pegel?.wert > 0;
    if (nr === 4) return !!e.kennlinie_belegt?.wert;
    if (nr === 7) return e.i_heiz_kaffee_ma?.wert > 0 && e.i_heiz_dampf_ma?.wert > 0;
    return false;
  }
  function sub(s) {
    if (aktiv() === s.nr) return "läuft";
    const x = ergebnis(s.nr);
    if (x) return ergebnisText(s.nr, x);
    return gespeichert(s.nr) ? "gespeichert" : "";
  }
  function auswahl() {
    if (wahl) return wahl;
    if (aktiv()) return aktiv();
    for (const s of SCHRITTE) { const x = ergebnis(s.nr); if (!(x && x.b === 0) && !gespeichert(s.nr)) return s.nr; }
    return 10;
  }

  function rohWerte(art) {
    const r = regel();
    const t = r?.temperatur || {};
    const w = [];
    const rz = roh?.da ? roh : null;
    const k = (n, v) => w.push([n, v]);
    const sonden = `${r?.sonden?.kessel ?? "–"}`;
    if (art === "anschluss") {
      const nz = netzText(r);
      k("Netzschalter", nz.schalter); k("Hauptrelais", nz.relais);
      k("Hebel-Eingang", r?.eingaenge ? (r.eingaenge.hebel ? "1" : "0") : "–");
      if (rz?.hebel_roh != null) k("Hebel roh", rz.hebel_roh ? "hoch" : "niedrig");
      if (rz?.leck_roh != null) k("Lecksensor roh", String(rz.leck_roh));
      if (rz) { k("Kaffeefühler", ohm(rz.r_ntc_ohm[0])); k("Dampffühler", ohm(rz.r_ntc_ohm[1])); k("Fühler 3", ohm(rz.r_ntc_ohm[2])); }
      k("Sonde Kessel", sonden); k("Sonde Tank", r?.sonden?.tank ?? "–"); k("Lecksensor", r?.sonden?.leck ?? "–");
      if (rz && rz.leck_roh == null) k("Lecksensor", `${rz.leck_promille} ‰ vom Trockenwert`);
      k("Gesamtstrom", amp(r?.strom_ma?.maschine));
    } else if (art === "kalt") {
      if (rz) { k("Kaffeefühler", ohm(rz.r_ntc_ohm[0])); k("Dampffühler", ohm(rz.r_ntc_ohm[1])); k("Platinenfühler", ohm(rz.r_platine_ohm)); }
      k("Platine", grad(t.platine));
    } else if (art === "kessel") {
      k("Kaffeekessel", grad(t.kaffee)); k("Dampfkessel", grad(t.dampf)); k("Platine", grad(t.platine));
      k("Heizung", `${r?.stell_prozent?.kaffee ?? 0} % / ${r?.stell_prozent?.dampf ?? 0} %`);
      const p = r?.druck_mbar?.[0]; if (p != null) k("Druck 1", mbarText(p));
    } else if (art === "sonde") {
      k("Sonde Kessel", sonden); k("Sonde Tank", r?.sonden?.tank ?? "–");
      if (rz?.sonde_hub) k("Hub Kessel", rz.sonde_hub[0] == null ? "–" : `${(rz.sonde_hub[0] / 100).toLocaleString("de-DE")} %`);
      k("Dampfkessel", grad(t.dampf));
    } else if (art === "strom") {
      k("Gesamtstrom", amp(r?.strom_ma?.maschine));
      if (rz) k("Nullpunkt Stromsensor", `${rz.strom_mitte_mv} mV`);
      k("Kaffeekessel", grad(t.kaffee)); k("Dampfkessel", grad(t.dampf));
    }
    if (!w.length) return "";
    return `<div class="rohgitter">${w.map(([n, v]) => `<div><span class="leise">${esc(n)}</span><b>${esc(v)}</b></div>`).join("")}</div>`;
  }

  function detail() {
    const s = SCHRITTE.find(x => x.nr === auswahl());
    const laeuft = aktiv() === s.nr;
    const sonst = aktiv() && !laeuft;
    const x = ergebnis(s.nr);
    const nochNeu = gestartet[s.nr] != null && x && x.nr <= gestartet[s.nr];
    const ph = laeuft ? phase() : null;
    const knoepfe = (s.knoepfe || []).filter(([, v, p]) => !(s.nr === 1 && v === 3 && !EINST.map.leck_an?.wert) && (ph == null || !p || p.includes(ph))).map(([t, v]) => `<button class="knopf klein haupt" data-eingabe="${v}">${esc(t)}</button>`).join("");
    const mb = s.mbar ? `<div class="eingabe-reihe" style="margin-top:12px"><input type="number" inputmode="${istPsi() ? "decimal" : "numeric"}" class="zahlfeld" style="width:120px" data-mbar placeholder="${istPsi() ? "psi" : "mbar"}" value="${esc(mbar)}" aria-label="Manometer in ${istPsi() ? "psi" : "mbar"}"><span class="einheit-text">${istPsi() ? "psi" : "mbar"}</span>
      <button class="knopf klein" data-mbar-senden>Manometerwert übernehmen</button></div>` : "";
    const anleitung = Array.isArray(s.text) ? s.text.map((t, i) => `${i + 1}. ${t}`).join("\n") : typeof s.text === "function" ? s.text() : s.text;
    return `<div class="karte">
      <p class="kartentitel">${s.nr} · ${esc(SCHRITT[s.nr])} ${hilfe("schritt-" + s.nr, SCHRITT[s.nr])}${info(anleitung, SCHRITT[s.nr])}</p>
      ${s.warnung ? `<div class="karte hinweiskarte" style="background:var(--flaeche2);margin:12px 0"><p class="lesetext warnsaetze" style="margin:0"><b>Zuerst:</b> ${esc(s.warnung)}</p></div>` : ""}
      <p class="lesetext">${esc(s.kurz)}</p>
      ${laeuft ? `<p class="kartenunter" style="margin:0 0 4px">${esc(LAGE[s.nr]?.[ph] || "läuft …")}</p>` : x && !nochNeu ? `<p class="lesetext ${x.b === 0 ? "zielf" : "kupfer"}" style="margin:0 0 4px">${esc(ergebnisText(s.nr, x))}</p>` : ""}
      ${rohWerte(s.roh)}
      <div class="knopfreihe">
        ${laeuft ? knoepfe : ""}
        ${laeuft ? `<button class="knopf klein gefahr" data-abbruch>Abbrechen</button>`
          : `<button class="knopf haupt" style="width:100%" data-start="${s.nr}" ${sonst ? "disabled" : ""}>${s.nr === 10 ? "Einrichtung abschließen" : x ? "Wiederholen" : "Start"}</button>`}
      </div>
      ${s.nr === 1 ? ereignisseAnschluss() : ""}
      ${laeuft && (ph == null || ph === 3) ? mb : ""}
    </div>`;
  }
  function ereignisseAnschluss() {
    const l = ereignisse.filter(x => x.art === 8).slice(-3).reverse();
    return l.length ? `<div class="liste" style="margin-top:12px">${l.map(x => `<div class="zeile"><span class="links"><span class="titel">${esc(ereignisText(x))}</span></span></div>`).join("")}</div>` : "";
  }

  function zeichnen() {
    if (!el) return;
    if (el.contains(document.activeElement) && document.activeElement.matches?.("input")) return;
    const r = regel();
    const offen = r?.flags?.einrichtung_offen;
    const kopf = zustandNr() === 2 ? "Die Maschine heizt erst nach der Einrichtung." : offen ? "Nicht abgeschlossen" : "Abgeschlossen";
    const sel = auswahl();
    setHTML(el, gradText(`<p class="unter-titel">${esc(kopf)}</p><div class="zwei"><div>${detail()}</div>
      <div><div class="liste">${SCHRITTE.map(s => { const u = sub(s); return `<div class="zeile tipp${s.nr === sel ? " gewaehlt" : ""}" data-wahl="${s.nr}" role="button" tabindex="0">
        <span class="links"><span class="titel">${s.nr} · ${esc(SCHRITT[s.nr])}</span>${u ? `<span class="sub">${esc(u)}</span>` : ""}</span>
        <span class="r">${aktiv() === s.nr ? '<span class="dreh" aria-label="läuft"></span>' : ""}</span></div>`; }).join("")}</div></div></div>`));
  }

  async function ereignisLaden() { try { ereignisse = (await api("/api/v1/regel/ereignisse")).ereignisse || []; zeichnen(); } catch { /* bleibt */ } }
  async function rohLaden() { try { roh = await api("/api/v1/regel/roh"); zeichnen(); } catch { /* bleibt */ } }

  return {
    async aufbauen(e) {
      el = e;
      el.addEventListener("click", async ev => {
        const wz = ev.target.closest("[data-wahl]");
        if (wz) { wahl = Number(wz.dataset.wahl); zeichnen(); return; }
        const st = ev.target.closest("[data-start]");
        if (st && !st.disabled) {
          const nr = Number(st.dataset.start);
          gestartet[nr] = ereignisse.length ? ereignisse[ereignisse.length - 1].nr : 0;
          const r = await befehl({ befehl: "einrichtung", schritt: nr });
          if (r) wahl = nr;
          ereignisLaden();
          return;
        }
        const ein = ev.target.closest("[data-eingabe]");
        if (ein && !ein.disabled) { ein.disabled = true; await befehl({ befehl: "eingabe", wert: Number(ein.dataset.eingabe) }); ereignisLaden(); zeichnen(); return; }
        if (ev.target.closest("[data-mbar-senden]")) {
          const v = istPsi() ? Math.round(pZurueck(parseFloat(mbar.replace(",", "."))) * 1000) : parseInt(mbar, 10);
          if (!(v >= 100)) { toast(istPsi() ? "Bitte den Druck in psi eingeben, z. B. 14,5." : "Bitte den Druck in mbar eingeben, z. B. 1000.", true); return; }
          const r = await befehl({ befehl: "eingabe", wert: v }, { zustand409: "Noch nicht. Erst wenn der Dampfkessel 30 s bei 120 °C steht, den Manometerwert eingeben." });
          if (r) mbar = "";
          ereignisLaden(); zeichnen();
          return;
        }
        if (ev.target.closest("[data-abbruch]")) { await befehl({ befehl: "abbruch" }); ereignisLaden(); }
      });
      el.addEventListener("input", ev => { if (ev.target.matches("[data-mbar]")) mbar = ev.target.value; });
      el.addEventListener("keydown", ev => {
        const wz = ev.target.closest?.("[data-wahl]");
        if (wz && (ev.key === "Enter" || ev.key === " ")) { ev.preventDefault(); wahl = Number(wz.dataset.wahl); zeichnen(); }
      });
      zeichnen();
      await Promise.all([einstLaden(), ereignisLaden(), rohLaden()]);
      zeichnen();
      timer.push(setInterval(rohLaden, 500), setInterval(ereignisLaden, 2000), setInterval(einstLaden, 10000));
    },
    zustand() { zeichnen(); },
    abbauen() { timer.forEach(clearInterval); },
  };
}
