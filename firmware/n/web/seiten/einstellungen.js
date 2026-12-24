// Reiter „Einstellungen“ (früher „Mehr“, Konzept §3.1): oben die Pflegekarte, nur wenn etwas fällig ist (mit „Erledigt“),
// darunter drei Gruppen wie im Entwurf A_app_einstellungen.png: Maschine (Temperaturen und Eco, Wasser und Bezug),
// An der Maschine (Display, Licht, Töne, Mini-Display) und Erinnerungen, System (Verbindungen, Technik und Service,
// Sichern und Handbuch). Alles Technische liegt eine Ebene tiefer in „Technik und Service“.
import { S, esc, setHTML, api, absichtSenden, laufendFuer, AUSSEHEN, darfSenden, ohneDisplay } from "../app.js";
import { regelDa, ersatzDa, lichtDa } from "../regel.js";
import { DREH, SYMBOL, gruppenKopf } from "../ui.js";
import { link } from "./gruppe.js";
import { einheit, druckEinheit } from "../einheiten.js";

export default function seite() {
  let el, timer, regeln = null, wartung = null, matter;

  function pflege() {
    const f = (wartung?.wartungen || []).filter(x => x.verwertbar && x.faellig);
    if (!f.length) return "";
    const lauf = laufendFuer("wartung_erledigt");
    return `<div class="liste pflege">${f.map(x => `<div class="zeile"><span class="links"><span class="titel pflege-titel">${esc(x.label)}</span><span class="sub heiztf">fällig</span></span>
      <span class="r">${lauf?.zustand === "ausstehend" && lauf.wert === x.art ? DREH : `<button class="knopf klein" data-pflege="${esc(x.art)}">Erledigt</button>`}</span></div>`).join("")}</div><div class="luecke"></div>`;
  }
  // Überschrift der Gruppe nur, wo das Aussehen sie zeichnet (Glimmlicht); in Klar und Crema trennt der Abstand
  const liste = (titel, z) => { const l = z.filter(Boolean); return l.length ? `${titel ? gruppenKopf(titel) : ""}<div class="liste">${l.join("")}</div>` : ""; };
  function gruppen() {
    const v = id => regeln?.[id], da = regelDa(), er = ersatzDa();
    const erin = [["Rückspülen", "wartung.rueckspuelen_bezuege"], ["Filter", "wartung.filter_monate"], ["Entkalken", "wartung.entkalken_monate"]]
      .filter(([, id]) => v(id)).map(([t]) => t);
    const amGeraet = [(!ohneDisplay() || lichtDa()) && "Display", er && S.rdef["licht.modus"] && "Licht", er && S.rdef["summer.modus"] && "Töne", er && S.rdef["mini.protokoll"] && "Mini-Display", "Mühle"].filter(Boolean);
    const verb = [matter && "Apple Home", "WLAN", "MQTT", "System"].filter(Boolean);
    const name = id => AUSSEHEN[v(id)] || AUSSEHEN.A;
    return [
      liste("", [link("#/aussehen", "Aussehen", `App ${name("web.aussehen")}${ohneDisplay() ? "" : ` · Display ${name("anzeige.aussehen")}`}`, SYMBOL.palette),
        S.rdef["anzeige.temperatur"] && link("#/region", "Region", `${einheit()} · ${druckEinheit()}`, SYMBOL.welt)]),
      liste("Maschine", [link("#/temperaturen", "Temperaturen und Eco", darfSenden() ? "Soll, Aufheizen, Standby bei Pause" : "Soll", SYMBOL.thermo),
        da && darfSenden() && link("#/wasser", "Wasser und Bezug", er ? "Füllen, Pumpe, Spülen" : "Füllen, Bezug, Pumpe", SYMBOL.tropfen)]),
      liste("Gerät", [link("#/an-der-maschine", "An der Maschine", amGeraet.join(", "), SYMBOL.display),
        link("#/erinnerungen", "Erinnerungen", regeln ? (erin.length ? erin.join(", ") : "keine eingestellt") : "", SYMBOL.glocke)]),
      liste("System", [link("#/verbindungen", "Verbindungen", verb.join(", "), SYMBOL.haus),
        link("#/technik-service", "Technik und Service", da ? (darfSenden() ? "Sicherheit, Regler, Diagnose" : "Regler, Diagnose, Service") : "Werte, Regeln, Admin", SYMBOL.zahnrad),
        da && darfSenden() && link("#/sichern-handbuch", "Sichern und Handbuch", "Datei laden, Anleitung", SYMBOL.kiste)]),
    ].filter(Boolean).join(`<div class="luecke"></div>`);
  }
  function zeichnen() {
    if (!el) return;
    setHTML(el, `<h1>Einstellungen</h1><div class="eng">${pflege()}${gruppen()}</div>`);
  }

  async function laden() {
    try { regeln = await api("/api/v1/regeln"); } catch { /* bleibt */ }
    try { wartung = await api("/api/v1/wartung"); } catch { /* bleibt */ }
    zeichnen();
  }

  return {
    async aufbauen(e) {
      el = e;
      el.addEventListener("click", async ev => {
        const p = ev.target.closest("[data-pflege]");
        if (p) { await absichtSenden("wartung_erledigt", p.dataset.pflege); setTimeout(laden, 1200); }
      });
      zeichnen();
      await laden();
      try { matter = await api("/api/v1/matter", { still: true }); } catch (e) { matter = e.status === 401 ? {} : null; }
      zeichnen();
      timer = setInterval(laden, 15000);
    },
    zustand() { zeichnen(); },
    abbauen() { clearInterval(timer); },
  };
}
