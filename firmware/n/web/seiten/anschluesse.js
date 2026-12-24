// Seite „Anschlüsse“ (Technik und Service › Anschlüsse): jeder Stecker der Platine und jeder Pin des Regelrechners mit Funktion,
// Signalart, Livewert und den Einstellungen, die dazu gehören (mit Sprung zur Einstellung). Die Tabelle wird nicht von Hand gepflegt:
// Sie kommt aus daten/handbuch.json (handbuch_bauen.py aus hardware/ersatzplatine/pins.md und der Platinendatei).
import { mbarText } from "../einheiten.js";
import { esc, setHTML, api } from "../app.js";
import { regelSeite, ersatzDa, regel, einstLaden, einstText, einstTitel, einstLink, einstFehlt, EINST, ohm, amp, grad, hilfe, ventilName, netzText } from "../regel.js";
import { hbDaten, md } from "../hb.js";
import { I, blatt } from "../ui.js";

const zahl = (v, nk = 0) => v == null ? "–" : Number(v).toLocaleString("de-DE", { maximumFractionDigits: nk }).replace("-", "−");
const an = v => v ? "an" : "aus";

/** Livewert je Signal des Regelrechners (aus /regel/roh und dem Zustand). Ohne Messung "–". */
const LIVE = {
  NTC1: (x, r) => `${ohm(x?.r_ntc_ohm?.[0])} · ${grad(r?.temperatur?.kaffee)}`, NTC2: (x, r) => `${ohm(x?.r_ntc_ohm?.[1])} · ${grad(r?.temperatur?.dampf)}`,
  NTC3: (x, r) => `${ohm(x?.r_ntc_ohm?.[2])} · ${grad(r?.temperatur?.ntc3)}`, NTC_PS1: (x, r) => `${ohm(x?.r_platine_ohm)} · ${grad(r?.temperatur?.platine)}`,
  DRUCK1: (x, r) => `${zahl(x?.druck_mv?.[0])} mV · ${r?.druck_mbar?.[0] != null ? mbarText(r.druck_mbar[0]) : "–"}`,
  DRUCK2: (x, r) => `${zahl(x?.druck_mv?.[1])} mV · ${r?.druck_mbar?.[1] != null ? mbarText(r.druck_mbar[1]) : "–"}`,
  DRUCK3: (x, r) => `${zahl(x?.druck_mv?.[2])} mV · ${r?.druck_mbar?.[2] != null ? mbarText(r.druck_mbar[2]) : "–"}`,
  SONDE1_ADC: x => x?.sonde_hub ? `Hub ${zahl(x.sonde_hub[0] / 100, 1)} %` : "–", SONDE2_ADC: x => x?.sonde_hub ? `Hub ${zahl(x.sonde_hub[1] / 100, 1)} %` : "–",
  LECK_ADC: x => x ? `roh ${x.leck_roh ?? "–"} · ${zahl(x.leck_promille)} ‰ vom Trockenwert` : "–",
  STROM_ACS724: (x, r) => `${amp(r?.strom_ma?.maschine)} gesamt${x?.strom_mitte_mv != null ? ` · Nullpunkt ${zahl(x.strom_mitte_mv)} mV` : ""}${r?.eingaenge && !r.eingaenge.strom ? " · unplausibel" : ""}`,
  NETZSCHALTER: (x, r) => `Netzschalter ${netzText(r).schalter}`, HR_RUECK: (x, r) => `Hauptrelais ${netzText(r).relais}`,
  HAUPTRELAIS: (x, r) => r?.netz ? (r.netz.hauptrelais_soll ? "an (K6 angesteuert)" : "aus") : "–",
  V5_SENS: (x, r) => r?.v5_mv != null ? `${zahl(r.v5_mv)} mV` : "–", FREI_5V: (x, r) => r?.frei_mv != null ? `${zahl(r.frei_mv)} mV` : "–",
  FLOW1: x => x ? `${zahl(x.fluss_impulse)} Impulse` : "–", WAAGE_DT: x => x?.waage_roh == null ? "–" : `roh ${zahl(x.waage_roh)}`,
  SCHALTER1: (x, r) => x ? `Rohpegel ${x.hebel_roh ? "hoch" : "niedrig"} · Hebel ${r?.eingaenge?.hebel ? "oben" : "unten"}` : "–",
  K1_PUMPE: (x, r) => an(r?.ausgaenge?.pumpe), K2_VENTIL_FUELL: (x, r) => an(r?.ausgaenge?.fuellventil), K3_VENTIL_EINLASS: (x, r) => `${ventilName()} ${an(r?.ausgaenge?.festwasser || r?.ausgaenge?.tankventil)}`,
  SSR_KAFFEE: (x, r) => an(r?.ausgaenge?.ssr_kaffee), SSR_DAMPF: (x, r) => an(r?.ausgaenge?.ssr_dampf),
  LEBENSZEICHEN: (x, r) => r?.eingaenge ? (r.eingaenge.freigabe ? "Freigabe 5V_FREI an" : "Freigabe aus") : "–",
  FUSE_F13: (x, r) => r?.eingaenge ? (r.eingaenge.fuse_ext ? "in Ordnung" : "Fehler") : "–", FUSE_F17: (x, r) => r?.eingaenge ? (r.eingaenge.fuse_licht ? "in Ordnung" : "Fehler") : "–",
};
/** Signalart in einem Wort, aus Richtung und Funktion von pins.md. */
function art(p) {
  const f = p.funktion.toLowerCase(), r = p.richtung.toLowerCase();
  if (r.includes("analog")) return "analog, Eingang";
  if (f.includes("uart") || f.includes("usart")) return "seriell (UART)";
  if (f.includes("swd")) return "Programmierschnittstelle";
  if (f.includes("tim")) return "Zähler/Timer";
  if (r.startsWith("ausgang")) return "digital, Ausgang";
  if (r.startsWith("eingang")) return "digital, Eingang";
  return "digital, " + r;
}
/** Die Einstellungen zu einem Stecker als Blatt: je Zeile Name und Wert, Antippen führt zur Einstellung (sonst ins Handbuch). */
function einstBlatt(titel, namen) {
  blatt(`<div class="blatt-kopf"><span class="blatt-platz"></span><span class="blatt-titel">${esc(titel)}</span><button data-b="zu" style="font-weight:600">Fertig</button></div>
    <div class="liste">${namen.map(n => { const e = EINST.map[n]; return `<a class="zeile tipp" data-b="zu" href="${einstLink(n) || `#/handbuch?e=einst-${n}`}"><span class="links"><span class="titel">${esc(einstTitel(n))}</span></span>
      <span class="r">${e?.wert != null ? esc(einstText(n, e.wert)) : "–"} ${I.chev}</span></a>`; }).join("")}</div>`);
}

