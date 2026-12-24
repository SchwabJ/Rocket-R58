// Reiter „Kaffee“, Segment „Rezepte“: Rezepte anlegen, ändern, löschen, eines aktiv setzen; je Rezept das Logbuch,
// neueste oben, der beste Eintrag benannt. Das Blatt „Bezug ergänzen“ nutzt auch das Segment „Logbuch“.
// Leere Felder bleiben leer (null): keine Beispielwerte, keine Platzhalterzahlen, nur Beschriftungen.
import { einheit, istF, tWert, tZurueck, gradText } from "../einheiten.js";
import { tText, esc, setHTML, zahl, uhr, datumKurz, api, toast } from "../app.js";
import { einstHolen, vorbruehenKurz } from "../regel.js";
import { I, blatt, rezeptTeile, rezeptName, kaffeeKopf, rezeptMarke, info, mitInfo } from "../ui.js";

// Felder eines Rezepts: [Schlüssel, Beschriftung, Art, Zusatz]
const FELDER = [
  ["kurzname", "Kurzname", "text", 16],
  ["bohne", "Bohne", "text", 40], ["roester", "Röster", "text", 40], ["roestdatum", "Röstdatum", "date"],
  ["getraenk", "Getränk", "text", 24],
  ["dosis_g", "Dosis", "g"], ["ausbeute_g", "Ausbeute", "g"],
  ["ziel_von_s", "Zielzeit von", "s"], ["ziel_bis_s", "Zielzeit bis", "s"],
  ["kaffee_soll", "Kaffee-Soll", "c"], ["dampf_soll", "Dampf-Soll", "c"],
  ["mahlgrad", "Mahlgrad", "text", 16], ["notiz", "Notiz", "text", 120],
];
const F = Object.fromEntries(FELDER.map(f => [f[0], f]));
const EINHEIT = { g: "g", s: "s", c: "°C" };   // „°C“ steht in der gewählten Einheit (einheitText)
const einheitText = art => art === "c" ? einheit() : EINHEIT[art];
const MODUS = { g: "decimal", s: "numeric", c: "numeric" };   // Kern: Gramm in 0,1, Sekunden und °C ganz
const BEWERTUNG = n => `${n} von 5`;

// Das Blatt in Gruppen wie in den iPhone-Einstellungen: [Überschrift, Zeilen, Erklärung hinter ⓘ an der Überschrift];
// „ziel“ = von und bis in einer Zeile. Unter „Zubereitung“ steht das Verhältnis als Wert (kein Hilfesatz).
const GRUPPEN = [
  [null, ["kurzname"]],
  ["Bohne", ["bohne", "roester", "roestdatum"]],
  ["Zubereitung", ["getraenk", "dosis_g", "ausbeute_g", "ziel", "mahlgrad"], "verhaeltnis"],
  ["Temperatur", ["kaffee_soll", "dampf_soll"], "Kaffee 40 bis 100 °C, Dampf 40 bis 126 °C. Das Rezept stellt an der Maschine nichts um."],
  ["Notiz", ["notiz"]],
];

function eingabe([k, titel, art, zusatz], wert, extra = "") {
  if (art === "c" && wert != null) wert = tWert(wert);   // Rezepte speichern ganze °C
  const v = wert == null ? "" : MODUS[art] ? String(wert).replace(".", ",") : String(wert);   // Zahlen mit Komma wie am iPhone
  const modus = MODUS[art] ? ` inputmode="${MODUS[art]}"` : "";
  const max = art === "text" ? ` maxlength="${zusatz * 2}"` : "";
  return `<input id="f-${k}" class="textfeld" type="text"${modus}${max} value="${esc(v)}" autocomplete="off" enterkeyhint="next" aria-label="${esc(titel)}"${extra}>`;
}
const datumText = iso => new Date(iso + "T12:00").toLocaleDateString("de-DE");
const fehlerFeld = '<span class="f-fehler" role="alert"></span>';

