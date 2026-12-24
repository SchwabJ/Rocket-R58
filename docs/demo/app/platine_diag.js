// Hauptplatine: Diagnose und Fehler bewerten, Livewerte beschriften, Bericht schreiben. Reine Funktionen ohne DOM, geprüft in
// werkzeuge/simulator/tests/test_web_platine_diag.py. Felder: docs/plans/2026-12-22-api-platine.json; ohne Verbindung steht dort null.

import { einheit, tWert, tStellen } from "./einheiten.js";

const TAKT_MAX_US = 10000;   // OR_TAKT_MS (or_kern.h): so lange darf ein Durchlauf der Hauptschleife dauern
const GEWOLLT = [1, 15];     // reset.grund: Neustart auf Befehl, Wechsel in den Lader. Beide laufen über den Watchdog (hal_konst.h)
const LADER = 102;           // Fehler des ESP „Platine wartet auf Software“: Nur bei ihm steht die Maschine

const da = v => v !== null && v !== undefined;
const zahl = (v, nk = 0) => da(v) && Number.isFinite(Number(v)) ? Number(v).toLocaleString("de-DE", { minimumFractionDigits: nk, maximumFractionDigits: nk }).replace("-", "−") : "–";
const mit = (v, einheit, nk) => da(v) ? `${zahl(v, nk)} ${einheit}` : "–";
const wort = (v, ja = "ja", nein = "nein") => da(v) ? v ? ja : nein : "–";
const text = v => da(v) && v !== "" ? String(v) : "–";
const grad = v => mit(tWert(v), einheit(), tStellen(1));

export const KESSEL = { kaffee: "Kaffeekessel", dampf: "Dampfkessel" };
export const AUSGAENGE = { pumpe: "Pumpe", ventil_kessel: "Kesselventil", ventil_netz: "Festwasserventil", ssr_kaffee: "Heizung Kaffee", ssr_dampf: "Heizung Dampf" };

/** 86400 → „1 Tag“, 5400 → „1 h 30 min“ */
export function dauer(s) {
  if (!da(s)) return "–";
  const m = Math.floor(s / 60), h = Math.floor(m / 60), t = Math.floor(h / 24);
  if (t) return `${t} ${t === 1 ? "Tag" : "Tage"}${h % 24 ? ` ${h % 24} h` : ""}`;
  return h ? `${h} h${m % 60 ? ` ${m % 60} min` : ""}` : m ? `${m} min` : `${Math.floor(s)} s`;
}
/** Abweichung der Uhr: 3 ‰ → „0,3 % zu schnell“ (n_takt.h: > 0 = der Chip läuft zu schnell) */
export const abweichung = p => !da(p) ? "–" : p ? `${zahl(Math.abs(p) / 10, 1)} % zu ${p > 0 ? "schnell" : "langsam"}` : "genau";
const korrektur = p => !da(p) ? "–" : p ? `${p > 0 ? "+" : "−"}${zahl(Math.abs(p) / 10, 1)} %` : "keine";
/** Es gibt eine Korrektur, die noch nicht übernommen ist. Ist nichts nötig, ist der Vorschlag gleich der Korrektur (n_takt.h). */
export const taktOffen = d => da(d?.takt?.vorschlag) && d.takt.vorschlag !== d.takt.korrektur;

// ------------------------------------------------------------------ Diagnose: grün, gelb, rot
// Bewertet wird nur, wofür es eine Quelle gibt. Zähler haben keine belegte Grenze: Sie werden gelb, wenn sie beim Zusehen steigen.
const RANG = { neutral: 0, gut: 1, gelb: 2, rot: 3 };
const steigt = (neu, alt, ...namen) => !!neu && !!alt && (!da(neu.rahmen) || !da(alt.rahmen) || neu.rahmen >= alt.rahmen)
  && namen.some(n => da(neu[n]) && da(alt[n]) && neu[n] > alt[n]);
const punkt = (id, titel, stand, kurz, zeilen) => ({ id, titel, stand, text: kurz, zeilen });

