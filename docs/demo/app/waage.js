// Waage in der App: Zustände in Worten, die Karte für den laufenden Shot mit Kurve, Ziel und Automatik und die Kurve im Logbuch.
// Die Werte kommen aus dem Zustand (regel.waage), die Einrichtung aus GET /api/v1/waage (seiten/waage.js). Ohne Waage liefert
// alles hier nichts, der Shot sieht dann aus wie ohne sie.
import { S, esc, setHTML, zahl, api, toast, w, darfSenden } from "./app.js";
import { regel } from "./regel.js";
import { linien } from "./diagramm.js";
import { blatt, kopfInfo, mitInfo, schalter, stepper } from "./ui.js";
import { kommaZahl, kommaFeld } from "./komma.js";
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
export const ENDE = { aus: tr("Aus"), gewicht: tr("Gewicht"), verhaeltnis: tr("Brew Ratio"), zeit: tr("Zeit"), zuerst: tr("Was zuerst eintritt") };
export const ENDE_INFO = tr("Aus: Der Bezug endet mit dem Hebel.\nGewicht: Der Bezug endet beim Zielgewicht. Er hört etwas früher auf, weil noch Kaffee nachtropft. Wie viel, lernt die Maschine selbst.\nBrew Ratio: Wie Gewicht, nur folgt das Ziel der gewogenen Dosis. Bei 1 : 2 werden aus 18,5 g Kaffee 37 g in der Tasse. Ohne gewogene Dosis gilt die eingestellte.\nZeit: Der Bezug endet nach der eingestellten Zeit, auch ohne Waage.\nWas zuerst eintritt: Gewicht oder Zeit, je nachdem, was eher erreicht ist.\nFällt die Waage im Bezug aus, läuft er weiter. Dann zählen nur noch die Zeit und der Hebel.");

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
/** Wobei ein Bezug endet: „38 g“, „1 : 2,0 · 36 g“, „28 s“ oder „38 g oder 28 s“. */
export const endeText = (art, g, s, dosis) => {
  const a = g == null ? tr("nicht festgelegt") : gramm(g), b = `${zahl(s)}\u00a0s`;
  if (art === "verhaeltnis") return dosis > 0 && g != null ? `${ratioText(g / dosis)} · ${a}` : tr("nicht festgelegt");
  return art === "gewicht" ? a : art === "zeit" ? b : art === "zuerst" ? tr("{a} oder {b}", { a, b }) : ENDE.aus;
};
/** Ganze Gramm ohne Komma („30 g“), sonst eine Stelle. */
export const gramm = v => `${zahl(v, v % 1 ? 1 : 0)}\u00a0g`;

