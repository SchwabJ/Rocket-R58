// Gruppenseiten der Einstellungen (Konzept §3.1/§3.2), eine Datei für alle: Zeilen, die auf Unterseiten führen.
//   an-der-maschine   Display, Unterbodenlicht, Töne, Mini-Display (Trägerplatine an CN4: nichts davon), Mühle
//   verbindungen      Apple Home, WLAN, MQTT, Kennwort, System
//   technik-service   Strom und Fühler, Regler, Sicherheitsgrenzen, Anschlüsse, Diagnose, Service, Inbetriebnahme, Einrichtung, Entwickler;
//                     auf der Originalplatine stattdessen „Hauptplatine“ mit Fehler, Diagnose und Service
//   entwickler        Analyse, Werte und Journal, Alle Regeln, Admin
//   sichern-handbuch  Einstellungen sichern, Handbuch
// Es erscheinen nur Zeilen, die es auf dieser Maschine gibt (Ersatzplatine, eigene Software der Originalplatine, Apple Home).
import { S, esc, setHTML, zahl, api, darfSenden, ohneDisplay } from "../app.js";
import { regelDa, ersatzDa, originalDa, lichtDa, regel, SCHRITT, fehltHier } from "../regel.js";
import { I } from "../ui.js";
import { muehleLaden } from "../muehle.js";
import { zugang } from "../zugang.js";
import { platineSeiten } from "../platine_fehlerstand.js";
import { platineDa, platineEigen, platineLaden, cnpDa, P } from "../platine.js";

/** Zeile, die auf eine Unterseite führt; symbol (optional, aus SYMBOL in ui.js) steht links wie im Entwurf A_app_einstellungen.png. */
export const link = (href, t, sub, symbol) => `<a class="zeile tipp${symbol ? " mit-symbol" : ""}" href="${href}">${symbol ? `<span class="symbol">${symbol}</span>` : ""}<span class="links"><span class="titel">${esc(t)}</span>${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span><span class="r">${I.chev}</span></a>`;
const liste = (zeilen, titel) => {
  const z = zeilen.filter(Boolean);
  return z.length ? `${titel ? `<h2>${esc(titel)}</h2>` : titel === "" ? '<div class="abstand"></div>' : ""}<div class="liste">${z.join("")}</div>` : "";
};
/** Stand der Einrichtung in Worten (Ersatzplatine). */
export function einrichtungText() {
  const r = regel(), z = r?.zustand?.nr;
  return r?.schritt?.nr ? `${SCHRITT[r.schritt.nr]} läuft` : z === 2 ? "noch nicht abgeschlossen" : r?.flags?.einrichtung_offen ? "nicht abgeschlossen" : "abgeschlossen";
}

