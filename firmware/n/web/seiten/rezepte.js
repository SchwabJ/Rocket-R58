// Reiter „Kaffee“: Zielmarken und Rezepte anlegen, ändern, löschen, eines aktiv setzen; je Rezept seine Bezüge,
// neueste oben, der beste benannt. Das Blatt „Bezug ergänzen“ nutzt auch Verlauf › Bezüge.
// Leere Felder bleiben leer (null): keine Beispielwerte, keine Platzhalterzahlen, nur Beschriftungen.
import { einheit, istF, tWert, tZurueck } from "../einheiten.js";
import { S, tText, esc, setHTML, zahl, uhr, datumKurz, api, toast } from "../app.js";
import { EINST, einstHolen, einstLaden, vorbruehenKann, vorbruehenKurz, regelDa } from "../regel.js";
import { ENDE, ENDE_INFO, endeArten, endeText, waageDosisLaden, siebWahl } from "../waage.js";
import { kommaFeld, kommaZahl } from "../komma.js";
import { I, blatt, rezeptTeile, rezeptName, rezeptMarke, info, mitInfo, schalter, stepper, zielJetzt } from "../ui.js";
import { halteBinden } from "../stellen.js";
import { zielText } from "../ziel.js";
import { ausgeben, einlesen, planen, dateiname, zuGross, GROSS_TEXT } from "../rezept_datei.js";
import { t as tr, tn, locale, kernText } from "../sprache.js";

// Felder eines Rezepts: [Schlüssel, Beschriftung, Art, Zusatz]
const FELDER = [
  ["kurzname", tr("Kurzname"), "text", 16],
  ["bohne", tr("Bohne"), "text", 40], ["roester", tr("Röster"), "text", 40], ["roestdatum", tr("Röstdatum"), "date"],
  ["getraenk", tr("Getränk"), "text", 24],
  ["dosis_g", tr("Dosis"), "g"], ["ausbeute_g", tr("Ausbeute"), "g"],
  ["ziel_von_s", tr("Shot-Ziel von"), "s"], ["ziel_bis_s", tr("Shot-Ziel bis"), "s"],
  ["kaffee_soll", tr("Kaffee-Soll"), "c"], ["dampf_soll", tr("Dampf-Soll"), "c"],
  ["mahlgrad", tr("Mahlgrad"), "text", 16], ["notiz", tr("Notiz"), "text", 120],
];
const F = Object.fromEntries(FELDER.map(f => [f[0], f]));
const EINHEIT = { g: "g", s: "s", c: "°C" };   // „°C“ steht in der gewählten Einheit (einheitText)
const einheitText = art => art === "c" ? einheit() : EINHEIT[art];
const MODUS = { g: "decimal", s: "numeric", c: "numeric" };   // Kern: Gramm in 0,1, Sekunden und °C ganz
const BEWERTUNG = n => tr("{n} von 5", { n });

// Das Blatt in Gruppen wie in den iPhone-Einstellungen: [Überschrift, Zeilen, Erklärung hinter ⓘ an der Überschrift];
// „ziel“ = von und bis in einer Zeile. Unter „Zubereitung“ steht das Verhältnis als Wert (kein Hilfesatz).
const GRUPPEN = [
  [null, ["kurzname"]],
  [tr("Bohne"), ["bohne", "roester", "roestdatum"]],
  [tr("Zubereitung"), ["getraenk", "dosis_g", "ausbeute_g", "ziel", "mahlgrad"], "verhaeltnis"],
  [tr("Temperatur"), ["kaffee_soll", "dampf_soll"], tr("Kaffee 40 bis 100 °C, Dampf 40 bis 126 °C. „Verwenden“ stellt an der Maschine, was im Rezept steht. Leere Felder bleiben, wie sie sind.")],
  [tr("Notiz"), ["notiz"]],
];

function eingabe([k, titel, art, zusatz], wert, extra = "") {
  if (art === "c" && wert != null) wert = tWert(wert);   // Rezepte speichern ganze °C
  const v = wert == null ? "" : MODUS[art] ? String(wert).replace(".", ",") : String(wert);   // Zahlen mit Komma wie am iPhone
  const modus = MODUS[art] ? ` inputmode="${MODUS[art]}"` : "";
  const max = art === "text" ? ` maxlength="${zusatz * 2}"` : "";
  return `<input id="f-${k}" class="textfeld" type="text"${modus}${max} value="${esc(v)}" autocomplete="off" enterkeyhint="next" aria-label="${esc(titel)}"${extra}>`;
}
const datumText = iso => new Date(iso + "T12:00").toLocaleDateString(locale());
const fehlerFeld = '<span class="f-fehler" role="alert"></span>';

function zeileHTML(k, w) {
  if (k === "ziel") return `<div class="zeile eingabe" data-feld="ziel_von_s ziel_bis_s"><span class="titel">${tr("Shot-Ziel")}</span>
    ${eingabe(F.ziel_von_s, w?.ziel_von_s, ' placeholder="von"')}<span class="einheit-text">–</span>${eingabe(F.ziel_bis_s, w?.ziel_bis_s, ' placeholder="bis"')}<span class="einheit-text">s</span>${fehlerFeld}</div>`;
  if (k === "notiz") return `<div class="zeile eingabe notiz" data-feld="notiz"><textarea id="f-notiz" class="notizfeld" rows="3" maxlength="240" aria-label="${tr("Notiz")}">${esc(w?.notiz ?? "")}</textarea>${fehlerFeld}</div>`;
  if (k === "roestdatum") {
    const v = w?.roestdatum;
    return `<div class="zeile eingabe" data-feld="roestdatum"><span class="titel">${tr("Röstdatum")}</span><span class="r"><label class="${v ? "datum-wert" : "knopf klein"} datum-knopf"><span>${v ? esc(datumText(v)) : tr("Festlegen")}</span><input type="date" id="f-roestdatum" value="${esc(v || "")}" aria-label="${tr("Röstdatum")}"></label></span>${fehlerFeld}</div>`;
  }
  const f = F[k], [, titel, art] = f;
  return `<div class="zeile eingabe" data-feld="${k}"><label class="titel" for="f-${k}">${esc(titel)}</label>${eingabe(f, w?.[k], k === "kurzname" ? ' placeholder="Pflicht"' : "")}${EINHEIT[art] ? `<span class="einheit-text">${einheitText(art)}</span>` : ""}${fehlerFeld}</div>`;
}

