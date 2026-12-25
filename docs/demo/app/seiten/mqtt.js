// Unterseite „MQTT“ (Einstellungen › Verbindungen): Server für Home Assistant, Homebridge und andere (main/mqtt_n.c). Ab Werk aus.
// Das Passwort kommt nie vom Gerät zurück: ein leeres Feld heißt „unverändert“.
import { esc, setHTML, api, toast, abfrageTakt } from "../app.js";
import { schalter, kopfInfo, blatt } from "../ui.js";
import { t } from "../sprache.js";

const INFO = t("Home Assistant findet die Maschine nach dem Verbinden von selbst, mit Schaltern, Temperaturen und Meldungen.\nFür Homebridge gibt es ein eigenes Plugin, das ohne MQTT auskommt.\nServer: Adresse oder Name des MQTT-Servers, zum Beispiel des Rechners, auf dem Home Assistant läuft. Ohne Verschlüsselung geht nur ein Server im eigenen Netz.\nWer auf diesem Server schreiben darf, darf auch die Maschine bedienen.");
const FALSCH = { server: t("Der Server stimmt nicht."), port: t("Der Port stimmt nicht."), benutzer: t("Der Benutzer ist zu lang."), passwort: t("Das Passwort ist zu lang."), basis: t("Das Thema stimmt nicht."), name: t("Der Name stimmt nicht.") };

export default function seite() {
  let el, stand = null, tls = null, auf = false, timer, gebaut = "";
  const v = id => el.querySelector("#" + id)?.value.trim() ?? "";
  const mitTls = () => tls ?? !!stand?.tls;

  const oben = () => !stand.eingerichtet ? "" : `<div class="liste"><div class="zeile"><span class="links"><span class="titel">${esc(stand.server)}</span>
    <span class="sub">${stand.verbunden ? t("verbunden") : esc(stand.fehler || t("verbindet …"))}</span></span></div></div>`;
  function formular() {
    const feld = (id, titel, wert, platz, art = "text", mehr = "") => `<label class="zeile wlan-feld"><span class="titel">${titel}</span>
      <input id="${id}" type="${art}" autocomplete="off" autocapitalize="off" autocorrect="off" spellcheck="false" placeholder="${esc(platz)}" value="${esc(wert)}" ${mehr}></label>`;
    return `<form>${stand.eingerichtet ? "" : kopfInfo(t("Server"), INFO)}<div class="liste">
      ${feld("mq-server", t("Server"), stand.server, t("192.168.… oder Name"))}
      ${feld("mq-port", t("Port"), stand.eingerichtet ? stand.port : "", mitTls() ? "8883" : "1883", "text", 'inputmode="numeric" maxlength="5"')}
      <div class="zeile"><span class="titel">${t("Verschlüsselt (TLS)")}</span>${schalter(mitTls(), t("Verschlüsselt (TLS)"), "data-tls")}</div>
      ${feld("mq-benutzer", t("Benutzer"), stand.benutzer, t("falls gesetzt"))}
      ${feld("mq-passwort", t("Passwort"), "", stand.passwort_da ? "gespeichert" : t("falls gesetzt"), "password")}
      ${feld("mq-name", t("Name"), stand.name, "Rocket R58")}</div>
      <div class="wlan-knoepfe"><button class="knopf haupt">${t("Speichern")}</button>${stand.eingerichtet ? '<button type="button" class="wlan-textknopf" data-entfernen>' + t("MQTT ausschalten") + '</button>' : ""}</div></form>`;
  }
  // Das Formular nur neu bauen, wenn sich Gespeichertes ändert: Sonst verlöre das iPhone beim Tippen den Fokus
  function zeichnen() {
    if (!el || !stand) return;
    setHTML(el.querySelector('[data-teil="oben"]'), stand.eingerichtet ? `${kopfInfo(t("Verbindung"), INFO)}${oben()}` : "");
    const art = JSON.stringify([stand.eingerichtet, stand.server, stand.port, stand.tls, stand.benutzer, stand.passwort_da, stand.name, auf]);
    if (art === gebaut) return;
    gebaut = art;
    el.querySelector('[data-teil="form"]').innerHTML = !stand.eingerichtet || auf ? formular()
      : '<div class="wlan-knoepfe"><button type="button" class="wlan-textknopf" data-aendern>' + t("Ändern") + '</button></div>';
  }
  async function laden() {
    try { stand = await api("/api/v1/mqtt"); } catch (e) {
      if (!stand) setHTML(el.querySelector('[data-teil="oben"]'), `<div class="karte"><p class="lesetext">${e.status === 404 ? t("Diese Software hat kein MQTT.") : t("Keine Verbindung zum Gerät.")}</p></div>`);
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
        if (!v("mq-server")) return toast(t("Bitte den Server eintragen."), true);
        const port = v("mq-port");
        if (port && !/^\d{1,5}$/.test(port)) return toast(FALSCH.port, true);
        const k = { aktion: "einrichten", server: v("mq-server"), port: Number(port) || 0, tls: mitTls(), benutzer: v("mq-benutzer") };
        if (v("mq-name")) k.name = v("mq-name");
        const pw = el.querySelector("#mq-passwort").value;
        if (pw) k.passwort = pw;
        senden(k, t("Gespeichert"));
      });
      el.addEventListener("click", e => {
        const s = e.target.closest("[data-tls]");
        if (s) {
          tls = !mitTls();
          s.outerHTML = schalter(tls, t("Verschlüsselt (TLS)"), "data-tls");
          const p = el.querySelector("#mq-port");
          p.placeholder = tls ? "8883" : "1883";
          if (p.value === (tls ? "1883" : "8883")) p.value = "";
          return;
        }
        if (e.target.closest("[data-aendern]")) { auf = true; zeichnen(); return; }
        if (e.target.closest("[data-entfernen]")) blatt(`<div class="blatt-kopf"><button data-b="zu">${t("Abbrechen")}</button><span class="blatt-titel">${t("MQTT ausschalten?")}</span><span class="blatt-platz"></span></div>
          <div class="wlan-knoepfe"><button type="button" class="knopf haupt" data-b="weg">${t("Ausschalten")}</button></div>`, async was => { if (was === "weg") await senden({ aktion: "entfernen" }, t("MQTT ist aus")); return false; });
      });
      await laden();
      timer = abfrageTakt(laden, 3000);
    },
    abbauen() { clearInterval(timer); el = null; },
  };
}
