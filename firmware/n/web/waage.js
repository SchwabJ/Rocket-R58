// Waage in der App: Zustände in Worten, die Karte für den laufenden Shot mit Kurve, Ziel und Automatik und die Kurve im Logbuch.
// Die Werte kommen aus dem Zustand (regel.waage), die Einrichtung aus GET /api/v1/waage (seiten/waage.js). Ohne Waage liefert
// alles hier nichts, der Shot sieht dann aus wie ohne sie.
import { S, esc, zahl, api, toast, w, darfSenden } from "./app.js";
import { regel } from "./regel.js";
import { linien } from "./diagramm.js";
import { mitInfo, schalter, stepper } from "./ui.js";
import { t as tr, kernText } from "./sprache.js";

export const STAND = {
  verbindet: tr("sucht"), verbunden: tr("verbunden"), nicht_gefunden: tr("nicht gefunden"), nicht_erreichbar: tr("nicht erreichbar"),
  antwortet_nicht: tr("antwortet nicht"), keine_waage: tr("keine Waage"), unverstaendlich: tr("Antwort unverständlich"), getrennt: tr("getrennt"),
  ruht: tr("pausiert"), kein_wlan: tr("kein WLAN"), aus: tr("nicht eingerichtet"),
};
/** Warum das Gewicht im laufenden Bezug nicht mehr zählt (regel.waage.gewicht_zaehlt_nicht). */
export const GRUND = {
  waage_weg: tr("Waage weg"), waage_neu: tr("Waage neu gestartet"), waage_aus: tr("Waage aus"), tariert: tr("Tariert"),
  tasse_weg: tr("Tasse weg"), stoss: tr("Stoß"), lief_schon: tr("Bezug lief schon"), abgelehnt: tr("Stopp abgelehnt"),
};
export const ENDE = { aus: tr("Aus"), gewicht: tr("Gewicht"), zeit: tr("Zeit"), zuerst: tr("Was zuerst eintritt") };
export const ENDE_INFO = tr("Aus: Der Bezug endet mit dem Hebel.\nGewicht: Der Bezug endet beim Zielgewicht. Er hört etwas früher auf, weil noch Kaffee nachtropft. Wie viel, lernt die Maschine selbst.\nZeit: Der Bezug endet nach der eingestellten Zeit, auch ohne Waage.\nWas zuerst eintritt: Gewicht oder Zeit, je nachdem, was eher erreicht ist.\nFällt die Waage im Bezug aus, läuft er weiter. Dann zählen nur noch die Zeit und der Hebel.");

export const waageLaden = async () => { try { return await api("/api/v1/waage"); } catch { return null; } };
/** Verbunden, aber ausgeschaltet: zwischen den Bezügen der Normalfall. */
export const waageAus = () => waageJetzt()?.stand === "aus";
/** Nach dem Speichern gilt der Wert sofort, nicht erst mit der nächsten Abfrage. */
export const merken = r => { if (S.regeln) for (const k in r) if (/^(shot|waage)\./.test(k)) S.regeln[k] = r[k]; };
// Der getippte Schalter gilt, bis der Zustand ihn trägt: Die Waage braucht dafür 1 bis 3 s
let getippt = null;
/** Zeile „Waage“ mit Schalter (Startseite, Seite Waage), wie die Taste oben am Display: nur an und aus. Ob sie beim Bezug von selbst
    angeht und wann er endet, steht im Rezept. Ausgeschaltet wird im Bezug nicht. */