function formularHTML(gruppen, w) {
  return gruppen.map(([titel, keys, zusatz, hinweis]) => {
    const kopf = !titel ? '<div class="abstand"></div>' : zusatz && zusatz !== "verhaeltnis" ? `<h2>${mitInfo(titel, kernText(zusatz))}</h2>` : `<h2>${esc(titel)}</h2>`;
    return `${kopf}<div class="liste">${keys.map(k => zeileHTML(k, w)).join("")}</div>${zusatz === "verhaeltnis" ? '<p class="liste-wert" id="f-verhaeltnis" aria-live="polite"></p>' : ""}${hinweis ? `<p class="kartenunter" style="margin:0 0 8px">${esc(hinweis)}</p>` : ""}`;
  }).join("");
}

/** Verhalten der Eingabezeilen: Verhältnis rechnen, Datum zeigen, Eingabetaste springt weiter, „Sichern“ erst mit Kurzname. */
function formularBinden(bl) {
  const q = s => bl.querySelector(s);
  const sichern = q("[data-b=sichern]"), name = q("#f-kurzname");
  const zahlAus = id => { const v = q(id)?.value.trim().replace(",", "."); return v ? Number(v) : NaN; };
  const aktualisieren = () => {
    const d = zahlAus("#f-dosis_g"), a = zahlAus("#f-ausbeute_g"), vh = q("#f-verhaeltnis");
    if (vh) vh.textContent = d > 0 && a > 0 ? tr("Verhältnis 1 : {a}", { a: zahl(a / d, 1) }) : "";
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
    l.querySelector("span").textContent = v ? datumText(v) : tr("Festlegen");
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
    if (f) { f.classList.add("ungueltig"); f.querySelector(".f-fehler").textContent = kernText(t); erstes ??= f; }
  }
  if (erstes) { erstes.scrollIntoView({ block: "center", behavior: "smooth" }); erstes.querySelector("input, textarea")?.focus({ preventScroll: true }); }
  const h = b.querySelector(".hinweis");
  if (h) h.textContent = !e?.status ? tr("Keine Verbindung zum Gerät.") : Object.keys(felder).length ? "" : (kernText(e?.daten?.fehler) || tr("Ließ sich nicht speichern."));
}

// ------------------------------------------------------------------ Vorbrühen im Rezept (nur, wenn die Hauptplatine es kann)
const ZEITEN = [["vorbruehen_ms", tr("Pumpe an"), 500, 8000], ["vorbruehen_pause_ms", tr("Pause"), 500, 10000]];
const sek = ms => `${zahl(ms / 1000, 1)}\u00a0s`;
const rund = (ms, lo, hi) => Math.min(hi, Math.max(lo, Math.round(ms / 100) * 100));
const jetzigeZeit = (k, lo, hi) => rund(EINST.map[k]?.wert ?? lo, lo, hi);

/** Die Wahl Unverändert | Aus | An mit den Zeiten; hält ihren Stand selbst. werte(): die Felder für den Kern. */
function vorbrTeil(w) {
  let wahl = w?.vorbruehen_an == null ? "" : w.vorbruehen_an ? "an" : "aus";
  const zeit = Object.fromEntries(ZEITEN.map(([k, , lo, hi]) => [k, w?.[k] ?? jetzigeZeit(k, lo, hi)]));
  const innen = () => {
    const seg = [["", tr("Unverändert")], ["aus", tr("Aus")], ["an", tr("An")]]
      .map(([v, t]) => `<button type="button" data-vorbr-wahl="${v || "-"}" class="${v === wahl ? "an" : ""}" aria-pressed="${v === wahl}">${t}</button>`).join("");
    const zeilen = wahl !== "an" ? "" : ZEITEN.map(([k, t]) => `<div class="zeile"><span class="links"><span class="titel">${t}</span></span><span class="r">${stepper(k, t, sek(zeit[k]), false, "data-vb")}</span></div>`).join("");
    return `<div class="zeile gestapelt" data-feld="vorbruehen_an vorbruehen_ms vorbruehen_pause_ms"><span class="r"><span class="segment">${seg}</span></span><span class="f-fehler" role="alert"></span></div>${zeilen}`;
  };
  return {
    html: () => `<h2>${mitInfo(tr("Vorbrühen"), tr("„Unverändert“: Beim Verwenden bleibt das Vorbrühen an der Maschine, wie es ist."))}</h2><div class="liste" id="f-vorbr">${innen()}</div>`,
    binden(bl) {
      const zeichnen = () => { bl.querySelector("#f-vorbr").innerHTML = innen(); };
      const schritt = (taste, r) => {
        const [k, , lo, hi] = ZEITEN.find(z => z[0] === taste.dataset.vb), neuW = rund(zeit[k] + r * 500, lo, hi);
        if (neuW === zeit[k]) return false;
        zeit[k] = neuW; bl.dataset.geaendert = "1";
        bl.querySelector(`[data-vb="${k}"]`).closest(".r").querySelector(".wertfeld").textContent = sek(neuW);
        return true;
      };
      halteBinden(bl, "[data-vb]", taste => schritt(taste, Number(taste.dataset.r)));
      bl.addEventListener("click", ev => {
        const s = ev.target.closest("[data-vorbr-wahl]"), t = ev.target.closest("[data-vb]");
        if (s) { wahl = s.dataset.vorbrWahl === "-" ? "" : s.dataset.vorbrWahl; bl.dataset.geaendert = "1"; zeichnen(); }
        else if (t) schritt(t, Number(t.dataset.r));
      });
    },
    werte: () => wahl === "an" ? { vorbruehen_an: true, ...zeit } : { vorbruehen_an: wahl ? false : null, vorbruehen_ms: null, vorbruehen_pause_ms: null },
  };
}

// ------------------------------------------------------------------ Ende des Bezugs im Rezept (nur mit eigener Software)
/** Aus | Gewicht | Brew Ratio | Zeit | Was zuerst eintritt. Zielgewicht und Zeitgrenze sind die Felder „raus“ und „bis“ desselben Rezepts; die
 *  Zeilen zeigen sie gleich mit. Ein älteres Rezept ohne eigene Wahl beginnt mit der, die bisher allgemein galt. */
