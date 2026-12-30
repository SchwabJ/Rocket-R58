// Hauptplatine: Diagnose und Fehler bewerten, Livewerte beschriften, Bericht schreiben. Reine Funktionen ohne DOM, geprüft in
// werkzeuge/simulator/tests/test_web_platine_diag.py. Felder: docs/plans/2026-12-22-api-platine.json; ohne Verbindung steht dort null.

import { einheit, tWert, tStellen } from "./einheiten.js";
import { t as tr, locale } from "./sprache.js";

const TAKT_MAX_US = 10000;   // OR_TAKT_MS (or_kern.h): so lange darf ein Durchlauf der Hauptschleife dauern
const GEWOLLT = [1, 15];     // reset.grund: Neustart auf Befehl, Wechsel in den Lader. Beide laufen über den Watchdog (hal_konst.h)
const LADER = 102;           // Fehler des ESP „Platine wartet auf Software“: Nur bei ihm steht die Maschine

const da = v => v !== null && v !== undefined;
const zahl = (v, nk = 0) => da(v) && Number.isFinite(Number(v)) ? Number(v).toLocaleString(locale(), { minimumFractionDigits: nk, maximumFractionDigits: nk }).replace("-", "−") : "–";
const mit = (v, einheit, nk) => da(v) ? `${zahl(v, nk)} ${einheit}` : "–";
const wort = (v, ja = tr("ja"), nein = tr("nein")) => da(v) ? v ? ja : nein : "–";
const text = v => da(v) && v !== "" ? String(v) : "–";
const grad = v => mit(tWert(v), einheit(), tStellen(1));

export const KESSEL = { kaffee: tr("Kaffeekessel"), dampf: tr("Dampfkessel") };
export const AUSGAENGE = { pumpe: tr("Pumpe"), ventil_kessel: tr("Kesselventil"), ventil_netz: tr("Festwasserventil"), ssr_kaffee: tr("Heizung Kaffee"), ssr_dampf: tr("Heizung Dampf") };