function zeileHTML(k, w) {
  if (k === "ziel") return `<div class="zeile eingabe" data-feld="ziel_von_s ziel_bis_s"><span class="titel">Zielzeit</span>
    ${eingabe(F.ziel_von_s, w?.ziel_von_s, ' placeholder="von"')}<span class="einheit-text">–</span>${eingabe(F.ziel_bis_s, w?.ziel_bis_s, ' placeholder="bis"')}<span class="einheit-text">s</span>${fehlerFeld}</div>`;
  if (k === "notiz") return `<div class="zeile eingabe notiz" data-feld="notiz"><textarea id="f-notiz" class="notizfeld" rows="3" maxlength="240" aria-label="Notiz">${esc(w?.notiz ?? "")}</textarea>${fehlerFeld}</div>`;
  if (k === "roestdatum") {
    const v = w?.roestdatum;
    return `<div class="zeile eingabe" data-feld="roestdatum"><span class="titel">Röstdatum</span><span class="r"><label class="${v ? "datum-wert" : "knopf klein"} datum-knopf"><span>${v ? esc(datumText(v)) : "Festlegen"}</span><input type="date" id="f-roestdatum" value="${esc(v || "")}" aria-label="Röstdatum"></label></span>${fehlerFeld}</div>`;
  }
  const f = F[k], [, titel, art] = f;
  return `<div class="zeile eingabe" data-feld="${k}"><label class="titel" for="f-${k}">${esc(titel)}</label>${eingabe(f, w?.[k], k === "kurzname" ? ' placeholder="Pflicht"' : "")}${EINHEIT[art] ? `<span class="einheit-text">${einheitText(art)}</span>` : ""}${fehlerFeld}</div>`;
}

function formularHTML(gruppen, w) {
  return gruppen.map(([titel, keys, zusatz]) => {
    const kopf = !titel ? '<div class="abstand"></div>' : zusatz && zusatz !== "verhaeltnis" ? `<h2>${mitInfo(titel, gradText(zusatz))}</h2>` : `<h2>${esc(titel)}</h2>`;
    return `${kopf}<div class="liste">${keys.map(k => zeileHTML(k, w)).join("")}</div>${zusatz === "verhaeltnis" ? '<p class="liste-wert" id="f-verhaeltnis" aria-live="polite"></p>' : ""}`;
  }).join("");
}

/** Verhalten der Eingabezeilen: Verhältnis rechnen, Datum zeigen, Eingabetaste springt weiter, „Sichern“ erst mit Kurzname. */
function formularBinden(bl) {
  const q = s => bl.querySelector(s);
  const sichern = q("[data-b=sichern]"), name = q("#f-kurzname");
  const zahlAus = id => { const v = q(id)?.value.trim().replace(",", "."); return v ? Number(v) : NaN; };
  const aktualisieren = () => {
    const d = zahlAus("#f-dosis_g"), a = zahlAus("#f-ausbeute_g"), vh = q("#f-verhaeltnis");
    if (vh) vh.textContent = d > 0 && a > 0 ? `Verhältnis 1 : ${zahl(a / d, 1)}` : "";
    if (name && sichern) sichern.disabled = !name.value.trim();
  };
  aktualisieren();
  bl.addEventListener("input", ev => {
    bl.dataset.geaendert = "1";
    const z = ev.target.closest("[data-feld]");
    if (z) { z.classList.remove("ungueltig"); z.querySelector(".f-fehler").textContent = ""; }
    aktualisieren();
  });
  bl.addEventListener("change", ev => {
    if (ev.target.id !== "f-roestdatum") return;
    bl.dataset.geaendert = "1";
    const v = ev.target.value, l = ev.target.closest("label");
    l.className = `${v ? "datum-wert" : "knopf klein"} datum-knopf`;
    l.querySelector("span").textContent = v ? datumText(v) : "Festlegen";
  });
  bl.addEventListener("click", ev => { if (ev.target.id === "f-roestdatum") { try { ev.target.showPicker?.(); } catch {} } });
  bl.addEventListener("keydown", ev => {
    if (ev.key !== "Enter" || ev.target.tagName !== "INPUT" || ev.target.type === "date") return;
    ev.preventDefault();
    const alle = [...bl.querySelectorAll("input.textfeld, textarea")], i = alle.indexOf(ev.target);
    if (alle[i + 1]) alle[i + 1].focus(); else sichern?.click();
  });
}

// Eingaben lesen: leer → null, Zahlen mit Komma oder Punkt; was keine Zahl ist, geht als Text an den Kern (400 mit Grund)
function lesen(b, felder) {
  const o = {};
  for (const [k, , art] of felder) {
    const roh = b.querySelector(`#f-${k}`).value.trim();
    if (!roh) { o[k] = null; continue; }
    if (art === "g" || art === "s" || art === "c") {
      const n = Number(roh.replace(",", "."));
      o[k] = !Number.isFinite(n) ? roh : art === "c" && istF() ? Math.round(tZurueck(n)) : n;
    } else o[k] = roh;
  }
  return o;
}