function endeTeil(v) {
  let wahl = v?.ende_art ?? S.regeln?.["shot.ende_art"] ?? "aus", b = null;
  let siebe = [], sieb = v?.siebtraeger ?? null;   // Siebträger zu diesem Rezept, null = die Maschine erkennt ihn am Gewicht
  // Brew Ratio: Gespeichert werden Dosis und Ausbeute. Gerechnet wird mit dem ungerundeten Verhältnis, sonst wandert es beim Tippen
  let ratio = v?.dosis_g > 0 && v?.ausbeute_g > 0 ? v.ausbeute_g / v.dosis_g : null, rechnet = false;
  const feld = id => { const t = b ? b.querySelector(`#f-${id}`)?.value.trim().replace(",", ".") : v?.[id]; return t == null || t === "" || !(Number(t) > 0) ? null : Number(t); };
  const sub = a => a === "aus" ? tr("Von Hand") : endeText(a, feld("ausbeute_g"), feld("ziel_bis_s") ?? S.regeln?.["shot.ende_s"] ?? 35, feld("dosis_g"));
  const ratioFeld = () => ratio ? kommaFeld(Math.round(ratio * 100) / 100) : "", ratioBreit = t => Math.max(2, t.length) + .5 + "ch";   // so breit wie die Zahl: „1 :“ steht dicht davor
  const ratioZeile = () => wahl !== "verhaeltnis" ? "" : `<div class="liste" style="margin-top:12px"><div class="zeile eingabe"><label class="titel" for="f-ratio">${tr("Verhältnis")}</label><span class="einheit-text" style="margin-left:auto">1 :</span><input id="f-ratio" class="textfeld" style="flex:0 0 ${ratioBreit(ratioFeld())}" type="text" inputmode="decimal" autocomplete="off" enterkeyhint="next" value="${ratioFeld()}"></div>${siebe.length ? `<div class="zeile eingabe"><label class="titel" for="f-siebtraeger">${tr("Siebträger")}</label><select id="f-siebtraeger" class="textfeld"><option value="">${tr("Automatisch")}</option>${siebWahl(siebe, sieb)}</select></div>` : ""}</div>`;
  const innen = () => `<div class="liste" data-feld="ende_art">${endeArten(wahl).map(a => `<button type="button" class="zeile tipp wlan-netz" data-ende-wahl="${a}" aria-pressed="${a === wahl}"><span class="links"><span class="titel">${ENDE[a]}</span><span class="sub">${esc(sub(a))}</span></span><span class="r kupfer">${a === wahl ? "✓" : ""}</span></button>`).join("")}<span class="f-fehler" role="alert"></span></div>${ratioZeile()}`;
  return {
    html: () => `<h2>${mitInfo(tr("Ende des Bezugs"), ENDE_INFO)}</h2><div id="f-ende">${innen()}</div>`,
    binden(bl) {
      b = bl;
      const neu = () => { bl.querySelector("#f-ende").innerHTML = innen(); };
      waageDosisLaden().then(d => { siebe = d?.siebtraeger || []; if (d && !siebe.some(s => s.id === sieb)) sieb = null; if (siebe.length && wahl === "verhaeltnis") neu(); });
      const setze = (id, n) => { const f = bl.querySelector(`#f-${id}`); f.value = kommaFeld(Math.round(n * 10) / 10); rechnet = true; f.dispatchEvent(new Event("input", { bubbles: true })); rechnet = false; };
      bl.addEventListener("input", ev => {
        const id = ev.target.id, d = feld("dosis_g"), a = feld("ausbeute_g");
        if (rechnet) return;
        if (id === "f-siebtraeger") { sieb = Number(ev.target.value) || null; return; }
        if (id === "f-ratio") {
          ev.target.style.flexBasis = ratioBreit(ev.target.value);
          const n = kommaZahl(ev.target.value);
          if (!(n > 0)) return;
          ratio = n;
          if (d) setze("ausbeute_g", d * ratio);
          bl.querySelectorAll("[data-ende-wahl]").forEach(z => { z.querySelector(".sub").textContent = sub(z.dataset.endeWahl); });   // das Feld behält die Eingabe
          return;
        }
        if (id === "f-dosis_g" && wahl === "verhaeltnis" && d && ratio) setze("ausbeute_g", d * ratio);
        else if (["f-dosis_g", "f-ausbeute_g"].includes(id) && d && a) ratio = a / d;
        if (["f-dosis_g", "f-ausbeute_g", "f-ziel_bis_s"].includes(id)) neu();
      });
      bl.addEventListener("click", ev => {
        const z = ev.target.closest("[data-ende-wahl]");
        if (!z) return;
        wahl = z.dataset.endeWahl; bl.dataset.geaendert = "1";
        // Ohne Dosis oder Ausbeute gäbe es kein Verhältnis: 1 : 2 als Anfang
        if (wahl === "verhaeltnis") {
          if (!feld("dosis_g")) setze("dosis_g", S.regeln?.["shot.dosis_doppelt_g"] ?? 18);
          if (!feld("ausbeute_g")) setze("ausbeute_g", 2 * feld("dosis_g"));
          ratio = feld("ausbeute_g") / feld("dosis_g");
        }
        neu();
      });
    },
    werte: () => ({ ende_art: wahl, ende_s: null, siebtraeger: sieb }),
  };
}

/** Werte, die gerade gelten, als Vorlage für ein neues Rezept. */
function vorlageJetzt() {
  const w = S.zustand?.werte || {}, z = zielJetzt(), v = {};
  const soll = (id, lo, hi) => { const x = w[id]?.wert; return typeof x === "number" && x >= lo && x <= hi ? Math.round(x) : null; };
  v.kaffee_soll = soll("kessel.kaffee.soll", 40, 100);
  v.dampf_soll = soll("kessel.dampf.soll", 40, 126);
  if (z) { v.ziel_von_s = z.von_s; v.ziel_bis_s = z.bis_s; }
  return { ...v, ...vorbrJetzt() };
}
function vorbrJetzt() {
  if (!vorbruehenKann()) return {};
  if (!EINST.map.vorbruehen_an.wert) return { vorbruehen_an: false };
  return { vorbruehen_an: true, ...Object.fromEntries(ZEITEN.map(([k, , lo, hi]) => [k, jetzigeZeit(k, lo, hi)])) };
}
/** Vorbrühen, wie es beim Bezugsstart stand; nach einem Neustart der Maschine nicht gemerkt, dann das jetzige. */
function vorbrBezug(e) {
  if (!vorbruehenKann() || e.vorbruehen_an == null) return vorbrJetzt();
  if (!e.vorbruehen_an || !e.vorbruehen_ms) return { vorbruehen_an: false };
  return { vorbruehen_an: true, ...Object.fromEntries(ZEITEN.map(([k, , lo, hi]) => [k, rund(e[k] ?? lo, lo, hi)])) };
}
/** Shot-Ziel aus einem Bezug, wie der Kern (nrz_aus_eintrag): das des aktiven Rezepts, wenn die Zeit hineinpasst,
 *  sonst die Zeit ±2 s in den Grenzen 10 bis 60 s. */
