// Seite „Zeitplan“ (Maschine › Zeitplan, früher Reiter „Pläne“): Zeitplan an/aus, Abwesend mit Datum, Pläne mit Schaltern,
// Bearbeiten in einem Blatt. „Standby bei Pause“ steht unter Einstellungen › Temperaturen und Eco.
import { S, esc, setHTML, uhr, tagText, w, api, absichtSenden, toast, darfSenden } from "../app.js";
import { I, schalter, blatt, laeuftNoch, nurAnzeige } from "../ui.js";

const TAGE = ["Mo", "Di", "Mi", "Do", "Fr", "Sa", "So"];
const erst = t => t ? t[0].toUpperCase() + t.slice(1) : t;

function tageText(t) {
  const s = [...t].sort((a, b) => a - b);
  if (s.join() === "1,2,3,4,5") return "Mo–Fr";
  if (s.join() === "6,7") return "Sa, So";
  if (s.length === 7) return "täglich";
  return s.map(i => TAGE[i - 1]).join(", ") || "kein Tag";
}
function planText(p) {
  if (p.modus === "aus") return `${tageText(p.tage)} · Standby um ${uhr(p.zeit)}`;
  return `${tageText(p.tage)} · ${p.art === "bereit_um" ? "bereit um" : "ein um"} ${uhr(p.zeit)}${p.aus ? ` · aus ${uhr(p.aus)}${p.aus <= p.zeit ? " am Folgetag" : ""}` : ""}${p.modus === "abgesenkt" ? " · kühler" : ""}`;
}

