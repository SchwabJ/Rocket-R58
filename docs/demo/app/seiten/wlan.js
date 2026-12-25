// Unterseite „WLAN“ (Einstellungen › Verbindungen › WLAN), aufgebaut wie die WLAN-Liste am iPhone: oben der Stand,
// darunter die Netze in Reichweite (stärkstes zuerst, jedes nur einmal), Antippen öffnet das Passwortfeld.
// Kommt die Seite aus dem Hotspot (192.168.4.1), schaltet N den Hotspot 15 s nach dem Verbinden ab; die Seite
// fragt die neue Adresse im Heim-WLAN ab und wechselt von selbst dorthin, sobald sie erreichbar ist.
import { S, esc, setHTML, api, toast, abfrageTakt } from "../app.js";
import { I, mitInfo } from "../ui.js";
import { t as tr } from "../sprache.js";

const IM_HOTSPOT = location.hostname === "192.168.4.1";

// WLAN-Symbol mit drei Bögen; nicht erreichte Stufen blass
function signal(rssi) {
  const stufe = rssi >= -60 ? 3 : rssi >= -72 ? 2 : 1;
  const o = n => (stufe >= n ? 1 : 0.3);
  return `<svg class="wlan-signal" viewBox="0 0 20 15" aria-label="${tr("Signal {a}", { a: ["", "schwach", "mittel", "stark"][stufe] })}">
    <path d="M10 14.2l2.6-3.2a4.2 4.2 0 0 0-5.2 0z" fill="currentColor" opacity="${o(1)}"/>
    <path d="M4.6 7.6a8.4 8.4 0 0 1 10.8 0l-1.7 2.1a5.7 5.7 0 0 0-7.4 0z" fill="currentColor" opacity="${o(2)}"/>
    <path d="M1.4 3.7a13.4 13.4 0 0 1 17.2 0l-1.7 2.1a10.7 10.7 0 0 0-13.8 0z" fill="currentColor" opacity="${o(3)}"/></svg>`;
}
const SCHLOSS = `<svg class="wlan-schloss" viewBox="0 0 12 15" aria-label="${tr("mit Passwort")}"><rect x="1" y="6.5" width="10" height="8" rx="1.8" fill="currentColor"/><path d="M3.3 6.5V4.6a2.7 2.7 0 0 1 5.4 0v1.9" fill="none" stroke="currentColor" stroke-width="1.6"/></svg>`;
const HAKEN = `<svg class="wlan-haken" viewBox="0 0 14 11" aria-hidden="true"><path d="M1.5 5.8l3.8 3.7 7.2-8" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/></svg>`;

