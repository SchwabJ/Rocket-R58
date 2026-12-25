// Reiter „Kaffee“ › Vorbrühen: die Pumpe läuft kurz, macht Pause, dann folgt der Bezug (ab Hauptplatine 1.12). Schalter, darunter
// nur bei eingeschaltetem Schalter die beiden Zeiten in Sekunden. Die Hauptplatine führt die Werte in ms und nimmt sie jederzeit
// an. Kann sie es nicht (regel.js vorbruehenKann), gibt es im Reiter keine Zeile.
import { setHTML, zahl, toast, abfrageTakt } from "../app.js";
import { regelSeite, regelDa, einstLaden, einstSetzen, EINST, vorbruehenKann, zurEinstellung } from "../regel.js";
import { schalter, stepper, mitInfo } from "../ui.js";
import { halteBinden, haltSchritt } from "../stellen.js";
import { t as tr } from "../sprache.js";

const AN = "vorbruehen_an";
const ZEITEN = [["vorbruehen_ms", tr("Pumpe an")], ["vorbruehen_pause_ms", tr("Pause")]];
const sek = ms => `${zahl(ms / 1000, 1)}\u00a0s`;

function innen() {
  let el, takt, halteEnde, geladen = false;
  const ziel = {}, uhr = {};                 // gewählter, noch nicht bestätigter Wert in ms und die Entprellung je Zeit
  const stand = n => ziel[n] ?? EINST.map[n].wert;

  function zeichnen() {
    if (!el) return;
    if (!vorbruehenKann()) {
      setHTML(el, geladen ? `<p class="leer-satz">${tr("Diese Hauptplatine kann nicht vorbrühen.")}</p>` : `<p class="leer-satz">${tr("Lädt …")}</p>`);
      return;
    }
    const an = !!EINST.map[AN].wert;
    setHTML(el, `<div class="liste"><div class="zeile" id="ez-${AN}"><span class="links"><span class="titel">${mitInfo(tr("Vorbrühen"), tr("Die Pumpe läuft kurz und befeuchtet den Kaffee, macht Pause, dann folgt der Bezug. Die Shot-Zeit beginnt nach der Pause."))}</span></span>
      <span class="r">${schalter(an, tr("Vorbrühen"), "data-vorbr-an")}</span></div>${an ? ZEITEN.map(([n, t]) =>
      `<div class="zeile" id="ez-${n}"><span class="links"><span class="titel">${t}</span></span><span class="r">${stepper(n, t, `<span data-zeit="${n}">${sek(stand(n))}</span>`, false, "data-vorbr")}</span></div>`).join("") : ""}</div>`);
    zurEinstellung();
  }
  async function senden(n) {
    clearTimeout(uhr[n]);
    delete uhr[n];
    const v = ziel[n];
    if (v === undefined) return;
    if (v !== EINST.map[n]?.wert) await einstSetzen(n, v);
    if (ziel[n] === v) delete ziel[n];       // inzwischen weitergestellt: das neue Ziel bleibt
    zeichnen();
  }
  /** Ein Schritt in Zehntelsekunden; n zählt die Schritte beim Halten (stellen.js). false an der Grenze. */
  function stellen(name, r, n = 0) {
    const e = EINST.map[name];
    if (!e) return false;
    const ist = stand(name) / 100, lo = e.min / 100, hi = e.max / 100;
    if (r < 0 ? ist <= lo : ist >= hi) { toast(tr("Möglich: {a} bis {b} s", { a: zahl(e.min / 1000, 1), b: zahl(e.max / 1000, 1) })); return false; }
    ziel[name] = Math.min(hi, Math.max(lo, haltSchritt(n, ist, r))) * 100;
    zeichnen();
    const z = el.querySelector(`[data-zeit="${name}"]`);   // solange die Taste gedrückt ist, zeichnet setHTML die Liste nicht neu
    if (z) z.textContent = sek(ziel[name]);
    clearTimeout(uhr[name]);
    uhr[name] = setTimeout(() => senden(name), 400);
    return true;
  }
  async function laden() {
    if (await einstLaden()) geladen = true;
    zeichnen();
  }

  return {
    async aufbauen(e) {
      el = e;
      halteEnde = halteBinden(el, "[data-vorbr]", (taste, n) => stellen(taste.dataset.vorbr, Number(taste.dataset.r), n));
      el.addEventListener("click", async ev => {
        const t = ev.target.closest("[data-vorbr]");
        if (t) { stellen(t.dataset.vorbr, Number(t.dataset.r)); return; }
        const s = ev.target.closest("[data-vorbr-an]");
        if (s && !s.disabled) { s.disabled = true; await einstSetzen(AN, EINST.map[AN].wert ? 0 : 1); el._html = null; zeichnen(); }
      });
      zeichnen();
      await laden();
      takt = abfrageTakt(laden, 6000);
    },
    zustand() { zeichnen(); },
    abbauen() {
      clearInterval(takt);
      halteEnde?.();
      for (const n of Object.keys(uhr)) senden(n);   // wer gleich zurückgeht, verliert seinen letzten Tipp nicht
      el = null;
    },
  };
}

export default function seite() { return regelSeite(innen, regelDa, { senden: true }); }