function leitung(id, titel, l, alt, mehr) {
  const zaehler = id === "esp" ? ["fehler", "crc"] : ["fehler"], gestoert = steigt(l, alt, ...zaehler);
  // Ohne Display läuft die Maschine weiter (wie Fehler 105), ohne ESP-Leitung ist von hier aus nichts zu sehen (wie 101)
  const weg = da(l?.verbunden) && !l.verbunden, stand = !da(l?.verbunden) ? "neutral" : weg ? (id === "esp" ? "rot" : "gelb") : gestoert ? "gelb" : "gut";
  return punkt(id, titel, stand, weg ? "getrennt" : { neutral: "–", gelb: "gestört", gut: "verbunden" }[stand],
    [["Verbunden", wort(l?.verbunden)], ["Meldungen empfangen", zahl(l?.rahmen)], ["Empfangsfehler", zahl(l?.fehler)], ...mehr]);
}
function taktPunkt(t) {
  const offen = taktOffen({ takt: t }), misst = !da(t?.abweichung_promille);
  return punkt("takt", "Takt", misst ? "neutral" : offen ? "gelb" : "gut", !t ? "–" : misst ? "wird gemessen" : abweichung(t.abweichung_promille),
    [["Abweichung", abweichung(t?.abweichung_promille)], ["Gemessen über", dauer(t?.gemessen_s)], ["Korrektur", korrektur(t?.korrektur)],
      ["Vorschlag", offen ? korrektur(t.vorschlag) : da(t?.vorschlag) ? "nichts nötig" : "–"]]);
}
function resetPunkt(r, laufzeit) {
  const gewollt = [1, 2, 4].includes(r?.ursache) || (r?.ursache === 3 && GEWOLLT.includes(r.grund));
  const kurz = r?.ursache === 3 && r.grund ? r.grund_text : r?.text;
  return punkt("reset", "Letzter Neustart", !da(r?.ursache) ? "neutral" : gewollt ? "gut" : "gelb", text(kurz),
    [["Auslöser", text(r?.text)], ["Grund", text(r?.grund_text)], ["Abgeschaltet seit Netz-Ein", da(r?.zahl) ? `${zahl(r.zahl)} ×` : "–"], ["Läuft seit", dauer(laufzeit)]]);
}
const fuehlerVon = (d, name) => (d?.fuehler || []).find(f => f?.name === name);
function fuehlerPunkt(d, name, ohm) {
  const f = fuehlerVon(d, name), kein = !f || (!da(f.grad) && !da(f.text));
  return punkt(name, KESSEL[name], kein ? "neutral" : da(f.grad) ? "gut" : "rot", kein ? "–" : da(f.grad) ? grad(f.grad) : text(f.text),
    [["Temperatur", grad(f?.grad)], ["Zustand", text(f?.text)], ...(ohm ? [["Widerstand", ohm]] : []), ["Messwert", zahl(f?.roh)]]);
}
const roh = r => Array.isArray(r) && r.some(da) ? r.map(v => zahl(v)).join(" / ") : "–";
function wasserPunkte(d) {
  const z = d.sonde?.zustand, tank = d.tank;
  return [
    punkt("sonde", "Kesselsonde", !da(z) ? "neutral" : { nass: "gut", trocken: "gelb" }[z] || "rot", text(z), [["Zustand", text(z)], ["Messwerte", roh(d.sonde?.roh)]]),
    punkt("tank", "Wasser im Tank", !da(tank) ? "neutral" : { voll: "gut", leer: "gelb" }[tank] || "neutral", text(tank), [["Zustand", text(tank)]]),
    punkt("hebel", "Hebel", "neutral", wort(d.hebel, "oben", "unten"), [["Stellung", wort(d.hebel, "oben", "unten")]]),
  ];
}
const an = a => !a ? "–" : Object.keys(AUSGAENGE).filter(k => a[k]).map(k => AUSGAENGE[k]).join(", ") || (Object.values(a).some(da) ? "alle aus" : "–");
function speicherPunkt(s) {
  const lang = s?.takt_max_us > TAKT_MAX_US, voll = s?.stapel_frei === 0;
  return punkt("speicher", "Chip", !da(s?.takt_max_us) && !da(s?.stapel_frei) ? "neutral" : lang || voll ? "gelb" : "gut",
    !da(s?.takt_max_us) && !da(s?.stapel_frei) ? "–" : voll ? "Speicher voll" : lang ? "zu langsam" : "in Ordnung",
    [["Längster Durchlauf", da(s?.takt_max_us) ? `${zahl(s.takt_max_us / 1000, 1)} ms` : "–"], ["Freier Stapel", mit(s?.stapel_frei, "Byte")]]);
}

