// Prüft die Demo des großen Displays:  node --test werkzeuge/demo/test/display_test.mjs
//   1. Das Erzeugte passt zum Quellstand (display_bauen.py --pruefen).
//   2. Jede Tastfläche wirkt, jede Seite ist erreichbar und hat einen Weg zurück (Modell aus display.js).
//   3. Die Texte, die das Modell setzt, sind Wort für Wort die von n_shots.c (mit einem C-Compiler übersetzt).
//   4. Im echten Chrome unter einem Unterpfad: keine Fehler, kein Abruf daneben, ein Klickweg durch die Menüs,
//      und die gezeichneten Seiten gleichen den Vorschaubildern des Display-Satzes bzw. dwin_t5.rendern Punkt für Punkt.
// Ohne Chrome (CHROME=Pfad) wird Teil 4 übersprungen. DEMO_BILDER=Ordner legt Bildschirmfotos ab.
import assert from 'node:assert/strict';
import {execFileSync, spawn} from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import {createRequire} from 'node:module';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import {fileURLToPath} from 'node:url';

const REPO = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const DOCS = path.join(REPO, 'docs'), DEMO = path.join(DOCS, 'demo/display');
const {Maschine, S, STOERUNGEN, kopierbild} = createRequire(import.meta.url)(path.join(DEMO, 'display.js'));
const daten = JSON.parse(fs.readFileSync(path.join(DEMO, 'daten.json')));
Maschine.glyphen = daten.glyphen;
const SEITEN = Object.keys(daten.seiten).map(Number);
const FEHLERSEITEN = new Set([S.FUELLZEIT, ...SEITEN.filter(s => s >= 60 && s < 99)]);

test('das Erzeugte passt zum Quellstand', () => {
  execFileSync('python3', [path.join(REPO, 'werkzeuge/demo/display_bauen.py'), '--pruefen'], {stdio: 'pipe'});
});

test('keine fremden Adressen, keine Personen- oder Werkzeugnamen, höchstens 4 MB', () => {
  let summe = 0;
  const dateien = [...fs.readdirSync(DEMO).map(f => path.join(DEMO, f)),
    ...['display_app.js', 'display_index.html', 'display_bauen.py'].map(f => path.join(REPO, 'werkzeuge/demo', f))];
  for (const f of dateien) {
    if (f.startsWith(DEMO)) summe += fs.statSync(f).size;
    if (!/\.(js|json|html|py)$/.test(f)) continue;
    const t = fs.readFileSync(f, 'utf8');
    assert.doesNotMatch(t, new RegExp('cl' + 'aude', 'i'), f);
    assert.doesNotMatch(t, /https?:\/\/(?!\$|%d)/, f);
    assert.doesNotMatch(t, /([0-9a-f]{2}:){5}[0-9a-f]{2}/i, f);
    assert.doesNotMatch(t, /\b(10|192\.168|172\.(1[6-9]|2\d|3[01]))(\.\d{1,3}){2,3}\b/, f);
  }
  assert.ok(summe < 4e6, `${summe} Byte`);
});

// ------------------------------------------------------------------ Modell
const UHR = () => new Date(2027, 0, 4, 7, 30);
function kopie(m) {
  const n = new Maschine(UHR);
  for (const [k, v] of Object.entries(m)) if (k !== 'jetzt') n[k] = structuredClone(v);
  return n;
}
const merkmale = m => JSON.stringify([m.zeigt, m.seite, m.zustand, m.verriegelt, m.hinweis, m.gesehen, m.einrichtung, m.einst.dampf_an,
  m.kalender, m.bezug, m.kal && [m.kal.ansicht, m.kal.feld, m.kal.entwurf[m.kal.tag].map(z => z.an)], m.herkunft, m.ziel,
  m.zeigt === S.UHR && m.uhr_manuell, [S.ZIEL, S.ENDE, S.DOSIS].includes(m.zeigt) && [m.sh.rezept > 1, m.ende(m.gewaehltes()).art], m.zeigt === S.DOSIS && m.dosisStatus(m.dosis()), m.bezug && m.wg.hand, m.esp.sp, m.esp.gesperrt, m.esp.tipps, m.esp.frage, m.soll_alt,
  [S.SHOTS, S.REZEPT, S.SHOT].includes(m.zeigt) && [m.sh.verlauf, m.sh.blatt, m.zeigt === S.REZEPT && m.sh.rezept > 1, m.sh.rezepte.length > 3]]);

function schritte(m, mitKnoepfen) {
  const liste = daten.seiten[m.zeigt].tasten.map((t, i) => [`Taste ${i} auf Seite ${m.zeigt}`, n => n.tippe(t)]);
  liste.push(['Hebel', n => n.hebel(!n.bezug)], ['warten', n => { for (let i = 0; i < 16; i++) n.takt(0.5); }]);
  if (mitKnoepfen) liste.push(['Störung', n => n.stoerung()]);
  return liste;
}

// Hat ein Tipp irgendwann etwas bewirkt? Ohne die Felder, die jeder Tipp anfasst
const abbild = m => JSON.stringify(m, (k, v) => ['jetzt', 'ruhe', 'unbekannt'].includes(k) ? undefined : v);
const tasten = new Map();               // "Seite:Nummer" → hat schon gewirkt
const proben = new Map();               // Seite → ein Zustand, in dem sie stand
function merke(vor, i) {
  const n = kopie(vor), k = `${vor.zeigt}:${i}`;
  n.tippe(daten.seiten[vor.zeigt].tasten[i]);
  tasten.set(k, tasten.get(k) || abbild(n) !== abbild(vor));
  if (!proben.has(vor.zeigt)) proben.set(vor.zeigt, kopie(vor));
}

function erkunden(mitKnoepfen) {
  const start = new Maschine(UHR);
  const zustaende = new Map([[merkmale(start), {m: start, nach: new Set()}]]);
  const offen = [merkmale(start)];
  while (offen.length && zustaende.size < 6000) {
    const k = offen.shift(), z = zustaende.get(k);
    daten.seiten[z.m.zeigt].tasten.forEach((_, i) => merke(z.m, i));
    for (const [name, tun] of schritte(z.m, mitKnoepfen)) {
      const n = kopie(z.m);
      tun(n);
      n.folgen();
      assert.ok(daten.seiten[n.zeigt], `${name} führt auf Seite ${n.zeigt}, die es nicht gibt`);
      assert.deepEqual(n.unbekannt, [], `${name}: Taste ohne bekannte Wirkung`);
      const nk = merkmale(n);
      z.nach.add(nk);
      if (!zustaende.has(nk)) { zustaende.set(nk, {m: n, nach: new Set()}); offen.push(nk); }
    }
  }
  return zustaende;
}

test('jede Seite außer Fehlerseiten ist durch Tippen erreichbar', () => {
  const gesehen = new Set([...erkunden(false).values()].map(z => z.m.zeigt));
  assert.deepEqual(SEITEN.filter(s => !gesehen.has(s) && !FEHLERSEITEN.has(s)), []);
});

test('jede Tastfläche wirkt, jede Fehlerseite erscheint, und von überall führt ein Weg zurück', () => {
  const z = erkunden(false);
  const gesehen = new Set([...z.values()].map(x => x.m.zeigt));
  const m = new Maschine(UHR);
  for (let i = 0; i < STOERUNGEN.length; i++) {
    m.stoerung();
    gesehen.add(m.zeigt);
    // Weg zurück: tippen, bis die Hauptseite steht (Pfeil, OK oder nach 60 s), bei der Einrichtung Standby
    const offen = [kopie(m)], war = new Set();
    let zurueck = false;
    while (offen.length && war.size < 400) {
      const a = offen.shift();
      daten.seiten[a.zeigt].tasten.forEach((_, i) => merke(a, i));
      for (const [, tun] of schritte(a, false)) {
        const n = kopie(a);
        tun(n);
        n.folgen();
        assert.deepEqual(n.unbekannt, []);
        if (n.zeigt === S.HAUPT || n.zeigt === S.STANDBY) zurueck = true;
        if (!war.has(merkmale(n))) { war.add(merkmale(n)); offen.push(n); }
      }
    }
    assert.ok(zurueck, `Seite ${m.zeigt} ohne Weg zurück`);
  }
  assert.deepEqual(SEITEN.filter(s => !gesehen.has(s)), [], 'nie gezeigt');
  // Von jedem erreichten Zustand zurück zur Hauptseite
  const fertig = new Set([...z].filter(([, x]) => x.m.zeigt === S.HAUPT).map(([k]) => k));
  for (let neu = true; neu;) {
    neu = false;
    for (const [k, x] of z) if (!fertig.has(k) && [...x.nach].some(n => fertig.has(n))) { fertig.add(k); neu = true; }
  }
  const haengt = [...z].filter(([k]) => !fertig.has(k)).map(([, x]) => x.m.zeigt);
  assert.ok(z.size < 6000, 'Zustandsraum abgeschnitten');
  assert.deepEqual([...new Set(haengt)], [], 'Seiten ohne Weg zurück');
});