/** 86400 → „1 Tag“, 5400 → „1 h 30 min“ */
export function dauer(s) {
  if (!da(s)) return "–";
  const m = Math.floor(s / 60), h = Math.floor(m / 60), t = Math.floor(h / 24);
  if (t) return `${t} ${t === 1 ? tr("Tag") : tr("Tage")}${h % 24 ? ` ${h % 24} h` : ""}`;
  return h ? `${h} h${m % 60 ? ` ${m % 60} min` : ""}` : m ? `${m} min` : `${Math.floor(s)} s`;
}
/** Abweichung der Uhr: 3 ‰ → „0,3 % zu schnell“ (n_takt.h: > 0 = der Chip läuft zu schnell) */
export const abweichung = p => !da(p) ? "–" : p ? tr("{a} % zu {b}", { a: zahl(Math.abs(p) / 10, 1), b: p > 0 ? tr("schnell") : tr("langsam") }) : tr("genau");
const korrektur = p => !da(p) ? "–" : p ? `${p > 0 ? "+" : "−"}${zahl(Math.abs(p) / 10, 1)} %` : tr("keine");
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
  return punkt(id, titel, stand, weg ? tr("getrennt") : { neutral: "–", gelb: tr("gestört"), gut: tr("verbunden") }[stand],
    [[tr("Verbunden"), wort(l?.verbunden)], [tr("Meldungen empfangen"), zahl(l?.rahmen)], [tr("Empfangsfehler"), zahl(l?.fehler)], ...mehr]);
}
function taktPunkt(t) {
  const offen = taktOffen({ takt: t }), misst = !da(t?.abweichung_promille);
  return punkt("takt", tr("Takt"), misst ? "neutral" : offen ? "gelb" : "gut", !t ? "–" : misst ? tr("wird gemessen") : abweichung(t.abweichung_promille),
    [[tr("Abweichung"), abweichung(t?.abweichung_promille)], [tr("Gemessen über"), dauer(t?.gemessen_s)], [tr("Korrektur"), korrektur(t?.korrektur)],
      [tr("Vorschlag"), offen ? korrektur(t.vorschlag) : da(t?.vorschlag) ? tr("nichts nötig") : "–"]]);
}
function resetPunkt(r, laufzeit) {
  const gewollt = [1, 2, 4].includes(r?.ursache) || (r?.ursache === 3 && GEWOLLT.includes(r.grund));
  const kurz = r?.ursache === 3 && r.grund ? r.grund_text : r?.text;
  return punkt("reset", tr("Letzter Neustart"), !da(r?.ursache) ? "neutral" : gewollt ? "gut" : "gelb", text(kurz),
    [[tr("Auslöser"), text(r?.text)], [tr("Grund"), text(r?.grund_text)], [tr("Abgeschaltet seit Netz-Ein"), da(r?.zahl) ? `${zahl(r.zahl)} ×` : "–"], [tr("Läuft seit"), dauer(laufzeit)]]);
}
const fuehlerVon = (d, name) => (d?.fuehler || []).find(f => f?.name === name);
function fuehlerPunkt(d, name, ohm) {
  const f = fuehlerVon(d, name), kein = !f || (!da(f.grad) && !da(f.text));
  return punkt(name, KESSEL[name], kein ? "neutral" : da(f.grad) ? "gut" : "rot", kein ? "–" : da(f.grad) ? grad(f.grad) : text(f.text),
    [[tr("Temperatur"), grad(f?.grad)], [tr("Zustand"), text(f?.text)], ...(ohm ? [[tr("Widerstand"), ohm]] : []), [tr("Messwert"), zahl(f?.roh)]]);
}
const roh = r => Array.isArray(r) && r.some(da) ? r.map(v => zahl(v)).join(" / ") : "–";
function wasserPunkte(d) {
  const z = d.sonde?.zustand, tank = d.tank;
  return [
    punkt("sonde", tr("Kesselsonde"), !da(z) ? "neutral" : { nass: "gut", trocken: "gelb" }[z] || "rot", text(z), [[tr("Zustand"), text(z)], [tr("Messwerte"), roh(d.sonde?.roh)]]),
    punkt("tank", tr("Wasser im Tank"), !da(tank) ? "neutral" : { voll: "gut", leer: "gelb" }[tank] || "neutral", text(tank), [[tr("Zustand"), text(tank)]]),
    ...(!da(d.leck) || d.leck === "aus" ? [] : [punkt("leck", tr("Lecksensor"), { trocken: "gut", nass: "rot" }[d.leck] || "gelb", text(d.leck), [[tr("Zustand"), text(d.leck)], [tr("Messwerte"), roh(d.sonde?.roh)]])]),
    punkt("hebel", tr("Hebel"), "neutral", wort(d.hebel, tr("oben"), tr("unten")), [[tr("Stellung"), wort(d.hebel, tr("oben"), tr("unten"))]]),
  ];
}
const an = a => !a ? "–" : Object.keys(AUSGAENGE).filter(k => a[k]).map(k => AUSGAENGE[k]).join(", ") || (Object.values(a).some(da) ? tr("alle aus") : "–");
function speicherPunkt(s) {
  const lang = s?.takt_max_us > TAKT_MAX_US, voll = s?.stapel_frei === 0;
  return punkt("speicher", tr("Chip"), !da(s?.takt_max_us) && !da(s?.stapel_frei) ? "neutral" : lang || voll ? "gelb" : "gut",
    !da(s?.takt_max_us) && !da(s?.stapel_frei) ? "–" : voll ? tr("Speicher voll") : lang ? tr("zu langsam") : tr("in Ordnung"),
    [[tr("Längster Durchlauf"), da(s?.takt_max_us) ? `${zahl(s.takt_max_us / 1000, 1)} ms` : "–"], [tr("Freier Stapel"), mit(s?.stapel_frei, tr("Byte"))]]);
}

const kb = v => mit(da(v) ? v / 1024 : null, "KB");
/** Speicher des ESP: n aus GET system, messung aus GET muehle (die letzte Kopplung einer Matter-Steckdose seit dem Start). */
export function espPunkt(n, messung) {
  return punkt("esp_speicher", tr("Speicher"), "neutral", kb(n?.heap_frei), [[tr("Frei"), kb(n?.heap_frei)], [tr("Kleinster Wert seit dem Start"), kb(n?.heap_min)],
    ...(messung ? [[tr("Frei vor dem Koppeln"), kb(messung.frei_vorher)], [tr("Größter Block vor dem Koppeln"), kb(messung.block_vorher)],
      [tr("Kleinster Wert beim Koppeln"), kb(messung.frei_tiefstwert)], [tr("Freier Stapel von Matter"), mit(messung.stapel_frei, tr("Byte"))]] : [])]);
}