const INHALT = {
  "an-der-maschine": d => {
    const v = id => d.regeln?.[id], pz = id => v(id) == null ? null : `${zahl(v(id))} %`;
    const da = ersatzDa();
    const anz = [pz("anzeige.helligkeit_tag") && `Helligkeit ${pz("anzeige.helligkeit_tag")}`, pz("anzeige.helligkeit_nacht") && `nachts ${pz("anzeige.helligkeit_nacht")}`].filter(Boolean).join(", ");
    const modus = { aus: "aus", fest: "feste Farbe", zustand: "nach Zustand" }[v("licht.modus")];
    return liste([
      (!ohneDisplay() || lichtDa()) && link("#/anzeige", "Display", anz || "Helligkeit, Nachtzeit, Sperre"),
      da && S.rdef["licht.modus"] && link("#/licht", "Unterbodenlicht", modus || ""),
      da && S.rdef["summer.modus"] && link("#/toene", "Töne", v("summer.modus") === "aus" ? "aus" : pz("summer.lautstaerke") ? `Lautstärke ${pz("summer.lautstaerke")}` : ""),
      originalDa() && S.rdef["mini.an"] && link("#/mini", "Kleines Display", v("mini.an") === "aus" ? "aus" : "Shot-Timer, Heizen, Pumpe"),
      da && S.rdef["mini.protokoll"] && link("#/mini", "Mini-Display", v("mini.protokoll") === "keins" ? "kein Protokoll gewählt" : String(v("mini.protokoll") ?? "")),
      link("#/muehle", "Mühle", !d.muehle ? "" : !d.muehle.eingerichtet ? "nicht eingerichtet" : d.muehle.anzeige === 3 ? "antwortet nicht" : d.muehle.anzeige === 2 ? "an" : "aus"),
    ]);
  },
  verbindungen: d => {
    const n = d.matter?.controller_anzahl || 0, ssid = S.system?.n?.wlan?.ssid;
    return liste([
      d.matter && link("#/home", "Apple Home", d.matter.gekoppelt === undefined ? "" : d.matter.gekoppelt ? `verbunden, ${n} ${n === 1 ? "Steuerung" : "Steuerungen"}` : "nicht verbunden, Code scannen"),
      link("#/wlan", "WLAN", ssid ? `verbunden mit ${ssid}` : "nicht verbunden"),
      d.mqtt && link("#/mqtt", "MQTT", !d.mqtt.eingerichtet ? "für Home Assistant und andere" : d.mqtt.verbunden ? "verbunden" : "nicht verbunden"),
      link("#/zugang", "Kennwort", d.zugang ? d.zugang.kennwort ? "gesetzt" : "keins" : ""),
      link("#/system", "System", ["Firmware", S.system?.leitung?.platine && !ohneDisplay() && "Platine", !regelDa() && "Uhr"].filter(Boolean).join(", ")),
    ]);
  },
  "technik-service": () => {
    const da = regelDa(), er = ersatzDa(), darf = darfSenden();
    return liste([   // Originalplatine mit eigener Software, oder sie kommt erst noch darauf (dann ohne regelDa)
      (platineDa() || cnpDa()) && link("#/platine-software", "Software der Hauptplatine", { programm: P.software?.laeuft?.version && `Version ${P.software.laeuft.version}`, lader: "wartet auf Software", original: "Rockets Software" }[P.software?.modus] || "Version und Update"),
      platineEigen() && link("#/platine-einrichtung", "Hauptplatine einrichten", "Schritt für Schritt prüfen"),
      ...(platineSeiten() ? [
        link("#/fehler", "Fehler", "Bedeutung, Prüfschritte, Verlauf"),
        link("#/platine-diagnose", "Diagnose", "Leitungen, Takt, Fühler, Bericht"),
        link("#/platine-service", "Service", darf ? "Ausgänge einzeln schalten, Neustart" : "Fühler, Sonde, Hebel")] : []),
    ], "Hauptplatine") + (da ? liste([
      er && link("#/fuehler", "Strom und Fühler", "Stromgrenze, Kennlinien, Drücke, Waage"),
      link("#/regler", "Regler", darf ? er ? "Verlauf live, Reglerwerte, Selbstabstimmung" : "Anlernen, Verlauf live, Reglerwerte" : "Verlauf live"),
      darf && link("#/sicherheit", "Sicherheitsgrenzen", er ? "feste Grenzen, Abschaltgrenzen" : "Abschaltgrenzen der Kessel"),
      er && link("#/anschluesse", "Anschlüsse", "Stecker und Pins mit Livewerten"),
    ], "Maschine") : "") + (er ? liste([
      link("#/diagnose", "Diagnose", "Warnungen, Heizstrom, Neustarts"),
      link("#/service", "Service", "Ausgänge, Rohwerte, Fehler, Update"),
      link("#/inbetrieb", "Inbetriebnahme", "Ausgänge einzeln prüfen"),
      link("#/einrichtung", "Einrichtung", einrichtungText()),
    ], "Prüfen und Einrichten") : "") + liste([link("#/entwickler", "Entwickler", da ? "Werte, alle Regeln, Admin" : "Analyse, Werte, alle Regeln, Admin")], da || platineSeiten() ? "Für Entwickler" : undefined);
  },
  entwickler: () => liste([
    !regelDa() && link("#/analyse", "Analyse", "Rohdaten der Leitung, Marken"),   // Rohdaten gibt es nur von der Originalsoftware
    link("#/technik", "Werte und Journal", "Leitung, alle Werte, Ereignisse"),
    link("#/regeln", "Alle Regeln", "jede Einstellung mit Bereich"),
    link("#/admin", "Admin", "Sicherung, Neustart, Update, Betrieb"),
  ]),
  "sichern-handbuch": () => regelDa() ? liste([
    link("#/sichern", "Einstellungen sichern", "als Datei laden und wieder einspielen"),
    link("#/handbuch", "Handbuch", ersatzDa() ? "Einstellungen, Fehler, Stecker" : "Anleitung, Einstellungen"),
  ]) : fehltHier(regelDa),
};
// Welche Daten eine Gruppe für ihre Untertitel braucht
const BRAUCHT = { "an-der-maschine": ["regeln", "muehle"], verbindungen: ["matter", "mqtt", "zugang"], "technik-service": ["platine"] };

export function seite(art) {
  let el;
  const d = {};
  function zeichnen() { if (el) setHTML(el, INHALT[art](d)); }
  return {
    async aufbauen(e) {
      el = e;
      zeichnen();
      const b = BRAUCHT[art] || [];
      if (b.includes("regeln")) { try { d.regeln = await api("/api/v1/regeln"); } catch { /* bleibt */ } }
      if (b.includes("matter")) { try { d.matter = await api("/api/v1/matter", { still: true }); } catch (e) { d.matter = e.status === 401 ? {} : null; } }
      if (b.includes("mqtt")) { try { d.mqtt = await api("/api/v1/mqtt"); } catch { d.mqtt = null; } }
      if (b.includes("zugang")) { try { d.zugang = await zugang(); } catch { /* bleibt */ } }
      if (b.includes("platine")) await platineLaden();
      if (b.includes("muehle")) d.muehle = await muehleLaden();
      zeichnen();
    },
    zustand() { zeichnen(); },
  };
}