/** Alle Prüfpunkte in Gruppen. vorher: eine ältere Antwort derselben Seite (steigen die Zähler?), ohm: { kaffee, dampf } aus /regel/roh. */
export function gruppen(d, vorher = null, ohm = {}) {
  d ||= {};
  return [
    { titel: "Verbindungen", punkte: [leitung("esp", "ESP", d.esp, vorher?.esp, [["Prüfsumme falsch", zahl(d.esp?.crc)]]),
      leitung("display", "Display", d.display, vorher?.display, [["Seite", zahl(d.display?.seite)]]), taktPunkt(d.takt),
      ...(d.leitung ? [punkt("cn4", "Leitung zur Hauptplatine", d.leitung === "ok" ? "gut" : d.leitung === "still" ? "rot" : "gelb", d.leitung,
        [["Zustand", d.leitung]])] : [])] },
    { titel: "Fühler und Wasser", punkte: [fuehlerPunkt(d, "kaffee", ohm?.kaffee), fuehlerPunkt(d, "dampf", ohm?.dampf), ...wasserPunkte(d)] },
    { titel: "Hauptplatine", punkte: [resetPunkt(d.reset, d.laufzeit_s),
      punkt("ausgaenge", "Ausgänge", "neutral", an(d.ausgaenge), Object.keys(AUSGAENGE).map(k => [AUSGAENGE[k], wort(d.ausgaenge?.[k], "an", "aus")])), speicherPunkt(d.speicher)] },
  ];
}
/** Alles auf einen Blick: Steht ein Fehler an, nennt ihn die Zusammenfassung samt Weg dorthin, gefährliche (F10, F11, F04, F05)
    zuerst. Sonst die schlechteste Farbe der Prüfpunkte und wie viele sie haben. */
export function gesamt(g, fehler = []) {
  const gefahr = f => [10, 11, 4, 5].includes(f.nr) ? 0 : 1;
  const an = fehlerGruppen(fehler || []).aktiv.sort((a, b) => gefahr(a) - gefahr(b)), f = an[0];
  const punkte = ohneFehler(g);
  if (!f || (fehlerFarbe(f) !== "rot" && punkte.stand === "rot")) return punkte;
  return { stand: fehlerFarbe(f), text: [kuerzel(f.nr), f.name].filter(Boolean).join(" "), ziel: `#/fehler?nr=${f.nr}`, weitere: an.length - 1 };
}
function ohneFehler(g) {
  const p = g.flatMap(x => x.punkte), n = s => p.filter(x => x.stand === s).length;
  const stand = p.reduce((a, x) => RANG[x.stand] > RANG[a] ? x.stand : a, "neutral");
  const wieviel = (k, eins, viele) => `${k} ${k === 1 ? eins : viele}`;
  return { stand, text: { rot: wieviel(n("rot"), "Störung", "Störungen"), gelb: wieviel(n("gelb"), "Hinweis", "Hinweise"), gut: "Alles in Ordnung", neutral: "Keine Werte" }[stand] };
}

