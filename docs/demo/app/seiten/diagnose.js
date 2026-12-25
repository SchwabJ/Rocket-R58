// Seite „Diagnose“ der Ersatzplatine (Technik und Service): Schaltspiele der Relais, Heizleistung gegen Strom, Nullpunkt des Stromsensors,
// Neustarts mit Ursache, Fehlerzähler, Pflege nach Litern und die Messfahrt für F16 (Platine heiß).
// Alle Zähler sind persistent im Netzrechner. Warnungen (Heizstrom, Nullpunkt, gehäufte Neustarts und Fehler) stehen oben als Karte,
// ihre Schwellen sind Regeln (diagnose.warn_*) und hier unten einstellbar; sie schalten nichts ab. Sonstige Grenzen werden nur
// angezeigt, nicht bewertet; Ausnahme F16 (Handbuch: 75 °C Meldung, 80 °C alles aus).
import { einheit, tWert, dWert, tStellen } from "../einheiten.js";
import { esc, setHTML, api, toast, abfrageTakt } from "../app.js";
import { regelKlick, info, kopfInfo, festeEinheit } from "../ui.js";
import { geraeteBinden, warnungsAbschnitt } from "../geraete.js";
import { regelSeite, ersatzDa, regelAnfrage, regel, leseZeile, amp, grad, fnr, hilfe, zeitMS } from "../regel.js";
import { t as tr, kernText, locale } from "../sprache.js";

const h2 = t => `<h2>${esc(t)}</h2>`;
const z = (v, nk = 0) => v == null ? "–" : Number(v).toLocaleString(locale(), { minimumFractionDigits: nk, maximumFractionDigits: nk }).replace("-", "−");
const knopfZeile = (titel, sub, knoepfe) => `<div class="zeile"><span class="links"><span class="titel">${esc(titel)}</span>${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span><span class="r">${knoepfe}</span></div>`;
// Schlüssel wie URSACHE_NAME in n_diag.c
const URSACHE = { unbekannt: tr("unbekannt"), netz_ein: tr("Netz ein"), reset_pin: tr("Reset-Eingang"), watchdog: tr("Zeitüberwachung"), software: tr("Software"), unterspannung: tr("Unterspannung") };
const ENDE = { bereit: tr("Bereit erreicht"), standby: tr("Standby"), bezug: tr("Bezug"), fehler: tr("Fehler"), abbruch: tr("abgebrochen"), voll: tr("Speicher voll"), zeit: tr("Zeitgrenze") };

// Die Originalplatine mit eigener Software hat ihre eigene Seite; alte Lesezeichen führen dorthin
export default function seite() { return regelSeite(() => ersatzDa() ? innen() : { aufbauen() { location.replace("#/platine-diagnose"); } }); }