/** Alle Prüfpunkte in Gruppen. vorher: eine ältere Antwort derselben Seite (steigen die Zähler?), ohm: { kaffee, dampf } aus /regel/roh. */
export function gruppen(d, vorher = null, ohm = {}) {
  d ||= {};
  return [
    { titel: tr("Verbindungen"), punkte: [leitung("esp", "ESP", d.esp, vorher?.esp, [[tr("Prüfsumme falsch"), zahl(d.esp?.crc)]]),
      leitung("display", tr("Display"), d.display, vorher?.display, [[tr("Seite"), zahl(d.display?.seite)]]), taktPunkt(d.takt),
      ...(d.leitung ? [punkt("cn4", tr("Leitung zur Hauptplatine"), d.leitung === "ok" ? "gut" : d.leitung === "still" ? "rot" : "gelb", d.leitung,
        [[tr("Zustand"), d.leitung]])] : [])] },
    { titel: tr("Fühler und Wasser"), punkte: [fuehlerPunkt(d, "kaffee", ohm?.kaffee), fuehlerPunkt(d, "dampf", ohm?.dampf), ...wasserPunkte(d)] },
    { titel: tr("Hauptplatine"), punkte: [resetPunkt(d.reset, d.laufzeit_s),
      punkt("ausgaenge", tr("Ausgänge"), "neutral", an(d.ausgaenge), Object.keys(AUSGAENGE).map(k => [AUSGAENGE[k], wort(d.ausgaenge?.[k], tr("an"), tr("aus"))])), speicherPunkt(d.speicher)] },
    ...(d.esp_punkt ? [{ titel: "ESP", punkte: [d.esp_punkt] }] : []),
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
  return { stand, text: { rot: wieviel(n("rot"), tr("Störung"), tr("Störungen")), gelb: wieviel(n("gelb"), tr("Hinweis"), tr("Hinweise")), gut: tr("Alles in Ordnung"), neutral: tr("Keine Werte") }[stand] };
}

// ------------------------------------------------------------------ Livewerte zu einem Fehler (Feld „werte“, aus n_fehler_hilfe.c)
const MODUS = { programm: tr("eigene Software"), lader: tr("Lader"), original: tr("Rockets Software"), unbekannt: tr("unbekannt") };
const SCHRITT = { vorbereiten: tr("Vorbereiten"), einstieg: tr("In den Lader wechseln"), loeschen: tr("Löschen"), schreiben: tr("Übertragen"), pruefen: tr("Prüfen"), starten: tr("Starten"), fertig: tr("fertig"), fehler: tr("abgebrochen") };
const WERT = {
  "esp.verbunden": [tr("Verbindung zum ESP"), wort], "esp.rahmen": [tr("Meldungen empfangen"), v => zahl(v)], "esp.fehler": [tr("Empfangsfehler"), v => zahl(v)], "esp.crc": [tr("Prüfsumme falsch"), v => zahl(v)],
  "display.verbunden": [tr("Verbindung zum Display"), wort], "display.rahmen": [tr("Meldungen vom Display"), v => zahl(v)], "display.fehler": [tr("Empfangsfehler"), v => zahl(v)], "display.seite": [tr("Seite am Display"), v => zahl(v)],
  "takt.abweichung_promille": [tr("Abweichung"), abweichung], "takt.gemessen_s": [tr("Gemessen über"), dauer], "takt.korrektur": [tr("Korrektur"), korrektur], "takt.vorschlag": [tr("Vorschlag"), korrektur],
  "sonde.zustand": [tr("Kesselsonde"), text], "sonde.roh": [tr("Messwerte der Sonde"), roh], hebel: [tr("Hebel"), v => wort(v, tr("oben"), tr("unten"))], tank: [tr("Wasser im Tank"), text], leck: [tr("Lecksensor"), text], laufzeit_s: [tr("Läuft seit"), dauer],
  "reset.text": [tr("Letzter Neustart"), text], "reset.grund_text": [tr("Grund"), text], "reset.zahl": [tr("Abgeschaltet seit Netz-Ein"), v => da(v) ? `${zahl(v)} ×` : "–"],
  "speicher.stapel_frei": [tr("Freier Stapel"), v => mit(v, tr("Byte"))], "speicher.takt_max_us": [tr("Längster Durchlauf"), v => da(v) ? `${zahl(v / 1000, 1)} ms` : "–"],
  "software.modus": [tr("Auf der Platine"), v => MODUS[v] || text(v)], "software.laeuft.version": [tr("Version"), text], "software.laeuft.crc": [tr("Prüfsumme"), text], "software.laeuft.lader": [tr("Lader"), text],
  "software.mitgeliefert.version": [tr("Im ESP enthalten"), text], "software.lauf.schritt": [tr("Update"), v => SCHRITT[v] || tr("läuft nicht")], "software.lauf.prozent": [tr("Fortschritt"), v => mit(v, "%")],
};
for (const [k, t] of Object.entries(AUSGAENGE)) WERT[`ausgaenge.${k}`] = [t, v => wort(v, tr("an"), tr("aus"))];
for (const [k, t] of Object.entries(KESSEL)) Object.assign(WERT, { [`fuehler.${k}.grad`]: [t, grad], [`fuehler.${k}.roh`]: [tr("Messwert {t}", { t }), v => zahl(v)], [`fuehler.${k}.text`]: [tr("Fühler {t}", { t }), text] });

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
export const bestehtWort = nr => kuehltAb(nr) ? tr("30 Minuten am Strom lassen") : tr("besteht noch");
/** Antwort, wenn nach dem Quittieren noch etwas ansteht. F10/F11 nimmt die Platine erst nach Netz-Aus/Ein an. */
export const quittAntwort = noch => noch.some(n => n === 10 || n === 11) ? tr("Erst den Netzstecker ziehen, dann quittieren")
  : noch.length && noch.every(kuehltAb) ? tr("Die Maschine erst 30 Minuten am Strom abkühlen lassen, dann quittieren")
  : noch.length && noch.every(n => n === 4 || n === 5) ? tr("Noch zu heiß. Erst abkühlen lassen, dann quittieren")
  : noch.length > 1 ? tr("Bei {length} Fehlern besteht die Ursache noch", { length: noch.length }) : tr("Ursache besteht noch, erst beheben");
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
export const ART = { gekommen: "gekommen", gegangen: tr("Ursache weg"), quittiert: "quittiert" };
const STAND = { gut: "gut", gelb: tr("Hinweis"), rot: tr("Störung"), neutral: "" };
/** Diagnosebericht als Textdatei: erst lesbar, darunter die Antworten der API unverändert. ereignisse: fertige Zeilen. */
export function bericht({ d, sw, fehler, verlauf, ereignisse = [], esp, jetzt, ohm }) {
  const zeit = ms => new Date(ms).toLocaleString(locale(), { day: "2-digit", month: "2-digit", year: "numeric", hour: "2-digit", minute: "2-digit" });
  const wann = s => da(s) ? zeit(s * 1000) : tr("ohne Uhrzeit");
  const name = nr => [kuerzel(nr), (fehler || []).find(f => f.nr === nr)?.name].filter(Boolean).join(" ") || tr("Fehler des ESP");
  const z = [tr("Diagnosebericht Rocket R58"), zeit(jetzt), "", tr("ESP-Software: {a}", { a: text(esp) }), tr("Hauptplatine: {a}, Version {b}, Prüfsumme {c}", { a: MODUS[sw?.modus] || "–", b: text(sw?.laeuft?.version), c: text(sw?.laeuft?.crc) })];
  const g = gruppen(d, null, ohm);
  z.push(tr("Gesamt: {a}", { a: gesamt(g, fehler).text }));
  for (const x of g) {
    z.push("", x.titel.toUpperCase());
    for (const p of x.punkte) z.push(`${p.titel}: ${p.text}${STAND[p.stand] ? ` [${STAND[p.stand]}]` : ""}`, ...p.zeilen.map(([t, v]) => `  ${t}: ${v}`));
  }
  const f = fehler ? fehlerGruppen(fehler) : null;
  z.push("", tr("FEHLER"));
  if (!f) z.push(tr("nicht gelesen"));
  else {
    z.push(...f.aktiv.map(x => tr("{a}: {b}, zuletzt {c}, {d} ×", { a: name(x.nr), b: x.zustand === "aktiv" ? tr("besteht") : tr("zu quittieren"), c: wann(x.zuletzt), d: zahl(x.anzahl) })), ...(f.aktiv.length ? [] : [tr("zurzeit keiner")]));
    z.push(...f.frueher.map(x => tr("{a}: früher, zuletzt {b}, {c} ×", { a: name(x.nr), b: wann(x.zuletzt), c: zahl(x.anzahl) })));
  }
  if (verlauf?.length) z.push("", tr("VERLAUF"), ...verlauf.map(v => `${wann(v.zeit)}  ${name(v.nr)}  ${ART[v.art] || text(v.art)}`));
  if (ereignisse?.length) z.push("", tr("EREIGNISSE"), ...ereignisse);
  z.push("", tr("Rohdaten"), JSON.stringify({ diagnose: d ?? null, software: sw ?? null, fehler: (fehler || []).filter(x => steht(x) || x.anzahl > 0).map(({ nr, zustand, zuletzt, anzahl }) => ({ nr, zustand, zuletzt, anzahl })) }, null, 1));
  return z.join("\n") + "\n";
}
