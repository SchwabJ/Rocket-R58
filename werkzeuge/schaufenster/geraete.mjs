// Bilder von App und großem Display aus der Demo (docs/demo), vorher app_bauen.py und display_bauen.py:
//   node werkzeuge/schaufenster/geraete.mjs     display_*.png, display_kontaktbogen_*.png (alle Seiten), app_rezepte.png, app_logbuch.png, app_platine.png,
//                                               app_region.png, Handy und Display im Banner (das Handy aus app_bezug.png, siehe aufnahme.mjs)
// Danach node werkzeuge/schaufenster/bilder.mjs für die großen Bilder der Startseite.
import fs from "node:fs"; import http from "node:http"; import path from "node:path"; import { fileURLToPath } from "node:url";
import { browser } from "./chrome.mjs";
const REPO = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../.."), DOCS = path.join(REPO, "docs"), ZIEL = path.join(DOCS, "readme/2026");
const ART = { ".html": "text/html; charset=utf-8", ".js": "text/javascript", ".json": "application/json", ".css": "text/css", ".png": "image/png", ".webp": "image/webp", ".svg": "image/svg+xml", ".ttf": "font/ttf", ".woff2": "font/woff2" };
const server = http.createServer((q, r) => {
  const f = path.join(DOCS, decodeURIComponent(q.url.split("?")[0]).replace(/\/$/, "/index.html"));
  fs.readFile(f, (e, b) => { r.writeHead(e ? 404 : 200, { "Content-Type": ART[path.extname(f)] || "application/octet-stream" }); r.end(e ? "" : b); });
});
await new Promise(r => server.listen(0, "127.0.0.1", r));
const S = `http://127.0.0.1:${server.address().port}`;
const schreib = (n, url) => fs.writeFileSync(path.join(ZIEL, n), Buffer.from(url.split(",")[1], "base64"));

// ---------------------------------------------------------------- Großes Display: Lagen im Modell der Demo
const LAGEN = `(() => {
  const Maschine = demo.maschine.constructor, neu = (h, min, tun) => { const m = new Maschine(() => new Date(2027, 0, 4, h, min)); m.t = {k: 93, d: 121}; m.einst.soll_k = m.sh.rezepte[0].k = 96; Object.assign(m.einst, {vorbr_ms: 3000, vorbr_pause: 5000});
    m.esp.muehle = 2; m.einst.eco = 1; m.aufheiz = 1; m.durch_s = 1080; tun(m); return m; };
  const warm = m => { m.sh.aktiv = 1; m.gehe(9); for (let i = 0; i < 12000; i++) m.takt(0.1); };   // durchgewärmt, erst dann gibt es „Start“
  return {
    haupt: neu(9, 41, m => {}), shot: neu(9, 42, m => { m.esp.waage = false; m.hebel(true); m.t.k = 93; m.shot_ds = 270; }), waage: neu(9, 42, m => { m.hebel(true); m.t.k = 93; m.shot_ds = 240; Object.assign(m.wg, {seit: 24, dg: 298, dosis: 180}); }), menue: neu(9, 41, m => m.gehe(4)),
    kalender: neu(9, 41, m => { m.gehe(4); m.taste(26); }), aufheizen: neu(9, 41, m => m.gehe(30)), muehle: neu(9, 41, m => m.gehe(29)),
    rezepte: neu(9, 41, m => m.taste(180)), rezept: neu(9, 41, m => { m.taste(180); m.taste(182); }),
    verlauf: neu(9, 41, m => { m.taste(180); m.taste(177); }), bewerten: neu(9, 41, m => { m.taste(180); m.taste(177); m.taste(183); m.taste(196); }),
    geraete: neu(9, 41, m => { m.esp.waage_an = true; m.gehe(55); }), gross: neu(9, 41, m => m.gehe(32)), region: neu(9, 41, m => m.gehe(34)), klein: neu(9, 41, m => m.gehe(52)),
    led: neu(9, 41, m => { m.regel.led_an = 1; m.gehe(51); }), uhrzeit: neu(9, 41, m => { m.gehe(34); m.gehe(57); m.taste(205); }),
    wartung: neu(9, 41, m => m.gehe(35)), spuelen: neu(9, 41, m => { m.gehe(35); m.taste(157); m.taste(227); m.esp.sp_n = 2; m.takt(0.1); }),
    spuelzug: neu(9, 41, m => { m.gehe(35); m.taste(157); m.taste(227); m.esp.sp_n = 2; m.takt(0.1); m.hebel(true); for (let i = 0; i < 42; i++) m.takt(0.1); }), info: neu(9, 41, m => m.gehe(37)), sperre: neu(9, 41, m => m.gehe(38)), einrichten: neu(9, 41, m => m.gehe(27)),
    soll: neu(9, 41, m => m.gehe(5)), bearbeiten: neu(9, 41, m => { m.taste(180); m.taste(182); m.gehe(99); }), ende: neu(9, 41, m => { m.taste(180); m.taste(182); m.gehe(99); m.gehe(58); }), standby: neu(6, 12, m => m.standby()),
    // Geführter Kaffee: läuft wie am Display ab, bis der Schritt da ist
    ...Object.fromEntries([['b_auflegen', 2], ['b_mahlen', 3], ['b_wiegen', 4], ['b_hebel', 5]].map(([n, k]) => [n, neu(8, 7, m => { warm(m); m.taste(242); for (let i = 0; i < 900 && m.brauLage().stand !== k; i++) m.takt(0.1); if (k === 4) for (let i = 0; i < 8; i++) m.takt(0.1); })])),
    b_start: neu(8, 7, m => warm(m)),
  };
})()`;
const EINZELN = { display_hauptseite: "haupt", display_shot: "shot", display_waage: "waage", display_spuelen: "spuelen", display_spuelzug: "spuelzug", display_menue: "menue", display_geraete: "geraete", display_kalender: "kalender", display_muehle: "muehle", display_rezepte: "rezepte", display_rezept: "rezept", display_bearbeiten: "bearbeiten", display_ende: "ende" };
const BOGEN = { display_brew_ratio: ["b_start", "b_auflegen", "b_mahlen", "b_wiegen", "b_hebel"], display_kontaktbogen_1: ["haupt", "shot", "waage", "menue", "kalender"], display_shots: ["rezepte", "rezept", "verlauf", "bewerten"],
  display_kontaktbogen_2: ["geraete", "gross", "region", "uhrzeit", "klein"], display_kontaktbogen_3: ["soll", "bearbeiten", "ende", "aufheizen", "standby"],
  display_kontaktbogen_4: ["wartung", "spuelen", "spuelzug", "info", "sperre"] };
