// Seite „Service“ der Hauptplatine: Service an und aus, Ausgänge einzeln durch Halten schalten, dabei die Werte im Blick; darunter
// Neustart und Werkseinstellung. Die Halte-Tasten liegen in einem eigenen Bereich, den Livewerte nie neu zeichnen (platine.js).
import { S, esc, setHTML, toast, darfSenden } from "../app.js";
import { schalter, blatt, kopfInfo, nurAnzeige } from "../ui.js";
import { leseZeile, befehl, zustandNr, ZUSTAND } from "../regel.js";
import { platineApi, takten, halteTaste, halteBinden, halteAktiv } from "../platine.js";
import { leer, fehltPlatine } from "../platine_fehlerstand.js";
import { AUSGAENGE, livewert } from "../platine_diag.js";
import { t, kernText } from "../sprache.js";

export const info = t("Im Service ist die Regelung aus. Jeder Ausgang läuft nur, solange du die Taste hältst, und höchstens so lange, wie die Taste anzeigt.\n")
  + t("Heizungen lässt die Hauptplatine nur mit vollem Dampfkessel und nicht zu heißen Kesseln zu.\nService geht nur aus dem Standby.");
const SERVICE = 11;   // Zustand der Hauptplatine (rr_zustand_t)
const WERTE = ["fuehler.kaffee.grad", "fuehler.dampf.grad", "sonde.zustand", "tank", "hebel"];