function zielBezug(dauer, akt) {
  const d = Math.floor(dauer);   // ganze Sekunden wie die Displays
  if (akt?.ziel_von_s && d >= akt.ziel_von_s && d <= akt.ziel_bis_s) return { ziel_von_s: akt.ziel_von_s, ziel_bis_s: akt.ziel_bis_s };
  const von = Math.min(59, Math.max(10, d - 2));
  return { ziel_von_s: von, ziel_bis_s: Math.min(60, Math.max(von + 1, d + 2)) };
}
/** Vorlage aus einem Bezug; akt: das aktive Rezept oder undefined. */
function vorlageBezug(e, eingaben, akt) {
  return { dosis_g: eingaben.dosis_g, ausbeute_g: eingaben.ausbeute_g, mahlgrad: eingaben.mahlgrad,
    kaffee_soll: e.kaffee_soll != null && e.kaffee_soll >= 40 && e.kaffee_soll <= 100 ? Math.round(e.kaffee_soll) : null,
    ...zielBezug(e.dauer_s, akt), ...vorbrBezug(e) };
}

/** Blatt „Rezept“: r = vorhandenes Rezept oder null (neu, dann mit vorlage). fertig(id): nach Sichern oder Löschen. */
function rezeptBlatt(r, vorlage, fertig) {
  const neu = !r, w = r || vorlage || null;
  // Ohne Vorbrühen: keine Felder, nichts davon wird geschickt. Ein neues Rezept beginnt mit dem Stand der Maschine
  const vorbr = vorbruehenKann() ? vorbrTeil(neu && w?.vorbruehen_an == null ? vorbrJetzt() : w) : null;
  const schluss = regelDa() && S.rdef["shot.ende_art"] ? endeTeil(w) : null;
  const zub = GRUPPEN.findIndex(g => g[2] === "verhaeltnis") + 1;
  const inhalt = () => `<div class="blatt-kopf"><button data-b="zu">${tr("Abbrechen")}</button><span>${neu ? tr("Neues Rezept") : esc(r.kurzname)}</span><button data-b="sichern" style="font-weight:600">${tr("Sichern")}</button></div>
    ${formularHTML(GRUPPEN.slice(0, zub), w)}${schluss ? schluss.html() : ""}${formularHTML(GRUPPEN.slice(zub, zub + 1), w)}${vorbr ? vorbr.html() : ""}${formularHTML(GRUPPEN.slice(zub + 1), w)}<p class="hinweis"></p>
    ${neu ? "" : `<button class="knopf gefahr" data-b="loeschen">${tr("Rezept löschen")}</button>`}`;
  const b = blatt(inhalt(), async (was, bl) => {
    if (was === "loeschen") {
      if (!bl.dataset.sicher) { bl.dataset.sicher = "1"; bl.querySelector("[data-b=loeschen]").textContent = tr("Wirklich löschen? Die Bezüge bleiben im Verlauf"); return true; }
      try { await api(`/api/v1/rezepte/${r.id}/loeschen`, { methode: "POST" }); toast(tr("„{kurzname}“ gelöscht", { kurzname: r.kurzname })); }
      catch (x) { fehlerZeigen(bl, x); return true; }
      await fertig?.(null); return false;
    }
    if (was !== "sichern") return false;
    const k = { ...lesen(bl, FELDER), ...(vorbr ? vorbr.werte() : {}), ...(schluss ? schluss.werte() : {}) };
    let x;
    try { x = neu ? await api("/api/v1/rezepte", { methode: "POST", koerper: k }) : await api(`/api/v1/rezepte/${r.id}`, { methode: "PUT", koerper: k }); }
    catch (e) { fehlerZeigen(bl, e); return true; }
    if (neu && !fertig) toast(tr("„{kurzname}“ gespeichert", { kurzname: x.kurzname }));
    await fertig?.(x.id);
    return false;
  });
  formularBinden(b);
  vorbr?.binden(b);
  schluss?.binden(b);
}

// ------------------------------------------------------------------ Anwenden: was nicht ankommt, steht da
const TEIL = { kaffee_soll: tr("Kaffee-Soll"), dampf_soll: tr("Dampf-Soll"), vorbruehen: tr("Vorbrühen"), zielfenster: tr("Shot-Ziel") };
const stellt = r => r.kaffee_soll != null || r.dampf_soll != null || r.ziel_von_s != null || r.vorbruehen_an != null;
function anwendenHTML(a) {
  if (a.stand === "wartet" || a.stand === "laeuft") return `<p class="lesetext" role="status">${a.stand === "wartet" ? tr("Wird nach dem Bezug gestellt …") : tr("Wird gestellt …")}</p>`;
  return a.teile.filter(t => t.stand === "fehler").map(t => `<p class="lesetext rot" role="alert">${tr("{a} nicht gestellt: {b}", { a: esc(TEIL[t.teil] || t.teil), b: esc(kernText(t.grund || "")) })}</p>`).join("");
}

