// Seite „Regeln“: Formular komplett aus vertrag.regeln (Label, Einheit, Bereich, nur_lesen, Auswahl bei werte). Regeln, zu denen
// es an dieser Platine nichts gibt (Licht, Summer, Waage, Strommessung …), fehlen.
import { anzeigeVon } from "../app.js";
import { S, $, esc, setHTML, zahl, api, toast, AUSSEHEN, darfSenden, ohneDisplay } from "../app.js";
import { regelFehler } from "../ui.js";
import { regelDa, ersatzDa, originalDa, lichtDa } from "../regel.js";
import { ZIEL_REGELN, ZIEL_NAMEN } from "../ziel.js";
import { kommaZahl, kommaFeld, kommaFehler } from "../komma.js";
import { ENDE, waageJetzt } from "../waage.js";
import { t as tr } from "../sprache.js";

const GRUPPEN = {
  bereitschaft: tr("Bereitschaft"), shot: tr("Shot"), bezugsklassen: tr("Bezugsklassen"), leerlauf: tr("Automatisch Standby"),
  sicherheit: tr("Sicherheit"), fern_ein: tr("Fern-Ein"), energie: tr("Energie"), anzeige: tr("Display"), wartung: tr("Wartung"), web: tr("App"), platine: tr("Platine"),
  diagnose: tr("Diagnose"), led: tr("Status-LED"), licht: tr("Unterbodenlicht"), summer: tr("Summer"), mini: tr("Kleines Display"), muehle: tr("Mühle"), waage: tr("Waage"), heizung: tr("Heizung"), uhr: tr("Uhrzeit"), funk: tr("Bluetooth"),
};
// Nur mit den Bauteilen der Ersatzplatine (Licht, Summer, Mini-Display, Durchfluss, Strommessung).
const NUR_ERSATZ = /^(licht|summer)\.|^mini\.(protokoll|baud|mitschnitt)$|^wartung\.\w+_liter$|^diagnose\.warn_(heizstrom|nullpunkt)/;
// Kleines Display mit eigener Software an der Originalplatine
const NUR_ORIGINAL = /^mini\.(an|timer|heizen|pumpe|bereit|halten_s)$|^energie\.(pumpe|grundlast)_w$/;
// … oder mit einem Regelrechner, dessen Neustarts und Fehler die Diagnose zählt und der einen Bezug beenden kann
const NUR_REGEL = /^diagnose\.|^shot\.(ausbeute_g|ende_\w+)$|^waage\./;
// Gehen als Befehle an die Maschine: ohne Sendefreigabe wirkungslos
const NUR_SENDEN = /^leerlauf\./;
// Trägerplatine an CN4: kein Display am ESP und nur eigene Software. Wie lange ein Shot stehen bleibt, gilt auch für die App
const NUR_DISPLAY = /^platine\.software$|^anzeige\.(?!bezug_rueckkehr_s$)/;
// Eigene Software der Originalplatine ab 1.9: Status-LED und Helligkeit im Standby; Helligkeit und Nachtzeit auch an CN4
const NUR_LICHT = /^led\.|^anzeige\.helligkeit_standby$/;
const LICHT_HELL = /^anzeige\.(helligkeit_|nacht_)/;
// Dieselben Namen wie auf den Seiten, auf denen die Werte sonst stehen
const NAMEN = { ...Object.fromEntries(ZIEL_REGELN.map((id, i) => [id, ZIEL_NAMEN[i]])), "shot.dosis_doppelt_g": tr("Kaffee je Bezug"), "shot.ende_art": tr("Ende des Bezugs"),
  "bereitschaft.z_offset_k": tr("Bereit ab, gegen das Soll"), "bereitschaft.rueckfall_k": tr("Heizt wieder auf nach Abfall um"), "bereitschaft.n_min": tr("Durchwärmen"), "waage.aus_nach_min": tr("Ausschalten nach dem Bezug"), "waage.beim_bezug": tr("Waage beim Bezug nutzen"),
  "leerlauf.absenken_nach_min": tr("Absenken nach"), "leerlauf.standby_nach_min": tr("Standby nach") };
const name = r => NAMEN[r.id] || r.label;
const WAHL = { "platine.software": { auto: tr("Automatisch"), original: tr("Original"), eigen: tr("Eigene") }, "licht.modus": { zustand: tr("nach Zustand") }, "shot.ende_art": ENDE, "waage.beim_bezug": { an: tr("An"), aus: tr("Aus") },
  "web.aussehen": AUSSEHEN, "anzeige.aussehen": AUSSEHEN };
const ZEIT = /^([01]\d|2[0-3]):[0-5]\d$/;

