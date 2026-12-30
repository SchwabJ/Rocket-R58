// Reiter „Einstellungen“ (früher „Mehr“, Konzept §3.1): oben die Pflegekarte, nur wenn etwas fällig ist (mit „Erledigt“),
// darunter die Gruppen: Maschine (Zeitplan, Temperaturen und Eco, Wasser und Bezug, Geräte mit Displays, Mühle und Waagen,
// Erinnerungen), System (Verbindungen, Technik und Service,
// Sichern und Handbuch). Alles Technische liegt eine Ebene tiefer in „Technik und Service“.
import { S, esc, setHTML, api, absichtSenden, laufendFuer, AUSSEHEN, darfSenden, ohneDisplay, abfrageTakt, zeitplanStand } from "../app.js";
import { regelDa, ersatzDa, lichtDa } from "../regel.js";
import { DREH, SYMBOL, gruppenKopf } from "../ui.js";
import { link } from "./gruppe.js";
import { einheit, druckEinheit } from "../einheiten.js";
import { t as tr } from "../sprache.js";

export default function seite() {
  let el, timer, regeln = null, wartung = null, matter;

  function pflege() {
    const f = (wartung?.wartungen || []).filter(x => x.verwertbar && x.faellig);
    if (!f.length) return "";
    const lauf = laufendFuer("wartung_erledigt");
    return `<div class="liste pflege">${f.map(x => `<div class="zeile"><span class="links"><span class="titel pflege-titel">${esc(x.label)}</span><span class="sub heiztf">${tr("fällig")}</span></span>
      <span class="r">${lauf?.zustand === "ausstehend" && lauf.wert === x.art ? DREH : `<button class="knopf klein" data-pflege="${esc(x.art)}">${tr("Erledigt")}</button>`}</span></div>`).join("")}</div><div class="luecke"></div>`;
  }
  // Überschrift der Gruppe nur, wo das Aussehen sie zeichnet (Glimmlicht); in Klar und Crema trennt der Abstand
  const liste = (titel, z) => { const l = z.filter(Boolean); return l.length ? `${titel ? gruppenKopf(titel) : ""}<div class="liste">${l.join("")}</div>` : ""; };
  function gruppen() {
    const v = id => regeln?.[id], da = regelDa(), er = ersatzDa();
    const erin = [[tr("Rückspülen"), "wartung.rueckspuelen_bezuege"], [tr("Filter"), "wartung.filter_monate"], [tr("Entkalken"), "wartung.entkalken_monate"]]
      .filter(([, id]) => v(id)).map(([t]) => t);
    const geraete = [(!ohneDisplay() || lichtDa()) && tr("Displays"), er && S.rdef["licht.modus"] && tr("Licht"), er && S.rdef["summer.modus"] && tr("Töne"), tr("Mühle"), da && tr("Waagen")].filter(Boolean);
    const verb = [matter && "Apple Home", tr("WLAN"), "MQTT", tr("System")].filter(Boolean);
    const name = id => AUSSEHEN[v(id)] || AUSSEHEN.A;
    return [
      liste("", [link("#/aussehen", tr("Aussehen"), `${tr("App {a}", { a: name("web.aussehen") })}${ohneDisplay() ? "" : ` · ${tr("Display {a}", { a: name("anzeige.aussehen") })}`}`, SYMBOL.palette),
        S.rdef["anzeige.temperatur"] && link("#/region", tr("Region"), `${einheit()} · ${druckEinheit()}`, SYMBOL.welt)]),
      liste(tr("Maschine"), [darfSenden() && link("#/zeitplan", tr("Zeitplan"), zeitplanStand().text, SYMBOL.kalender),
        link("#/temperaturen", tr("Temperaturen und Eco"), darfSenden() ? tr("Soll, Aufheizen, Absenken, Standby") : tr("Soll"), SYMBOL.thermo),
        da && darfSenden() && link("#/wasser", tr("Wasser und Bezug"), er ? tr("Füllen, Pumpe, Spülen") : tr("Füllen, Bezug, Pumpe"), SYMBOL.tropfen),
        link("#/an-der-maschine", tr("Geräte"), geraete.join(", "), SYMBOL.display),
        link("#/erinnerungen", tr("Erinnerungen"), regeln ? (erin.length ? erin.join(", ") : tr("keine eingestellt")) : "", SYMBOL.glocke)]),
      liste(tr("System"), [link("#/verbindungen", tr("Verbindungen"), verb.join(", "), SYMBOL.haus),
        link("#/technik-service", tr("Technik und Service"), da ? (darfSenden() ? tr("Sicherheit, Regler, Diagnose") : tr("Regler, Diagnose, Service")) : tr("Werte, Regeln, Admin"), SYMBOL.zahnrad),
        da && darfSenden() && link("#/sichern-handbuch", tr("Sichern und Handbuch"), tr("Datei laden, Anleitung"), SYMBOL.kiste)]),
    ].filter(Boolean).join(`<div class="luecke"></div>`);
  }
  function zeichnen() {
    if (!el) return;
    setHTML(el, `<h1>${tr("Einstellungen")}</h1><div class="eng">${pflege()}${gruppen()}</div>`);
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
      timer = abfrageTakt(laden, 15000);
    },
    zustand() { zeichnen(); },
    abbauen() { clearInterval(timer); },
  };
}