// ------------------------------------------------------------------ Ausgeben und Einlesen
function ausgabeBlatt(rezepte) {
  const text = ausgeben(rezepte), name = dateiname(rezepte);
  let datei = null;
  try { const f = new File([text], name, { type: "application/json" }); if (navigator.canShare?.({ files: [f] })) datei = f; } catch { /* ohne Teilen */ }
  const knopf = (b, t, art = "") => `<button type="button" class="knopf ${art}" data-b="${b}">${t}</button>`;
  const titel = rezepte.length === 1 ? rezepte[0].kurzname : tr("{length} Rezepte", { length: rezepte.length });
  blatt(`<div class="blatt-kopf"><button data-b="zu">${tr("Abbrechen")}</button><span>${esc(titel)}</span><span></span></div>
    <div class="knopfstapel">${datei ? knopf("teilen", tr("Teilen"), "haupt") : ""}${knopf("datei", tr("Datei sichern"), datei ? "" : "haupt")}${knopf("kopieren", tr("Als Text kopieren"))}</div>
    <textarea class="notizfeld" rows="6" readonly aria-label="${tr("Rezepte als Text")}" hidden></textarea>`, async (was, bl) => {
    if (was === "teilen") {
      try { await navigator.share({ files: [datei] }); } catch (x) { if (x?.name !== "AbortError") toast(tr("Teilen ging nicht."), true); return true; }
      return false;
    }
    if (was === "datei") {
      const a = document.createElement("a");
      a.href = URL.createObjectURL(new Blob([text], { type: "application/json" }));
      a.download = name;
      document.body.appendChild(a); a.click(); a.remove();
      setTimeout(() => URL.revokeObjectURL(a.href), 10000);
      return false;
    }
    if (was === "kopieren") {
      const t = bl.querySelector("textarea");
      t.value = text; t.hidden = false; t.focus(); t.select();
      let ok = false;
      try { if (navigator.clipboard) { await navigator.clipboard.writeText(text); ok = true; } } catch { /* unten */ }
      if (!ok) { try { ok = document.execCommand("copy"); } catch { /* Text bleibt markiert stehen */ } }
      if (!ok) { toast(tr("Bitte den markierten Text kopieren."), true); return true; }
      toast(tr("Kopiert"));
      return false;
    }
    return false;
  });
}

const zahlRezepte = n => tn(n, "{n} Rezept", "{n} Rezepte");
function einlesenBlatt(fertig) {
  let plan = null, laeuft = false;
  const kopf = t => `<div class="blatt-kopf"><button data-b="zu">${tr("Abbrechen")}</button><span>${t}</span><span></span></div>`;
  const b = blatt(`${kopf(tr("Importieren"))}
    <label class="knopf haupt datei-knopf">${tr("Datei wählen")}<input type="file" accept=".json,application/json,text/plain" hidden></label>
    <h2>${tr("oder Text einfügen")}</h2><div class="liste"><div class="zeile eingabe notiz"><textarea id="f-einlesen" class="notizfeld" rows="6" aria-label="${tr("Rezepte als Text")}" autocomplete="off" spellcheck="false"></textarea></div></div>
    <p class="hinweis" role="alert"></p><button type="button" class="knopf" data-b="pruefen">${tr("Prüfen")}</button>`, async was => {
    if (was === "pruefen") { await pruefen(b.querySelector("#f-einlesen").value); return true; }
    if (was === "uebernehmen") { if (!laeuft) { laeuft = true; await uebernehmen(); } return false; }
    return false;
  });
  const meldung = t => { b.querySelector(".hinweis").textContent = t; };
  async function pruefen(text) {
    const p = einlesen(text);
    if (p.fehler) { meldung(p.fehler); return; }
    let da;
    try { da = await api("/api/v1/rezepte"); } catch { meldung(tr("Keine Verbindung zum Gerät.")); return; }
    plan = { ...planen(p.rezepte, da.rezepte, da.rezepte_max), frei: da.rezepte_max - da.rezepte.length };
    const zeilen = liste => `<div class="liste">${liste.map(([t, u]) => `<div class="zeile"><span class="links"><span class="titel">${esc(t)}</span>${u ? `<span class="sub">${esc(u)}</span>` : ""}</span></div>`).join("")}</div>`;
    const notizen = [];
    if (plan.zuviel) notizen.push(`${tn(plan.frei, "Es passt nur noch {n}:", "Es passen nur noch {n}:")} ${tn(plan.zuviel, "{n} Rezept bleibt draußen.", "{n} Rezepte bleiben draußen.")}`);
    if (p.uebersprungen) notizen.push(tr("{uebersprungen} ohne brauchbaren Namen.", { uebersprungen: p.uebersprungen }));
    if (p.ausgelassen) notizen.push(tn(p.ausgelassen, "{n} ungültiger Wert bleibt leer.", "{n} ungültige Werte bleiben leer."));
    b.querySelector(".blatt").innerHTML = `${kopf(plan.neu.length ? tr("{a} neu", { a: zahlRezepte(plan.neu.length) }) : tr("Nichts Neues"))}
      ${plan.neu.length ? zeilen(plan.neu.map(r => [r.kurzname, rezeptTeile(r).join(" · ")])) : ""}
      ${plan.gleich.length ? `<h2>${tr("Schon vorhanden")}</h2>${zeilen(plan.gleich.map(n => [n]))}` : ""}
      ${notizen.map(n => `<p class="lesetext">${esc(n)}</p>`).join("")}<p class="hinweis" role="alert"></p>
      ${plan.neu.length ? `<button type="button" class="knopf haupt" data-b="uebernehmen">${tr("Hinzufügen")}</button>` : ""}`;
    b.querySelector(".blatt").scrollTop = 0;
  }
  async function uebernehmen() {
    let n = 0, grund = "";
    for (const r of plan.neu) {
      try { await api("/api/v1/rezepte", { methode: "POST", koerper: r }); n++; }
      catch (x) { grund = !x.status ? tr("Keine Verbindung zum Gerät.") : (kernText(x.daten?.fehler) || tr("Ließ sich nicht speichern.")); break; }
    }
    toast(grund ? tr("{n} von {length} hinzugefügt. {grund}", { n, length: plan.neu.length, grund }) : tr("{a} hinzugefügt", { a: zahlRezepte(n) }), !!grund);
    await fertig();
  }
  b.querySelector("input[type=file]").addEventListener("change", async ev => {
    const f = ev.target.files?.[0];
    if (!f) return;
    if (zuGross(f.size)) { meldung(GROSS_TEXT); return; }
    await pruefen(await f.text());
    ev.target.value = "";
  });
}

/** Vorausfüllen für das Blatt „Bezug ergänzen“ (Version A): gespeichert > gemessen > Rezept.
 *  Was aus dem Rezept kommt, wird als Rezeptwert gekennzeichnet und nie als gemessen. Liefert die Werte für die
 *  Felder und, pro Feld, woher sie kommen ("eigen", "gewogen", "rezept" oder null). Beim Speichern gilt, was im Feld steht. */
