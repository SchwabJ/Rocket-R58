// Gruppenseiten der Einstellungen (Konzept §3.1/§3.2), eine Datei für alle: Zeilen, die auf Unterseiten führen.
//   an-der-maschine   „Geräte“: Displays, Unterbodenlicht, Töne, Status-LED, Mühle, beide Waagen (wie am großen Display unter Menü › Geräte)
//   verbindungen      Apple Home, WLAN, MQTT, Kennwort, System
//   technik-service   Strom und Fühler, Regler, Sicherheitsgrenzen, Anschlüsse, Diagnose, Service, Inbetriebnahme, Einrichtung, Entwickler;
//                     auf der Originalplatine stattdessen „Hauptplatine“ mit Fehler, Diagnose und Service
//   entwickler        Analyse, Werte und Journal, Alle Regeln, Admin
//   sichern-handbuch  Einstellungen sichern, Handbuch
// Es erscheinen nur Zeilen, die es auf dieser Maschine gibt (Ersatzplatine, eigene Software der Originalplatine, Apple Home).
import { S, esc, setHTML, zahl, api, darfSenden, ohneDisplay, abfrageTakt } from "../app.js";
import { regelDa, ersatzDa, originalDa, lichtDa, regel, SCHRITT, fehltHier } from "../regel.js";
import { I, schalter, mitInfo, SYMBOL } from "../ui.js";
import { muehleLaden } from "../muehle.js";
import { STAND, ENDE, waageLaden, waageDosisLaden, waageJetzt, waageAus, waagenName } from "../waage.js";
import { geraeteBinden } from "../geraete.js";
import { zugang } from "../zugang.js";
import { platineSeiten } from "../platine_fehlerstand.js";
import { platineDa, platineEigen, platineLaden, cnpDa, P } from "../platine.js";
import { t as tr } from "../sprache.js";

/** Zeile, die auf eine Unterseite führt; symbol (optional, aus SYMBOL in ui.js) steht links wie im Entwurf A_app_einstellungen.png. */
export const link = (href, t, sub, symbol) => `<a class="zeile tipp${symbol ? " mit-symbol" : ""}" href="${href}">${symbol ? `<span class="symbol">${symbol}</span>` : ""}<span class="links"><span class="titel">${esc(t)}</span>${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span><span class="r">${I.chev}</span></a>`;
const liste = (zeilen, titel) => {
  const z = zeilen.filter(Boolean);
  return z.length ? `${titel ? `<h2>${esc(titel)}</h2>` : titel === "" ? '<div class="abstand"></div>' : ""}<div class="liste">${z.join("")}</div>` : "";
};
/** Stand der Einrichtung in Worten (Ersatzplatine). */
export function einrichtungText() {
  const r = regel(), z = r?.zustand?.nr;
  return r?.schritt?.nr ? tr("{a} läuft", { a: SCHRITT[r.schritt.nr] }) : z === 2 ? tr("noch nicht abgeschlossen") : r?.flags?.einrichtung_offen ? tr("nicht abgeschlossen") : tr("abgeschlossen");
}

/** Aus kommt sofort. Wieder an braucht einen Neustart des ESP, und den nur, solange niemand gekoppelt ist (n_funk.h). */
function bluetooth(regeln) {
  if (!regeln || !S.rdef["funk.bluetooth"]) return "";
  const an = regeln["funk.bluetooth"] !== "aus", laeuft = S.system?.n?.bluetooth;
  const info = mitInfo(tr("Bluetooth"), tr("Bluetooth braucht die Maschine nur für die erste Verbindung mit Apple Home. Danach ist es von selbst aus, und das WLAN läuft außer im Standby ohne Stromsparen: So kommen die Werte der Waage schneller an. Schaltest du es hier aus, läuft es nie, und die erste Verbindung geht über das WLAN. Zum Wiedereinschalten startet der ESP bei Bedarf kurz neu, nie während eines Bezugs."));
  return `<div class="zeile"><span class="links"><span class="titel">${info}</span><span class="sub">${!an && !laeuft ? tr("aus") : laeuft ? tr("bei Bedarf, gerade an") : tr("bei Bedarf, gerade aus")}</span></span>
    <span class="r">${schalter(an, tr("Bluetooth"), `data-regel-setzen="funk.bluetooth" data-wert="${an ? "aus" : "bedarf"}"`)}</span></div>`;
}

const muehleText = m => !m ? "" : !m.eingerichtet ? tr("nicht eingerichtet") : m.anzeige === 3 ? tr("antwortet nicht") : m.anzeige === 2 ? tr("An") : tr("Aus");
/** „eingebaut“ ist die fest eingebaute Waage der Ersatzplatine, dann steht kein Name: der gilt nur für Funk */
function waageText(w) {
  if (waageJetzt()?.quelle === "platine") return tr("eingebaut");
  return [w?.eingerichtet && (waagenName(w) || tr("unbekannt")), w?.verbunden && waageAus() ? ENDE.aus : w && STAND[w.zustand]].filter(Boolean).join(" · ");
}

