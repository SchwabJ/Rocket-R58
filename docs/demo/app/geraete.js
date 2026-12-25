// Einstellungen der Ersatzplatine unter Einstellungen (An der Maschine, Erinnerungen, Shot-Ziel): Unterbodenlicht, Summer, Mini-Display, Pflege nach Litern.
// Alles sind Regeln (PUT /api/v1/regeln); Texte, Einheiten und Grenzen kommen aus dem Vertrag (S.rdef).
import { S, esc, api, toast, zahl } from "./app.js";
import { regelZeile } from "./komma.js";
import { I, schalter, regelFehler, feldBreite, kopfInfo, mitInfo } from "./ui.js";
import { originalDa } from "./regel.js";
import { t as tr } from "./sprache.js";

const rd = id => S.rdef[id];
const titelVon = (id, t) => t || rd(id)?.label || id;

/** Auswahl (Regel mit werte) als Knopfleiste. erklaerung (optional) steht hinter dem ⓘ am Titel. */
export function wahlZeile(regeln, id, titel, sub, namen = {}, erklaerung = "") {
  const d = rd(id);
  if (!d?.werte) return "";
  const aktuell = regeln?.[id] ?? d.standard;
  const w = d.werte.map(v => `<button data-regel-setzen="${esc(id)}" data-wert="${esc(v)}" class="${aktuell === v ? "an" : ""}">${esc(namen[v] || v)}</button>`).join("");
  const stapeln = d.werte.length > 2 || d.werte.some(v => String(namen[v] || v).length > 8);
  const t = titelVon(id, titel);
  return `<div class="zeile${stapeln ? " gestapelt" : ""}"><span class="links"><span class="titel">${erklaerung ? mitInfo(t, erklaerung) : esc(t)}</span>${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span><span class="r"><span class="segment" style="margin:0">${w}</span></span></div>`;
}
/** an/aus: Text-Regel [an, aus] oder Zahl-Regel 0/1. */
export function schalterZeile(regeln, id, titel, sub) {
  const d = rd(id);
  if (!d) return "";
  const text = !!d.werte;
  const v = regeln?.[id] ?? d.standard;
  const an = text ? v === "an" : v === 1;
  const neu = text ? (an ? "aus" : "an") : (an ? 0 : 1);
  return `<div class="zeile"><span class="links"><span class="titel">${esc(titelVon(id, titel))}</span>${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span>
    <span class="r">${schalter(an, titelVon(id, titel), `data-regel-setzen="${esc(id)}" data-wert="${esc(neu)}" data-typ="${text ? "t" : "z"}"`)}</span></div>`;
}
/** Zahlenfeld für große Bereiche (Baudrate). */
function feldZeile(regeln, id, titel, sub) {
  const d = rd(id);
  if (!d?.bereich) return "";
  const v = regeln?.[id] ?? d.standard;
  return `<div class="zeile"><span class="links"><span class="titel">${esc(titelVon(id, titel))}</span>${sub ? `<span class="sub">${esc(sub)}</span>` : ""}</span>
    <span class="r"><input type="number" class="zahlfeld" ${feldBreite(d.bereich[0], d.bereich[1], v)} inputmode="numeric" min="${d.bereich[0]}" max="${d.bereich[1]}" data-regel-feld="${esc(id)}" value="${v ?? ""}" aria-label="${esc(titelVon(id, titel))}"><span class="einheit-text">${esc(d.einheit || "")}</span></span></div>`;
}
const hex = n => Math.max(0, Math.min(255, Math.round(n ?? 0))).toString(16).padStart(2, "0");
function farbZeile(regeln) {
  if (!rd("licht.rot")) return "";
  const c = "#" + hex(regeln?.["licht.rot"] ?? rd("licht.rot").standard) + hex(regeln?.["licht.gruen"] ?? rd("licht.gruen").standard) + hex(regeln?.["licht.blau"] ?? rd("licht.blau").standard);
  return `<div class="zeile"><span class="links"><span class="titel">${tr("Farbe")}</span><span class="sub">${tr("gilt im Modus „fest“ und als Grundfarbe")}</span></span><span class="r"><input type="color" data-farbe value="${c}" aria-label="${tr("Farbe des Unterbodenlichts")}"></span></div>`;
}

const liste = z => z.filter(Boolean).join("");
const abschnitt = (titel, zeilen) => zeilen ? `<h2>${esc(titel)}</h2><div class="liste">${zeilen}</div>` : "";