function vorausfuellen(e, rezepte) {
  const wg = e.waage ?? null;
  const geloescht = e.rezept_id != null && !rezepte.some(r => r.id === e.rezept_id);
  const rz = geloescht ? null : rezepte.find(r => r.id === e.rezept_id) ?? null;
  const quelle = (eig, mess, rezeptWert) => eig != null ? "eigen" : mess != null ? "gewogen" : rezeptWert != null ? "rezept" : null;
  const mehl = wg?.dosis_gewogen === false ? null : wg?.dosis_g;   // sonst ist es die eingestellte Menge
  const qDosis = quelle(e.dosis_g, mehl, rz?.dosis_g);
  const qAusbeute = quelle(e.ausbeute_g, wg?.gewicht_g, rz?.ausbeute_g);
  const wert = (eig, mess, rezeptWert) => eig ?? mess ?? rezeptWert ?? null;
  return { feld: { ...e, dosis_g: wert(e.dosis_g, mehl, rz?.dosis_g), ausbeute_g: wert(e.ausbeute_g, wg?.gewicht_g, rz?.ausbeute_g) }, qDosis, qAusbeute };
}

/** Blatt „Bezug ergänzen“: Dosis, Ausbeute, Mahlgrad, Notiz, Bewertung 1–5, Rezept; „Als bestes übernehmen“.
 *  e: Logbuch-Eintrag, rezepte: Liste aus GET rezepte; fertig(): nach dem Speichern. */