// Tasten, die auch am Gerät nichts tun:
const OHNE_WIRKUNG = [
  '70:48', '71:48',   // OK bei verklebtem Relais: nur Netzstecker ziehen hilft (or_anzeige.c, KLEBT)
  '59:164',           // „Waage aus: antippen“: Die nachgemachte Waage schläft nie
  '2:145',            // „Aufwärmen“ weckt nur abgesenkte Kessel, die Demo senkt nie ab
];
test('jede Tastfläche bewirkt irgendwann etwas', () => {
  const nie = [...tasten].filter(([k, wirkt]) => {
    if (wirkt) return false;
    // Schon Gewähltes oder am Anschlag: erst eine andere Taste der Seite verstellen, dann diese
    const [s, i] = k.split(':').map(Number), liste = daten.seiten[s].tasten;
    return !liste.some((t, j) => {
      const vor = kopie(proben.get(s));
      vor.tippe(t);
      if (j === i || vor.zeigt !== s) return false;
      const n = kopie(vor);
      n.tippe(liste[i]);
      return abbild(n) !== abbild(vor);
    });
  }).map(([k]) => {
    const [s, i] = k.split(':').map(Number), t = daten.seiten[s].tasten[i];
    return `${s}:${t.code ?? 'vp' + t.vp}`;
  });
  assert.deepEqual(nie.sort(), [...OHNE_WIRKUNG].sort());
  assert.equal(tasten.size, SEITEN.reduce((n, s) => n + daten.seiten[s].tasten.length, 0), 'nicht jede Tastfläche wurde angetippt');
});

// ------------------------------------------------------------------ Texte als Basisgrafik (n_shots.c)
const vieleShots = h => Array.from({length: 14}, (_, i) => ({...h.shots[0], nr: 30 - i, ms: h.shots[0].ms - i * 36e5}));
const ZUSTAENDE = (() => {
  const neu = (tun = () => {}) => { const m = new Maschine(UHR); tun(m, m.sh); return m; };
  const lang = 'Ein sehr langer Name – mit … ★ Sternen und ’ ☆ 中 Zeichen';
  const liste = [];
  const fall = (name, seite, tun) => { const m = neu(tun); if (seite === S.REZEPT) m.zeigt = seite; liste.push({name, seite, m}); };
  for (let spr = 0; spr < 5; spr++) {
    const s = m => { m.einst.sprache = spr; m.fahrenheit = spr % 2 === 1; };
    fall('haupt' + spr, S.HAUPT, m => s(m));
    fall('rezepte' + spr, S.SHOTS, (m, h) => { s(m); h.standard = 2; });
    fall('verlauf' + spr, S.SHOTS, (m, h) => { s(m); h.verlauf = true; });
    fall('rezept' + spr, S.REZEPT, (m, h) => { s(m); h.rezept = 1; });
    fall('shot' + spr, S.SHOT, (m, h) => { s(m); h.shot = 7; });
    fall('rezept_ende' + spr, S.REZEPT, (m, h) => { s(m); h.rezept = 2; h.rezepte[1].ende = spr; });
    fall('rezept_ohne' + spr, S.REZEPT, (m, h) => { s(m); h.aktiv = 0; m.esp.ende.art = (spr + 2) % 5; });
    fall('rezepte_ohne' + spr, S.SHOTS, (m, h) => { s(m); h.aktiv = 0; });
    fall('bearbeiten' + spr, S.ZIEL, (m, h) => { s(m); h.rezept = 2; h.rezepte[1].ende = (spr + 1) % 5; });
    fall('ende_rezept' + spr, S.ENDE, (m, h) => { s(m); h.rezept = 3; h.rezepte[2].ende = spr; });
    fall('aktiv' + spr, S.REZEPT, (m, h) => { s(m); h.rezept = 3; m.shotsTaste(S.REZEPT, 198); });
    fall('beides' + spr, S.REZEPT, (m, h) => { s(m); h.rezept = 3; m.shotsTaste(S.REZEPT, 198); m.shotsTaste(S.REZEPT, 199); });
    fall('weder' + spr, S.REZEPT, (m, h) => { s(m); h.rezept = 3; });
    fall('voll' + spr, S.SHOT, (m, h) => { s(m); h.shot = 6; h.meldung = 'voll'; });
    fall('leer' + spr, S.SHOTS, (m, h) => { s(m); h.rezepte = []; });
    const bezug = (m, s) => { m.hebel(true); m.gehe(S.BEZUG); for (let i = 0; i < 10 * s; i++) m.takt(0.1); };
    fall('bezug' + spr, S.BEZUG, m => { s(m); bezug(m, 18); });
    fall('bezug_hand' + spr, S.BEZUG, m => { s(m); bezug(m, 8); m.taste(216); m.taste(218); });
    fall('bezug_ende' + spr, S.BEZUG, m => { s(m); bezug(m, 27); });
    fall('hinweis' + spr, S.BEZUG, (m, h) => { s(m); m.gewogen = 170; bezug(m, 27); m.hebel(false); assert.equal(h.shots[0].hinweis, 3); });
    fall('hinweis_shot' + spr, S.SHOT, (m, h) => { s(m); h.shots[0].hinweis = 1 + spr % 4; h.shot = 7; });
    fall('ende' + spr, S.ENDE, (m, h) => { s(m); h.aktiv = 0; m.esp.ende = {art: spr, g: 28 + spr, s: 30 + spr}; });
    const dosis = (m, s, id = 1, art = 1) => { m.sh.rezepte[id - 1].ende = art; m.sh.rezept = id; m.zeigt = S.DOSIS; m.gemeldet(S.DOSIS, S.REZEPT); for (let i = 0; i < 10 * s; i++) m.takt(0.1); };
    fall('dosis_verbindet' + spr, S.DOSIS, m => { s(m); dosis(m, 0); });
    fall('dosis_leer' + spr, S.DOSIS, m => { s(m); dosis(m, 2); });
    fall('dosis_unruhig' + spr, S.DOSIS, m => { s(m); dosis(m, 3.5); });
    fall('dosis_uebernehmen' + spr, S.DOSIS, m => { s(m); dosis(m, 6); });
    fall('dosis_brew_ratio' + spr, S.DOSIS, m => { s(m); dosis(m, 6, 1, 4); });
    fall('dosis_passt_nicht' + spr, S.DOSIS, (m, h) => { s(m); h.rezepte[0].dosis = 90; dosis(m, 6); });
    fall('dosis_anderes' + spr, S.DOSIS, m => { s(m); dosis(m, 6, 2, 4); });
    fall('ohne_shots' + spr, S.SHOTS, (m, h) => { s(m); h.shots = []; h.verlauf = true; });
  }
  for (let spr = 0; spr < 5; spr++) {
    fall('zwanzig' + spr, S.SHOTS, (m, h) => { m.einst.sprache = spr; h.rezepte = Array.from({length: 20}, (_, i) => ({...h.rezepte[i % 3], id: i + 1})); });
    fall('loeschen' + spr, S.REZEPT, (m, h) => { m.einst.sprache = spr; h.rezept = 1; m.shotsTaste(S.REZEPT, 160); });
    fall('neu' + spr, S.REZEPT, (m, h) => { m.einst.sprache = spr; m.shotsTaste(S.SHOTS, 179); });
  }
  fall('blatt2', S.SHOTS, (m, h) => { h.verlauf = true; h.blatt = 1; });
  fall('viele_shots', S.SHOTS, (m, h) => { h.shots = vieleShots(h); h.verlauf = true; h.blatt = 1; });
  fall('langer_name', S.SHOTS, (m, h) => { h.rezepte[0].name = lang; h.rezepte[1].name = lang; h.standard = 2; h.rezepte[2].name = 'i'.repeat(60); });
  fall('langer_rezept', S.REZEPT, (m, h) => { h.rezepte[0].name = lang; h.rezept = 1; });
  fall('ohne_werte', S.REZEPT, (m, h) => { Object.assign(h.rezepte[0], {vorbr: null, dosis: 0, ausbeute: 0, k: 0}); h.rezept = 1; h.standard = 2; });
  fall('nur_dosis', S.REZEPT, (m, h) => { Object.assign(h.rezepte[1], {ausbeute: 0, vorbr: [0, 0, 0]}); h.rezept = 2; });
  fall('gespeichert', S.SHOT, (m, h) => { h.shot = 7; h.meldung = ''; m.shotsTaste(S.SHOT, 196); });
  fall('bezug_lang', S.BEZUG, (m, h) => { h.rezepte[0].ausbeute = 1200; m.hebel(true); for (let i = 0; i < 720; i++) m.takt(0.1); });
  fall('bezug_waage_geht_an', S.BEZUG, m => { m.hebel(true); for (let i = 0; i < 10; i++) m.takt(0.1); });
  fall('bezug_ohne_waage', S.BEZUG, m => { m.esp.waage = false; m.hebel(true); for (let i = 0; i < 200; i++) m.takt(0.1); });
  fall('bezug_von_hand_eingestellt', S.BEZUG, m => { m.esp.ende.art = 0; m.hebel(true); for (let i = 0; i < 200; i++) m.takt(0.1); });
  for (let spr = 0; spr < 5; spr++) {
    fall('werte' + spr, S.ZIEL, m => { m.einst.sprache = spr; m.fahrenheit = spr % 2 === 1; m.sh.aktiv = 1 + spr % 3; });
    fall('werte_ohne' + spr, S.ZIEL, m => { m.einst.sprache = spr; m.sh.aktiv = 0; });
  }
  fall('werte_lang', S.ZIEL, m => { m.sh.rezepte[0].name = lang; m.wertTaste(0, 1); m.wertTaste(5, 1); });
  fall('taste_aus', S.HAUPT, m => { m.esp.shots_taste = false; });
  fall('region', S.REGION);
  fall('uhr_internet', S.UHR);
  fall('uhr_manuell', S.UHR, m => { m.uhr_manuell = true; });
  return liste;
})();