export function waageZeile() {
  const wg = waageJetzt();
  if (wg?.quelle !== "funk") return "";
  const weg = wg.stand === "getrennt", ist = wg.stand !== "aus";
  if (getippt && (weg || ist === getippt.an || Date.now() > getippt.bis)) getippt = null;
  const an = weg ? null : getippt?.an ?? ist;
  return `<div class="zeile"><span class="links"><span class="titel">${tr("Waage")}</span>${weg ? `<span class="sub rot">${tr("antwortet nicht")}</span>` : ""}</span>
    <span class="r">${schalter(an, tr("Waage"), weg || an && wg.bezug ? "data-waage-schalten disabled" : "data-waage-schalten")}</span></div>`;
}
/** Klick auf den Schalter: true, wenn es einer war. neu() zeichnet die Seite. */
export async function waageKlick(ev, neu) {
  const k = ev.target.closest("[data-waage-schalten]");
  if (!k) return false;
  if (k.disabled) return true;
  const an = k.getAttribute("aria-checked") !== "true", meins = getippt = { an, bis: Date.now() + 6000 };
  neu();
  try { await api("/api/v1/waage", { methode: "POST", koerper: { aktion: an ? "an" : "aus" } }); }
  catch (e) {
    if (getippt === meins) getippt = null;
    toast(!e.status ? tr("Keine Verbindung zum Gerät.") : kernText(e.daten?.fehler) || tr("Ließ sich nicht schalten."), true);
    neu();
  }
  return true;
}
export const waageJetzt = () => regel()?.waage || null;
/** Eine Waage ist da: über Funk eingerichtet oder auf der Ersatzplatine eingebaut. */
export const waageDa = () => !!waageJetzt()?.quelle;
/** Auswahl „Ende des Bezugs“: Gewicht nur mit Waage. Eine gespeicherte Wahl bleibt sichtbar, auch wenn die Waage fehlt. */
export const endeArten = gewaehlt => Object.keys(ENDE).filter(a => waageDa() || a === "aus" || a === "zeit" || a === gewaehlt);
/** Wobei ein Bezug endet: „38 g“, „28 s“ oder „38 g oder 28 s“. */
export const endeText = (art, g, s) => {
  const a = g == null ? tr("nicht festgelegt") : gramm(g), b = `${zahl(s)}\u00a0s`;
  return art === "gewicht" ? a : art === "zeit" ? b : art === "zuerst" ? tr("{a} oder {b}", { a, b }) : ENDE.aus;
};
/** Ganze Gramm ohne Komma („30 g“), sonst eine Stelle. */
export const gramm = v => `${zahl(v, v % 1 ? 1 : 0)}\u00a0g`;

// ------------------------------------------------------------------ Kurve des laufenden Shots
// Der ESP schickt nur den Augenblick, die Kurve sammelt die App. Sie liegt hier und nicht in der Seite, damit ein Seitenwechsel im
// Bezug nichts verliert. Kommt die App erst mitten im Bezug dazu, beginnt die Linie dort.
const lauf = { an: false, ab: null, punkte: [], mit: false };   // ab: ms, zu denen die Bezugszeit 0 war; mit: Karte mit Waage
S.hoerer.add(z => {
  const wg = z?.regel?.waage;
  if (!wg?.quelle) return;
  const an = wg.bezug && w("bezug.laeuft") === true, s = w("bezug.dauer_s") || 0, ab = z.ms - s * 1000;
  if (an && (!lauf.an || lauf.ab != null && s > 0 && ab > lauf.ab + 5000)) { lauf.punkte = []; lauf.ab = null; lauf.mit = false; }   // neuer Bezug, auch nach einem Schlaf der App
  // Sie geht erst mit dem Hebel an und schickt 1 bis 3 s kein Gewicht. Verbunden genügt deshalb für die Karte mit Waage. Kommt auch
  // danach keins, meldet der ESP „waage_weg“ (NWG_WARTE_MS): dann einmal auf die Karte ohne Waage, bis zum nächsten Bezug
  if (an) lauf.mit = wg.netto_g != null || lauf.punkte.some(p => p[1] != null) || (lauf.mit || wg.stand !== "getrennt") && wg.gewicht_zaehlt_nicht !== "waage_weg";
  lauf.an = an;
  if (an && s > 0) lauf.ab = Math.min(lauf.ab ?? Infinity, ab);   // dauer_s kann ganze Sekunden sein: der früheste Anfang stimmt
  if (!an && wg.netto_g == null || lauf.punkte.length > 900) return;
  lauf.punkte.push([z.ms, wg.netto_g]);
});