export function eintragBlatt(e, rezepte, fertig) {
  let bewertung = e.bewertung, rezept = e.rezept_id;
  const felder = [F.dosis_g, F.ausbeute_g, F.mahlgrad, F.notiz];
  const geloescht = rezept != null && !rezepte.some(r => r.id === rezept);
  const { feld: eFeld, qDosis, qAusbeute } = vorausfuellen(e, rezepte);
  const kennZeich = q => q === "gewogen" ? tr("gewogen") : q === "rezept" ? tr("aus dem Rezept, nicht gewogen") : null;
  const hinweis = [[tr("Dosis"), kennZeich(qDosis)], [tr("Ausbeute"), kennZeich(qAusbeute)]].filter(x => x[1]).map(x => `${x[0]}: ${x[1]}`).join(" · ");
  const inhalt = () => `<div class="blatt-kopf"><button data-b="zu">${tr("Abbrechen")}</button><span>${tr("Bezug {a}", { a: e.start_ms != null ? uhr(e.start_ms) : "" })} · ${zahl(e.dauer_s)} s</span><button data-b="sichern" style="font-weight:600">${tr("Sichern")}</button></div>
    <p class="kartenunter" style="margin:0 0 8px">${e.start_ms != null ? datumKurz(e.start_ms) : tr("Uhrzeit unbekannt")} · ${e.kaffee_soll != null ? tr("Kaffee-Soll {a}", { a: tText(e.kaffee_soll) }) : tr("Kaffee-Soll unbekannt")}</p>
    <h2>${tr("Rezept")}</h2><div class="liste"><div class="zeile"><span class="r" style="margin-left:0;flex:1;max-width:none"><select id="f-rezept" class="textfeld" style="flex:1" aria-label="${tr("Rezept")}">
      <option value="">${tr("kein Rezept")}</option>${geloescht ? `<option value="${rezept}" selected>${tr("Rezept gelöscht")}</option>` : ""}
      ${rezepte.map(r => `<option value="${r.id}" ${r.id === rezept ? "selected" : ""}>${esc(rezeptName(r))}</option>`).join("")}</select></span></div></div>
    <h2>${tr("Bewertung")}</h2><div class="tage" id="f-bewertung">${[1, 2, 3, 4, 5].map(n => `<button type="button" data-wert="${n}" class="${n === bewertung ? "an" : ""}" aria-pressed="${n === bewertung}">${n}</button>`).join("")}</div>
    ${formularHTML([[tr("Bezug"), ["dosis_g", "ausbeute_g", "mahlgrad"], "verhaeltnis", hinweis], [tr("Notiz"), ["notiz"]]], eFeld)}
    <p class="hinweis"></p>
    ${rezept != null && !geloescht ? `<div class="knopf-info"><button class="knopf" data-b="bestes">${tr("Als bestes übernehmen")}</button>${info(tr("Übernimmt Dosis, Ausbeute, Mahlgrad und Kaffee-Soll ins Rezept, soweit gesetzt. Das Shot-Ziel bleibt."), tr("Als bestes übernehmen"))}</div>` : ""}
    <div class="knopf-info"><button class="knopf" data-b="speichern">${tr("Als Rezept speichern")}</button>${info(tr("Neues Rezept mit Dosis, Ausbeute, Mahlgrad, Kaffee-Soll und Vorbrühen dieses Bezugs. Shot-Ziel ist das des aktiven Rezepts, wenn die Zeit hineinpasst, sonst die Zeit ±2 s."), tr("Als Rezept speichern"))}</div>`;
  const b = blatt(inhalt(), async (was, bl) => {
    if (was === "speichern") {
      const w = lesen(bl, felder);
      const [, da] = await Promise.all([einstLaden(), api("/api/v1/rezepte").catch(() => null)]);   // welches Rezept gerade aktiv ist
      rezeptBlatt(null, vorlageBezug(e, w, da?.rezepte.find(r => r.id === da.aktiv)), fertig && (() => fertig()));
      return false;
    }
    if (was !== "sichern" && was !== "bestes") return false;
    const k = lesen(bl, felder);
    // Rezept nur mitsenden, wenn es geändert wurde (ein gelöschtes Rezept nimmt der Kern nicht mehr an)
    const sel = bl.querySelector("#f-rezept").value, neu = sel ? Number(sel) : null;
    if (neu !== rezept) k.rezept_id = neu;
    k.bewertung = bewertung ?? null;
    try {
      await api(`/api/v1/logbuch/${e.nr}`, { methode: "PUT", koerper: k });
      if (was === "bestes") { await api(`/api/v1/logbuch/${e.nr}/bestes`, { methode: "POST" }); toast(tr("Ins Rezept übernommen")); }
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

  const oeffnen = (r, vorlage) => rezeptBlatt(r, vorlage, async id => {
    offen = id;
    await laden();
    const neu = daten?.rezepte.find(x => x.id === id);
    if (neu && daten.aktiv === id && stellt(neu)) await aktivSetzen(id);   // das aktive Rezept gilt sofort mit den neuen Werten
  });
  const fehlerToast = x => toast(!x.status ? tr("Keine Verbindung zum Gerät.") : (x.daten?.fehler || tr("Ließ sich nicht speichern.")), true);

  // Nach „aktiv setzen“ dem Stellen zusehen: GET zeigt „anwenden“, solange etwas offen ist oder fehlschlug
  let verfolgt = 0;
  async function verfolgen(id, a) {
    const nr = ++verfolgt, name = daten?.rezepte.find(r => r.id === id)?.kurzname ?? "";
    for (let i = 0; a && (a.stand === "wartet" || a.stand === "laeuft") && i < 200; i++) {
      await new Promise(f => setTimeout(f, a.stand === "wartet" ? 2000 : 700));
      if (nr !== verfolgt) return;
      if (document.hidden) { i--; continue; }   // verdeckt: nicht fragen, die Runde zählt nicht
      await laden();
      a = daten?.anwenden?.id === id ? daten.anwenden : null;
    }
    if (nr !== verfolgt) return;
    const fehlt = a?.teile?.filter(t => t.stand === "fehler") || [];
    if (fehlt.length) toast(tr("Nicht gestellt: {a}", { a: fehlt.map(t => TEIL[t.teil] || t.teil).join(", ") }), true);
    else if (!a || a.stand === "ok") toast(tr("„{name}“ ist gestellt", { name }));
    einstHolen(zeichnen, true);   // erst jetzt steht der neue Stand in der Hauptplatine
  }
  async function aktivSetzen(id) {
    let o;
    try { o = await api("/api/v1/rezepte/aktiv", { methode: "PUT", koerper: { id } }); }
    catch (x) { fehlerToast(x); await laden(); return; }
    verfolgt++;
    await laden();
    einstHolen(zeichnen, true);
    if (o.anwenden) verfolgen(id, o.anwenden);
    else if (id) toast(tr("Aktiv"));
  }

  function eintragZeile(e, r) {
    const teile = [e.start_ms != null ? `${datumKurz(e.start_ms)} ${uhr(e.start_ms)}` : tr("Uhrzeit unbekannt"), `${zahl(e.dauer_s)} s`];
    if (e.kaffee_soll != null) teile.push(tr("Soll {a}", { a: tText(e.kaffee_soll) }));
    if (e.dosis_g != null) teile.push(`${zahl(e.dosis_g, e.dosis_g % 1 ? 1 : 0)} g`);
    const rechts = [r?.bestes_nr === e.nr ? tr("Bestes") : "", e.bewertung != null ? BEWERTUNG(e.bewertung) : tr("Ergänzen")].filter(Boolean).join(" · ");
    return `<div class="zeile tipp" data-eintrag="${e.nr}" role="button" tabindex="0"><span class="links"><span class="titel" style="font-size:16px">${teile.map(t => `<span class="nw">${esc(t)}</span>`).join(" · ")}</span>${e.notiz ? `<span class="sub">${esc(e.notiz)}</span>` : ""}</span><span class="r">${esc(rechts)}</span></div>`;
  }

  const aktion = (titel, daten) => `<button type="button" class="zeile tipp aktion" ${daten}><span class="links"><span class="titel">${titel}</span></span><span class="r">${I.chev}</span></button>`;

  function rezeptHTML(r) {
    // Zeile wie im Entwurf A_app_rezepte.png: Name groß, darunter Dosis, Ausbeute, Shot-Ziel und Soll; rechts „Aktiv“ oder ›
    const aktiv = daten.aktiv === r.id, auf = offen === r.id, z = [...(daten.standard === r.id ? [tr("Standard")] : []), ...rezeptTeile(r)].map(t => `<span class="nw">${esc(t)}</span>`).join(" · ");
    let h = `<div class="zeile tipp rezept${auf ? " offen" : ""}" data-rezept="${r.id}" role="button" tabindex="0" aria-expanded="${auf}">${rezeptMarke(r.kurzname || rezeptName(r))}<span class="links"><span class="titel">${esc(rezeptName(r))}</span><span class="sub">${z || tr("nur Name")}</span></span>
      <span class="r">${aktiv ? `<span class="marke-aktiv">${tr("Aktiv")}</span>` : I.chev}</span></div>`;
    if (!auf) return h;
    const info = [[tr("Bohne"), r.bohne], [tr("Röster"), r.roester], [tr("Röstdatum"), r.roestdatum ? new Date(r.roestdatum + "T12:00").toLocaleDateString(locale()) : null],
      [tr("Vorbrühen"), !vorbruehenKann() || r.vorbruehen_an == null ? null : r.vorbruehen_an ? `${sek(r.vorbruehen_ms)} · ${tr("Pause {a}", { a: sek(r.vorbruehen_pause_ms) })}` : tr("Aus")],
      [tr("Ende des Bezugs"), !regelDa() ? null : (a => a === "aus" ? tr("Von Hand") : endeText(a, r.ausbeute_g, r.ende_s ?? r.ziel_bis_s ?? S.regeln?.["shot.ende_s"] ?? 35, r.dosis_g ?? S.regeln?.["shot.dosis_doppelt_g"]))(r.ende_art ?? S.regeln?.["shot.ende_art"] ?? "aus")],
      [tr("Mahlgrad"), r.mahlgrad], [tr("Notiz"), r.notiz]].filter(([, v]) => v != null);
    // Angaben links/rechts wie überall, die Notiz als Text. Darunter zwei gleich breite Tasten, alles Seltene als Zeile
    const text = info.filter(([t]) => t === tr("Notiz")), kurz = info.filter(([t]) => t !== tr("Notiz"));
    h += `<div class="aufklapp rezept-auf">${kurz.length ? `<dl class="angaben">${kurz.map(([t, v]) => `<div><dt>${t}</dt><dd>${esc(v)}</dd></div>`).join("")}</dl>` : ""}${text.map(([, v]) => `<p class="notiz">${esc(v)}</p>`).join("")}
      ${daten.anwenden?.id === r.id ? anwendenHTML(daten.anwenden) : ""}
      <div class="tasten-paar">${aktiv ? "" : `<button class="knopf klein haupt" data-aktiv="${r.id}">${tr("Verwenden")}</button>`}<button class="knopf klein" data-bearbeiten="${r.id}">${tr("Bearbeiten")}</button></div></div>
      <div class="zeile"><span class="links"><span class="titel">${tr("Standard")}</span></span><span class="r">${schalter(daten.standard === r.id, tr("Standard"), `data-standard="${r.id}"`)}</span></div>
      ${aktiv && stellt(r) ? aktion(tr("Erneut verwenden"), `data-aktiv="${r.id}"`) : ""}${aktiv ? aktion(tr("Nicht mehr verwenden"), 'data-aktiv=""') : ""}${aktion(tr("Exportieren"), `data-teilen="${r.id}"`)}`;
    const l = logbuch[r.id];
    h += l == null ? `<div class="aufklapp"><p class="kartenunter">${tr("Bezüge werden geladen …")}</p></div>`
      : !l.length ? `<div class="aufklapp"><p class="kartenunter">${tr("Noch kein Bezug mit diesem Rezept.")}</p></div>`
      : l.map(e => eintragZeile(e, r)).join("");
    return h;
  }

  /** Zielmarken über den Rezepten. Ein aktives Rezept bestimmt sie allein. */
  function ziele() {
    const zeile = (id, titel, wert) => `<a class="zeile tipp zielfenster" href="#/${id}"><span class="links"><span class="titel">${titel}</span></span><span class="r"><span class="nw">${esc(wert)}</span>${I.chev}</span></a>`;
    const z = zielJetzt(), vb = vorbruehenKurz(), r = S.regeln, l = [];
    if (daten && daten.aktiv == null) {
      l.push(zeile("shot", tr("Shot-Ziel"), z ? zielText(z) : S.zustand ? tr("nicht festgelegt") : ""));
      if (vb != null) l.push(zeile("vorbruehen", tr("Vorbrühen"), vb));
      if (regelDa() && r?.["shot.ende_art"]) l.push(zeile("ende", tr("Ende des Bezugs"), r["shot.ende_art"] === "aus" ? tr("Von Hand") : endeText(r["shot.ende_art"], r["shot.ausbeute_g"], r["shot.ende_s"], r["shot.dosis_doppelt_g"])));
    }
    return l.length ? `<div class="liste">${l.join("")}</div>` : "";
  }

  function zeichnen() {
    if (!el) return;
    const kopf = `<h1>${tr("Kaffee")}</h1>${ziele()}`;
    if (!daten) { setHTML(el, kopf + `<p class="leer-satz" style="margin-top:16px">${tr("Lädt …")}</p>`); return; }
    const sp = daten.speicher || {};
    // Erklärung und Stand des Speichers hinter dem ⓘ an „Rezepte“ (Konzept §2 Grundsatz 6), sichtbar bleibt nur die Liste
    const erklaerung = tr("Ein Rezept ist ein Speicherplatz: „Verwenden“ stellt Temperatur, Vorbrühen und das Shot-Ziel. Bezüge mit aktivem Rezept stehen hier und unter Verlauf.\n")
      + tr("Das Standardrezept gilt wieder, sobald die Maschine eingeschaltet wird.\n")
      + `${tr("{length} von {rezepte_max} Rezepten", { length: daten.rezepte.length, rezepte_max: daten.rezepte_max })} · ${tr("{eintraege_belegt} von {eintraege_max} Bezügen gespeichert.", { eintraege_belegt: daten.eintraege_belegt, eintraege_max: daten.eintraege_max })}`
      + (sp.rezepte_bytes_max ? tr(" Ist der Speicher voll, fällt der älteste Bezug ohne Bewertung heraus, nie der beste.") : "");
    let h = kopf + `<h2>${mitInfo(tr("Rezepte"), erklaerung)}</h2>`;
    h += daten.rezepte.length ? `<div class="liste">${daten.rezepte.map(rezeptHTML).join("")}</div>` : `<p class="leer-satz">${tr("Noch kein Rezept.")}</p>`;
    h += `<div class="knopfstapel"><button class="knopf haupt neues-rezept" data-neu="">${tr("Neues Rezept")}</button></div>
      <div class="liste rezept-mehr">${aktion(tr("Aus aktuellen Einstellungen"), 'data-jetzt=""')}${aktion(tr("Importieren"), 'data-einlesen=""')}${daten.rezepte.length ? aktion(tr("Alle exportieren"), 'data-teilen=""') : ""}</div>`;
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
      if (!S.regeln) api("/api/v1/regeln").then(zeichnen, () => {});
      el.addEventListener("click", async ev => {
        const t = ev.target;
        if (t.closest("[data-neu]")) { oeffnen(null); return; }
        if (t.closest("[data-jetzt]")) { await einstLaden(); oeffnen(null, vorlageJetzt()); return; }   // Vorbrühen frisch lesen
        if (t.closest("[data-einlesen]")) { einlesenBlatt(laden); return; }
        const tl = t.closest("[data-teilen]");
        if (tl) { const id = Number(tl.dataset.teilen); ausgabeBlatt(id ? daten.rezepte.filter(r => r.id === id) : daten.rezepte); return; }
        const st = t.closest("[data-standard]");
        if (st) {
          const id = Number(st.dataset.standard);
          try { await api("/api/v1/rezepte/standard", { methode: "PUT", koerper: { id: daten.standard === id ? null : id } }); }
          catch (x) { fehlerToast(x); }
          await laden(); return;
        }
        const be = t.closest("[data-bearbeiten]");
        if (be) { oeffnen(daten.rezepte.find(r => r.id === Number(be.dataset.bearbeiten))); return; }
        const ak = t.closest("[data-aktiv]");
        if (ak) { await aktivSetzen(ak.dataset.aktiv ? Number(ak.dataset.aktiv) : null); return; }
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
    abbauen() { verfolgt++; el = null; },   // das Nachsehen nach „aktiv setzen“ zeichnet nicht über andere Seiten
    beiEreignis(art) { if (art === "bezug" && offen != null) setTimeout(() => logbuchLaden(offen), 800); },
    zustand() { einstHolen(zeichnen); zeichnen(); },   // gleiches HTML wird nicht neu gesetzt; ein anderes Aussehen (Medaillons in B) schon
  };
}
