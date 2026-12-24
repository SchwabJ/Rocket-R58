// Seite „Inbetriebnahme“ (Technik und Service, nur Ersatzplatine): Ausgänge einzeln im Service-Betrieb schalten, Livewerte mit Ampel,
// Ergebnisprotokoll als Textdatei.
// Eine Ampel gibt es nur für Werte mit Quelle in den Projektunterlagen; alles andere wird nur angezeigt.
// Quellen: Strom bei offenem Hauptrelais 0,3 A (F17) und 5V_FREI über 4,5 V mit Lebenszeichen;
// Platine 75 °C / 80 °C: Handbuch F16. Die Einschaltdauer je Prüfung (5 s) ist die des Assistenten, die Wächter im Regelrechner begrenzen jeden Ausgang auf 30 s.
import { gradText } from "../einheiten.js";
import { esc, setHTML, api, toast } from "../app.js";
import { I, mitInfo, kopfInfo } from "../ui.js";
import { regelSeite, ersatzDa, regel, zustandNr, befehl, leseZeile, einstLaden, EINST, amp, grad, ohm, ZUSTAND, netzText, ventilName } from "../regel.js";

const h2 = t => `<h2>${esc(t)}</h2>`;
const z = (v, nk = 0) => v == null ? "–" : Number(v).toLocaleString("de-DE", { minimumFractionDigits: nk, maximumFractionDigits: nk }).replace("-", "−");
const AMPEL = { gruen: ["var(--ziel)", "in Ordnung"], rot: ["var(--rot)", "außerhalb"], gelb: ["var(--kupfer)", "Achtung"], aus: ["var(--leise)", "nur Anzeige"] };
const punkt = a => `<span aria-label="${AMPEL[a][1]}" title="${AMPEL[a][1]}" style="display:inline-block;width:10px;height:10px;border-radius:50%;background:${AMPEL[a][0]};margin-right:8px"></span>`;
const PRUEF_S = 5;

const ausgaenge = () => [
  // Unterzeile: die Voraussetzung in Kürze (schützt vor Trockenlauf und leerem Kessel)
  { id: "pumpe", titel: "Pumpe (K1)", sub: "Kaffeekessel muss Wasser haben (Schritt 6)", last: "relais" },
  { id: "fuellventil", titel: "Füllventil (K2)", sub: "Wasserquelle muss offen sein", last: "relais" },
  EINST.map.wasserquelle?.wert === 1 ? { id: "tankventil", titel: "Tankventil (K3)", sub: "Einlass vom Tank", last: "relais" } : { id: "festwasser", titel: "Festwasserventil (K3)", sub: "Wasserhahn muss offen sein", last: "relais" },
  { id: "ssr_kaffee", titel: "Heizung Kaffeekessel (SSR)", sub: "Nur mit vollem, entlüftetem Kessel", last: "heizung" },
  { id: "ssr_dampf", titel: "Heizung Dampfkessel (SSR)", sub: "Nur mit gefülltem Dampfkessel (Sonde nass)", last: "heizung" },
];

export const info = "Ausgänge einzeln prüfen, Messwerte ansehen, Ergebnis mitschreiben.";
// Livewerte: Grenzen in Kürze an der Zeile, die Quellen hinter dem ⓘ der Überschrift
const LIVE_INFO = "Grün oder rot gibt es nur bei Werten mit Quelle in den Projektunterlagen. Grau heißt: nur Anzeige, ohne Wertung.\n"
  + "Quellen: Strom bei offenem Hauptrelais höchstens 0,3 A (sonst F17) und 5V_FREI mit Lebenszeichen über 4,5 V; Platine ab 75 °C Meldung, ab 80 °C alles aus aus dem Handbuch (F16).\n"
  + "Für den Strom bei geschlossenem Hauptrelais und die Sensorversorgung nennen die Unterlagen keine Grenze, für den Nullpunkt des Stromsensors (0,6 × V5 / 2) keine Toleranz.";