/** Schwellen der Diagnose-Warnungen (Regeln diagnose.warn_*), für die Seite Diagnose. */
export function warnungsAbschnitt(regeln, strom = true) {
  if (!regeln || !rd("diagnose.warn_heizstrom")) return "";
  const gruppe = (an, titel, sub, felder) => schalterZeile(regeln, an, titel, sub) + felder.map(([id, t]) => regelZeile(regeln, id, t)).join("");
  return `${kopfInfo(tr("Warnungen einstellen"), tr("Die Warnungen zeigen nur an (Meldung, Ton, Journal) und schalten nichts ab; den Schutz übernimmt allein der Regelrechner.\nFüllventil, Nachfüllen und Wasserzufuhr sind aus gemessenen Werten berechnet. Die übrigen Startwerte haben keine Quelle: nach den ersten Wochen an der Maschine nachstellen.\nNachts bleibt der Ton aus, solange die Lautstärke Nacht (An der Maschine › Töne) auf 0 steht."))}<div class="liste">
    ${strom ? gruppe("diagnose.warn_heizstrom", tr("Heizstrom weicht ab"), tr("gegen den gelernten Heizstrom, Kaffee und Dampf getrennt"), [["diagnose.warn_heizstrom_prozent", tr("Abweichung ab")], ["diagnose.warn_heizstrom_messungen", tr("Messungen in Folge")]])
      + gruppe("diagnose.warn_nullpunkt", tr("Nullpunkt Stromsensor"), tr("Drift gegen die erste Messung"), [["diagnose.warn_nullpunkt_mv", tr("Drift ab")]]) : ""}
    ${gruppe("diagnose.warn_fuellventil", tr("Füllventil undicht"), tr("Dampfkessel verliert im Bezug Wärme"), [["diagnose.warn_fuellventil_k_min", tr("Wärmeverlust ab")], ["diagnose.warn_fuellventil_bezuege", tr("in Folge")]])}
    ${gruppe("diagnose.warn_nachfuellen", tr("Kein Nachfüllen"), tr("Dampf ohne Nachfüllen"), [["diagnose.warn_nachfuellen_ml", tr("Verdampft ab")]])}
    ${gruppe("diagnose.warn_zulauf", tr("Wasserzufuhr"), tr("Kaffee wird im Bezug nicht kälter"), [])}
    ${gruppe("diagnose.warn_neustarts", tr("Gehäufte Neustarts"), tr("unerwartete Neustarts je Rechner"), [["diagnose.warn_neustarts_anzahl", tr("Mehr als")], ["diagnose.warn_neustarts_stunden", "in"]])}
    ${gruppe("diagnose.warn_fehler", tr("Gehäufte Fehler"), tr("derselbe Fehler mehrfach"), [["diagnose.warn_fehler_anzahl", tr("Mehr als")], ["diagnose.warn_fehler_stunden", "in"]])}</div>`;
}

/** Software des kleinen Displays (GET platine/mini): Stand und Knopf. Eine Antwort vom Display gibt es nicht, ob es geklappt hat, sieht man am Glas. */
export function miniSoftware(m, sendet, standby) {
  if (!m?.version) return "";
  const sub = m.laeuft ? `${m.prozent}\u00a0%` : m.ergebnis === "gesendet" ? tr("Gesendet") : m.ergebnis === "abgebrochen" ? tr("Abgebrochen, bitte neu starten") : standby ? "" : tr("Nur im Standby");
  return kopfInfo(tr("Software"), tr("Das Update läuft über die Hauptplatine und dauert rund 6 Minuten. So lange zeigt das kleine Display nichts an und die Maschine bleibt am besten im Standby.\nDas kleine Display kann nicht antworten: Ob es geklappt hat, siehst du am Glas. Bleibt es dunkel, starte das Update noch einmal."))
    + `<div class="liste"><div class="zeile"><span class="links"><span class="titel">${tr("Version {version}", { version: m.version })}</span>${sub ? `<span class="sub">${sub}</span>` : ""}</span>
      ${m.laeuft ? "" : `<span class="r"><button class="knopf klein" data-mini-start ${sendet || !standby ? "disabled" : ""}>${tr("Aufspielen")}</button></span>`}</div>
      ${m.laeuft ? `<div class="fuellung" style="margin:0 16px 14px" role="progressbar" aria-label="${tr("Update kleines Display")}" aria-valuemin="0" aria-valuemax="100" aria-valuenow="${m.prozent}"><i style="display:block;height:100%;width:${m.prozent}%;background:var(--heizt)"></i></div>` : ""}</div>`;
}