const INHALT = {
  "an-der-maschine": d => {
    const v = id => d.regeln?.[id], pz = id => v(id) == null ? null : `${zahl(v(id))} %`;
    const da = ersatzDa();
    const anz = [pz("anzeige.helligkeit_tag") && tr("Helligkeit {a}", { a: pz("anzeige.helligkeit_tag") }), pz("anzeige.helligkeit_nacht") && tr("nachts {a}", { a: pz("anzeige.helligkeit_nacht") })].filter(Boolean).join(", ");
    const modus = { aus: "aus", fest: tr("feste Farbe"), zustand: tr("nach Zustand") }[v("licht.modus")];
    return liste([
      (!ohneDisplay() || lichtDa()) && link("#/anzeige", tr("Großes Display"), anz || tr("Helligkeit, Nachtzeit, Sperre"), SYMBOL.display),
      da && S.rdef["licht.modus"] && link("#/licht", tr("Unterbodenlicht"), modus || "", SYMBOL.licht),
      da && S.rdef["summer.modus"] && link("#/toene", tr("Töne"), v("summer.modus") === "aus" ? "aus" : pz("summer.lautstaerke") ? tr("Lautstärke {a}", { a: pz("summer.lautstaerke") }) : "", SYMBOL.ton),
      originalDa() && S.rdef["mini.an"] && link("#/mini", tr("Kleines Display"), v("mini.an") === "aus" ? "aus" : tr("Shot-Timer, Heizen, Pumpe"), SYMBOL.klein),
      da && S.rdef["mini.protokoll"] && link("#/mini", tr("Mini-Display"), v("mini.protokoll") === "keins" ? tr("kein Protokoll gewählt") : String(v("mini.protokoll") ?? ""), SYMBOL.klein),
      lichtDa() && S.rdef["led.an"] && link("#/status-led", tr("Status-LED"), v("led.an") == null ? "" : v("led.an") === "an" ? tr("An") : tr("Aus"), SYMBOL.led),
      link("#/muehle", tr("Mühle"), muehleText(d.muehle), SYMBOL.muehle),
      regelDa() && link("#/waage", tr("Waage unter der Tasse"), waageText(d.waage), SYMBOL.waage),
      // Ein ESP ohne zweite Waage antwortet nicht: dann fehlt die Zeile
      regelDa() && d.zweite && link("#/waage-siebtraeger", tr("Waage für den Siebträger"), d.zweite.eingerichtet ? waagenName(d.zweite) || tr("unbekannt") : STAND.aus, SYMBOL.waage),
    ]);
  },
  verbindungen: d => {
    const n = d.matter?.controller_anzahl || 0, ssid = S.system?.n?.wlan?.ssid;
    return liste([
      d.matter && link("#/home", "Apple Home", d.matter.gekoppelt === undefined ? "" : d.matter.gekoppelt ? `${tr("verbunden, {n}", { n })} ${n === 1 ? tr("Steuerung") : tr("Steuerungen")}` : tr("nicht verbunden, Code scannen")),
      link("#/wlan", tr("WLAN"), ssid ? tr("verbunden mit {ssid}", { ssid }) : tr("nicht verbunden")),
      bluetooth(d.regeln),
      d.mqtt && link("#/mqtt", "MQTT", !d.mqtt.eingerichtet ? tr("für Home Assistant und andere") : d.mqtt.verbunden ? tr("verbunden") : tr("nicht verbunden")),
      link("#/zugang", tr("Kennwort"), d.zugang ? d.zugang.kennwort ? tr("gesetzt") : tr("keins") : ""),
      link("#/system", tr("System"), [tr("Firmware"), S.system?.leitung?.platine && !ohneDisplay() && tr("Platine"), !regelDa() && tr("Uhr")].filter(Boolean).join(", ")),
    ]);
  },
  "technik-service": () => {
    const da = regelDa(), er = ersatzDa(), darf = darfSenden();
    return liste([   // Originalplatine mit eigener Software, oder sie kommt erst noch darauf (dann ohne regelDa)
      (platineDa() || cnpDa()) && link("#/platine-software", tr("Software der Hauptplatine"), { programm: P.software?.laeuft?.version && tr("Version {version}", { version: P.software.laeuft.version }), lader: tr("wartet auf Software"), original: tr("Rockets Software") }[P.software?.modus] || tr("Version und Update")),
      platineEigen() && link("#/platine-einrichtung", tr("Hauptplatine einrichten"), tr("Schritt für Schritt prüfen")),
      ...(platineSeiten() ? [
        link("#/fehler", tr("Fehler"), tr("Bedeutung, Prüfschritte, Verlauf")),
        link("#/platine-diagnose", tr("Diagnose"), tr("Leitungen, Takt, Fühler, Bericht")),
        link("#/platine-service", tr("Service"), darf ? tr("Ausgänge einzeln schalten, Neustart") : tr("Fühler, Sonde, Hebel"))] : []),
    ], tr("Hauptplatine")) + (da ? liste([
      er && link("#/fuehler", tr("Strom und Fühler"), tr("Stromgrenze, Kennlinien, Drücke, Waage")),
      link("#/regler", tr("Regler"), darf ? er ? tr("Verlauf live, Reglerwerte, Selbstabstimmung") : tr("Anlernen, Verlauf live, Reglerwerte") : tr("Verlauf live")),
      darf && link("#/sicherheit", tr("Sicherheitsgrenzen"), er ? tr("feste Grenzen, Abschaltgrenzen") : tr("Abschaltgrenzen der Kessel")),
      er && link("#/anschluesse", tr("Anschlüsse"), tr("Stecker und Pins mit Livewerten")),
    ], tr("Maschine")) : "") + (er ? liste([
      link("#/diagnose", tr("Diagnose"), tr("Warnungen, Heizstrom, Neustarts")),
      link("#/service", tr("Service"), tr("Ausgänge, Rohwerte, Fehler, Update")),
      link("#/inbetrieb", tr("Inbetriebnahme"), tr("Ausgänge einzeln prüfen")),
      link("#/einrichtung", tr("Einrichtung"), einrichtungText()),
    ], tr("Prüfen und Einrichten")) : "") + liste([link("#/entwickler", tr("Entwickler"), da ? tr("Werte, alle Regeln, Admin") : tr("Analyse, Werte, alle Regeln, Admin"))], da || platineSeiten() ? tr("Für Entwickler") : undefined);
  },
  entwickler: () => liste([
    !regelDa() && link("#/analyse", tr("Analyse"), tr("Rohdaten der Leitung, Marken")),   // Rohdaten gibt es nur von der Originalsoftware
    link("#/technik", tr("Werte und Journal"), tr("Leitung, alle Werte, Ereignisse")),
    link("#/regeln", tr("Alle Regeln"), tr("jede Einstellung mit Bereich")),
    link("#/admin", tr("Admin"), tr("Sicherung, Neustart, Update, Betrieb")),
  ]),
  "sichern-handbuch": () => regelDa() ? liste([
    link("#/sichern", tr("Einstellungen sichern"), tr("als Datei laden und wieder einspielen")),
    link("#/handbuch", tr("Handbuch"), ersatzDa() ? tr("Einstellungen, Fehler, Stecker") : tr("Anleitung, Einstellungen")),
  ]) : fehltHier(regelDa),
};
// Welche Daten eine Gruppe für ihre Untertitel braucht
const BRAUCHT = { "an-der-maschine": ["regeln", "geraete"], verbindungen: ["regeln", "matter", "mqtt", "zugang"], "technik-service": ["platine"] };