export default function seite() { return regelSeite(innen, ersatzDa); }

function innen() {
  let el, diag = null;
  const timer = [];
  const log = [];                 // { zeit, text }
  const msg = {};                 // id → { basis, max, delta, ergebnis }
  let aktiv = null;               // { id, bis }
  let kesselVoll = false;         // Bestätigung: Kaffeekessel entlüftet und voll
  let vorlage = false;            // Lastenfrei / Lampe entfernt bestätigt

  const jetzt = () => new Date().toLocaleString("de-DE");
  const eintrag = text => { log.push({ zeit: jetzt(), text }); };
  const strom = () => regel()?.strom_ma?.maschine;

  // ---- Livewerte mit Ampel (Quelle nur wo vorhanden)
  function werte() {
    const r = regel(); if (!r) return [];
    const zn = zustandNr();
    const offen = r.netz && r.netz.hauptrelais_ist === false;
    const l = [];
    l.push(["Zustand", ZUSTAND[zn] || "–", "", "aus"]);
    const nt = netzText(r);
    l.push(["Netzschalter", nt.schalter, "", "aus"], ["Hauptrelais K6", nt.relais, "", "aus"]);
    l.push(["Gesamtstrom", amp(strom()), offen ? "höchstens 0,3 A, sonst F17" : "",
      offen && strom() != null ? (strom() <= 300 ? "gruen" : "rot") : "aus"]);
    const mitLebenszeichen = r.verbunden && zn != null && zn >= 2;
    l.push(["Freigabe 5V_FREI", r.frei_mv == null ? "–" : `${z(r.frei_mv)} mV`, "mit Lebenszeichen über 4,5 V", mitLebenszeichen && r.frei_mv != null ? (r.frei_mv > 4500 ? "gruen" : "rot") : "aus"]);
    l.push(["Sensorversorgung 5 V", r.v5_mv == null ? "–" : `${z(r.v5_mv)} mV`, "", "aus"]);
    const n = diag?.nullpunkt;
    l.push(["Nullpunkt Stromsensor", n?.aktuell_mv == null ? "–" : `${z(n.aktuell_mv)} mV`, n?.soll_mv != null ? `Soll ${z(n.soll_mv)} mV${n.aktuell_mv != null ? ` · Abweichung ${z(n.aktuell_mv - n.soll_mv)} mV` : ""}` : "", "aus"]);
    const p = r.temperatur?.platine;
    l.push(["Platine", grad(p), "ab 75 °C Meldung, ab 80 °C alles aus", p == null ? "aus" : p >= 80 ? "rot" : p >= 75 ? "gelb" : "gruen"]);
    l.push(["Fühler Kaffeekessel", grad(r.temperatur?.kaffee), "", "aus"], ["Fühler Dampfkessel", grad(r.temperatur?.dampf), "", "aus"]);
    l.push(["Sonde Dampfkessel", r.sonden?.kessel ?? "–", "nass heißt gefüllt", "aus"], ["Lecksensor", r.sonden?.leck ?? "–", "", "aus"]);
    return l;
  }
  function liste() {
    return `<div class="liste">${werte().map(([t, w, s, a]) => `<div class="zeile"><span class="links"><span class="titel">${punkt(a)}${esc(t)}</span>${s ? `<span class="sub">${esc(s)}</span>` : ""}</span><span class="r">${esc(w)}</span></div>`).join("")}</div>`;
  }

  // ---- Ausgänge
  function sperrGrund(a) {
    const r = regel();
    if (zustandNr() !== 11) return "Erst den Service-Betrieb einschalten.";
    if (r?.fehler?.some(f => f.aktiv && f.verriegelt)) return "Ein Fehler ist offen: erst quittieren.";
    if (a.last === "heizung") {
      if (r?.sonden?.kessel !== "nass") return "Dampfkessel nicht gefüllt (Sonde nicht nass).";
      if (!kesselVoll) return "Erst bestätigen: Kessel voll und entlüftet.";
      if (!r?.flags || r.flags.kennlinie === false) return "Ohne Fühlerkennlinie heizt die Maschine nicht (Einrichtung).";
    }
    if (!vorlage) return "Erst die Sicherheitshinweise bestätigen.";
    return "";
  }
  function ausgangZeilen() {
    const aus = regel()?.ausgaenge || {};
    return ausgaenge().map(a => {
      const g = sperrGrund(a), an = !!aus[a.id], m = msg[a.id] || {};
      const lauf = aktiv?.id === a.id;
      const ergebnis = m.delta != null ? `Strom +${amp(m.delta)} gegenüber vorher${a.last === "heizung" && diag?.heizleistung?.[a.id === "ssr_kaffee" ? "kaffee" : "dampf"]?.soll_ma ? ` (gelernter Heizstrom ${amp(diag.heizleistung[a.id === "ssr_kaffee" ? "kaffee" : "dampf"].soll_ma)})` : ""}` : "noch nicht geprüft";
      const knoepfe = lauf || an ? `<button class="knopf klein" data-aus="${a.id}">Aus</button>`
        : `<button class="knopf klein haupt" data-an="${a.id}" ${g ? "disabled" : ""}><span class="nw">${PRUEF_S} s</span> einschalten</button>`;
      const urteil = m.delta != null && !lauf && !an ? `<div class="knopfreihe" style="margin:0 16px 8px"><button class="knopf klein" data-ok="${a.id}">Funktion in Ordnung</button><button class="knopf klein" data-abw="${a.id}">Abweichung</button>${m.ergebnis ? `<span class="leise" style="align-self:center">${esc(m.ergebnis)}</span>` : ""}</div>` : "";
      // Fehlt nur der Service-Betrieb, steht das einmal über der Liste statt in jeder Zeile
      const grund = zustandNr() === 11 ? g : null;
      return `<div class="zeile gestapelt"><span class="links"><span class="titel">${esc(a.titel)}${an ? " – an" : ""}</span>${grund || a.sub ? `<span class="sub">${esc(grund || a.sub)}</span>` : ""}<span class="sub">${esc(ergebnis)}</span></span><span class="r">${knoepfe}</span></div>${urteil}`;
    }).join("");
  }

  // Sicherheit: die drei Sätze, die vor dem Schalten schützen, bleiben sichtbar (Konzept §2: nichts Sicherheitsrelevantes
  // verstecken); was nur erklärt, steht hinter dem ⓘ am Titel
  const hinweisBlock = () => `<div class="karte"><p class="kartentitel">${mitInfo("Sicherheit", "Hier wird geschaltet: Pumpe, Ventile und, nur mit gefülltem Kessel, die Heizungen. Der Service-Betrieb geht nur im Standby.\nWährend einer Prüfung bleiben die Wächter im Regelrechner aktiv, jeder Ausgang läuft dort höchstens 30 s.")}</p>
    <ul class="lesetext warnsaetze" style="margin:8px 0 0;padding-left:20px">
      <li>An 230 V nur mit gezogenem Netzstecker arbeiten, der Netzschalter trennt die Platine nicht.</li>
      <li>Vorschaltlampe noch in der Zuleitung: nichts schalten, nur ansehen.</li>
      <li>Abbrechen geht immer: „Aus“ drücken oder Netzstecker ziehen.</li></ul>
    <div class="liste" style="margin-top:12px"><div class="zeile"><span class="links"><span class="titel">Ich habe die Hinweise gelesen</span><span class="sub">Vorschaltlampe entfernt oder Ausgänge sind unkritisch</span></span><span class="r"><button class="schalter ${vorlage ? "an" : ""}" role="switch" aria-checked="${vorlage}" aria-label="Hinweise bestätigt" data-vorlage></button></span></div>
    <div class="zeile"><span class="links"><span class="titel">Kaffeekessel ist voll und entlüftet</span><span class="sub">Schritt 6, nötig für die Heizungen</span></span><span class="r"><button class="schalter ${kesselVoll ? "an" : ""}" role="switch" aria-checked="${kesselVoll}" aria-label="Kessel voll" data-voll></button></span></div></div></div>`;

  function service() {
    const zn = zustandNr(), s = zn === 11;
    const sub = s ? "an – Ausgänge einzeln schaltbar" : zn === 3 ? "aus (Standby, bereit)" : `aus (${ZUSTAND[zn] || "–"}; nur im Standby möglich)`;
    return `<div class="liste"><div class="zeile"><span class="links"><span class="titel">Service-Betrieb</span><span class="sub">${esc(sub)}</span></span>
      <span class="r"><button class="schalter ${s ? "an" : ""}" role="switch" aria-checked="${s}" aria-label="Service-Betrieb" data-service="${!s}" ${s || zn === 3 ? "" : "disabled"}></button></span></div></div>`;
  }
  function protokoll() {
    return `<div class="liste">${log.length ? log.slice().reverse().map(x => `<div class="zeile"><span class="links"><span class="titel">${esc(gradText(x.text))}</span><span class="sub">${esc(x.zeit)}</span></span></div>`).join("")
      : `<div class="zeile"><span class="titel leise">noch nichts protokolliert</span></div>`}</div>
      <div class="knopfreihe"><button class="knopf klein haupt" data-laden ${log.length ? "" : "disabled"}>Als Textdatei laden</button><button class="knopf klein" data-leeren ${log.length ? "" : "disabled"}>Leeren</button></div>`;
  }
  const verweise = () => `<div class="liste"><a class="zeile tipp" href="#/einrichtung"><span class="links"><span class="titel">Einrichtung</span><span class="sub">Schritte 1 bis 9: Anschlüsse, Fühler, Heizströme</span></span><span class="r">${I.chev}</span></a>
    <a class="zeile tipp" href="#/anschluesse"><span class="links"><span class="titel">Anschlüsse</span><span class="sub">Stecker und Pins mit Livewerten</span></span><span class="r">${I.chev}</span></a>
    <a class="zeile tipp" href="#/diagnose"><span class="links"><span class="titel">Diagnose</span><span class="sub">Schaltspiele, Heizstrom, Nullpunkt</span></span><span class="r">${I.chev}</span></a>
    <a class="zeile tipp" href="#/handbuch?e=schritt-1"><span class="links"><span class="titel">Handbuch</span><span class="sub">Einrichtungsschritte</span></span><span class="r">${I.chev}</span></a></div>`;

  function zeichnen() {
    if (!el) return;
    setHTML(el, gradText(`<div class="zwei"><div>
      ${hinweisBlock()}${h2("Service-Betrieb")}${service()}${h2("Ausgänge")}${zustandNr() !== 11 ? `<p class="liste-wert" style="margin:0 16px 8px">Erst oben den Service-Betrieb einschalten</p>` : ""}<div class="liste">${ausgangZeilen()}</div>
      ${h2("Weiter")}${verweise()}
      </div><div>
      ${kopfInfo("Livewerte", LIVE_INFO)}${liste()}
      ${h2("Ergebnisprotokoll")}${protokoll()}
      </div></div>`));
  }

  // ---- Ablauf
  async function einschalten(id) {
    const a = ausgaenge().find(x => x.id === id);
    if (!a || sperrGrund(a)) return;
    msg[id] = { basis: strom(), max: strom(), delta: null, ergebnis: "" };
    const r = await befehl({ befehl: "ausgang", ausgang: id, an: true }, { zustand409: "Erst den Service-Betrieb einschalten." });
    if (!r) { delete msg[id]; return; }
    aktiv = { id, bis: Date.now() + PRUEF_S * 1000 };
    eintrag(`${a.titel}: eingeschaltet, Strom vorher ${amp(msg[id].basis)}`);
    zeichnen();
  }
  async function ausschalten(id, grund) {
    await befehl({ befehl: "ausgang", ausgang: id, an: false });
    const m = msg[id], a = ausgaenge().find(x => x.id === id);
    if (m) { m.delta = Math.max(0, (m.max ?? 0) - (m.basis ?? 0)); eintrag(`${a?.titel || id}: ${grund}, höchster Strom ${amp(m.max)}, Anstieg ${amp(m.delta)}`); }
    if (aktiv?.id === id) aktiv = null;
    zeichnen();
  }
  function tick() {
    if (aktiv) {
      const m = msg[aktiv.id], s = strom();
      if (m && s != null && s > (m.max ?? 0)) m.max = s;
      if (Date.now() >= aktiv.bis) ausschalten(aktiv.id, `nach ${PRUEF_S} s ausgeschaltet`);
    }
    zeichnen();
  }
  function textdatei() {
    const r = regel();
    const k = [`Inbetriebnahme Ersatzplatine, ${jetzt()}`, "", "Livewerte zum Zeitpunkt des Downloads:", ...werte().map(([t, w]) => `  ${t}: ${w}`), "", "Protokoll:", ...log.map(x => `  ${x.zeit}  ${x.text}`), "",
      `Firmware Regelrechner: ${r?.stm32?.firmware ?? "–"}`, "Bewertungen (grün, rot) nur für Werte mit Quelle im Handbuch."];
    return k.join("\n") + "\n";
  }
  function laden() {
    const b = new Blob([textdatei()], { type: "text/plain;charset=utf-8" });
    const a = document.createElement("a");
    a.href = URL.createObjectURL(b);
    a.download = `inbetriebnahme-${new Date().toISOString().slice(0, 10)}.txt`;
    document.body.appendChild(a); a.click(); a.remove();
    setTimeout(() => URL.revokeObjectURL(a.href), 2000);
  }

  return {
    async aufbauen(e) {
      el = e;
      el.addEventListener("click", async ev => {
        const t = ev.target.closest("button"); if (!t) return;
        const D = t.dataset;
        if (D.service !== undefined && !t.disabled) { await befehl({ befehl: "service", an: D.service === "true" }, { zustand409: "Service geht nur im Standby ohne schweren Fehler." }); eintrag(`Service-Betrieb ${D.service === "true" ? "ein" : "aus"}`); zeichnen(); }
        else if (D.an && !t.disabled) await einschalten(D.an);
        else if (D.aus) await ausschalten(D.aus, "von Hand ausgeschaltet");
        else if (D.ok) { msg[D.ok].ergebnis = "in Ordnung"; eintrag(`${ausgaenge().find(x => x.id === D.ok)?.titel}: Funktion in Ordnung (Eintrag von Hand)`); zeichnen(); }
        else if (D.abw) { msg[D.abw].ergebnis = "Abweichung"; eintrag(`${ausgaenge().find(x => x.id === D.abw)?.titel}: ABWEICHUNG (Eintrag von Hand)`); zeichnen(); }
        else if (D.vorlage !== undefined) { vorlage = !vorlage; zeichnen(); }
        else if (D.voll !== undefined) { kesselVoll = !kesselVoll; zeichnen(); }
        else if (D.laden !== undefined) laden();
        else if (D.leeren !== undefined) { log.length = 0; zeichnen(); }
      });
      await einstLaden();
      try { diag = await api("/api/v1/regel/diagnose"); } catch { /* bleibt */ }
      zeichnen();
      timer.push(setInterval(tick, 500));
      timer.push(setInterval(async () => { try { diag = await api("/api/v1/regel/diagnose"); } catch { /* bleibt */ } }, 5000));
    },
    zustand() { /* tick() zeichnet im Takt */ },
    abbauen() {
      timer.forEach(clearInterval);
      // Seite verlassen mit laufender Prüfung: Ausgang sofort aus
      if (aktiv) befehl({ befehl: "ausgang", ausgang: aktiv.id, an: false });
    },
  };
}