function innen() {
  let el, d = null, fehlerText = "", regeln = null;
  const timer = [];

  // Aktive Warnungen: sichtbar bleiben, was los ist (erster Satz), und was zu tun ist (bis zum nächsten „;“ oder „.“);
  // nur die Begründung steht hinter dem ⓘ (Konzept §2 Grundsatz 6)
  function teilen(t) {
    const m = /^(.+?[.!?])\s+([^;.]+)([;.])\s*(.*)$/s.exec(t || "");
    if (!m) return [t || "", ""];
    const rest = m[4] ? m[4].charAt(0).toUpperCase() + m[4].slice(1) : "";
    return [`${m[1]} ${m[2]}.`, rest];
  }
  function warnungen() {
    const w = d.warnungen || [];
    if (!w.length) return "";
    return `<div class="karte" style="margin-bottom:16px" role="alert"><h2 style="margin:0 0 6px;color:var(--kupfer)">${w.length === 1 ? tr("Warnung") : tr("{length} Warnungen", { length: w.length })}</h2>
      ${w.map(x => { const [satz, rest] = teilen(kernText(x.text)); return `<p class="lesetext" style="margin:6px 0">${esc(festeEinheit(satz))}${rest ? info(rest, tr("Warum")) : ""}</p>`; }).join("")}</div>`;
  }
  function relais() {
    const s = d.schaltspiele || {};
    return `<div class="liste">${[["pumpe_k1", tr("Pumpe (K1)")], ["fuellventil_k2", tr("Füllventil (K2)")], ["einlass_k3", tr("Einlassventil (K3)")], ["hauptrelais_k6", tr("Hauptrelais (K6)")]]
      .map(([k, t]) => leseZeile(t, `${z(s[k])} ${s[k] === 1 ? tr("Einschaltung") : tr("Einschaltungen")}`)).join("")}</div>`;
  }
  function heiz() {
    const h = d.heizleistung || {};
    const zeile = (k, t) => {
      const x = h[k];
      if (!x || !x.messungen) return leseZeile(t, tr("noch keine Messung"), x?.soll_ma ? tr("gelernter Heizstrom {a}", { a: amp(x.soll_ma) }) : tr("gelernter Heizstrom fehlt"));
      return leseZeile(t, amp(x.letzt_ma),
        `${tr("Mittel {a} aus {messungen} {c}, {d} bis {e}", { a: amp(x.mittel_ma), messungen: x.messungen, c: x.messungen === 1 ? tr("Messung") : tr("Messungen"), d: amp(x.min_ma), e: amp(x.max_ma) })}${x.soll_ma ? ` · ${tr("gelernt {a}, jüngste {b}{c} %", { a: amp(x.soll_ma), b: x.abweichung_prozent > 0 ? "+" : "", c: z(x.abweichung_prozent) })}` : ""}`);
    };
    return `<div class="liste">${zeile("kaffee", tr("Heizung Kaffeekessel"))}${zeile("dampf", tr("Heizung Dampfkessel"))}</div>`;
  }
  function null_() {
    const n = d.nullpunkt || {};
    const sub = n.soll_mv != null ? tr("laut Protokoll 0,6 × V5 / 2 = {a} mV", { a: z(n.soll_mv) }) : "";
    return `<div class="liste">${leseZeile(tr("Nullpunkt jetzt"), n.aktuell_mv == null ? "–" : tr("{a} mV", { a: z(n.aktuell_mv) }), sub)}
      ${leseZeile(tr("Erste Messung"), n.erst_mv == null ? "–" : tr("{a} mV", { a: z(n.erst_mv) }))}${leseZeile(tr("Letzte Messung"), n.letzt_mv == null ? "–" : tr("{a} mV", { a: z(n.letzt_mv) }))}
      ${leseZeile(tr("Drift"), n.drift_mv == null ? "–" : `${n.drift_mv > 0 ? "+" : ""}${tr("{a} mV", { a: z(n.drift_mv) })}`, tr("letzte gegen erste Messung, nur bei offenem Hauptrelais"))}
      ${leseZeile(tr("Spanne seit Start"), n.min_mv == null ? "–" : tr("{a} bis {b} mV", { a: z(n.min_mv), b: z(n.max_mv) }), tr("{a} Proben", { a: z(n.proben) }))}</div>`;
  }
  function neustarts() {
    const n = d.neustarts || {}, u = n.stm32_ursachen || {};
    return `<div class="liste">${leseZeile(tr("ESP gestartet"), z(n.s3_starts), tr("davon {a} unerwartet (Bootschutz)", { a: z(n.s3_unerwartet) }))}
      ${leseZeile(tr("Regelrechner (STM32) neu gestartet"), z(n.stm32_beobachtet), tr("gezählt, solange der ESP lief"))}
      ${leseZeile(tr("Letzte Ursache"), URSACHE[n.stm32_letzte_ursache] || "–", n.stm32_aktuelle_ursache ? tr("laufender Start: {a}", { a: URSACHE[n.stm32_aktuelle_ursache] || n.stm32_aktuelle_ursache }) : "")}
      ${leseZeile(tr("Ursachen"), Object.entries(u).filter(([, v]) => v).map(([k, v]) => `${URSACHE[k] || k} ${v}`).join(" · ") || "–")}</div>`;
  }
  function fehler() {
    const l = d.fehler || [];
    if (!l.length) return `<div class="liste"><div class="zeile"><span class="titel leise">${tr("noch kein Fehler gezählt")}</span></div></div>`;
    return `<div class="liste">${l.map(f => leseZeile(`${fnr(f.nr)} ${kernText(f.text)}`, `${z(f.anzahl)} ×`, "").replace("</span></div>", ` ${hilfe("fehler-" + fnr(f.nr), fnr(f.nr))}</span></div>`)).join("")}</div>`;
  }
  function pflege() {
    const p = d.pflege || {};
    const art = (k, t) => {
      const x = p[k] || {};
      return knopfZeile(t, x.intervall_l == null ? tr("{a} Liter seit der letzten Pflege, kein Intervall gesetzt", { a: z(x.seit_l, 1) }) : tr("{a} von {b} Liter{c}", { a: z(x.seit_l, 1), b: z(x.intervall_l), c: x.faellig ? tr(" – fällig") : "" }),
        `<button class="knopf klein" data-pflege="${k}">${tr("Erledigt")}</button>`);
    };
    return `<div class="liste">${leseZeile(tr("Wasser gesamt"), tr("{a} Liter", { a: z(p.liter_gesamt, 1) }), p.durchflussmesser ? tr("gemessen am Durchflusszähler") : tr("Durchflusszähler nicht eingerichtet, die Menge ist unbekannt"))}
      ${art("entkalken", tr("Entkalken"))}${art("filter", tr("Wasserfilter"))}</div>`;
  }

  // ---- Messfahrt F16
  function fahrtLinie(m) {
    const pk = m.punkte || [];
    if (pk.length < 2) return "";
    const W = 460, H = 150, l = 36, t = 8, b = 20;
    const ts = pk.map(p => p[0]), tm = pk.map(p => p[1]).filter(v => v != null), is = pk.map(p => p[2]).filter(v => v != null);
    if (!tm.length) return "";
    const tmax = Math.max(...ts) || 1, lo = Math.floor(Math.min(...tm) - 1), hi = Math.ceil(Math.max(...tm) + 1);
    const x = v => l + (v / tmax) * (W - l - 4), y = v => t + (1 - (v - lo) / (hi - lo || 1)) * (H - t - b);
    const pfad = pk.filter(p => p[1] != null).map((p, i) => `${i ? "L" : "M"}${x(p[0]).toFixed(1)} ${y(p[1]).toFixed(1)}`).join("");
    const imax = Math.max(...is, 1);
    const pfadI = pk.filter(p => p[2] != null).map((p, i) => `${i ? "L" : "M"}${x(p[0]).toFixed(1)} ${(t + (1 - p[2] / imax) * (H - t - b)).toFixed(1)}`).join("");
    return `<svg class="diagramm" viewBox="0 0 ${W} ${H}" width="100%" role="img" aria-label="${tr("Platinentemperatur und Strom während der Messfahrt")}">
      <text x="2" y="${t + 8}">${tWert(hi)} ${einheit()}</text><text x="2" y="${H - b}">${tWert(lo)} ${einheit()}</text><text x="${l}" y="${H - 4}">0</text><text x="${W - 4}" y="${H - 4}" text-anchor="end">${z(tmax / 60, 1)} min</text>
      <path d="${pfadI}" fill="none" stroke="var(--leise)" stroke-width="1.5" stroke-dasharray="4 3"/><path d="${pfad}" fill="none" stroke="var(--kupfer)" stroke-width="2.5"/></svg>
      <p class="kartenunter" style="margin:4px 16px 0">${tr("Kupfer Platine")} · ${tr("gestrichelt Strom bis {a}", { a: amp(imax) })}</p>`;
  }
  function fahrt() {
    const m = d.messfahrt || {}, r = regel();
    const jetzt = r?.temperatur?.platine;
    const farbe = jetzt == null ? "" : jetzt >= 80 ? "var(--rot)" : jetzt >= 75 ? "var(--kupfer)" : "var(--ziel)";
    // eigene Zeile statt leseZeile: leseZeile maskiert den Wert und färbt ihn immer in --text
    const lampe = `<div class="zeile"><span class="links"><span class="titel">${tr("Platine jetzt")}</span><span class="sub">${tr("Fühler auf der Platine")}</span></span><span class="r" style="color:${farbe || "var(--text)"}">${grad(jetzt)}</span></div>`;
    let kopf;
    if (m.zustand === "wartet") kopf = knopfZeile(tr("Messfahrt"), tr("wartet auf das Aufheizen (Standby → Ein)"), '<button class="knopf klein" data-fahrt="stopp">' + tr("Abbrechen") + '</button>');
    else if (m.zustand === "laeuft") kopf = knopfZeile(tr("Messfahrt läuft"), tr("{a} Proben, alle {takt_s} s, bis Bereit", { a: z(m.proben), takt_s: m.takt_s }), '<button class="knopf klein" data-fahrt="stopp">' + tr("Beenden") + '</button>');
    else kopf = knopfZeile(tr("Messfahrt"), m.zustand === "fertig" ? tr("Ergebnis unten") : tr("schreibt Platinentemperatur und Gesamtstrom mit"), '<button class="knopf klein haupt" data-fahrt="start">' + tr("Starten") + '</button>');
    let erg = "";
    if (m.zustand === "fertig" || m.zustand === "laeuft") {
      erg = `<div class="liste" style="margin-top:8px">${leseZeile(tr("Start → Maximum"), `${z(tWert(m.t_start), tStellen(1))} → ${z(tWert(m.t_max), tStellen(1))} ${einheit()}`, m.anstieg_k != null ? `${tr("Anstieg {a}", { a: z(dWert(m.anstieg_k), 1) })} ${einheit()}` : "")}
        ${leseZeile(tr("Anstiegsrate"), m.anstieg_k_min != null ? `${z(dWert(m.anstieg_k_min), 2)} ${einheit()}/min` : "–")}${leseZeile(tr("Größter Strom"), amp(m.strom_max_ma))}
        ${m.zustand === "fertig" ? leseZeile(tr("Ende"), ENDE[m.ende] || m.ende || "–") : ""}</div>${fahrtLinie(m)}`;
    }
    const l = m.letzte;
    const letzte = l ? `<div class="liste" style="margin-top:8px">${leseZeile(tr("Letzte abgeschlossene Fahrt"), `${z(tWert(l.t_start), tStellen(1))} → ${z(tWert(l.t_max), tStellen(1))} ${einheit()}`, `${zeitMS(l.dauer_s * 1000)} · ${tr("größter Strom {a}", { a: amp(l.strom_max_ma) })} · ${ENDE[l.ende] || l.ende || ""}`)}</div>` : "";
    return `<div class="liste">${lampe}${kopf}</div>${erg}${letzte}`;
  }

  function zeichnen() {
    if (!el) return;
    if (!d) { setHTML(el, `<p class="leer-satz">${fehlerText ? `${esc(fehlerText)}${info(tr("Die Diagnose gibt es nur mit angebundenem Regelrechner."), tr("Diagnose"))}` : tr("Lädt …")}</p>`); return; }
    const verfahren = d.heizleistung?.verfahren;
    setHTML(el, `${warnungen()}<div class="zwei"><div>
      ${kopfInfo(tr("Schaltspiele der Relais"), tr("Zählt Einschaltflanken seit dem ersten Start mit dieser Version. Eine Angabe zur Lebensdauer der Relais steht nicht in den Projektunterlagen, deshalb gibt es hier keine Restanzeige."))}${relais()}
      ${verfahren ? kopfInfo(tr("Heizleistung gegen Strom"), verfahren) : h2(tr("Heizleistung gegen Strom"))}${heiz()}${h2(tr("Stromsensor, Nullpunkt"))}${null_()}
      </div><div>
      ${kopfInfo(tr("Messfahrt Platinentemperatur (F16)"), tr("Grenzen laut Handbuch: ab 75 °C Meldung F16 und Unterbodenlicht aus, ab 80 °C geht alles aus. Die Messfahrt ändert diese Grenzen nicht, sie zeichnet nur auf.\nOhne Aufheizen (Maschine schon warm) endet sie nicht von selbst: dann „Beenden“."))}${fahrt()}${h2(tr("Neustarts"))}${neustarts()}${h2(tr("Fehlerzähler"))}${fehler()}
      ${kopfInfo(tr("Pflege nach Litern"), tr("Das Intervall in Litern stellst du unter Einstellungen › Erinnerungen ein. Eine Formel nach Wasserhärte gibt es nicht, sie steht in keiner Projektquelle."))}${pflege()}${warnungsAbschnitt(regeln)}
      </div></div>`);
  }
  async function laden() {
    try { regeln = await api("/api/v1/regeln"); } catch { /* bleibt */ }
    try { d = await api("/api/v1/regel/diagnose"); fehlerText = ""; }
    catch (x) { if (!d) fehlerText = tr("Diagnose nicht verfügbar ({a})", { a: x.message || tr("keine Antwort") }); }
    zeichnen();
  }

  return {
    async aufbauen(e) {
      el = e;
      geraeteBinden(el, r => { regeln = r; zeichnen(); });
      el.addEventListener("click", async ev => {
        const rg = ev.target.closest("[data-regel]");
        if (rg) { const r = await regelKlick(regeln, rg); if (r) { regeln = r; zeichnen(); } return; }
        const f = ev.target.closest("[data-fahrt]");
        if (f && !f.disabled) {
          f.disabled = true;
          try { await regelAnfrage("POST", "/diagnose/messfahrt", { aktion: f.dataset.fahrt }); } catch (x) { toast(x.message, true); }
          await laden();
          return;
        }
        const p = ev.target.closest("[data-pflege]");
        if (p && !p.disabled) {
          p.disabled = true;
          try { await api("/api/v1/absicht", { methode: "POST", koerper: { art: "wartung_erledigt", wert: p.dataset.pflege } }); toast(tr("Eingetragen.")); } catch { toast(tr("Ließ sich nicht eintragen."), true); }
          setTimeout(laden, 1200);
        }
      });
      await laden();
      timer.push(abfrageTakt(laden, 5000));
    },
    zustand() { /* Werte kommen mit dem Takt von laden() */ },
    abbauen() { timer.forEach(clearInterval); },
  };
}