// ------------------------------------------------------------------ Gewogene Dosis für den nächsten Kaffee
const dosisText = g => `${zahl(g, 1)}\u00a0g`;
export const ratioText = v => `1 : ${zahl(v, 1)}`;
const INFO_DOSIS = tr("Trag ein, wie viel Kaffee wirklich im Sieb ist. Endet das Rezept nach „Brew Ratio“, rechnet die Maschine daraus das Ziel in der Tasse. Bei 1 : 2 werden aus 18,5 g also 37 g. Endet es nach „Gewicht“, bleibt das Ziel, wie es ist.\nDas gilt für den nächsten Kaffee. Danach und nach dem Ausschalten zählt wieder die eingestellte Dosis.");
const INFO_SIEB = tr("Trag ein, was der leere Siebträger wiegt, oder stell ihn leer auf die Waage und tipp auf „Übernehmen“. Zeigt die Waage später 428,5 g und leer wiegt er 410 g, sind das 18,5 g Kaffee.\nHast du mehrere Siebträger, zum Beispiel mit einem Auslauf, mit zwei Ausläufen und bodenlos, trag jeden einzeln ein. Die Maschine erkennt am Gewicht, welcher auf der Waage steht. Wiegen zwei fast gleich viel, leg im Rezept fest, welcher dazugehört.");
/** Zeile „Dosis“ der Startseite, mit aktivem Rezept heißt sie wie das Rezept: gewogen oder eingestellt, und welches Ziel gilt. Ohne Waage leer. */
export function dosisZeile(rezept) {
  const wg = waageJetzt();
  if (!wg?.quelle || wg.bezug || !darfSenden()) return "";
  const sub = [wg.dosis_gemessen ? tr("gewogen") : wg.dosis_g != null && tr("eingestellt"), wg.ziel_g != null && `${tr("Ziel")} ${gramm(wg.ziel_g)}`].filter(Boolean).join(" · ");
  return `<button type="button" class="zeile tipp wlan-netz" data-dosis><span class="links"><span class="titel">${rezept ? esc(rezept.kurzname) : tr("Dosis")}</span>${sub ? `<span class="sub">${sub}</span>` : ""}</span><span class="r"${wg.dosis_gemessen ? ' style="color:var(--kupfer)"' : ""}>${wg.dosis_g != null ? dosisText(wg.dosis_g) : tr("Festlegen")}</span></button>`;
}
export const SIEBE_MAX = 6;             // NBR_SIEBE in n_brauen.h
export const siebWahl = (l, id) => l.map(s => `<option value="${s.id}" ${s.id === id ? "selected" : ""}>${esc(s.name)}</option>`).join("");
/** Selbst vergebener Name, sonst der, mit dem sie sich meldet */
export const waagenName = s => s?.eigener_name || s?.name || "";
/** Zweite Waage im Blatt „Dosis“: Gewicht ohne Siebträger, „Übernehmen“ erst, wenn sie stillsteht. */
const INFO_ZWEI = tr("Stell den gefüllten Siebträger auf die Waage und tipp auf „Übernehmen“. Was er leer wiegt, trägst du einmal unter Einstellungen › Geräte › Waage für den Siebträger ein.\nEndet dein Rezept nach „Brew Ratio“, brauchst du dieses Blatt nicht: Tipp am großen Display auf „Start“, es führt dich Schritt für Schritt.\nWenn du die Waage mit dem leeren Siebträger auf null setzt, zählt das Gewicht so, wie sie es zeigt.");
export const waageDosisLaden = async () => { try { return await api("/api/v1/waage/dosis"); } catch { return null; } };
function zweiteHTML(d, folge) {
  const wert = d.netto_g != null, passt = wert && d.ruhig && d.netto_g >= 5 && d.netto_g <= 40;
  const sieb = wert && d.leer_g && d.brutto_g > d.leer_g / 2 ? d.siebtraeger?.find(s => s.id === d.sieb)?.name : "";
  const lage = d.schlaeft ? ENDE.aus : wert || d.zustand === "verbunden" || d.zustand === "ruht" ? [sieb, passt && folge(d.netto_g)].filter(Boolean).join(" · ") : STAND[d.zustand] || d.zustand;
  return `<div class="liste"><div class="zeile"><span class="links"><span class="titel">${mitInfo(tr("Siebträger wiegen"), INFO_ZWEI)}</span>${lage ? `<span class="sub">${esc(lage)}</span>` : ""}</span><span class="r">${d.schlaeft ? `<button type="button" class="knopf klein" data-b="an">${tr("Einschalten")}</button>` : `<b class="waage-zahl">${wert ? dosisText(d.netto_g) : "–"}</b>`}</span></div></div>
    <div class="wlan-knoepfe"><button type="button" class="knopf haupt" data-b="nimm" ${passt ? "" : "disabled"}>${tr("Übernehmen")}</button></div><div class="abstand"></div>`;
}
/** Schickt etwas an waage/dosis und gibt den neuen Stand zurück, null = ging nicht (dann steht der Grund da, außer beim Wiegen) */
async function dosisApi(koerper) {
  try { return await api("/api/v1/waage/dosis", { methode: "POST", koerper }); }
  catch (e) { if (koerper.aktion !== "wiegen") toast(kernText(e.daten?.fehler) || tr("Keine Verbindung zum Gerät."), true); return null; }
}
/** Blatt für einen Siebträger: Name und Leergewicht, von Hand oder gewogen. sieb fehlt = neu; neu(stand) nach jeder Änderung */
export function siebBlatt(stand, sieb, neu) {
  let dose = stand;
  const b = blatt(`<div class="blatt-kopf"><button type="button" data-b="zu">${tr("Abbrechen")}</button><span class="blatt-titel">${kopfInfo(tr("Siebträger"), INFO_SIEB).replace(/<\/?h2>/g, "")}</span><button type="button" data-b="ok" style="font-weight:600">${tr("Sichern")}</button></div>
    <div class="liste"><div class="zeile eingabe"><label class="titel" for="f-sieb-name">${tr("Name")}</label><input id="f-sieb-name" class="textfeld" type="text" maxlength="16" autocomplete="off" enterkeyhint="next" placeholder="${tr("Bodenlos")}" value="${esc(sieb?.name ?? "")}"></div>
    <div class="zeile eingabe"><label class="titel" for="f-sieb-g">${tr("Leer")}</label><input id="f-sieb-g" class="textfeld" type="text" inputmode="decimal" autocomplete="off" enterkeyhint="done" value="${kommaFeld(sieb?.leer_g)}"><span class="einheit-text">g</span></div>
    <div data-wiegen></div></div>
    ${sieb ? `<button type="button" class="knopf gefahr" data-b="loeschen">${tr("Siebträger löschen")}</button>` : ""}`, async aktion => {
    if (aktion === "an") { await wiegen("an"); return true; }
    if (aktion === "leer") { g.value = kommaFeld(dose.brutto_g); b.dataset.geaendert = "1"; pruefen(); return true; }
    if (!["ok", "loeschen"].includes(aktion)) return false;
    const d = await dosisApi(aktion === "ok" ? { aktion: "siebtraeger", ...(sieb ? { id: sieb.id } : {}), name: name.value.trim(), g: kommaZahl(g.value) } : { aktion: "siebtraeger_loeschen", id: sieb.id });
    if (d) neu(d);
    return !d;
  });
  const q = s => b.querySelector(s), name = q("#f-sieb-name"), g = q("#f-sieb-g");
  const pruefen = () => { q("[data-b=ok]").disabled = !(name.value.trim() && kommaZahl(g.value) > 0); };
  const zeile = () => {
    if (!dose?.eingerichtet) return "";
    const wert = dose.brutto_g != null, lage = dose.schlaeft ? tr("Die Waage ist aus") : wert || ["verbunden", "ruht"].includes(dose.zustand) ? tr("Leer auf die Waage stellen") : `${tr("Waage")}: ${STAND[dose.zustand] || dose.zustand}`;
    return `<div class="zeile"><span class="links"><span class="titel">${sieb ? tr("Nachwiegen") : tr("Jetzt anlernen")}</span><span class="sub">${esc(lage)}</span></span><span class="r">${dose.schlaeft ? `<button type="button" class="knopf klein" data-b="an">${tr("Einschalten")}</button>`
      : `<b class="waage-zahl">${wert ? dosisText(dose.brutto_g) : "–"}</b><button type="button" class="knopf klein" data-b="leer" ${wert && dose.ruhig && dose.brutto_g >= 50 ? "" : "disabled"}>${tr("Übernehmen")}</button>`}</span></div>`;
  };
  const wiegen = async (aktion = "wiegen") => { dose = await dosisApi({ aktion }) || dose; setHTML(q("[data-wiegen]"), zeile()); };
  b.addEventListener("input", () => { b.dataset.geaendert = "1"; pruefen(); });
  pruefen();
  // Jede Anfrage hält die Verbindung zur zweiten Waage ein paar Sekunden. Ist das Blatt zu, trennt der ESP sie von selbst
  if (dose?.eingerichtet) (async () => { while (b.isConnected) { await wiegen(); await new Promise(r => setTimeout(r, 600)); } })();
}
/** Klick auf diese Zeile: Blatt mit der gewogenen Menge, auf Wunsch samt Siebträger, und dem, was daraus wird. */
export function dosisKlick(ev, neu) {
  if (!ev.target.closest("[data-dosis]")) return false;
  const wg = waageJetzt(), ratio = wg.ende.art === "verhaeltnis", je = ratio && wg.dosis_g && wg.ziel_g ? wg.ziel_g / wg.dosis_g : null;
  // Brew Ratio: Das Ziel folgt der Dosis. Sonst steht es fest, und die Dosis ändert nur das Verhältnis
  const folge = g => ratio ? (je ? `${tr("Ziel")} ${dosisText(g * je)}` : "") : wg.ziel_g ? ratioText(wg.ziel_g / g) : "";
  const b = blatt(`<div class="blatt-kopf"><button type="button" data-b="zu">${tr("Abbrechen")}</button><span class="blatt-titel">${kopfInfo(tr("Dosis"), INFO_DOSIS).replace(/<\/?h2>/g, "")}</span><button type="button" data-b="ok" style="font-weight:600">${tr("Sichern")}</button></div>
    <div data-zweite></div>
    <div class="liste"><div class="zeile eingabe"><label class="titel" for="f-gewogen">${tr("Gewogen")}</label><input id="f-gewogen" class="textfeld" type="text" inputmode="decimal" autocomplete="off" enterkeyhint="done" value="${kommaFeld(wg.dosis_g)}"><span class="einheit-text">g</span></div>
    <div class="zeile eingabe" data-sieb hidden><label class="titel" for="f-sieb">${tr("Siebträger")}</label><select id="f-sieb" class="textfeld"></select></div>
    <div class="zeile" data-kaffee hidden><span class="links"><span class="titel">${tr("Kaffee")}</span><span class="sub"></span></span><span class="r"></span></div>
    ${je || !ratio && wg.ziel_g ? `<div class="zeile"><span class="links"><span class="titel">${je ? tr("Ziel") : tr("Verhältnis")}</span><span class="sub">${je ? ratioText(je) : `${tr("Ziel")} ${gramm(wg.ziel_g)}`}</span></span><span class="r" data-ziel-neu></span></div>` : ""}</div>
    ${wg.dosis_gemessen ? `<div class="wlan-knoepfe"><button type="button" class="wlan-textknopf" data-b="weg">${tr("Eingestellte Dosis nehmen")}</button></div>` : ""}`, async aktion => {
    if (aktion === "an") { await wiegen("an"); return true; }
    if (!["ok", "weg", "nimm"].includes(aktion)) return false;
    const g = aktion === "weg" ? null : aktion === "nimm" ? dose?.netto_g ?? NaN : netto();
    if (Number.isNaN(g)) { feld.focus(); return true; }
    if (!await senden({ aktion: "dosis", g: g == null ? null : Math.round(g * 10) / 10 })) return true;
    neu();
    return false;
  });
  const q = s => b.querySelector(s), feld = q("#f-gewogen"), sieb = q("#f-sieb"), kaffee = q("[data-kaffee]"), ziel = q("[data-ziel-neu]");
  let dose = null;                      // GET waage/dosis: zweite Waage und Siebträger
  // Wie nwz_netto() in n_waage_zwei.c: Deutlich leichter als der leere Siebträger heißt, er war nicht mit auf der Waage
  const mitSieb = (g, l) => l > 0 && g > l / 2;
  const leerG = () => dose?.siebtraeger?.find(s => String(s.id) === sieb.value)?.leer_g ?? 0;
  const netto = () => { const g = kommaZahl(feld.value), l = leerG(); return mitSieb(g, l) ? g - l : g; };
  const rechne = () => {
    const g = kommaZahl(feld.value), l = leerG(), n = netto(), mit = mitSieb(g, l);
    kaffee.hidden = !mit;
    if (mit) { kaffee.querySelector(".sub").textContent = `${dosisText(g)} − ${dosisText(l)}`; kaffee.querySelector(".r").textContent = dosisText(n); }
    if (ziel) ziel.textContent = !(n > 0) ? "–" : je ? dosisText(n * je) : ratioText(wg.ziel_g / n);
  };
  feld.addEventListener("input", rechne);
  sieb.addEventListener("input", rechne);
  rechne();
  // Jede Anfrage hält die Verbindung zur zweiten Waage ein paar Sekunden. Ist das Blatt zu, trennt der ESP sie von selbst
  const wiegen = async (aktion = "wiegen") => {
    dose = await dosisApi({ aktion }) || dose;
    if (dose?.eingerichtet) setHTML(q("[data-zweite]"), zweiteHTML(dose, folge));
  };
  waageDosisLaden().then(async d => {
    dose = d;
    if (d?.siebtraeger?.length) {
      sieb.innerHTML = `<option value="">${tr("Ohne")}</option>${siebWahl(d.siebtraeger, d.sieb)}`;
      q("[data-sieb]").hidden = false;
      rechne();
    }
    if (!d?.eingerichtet) { setTimeout(() => { feld.focus(); feld.select(); }, 60); return; }   // mit Waage keine Tastatur darüber
    b.querySelector("label[for=f-gewogen]").textContent = tr("Von Hand");
    while (b.isConnected) { await wiegen(); await new Promise(r => setTimeout(r, 600)); }
  });
  return true;
}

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
const HINWEIS = { feiner: tr("feiner mahlen"), groeber: tr("gröber mahlen"), mehr_kaffee: tr("mehr Kaffeemehl"), weniger_kaffee: tr("weniger Kaffeemehl") };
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
