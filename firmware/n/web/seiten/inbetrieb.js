// Seite „Inbetriebnahme“ (Technik und Service, nur Ersatzplatine): Ausgänge einzeln im Service-Betrieb schalten, Livewerte mit Ampel,
// Ergebnisprotokoll als Textdatei.
// Eine Ampel gibt es nur für Werte mit Quelle in den Projektunterlagen; alles andere wird nur angezeigt.
// Quellen: Strom bei offenem Hauptrelais 0,3 A (F17) und 5V_FREI über 4,5 V mit Lebenszeichen;
// Platine 75 °C / 80 °C: Handbuch F16. Die Einschaltdauer je Prüfung (5 s) ist die des Assistenten, die Wächter im Regelrechner begrenzen jeden Ausgang auf 30 s.
import { gradText } from "../einheiten.js";
import { esc, setHTML, api, toast, abfrageTakt } from "../app.js";
import { I, mitInfo, kopfInfo } from "../ui.js";
import { regelSeite, ersatzDa, regel, zustandNr, befehl, leseZeile, einstLaden, EINST, amp, grad, ohm, ZUSTAND, netzText, ventilName } from "../regel.js";
import { t as tr, kernText, locale } from "../sprache.js";

const h2 = t => `<h2>${esc(t)}</h2>`;
const z = (v, nk = 0) => v == null ? "–" : Number(v).toLocaleString(locale(), { minimumFractionDigits: nk, maximumFractionDigits: nk }).replace("-", "−");
const AMPEL = { gruen: ["var(--ziel)", tr("in Ordnung")], rot: ["var(--rot)", tr("außerhalb")], gelb: ["var(--kupfer)", tr("Achtung")], aus: ["var(--leise)", tr("nur Anzeige")] };
const punkt = a => `<span aria-label="${AMPEL[a][1]}" title="${AMPEL[a][1]}" style="display:inline-block;width:10px;height:10px;border-radius:50%;background:${AMPEL[a][0]};margin-right:8px"></span>`;
const PRUEF_S = 5;

const ausgaenge = () => [
  // Unterzeile: die Voraussetzung in Kürze (schützt vor Trockenlauf und leerem Kessel)
  { id: "pumpe", titel: tr("Pumpe (K1)"), sub: tr("Kaffeekessel muss Wasser haben (Schritt 6)"), last: "relais" },
  { id: "fuellventil", titel: tr("Füllventil (K2)"), sub: tr("Wasserquelle muss offen sein"), last: "relais" },
  EINST.map.wasserquelle?.wert === 1 ? { id: "tankventil", titel: tr("Tankventil (K3)"), sub: tr("Einlass vom Tank"), last: "relais" } : { id: "festwasser", titel: tr("Festwasserventil (K3)"), sub: tr("Wasserhahn muss offen sein"), last: "relais" },
  { id: "ssr_kaffee", titel: tr("Heizung Kaffeekessel (SSR)"), sub: tr("Nur mit vollem, entlüftetem Kessel"), last: "heizung" },
  { id: "ssr_dampf", titel: tr("Heizung Dampfkessel (SSR)"), sub: tr("Nur mit gefülltem Dampfkessel (Sonde nass)"), last: "heizung" },
];

export const info = tr("Ausgänge einzeln prüfen, Messwerte ansehen, Ergebnis mitschreiben.");
// Livewerte: Grenzen in Kürze an der Zeile, die Quellen hinter dem ⓘ der Überschrift
const LIVE_INFO = tr("Grün oder rot gibt es nur bei Werten mit Quelle in den Projektunterlagen. Grau heißt: nur Anzeige, ohne Wertung.\n")
  + tr("Quellen: Strom bei offenem Hauptrelais höchstens 0,3 A (sonst F17) und 5V_FREI mit Lebenszeichen über 4,5 V; Platine ab 75 °C Meldung, ab 80 °C alles aus aus dem Handbuch (F16).\n")
  + tr("Für den Strom bei geschlossenem Hauptrelais und die Sensorversorgung nennen die Unterlagen keine Grenze, für den Nullpunkt des Stromsensors (0,6 × V5 / 2) keine Toleranz.");