const schrittY = hoch => hoch <= 45 ? 10 : hoch <= 90 ? 20 : hoch <= 200 ? 50 : 100;
const bisZu = (hoch, schritt) => Array.from({ length: Math.floor(hoch / schritt + 1e-6) + 1 }, (_, i) => i * schritt);
function xMarken(ende, letzte = null) {
  const s = ende > 90 ? 30 : ende > 60 ? 20 : 10, t = bisZu(ende, s).filter(v => letzte == null || v < letzte - 4);
  if (letzte != null) t.push(letzte);
  return t.map((v, i) => [v, i === t.length - 1 ? `${zahl(v)} s` : zahl(v)]);
}
function liveKurve(wg, z, W) {
  if (lauf.ab == null) return "";
  const punkte = lauf.punkte.map(([ms, g]) => [(ms - lauf.ab) / 1000, g]).filter(([x]) => x >= 0);
  if (punkte.filter(([, g]) => g != null).length < 2) return "";
  const erster = punkte.findIndex(([, g]) => g != null);   // am Hebel ist das Gewicht null, die erste Meldung kommt etwas später
  if (punkte[erster][0] < 6.5) punkte.splice(0, erster, [0, 0]);
  const ende = Math.max(35, (z?.bis_s ?? 0) + 5, punkte[punkte.length - 1][0]);
  const hoch = Math.max(wg.ziel_g ?? 0, ...punkte.map(([, g]) => g ?? 0), 20) * 1.2;
  return `<div class="shot-kurve">${linien({ w: W, h: 190, x: [0, ende], y: [0, hoch], yt: bisZu(hoch, schrittY(hoch)), xt: xMarken(ende),
    baender: z ? [{ von: z.von_s, bis: z.bis_s, farbe: "var(--zielband)" }] : [], linienY: wg.ziel_g ? [{ y: wg.ziel_g, farbe: "var(--ziel)" }] : [],
    reihen: [{ punkte, farbe: "var(--kupfer)", breite: 3, punkt: true }], titel: tr("Gewicht") })}</div>`;
}

const kachel = (wert, einheit, text) => `<div><b>${wert}${einheit ? `<small> ${einheit}</small>` : ""}</b><span>${text}</span></div>`;
const verhaeltnis = v => kachel(v == null ? "–" : `1 : ${zahl(v, 1)}`, "", tr("Verhältnis"));

/** Karte des Shots mit Waage oder "" (dann gilt die ohne). o: { laeuft, bezug, sekunden, wort, farbe, urteil, ziel, breite, temp } */
export function shotMitWaage(o) {
  const wg = waageJetzt();
  if (!wg?.quelle) return "";
  const l = wg.letzter, meiner = !o.laeuft && l && Math.abs(l.start_ms - o.bezug.start_ms) < 1500 ? l : null;
  const g = o.laeuft ? wg.netto_g : meiner?.netto_g ?? wg.netto_g;
  if (o.laeuft ? !lauf.mit : g == null && !lauf.punkte.some(p => p[1] != null)) return "";
  const v = o.laeuft ? wg.verhaeltnis : g != null && wg.dosis_g ? g / wg.dosis_g : null;
  const zahlen = `<div class="shot-paar"><div style="color:${o.farbe}"><b${o.wort ? ' class="wort"' : ""}>${o.wort || o.sekunden}</b></div><div><b>${g == null ? "–" : zahl(g, 1)}</b></div>
    <span>${o.wort ? "&nbsp;" : tr("Sekunden")}</span><span>${tr("Gramm")}</span></div>`;
  return `<div class="karte">${zahlen}${o.urteil}${liveKurve(wg, o.ziel, o.breite)}
    <div class="kennzahlen ${o.laeuft ? "drei" : "zwei-sp"}">${verhaeltnis(v)}${o.laeuft ? kachel(wg.fluss_gs == null ? "–" : zahl(wg.fluss_gs, 1), "g/s", tr("Durchfluss")) : ""}${o.temp}</div></div>`;
}