test('Rezept: „✓ Aktiv“ und „✓ Standard“ sofort auf der Taste, darüber keine wechselnde Zeile', () => {
  const m = new Maschine(UHR), h = m.sh, k = daten.glyphen.knopf;
  h.rezept = 3; m.zeigt = S.REZEPT;
  const seiten = () => { const v = m.werte(); return Array.from({length: v[0x3D61]}, (_, i) => v[0x3D62 + 7 * i] - k.seite); };
  const zeile = () => { const v = m.werte(); return Array.from({length: 80}, (_, i) => v[0x3B40 + 3 + 3 * i]).some(y => y > 275 && y < 306); };
  assert.deepEqual(seiten(), []);
  m.shotsTaste(S.REZEPT, 198); assert.deepEqual(seiten(), [0]);
  m.shotsTaste(S.REZEPT, 199); assert.deepEqual(seiten(), [0, 2]);
  for (let i = 0; i < 51; i++) m.takt(0.1);
  assert.deepEqual(seiten(), [0, 2]);
  assert.ok(!zeile());
});

test('Menü: „Shots“ öffnet immer die Rezepte, der Verlauf ist der zweite Reiter; ein Rezept lässt sich von dort bearbeiten', () => {
  const m = new Maschine(UHR), h = m.sh;
  const tippe = (seite, was) => { assert.equal(m.zeigt, seite); m.tippe(daten.seiten[seite].tasten.find(was)); };
  h.neu_s = 0; h.shots[0].nr = 99;                       // ein frischer Shot ändert daran nichts
  m.gehe(S.MENUE);
  tippe(S.MENUE, t => t.code === 178);
  assert.deepEqual([m.zeigt, h.verlauf], [S.SHOTS, false]);
  tippe(S.SHOTS, t => t.code === 183);
  assert.deepEqual([m.zeigt, h.rezept], [S.REZEPT, 2]);
  tippe(S.REZEPT, t => t.nach === S.ZIEL);
  const aktiv = JSON.stringify([h.rezepte[0], m.einst, m.esp.ziel, m.esp.ende]);
  for (const c of [229, 231, 235, 237, 239]) tippe(S.ZIEL, t => t.code === c);
  tippe(S.ZIEL, t => t.nach === S.ENDE);
  tippe(S.ENDE, t => t.code === 219);
  tippe(S.ENDE, t => t.nach === S.ZIEL);
  const r = h.rezepte[1];
  assert.deepEqual([r.dosis, r.ausbeute, r.ziel, r.k, r.vorbr[1], r.ende], [185, 460, [28, 35], 96, 4500, 0]);
  assert.equal(JSON.stringify([h.rezepte[0], m.einst, m.esp.ziel, m.esp.ende]), aktiv, 'das aktive Rezept bleibt, wie es ist');
  tippe(S.ZIEL, t => t.nach === S.REZEPT);
  assert.deepEqual([m.zeigt, h.rezept], [S.REZEPT, 2]);
  m.gehe(S.HAUPT); assert.equal(h.rezept, 0);
  m.gehe(S.MENUE); tippe(S.MENUE, t => t.code === 178); tippe(S.SHOTS, t => t.code === 177);
  assert.deepEqual([m.zeigt, h.verlauf], [S.SHOTS, true]);
  m.gehe(S.MENUE); tippe(S.MENUE, t => t.code === 178);
  assert.deepEqual([m.zeigt, h.verlauf], [S.SHOTS, false]);
});

test('Geräte: Waage und Mühle schalten dort, die Zeile „Mühle“ führt zu ihren Regeln; Region steht im Menü', () => {
  const m = new Maschine(UHR), w = vp => m.werte()[vp];
  const tippe = (seite, was) => { assert.equal(m.zeigt, seite); m.tippe(daten.seiten[seite].tasten.find(was)); };
  m.gehe(S.MENUE); tippe(S.MENUE, t => t.nach === S.GERAETE);
  for (const [code, vp] of [[144, 0x305A], [103, 0x303D]]) {
    const vorher = w(vp);
    tippe(S.GERAETE, t => t.code === code); assert.notEqual(w(vp), vorher);
    tippe(S.GERAETE, t => t.code === code); assert.equal(w(vp), vorher);
  }
  tippe(S.GERAETE, t => t.nach === S.MUEHLE); tippe(S.MUEHLE, t => t.code === 106); assert.equal(w(0x303E), 2);
  tippe(S.MUEHLE, t => t.nach === S.GERAETE); tippe(S.GERAETE, t => t.nach === S.MENUE);
  tippe(S.MENUE, t => t.code === 104); assert.equal(m.zeigt, S.AUFHEIZEN);
  tippe(S.AUFHEIZEN, t => t.code === 109); assert.equal(w(0x303F), 115);
  tippe(S.AUFHEIZEN, t => t.code === 102);
  tippe(S.MENUE, t => t.nach === S.REGION); tippe(S.REGION, t => t.nach === S.MENUE); assert.equal(m.zeigt, S.MENUE);
});

test('Waage: Die Taste zeigt, ob sie an ist; der Bezug schaltet sie ein, danach geht sie aus', () => {
  const m = new Maschine(UHR), taste = () => m.werte()[0x305A];
  assert.equal(taste(), 1);
  m.taste(144); assert.equal(taste(), 2);
  m.taste(144); assert.equal(taste(), 1);
  m.hebel(true); lauf(m, 3); assert.equal(taste(), 2);
  m.taste(144); assert.equal(taste(), 2, 'im Bezug bleibt sie an');
  m.hebel(false); lauf(m, 110); assert.equal(taste(), 2);
  lauf(m, 15); assert.equal(taste(), 1);
  m.taste(144); m.standby(); m.einschalten(); assert.equal(taste(), 1);
});

test('Seite „Rezept“: jede Zeile stellt das aktive Rezept, Vorbrühen lässt sich aus- und einschalten', () => {
  const m = new Maschine(UHR), r = m.sh.rezepte[0], vorher = m.stellen().w;
  m.gehe(S.ZIEL);
  for (let c = 229; c <= 241; c += 2) m.taste(c);
  assert.deepEqual(m.stellen().w, [185, 380, 26, 31, 94, 3500, 5500]);
  assert.deepEqual([r.dosis, r.ausbeute, r.ziel, r.k, r.vorbr], [185, 380, [26, 31], 94, [1, 3500, 5500]]);
  assert.deepEqual([m.einst.soll_k, m.einst.vorbr_ms, m.esp.ziel, m.ende(r).g], [94, 3500, [26, 31], 38]);
  for (let c = 228; c <= 240; c += 2) m.taste(c);
  assert.deepEqual(m.stellen().w, vorher);
  for (let i = 0; i < 6; i++) m.taste(238);
  assert.equal(r.vorbr[0], 0);
  m.taste(241); assert.equal(m.stellen().w[6], 5000);
  m.taste(239); assert.deepEqual(r.vorbr, [1, 500, 5000]);
  assert.deepEqual(m.unbekannt, []);
});

test('„Neues Rezept“ legt an, was gerade gilt, und öffnet es; zweimal getippt bleibt es eins', () => {
  const m = new Maschine(UHR), h = m.sh;
  m.gehe(S.MENUE); m.taste(178); assert.equal(m.zeigt, S.SHOTS);
  assert.equal(m.werte()[0x3D80] || 0, 0, 'die Taste ist frei');
  const gilt = m.stellen().w, art = m.stellen().art;
  m.taste(179); assert.equal(m.zeigt, S.REZEPT);
  const r = h.rezepte.at(-1);
  assert.deepEqual([h.rezepte.length, r.name, h.rezept, h.aktiv], [4, 'Rezept 1', r.id, 1]);
  assert.deepEqual([m.stellen().w, m.stellen().art], [gilt, art]);
  m.gehe(S.SHOTS); m.taste(179); assert.equal(h.rezepte.length, 4); assert.equal(h.rezept, r.id);
  m.gehe(S.ZIEL); m.taste(229); m.gehe(S.SHOTS); m.taste(179);
  assert.deepEqual([h.rezepte.length, h.rezepte.at(-1).name], [5, 'Rezept 2']);
  m.gehe(S.SHOTS); m.taste(177); assert.equal(m.werte()[0x3D80], 6, 'im Verlauf zugedeckt');
  m.taste(179); assert.equal(h.rezepte.length, 5);
  m.taste(176);
  while (h.rezepte.length < 20) h.rezepte.push({...r, id: 50 + h.rezepte.length, name: 'x'});
  m.taste(179); assert.equal(h.rezepte.length, 20);
  assert.equal(m.werte()[0x3D80], 6);
  assert.deepEqual(m.unbekannt, []);
});