/** Ein Abschnitt der Geräte-Einstellungen mit Überschrift: art = licht, summer oder mini. */
export function geraeteAbschnitt(art, regeln) {
  if (!regeln) return "";
  if (art === "licht") return abschnitt(tr("Unterbodenlicht"), liste([wahlZeile(regeln, "licht.modus", tr("Modus"), "", { aus: tr("aus"), fest: tr("fest"), zustand: tr("nach Zustand") }), farbZeile(regeln),
    regelZeile(regeln, "licht.helligkeit_tag", tr("Helligkeit Tag")), regelZeile(regeln, "licht.helligkeit_nacht", tr("Helligkeit Nacht")),
    regelZeile(regeln, "licht.bezug_plus", tr("Im Bezug heller um")), regelZeile(regeln, "licht.anzahl", tr("Anzahl LEDs"))]));
  if (art === "summer") return abschnitt(tr("Summer"), liste([wahlZeile(regeln, "summer.modus", tr("Summer")), regelZeile(regeln, "summer.lautstaerke", tr("Lautstärke Tag")),
    regelZeile(regeln, "summer.lautstaerke_nacht", tr("Lautstärke Nacht"))])) +
    abschnitt(tr("Töne bei"), liste(["bereit", "ziel_erreicht", "bezug_ende", "fehler", "erinnerung", "taste"].map(a => schalterZeile(regeln, "summer." + a, TON[a]))));
  if (art === "mini" && originalDa()) {   // Shot-Timer an CN9 mit eigener Software
    const an = (regeln["mini.an"] ?? "an") === "an";
    return `<div class="liste">${schalterZeile(regeln, "mini.an", tr("Kleines Display"))}</div>` + (an ?
      abschnitt(tr("Zeigt"), liste([schalterZeile(regeln, "mini.timer", tr("Shot-Timer")), schalterZeile(regeln, "mini.heizen", tr("Heizen")),
        schalterZeile(regeln, "mini.pumpe", tr("Pumpe und Füllen")), schalterZeile(regeln, "mini.bereit", tr("Bereit")),
        (regeln["mini.timer"] ?? "an") === "an" && regelZeile(regeln, "mini.halten_s", tr("Letzte Zeit bleibt"))])) +
      abschnitt(tr("Helligkeit"), liste([regelZeile(regeln, "mini.helligkeit_tag", tr("Tag")), regelZeile(regeln, "mini.helligkeit_nacht", tr("Nacht"))])) : "");
  }
  if (art === "mini") return abschnitt(tr("Mini-Display"), liste([wahlZeile(regeln, "mini.protokoll", tr("Protokoll"), tr("Original-Protokoll unbekannt")),
    regelZeile(regeln, "mini.helligkeit_tag", tr("Helligkeit Tag")), regelZeile(regeln, "mini.helligkeit_nacht", tr("Helligkeit Nacht"))])) +
    abschnitt(tr("Mitschnitt"), liste([schalterZeile(regeln, "mini.mitschnitt", tr("Mitschnitt")), feldZeile(regeln, "mini.baud", tr("Baudrate")),
      rd("mini.baud") ? `<a class="zeile tipp" href="#/service"><span class="links"><span class="titel">${tr("Mitschnitt ansehen")}</span><span class="sub">${tr("unter Service")}</span></span><span class="r">${I.chev}</span></a>` : ""]));
  return "";
}
// Klartext der Ton-Schalter (Regeln summer.*); fehlt einer, gilt das Label aus dem Protokoll
const TON = { bereit: tr("Maschine bereit"), ziel_erreicht: tr("Zielgewicht erreicht"), bezug_ende: tr("Bezug zu Ende"), fehler: tr("Fehler"), erinnerung: tr("Erinnerung"), taste: tr("Tastenklick") };

export function geraeteAbschnitte(regeln) {
  return ["licht", "summer", "mini"].map(a => geraeteAbschnitt(a, regeln)).join("");
}

async function schreiben(id, wert) {
  try { return await api("/api/v1/regeln", { methode: "PUT", koerper: { [id]: wert } }); }
  catch (e) { toast(regelFehler(e), true); return null; }
}

/** Klicks und Eingaben der Abschnitte. neu(regeln) bekommt die gespeicherten Regeln. */
export function geraeteBinden(el, neu) {
  el.addEventListener("click", async ev => {
    const b = ev.target.closest("[data-regel-setzen]");
    if (!b || b.disabled) return;
    const w = b.dataset.typ === "z" ? Number(b.dataset.wert) : b.dataset.wert;
    const r = await schreiben(b.dataset.regelSetzen, w);
    if (r) neu(r);
  });
  el.addEventListener("change", async ev => {
    const t = ev.target;
    if (t.dataset?.farbe !== undefined) {
      const v = t.value, k = { "licht.rot": parseInt(v.slice(1, 3), 16), "licht.gruen": parseInt(v.slice(3, 5), 16), "licht.blau": parseInt(v.slice(5, 7), 16) };
      try { neu(await api("/api/v1/regeln", { methode: "PUT", koerper: k })); } catch (e) { toast(regelFehler(e), true); }
      return;
    }
    const id = t.dataset?.regelFeld;
    if (!id) return;
    const n = Number(t.value), d = rd(id);
    if (!Number.isFinite(n) || n < d.bereich[0] || n > d.bereich[1]) { toast(tr("Möglich: {a} bis {b}", { a: zahl(d.bereich[0]), b: zahl(d.bereich[1]) }), true); return; }
    const r = await schreiben(id, Math.round(n));
    if (r) neu(r);
  });
}