export function seite(art) {
  let el, timer;
  const d = {};
  function zeichnen() { if (el) setHTML(el, INHALT[art](d)); }
  async function system() { try { S.system = await api("/api/v1/system"); zeichnen(); } catch { /* letzter Stand bleibt */ } }
  /** Mühle und Waagen ändern ihren Stand von selbst */
  async function geraete() {
    const [m, w, z] = await Promise.all([muehleLaden(), regelDa() && waageLaden(), regelDa() && waageDosisLaden()]);
    d.muehle = m || d.muehle; d.waage = w || d.waage; d.zweite = z || d.zweite;
    zeichnen();
  }
  return {
    async aufbauen(e) {
      el = e;
      geraeteBinden(el, r => { d.regeln = r; zeichnen(); setTimeout(system, 6000); });   // der ESP stellt sein Bluetooth alle 5 s
      zeichnen();
      const b = BRAUCHT[art] || [];
      if (b.includes("regeln")) { try { d.regeln = await api("/api/v1/regeln"); } catch { /* bleibt */ } }
      if (b.includes("geraete")) { zeichnen(); await geraete(); timer = abfrageTakt(geraete, 5000); }
      if (b.includes("matter")) { try { d.matter = await api("/api/v1/matter", { still: true }); } catch (e) { d.matter = e.status === 401 ? {} : null; } }
      if (b.includes("mqtt")) { try { d.mqtt = await api("/api/v1/mqtt"); } catch { d.mqtt = null; } }
      if (b.includes("zugang")) { try { d.zugang = await zugang(); } catch { /* bleibt */ } }
      if (art === "verbindungen") await system();
      if (b.includes("platine")) await platineLaden();
      zeichnen();
    },
    zustand() { zeichnen(); },
    abbauen() { clearInterval(timer); },
  };
}