test('„Löschen“ fragt erst nach, dann ist das Rezept weg, auch das aktive', () => {
  const m = new Maschine(UHR), h = m.sh, name = h.rezepte[0].name, soll = m.einst.soll_k;
  m.gehe(S.MENUE); m.taste(178); m.taste(182); assert.equal(m.zeigt, S.REZEPT);
  m.taste(160); assert.equal(h.rezepte.length, 3); assert.ok(h.frage);
  for (let i = 0; i < 6; i++) { m.takt(0.3); m.taste(160); }
  assert.equal(h.rezepte.length, 3, 'schnelles Tippen löscht nicht');
  m.takt(5.1); assert.ok(!h.frage, 'nach 5 s steht wieder „Löschen“');
  m.taste(160); m.taste(199); assert.ok(!h.frage, 'eine andere Taste nimmt die Frage zurück');
  m.taste(160); m.gehe(S.ZIEL); m.gehe(S.REZEPT); assert.ok(!h.frage, 'eine andere Seite auch');
  m.taste(160); m.takt(0.9); m.taste(160);
  assert.deepEqual([h.rezepte.length, h.rezepte.some(r => r.name === name), h.aktiv, h.standard, h.rezept, m.zeigt], [2, false, 0, 0, 0, S.SHOTS]);
  assert.equal(m.einst.soll_k, soll, 'an der Maschine bleibt, was gilt');
  m.taste(182); assert.equal(m.zeigt, S.REZEPT);               // „Ohne Rezept“
  m.taste(160); m.takt(0.9); m.taste(160); assert.equal(h.rezepte.length, 2); assert.ok(!h.frage);
  assert.deepEqual(m.unbekannt, []);
});

test('höchstens zwanzig Rezepte, im Verlauf die zehn neuesten Shots auf zwei Blättern', () => {
  const m = new Maschine(UHR), h = m.sh;
  h.shots = vieleShots(h); h.verlauf = true;
  m.zeigt = S.SHOTS;
  for (let i = 0; i < 4; i++) m.shotsTaste(S.SHOTS, 188);
  assert.equal(h.blatt, 1);
  assert.equal(m.werte()[0x3955], 1, 'kein Pfeil weiter');
  m.shotsTaste(S.SHOTS, 186);
  assert.equal(h.shot, 21);
  h.shots = Array.from({length: 24}, (_, i) => ({...h.shots[0], nr: 40 - i}));
  for (let nr = 17; nr <= 40; nr++) { h.shot = nr; m.shotsTaste(S.SHOT, 196); }
  assert.equal(h.rezepte.length, 20);
  assert.equal(h.meldung, 'voll');
});

test('Seite „Uhrzeit“: − und + mit Umlauf wie n_uhr_aendern, Internet stellt nichts', () => {
  const nach = (von, c, hand = true) => {
    const m = new Maschine(() => new Date(...von));
    m.uhr_manuell = hand;
    m.uhrTaste(c);
    const u = m.uhr();
    return [u.getHours(), u.getMinutes(), u.getDate(), u.getMonth() + 1, u.getFullYear()];
  };
  assert.deepEqual(nach([2027, 0, 4, 0, 30], 206), [23, 30, 4, 1, 2027]);
  assert.deepEqual(nach([2027, 0, 4, 7, 59], 209), [7, 0, 4, 1, 2027]);
  assert.deepEqual(nach([2027, 0, 1, 7, 30], 210), [7, 30, 31, 1, 2027]);
  assert.deepEqual(nach([2027, 0, 31, 7, 30], 213), [7, 30, 28, 2, 2027]);
  assert.deepEqual(nach([2028, 1, 29, 7, 30], 215), [7, 30, 28, 2, 2029]);
  assert.deepEqual(nach([2037, 0, 4, 7, 30], 215), [7, 30, 4, 1, 2026]);
  assert.deepEqual(nach([2026, 0, 4, 7, 30], 214), [7, 30, 4, 1, 2037]);
  for (let c = 206; c <= 215; c++) assert.deepEqual(nach([2027, 0, 4, 7, 30], c, false), [7, 30, 4, 1, 2027]);
  const m = new Maschine(UHR);
  m.uhrTaste(205); m.uhrTaste(207);
  assert.notEqual(m.uhr_versatz, 0);
  m.uhrTaste(204);
  assert.equal(m.uhr_versatz, 0);
});

test('die Texte sind Wort für Wort die von n_shots.c', () => {
  const c = s => JSON.stringify([...new TextEncoder().encode(s)].map(b => '\\' + b.toString(8).padStart(3, '0')).join('')).replaceAll('\\\\', '\\');
  const teile = [], faelle = [];
  ZUSTAENDE.forEach(({m}, i) => {
    const h = m.sh, u = m.uhr();
    const rz = h.rezepte.map(r => `{${[r.id, r.bestes, c(r.name), r.k, !r.vorbr ? 0 : r.vorbr[0] ? 2 : 1, r.vorbr?.[1] || 0, r.vorbr?.[2] || 0,
      r.ziel[0], r.ziel[1], r.dosis, r.ausbeute, m.ende(r).art]}}`);
    const sh = h.shots.map(x => { const d = new Date(x.ms);
      return `{${[x.nr, d.getDate(), d.getMonth() + 1, d.getHours(), d.getMinutes(), x.s, x.k, x.sterne, x.dg, x.dosis, x.hinweis || 0]}}`; });
    const w = m.wg, da = m.esp.waage, dort = m.zeigt === S.BEZUG && w.gilt, r1 = m.aktives(), en = m.ende(m.gewaehltes()), akt = m.ende(r1);
    const waage = [1, +(da && !m.esp.sp), +(dort && w.seit >= 2), 0, +(dort && w.seit >= 2), +w.hand, 1, dort ? w.art : akt.art, dort ? w.hinweis : 0, Math.floor(m.shot_ds / 10), Math.round(w.dg), dort ? w.ziel : m.dosis(r1).ziel,
      dort ? w.dosis : m.dosis(r1).dosis, en.art, 10 * en.g, en.s, m.gewaehltes()?.dosis || 0];
    const d = m.dosis(), dosis = [3, +d.aktiv, +d.wert, +d.ruhig, +d.passt, +d.gewogen, +d.steht, d.netto, d.brutto, 4100, d.dosis, d.ziel];     // 3 = NWZ_S_DA
    teile.push(`static const rz_t R${i}[] = {${rz.join() || '{0}'}};\nstatic const sh_t H${i}[] = {${sh.join() || '{0}'}};`);
    faelle.push(`{${[m.einst.sprache, +m.fahrenheit, +m.esp.shots_taste, ...m.esp.ziel, +h.verlauf, h.blatt, h.rezept, h.shot, {voll: 1}[h.meldung] || 0, 0, +m.uhr_manuell]}, ${h.aktiv}, ${h.standard}, `
      + `{${[u.getHours(), u.getMinutes(), u.getDate(), u.getMonth() + 1, u.getFullYear()]}}, R${i}, ${rz.length}, H${i}, ${sh.length}, ${m.zeigt !== S.BEZUG ? 0 : m.bezug ? 1 : 2}, {${waage}}, {{${m.stellen().w}}, ${m.stellen().art}, ${c(m.stellen().name)}, 0}, ${+!!h.frage}, 0, ${+[S.DOSIS, S.REZEPT].includes(m.zeigt)}, {${dosis}}, ${+m.brauLage().start}}`);
  });
  const bau = fs.mkdtempSync(path.join(os.tmpdir(), 'demo-nsh-'));
  try {
    fs.writeFileSync(path.join(bau, 'faelle.h'), teile.join('\n') + `\nstatic const fall_t FAELLE[] = {\n${faelle.join(',\n')}};\n`);
    const kern = path.join(REPO, 'firmware/n/components/n_kern');
    execFileSync(process.env.CC || 'cc', ['-std=c11', '-Wall', '-I', bau, '-I', path.join(kern, 'include'), path.join(kern, 'src/n_shots.c'),
      path.join(REPO, 'werkzeuge/demo/test/nsh_rahmen.c'), '-o', path.join(bau, 'rahmen')], {stdio: 'pipe'});
    const soll = ZUSTAENDE.map(() => new Map());
    for (const zeile of execFileSync(path.join(bau, 'rahmen'), {maxBuffer: 1e8}).toString().trim().split('\n')) {
      const [i, vp, w] = zeile.split(' ').map(Number);
      soll[i].set(vp, w);
    }
    ZUSTAENDE.forEach(({name, m}, i) => {
      const v = m.werte();
      const falsch = [...soll[i]].filter(([vp, w]) => (v[vp] || 0) !== w).map(([vp, w]) => `${vp.toString(16)}: ${v[vp]} statt ${w}`);
      assert.deepEqual(falsch.slice(0, 8), [], name);
      assert.ok(soll[i].size > 700, name);
    });
  } finally {
    fs.rmSync(bau, {recursive: true, force: true});
  }
});