// ------------------------------------------------------------------ Ziel und Automatik im laufenden Bezug
let hand = null, uhr = null;   // getipptes Ziel; gilt noch 1,2 s nach der Antwort, bis der Zustand es sicher trägt
async function senden(k) {
  try { await api("/api/v1/regel/waage", { methode: "POST", koerper: k }); return true; }
  catch (e) { toast(!e.status ? tr("Keine Verbindung zum Gerät.") : kernText(e.daten?.fehler) || tr("Ließ sich nicht speichern."), true); return false; }
}
/** Zeilen unter der Karte, nur im Bezug und nur, was es gerade gibt. */
export function shotWahl() {
  const wg = waageJetzt();
  if (!wg?.bezug || w("bezug.laeuft") !== true) { hand = null; return ""; }
  if (hand && Date.now() > hand.bis) hand = null;
  const zeile = (t, r, sub = "") => `<div class="zeile"><span class="links"><span class="titel">${t}</span>${sub ? `<span class="sub">${sub}</span>` : ""}</span><span class="r">${r}</span></div>`;
  const z = [];
  if (wg.quelle && wg.gewicht_zaehlt_nicht) z.push(zeile(mitInfo(tr("Gewicht zählt nicht mehr"), tr("Dieser Bezug endet nur noch nach Zeit, wenn sie eingestellt ist, oder mit dem Hebel. Beim nächsten Bezug zählt das Gewicht wieder.")), `<span class="nw kupfer">${esc(GRUND[wg.gewicht_zaehlt_nicht] || "")}</span>`));
  if (darfSenden()) {
    if (wg.quelle && wg.ziel_g != null) z.push(zeile(tr("Ziel"), stepper("", tr("Ziel"), gramm(hand?.g ?? wg.ziel_g)).replace(/data-stepper="" data-r=/g, "data-waage-ziel=")));
    if (wg.ende.art !== "aus") z.push(zeile(tr("Automatik"), schalter(!wg.von_hand, tr("Automatik"), "data-automatik"), wg.ende.art === "zeit" ? tr("nach {a} s", { a: zahl(wg.ende.zeit_s) }) : ""));
  }
  return z.length ? `<div class="liste" style="margin-bottom:12px">${z.join("")}</div>` : "";
}
/** Klick auf Ziel oder Automatik. true, wenn er dazu gehörte; neu() zeichnet die Seite. */
export async function shotWahlKlick(ev, neu) {
  const z = ev.target.closest("[data-waage-ziel]"), a = ev.target.closest("[data-automatik]"), wg = waageJetzt();
  if (!z && !a || !wg) return false;
  if (z) {
    const g = Math.min(200, Math.max(10, (hand?.g ?? wg.ziel_g) + Number(z.dataset.waageZiel)));   // Grenzen wie shot.ausbeute_g
    const meins = hand = { g, bis: Infinity };
    clearTimeout(uhr);
    uhr = setTimeout(async () => { meins.bis = await senden({ aktion: "ziel", ziel_g: g }) ? Date.now() + 1200 : 0; neu(); }, 350);
    neu();
  } else if (!a.disabled) { a.disabled = true; if (!await senden({ aktion: "von_hand", an: !wg.von_hand })) a.disabled = false; }
  return true;
}