// ------------------------------------------------------------------ Livewerte zu einem Fehler (Feld „werte“, aus n_fehler_hilfe.c)
const MODUS = { programm: "eigene Software", lader: "Lader", original: "Rockets Software", unbekannt: "unbekannt" };
const SCHRITT = { vorbereiten: "Vorbereiten", einstieg: "In den Lader wechseln", loeschen: "Löschen", schreiben: "Übertragen", pruefen: "Prüfen", starten: "Starten", fertig: "fertig", fehler: "abgebrochen" };
const WERT = {
  "esp.verbunden": ["Verbindung zum ESP", wort], "esp.rahmen": ["Meldungen empfangen", v => zahl(v)], "esp.fehler": ["Empfangsfehler", v => zahl(v)], "esp.crc": ["Prüfsumme falsch", v => zahl(v)],
  "display.verbunden": ["Verbindung zum Display", wort], "display.rahmen": ["Meldungen vom Display", v => zahl(v)], "display.fehler": ["Empfangsfehler", v => zahl(v)], "display.seite": ["Seite am Display", v => zahl(v)],
  "takt.abweichung_promille": ["Abweichung", abweichung], "takt.gemessen_s": ["Gemessen über", dauer], "takt.korrektur": ["Korrektur", korrektur], "takt.vorschlag": ["Vorschlag", korrektur],
  "sonde.zustand": ["Kesselsonde", text], "sonde.roh": ["Messwerte der Sonde", roh], hebel: ["Hebel", v => wort(v, "oben", "unten")], tank: ["Wasser im Tank", text], laufzeit_s: ["Läuft seit", dauer],
  "reset.text": ["Letzter Neustart", text], "reset.grund_text": ["Grund", text], "reset.zahl": ["Abgeschaltet seit Netz-Ein", v => da(v) ? `${zahl(v)} ×` : "–"],
  "speicher.stapel_frei": ["Freier Stapel", v => mit(v, "Byte")], "speicher.takt_max_us": ["Längster Durchlauf", v => da(v) ? `${zahl(v / 1000, 1)} ms` : "–"],
  "software.modus": ["Auf der Platine", v => MODUS[v] || text(v)], "software.laeuft.version": ["Version", text], "software.laeuft.crc": ["Prüfsumme", text], "software.laeuft.lader": ["Lader", text],
  "software.mitgeliefert.version": ["Im ESP enthalten", text], "software.lauf.schritt": ["Update", v => SCHRITT[v] || "läuft nicht"], "software.lauf.prozent": ["Fortschritt", v => mit(v, "%")],
};
for (const [k, t] of Object.entries(AUSGAENGE)) WERT[`ausgaenge.${k}`] = [t, v => wort(v, "an", "aus")];
for (const [k, t] of Object.entries(KESSEL)) Object.assign(WERT, { [`fuehler.${k}.grad`]: [t, grad], [`fuehler.${k}.roh`]: [`Messwert ${t}`, v => zahl(v)], [`fuehler.${k}.text`]: [`Fühler ${t}`, text] });

/** [Titel, Text] zu einem Pfad in GET platine/diagnose (mit „software.“ davor in GET platine/software); null, wenn unbekannt. */
export function livewert(pfad, d, sw) {
  const w = WERT[pfad];
  if (!w) return null;
  const t = pfad.split(".");
  const v = t[0] === "fuehler" ? fuehlerVon(d, t[1])?.[t[2]] : (t[0] === "software" ? t.slice(1) : t).reduce((o, k) => o?.[k], t[0] === "software" ? sw : d);
  return [w[0], w[1](v)];
}

// ------------------------------------------------------------------ Fehler
export const kuerzel = nr => nr < 100 ? "F" + String(nr).padStart(2, "0") : "";   // was nur der ESP sieht, heißt nur mit Namen
/** Rot: die Maschine steht, oder ihr Zustand ist unbekannt (101). Gelb: sie läuft weiter. Gleich bewertet wie in der Diagnose. */
const KEINE_LEITUNG = 101;
export const fehlerFarbe = f => f.quittierbar || f.nr === LADER || f.nr === KEINE_LEITUNG ? "rot" : "gelb";
/** F06/F07: Der Kessel kann heiß sein, ohne dass der Fühler es sieht. Die Platine nimmt das Quittieren erst an, wenn sie
 *  30 Minuten am Strom war: Ohne Strom zählt sie nicht, und nach Netz-Aus beginnt die Zeit neu. */
export const kuehltAb = nr => nr === 6 || nr === 7;
export const bestehtWort = nr => kuehltAb(nr) ? "30 Minuten am Strom lassen" : "besteht noch";
/** Antwort, wenn nach dem Quittieren noch etwas ansteht. F10/F11 nimmt die Platine erst nach Netz-Aus/Ein an. */
export const quittAntwort = noch => noch.some(n => n === 10 || n === 11) ? "Erst den Netzstecker ziehen, dann quittieren"
  : noch.length && noch.every(kuehltAb) ? "Die Maschine erst 30 Minuten am Strom abkühlen lassen, dann quittieren"
  : noch.length && noch.every(n => n === 4 || n === 5) ? "Noch zu heiß. Erst abkühlen lassen, dann quittieren"
  : noch.length > 1 ? `Bei ${noch.length} Fehlern besteht die Ursache noch` : "Ursache besteht noch, erst beheben";
