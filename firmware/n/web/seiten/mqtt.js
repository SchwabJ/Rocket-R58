// Unterseite „MQTT“ (Einstellungen › Verbindungen): Server für Home Assistant, Homebridge und andere (main/mqtt_n.c). Ab Werk aus.
// Das Passwort kommt nie vom Gerät zurück: ein leeres Feld heißt „unverändert“.
import { esc, setHTML, api, toast } from "../app.js";
import { schalter, kopfInfo, blatt } from "../ui.js";

const INFO = "Home Assistant findet die Maschine nach dem Verbinden von selbst, mit Schaltern, Temperaturen und Meldungen.\nFür Homebridge gibt es ein eigenes Plugin, das ohne MQTT auskommt.\nServer: Adresse oder Name des MQTT-Servers, zum Beispiel des Rechners, auf dem Home Assistant läuft. Ohne Verschlüsselung geht nur ein Server im eigenen Netz.\nWer auf diesem Server schreiben darf, darf auch die Maschine bedienen.";
const FALSCH = { server: "Der Server stimmt nicht.", port: "Der Port stimmt nicht.", benutzer: "Der Benutzer ist zu lang.", passwort: "Das Passwort ist zu lang.", basis: "Das Thema stimmt nicht.", name: "Der Name stimmt nicht." };

export default function seite() {
  let el, stand = null, tls = null, auf = false, timer, gebaut = "";
  const v = id => el.querySelector("#" + id)?.value.trim() ?? "";
  const mitTls = () => tls ?? !!stand?.tls;

  const oben = () => !stand.eingerichtet ? "" : `<div class="liste"><div class="zeile"><span class="links"><span class="titel">${esc(stand.server)}</span>
    <span class="sub">${stand.verbunden ? "verbunden" : esc(stand.fehler || "verbindet …")}</span></span></div></div>`;
  function formular() {
    const feld = (id, titel, wert, platz, art = "text", mehr = "") => `<label class="zeile wlan-feld"><span class="titel">${titel}</span>
      <input id="${id}" type="${art}" autocomplete="off" autocapitalize="off" autocorrect="off" spellcheck="false" placeholder="${esc(platz)}" value="${esc(wert)}" ${mehr}></label>`;
    return `<form>${stand.eingerichtet ? "" : kopfInfo("Server", INFO)}<div class="liste">
      ${feld("mq-server", "Server", stand.server, "192.168.… oder Name")}
      ${feld("mq-port", "Port", stand.eingerichtet ? stand.port : "", mitTls() ? "8883" : "1883", "text", 'inputmode="numeric" maxlength="5"')}
      <div class="zeile"><span class="titel">Verschlüsselt (TLS)</span>${schalter(mitTls(), "Verschlüsselt (TLS)", "data-tls")}</div>
      ${feld("mq-benutzer", "Benutzer", stand.benutzer, "falls gesetzt")}
      ${feld("mq-passwort", "Passwort", "", stand.passwort_da ? "gespeichert" : "falls gesetzt", "password")}
      ${feld("mq-name", "Name", stand.name, "Rocket R58")}</div>
      <div class="wlan-knoepfe"><button class="knopf haupt">Speichern</button>${stand.eingerichtet ? '<button type="button" class="wlan-textknopf" data-entfernen>MQTT ausschalten</button>' : ""}</div></form>`;
  }
  // Das Formular nur neu bauen, wenn sich Gespeichertes ändert: Sonst verlöre das iPhone beim Tippen den Fokus
  function zeichnen() {
    if (!el || !stand) return;
    setHTML(el.querySelector('[data-teil="oben"]'), stand.eingerichtet ? `${kopfInfo("Verbindung", INFO)}${oben()}` : "");
    const art = JSON.stringify([stand.eingerichtet, stand.server, stand.port, stand.tls, stand.benutzer, stand.passwort_da, stand.name, auf]);
    if (art === gebaut) return;
    gebaut = art;
    el.querySelector('[data-teil="form"]').innerHTML = !stand.eingerichtet || auf ? formular()
      : '<div class="wlan-knoepfe"><button type="button" class="wlan-textknopf" data-aendern>Ändern</button></div>';
  }
  async function laden() {
    try { stand = await api("/api/v1/mqtt"); } catch (e) {
      if (!stand) setHTML(el.querySelector('[data-teil="oben"]'), `<div class="karte"><p class="lesetext">${e.status === 404 ? "Diese Software hat kein MQTT." : "Keine Verbindung zum Gerät."}</p></div>`);
      return;
    }
    zeichnen();
  }
  async function senden(koerper, text) {
    try {
      stand = await api("/api/v1/mqtt", { methode: "POST", koerper });
      toast(text); tls = null; auf = false; gebaut = ""; zeichnen();
    } catch (e) { toast(FALSCH[e.daten?.code] || e.message, true); }
  }
  return {
    async aufbauen(x) {
      el = x;
      el.innerHTML = '<div class="eng"><div data-teil="oben"></div><div data-teil="form"></div></div>';
      el.addEventListener("submit", e => {
        e.preventDefault();
        if (!v("mq-server")) return toast("Bitte den Server eintragen.", true);
        const port = v("mq-port");
        if (port && !/^\d{1,5}$/.test(port)) return toast(FALSCH.port, true);
        const k = { aktion: "einrichten", server: v("mq-server"), port: Number(port) || 0, tls: mitTls(), benutzer: v("mq-benutzer") };
        if (v("mq-name")) k.name = v("mq-name");
        const pw = el.querySelector("#mq-passwort").value;
        if (pw) k.passwort = pw;
        senden(k, "Gespeichert");
      });
      el.addEventListener("click", e => {
        const s = e.target.closest("[data-tls]");
        if (s) {
          tls = !mitTls();
          s.outerHTML = schalter(tls, "Verschlüsselt (TLS)", "data-tls");
          const p = el.querySelector("#mq-port");
          p.placeholder = tls ? "8883" : "1883";
          if (p.value === (tls ? "1883" : "8883")) p.value = "";
          return;
        }
        if (e.target.closest("[data-aendern]")) { auf = true; zeichnen(); return; }
        if (e.target.closest("[data-entfernen]")) blatt(`<div class="blatt-kopf"><button data-b="zu">Abbrechen</button><span class="blatt-titel">MQTT ausschalten?</span><span class="blatt-platz"></span></div>
          <div class="wlan-knoepfe"><button type="button" class="knopf haupt" data-b="weg">Ausschalten</button></div>`, async was => { if (was === "weg") await senden({ aktion: "entfernen" }, "MQTT ist aus"); return false; });
      });
      await laden();
      timer = setInterval(laden, 3000);
    },
    abbauen() { clearInterval(timer); el = null; },
  };
}
