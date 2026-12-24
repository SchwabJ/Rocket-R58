// Unterseite „Werte und Journal“ (Technik und Service › Entwickler): Versionen, Leitung, Display und Gerät, Matter-Endpunkte, alle Werte mit Status, Journal.
// Nur hier und unter „Analyse“ steht der Status der Werte (für Entwickler), als schlichter Text.
import { einheit, tWert, tStellen, gradText } from "../einheiten.js";
import {
  S, $, esc, setHTML, zahl, zeitHMS, dauerText, vorText, api, wertHTML, formatWert, label, w,
  HERKUNFT_TEXT, eintrag, darfSenden, ohneDisplay,
} from "../app.js";
const ST_TEXT = { belegt: "belegt", wahrscheinlich: "wahrscheinlich", hypothese: "Hypothese", offen: "offen", geplant: "geplant" };
// Der Status kommt aus der Zeit des Mitlesens. Bei eigener Software liefert unser Regler alle Werte: dann steht er nirgends.
const statusBadge = s => s && !regelDa() ? `<span class="leise">${esc(ST_TEXT[s] || s)}</span>` : "";
// Gründe des ESP wie „…: noch nicht belegt“ heißen bei eigener Software schlicht: nicht verfügbar
const grundText = t => regelDa() && /belegt/.test(t) ? "nicht verfügbar" : t;
import { qrSvg } from "../qr.js";
import { info, kopfInfo } from "../ui.js";
import { regel, regelDa, leseZeile, originalDa } from "../regel.js";

const ST_FARBE = { belegt: "var(--text)", wahrscheinlich: "var(--kupfer)", hypothese: "var(--reihe-kuehl)", offen: "var(--spur)", geplant: "var(--leise)" };
const JOURNAL_ART = { system: "System", mqtt: "MQTT", zustand: "Zustand", absicht: "Absicht", bezug: "Bezug", fehler: "Fehler", marke: "Marke", sim: "Simulator", display: "Display", aufheizen: "Aufheizen", regeln: "Regeln", plaene: "Pläne", admin: "Admin", plan: "Plan", matter: "Matter", wartung: "Wartung", leerlauf: "Leerlauf", eingriff: "Eingriff" };

// Wert für Analyse/System nach §8: Wert; Hypothese → Rohwert mit „?“; offen → Kandidaten-VPs; geplant → –
export function wertAnalyse(id) {
  const e = eintrag(id), d = S.wdef[id] || {};
  if (e.status === "hypothese") return e.roh == null ? `<span class="leer">–</span>` : `<span class="mono">${esc(e.roh)}</span> <span class="leer" title="Hypothese, noch nicht belegt">?</span>`;
  if (e.status === "offen") return d.kandidaten_hex?.length ? `<span class="leer">Kandidaten VP ${esc(d.kandidaten_hex.join(", "))}</span>` : `<span class="leer">–</span>`;
  if (e.status === "geplant") return `<span class="leer">–</span>`;
  if (e.wert === null || e.wert === undefined) return `<span class="leer">keine Daten</span>`;
  if (d.typ === "objekt") return `<span class="mono">${esc(JSON.stringify(e.wert).slice(0, 120))}</span>`;
  return wertHTML(id, { hinweis: false, nk: d.typ === "float" ? 1 : 0, wahr: false, ja: "ja", nein: "nein" });
}