export default function seite() {
  let el, takt, binder, d = null, stand = { fehlt: false, meldung: "", getrennt: false }, stellt = null, antwort = "", rahmen = false;
  const teil = n => el.querySelector(`[data-teil="${n}"]`);
  const verbunden = () => d?.esp?.verbunden === true;
  const imService = () => zustandNr() === SERVICE;

  async function laden() {
    try { d = await platineApi("GET", "diagnose"); stand = { fehlt: false, meldung: "", getrennt: false }; }
    catch (e) { stand = { fehlt: e.status === 404, meldung: e.message, getrennt: e.status === 0 }; }
    zeichnen();
  }

  function kopf() {
    const an = imService(), z = ZUSTAND[zustandNr()];
    return `<div class="liste"><div class="zeile"><span class="links"><span class="titel">${t("Service")}</span><span class="sub">${esc(!verbunden() ? t("keine Verbindung zur Platine") : an ? t("Regelung ist aus") : z || "–")}</span></span>
      <span class="r">${schalter(stellt ?? an, t("Service"), `data-service="${!an}"${verbunden() ? "" : " disabled"}`, stellt != null)}</span></div></div>
      ${antwort ? `<p class="pd-antwort" role="alert">${esc(antwort)}</p>` : ""}`;
  }
  let tasten = "";
  function tastenZeichnen() {
    const frei = imService() && verbunden() && !stand.meldung;
    if (tasten === String(frei) || halteAktiv()) return;   // nie unter dem Finger austauschen
    tasten = String(frei);
    teil("tasten").innerHTML = kopfInfo(t("Zum Schalten halten"), t("Der Ausgang geht an, solange du hältst, und beim Loslassen sofort aus. Reißt die Verbindung ab, schaltet die Hauptplatine nach ihrer Zeitgrenze selbst ab."))
      + Object.keys(AUSGAENGE).map(a => halteTaste(a, AUSGAENGE[a], !frei)).join("");
    binder.auffrischen();
  }
  const werte = () => `<h2>${t("Werte jetzt")}</h2><div class="liste">${WERTE.map(p => leseZeile(...livewert(p, d, null))).join("")}</div>`;
  const platine = () => `<h2>${t("Hauptplatine")}</h2><div class="liste">
      <div class="zeile"><span class="links"><span class="titel">${t("Neu starten")}</span></span><span class="r"><button class="knopf klein" data-neustart ${verbunden() ? "" : "disabled"}>${t("Neustart")}</button></span></div>
      <div class="zeile"><span class="links"><span class="titel">${t("Werkseinstellung")}</span><span class="sub">${t("danach neu einrichten")}</span></span><span class="r"><button class="knopf klein gefahr" data-werk ${verbunden() ? "" : "disabled"}>${t("Zurücksetzen")}</button></span></div></div>`;

  function zeichnen() {
    if (!el) return;
    if (antwort && imService()) antwort = "";   // die Ablehnung von vorhin gilt nicht mehr
    const ganz = stand.fehlt ? fehltPlatine() : d || !stand.meldung ? d ? "" : leer("warte", t("Lädt …")) : stand.getrennt ? leer("stumm", t("Keine Verbindung"), t("Der ESP antwortet nicht")) : leer("rot", t("Nicht gelesen"), stand.meldung);
    if (ganz && !halteAktiv()) { rahmen = false; tasten = ""; setHTML(el, ganz); return; }
    if (ganz) return;
    if (!rahmen) {
      el._html = null;
      el.innerHTML = `<div class="zwei"><div><div data-teil="kopf"></div><div data-teil="tasten"></div></div><div><div data-teil="werte"></div><div data-teil="platine"></div></div></div>`;
      rahmen = true; tasten = "";
    }
    const darf = darfSenden();
    setHTML(teil("kopf"), (stand.meldung ? `<p class="pd-alt" role="status">${stand.getrennt ? t("Keine Verbindung, letzter Stand") : esc(kernText(stand.meldung))}</p>` : "") + (darf ? kopf() : nurAnzeige()));
    if (darf) tastenZeichnen();
    setHTML(teil("werte"), werte());
    setHTML(teil("platine"), darf ? platine() : "");
  }

  async function serviceStellen(an) {
    stellt = an; antwort = ""; zeichnen();
    try { await platineApi("POST", "service", { an }); } catch (e) { antwort = e.message; }
    // Der Schalter folgt dem gemeldeten Zustand; bis der da ist (STATUS alle 100 ms, Zustand jede Sekunde), dreht er
    if (!antwort) for (let i = 0; i < 20 && el && imService() !== an; i++) await new Promise(r => setTimeout(r, 150));
    stellt = null;
    zeichnen();
  }
  function werk() {
    blatt(`<div class="blatt-kopf"><span class="blatt-platz"></span><span class="blatt-titel">${t("Werkseinstellung")}</span><button data-b="zu">${t("Abbrechen")}</button></div>
      <div class="pd-frage"><p class="pd-gross">${t("Alles zurücksetzen?")}</p><p class="pd-unter">${t("Heizt erst nach neuer Einrichtung")}</p></div><button class="knopf gefahr" data-b="weiter">${t("Weiter")}</button>`, a => {
      if (a !== "weiter") return;
      blatt(`<div class="blatt-kopf"><span class="blatt-platz"></span><span class="blatt-titel">${t("Wirklich?")}</span><button data-b="zu">${t("Abbrechen")}</button></div>
        <div class="pd-frage"><p class="pd-gross">${t("Lässt sich nicht rückgängig machen")}</p></div><button class="knopf gefahr" data-b="ja">${t("Werkseinstellung laden")}</button>`, async b => {
        if (b !== "ja") return;
        const r = await befehl({ befehl: "werkseinstellung", bestaetigt: true }, { zustand409: t("Geht nur im Standby oder bei einem Fehler, nicht im Service.") });
        if (r) toast(t("Werkseinstellung geladen."));
        return false;
      });
      return false;
    });
  }

  return {
    aufbauen(e) {
      el = document.createElement("div");
      e.append(el);
      binder = halteBinden(el, { beiStand: (a, s) => { if (s.phase === "aus" || s.phase === "abgelehnt" || s.phase === "unbestaetigt") zeichnen(); } });
      el.addEventListener("click", async ev => {
        const s = ev.target.closest("[data-service]");
        if (s && !s.disabled) { serviceStellen(s.dataset.service === "true"); return; }
        if (ev.target.closest("[data-neustart]")) { if (await befehl({ befehl: "neustart" }, { zustand409: t("Neustart geht nur im Standby.") })) toast(t("Die Hauptplatine startet neu.")); return; }
        if (ev.target.closest("[data-werk]")) werk();
      });
      zeichnen();
      takt = takten(laden, 1000);
    },
    zustand() { if (S.zustand) zeichnen(); },
    abbauen() { takt?.aus(); binder?.abbauen(); el = null; },
  };
}