// Rückspülen: ganze Anleitung wie am Hebel, jeder Stand gegen den Code des Moduls (n_anzeige_wartung.c)
test('Rückspülen: führt wie das Modul', () => {
  const bau = fs.mkdtempSync(path.join(os.tmpdir(), 'spuel-')), faelle = [], ist = [];
  const kern = path.join(REPO, 'firmware/n/components/n_kern'), gem = path.join(REPO, 'firmware/gemeinsam');
  const m = new Maschine(UHR), e = m.esp;
  m.einst.vorbr_an = 1;
  const blick = () => {                              // Stand der Demo → nanz_spuelen_t
    const seit = m.zeit - (e.sp_zug ? e.sp_seit : e.sp_ende);
    faelle.push([m.zeigt, m.einst.sprache, [0, 2, 3, 4][e.sp], e.sp_n, +e.sp_zug, !e.sp || seit > 60 ? -1 : Math.round(seit * 10)].join(' '));
    ist.push(m.werte());
    for (const vp of m.zeigt === 3 ? [0x3E00] : [0x3130]) {          // jede Vorlage zum Kopieren liegt der Demo auch bei
      const w = ist.at(-1), n = w[vp] === 6 ? w[vp + 1] : 0;
      if (m.zeigt === 3) assert.equal(n, 4, 'Bezugsseite nicht ganz zugedeckt');
      for (let i = 0; i < n; i++) assert.ok(kopierbild(daten, w[vp + 2 + 7 * i]) >= 0, `Seite ${w[vp + 2 + 7 * i]} fehlt zum Kopieren`);
    }
  };
  const zug = s => {
    m.hebel(true); lauf(m, 1); blick(); assert.equal(m.vorbr_phase, '', 'kein Vorbrühen');
    lauf(m, s - 1); m.hebel(false); lauf(m, 3.5); blick(); lauf(m, 8); blick();
  };
  m.gehe(S.WARTUNG); m.taste(157); blick();
  assert.equal(e.sp, 0);
  m.taste(227); blick();
  for (let i = 0; i < 10; i++) {
    m.einst.sprache = i % 5;
    if (i === 5) { assert.equal(e.sp, 2); m.taste(227); blick(); }
    m.hebel(true); lauf(m, 10.5); blick(); m.hebel(false); lauf(m, 3.5); blick(); lauf(m, 8); blick();
  }
  assert.deepEqual([e.sp, e.sp_n, e.wartung[0].seit], [3, 10, 0]);
  const shots = m.sh.shots.length;
  m.taste(158); m.taste(157);
  m.taste(227); zug(10); assert.equal(m.sh.shots.length, shots, 'zählt nicht als Shot');
  try {
    execFileSync(process.env.CC || 'cc', ['-std=gnu11', '-Wall', '-I', path.join(kern, 'include'), '-I', gem, path.join(REPO, 'werkzeuge/demo/test/spuel_rahmen.c'),
      ...['n_anzeige', 'n_anzeige_info', 'n_anzeige_wartung', 'n_shots'].map(n => path.join(kern, `src/${n}.c`)), path.join(gem, 'rr_protokoll.c'), '-o', path.join(bau, 'rahmen')], {stdio: 'pipe'});
    for (const zeile of execFileSync(path.join(bau, 'rahmen'), {input: faelle.join('\n'), maxBuffer: 1e8}).toString().trim().split('\n')) {
      const [i, vp, w] = zeile.split(' ').map(Number);
      if (vp < 0x3130 || vp >= 0x3E00 || faelle[i].startsWith('36 ')) assert.equal(ist[i][vp] || 0, w, `Fall ${i} (${faelle[i]}): ${vp.toString(16)}`);
    }
  } finally { fs.rmSync(bau, {recursive: true, force: true}); }
});

// Brew Ratio: Start auf der Hauptseite, dann führt das Display bis zum Hebel. Jeder Stand gegen den Code des Moduls (n_shots.c › nsh_brauen)
test('Brew Ratio: führt wie das Modul', () => {
  const bau = fs.mkdtempSync(path.join(os.tmpdir(), 'brau-')), kern = path.join(REPO, 'firmware/n/components/n_kern'), faelle = [], ist = [];
  const m = new Maschine(UHR), staende = new Set();
  const blick = () => {
    const x = m.brauLage();
    faelle.push([m.einst.sprache, x.stand, x.zu, +x.gewogen, +x.passt, +x.start, +x.frei, +x.hand, x.soll, x.raus, x.netto, x.dosis, x.ziel, x.name || '-'].join(' '));
    ist.push(m.werte());
    staende.add(x.stand);
    for (const vp of [0x3130, 0x3150, 0x3D00]) {
      const w = ist.at(-1), n = w[vp] === 6 ? w[vp + 1] : 0;
      for (let i = 0; i < n; i++) assert.ok(kopierbild(daten, w[vp + 2 + 7 * i]) >= 0, `Seite ${w[vp + 2 + 7 * i]} fehlt zum Kopieren`);
    }
  };
  blick(); assert.ok(!m.brauLage().start, 'noch nicht durchgewärmt');
  m.taste(104); assert.equal(m.zeigt, S.AUFHEIZEN); m.gehe(S.HAUPT);
  lauf(m, 60); assert.ok(m.warm);
  m.sh.aktiv = 2; assert.ok(!m.brauLage().start, 'endet nicht nach Brew Ratio');
  m.sh.aktiv = 1; assert.ok(m.brauLage().start);
  for (let spr = 0; spr < 5; spr++) {
    m.einst.sprache = spr; blick();
    m.taste(242); assert.equal(m.zeigt, S.SHOTS);
    for (let i = 0; i < 140; i++) { m.takt(0.1); if (i % 7 === 0) blick(); }
    assert.equal(m.brauLage().stand, 5, 'Hebel hoch');
    assert.equal(m.gewogen, m.aktives().dosis + 5);
    m.taste(179); assert.equal(m.sh.rezepte.length, 3, 'unter dem Ablauf liegen keine Tasten');
    if (spr % 2) { m.gehe(S.HAUPT); m.takt(0.1); assert.equal(m.brauLage().stand, 0, 'der Pfeil bricht ab'); continue; }
    const ziel = m.brauLage().ziel;
    m.hebel(true); m.takt(0.1);
    assert.deepEqual([m.zeigt, m.brauLage().stand, m.wg.ziel, m.wg.dosis], [S.BEZUG, 0, ziel, 185]);
    lauf(m, 40); assert.ok(!m.bezug); lauf(m, 8); assert.equal(m.zeigt, S.HAUPT); assert.equal(m.gewogen, 0);
  }
  assert.deepEqual([...staende].sort(), [0, 1, 2, 3, 4, 5]);
  // Kaffee von Hand: beim Mahlen mit − und + einstellen, „Weiter“ führt zum Hebel, die Ausbeute folgt
  m.einst.sprache = 2; m.taste(242); while (m.brauLage().stand !== 3) m.takt(0.1);
  blick(); for (const c of [188, 188, 187]) { m.taste(c); blick(); }
  const soll = m.aktives().dosis; assert.deepEqual([m.brauLage().hand, m.brauLage().dosis], [true, soll + 1]);
  m.taste(179); blick(); assert.deepEqual([m.brauLage().stand, m.gewogen], [5, soll + 1]);
  m.taste(188); assert.equal(m.gewogen, soll + 1, 'am Hebel nicht mehr'); m.gehe(S.HAUPT); m.takt(0.1);
  m.taste(242); lauf(m, 660); assert.deepEqual([m.brauLage().stand, m.zeigt], [0, S.HAUPT], '10 Minuten ohne Hebel');
  assert.deepEqual(m.unbekannt, []);
  try {
    execFileSync(process.env.CC || 'cc', ['-std=c11', '-Wall', '-I', path.join(kern, 'include'), path.join(REPO, 'werkzeuge/demo/test/brau_rahmen.c'),
      path.join(kern, 'src/n_shots.c'), '-o', path.join(bau, 'rahmen')], {stdio: 'pipe'});
    let n = 0;
    for (const zeile of execFileSync(path.join(bau, 'rahmen'), {input: faelle.join('\n'), maxBuffer: 1e8}).toString().trim().split('\n')) {
      const [i, vp, w] = zeile.split(' ').map(Number);
      assert.equal(ist[i][vp] || 0, w, `Fall ${i} (${faelle[i]}): ${vp.toString(16)}`);
      n++;
    }
    assert.ok(n > 5000, `${n} Worte`);
  } finally { fs.rmSync(bau, {recursive: true, force: true}); }
});

// ------------------------------------------------------------------ Kleines Display (n_mini.c und st_logik.c)
const lauf = (m, s) => { for (let i = 0; i < s * 10; i++) m.takt(0.1); };
const ohneWaage = () => { const m = new Maschine(UHR); m.esp.waage = false; m.esp.ende.art = 0; return m; };
function warm() { const m = ohneWaage(); lauf(m, 45); assert.equal(m.mini(), 'bereit0'); return m; }
function mit(regel, m = ohneWaage()) { Object.assign(m.regel, regel); lauf(m, 0.1); return m; }

test('kleines Display: Ablauf vom Aufheizen bis nach dem Bezug', () => {
  const m = new Maschine(UHR);
  lauf(m, 1); assert.equal(m.mini(), 'heizt12');
  const w = warm();
  w.hebel(true); lauf(w, 3); assert.equal(w.mini(), 'bezug5_3');
  w.hebel(false); assert.equal(w.mini(), 'ende_3');
  lauf(w, 21); assert.equal(w.mini(), 'bereit0');
  w.standby(); assert.equal(w.mini(), 'aus');
  w.einschalten(); assert.equal(w.mini(), 'logo');
  lauf(w, 2.2); assert.match(w.mini(), /^heizt/);
});