// Eigene Styles des Matter-Abschnitts (app.css bleibt unberührt), einmal je Dokument.
const MATTER_STIL = `
.mt-oben { display: grid; grid-template-columns: 1fr; gap: 14px 22px; margin-bottom: 14px; }
@media (min-width: 760px) { .mt-oben { grid-template-columns: 236px 1fr; } }
.mt-kopplung { display: flex; flex-direction: column; align-items: center; gap: 8px; background: var(--kachel2); border-radius: 12px; padding: 14px 12px; }
.mt-qr { width: 196px; max-width: 100%; background: var(--qr-grund); border-radius: 8px; overflow: hidden; }
.mt-qr svg { display: block; width: 100%; height: auto; }
.mt-code { font-family: ui-monospace, SFMono-Regular, Menlo, monospace; font-size: 22px; font-weight: 700; letter-spacing: .04em; font-variant-numeric: tabular-nums; }
.mt-kopplung .unterzeile { text-align: center; }
.mt-kopf { display: flex; flex-wrap: wrap; gap: 6px; margin-bottom: 4px; }
details.mt-mehr > summary { cursor: pointer; color: var(--gedaempft); font-size: 14px; padding: 10px 0; list-style: none; min-height: 48px; }
details.mt-mehr > summary::-webkit-details-marker { display: none; }
details.mt-mehr > summary::before { content: "▸"; display: inline-block; width: 1.1em; }
details.mt-mehr[open] > summary::before { content: "▾"; }
.mt-befehl { display: block; white-space: nowrap; font-size: 14px; }
.mt-befehl.grund { white-space: normal; }   /* ein ganzer Satz, in einer Zeile wäre er breiter als das iPhone */
`;
function matterStil() {
  if (document.getElementById("matter-stil")) return;
  const s = document.createElement("style");
  s.id = "matter-stil";
  s.textContent = MATTER_STIL;
  document.head.appendChild(s);
}

const MT_TYP = { temperatursensor: "Temperatursensor", ein_aus: "Ein/Aus", kontaktsensor: "Kontaktsensor", wassermelder: "Wassermelder", energiesensor: "Energiesensor" };

// Was der Endpunkt in Matter meldet, lesbar.
function matterWertText(e) {
  if (e.zustand !== "aktiv" || e.matter_wert === null || e.matter_wert === undefined) return `<span class="leer">–</span>`;
  if (e.typ === "temperatursensor") return `<span style="white-space:nowrap">${zahl(tWert(e.wert), tStellen(1))} ${einheit()}</span> <span class="mono unterzeile">${esc(e.matter_wert)}</span>`;
  if (e.typ === "kontaktsensor") return e.matter_wert ? "geschlossen" : "offen";
  return e.matter_wert ? "an" : "aus";
}
function matterZustandChip(e) {
  if (e.zustand === "aktiv") return `<span class="leise">aktiv</span>`;
  return e.geplant ? `<span class="leise">geplant</span>` : `<span class="leise">wartet</span>`;
}
function matterBefehle(e) {
  if (!e.befehle) return `<span class="leer">–</span>`;
  return ["ein", "aus"].map(r => {
    const b = e.befehle[r], titel = r === "ein" ? "Ein" : "Aus";
    return b.verfuegbar ? `<span class="mt-befehl"><span class="leise">${titel} frei</span></span>`
      : `<span class="mt-befehl grund">${titel}: ${esc(grundText(b.grund || "gesperrt"))}</span>`;
  }).join("");
}

