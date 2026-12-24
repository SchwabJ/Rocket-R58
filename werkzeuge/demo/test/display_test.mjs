// Prüft die Demo des großen Displays:  node --test werkzeuge/demo/test/display_test.mjs
//   1. Das Erzeugte passt zum Quellstand (display_bauen.py --pruefen).
//   2. Jede Tastfläche wirkt, jede Seite ist erreichbar und hat einen Weg zurück (Modell aus display.js).
//   3. Im echten Chrome unter einem Unterpfad: keine Fehler, kein Abruf daneben, ein Klickweg durch die Menüs,
//      und die gezeichneten Seiten gleichen den Vorschaubildern des Display-Satzes Punkt für Punkt.
// Ohne Chrome (CHROME=Pfad) wird Teil 3 übersprungen. DEMO_BILDER=Ordner legt Bildschirmfotos ab.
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
const {Maschine, S, STOERUNGEN} = createRequire(import.meta.url)(path.join(DEMO, 'display.js'));
const daten = JSON.parse(fs.readFileSync(path.join(DEMO, 'daten.json')));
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
  m.esp.sp, m.esp.gesperrt, m.esp.tipps, m.esp.frage, m.soll_alt]);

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
  assert.deepEqual(nie.sort(), OHNE_WIRKUNG.sort());
  assert.equal(tasten.size, SEITEN.reduce((n, s) => n + daten.seiten[s].tasten.length, 0), 'nicht jede Tastfläche wurde angetippt');
});

// ------------------------------------------------------------------ Kleines Display (n_mini.c und st_logik.c)
const lauf = (m, s) => { for (let i = 0; i < s * 10; i++) m.takt(0.1); };
function warm() { const m = new Maschine(UHR); lauf(m, 45); assert.equal(m.mini(), 'bereit0'); return m; }
function mit(regel, m = new Maschine(UHR)) { Object.assign(m.regel, regel); lauf(m, 0.1); return m; }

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

test('Vorbrühen: die Shot-Zeit läuft erst nach der Pause', () => {
  const m = new Maschine(UHR);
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

test('im Chrome unter einem Unterpfad', {skip: !fs.existsSync(CHROME) && 'kein Chrome', timeout: 60000}, async t => {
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
  const chrome = spawn(CHROME, ['--headless=new', '--remote-debugging-port=0', `--user-data-dir=${profil}`, '--hide-scrollbars',
    '--no-first-run', '--disable-background-networking', 'about:blank'], {stdio: ['ignore', 'ignore', 'pipe']});
  const ende = new Promise(r => chrome.once('exit', r));
  t.after(async () => {
    chrome.kill();
    await ende;
    server.close();
    fs.rmSync(profil, {recursive: true, force: true, maxRetries: 5, retryDelay: 100});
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
  await tippe(code(104), 29); await foto('handy_aufheizen'); await tippe(code(102), 4);
  await tippe(nach(99), 99); await foto('handy_shotziel'); await tippe(nach(4), 4);
  await tippe(nach(50), 50); await tippe(code(160), 50); await foto('handy_vorbruehen'); await tippe(nach(4), 4);
  await tippe(code(150), 35); await foto('handy_wartung'); await tippe(code(157), 36); await tippe(code(158), 35); await tippe(code(158), 4);
  await tippe(code(111), 31); await tippe(code(112), 32); await foto('handy_display'); await tippe(nach(11), 11);
  await tippe('t.wert === 1', 11); await tippe(code(12), 32);
  await tippe(code(174), 38); await foto('handy_sperre');
  await tippe(code(170)); await tippe(code(170)); await tippe(code(170), 4);
  await tippe(code(101), 37); await foto('handy_info'); await tippe(code(101), 26); await tippe(code(102), 37); await tippe(code(102), 4);
  await tippe(nach(2), 2);
  await knopf('kaffee');
  assert.equal(await js('Number(document.getElementById("lcd").dataset.seite)'), 3);
  assert.match(await js('document.getElementById("oled").dataset.bild'), /^vorbruehen_/);
  await foto('handy_vorbruehen_bezug');
  await js('for (let i = 0; i < 230; i++) demo.maschine.takt(0.1); demo.zeichne()');
  await foto('handy_bezug');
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
  assert.deepEqual(fehler, []);
  assert.deepEqual(abrufe.filter(u => !u.startsWith(UNTERPFAD)), []);
});