export const info = "Jeder Anschluss der Platine mit seinem Livewert und den Einstellungen, die dazu gehören.";

export default function seite() { return regelSeite(innen, ersatzDa); }

function innen() {
  let el, d = null, roh = null, offen = false, wirdGeholt = false;
  const timer = [];

  const live = (sig, p) => (LIVE[sig] ? LIVE[sig](roh?.da ? roh : null, regel()) : "–");

  // Lange Livewerte (Rohwert, Promille, Hinweis) passen nicht neben den Pinnamen: dann unter die Zeile
  const lang = (sig, p) => String(live(sig, p)).length > 14 ? " gestapelt" : "";
  // Alles, was zum Stecker oder zu seinen Signalen einstellbar ist, in einer Zeile: Die Namen einzeln an jedem Pin wären eine Textwand
  const einstVon = (pins, dazu = []) => [...new Set([...dazu, ...pins.flatMap(p => p.einstellungen)])].filter(n => !einstFehlt(n));
  const einstZeile = (id, titel, namen) => !namen.length ? "" : `<div class="zeile tipp" data-einst-blatt="${esc(id)}" role="button" tabindex="0" aria-haspopup="dialog"><span class="links"><span class="titel">${esc(titel)}</span></span>
      <span class="r">${namen.length} ${I.chev}</span></div>`;
  const pinsVon = s => s.pole.flatMap(q => q.signale.map(x => d.pins.find(p => p.signal === x)).filter(Boolean));
  const ohneStecker = () => d.pins.filter(p => !p.stecker.length);
  function einstOeffnen(id) {
    const s = d.stecker.find(x => x.ref === id);
    if (s) einstBlatt(`${s.ref} · ${s.name}`, einstVon(pinsVon(s), s.einstellungen));
    else einstBlatt("Pins ohne Stecker", einstVon(ohneStecker()));
  }
  function pinZeile(p) {
    return `<div class="zeile${lang(p.signal, p)}" id="pin-${p.signal}"><span class="links"><span class="titel">${esc(p.signal)} ${hilfe("pin-" + p.signal, p.signal)}</span>
      <span class="sub">${esc(p.portpin)} (Pin ${esc(p.pin)}) · ${esc(art(p))}</span></span>
      <span class="r" style="color:var(--text)">${esc(live(p.signal, p))}</span></div>`;
  }

  function steckerKarte(s) {
    const pole = s.pole.map(q => {
      const sig = q.signale.map(x => d.pins.find(p => p.signal === x)).filter(Boolean);
      if (!sig.length) return `<div class="zeile"><span class="links"><span class="titel">Pol ${esc(q.pol)} · ${esc(q.netz || "frei")}</span><span class="sub">${esc(q.spannung)}</span></span></div>`;
      return sig.map(p => `<div class="zeile${lang(p.signal, p)}"><span class="links"><span class="titel">Pol ${esc(q.pol)} · ${esc(q.netz)} → ${esc(p.signal)}</span>
        <span class="sub">${esc(p.portpin)} (Pin ${esc(p.pin)}) · ${esc(art(p))}</span></span>
        <span class="r" style="color:var(--text)">${esc(live(p.signal, p))}</span></div>`).join("");
    }).join("");
    const eing = einstZeile(s.ref, "Einstellungen zu diesem Stecker", einstVon(pinsVon(s), s.einstellungen));
    return `<h2>${esc(s.ref)} · ${esc(s.name)} ${hilfe("stecker-" + s.ref, s.ref)}</h2><div class="liste">${pole}${eing}</div>`;
  }

  function zeichnen() {
    if (!el || !d) return;
    const intern = ohneStecker();
    const sk = d.stecker.slice().sort((a, b) => a.y - b.y || a.x - b.x);
    setHTML(el, `<div class="liste"><div class="zeile tipp" data-warum role="button" tabindex="0"><span class="links"><span class="titel">Warum die Anschlüsse fest sind</span>
        <span class="sub">und was stattdessen einstellbar ist</span></span><span class="r">${offen ? "−" : "+"}</span></div></div>
      ${offen ? `<div class="karte" style="margin-top:8px">${md(d.texte.fest)}</div>` : ""}
      <div class="zwei"><div><h2 style="margin-top:20px">Stecker, von oben nach unten</h2>${sk.map(steckerKarte).join("")}
      <div class="liste" style="margin-top:16px"><a class="zeile tipp" href="#/handbuch?s=platine"><span class="links"><span class="titel">Skizze der Platine</span><span class="sub">alle Stecker im Handbuch</span></span><span class="r">${I.chev}</span></a></div></div>
      <div><h2 style="margin-top:20px">Pins ohne Stecker (auf der Platine verdrahtet)</h2><div class="liste">${intern.map(pinZeile).join("")}${einstZeile("intern", "Einstellungen zu diesen Pins", einstVon(intern))}</div></div></div>`);
  }

  async function rohLaden() {
    if (wirdGeholt) return;
    wirdGeholt = true;
    try { roh = await api("/api/v1/regel/roh"); zeichnen(); } catch { /* bleibt */ } finally { wirdGeholt = false; }
  }

  return {
    async aufbauen(e) {
      el = e;
      e.innerHTML = `<p class="lesetext leise">Anschlüsse werden geladen …</p>`;
      try { [d] = await Promise.all([hbDaten(), einstLaden()]); } catch { e.innerHTML = `<div class="karte"><p class="lesetext">Die Anschlüsse ließen sich nicht laden.</p></div>`; return; }
      const tipp = ev => {
        const b = ev.target.closest("[data-einst-blatt]");
        if (b) { einstOeffnen(b.dataset.einstBlatt); return true; }
        if (ev.target.closest("[data-warum]")) { offen = !offen; zeichnen(); return true; }
        return false;
      };
      e.addEventListener("click", tipp);
      e.addEventListener("keydown", ev => { if ((ev.key === "Enter" || ev.key === " ") && tipp(ev)) ev.preventDefault(); });
      await rohLaden();
      zeichnen();
      timer.push(setInterval(rohLaden, 500), setInterval(einstLaden, 8000));
    },
    zustand() { zeichnen(); },
    abbauen() { timer.forEach(clearInterval); },
  };
}