export default function seite() {
  let el, timer, daten = null;

  function kopf() {
    const ab = daten?.abwesend_bis ?? S.zustand?.absichten?.abwesend_bis?.aktuell;
    const aktiv = daten ? daten.aktiv : S.zustand?.absichten?.zeitplan_aktiv?.aktuell;
    let u = "&nbsp;";
    if (ab) u = `Pausiert bis ${esc(new Date(ab).toLocaleDateString("de-DE", { weekday: "short", day: "numeric", month: "numeric" }))}`;
    else if (aktiv === false) u = "Zeitplan ist aus";
    else {
      const p = w("plan.naechster");
      if (p) u = esc(p.art === "ein" ? `Nächster Start ${tagText(p.ms)} ${uhr(p.zeit)}${p.bereit_um ? `, bereit etwa ${uhr(p.bereit_um)}` : ""}` : `Nächstes Standby ${tagText(p.ms)} ${uhr(p.zeit)}`);
      else if (daten) u = "Kein Plan steht an";
    }
    return `<p class="unter-titel">${u}</p>`;
  }
  function steuerung() {
    const aktiv = daten ? daten.aktiv : !!S.zustand?.absichten?.zeitplan_aktiv?.aktuell;
    const ab = daten?.abwesend_bis ?? null;
    const datum = ab ? String(ab).slice(0, 10) : "";
    return `<div class="liste">
      <div class="zeile"><span class="titel">Zeitplan</span><span class="r">${schalter(aktiv, "Zeitplan", `data-zeitplan="${!aktiv}"`, laeuftNoch("zeitplan_aktiv"))}</span></div>
      <div class="zeile"><span class="links"><span class="titel">Abwesend bis</span><span class="sub">${ab ? "Pläne ruhen bis zu diesem Tag" : "pausiert alle Pläne"}</span></span>
        <span class="r">${laeuftNoch("abwesend_bis") ? `<span class="dreh"></span>` : ""}${datum ? `<input type="date" id="p-abwesend" value="${esc(datum)}" aria-label="Abwesend bis">`
          // leer: ein Knopf statt eines leeren Datumsfelds (zeigt sonst „tt.mm.jjjj“); das Feld liegt unsichtbar darüber
          : `<label class="knopf klein datum-knopf">Festlegen<input type="date" id="p-abwesend" aria-label="Abwesend bis"></label>`}</span></div>
      ${ab ? `<div class="zeile tipp" data-abwesend-weg role="button" tabindex="0"><span class="kupfer">Wieder da</span></div>` : ""}
    </div>`;
  }
  function liste() {
    if (!daten) return `<h2>Pläne</h2><p class="leer-satz">Lädt …</p>`;
    const l = daten.plaene || [];
    return `<h2>Pläne</h2><div class="liste">${l.map(p => `<div class="zeile tipp" data-plan="${esc(p.id)}"><span class="links"><span class="titel">${esc(p.name)}</span><span class="sub">${esc(planText(p))}</span></span>
        <span class="r">${schalter(p.aktiv, p.name, `data-plan-aktiv="${esc(p.id)}"`)}${I.chev}</span></div>`).join("")}
      <div class="zeile tipp" data-plan="neu" role="button" tabindex="0"><span class="kupfer">Plan hinzufügen</span></div></div>`;
  }
  function zeichnen() {
    if (!el) return;
    const fokus = document.activeElement?.id === "p-abwesend";
    if (fokus) return;   // Datumsauswahl offen: nicht neu zeichnen
    if (!darfSenden()) { setHTML(el, nurAnzeige()); return; }   // ein Plan könnte die Maschine nicht einschalten
    setHTML(el, kopf() + `<div class="zwei"><div>${steuerung()}</div><div>${liste()}</div></div>`);
  }

  async function speichern(l) {
    try {
      daten = await api("/api/v1/plaene", { methode: "PUT", koerper: { plaene: l } });
      zeichnen();
      return true;
    } catch (e) { toast(e.status === 0 ? "Keine Verbindung zum Gerät." : "Pläne ließen sich nicht speichern.", true); return false; }
  }

  function bearbeiten(id) {
    const neu = id === "neu";
    const p = neu ? { id: "", name: "Neuer Plan", tage: [1, 2, 3, 4, 5], art: "bereit_um", zeit: "07:00", aus: "10:00", modus: "bereit", aktiv: true }
      : JSON.parse(JSON.stringify(daten.plaene.find(x => x.id === id)));
    if (!p) return;
    const erwartet = daten?.erwartet_s;
    const inhalt = () => `<div class="blatt-kopf"><button data-b="zu">Abbrechen</button><span>${neu ? "Neuer Plan" : esc(p.name)}</span><button data-b="sichern" style="font-weight:600">Sichern</button></div>
      <div class="liste"><div class="zeile"><span class="titel">Name</span><span class="r"><input id="pName" class="textfeld" maxlength="40" value="${esc(p.name)}" aria-label="Name"></span></div></div>
      <h2>Tage</h2><div class="tage" id="pTage">${TAGE.map((t, i) => `<button type="button" data-tag="${i + 1}" class="${p.tage.includes(i + 1) ? "an" : ""}" aria-pressed="${p.tage.includes(i + 1)}">${t}</button>`).join("")}</div>
      <h2>Modus</h2><div class="segment" id="pModus">${[["bereit", "Bereit"], ["abgesenkt", "Kühler"], ["aus", "Nur Standby"]].map(([m, t]) => `<button type="button" data-modus="${m}" class="${(p.modus || "bereit") === m ? "an" : ""}">${t}</button>`).join("")}</div>
      ${p.modus === "aus" ? "" : `<div class="segment" id="pArt">${[["bereit_um", "Bereit um"], ["ein_um", "Einschalten um"]].map(([a, t]) => `<button type="button" data-art="${a}" class="${p.art === a ? "an" : ""}">${t}</button>`).join("")}</div>`}
      <div class="liste"><div class="zeile"><span class="titel">${p.modus === "aus" ? "Standby um" : "Uhrzeit"}</span><span class="r"><input id="pZeit" type="time" value="${esc(p.zeit)}" aria-label="Uhrzeit"></span></div>
        ${p.modus === "aus" ? "" : `<div class="zeile"><span class="links"><span class="titel">Standby um</span><span class="sub">leer lassen, wenn sie anbleiben soll</span></span><span class="r"><input id="pAus" type="time" value="${esc(p.aus || "")}" aria-label="Standby um"></span></div>`}</div>
      ${p.modus !== "aus" && p.art === "bereit_um" && erwartet ? `<p class="kartenunter" style="margin:10px 16px 0">Schaltet ${Math.round(erwartet / 60)} min vorher ein.</p>` : ""}
      <p class="hinweis" id="pHinweis"></p>
      ${neu ? "" : `<button class="knopf gefahr" data-b="loeschen">Plan löschen</button>`}`;
    const lesen = b => {
      p.name = b.querySelector("#pName").value.trim() || "Plan";
      p.zeit = b.querySelector("#pZeit").value;
      const a = b.querySelector("#pAus");
      p.aus = a ? (a.value || null) : null;
    };
    const b = blatt(inhalt(), async (was, bl) => {
      if (was === "loeschen") { if (await speichern(daten.plaene.filter(x => x.id !== p.id))) toast(`„${p.name}“ gelöscht`); return false; }
      if (was === "sichern") {
        lesen(bl);
        const hin = bl.querySelector("#pHinweis");
        if (!p.tage.length) { hin.textContent = "Mindestens einen Tag wählen."; return true; }
        if (!p.zeit) { hin.textContent = "Bitte eine Uhrzeit wählen."; return true; }
        if (p.modus === "abgesenkt" && !p.aus) { hin.textContent = "Bitte eine Standby-Zeit wählen."; return true; }
        const l = neu ? [...daten.plaene, p] : daten.plaene.map(x => x.id === p.id ? p : x);
        return !(await speichern(l));
      }
      return false;
    });
    b.addEventListener("click", e => {
      const t = e.target.closest("[data-tag],[data-modus],[data-art]");
      if (!t) return;
      lesen(b);
      if (t.dataset.tag) { const n = Number(t.dataset.tag); p.tage = p.tage.includes(n) ? p.tage.filter(x => x !== n) : [...p.tage, n]; }
      if (t.dataset.modus) { p.modus = t.dataset.modus; if (p.modus === "aus") p.aus = null; }
      if (t.dataset.art) p.art = t.dataset.art;
      b.querySelector(".blatt").innerHTML = inhalt();
    });
  }

  async function laden() {
    try { daten = await api("/api/v1/plaene"); } catch { /* Band */ }
    zeichnen();
  }

  return {
    async aufbauen(e) {
      el = e;
      el.addEventListener("click", async ev => {
        const t = ev.target;
        const z = t.closest("[data-zeitplan]");
        if (z && !z.disabled) { await absichtSenden("zeitplan_aktiv", z.dataset.zeitplan === "true"); setTimeout(laden, 800); return; }
        const pa = t.closest("[data-plan-aktiv]");
        if (pa) { ev.stopPropagation(); await speichern(daten.plaene.map(p => p.id === pa.dataset.planAktiv ? { ...p, aktiv: !p.aktiv } : p)); return; }
        if (t.id === "p-abwesend" && t.closest(".datum-knopf")) { try { t.showPicker?.(); } catch {} return; }
        if (t.closest("[data-abwesend-weg]")) { await absichtSenden("abwesend_bis", null); setTimeout(laden, 800); return; }
        const pl = t.closest("[data-plan]");
        if (pl && daten) bearbeiten(pl.dataset.plan);
      });
      el.addEventListener("change", async ev => {
        if (ev.target.id !== "p-abwesend") return;
        const v = ev.target.value;
        ev.target.blur();
        await absichtSenden("abwesend_bis", v ? `${v}T00:00:00` : null);
        setTimeout(laden, 800);
      });
      zeichnen();
      await laden();
      timer = setInterval(laden, 10000);
    },
    zustand() { zeichnen(); },
    abbauen() { clearInterval(timer); },
  };
}