export default function seite() {
  let el, timer, sys = null, journal = [], filter = "alle", matter = null, matterFehler = null, mtOffen = false, qrCache = { text: "", svg: "" };

  function versionen() {
    if (!sys) return "";
    const z = S.zustand;
    const zeile = (k, v) => `<div class="zeile"><div class="links unter">${esc(k)}</div><div style="text-align:right">${v}</div></div>`;
    return `<div class="liste">
      ${zeile("Firmware", `<span class="mono">${esc(sys.n.fw)}</span>${sys.simulator ? ` <span class="leise">Simulator</span>` : ""}`)}
      ${zeile("Läuft seit", esc(dauerText(sys.n.laufzeit_s)))}
      ${zeile("WLAN", `${esc(sys.n.wlan.ssid)} · ${zahl(sys.n.wlan.rssi)} dBm · <span class="mono">${esc(sys.n.wlan.ip)}</span>`)}
      ${zeile("Zeit (NTP)", sys.n.ntp.ok ? `ok · ${esc(zeitHMS(sys.n.ntp.letzte_ms))}` : `<span class="rot">nicht synchron</span>`)}
      ${sys.simulator ? zeile("Modus", sys.modus === "replay" ? `Replay ${esc(sys.replay?.datei || "")}` : `Modell · Zeitraffer ${zahl(sys.zeitraffer, 0)}×`) : ""}
      ${zeile("Uhrzeit", esc(z ? z.zeit.replace(/^(\d+)-(\d+)-(\d+)T(.{8}).*/, "$3.$2.$1 $4") : "–"))}
      ${bootschutz(zeile)}
    </div>`;
  }

  // Sicherer Modus (früher Boot-Schutz, §11.3): Zähler unerwarteter Neustarts; ab der Grenze sicherer Modus. Beenden unter Admin.
  function bootschutz(zeile) {
    const b = sys?.bootschutz;
    if (!b) return "";
    if (b.aktiv) {
      return zeile("Sicherer Modus", `<span class="leise">aktiv</span><div class="unterzeile">nur Display, Web und Matter lesend</div>`);
    }
    const stabil = b.neustarts && b.stabil_in_s != null ? ` · zurück auf 0 in ${esc(dauerText(b.stabil_in_s))}` : "";
    return zeile("Sicherer Modus", `<span class="leise">aus</span><div class="unterzeile">unerwartete Neustarts in Folge: ${esc(b.neustarts)} von ${esc(b.grenze)}${stabil}</div>`);
  }

  // Eigene Software und Ersatzplatine: An der Leitung hängt der Regelrechner, das Display-Protokoll gibt es dort nicht
  function leitungRegel() {
    const r = regel(), z = r?.zaehler || {};
    return `<div class="liste">${leseZeile(originalDa() ? "Hauptplatine" : "Regelrechner", r?.verbunden ? "verbunden" : "getrennt")}${leseZeile("Rahmen", zahl(z.rahmen_gut))}${
      leseZeile("CRC-Fehler", zahl(z.crc_fehler))}${leseZeile("Verbindungsabbrüche", zahl(z.verluste))}${leseZeile("Senden", darfSenden() ? "an" : "aus, ohne Sendefreigabe")}</div>`;
  }

  function leitung() {
    if (regelDa()) return leitungRegel();
    if (!sys) return "";
    const z = S.zustand;
    const v = z?.verbindung || {};
    const zustandChip = v.maschine === "ok" ? `<span class="leise">Rahmen kommen</span>` : v.maschine === "start" ? `<span class="leise">nur Startrahmen</span>` : `<span class="leise">still</span>`;
    const r = (titel, l) => `<div class="kz"><div class="k-label">${esc(titel)}</div><div class="k-wert" style="font-size:18px">${zahl(l.rahmen)}<span class="einheit">Rahmen</span></div>
      <div class="unterzeile">${zahl(l.baud)} Bd · CRC-Fehler ${zahl(l.crc_fehler)} · Abbrüche ${zahl(l.abbrueche)}</div></div>`;
    return `<div style="display:flex;gap:8px;align-items:center;flex-wrap:wrap;margin-bottom:10px">${zustandChip}<span class="unterzeile">${zahl(v.rahmen_s, 1)} Rahmen/s</span></div>
      <div class="kennzahlen">${r("Maschine → Display", sys.leitung.m_d)}${r("Display → Maschine", sys.leitung.d_m)}</div>${bruecke()}`;
  }

  // Brücke (nur Betrieb „Eigenes DWIN“ oder durchgereichtes Original, an CN4 steht hier leitungRegel): was N zur Maschine schickt und wie die
  // Tastenfolgen ausgehen. Fehlt der Block (andere Betriebsart, ältere Firmware), entfällt der Abschnitt.
  function bruecke() {
    const b = sys.leitung?.bruecke;
    if (!b) return "";
    const n = x => x == null ? "–" : zahl(x);
    const zeile = (k, v) => `<div class="zeile"><div class="links unter">${esc(k)}</div><div style="text-align:right">${v}</div></div>`;
    const betrieb = { eigenes_dwin: "eigenes Display", durchreichen: "Original-Display, durchgereicht" }[b.betrieb] || b.betrieb;
    const senden = b.senden == null ? "–" : b.senden ? "an" : `<span class="leise">aus, ohne Sendefreigabe</span>`;
    // Beim Durchreichen zählt N weder Rahmen von der Maschine noch Tastenfolgen (leitung_bruecke_info): Zeilen weglassen
    const eigen = b.betrieb !== "durchreichen";
    const folgen = `${n(b.folgen_ok)} gelungen · ${n(b.folgen_abgebrochen)} abgebrochen${b.folge_laeuft ? `<div class="unterzeile">eine Folge läuft gerade</div>` : ""}`;
    return `<div class="liste" style="margin-top:12px">
      ${zeile("Brücke", esc(betrieb || "–"))}
      ${zeile("Senden", senden)}
      ${zeile("Zur Maschine", `${n(b.rahmen)} Rahmen<div class="unterzeile">${n(b.bytes)} Byte · ${n(b.unterdrueckt)} zurückgehalten</div>`)}
      ${eigen ? zeile("Von der Maschine", `${n(b.von_maschine_rahmen)} Rahmen<div class="unterzeile">CRC-Fehler ${n(b.von_maschine_crc_fehler)}</div>`) : ""}
      ${zeile("Tasten", `${n(b.tasten_bestaetigt)} von ${n(b.tasten_eingespeist)} bestätigt<div class="unterzeile">verworfen ${n(b.tasten_verworfen)} · eigene Seitenwechsel ${n(b.seitenmeldungen)}</div>`)}
      ${eigen ? `${zeile("Tastenfolgen", folgen)}
      <div class="zeile"><div class="links"><div class="titel">Letzter Abbruch</div><div class="unter">${b.folge_grund ? esc(b.folge_grund) : "keiner"}</div></div></div>` : ""}
    </div>`;
  }

  function geraete() {
    if (!sys) return "";
    const d = sys.display;
    const box = S.vertrag.werte.filter(x => x.id.startsWith("box.") && w(x.id) != null);   // ohne Box gibt es davon nichts
    const anzeige = ohneDisplay() ? "" : `<div class="zeile"><div class="links"><div class="titel">Display</div>
        <div class="unter">${d.verbunden ? `verbunden seit ${esc(vorText(d.seit_ms, S.zustand?.ms))} · fw ${esc(d.fw || "–")} · Link ${esc(d.link ?? "–")}` : "nicht verbunden"}${d.beruehrung_ms ? ` · zuletzt bedient ${esc(vorText(d.beruehrung_ms, S.zustand?.ms))}` : ""}${d.verworfen ? ` · ${d.verworfen} Rahmen verworfen` : ""}</div></div>
        ${d.verbunden ? `<span class="leise">verbunden</span>` : `<span class="leise">getrennt</span>`}</div>`;
    return !anzeige && !box.length ? "" : `<div class="liste">${anzeige}
      ${box.map(b => `<div class="zeile"><div class="links"><div class="titel">${esc(b.label)}</div></div><div style="text-align:right">${wertHTML(b.id)}</div></div>`).join("")}</div>`;
  }

  function abdeckung() {
    if (!sys) return "";
    const z = sys.vertrag.werte;
    const summe = Object.values(z).reduce((a, b) => a + b, 0) || 1;
    const reihenfolge = ["belegt", "wahrscheinlich", "hypothese", "offen", "geplant"];
    return `<div style="display:flex;height:14px;border-radius:7px;overflow:hidden;margin:4px 0 12px">${reihenfolge.map(s => z[s] ? `<i style="width:${(z[s] / summe * 100).toFixed(1)}%;background:${ST_FARBE[s]}" title="${esc(s)}: ${z[s]}"></i>` : "").join("")}</div>
      <div class="kennzahlen">${reihenfolge.map(s => `<div class="kz"><div class="k-label">${statusBadge(s)}</div><div class="k-wert">${zahl(z[s] || 0)}<span class="einheit">Werte</span></div></div>`).join("")}</div>
      <div class="unterzeile">${summe} Werte · Absichten ${Object.entries(sys.vertrag.absichten || {}).map(([k, v]) => `${v} ${esc(k)}`).join(", ")}</div>`;
  }

  function matterQr(text) {
    if (qrCache.text !== text) qrCache = { text, svg: qrSvg(text, { ecc: "M", titel: "Matter-Kopplungscode " + text }) };
    return qrCache.svg;
  }

  function matterHTML() {
    if (!S.vertrag) return "";
    if (!S.vertrag.matter) return `<div class="leerhinweis">Matter ist nicht eingerichtet.</div>`;
    if (!matter) return `<div class="leerhinweis">${matterFehler ? `Matter-Daten nicht lesbar: ${esc(matterFehler)}` : "lädt …"}</div>`;
    const m = matter, k = m.kopplung, g = m.geraet;
    const chips = `<div class="mt-kopf">${m.gekoppelt ? `<span class="leise">gekoppelt · ${m.controller_anzahl} ${m.controller_anzahl === 1 ? "Steuerung" : "Steuerungen"}</span>` : `<span class="leise">nicht gekoppelt · kopplungsbereit</span>`}
      ${g.test_ids ? `<span class="leise" title="Herstellerkennung ${esc(g.vendor_id_hex)} ist eine Test-ID der Matter-Spezifikation">Testkennung</span>` : ""}
      ${k.demo ? `<span class="leise" title="feste Werte für Simulator und Entwicklung, im Gerät je Exemplar eigene">Demo-Kopplungsdaten</span>` : ""}</div>`;
    const kopplung = `<div class="mt-kopplung"><div class="mt-qr">${matterQr(k.qr)}</div>
      <div class="unterzeile">Manueller Kopplungscode</div><div class="mt-code">${esc(k.manuell_lesbar)}</div>
      <div class="mono unterzeile">${esc(k.qr)}</div>
      <div class="unterzeile">Kennung <span class="mono">${esc(k.diskriminator)} (0x${Number(k.diskriminator).toString(16).toUpperCase().padStart(3, "0")})</span> · Entdeckung ${esc((k.entdeckung || []).join(", ").toUpperCase() || "–")}</div></div>`;
    const links = m.gekoppelt
      ? `<details class="mt-mehr"${mtOffen ? " open" : ""}><summary>Kopplungscode anzeigen</summary>${kopplung}</details>`
      : kopplung;
    const zeile = (kk, v) => `<div class="zeile"><div class="links unter">${esc(kk)}</div><div style="text-align:right">${v}</div></div>`;
    const ctrl = m.controller.length
      ? m.controller.map(c => `<div class="zeile"><span class="leise" title="Nummer der Steuerung">${esc(c.fabric_index)}</span><div class="links"><div class="titel">${esc(c.name)}</div>
          ${c.seit_ms == null ? "" : `<div class="unter">gekoppelt ${esc(vorText(c.seit_ms, S.zustand?.ms))}</div>`}</div></div>`).join("")
      : `<div class="leerhinweis">Noch keine Steuerung.${info("QR-Code in Apple Home, Google Home oder Home Assistant scannen.", "Koppeln")}</div>`;
    const rechts = `${chips}<div class="liste">
        ${zeile("Gerät", `${esc(g.name)} · ${esc(g.hersteller)}`)}
        ${zeile("Hersteller / Produkt", `<span class="mono">${esc(g.vendor_id_hex)} / ${esc(g.product_id_hex)}</span>`)}
        ${zeile("Steuerungen", `${zahl(m.controller_anzahl)} von ${zahl(m.max_controller)}`)}
      </div>
      <div class="liste" style="margin-top:6px">${ctrl}</div>`;
    const ep = regelDa() ? m.endpunkte.filter(e => !e.geplant) : m.endpunkte;
    const mitStatus = !regelDa();
    const typText = e => `${esc(MT_TYP[e.typ] || e.typ)}<br><span class="mono unterzeile">${esc(e.geraetetyp_name || "")} ${esc(e.geraetetyp || "")}</span>`;
    const tab = `<div class="tabelle-huelle nur-breit"><table><thead><tr><th>EP</th><th>Name</th><th>Typ</th><th>Quelle</th><th>meldet</th>${mitStatus ? "<th>Status</th>" : ""}<th>Grund</th><th>Befehle</th></tr></thead><tbody>
      ${ep.map(e => `<tr><td class="mono">${esc(e.id)}</td><td><b>${esc(e.name)}</b></td><td>${typText(e)}</td>
        <td><span class="mono unterzeile">${esc(e.wert_id)}</span>${mitStatus ? `<br>${statusBadge(e.wert_status)}` : ""}</td><td>${matterWertText(e)}</td>${mitStatus ? `<td>${matterZustandChip(e)}</td>` : ""}
        <td class="unterzeile">${esc(grundText(e.grund || "–"))}</td><td>${matterBefehle(e)}</td></tr>`).join("")}</tbody></table></div>`;
    const karten = `<div class="karten nur-mobil">${ep.map(e => `<div class="karte"><div class="k-kopf"><b>${esc(e.id)} · ${esc(e.name)}</b>${mitStatus ? matterZustandChip(e) : ""}</div>
      <dl class="k-zeilen"><dt>Typ</dt><dd>${esc(MT_TYP[e.typ] || e.typ)} <span class="mono unterzeile">${esc(e.geraetetyp || "")}</span></dd>
      <dt>Quelle</dt><dd><span class="mono">${esc(e.wert_id)}</span> ${statusBadge(e.wert_status)}</dd><dt>meldet</dt><dd>${matterWertText(e)}</dd>
      ${e.grund ? `<dt>Grund</dt><dd>${esc(grundText(e.grund))}</dd>` : ""}${e.befehle ? `<dt>Befehle</dt><dd>${matterBefehle(e)}</dd>` : ""}</dl></div>`).join("")}</div>`;
    return `<div class="mt-oben"><div>${links}</div><div>${rechts}</div></div>${tab}${karten}`;
  }

  function landkarte() {
    if (!S.vertrag || !S.zustand) return "";
    const werte = S.vertrag.werte;
    const tab = `<div class="tabelle-huelle nur-breit"><table><thead><tr><th>Wert</th><th>Status</th><th>Herkunft</th><th>Quelle</th><th>Hinweis</th><th>aktuell</th></tr></thead><tbody>
      ${werte.map(d => { const e = eintrag(d.id); return `<tr><td><b>${esc(d.label)}</b><br><span class="mono unterzeile">${esc(d.id)}</span></td><td>${statusBadge(e.status)}</td>
        <td>${esc(HERKUNFT_TEXT[e.herkunft] || "–")}</td><td class="mono">${esc(d.quelle_text || "–")}</td><td class="unterzeile">${esc(gradText(d.hinweis || ""))}${d.text ? `<br>${esc(d.text)}` : ""}</td><td>${wertAnalyse(d.id)}</td></tr>`; }).join("")}</tbody></table></div>`;
    const karten = `<div class="karten nur-mobil">${werte.map(d => { const e = eintrag(d.id); return `<div class="karte"><div class="k-kopf"><b>${esc(d.label)}</b>${statusBadge(e.status)}</div>
      <dl class="k-zeilen"><dt>ID</dt><dd class="mono">${esc(d.id)}</dd><dt>aktuell</dt><dd>${wertAnalyse(d.id)}</dd><dt>Herkunft</dt><dd>${esc(HERKUNFT_TEXT[e.herkunft] || "–")}</dd>
      <dt>Quelle</dt><dd class="mono">${esc(d.quelle_text || "–")}</dd><dt>Hinweis</dt><dd>${esc(d.hinweis || "")}</dd></dl></div>`; }).join("")}</div>`;
    return tab + karten;
  }

  // Eigene Software: nur, was diese Maschine liefert: Name, Wert, Kennung
  function werteListe() {
    if (!S.vertrag || !S.zustand) return "";
    const da = S.vertrag.werte.filter(d => w(d.id) !== null && w(d.id) !== undefined);
    return `<div class="liste">${da.map(d => `<div class="zeile"><div class="links"><div class="titel">${esc(d.label)}</div>
      <div class="unter mono">${esc(d.id)}</div></div><div style="text-align:right">${wertAnalyse(d.id)}</div></div>`).join("")}</div>`;
  }

  function journalZeichnen() {
    const arten = ["alle", ...new Set(journal.map(j => j.art))];
    const l = journal.filter(j => filter === "alle" || j.art === filter).slice(0, 150);
    setHTML($("#s-jfilter", el), `<div class="segment umbruch">${arten.slice(0, 8).map(a => `<button data-jfilter="${esc(a)}" class="${a === filter ? "aktiv" : ""}">${esc(a === "alle" ? "Alle" : JOURNAL_ART[a] || a)}</button>`).join("")}</div>`);
    setHTML($("#s-journal", el), l.length ? l.map(j => `<div class="zeile"><span class="zeit">${esc(zeitHMS(j.ms))}</span><span class="art">${esc(JOURNAL_ART[j.art] || j.art)}</span><div class="links">${esc(gradText(j.text))}</div></div>`).join("") : `<div class="leerhinweis">Keine Einträge.</div>`);
  }

  async function laden() {
    try { sys = await api("/api/v1/system"); S.system = sys; } catch { /* Band */ }
    try { journal = (await api("/api/v1/journal?anzahl=200")).eintraege; } catch { /* Band */ }
    if (S.vertrag?.matter) {
      try { matter = await api("/api/v1/matter"); matterFehler = null; } catch (e) { matterFehler = e.message; if (e.status === 404) matter = null; }
    }
    zeichnen();
  }
  function zeichnen() {
    setHTML($("#s-versionen", el), versionen());
    setHTML($("#s-leitung", el), leitung());
    const g = geraete();
    setHTML($("#s-geraete", el), g);
    $("#s-geraete-kachel", el).hidden = !!sys && !g;
    setHTML($("#s-matter", el), matterHTML());
    setHTML($("#s-werte", el), regelDa() ? werteListe() : abdeckung() + landkarte());
    $("#s-matter-kachel", el).hidden = !matter;
    journalZeichnen();
  }

  return {
    async aufbauen(x) {
      el = x;
      matterStil();
      el.innerHTML = `<div class="raster r3">
        <section class="kachel"><h2>Versionen und Netz</h2><div id="s-versionen"></div></section>
        <section class="kachel"><h2>Leitung</h2><div id="s-leitung"></div></section>
        <section class="kachel" id="s-geraete-kachel"><h2>Display und Gerät</h2><div id="s-geraete"></div></section>
        <section class="kachel voll" id="s-matter-kachel">${kopfInfo("Matter", "Aktiv heißt: Der Endpunkt meldet echte Werte bzw. nimmt Befehle an. Ein/Aus über Matter ist eine Absicht mit Quelle „matter“ und gilt als Fern-Ein. Matter-Aus heißt Standby.\nWeitere Steuerungen koppelt man über die App einer vorhandenen Steuerung.")}<div id="s-matter"></div></section>
        <section class="kachel voll"><h2>Alle Werte</h2><div id="s-werte"></div></section>
        <section class="kachel voll"><h2>Journal</h2><div id="s-jfilter" style="margin-bottom:8px"></div><div class="liste journal" id="s-journal"></div></section>
      </div>`;
      // setHTML ersetzt den Abschnitt bei jeder Änderung; den Klappzustand merken, damit er offen bleibt.
      el.addEventListener("toggle", ev => { if (ev.target.classList?.contains("mt-mehr")) mtOffen = ev.target.open; }, true);
      el.addEventListener("click", ev => { const f = ev.target.closest("[data-jfilter]"); if (f) { filter = f.dataset.jfilter; journalZeichnen(); } });
      await laden();
      timer = setInterval(laden, 3000);
    },
    zustand() { setHTML($("#s-leitung", el), leitung()); },
    abbauen() { clearInterval(timer); },
  };
}