export default function seite() {
  let el, timer, netze = null, suche = false;
  let gewaehlt = null;      // { ssid, offen } oder { anderes: true }
  let gesendet = null, gesendetMs = 0, umzug = false;

  // Das Formular wird einmal aufgebaut und nur ein- und ausgeblendet (sonst verliert das iPhone beim Tippen den Fokus);
  // neu gezeichnet werden nur Stand und Netzliste.
  function geruest() {
    el.innerHTML = `<div class="liste" id="wlan-stand"></div>
      <div class="wlan-kopf"><h2>${mitInfo(tr("Netze in Reichweite"), IM_HOTSPOT
        ? tr("Ist der ESP verbunden, geht der Hotspot nach 15 Sekunden aus und diese Seite wechselt von selbst in dein WLAN.")
        : tr("Klappt eine Verbindung nicht, öffnet der ESP nach einer Minute wieder den Hotspot „Rocket-R58-…“."), tr("WLAN"))}</h2><button type="button" class="wlan-textknopf" data-suchen>${tr("Neu suchen")}</button></div>
      <div class="liste" id="wlan-liste"></div>
      <div id="wlan-form" hidden>
        <h2 id="wlan-form-titel"></h2>
        <div class="liste">
          <label class="zeile wlan-feld" id="wlan-name-zeile"><span class="titel">${tr("Name")}</span>
            <input id="wlan-ssid" type="text" maxlength="32" autocomplete="off" autocapitalize="off" spellcheck="false" placeholder="${tr("WLAN-Name")}"></label>
          <label class="zeile wlan-feld" id="wlan-pw-zeile"><span class="titel">${tr("Passwort")}</span>
            <input id="wlan-pw" type="password" maxlength="64" autocomplete="off" placeholder="${tr("erforderlich")}" enterkeyhint="go"></label>
        </div>
        <div class="wlan-knoepfe"><button type="button" class="knopf haupt" data-verbinden>${tr("Verbinden")}</button>
          <button type="button" class="wlan-textknopf" data-abbrechen>${tr("Abbrechen")}</button></div>
      </div>`;
  }

  function stand() {
    const w = S.system?.n?.wlan || {};
    const verbunden = !!w.ssid;
    let titel, sub;
    if (verbunden && IM_HOTSPOT && gesendet) {
      titel = tr("Verbunden mit {a}", { a: esc(w.ssid) });
      sub = umzug ? tr("Wechsle in dein WLAN …")
        : tr("Hotspot geht gleich aus, die Seite folgt von selbst");
    } else if (verbunden) {
      titel = tr("Verbunden mit {a}", { a: esc(w.ssid) });
      sub = `${tr("Im WLAN unter")} <b>rocket.local</b>${w.ip ? ` ${tr("oder")} <b>${esc(w.ip)}</b>` : ""}`;
    } else if (gesendet) {
      titel = tr("Verbinde mit {a} …", { a: esc(gesendet) });
      sub = Date.now() - gesendetMs > 30000 ? tr("Dauert ungewöhnlich lange. Stimmt das Passwort?") : tr("Das dauert ein paar Sekunden.");
    } else if (!S.system) {
      titel = tr("Lädt …");
      sub = "";
    } else {
      titel = tr("Nicht verbunden");
      sub = tr("Wähle unten dein WLAN.");
    }
    return `<div class="zeile wlan-stand"><span class="wlan-punkt ${verbunden ? "an" : gesendet ? "warte" : ""}"></span>
      <span class="links"><span class="titel">${titel}</span><span class="sub">${sub}</span></span></div>`;
  }

  // Jedes Netz einmal (stärkster Zugangspunkt), ohne versteckte Namen, das verbundene zuerst, sonst nach Signal
  function liste() {
    const aktuell = S.system?.n?.wlan?.ssid;
    const je = new Map();
    for (const n of netze || []) {
      if (!n.ssid) continue;
      const alt = je.get(n.ssid);
      if (!alt || n.rssi > alt.rssi) je.set(n.ssid, n);
    }
    const sortiert = [...je.values()].sort((a, b) => (b.ssid === aktuell) - (a.ssid === aktuell) || b.rssi - a.rssi);
    const zeilen = sortiert.map(n => {
      const ist = n.ssid === aktuell;
      return `<button type="button" class="zeile tipp wlan-netz" data-netz="${esc(n.ssid)}" data-offen="${n.offen ? 1 : 0}">
        <span class="wlan-hakenplatz">${ist ? HAKEN : ""}</span>
        <span class="links"><span class="titel">${esc(n.ssid)}</span></span>
        <span class="r">${n.offen ? "" : SCHLOSS}${signal(n.rssi)}</span></button>`;
    });
    if (netze === null) zeilen.push(`<div class="zeile"><span class="wlan-hakenplatz"></span><span class="leise">${tr("Suche …")}</span></div>`);
    else if (!sortiert.length) zeilen.push(`<div class="zeile"><span class="wlan-hakenplatz"></span><span class="leise">${tr("Kein WLAN gefunden")}</span></div>`);
    zeilen.push(`<button type="button" class="zeile tipp wlan-netz" data-anderes><span class="wlan-hakenplatz"></span>
      <span class="links"><span class="titel">${tr("Anderes Netzwerk …")}</span></span><span class="r">${I.chev}</span></button>`);
    return zeilen.join("");
  }

  function zeichnen() {
    if (!el) return;
    setHTML(el.querySelector("#wlan-stand"), stand());
    setHTML(el.querySelector("#wlan-liste"), liste());
    const sb = el.querySelector("[data-suchen]");
    sb.disabled = suche;
    sb.textContent = suche ? tr("Suche …") : tr("Neu suchen");
  }

  function waehlen(g) {
    gewaehlt = g;
    const form = el.querySelector("#wlan-form");
    form.hidden = !g;
    if (!g) return;
    el.querySelector("#wlan-form-titel").textContent = g.anderes ? tr("Anderes Netzwerk") : tr("Passwort für „{ssid}“", { ssid: g.ssid });
    el.querySelector("#wlan-name-zeile").hidden = !g.anderes;
    el.querySelector("#wlan-pw-zeile").hidden = !!g.offen;
    el.querySelector("#wlan-ssid").value = g.anderes ? "" : g.ssid;
    el.querySelector("#wlan-pw").value = "";
    el.querySelector("#wlan-pw").placeholder = g.anderes ? tr("leer bei offenem WLAN") : tr("erforderlich");
    const ziel = el.querySelector(g.anderes ? "#wlan-ssid" : g.offen ? "[data-verbinden]" : "#wlan-pw");
    ziel.focus();
    form.scrollIntoView({ behavior: "smooth", block: "nearest" });
  }

  async function suchen() {
    suche = true; zeichnen();
    try {
      // N sucht im Hintergrund: nachfragen, bis die Suche fertig ist (höchstens rund 10 s)
      for (let i = 0; i < 8; i++) {
        // Nur POST stößt die Suche an, GET liest das Ergebnis
        const r = await api("/api/v1/wlan/netze", i ? {} : { methode: "POST", koerper: {} });
        netze = r.netze || [];
        if (!r.sucht) break;
        zeichnen();
        await new Promise(f => setTimeout(f, 1500));
      }
    } catch (e) { toast(e.message || tr("WLAN-Suche fehlgeschlagen"), true); netze = netze || []; }
    suche = false; zeichnen();
  }

  async function verbinden() {
    const ssid = el.querySelector("#wlan-ssid").value.trim();
    const passwort = gewaehlt?.offen ? "" : el.querySelector("#wlan-pw").value;
    if (!ssid) { toast(tr("Bitte den Namen des WLANs eintragen."), true); return; }
    if (!gewaehlt?.offen && !gewaehlt?.anderes && passwort.length < 8) { toast(tr("Das Passwort hat mindestens 8 Zeichen."), true); return; }
    const knopf = el.querySelector("[data-verbinden]");
    knopf.disabled = true;
    try {
      await api("/api/v1/wlan", { methode: "POST", koerper: { ssid, passwort } });
      gesendet = ssid;
      gesendetMs = Date.now();
      el.querySelector("#wlan-pw").value = "";
      waehlen(null);
    } catch (e) { toast(e.message || tr("WLAN ließ sich nicht übernehmen"), true); }
    knopf.disabled = false;
    zeichnen();
  }

  // Aus dem Hotspot: die neue Adresse abfragen, bis sie antwortet, dann dorthin wechseln. Klappt auch, solange
  // das iPhone noch im Hotspot hängt (N antwortet auf beiden Adressen) und nachdem es ins Heim-WLAN gewechselt ist.
  async function umziehen(ip) {
    if (umzug) return;
    umzug = true;
    zeichnen();
    for (let i = 0; i < 90 && el; i++) {
      if (document.hidden) { i--; await new Promise(f => setTimeout(f, 2000)); continue; }
      const ab = new AbortController();
      const t = setTimeout(() => ab.abort(), 2500);
      try {
        await fetch(`http://${ip}/api/v1/system`, { mode: "no-cors", cache: "no-store", signal: ab.signal });
        clearTimeout(t);
        location.href = `http://${ip}/#/wlan`;
        return;
      } catch { clearTimeout(t); }
      await new Promise(f => setTimeout(f, 2000));
    }
    umzug = false;
    zeichnen();
  }

  async function laden() {
    try { S.system = await api("/api/v1/system"); } catch { /* Hotspot weg: weiter mit dem letzten Stand */ }
    const w = S.system?.n?.wlan || {};
    if (IM_HOTSPOT && gesendet && w.ssid && w.ip) umziehen(w.ip);
    zeichnen();
  }

  return {
    async aufbauen(e) {
      el = e;
      geruest();
      zeichnen();
      el.addEventListener("click", ev => {
        const n = ev.target.closest("[data-netz]");
        if (n) { waehlen({ ssid: n.dataset.netz, offen: n.dataset.offen === "1" }); return; }
        if (ev.target.closest("[data-anderes]")) { waehlen({ anderes: true }); return; }
        if (ev.target.closest("[data-abbrechen]")) { waehlen(null); return; }
        if (ev.target.closest("[data-suchen]")) { suchen(); return; }
        if (ev.target.closest("[data-verbinden]")) verbinden();
      });
      el.addEventListener("keydown", ev => { if (ev.key === "Enter" && ev.target.matches("#wlan-pw, #wlan-ssid")) verbinden(); });
      await laden();
      suchen();
      timer = abfrageTakt(laden, 3000);
    },
    abbauen() { clearInterval(timer); el = null; },
  };
}