test('Schalter „Kleines Display“', () => { assert.equal(mit({mini_an: 0}).mini(), 'aus'); });
test('Schalter „Heizen“: aus heißt dunkel statt Bohne, solange nicht durchgewärmt', () => {
  const m = mit({mini_heizen: 0});
  lauf(m, 8); assert.equal(m.mini(), 'aus');
  lauf(m, 40); assert.equal(m.mini(), 'bereit0');
});
test('Schalter „Shot-Timer“: aus zeigt „Pumpe“, mit „Pumpe“ aus die Bohne', () => {
  const m = mit({mini_timer: 0}, warm());
  m.hebel(true); lauf(m, 1); assert.equal(m.mini(), 'pumpe5');
  Object.assign(m.regel, {mini_pumpe: 0}); lauf(m, 0.1); assert.equal(m.mini(), 'bereit4');
});
test('Schalter „Pumpe“: fehlt im Bezug und beim Vorbrühen', () => {
  const m = mit({mini_pumpe: 0}, warm());
  m.hebel(true); lauf(m, 1); assert.equal(m.mini(), 'bezug4_1');
  const v = mit({mini_pumpe: 0}, warm());
  v.einst.vorbr_an = 1; v.hebel(true); lauf(v, 1); assert.equal(v.mini(), 'vorbruehen_pause');
});
test('Schalter „Bereit“', () => { const m = warm(); Object.assign(m.regel, {mini_bereit: 0}); assert.equal(m.mini(), 'aus'); });
test('Schalter „Zeit stehen lassen“ und Nacht-Helligkeit', () => {
  const m = mit({mini_halten: 0}, warm());
  m.hebel(true); lauf(m, 3); m.hebel(false); lauf(m, 6); assert.equal(m.mini(), 'bereit0');
  assert.equal(m.helligkeit(), 1); assert.equal(m.miniHelligkeit(), 1);
  Object.assign(m.regel, {nacht_von: 7 * 60, nacht_bis: 8 * 60});           // die Uhr des Modells steht auf 7:30
  assert.equal(m.helligkeit(), 0.4); assert.equal(m.miniHelligkeit(), 0.3);
  Object.assign(m.regel, {nacht_von: 22 * 60, nacht_bis: 8 * 60});          // über Mitternacht
  assert.equal(m.helligkeit(), 0.4);
});

test('kleines Display: mit Waage ganze Gramm statt der Symbole', () => {
  const m = warm();
  m.esp.waage = true;
  m.hebel(true); lauf(m, 1); assert.equal(m.miniGramm(), -1, 'die Waage geht erst an');
  lauf(m, 2); assert.equal(m.mini(), 'bezug0_3'); assert.equal(m.miniGramm(), 0);
  lauf(m, 12); assert.equal(m.miniGramm(), 17);
  m.hebel(false); assert.match(m.mini(), /^ende_15/); assert.equal(m.miniGramm(), -1);
});

test('Ende des Bezugs: nach Gewicht, Zeit oder was zuerst eintritt; „Automatik“ und − + nur für diesen Bezug', () => {
  const dauer = (art, tun = () => {}) => {
    const m = new Maschine(UHR);
    m.esp.ende.art = art; m.sh.rezepte[0].ende = undefined;
    m.hebel(true); lauf(m, 10); tun(m);
    for (let i = 0; i < 600 && m.bezug; i++) m.takt(0.1);
    return [m, m.bezug ? 0 : Math.round(m.dauer_ds / 10)];
  };
  assert.equal(dauer(0)[1], 0);
  assert.equal(dauer(1)[1], 25);
  assert.equal(dauer(2)[1], 30, 'die Zeitgrenze des Rezepts ist sein „bis“');
  assert.equal(dauer(3)[1], 25);
  assert.equal(dauer(1, m => m.taste(216))[1], 0, '„Automatik“ aus');
  const [m, s] = dauer(1, m => { for (let i = 0; i < 6; i++) m.taste(217); });
  assert.equal(s, 22);
  assert.equal(m.esp.ende.g, 36, 'die Einstellung bleibt');
  lauf(m, 3);
  assert.ok(Math.abs(m.wg.dg - 300) < 5 && Math.abs(m.sh.shots[0].dg - 300) < 5, `${m.wg.dg}`);
  // Ohne Waage nach Zeit, nie nach Gewicht; beim Rückspülen gar nicht
  assert.equal(dauer(1, m => { m.esp.waage = false; m.wg.gilt = false; })[1], 0);
  const sp = new Maschine(UHR); sp.esp.ende.art = 2; sp.esp.ende.s = 5;
  sp.gehe(S.WARTUNG); sp.taste(157); sp.taste(227); sp.hebel(true); lauf(sp, 9); assert.ok(sp.bezug);
});

test('Seite „Dosis“: Übernommen wird auf Tipp, genau für einen Kaffee, und bei Brew Ratio folgt das Ziel', () => {
  const m = warm(), h = m.sh, r = h.rezepte[0];
  const tippe = (seite, was) => { assert.equal(m.zeigt, seite); m.tippe(daten.seiten[seite].tasten.find(was)); };
  h.aktiv = r.id; Object.assign(r, {dosis: 180, ausbeute: 360, ende: 4});
  h.rezept = r.id; m.zeigt = S.REZEPT;
  tippe(S.REZEPT, t => t.nach === S.DOSIS);
  assert.deepEqual([m.dosis().dosis, m.dosis().ziel], [180, 360]);
  lauf(m, 6);
  assert.equal(m.dosis().gewogen, false, 'nichts gilt ungefragt');
  tippe(S.DOSIS, t => t.code === 162);
  assert.deepEqual([m.dosis().dosis, m.dosis().ziel, m.dosisStatus(m.dosis())], [185, 370, 'uebernommen']);
  assert.deepEqual([r.dosis, r.ausbeute], [180, 360], 'das Rezept bleibt');
  tippe(S.DOSIS, t => t.code === 228);
  assert.equal(m.dosis().dosis, 184, 'von Hand verstellt');
  lauf(m, 5); assert.equal(m.dosis().dosis, 184, 'dasselbe Gewicht kommt nicht noch einmal');
  tippe(S.DOSIS, t => t.nach === S.REZEPT);
  assert.equal(m.zeigt, S.REZEPT);
  m.hebel(true); assert.deepEqual([m.wg.dosis, m.wg.ziel], [184, 368]);
  lauf(m, 8); m.hebel(false);
  assert.deepEqual([m.dosis(r).dosis, m.dosis(r).ziel], [180, 360], 'nach dem Kaffee gilt wieder das Rezept');
  // „Gewicht“ ist ein festes Ziel
  r.ende = 1; h.rezept = r.id; m.gehe(S.DOSIS); h.rezept = r.id; lauf(m, 6);
  assert.equal(m.dosis().gewogen, false);
  tippe(S.DOSIS, t => t.code === 162);
  assert.deepEqual([m.dosis().dosis, m.dosis().ziel], [185, 360]);
});

test('Brew Ratio: Das Verhältnis lässt sich in Schritten von 0,1 stellen', () => {
  const m = warm(), h = m.sh, r = h.rezepte[0];
  Object.assign(r, {dosis: 180, ausbeute: 360, ende: 4}); h.aktiv = r.id;
  m.gehe(S.ENDE); h.rezept = r.id;
  m.taste(224); assert.equal(r.ausbeute, 378);
  m.taste(223); m.taste(223); assert.equal(r.ausbeute, 342);
  for (let i = 0; i < 40; i++) m.taste(223);
  assert.equal(r.ausbeute, 180, 'nie unter 1 : 1');
});

test('Brew Ratio: Die Dosis nimmt die Ausbeute mit, gestoppt wird nach Gewicht', () => {
  const m = warm(), h = m.sh, r = h.rezepte[0];
  h.aktiv = h.rezept = r.id;
  Object.assign(r, {dosis: null, ausbeute: null});
  m.gehe(S.ENDE); m.taste(161);
  assert.deepEqual([r.ende, r.dosis, r.ausbeute], [4, 180, 360], 'ohne Werte 1 : 2');
  Object.assign(r, {dosis: 180, ausbeute: 450});
  for (const soll of [463, 475, 488, 500]) { m.wertTaste(0, 1); assert.equal(r.ausbeute, soll); }
  for (let i = 0; i < 4; i++) m.wertTaste(0, -1);
  assert.deepEqual([r.dosis, r.ausbeute], [180, 450], 'hin und zurück ohne Rundungsrest');
  r.ende = 1;
  m.wertTaste(0, 1);
  assert.deepEqual([r.dosis, r.ausbeute], [185, 450], '„Gewicht“ ist ein festes Ziel');
  Object.assign(r, {ende: 4, ausbeute: 300}); m.esp.waage = true;
  m.hebel(true);
  for (let i = 0; i < 600 && m.bezug; i++) m.takt(0.1);
  assert.equal(m.bezug, false);
  assert.ok(m.wg.dg < 300 && m.wg.dg > 270, `stoppt kurz vor dem Ziel: ${m.wg.dg}`);
});
test('Vorbrühen: die Shot-Zeit läuft erst nach der Pause', () => {
  const m = ohneWaage();
  m.einst.vorbr_an = 1;
  m.hebel(true);
  const lauf = s => { for (let i = 0; i < s * 10; i++) m.takt(0.1); };
  lauf(1); assert.equal(m.mini(), 'vorbruehen_pumpe'); assert.equal(m.werte()[0x101E], 1000);
  lauf(2); assert.equal(m.mini(), 'vorbruehen_pause'); assert.equal(m.werte()[0x101E], 1000);
  lauf(12); assert.match(m.mini(), /^bezug5_(9|10)$/);
  m.hebel(false); assert.match(m.mini(), /^ende_/);
});