function fehlerZeigen(b, e) {
  b.querySelectorAll("[data-feld]").forEach(f => { f.classList.remove("ungueltig"); f.querySelector(".f-fehler").textContent = ""; });
  const felder = e?.daten?.felder || {};
  let erstes = null;
  for (const [k, t] of Object.entries(felder)) {
    const f = b.querySelector(`[data-feld~="${k}"]`);
    if (f) { f.classList.add("ungueltig"); f.querySelector(".f-fehler").textContent = t; erstes ??= f; }
  }
  if (erstes) { erstes.scrollIntoView({ block: "center", behavior: "smooth" }); erstes.querySelector("input, textarea")?.focus({ preventScroll: true }); }
  const h = b.querySelector(".hinweis");
  if (h) h.textContent = !e?.status ? "Keine Verbindung zum Gerät." : Object.keys(felder).length ? "" : (e?.daten?.fehler || "Ließ sich nicht speichern.");
}

/** Blatt „Bezug ergänzen“: Dosis, Ausbeute, Mahlgrad, Notiz, Bewertung 1–5, Rezept; „Als bestes übernehmen“.
 *  e: Logbuch-Eintrag, rezepte: Liste aus GET rezepte; fertig(): nach dem Speichern. */
export function eintragBlatt(e, rezepte, fertig) {
  let bewertung = e.bewertung, rezept = e.rezept_id;
  const felder = [F.dosis_g, F.ausbeute_g, F.mahlgrad, F.notiz];
  const geloescht = rezept != null && !rezepte.some(r => r.id === rezept);
  const inhalt = () => `<div class="blatt-kopf"><button data-b="zu">Abbrechen</button><span>Bezug ${e.start_ms != null ? uhr(e.start_ms) : ""} · ${zahl(e.dauer_s)} s</span><button data-b="sichern" style="font-weight:600">Sichern</button></div>
    <p class="kartenunter" style="margin:0 0 8px">${e.start_ms != null ? datumKurz(e.start_ms) : "Uhrzeit unbekannt"} · ${e.kaffee_soll != null ? `Kaffee-Soll ${tText(e.kaffee_soll)}` : "Kaffee-Soll unbekannt"}</p>
    <h2>Rezept</h2><div class="liste"><div class="zeile"><span class="r" style="margin-left:0;flex:1"><select id="f-rezept" class="textfeld" style="flex:1" aria-label="Rezept">
      <option value="">kein Rezept</option>${geloescht ? `<option value="${rezept}" selected>Rezept gelöscht</option>` : ""}
      ${rezepte.map(r => `<option value="${r.id}" ${r.id === rezept ? "selected" : ""}>${esc(rezeptName(r))}</option>`).join("")}</select></span></div></div>
    <h2>Bewertung</h2><div class="tage" id="f-bewertung">${[1, 2, 3, 4, 5].map(n => `<button type="button" data-wert="${n}" class="${n === bewertung ? "an" : ""}" aria-pressed="${n === bewertung}">${n}</button>`).join("")}</div>
    ${formularHTML([["Bezug", ["dosis_g", "ausbeute_g", "mahlgrad"], "verhaeltnis"], ["Notiz", ["notiz"]]], e)}
    <p class="hinweis"></p>
    ${rezept != null && !geloescht ? `<div class="knopf-info"><button class="knopf" data-b="bestes">Als bestes übernehmen</button>${info("Übernimmt Dosis, Ausbeute, Mahlgrad und Kaffee-Soll ins Rezept, soweit gesetzt. Das Zielfenster bleibt.", "Als bestes übernehmen")}</div>` : ""}`;
  const b = blatt(inhalt(), async (was, bl) => {
    if (was !== "sichern" && was !== "bestes") return false;
    const k = lesen(bl, felder);
    // Rezept nur mitsenden, wenn es geändert wurde (ein gelöschtes Rezept nimmt der Kern nicht mehr an)
    const sel = bl.querySelector("#f-rezept").value, neu = sel ? Number(sel) : null;
    if (neu !== rezept) k.rezept_id = neu;
    k.bewertung = bewertung ?? null;
    try {
      await api(`/api/v1/logbuch/${e.nr}`, { methode: "PUT", koerper: k });
      if (was === "bestes") { await api(`/api/v1/logbuch/${e.nr}/bestes`, { methode: "POST" }); toast("Ins Rezept übernommen"); }
    } catch (x) { fehlerZeigen(bl, x); return true; }
    fertig?.();
    return false;
  });
  formularBinden(b);
  b.addEventListener("click", ev => {
    const t = ev.target.closest("#f-bewertung [data-wert]");
    if (!t) return;
    const n = Number(t.dataset.wert);
    bewertung = bewertung === n ? null : n;
    b.querySelectorAll("#f-bewertung button").forEach(x => { const an = Number(x.dataset.wert) === bewertung; x.classList.toggle("an", an); x.setAttribute("aria-pressed", an); });
  });
}