export const steht = f => f.zustand !== "frei";
export const quittierbar = f => steht(f) && f.quittierbar === true && f.nr < 100;
/** Schlüssel eines Auftretens: Kommt der Fehler wieder, gelten die alten Häkchen nicht mehr. */
export const auftreten = f => `${f.nr}-${f.zuletzt ?? "x"}-${f.anzahl ?? 0}`;
const neueste = (a, b) => (b.zuletzt ?? 0) - (a.zuletzt ?? 0) || a.nr - b.nr;
export function fehlerGruppen(l) {
  const rot = f => fehlerFarbe(f) === "rot" ? 0 : 1;
  return { aktiv: l.filter(steht).sort((a, b) => rot(a) - rot(b) || neueste(a, b)),
    frueher: l.filter(f => !steht(f) && f.anzahl > 0).sort(neueste), nie: l.filter(f => !steht(f) && !(f.anzahl > 0)).sort((a, b) => a.nr - b.nr) };
}

// ------------------------------------------------------------------ Bericht
export const ART = { gekommen: "gekommen", gegangen: "Ursache weg", quittiert: "quittiert" };
const STAND = { gut: "gut", gelb: "Hinweis", rot: "Störung", neutral: "" };
/** Diagnosebericht als Textdatei: erst lesbar, darunter die Antworten der API unverändert. ereignisse: fertige Zeilen. */
export function bericht({ d, sw, fehler, verlauf, ereignisse = [], esp, jetzt, ohm }) {
  const zeit = ms => new Date(ms).toLocaleString("de-DE", { day: "2-digit", month: "2-digit", year: "numeric", hour: "2-digit", minute: "2-digit" });
  const wann = s => da(s) ? zeit(s * 1000) : "ohne Uhrzeit";
  const name = nr => [kuerzel(nr), (fehler || []).find(f => f.nr === nr)?.name].filter(Boolean).join(" ") || "Fehler des ESP";
  const z = [`Diagnosebericht Rocket R58`, zeit(jetzt), "", `ESP-Software: ${text(esp)}`, `Hauptplatine: ${MODUS[sw?.modus] || "–"}, Version ${text(sw?.laeuft?.version)}, Prüfsumme ${text(sw?.laeuft?.crc)}`];
  const g = gruppen(d, null, ohm);
  z.push(`Gesamt: ${gesamt(g, fehler).text}`);
  for (const x of g) {
    z.push("", x.titel.toUpperCase());
    for (const p of x.punkte) z.push(`${p.titel}: ${p.text}${STAND[p.stand] ? ` [${STAND[p.stand]}]` : ""}`, ...p.zeilen.map(([t, v]) => `  ${t}: ${v}`));
  }
  const f = fehler ? fehlerGruppen(fehler) : null;
  z.push("", "FEHLER");
  if (!f) z.push("nicht gelesen");
  else {
    z.push(...f.aktiv.map(x => `${name(x.nr)}: ${x.zustand === "aktiv" ? "besteht" : "zu quittieren"}, zuletzt ${wann(x.zuletzt)}, ${zahl(x.anzahl)} ×`), ...(f.aktiv.length ? [] : ["zurzeit keiner"]));
    z.push(...f.frueher.map(x => `${name(x.nr)}: früher, zuletzt ${wann(x.zuletzt)}, ${zahl(x.anzahl)} ×`));
  }
  if (verlauf?.length) z.push("", "VERLAUF", ...verlauf.map(v => `${wann(v.zeit)}  ${name(v.nr)}  ${ART[v.art] || text(v.art)}`));
  if (ereignisse?.length) z.push("", "EREIGNISSE", ...ereignisse);
  z.push("", "Rohdaten", JSON.stringify({ diagnose: d ?? null, software: sw ?? null, fehler: (fehler || []).filter(x => steht(x) || x.anzahl > 0).map(({ nr, zustand, zuletzt, anzahl }) => ({ nr, zustand, zuletzt, anzahl })) }, null, 1));
  return z.join("\n") + "\n";
}