test('jedes Bild des kleinen Displays, das das Modell verlangt, ist vorhanden', () => {
  const m = new Maschine(UHR);
  const pruefe = () => assert.ok(m.mini() in daten.mini.bilder, m.mini());
  const lauf = s => { for (let i = 0; i < s * 2; i++) { m.takt(0.5); pruefe(); } };
  // jede Kombination der Schalter durch einen Bezug mit Vorbrühen
  for (let k = 0; k < 64; k++) {
    const n = warm();
    ['mini_timer', 'mini_heizen', 'mini_pumpe', 'mini_bereit'].forEach((r, i) => { n.regel[r] = k >> i & 1; });
    n.einst.vorbr_an = k >> 4 & 1; n.warm = !(k >> 5 & 1);
    n.hebel(true);
    for (let i = 0; i < 24; i++) { n.takt(0.5); assert.ok(n.mini() in daten.mini.bilder, n.mini()); }
    n.hebel(false);
    for (let i = 0; i < 24; i++) { n.takt(0.5); assert.ok(n.mini() in daten.mini.bilder, n.mini()); }
  }
  lauf(40); m.hebel(true); lauf(110); m.hebel(false); lauf(30);
  for (const k of ['mini_timer', 'mini_heizen', 'mini_pumpe', 'mini_bereit']) m.regel[k] = 0;
  m.standby(); lauf(1); m.einschalten(); lauf(2); m.hebel(true); lauf(3); m.hebel(false); lauf(3);
  for (let i = 0; i < STOERUNGEN.length; i++) { m.stoerung(); pruefe(); }
});

// ------------------------------------------------------------------ Chrome
const CHROME = process.env.CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const UNTERPFAD = '/Rocket-R58/';
const ART = {'.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.json': 'application/json', '.webp': 'image/webp',
  '.png': 'image/png', '.ttf': 'font/ttf'};

// Beispielwerte, mit denen der Bau des Satzes seine Vorschauen zeichnet
const vorschauWerte = () => JSON.parse(execFileSync('python3', ['-B', '-c', `
import json, sys
from pathlib import Path
sys.path.insert(0, 'firmware/dwin')
import dwin_bau as db, dwin_rocket_bau as rb
r = db.laden(Path('protokoll/dwin_rocket_eigen.yaml'))
g = rb.t5_quelle(r)
print(json.dumps([[s, n, {str(k): v for k, v in w.items()}] for s, n, w in rb.eigen_seiten(g)]))
`], {cwd: REPO}).toString());