export default function seite() { return regelSeite(innen, ersatzDa); }

function innen() {
  let el, diag = null;
  const timer = [];
  const log = [];                 // { zeit, text }
  const msg = {};                 // id → { basis, max, delta, ergebnis }
  let aktiv = null;               // { id, bis }
  let kesselVoll = false;         // Bestätigung: Kaffeekessel entlüftet und voll
  let vorlage = false;            // Lastenfrei / Lampe entfernt bestätigt

  const jetzt = () => new Date().toLocaleString(locale());
  const eintrag = text => { log.push({ zeit: jetzt(), text }); };
  const strom = () => regel()?.strom_ma?.maschine;

  // ---- Livewerte mit Ampel (Quelle nur wo vorhanden)
  function werte() {
    const r = regel(); if (!r) return [];
    const zn = zustandNr();
    const offen = r.netz && r.netz.hauptrelais_ist === false;
    const l = [];
    l.push([tr("Zustand"), ZUSTAND[zn] || "–", "", "aus"]);
    const nt = netzText(r);
    l.push([tr("Netzschalter"), nt.schalter, "", "aus"], [tr("Hauptrelais K6"), nt.relais, "", "aus"]);
    l.push([tr("Gesamtstrom"), amp(strom()), offen ? tr("höchstens 0,3 A, sonst F17") : "",
      offen && strom() != null ? (strom() <= 300 ? "gruen" : "rot") : "aus"]);
    const mitLebenszeichen = r.verbunden && zn != null && zn >= 2;
    l.push([tr("Freigabe 5V_FREI"), r.frei_mv == null ? "–" : tr("{a} mV", { a: z(r.frei_mv) }), tr("mit Lebenszeichen über 4,5 V"), mitLebenszeichen && r.frei_mv != null ? (r.frei_mv > 4500 ? "gruen" : "rot") : "aus"]);
    l.push([tr("Sensorversorgung 5 V"), r.v5_mv == null ? "–" : tr("{a} mV", { a: z(r.v5_mv) }), "", "aus"]);
    const n = diag?.nullpunkt;
    l.push([tr("Nullpunkt Stromsensor"), n?.aktuell_mv == null ? "–" : tr("{a} mV", { a: z(n.aktuell_mv) }), n?.soll_mv != null ? `${tr("Soll {a} mV", { a: z(n.soll_mv) })}${n.aktuell_mv != null ? ` · ${tr("Abweichung {a} mV", { a: z(n.aktuell_mv - n.soll_mv) })}` : ""}` : "", "aus"]);
    const p = r.temperatur?.platine;
    l.push([tr("Platine"), grad(p), tr("ab 75 °C Meldung, ab 80 °C alles aus"), p == null ? "aus" : p >= 80 ? "rot" : p >= 75 ? "gelb" : "gruen"]);
    l.push([tr("Fühler Kaffeekessel"), grad(r.temperatur?.kaffee), "", "aus"], [tr("Fühler Dampfkessel"), grad(r.temperatur?.dampf), "", "aus"]);
    l.push([tr("Sonde Dampfkessel"), r.sonden?.kessel ?? "–", tr("nass heißt gefüllt"), "aus"], [tr("Lecksensor"), r.sonden?.leck ?? "–", "", "aus"]);
    return l;
  }
  function liste() {
    return `<div class="liste">${werte().map(([t, w, s, a]) => `<div class="zeile"><span class="links"><span class="titel">${punkt(a)}${esc(t)}</span>${s ? `<span class="sub">${esc(s)}</span>` : ""}</span><span class="r">${esc(w)}</span></div>`).join("")}</div>`;
  }

  // ---- Ausgänge
  function sperrGrund(a) {
    const r = regel();
    if (zustandNr() !== 11) return tr("Erst den Service-Betrieb einschalten.");
    if (r?.fehler?.some(f => f.aktiv && f.verriegelt)) return tr("Ein Fehler ist offen: erst quittieren.");
    if (a.last === "heizung") {
      if (r?.sonden?.kessel !== "nass") return tr("Dampfkessel nicht gefüllt (Sonde nicht nass).");
      if (!kesselVoll) return tr("Erst bestätigen: Kessel voll und entlüftet.");
      if (!r?.flags || r.flags.kennlinie === false) return tr("Ohne Fühlerkennlinie heizt die Maschine nicht (Einrichtung).");
    }
    if (!vorlage) return tr("Erst die Sicherheitshinweise bestätigen.");
    return "";
  }
  function ausgangZeilen() {
    const aus = regel()?.ausgaenge || {};
    return ausgaenge().map(a => {
      const g = sperrGrund(a), an = !!aus[a.id], m = msg[a.id] || {};
      const lauf = aktiv?.id === a.id;
      const ergebnis = m.delta != null ? `${tr("Strom +{a} gegenüber vorher", { a: amp(m.delta) })}${a.last === "heizung" && diag?.heizleistung?.[a.id === "ssr_kaffee" ? "kaffee" : "dampf"]?.soll_ma ? ` ${tr("(gelernter Heizstrom {a})", { a: amp(diag.heizleistung[a.id === "ssr_kaffee" ? "kaffee" : "dampf"].soll_ma) })}` : ""}` : tr("noch nicht geprüft");
      const knoepfe = lauf || an ? `<button class="knopf klein" data-aus="${a.id}">${tr("Aus")}</button>`
        : `<button class="knopf klein haupt" data-an="${a.id}" ${g ? "disabled" : ""}><span class="nw">${PRUEF_S} s</span> ${tr("einschalten")}</button>`;
      const urteil = m.delta != null && !lauf && !an ? `<div class="knopfreihe" style="margin:0 16px 8px"><button class="knopf klein" data-ok="${a.id}">${tr("Funktion in Ordnung")}</button><button class="knopf klein" data-abw="${a.id}">${tr("Abweichung")}</button>${m.ergebnis ? `<span class="leise" style="align-self:center">${esc(m.ergebnis)}</span>` : ""}</div>` : "";
      // Fehlt nur der Service-Betrieb, steht das einmal über der Liste statt in jeder Zeile
      const grund = zustandNr() === 11 ? g : null;
      return `<div class="zeile gestapelt"><span class="links"><span class="titel">${esc(a.titel)}${an ? tr(" – an") : ""}</span>${grund || a.sub ? `<span class="sub">${esc(grund || a.sub)}</span>` : ""}<span class="sub">${esc(ergebnis)}</span></span><span class="r">${knoepfe}</span></div>${urteil}`;
    }).join("");
  }

  // Sicherheit: die drei Sätze, die vor dem Schalten schützen, bleiben sichtbar (Konzept §2: nichts Sicherheitsrelevantes
  // verstecken); was nur erklärt, steht hinter dem ⓘ am Titel
  const hinweisBlock = () => `<div class="karte"><p class="kartentitel">${mitInfo(tr("Sicherheit"), tr("Hier wird geschaltet: Pumpe, Ventile und, nur mit gefülltem Kessel, die Heizungen. Der Service-Betrieb geht nur im Standby.\nWährend einer Prüfung bleiben die Wächter im Regelrechner aktiv, jeder Ausgang läuft dort höchstens 30 s."))}</p>
    <ul class="lesetext warnsaetze" style="margin:8px 0 0;padding-left:20px">
      <li>${tr("An 230 V nur mit gezogenem Netzstecker arbeiten, der Netzschalter trennt die Platine nicht.")}</li>
      <li>${tr("Vorschaltlampe noch in der Zuleitung: nichts schalten, nur ansehen.")}</li>
      <li>${tr("Abbrechen geht immer: „Aus“ drücken oder Netzstecker ziehen.")}</li></ul>
    <div class="liste" style="margin-top:12px"><div class="zeile"><span class="links"><span class="titel">${tr("Ich habe die Hinweise gelesen")}</span><span class="sub">${tr("Vorschaltlampe entfernt oder Ausgänge sind unkritisch")}</span></span><span class="r"><button class="schalter ${vorlage ? "an" : ""}" role="switch" aria-checked="${vorlage}" aria-label="${tr("Hinweise bestätigt")}" data-vorlage></button></span></div>
    <div class="zeile"><span class="links"><span class="titel">${tr("Kaffeekessel ist voll und entlüftet")}</span><span class="sub">${tr("Schritt 6, nötig für die Heizungen")}</span></span><span class="r"><button class="schalter ${kesselVoll ? "an" : ""}" role="switch" aria-checked="${kesselVoll}" aria-label="${tr("Kessel voll")}" data-voll></button></span></div></div></div>`;

  function service() {
    const zn = zustandNr(), s = zn === 11;
    const sub = s ? tr("an – Ausgänge einzeln schaltbar") : zn === 3 ? tr("aus (Standby, bereit)") : tr("aus ({a}; nur im Standby möglich)", { a: ZUSTAND[zn] || "–" });
    return `<div class="liste"><div class="zeile"><span class="links"><span class="titel">${tr("Service-Betrieb")}</span><span class="sub">${esc(sub)}</span></span>
      <span class="r"><button class="schalter ${s ? "an" : ""}" role="switch" aria-checked="${s}" aria-label="${tr("Service-Betrieb")}" data-service="${!s}" ${s || zn === 3 ? "" : "disabled"}></button></span></div></div>`;
  }
  function protokoll() {
    return `<div class="liste">${log.length ? log.slice().reverse().map(x => `<div class="zeile"><span class="links"><span class="titel">${esc(kernText(x.text))}</span><span class="sub">${esc(x.zeit)}</span></span></div>`).join("")
      : `<div class="zeile"><span class="titel leise">${tr("noch nichts protokolliert")}</span></div>`}</div>
      <div class="knopfreihe"><button class="knopf klein haupt" data-laden ${log.length ? "" : "disabled"}>${tr("Als Textdatei laden")}</button><button class="knopf klein" data-leeren ${log.length ? "" : "disabled"}>${tr("Leeren")}</button></div>`;
  }
  const verweise = () => `<div class="liste"><a class="zeile tipp" href="#/einrichtung"><span class="links"><span class="titel">${tr("Einrichtung")}</span><span class="sub">${tr("Schritte 1 bis 9: Anschlüsse, Fühler, Heizströme")}</span></span><span class="r">${I.chev}</span></a>
    <a class="zeile tipp" href="#/anschluesse"><span class="links"><span class="titel">${tr("Anschlüsse")}</span><span class="sub">${tr("Stecker und Pins mit Livewerten")}</span></span><span class="r">${I.chev}</span></a>
    <a class="zeile tipp" href="#/diagnose"><span class="links"><span class="titel">${tr("Diagnose")}</span><span class="sub">${tr("Schaltspiele, Heizstrom, Nullpunkt")}</span></span><span class="r">${I.chev}</span></a>
    <a class="zeile tipp" href="#/handbuch?e=schritt-1"><span class="links"><span class="titel">${tr("Handbuch")}</span><span class="sub">${tr("Einrichtungsschritte")}</span></span><span class="r">${I.chev}</span></a></div>`;

  function zeichnen() {
    if (!el) return;
    setHTML(el, gradText(`<div class="zwei"><div>
      ${hinweisBlock()}${h2(tr("Service-Betrieb"))}${service()}${h2(tr("Ausgänge"))}${zustandNr() !== 11 ? `<p class="liste-wert" style="margin:0 16px 8px">${tr("Erst oben den Service-Betrieb einschalten")}</p>` : ""}<div class="liste">${ausgangZeilen()}</div>
      ${h2(tr("Weiter"))}${verweise()}
      </div><div>
      ${kopfInfo(tr("Livewerte"), LIVE_INFO)}${liste()}
      ${h2(tr("Ergebnisprotokoll"))}${protokoll()}
      </div></div>`));
  }

  // ---- Ablauf
  async function einschalten(id) {
    const a = ausgaenge().find(x => x.id === id);
    if (!a || sperrGrund(a)) return;
    msg[id] = { basis: strom(), max: strom(), delta: null, ergebnis: "" };
    const r = await befehl({ befehl: "ausgang", ausgang: id, an: true }, { zustand409: tr("Erst den Service-Betrieb einschalten.") });
    if (!r) { delete msg[id]; return; }
    aktiv = { id, bis: Date.now() + PRUEF_S * 1000 };
    eintrag(tr("{titel}: eingeschaltet, Strom vorher {b}", { titel: a.titel, b: amp(msg[id].basis) }));
    zeichnen();
  }
  async function ausschalten(id, grund) {
    await befehl({ befehl: "ausgang", ausgang: id, an: false });
    const m = msg[id], a = ausgaenge().find(x => x.id === id);
    if (m) { m.delta = Math.max(0, (m.max ?? 0) - (m.basis ?? 0)); eintrag(tr("{a}: {grund}, höchster Strom {c}, Anstieg {d}", { a: a?.titel || id, grund, c: amp(m.max), d: amp(m.delta) })); }
    if (aktiv?.id === id) aktiv = null;
    zeichnen();
  }
  function tick() {
    if (aktiv) {
      const m = msg[aktiv.id], s = strom();
      if (m && s != null && s > (m.max ?? 0)) m.max = s;
      if (Date.now() >= aktiv.bis) ausschalten(aktiv.id, tr("nach {PRUEF_S} s ausgeschaltet", { PRUEF_S }));
    }
    zeichnen();
  }
  function textdatei() {
    const r = regel();
    const k = [tr("Inbetriebnahme Ersatzplatine, {a}", { a: jetzt() }), "", tr("Livewerte zum Zeitpunkt des Downloads:"), ...werte().map(([t, w]) => `  ${t}: ${w}`), "", tr("Protokoll:"), ...log.map(x => `  ${x.zeit}  ${x.text}`), "",
      tr("Firmware Regelrechner: {a}", { a: r?.stm32?.firmware ?? "–" }), tr("Bewertungen (grün, rot) nur für Werte mit Quelle im Handbuch.")];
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
        if (D.service !== undefined && !t.disabled) { await befehl({ befehl: "service", an: D.service === "true" }, { zustand409: tr("Service geht nur im Standby ohne schweren Fehler.") }); eintrag(tr("Service-Betrieb {a}", { a: D.service === "true" ? tr("ein") : tr("aus") })); zeichnen(); }
        else if (D.an && !t.disabled) await einschalten(D.an);
        else if (D.aus) await ausschalten(D.aus, tr("von Hand ausgeschaltet"));
        else if (D.ok) { msg[D.ok].ergebnis = tr("in Ordnung"); eintrag(tr("{a}: Funktion in Ordnung (Eintrag von Hand)", { a: ausgaenge().find(x => x.id === D.ok)?.titel })); zeichnen(); }
        else if (D.abw) { msg[D.abw].ergebnis = tr("Abweichung"); eintrag(tr("{a}: ABWEICHUNG (Eintrag von Hand)", { a: ausgaenge().find(x => x.id === D.abw)?.titel })); zeichnen(); }
        else if (D.vorlage !== undefined) { vorlage = !vorlage; zeichnen(); }
        else if (D.voll !== undefined) { kesselVoll = !kesselVoll; zeichnen(); }
        else if (D.laden !== undefined) laden();
        else if (D.leeren !== undefined) { log.length = 0; zeichnen(); }
      });
      await einstLaden();
      try { diag = await api("/api/v1/regel/diagnose"); } catch { /* bleibt */ }
      zeichnen();
      timer.push(setInterval(tick, 500));
      timer.push(abfrageTakt(async () => { try { diag = await api("/api/v1/regel/diagnose"); } catch { /* bleibt */ } }, 5000));
    },
    zustand() { /* tick() zeichnet im Takt */ },
    abbauen() {
      timer.forEach(clearInterval);
      // Seite verlassen mit laufender Prüfung: Ausgang sofort aus
      if (aktiv) befehl({ befehl: "ausgang", ausgang: aktiv.id, an: false });
    },
  };
}