const b = await browser(1000, 900, 1);
await b.geh(`${S}/demo/display/`, 2500);
await b.js(`window.L = ${LAGEN}; window.malen = n => { const m = L[n]; demo.male(m.zeigt, m.werte()); return document.getElementById('lcd'); };
  window.rund = (g, x, y, w, h, r) => { g.beginPath(); g.roundRect(x, y, w, h, r); };
  window.einzeln = n => { const c = document.createElement('canvas'); c.width = 640; c.height = 960; const g = c.getContext('2d'); g.imageSmoothingQuality = 'high';
    rund(g, 1, 1, 638, 958, 40); g.save(); g.clip(); g.drawImage(malen(n), 0, 0, 640, 960); g.restore(); g.strokeStyle = '#6b4a36'; g.lineWidth = 2; g.stroke(); return c.toDataURL(); };
  window.bogen = l => { const B = 480, H = 720, R = 48, A = 36, c = document.createElement('canvas'); c.width = 2 * R + l.length * B + (l.length - 1) * A; c.height = H + 2 * R;
    const g = c.getContext('2d'); g.imageSmoothingQuality = 'high'; g.fillStyle = '#120d0a'; g.fillRect(0, 0, c.width, c.height);
    l.forEach((n, i) => { const x = R + i * (B + A); rund(g, x, R, B, H, 30); g.save(); g.clip(); g.drawImage(malen(n), x, R, B, H); g.restore(); g.strokeStyle = '#6b4a36'; g.lineWidth = 2; g.stroke(); });
    return c.toDataURL(); };
  window.banner = async () => { const lade = async f => { const im = new Image(); im.src = '/readme/2026/' + f; await im.decode(); return im; };
    const im = await lade('banner.png'), app = await lade('app_bezug.png'), c = document.createElement('canvas'); c.width = im.width; c.height = im.height;
    const g = c.getContext('2d'); g.imageSmoothingQuality = 'high'; g.drawImage(im, 0, 0);
    rund(g, 617, 45, 254, 551, 34); g.save(); g.clip(); g.drawImage(app, 617, 45, 254, 551); g.restore(); rund(g, 705, 52, 78, 22, 11); g.fillStyle = '#000'; g.fill();
    rund(g, 942, 92, 308, 456, 20); g.save(); g.clip(); g.drawImage(malen('shot'), 942, 92, 308, 456); g.restore(); return c.toDataURL(); }; 1`);
for (const [n, l] of Object.entries(EINZELN)) schreib(`${n}.png`, await b.js(`einzeln('${l}')`));
for (const [n, l] of Object.entries(BOGEN)) schreib(`${n}.png`, await b.js(`bogen(${JSON.stringify(l)})`));
schreib("banner.png", await b.js("banner()"));
await b.zu();

// ---------------------------------------------------------------- App
const a = await browser(390, 844, 2);
await a.geh(`${S}/demo/app/#/rezepte`, 3500); await a.js("document.querySelectorAll('.band,demo-leiste').forEach(x => x.remove()); const o = document.createElement('style'); o.textContent = 'main#inhalt{padding-top:38px!important}'; document.head.append(o); 1"); await a.bild(path.join(ZIEL, "app_rezepte.png"));
await a.js("location.hash = '#/logbuch'; 1"); await a.warte(1500); await a.bild(path.join(ZIEL, "app_logbuch.png"));
for (const [h, f] of [["platine-software", "app_platine"], ["region", "app_region"]]) {
  await a.js(`location.hash = '#/${h}'; 1`); await a.warte(1500); await a.js("document.querySelectorAll('.band,demo-leiste').forEach(x => x.remove()); document.querySelectorAll('#inhalt *').forEach(x => { if (x.childElementCount === 0 && x.textContent.trim() === 'In der Demo nicht möglich') x.textContent = 'Nur im Standby'; }); scrollTo(0, 0); 1"); await a.bild(path.join(ZIEL, f + ".png"));
}
await a.zu(); server.close();
console.log("fertig");