test('im Chrome unter einem Unterpfad', {skip: !fs.existsSync(CHROME) && 'kein Chrome', timeout: 120000}, async t => {
  const abrufe = [], fehler = [];
  const server = http.createServer((q, a) => {
    const url = decodeURIComponent(q.url.split('?')[0]);
    abrufe.push(url);
    let f = path.join(DOCS, url.slice(UNTERPFAD.length));
    if (url.endsWith('/')) f = path.join(f, 'index.html');
    // Vorschaubilder nur für den Vergleich, außerhalb von docs/
    if (url.startsWith(UNTERPFAD + 'vorschau/')) f = path.join(REPO, 'firmware/dwin/rocket/B_T5_eigen', url.slice(UNTERPFAD.length));
    if (!url.startsWith(UNTERPFAD) || !fs.existsSync(f)) { a.writeHead(404); a.end(); return; }
    a.writeHead(200, {'Content-Type': ART[path.extname(f)] || 'application/octet-stream'});
    a.end(fs.readFileSync(f));
  });
  await new Promise(r => server.listen(0, '127.0.0.1', r));
  const basis = `http://127.0.0.1:${server.address().port}${UNTERPFAD}`;

  const profil = fs.mkdtempSync(path.join(os.tmpdir(), 'demo-display-'));
  const chrome = spawn(CHROME, ['--headless=new', '--use-mock-keychain', '--remote-debugging-port=0', `--user-data-dir=${profil}`, '--hide-scrollbars',
    '--no-first-run', '--disable-background-networking', 'about:blank'], {stdio: ['ignore', 'ignore', 'pipe']});
  const ende = new Promise(r => chrome.once('exit', r));
  t.after(async () => {
    chrome.kill();
    await ende;
    server.close();
    fs.rmSync(profil, {recursive: true, force: true, maxRetries: 30, retryDelay: 200});
  });
  const wsUrl = await new Promise(r => chrome.stderr.on('data', d => { const m = /ws:\/\/\S+/.exec(d); if (m) r(m[0]); }));
  const ziele = await (await fetch(`http://127.0.0.1:${new URL(wsUrl).port}/json`)).json();
  const ws = new WebSocket(ziele.find(x => x.type === 'page').webSocketDebuggerUrl);
  await new Promise(r => { ws.onopen = r; });
  let nr = 0;
  const wartet = new Map();
  ws.onmessage = e => {
    const m = JSON.parse(e.data);
    if (m.id) { wartet.get(m.id)?.(m); wartet.delete(m.id); return; }
    if (m.method === 'Runtime.exceptionThrown') fehler.push(m.params.exceptionDetails.text);
    if (m.method === 'Runtime.consoleAPICalled' && ['error', 'warning'].includes(m.params.type))
      fehler.push(JSON.stringify(m.params.args.map(a => a.value ?? a.description)));
    if (m.method === 'Log.entryAdded' && m.params.entry.level === 'error') fehler.push(m.params.entry.text + ' ' + m.params.entry.url);
    if (m.method === 'Network.requestWillBeSent') {
      const u = m.params.request.url;
      if (!u.startsWith(basis) && !u.startsWith('data:')) fehler.push('Abruf außerhalb des Unterpfads: ' + u);
    }
  };
  const cdp = (method, params = {}) => new Promise(r => { wartet.set(++nr, r); ws.send(JSON.stringify({id: nr, method, params})); });
  const js = async x => {
    const r = await cdp('Runtime.evaluate', {expression: x, awaitPromise: true, returnByValue: true});
    assert.ok(!r.result.exceptionDetails, JSON.stringify(r.result.exceptionDetails)?.slice(0, 500));
    return r.result.result.value;
  };
  const warte = ms => new Promise(r => setTimeout(r, ms));
  for (const d of ['Runtime', 'Log', 'Network', 'Page']) await cdp(d + '.enable');

  const bilder = process.env.DEMO_BILDER;
  const foto = async name => {
    if (!bilder) return;
    const r = await cdp('Page.captureScreenshot', {format: 'png'});
    fs.writeFileSync(path.join(bilder, name + '.png'), Buffer.from(r.result.data, 'base64'));
  };
  const laden = async (w, h, dpr) => {
    await cdp('Emulation.setDeviceMetricsOverride', {width: w, height: h, deviceScaleFactor: dpr, mobile: w < 600});
    await cdp('Page.navigate', {url: basis + 'demo/display/'});
    for (let i = 0; i < 100 && !(await js('document.body?.classList.contains("bereit") && document.fonts.status === "loaded"')); i++) await warte(50);
    assert.ok(await js('!!window.demo'), 'Demo nicht geladen');
    await warte(150);
  };
  // Echter Klick in die Mitte der Tastfläche, die zu dem Merkmal passt
  const tippe = async (merkmal, erwartet) => {
    const p = await js(`(() => {
      const d = window.demo, s = d.daten.seiten[d.maschine.zeigt], t = s.tasten.find(t => ${merkmal});
      if (!t) return null;
      const r = document.getElementById('lcd').getBoundingClientRect();
      return {x: r.left + (t.r[0] + t.r[2]) / 2 * r.width / d.daten.breite, y: r.top + (t.r[1] + t.r[3]) / 2 * r.height / d.daten.hoehe};
    })()`);
    assert.ok(p, `keine Tastfläche ${merkmal} auf Seite ${await js('demo.maschine.zeigt')}`);
    for (const type of ['mousePressed', 'mouseReleased']) await cdp('Input.dispatchMouseEvent', {type, button: 'left', clickCount: 1, ...p});
    await warte(30);
    if (erwartet !== undefined) assert.equal(await js('Number(document.getElementById("lcd").dataset.seite)'), erwartet, merkmal);
  };
  const code = c => `t.code === ${c}`, nach = s => `t.nach === ${s}`;
  const knopf = async id => {
    const p = await js(`(() => { const r = document.getElementById('${id}').getBoundingClientRect();
      return {x: r.left + r.width / 2, y: r.top + r.height / 2}; })()`);
    for (const type of ['mousePressed', 'mouseReleased']) await cdp('Input.dispatchMouseEvent', {type, button: 'left', clickCount: 1, ...p});
    await warte(120);
  };

  await laden(390, 844, 2);
  assert.ok(await js('document.documentElement.scrollWidth <= 390'), 'am Handy quer verschiebbar');
  await foto('handy_start');

  await tippe(nach(4), 4); await foto('handy_menue');
  await tippe(code(1), 5); await tippe(code(3), 5);
  assert.equal(await js('demo.maschine.einst.soll_k'), 94);
  await foto('handy_soll');
  await tippe(code(47), 4);
  await tippe(code(26), 10); await foto('handy_kalender'); await tippe(code(43), 4);
  await tippe(code(104), 30); await foto('handy_aufheizen'); await tippe(code(102), 4);
  await tippe(nach(55), 55); await tippe(code(144), 55); await tippe(code(144), 55); await foto('handy_geraete');
  await tippe(nach(29), 29); await foto('handy_muehle'); await tippe(nach(55), 55); await tippe(nach(4), 4);
  await tippe(code(178), 26); await foto('handy_rezepte'); await tippe(code(182), 31); await foto('handy_rezept');
  await tippe(nach(99), 99); await tippe(code(229), 99); await foto('handy_bearbeiten');
  assert.deepEqual(await js('demo.maschine.stellen().w[0]'), 185);
  await tippe(nach(58), 58); await tippe(code(161), 58); await foto('handy_verhaeltnis'); await tippe(code(222), 58); await tippe(code(224), 58); await foto('handy_ende');
  assert.deepEqual(await js('demo.maschine.ende(demo.maschine.aktives())'), {art: 3, g: 38, s: 30});
  await tippe(nach(99), 99); await tippe(code(239), 99); await foto('handy_vorbruehen'); await tippe(nach(31), 31); await tippe(nach(26), 26);
  await tippe(code(179), 31); await foto('handy_rezept_neu'); await tippe(nach(26), 26); await tippe(nach(2), 2); await tippe(nach(4), 4);
  await tippe(code(150), 35); await foto('handy_wartung'); await tippe(code(157), 36); await tippe(code(158), 35); await tippe(code(158), 4);
  await tippe(nach(34), 34);
  await tippe(nach(57), 57); await foto('handy_uhr_internet');
  await tippe(code(205), 57); await tippe(code(207), 57); await foto('handy_uhr_manuell');
  assert.equal(await js('demo.maschine.uhr_manuell && demo.maschine.uhr_versatz !== 0'), true, 'Uhr nicht gestellt');
  await tippe(code(204), 57); await tippe(nach(34), 34);
  await tippe(nach(11), 11);
  await tippe('t.wert === 1', 11); await tippe(code(12), 34);
  await tippe(nach(4), 4); await tippe(nach(55), 55); await tippe(nach(32), 32); await foto('handy_display');
  await tippe(code(174), 38); await foto('handy_sperre');
  await tippe(code(170)); await tippe(code(170)); await tippe(code(170), 4);
  await tippe(code(101), 37); await foto('handy_info'); await tippe(nach(53), 53); await tippe(nach(37), 37); await tippe(code(102), 4);
  await tippe(nach(2), 2);
  await tippe(code(180), 26);
  await tippe(code(182), 31); await tippe(code(160), 31); await foto('handy_rezept_loeschen'); await tippe(nach(26), 26);
  await tippe(code(177), 26); await foto('handy_verlauf');
  await tippe(code(183), 33); await tippe(code(193), 33); await tippe(code(196), 33); await foto('handy_shot_bewerten');
  await tippe(nach(26), 26); await tippe(nach(2), 2);
  await knopf('kaffee');
  assert.equal(await js('Number(document.getElementById("lcd").dataset.seite)'), 3);
  assert.match(await js('document.getElementById("oled").dataset.bild'), /^vorbruehen_/);
  await foto('handy_vorbruehen_bezug');
  await js('for (let i = 0; i < 230; i++) demo.maschine.takt(0.1); demo.zeichne()');
  await foto('handy_bezug');
  await tippe(code(216), 3); await tippe(code(218), 3);
  assert.deepEqual(await js('[demo.maschine.wg.hand, demo.maschine.wg.ziel]'), [true, 390]);
  await knopf('kaffee');
  await knopf('stoerung'); await foto('handy_stoerung');
  assert.equal(await js('Number(document.getElementById("lcd").dataset.seite)'), 79, 'Störung nicht sofort zu sehen');
  await knopf('zurueck');
  assert.equal(await js('Number(document.getElementById("lcd").dataset.seite)'), 2);
  await tippe(code(10), 1); await foto('handy_standby');
  assert.equal(await js('document.getElementById("oled").dataset.bild'), 'aus');
  await tippe(code(11), 2);

  // Handy mit Browserleisten: alles sichtbar, und Wischen über das Display drückt nichts
  await laden(390, 664, 2);
  await foto('niedrig_start');
  for (const id of ['flaeche', 'oled', 'kaffee', 'stoerung', 'zurueck'])
    assert.ok(await js(`(() => { const r = document.getElementById('${id}').getBoundingClientRect();
      return r.top >= 0 && r.left >= 0 && r.bottom <= innerHeight && r.right <= innerWidth; })()`), id + ' nicht ganz sichtbar');
  await cdp('Emulation.setTouchEmulationEnabled', {enabled: true});
  const menue = await js(`(() => { const r = document.getElementById('lcd').getBoundingClientRect();
    return {x: r.left + r.width * 0.83, y: r.top + r.height * 0.95}; })()`);
  const finger = async (type, y) => cdp('Input.dispatchTouchEvent', {type, touchPoints: type === 'touchEnd' ? [] : [{x: menue.x, y}]});
  await finger('touchStart', menue.y);
  for (let i = 1; i <= 8; i++) await finger('touchMove', menue.y - 25 * i);
  await finger('touchEnd');
  await warte(150);
  assert.equal(await js('demo.maschine.zeigt'), 2, 'Wischen hat eine Taste gedrückt');
  await finger('touchStart', menue.y); await finger('touchEnd'); await warte(150);
  assert.equal(await js('demo.maschine.zeigt'), 4, 'Antippen mit dem Finger wirkt nicht');
  await cdp('Emulation.setTouchEmulationEnabled', {enabled: false});

  await laden(1280, 800, 1);
  await foto('desktop_start');
  await js('for (let i = 0; i < 400; i++) demo.maschine.takt(0.1); demo.zeichne()');
  await foto('desktop_bereit');

  // Punkt für Punkt gegen die Vorschaubilder (ohne die Flächen der QR-Codes, die hier Platzhalter sind)
  let verglichen = 0;
  for (const [seite, name, werte] of vorschauWerte()) {
    const datei = `vorschau/${String(seite).padStart(2, '0')}_${name}_de.png`;
    if (!daten.seiten[seite] || !fs.existsSync(path.join(REPO, 'firmware/dwin/rocket/B_T5_eigen', datei))) continue;
    const falsch = await js(`(async () => {
      const d = window.demo;
      d.maschine.takt = () => {}; d.zeichne = () => {};
      d.maschine.zeigt = ${seite};
      d.maschine.werte = () => Object.assign({0x1100: 2}, ${JSON.stringify(werte)});
      d.male(${seite}, d.maschine.werte());
      const bild = new Image(); bild.src = '${basis + datei}'; await bild.decode();
      const c = document.createElement('canvas'); c.width = 320; c.height = 480;
      const g = c.getContext('2d', {willReadFrequently: true}); g.drawImage(bild, 0, 0);
      const a = g.getImageData(0, 0, 320, 480).data, b = document.getElementById('lcd').getContext('2d').getImageData(0, 0, 320, 480).data;
      const frei = ${JSON.stringify(seite === 25 ? [[85, 101, 150]] : daten.seiten[seite].qr)};
      let n = 0;
      for (let y = 0; y < 480; y++) for (let x = 0; x < 320; x++) {
        if (frei.some(q => x >= q[0] && x < q[0] + q[2] && y >= q[1] && y < q[1] + q[2])) continue;
        const i = 4 * (320 * y + x);
        if (Math.abs(a[i] - b[i]) + Math.abs(a[i + 1] - b[i + 1]) + Math.abs(a[i + 2] - b[i + 2]) > 12) n++;
      }
      return n;
    })()`);
    assert.equal(falsch, 0, `Seite ${seite} weicht in ${falsch} Punkten von ${datei} ab`);
    verglichen++;
  }
  assert.ok(verglichen >= 30, `nur ${verglichen} Seiten verglichen`);

  // Seiten mit Basisgrafik: Punkt für Punkt gegen dwin_t5.rendern mit denselben Worten
  const gemalt = [];
  for (const {name, seite, m} of ZUSTAENDE) {
    const werte = m.werte();
    const png = await js(`(() => { const d = window.demo; d.male(${seite}, ${JSON.stringify(werte)});
      return document.getElementById('lcd').toDataURL(); })()`);
    gemalt.push({name, seite, werte, png});
  }
  const abweichend = JSON.parse(execFileSync('python3', ['-B', '-c', `
import base64, io, json, sys
from pathlib import Path
sys.path.insert(0, 'firmware/dwin')
import dwin_t5
from PIL import Image, ImageChops
satz = dwin_t5.t5_satz_lesen(Path('firmware/dwin/rocket/B_T5_eigen/DWIN_SET'))
erg = {}
for f in json.load(sys.stdin):
    soll = dwin_t5.rendern(satz, f['seite'], {int(k): v for k, v in f['werte'].items()}).convert('RGB')
    ist = Image.open(io.BytesIO(base64.b64decode(f['png'].split(',')[1]))).convert('RGB')
    r, g, b = ImageChops.difference(soll, ist).split()
    n = sum(ImageChops.add(ImageChops.add(r, g), b).histogram()[13:])
    if n:
        erg[f['name']] = n
print(json.dumps(erg))
`], {cwd: REPO, input: JSON.stringify(gemalt), maxBuffer: 1e8}).toString());
  assert.deepEqual(abweichend, {});
  assert.deepEqual(fehler, []);
  assert.deepEqual(abrufe.filter(u => !u.startsWith(UNTERPFAD)), []);
});