export default function seite() {
  let el, gespeichert = {}, entwurf = {}, serverFehler = {};

  // „Software der Platine“ gibt es nur auf der Trägerplatine
  // Die Regeln der Mühle stehen nur auf ihrer Seite: ohne eingerichtete Steckdose ist nichts von ihr zu sehen
  const defs = () => S.vertrag.regeln.filter(r => !r.id.startsWith("muehle.") && !/^heizung\./.test(r.id) && (r.id !== "platine.software" || S.system?.leitung?.platine)
    && (ersatzDa() || !NUR_ERSATZ.test(r.id)) && (originalDa() || !NUR_ORIGINAL.test(r.id)) && (regelDa() || !/^mini\./.test(r.id)) && (regelDa() || !NUR_REGEL.test(r.id)) && (darfSenden() || !NUR_SENDEN.test(r.id))
    && (!r.id.startsWith("waage.") || waageJetzt()?.quelle === "funk")
    && (!ohneDisplay() || !NUR_DISPLAY.test(r.id) || lichtDa() && LICHT_HELL.test(r.id)) && (lichtDa() || !NUR_LICHT.test(r.id)));
  function art(r) {
    if (r.werte) return "auswahl";
    if (r.bereich) return "zahl";
    if (typeof r.standard === "string" && ZEIT.test(r.standard)) return "zeit";
    return typeof r.standard === "number" ? "zahl" : "text";
  }
  // Ab Werk nicht gesetzt: leer lassen ist erlaubt und heißt „nicht gesetzt“
  const ohneStandard = r => r.bereich && r.standard == null;
  const ganzzahlig = r => !r.nachkomma && (Number.isInteger(r.standard) || (ohneStandard(r) && r.bereich.every(Number.isInteger)));
  const jaNein = r => r.standard != null && !r.einheit && r.bereich?.[0] === 0 && r.bereich[1] === 1;   // 0 und 1 heißen aus und an
  function pruefen(r, v) {
    const a = art(r);
    if (ohneStandard(r) && (v === null || v === "")) return null;
    if (a === "auswahl") return r.werte.includes(v) ? null : tr("ungültige Auswahl");
    if (a === "zeit") return ZEIT.test(v || "") ? null : tr("Uhrzeit HH:MM");
    if (a === "zahl") {
      if (v === "" || v === null || Number.isNaN(Number(v))) return tr("Zahl erwartet");
      const n = Number(v);
      if (ganzzahlig(r) && !Number.isInteger(n)) return tr("ganze Zahl erwartet");
      if (r.nachkomma) return kommaFehler(r, n);
      if (r.bereich && (n < r.bereich[0] || n > r.bereich[1])) return tr("erlaubt {a}", { a: bereichText(r) });
    }
    return null;
  }
  // Feld und Bereich stehen in der Anzeigeeinheit, gemerkt und gesendet wird °C
  const bereichText = r => { const a = anzeigeVon(r); return `${zahl(a.zu(r.bereich[0]))}…${zahl(a.zu(r.bereich[1]))}${a.einheit ? " " + a.einheit : ""}`; };
  const imFeld = (r, v) => anzeigeVon(r).grad && typeof v === "number" ? Math.round(anzeigeVon(r).zu(v) * 10) / 10 : v;
  function wertAus(r, roh) {
    if (art(r) !== "zahl") return roh;
    if (roh === "") return ohneStandard(r) ? null : "";
    if (r.nachkomma) {
      const n = kommaZahl(roh);
      return Number.isNaN(n) ? roh : n;   // Unlesbares bleibt stehen, mit Fehler darunter
    }
    const a = anzeigeVon(r), v = a.von(Number(roh));
    return a.grad && ganzzahlig(r) ? Math.round(v) : v;
  }

  function feld(r) {
    const v = entwurf[r.id];
    const fehler = serverFehler[r.id] || (r.nur_lesen ? null : pruefen(r, v));
    const geaendert = v !== gespeichert[r.id];
    const a = art(r);
    const dis = r.nur_lesen ? "disabled" : "";
    let eingabe;
    if (jaNein(r)) eingabe = `<select id="r-${esc(r.id)}" data-regel="${esc(r.id)}" ${dis}>${[[0, "aus"], [1, "an"]].map(([x, t]) => `<option value="${x}" ${x === v ? "selected" : ""}>${t}</option>`).join("")}</select>`;
    else if (a === "auswahl") eingabe = `<select id="r-${esc(r.id)}" data-regel="${esc(r.id)}" ${dis}>${r.werte.map(x => `<option value="${esc(x)}" ${x === v ? "selected" : ""}>${esc(WAHL[r.id]?.[x] || x)}</option>`).join("")}</select>`;
    else if (a === "zeit") eingabe = `<input type="time" id="r-${esc(r.id)}" data-regel="${esc(r.id)}" value="${esc(v)}" ${dis} style="max-width:160px">`;
    else if (a === "zahl" && r.nachkomma) eingabe = `<input type="text" inputmode="decimal" class="komma-feld" id="r-${esc(r.id)}" data-regel="${esc(r.id)}" value="${esc(kommaFeld(v))}" ${ohneStandard(r) ? 'placeholder="${tr("nicht gesetzt")}"' : ""} autocomplete="off" ${dis}>`;
    else if (a === "zahl") eingabe = `<input type="number" inputmode="decimal" id="r-${esc(r.id)}" data-regel="${esc(r.id)}" value="${esc(imFeld(r, v))}" ${ohneStandard(r) ? 'placeholder="${tr("nicht gesetzt")}"' : ""} ${r.bereich ? `min="${imFeld(r, r.bereich[0])}" max="${imFeld(r, r.bereich[1])}"` : ""} step="${ganzzahlig(r) ? 1 : 0.1}" ${dis}>`;
    else eingabe = `<input type="text" id="r-${esc(r.id)}" data-regel="${esc(r.id)}" value="${esc(v)}" ${dis}>`;
    const bereich = r.bereich ? `${tr("Bereich {a}", { a: esc(bereichText(r)) })} · ` : "";
    return `<div class="feld ${fehler ? "ungueltig" : ""}">
      <label for="r-${esc(r.id)}"><span>${esc(name(r))}${geaendert ? ` <span class="leise">${tr("geändert")}</span>` : ""}</span></label>
      <div class="eingabe-reihe">${eingabe}${r.einheit && a === "zahl" ? `<span class="einheit-text">${esc(anzeigeVon(r).einheit)}</span>` : ""}
        ${r.nur_lesen || v === r.standard ? "" : ohneStandard(r) ? `<button class="knopf klein" data-standard="${esc(r.id)}" title="${tr("wieder nicht setzen")}">${tr("Leeren")}</button>` : `<button class="knopf klein" data-standard="${esc(r.id)}" title="${tr("auf Standard {a} setzen", { a: esc(WAHL[r.id]?.[r.standard] || imFeld(r, r.standard)) })}">${tr("Standard")}</button>`}</div>
      ${fehler ? `<span class="f-fehler">${esc(fehler)}</span>` : ""}</div>`;
  }

  function zeichnen() {
    const gruppen = {};
    for (const r of defs().filter(x => !x.nur_lesen)) (gruppen[r.id.split(".")[0]] ||= []).push(r);
    const html = Object.entries(gruppen).map(([g, l]) => `<section class="kachel"><h2>${esc(g === "anzeige" && ohneDisplay() && !lichtDa() ? tr("Shot-Anzeige") : GRUPPEN[g] || g)}</h2>${l.map(feld).join("")}</section>`).join("");
    setHTML($("#r-form", el), html);
    leiste();
  }
  function leiste() {
    const fehlerZahl = defs().filter(r => !r.nur_lesen && pruefen(r, entwurf[r.id])).length;
    const geaendert = defs().filter(r => entwurf[r.id] !== gespeichert[r.id]).length;
    setHTML($("#r-leiste", el), `<div class="unterzeile">${geaendert ? tr("{geaendert} Änderung{b} nicht gespeichert", { geaendert, b: geaendert > 1 ? "en" : "" }) : tr("Alle Werte gespeichert")}${fehlerZahl ? ` · <span class="rot">${tr("{fehlerZahl} ungültig", { fehlerZahl })}</span>` : ""}</div>
      <div class="knopfreihe"><button class="knopf" data-verwerfen ${geaendert ? "" : "disabled"}>${tr("Verwerfen")}</button><button class="knopf primaer" data-speichern ${geaendert && !fehlerZahl ? "" : "disabled"}>${tr("Speichern")}</button></div>`);
  }

  async function laden() {
    gespeichert = await api("/api/v1/regeln");
    entwurf = { ...gespeichert };
    serverFehler = {};
    zeichnen();
  }

  return {
    async aufbauen(x) {
      el = x;
      el.innerHTML = `<div class="kachel" style="margin-bottom:12px"><div class="oben-leiste" style="margin:0" id="r-leiste"></div></div>
        <div class="raster r2" id="r-form"><div class="leerhinweis">${tr("Lädt …")}</div></div>`;
      const aendern = (ev, ganz) => {
        const id = ev.target.dataset?.regel;
        if (!id) return;
        const r = defs().find(d => d.id === id);
        entwurf[id] = wertAus(r, ev.target.value);
        delete serverFehler[id];
        if (ganz) zeichnen(); else leiste();
      };
      el.addEventListener("input", ev => aendern(ev, false));
      el.addEventListener("change", ev => aendern(ev, true));
      el.addEventListener("click", async ev => {
        const st = ev.target.closest("[data-standard]");
        if (st) { const r = defs().find(d => d.id === st.dataset.standard); entwurf[r.id] = r.standard; delete serverFehler[r.id]; zeichnen(); return; }
        if (ev.target.closest("[data-verwerfen]")) { entwurf = { ...gespeichert }; serverFehler = {}; zeichnen(); return; }
        if (ev.target.closest("[data-speichern]")) {
          const aend = {};
          for (const r of defs()) if (!r.nur_lesen && entwurf[r.id] !== gespeichert[r.id]) aend[r.id] = entwurf[r.id];
          try {
            gespeichert = await api("/api/v1/regeln", { methode: "PUT", koerper: aend });
            entwurf = { ...gespeichert };
            serverFehler = {};
            toast(tr("Regeln gespeichert"));
          } catch (e) {
            serverFehler = e.daten?.felder || {};
            toast(regelFehler(e), true);
          }
          zeichnen();
        }
      });
      try { await laden(); } catch (e) { setHTML($("#r-form", el), `<div class="leerhinweis">${tr("Ließ sich nicht laden. {a}", { a: esc(e.message) })}</div>`); }
    },
  };
}