// ------------------------------------------------------------------ Logbuch
/** „30,1 von 30 g“ */
export const gewichtText = b => b?.gewicht_g == null ? "" : b.ziel_g != null ? tr("{a} von {b}", { a: zahl(b.gewicht_g, 1), b: gramm(b.ziel_g) }) : `${zahl(b.gewicht_g, 1)}\u00a0g`;
/** Durchfluss in g/s aus der Gewichtskurve, über drei Sekunden geglättet; Lücken bleiben Lücken. */
export function durchfluss(g, abstand) {
  const n = Math.max(1, Math.round(1.5 / abstand));
  return g.map((v, i) => {
    const a = Math.max(0, i - n), b = Math.min(g.length - 1, i + n);
    return v == null || g[a] == null || g[b] == null || a === b ? null : Math.max(0, (g[b] - g[a]) / ((b - a) * abstand));
  });
}
const BEENDET = { gewicht: tr("Nach Gewicht beendet"), zeit: tr("Nach Zeit beendet"), notgrenze: tr("An der Notgrenze beendet") };
const HINWEIS = { feiner: tr("feiner mahlen"), groeber: tr("gröber mahlen") };
/** Wie der Shot endete und warum das Gewicht nicht zählte, als Zeile unter der Kurve; "" wenn es nichts zu sagen gibt. */
export function shotSchluss(b) {
  const t = [BEENDET[b?.beendet], HINWEIS[b?.hinweis], b?.gewicht_zaehlt_nicht && tr("Gewicht zählte nicht: {a}", { a: GRUND[b.gewicht_zaehlt_nicht] || b.gewicht_zaehlt_nicht })].filter(Boolean).join(" · ");
  return t ? `<p class="kartenunter shot-ende">${esc(t)}</p>` : "";
}
/** Aufgeklappter Shot mit Gewicht: drei Werte, die Kurve (k: Antwort von logbuch/<nr>/kurve, null = lädt, false = keine) und wie er endete. */
export function shotImLogbuch(e, dauer, k, W) {
  const b = e.waage;
  let bild = "";
  const mitte = b.fluss_gs ?? null;
  if (k?.gewicht_g?.some(v => v != null)) {
    const vor = e.vorbruehen_an ? ((e.vorbruehen_ms || 0) + (e.vorbruehen_pause_ms || 0)) / 1000 : 0;   // die Kurve beginnt am Hebel, die Zeit nach dem Vorbrühen
    const x = i => i * k.abstand_s - vor, fluss = durchfluss(k.gewicht_g, k.abstand_s);
    const max = Math.max(b.ziel_g ?? 0, ...k.gewicht_g.map(v => v ?? 0), 10), s = schrittY(max), n = Math.max(1, Math.ceil(max / s - 0.08));
    const fs = [0.5, 1, 2, 5, 10].find(f => f * n >= Math.max(...fluss.map(v => v ?? 0))) || 20, gr = bisZu(n, 1);
    const ende = Math.max(x(k.gewicht_g.length - 1), dauer);
    bild = `<div class="shot-kurve">${linien({ w: W, h: 190, x: [-vor, ende], y: [0, n * s], yt: gr.map(i => i * s), xt: xMarken(ende, Math.floor(dauer)),
      rechts: { y: [0, n * fs], yt: gr.map(i => zahl(i * fs, fs % 1 ? 1 : 0)) }, linienY: b.ziel_g ? [{ y: b.ziel_g, farbe: "var(--ziel)" }] : [],
      reihen: [{ punkte: k.gewicht_g.map((v, i) => [x(i), v]), farbe: "var(--kupfer)", breite: 3 }, { punkte: fluss.map((v, i) => [x(i), v]), farbe: "var(--text)", strich: "5 5", rechts: true }], titel: tr("Gewicht und Durchfluss") })}</div>
      <div class="shot-legende"><span><i></i>${tr("Gewicht in g")}</span><span><i class="strich"></i>${tr("Durchfluss in g/s")}</span></div>`;
  }
  return `<div class="aufklapp"><div class="kennzahlen drei">${kachel(b.gewicht_g == null ? "–" : zahl(b.gewicht_g, 1), "g", tr("Gewicht"))}${verhaeltnis(b.verhaeltnis)}${kachel(mitte == null ? "–" : zahl(mitte, 1), "g/s", tr("Durchfluss"))}</div>
    ${bild}${shotSchluss(b)}</div>`;
}