export default function seite() {
  let el, daten = null, offen = null, logbuch = {};

  function rezeptBlatt(r) {
    const neu = !r;
    const inhalt = () => `<div class="blatt-kopf"><button data-b="zu">Abbrechen</button><span>${neu ? "Neues Rezept" : esc(r.kurzname)}</span><button data-b="sichern" style="font-weight:600">Sichern</button></div>
      ${formularHTML(GRUPPEN, r)}<p class="hinweis"></p>
      ${neu ? "" : `<button class="knopf gefahr" data-b="loeschen">Rezept löschen</button>`}`;
    const b = blatt(inhalt(), async (was, bl) => {
      if (was === "loeschen") {
        if (!bl.dataset.sicher) { bl.dataset.sicher = "1"; bl.querySelector("[data-b=loeschen]").textContent = "Wirklich löschen? Einträge im Logbuch bleiben"; return true; }
        try { await api(`/api/v1/rezepte/${r.id}/loeschen`, { methode: "POST" }); toast(`„${r.kurzname}“ gelöscht`); }
        catch (x) { fehlerZeigen(bl, x); return true; }
        offen = null; await laden(); return false;
      }
      if (was !== "sichern") return false;
      const k = lesen(bl, FELDER);
      try {
        const x = neu ? await api("/api/v1/rezepte", { methode: "POST", koerper: k }) : await api(`/api/v1/rezepte/${r.id}`, { methode: "PUT", koerper: k });
        offen = x.id;
      } catch (x) { fehlerZeigen(bl, x); return true; }
      await laden();
      return false;
    });
    formularBinden(b);
  }

  function eintragZeile(e, r) {
    const teile = [e.start_ms != null ? `${datumKurz(e.start_ms)} ${uhr(e.start_ms)}` : "Uhrzeit unbekannt", `${zahl(e.dauer_s)} s`];
    if (e.kaffee_soll != null) teile.push(`Soll ${tText(e.kaffee_soll)}`);
    if (e.dosis_g != null) teile.push(`${zahl(e.dosis_g, e.dosis_g % 1 ? 1 : 0)} g`);
    const rechts = [r?.bestes_nr === e.nr ? "bestes" : "", e.bewertung != null ? BEWERTUNG(e.bewertung) : "ergänzen"].filter(Boolean).join(" · ");
    return `<div class="zeile tipp" data-eintrag="${e.nr}" role="button" tabindex="0"><span class="links"><span class="titel" style="font-size:16px">${teile.map(t => `<span class="nw">${esc(t)}</span>`).join(" · ")}</span>${e.notiz ? `<span class="sub">${esc(e.notiz)}</span>` : ""}</span><span class="r">${esc(rechts)}</span></div>`;
  }

  function rezeptHTML(r) {
    // Zeile wie im Entwurf A_app_rezepte.png: Name groß, darunter Dosis, Ausbeute, Zielzeit und Soll; rechts „Aktiv“ oder ›
    const aktiv = daten.aktiv === r.id, auf = offen === r.id, z = rezeptTeile(r).map(t => `<span class="nw">${esc(t)}</span>`).join(" · ");
    let h = `<div class="zeile tipp rezept${auf ? " offen" : ""}" data-rezept="${r.id}" role="button" tabindex="0" aria-expanded="${auf}">${rezeptMarke(r.kurzname || rezeptName(r))}<span class="links"><span class="titel">${esc(rezeptName(r))}</span><span class="sub">${z || "nur Name"}</span></span>
      <span class="r">${aktiv ? `<span class="marke-aktiv">Aktiv</span>` : I.chev}</span></div>`;
    if (!auf) return h;
    const info = [["Bohne", r.bohne], ["Röster", r.roester], ["Röstdatum", r.roestdatum ? new Date(r.roestdatum + "T12:00").toLocaleDateString("de-DE") : null],
      ["Mahlgrad", r.mahlgrad], ["Notiz", r.notiz]].filter(([, v]) => v != null);
    h += `<div class="aufklapp">${info.map(([t, v]) => `<p class="lesetext" style="margin:4px 0"><span class="leise">${t}</span> ${esc(v)}</p>`).join("")}
      <div class="knopfreihe">${aktiv ? `<button class="knopf klein" data-aktiv="">nicht mehr aktiv</button>` : `<button class="knopf klein haupt" data-aktiv="${r.id}">aktiv setzen</button>`}
      <button class="knopf klein" data-bearbeiten="${r.id}">bearbeiten</button></div></div>`;
    const l = logbuch[r.id];
    h += l == null ? `<div class="aufklapp"><p class="kartenunter">Logbuch wird geladen …</p></div>`
      : !l.length ? `<div class="aufklapp"><p class="kartenunter">Noch kein Bezug mit diesem Rezept.</p></div>`
      : l.map(e => eintragZeile(e, r)).join("");
    return h;
  }

  function zeichnen() {
    if (!el) return;
    const kopf = kaffeeKopf("rezepte", vorbruehenKurz());
    if (!daten) { setHTML(el, kopf + `<p class="leer-satz" style="margin-top:16px">Lädt …</p>`); return; }
    const sp = daten.speicher || {};
    // Erklärung und Stand des Speichers hinter dem ⓘ an „Rezepte“ (Konzept §2 Grundsatz 6), sichtbar bleibt nur die Liste
    const erklaerung = "Ein Rezept hält Bohne, Getränk, Dosis, Zielzeit und Temperatur fest. Bezüge mit aktivem Rezept landen im Logbuch.\n"
      + `${daten.rezepte.length} von ${daten.rezepte_max} Rezepten · Logbuch ${daten.eintraege_belegt} von ${daten.eintraege_max} Einträgen.`
      + (sp.rezepte_bytes_max ? " Ist das Logbuch voll, fällt der älteste Eintrag ohne Bewertung heraus, nie der beste." : "");
    let h = kopf + `<h2>${mitInfo("Rezepte", erklaerung)}</h2>`;
    h += daten.rezepte.length ? `<div class="liste">${daten.rezepte.map(rezeptHTML).join("")}</div>` : `<p class="leer-satz">Noch kein Rezept.</p>`;
    h += `<button class="knopf haupt neues-rezept" data-neu="">Neues Rezept</button>`;
    setHTML(el, h);
  }

  async function logbuchLaden(id) {
    try { logbuch[id] = (await api(`/api/v1/logbuch?rezept=${id}&anzahl=20`)).eintraege; } catch { logbuch[id] ||= []; }
    zeichnen();
  }
  async function laden() {
    try { daten = await api("/api/v1/rezepte"); } catch { /* Band */ }
    logbuch = offen != null && logbuch[offen] ? { [offen]: logbuch[offen] } : {};   // das offene bleibt stehen, bis es neu da ist
    zeichnen();
    if (offen != null && daten?.rezepte.some(r => r.id === offen)) await logbuchLaden(offen);
  }

  return {
    async aufbauen(e) {
      el = e;
      el.addEventListener("click", async ev => {
        const t = ev.target;
        if (t.closest("[data-neu]")) { rezeptBlatt(null); return; }
        const be = t.closest("[data-bearbeiten]");
        if (be) { rezeptBlatt(daten.rezepte.find(r => r.id === Number(be.dataset.bearbeiten))); return; }
        const ak = t.closest("[data-aktiv]");
        if (ak) {
          try { await api("/api/v1/rezepte/aktiv", { methode: "PUT", koerper: { id: ak.dataset.aktiv ? Number(ak.dataset.aktiv) : null } }); }
          catch (x) { toast(!x.status ? "Keine Verbindung zum Gerät." : (x.daten?.fehler || "Ließ sich nicht speichern."), true); }
          await laden(); return;
        }
        const ei = t.closest("[data-eintrag]");
        if (ei) {
          const nr = Number(ei.dataset.eintrag);
          const eintrag = Object.values(logbuch).flat().find(x => x.nr === nr);
          if (eintrag) eintragBlatt(eintrag, daten.rezepte, laden);
          return;
        }
        const r = t.closest("[data-rezept]");
        if (r) {
          const id = Number(r.dataset.rezept);
          offen = offen === id ? null : id;
          zeichnen();
          if (offen != null) await logbuchLaden(offen);
        }
      });
      el.addEventListener("keydown", ev => { if ((ev.key === "Enter" || ev.key === " ") && (ev.target.dataset?.rezept || ev.target.dataset?.eintrag)) { ev.preventDefault(); ev.target.click(); } });
      zeichnen();
      einstHolen(zeichnen, true);
      await laden();
    },
    beiEreignis(art) { if (art === "bezug" && offen != null) setTimeout(() => logbuchLaden(offen), 800); },
    zustand() { einstHolen(zeichnen); zeichnen(); },   // gleiches HTML wird nicht neu gesetzt; ein anderes Aussehen (Medaillons in B) schon
  };
}
